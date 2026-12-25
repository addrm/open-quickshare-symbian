#include "mdns.h"
#include "udp.h"
#include "applog.h"

#include <QtEndian>
#include <QPair>

static const char *SERVICE = "_FC9F5ED42C8A._tcp.local";
static const char *GROUP = "224.0.0.251";
static const quint16 PORT = 5353;
enum { T_A = 1, T_PTR = 12, T_TXT = 16, T_SRV = 33, T_ANY = 255 };
static const int LOST_AFTER_MS = 45000; // nine unanswered searches
static const int MAX_DEVICES = 50;

// ---------- wire format ----------

static void put16(QByteArray &b, quint16 v) { b.append(char(v >> 8)).append(char(v)); }
static void put32(QByteArray &b, quint32 v) { put16(b, v >> 16); put16(b, quint16(v)); }

static QByteArray encodeName(const QByteArray &name)
{
    QByteArray o;
    foreach (const QByteArray &label, name.split('.')) o.append(char(label.size())).append(label);
    return o.append(char(0));
}

static void putRecord(QByteArray &b, const QByteArray &name, quint16 type, quint16 cls, quint32 ttl, const QByteArray &data)
{
    b += encodeName(name);
    put16(b, type);
    put16(b, cls);
    put32(b, ttl);
    put16(b, quint16(data.size()));
    b += data;
}

// Bounds-checked reader: every packet on the LAN is untrusted.
class Reader {
public:
    explicit Reader(const QByteArray &d) : ok(true), pos(0), b(d) {}
    bool ok;
    int pos;
    quint16 u16()
    {
        if (pos + 2 > b.size()) { ok = false; return 0; }
        quint16 v = (quint8(b[pos]) << 8) | quint8(b[pos + 1]);
        pos += 2;
        return v;
    }
    quint32 u32() { quint32 h = u16(); return (h << 16) | u16(); }
    QByteArray name()
    {
        QByteArray out;
        int p = pos, jumps = 0;
        bool jumped = false;
        for (;;) {
            if (p >= b.size()) { ok = false; return QByteArray(); }
            int n = quint8(b[p]);
            if ((n & 0xC0) == 0xC0) {
                if (p + 1 >= b.size() || ++jumps > 20) { ok = false; return QByteArray(); }
                if (!jumped) pos = p + 2;
                jumped = true;
                p = ((n & 0x3F) << 8) | quint8(b[p + 1]);
                continue;
            }
            ++p;
            if (n == 0) break;
            if (n > 63 || p + n > b.size() || out.size() > 255) { ok = false; return QByteArray(); }
            if (!out.isEmpty()) out += '.';
            out += b.mid(p, n);
            p += n;
        }
        if (!jumped) pos = p;
        return out;
    }
private:
    const QByteArray b;
};

static bool sameName(const QByteArray &a, const QByteArray &b) { return a.toLower() == b.toLower(); }

// "<instance>.<SERVICE>" -> instance, else empty
static QByteArray instanceOf(const QByteArray &name)
{
    QByteArray suffix = QByteArray(".") + SERVICE;
    if (name.size() <= suffix.size() || !sameName(name.right(suffix.size()), suffix)) return QByteArray();
    return name.left(name.size() - suffix.size());
}

QByteArray Mdns::base64Url(const QByteArray &d)
{
    QByteArray b = d.toBase64();
    b.replace('+', '-').replace('/', '_');
    while (b.endsWith('=')) b.chop(1);
    return b;
}

// TXT "n": type byte | 16 identity bytes | name length | name (base64url, unpadded)
static QString nameFromTxt(const QByteArray &txt)
{
    for (int p = 0; p < txt.size(); ) {
        int n = quint8(txt[p]);
        QByteArray kv = txt.mid(p + 1, n);
        p += 1 + n;
        if (!kv.startsWith("n=")) continue;
        QByteArray b64 = kv.mid(2);
        b64.replace('-', '+').replace('_', '/');
        while (b64.size() % 4) b64.append('=');
        QByteArray ei = QByteArray::fromBase64(b64);
        if (ei.size() <= 17 || ei.size() < 18 + quint8(ei[17])) return QString();
        return QString::fromUtf8(ei.mid(18, quint8(ei[17])));
    }
    return QString();
}

