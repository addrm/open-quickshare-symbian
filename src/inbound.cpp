#include "inbound.h"
#include "proto.h"
#include "applog.h"

#include <QFile>
#include <QFileInfo>

using pb::Msg;
using pb::Writer;
using namespace wire;

InboundSession::InboundSession(QTcpSocket *socket, const QString &downloadDir, QObject *parent)
    : Session(socket, parent), dir(downloadDir), state(Initial),
      textPayloadId(0), textKind(NoText), totalBytes(0), gotBytes(0)
{
}

InboundSession::~InboundSession()
{
    foreach (const FileRx &f, files) delete f.file;
}

bool InboundSession::handleFrame(const QByteArray &frame)
{
    switch (state) {
    case Initial: {
        Msg v1 = Msg(frame).sub(2);
        if (v1.num(1) != V1_CONNECTION_REQUEST) return fail("Bukan permintaan koneksi");
        QByteArray ei = v1.sub(2).bytes(6); // endpoint_info
        if (ei.size() <= 17 || ei.size() < 18 + quint8(ei[17])) return fail("Endpoint info rusak");
        remoteName = QString::fromUtf8(ei.mid(18, quint8(ei[17])));
        mlog("terima: permintaan koneksi dari \"" + remoteName + "\"");
        state = GotConnectionRequest;
        return true;
    }
    case GotConnectionRequest:
        return clientInit(frame);
    case SentServerInit:
        return clientFinish(frame);
    case GotClientFinish: {
        if (Msg(frame).sub(2).num(1) != V1_CONNECTION_RESPONSE) return fail("Respons koneksi tidak terduga");
        // Our ConnectionResponse: ACCEPT, os_info LINUX (what open-quickshare sends over LAN)
        sendFrame(offline(V1_CONNECTION_RESPONSE, 3,
                          Writer().num(3, 1).bytes(4, Writer().num(1, OS_LINUX).buf).buf));
        Writer pke;
        pke.bytes(2, crypto::random(6)).bytes(1, crypto::random(72));
        sendSharingFrame(Writer().num(1, SH_PAIRED_KEY_ENCRYPTION).bytes(4, pke.buf).buf);
        state = SentConnectionResponse;
        return true;
    }
    default: {
        QByteArray of;
        return decrypt(frame, of) && offlineFrame(Msg(of));
    }
    }
}

bool InboundSession::clientInit(const QByteArray &frame)
{
    Msg m(frame);
    if (m.num(1) != UKEY_CLIENT_INIT) return fail("UKEY2: bukan ClientInit");
    Msg ci(m.bytes(2));
    if (ci.num(1) != 1 || ci.bytes(2).size() != 32) return fail("UKEY2: versi/random salah");
    foreach (const QByteArray &c, ci.all(3)) {
        Msg cc(c);
        if (cc.num(1) == P256_SHA512) commitment = cc.bytes(2);
    }
    if (commitment.isEmpty()) return fail("UKEY2: cipher P256 tidak ditawarkan");
    if (ci.bytes(4) != "AES_256_CBC-HMAC_SHA256") return fail("UKEY2: protokol lanjutan tidak didukung");
    if (!key.ok()) return fail("Gagal membuat kunci");

    Writer si;
    si.num(1, 1).bytes(2, crypto::random(32)).num(3, P256_SHA512).bytes(4, publicKeyProto());
    clientInitData = frame;
    serverInitData = Writer().num(1, UKEY_SERVER_INIT).bytes(2, si.buf).buf;
    sendFrame(serverInitData);
    state = SentServerInit;
    return true;
}

bool InboundSession::clientFinish(const QByteArray &frame)
{
    Msg m(frame);
    if (m.num(1) != UKEY_CLIENT_FINISH) return fail("UKEY2: bukan ClientFinish");
    if (!crypto::equalConstTime(crypto::sha512(frame), commitment)) return fail("UKEY2: commitment tidak cocok");
    // ClientFinished.public_key -> GenericPublicKey
    if (!deriveKeys(Msg(Msg(m.bytes(2)).bytes(1)), true)) return false;
    state = GotClientFinish;
    return true;
}

bool InboundSession::offlineFrame(const Msg &frame)
{
    Msg v1 = frame.sub(2);
    bool ok;
    if (commonFrame(v1, ok)) return ok;
    if (v1.num(1) != V1_PAYLOAD_TRANSFER) return true; // bandwidth upgrade etc.: not used on LAN

    Msg pt = v1.sub(4), hdr = pt.sub(2), chunk = pt.sub(3);
    if (hdr.num(2) == PAYLOAD_FILE)
        return fileChunk(hdr.num(1), chunk.num(2), chunk.bytes(3), chunk.num(1) & 1);
    if (hdr.num(2) != PAYLOAD_BYTES) return true;
    qint64 id;
    QByteArray data;
    int r = collectBytes(pt, id, data);
    if (r <= 0) return r == 0;
    if (state == Receiving && id == textPayloadId) {
        textDone(data);
        return false;
    }
    return sharingFrame(Msg(data));
}

bool InboundSession::sharingFrame(const Msg &frame)
{
    Msg v1 = frame.sub(2);
    if (v1.num(1) == SH_CANCEL) return fail("Dibatalkan oleh pengirim");
    switch (state) {
    case SentConnectionResponse:
        if (!v1.has(4)) return fail("PairedKeyEncryption tidak ada");
        sendSharingFrame(Writer().num(1, SH_PAIRED_KEY_RESULT)
                         .bytes(5, Writer().num(1, 3).buf).buf); // status UNABLE
        state = SentPairedKeyResult;
        return true;
    case SentPairedKeyResult:
        if (!v1.has(5)) return fail("PairedKeyResult tidak ada");
        state = GotPairedKeyResult;
        return true;
    case GotPairedKeyResult:
        return v1.has(2) ? introduction(v1.sub(2)) : true;
    default:
        return true;
    }
}

