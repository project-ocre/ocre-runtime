/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>

#include "needs.h"
#include "text.h"

#define MAX_NAME_SIZE 32

/* The same list is in the script ocre-image of the Ocre SDK. The tests of both use the same cases. */

static const struct protocol {
	const char *name;
	const char *words; /* Each one ends with a space */
} protocols[] = {
	{"null", ""},
	{"random", ""},
	{"timer", ""},
	{"timerfd", ""},
	{"connection", "ro wo half-close "},
	{"server", "half-close "},
	{"packets", ""},
	{"packet-server", ""},
	{"network", "connect listen udp "},
	{"topic", "ro wo lost "},
	{"topics", "ro wo lost "},
	{"pin", "in out edge "},
	{"registers", "width=1 width=2 width=4 ro "},
	{"file", "ro "},
	{"directory", "ro "},
	{"device", "ro "},
};

static const struct protocol *find_protocol(const char *name)
{
	for (size_t i = 0; i < sizeof(protocols) / sizeof(protocols[0]); i++) {
		if (!strcmp(protocols[i].name, name)) {
			return &protocols[i];
		}
	}

	return NULL;
}

static bool has_word(const struct protocol *protocol, const char *word)
{
	const size_t len = strlen(word);

	for (const char *item = protocol->words; *item; item = strchr(item, ' ') + 1) {
		if (!strncmp(item, word, len) && item[len] == ' ') {
			return true;
		}
	}

	return false;
}

/* Cuts a token at the first of the delimiters, as the option -D does it. Moves text to what follows, or to NULL at the
 * end. */

static char *cut(char **text, const char *delimiters, char *delimiter)
{
	char *token = *text;
	char *in = token;
	char *out = token;

	while (*in && !strchr(delimiters, *in)) {
		if (*in == '\\' && in[1]) {
			in++;
		}

		*out++ = *in++;
	}

	*delimiter = *in;
	*text = *in ? in + 1 : NULL;
	*out = '\0';

	return token;
}

/* Without a digit, returns NULL. Otherwise the end of the number. */

static const char *read_number(const char *text, uint64_t *number)
{
	const char *c = text;

	for (*number = 0; ocre_oci_is_digit(*c); c++) {
		const unsigned int digit = *c - '0';

		if (*number > (UINT64_MAX - digit) / 10) {
			return NULL;
		}

		*number = *number * 10 + digit;
	}

	return c == text ? NULL : c;
}

static bool parse_size(const char *text, uint64_t *size)
{
	static const char units[] = "KMG";
	const char *end = read_number(text, size);
	const char *unit = end && *end ? strchr(units, *end) : NULL;

	if (!end || !*size || (*end && (!unit || end[1]))) {
		return false;
	}

	const unsigned int shift = unit ? 10 * (unit - units + 1) : 0;

	if (*size > UINT64_MAX >> shift) {
		return false;
	}

	*size <<= shift;

	return true;
}

/* Three numbers of up to five digits, without zeros at their start */

static bool is_version(const char *text)
{
	for (int i = 0; i < 3; i++) {
		uint64_t number;
		const char *end = read_number(text, &number);

		if (!end || end - text > 5 || (*text == '0' && end - text > 1) || *end != (i < 2 ? '.' : '\0')) {
			return false;
		}

		text = end + 1;
	}

	return true;
}

/* Names with parts of a-z, 0-9 and '-', and dots between them. A number of the version can follow. */

static bool is_protocol(const char *text)
{
	if (!ocre_oci_is_lower(*text)) {
		return false;
	}

	bool empty = true;

	for (; *text && *text != '/'; text++) {
		if (*text == '.' && empty) {
			return false;
		}

		empty = *text == '.';

		if (!empty && !ocre_oci_is_lower(*text) && !ocre_oci_is_digit(*text) && *text != '-') {
			return false;
		}
	}

	if (empty || !*text) {
		return !empty;
	}

	uint64_t version;
	const char *end = read_number(text + 1, &version);

	return text[1] != '0' && end && !*end && end - text <= 5;
}

