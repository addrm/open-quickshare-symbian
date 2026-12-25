#include "udp.h"
#include "applog.h"

#include <QSettings>
#include <e32base.h>
#include <es_sock.h>
#include <in_sock.h>
#include <commdbconnpref.h>
#include <string.h>
#include <sys/socket.h>
#include <net/if.h>

static const TUint KMdnsPort = 5353;
static const TUint32 KMdnsGroup = INET_ADDR(224,0,0,251);

static QHostAddress toQt(TInetAddr a)
{
    if (a.IsV4Mapped()) a.ConvertToV4();
    return a.Family() == KAfInet ? QHostAddress(quint32(a.Address())) : QHostAddress();
}

// First starts the Wi-Fi connection, then keeps one RecvFrom outstanding.
class UdpPrivate : public CActive {
public:
    explicit UdpPrivate(Udp *q) : CActive(EPriorityStandard), q(q), state(Closed), buf(0, 0), savedIap(0)
    {
        CActiveScheduler::Add(this);
        data.resize(9000); // RFC 6762: largest mDNS packet
    }
    ~UdpPrivate() { close(); }

    void open()
    {
        close();
        TInt err = ss.Connect();
        if (err == KErrNone) err = conn.Open(ss);
        if (err != KErrNone) { ss.Close(); report("Layanan jaringan tidak tersedia", err); return; }
        savedIap = QSettings().value("iap", 0).toUInt();
        state = Starting;
        startConnection();
    }

    void close()
    {
        if (state == Closed) return;
        if (state == Starting) conn.Stop(); // CActive::Cancel() waits for the request to complete
        else sock.CancelAll();
        Cancel();
        if (state == Listening) sock.Close();
        conn.Close();
        ss.Close();
        state = Closed;
    }

    void send(const QByteArray &d, const QHostAddress &to, quint16 port)
    {
        if (state != Listening) return;
        TInetAddr a(to.toIPv4Address(), port);
        TRequestStatus s;
        sock.SendTo(TPtrC8(reinterpret_cast<const TUint8 *>(d.constData()), d.size()), a, 0, s);
        User::WaitForRequest(s); // a small datagram: only queued
        if (s.Int() != KErrNone && s.Int() != lastSendError) mlog(QString("mDNS: kirim gagal, kode %1").arg(s.Int()));
        lastSendError = s.Int();
    }

protected:
    void RunL()
    {
        TInt err = iStatus.Int();
        if (state == Starting) {
            if (err != KErrNone) {
                bool retry = savedIap != 0 && err != KErrCancel;
                savedIap = 0;
                if (retry) { startConnection(); return; } // the remembered network is gone: ask
                conn.Close();
                ss.Close();
                state = Closed;
                report(err == KErrCancel ? "Wi-Fi belum dipilih" : "Tidak bisa tersambung ke Wi-Fi", err);
                return;
            }
            listen();
            return;
        }
        if (err != KErrNone) {
            close();
            report("Sambungan Wi-Fi terputus", err);
            return;
        }
        QByteArray d(reinterpret_cast<const char *>(buf.Ptr()), buf.Length());
        QHostAddress ip = toQt(from);
        quint16 port = quint16(from.Port());
        receive(); // before the signal: a slot may close us
        if (!ip.isNull()) emit q->datagram(d, ip, port);
    }
    void DoCancel() { if (state == Listening) sock.CancelRecv(); }

private:
    enum State { Closed, Starting, Listening };

    void startConnection()
    {
        TCommDbConnPref pref;
        pref.SetDirection(ECommDbConnectionDirectionOutgoing);
        pref.SetBearerSet(KCommDbBearerWLAN); // never mobile data
        if (savedIap) pref.SetIapId(savedIap);
        pref.SetDialogPreference(savedIap ? ECommDbDialogPrefDoNotPrompt : ECommDbDialogPrefPrompt);
        conn.Start(pref, iStatus);
        SetActive();
    }

