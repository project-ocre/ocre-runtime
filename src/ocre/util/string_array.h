/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef STRING_ARRAY_H
#define STRING_ARRAY_H

#include <stddef.h>

/**
 * @file
 * @brief Arrays of strings that end with NULL
 */

/**
 * @brief Get the size of a string array, including the NULL at its end
 *
 * @return The number of elements, or 0 if the array is NULL
 */
size_t ocre_util_string_array_size(const char **const array);

/**
 * @brief Copy an array with all its strings
 *
 * @return The copy, to be freed with ocre_util_string_array_free(). NULL on error, and also if the array is NULL.
 */
char **ocre_util_string_array_deep_dup(const char **const src);

/**
 * @brief Add a copy of a string at the end of an array
 *
 * @param array The array, which can move. If it is NULL, this makes a new one.
 * @param text The string
 *
 * @return 0 on success, -1 if there is no memory. Then the array is still valid, without the string.
 */
int ocre_util_string_array_append(char ***array, const char *text);

/**
 * @brief Free an array with all its strings
 *
 * @param array The array. NULL does nothing.
 */
void ocre_util_string_array_free(char **array);

/**
 * @brief Look for a string in an array
 *
 * @param array The array. Can be NULL.
 * @param key The complete string. Can be NULL, which is never found.
 *
 * @return The string in the array, or NULL if it was not found
 */
const char *ocre_util_string_array_lookup(const char **array, const char *key);

#endif /* STRING_ARRAY_H */
