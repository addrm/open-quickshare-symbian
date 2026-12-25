#ifndef SESSION_H
#define SESSION_H

#include <QObject>
#include <QElapsedTimer>
#include <QMap>
#include <QVariantList>
#include "crypto.h"

class QTcpSocket;
namespace pb { class Msg; }

// Frame / enum numbers from open-quickshare's offline_wire_formats.proto and wire_format.proto
namespace wire {
enum { V1_CONNECTION_REQUEST = 1, V1_CONNECTION_RESPONSE = 2, V1_PAYLOAD_TRANSFER = 3,
       V1_KEEP_ALIVE = 5, V1_DISCONNECTION = 6 };
enum { PAYLOAD_BYTES = 1, PAYLOAD_FILE = 2 };
enum { SH_INTRODUCTION = 1, SH_RESPONSE = 2, SH_PAIRED_KEY_ENCRYPTION = 3, SH_PAIRED_KEY_RESULT = 4, SH_CANCEL = 6 };
enum { STATUS_ACCEPT = 1, STATUS_REJECT = 2, STATUS_UNSUPPORTED = 4 };
enum { UKEY_CLIENT_INIT = 2, UKEY_SERVER_INIT = 3, UKEY_CLIENT_FINISH = 4, P256_SHA512 = 100 };
enum { OS_WINDOWS = 3, OS_LINUX = 100 };
static const int MAX_FRAME = 5 * 1024 * 1024; // same cap as open-quickshare
}

// What inbound and outbound Quick Share transfers share: framing, UKEY2 keys,
// the encrypted channel and the sharing-frame helpers.
// A finished transfer reports items: maps {kind: file|text|url|wifi, title, value}.
class Session : public QObject {
    Q_OBJECT
public:
    explicit Session(QTcpSocket *socket, QObject *parent = 0);
    QString peerName() const { return remoteName; }

public slots:
    virtual void accept() {}
    virtual void reject() {}
    void cancel();

signals:
    void consentRequested(const QString &from, const QString &pin, const QString &offer);
    void pinReady(const QString &from, const QString &pin);
    void progress(qint64 done, qint64 total);
    void finished(const QString &summary, const QVariantList &items);
    void failed(const QString &reason);

protected slots:
    void onReadyRead();
    void onDisconnected();

protected:
    virtual bool handleFrame(const QByteArray &frame) = 0;
    virtual void peerClosed();          // socket closed or DISCONNECTION frame
    virtual void dropPartial() {}       // remove half-written files after a failure

    QByteArray publicKeyProto() const;  // our GenericPublicKey
    bool deriveKeys(const pb::Msg &peerKey, bool weAreServer); // peerKey: GenericPublicKey
    bool decrypt(const QByteArray &frame, QByteArray &offlineFrame);
    // Common v1 frames (keep-alive, disconnection). Returns true if it consumed the frame.
    bool commonFrame(const pb::Msg &v1, bool &ok);
    // Accumulate a BYTES payload chunk: -1 error, 0 more to come, 1 complete (into out).
    int collectBytes(const pb::Msg &payloadTransfer, qint64 &id, QByteArray &out);

    void sendFrame(const QByteArray &data);
    void encryptAndSend(const QByteArray &offlineFrame);
    void sendBytes(qint64 id, const QByteArray &data);
    void sendSharingFrame(const QByteArray &v1);
    void sendResponse(int status);
    void disconnectPeer();
    bool fail(const QString &reason);
    void finish(const QString &summary, const QVariantList &items);

    static QByteArray offline(int type, int field, const QByteArray &body);
    static QByteArray signedBE(QByteArray b);
    static qint64 randomId();
    static QString sizeText(qint64 bytes);
    static QVariantMap item(const QString &kind, const QString &title, const QString &value);

    QTcpSocket *sock;
    bool done;
    QString remoteName, pin;
    QByteArray clientInitData, serverInitData;
    crypto::P256 key;

private:
    QByteArray rx;
    QByteArray decryptKey, recvHmacKey, encryptKey, sendHmacKey;
    int clientSeq, serverSeq;
    QElapsedTimer lastSent; // encrypted frames only
    QMap<qint64, QByteArray> byteBufs;
};

#endif
