/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <ocre/error.h>
#include <ocre/vfs.h>

#include <unity.h>

#include "../../../../src/ocre/oci/needs.h"
#include "../../../../src/ocre/oci/requirements.h"
#include "../../../../src/common/version.h"
#include "fail_alloc.h"

#define LIST(...) ((const char *const[]){__VA_ARGS__, NULL})

static struct ocre_oci_given given;
static struct ocre_oci_requirements requirements;
static struct ocre_error error;

void setUp(void)
{
	given = (struct ocre_oci_given){.image = "ghcr.io/user/hello:1.0"};
	error = (struct ocre_error){0};
	requirements = (struct ocre_oci_requirements){0};
}

static int check(const char *const *needs)
{
	ocre_oci_requirements_clear(&requirements);
	ocre_error_clear(&error);

	return ocre_oci_requirements_check(needs, &given, &requirements, &error);
}

void tearDown(void)
{
	ocre_oci_requirements_clear(&requirements);
	ocre_error_clear(&error);
}

static void assert_list(const char *const *expected, char **list)
{
	size_t i = 0;

	for (; expected[i]; i++) {
		TEST_ASSERT_NOT_NULL(list);
		TEST_ASSERT_EQUAL_STRING(expected[i], list[i]);
	}

	TEST_ASSERT_TRUE(!list || !list[i]);
}

#define NONE ((const char *const[]){NULL})

/* Nothing is missing, and there is nothing to tell */
#define ASSERT_FINE(...)                                                                                               \
	do {                                                                                                           \
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, check(LIST(__VA_ARGS__)), error.text);                                \
		assert_list(NONE, requirements.devices);                                                               \
		assert_list(NONE, requirements.warnings);                                                              \
	} while (0)

#define ASSERT_MISSING(expected, ...)                                                                                  \
	do {                                                                                                           \
		TEST_ASSERT_EQUAL_INT(-1, check(LIST(__VA_ARGS__)));                                                   \
		TEST_ASSERT_EQUAL_STRING(expected, error.text);                                                        \
	} while (0)

#define MORE "The image needs more than what was given.\n"

/* The examples of docs/using/Images.md */

static void test_message(void)
{
	ASSERT_MISSING(MORE "  server   /dev/server   connection   Where to send the values\n"
			    "Optional:\n"
			    "  led      /dev/led      pin,out\n"
			    "For example:\n"
			    "  ocre run -D /dev/server=tcp_client,dst=HOST,port=PORT ghcr.io/user/hello:1.0",
		       "server=/dev/server=connection,about=Where to send the values", "led=/dev/led=pin,out,optional");
}

static void test_same_protocol(void)
{
	ASSERT_MISSING(MORE "  log        /dev/log        connection   Server for the log\n"
			    "  upstream   /dev/upstream   connection   Server for the values\n"
			    "For example:\n"
			    "  ocre run -D /dev/log=tcp_client,dst=HOST,port=PORT -D "
			    "/dev/upstream=tcp_client,dst=HOST,port=PORT ghcr.io/user/hello:1.0",
		       "log=/dev/log=connection,about=Server for the log",
		       "upstream=/dev/upstream=connection,about=Server for the values");

	/* Only the one that is missing */

	given.devices = LIST("/dev/log=stream,name=log");
	ASSERT_MISSING(MORE "  upstream   /dev/upstream   connection   Server for the values\n"
			    "For example:\n"
			    "  ocre run -D /dev/upstream=tcp_client,dst=HOST,port=PORT ghcr.io/user/hello:1.0",
		       "log=/dev/log=connection,about=Server for the log",
		       "upstream=/dev/upstream=connection,about=Server for the values");
}

static void test_nothing(void)
{
	TEST_ASSERT_EQUAL_INT(0, check(NULL));
	ASSERT_FINE(NULL);
}

static void test_others(void)
{
	ASSERT_MISSING(MORE "  token     TOKEN        env          Key of the service\n"
			    "  sockets   networking   capability\n"
			    "For example:\n"
			    "  ocre run -e TOKEN=VALUE -k networking ghcr.io/user/hello:1.0",
		       "token=env=TOKEN,about=Key of the service", "sockets=capability=networking");

	given.environment = LIST("TOKENS=1", "TOKE=1", "TOKEN");
	given.capabilities = LIST("networking");
	ASSERT_MISSING(MORE "  token   TOKEN   env\n"
			    "For example:\n"
			    "  ocre run -e TOKEN=VALUE ghcr.io/user/hello:1.0",
		       "token=env=TOKEN", "sockets=capability=networking");

	/* It can be empty */

	given.environment = LIST("TOKEN=");
	ASSERT_FINE("token=env=TOKEN", "sockets=capability=networking");

	/* It is also the short form of a device */

	ASSERT_FINE("net=/net=network");
	given.capabilities = LIST("filesystem");
	ASSERT_MISSING(MORE "  net   /net   network\n"
			    "For example:\n"
			    "  ocre run -D /net=net ghcr.io/user/hello:1.0",
		       "net=/net=network");
}

