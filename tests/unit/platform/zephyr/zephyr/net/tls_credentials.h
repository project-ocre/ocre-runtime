/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FAKE_TLS_CREDENTIALS_H
#define FAKE_TLS_CREDENTIALS_H

#include <stddef.h>

/* The part of the interface of Zephyr that we use */

typedef int sec_tag_t;

enum tls_credential_type {
	TLS_CREDENTIAL_CA_CERTIFICATE = 1,
};

int tls_credential_add(sec_tag_t tag, enum tls_credential_type type, const void *cred, size_t credlen);
int tls_credential_delete(sec_tag_t tag, enum tls_credential_type type);

#endif /* FAKE_TLS_CREDENTIALS_H */
