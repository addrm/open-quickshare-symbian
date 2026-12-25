#include "session.h"
#include "proto.h"
#include "applog.h"

#include <QTcpSocket>
#include <QtEndian>

using pb::Msg;
using pb::Writer;
using namespace wire;

static QString pinFrom(const QByteArray &auth)
{
    int hash = 0, mul = 1;
    for (int i = 0; i < auth.size(); ++i) {
        hash = (hash + int(qint8(auth[i])) * mul) % 9973;
        mul = (mul * 31) % 9973;
    }
    return QString("%1").arg(qAbs(hash), 4, 10, QChar('0'));
}

Session::Session(QTcpSocket *socket, QObject *parent)
    : QObject(parent), sock(socket), done(false), clientSeq(0), serverSeq(0)
{
    lastSent.invalidate(); // Qt 4 leaves a new QElapsedTimer uninitialised
    sock->setParent(this);
    connect(sock, SIGNAL(readyRead()), this, SLOT(onReadyRead()));
    connect(sock, SIGNAL(disconnected()), this, SLOT(onDisconnected()));
}

// ---- helpers ----

QByteArray Session::offline(int type, int field, const QByteArray &body)
{
    Writer v1;
    v1.num(1, type);
    if (field) v1.bytes(field, body);
    return Writer().num(1, 1).bytes(2, v1.buf).buf;
}

// Java BigInteger-style signed big-endian bytes, as the peer expects.
QByteArray Session::signedBE(QByteArray b)
{
    while (b.size() > 1 && b.at(0) == 0) b.remove(0, 1);
    if (quint8(b.at(0)) & 0x80) b.prepend(char(0));
    return b;
}

qint64 Session::randomId()
{
    QByteArray r = crypto::random(8);
    return qFromBigEndian<qint64>(reinterpret_cast<const uchar *>(r.constData())) & Q_INT64_C(0x7FFFFFFFFFFFFFFF);
}

QString Session::sizeText(qint64 b)
{
    if (b >= 1024 * 1024) return QString::number(b / 1048576.0, 'f', 1) + " MB";
    if (b >= 1024) return QString::number(b / 1024.0, 'f', 0) + " KB";
    return QString::number(b) + " B";
}

QVariantMap Session::item(const QString &kind, const QString &title, const QString &value)
{
    QVariantMap m;
    m["kind"] = kind;
    m["title"] = title;
    m["value"] = value;
    return m;
}

// ---- receiving ----

void Session::onReadyRead()
{
    rx += sock->readAll();
    // Quick Share hangs up after 30 s without a frame from us, and sends no keep-alive of its own to answer
    // while it is writing a file. Done here, not on a timer: data keeps arriving for as long as this matters.
    if (!done && lastSent.isValid() && lastSent.elapsed() >= 5000) {
        encryptAndSend(offline(V1_KEEP_ALIVE, 6, Writer().num(1, 0).buf));
        sock->flush();
    }
    while (!done && rx.size() >= 4) {
        quint32 len = qFromBigEndian<quint32>(reinterpret_cast<const uchar *>(rx.constData()));
        if (len == 0 || len > quint32(MAX_FRAME)) { fail("Frame tidak valid"); return; }
        if (quint32(rx.size()) < 4 + len) return;
        QByteArray frame = rx.mid(4, len);
        rx.remove(0, 4 + len);
        if (!handleFrame(frame)) return;
    }
}

void Session::onDisconnected()
{
    if (!done) peerClosed();
}

void Session::peerClosed()
{
    fail("Koneksi terputus");
}

QByteArray Session::publicKeyProto() const
{
    Writer ec;
    ec.bytes(1, signedBE(key.x())).bytes(2, signedBE(key.y()));
    return Writer().num(1, 1).bytes(2, ec.buf).buf; // GenericPublicKey{EC_P256}
}

bool Session::deriveKeys(const Msg &peerKey, bool weAreServer)
{
    Msg ec = peerKey.sub(2);
    QByteArray px = ec.bytes(1), py = ec.bytes(2);
    if (px.size() > 33 || py.size() > 33) return fail("UKEY2: kunci publik rusak");
    QByteArray dhs = key.sharedSecret(px, py);
    if (dhs.isEmpty()) return fail("UKEY2: kunci publik tidak valid");

    QByteArray secret = crypto::sha256(dhs), info = clientInitData + serverInitData;
    QByteArray auth = crypto::hkdf("UKEY2 v1 auth", secret, info, 32);
    QByteArray next = crypto::hkdf("UKEY2 v1 next", secret, info, 32);
    QByteArray salt = QByteArray::fromHex("82AA55A0D397F88346CA1CEE8D3909B95F13FA7DEB1D4AB38376B8256DA85510");
    QByteArray keySalt = QByteArray::fromHex("BF9D2A53C63616D75DB0A7165B91C1EF73E537F2427405FA23610A4BE657642E");
    QByteArray d2dClient = crypto::hkdf(salt, next, "client", 32);
    QByteArray d2dServer = crypto::hkdf(salt, next, "server", 32);
    QByteArray clientKey = crypto::hkdf(keySalt, d2dClient, "ENC:2", 32);
    QByteArray clientHmac = crypto::hkdf(keySalt, d2dClient, "SIG:1", 32);
    QByteArray serverKey = crypto::hkdf(keySalt, d2dServer, "ENC:2", 32);
    QByteArray serverHmac = crypto::hkdf(keySalt, d2dServer, "SIG:1", 32);
    decryptKey = weAreServer ? clientKey : serverKey;
    recvHmacKey = weAreServer ? clientHmac : serverHmac;
    encryptKey = weAreServer ? serverKey : clientKey;
    sendHmacKey = weAreServer ? serverHmac : clientHmac;
    pin = pinFrom(auth);
    mlog("UKEY2 selesai, PIN " + pin);
    return true;
}

