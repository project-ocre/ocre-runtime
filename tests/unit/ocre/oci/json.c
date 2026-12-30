/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Reading JSON */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include "oci/json.h"

/* A copy without a zero at its end, so the sanitizer finds a read after it */

static char *document;

void setUp(void)
{
}

void tearDown(void)
{
	free(document);
	document = NULL;
}

static int parse(const char *text, struct ocre_oci_json *object)
{
	const size_t size = strlen(text);

	free(document);
	document = malloc(size ? size : 1);
	TEST_ASSERT_NOT_NULL(document);
	memcpy(document, text, size);

	return ocre_oci_json_parse(document, size, object);
}

static void test_documents(void)
{
	static const char *const valid[] = {"{}", " \r\n\t{ } ", "{\"a\":[1,2.5e3,-1,true,false,null,\"\",{}]}",
					    "{\"a\":\"{\\\"[,\",\"b\\\\\" : { } , \"c\":[[1],[],{\"d\":0}]}"};
	static const char *const invalid[] = {
		"",
		" ",
		"{",
		"}",
		"{}{}",
		"{\"a\"}",
		"{\"a\":}",
		"{\"a\":1,}",
		"{a:1}",
		"[]",
		"1",
		"\"a\"",
		"null",
		"{\"a\":01}",
		"{\"a\":[1 2]}",
		"{\"a\":\"\\x\"}",
		"{\"a\":\"\\ud800\"}",
		"{\"a\":\"\\udc00\"}",
		"{\"a\":\"\\ud800\\u0041\"}",
		"{\"a\":\"\n\"}",
		"{\"a\":\"\xff\"}",
		"{\"a\":\"\xc0\x80\"}",
		"{\"a\":\"\\u12\"}",
		"{\"a\":\"",
		"{\"a\":\"\\",
		"{\"a\":1}x",
		"\xef\xbb\xbf{}",

		/* Without a comma between two values */

		"{\"a\":\"b\"{},\"c\":1}",
		"{\"a\":1{}}",
		"{\"a\":null[]}",
		"{\"a\":{}{}}",
		"{\"a\":{}\"b\":1}",
		"{\"a\":[1[2]]}",
		"{\"a\":[[]1]}",
		"{\"a\":[\"b\"{}]}",
	};
	struct ocre_oci_json object;

	for (size_t i = 0; i < sizeof(valid) / sizeof(valid[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, parse(valid[i], &object), valid[i]);
		TEST_ASSERT_EQUAL_CHAR('{', object.text[0]);
	}

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, parse(invalid[i], &object), invalid[i]);
	}
}

/* The object is the first level */

static void test_levels(void)
{
	struct ocre_oci_json object;
	char text[128];

	for (int arrays = 31; arrays <= 32; arrays++) {
		snprintf(text, sizeof(text), "{\"a\":");
		memset(text + 5, '[', arrays);
		memset(text + 5 + arrays, ']', arrays);
		snprintf(text + 5 + 2 * arrays, sizeof(text) - 5 - 2 * arrays, "}");
		TEST_ASSERT_EQUAL_INT(arrays == 31 ? 0 : -1, parse(text, &object));
	}
}

static void test_values(void)
{
	static const enum ocre_oci_json_type types[] = {
		OCRE_OCI_JSON_STRING, OCRE_OCI_JSON_NUMBER, OCRE_OCI_JSON_OBJECT,
		OCRE_OCI_JSON_ARRAY,  OCRE_OCI_JSON_NULL,   OCRE_OCI_JSON_BOOLEAN,
	};
	struct ocre_oci_json_position position = {0};
	struct ocre_oci_json object;
	struct ocre_oci_json array;
	struct ocre_oci_json key;
	struct ocre_oci_json value;
	size_t count = 0;

	TEST_ASSERT_EQUAL_INT(0, parse("{\"a\" : [ \"x\" , 1 , {\"b\":[1]} , [2] , null , true ] }", &object));
	TEST_ASSERT_TRUE(ocre_oci_json_next(&object, &position, &key, &array));
	TEST_ASSERT_TRUE(ocre_oci_json_is(&key, "a"));
	TEST_ASSERT_FALSE(ocre_oci_json_next(&object, &position, &key, &value));

	position = (struct ocre_oci_json_position){0};

	while (ocre_oci_json_next(&array, &position, &key, &value)) {
		TEST_ASSERT_LESS_THAN_size_t(6, count);
		TEST_ASSERT_EQUAL_INT(types[count++], value.type);
		TEST_ASSERT_EQUAL_size_t(0, key.size);
	}

	TEST_ASSERT_EQUAL_size_t(6, count);

	/* An array has no keys */

	TEST_ASSERT_EQUAL_INT(0, ocre_oci_json_get(&array, "a", &value));
}

