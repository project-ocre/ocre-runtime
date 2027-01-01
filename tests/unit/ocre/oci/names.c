/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The names and the needs of images. The cases are in the directory data. The tests of the script ocre-image, in the
 * Ocre SDK, have the same ones. */

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include "oci/needs.h"
#include "oci/reference.h"
#include "oci/text.h"

#include "fail_alloc.h"
#include "files.h"
#include "oci_fixture.h"

#define LINE_SIZE 1024

void setUp(void)
{
}

void tearDown(void)
{
	fail_alloc_stop();
}

/* Reads a line of a list, and cuts it into its fields. %XX is one byte. Returns how many fields, or 0 at the end. */

static int next_case(const char **text, char line[LINE_SIZE], char *fields[4])
{
	do {
		const size_t len = strcspn(*text, "\n");

		if (!**text) {
			return 0;
		}

		TEST_ASSERT_LESS_THAN_size_t(LINE_SIZE, len);
		memcpy(line, *text, len);
		line[len] = '\0';
		*text += len + ((*text)[len] == '\n');
	} while (line[0] == '#' || line[0] == '\0');

	char *out = line;
	int count = 0;

	fields[count++] = out;

	for (const char *in = line; *in; in++) {
		unsigned int byte;

		if (*in == '\t') {
			TEST_ASSERT_LESS_THAN_INT(4, count);
			*out++ = '\0';
			fields[count++] = out;
		} else if (*in == '%' && sscanf(in + 1, "%2x", &byte) == 1) {
			*out++ = (char)byte;
			in += 2;
		} else {
			*out++ = *in;
		}
	}

	*out = '\0';

	return count;
}

static int parse_need(const char *name, const char *value, struct ocre_oci_need *need)
{
	struct ocre_error error = {0};
	const int rc = ocre_oci_need_parse(name, value, need, &error);

	return check_error(rc, &error);
}

static void describe_need(const struct ocre_oci_need *need, char *text, size_t size)
{
	static const char *const kinds[] = {"mount", "env", "capability", "memory", "ocre"};
	char subject[32];
	char words[LINE_SIZE] = "";

	snprintf(subject, sizeof(subject), "%" PRIu64, need->size);

	for (const char **word = need->words; *word; word++) {
		snprintf(words + strlen(words), sizeof(words) - strlen(words), "%s%s", words[0] ? " " : "", *word);
	}

	snprintf(text, size, "%s|%s|%s|%s|%s|%s", need->kind == OCRE_OCI_NEED_OTHER ? need->key : kinds[need->kind],
		 need->kind == OCRE_OCI_NEED_MEMORY ? subject : need->subject, need->protocol ? need->protocol : "",
		 words, need->optional ? "optional" : "required", need->about ? need->about : "");
}

static void check_need(int rc, const char *const *fields, struct ocre_oci_need *need)
{
	char text[2 * LINE_SIZE];

	if (!strcmp(fields[0], "error")) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, rc, fields[2]);
		return;
	}

	if (!strcmp(fields[0], "none")) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(1, rc, fields[2]);
		return;
	}

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, error_text);
	TEST_ASSERT_EQUAL_STRING(fields[1], need->name);
	TEST_ASSERT_EQUAL_INT_MESSAGE(!strcmp(fields[0], "ok"), need->known, fields[2]);
	describe_need(need, text, sizeof(text));
	TEST_ASSERT_EQUAL_STRING(fields[3], text);
	ocre_oci_need_free(need);
}

static void test_needs(void)
{
	char *cases = read_repository_file("tests/unit/ocre/oci/data/needs.txt", NULL);
	const char *next = cases;
	char line[LINE_SIZE];
	char *fields[4];
	int count = 0;

	for (int n = next_case(&next, line, fields); n; n = next_case(&next, line, fields)) {
		const bool parsed = !strcmp(fields[0], "ok") || !strcmp(fields[0], "newer");
		struct ocre_oci_need need;

		TEST_ASSERT_EQUAL_INT_MESSAGE(parsed ? 4 : 3, n, line);
		check_need(parse_need(fields[1], fields[2], &need), (const char *const *)fields, &need);
		count++;
	}

	free(cases);
	TEST_ASSERT_GREATER_THAN_INT(140, count);
}