/* The first character is one of a-z, the others can also be 0-9 and '-' */

static bool is_word(const char *text, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		if (!ocre_oci_is_lower(text[i]) && (!i || (!ocre_oci_is_digit(text[i]) && text[i] != '-'))) {
			return false;
		}
	}

	return len;
}

static bool is_variable(const char *text)
{
	for (const char *c = text; *c; c++) {
		if (!ocre_oci_is_lower(*c) && !ocre_oci_is_upper(*c) && *c != '_' &&
		    (c == text || !ocre_oci_is_digit(*c))) {
			return false;
		}
	}

	return *text;
}

static bool is_capability(const char *text)
{
	for (const char *c = text; *c; c++) {
		if (!ocre_oci_is_lower(*c) && !ocre_oci_is_digit(*c) && (c == text || !strchr("_.:-", *c))) {
			return false;
		}
	}

	return *text;
}

/* Why a need is not valid: a part of it in quotes, if it is not NULL, and a text */

struct problem {
	const char *part;
	const char *text;
};

static int fail(struct problem *problem, const char *part, const char *text)
{
	*problem = (struct problem){.part = part, .text = text};

	return -1;
}

static int parse_mount(char *path, char *protocol, struct ocre_oci_need *need, struct problem *problem)
{
	if (!is_protocol(protocol)) {
		return fail(problem, protocol, "is not the name of a protocol");
	}

	/* The first '/' stays, and moves in front of the clean path */

	if (ocre_oci_clean_path(path + 1)) {
		return fail(problem, NULL, "its path has '..' in it");
	}

	need->kind = OCRE_OCI_NEED_MOUNT;
	need->subject = path;
	need->protocol = protocol;
	need->known = strchr(protocol, '.') || find_protocol(protocol);

	return 0;
}

static int parse_subject(char *key, char *value, struct ocre_oci_need *need, struct problem *problem)
{
	need->key = key;
	need->subject = value;

	if (key[0] == '/') {
		return parse_mount(key, value, need, problem);
	}

	if (!strcmp(key, "env")) {
		need->kind = OCRE_OCI_NEED_ENV;
		return is_variable(value) ? 0 : fail(problem, value, "is not the name of an environment variable");
	}

	if (!strcmp(key, "capability")) {
		need->kind = OCRE_OCI_NEED_CAPABILITY;
		return is_capability(value) ? 0 : fail(problem, value, "is not the name of a capability");
	}

	if (!strcmp(key, "memory")) {
		need->kind = OCRE_OCI_NEED_MEMORY;
		return parse_size(value, &need->size) ? 0 : fail(problem, value, "is not a size, such as 512K or 2M");
	}

	if (!strcmp(key, "ocre")) {
		need->kind = OCRE_OCI_NEED_OCRE;
		return is_version(value) ? 0 : fail(problem, value, "is not a version of Ocre, such as 0.9.0");
	}

	need->kind = OCRE_OCI_NEED_OTHER;
	need->known = false;

	if (!is_word(key, strlen(key)) || !strcmp(key, "about") || !*value) {
		return fail(problem, NULL,
			    "it has to begin with a path and '=', or with 'env=', 'capability=', 'memory=' or 'ocre='");
	}

	return 0;
}

/* The word without its value is already there */

static bool is_repeated(const struct ocre_oci_need *need, const char *word, size_t len)
{
	for (const char **other = need->words; *other; other++) {
		if (!strncmp(*other, word, len) && ((*other)[len] == '\0' || (*other)[len] == '=')) {
			return true;
		}
	}

	return false;
}

static bool has_both(const struct ocre_oci_need *need, const char *one, const char *other)
{
	bool found_one = false;
	bool found_other = false;

	for (const char **word = need->words; *word; word++) {
		found_one = found_one || !strcmp(*word, one);
		found_other = found_other || !strcmp(*word, other);
	}

	return found_one && found_other;
}

