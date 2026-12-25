#ifndef OUTBOUND_H
#define OUTBOUND_H

#include "session.h"
#include <QStringList>

class QFile;
class QTimer;

// Sends files or one text to a Quick Share receiver (we are the UKEY2 client).
// Port of the LAN path of open-quickshare core_lib/src/hdl/outbound.rs.
class OutboundSession : public Session {
    Q_OBJECT
public:
    OutboundSession(const QString &host, quint16 port, const QString &peerName,
                    const QString &ourName, const QByteArray &endpointId,
                    const QStringList &files, const QString &text, QObject *parent = 0);
    ~OutboundSession();

protected:
    bool handleFrame(const QByteArray &frame);
    void peerClosed();

private slots:
    void startConnect();
    void onConnected();
    void onSocketError();
    void pump();
    void onConfirmTimeout();

private:
    enum State { Connecting, SentClientInit, SentClientFinish, SentPairedKeyEncryption,
                 SentPairedKeyResult, SentIntroduction, Sending, AllSent };
    struct FileTx { qint64 id; QString path; QString name; qint64 total; qint64 sent; QFile *file; };

    bool offlineFrame(const pb::Msg &frame);
    bool sharingFrame(const pb::Msg &frame);
    bool sendIntroduction();

    State state;
    QString ourName;
    QByteArray endpointId, clientFinishData;
    QStringList paths;
    QString text;
    qint64 textId;
    QList<FileTx> files;
    int current;
    qint64 totalBytes, sentBytes;
    QTimer *timer;
    QString host_;
    quint16 port_;
};

#endif
