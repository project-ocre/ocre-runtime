/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <unity.h>

#include "files.h"
#include "../../../src/vfs/vfs_container.h"

/* What the drivers serve, compared with what a program needs. docs/using/vfs/protocols is the specification. */

#define MAX_WORDS 8

static struct ocre_error error;
static struct ocre_vfs *vfs;

static bool mount(const char *device)
{
	char text[256];

	snprintf(text, sizeof(text), "/f=%s", device);
	vfs = ocre_vfs_create((const char *[]){text, NULL}, tmp_dir, NULL, NULL);

	return vfs != NULL;
}

static void unmount(void)
{
	ocre_vfs_destroy(vfs);
	vfs = NULL;
}

void setUp(void)
{
	tmp_dir_create();
	ocre_error_clear(&error);
}

void tearDown(void)
{
	unmount();
	ocre_error_clear(&error);
	tmp_dir_remove();
}

/* The need is a text like "connection,ro", for the path of the test */
static int check_path(const char *text, const char *path)
{
	const char *words[MAX_WORDS + 1] = {0};
	struct ocre_vfs_need need = {.name = "it", .path = path, .words = words};
	char copy[256];
	char *rest = copy;
	size_t count = 0;

	TEST_ASSERT_LESS_THAN(sizeof(copy), strlen(text));
	strcpy(copy, text);
	need.protocol = strsep(&rest, ",");

	while (rest) {
		TEST_ASSERT_LESS_THAN(MAX_WORDS, count);
		words[count++] = strsep(&rest, ",");
	}

	ocre_error_clear(&error);

	const int rc = ocre_vfs_check(vfs, &need, &error);

	/* There is a text exactly if the user has to know something */

	TEST_ASSERT_EQUAL_INT(rc == OCRE_VFS_UNKNOWN || rc < 0, error.text != NULL);

	return rc;
}

static int check(const char *text)
{
	return check_path(text, "/f");
}

struct example {
	const char *device;
	const char *good[8];
	const char *bad[8];
};

static void check_examples(const struct example *examples, size_t count)
{
	for (size_t i = 0; i < count; i++) {
		const struct example *example = &examples[i];
		char message[128];

		TEST_ASSERT_TRUE_MESSAGE(mount(example->device), example->device);

		for (size_t j = 0; j < 8 && example->good[j]; j++) {
			snprintf(message, sizeof(message), "%s for %s", example->device, example->good[j]);
			TEST_ASSERT_EQUAL_INT_MESSAGE(OCRE_VFS_FITS, check(example->good[j]), message);
		}

		for (size_t j = 0; j < 8 && example->bad[j]; j++) {
			snprintf(message, sizeof(message), "%s for %s", example->device, example->bad[j]);
			TEST_ASSERT_EQUAL_INT_MESSAGE(-EPROTOTYPE, check(example->bad[j]), message);
		}

		unmount();
	}
}

#define CHECK_EXAMPLES(examples) check_examples(examples, sizeof(examples) / sizeof((examples)[0]))

static void test_connections(void)
{
	static const struct example examples[] = {
#ifdef CONFIG_OCRE_VFS_NET_NO_HALF_CLOSE
		{"tcp_client,dst=127.0.0.1,port=1",
		 {"connection", "connection,ro", "connection,wo"},
		 {"server", "packets", "network", "connect", "connection,other", "connection,half-close"}},
		{"tcp_server,port=1", {"server"}, {"connection", "packet-server", "server,half-close"}},
#else
		{"tcp_client,dst=127.0.0.1,port=1",
		 {"connection", "connection,ro", "connection,wo", "connection,half-close"},
		 {"server", "packets", "network", "connect", "connection,other"}},
		{"tcp_server,port=1", {"server", "server,half-close"}, {"connection", "packet-server"}},
#endif
		{"stream,name=a",
		 {"connection", "connection,ro", "connection,wo", "connection,half-close"},
		 {"server", "packets"}},
		{"stream,name=a,server", {"server", "server,half-close"}, {"connection", "packet-server"}},
		{"stream,name=a,packet", {"packets"}, {"connection", "packet-server"}},
		{"stream,name=a,packet,server", {"packet-server"}, {"packets", "server"}},
		{"pipe,name=a",
		 {"connection", "connection,ro", "connection,wo", "connection,half-close"},
		 {"server", "packets"}},
		{"pipe,name=a,ro", {"connection,ro"}, {"connection", "connection,wo", "connection,half-close"}},
		{"pipe,name=a,wo", {"connection,wo"}, {"connection", "connection,ro", "connection,half-close"}},
		{"pipe,name=a,packet", {"packets"}, {"connection", "packet-server"}},

		/* The program can always read and write packets */

		{"pipe,name=a,packet,ro", {NULL}, {"packets", "connection,ro"}},
		{"pipe,name=a,packet,wo", {NULL}, {"packets", "connection,wo"}},
	};

	CHECK_EXAMPLES(examples);
}

