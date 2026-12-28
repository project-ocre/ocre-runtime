/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_DIGEST_H
#define OCRE_OCI_DIGEST_H

#include <stdint.h>

/** Bytes of a digest. Only SHA-256 is supported. */
#define OCRE_OCI_DIGEST_SIZE	  32

/** Characters of a digest as text: "sha256:" and 64 hexadecimal digits, without the zero at the end */
#define OCRE_OCI_DIGEST_TEXT_SIZE 71

/**
 * @brief Read a digest
 *
 * @param text "sha256:" and 64 of 0-9 and a-f. Capital letters are not valid.
 * @param digest Where to store its OCRE_OCI_DIGEST_SIZE bytes
 *
 * @return 0 on success, negative if it is not valid
 */
int ocre_oci_digest_parse(const char *text, uint8_t *digest);

#endif /* OCRE_OCI_DIGEST_H */
