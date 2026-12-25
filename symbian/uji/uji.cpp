// PC self-check: crypto vectors, mDNS between two instances, and real file/text transfers over loopback TCP.
// "uji lan" also lists the Quick Share devices really visible on this network.
#include <QtCore>
#include <QtNetwork>
#include <QSignalSpy>
#include <cstdio>
#include "crypto.h"
#include "mdns.h"
#include "udp.h"
#include "inbound.h"
#include "outbound.h"
#include "engine.h"
#include "paths.h"

static QStringList logged;
void mlog(const QString &t) { logged << t; std::printf("    %s\n", t.toLocal8Bit().constData()); std::fflush(stdout); }

static int bad = 0;
static void check(bool ok, const char *what) { std::printf("%s %s\n", ok ? "OK   " : "GAGAL", what); std::fflush(stdout); if (!ok) ++bad; }

static void wait(int ms) { QEventLoop l; QTimer::singleShot(ms, &l, SLOT(quit())); l.exec(); }
static bool waitFor(QSignalSpy &a, QSignalSpy &b, int ms)
{
    QTime t; t.start();
    while ((a.isEmpty() || b.isEmpty()) && t.elapsed() < ms) wait(10);
    return !a.isEmpty() && !b.isEmpty();
}

static QByteArray readAll(const QString &p) { QFile f(p); f.open(QIODevice::ReadOnly); return f.readAll(); }

// One transfer; returns true if both ends agree on the outcome.
static bool transfer(const QStringList &files, const QString &text, const QString &dir, bool accept, QVariantList *got)
{
    QTcpServer srv;
    srv.listen(QHostAddress::LocalHost);
    OutboundSession out("127.0.0.1", srv.serverPort(), "Penerima", "Pengirim", "ABCD", files, text);
    QSignalSpy outPin(&out, SIGNAL(pinReady(QString, QString)));
    QSignalSpy outOk(&out, SIGNAL(finished(QString, QVariantList))), outFail(&out, SIGNAL(failed(QString)));
    QTime t; t.start();
    while (!srv.hasPendingConnections() && t.elapsed() < 5000) wait(5);
    if (!srv.hasPendingConnections()) return false;
    InboundSession in(srv.nextPendingConnection(), dir);
    QSignalSpy ask(&in, SIGNAL(consentRequested(QString, QString, QString)));
    QSignalSpy inOk(&in, SIGNAL(finished(QString, QVariantList))), inFail(&in, SIGNAL(failed(QString)));
    QMetaObject::invokeMethod(&in, "onReadyRead");
    if (!waitFor(ask, outPin, 10000)) return false;
    check(ask[0][0].toString() == "Pengirim", "nama pengirim sampai");
    check(ask[0][1] == outPin[0][1], "PIN sama di kedua sisi");
    if (!accept) { in.reject(); return waitFor(outFail, inFail, 5000); }
    in.accept();
    if (!waitFor(inOk, outOk, 60000)) return false;
    *got = inOk[0][1].toList();
    return true;
}