static void test_network(void)
{
	static const struct example examples[] = {
		{"net",
		 {"network", "network,connect", "network,listen", "network,udp", "network,udp,connect,listen"},
		 {"connection", "server", "network,other"}},
		{"net,connect",
		 {"network", "network,connect"},
		 {"network,listen", "network,udp", "network,connect,listen"}},
		{"net,listen", {"network", "network,listen"}, {"network,connect", "network,udp"}},
		{"net,listen=8080", {"network", "network,listen"}, {"network,connect", "network,udp"}},
		{"net,udp", {"network", "network,udp"}, {"network,connect", "network,listen"}},
		{"net,connect,listen", {"network,listen,connect"}, {"network,udp"}},
		{"net,connect,udp", {"network,udp,connect"}, {"network,listen"}},
		{"net,listen,udp", {"network,udp,listen"}, {"network,connect"}},
		{"net,listen,udp,connect", {"network,udp,listen,connect"}, {NULL}},
	};

	CHECK_EXAMPLES(examples);
}

static void test_messages(void)
{
	static const struct example examples[] = {
		{"messages,topic=a",
		 {"topic", "topic,ro", "topic,wo"},
		 {"topics", "topic,lost", "topic,ro,lost", "connection"}},
		{"messages,topic=a,ro", {"topic,ro"}, {"topic", "topic,wo", "topic,ro,lost"}},
		{"messages,topic=a,wo", {"topic,wo"}, {"topic", "topic,ro"}},

		/* The program would take the line with the number for a message, or the message for the number */

		{"messages,topic=a,lost", {"topic,lost", "topic,ro,lost"}, {"topic", "topic,ro", "topic,wo"}},
		{"messages,topic=a,ro,lost", {"topic,lost,ro"}, {"topic,ro", "topic,lost"}},
		{"messages", {"topics", "topics,ro", "topics,wo"}, {"topic", "topics,lost"}},
		{"messages,ro", {"topics,ro"}, {"topics", "topics,wo"}},
		{"messages,wo", {"topics,wo"}, {"topics", "topics,ro"}},
		{"messages,lost", {"topics,lost"}, {"topics"}},
		{"messages,ro,lost", {"topics,ro,lost"}, {"topics,ro", "topics,lost"}},
	};

	CHECK_EXAMPLES(examples);
}

static void test_files(void)
{
	char file[256], file_ro[256], directory[256], directory_ro[256];

	tmp_write("a", "text", 4);
	snprintf(file, sizeof(file), "bind,src=%s", tmp_path("a"));
	snprintf(file_ro, sizeof(file_ro), "bind,src=%s,ro", tmp_path("a"));
	snprintf(directory, sizeof(directory), "bind,src=%s", tmp_path(""));
	snprintf(directory_ro, sizeof(directory_ro), "bind,src=%s,ro", tmp_path(""));

	const struct example examples[] = {
		{file, {"file", "file,ro"}, {"directory", "device", "network", "pin,out", "topics"}},
		{file_ro, {"file,ro"}, {"file", "device,ro"}},
		{directory, {"directory", "directory,ro"}, {"file", "device", "connection", "timer"}},
		{directory_ro, {"directory,ro"}, {"directory"}},
#ifndef __ZEPHYR__ /* Its devices are not files */
		{"bind,src=/dev/null", {"device", "device,ro"}, {"file", "directory"}},
		{"bind,src=/dev/null,ro", {"device,ro"}, {"device"}},
#endif
	};

	CHECK_EXAMPLES(examples);
}

static void test_others(void)
{
	static const struct example examples[] = {
		{"random", {"random"}, {"timer", "file"}},
		{"timer", {"timer"}, {"timerfd", "random"}},
		{"timer,every=1s", {"timer"}, {"timerfd"}},
		{"timerfd", {"timerfd"}, {"timer"}},
		{"null", {"null"}, {"directory", "network", "pin,out", "topics"}},
	};

	CHECK_EXAMPLES(examples);
}

/* Ocre cannot know what is behind these, so it is only a warning */
static void test_unknown(void)
{
	char device[256];

	TEST_ASSERT_TRUE(mount("null"));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_UNKNOWN, check("connection"));
	TEST_ASSERT_EQUAL_STRING("'/f' discards everything, because its driver is 'null'", error.text);
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_UNKNOWN, check("file"));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_UNKNOWN, check("com.example.camera"));
	unmount();

	tmp_write("lines.txt", "", 0);
	snprintf(device, sizeof(device), "bind,src=%s", tmp_path("lines.txt"));
	TEST_ASSERT_TRUE(mount(device));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_UNKNOWN, check("timer"));
	TEST_ASSERT_EQUAL_STRING("Ocre cannot check that '/f' works like a timer, because its driver is 'bind'",
				 error.text);
	unmount();

	snprintf(device, sizeof(device), "bind,src=%s", tmp_path(""));
	TEST_ASSERT_TRUE(mount(device));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_UNKNOWN, check("com.example.camera"));
}

static void test_missing(void)
{
	TEST_ASSERT_TRUE(mount("random"));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_MISSING, check_path("random", "/g"));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_MISSING, check_path("random", "/f/a"));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_MISSING, check_path("random", "/"));
}

