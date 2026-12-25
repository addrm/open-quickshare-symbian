#include "outbound.h"
#include "proto.h"
#include "applog.h"

#include <QTcpSocket>
#include <QHostAddress>
#include <QFile>
#include <QFileInfo>
#include <QTimer>
#include <QtEndian>

using pb::Msg;
using pb::Writer;
using namespace wire;

static const qint64 CHUNK = 64 * 1024;          // open-quickshare WIFI_PAYLOAD_CHUNK
static const qint64 MAX_QUEUED = 1024 * 1024;   // keep at most this much unsent in the socket

// FileMetadata.type: UNKNOWN=0 IMAGE=1 VIDEO=2 APP=3 AUDIO=4
static QString mimeFor(const QString &path, int &type)
{
    static const char *map[][3] = {
        {"jpg", "image/jpeg", "1"}, {"jpeg", "image/jpeg", "1"}, {"png", "image/png", "1"},
        {"gif", "image/gif", "1"}, {"bmp", "image/bmp", "1"}, {"webp", "image/webp", "1"},
        {"mp4", "video/mp4", "2"}, {"3gp", "video/3gpp", "2"}, {"mkv", "video/x-matroska", "2"},
        {"avi", "video/x-msvideo", "2"}, {"mov", "video/quicktime", "2"},
        {"mp3", "audio/mpeg", "4"}, {"m4a", "audio/mp4", "4"}, {"aac", "audio/aac", "4"},
        {"ogg", "audio/ogg", "4"}, {"wav", "audio/wav", "4"}, {"amr", "audio/amr", "4"},
        {"apk", "application/vnd.android.package-archive", "3"},
        {"pdf", "application/pdf", "0"}, {"txt", "text/plain", "0"}, {"zip", "application/zip", "0"},
        {"doc", "application/msword", "0"}, {"vcf", "text/x-vcard", "0"},
    };
    QString ext = QFileInfo(path).suffix().toLower();
    for (unsigned i = 0; i < sizeof(map) / sizeof(map[0]); ++i) {
        if (ext == map[i][0]) { type = map[i][2][0] - '0'; return map[i][1]; }
    }
    type = 0;
    return "application/octet-stream";
}

OutboundSession::OutboundSession(const QString &host, quint16 port, const QString &peerName,
                                 const QString &ourName_, const QByteArray &endpointId_,
                                 const QStringList &files_, const QString &text_, QObject *parent)
    : Session(new QTcpSocket, parent), state(Connecting), ourName(ourName_), endpointId(endpointId_),
      paths(files_), text(text_), textId(0), current(0), totalBytes(0), sentBytes(0), timer(new QTimer(this))
{
    remoteName = peerName;
    timer->setSingleShot(true);
    connect(timer, SIGNAL(timeout()), this, SLOT(onConfirmTimeout()));
    connect(sock, SIGNAL(connected()), this, SLOT(onConnected()));
    connect(sock, SIGNAL(error(QAbstractSocket::SocketError)), this, SLOT(onSocketError()));
    connect(sock, SIGNAL(bytesWritten(qint64)), this, SLOT(pump()));
    host_ = host;
    port_ = port;
    // Connect from the event loop: the controller hooks up our signals after construction.
    QTimer::singleShot(0, this, SLOT(startConnect()));
}

void OutboundSession::startConnect()
{
    mlog(QString("kirim: menghubungi \"%1\" di %2:%3").arg(remoteName, host_).arg(port_));
    sock->connectToHost(host_, port_);
    timer->start(10000);
}

OutboundSession::~OutboundSession()
{
    foreach (const FileTx &f, files) delete f.file;
}

void OutboundSession::onSocketError()
{
    if (state == Connecting) fail("Tidak bisa terhubung: " + sock->errorString());
}

void OutboundSession::onConfirmTimeout()
{
    if (state == Connecting) {
        fail("Waktu habis saat menghubungi penerima");
    } else if (state == AllSent) {
        // open-quickshare reports this as a failure too: the data left, but nobody confirmed it.
        disconnectPeer();
        fail("Data terkirim, tapi penerima tidak mengonfirmasi");
    }
}

