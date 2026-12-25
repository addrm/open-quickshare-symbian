/* mbedTLS 2.28 cut down to what Quick Share needs. MBEDTLS_ECP_NIST_OPTIM must stay off:
 * GCCE 4.4.1 miscompiles the fast P-256 reduction (seen on a Nokia E6). */
#ifndef MBEDTLS_OQS_H
#define MBEDTLS_OQS_H
#define MBEDTLS_AES_C
#define MBEDTLS_CIPHER_MODE_CBC
#define MBEDTLS_SHA256_C
#define MBEDTLS_SHA512_C
#define MBEDTLS_MD_C
#define MBEDTLS_BIGNUM_C
#define MBEDTLS_ECP_C
#define MBEDTLS_ECP_DP_SECP256R1_ENABLED
#define MBEDTLS_ECP_NO_INTERNAL_RNG       /* we always pass an RNG */
#define MBEDTLS_PLATFORM_ZEROIZE_ALT      /* crypto_mbed.cpp */
#ifndef _WIN32 /* PC tests: the check also wants platform.c there */
#include "mbedtls/check_config.h"
#endif
#endif
