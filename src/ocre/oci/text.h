/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_TEXT_H
#define OCRE_OCI_TEXT_H

#include <stdbool.h>
#include <stddef.h>

/**
 * @file
 * @brief Checks of text that somebody else wrote. The functions of <ctype.h> depend on the locale.
 */

/** @brief Check if this is one of 0-9 */
static inline bool ocre_oci_is_digit(char c)
{
	return c >= '0' && c <= '9';
}

/** @brief Check if this is one of a-z */
static inline bool ocre_oci_is_lower(char c)
{
	return c >= 'a' && c <= 'z';
}

/** @brief Check if this is one of A-Z */
static inline bool ocre_oci_is_upper(char c)
{
	return c >= 'A' && c <= 'Z';
}

/** @brief Check if this is UTF-8 without control characters, so it can be shown in a terminal */
bool ocre_oci_is_text(const char *text, size_t size);

/**
 * @brief Remove a '/' at the start and at the end, double '/', and "." from a path
 *
 * @param path The path. It is changed. The root directory becomes an empty string.
 *
 * @return 0 on success, negative if it has "..". Then the content of path is not defined.
 */
int ocre_oci_clean_path(char *path);

/**
 * @brief Cut a token at the first of some delimiters, as the option -D does it
 *
 * @param[in,out] text The text, which is changed. Then what follows, or NULL at the end.
 * @param delimiters The characters that end the token, except after a '\\', which is removed
 * @param[out] delimiter The one that was found, or a zero
 *
 * @return The token
 */
char *ocre_oci_cut(char **text, const char *delimiters, char *delimiter);

#endif /* OCRE_OCI_TEXT_H */