static int parse_words(char *text, struct ocre_oci_need *need, struct problem *problem)
{
	const struct protocol *protocol = need->protocol ? find_protocol(need->protocol) : NULL;
	const bool own = need->protocol && strchr(need->protocol, '.');
	size_t count = 0;

	while (text) {
		char delimiter;
		char *word = cut(&text, "=,", &delimiter);
		const size_t len = strlen(word);
		const bool has_value = delimiter == '=';

		if (has_value) {
			/* Both together again. This is never longer than before. */

			const char *value = cut(&text, ",", &delimiter);

			word[len] = '=';
			memmove(word + len + 1, value, strlen(value) + 1);
		}

		if (!has_value && !strcmp(word, "optional")) {
			if (need->optional) {
				return fail(problem, word, "is there twice");
			}

			need->optional = true;
			continue;
		}

		if (has_value && len == 5 && !memcmp(word, "about", len)) {
			if (need->about) {
				return fail(problem, "about", "is there twice");
			}

			need->about = word + len + 1;
			continue;
		}

		if (!is_word(word, len)) {
			return fail(problem, word, "is not a word for a need");
		}

		if (is_repeated(need, word, len)) {
			return fail(problem, word, "is there twice");
		}

		need->words[count++] = word;

		if (!own && (!protocol || !has_word(protocol, word))) {
			need->known = false;
		}
	}

	if (protocol && has_both(need, "ro", "wo")) {
		return fail(problem, NULL, "it cannot have both 'ro' and 'wo'");
	}

	if (protocol && has_both(need, "in", "out")) {
		return fail(problem, NULL, "it cannot have both 'in' and 'out'");
	}

	return 0;
}

static bool is_name(const char *name)
{
	size_t len = 0;

	for (; name[len]; len++) {
		if (!ocre_oci_is_lower(name[len]) && !ocre_oci_is_digit(name[len]) && name[len] != '-') {
			return false;
		}
	}

	return len && len <= MAX_NAME_SIZE;
}

int ocre_oci_need_parse(const char *name, const char *value, struct ocre_oci_need *need, struct ocre_error *error)
{
	struct problem problem;
	int rc;

	if (!is_name(name)) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The image has a need with the name '%.64s'. A name has 1 to 32 of a-z, 0-9 and '-'",
			       name);
		return -1;
	}

	const size_t size = strlen(value);

	if (!size) {
		return 1;
	}

	if (size > OCRE_OCI_MAX_NEED_SIZE) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The need '%s' is not valid: it is longer than %d bytes", name,
			       OCRE_OCI_MAX_NEED_SIZE);
		return -1;
	}

	/* One block for everything: the array of the words, the name and the value. Each comma can begin a word. */

	size_t words = 1;

	for (const char *c = value; *c; c++) {
		words += *c == ',';
	}

	const size_t words_size = words * sizeof(need->words[0]);
	const size_t name_size = strlen(name) + 1;
	char *block = calloc(1, words_size + name_size + size + 1);

	if (!block) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");
		return -1;
	}

	char *name_copy = block + words_size;
	char *text = name_copy + name_size;

	memcpy(name_copy, name, name_size);
	memcpy(text, value, size);

	*need = (struct ocre_oci_need){.known = true, .name = name_copy, .words = (const char **)block};

	if (!ocre_oci_is_text(value, size)) {
		rc = fail(&problem, NULL, "it has a control character, or is not UTF-8");
	} else {
		char delimiter;
		char *key = cut(&text, "=", &delimiter);

		if (!text) {
			rc = fail(&problem, NULL, "it has no '='");
		} else {
			char *subject = cut(&text, ",", &delimiter);

			rc = parse_subject(key, subject, need, &problem);
			rc = rc ? rc : parse_words(text, need, &problem);
		}
	}

	if (rc) {
		const bool has_part = problem.part;

		ocre_error_set(error, OCRE_ERROR_FAILED, "The need '%s' is not valid: %s%s%s%s", name,
			       has_part ? "'" : "", has_part ? problem.part : "", has_part ? "' " : "", problem.text);
		ocre_oci_need_free(need);
		return -1;
	}

	return 0;
}

void ocre_oci_need_free(struct ocre_oci_need *need)
{
	free(need->words);
	*need = (struct ocre_oci_need){0};
}