static void test_version(void)
{
	ASSERT_FINE("ocre=ocre=0.0.1");
	ASSERT_FINE("ocre=ocre=0.8.99");
	ASSERT_FINE("ocre=ocre=" OCRE_VERSION_STRING);
	ASSERT_MISSING(MORE "  ocre   0.99.0   ocre", "ocre=ocre=0.99.0");
	ASSERT_MISSING(MORE "  ocre   9.0.0   ocre", "ocre=ocre=9.0.0");
}

static void test_memory(void)
{
#ifdef __linux__
	/* There is always enough */

	ASSERT_FINE("memory=memory=4000G");
#else
	ASSERT_FINE("memory=memory=4K");
	ASSERT_MISSING(MORE "  memory   4000G   memory", "memory=memory=4000G");

	/* One that fits in a size_t */

	ASSERT_MISSING(MORE "  memory   3G   memory", "memory=memory=3G");
#endif
}

static void test_paths(void)
{
	static const char *const others[] = {"/dev/server1=null", "/dev/serve=null", "/dev=messages", "/=gpio,name=x"};

	for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
		given.devices = LIST(others[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, check(LIST("server=/dev/server=connection")), others[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, check(LIST("server=/dev/server=file")), others[i]);
	}

	/* What the driver does is only compared after it was mounted */

	given.devices = LIST("/dev/server=mmio,addr=0,size=4");
	ASSERT_FINE("server=/dev/server=connection");

	/* The file can be in a directory of the host. A connection cannot. */

	static const char *const directories[] = {"/=bind,src=/srv", "/data=bind,src=/srv/a", "/data/a=bind,src=/srv"};

	for (size_t i = 0; i < sizeof(directories) / sizeof(directories[0]); i++) {
		given.devices = LIST(directories[i]);
		ASSERT_FINE("a=/data/a/b=file", "b=/data/a/c=directory,ro", "c=/data/a/d=device");
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, check(LIST("server=/data/a/server=connection")), directories[i]);
	}

	/* Escaped as for -D */

	given.devices = LIST("/a\\=b\\,c=null");
	ASSERT_FINE("x=/a\\=b\\,c=null");
	given.devices = NULL;
	ASSERT_MISSING(MORE "  x   /a=b,c   connection\n"
			    "For example:\n"
			    "  ocre run -D '/a\\=b\\,c=tcp_client,dst=HOST,port=PORT' ghcr.io/user/hello:1.0",
		       "x=/a\\=b\\,c=connection");

	/* For the shell too */

	ASSERT_MISSING(MORE "  x   /it's my file   file\n"
			    "For example:\n"
			    "  ocre run -v '/FILE:/it'\\''s my file' ghcr.io/user/hello:1.0",
		       "x=/it's my file=file");
}

/* These give nothing from outside, so nobody has to allow them */
static void test_automatic(void)
{
	TEST_ASSERT_EQUAL_INT_MESSAGE(0,
				      check(LIST("a=/dev/null=null", "b=/dev/random=random,optional", "c=/dev/t=timer",
						 "e=/dev/\\==timerfd")),
				      error.text);
	assert_list(LIST("/dev/null=null", "/dev/random=random", "/dev/t=timer", "/dev/\\==timerfd"),
		    requirements.devices);
	assert_list(NONE, requirements.warnings);
	TEST_ASSERT_EQUAL_size_t(4, requirements.count);

	/* Twice the same file */

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, check(LIST("a=/dev/t=timer", "b=/dev/t=timer", "c=/dev/u=timer")), error.text);
	assert_list(LIST("/dev/t=timer", "/dev/u=timer"), requirements.devices);
	TEST_ASSERT_EQUAL_size_t(3, requirements.count);

	/* The user has given another one, or does not want it */

	given.devices = LIST("/dev/t=bind,src=/tmp/lines");
	given.no_needs = LIST("a");
	TEST_ASSERT_EQUAL_INT(0, check(LIST("a=/dev/null=null", "c=/dev/t=timer")));
	assert_list(NONE, requirements.devices);
	TEST_ASSERT_EQUAL_size_t(1, requirements.count);
	TEST_ASSERT_EQUAL_STRING("c", requirements.needs[0].name);
}

/* A driver of an application can say this too, but only for its protocol without words */
static void test_automatic_of_application(void)
{
	static const char *const protocols[] = {"com.example.clock", NULL};
	static const struct ocre_vfs_driver driver = {
		.name = "clock", .protocols = protocols, .flags = OCRE_VFS_REACHES_NOTHING};

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_register_driver(&driver));
	TEST_ASSERT_EQUAL_INT(0, check(LIST("a=/dev/a=com.example.clock")));
	assert_list(LIST("/dev/a=clock"), requirements.devices);
	ASSERT_MISSING(MORE "  a   /dev/a   com.example.clock,utc\n"
			    "For example:\n"
			    "  ocre run -D /dev/a=clock ghcr.io/user/hello:1.0",
		       "a=/dev/a=com.example.clock,utc");
}

