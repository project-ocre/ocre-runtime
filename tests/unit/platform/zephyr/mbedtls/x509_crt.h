/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FAKE_X509_CRT_H
#define FAKE_X509_CRT_H

/* The part of the interface of Mbed TLS that we use */

#define MBEDTLS_X509_BADCERT_EXPIRED	 0x01
#define MBEDTLS_X509_BADCERT_CN_MISMATCH 0x04
#define MBEDTLS_X509_BADCERT_NOT_TRUSTED 0x08
#define MBEDTLS_X509_BADCERT_FUTURE	 0x0200

typedef struct mbedtls_x509_crt mbedtls_x509_crt;

#endif /* FAKE_X509_CRT_H */