    void listen()
    {
        TUint32 iap = 0;
        if (conn.GetIntSetting(_L("IAP\\Id"), iap) == KErrNone) QSettings().setValue("iap", uint(iap));
        // Qt's TCP sockets are Open C sockets: route them over this connection too.
        TBuf8<IFNAMSIZ> name;
        TInt err = conn.GetDesSetting(_L("IAP\\Name"), name);
        if (err == KErrNone) {
            struct ifreq ifr;
            memset(&ifr, 0, sizeof ifr);
            memcpy(ifr.ifr_name, name.Ptr(), qMin(name.Length(), int(IFNAMSIZ) - 1));
            err = setdefaultif(&ifr) == 0 ? KErrNone : KErrGeneral;
        }
        if (err != KErrNone) mlog(QString("jaringan: setdefaultif gagal, kode %1").arg(err));

        err = sock.Open(ss, KAfInet, KSockDatagram, KProtocolInetUdp, conn);
        if (err != KErrNone) {
            conn.Close();
            ss.Close();
            state = Closed;
            report("Soket UDP gagal", err);
            return;
        }
        state = Listening;
        lastSendError = KErrNone;
        TInt reuse = sock.SetOpt(KSoReuseAddr, KSolInetIp, 1);
        TInetAddr any(KInetAddrAny, KMdnsPort);
        TInt bind = sock.Bind(any);
        if (bind != KErrNone) sock.SetLocalPort(0); // can still search: replies then come unicast
        TInetAddr group(KMdnsGroup, KMdnsPort);
        group.ConvertToV4Mapped();
        TPckgBuf<TIp6Mreq> mreq;
        mreq().iAddr = group.Ip6Address();
        mreq().iInterface = 0;
        TInt join = sock.SetOpt(KSoIp6JoinGroup, KSolInetIp, mreq);
        TInt hops = sock.SetOpt(KSoIp6MulticastHops, KSolInetIp, 255);
        mlog(QString("jaringan: IAP %1, reuse %2, bind 5353 %3, join %4, ttl %5").arg(iap).arg(reuse).arg(bind).arg(join).arg(hops));

        QHostAddress ip = localIp();
        if (ip.isNull()) {
            close();
            report("Alamat IP Wi-Fi tidak ditemukan", KErrNotFound);
            return;
        }
        receive();
        emit q->opened(ip);
    }

    // The source address the stack picks for this connection: connect a throw-away socket, look at its name.
    QHostAddress localIp()
    {
        RSocket s;
        if (s.Open(ss, KAfInet, KSockDatagram, KProtocolInetUdp, conn) != KErrNone) return QHostAddress();
        TInetAddr to(KMdnsGroup, KMdnsPort), me;
        TRequestStatus st;
        s.Connect(to, st);
        User::WaitForRequest(st);
        s.LocalName(me);
        s.Close();
        QHostAddress ip = toQt(me);
        if (!ip.isNull() && ip.toIPv4Address() != 0) return ip;
        mlog(QString("jaringan: LocalName kosong (connect %1), cari di daftar antarmuka").arg(st.Int()));
        TPckgBuf<TSoInetInterfaceInfo> info;
        if (sock.SetOpt(KSoInetEnumInterfaces, KSolInetIfCtrl) != KErrNone) return QHostAddress();
        while (sock.GetOpt(KSoInetNextInterface, KSolInetIfCtrl, info) == KErrNone) {
            TInetAddr a = info().iAddress;
            ip = toQt(a);
            quint32 v = ip.toIPv4Address();
            if (v != 0 && (v >> 24) != 127 && (v >> 16) != 0xA9FE) return ip; // not loopback or link-local
        }
        return QHostAddress();
    }

    void receive()
    {
        buf.Set(reinterpret_cast<TUint8 *>(data.data()), 0, data.size());
        sock.RecvFrom(buf, from, 0, iStatus);
        SetActive();
    }

    void report(const char *what, TInt err) { emit q->failed(QString("%1 (kode %2)").arg(what).arg(err)); }

    Udp *q;
    State state;
    RSocketServ ss;
    RConnection conn;
    RSocket sock;
    QByteArray data;
    TPtr8 buf;
    TInetAddr from;
    TUint savedIap;
    TInt lastSendError;
};

Udp::Udp(QObject *parent) : QObject(parent), d(new UdpPrivate(this)) {}
Udp::~Udp() { delete d; }
void Udp::open() { d->open(); }
void Udp::close() { d->close(); }
void Udp::send(const QByteArray &data, const QHostAddress &to, quint16 port) { d->send(data, to, port); }
void Udp::onReadable() {}