static void test_optional(void)
{
	TEST_ASSERT_EQUAL_INT(0, check(LIST("led=/dev/led=pin,out,optional", "t=env=TOKEN,optional,about=Key")));
	assert_list(LIST("The image can also use 'led': /dev/led, pin,out", "The image can also use 't': TOKEN, env"),
		    requirements.warnings);
	TEST_ASSERT_NULL(error.text);
}

/* Something from a newer version */
static void test_not_known(void)
{
	ASSERT_MISSING("The image needs a newer Ocre: it does not know the protocol 'http' ('api')",
		       "api=/dev/api=http");
	ASSERT_MISSING("The image needs a newer Ocre: it does not know the protocol 'connection,tls' ('api')",
		       "api=/dev/api=connection,tls");
	ASSERT_MISSING("The image needs a newer Ocre: it does not know 'gpu' ('api')", "api=gpu=1");

	/* Also if there is something. Nobody can know if it is right. */

	given.devices = LIST("/dev/api=stream,name=a");
	ASSERT_MISSING("The image needs a newer Ocre: it does not know the protocol 'connection,tls' ('api')",
		       "api=/dev/api=connection,tls");
	TEST_ASSERT_EQUAL_INT(0, check(LIST("api=/dev/api=connection,tls,optional")));
	assert_list(LIST("This Ocre does not know 'connection,tls', which the image can also use ('api')"),
		    requirements.warnings);
}

static void test_no_need(void)
{
	given.no_needs = LIST("led", "api");
	ASSERT_FINE("led=/dev/led=pin,out", "api=/dev/api=http");
	TEST_ASSERT_EQUAL_size_t(0, requirements.count);

	given.no_needs = LIST("all");
	ASSERT_FINE("led=/dev/led=pin,out", "api=/dev/api=http");
	TEST_ASSERT_EQUAL_INT(0, check(NULL));

	given.no_needs = LIST("let");
	ASSERT_MISSING("The image has no need 'let'", "led=/dev/led=pin", "lette=/dev/led=pin", "l=/dev/let=pin");

	/* A mistake does not stay hidden behind "all" */

	given.no_needs = LIST("all", "let");
	ASSERT_MISSING("The image has no need 'let'", "led=/dev/led=pin");
}

/* What can be given for each protocol */
static void test_examples(void)
{
	static const char *const cases[][2] = {
		{"server", "-D /x=tcp_server,port=PORT"},
		{"packets", "-D /x=stream,name=NAME,packet"},
		{"packet-server", "-D /x=stream,name=NAME,packet,server"},
		{"network,listen", "-D /x=net"},
		{"topic,wo,lost", "-D /x=messages,topic=NAME,wo,lost"},
		{"topics,ro", "-D /x=messages,ro"},
		{"pin,in,edge", "-D /x=gpio,name=PIN,in,edge=both"},
		{"registers,width=2", "-D /x=mmio,addr=ADDRESS,size=SIZE,width=2"},
		{"file,ro", "-v /FILE:/x:ro"},
		{"directory", "-v VOLUME:/x"},
		{"device", "-v /dev/DEVICE:/x"},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char need[64];
		char line[128];

		snprintf(need, sizeof(need), "x=/x=%s", cases[i][0]);
		snprintf(line, sizeof(line), "\n  ocre run %s ghcr.io/user/hello:1.0", cases[i][1]);
		TEST_ASSERT_EQUAL_INT(-1, check(LIST(need)));
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, line), error.text);
	}
}

static void test_no_memory(void)
{
	bool failed = true;

	for (int i = 1; failed; i++) {
		ocre_oci_requirements_clear(&requirements);
		ocre_error_clear(&error);
		given.no_needs = LIST("x");
		fail_alloc_start(i);
		const int rc =
			ocre_oci_requirements_check(LIST("x=/x=http", "a=/dev/null=null", "b=/dev/led=pin,optional"),
						    &given, &requirements, &error);
		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -1 : 0, rc);
		TEST_ASSERT_TRUE(!failed || error.text);

		/* The message itself does not matter then */

		ocre_oci_requirements_clear(&requirements);
		ocre_error_clear(&error);
		given.no_needs = NULL;
		fail_alloc_start(i);
		TEST_ASSERT_EQUAL_INT(-1, ocre_oci_requirements_check(LIST("a=/dev/a=connection", "b=/dev/led=pin"),
								      &given, &requirements, &error));
		fail_alloc_stop();
		TEST_ASSERT_NOT_NULL(error.text);
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_message);
	RUN_TEST(test_same_protocol);
	RUN_TEST(test_nothing);
	RUN_TEST(test_others);
	RUN_TEST(test_version);
	RUN_TEST(test_memory);
	RUN_TEST(test_paths);
	RUN_TEST(test_automatic);
	RUN_TEST(test_automatic_of_application);
	RUN_TEST(test_optional);
	RUN_TEST(test_not_known);
	RUN_TEST(test_no_need);
	RUN_TEST(test_examples);
	RUN_TEST(test_no_memory);
	return UNITY_END();
}