void OutboundSession::onConnected()
{
    timer->stop();
    if (!key.ok()) { fail("Gagal membuat kunci"); return; }

    // ConnectionRequest: endpoint id, name, endpoint_info, mediums [WIFI_LAN], medium metadata
    QByteArray name = ourName.toUtf8().left(200);
    QByteArray info;
    info.append(char(1 << 1)).append(crypto::random(16)).append(char(name.size())).append(name);
    uchar ip[4];
    qToBigEndian<quint32>(sock->localAddress().toIPv4Address(), ip);
    Writer meta;
    meta.num(1, 1).bytes(3, QByteArray(reinterpret_cast<const char *>(ip), 4)).num(6, -1);
    Writer cr;
    cr.bytes(1, endpointId).bytes(2, name).bytes(6, info).num(5, 5).bytes(7, meta.buf);
    sendFrame(offline(V1_CONNECTION_REQUEST, 2, cr.buf));

    // UKEY2 ClientInit, committing to the ClientFinished we will send
    QByteArray cf = Writer().bytes(1, publicKeyProto()).buf;
    clientFinishData = Writer().num(1, UKEY_CLIENT_FINISH).bytes(2, cf).buf;
    Writer commit;
    commit.num(1, P256_SHA512).bytes(2, crypto::sha512(clientFinishData));
    Writer ci;
    ci.num(1, 1).bytes(2, crypto::random(32)).bytes(3, commit.buf).bytes(4, "AES_256_CBC-HMAC_SHA256");
    clientInitData = Writer().num(1, UKEY_CLIENT_INIT).bytes(2, ci.buf).buf;
    sendFrame(clientInitData);
    state = SentClientInit;
}

bool OutboundSession::handleFrame(const QByteArray &frame)
{
    switch (state) {
    case SentClientInit: {
        Msg m(frame);
        if (m.num(1) != UKEY_SERVER_INIT) return fail("UKEY2: bukan ServerInit");
        Msg si(m.bytes(2));
        if (si.num(1) != 1 || si.bytes(2).size() != 32 || si.num(3) != P256_SHA512)
            return fail("UKEY2: ServerInit tidak didukung");
        serverInitData = frame;
        if (!deriveKeys(Msg(si.bytes(4)), false)) return false;
        emit pinReady(remoteName, pin);
        sendFrame(clientFinishData);
        // Our ConnectionResponse: ACCEPT, os_info WINDOWS (what open-quickshare sends when sending)
        sendFrame(offline(V1_CONNECTION_RESPONSE, 3,
                          Writer().num(3, 1).bytes(4, Writer().num(1, OS_WINDOWS).buf).buf));
        state = SentClientFinish;
        return true;
    }
    case SentClientFinish: {
        Msg v1 = Msg(frame).sub(2);
        if (v1.num(1) != V1_CONNECTION_RESPONSE) return fail("Respons koneksi tidak terduga");
        if (v1.sub(3).num(3) != 1) return fail("Koneksi ditolak penerima");
        Writer pke;
        pke.bytes(2, crypto::random(6)).bytes(1, crypto::random(72));
        sendSharingFrame(Writer().num(1, SH_PAIRED_KEY_ENCRYPTION).bytes(4, pke.buf).buf);
        state = SentPairedKeyEncryption;
        return true;
    }
    case Connecting:
        return fail("Data datang sebelum terhubung");
    default: {
        QByteArray of;
        return decrypt(frame, of) && offlineFrame(Msg(of));
    }
    }
}

bool OutboundSession::offlineFrame(const Msg &frame)
{
    Msg v1 = frame.sub(2);
    bool ok;
    if (commonFrame(v1, ok)) return ok;
    if (v1.num(1) != V1_PAYLOAD_TRANSFER || v1.sub(4).sub(2).num(2) != PAYLOAD_BYTES) return true;
    qint64 id;
    QByteArray data;
    int r = collectBytes(v1.sub(4), id, data);
    if (r <= 0) return r == 0;
    return sharingFrame(Msg(data));
}

bool OutboundSession::sharingFrame(const Msg &frame)
{
    Msg v1 = frame.sub(2);
    if (v1.num(1) == SH_CANCEL) return fail("Dibatalkan oleh penerima");
    switch (state) {
    case SentPairedKeyEncryption:
        if (!v1.has(4)) return fail("PairedKeyEncryption tidak ada");
        sendSharingFrame(Writer().num(1, SH_PAIRED_KEY_RESULT)
                         .bytes(5, Writer().num(1, 3).buf).buf); // status UNABLE
        state = SentPairedKeyResult;
        return true;
    case SentPairedKeyResult:
        if (!v1.has(5)) return fail("PairedKeyResult tidak ada");
        return sendIntroduction();
    case SentIntroduction: {
        if (v1.num(1) != SH_RESPONSE) return true;
        int status = int(v1.sub(3).num(1));
        if (status != STATUS_ACCEPT)
            return fail(status == 3 ? "Memori penerima penuh" : "Ditolak oleh penerima");
        mlog("kirim: penerima menyetujui");
        if (!text.isEmpty()) {
            sendBytes(textId, text.toUtf8());
            state = AllSent;
            timer->start(15000);
            return true;
        }
        state = Sending;
        emit progress(0, totalBytes);
        pump();
        return true;
    }
    default:
        return true;
    }
}