static void test_messages_for_the_user(void)
{
	char text[256] = "connection";

	TEST_ASSERT_TRUE(mount("net,connect"));
	TEST_ASSERT_EQUAL_INT(-EPROTOTYPE, check("connection,ro"));
	TEST_ASSERT_EQUAL_STRING("The image needs 'connection,ro' in '/f', and the driver 'net' gives "
				 "'network,connect' ('it')",
				 error.text);
	TEST_ASSERT_EQUAL_INT(-EPROTOTYPE, check("network,connect,listen"));
	TEST_ASSERT_EQUAL_STRING("The image needs 'network,connect,listen' in '/f', and these options of the driver "
				 "'net' give 'network,connect' ('it')",
				 error.text);

	/* A need that is too long for the message is cut, and the rest of the message is still there */

	for (int i = 0; i < MAX_WORDS; i++) {
		strcat(text, ",abcdefghijklmnopqrstuvwxyz");
	}

	TEST_ASSERT_EQUAL_INT(-EPROTOTYPE, check(text));
	TEST_ASSERT_NOT_NULL(strstr(error.text, ",abcde"));
	TEST_ASSERT_NOT_NULL(strstr(error.text, "gives 'network,connect' ('it')"));

	/* Nobody wants to know */

	const char *const words[] = {NULL};
	const struct ocre_vfs_need need = {.name = "it", .path = "/f", .protocol = "timer", .words = words};

	TEST_ASSERT_EQUAL_INT(-EPROTOTYPE, ocre_vfs_check(vfs, &need, NULL));
}

/* A driver of an application */

static const char *camera_protocol(void *mnt)
{
	return "com.example.camera/2,color";
}

static void test_registered(void)
{
	static const char *const camera_protocols[] = {"com.example.camera", "com.example.camera/2", NULL};
	static const char *const serial_protocols[] = {"connection", NULL};
	static const struct ocre_vfs_driver temperature = {.name = "temperature"};
	static const struct ocre_vfs_driver serial = {.name = "serial", .protocols = serial_protocols};
	static const struct ocre_vfs_driver camera = {
		.name = "camera", .protocols = camera_protocols, .protocol = camera_protocol};
	static const struct example examples[] = {
		{"temperature", {"temperature"}, {"connection", "temperature,ro,x"}},
		{"serial", {"connection", "connection,ro"}, {"serial", "connection,half-close"}},
		{"camera",
		 {"com.example.camera/2", "com.example.camera/2,color"},
		 {"com.example.camera", "camera", "com.example.camera/2,sound", "com.example.camera/22"}},
	};

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_register_driver(&temperature));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_register_driver(&serial));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_register_driver(&camera));
	CHECK_EXAMPLES(examples);

	TEST_ASSERT_EQUAL_PTR(&temperature, ocre_vfs_driver_for("temperature", 0));
	TEST_ASSERT_EQUAL_PTR(&camera, ocre_vfs_driver_for("com.example.camera", 0));
	TEST_ASSERT_NULL(ocre_vfs_driver_for("com.example.camera", 1));
	TEST_ASSERT_EQUAL_PTR(&serial, ocre_vfs_driver_for("connection", 3));
}

static void test_drivers_for_a_protocol(void)
{
	static const struct {
		const char *protocol;
		const char *drivers[4];
		bool reaches_nothing;
	} cases[] = {
		{"connection", {"tcp_client", "stream", "pipe"}, false},
		{"server", {"tcp_server", "stream"}, false},
		{"packets", {"stream", "pipe"}, false},
		{"packet-server", {"stream"}, false},
		{"network", {"net"}, false},
		{"topic", {"messages"}, false},
		{"topics", {"messages"}, false},
		{"file", {"bind"}, false},
		{"directory", {"bind"}, false},
		{"device", {"bind"}, false},
		{"null", {"null"}, true},
		{"random", {"random"}, true},
		{"timer", {"timer"}, true},
		{"timerfd", {"timerfd"}, true},
		{"http", {NULL}, false},
		{"", {NULL}, false},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		unsigned int count = 0;

		for (; cases[i].drivers[count]; count++) {
			const struct ocre_vfs_driver *driver = ocre_vfs_driver_for(cases[i].protocol, count);

			TEST_ASSERT_NOT_NULL_MESSAGE(driver, cases[i].protocol);
			TEST_ASSERT_EQUAL_STRING(cases[i].drivers[count], driver->name);
			TEST_ASSERT_EQUAL_INT(cases[i].reaches_nothing, driver->flags == OCRE_VFS_REACHES_NOTHING);
		}

		TEST_ASSERT_NULL_MESSAGE(ocre_vfs_driver_for(cases[i].protocol, count), cases[i].protocol);
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_connections);
	RUN_TEST(test_network);
	RUN_TEST(test_messages);
	RUN_TEST(test_files);
	RUN_TEST(test_others);
	RUN_TEST(test_unknown);
	RUN_TEST(test_missing);
	RUN_TEST(test_messages_for_the_user);
	RUN_TEST(test_drivers_for_a_protocol);
	RUN_TEST(test_registered);
	return UNITY_END();
}
