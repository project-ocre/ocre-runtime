/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The proxy that the variables of the environment choose. NuttX and Zephyr use this, and libcurl does the same. */

#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include "fail_alloc.h"

/* The next file has these two functions too. The firmware of the boards already has the ones of the platform. */

#define ocre_platform_downloads_open  proxy_downloads_open
#define ocre_platform_downloads_close proxy_downloads_close

#include "../../../src/platform/common/download.h"
#include "../../../src/platform/common/proxy.h"

void setUp(void)
{
	reason[0] = '\0';
	unsetenv("http_proxy");
	unsetenv("https_proxy");
	unsetenv("no_proxy");
}

void tearDown(void)
{
	fail_alloc_stop();
}

/* host is NULL if there must be no proxy */
static void expect(const char *url, const char *host, const char *port, const char *headers)
{
	struct proxy proxy;

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, find_proxy(&proxy, url), url);
	TEST_ASSERT_EQUAL_STRING_MESSAGE("", reason, url);

	if (host) {
		TEST_ASSERT_EQUAL_STRING_MESSAGE(host, proxy.host, url);
		TEST_ASSERT_EQUAL_STRING_MESSAGE(port, proxy.port, url);
		TEST_ASSERT_EQUAL_STRING_MESSAGE(headers, proxy.headers, url);
	} else {
		TEST_ASSERT_NULL_MESSAGE(proxy.url, url);
		TEST_ASSERT_NULL_MESSAGE(proxy.host, url);
	}

	free_proxy(&proxy);
	TEST_ASSERT_NULL(proxy.url);
}

static void test_no_proxy(void)
{
	expect("http://example.com/a", NULL, NULL, NULL);
	setenv("http_proxy", "", 1);
	expect("http://example.com/a", NULL, NULL, NULL);

	/* These are not valid, and the proxy could take them for something else */

	setenv("http_proxy", "http://one:80", 1);
	expect("http://", NULL, NULL, NULL);
	expect("http:///a", NULL, NULL, NULL);
	expect("http://:80/a", NULL, NULL, NULL);
	expect("http://user@/a", NULL, NULL, NULL);
	expect("http://[]/a", NULL, NULL, NULL);
}

static void test_one_for_each_schema(void)
{
	setenv("http_proxy", "http://one:80", 1);
	expect("HTTP://example.com/a", "one", "80", "");
	expect("https://example.com/a", NULL, NULL, NULL);
	setenv("https_proxy", "http://two:65535/", 1);
	expect("http://example.com/a", "one", "80", "");
	expect("https://example.com/a", "two", "65535", "");
}

static void test_forms(void)
{
	static const struct {
		const char *value;
		const char *url;
		const char *host;
		const char *port;
	} cases[] = {
		{"http://proxy.example:3128", "http://proxy.example:3128", "proxy.example", "3128"},
		{"HTTP://192.0.2.1:1/", "http://192.0.2.1:1", "192.0.2.1", "1"},
		{"proxy:8080", "http://proxy:8080", "proxy", "8080"},
		{"http://[2001:db8::1]:3128", "http://[2001:db8::1]:3128", "2001:db8::1", "3128"},
		{"user@proxy:8080", "http://proxy:8080", "proxy", "8080"},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		struct proxy proxy;

		setenv("http_proxy", cases[i].value, 1);
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, find_proxy(&proxy, "http://x/"), cases[i].value);
		TEST_ASSERT_EQUAL_STRING(cases[i].url, proxy.url);
		TEST_ASSERT_EQUAL_STRING(cases[i].host, proxy.host);
		TEST_ASSERT_EQUAL_STRING(cases[i].port, proxy.port);
		free_proxy(&proxy);
	}
}

static void test_not_valid(void)
{
	static const char *const values[] = {
		"proxy",
		"http://proxy",
		"http://proxy:",
		"http://proxy:80a",
		"http://proxy:123456",
		"http://:80",
		"https://proxy:80",
		"socks5://x:1080",
		"http://proxy:80/path",
		"http://[::1]",
		"http://[::1:80",
		"http://[::1]x:80",
		"http://pro xy:80",
		"http://a?b:80",
		"http://x\r\nY:80",
		"http://",
		"/",
		"http://[]:80",
		"http://user:secret@",
		"http://a:b:80",
	};

	for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
		struct proxy proxy;

		reason[0] = '\0';
		setenv("https_proxy", values[i], 1);
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, find_proxy(&proxy, "https://x/"), values[i]);
		TEST_ASSERT_NULL_MESSAGE(proxy.url, values[i]);
		TEST_ASSERT_EQUAL_STRING_MESSAGE(
			"The proxy in 'https_proxy' is not valid. A valid one is, for example, "
			"http://example.com:3128",
			reason, values[i]);
	}
}