bool OutboundSession::sendIntroduction()
{
    Writer intro;
    if (!text.isEmpty()) {
        bool url = text.startsWith("http://") || text.startsWith("https://");
        textId = randomId();
        QByteArray t = text.toUtf8();
        Writer tm;
        tm.bytes(2, text.left(100).toUtf8()).num(3, url ? 2 : 1).num(4, textId).num(5, t.size()).num(6, randomId());
        intro.bytes(2, tm.buf);
    } else {
        foreach (const QString &p, paths) {
            FileTx f;
            f.path = p;
            f.name = QFileInfo(p).fileName();
            f.file = new QFile(p);
            if (!f.file->open(QIODevice::ReadOnly)) {
                delete f.file;
                return fail("Tidak bisa membuka " + f.name);
            }
            f.total = f.file->size();
            f.sent = 0;
            f.id = randomId();
            files << f;
            totalBytes += f.total;
            int type;
            QString mime = mimeFor(p, type);
            Writer fm;
            fm.bytes(1, f.name.toUtf8()).num(2, type).num(3, f.id).num(4, f.total)
              .bytes(5, mime.toUtf8()).num(6, randomId());
            intro.bytes(1, fm.buf);
        }
        if (files.isEmpty()) return fail("Tidak ada file untuk dikirim");
    }
    sendSharingFrame(Writer().num(1, SH_INTRODUCTION).bytes(2, intro.buf).buf);
    sendResponse(STATUS_ACCEPT); // the sender's own accept, as open-quickshare does
    mlog(QString("kirim: tawaran terkirim (%1 file, %2), menunggu persetujuan")
         .arg(files.size()).arg(sizeText(totalBytes)));
    state = SentIntroduction;
    return true;
}

void OutboundSession::pump()
{
    if (done || state != Sending) return;
    while (current < files.size() && sock->bytesToWrite() < MAX_QUEUED) {
        FileTx &f = files[current];
        Writer hdr;
        hdr.num(1, f.id).num(2, PAYLOAD_FILE).num(3, f.total).num(4, 0).bytes(5, f.name.toUtf8()).bytes(6, QByteArray());
        if (f.sent < f.total) {
            QByteArray body = f.file->read(qMin(CHUNK, f.total - f.sent));
            if (body.isEmpty()) { fail("Gagal membaca " + f.name); return; }
            Writer chunk;
            chunk.num(1, 0).num(2, f.sent).bytes(3, body).num(4, f.sent / CHUNK);
            encryptAndSend(offline(V1_PAYLOAD_TRANSFER, 4, Writer().num(1, 1).bytes(2, hdr.buf).bytes(3, chunk.buf).buf));
            f.sent += body.size();
            sentBytes += body.size();
            emit progress(sentBytes, totalBytes);
        }
        if (f.sent >= f.total) {
            Writer last;
            last.num(1, 1).num(2, f.total).bytes(3, QByteArray()).num(4, (f.total + CHUNK - 1) / CHUNK);
            encryptAndSend(offline(V1_PAYLOAD_TRANSFER, 4, Writer().num(1, 1).bytes(2, hdr.buf).bytes(3, last.buf).buf));
            f.file->close();
            mlog(QString("kirim: selesai %1 (%2)").arg(f.name, sizeText(f.total)));
            ++current;
        }
    }
    if (current >= files.size()) {
        state = AllSent;
        timer->start(15000); // wait for the receiver to close the connection
    }
}

void OutboundSession::peerClosed()
{
    if (state != AllSent) { fail("Penerima memutus koneksi"); return; }
    timer->stop();
    QVariantList items;
    QString summary;
    if (!text.isEmpty()) {
        bool url = text.startsWith("http://") || text.startsWith("https://");
        items << item(url ? "url" : "text", text.left(80), text);
        summary = "Teks terkirim ke " + remoteName;
    } else {
        QStringList names;
        foreach (const FileTx &f, files) { items << item("file", f.name, f.path); names << f.name; }
        summary = QString("Terkirim ke %1:\n%2").arg(remoteName, names.join("\n"));
    }
    finish(summary, items);
}
