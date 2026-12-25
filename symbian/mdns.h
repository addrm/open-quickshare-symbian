#ifndef MDNS_H
#define MDNS_H

#include <QObject>
#include <QHostAddress>
#include <QMap>
#include <QTime>
#include <QTimer>
#include <QVariantList>

class Udp;

// Just enough mDNS / DNS-SD for Quick Share: advertise our own service and browse for others.
// (BB10 has a system dns_sd; Symbian has nothing.)
class Mdns : public QObject {
    Q_OBJECT
public:
    explicit Mdns(Udp *udp, QObject *parent = 0);
    // instance: base64url service name; txtN: value of TXT "n"
    void advertise(const QByteArray &instance, const QByteArray &txtN, quint16 port, const QHostAddress &ip);
    void stop();               // says goodbye and forgets all devices
    void setDiscovering(bool on);
    QVariantList devices() const; // maps {id, name, host, port}; only complete ones

    static QByteArray base64Url(const QByteArray &d);

signals:
    void devicesChanged();

public slots:
    void onDatagram(const QByteArray &data, const QHostAddress &from, quint16 port);

private slots:
    void announce();
    void search();

private:
    struct Dev { QString name; QByteArray target; quint16 port; QHostAddress ip; QTime seen; bool asked; };
    QByteArray response(quint16 id, const QByteArray &question, bool legacy, quint32 ttl) const;
    void ask(const QByteArray &name, quint16 type, bool unicastReply);

    Udp *udp;
    QByteArray self, selfTxt, selfHost;
    quint16 selfPort;
    QHostAddress selfIp;
    QTimer announceTimer, searchTimer;
    int searches;
    QMap<QByteArray, Dev> devs; // by instance name
};

#endif