// A slow link: Quick Share on the PC hangs up after 30 s without a frame from the receiver, and sends no
// keep-alive itself while it is writing a file. So the receiver must speak up on its own, and not endlessly.
static void slowTransfer(const QString &file, const QString &dir)
{
    QTcpServer front, back;
    front.listen(QHostAddress::LocalHost);
    back.listen(QHostAddress::LocalHost);
    OutboundSession out("127.0.0.1", front.serverPort(), "Penerima", "Pengirim", "ABCD", QStringList(file), "");
    QSignalSpy outOk(&out, SIGNAL(finished(QString, QVariantList)));
    while (!front.hasPendingConnections()) wait(5);
    QTcpSocket *pc = front.nextPendingConnection();
    pc->setReadBufferSize(64 * 1024);
    QTcpSocket hp;
    hp.connectToHost(QHostAddress(QHostAddress::LocalHost), back.serverPort());
    while (!back.hasPendingConnections()) wait(5);
    InboundSession in(back.nextPendingConnection(), dir);
    QSignalSpy ask(&in, SIGNAL(consentRequested(QString, QString, QString))), inOk(&in, SIGNAL(finished(QString, QVariantList)));
    const qint64 total = QFileInfo(file).size();
    qint64 sent = 0, answered = 0;
    QTime t, quiet;
    t.start();
    quiet.start();
    int longest = 0;
    while (inOk.isEmpty() && t.elapsed() < 40000) {
        if (!ask.isEmpty()) in.accept(); // does nothing the second time
        QByteArray d = pc->read(2 * 1024);
        hp.write(d);
        sent += d.size();
        d = hp.readAll();
        pc->write(d);
        if (!d.isEmpty()) quiet.start();
        if (sent > total / 10) { answered += d.size(); longest = qMax(longest, quiet.elapsed()); }
        wait(5);
    }
    pc->write(hp.readAll());
    pc->disconnectFromHost();
    wait(100);
    std::printf("    lambat: %d ms, diam terlama %d ms, balasan %d byte\n", t.elapsed(), longest, int(answered));
    check(!inOk.isEmpty() && !outOk.isEmpty(), "koneksi lambat: file sampai");
    check(t.elapsed() > 7000 && longest < 6500, "koneksi lambat: penerima tetap memberi kabar");
    check(answered < 2000, "koneksi lambat: kabar tidak dibalas terus-menerus");
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    qRegisterMetaType<QHostAddress>("QHostAddress");
    check(crypto::selfTest(), "vektor uji RFC 5869, NIST AES, NIST ECDH");
    crypto::P256 a, b;
    check(a.sharedSecret(b.x(), b.y()) == b.sharedSecret(a.x(), a.y()), "ECDH dua arah");
    check(a.sharedSecret(QByteArray(32, 1), QByteArray(32, 1)).isEmpty(), "titik di luar kurva ditolak");
    check(crypto::aes256cbc(false, QByteArray(32, 1), QByteArray(16, 2), QByteArray(15, 3)).isEmpty(), "AES: panjang salah ditolak");

    // ---- mDNS: feed one instance's packets to the other ----
    {
        Udp ua, ub;
        Mdns ma(&ua), mb(&ub);
        QUdpSocket wire; // legacy resolver
        wire.bind(QHostAddress(QHostAddress::LocalHost), 0);
        QByteArray info(1, 2), name("Nokia E6");
        info += QByteArray(16, 7);
        info += char(name.size());
        info += name;
        ua.open();
        ma.advertise("I0FCQ0T8n14AAA", Mdns::base64Url(info), 4321, QHostAddress("192.168.8.50"));
        QByteArray q = QByteArray::fromHex("123400000001000000000000");
        q += char(13); q += "_fc9f5ed42c8a"; q += char(4); q += "_tcp"; q += char(5); q += "local"; q += char(0);
        q += QByteArray::fromHex("000c0001");
        ma.onDatagram(q, QHostAddress(QHostAddress::LocalHost), wire.localPort());
        check(wire.waitForReadyRead(2000), "mDNS: pertanyaan legacy dijawab");
        QByteArray reply(wire.pendingDatagramSize(), 0);
        wire.readDatagram(reply.data(), reply.size());
        check(reply.startsWith(QByteArray::fromHex("1234")), "mDNS: id dikembalikan");
        mb.setDiscovering(true);
        mb.onDatagram(reply, QHostAddress("192.168.8.50"), 5353);
        QVariantMap d = mb.devices().value(0).toMap();
        check(d["name"] == "Nokia E6" && d["host"] == "192.168.8.50" && d["port"].toInt() == 4321, "mDNS: perangkat terbaca");
        for (int i = 0; i < reply.size(); ++i) mb.onDatagram(reply.left(i), QHostAddress("192.168.8.66"), 5353); // truncated
        for (int i = 0; i < 20000; ++i) { // mutated
            QByteArray m = reply;
            for (int k = 0; k < 4; ++k) m[qrand() % m.size()] = char(qrand());
            mb.onDatagram(m, QHostAddress("192.168.8.66"), 5353);
        }
        mb.onDatagram(QByteArray::fromHex("000084000000000100000000c00c"), QHostAddress("192.168.8.66"), 5353); // pointer loop
        check(mb.devices().size() <= 50, "mDNS: paket rusak tidak menjatuhkan aplikasi");
        logged.clear();
    }

    // ---- transfers ----
    QString base = QDir::tempPath() + "/oqs_uji_" + QString::number(QCoreApplication::applicationPid());
    QDir().mkpath(base + "/kirim");
    QDir().mkpath(base + "/terima");
    QStringList files;
    files << base + "/kirim/besar.sis" << base + "/kirim/kosong.txt" << base + "/kirim/log.txt";
    QByteArray big = crypto::random(5 * 1024 * 1024 + 123);
    { QFile f(files[0]); f.open(QIODevice::WriteOnly); f.write(big); }
    { QFile f(files[1]); f.open(QIODevice::WriteOnly); }
    { QFile f(files[2]); f.open(QIODevice::WriteOnly); f.write("baris log\n"); }
    QVariantList got;
    QString dir = base + "/terima";
    check(transfer(files, "", dir, true, &got) && got.size() == 3, "kirim 3 file");
    check(readAll(dir + "/besar.sis") == big, "isi file 5 MB sama");
    check(QFile::exists(dir + "/kosong.txt") && readAll(dir + "/log.txt") == "baris log\n", "file kosong dan kecil");
    check(transfer(QStringList(files[2]), "", dir, true, &got) && QFile::exists(dir + "/log (1).txt"), "nama kembar tidak menimpa");
    logged.clear();
    check(transfer(QStringList(), "rahasia-123", dir, true, &got) && got.value(0).toMap()["value"] == "rahasia-123", "kirim teks");
    check(!logged.join("\n").contains("rahasia-123"), "isi teks tidak masuk log");
    slowTransfer(files[0], dir);
    int before = QDir(dir).entryList(QDir::Files).size();
    check(transfer(QStringList(files[0]), "", dir, false, &got) && QDir(dir).entryList(QDir::Files).size() == before, "tolak: tidak ada sisa file");

    // ---- engine: what the Avkon UI drives ----
    {
        QDir().mkpath(DATA_DIR);
        QCoreApplication::setOrganizationName("OpenQuickShareUji");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, DATA_DIR);
        QSettings().clear();
        Engine e;
        QSignalSpy taken(&e, SIGNAL(requestTaken())), asked(&e, SIGNAL(consentAsked()));
        { QFile q(REQUEST_PATH); q.open(QIODevice::WriteOnly); q.write(("F" + files[1] + "\nF" + files[2] + "\n").toUtf8()); }
        e.takeRequest();
        check(e.outFiles == QStringList(files.mid(1, 2)) && taken.size() == 1 && !QFile::exists(REQUEST_PATH), "mesin: menu Kirim, dua file");
        { QFile q(REQUEST_PATH); q.open(QIODevice::WriteOnly); q.write("Tbaris 1\nbaris 2\n"); }
        e.takeRequest();
        check(e.outFiles.isEmpty() && e.outText == "baris 1\nbaris 2", "mesin: menu Kirim, teks menggantikan file");
        e.takeRequest();
        check(taken.size() == 2, "mesin: permintaan hanya dipakai sekali");
        e.rename("  E6\nuji ");
        check(Engine().name == "E6 uji", "mesin: nama tersimpan");
        e.dir = base + "/terima";
        QMetaObject::invokeMethod(&e, "onOpened", Q_ARG(QHostAddress, QHostAddress(QHostAddress::LocalHost)));
        for (int round = 0; round < 3; ++round) { // accept, reject, sender gives up while asked
            OutboundSession out("127.0.0.1", e.port(), "E6", "PC", "ABCD", QStringList(files[2]), "");
            QSignalSpy ok(&out, SIGNAL(finished(QString, QVariantList))), failed(&out, SIGNAL(failed(QString)));
            QTime t; t.start();
            while (asked.size() <= round && t.elapsed() < 10000) wait(10);
            check(e.phase == Engine::Consent && e.status.contains("PIN"), "mesin: bertanya dulu");
            if (round == 0) e.accept(); else if (round == 1) e.reject(); else out.cancel();
            while ((e.phase != Engine::Idle || (ok.isEmpty() && failed.isEmpty())) && t.elapsed() < 20000) wait(10);
            check(e.phase == Engine::Idle && ok.size() == (round == 0) && e.history.size() == 1, "mesin: selesai, ditolak, atau dibatalkan");
        }
        check(e.last["title"] == "log.txt" || e.last["title"].toString().startsWith("log ("), "mesin: kiriman terakhir");
        check(Engine().history.size() == 1, "mesin: riwayat tersimpan");
        QSettings().clear();
    }
    foreach (const QString &s, QStringList() << "/kirim" << "/terima") {
        QDir x(base + s);
        foreach (const QString &f, x.entryList(QDir::Files)) x.remove(f);
        QDir().rmdir(base + s);
    }
    QDir().rmdir(base);

    if (argc > 1) {
        Udp u;
        Mdns m(&u);
        u.open();
        m.setDiscovering(true);
        wait(8000);
        std::printf("LAN: %d perangkat\n", m.devices().size());
    }
    std::printf(bad ? "GAGAL: %d\n" : "SEMUA LULUS\n", bad);
    return bad ? 1 : 0;
}
