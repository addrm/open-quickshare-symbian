#include "proto.h"

namespace pb {

static void putVarint(QByteArray &b, quint64 v)
{
    while (v >= 0x80) { b.append(char((v & 0x7F) | 0x80)); v >>= 7; }
    b.append(char(v));
}

static bool getVarint(const QByteArray &b, int &pos, quint64 &out)
{
    out = 0;
    for (int shift = 0; shift < 64 && pos < b.size(); shift += 7) {
        quint8 c = quint8(b[pos++]);
        out |= quint64(c & 0x7F) << shift;
        if (!(c & 0x80)) return true;
    }
    return false;
}

Writer &Writer::num(int field, qint64 v)
{
    putVarint(buf, quint64(field) << 3);
    putVarint(buf, quint64(v));
    return *this;
}

Writer &Writer::bytes(int field, const QByteArray &v)
{
    putVarint(buf, (quint64(field) << 3) | 2);
    putVarint(buf, quint64(v.size()));
    buf.append(v);
    return *this;
}

bool Msg::parse(const QByteArray &in)
{
    int pos = 0;
    while (pos < in.size()) {
        quint64 key, v;
        if (!getVarint(in, pos, key)) return false;
        Field f;
        f.num = 0;
        f.isNum = true;
        switch (key & 7) {
        case 0:
            if (!getVarint(in, pos, f.num)) return false;
            break;
        case 1: pos += 8; break; // fixed64: unused by Quick Share, skip
        case 5: pos += 4; break; // fixed32: same
        case 2:
            if (!getVarint(in, pos, v) || v > quint64(in.size() - pos)) return false;
            f.data = in.mid(pos, int(v));
            f.isNum = false;
            pos += int(v);
            break;
        default:
            return false;
        }
        if (pos > in.size()) return false;
        fields.append(qMakePair(int(key >> 3), f));
    }
    return true;
}

bool Msg::has(int f) const
{
    for (int i = 0; i < fields.size(); ++i)
        if (fields[i].first == f) return true;
    return false;
}

qint64 Msg::num(int f, qint64 def) const
{
    for (int i = fields.size() - 1; i >= 0; --i) // proto2: last one wins
        if (fields[i].first == f && fields[i].second.isNum) return qint64(fields[i].second.num);
    return def;
}

QByteArray Msg::bytes(int f) const
{
    for (int i = fields.size() - 1; i >= 0; --i)
        if (fields[i].first == f && !fields[i].second.isNum) return fields[i].second.data;
    return QByteArray();
}

QList<QByteArray> Msg::all(int f) const
{
    QList<QByteArray> r;
    for (int i = 0; i < fields.size(); ++i)
        if (fields[i].first == f && !fields[i].second.isNum) r.append(fields[i].second.data);
    return r;
}

}
