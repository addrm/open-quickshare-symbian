#ifndef ENGINE_H
#define ENGINE_H

#include <QObject>
#include <QPointer>
#include <QTcpServer>
#include <QStringList>
#include <QHostAddress>
#include <QVariantList>
#include "udp.h"
#include "mdns.h"

class Session;

// Everything of the app that is not on screen: Wi-Fi, discovery, the running transfer, settings and history.
// The Avkon UI (avkonui.cpp) reads the public state after changed() and calls the slots through queued connections.
class Engine : public QObject {
    Q_OBJECT
public:
    enum Phase { Idle, Busy, Consent };

    Engine();
    ~Engine();

    Phase phase;
    QString status;         // first line = headline, the rest = details
    int percent;            // -1 = not known yet
    bool autoAccept;
    QString name, dir;
    QStringList outFiles;
    QString outText;
    QVariantMap last;       // the last received item
    QVariantList history;   // newest first: {kind, title, value, info}
    QVariantList devices() const { return mdns.devices(); }
    QString outgoing() const;   // what will be sent, empty = nothing chosen
    quint16 port() const { return server.serverPort(); }

public slots:
    void connectWifi();
    void accept();
    void reject();
    void cancel();
    void sendTo(const QString &deviceId);
    void addFile(const QString &path);
    void setText(const QString &text);
    void clearOutgoing();
    void clearHistory();
    void takeRequest();
    void rename(const QString &newName);
    void setAutoAccept(bool on);

signals:
    void changed();
    void consentAsked();    // status holds the question; answer with accept() or reject()
    void requestTaken();    // the Send menu chose something

private slots:
    void onOpened(const QHostAddress &ip);
    void onNetFailed(const QString &reason);
    void onNewConnection();
    void onFirstData();
    void onConsent(const QString &from, const QString &pin, const QString &offer);
    void onPinReady(const QString &from, const QString &pin);
    void onProgress(qint64 done, qint64 total);
    void onFinished(const QString &summary, const QVariantList &items);
    void onFailed(const QString &reason);

private:
    void setStatus(const QString &text, Phase phase);
    void attach(Session *s, bool incoming);
    void endSession();
    void advertise();

    Udp udp;
    Mdns mdns;
    QTcpServer server;
    QPointer<Session> session;
    QHostAddress ip;
    QByteArray endpointId, identity;
    QString peer;
    bool incoming;
};

#endif
