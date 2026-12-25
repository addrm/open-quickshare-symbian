// src/crypto.h on mbedTLS: Symbian's OpenSSL 0.9.8 has no elliptic curves.
#include "crypto.h"

#include <QtGlobal>
#include <string.h>
#include "mbedtls/aes.h"
#include "mbedtls/ecp.h"
#include "mbedtls/md.h"
#include "mbedtls/sha256.h"
#include "mbedtls/sha512.h"

#ifdef Q_OS_SYMBIAN
#include <e32base.h>
#include <random.h>
#else
#include <windows.h> // PC tests only
#include <wincrypt.h>
#endif

extern "C" void mbedtls_platform_zeroize(void *buf, size_t len)
{
    volatile unsigned char *p = static_cast<unsigned char *>(buf);
    while (len--) *p++ = 0;
}

struct ec_key_st {
    mbedtls_ecp_group grp;
    mbedtls_mpi d;
    mbedtls_ecp_point q;
};

namespace crypto {

static const unsigned char *u(const QByteArray &b) { return reinterpret_cast<const unsigned char *>(b.constData()); }
static unsigned char *w(QByteArray &b) { return reinterpret_cast<unsigned char *>(b.data()); }

static bool fill(unsigned char *out, size_t len)
{
#ifdef Q_OS_SYMBIAN
    TPtr8 buf(out, len, len);
    TInt err = KErrNone;
    for (int i = 0; i < 6; ++i) { // KErrNotReady: the pool is not seeded yet
        TRAP(err, TRandom::SecureRandomL(buf));
        if (err != KErrNotReady) break;
        User::After(500000);
    }
    return err == KErrNone;
#else
    static HCRYPTPROV prov = 0;
    if (!prov && !CryptAcquireContext(&prov, 0, 0, PROV_RSA_FULL, CRYPT_VERIFYCONTEXT)) return false;
    return CryptGenRandom(prov, DWORD(len), out);
#endif
}

static int rng(void *, unsigned char *out, size_t len)
{
    return fill(out, len) ? 0 : MBEDTLS_ERR_ECP_RANDOM_FAILED;
}

QByteArray random(int n)
{
    QByteArray b(n, 0);
    if (!fill(w(b), n)) qFatal("no secure random numbers"); // predictable keys are worse than stopping
    return b;
}

QByteArray sha256(const QByteArray &d)
{
    QByteArray o(32, 0);
    mbedtls_sha256_ret(u(d), d.size(), w(o), 0);
    return o;
}

QByteArray sha512(const QByteArray &d)
{
    QByteArray o(64, 0);
    mbedtls_sha512_ret(u(d), d.size(), w(o), 0);
    return o;
}

QByteArray hmacSha256(const QByteArray &key, const QByteArray &d)
{
    QByteArray o(32, 0);
    mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), u(key), key.size(), u(d), d.size(), w(o));
    return o;
}

bool equalConstTime(const QByteArray &a, const QByteArray &b)
{
    if (a.size() != b.size()) return false;
    unsigned char r = 0;
    for (int i = 0; i < a.size(); ++i) r |= a[i] ^ b[i];
    return r == 0;
}

QByteArray hkdf(const QByteArray &salt, const QByteArray &ikm, const QByteArray &info, int len)
{
    QByteArray prk = hmacSha256(salt, ikm), okm, t;
    for (char i = 1; okm.size() < len; ++i) {
        t = hmacSha256(prk, t + info + QByteArray(1, i));
        okm += t;
    }
    return okm.left(len);
}

QByteArray aes256cbc(bool encrypt, const QByteArray &key, const QByteArray &iv, const QByteArray &d)
{
    if (key.size() < 32 || iv.size() != 16) return QByteArray();
    QByteArray in = d, ivCopy = iv;
    if (encrypt) {
        int pad = 16 - d.size() % 16; // PKCS#7
        in.append(QByteArray(pad, char(pad)));
    } else if (d.isEmpty() || d.size() % 16) {
        return QByteArray();
    }
    QByteArray out(in.size(), 0);
    mbedtls_aes_context ctx;
    mbedtls_aes_init(&ctx);
    int rc = encrypt ? mbedtls_aes_setkey_enc(&ctx, u(key), 256) : mbedtls_aes_setkey_dec(&ctx, u(key), 256);
    if (rc == 0)
        rc = mbedtls_aes_crypt_cbc(&ctx, encrypt ? MBEDTLS_AES_ENCRYPT : MBEDTLS_AES_DECRYPT,
                                   in.size(), w(ivCopy), u(in), w(out));
    mbedtls_aes_free(&ctx);
    if (rc != 0) return QByteArray();
    if (!encrypt) {
        int pad = quint8(out[out.size() - 1]);
        if (pad < 1 || pad > 16) return QByteArray();
        for (int i = out.size() - pad; i < out.size(); ++i)
            if (quint8(out[i]) != pad) return QByteArray();
        out.chop(pad);
    }
    return out;
}