// ---------- advertising ----------

Mdns::Mdns(Udp *u, QObject *parent) : QObject(parent), udp(u), selfPort(0), searches(0)
{
    connect(udp, SIGNAL(datagram(QByteArray, QHostAddress, quint16)),
            this, SLOT(onDatagram(QByteArray, QHostAddress, quint16)));
    connect(&announceTimer, SIGNAL(timeout()), this, SLOT(announce()));
    connect(&searchTimer, SIGNAL(timeout()), this, SLOT(search()));
}

void Mdns::advertise(const QByteArray &instance, const QByteArray &txtN, quint16 port, const QHostAddress &ip)
{
    self = instance;
    selfTxt = "n=" + txtN;
    selfHost = "oqs-" + instance.toHex() + ".local";
    selfPort = port;
    selfIp = ip;
    announce();
    QTimer::singleShot(1000, this, SLOT(announce())); // RFC 6762 8.3: at least twice
    // Repeated because a phone with Wi-Fi power saving misses multicast queries.
    announceTimer.start(30000);
}

void Mdns::stop()
{
    if (selfPort) udp->send(response(0, QByteArray(), false, 0), QHostAddress(GROUP), PORT); // goodbye
    selfPort = 0;
    announceTimer.stop();
    setDiscovering(false);
}

QByteArray Mdns::response(quint16 id, const QByteArray &question, bool legacy, quint32 ttl) const
{
    const quint16 IN = 1, FLUSH = legacy ? 1 : 0x8001; // legacy resolvers do not know the cache-flush bit
    QByteArray b, d, inst = self + "." + SERVICE;
    put16(b, id);
    put16(b, 0x8400); // authoritative answer
    put16(b, question.isEmpty() ? 0 : 1);
    put16(b, 4);
    put32(b, 0);
    b += question;
    putRecord(b, SERVICE, T_PTR, IN, ttl, encodeName(inst));
    put32(d, 0); // priority, weight
    put16(d, selfPort);
    putRecord(b, inst, T_SRV, FLUSH, ttl, d + encodeName(selfHost));
    putRecord(b, inst, T_TXT, FLUSH, ttl, QByteArray(1, char(selfTxt.size())) + selfTxt);
    d.clear();
    put32(d, selfIp.toIPv4Address());
    putRecord(b, selfHost, T_A, FLUSH, ttl, d);
    return b;
}

void Mdns::announce()
{
    if (selfPort) udp->send(response(0, QByteArray(), false, 120), QHostAddress(GROUP), PORT);
}

// ---------- browsing ----------

void Mdns::ask(const QByteArray &name, quint16 type, bool unicastReply)
{
    QByteArray b;
    put32(b, 0);
    put16(b, 1);
    put16(b, 0);
    put32(b, 0);
    b += encodeName(name);
    put16(b, type);
    put16(b, unicastReply ? 0x8001 : 1);
    udp->send(b, QHostAddress(GROUP), PORT);
}

void Mdns::setDiscovering(bool on)
{
    if (on == searchTimer.isActive()) return;
    if (on) {
        searches = 0;
        searchTimer.start(5000);
        search();
    } else {
        searchTimer.stop();
        devs.clear();
        emit devicesChanged();
    }
}

void Mdns::search()
{
    bool lost = false;
    for (QMap<QByteArray, Dev>::iterator it = devs.begin(); it != devs.end(); ) {
        if (it->seen.elapsed() > LOST_AFTER_MS) { it = devs.erase(it); lost = true; } else { it->asked = false; ++it; }
    }
    if (lost) emit devicesChanged();
    ask(SERVICE, T_PTR, searches++ % 2 == 0); // alternate: some networks drop multicast replies, some peers ignore QU
}

QVariantList Mdns::devices() const
{
    QVariantList l;
    for (QMap<QByteArray, Dev>::const_iterator it = devs.begin(); it != devs.end(); ++it) {
        if (!it->port || it->ip.isNull()) continue;
        QVariantMap m;
        m["id"] = QString::fromLatin1(it.key());
        m["name"] = it->name.isEmpty() ? QString("Perangkat tanpa nama") : it->name;
        m["host"] = it->ip.toString();
        m["port"] = it->port;
        l << m;
    }
    return l;
}

