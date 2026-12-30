/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <string.h>

#include "json.h"
#include "text.h"

/* An application can have its own copy of coreJSON, so its functions get our prefix. Its file stays as it is. */

#define JSON_Validate	 ocre_oci_JSON_Validate
#define JSON_SearchT	 ocre_oci_JSON_SearchT
#define JSON_SearchConst ocre_oci_JSON_SearchConst
#define JSON_Iterate	 ocre_oci_JSON_Iterate

#include "../../core_json/core_json.c"

/* coreJSON accepts a list or an object just after another value, without a comma, as in {"a":"b"{},"c":1}. Then it does
 * not find what comes after it. So check that something is before each value. Everything else in the document is valid.
 */
static bool has_all_commas(const char *text, size_t size)
{
	bool expects_value = true;

	for (size_t i = 0; i < size; i++) {
		if (strchr(" \t\r\n", text[i])) {
			continue;
		}

		if (strchr(",:}]", text[i])) {
			expects_value = text[i] == ',' || text[i] == ':';
			continue;
		}

		if (!expects_value) {
			return false;
		}

		if (text[i] == '"') {
			for (i++; text[i] != '"'; i++) {
				i += text[i] == '\\';
			}
		} else if (text[i] != '{' && text[i] != '[') {
			/* A number, true, false or null */

			while (i + 1 < size && !strchr(" \t\r\n,:}]{[\"", text[i + 1])) {
				i++;
			}
		}

		expects_value = text[i] == '{' || text[i] == '[';
	}

	return true;
}

int ocre_oci_json_parse(const char *text, size_t size, struct ocre_oci_json *object)
{
	if (!size || JSON_Validate(text, size) != JSONSuccess || !has_all_commas(text, size)) {
		return -1;
	}

	while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') {
		text++;
		size--;
	}

	*object = (struct ocre_oci_json){.type = OCRE_OCI_JSON_OBJECT, .text = text, .size = size};

	return *text == '{' ? 0 : -1;
}

static enum ocre_oci_json_type convert_type(JSONTypes_t type)
{
	switch (type) {
		case JSONString:
			return OCRE_OCI_JSON_STRING;
		case JSONNumber:
			return OCRE_OCI_JSON_NUMBER;
		case JSONObject:
			return OCRE_OCI_JSON_OBJECT;
		case JSONArray:
			return OCRE_OCI_JSON_ARRAY;
		case JSONNull:
			return OCRE_OCI_JSON_NULL;
		default:
			return OCRE_OCI_JSON_BOOLEAN;
	}
}

bool ocre_oci_json_next(const struct ocre_oci_json *collection, struct ocre_oci_json_position *position,
			struct ocre_oci_json *key, struct ocre_oci_json *value)
{
	JSONPair_t pair;

	if (JSON_Iterate(collection->text, collection->size, &position->start, &position->next, &pair) != JSONSuccess) {
		return false;
	}

	if (key) {
		*key = (struct ocre_oci_json){
			.type = OCRE_OCI_JSON_STRING,
			.text = pair.key ? pair.key : "",
			.size = pair.keyLength,
		};
	}

	*value = (struct ocre_oci_json){
		.type = convert_type(pair.jsonType),
		.text = pair.value,
		.size = pair.valueLength,
	};

	return true;
}

int ocre_oci_json_get(const struct ocre_oci_json *object, const char *key, struct ocre_oci_json *value)
{
	struct ocre_oci_json_position position = {0};
	struct ocre_oci_json other_key;
	struct ocre_oci_json other_value;
	int found = 0;

	while (ocre_oci_json_next(object, &position, &other_key, &other_value)) {
		if (!ocre_oci_json_is(&other_key, key)) {
			continue;
		}

		if (found) {
			return -1;
		}

		found = 1;
		*value = other_value;
	}

	return found;
}

static unsigned int read_hex(const char *text)
{
	unsigned int number = 0;

	for (int i = 0; i < 4; i++) {
		const char c = text[i];

		number = number << 4 | (unsigned int)(ocre_oci_is_digit(c) ? c - '0' : (c | 0x20) - 'a' + 10);
	}

	return number;
}

/* Writes a character as UTF-8, and returns its size */

static size_t put_utf8(unsigned int c, char *out)
{
	if (c < 0x80) {
		out[0] = (char)c;
		return 1;
	}

	const size_t len = c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;

	for (size_t i = len - 1; i; i--) {
		out[i] = (char)(0x80 | (c & 0x3f));
		c >>= 6;
	}

	out[0] = (char)((0xf00 >> len) | c);

	return len;
}

/* Reads the escape or the byte at text, and writes the bytes that it means. Returns how many, and moves text. The
 * document was checked, so an escape is complete, and the first half of a pair has the second one. */

static size_t read_char(const char **text, char out[4])
{
	static const char escapes[] = "bfnrt";
	static const char meanings[] = "\b\f\n\r\t";
	const char *in = *text;

	if (in[0] != '\\') {
		out[0] = in[0];
		*text = in + 1;
		return 1;
	}

	if (in[1] != 'u') {
		const char *escape = strchr(escapes, in[1]);

		out[0] = escape ? meanings[escape - escapes] : in[1];
		*text = in + 2;
		return 1;
	}

	unsigned int c = read_hex(in + 2);

	in += 6;

	if (c >= 0xd800 && c < 0xdc00) {
		c = 0x10000 + ((c - 0xd800) << 10) + (read_hex(in + 2) - 0xdc00);
		in += 6;
	}

	*text = in;

	return put_utf8(c, out);
}

bool ocre_oci_json_is(const struct ocre_oci_json *string, const char *text)
{
	const char *in = string->text;
	const char *end = in + string->size;
	size_t left = strlen(text);

	while (in < end) {
		char c[4];
		const size_t len = read_char(&in, c);

		if (len > left || memcmp(c, text, len)) {
			return false;
		}

		text += len;
		left -= len;
	}

	return !left;
}

int ocre_oci_json_copy(const struct ocre_oci_json *string, char *text)
{
	const char *in = string->text;
	const char *end = in + string->size;

	while (in < end) {
		char c[4];
		const size_t len = read_char(&in, c);

		if (!c[0]) {
			return -1;
		}

		/* An escape is never shorter than what it means */

		memcpy(text, c, len);
		text += len;
	}

	*text = '\0';

	return 0;
}

int ocre_oci_json_number(const struct ocre_oci_json *value, uint64_t *number)
{
	*number = 0;

	if (value->type != OCRE_OCI_JSON_NUMBER) {
		return -1;
	}

	for (size_t i = 0; i < value->size; i++) {
		const char c = value->text[i];

		if (!ocre_oci_is_digit(c) || *number > (uint64_t)(INT64_MAX - (c - '0')) / 10) {
			return -1;
		}

		*number = *number * 10 + (uint64_t)(c - '0');
	}

	return 0;
}