bool Session::decrypt(const QByteArray &frame, QByteArray &offlineFrame)
{
    Msg smsg(frame);
    QByteArray hb = smsg.bytes(1);
    if (!smsg.ok || !crypto::equalConstTime(crypto::hmacSha256(recvHmacKey, hb), smsg.bytes(2)))
        return fail("Tanda tangan pesan salah");
    Msg hab(hb);
    QByteArray plain = crypto::aes256cbc(false, decryptKey, hab.sub(1).bytes(5), hab.bytes(2));
    Msg d2d(plain);
    if (plain.isEmpty() || !d2d.ok) return fail("Gagal mendekripsi");
    if (d2d.num(2) != ++clientSeq) return fail("Urutan pesan salah");
    offlineFrame = d2d.bytes(1);
    return true;
}

bool Session::commonFrame(const Msg &v1, bool &ok)
{
    ok = true;
    switch (v1.num(1)) {
    case V1_KEEP_ALIVE:
        if (!v1.sub(6).num(1)) // an answer is not answered, or two apps would do so forever
            encryptAndSend(offline(V1_KEEP_ALIVE, 6, Writer().num(1, 1).buf));
        return true;
    case V1_DISCONNECTION:
        mlog("peer mengirim DISCONNECTION");
        peerClosed();
        ok = false;
        return true;
    default:
        return false;
    }
}

int Session::collectBytes(const Msg &pt, qint64 &id, QByteArray &out)
{
    Msg hdr = pt.sub(2), chunk = pt.sub(3);
    id = hdr.num(1);
    if (hdr.num(3) > MAX_FRAME) { fail("Payload terlalu besar"); return -1; }
    QByteArray &buf = byteBufs[id];
    if (chunk.num(2) != buf.size()) { fail("Offset chunk salah"); return -1; }
    buf += chunk.bytes(3);
    if (!(chunk.num(1) & 1)) return 0;
    out = buf;
    byteBufs.remove(id);
    return 1;
}

// ---- sending ----

void Session::sendFrame(const QByteArray &data)
{
    uchar len[4];
    qToBigEndian<quint32>(quint32(data.size()), len);
    sock->write(reinterpret_cast<const char *>(len), 4);
    sock->write(data);
}

void Session::encryptAndSend(const QByteArray &offlineFrame)
{
    lastSent.start();
    QByteArray d2d = Writer().bytes(1, offlineFrame).num(2, ++serverSeq).buf;
    QByteArray iv = crypto::random(16);
    Writer header;
    header.num(1, 1).num(2, 2).bytes(5, iv)                 // HMAC_SHA256, AES_256_CBC
          .bytes(6, Writer().num(1, 13).num(2, 1).buf);     // GcmMetadata{DEVICE_TO_DEVICE_MESSAGE, v1}
    QByteArray hb = Writer().bytes(1, header.buf).bytes(2, crypto::aes256cbc(true, encryptKey, iv, d2d)).buf;
    sendFrame(Writer().bytes(1, hb).bytes(2, crypto::hmacSha256(sendHmacKey, hb)).buf);
}

// A BYTES payload: one data chunk, then an empty last chunk.
void Session::sendBytes(qint64 id, const QByteArray &data)
{
    QByteArray hdr = Writer().num(1, id).num(2, PAYLOAD_BYTES).num(3, data.size()).num(4, 0).buf;
    QByteArray c1 = Writer().num(1, 0).num(2, 0).bytes(3, data).buf;
    QByteArray c2 = Writer().num(1, 1).num(2, data.size()).bytes(3, QByteArray()).buf;
    encryptAndSend(offline(V1_PAYLOAD_TRANSFER, 4, Writer().num(1, 1).bytes(2, hdr).bytes(3, c1).buf));
    encryptAndSend(offline(V1_PAYLOAD_TRANSFER, 4, Writer().num(1, 1).bytes(2, hdr).bytes(3, c2).buf));
}

void Session::sendSharingFrame(const QByteArray &v1)
{
    sendBytes(randomId(), Writer().num(1, 1).bytes(2, v1).buf);
}

void Session::sendResponse(int status)
{
    sendSharingFrame(Writer().num(1, SH_RESPONSE).bytes(3, Writer().num(1, status).buf).buf);
}

void Session::disconnectPeer()
{
    QByteArray f = offline(V1_DISCONNECTION, 7, QByteArray());
    if (encryptKey.isEmpty()) sendFrame(f); else encryptAndSend(f);
    sock->flush(); // the session is deleted right after: push the bytes out now
    sock->disconnectFromHost();
}

void Session::cancel()
{
    if (done) return;
    mlog("dibatalkan oleh pengguna");
    if (!encryptKey.isEmpty()) {
        sendSharingFrame(Writer().num(1, SH_CANCEL).buf);
        disconnectPeer();
    }
    fail("Dibatalkan");
}

bool Session::fail(const QString &reason)
{
    if (done) return false;
    done = true;
    mlog("transfer GAGAL: " + reason);
    dropPartial();
    sock->flush();
    sock->disconnectFromHost();
    emit failed(reason);
    return false;
}

void Session::finish(const QString &summary, const QVariantList &items)
{
    if (done) return;
    done = true;
    mlog(QString("transfer selesai (%1 item)").arg(items.size())); // no content: summary may hold a Wi-Fi password
    if (sock->state() == QAbstractSocket::ConnectedState) disconnectPeer();
    emit finished(summary, items);
}