static ec_key_st *newKey()
{
    ec_key_st *k = new ec_key_st;
    mbedtls_ecp_group_init(&k->grp);
    mbedtls_mpi_init(&k->d);
    mbedtls_ecp_point_init(&k->q);
    return k;
}

static void freeKey(ec_key_st *k)
{
    if (!k) return;
    mbedtls_ecp_group_free(&k->grp);
    mbedtls_mpi_free(&k->d);
    mbedtls_ecp_point_free(&k->q);
    delete k;
}

P256::P256() : key(newKey())
{
    if (mbedtls_ecp_group_load(&key->grp, MBEDTLS_ECP_DP_SECP256R1) != 0
        || mbedtls_ecp_gen_keypair(&key->grp, &key->d, &key->q, rng, 0) != 0) {
        freeKey(key);
        key = 0;
    }
}

P256::~P256() { freeKey(key); }

QByteArray P256::coord(bool wantX) const
{
    QByteArray o(32, 0);
    mbedtls_mpi_write_binary(wantX ? &key->q.X : &key->q.Y, w(o), 32);
    return o;
}

QByteArray P256::x() const { return coord(true); }
QByteArray P256::y() const { return coord(false); }

static QByteArray ecdh(ec_key_st *k, const QByteArray &px, const QByteArray &py)
{
    QByteArray o(32, 0);
    mbedtls_ecp_point p, r;
    mbedtls_ecp_point_init(&p);
    mbedtls_ecp_point_init(&r);
    // The peer's point must be on the curve, or ECDH leaks our key (invalid-curve attack).
    bool ok = mbedtls_mpi_read_binary(&p.X, u(px), px.size()) == 0
        && mbedtls_mpi_read_binary(&p.Y, u(py), py.size()) == 0
        && mbedtls_mpi_lset(&p.Z, 1) == 0
        && mbedtls_ecp_check_pubkey(&k->grp, &p) == 0
        && mbedtls_ecp_mul(&k->grp, &r, &k->d, &p, rng, 0) == 0
        && mbedtls_mpi_write_binary(&r.X, w(o), 32) == 0;
    mbedtls_ecp_point_free(&p);
    mbedtls_ecp_point_free(&r);
    return ok ? o : QByteArray();
}

QByteArray P256::sharedSecret(const QByteArray &px, const QByteArray &py) const { return ecdh(key, px, py); }

bool selfTest()
{
    // RFC 5869, test case 1
    QByteArray okm = hkdf(QByteArray::fromHex("000102030405060708090a0b0c"),
                          QByteArray(22, 0x0b),
                          QByteArray::fromHex("f0f1f2f3f4f5f6f7f8f9"), 42);
    if (okm.toHex() != "3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865")
        return false;
    // NIST SP 800-38A F.2.5, first block
    QByteArray c = aes256cbc(true, QByteArray::fromHex("603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4"),
                             QByteArray::fromHex("000102030405060708090a0b0c0d0e0f"),
                             QByteArray::fromHex("6bc1bee22e409f96e93d7e117393172a"));
    if (c.left(16).toHex() != "f58c4c04d6e5f1ba779eabfb5f7bfbd6") return false;
    // NIST CAVP ECC CDH P-256, count 0
    ec_key_st *k = newKey();
    bool ok = mbedtls_ecp_group_load(&k->grp, MBEDTLS_ECP_DP_SECP256R1) == 0
        && mbedtls_mpi_read_string(&k->d, 16, "7d7dc5f71eb29ddaf80d6214632eeae03d9058af1fb6d22ed80badb62bc1a534") == 0
        && ecdh(k, QByteArray::fromHex("700c48f77f56584c5cc632ca65640db91b6bacce3a4df6b42ce7cc838833d287"),
                QByteArray::fromHex("db71e509e3fd9b060ddb20ba5c51dcc5948d46fbf640dfe0441782cab85fa4ac")).toHex()
           == "46fc62106420ff012e54a434fbdd2d25ccc5852060561e68040dd7778997bd7b";
    freeKey(k);
    return ok;
}

}
