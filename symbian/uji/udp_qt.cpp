// PC stand-in for udp_symbian.cpp: no multicast join, so peers answer it as a legacy (unicast) resolver.
#include "udp.h"
#include <QUdpSocket>

class UdpPrivate { public: QUdpSocket s; };

Udp::Udp(QObject *parent) : QObject(parent), d(new UdpPrivate) { connect(&d->s, SIGNAL(readyRead()), this, SLOT(onReadable())); }
Udp::~Udp() { delete d; }
void Udp::open() { d->s.bind(0); emit opened(QHostAddress(QHostAddress::LocalHost)); }
void Udp::close() { d->s.close(); }
void Udp::send(const QByteArray &data, const QHostAddress &to, quint16 port) { d->s.writeDatagram(data, to, port); }
void Udp::onReadable()
{
    while (d->s.hasPendingDatagrams()) {
        QByteArray b(d->s.pendingDatagramSize(), 0);
        QHostAddress from;
        quint16 port;
        d->s.readDatagram(b.data(), b.size(), &from, &port);
        emit datagram(b, from, port);
    }
}