void Mdns::onDatagram(const QByteArray &data, const QHostAddress &from, quint16 port)
{
    Reader r(data);
    quint16 id = r.u16(), flags = r.u16(), qd = r.u16();
    int records = r.u16();
    records += r.u16();
    records += r.u16();
    if (!r.ok) return;

    if (!(flags & 0x8000)) { // a query
        if (!selfPort) return;
        QByteArray inst = self + "." + SERVICE;
        for (int i = 0; i < qd; ++i) {
            QByteArray name = r.name();
            quint16 type = r.u16(), cls = r.u16();
            if (!r.ok) return;
            bool any = type == T_ANY;
            if (!((sameName(name, SERVICE) && (any || type == T_PTR))
                  || (sameName(name, inst) && (any || type == T_SRV || type == T_TXT))
                  || (sameName(name, selfHost) && (any || type == T_A)))) continue;
            if (port != PORT) { // legacy resolver: answer it directly, echoing id and question
                QByteArray q = encodeName(name);
                put16(q, type);
                put16(q, cls & 0x7FFF);
                udp->send(response(id, q, true, 10), from, port);
            } else {
                if (cls & 0x8000) udp->send(response(0, QByteArray(), false, 120), from, port);
                announce();
            }
            return;
        }
        return;
    }

    if (!searchTimer.isActive()) return;
    for (int i = 0; i < qd; ++i) { r.name(); r.u32(); }
    typedef QPair<QByteArray, QHostAddress> Host;
    QList<Host> hosts;
    QList<QByteArray> touched;
    bool changed = false;
    for (int i = 0; i < records && r.ok; ++i) {
        QByteArray name = r.name();
        quint16 type = r.u16();
        r.u16(); // class
        quint32 ttl = r.u32();
        int len = r.u16(), end = r.pos + len;
        if (!r.ok || end > data.size()) break;
        QByteArray inst = type == T_PTR && sameName(name, SERVICE) ? instanceOf(r.name()) : instanceOf(name);
        if (type == T_A && len == 4) {
            hosts << Host(name.toLower(), QHostAddress(r.u32()));
        } else if ((type == T_PTR || type == T_SRV || type == T_TXT) && !inst.isEmpty() && inst != self) {
            if (ttl == 0) {
                if (type != T_TXT && devs.remove(inst)) { mlog("mDNS: hilang " + inst); changed = true; }
            } else if (devs.contains(inst) || devs.size() < MAX_DEVICES) {
                if (!devs.contains(inst)) { devs[inst].port = 0; devs[inst].asked = false; mlog("mDNS: ditemukan " + inst); }
                Dev &d = devs[inst];
                d.seen.start();
                if (!touched.contains(inst)) touched << inst;
                if (type == T_SRV) {
                    r.u32(); // priority, weight
                    quint16 p = r.u16();
                    QByteArray target = r.name().toLower();
                    if (r.ok) { changed |= d.port != p; d.port = p; d.target = target; }
                } else if (type == T_TXT) {
                    QString n = nameFromTxt(data.mid(r.pos, len));
                    changed |= n != d.name;
                    d.name = n;
                }
            }
        }
        r.pos = end;
    }
    // A PC may list several addresses (VPN, virtual adapters): prefer the one it answered from.
    for (QMap<QByteArray, Dev>::iterator it = devs.begin(); it != devs.end(); ++it) {
        QHostAddress best;
        foreach (const Host &h, hosts)
            if (h.first == it->target && (best.isNull() || h.second == from)) best = h.second;
        if (best.isNull() || best == it->ip) continue;
        if (it->ip == from) continue; // already the proven one
        it->ip = best;
        changed = true;
        mlog(QString("mDNS: \"%1\" di %2:%3").arg(it->name, best.toString()).arg(it->port));
    }
    foreach (const QByteArray &inst, touched) { // incomplete answer: ask for the missing part
        if (!devs.contains(inst)) continue;
        Dev &d = devs[inst];
        if (d.asked) continue; // once per search round, so two peers can never ping-pong
        d.asked = !d.port || d.ip.isNull();
        if (!d.port) ask(inst + "." + SERVICE, T_ANY, true);
        else if (d.ip.isNull()) ask(d.target, T_A, true);
    }
    if (changed) emit devicesChanged();
}
