#ifndef UDP_H
#define UDP_H

#include <QObject>
#include <QByteArray>
#include <QHostAddress>

// Brings the Wi-Fi link up and carries mDNS datagrams (224.0.0.251:5353).
// udp_symbian.cpp: RConnection + RSocket, because Qt 4.7 cannot join a multicast group.
// uji/udp_qt.cpp: QUdpSocket stand-in for the PC tests.
class Udp : public QObject {
    Q_OBJECT
public:
    explicit Udp(QObject *parent = 0);
    ~Udp();
    void open();   // answers with opened() or failed()
    void close();
    void send(const QByteArray &data, const QHostAddress &to, quint16 port);

signals:
    void opened(const QHostAddress &localIp);
    void failed(const QString &reason);
    void datagram(const QByteArray &data, const QHostAddress &from, quint16 port);

private slots:
    void onReadable();

private:
    friend class UdpPrivate;
    class UdpPrivate *d;
};

#endif
