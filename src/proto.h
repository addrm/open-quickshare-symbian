#ifndef PROTO_H
#define PROTO_H

#include <QByteArray>
#include <QList>
#include <QPair>

// Minimal protobuf (proto2) wire codec: just enough for Quick Share frames.
// Fields are addressed by number; see the .proto files of open-quickshare.
namespace pb {

class Writer {
public:
    Writer &num(int field, qint64 v);                    // int32/int64/enum/bool
    Writer &bytes(int field, const QByteArray &v);       // bytes/string/sub-message
    QByteArray buf;
};

class Msg {
public:
    Msg() : ok(false) {}
    explicit Msg(const QByteArray &in) { ok = parse(in); }
    bool ok;
    bool has(int f) const;
    qint64 num(int f, qint64 def = 0) const;
    QByteArray bytes(int f) const;
    QList<QByteArray> all(int f) const; // repeated length-delimited, in order
    Msg sub(int f) const { return Msg(bytes(f)); }
private:
    bool parse(const QByteArray &in);
    struct Field { quint64 num; QByteArray data; bool isNum; };
    QList<QPair<int, Field> > fields;
};

}

#endif
