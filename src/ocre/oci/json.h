/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_JSON_H
#define OCRE_OCI_JSON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @file
 * @brief Reading JSON, without any memory of its own. The parser below it is coreJSON, which uses no recursion.
 */

/** The types of JSON */
enum ocre_oci_json_type {
	OCRE_OCI_JSON_STRING,
	OCRE_OCI_JSON_NUMBER,
	OCRE_OCI_JSON_OBJECT,
	OCRE_OCI_JSON_ARRAY,
	OCRE_OCI_JSON_NULL,
	OCRE_OCI_JSON_BOOLEAN,
};

/** A value. It is a part of the document, so this has to stay in memory. */
struct ocre_oci_json {
	enum ocre_oci_json_type type;
	const char *text; /**< As in the document, but a string is without its quotes */
	size_t size;
};

/** Where ocre_oci_json_next() is. Set it to zero before the first call. */
struct ocre_oci_json_position {
	size_t start;
	size_t next;
};

/**
 * @brief Check a document. The other functions are only for values of a document that was checked.
 *
 * @param text The document
 * @param size Its size
 * @param object Where to store the object that contains everything
 *
 * @return 0 on success, negative if it is not valid JSON, is not an object, or has more than 32 levels
 */
int ocre_oci_json_parse(const char *text, size_t size, struct ocre_oci_json *object);

/**
 * @brief Get the next value of an object or an array
 *
 * @param collection The object or the array
 * @param position Changed by each call
 * @param key Where to store the key, which is a string. For an array, it is empty. Can be NULL.
 * @param value Where to store the value
 *
 * @return false if there are no more
 */
bool ocre_oci_json_next(const struct ocre_oci_json *collection, struct ocre_oci_json_position *position,
			struct ocre_oci_json *key, struct ocre_oci_json *value);

/**
 * @brief Get a value of an object by its key
 *
 * @return 1 on success, 0 if there is no such key, negative if the key is there twice. Two programs could then read
 * different values.
 */
int ocre_oci_json_get(const struct ocre_oci_json *object, const char *key, struct ocre_oci_json *value);

/** @brief Compare a string with a text, also if it has escapes */
bool ocre_oci_json_is(const struct ocre_oci_json *string, const char *text);

/**
 * @brief Copy a string without its escapes
 *
 * @param string The string
 * @param text Where to store it, with room for string->size + 1 bytes. It ends with a zero.
 *
 * @return 0 on success, negative if there is a zero in it, which would end the text too early
 */
int ocre_oci_json_copy(const struct ocre_oci_json *string, char *text);

/** @brief Read a number. Returns negative if it is not one from 0 to INT64_MAX, without a fraction or an exponent */
int ocre_oci_json_number(const struct ocre_oci_json *value, uint64_t *number);

#endif /* OCRE_OCI_JSON_H */