static uint64_t get_number(const struct ocre_oci_json *object, const char *key)
{
	struct ocre_oci_json value;
	uint64_t number;

	TEST_ASSERT_EQUAL_INT(1, ocre_oci_json_get(object, key, &value));
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_json_number(&value, &number));

	return number;
}

static void test_get(void)
{
	struct ocre_oci_json object;
	struct ocre_oci_json value;

	TEST_ASSERT_EQUAL_INT(0, parse("{\"size\":1,\"b\":{\"size\":2,\"c\":3},\"siz\":4,\"\\u0063\":5}", &object));
	TEST_ASSERT_EQUAL_UINT64(1, get_number(&object, "size"));
	TEST_ASSERT_EQUAL_UINT64(5, get_number(&object, "c"));
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_json_get(&object, "sizes", &value));

	/* The same key twice, also if one of them is written in another way */

	TEST_ASSERT_EQUAL_INT(0, parse("{\"size\":1,\"size\":1}", &object));
	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_json_get(&object, "size", &value));
	TEST_ASSERT_EQUAL_INT(0, parse("{\"size\":1,\"\\u0073ize\":2}", &object));
	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_json_get(&object, "size", &value));
}

static void test_strings(void)
{
	static const struct {
		const char *json;
		const char *text; /* NULL if it has a zero in it */
	} cases[] = {
		{"", ""},
		{"abc", "abc"},
		{"\\\"\\\\\\/\\b\\f\\n\\r\\t", "\"\\/\b\f\n\r\t"},
		{"\\u0041\\u00e4\\u20AC\\ud83D\\uDe00z", "A\xc3\xa4\xe2\x82\xac\xf0\x9f\x98\x80z"},
		{"\\uffff\\udbff\\udfff\\u07ff\\u0800", "\xef\xbf\xbf\xf4\x8f\xbf\xbf\xdf\xbf\xe0\xa0\x80"},
		{"\xc3\xa4", "\xc3\xa4"},
		{"a\\u0000b", NULL},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		struct ocre_oci_json object;
		struct ocre_oci_json value;
		char json[128];

		snprintf(json, sizeof(json), "{\"a\":\"%s\"}", cases[i].json);
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, parse(json, &object), json);
		TEST_ASSERT_EQUAL_INT(1, ocre_oci_json_get(&object, "a", &value));

		/* Exactly the room that the header asks for */

		char *text = malloc(value.size + 1);

		TEST_ASSERT_NOT_NULL(text);
		TEST_ASSERT_EQUAL_INT(cases[i].text ? 0 : -1, ocre_oci_json_copy(&value, text));

		if (cases[i].text) {
			TEST_ASSERT_EQUAL_STRING(cases[i].text, text);
			TEST_ASSERT_TRUE(ocre_oci_json_is(&value, cases[i].text));
		} else {
			TEST_ASSERT_FALSE(ocre_oci_json_is(&value, "a"));
		}

		TEST_ASSERT_FALSE(ocre_oci_json_is(&value, "abcd"));
		TEST_ASSERT_FALSE(ocre_oci_json_is(&value, "ab"));
		free(text);
	}
}

static void test_numbers(void)
{
	static const struct {
		const char *json;
		int rc;
		uint64_t number;
	} cases[] = {
		{"0", 0, 0},
		{"65536", 0, 65536},
		{"9223372036854775807", 0, INT64_MAX},
		{"9223372036854775808", -1, 0},
		{"18446744073709551616", -1, 0},
		{"99999999999999999999999999", -1, 0},
		{"-1", -1, 0},
		{"1.0", -1, 0},
		{"1e3", -1, 0},
		{"\"1\"", -1, 0},
		{"true", -1, 0},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		struct ocre_oci_json object;
		struct ocre_oci_json value;
		uint64_t number;
		char json[64];

		snprintf(json, sizeof(json), "{\"a\":%s}", cases[i].json);
		TEST_ASSERT_EQUAL_INT(0, parse(json, &object));
		TEST_ASSERT_EQUAL_INT(1, ocre_oci_json_get(&object, "a", &value));
		TEST_ASSERT_EQUAL_INT_MESSAGE(cases[i].rc, ocre_oci_json_number(&value, &number), json);

		if (!cases[i].rc) {
			TEST_ASSERT_EQUAL_UINT64(cases[i].number, number);
		}
	}
}

int main(void)
{
	UNITY_BEGIN();

	RUN_TEST(test_documents);
	RUN_TEST(test_levels);
	RUN_TEST(test_values);
	RUN_TEST(test_get);
	RUN_TEST(test_strings);
	RUN_TEST(test_numbers);

	return UNITY_END();
}