/* The user and the password, as RFC 7617 has them */
static void test_login(void)
{
	static const struct {
		const char *login;
		const char *header;
	} cases[] = {
		{"Aladdin:open%20sesame@", "Proxy-Authorization: Basic QWxhZGRpbjpvcGVuIHNlc2FtZQ==\r\n"},
		{"a:b@", "Proxy-Authorization: Basic YTpi\r\n"},
		{"a:bc@", "Proxy-Authorization: Basic YTpiYw==\r\n"},
		{"a:bcd@", "Proxy-Authorization: Basic YTpiY2Q=\r\n"},
		{"a:%40%3a%2F%7E@", "Proxy-Authorization: Basic YTpAOi9+\r\n"},
		/* This is not an encoded character */
		{"a:%4@", "Proxy-Authorization: Basic YTolNA==\r\n"},
		{"a:%zz%@", "Proxy-Authorization: Basic YTolenol\r\n"},
		{"a:%J1@", "Proxy-Authorization: Basic YTolSjE=\r\n"},
		/* Only the last one ends it */
		{"a:b@c@", "Proxy-Authorization: Basic YTpiQGM=\r\n"},
		{"@", ""},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char value[64];

		snprintf(value, sizeof(value), "http://%sproxy:80", cases[i].login);
		setenv("http_proxy", value, 1);
		expect("http://example.com/", "proxy", "80", cases[i].header);
	}
}

static void test_exceptions(void)
{
	static const struct {
		const char *list;
		const char *url;
		bool excluded;
	} cases[] = {
		{"", "http://example.com/", false},
		{"*", "http://example.com/", true},
		{"example.com", "http://example.com/", true},
		{"EXAMPLE.com", "http://example.COM:81?x", true},
		{"example.com", "http://www.example.com/", true},
		{".example.com", "http://www.example.com/", true},
		{".example.com", "http://example.com/", true},
		{"example.com", "http://anexample.com/", false},
		{"example.com", "http://example.com.net/", false},
		{"www.example.com", "http://example.com/", false},
		{"a, b,,example.com ,c", "http://example.com/", true},
		{"a,b", "http://example.com/", false},
		{"example.com", "http://user:x@example.com/", true},
		{"user", "http://user:x@example.com/", false},
		{"example.com", "http://other/example.com", false},
		{"192.0.2.1", "http://192.0.2.1/", true},
		{"2.1", "http://192.0.2.1/", false},
		{"::1", "http://[::1]:80/", true},
		{"[::1]", "http://[::1]/", true},
		{"1", "http://[::1]/", false},
		{".", "http://example.com/", false},
		{"[", "http://example.com/", false},
	};

	setenv("http_proxy", "proxy:80", 1);

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		setenv("no_proxy", cases[i].list, 1);
		expect(cases[i].url, cases[i].excluded ? NULL : "proxy", "80", "");
	}
}

static void test_no_memory(void)
{
	struct proxy proxy;

	setenv("http_proxy", "proxy:80", 1);
	fail_alloc_start(1);
	TEST_ASSERT_EQUAL_INT(-1, find_proxy(&proxy, "http://x/"));
	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_EQUAL_STRING(ERROR_NO_MEMORY, reason);
	TEST_ASSERT_NULL(proxy.url);
}

int main(void)
{
	/* The other header also has functions for the downloads, which are not for this test */

	(void)download_one;
	(void)too_slow;
	(void)get_server;

	UNITY_BEGIN();
	RUN_TEST(test_no_proxy);
	RUN_TEST(test_one_for_each_schema);
	RUN_TEST(test_forms);
	RUN_TEST(test_not_valid);
	RUN_TEST(test_login);
	RUN_TEST(test_exceptions);
	RUN_TEST(test_no_memory);
	return UNITY_END();
}