bool InboundSession::introduction(const Msg &intro)
{
    QList<QByteArray> fileMeta = intro.all(1), textMeta = intro.all(2), wifiMeta = intro.all(4);
    QString offer;
    if (!fileMeta.isEmpty() && textMeta.isEmpty()) {
        QStringList names;
        foreach (const QByteArray &raw, fileMeta) {
            Msg fm(raw);
            FileRx f;
            f.path = uniquePath(QString::fromUtf8(fm.bytes(1)));
            f.total = fm.num(4);
            f.got = 0;
            f.file = 0;
            if (f.total < 0) return fail("Ukuran file tidak valid");
            files.insert(fm.num(3), f);
            totalBytes += f.total;
            names << QFileInfo(f.path).fileName();
        }
        offer = QString("%1 file (%2):\n%3").arg(names.size()).arg(sizeText(totalBytes)).arg(names.join("\n"));
    } else if (textMeta.size() == 1) {
        Msg tm(textMeta.first());
        textPayloadId = tm.num(4);
        textKind = tm.num(3) == 2 ? Url : PlainText;
        offer = (textKind == Url ? "Tautan: " : "Teks: ") + QString::fromUtf8(tm.bytes(2));
    } else if (wifiMeta.size() == 1) {
        Msg wm(wifiMeta.first());
        textPayloadId = wm.num(4);
        textKind = Wifi;
        wifiSsid = QString::fromUtf8(wm.bytes(2));
        offer = "Kata sandi Wi-Fi: " + wifiSsid;
    } else {
        sendResponse(STATUS_UNSUPPORTED);
        return fail("Jenis kiriman belum didukung");
    }
    mlog("terima: tawaran -> " + (textKind == NoText ? QString(offer).replace('\n', " | ") : QString("teks/tautan/Wi-Fi")));
    state = WaitingConsent;
    emit consentRequested(remoteName, pin, offer);
    return true;
}

void InboundSession::textDone(const QByteArray &data)
{
    QVariantList items;
    QString summary;
    if (textKind == Wifi) {
        QString pw = QString::fromUtf8(Msg(data).bytes(1)); // WifiCredentials.password
        items << item("wifi", wifiSsid, pw);
        summary = QString("Wi-Fi: %1\nKata sandi: %2").arg(wifiSsid, pw.isEmpty() ? "(terbuka)" : pw);
    } else {
        QString text = QString::fromUtf8(data);
        items << item(textKind == Url ? "url" : "text", text.left(80), text);
        summary = text;
    }
    finish(summary, items);
}

bool InboundSession::fileChunk(qint64 id, qint64 offset, const QByteArray &body, bool last)
{
    if (state != Receiving) return fail("File datang sebelum diterima");
    QMap<qint64, FileRx>::iterator it = files.find(id);
    if (it == files.end()) return fail("ID file tidak dikenal");
    FileRx &f = it.value();
    if (offset != f.got || f.got + body.size() > f.total) return fail("Offset/ukuran file salah");
    if (!body.isEmpty()) {
        if (f.file->write(body) != body.size()) return fail("Gagal menulis file (memori penuh?)");
        f.got += body.size();
        gotBytes += body.size();
        emit progress(gotBytes, totalBytes);
    }
    if (last) {
        f.file->close();
        mlog(QString("terima: selesai %1 (%2)").arg(f.path, sizeText(f.total)));
        doneItems << item("file", QFileInfo(f.path).fileName(), f.path);
        delete f.file;
        files.erase(it);
        if (files.isEmpty()) {
            QStringList names;
            foreach (const QVariant &v, doneItems) names << v.toMap().value("title").toString();
            finish(QString("Tersimpan di %1:\n%2").arg(dir, names.join("\n")), doneItems);
            return false;
        }
    }
    return true;
}

void InboundSession::accept()
{
    if (state != WaitingConsent) return;
    for (QMap<qint64, FileRx>::iterator it = files.begin(); it != files.end(); ++it) {
        it->file = new QFile(it->path);
        if (!it->file->open(QIODevice::WriteOnly)) {
            sendResponse(STATUS_REJECT);
            fail("Tidak bisa membuat file: " + it->path);
            return;
        }
    }
    mlog("terima: diterima pengguna");
    sendResponse(STATUS_ACCEPT);
    state = Receiving;
    emit progress(0, totalBytes);
}

void InboundSession::reject()
{
    if (state != WaitingConsent) return;
    sendResponse(STATUS_REJECT);
    fail("Ditolak");
}

void InboundSession::dropPartial()
{
    foreach (const FileRx &f, files) {
        if (f.file) { f.file->close(); QFile::remove(f.path); }
    }
}

QString InboundSession::uniquePath(const QString &remoteName) const
{
    // The name comes from the peer: keep only the last path component.
    QString name = QFileInfo(remoteName).fileName();
    if (name.isEmpty() || name == "." || name == "..") name = "file";
    QFileInfo fi(name);
    QString base = fi.completeBaseName(), ext = fi.suffix().isEmpty() ? "" : "." + fi.suffix();
    QString path = dir + "/" + name;
    for (int n = 1; QFile::exists(path) || plannedPath(path); ++n)
        path = QString("%1/%2 (%3)%4").arg(dir, base).arg(n).arg(ext);
    return path;
}

// Two files with the same name in one transfer must not share a path.
bool InboundSession::plannedPath(const QString &path) const
{
    foreach (const FileRx &f, files) if (f.path == path) return true;
    return false;
}
