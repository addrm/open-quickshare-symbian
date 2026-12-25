#ifndef CRYPTO_H
#define CRYPTO_H

#include <QByteArray>

struct ec_key_st;

// Thin wrappers over the OpenSSL 1.0.1 that ships with BB10.
namespace crypto {

QByteArray random(int n);
QByteArray sha256(const QByteArray &d);
QByteArray sha512(const QByteArray &d);
QByteArray hmacSha256(const QByteArray &key, const QByteArray &d);
bool equalConstTime(const QByteArray &a, const QByteArray &b);
QByteArray hkdf(const QByteArray &salt, const QByteArray &ikm, const QByteArray &info, int len);
QByteArray aes256cbc(bool encrypt, const QByteArray &key, const QByteArray &iv, const QByteArray &d); // empty on error

// Ephemeral NIST P-256 key for the UKEY2 handshake.
class P256 {
public:
    P256();
    ~P256();
    bool ok() const { return key != 0; }
    QByteArray x() const; // 32 bytes, big-endian
    QByteArray y() const;
    QByteArray sharedSecret(const QByteArray &px, const QByteArray &py) const; // raw ECDH x; empty on error
private:
    QByteArray coord(bool wantX) const;
    ec_key_st *key;
    P256(const P256 &);
    P256 &operator=(const P256 &);
};

// Known-answer checks (RFC 5869 HKDF, AES and ECDH round trips). Run once at startup.
bool selfTest();

}

#endif
