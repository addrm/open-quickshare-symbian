#include "engine.h"
#include "inbound.h"
#include "outbound.h"
#include "crypto.h"
#include "applog.h"
#include "paths.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QTcpSocket>

Engine::Engine() : phase(Idle), percent(-1), mdns(&udp), incoming(true)
{
    const char alnum[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    QByteArray r = crypto::random(4);
    for (int i = 0; i < 4; ++i) endpointId.append(alnum[quint8(r[i]) % 36]);
    identity = crypto::random(16);

    QSettings s;
    name = s.value("deviceName", "Nokia Symbian").toString();
    autoAccept = s.value("autoAccept", false).toBool();
    history = s.value("history").toList();
    dir = SAVE_DIR;
    if (!QDir().mkpath(dir)) mlog("folder simpan tidak bisa dibuat: " + dir);
    status = "Belum tersambung";

    connect(&udp, SIGNAL(opened(QHostAddress)), this, SLOT(onOpened(QHostAddress)));
    connect(&udp, SIGNAL(failed(QString)), this, SLOT(onNetFailed(QString)));
    connect(&mdns, SIGNAL(devicesChanged()), this, SIGNAL(changed()));
    connect(&server, SIGNAL(newConnection()), this, SLOT(onNewConnection()));
}

Engine::~Engine()
{
    mdns.stop();
    delete session; // while the members it reports to still exist
}

void Engine::setStatus(const QString &text, Phase p)
{
    phase = p;
    status = text;
    percent = -1;
    emit changed();
}

// ---------- network ----------

void Engine::connectWifi()
{
    if (session) return;
    mdns.stop();
    server.close();
    setStatus("Menyambung ke Wi-Fi...", Idle);
    udp.open();
}

void Engine::onOpened(const QHostAddress &address)
{
    ip = address;
    if (!server.listen(QHostAddress::Any, 0)) {
        setStatus("Gagal membuka port: " + server.errorString(), Idle);
        mlog("server: " + server.errorString());
        return;
    }
    mlog(QString("siap di %1:%2, folder %3").arg(ip.toString()).arg(server.serverPort()).arg(dir));
    advertise();
    mdns.setDiscovering(true);
    setStatus("Siap menerima dan mengirim\nAlamat " + ip.toString(), Idle);
}

void Engine::onNetFailed(const QString &reason)
{
    mlog("jaringan: " + reason);
    mdns.stop();
    server.close();
    if (session) return; // it reports its own socket error
    setStatus(reason + "\nSetelan > Sambung ulang Wi-Fi", Idle);
}

// Same name and TXT layout as the BB10 app (gen_mdns_name / gen_mdns_endpoint_info in open-quickshare).
void Engine::advertise()
{
    QByteArray n, e, nm = name.toUtf8().left(120); // the TXT value must stay below 255 bytes
    n.append(char(0x23)).append(endpointId).append("\xFC\x9F\x5E\x00\x00", 5);
    e.append(char(1 << 1)).append(identity).append(char(nm.size())).append(nm);
    mdns.advertise(Mdns::base64Url(n), Mdns::base64Url(e), server.serverPort(), ip);
}

void Engine::onNewConnection()
{
    while (QTcpSocket *s = server.nextPendingConnection()) {
        // Peers probe the port (connect, then close at once) while discovering us:
        // it is a transfer only once the first bytes arrive.
        connect(s, SIGNAL(readyRead()), this, SLOT(onFirstData()));
        connect(s, SIGNAL(disconnected()), s, SLOT(deleteLater()));
    }
}

void Engine::onFirstData()
{
    QTcpSocket *s = qobject_cast<QTcpSocket *>(sender());
    if (!s) return;
    disconnect(s, SIGNAL(readyRead()), this, SLOT(onFirstData()));
    if (session) { // one transfer at a time
        mlog("koneksi masuk ditolak: masih ada transfer berjalan");
        s->abort();
        return;
    }
    disconnect(s, SIGNAL(disconnected()), s, SLOT(deleteLater())); // the session owns it now
    Session *in = new InboundSession(s, dir, this);
    attach(in, true);
    QMetaObject::invokeMethod(in, "onReadyRead"); // the first bytes are already buffered
}

// ---------- transfer ----------

void Engine::attach(Session *s, bool in)
{
    session = s;
    incoming = in;
    peer = s->peerName();
    connect(s, SIGNAL(consentRequested(QString, QString, QString)), this, SLOT(onConsent(QString, QString, QString)));
    connect(s, SIGNAL(pinReady(QString, QString)), this, SLOT(onPinReady(QString, QString)));
    connect(s, SIGNAL(progress(qint64, qint64)), this, SLOT(onProgress(qint64, qint64)));
    connect(s, SIGNAL(finished(QString, QVariantList)), this, SLOT(onFinished(QString, QVariantList)));
    connect(s, SIGNAL(failed(QString)), this, SLOT(onFailed(QString)));
    setStatus(in ? QString("Menghubungkan...") : "Menghubungi " + peer + "...", Busy);
}

void Engine::endSession()
{
    if (session) session->deleteLater();
    session = 0;
}

void Engine::onConsent(const QString &from, const QString &pin, const QString &offer)
{
    peer = from;
    if (autoAccept) {
        setStatus("Menerima dari " + from + "...", Busy);
        session->accept();
        return;
    }
    setStatus("Kiriman dari " + from + "\nPIN: " + pin + "\n" + offer, Consent);
    emit consentAsked();
}

void Engine::accept()
{
    if (!session || phase != Consent) return;
    setStatus("Menerima dari " + peer + "...", Busy);
    session->accept();
}

void Engine::reject() { if (session && phase == Consent) session->reject(); }
void Engine::cancel() { if (session) session->cancel(); }

void Engine::onPinReady(const QString &to, const QString &pin)
{
    setStatus("Menunggu persetujuan di " + to + "\nPIN: " + pin, Busy);
}

void Engine::onProgress(qint64 done, qint64 total)
{
    int p = total > 0 ? int(done * 100 / total) : 0;
    if (p == percent) return; // redraw on whole-percent steps only
    if (percent < 0) setStatus((incoming ? "Menerima dari " : "Mengirim ke ") + peer, Busy);
    percent = p;
    emit changed();
}

void Engine::onFinished(const QString &summary, const QVariantList &items)
{
    if (incoming) {
        last = items.isEmpty() ? QVariantMap() : items.last().toMap();
    } else {
        clearOutgoing();
    }
    QString when = QDateTime::currentDateTime().toString("dd/MM HH:mm");
    foreach (const QVariant &v, items) {
        QVariantMap m = v.toMap();
        m["info"] = (incoming ? "dari " : "ke ") + peer + ", " + when;
        history.prepend(m);
    }
    while (history.size() > 50) history.removeLast();
    QSettings().setValue("history", history);
    endSession();
    setStatus(summary, Idle);
}

void Engine::onFailed(const QString &reason)
{
    endSession();
    setStatus("Gagal\n" + reason, Idle);
}

void Engine::clearHistory()
{
    history.clear();
    QSettings().remove("history");
    emit changed();
}

// ---------- sending ----------

void Engine::sendTo(const QString &deviceId)
{
    if (session || outgoing().isEmpty()) return;
    foreach (const QVariant &v, mdns.devices()) {
        QVariantMap d = v.toMap();
        if (d["id"].toString() != deviceId) continue;
        attach(new OutboundSession(d["host"].toString(), d["port"].toUInt(), d["name"].toString(),
                                   name, endpointId, outFiles, outText, this), false);
        return;
    }
}

void Engine::addFile(const QString &path)
{
    if (path.isEmpty()) return;
    outText.clear();
    if (!outFiles.contains(path)) outFiles << path;
    emit changed();
}

void Engine::setText(const QString &text)
{
    outFiles.clear();
    outText = text.trimmed();
    emit changed();
}

void Engine::clearOutgoing()
{
    outFiles.clear();
    outText.clear();
    emit changed();
}

QString Engine::outgoing() const
{
    if (!outText.isEmpty()) return "Teks: " + outText.left(80);
    QStringList names;
    foreach (const QString &f, outFiles) names << QFileInfo(f).fileName();
    return names.join(", ");
}

// The Send menu plug-in (menu_kirim/kirim.cpp) writes UTF-8 lines "F<path>", or "T" and a text up to the end.
// Any program can write that file, so it only fills in the selection: the user still picks the receiver.
void Engine::takeRequest()
{
    QFile f(REQUEST_PATH);
    if (!f.open(QIODevice::ReadOnly)) return;
    QByteArray d = f.read(256 * 1024);
    f.close();
    f.remove();
    clearOutgoing();
    if (d.startsWith('T')) {
        setText(QString::fromUtf8(d.mid(1)));
    } else {
        foreach (const QByteArray &line, d.split('\n'))
            if (line.startsWith('F')) addFile(QDir::fromNativeSeparators(QString::fromUtf8(line.mid(1))));
    }
    mlog(QString("menu Kirim: %1 file%2").arg(outFiles.size()).arg(outText.isEmpty() ? "" : " + teks"));
    emit requestTaken();
}

// ---------- settings ----------

void Engine::rename(const QString &newName)
{
    QString n = newName.simplified();
    if (n.isEmpty() || n == name) return;
    name = n;
    QSettings().setValue("deviceName", n);
    if (server.isListening()) advertise();
    emit changed();
}

void Engine::setAutoAccept(bool on)
{
    autoAccept = on;
    QSettings().setValue("autoAccept", on);
    emit changed();
}
