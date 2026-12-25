#ifndef INBOUND_H
#define INBOUND_H

#include "session.h"
#include <QStringList>

class QFile;

// Receives one Quick Share transfer (we are the UKEY2 server).
// Port of the LAN path of open-quickshare core_lib/src/hdl/inbound.rs.
class InboundSession : public Session {
    Q_OBJECT
public:
    InboundSession(QTcpSocket *socket, const QString &downloadDir, QObject *parent = 0);
    ~InboundSession();

public slots:
    void accept();
    void reject();

protected:
    bool handleFrame(const QByteArray &frame);
    void dropPartial();

private:
    enum State {
        Initial, GotConnectionRequest, SentServerInit, GotClientFinish,
        SentConnectionResponse, SentPairedKeyResult, GotPairedKeyResult,
        WaitingConsent, Receiving
    };
    enum TextKind { NoText, PlainText, Url, Wifi };
    struct FileRx { QString path; qint64 total; qint64 got; QFile *file; };

    bool clientInit(const QByteArray &frame);
    bool clientFinish(const QByteArray &frame);
    bool offlineFrame(const pb::Msg &frame);
    bool sharingFrame(const pb::Msg &frame);
    bool introduction(const pb::Msg &intro);
    bool fileChunk(qint64 id, qint64 offset, const QByteArray &body, bool last);
    void textDone(const QByteArray &data);
    QString uniquePath(const QString &remoteName) const;
    bool plannedPath(const QString &path) const;

    QString dir;
    State state;
    QByteArray commitment;
    QMap<qint64, FileRx> files;
    QVariantList doneItems;
    qint64 textPayloadId;
    TextKind textKind;
    QString wifiSsid;
    qint64 totalBytes, gotBytes;
};

#endif