static void test_need_messages(void)
{
	static const char *const cases[][2] = {
		{"/dev/led=Pin", "The need 'x' is not valid: 'Pin' is not the name of a protocol"},
		{"/x=topic,ro,wo", "The need 'x' is not valid: it cannot have both 'ro' and 'wo'"},
		{"/x=pin,out,out", "The need 'x' is not valid: 'out' is there twice"},
		{"/../x=null", "The need 'x' is not valid: its path has '..' in it"},
		{"x", "The need 'x' is not valid: it has no '='"},
	};
	struct ocre_oci_need need;

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		TEST_ASSERT_EQUAL_INT(-1, parse_need("x", cases[i][0], &need));
		TEST_ASSERT_EQUAL_STRING(cases[i][1], error_text);
	}

	ASSERT_FAILS("The image has a need with the name 'A'", parse_need("A", "/x=null", &need));

	/* The reason is optional */

	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_need_parse("x", "x", &need, NULL));
}

static void test_need_without_memory(void)
{
	struct ocre_oci_need need;
	struct ocre_error error = {0};

	fail_alloc_start(1);

	const int rc = ocre_oci_need_parse("x", "/x=null", &need, &error);

	TEST_ASSERT_TRUE(fail_alloc_stop());
	ASSERT_FAILS("There is not enough memory", check_error(rc, &error));
}

static int parse_reference(const char *text, struct ocre_oci_reference *reference)
{
	struct ocre_error error = {0};
	const int rc = ocre_oci_reference_parse(text, reference, &error);

	return check_error(rc, &error);
}

static void test_references(void)
{
	char *cases = read_repository_file("tests/unit/ocre/oci/data/references.txt", NULL);
	const char *next = cases;
	char line[LINE_SIZE];
	char *fields[4];
	int count = 0;

	for (int n = next_case(&next, line, fields); n; n = next_case(&next, line, fields)) {
		struct ocre_oci_reference reference;
		char text[LINE_SIZE];

		count++;

		if (!strcmp(fields[0], "error")) {
			TEST_ASSERT_EQUAL_INT_MESSAGE(-1, parse_reference(fields[1], &reference), fields[1]);
			continue;
		}

		TEST_ASSERT_EQUAL_INT_MESSAGE(3, n, line);
		ASSERT_WORKS(parse_reference(fields[1], &reference));
		snprintf(text, sizeof(text), "%s|%s|%s|%s", reference.host ? reference.host : "", reference.path,
			 reference.tag ? reference.tag : "", reference.digest ? reference.digest : "");
		TEST_ASSERT_EQUAL_STRING(fields[2], text);
		ocre_oci_reference_free(&reference);
	}

	free(cases);
	TEST_ASSERT_GREATER_THAN_INT(70, count);
}

static void test_reference_messages(void)
{
	const size_t len = 10000;
	char *text = malloc(len + 1);
	struct ocre_oci_reference reference;

	TEST_ASSERT_NOT_NULL(text);
	TEST_ASSERT_EQUAL_INT(-1, parse_reference("docker.io/hello", &reference));
	TEST_ASSERT_EQUAL_STRING("There is no 'docker.io/hello'. Its name is 'docker.io/library/hello'", error_text);
	ASSERT_FAILS("the tag is not valid", parse_reference("hello:-", &reference));

	/* Refused before it is copied */

	memset(text, 'a', len);
	text[len] = '\0';
	ASSERT_FAILS("at most 456 characters", parse_reference(text, &reference));
	free(text);
}

