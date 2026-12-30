/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <string.h>

#include <unity.h>

#include <ocre/ipc/address.h>

static struct ocre_ipc_address address;
static struct ocre_error error;

void setUp(void)
{
}

void tearDown(void)
{
	ocre_error_clear(&error);
}

static void check_tcp(const char *text, const char *host, const char *port)
{
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_ipc_address_parse(text, &address, &error), text);
	TEST_ASSERT_NULL_MESSAGE(address.path, text);
	TEST_ASSERT_EQUAL_STRING_MESSAGE(host, address.host, text);
	TEST_ASSERT_EQUAL_STRING_MESSAGE(port, address.port, text);
}

static void check_path(const char *text, const char *path)
{
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_ipc_address_parse(text, &address, &error), text);
	TEST_ASSERT_EQUAL_STRING_MESSAGE(path, address.path, text);
	TEST_ASSERT_FALSE(ocre_ipc_address_is_loopback(&address));
}

static void check_invalid(const char *text, const char *message)
{
	TEST_ASSERT_EQUAL_INT_MESSAGE(-1, ocre_ipc_address_parse(text, &address, &error), text);
	TEST_ASSERT_EQUAL_STRING_MESSAGE(message, error.text, text);
	ocre_error_clear(&error);

	/* Nobody has to be interested in the reason */

	TEST_ASSERT_EQUAL_INT(-1, ocre_ipc_address_parse(text, &address, NULL));
}

static void test_paths(void)
{
	check_path("/run/ocre/ocre.sock", "/run/ocre/ocre.sock");
	check_path("ocre.sock", "ocre.sock");
	check_path("unix:///run/ocre.sock", "/run/ocre.sock");
	check_path("unix://./ocre.sock", "./ocre.sock");

	/* These are only strange names of files */

	check_path("tcp:/a", "tcp:/a");
	check_path("127.0.0.1:7376", "127.0.0.1:7376");
	check_invalid("unix://", "There is no path in the address 'unix://'");
	check_invalid("", "There is no path in the address ''");
	check_invalid("http://a", "Unknown kind of address 'http://a'. Use unix://PATH or tcp://HOST:PORT");
	check_invalid("TCP://a", "Unknown kind of address 'TCP://a'. Use unix://PATH or tcp://HOST:PORT");
}

static void test_tcp(void)
{
	check_tcp("tcp://192.0.2.7:80", "192.0.2.7", "80");
	check_tcp("tcp://192.0.2.7", "192.0.2.7", "7376");
	check_tcp("tcp://device.example:65535", "device.example", "65535");
	check_tcp("tcp://[2001:db8::7]:1", "2001:db8::7", "1");
	check_tcp("tcp://[::]", "::", "7376");
	check_tcp("tcp://[fe80::1%eth0]:0", "fe80::1%eth0", "0");
}

static void test_invalid_tcp(void)
{
	static const char *const hosts[] = {"", ":80", "[]:80", "a/b:80", "/run/ocre.sock"};
	static const char *const ports[] = {
		"a:",	    "a:x",   "a:-1",	"a:+1", "a: 1",	  "a:1 ",	 "a:65536",
		"a:100000", "a:80/", "[::1]80", "[::1", "[::1]:", "[::1]:80:80",
	};
	char text[400];
	char message[500];

	for (size_t i = 0; i < sizeof(hosts) / sizeof(hosts[0]); i++) {
		snprintf(text, sizeof(text), "tcp://%s", hosts[i]);
		snprintf(message, sizeof(message), "Invalid host in '%s'. Use tcp://HOST:PORT", text);
		check_invalid(text, message);
	}

	for (size_t i = 0; i < sizeof(ports) / sizeof(ports[0]); i++) {
		snprintf(text, sizeof(text), "tcp://%s", ports[i]);
		snprintf(message, sizeof(message), "Invalid port in '%s'. Use tcp://HOST:PORT", text);
		check_invalid(text, message);
	}

	check_invalid("tcp://2001:db8::7", "Invalid address 'tcp://2001:db8::7'. Use tcp://[ADDRESS]:PORT for IPv6");

	/* The longest name that fits, and one more */

	memset(text, 'a', sizeof(text));
	memcpy(text, "tcp://", 6);
	text[6 + sizeof(address.host) - 1] = '\0';
	check_tcp(text, text + 6, "7376");
	text[6 + sizeof(address.host) - 1] = 'a';
	text[6 + sizeof(address.host)] = '\0';
	snprintf(message, sizeof(message), "Invalid host in '%s'. Use tcp://HOST:PORT", text);
	check_invalid(text, message);
}

/* Without a key, only these are safe */
static void test_loopback(void)
{
	static const char *const local[] = {"127.0.0.1", "127.0.0.2", "127.255.255.255", "127.10.200.0",
					    "[::1]",	 "localhost", "LocalHost"};
	static const char *const others[] = {"127.0.0.1.example",
					     "127.example.com",
					     "127.0.0.1.",
					     "127.0.0.256",
					     "127.0.0.01",
					     "127.0.0.0001",
					     "127.0.0.1.1",
					     "127.0..1",
					     "127.0.0.",
					     "127.1",
					     "127.",
					     "128.0.0.1",
					     "0.0.0.0",
					     "10.127.0.1",
					     "localhost.example",
					     "localhost.",
					     "[::]",
					     "[::11]",
					     "[::ffff:127.0.0.1]"};
	char text[64];

	for (size_t i = 0; i < sizeof(local) / sizeof(local[0]); i++) {
		snprintf(text, sizeof(text), "tcp://%s:1", local[i]);
		TEST_ASSERT_EQUAL_INT(0, ocre_ipc_address_parse(text, &address, NULL));
		TEST_ASSERT_TRUE_MESSAGE(ocre_ipc_address_is_loopback(&address), local[i]);
	}

	for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
		snprintf(text, sizeof(text), "tcp://%s", others[i]);
		TEST_ASSERT_EQUAL_INT(0, ocre_ipc_address_parse(text, &address, NULL));
		TEST_ASSERT_FALSE_MESSAGE(ocre_ipc_address_is_loopback(&address), others[i]);
	}

	/* The name of a file is not one of a computer */

	TEST_ASSERT_EQUAL_INT(0, ocre_ipc_address_parse("localhost", &address, NULL));
	TEST_ASSERT_FALSE(ocre_ipc_address_is_loopback(&address));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_paths);
	RUN_TEST(test_tcp);
	RUN_TEST(test_invalid_tcp);
	RUN_TEST(test_loopback);
	return UNITY_END();
}
