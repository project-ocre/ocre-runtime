/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef BASE64_H
#define BASE64_H

#include <stddef.h>
#include <stdint.h>

/** @brief Encode data in base64. Returns a text, to be freed by the caller, or NULL if there is not enough memory */
char *ocre_util_base64_encode(const void *data, size_t size);

/**
 * @brief Decode base64
 *
 * @param text The text, which has to be complete, with its '=' at the end
 * @param size Its size
 * @param[out] decoded_size How many bytes there are
 *
 * @return The data with a zero after it, to be freed by the caller, or NULL if the text is not valid or there is not
 * enough memory
 */
uint8_t *ocre_util_base64_decode(const char *text, size_t size, size_t *decoded_size);

#endif /* BASE64_H */