/* What the file with the settings of the registries can have, and "ocre login" */
static void test_start_of_reference(void)
{
	static const char *const valid[] = {"ghcr.io", "localhost:5000",       "127.0.0.1:1",	"[::1]:5000",
					    "a.b/c",   "registry.a:5/x/y-z.1", "docker.io/hub", "GHCR.io"};
	static const char *const invalid[] = {"",
					      "ghcr",
					      "localhost",
					      "a/b.c",
					      "http://a.b",
					      "a.b/",
					      "/a.b",
					      "a.b//c",
					      "a.b/C",
					      "a.b/c:1",
					      "a.b/../c",
					      "a.b:0",
					      "a.b:x",
					      "a.b c",
					      "a.b\n",
					      "a..b",
					      "a.b@sha256",
					      "\xef\xbb\xbf"
					      "a.b",
					      "a.b/c@sha256:1"};
	char text[300];

	for (size_t i = 0; i < sizeof(valid) / sizeof(valid[0]); i++) {
		TEST_ASSERT_TRUE_MESSAGE(ocre_oci_reference_is_start(valid[i]), valid[i]);
	}

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_FALSE_MESSAGE(ocre_oci_reference_is_start(invalid[i]), invalid[i]);
	}

	/* The longest one, and one more character */

	memset(text, 'a', sizeof(text));
	memcpy(text, "a.b/", 4);
	text[255] = '\0';
	TEST_ASSERT_TRUE(ocre_oci_reference_is_start(text));
	text[255] = 'a';
	text[256] = '\0';
	TEST_ASSERT_FALSE(ocre_oci_reference_is_start(text));
}

static void test_reference_without_memory(void)
{
	struct ocre_oci_reference reference;
	struct ocre_error error = {0};

	fail_alloc_start(1);

	const int rc = ocre_oci_reference_parse("hello", &reference, &error);

	TEST_ASSERT_TRUE(fail_alloc_stop());
	ASSERT_FAILS("There is not enough memory", check_error(rc, &error));
}

static void test_clean_path(void)
{
	static const char *const cases[][2] = {
		{"", ""},     {"/", ""},	{"./", ""},	      {"///", ""},    {"a", "a"},
		{"a/", "a"},  {"./a/b", "a/b"}, {"//a//./b/", "a/b"}, {"...", "..."}, {"a/..b", "a/..b"},
		{".a", ".a"}, {"..", NULL},	{"a/..", NULL},	      {"../a", NULL}, {"/a/../b", NULL},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char *path = strdup(cases[i][0]);

		TEST_ASSERT_NOT_NULL(path);
		TEST_ASSERT_EQUAL_INT_MESSAGE(cases[i][1] ? 0 : -1, ocre_oci_clean_path(path), cases[i][0]);

		if (cases[i][1]) {
			TEST_ASSERT_EQUAL_STRING(cases[i][1], path);
		}

		free(path);
	}
}

static void test_text(void)
{
	static const struct {
		const char *text;
		bool valid;
	} cases[] = {
		{"", true},
		{"a \xc3\xa4 \xe2\x82\xac \xf0\x9f\x98\x80 \xf4\x8f\xbf\xbf", true},
		{"\x1b[2J", false}, /* A terminal would do something */
		{"\x7f", false},
		{"\n", false},
		{"\xc2\x9bJ", false}, /* The same as "\x1b[J", in one character */
		{"\xc2\xa0", true},
		{"\x80", false}, /* Begins in the middle of a character */
		{"\xc3", false}, /* Ends in the middle */
		{"\xc3(", false},
		{"\xc0\xaf", false}, /* A '/' that is longer than necessary */
		{"\xe0\x80\xaf", false},
		{"\xf0\x80\x80\xaf", false},
		{"\xed\xa0\x80", false},     /* Half of a pair */
		{"\xf4\x90\x80\x80", false}, /* Larger than the last character */
		{"\xf8\x88\x80\x80\x80", false},
		{"\xff", false},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(cases[i].valid, ocre_oci_is_text(cases[i].text, strlen(cases[i].text)),
					      cases[i].text);
	}
}

int main(void)
{
	UNITY_BEGIN();

	RUN_TEST(test_needs);
	RUN_TEST(test_need_messages);
	RUN_TEST(test_need_without_memory);
	RUN_TEST(test_references);
	RUN_TEST(test_reference_messages);
	RUN_TEST(test_start_of_reference);
	RUN_TEST(test_reference_without_memory);
	RUN_TEST(test_clean_path);
	RUN_TEST(test_text);

	return UNITY_END();
}
