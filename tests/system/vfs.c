/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef __ZEPHYR__
#define _GNU_SOURCE
#endif

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef __ZEPHYR__
#include <termios.h>
#endif

#include <unity.h>
#include <ocre/ocre.h>
#include <ocre/vfs.h>

/* Not public: the tests of the core are here too, so that they also run on the devices */
#include "../../src/vfs/vfs_container.h"
#include "../unit/common/skipped.h"

#include "apps/files_wasm.h"
#include "apps/hostile_wasm.h"
#ifdef OCRE_TEST_FAIL_ALLOC
#include "fail_alloc.h"
#endif
#include "apps/image.h"
#include "apps/start_wasm.h"
#ifdef CONFIG_OCRE_GPIO_LED_STRIP
#include "led_strip.h"
#endif

/* All the systems have the driver gpio, but only these have pins that a test can control */

#if defined(CONFIG_GPIO_EMUL) || defined(__NuttX__)
#define HAS_TEST_PINS
#include "pins.h"
#elif defined(__ZEPHYR__)
#define GPIO_NODELABEL gpio_led0
#define GPIO_PORT      "gpio_led0"
#endif

#include "temperature.h"

/* The containers are in the directory apps */

static struct ocre_context *context;
static int input[2];
static int output[2];

/* A driver for the tests. It checks that Ocre keeps the rules of vfs.h. */

static const char *const names[] = {"file", "messages", "slow", "slow-error", "server", "never", "never-open", "fail"};
static const char *const messages[] = {"one", "three"};

static char file_contents[] = "0123456789";
static int mounted, opened;
static int messages_opened;
static int clients_lost; /* Accepted, but the container never got them, because it writes to all of them */
static volatile bool inside, broken;

struct test_file {
	int kind; /* Index in names, or -1 for a client of the server */
	unsigned int next;
	char data[16];
	size_t len;
	pthread_t thread;
	pthread_mutex_t lock;
	bool ready;
	bool written;
};

static void enter(void)
{
	broken = broken || inside;
	inside = true;
}

static int leave(int rc)
{
	inside = false;

	return rc;
}

static int find_name(const char *path)
{
	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (!strcmp(path, names[i])) {
			return (int)i;
		}
	}

	return -1;
}

static int test_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	const char *text = ocre_vfs_option(options, "text");

	if (text && strcmp(text, "a,b=c\\")) {
		return -EINVAL;
	}

	*mnt = &mounted;
	mounted++;

	return 0;
}

static void test_unmount(void *mnt)
{
	broken = broken || mnt != &mounted;
	mounted--;
}

static int test_stat(void *mnt, const char *path, struct ocre_vfs_stat *st)
{
	int kind = find_name(path);

	enter();

	if (*path && kind < 0) {
		return leave(-ENOENT);
	}

	st->type = !*path		    ? OCRE_VFS_DIRECTORY
		   : kind == 0		    ? OCRE_VFS_REGULAR_FILE
		   : kind == 4 || kind == 5 ? OCRE_VFS_SOCKET_STREAM
					    : OCRE_VFS_CHARACTER_DEVICE;
	st->size = kind == 0 ? strlen(file_contents) : 0;

	return leave(0);
}

static int test_readdir(void *mnt, const char *path, unsigned int index, char *name, size_t size)
{
	enter();

	if (*path) {
		return leave(-ENOTDIR);
	}

	if (index >= sizeof(names) / sizeof(names[0])) {
		return leave(-ENOENT);
	}

	snprintf(name, size, "%s", names[index]);

	return leave(0);
}

static void *slow_thread(void *arg)
{
	struct ocre_vfs_file *file = arg;
	struct test_file *data = file->data;

	usleep(100000);

	pthread_mutex_lock(&data->lock);
	data->ready = true;
	pthread_mutex_unlock(&data->lock);

	ocre_vfs_notify(file);

	return NULL;
}

static bool is_ready(struct test_file *data)
{
	pthread_mutex_lock(&data->lock);
	bool ready = data->ready;
	pthread_mutex_unlock(&data->lock);

	return ready;
}

static int test_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	struct test_file *data = file->data;

	enter();

	if (!data) {
		data = calloc(1, sizeof(*data));
		if (!data) {
			return leave(-ENOMEM);
		}

		data->kind = find_name(path);
		data->ready = data->kind != 2 && data->kind != 3;
		pthread_mutex_init(&data->lock, NULL);
		file->data = data;
		opened++;
		messages_opened += data->kind == 1;

		if (!data->ready) {
			pthread_create(&data->thread, NULL, slow_thread, file);
		}
	}

	if (!is_ready(data) || data->kind == 6) {
		return leave(-EAGAIN);
	}

	return leave(data->kind == 3 ? -ECONNREFUSED : 0);
}

static void test_close(struct ocre_vfs_file *file)
{
	struct test_file *data = file->data;

	enter();

	if (data->kind == 2 || data->kind == 3) {
		pthread_join(data->thread, NULL);
	}

	clients_lost += data->kind < 0 && !data->written;
	pthread_mutex_destroy(&data->lock);
	free(data);
	opened--;

	leave(0);
}

static ssize_t test_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	struct test_file *data = file->data;
	const char *source = "";
	size_t len = 0;

	enter();

	switch (data->kind) {
		case 0:
			len = strlen(file_contents);
			source = file_contents + (offset < len ? offset : len);
			len = strlen(source) < size ? strlen(source) : size;
			break;
		case 1:
			if (data->next < sizeof(messages) / sizeof(messages[0])) {
				source = messages[data->next];
				len = strlen(source);
			}
			if (len > size) {
				return leave(-EMSGSIZE);
			}
			data->next++;
			break;
		case 5:
			return leave(-EAGAIN);
#ifdef OCRE_TEST_FAIL_ALLOC
		case 7:
			source = fail_alloc_stop() ? "1" : "0";
			len = 1;
			break;
#endif
		case 2:
			if (!is_ready(data)) {
				return leave(-EAGAIN);
			}
			source = "done";
			len = 4;
			break;
		default:
			source = data->data;
			len = data->len;
			data->len = 0;
			break;
	}

	memcpy(buffer, source, len);

	return leave((int)len);
}

static ssize_t test_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	struct test_file *data = file->data;

	enter();

	data->written = true;

	if (data->kind == 5) {
		return leave(-EAGAIN);
	}

#ifdef OCRE_TEST_FAIL_ALLOC
	if (data->kind == 7) {
		/* This is the thread of the container, and only this one is affected */

		snprintf(data->data, sizeof(data->data), "%.*s", (int)size, (const char *)buffer);
		fail_alloc_start(atoi(data->data));

		return leave((int)size);
	}
#endif

	if (data->kind == 0) {
		if (offset + size > strlen(file_contents)) {
			return leave(-ENOSPC);
		}

		memcpy(file_contents + offset, buffer, size);
	} else {
		data->len = size < sizeof(data->data) ? size : sizeof(data->data);
		memcpy(data->data, buffer, data->len);
		size = data->len;
	}

	return leave((int)size);
}

static int test_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	struct test_file *data = file->data;

	enter();

	return leave(is_ready(data) && (data->kind < 5 || data->kind == 7) ? OCRE_VFS_READ | OCRE_VFS_WRITE : 0);
}

static int test_accept(struct ocre_vfs_file *file, struct ocre_vfs_file *client)
{
	const struct test_file *server_data = file->data;

	enter();

	if (server_data->kind == 5) {
		return leave(-EAGAIN);
	}

	struct test_file *data = calloc(1, sizeof(*data));
	if (!data) {
		return leave(-ENOMEM);
	}

	data->kind = -1;
	data->ready = true;
	pthread_mutex_init(&data->lock, NULL);
	client->data = data;
	opened++;

	return leave(0);
}

static int test_shutdown(struct ocre_vfs_file *file, int how)
{
	enter();

	return leave(how == OCRE_VFS_WRITE ? 0 : -EINVAL);
}

static const char *const test_options[] = {"text", "flag", NULL};

static const struct ocre_vfs_driver test_vfs_driver = {
	.name = "test",
	.options = test_options,
	.mount = test_mount,
	.unmount = test_unmount,
	.open = test_open,
	.close = test_close,
	.read = test_read,
	.write = test_write,
	.poll = test_poll,
	.accept = test_accept,
	.shutdown = test_shutdown,
	.stat = test_stat,
	.readdir = test_readdir,
};

void setUp(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_initialize(NULL));
	context = ocre_create_context(NULL, NULL);
	TEST_ASSERT_NOT_NULL(context);
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, input));
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, output));
}

void tearDown(void)
{
	/* After a test that failed, an assertion ends this function. So clean up first. */

	const int rc = ocre_destroy_context(context);

	ocre_deinitialize();

	for (int i = 0; i < 2; i++) {
		close(input[i]);
		close(output[i]);
	}

	TEST_ASSERT_EQUAL_INT(0, rc);
	TEST_ASSERT_EQUAL_INT(0, mounted);
	TEST_ASSERT_EQUAL_INT(0, opened);
	TEST_ASSERT_FALSE(broken);
}

static struct ocre_container *create(const char *image, const struct ocre_container_args *args)
{
	struct ocre_container_args with_streams = *args;

	with_streams.stdin_fd = input[1];
	with_streams.stdout_fd = output[1];

	return ocre_context_create_container(context, image, NULL, true, &with_streams, NULL);
}

static void expect_success(struct ocre_container *container)
{
	int status = -1;

	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, status, "The container says what failed");
}

static void run(const char **argv, const char **capabilities, const char **mounts, const char **devices)
{
	const struct ocre_container_args args = {
		.argv = argv,
		.capabilities = capabilities,
		.mounts = mounts,
		.devices = devices,
	};
	struct ocre_container *container = create("vfs", &args);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	expect_success(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

#define LIST(...) ((const char *[]){__VA_ARGS__, NULL})

static void wait_until_ready(void)
{
	struct pollfd pfd = {.fd = output[0], .events = POLLIN};
	char buffer[8] = "";

	TEST_ASSERT_EQUAL_INT_MESSAGE(1, poll(&pfd, 1, 20000), "The container is not ready");
	TEST_ASSERT_EQUAL_INT(5, read(output[0], buffer, sizeof(buffer) - 1));
	TEST_ASSERT_EQUAL_STRING("ready", buffer);
}

void test_paths(void)
{
	static const struct {
		const char *base, *path, *expected;
	} cases[] = {
		{"/", "", "/"},		 {"/", ".", "/"},
		{"/", "a", "/a"},	 {"/", "a//b/./c/", "/a/b/c"},
		{"/", "a/../b", "/b"},	 {"/", "a/b/../../c", "/c"},
		{"/a", "", "/a"},	 {"/a", "b/..", "/a"},
		{"/a", "...", "/a/..."}, {"/", "..", NULL},
		{"/", "a/../..", NULL},	 {"/a", "../a", NULL},
		{"/a", "/b", NULL},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char *result = NULL;
		int rc = ocre_vfs_join(cases[i].base, cases[i].path, strlen(cases[i].path), &result);

		TEST_ASSERT_EQUAL_INT_MESSAGE(cases[i].expected ? 0 : -EPERM, rc, cases[i].path);
		if (cases[i].expected) {
			TEST_ASSERT_EQUAL_STRING(cases[i].expected, result);
		}
		free(result);
	}

	char *result;
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_join("/", "a\0b", 3, &result));
}

void test_find(void)
{
	const struct ocre_vfs_mount *outer, *inner, *mount;
	const char *relative;
	char name[8];
	struct ocre_vfs *vfs = ocre_vfs_create(LIST("/a/b=null", "/a/b/c/d=null", "//e/./f/=null"), NULL, NULL, NULL);

	TEST_ASSERT_NOT_NULL(vfs);

	TEST_ASSERT_EQUAL_INT(OCRE_VFS_ABOVE, ocre_vfs_find(vfs, "/", &mount, &relative));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_ABOVE, ocre_vfs_find(vfs, "/a", &mount, &relative));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_OUTSIDE, ocre_vfs_find(vfs, "/ab", &mount, &relative));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_OUTSIDE, ocre_vfs_find(vfs, "/a/bc", &mount, &relative));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_INSIDE, ocre_vfs_find(vfs, "/e/f", &mount, &relative));

	/* The longest one wins */

	TEST_ASSERT_EQUAL_INT(OCRE_VFS_INSIDE, ocre_vfs_find(vfs, "/a/b/c", &outer, &relative));
	TEST_ASSERT_EQUAL_STRING("c", relative);
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_INSIDE, ocre_vfs_find(vfs, "/a/b/c/d", &inner, &relative));
	TEST_ASSERT_EQUAL_STRING("", relative);
	TEST_ASSERT_TRUE(outer != inner);

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_child(vfs, "/", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_STRING("a", name);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_child(vfs, "/", 1, name, sizeof(name)));
	TEST_ASSERT_EQUAL_STRING("e", name);
	TEST_ASSERT_EQUAL_INT(-ENOENT, ocre_vfs_child(vfs, "/", 2, name, sizeof(name)));
	TEST_ASSERT_TRUE(ocre_vfs_has_child(vfs, "/a", "b", 1));
	TEST_ASSERT_FALSE(ocre_vfs_has_child(vfs, "/a", "bc", 2));

	ocre_vfs_destroy(vfs);
}

void test_invalid_devices(void)
{
	static const char *const invalid[] = {
		"",
		"/dev/x",
		"/dev/x=",
		"/dev/x=missing",
		"dev/x=null",
		"/=null",
		"/../x=null",
		"/dev/x=null,",
		"/dev/x=null,option",
		"/dev/x=random,nowait=1",
		"/dev/x=random,nonblock",
		"/dev/x=timerfd,every=1",
		"/dev/x=timer,every=0",
		"/dev/x=timer,every=",
		"/dev/x=timer,every",
		"/dev/x=timer,every=-1",
		"/dev/x=timer,every=1m",
		"/dev/x=timer,every=1 s",
		"/dev/x=timer,every=1sec",
		"/dev/x=timer,every=s",
		"/dev/x=timer,after=1",
		"/dev/x=timer,after=1,once=1",
		"/dev/x=timer,every=1,after=0",
		"/dev/x=timer,every=315360001s",
		"/dev/x=timer,every=99999999999999999999999",
		"/dev/x=timer,every=1,every=2",
		"/dev/x=timer,every=1,once=2",
		"/dev/x=test,text=other",
		"/dev/x=tcp_client,dst=localhost",
		"/dev/x=tcp_client,port=80",
		"/dev/x=tcp_client,dst=,port=80",
		"/dev/x=tcp_client,dst=localhost,port=0",
		"/dev/x=tcp_client,dst=localhost,port=65536",
		"/dev/x=tcp_client,dst=localhost,port=http",
		"/dev/x=tcp_client",
		"/dev/x=tcp_client,dst=localhost,port=80,interface=",
		"/dev/x=tcp_server",
		"/dev/x=tcp_server,port=0",
		"/dev/x=tcp_server,port=80,dst=localhost",
		"/dev/x=net,port=80",
		"/dev/x=net,connect=example.com",
		"/dev/x=net,listen=0",
		"/dev/x=bind",
		"/dev/x=bind,src=",
		"/dev/x=bind,src=/missing",
		"/dev/x=messages,topic=",
		"/dev/x=messages,topic=Upper",
		"/dev/x=messages,bus=..",
		"/dev/x=messages,ro,wo",
		"/dev/x=messages,wo,lost",
		"/dev/x=messages,lost=1",
		"/dev/x=stream",
		"/dev/x=stream,name=Upper",
		"/dev/x=stream,name=a,server=1",
		"/dev/x=stream,name=a,topic=a",
		"/dev/x=pipe",
		"/dev/x=pipe,name=a,ro,wo",
		"/dev/x=pipe,name=a,server",
		"/=messages",
#ifdef GPIO_PORT
		"/dev/x=gpio",
		"/dev/x=gpio,port=" GPIO_PORT,
		"/dev/x=gpio,pin=0",
		"/dev/x=gpio,port=missing,pin=0",
		/* Another type of device */
		"/dev/x=gpio,port=uart0,pin=0",
		"/dev/x=gpio,port=" GPIO_PORT ",pin=32",
		"/dev/x=gpio,port=" GPIO_PORT ",pin=0,out=1",
		"/dev/x=gpio,port=" GPIO_PORT ",pin=0,pull=left",
		"/dev/x=gpio,port=" GPIO_PORT ",pin=0,edge=sharp",
		"/dev/x=gpio,port=" GPIO_PORT ",pin=0,out,edge=both",
		"/dev/x=gpio,name=,out",
		"/dev/x=gpio,name=missing,out",
		"/dev/x=gpio,name=led15,out",
		"/dev/x=gpio,name=led0,out,edge=both",
		"/dev/x=gpio,name=led0,out,low",
		"/dev/x=gpio,name=led0,pull=up",
		"/dev/x=gpio,name=led0,out,port=" GPIO_PORT,
		"/dev/x=gpio,name=led0,out,pin=0",
#ifdef HAS_TEST_PINS
		"/dev/x=gpio,name=" NO_PIN_NAME,
#endif
#ifdef CONFIG_OCRE_GPIO_LED_STRIP
		/* These LEDs are only outputs, and the strip of the last one is not ready */
		"/dev/x=gpio,name=led2",
		"/dev/x=gpio,name=led2,edge=both",
		"/dev/x=gpio,name=led4,out",
#endif
#else
		/* This could never be a chip */
		"/dev/x=gpio,port=missing/chip,pin=0",
		"/dev/x=gpio",
		"/dev/x=gpio,name=missing/pin,out,edge=both",
#endif
#ifdef CONFIG_OCRE_VFS_MMIO
		"/dev/x=mmio",
		"/dev/x=mmio,addr=0x20000000",
		"/dev/x=mmio,size=4",
		"/dev/x=mmio,addr=0x20000000,size=0",
		"/dev/x=mmio,addr=0x20000000,size=6",
		"/dev/x=mmio,addr=0x20000002,size=4",
		"/dev/x=mmio,addr=0x20000000,size=3,width=3",
		"/dev/x=mmio,addr=0x2000000g,size=4",
		"/dev/x=mmio,addr=0x,size=4",
		/* Not in the allowed range */
		"/dev/x=mmio,addr=0,size=4",
		"/dev/x=mmio,addr=0x20000000,size=0xfffffffffffffffc",
#else
		/* The driver is not in the build. If it is, on Linux, these are still wrong, and use no hardware. */
		"/dev/x=mmio,addr=0x20000000",
		"/dev/x=mmio,addr=0x20000002,size=4",
#endif
	};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		const struct ocre_container_args args = {.devices = LIST("/dev/ok=test", invalid[i])};

		TEST_ASSERT_NULL_MESSAGE(create("vfs", &args), invalid[i]);
	}

	const struct ocre_container_args twice = {.devices = LIST("/dev/x=null", "/dev//x/=null")};
	TEST_ASSERT_NULL(create("vfs", &twice));

	/* The second time, it does nothing. But no other driver can have this name. */

	static const struct ocre_vfs_driver same_name = {.name = "test"};

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_register_driver(&test_vfs_driver));
	TEST_ASSERT_EQUAL_INT(-EEXIST, ocre_vfs_register_driver(&same_name));
}

void test_escaped_options(void)
{
	struct ocre_vfs *vfs = ocre_vfs_create(LIST("/a\\=b\\,c=test,flag,text=a\\,b=c\\\\"), NULL, NULL, NULL);
	const struct ocre_vfs_mount *mount;
	const char *relative;

	TEST_ASSERT_NOT_NULL(vfs);
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_INSIDE, ocre_vfs_find(vfs, "/a=b,c", &mount, &relative));
	ocre_vfs_destroy(vfs);
}

void test_list(void)
{
	run(LIST("list"), NULL, NULL, LIST("/dev/null=null", "/dev/sub/null=null"));
}

void test_filesystem(void)
{
	run(LIST("filesystem"), LIST("filesystem"), NULL, LIST("/dev/null=null", "/dev/sub/null=null"));
}

void test_null(void)
{
	run(LIST("null"), NULL, NULL, LIST("/dev/null=null"));
}

/* The simulators have no source of random numbers, so they need CONFIG_OCRE_VFS_RANDOM_TEST */

void test_random(void)
{
	const struct ocre_container_args args = {
		.argv = LIST("random"),
		.devices = LIST("/dev/random=random", "/dev/urandom=random,nowait"),
	};
	struct ocre_container *containers[2];

	/* Nobody owns them, so there can be several at the same time */

	for (int i = 0; i < 2; i++) {
		containers[i] = create("vfs", &args);
		TEST_ASSERT_NOT_NULL(containers[i]);
	}

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(containers[i], NULL));
	}

	for (int i = 0; i < 2; i++) {
		expect_success(containers[i]);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, containers[i], NULL));
	}
}

void test_timer(void)
{
	run(LIST("timer"), NULL, NULL,
	    LIST("/dev/tick=timer", "/dev/every=timer,every=30", "/dev/after=timer,every=30s,after=20ms"));
}

void test_timerfd(void)
{
	run(LIST("timerfd"), NULL, NULL, LIST("/dev/timerfd=timerfd"));
}

void test_driver(void)
{
	run(LIST("driver"), NULL, NULL, LIST("/test=test"));
}

void test_driver_poll_mixed(void)
{
	run(LIST("driver_poll_mixed"), NULL, NULL, LIST("/test=test"));
}

void test_freopen(void)
{
	char buffer[32] = "";

	run(LIST("freopen"), NULL, NULL, LIST("/dev/null=null"));

	TEST_ASSERT_EQUAL_INT(6, recv(output[0], buffer, sizeof(buffer) - 1, MSG_DONTWAIT));
	TEST_ASSERT_EQUAL_STRING("before", buffer);
}

void test_poll_mixed(void)
{
	const struct ocre_container_args args = {.argv = LIST("poll_mixed"), .devices = LIST("/dev/tick=timer")};
	struct ocre_container *container = create("vfs", &args);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	wait_until_ready();
	usleep(100000);
	TEST_ASSERT_EQUAL_INT(1, write(input[0], "x", 1));
	expect_success(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_poll_absolute(void)
{
	run(LIST("poll_absolute"), NULL, NULL, LIST("/dev/tick=timer"));
}

static void expect_output(const char *text)
{
	char buffer[32] = "";
	size_t size = 0;

	while (size < strlen(text)) {
		struct pollfd pfd = {.fd = output[0], .events = POLLIN};

		TEST_ASSERT_EQUAL_INT_MESSAGE(1, poll(&pfd, 1, 20000), text);

		ssize_t part = read(output[0], buffer + size, sizeof(buffer) - 1 - size);

		TEST_ASSERT_GREATER_THAN_INT(0, part);
		size += part;
	}

	TEST_ASSERT_EQUAL_STRING(text, buffer);
}

/* The driver of docs/building/application/WritingDrivers.md */
void test_documentation_driver(void)
{
	static const struct {
		const char *device;
		const char *expected[3];
	} cases[] = {
		{"/dev/room=temperature", {"It is 21.5\n", "It is 0.0\n", "It is -10.2\n"}},
		{"/dev/room=temperature,unit=fahrenheit", {"It is 70.7\n", "It is 32.0\n", "It is 13.6\n"}},
	};
	static const int values[] = {21500, 0, -10200};

	for (int i = 0; i < 2; i++) {
		const struct ocre_container_args args = {.devices = LIST(cases[i].device)};
		struct ocre_container *container = create("room:1.0", &args);

		TEST_ASSERT_NOT_NULL(container);
		temperature_set(values[0]);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		expect_output(cases[i].expected[0]);

		/* Now it waits. The driver has to wake it up. */

		for (int j = 1; j < 3; j++) {
			int64_t start = ocre_vfs_now();

			temperature_set(values[j]);
			expect_output(cases[i].expected[j]);
			TEST_ASSERT_LESS_THAN_INT(700, (int)((ocre_vfs_now() - start) / 1000000));
		}

		expect_success(container);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	}

	const struct ocre_container_args wrong = {.devices = LIST("/dev/room=temperature,unit=kelvin")};
	TEST_ASSERT_NULL(create("room:1.0", &wrong));
}

/* Kills and stops a container that waits in a function. Check test_wait() in apps/vfs.c for the operations. The second
 * device can be NULL. */
static void end_waiting_with(const char *operation, const char *device, const char *second)
{
	for (int stop = 0; stop < 2; stop++) {
		const struct ocre_container_args args = {
			.argv = LIST("wait", operation, stop ? "stop" : NULL),
			.devices = LIST(device, second),
		};
		struct ocre_container *container = create("vfs", &args);

		TEST_ASSERT_NOT_NULL_MESSAGE(container, operation);

		/* It can also be started again */

		for (int i = 0; i < 2; i++) {
			int status = -1;

			TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
			wait_until_ready();
			usleep(100000);
			TEST_ASSERT_EQUAL_INT_MESSAGE(OCRE_CONTAINER_STATUS_RUNNING,
						      ocre_container_get_status(container), operation);

			/* The container is woken up. If not, it would only notice after about 900 ms, which is one
			 * second after it began to wait. On a busy computer, the rest can take several 100 ms.
			 */

			int64_t start = ocre_vfs_now();

			TEST_ASSERT_EQUAL_INT(0, stop ? ocre_container_stop(container, NULL)
						      : ocre_container_kill(container, NULL));
			TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
			TEST_ASSERT_LESS_THAN_INT_MESSAGE(800, (int)((ocre_vfs_now() - start) / 1000000), operation);

			if (stop) {
				TEST_ASSERT_EQUAL_HEX_MESSAGE(0, status, operation);
			} else {
				TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
				TEST_ASSERT_EQUAL_INT(OCRE_SIGNAL_KILL, OCRE_WTERMSIG(status));
			}
		}

		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	}
}

static void end_waiting(const char *operation, const char *device)
{
	end_waiting_with(operation, device, NULL);
}

void test_end_waiting(void)
{
	static const char *const operations[] = {"open", "accept", "read", "write", "poll", "poll-mixed"};

	for (size_t i = 0; i < sizeof(operations) / sizeof(operations[0]); i++) {
		end_waiting(operations[i], "/test=test");
	}
}

void test_end_waiting_for_timer(void)
{
	end_waiting("read-timer", "/dev/tick=timer");
	end_waiting("poll-timer", "/dev/tick=timer");
	end_waiting("poll-mixed-timer", "/dev/tick=timer");
}

/* A timer that nobody has started */

void test_end_waiting_for_timerfd(void)
{
	end_waiting("read-idle", "/dev/timerfd=timerfd");
	end_waiting("poll-idle", "/dev/timerfd=timerfd");
	end_waiting("poll-mixed-idle", "/dev/timerfd=timerfd");
}

/* Messages between containers */

void test_messages(void)
{
	run(LIST("messages"), NULL, NULL,
	    LIST("/bus=messages", "/topic=messages,topic=one", "/ro=messages,ro", "/wo=messages,wo",
		 "/other=messages,bus=other"));
}

void test_messages_lost(void)
{
	run(LIST("messages_lost"), NULL, NULL,
	    LIST("/bus=messages", "/lost=messages,lost", "/topic=messages,topic=one,ro,lost"));
}

void test_messages_between_containers(void)
{
	static const char *const tests[] = {"messages_second", "messages_first"};
	struct ocre_container *containers[2];

	for (int i = 0; i < 2; i++) {
		const struct ocre_container_args args = {.argv = LIST(tests[i]), .devices = LIST("/bus=messages")};

		containers[i] = create("vfs", &args);
		TEST_ASSERT_NOT_NULL(containers[i]);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(containers[i], NULL));
		wait_until_ready();
	}

	for (int i = 0; i < 2; i++) {
		expect_success(containers[i]);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, containers[i], NULL));
	}
}

void test_end_waiting_for_messages(void)
{
	end_waiting("read-messages", "/bus=messages");
	end_waiting("poll-messages", "/bus=messages");
	end_waiting("poll-mixed-messages", "/bus=messages");
}

/* Connections between containers */

void test_stream(void)
{
	run(LIST("stream"), NULL, NULL, LIST("/server=stream,name=a,server", "/client=stream,name=a"));
}

void test_stream_packets(void)
{
	run(LIST("stream_packets"), NULL, NULL,
	    LIST("/packet-server=stream,name=p,server,packet", "/packet-client=stream,name=p,packet",
		 "/server=stream,name=a,server", "/packet=stream,name=a,packet", "/no-packet=stream,name=p"));
}

void test_stream_between_containers(void)
{
	static const char *const tests[] = {"stream_server", "stream_client", "stream_client"};
	struct ocre_container *containers[3];

	for (int i = 0; i < 3; i++) {
		const struct ocre_container_args args = {
			.argv = LIST(tests[i]),
			.devices = LIST(i ? "/client=stream,name=a" : "/server=stream,name=a,server"),
		};

		containers[i] = create("vfs", &args);
		TEST_ASSERT_NOT_NULL(containers[i]);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(containers[i], NULL));
		wait_until_ready();
	}

	for (int i = 0; i < 3; i++) {
		expect_success(containers[i]);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, containers[i], NULL));
	}
}

void test_end_waiting_for_stream(void)
{
	static const char *const operations[] = {"open-stream",	 "accept-stream", "read-stream",
						 "write-stream", "poll-stream",	  "poll-mixed-stream"};

	for (size_t i = 0; i < sizeof(operations) / sizeof(operations[0]); i++) {
		end_waiting_with(operations[i], "/server=stream,name=a,server", "/client=stream,name=a");
	}
}

void test_pipe(void)
{
	run(LIST("pipe"), NULL, NULL, LIST("/pipe=pipe,name=a", "/ro=pipe,name=a,ro", "/packet=pipe,name=p,packet"));
}

void test_pipe_between_containers(void)
{
	struct ocre_container *containers[2];
	const struct ocre_container_args args = {.argv = LIST("pipe_side"), .devices = LIST("/pipe=pipe,name=a")};

	for (int i = 0; i < 2; i++) {
		containers[i] = create("vfs", &args);
		TEST_ASSERT_NOT_NULL(containers[i]);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(containers[i], NULL));
		wait_until_ready();
	}

	for (int i = 0; i < 2; i++) {
		expect_success(containers[i]);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, containers[i], NULL));
	}
}

void test_end_waiting_for_pipe(void)
{
	static const char *const operations[] = {"read-pipe", "write-pipe", "poll-pipe", "poll-mixed-pipe"};

	for (size_t i = 0; i < sizeof(operations) / sizeof(operations[0]); i++) {
		end_waiting(operations[i], "/pipe=pipe,name=a");
	}
}

/* Servers for tcp_client */

#define MAX_CONNECTIONS 4

static int server_stop[2];
static pthread_t server;

/* The port is 0 if the system has to choose it. Returns negative if somebody has this port. */

static int bind_locally(int port)
{
	struct sockaddr_in address = {.sin_family = AF_INET, .sin_port = htons(port)};
	int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);

	inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);

	if (bind(fd, (struct sockaddr *)&address, sizeof(address))) {
		close(fd);
		return -1;
	}

	return fd;
}

static int listen_locally(int backlog, int *port)
{
	struct sockaddr_in address;
	socklen_t len = sizeof(address);
	int fd = bind_locally(0);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);

	if (backlog >= 0) {
		TEST_ASSERT_EQUAL_INT(0, listen(fd, backlog));
	}

	TEST_ASSERT_EQUAL_INT(0, getsockname(fd, (struct sockaddr *)&address, &len));
	*port = ntohs(address.sin_port);

	return fd;
}

static void *echo_server(void *arg)
{
	struct pollfd pfds[2 + MAX_CONNECTIONS];
	char buffer[1024];

	for (int i = 0; i < 2 + MAX_CONNECTIONS; i++) {
		pfds[i] = (struct pollfd){.fd = -1, .events = POLLIN};
	}

	pfds[0].fd = server_stop[1];
	pfds[1].fd = *(int *)arg;

	while (poll(pfds, 2 + MAX_CONNECTIONS, -1) >= 0 && !pfds[0].revents) {
		for (int i = 2; i < 2 + MAX_CONNECTIONS; i++) {
			if (pfds[i].fd < 0 || !pfds[i].revents) {
				continue;
			}

			ssize_t n = recv(pfds[i].fd, buffer, sizeof(buffer), 0);
			bool bye = n == 3 && !memcmp(buffer, "bye", 3);

			usleep(n > 0 && n < 100 ? 20000 : 0);

			for (ssize_t sent = 0; n > 0 && sent < n;) {
				ssize_t rc = send(pfds[i].fd, buffer + sent, n - sent, 0);

				n = rc < 0 ? rc : n;
				sent += rc;
			}

			if (n <= 0 || bye) {
				close(pfds[i].fd);
				pfds[i].fd = -1;
			}
		}

		for (int i = 2; pfds[1].revents && i < 2 + MAX_CONNECTIONS; i++) {
			if (pfds[i].fd < 0) {
				pfds[i].fd = accept(pfds[1].fd, NULL, NULL);
				pfds[i].revents = 0;
				break;
			}
		}
	}

	for (int i = 2; i < 2 + MAX_CONNECTIONS; i++) {
		if (pfds[i].fd >= 0) {
			close(pfds[i].fd);
		}
	}

	return NULL;
}

static int start_server(int *listener)
{
	int port;

	*listener = listen_locally(4, &port);
	TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, server_stop));
	TEST_ASSERT_EQUAL_INT(0, pthread_create(&server, NULL, echo_server, listener));

	return port;
}

static void stop_server(int listener)
{
	TEST_ASSERT_EQUAL_INT(1, write(server_stop[0], "x", 1));
	TEST_ASSERT_EQUAL_INT(0, pthread_join(server, NULL));
	close(listener);
	close(server_stop[0]);
	close(server_stop[1]);
}

void test_tcp_client(void)
{
	char echo[64], refused[64];
	int listener, port;

	/* Reserved, but nobody listens */

	int closed = listen_locally(-1, &port);
	snprintf(refused, sizeof(refused), "/net/refused=tcp_client,dst=127.0.0.1,port=%d", port);
	snprintf(echo, sizeof(echo), "/net/echo=tcp_client,dst=127.0.0.1,port=%d", start_server(&listener));

	run(LIST("tcp"), NULL, NULL, LIST(echo, refused));

	stop_server(listener);
	close(closed);
}

/* A port where nobody listens. Until the container uses it, the system must not give it to another program. So it is
 * not one of those that the system chooses, which begin at 32768 on Linux.
 */

static int find_port(void)
{
	int fd;
	int port;

	close(listen_locally(-1, &port));
	port = 20000 + port % 10000;

	while ((fd = bind_locally(port)) < 0) {
		TEST_ASSERT_LESS_THAN_INT(32768, ++port);
	}

	close(fd);

	return port;
}

void test_network(void)
{
	char number[8], server_device[32], client_device[64];
	const int port = find_port();

	snprintf(number, sizeof(number), "%d", port);
	snprintf(server_device, sizeof(server_device), "/server=tcp_server,port=%d", port);
	snprintf(client_device, sizeof(client_device), "/client=tcp_client,dst=127.0.0.1,port=%d", port);

	/* The capability is a short form of the device "/net=net" */

	run(LIST("network", number), LIST("networking"), NULL, LIST(server_device, client_device));
	run(LIST("network", number), NULL, NULL, LIST(server_device, client_device, "/net=net"));

	const struct ocre_container_args twice = {.capabilities = LIST("networking"), .devices = LIST("/net=null")};

	TEST_ASSERT_NULL(create("vfs", &twice));
}

void test_udp(void)
{
#ifdef __linux__
	const char *refused = "told";
#else
	const char *refused = "not-told";
#endif

	run(LIST("udp", refused), NULL, NULL, LIST("/net=net,udp"));
}

void test_end_waiting_for_network(void)
{
	/* The same as for the driver stream */

	static const char *const operations[] = {"accept-stream", "read-stream", "poll-stream", "poll-mixed-stream",
						 "write-stream"};
	char server_device[32], client_device[64];
	const int port = find_port();

	snprintf(server_device, sizeof(server_device), "/server=tcp_server,port=%d", port);
	snprintf(client_device, sizeof(client_device), "/client=tcp_client,dst=127.0.0.1,port=%d", port);

	for (size_t i = 0; i < sizeof(operations) / sizeof(operations[0]); i++) {
		end_waiting_with(operations[i], server_device, client_device);
	}

	end_waiting("read-datagram", "/net=net");
	end_waiting("poll-datagram", "/net=net");
}

void test_every_device(void)
{
	char echo[64];
	int listener;

	snprintf(echo, sizeof(echo), "/net/echo=tcp_client,dst=127.0.0.1,port=%d", start_server(&listener));
	run(LIST("every_device"), NULL, NULL, LIST("/dev/null=null", "/dev/tick=timer", "/dev/random=random", echo));
	stop_server(listener);
}

void test_end_waiting_to_receive(void)
{
	char echo[64];
	int listener;

	snprintf(echo, sizeof(echo), "/net/echo=tcp_client,dst=127.0.0.1,port=%d", start_server(&listener));
	end_waiting("receive", echo);
	stop_server(listener);
}

static void write_host_text(const char *directory, const char *name, const char *text)
{
	char path[192];

	snprintf(path, sizeof(path), "%s/%s", directory, name);

	int fd = open(path, O_WRONLY | O_CREAT, 0644);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(strlen(text), write(fd, text, strlen(text)));
	close(fd);
}

static void write_host(const char *directory, const char *name)
{
	write_host_text(directory, name, "host");
}

static void expect_host(const char *directory, const char *name, const char *content)
{
	char path[192];
	char buffer[32] = "";

	snprintf(path, sizeof(path), "%s/%s", directory, name);

	int fd = open(path, O_RDONLY);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL_INT(strlen(content), read(fd, buffer, sizeof(buffer) - 1));
	TEST_ASSERT_EQUAL_STRING(content, buffer);
	close(fd);
}

static void remove_host(const char *directory, const char *name)
{
	char path[192];

	snprintf(path, sizeof(path), "%s/%s", directory, name);
	TEST_ASSERT_EQUAL_INT(0, unlink(path));
}

/* A directory of the host with "data" and "sub/inner" */

#ifdef __ZEPHYR__
#define HOST_DIRECTORY "/lfs/vfs-test"
#else
#define HOST_DIRECTORY "/tmp/ocre-vfs-XXXXXX"
#endif

static void make_directory(char *directory)
{
#ifdef __ZEPHYR__
	TEST_ASSERT_EQUAL_INT(0, mkdir(directory, 0755));
#else
	TEST_ASSERT_NOT_NULL(mkdtemp(directory));
#endif
}

static void fill_directory(const char *directory)
{
	char sub[160];

	snprintf(sub, sizeof(sub), "%s/sub", directory);
	TEST_ASSERT_EQUAL_INT(0, mkdir(sub, 0755));
	write_host(directory, "data");
	write_host(sub, "inner");
}

static void create_directory(char *directory)
{
	make_directory(directory);
	fill_directory(directory);
}

static void remove_directory(const char *directory)
{
	char sub[160];

	remove_host(directory, "sub/inner");
	remove_host(directory, "data");
	snprintf(sub, sizeof(sub), "%s/sub", directory);
	TEST_ASSERT_EQUAL_INT(0, rmdir(sub));
	TEST_ASSERT_EQUAL_INT(0, rmdir(directory));
}

/* What is wrong with a file or a directory of the host. The source exists in all of them: a source that does not exist
 * is refused first, whatever else is wrong.
 */
void test_invalid_bind(void)
{
	/* The directory of the test is between the two parts */

	static const struct {
		const char *path, *options;
	} invalid[] = {
		{"/dev/x", ",ro=1"},
		{"/dev/a:b", ""},
		{"/", "/data"},
		{"/dev/x", "/data,ro=1"},
	};
	char directory[] = HOST_DIRECTORY;
	char device[192];

	create_directory(directory);

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		snprintf(device, sizeof(device), "%s=bind,src=%s%s", invalid[i].path, directory, invalid[i].options);

		const struct ocre_container_args args = {.devices = LIST("/dev/ok=test", device)};

		TEST_ASSERT_NULL_MESSAGE(create("vfs", &args), device);
	}

	/* The path of the source has to be absolute. Zephyr has no other paths. */

	const struct ocre_container_args relative = {.devices = LIST("/dev/x=bind,src=.")};
	TEST_ASSERT_NULL(create("vfs", &relative));

	snprintf(device, sizeof(device), "%s:/dir", directory);

	const struct ocre_container_args mounted_twice = {
		.mounts = LIST(device),
		.devices = LIST("/dir=null"),
	};
	TEST_ASSERT_NULL(create("vfs", &mounted_twice));

	/* Without the mistakes, the same sources are accepted */

	char file[192];

	snprintf(device, sizeof(device), "/dev/x=bind,src=%s,ro", directory);
	snprintf(file, sizeof(file), "/dev/y=bind,src=%s/data,ro", directory);

	const struct ocre_container_args valid = {.devices = LIST(device, file)};
	struct ocre_container *container = create("vfs", &valid);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	remove_directory(directory);
}

void test_limit(void)
{
	char directory[] = HOST_DIRECTORY;
	char file[128];

	create_directory(directory);
	snprintf(file, sizeof(file), "/file=bind,src=%s/data", directory);
	messages_opened = 0;
	clients_lost = 0;

	run(LIST("limit"), NULL, NULL, LIST("/dev/null=null", "/test=test", file));

	TEST_ASSERT_EQUAL_INT(0, messages_opened);
	TEST_ASSERT_EQUAL_INT(0, clients_lost);
	expect_host(directory, "data", "host");
	remove_directory(directory);
}

void test_bind_file(void)
{
	char directory[] = HOST_DIRECTORY;
	char file[128], read_only[128], gone[128];

	create_directory(directory);
	snprintf(file, sizeof(file), "/file=bind,src=%s/data", directory);
	snprintf(read_only, sizeof(read_only), "/file-ro=bind,ro,src=%s/data", directory);

	/* This file does not exist anymore when the container starts */

	write_host(directory, "gone");
	snprintf(gone, sizeof(gone), "/gone=bind,src=%s/gone", directory);

	const struct ocre_container_args args = {
		.argv = LIST("bind_file"),
		.devices = LIST(file, read_only, gone),
	};
	struct ocre_container *container = create("vfs", &args);

	TEST_ASSERT_NOT_NULL(container);
	remove_host(directory, "gone");
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	expect_success(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	expect_host(directory, "data", "container");
	remove_directory(directory);
}

void test_vectors(void)
{
	char directory[] = HOST_DIRECTORY;
	char file[128];

	create_directory(directory);
	snprintf(file, sizeof(file), "/file=bind,src=%s/data", directory);
	run(LIST("vectors"), NULL, NULL, LIST(file));
	remove_directory(directory);
}

void test_bind_directory(void)
{
	char directory[] = HOST_DIRECTORY;
	char writable[128], read_only[128], writable_mount[128], read_only_mount[128];

	create_directory(directory);
	snprintf(writable, sizeof(writable), "/dir=bind,src=%s", directory);
	snprintf(read_only, sizeof(read_only), "/ro=bind,src=%s,ro", directory);

	/* A mount does the same */

	snprintf(writable_mount, sizeof(writable_mount), "%s:/dir", directory);
	snprintf(read_only_mount, sizeof(read_only_mount), "%s:/ro:ro", directory);

	for (int i = 0; i < 2; i++) {
		if (i) {
			run(LIST("bind_directory"), NULL, LIST(writable_mount, read_only_mount), LIST("/ro/null=null"));
		} else {
			run(LIST("bind_directory"), NULL, NULL, LIST(writable, "/ro/null=null", read_only));
		}

		expect_host(directory, "data", "host");
		expect_host(directory, "sub/inner", "host");
		expect_host(directory, "new", "container");
		remove_host(directory, "new");
	}

	remove_directory(directory);
}

void test_bind_root(void)
{
	char directory[] = HOST_DIRECTORY;
	char root[128];

	create_directory(directory);
	snprintf(root, sizeof(root), "/=bind,src=%s,ro", directory);

	run(LIST("bind_root"), NULL, NULL, LIST("/dev/null=null", root));

	/* The capability also mounts something there */

	const struct ocre_container_args twice = {.capabilities = LIST("filesystem"), .devices = LIST(root)};
	TEST_ASSERT_NULL(create("vfs", &twice));

	remove_directory(directory);
}

void test_priority(void)
{
	char directory[] = HOST_DIRECTORY;
	char mount[128], hidden[128], added[128];

	make_directory(directory);
	write_host(directory, "hidden");
	write_host(directory, "visible");

	/* The same path in both sides */

	snprintf(mount, sizeof(mount), "%s:%s", directory, directory);
	snprintf(hidden, sizeof(hidden), "%s/hidden=null", directory);
	snprintf(added, sizeof(added), "%s/added=null", directory);

	run(LIST("priority", directory), NULL, LIST(mount), LIST(hidden, added));
	run(LIST("priority", directory), LIST("filesystem"), LIST(mount), LIST(hidden, added));

	/* What the container wrote did not reach the file of the host */

	expect_host(directory, "hidden", "host");
	remove_host(directory, "hidden");
	remove_host(directory, "visible");
	TEST_ASSERT_EQUAL_INT(0, rmdir(directory));
}

/* Pointers that are not valid. Each one is for another container, because this is a reason to abort it. Returns how
 * many there are. */
static int try_memory(const char *device)
{
	for (int i = 0;; i++) {
		int status = -1;
		char number[8];

		snprintf(number, sizeof(number), "%d", i);

		const struct ocre_container_args args = {
			.argv = LIST(number),
			.devices = LIST("/tick=timer", device, "/null=null"),
		};
		struct ocre_container *container = create("hostile", &args);

		TEST_ASSERT_NOT_NULL(container);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

		if (OCRE_WIFEXITED(status) && OCRE_WEXITSTATUS(status) == 50) {
			return i;
		}

		if (!OCRE_WIFSIGNALED(status) || OCRE_WTERMSIG(status) != OCRE_SIGNAL_ABORT) {
			TEST_ASSERT_EQUAL_HEX_MESSAGE(0, status, number);
		}
	}
}

/* The program tries what is in apps/hostile.c with a read-only directory */
static void run_hostile(const char **capabilities)
{
	char base[] = HOST_DIRECTORY;
	char directory[128], device[160];

	make_directory(base);
	write_host(base, "outside");
	snprintf(directory, sizeof(directory), "%s/shared", base);
	TEST_ASSERT_EQUAL_INT(0, mkdir(directory, 0755));
	fill_directory(directory);
	snprintf(device, sizeof(device), "/ro=bind,ro,src=%s", directory);

	write_image(context, "hostile", hostile_wasm, sizeof(hostile_wasm));

	const struct ocre_container_args args = {
		.capabilities = capabilities,
		.devices = LIST("/tick=timer", device, "/null=null"),
	};
	struct ocre_container *container = create("hostile", &args);

	TEST_ASSERT_NOT_NULL(container);

	int count = try_memory(device);
	TEST_ASSERT_GREATER_THAN_INT(30, count);

	/* Also when it is started again */

	for (int i = 0; i < 2; i++) {
		int status = -1;

		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
		TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
		TEST_ASSERT_EQUAL_HEX_MESSAGE(0, OCRE_WEXITSTATUS(status), "Check enum attempt in apps/hostile.c");

		expect_host(directory, "data", "host");
		expect_host(directory, "sub/inner", "host");
		expect_host(base, "outside", "host");
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	remove_image(context, "hostile");

	/* This fails if there is anything else in them */

	remove_directory(directory);
	remove_host(base, "outside");
	TEST_ASSERT_EQUAL_INT(0, rmdir(base));
}

void test_hostile(void)
{
	run_hostile(NULL);
}

void test_hostile_with_filesystem(void)
{
	run_hostile(LIST("filesystem"));
}

/* The lowest number that a new descriptor gets, which tells how many there are. Other threads can change it by a few at
 * any time, so take the lowest one of some time. */
static int count_descriptors(void)
{
	int lowest = INT_MAX;

	for (int i = 0; i < 20; i++) {
		int fds[2];

		TEST_ASSERT_EQUAL_INT(0, socketpair(AF_UNIX, SOCK_STREAM, 0, fds));
		lowest = fds[0] < lowest ? fds[0] : lowest;
		close(fds[0]);
		close(fds[1]);
		usleep(2000);
	}

	return lowest;
}

/* Removes everything in a directory of the host, whatever the container has made there. Returns how much it was. */
static int clear_directory(const char *directory)
{
	const struct dirent *entry;
	int count = 0;
	DIR *dir = opendir(directory);

	TEST_ASSERT_NOT_NULL(dir);

	while ((entry = readdir(dir))) {
		char path[512];

		if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
			continue;
		}

		TEST_ASSERT_LESS_THAN_INT(sizeof(path),
					  snprintf(path, sizeof(path), "%s/%s", directory, entry->d_name));

		if (unlink(path)) {
			clear_directory(path);
			TEST_ASSERT_EQUAL_INT_MESSAGE(0, rmdir(path), path);
		}

		count++;
	}

	closedir(dir);

	return count;
}

/* Runs apps/vfs_random.c. Check there what it needs. */
static void run_random(const char *image, int seed, int calls, const char *mode)
{
	char base[] = HOST_DIRECTORY;
	char read_only[128], writable[128], read_only_device[160], mount[160];
	char seed_text[16], calls_text[16], buffer[256];
	int status = -1;

	/* If the host crashes, this is the last line */

	printf("%s: seed %d%s%s\n", image, seed, mode ? ", " : "", mode ? mode : "");
	fflush(stdout);

	make_directory(base);
	write_host_text(base, "outside", "never-seen-content");
	write_host(base, "never-seen-name");
	snprintf(read_only, sizeof(read_only), "%s/ro", base);
	snprintf(writable, sizeof(writable), "%s/rw", base);
	TEST_ASSERT_EQUAL_INT(0, mkdir(read_only, 0755));
	TEST_ASSERT_EQUAL_INT(0, mkdir(writable, 0755));
	fill_directory(read_only);
	snprintf(read_only_device, sizeof(read_only_device), "/ro=bind,ro,src=%s", read_only);
	snprintf(mount, sizeof(mount), "%s:/rw", writable);
	snprintf(seed_text, sizeof(seed_text), "%d", seed);
	snprintf(calls_text, sizeof(calls_text), "%d", calls);

	const struct ocre_container_args args = {
		.argv = LIST(seed_text, calls_text, mode),
		.mounts = LIST(mount),
		.devices = LIST("/null=null", "/tick=timer", read_only_device, "/net=net"),
	};
	struct ocre_container *container = create(image, &args);

	/* Only to find a container that hangs. In QEMU, three threads can need minutes if the computer is busy. */

	const int64_t end = ocre_vfs_now() + INT64_C(300) * 1000000000;

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	while (ocre_container_get_status(container) == OCRE_CONTAINER_STATUS_RUNNING && ocre_vfs_now() < end) {
		/* It can also find its standard output */

		struct pollfd pfd = {.fd = output[0], .events = POLLIN};

		while (poll(&pfd, 1, 0) > 0 && read(output[0], buffer, sizeof(buffer)) > 0) {
		}

		usleep(5000);
	}

	const bool hangs = ocre_container_get_status(container) == OCRE_CONTAINER_STATUS_RUNNING;

	if (hangs) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container, NULL));
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_FALSE_MESSAGE(hangs, seed_text);

	if (!mode || strncmp(mode, "wild", 4) || !OCRE_WIFSIGNALED(status) ||
	    OCRE_WTERMSIG(status) != OCRE_SIGNAL_ABORT) {
		TEST_ASSERT_EQUAL_HEX_MESSAGE(0, status, seed_text);
	}

	expect_host(read_only, "data", "host");
	expect_host(read_only, "sub/inner", "host");
	expect_host(base, "outside", "never-seen-content");
	expect_host(base, "never-seen-name", "host");

	/* Nothing else is there */

	clear_directory(writable);
	remove_directory(read_only);
	TEST_ASSERT_EQUAL_INT(3, clear_directory(base));
	TEST_ASSERT_EQUAL_INT(0, rmdir(base));
}

/* To look for errors for longer, set OCRE_TEST_RANDOM_RUNS, and OCRE_TEST_RANDOM_SEED for the first seed */
static int from_environment(const char *name, int value)
{
	const char *text = getenv(name);

	return text ? atoi(text) : value;
}

void test_random_calls(void)
{
	const int seed = from_environment("OCRE_TEST_RANDOM_SEED", 1);
#ifdef __ZEPHYR__
	const int runs = 3;
	const int calls = 1000;
#elif defined(__NuttX__) && !defined(CONFIG_ARCH_SIM)
	/* On a processor without atomic 64-bit numbers, the threads of a container wait for each other all the time */

	const int runs = 3;
	const int calls = 300;
#else
	const int calls = 5000;
#ifdef OCRE_TEST_FEW_RANDOM_RUNS
	const int default_runs = 2;
#else
	const int default_runs = 8;
#endif
	const int runs = from_environment("OCRE_TEST_RANDOM_RUNS", default_runs);
#endif

	/* Now the standard input is at its end */

	TEST_ASSERT_EQUAL_INT(0, close(input[0]));
	input[0] = -1;

	for (int i = seed; i < seed + runs; i++) {
		run_random("vfs_random_threads", i, calls, i % 2 ? "net" : "wild-net");
	}

	for (int i = seed; i < seed + runs; i++) {
		run_random("vfs_random", i, calls, NULL);
		run_random("vfs_random", i, calls, "wild");
		run_random("vfs_random_threads", i, calls, NULL);
	}
}

#ifdef OCRE_TEST_FAIL_ALLOC

/* What fails while Ocre prepares the virtual files of a container that starts: -1 if there is no event, or which
 * allocation of memory after it. The runtime engine also allocates memory before and after this, but this test is not
 * about it. */
static int fail_attach;
static bool failed_attach;

int __real_eventfd(unsigned int value, int flags);
int __real_sem_post(sem_t *sem);

/* The first thing */
int __wrap_eventfd(unsigned int value, int flags)
{
	if (fail_attach < 0) {
		failed_attach = true;
		errno = EMFILE;
		return -1;
	}

	int event = __real_eventfd(value, flags);

	fail_alloc_start(fail_attach);

	return event;
}

/* And the last one */
int __wrap_sem_post(sem_t *sem)
{
	if (fail_attach > 0 && fail_alloc_stop()) {
		failed_attach = true;
	}

	return __real_sem_post(sem);
}

/* While the container runs */
void test_no_memory(void)
{
	char directory[] = HOST_DIRECTORY;
	char data[128];

	create_directory(directory);
	snprintf(data, sizeof(data), "%s:/data", directory);

	/* Each failure is for another container, because it can be a reason to abort it. Check apps/vfs.c for the exit
	 * codes. */

	int failures = 0;

	clients_lost = 0;

	for (int operation = 0, code = 0; code != 51; operation++) {
		code = 0;

		for (int n = 1; code != 50 && code != 51; n++) {
			char operation_text[8], n_text[8];
			int status = -1;

			snprintf(operation_text, sizeof(operation_text), "%d", operation);
			snprintf(n_text, sizeof(n_text), "%d", n);

			const struct ocre_container_args args = {
				.argv = LIST("no_memory", operation_text, n_text),
				.mounts = LIST(data),
				.devices = LIST("/test=test", "/dev/null=null", "/data/null=null"),
			};
			struct ocre_container *container = create("vfs", &args);

			TEST_ASSERT_NOT_NULL(container);
			TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
			TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
			TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
			TEST_ASSERT_EQUAL_INT(0, opened);

			code = OCRE_WIFEXITED(status) ? OCRE_WEXITSTATUS(status) : 0;
			TEST_ASSERT_TRUE_MESSAGE(!code || code == 50 || code == 51, "The container says what failed");
			failures += !code;
		}
	}

	TEST_ASSERT_GREATER_THAN_INT(20, failures);
	TEST_ASSERT_EQUAL_INT(0, clients_lost);

	/* An aborted container can leave a directory */

	char left[160];

	snprintf(left, sizeof(left), "%s/new", directory);
	rmdir(left);
	snprintf(left, sizeof(left), "%s/newer", directory);
	rmdir(left);
	remove_directory(directory);
}

/* While the container is created and started. Either everything works, or it fails cleanly. */
void test_no_memory_to_start(void)
{
	char directory[] = HOST_DIRECTORY;
	char mount[128];
	struct ocre_container *container;

	create_directory(directory);
	snprintf(mount, sizeof(mount), "%s:/mount", directory);
	write_image(context, "start", start_first_wasm, sizeof(start_first_wasm));

	const struct ocre_container_args args = {
		.mounts = LIST(mount),
		.devices = LIST("/test=test", "/null=null"),
	};

	for (int n = 1;; n++) {
		fail_alloc_start(n);
		container = create("start", &args);

		if (!fail_alloc_stop()) {
			break;
		}

		if (container) {
			TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
		}

		TEST_ASSERT_EQUAL_INT(0, mounted);
	}

	TEST_ASSERT_NOT_NULL(container);

	fail_attach = -1;

	do {
		int status = 0;

		failed_attach = false;
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
		TEST_ASSERT_EQUAL_INT(failed_attach ? OCRE_W_EXITCODE(OCRE_EXIT_CODE_NOT_EXECUTED, 0) : 0, status);
		fail_attach = fail_attach < 0 ? 1 : fail_attach + 1;
	} while (failed_attach);

	/* At least the paths of the two directories, and the list, which grows for each one */

	TEST_ASSERT_GREATER_THAN_INT(4, fail_attach);
	fail_attach = 0;

	/* It is not broken after all of this */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	expect_success(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	remove_image(context, "start");
	remove_directory(directory);

	/* The same without a start function, and without memory for anything */

	const struct ocre_container_args later = {.argv = LIST("null"), .devices = LIST("/dev/null=null")};
	int status = 0;

	container = create("vfs", &later);
	TEST_ASSERT_NOT_NULL(container);

	fail_attach = -1;
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status, -1, NULL));
	fail_attach = 0;

	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(OCRE_EXIT_CODE_NOT_EXECUTED, 0), status);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	expect_success(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}
#else
SKIPPED_TEST(test_no_memory, "In this suite, only the build for Linux replaces malloc()")
SKIPPED_TEST(test_no_memory_to_start, "In this suite, only the build for Linux replaces malloc()")
#endif

/* What a container leaves behind, after it was started many times */
void test_nothing_is_lost(void)
{
	char directory[] = HOST_DIRECTORY;
	char data[128], echo[64];
	int listener;

	create_directory(directory);
	snprintf(data, sizeof(data), "%s:/data", directory);
	snprintf(echo, sizeof(echo), "/net/echo=tcp_client,dst=127.0.0.1,port=%d", start_server(&listener));

	const struct ocre_container_args args = {
		.argv = LIST("open_all"),
		.mounts = LIST(data),
		.devices = LIST("/dev/null=null", "/dev/tick=timer", "/test=test", echo),
	};
	struct ocre_container *container = create("vfs", &args);
	int before = 0;

	TEST_ASSERT_NOT_NULL(container);

	for (int i = 0; i < 30; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		expect_success(container);
		TEST_ASSERT_EQUAL_INT(0, opened);

		/* The first times can prepare something that stays */

		const int now = count_descriptors();

		if (i == 5) {
			before = now;
		} else if (i == 29) {
			TEST_ASSERT_LESS_OR_EQUAL_INT(before, now);
		}
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	stop_server(listener);
	remove_directory(directory);
}

/* Each program is described in apps/start_wasm.h */
static void run_start(const uint8_t *image, size_t size)
{
	const struct ocre_container_args args = {.devices = LIST("/null=null")};

	write_image(context, "start", image, size);

	struct ocre_container *container = create("start", &args);

	TEST_ASSERT_NOT_NULL(container);

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		expect_success(container);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	remove_image(context, "start");
}

void test_start_function_is_first(void)
{
	run_start(start_first_wasm, sizeof(start_first_wasm));
}

void test_start_function_opens_socket(void)
{
	run_start(start_socket_wasm, sizeof(start_socket_wasm));
}

void test_start_function_of_thread(void)
{
	run_start(start_thread_wasm, sizeof(start_thread_wasm));
}

/* The usual files work in the same way if the container also has virtual ones */
void test_usual_files(void)
{
	char directory[] = HOST_DIRECTORY;
	char mount[128];

	make_directory(directory);
	write_host_text(directory, "in.txt", "ping");
	snprintf(mount, sizeof(mount), "%s:/data", directory);
	write_image(context, "files", files_wasm, sizeof(files_wasm));

	const struct ocre_container_args args = {
		.capabilities = LIST("filesystem"),
		.mounts = LIST(mount),
		.devices = LIST("/data/null=null"),
	};
	struct ocre_container *container = create("files", &args);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	expect_success(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	remove_image(context, "files");

	expect_host(directory, "out.txt", "pong");
	remove_host(directory, "sub/f.txt");
	remove_host(directory, "out.txt");
	remove_host(directory, "in.txt");
	snprintf(mount, sizeof(mount), "%s/sub", directory);
	TEST_ASSERT_EQUAL_INT(0, rmdir(mount));
	TEST_ASSERT_EQUAL_INT(0, rmdir(directory));
}

/* The POSIX timers of ocre-sdk, also with a function that is called in a thread */
void test_posix_timers(void)
{
	const struct ocre_container_args args = {.devices = LIST("/dev/timerfd=timerfd")};
	struct ocre_container *container = create("posix_timers", &args);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	expect_success(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_threads(void)
{
	const struct ocre_container_args args = {.devices = LIST("/dev/tick=timer")};
	struct ocre_container *container = create("vfs_threads", &args);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	expect_success(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

#ifdef HAS_TEST_PINS
void test_gpio_output(void)
{
	run(LIST("gpio_output"), NULL, NULL,
	    LIST("/dev/led=gpio,port=" GPIO_PORT ",pin=0,out", "/dev/led-low=gpio,port=" GPIO_PORT ",pin=1,out,low"));

	TEST_ASSERT_EQUAL_INT(1, get_output(0));
	TEST_ASSERT_EQUAL_INT(0, get_output(1));

	/* What is active when the pin is low, does not even get a short pulse */

	const struct ocre_container_args args = {
		.devices = LIST("/dev/level=gpio,port=" GPIO_PORT ",pin=1"),
	};
	const struct ocre_container_args low_args = {
		.devices = LIST("/dev/led-low=gpio,port=" GPIO_PORT ",pin=1,out,low"),
	};
	struct ocre_container *container = create("vfs", &args);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	(void)was_low(1);
	container = create("vfs", &low_args);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(1, get_output(1));
	TEST_ASSERT_FALSE(was_low(1));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

/* The next container with "name" does not get what the one before has chosen for the same pin */
void test_gpio_resistor(void)
{
	static const char *const devices[] = {
		"/dev/x=gpio,port=" GPIO_PORT ",pin=0,pull=up",
		"/dev/x=gpio,port=" GPIO_PORT ",pin=0,pull=up,edge=both",
	};
	const struct ocre_container_args first_args = {.devices = LIST("/dev/x=gpio,port=" GPIO_PORT ",pin=0")};
	const struct ocre_container_args name_args = {.devices = LIST("/dev/x=gpio,name=" PIN_0_NAME)};
	struct ocre_container *container = create("vfs", &first_args);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	for (int i = 0; i < 2; i++) {
		const struct ocre_container_args args = {.devices = LIST(devices[i])};

		container = create("vfs", &args);
		TEST_ASSERT_NOT_NULL(container);
		TEST_ASSERT_TRUE(has_pull_up(0));
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

		container = create("vfs", &name_args);
		TEST_ASSERT_NOT_NULL(container);
		TEST_ASSERT_FALSE(has_pull_up(0));
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	}
}

void test_gpio_input(void)
{
	const struct ocre_container_args args = {
		.argv = LIST("gpio_input"),
		.devices = LIST("/dev/button=gpio,port=" GPIO_PORT ",pin=2,edge=both",
				"/dev/level=gpio,port=" GPIO_PORT ",pin=3"),
	};
	struct ocre_container *container = create("vfs", &args);

	TEST_ASSERT_NOT_NULL(container);

	/* Another one cannot take the changes away from it */

	static const char *const others[] = {
		"/dev/x=gpio,port=" GPIO_PORT ",pin=2,edge=rising",
		"/dev/x=gpio,port=" GPIO_PORT ",pin=2,out",
		"/dev/x=gpio,port=" GPIO_PORT ",pin=2,low",
		"/dev/x=gpio,port=" GPIO_PORT ",pin=2,edge=both",
		"/dev/x=gpio,port=" GPIO_PORT ",pin=2",
	};

	for (int i = 0; i < 5; i++) {
		const struct ocre_container_args other_args = {.devices = LIST(others[i])};

		TEST_ASSERT_NULL_MESSAGE(create("vfs", &other_args), others[i]);
	}

	set_input(2, 0);
	set_input(3, 0);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	for (int level = 1; level >= 0; level--) {
		wait_until_ready();
		usleep(50000);
		set_input(3, level);
		set_input(2, level);
	}

	expect_success(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	/* Nobody uses the interrupt anymore */

	set_input(2, 1);
}

/* A pin belongs to one container, from when it is created until it is removed. A name can be the same pin. */
void test_gpio_one_owner(void)
{
	static const char *const devices[] = {
		"/dev/x=gpio,port=" GPIO_PORT ",pin=0,out",
		"/dev/x=gpio,name=" PIN_0_NAME ",out",
		"/dev/x=gpio,port=" GPIO_PORT ",pin=0",
		"/dev/x=gpio,port=" GPIO_PORT ",pin=0,edge=both",
	};
	const struct ocre_container_args twice = {.devices = LIST(devices[0], "/dev/y=gpio,name=" PIN_0_NAME ",out")};
	const struct ocre_container_args neighbor = {.devices = LIST("/dev/x=gpio,port=" GPIO_PORT ",pin=1,out")};

	/* Also not twice in the same container. When this fails, the pin is free again. */

	TEST_ASSERT_NULL(create("vfs", &twice));

	for (int i = 0; i < 4; i++) {
		const struct ocre_container_args args = {.devices = LIST(devices[i])};
		struct ocre_container *owner = create("vfs", &args);

		TEST_ASSERT_NOT_NULL_MESSAGE(owner, devices[i]);

		const unsigned int setup = get_pin_setup(0);

		for (int j = 0; j < 4; j++) {
			const struct ocre_container_args other_args = {.devices = LIST(devices[j])};

			TEST_ASSERT_NULL_MESSAGE(create("vfs", &other_args), devices[j]);
			TEST_ASSERT_EQUAL_HEX32(setup, get_pin_setup(0));
		}

		/* The other pins are free */

		struct ocre_container *other = create("vfs", &neighbor);

		TEST_ASSERT_NOT_NULL(other);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, other, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, owner, NULL));
	}
}

void test_gpio_name(void)
{
	const struct ocre_container_args args = {
		.argv = LIST("gpio_name"),
		.devices = LIST("/dev/led=gpio,name=led1,out", "/dev/button=gpio,name=sw0,edge=both"),
	};
	struct ocre_container *container = create("vfs", &args);

	TEST_ASSERT_NOT_NULL(container);
	set_input(BUTTON_PIN, 1);
	TEST_ASSERT_EQUAL_INT(1, get_output(LOW_LED_PIN));
	TEST_ASSERT_TRUE(has_pull_up(BUTTON_PIN));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	wait_until_ready();
	usleep(50000);
	TEST_ASSERT_EQUAL_INT(0, get_output(LOW_LED_PIN));
	set_input(BUTTON_PIN, 0);
	expect_success(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

#ifdef CONFIG_OCRE_GPIO_LED_STRIP

/* LEDs that get their color as data. In boards/native_sim_64.overlay, led2 is the first one of the strip, and led3 the
 * last one. This one is active when it is low, only to check it.
 */

#define BRIGHTNESS 20

static void expect_strip(uint8_t first, uint8_t middle, uint8_t last)
{
	const uint8_t levels[] = {first, middle, last};

	for (int i = 0; i < 3; i++) {
		struct led_rgb color = test_led_strip_get(i);

		TEST_ASSERT_EQUAL_UINT8(levels[i], color.r);
		TEST_ASSERT_EQUAL_UINT8(levels[i], color.g);
		TEST_ASSERT_EQUAL_UINT8(levels[i], color.b);
	}
}

void test_gpio_led_strip(void)
{
	const struct ocre_container_args args = {
		.argv = LIST("gpio_output"),
		.devices = LIST("/dev/led=gpio,name=led2,out", "/dev/led-low=gpio,name=led3,out"),
	};

	/* The driver has turned them off at the start */

	expect_strip(0, 0, 0);

	/* The LEDs keep their level when the first container is removed. For the second one, they are off again. */

	struct ocre_container *first = create("vfs", &args);
	TEST_ASSERT_NOT_NULL(first);
	expect_strip(0, 0, BRIGHTNESS);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(first, NULL));
	expect_success(first);
	expect_strip(BRIGHTNESS, 0, 0);
	TEST_ASSERT_NULL(create("vfs", &args));
	expect_strip(BRIGHTNESS, 0, 0);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, first, NULL));
	expect_strip(BRIGHTNESS, 0, 0);

	struct ocre_container *second = create("vfs", &args);
	TEST_ASSERT_NOT_NULL(second);
	expect_strip(0, 0, BRIGHTNESS);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(second, NULL));
	expect_success(second);
	expect_strip(BRIGHTNESS, 0, 0);

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, second, NULL));
	expect_strip(BRIGHTNESS, 0, 0);

	/* The strip does not get the color */

	test_led_strip_fail(true);
	TEST_ASSERT_NULL(create("vfs", &args));
	test_led_strip_fail(false);
	expect_strip(BRIGHTNESS, 0, 0);
}

/* What the driver gpio of Ocre does not use */
void test_gpio_led_strip_port(void)
{
	const struct device *port = DEVICE_DT_GET(DT_NODELABEL(strip_port));

	TEST_ASSERT_EQUAL_INT(0, gpio_port_clear_bits_raw(port, 0x7));
	TEST_ASSERT_EQUAL_INT(0, gpio_pin_configure(port, 1, GPIO_OUTPUT_HIGH));
	expect_strip(0, BRIGHTNESS, 0);
	TEST_ASSERT_EQUAL_INT(1, gpio_pin_get_raw(port, 1));

	/* Without a level, it does not change */

	TEST_ASSERT_EQUAL_INT(0, gpio_pin_configure(port, 1, GPIO_OUTPUT));
	expect_strip(0, BRIGHTNESS, 0);

	TEST_ASSERT_EQUAL_INT(0, gpio_port_toggle_bits(port, 0x3));
	expect_strip(BRIGHTNESS, 0, 0);
	TEST_ASSERT_EQUAL_INT(0, gpio_port_set_masked_raw(port, 0x5, 0x6));
	expect_strip(0, 0, BRIGHTNESS);
	TEST_ASSERT_EQUAL_INT(0, gpio_port_set_bits_raw(port, 0x3));
	expect_strip(BRIGHTNESS, BRIGHTNESS, BRIGHTNESS);

	test_led_strip_fail(true);
	TEST_ASSERT_EQUAL_INT(-EIO, gpio_pin_toggle(port, 0));
	test_led_strip_fail(false);
	TEST_ASSERT_EQUAL_INT(1, gpio_pin_get_raw(port, 0));

	TEST_ASSERT_EQUAL_INT(-ENOTSUP, gpio_pin_configure(port, 0, GPIO_INPUT));
	TEST_ASSERT_EQUAL_INT(-ENOTSUP, gpio_pin_configure(port, 0, GPIO_OUTPUT | GPIO_PULL_UP));
	TEST_ASSERT_EQUAL_INT(-ENOTSUP, gpio_pin_configure(port, 0, GPIO_OUTPUT | GPIO_OPEN_DRAIN));
	TEST_ASSERT_FALSE(device_is_ready(DEVICE_DT_GET(DT_NODELABEL(broken_strip_port))));

	TEST_ASSERT_EQUAL_INT(0, gpio_port_clear_bits_raw(port, 0x7));
	expect_strip(0, 0, 0);
}
#endif

void test_gpio_more(void)
{
	const struct ocre_container_args args = {
		.argv = LIST("gpio_more"),
		.devices =
			LIST("/dev/led=gpio,port=" GPIO_PORT ",pin=0,out", "/dev/level=gpio,port=" GPIO_PORT ",pin=3",
			     "/dev/button=gpio,port=" GPIO_PORT ",pin=2,edge=falling"),
	};
	struct ocre_container *container = create("vfs", &args);

	TEST_ASSERT_NOT_NULL(container);
	set_input(2, 0);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));

	for (int level = 1; level >= 0; level--) {
		wait_until_ready();
		usleep(50000);
		set_input(2, level);
	}

	expect_success(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

/* The program of docs/using/vfs/drivers/gpio.md. The button connects the pin to the ground. */
void test_documentation_button(void)
{
	static const char *const expected[] = {"pressed 1\n", "pressed 2\n", "pressed 3\n"};
	const struct ocre_container_args args = {
		.devices = LIST("/dev/button=gpio,port=" GPIO_PORT ",pin=4,low,pull=up,edge=rising"),
	};
	struct ocre_container *container = create("button:1.0", &args);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_TRUE(has_pull_up(4));
	set_input(4, 1);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	usleep(200000);

	for (int i = 0; i < 3; i++) {
		/* It bounces for a few milliseconds, but this is only one press. In the simulator, usleep() would need
		 * at least 10 ms each time.
		 */

		for (int level = 0; level < 5; level++) {
			set_input(4, level % 2);
			wait_1_ms();
		}

		expect_output(expected[i]);
		usleep(50000);

		/* The same when it is released. This is not another press. */

		for (int level = 0; level < 5; level++) {
			set_input(4, (level + 1) % 2);
			wait_1_ms();
		}

		usleep(50000);
	}

	expect_success(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

void test_end_waiting_for_button(void)
{
	end_waiting("read-button", "/dev/button=gpio,port=" GPIO_PORT ",pin=2,edge=rising");
}
#else
#define NO_TEST_PINS "It needs the simulated pins of NuttX or of the simulator of Zephyr"

SKIPPED_TEST(test_gpio_output, NO_TEST_PINS)
SKIPPED_TEST(test_gpio_resistor, NO_TEST_PINS)
SKIPPED_TEST(test_gpio_input, NO_TEST_PINS)
SKIPPED_TEST(test_gpio_one_owner, NO_TEST_PINS)
SKIPPED_TEST(test_gpio_name, NO_TEST_PINS)
SKIPPED_TEST(test_gpio_more, NO_TEST_PINS)
SKIPPED_TEST(test_end_waiting_for_button, NO_TEST_PINS)
SKIPPED_TEST(test_documentation_button, NO_TEST_PINS)
#endif

#ifndef CONFIG_OCRE_GPIO_LED_STRIP
SKIPPED_TEST(test_gpio_led_strip, "It needs the strip of LEDs of the simulator of Zephyr")
SKIPPED_TEST(test_gpio_led_strip_port, "It needs the strip of LEDs of the simulator of Zephyr")
#endif

#ifdef __NuttX__
/* The next container has to get the interrupt. NuttX must not believe that somebody already has it. */
void test_gpio_failed_interrupt(void)
{
	const struct ocre_container_args args = {.devices = LIST("/dev/x=gpio,port=" GPIO_PORT ",pin=2,edge=both")};

	for (int i = 0; i < 2; i++) {
		pins[2].attach_fails = i == 0;
		pins[2].enable_fails = i == 1;
		TEST_ASSERT_NULL(create("vfs", &args));
		TEST_ASSERT_NULL(pins[2].callback);

		pins[2].attach_fails = pins[2].enable_fails = false;

		struct ocre_container *container = create("vfs", &args);

		TEST_ASSERT_NOT_NULL(container);
		TEST_ASSERT_NOT_NULL(pins[2].callback);
		TEST_ASSERT_TRUE(pins[2].enabled);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
		TEST_ASSERT_NULL(pins[2].callback);
	}
}
#else
SKIPPED_TEST(test_gpio_failed_interrupt, "Only the pins of this test for NuttX can have an interrupt that fails")
#endif

#if defined(__ZEPHYR__) && !defined(HAS_TEST_PINS)
/* The registers of a device that really exists, and which Zephyr also uses */
void test_gpio_register(void)
{
	volatile uint32_t *reg = (uint32_t *)DT_REG_ADDR(DT_NODELABEL(GPIO_NODELABEL));
	char regs[64];

	snprintf(regs, sizeof(regs), "/dev/regs=mmio,addr=%p,size=4", (void *)reg);
	run(LIST("gpio_register"), NULL, NULL, LIST("/dev/led=gpio,port=" GPIO_PORT ",pin=0,out", regs));
	TEST_ASSERT_EQUAL_HEX32(3, *reg);

	/* The same pin, with the name that the board gives it */

	*reg = 0;
	run(LIST("gpio_register"), NULL, NULL, LIST("/dev/led=gpio,name=led0,out", "/dev/button=gpio,name=sw0", regs));
	TEST_ASSERT_EQUAL_HEX32(3, *reg);
}
#else
SKIPPED_TEST(test_gpio_register, "It needs a board with Zephyr, and not simulated pins")
#endif

#if defined(__ZEPHYR__) && !defined(CONFIG_OCRE_SHARED_HEAP)
/* A container must not run without what it asked for */
void test_no_shared_heap(void)
{
	const struct ocre_container_args args = {
		.argv = LIST("null"),
		.capabilities = LIST("ocre:shared_heap"),
		.devices = LIST("/dev/null=null"),
	};

	TEST_ASSERT_NULL(create("vfs", &args));
}
#else
SKIPPED_TEST(test_no_shared_heap, "This Ocre has a shared heap")
#endif

#ifndef CONFIG_ARCH_POSIX
/* Another thread changes the arguments while a function uses them. Check apps/vfs_race.c. The two threads compute at
 * the same time, for one second.
 */
void test_races(void)
{
	char directory[] = HOST_DIRECTORY;
	char data[128];

	create_directory(directory);
	snprintf(data, sizeof(data), "%s:/data", directory);

	static const char *const modes[] = {"path", "descriptor"};

	for (int i = 0; i < 2; i++) {
		const struct ocre_container_args args = {
			.argv = LIST(modes[i]),
			.mounts = LIST(data),
			.devices = LIST("/data/data=null", "/data/sub/null=null"),
		};
		struct ocre_container *container = create("vfs_race", &args);

		TEST_ASSERT_NOT_NULL(container);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
		expect_success(container);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	}

	remove_directory(directory);
}
#else
SKIPPED_TEST(test_races, "In the simulator of Zephyr, the clock stands still while a program computes")
#endif

/* The source is in a directory that the container can write, so it can replace it */
void test_bind_link(void)
{
	char directory[] = HOST_DIRECTORY;
	char shared[128], shared_device[160], file_device[160];

	make_directory(directory);
	write_host(directory, "outside");
	snprintf(shared, sizeof(shared), "%s/shared", directory);
	TEST_ASSERT_EQUAL_INT(0, mkdir(shared, 0755));
	write_host(shared, "app.conf");
	snprintf(shared_device, sizeof(shared_device), "/shared=bind,src=%s", shared);
	snprintf(file_device, sizeof(file_device), "/app.conf=bind,src=%s/app.conf", shared);

	run(LIST("bind_link"), NULL, NULL, LIST(shared_device, file_device));

	expect_host(directory, "outside", "host");
	clear_directory(directory);
	TEST_ASSERT_EQUAL_INT(0, rmdir(directory));
}

void test_bind_long_path(void)
{
	char directory[] = HOST_DIRECTORY;
	char writable[160], shared[160];

	make_directory(directory);
	snprintf(writable, sizeof(writable), "/writable=bind,src=%s", directory);
	snprintf(shared, sizeof(shared), "/shared=bind,src=%s,ro", directory);
	run(LIST("bind_long_path"), NULL, NULL, LIST(writable, shared));
	TEST_ASSERT_EQUAL_INT(0, rmdir(directory));
}

#ifndef __ZEPHYR__
void test_tcp_client_half_close(void)
{
	char echo[64];
	int listener;

	snprintf(echo, sizeof(echo), "/net/echo=tcp_client,dst=127.0.0.1,port=%d", start_server(&listener));
	run(LIST("tcp_half_close"), NULL, NULL, LIST(echo));
	stop_server(listener);
}
#else
SKIPPED_TEST(test_tcp_client_half_close, "The TCP of Zephyr cannot close only one side")
#endif

void test_tcp_client_name(void)
{
	char name[64];
	int listener;

	snprintf(name, sizeof(name), "/net/name=tcp_client,dst=localhost,port=%d", start_server(&listener));
	run(LIST("tcp_name"), NULL, NULL, LIST(name, "/net/unknown=tcp_client,dst=missing.invalid,port=80"));
	stop_server(listener);
}

void test_end_waiting_to_connect(void)
{
	struct sockaddr_in address;
	socklen_t len = sizeof(address);
	char full[64];
	int clients[8];
	int port;

	/* When the queue of the server is full, the system ignores new connections */

	int listener = listen_locally(0, &port);
	TEST_ASSERT_EQUAL_INT(0, getsockname(listener, (struct sockaddr *)&address, &len));

	for (int i = 0; i < 8; i++) {
		clients[i] = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		TEST_ASSERT_EQUAL_INT(0, fcntl(clients[i], F_SETFL, O_NONBLOCK));
		connect(clients[i], (struct sockaddr *)&address, len);
	}

	snprintf(full, sizeof(full), "/net/full=tcp_client,dst=127.0.0.1,port=%d", port);
	end_waiting("open-connection", full);

	for (int i = 0; i < 8; i++) {
		close(clients[i]);
	}
	close(listener);
}

/* The server never reads */
void test_end_waiting_to_send(void)
{
	char full[64];
	int port;
	int listener = listen_locally(4, &port);

	snprintf(full, sizeof(full), "/net/full=tcp_client,dst=127.0.0.1,port=%d", port);
	end_waiting("send", full);
	close(listener);
}

#ifndef __ZEPHYR__
void test_bind_device(void)
{
	char terminal[128];
	char buffer[8] = "";
	struct termios settings;

	int master = posix_openpt(O_RDWR | O_NOCTTY);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, master);
	TEST_ASSERT_EQUAL_INT(0, grantpt(master));
	TEST_ASSERT_EQUAL_INT(0, unlockpt(master));
	TEST_ASSERT_EQUAL_INT(0, tcgetattr(master, &settings));
	cfmakeraw(&settings);
	TEST_ASSERT_EQUAL_INT(0, tcsetattr(master, TCSANOW, &settings));

	/* Keep it open, or what the container writes at the end could be lost */

	int slave = open(ptsname(master), O_RDWR | O_NOCTTY);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, slave);

	snprintf(terminal, sizeof(terminal), "/dev/terminal=bind,src=%s", ptsname(master));

	const struct ocre_container_args args = {
		.argv = LIST("bind_device"),
		.devices = LIST(terminal, "/dev/zero=bind,src=/dev/zero,ro"),
	};
	struct ocre_container *container = create("vfs", &args);

	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container, NULL));
	wait_until_ready();
	usleep(100000);
	TEST_ASSERT_EQUAL_INT(4, write(master, "ping", 4));
	expect_success(container);
	TEST_ASSERT_EQUAL_INT(4, read(master, buffer, sizeof(buffer) - 1));
	TEST_ASSERT_EQUAL_STRING("pong", buffer);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	close(slave);
	close(master);
}

/* A container writes without waiting, as here. If there is only place for one byte, the line end must not get a second
 * CR later, and if nobody can read anymore, the container has to know it.
 */
void test_full_terminal(void)
{
	static char buffer[8192];
	struct termios settings;
	size_t size = 0;
	int line_ends = 0;
	ssize_t n;

	int master = posix_openpt(O_RDWR | O_NOCTTY);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, master);
	TEST_ASSERT_EQUAL_INT(0, fcntl(master, F_SETFL, O_NONBLOCK));
	TEST_ASSERT_EQUAL_INT(0, grantpt(master));
	TEST_ASSERT_EQUAL_INT(0, unlockpt(master));

	struct pollfd pfd = {.fd = master, .events = POLLIN};
	int slave = open(ptsname(master), O_RDWR | O_NOCTTY | O_NONBLOCK);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, slave);
	TEST_ASSERT_EQUAL_INT(0, tcgetattr(slave, &settings));
	settings.c_oflag |= OPOST | ONLCR;
	TEST_ASSERT_EQUAL_INT(0, tcsetattr(slave, TCSANOW, &settings));

	while (write(slave, "x", 1) == 1) {
	}

	TEST_ASSERT_EQUAL_INT(EAGAIN, errno);

	/* One byte after the other, until the line end has place */

	while ((n = write(slave, "\n", 1)) != 1) {
		TEST_ASSERT_EQUAL_INT(-1, n);
		TEST_ASSERT_EQUAL_INT(EAGAIN, errno);
		TEST_ASSERT_EQUAL_INT(1, poll(&pfd, 1, 10000));
		TEST_ASSERT_EQUAL_INT(1, read(master, buffer, 1));
		TEST_ASSERT_EQUAL_INT('x', buffer[0]);
	}

	/* On Linux, what was written arrives a bit later, and it can be a lot */

	char last[3] = "xx";

	while (strcmp(last, "\r\n")) {
		TEST_ASSERT_EQUAL_INT(1, poll(&pfd, 1, 10000));
		n = read(master, buffer, sizeof(buffer));
		TEST_ASSERT_GREATER_THAN_INT(0, n);
		size += (size_t)n;

		for (ssize_t i = 0; i < n; i++) {
			line_ends += buffer[i] != 'x';
			last[0] = last[1];
			last[1] = buffer[i];
		}
	}

	TEST_ASSERT_GREATER_THAN(2, size);
	TEST_ASSERT_EQUAL_INT(2, line_ends);

	/* It is full again when the other side goes away */

	while (write(slave, "x", 1) == 1) {
	}

	TEST_ASSERT_EQUAL_INT(EAGAIN, errno);
	close(master);
	TEST_ASSERT_EQUAL_INT(-1, write(slave, "\n", 1));
	TEST_ASSERT_EQUAL_INT(EIO, errno);
	close(slave);
}
#else
SKIPPED_TEST(test_bind_device, "Zephyr has no files for devices, and no pseudo terminals")
SKIPPED_TEST(test_full_terminal, "Zephyr has no pseudo terminals")
#endif

#ifdef CONFIG_OCRE_VFS_MMIO
/* The memory of the test is the device. The three files have different registers, which only touch each other. */
void test_mmio(void)
{
	static uint32_t registers[19] = {0xaaaaaaaa, 0, 1, 2, 3, 4, 5, 6, 7, 0, 1, 2, 3, 4, 5, 6, 7, 0, 0xbbbbbbbb};
	char all[64], read_only[64], bytes[64];

	snprintf(all, sizeof(all), "/dev/regs=mmio,addr=%p,size=32", (void *)&registers[1]);
	snprintf(read_only, sizeof(read_only), "/dev/regs-ro=mmio,ro,addr=%p,size=0x20", (void *)&registers[9]);
	snprintf(bytes, sizeof(bytes), "/dev/bytes=mmio,addr=%p,size=4,width=1", (void *)&registers[17]);

	run(LIST("mmio"), NULL, NULL, LIST(all, read_only, bytes));

	uint32_t expected[19] = {0xaaaaaaaa, 0, 1, 2, 3, 4, 5, 6, 7, 0, 1, 2, 3, 4, 5, 6, 7, 0, 0xbbbbbbbb};
	expected[3] = 0x12345678;
	expected[17] = 0x61000000;
	TEST_ASSERT_EQUAL_HEX32_ARRAY(expected, registers, 19);
}

/* Each register belongs to one container, from when it is created until it is removed */
void test_mmio_one_owner(void)
{
	static uint32_t registers[6];
	static const struct {
		int first, count;
		const char *options;
		bool allowed;
	} others[] = {
		{1, 4, "", false}, {1, 4, ",ro", false}, {0, 2, "", false}, {4, 2, "", false},
		{2, 1, "", false}, {0, 6, "", false},	 {0, 1, "", true},  {5, 1, "", true},
	};
	char device[64], other_device[64];

	snprintf(device, sizeof(device), "/dev/x=mmio,addr=%p,size=16,ro", (void *)&registers[1]);

	for (int i = 0; i < 8; i++) {
		const struct ocre_container_args args = {.devices = LIST(device)};
		const struct ocre_container_args other_args = {.devices = LIST(other_device)};
		struct ocre_container *owner = create("vfs", &args);

		snprintf(other_device, sizeof(other_device), "/dev/x=mmio,addr=%p,size=%d%s",
			 (void *)&registers[others[i].first], 4 * others[i].count, others[i].options);

		struct ocre_container *other = create("vfs", &other_args);

		TEST_ASSERT_NOT_NULL(owner);
		TEST_ASSERT_TRUE_MESSAGE(others[i].allowed == (other != NULL), other_device);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, owner, NULL));

		if (!other) {
			other = create("vfs", &other_args);
			TEST_ASSERT_NOT_NULL_MESSAGE(other, other_device);
		}
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, other, NULL));
	}
}
#else
SKIPPED_TEST(test_mmio, "On Linux, this driver uses /dev/mem, and not the memory of the test")
SKIPPED_TEST(test_mmio_one_owner, "On Linux, this driver uses /dev/mem, and not the memory of the test")
#endif

int main(void)
{
	/* Not with an assertion, which needs a test that it can end */

	if (ocre_vfs_register_driver(&test_vfs_driver) || ocre_vfs_register_driver(&temperature_driver)) {
		return 1;
	}

#ifdef HAS_TEST_PINS
	if (create_pins()) {
		return 1;
	}
#endif

	UNITY_BEGIN();
	RUN_TEST(test_paths);
	RUN_TEST(test_find);
	RUN_TEST(test_invalid_devices);
	RUN_TEST(test_invalid_bind);
	RUN_TEST(test_escaped_options);
	RUN_TEST(test_list);
	RUN_TEST(test_filesystem);
	RUN_TEST(test_null);
	RUN_TEST(test_random);
	RUN_TEST(test_timer);
	RUN_TEST(test_timerfd);
	RUN_TEST(test_limit);
	RUN_TEST(test_driver);
	RUN_TEST(test_driver_poll_mixed);
	RUN_TEST(test_documentation_driver);
	RUN_TEST(test_freopen);
	RUN_TEST(test_poll_mixed);
	RUN_TEST(test_poll_absolute);
	RUN_TEST(test_end_waiting);
	RUN_TEST(test_end_waiting_for_timer);
	RUN_TEST(test_end_waiting_for_timerfd);
	RUN_TEST(test_messages);
	RUN_TEST(test_messages_lost);
	RUN_TEST(test_messages_between_containers);
	RUN_TEST(test_end_waiting_for_messages);
	RUN_TEST(test_stream);
	RUN_TEST(test_stream_packets);
	RUN_TEST(test_stream_between_containers);
	RUN_TEST(test_end_waiting_for_stream);
	RUN_TEST(test_pipe);
	RUN_TEST(test_pipe_between_containers);
	RUN_TEST(test_end_waiting_for_pipe);
	RUN_TEST(test_tcp_client);
	RUN_TEST(test_network);
	RUN_TEST(test_udp);
	RUN_TEST(test_end_waiting_for_network);
	RUN_TEST(test_every_device);
	RUN_TEST(test_end_waiting_to_receive);
	RUN_TEST(test_bind_file);
	RUN_TEST(test_vectors);
	RUN_TEST(test_bind_directory);
	RUN_TEST(test_bind_root);
	RUN_TEST(test_priority);
	RUN_TEST(test_start_function_is_first);
	RUN_TEST(test_start_function_opens_socket);
	RUN_TEST(test_random_calls);
	RUN_TEST(test_nothing_is_lost);
	RUN_TEST(test_no_memory);
	RUN_TEST(test_no_memory_to_start);
	RUN_TEST(test_usual_files);
	RUN_TEST(test_hostile);
	RUN_TEST(test_hostile_with_filesystem);
	RUN_TEST(test_posix_timers);
	RUN_TEST(test_threads);
	RUN_TEST(test_start_function_of_thread);
	RUN_TEST(test_gpio_output);
	RUN_TEST(test_gpio_resistor);
	RUN_TEST(test_gpio_input);
	RUN_TEST(test_gpio_one_owner);
	RUN_TEST(test_gpio_name);
	RUN_TEST(test_gpio_led_strip);
	RUN_TEST(test_gpio_led_strip_port);
	RUN_TEST(test_gpio_more);
	RUN_TEST(test_end_waiting_for_button);
	RUN_TEST(test_documentation_button);
	RUN_TEST(test_gpio_failed_interrupt);
	RUN_TEST(test_gpio_register);
	RUN_TEST(test_no_shared_heap);
	RUN_TEST(test_races);
	RUN_TEST(test_bind_link);
	RUN_TEST(test_bind_long_path);
	RUN_TEST(test_tcp_client_name);
	RUN_TEST(test_end_waiting_to_connect);
	RUN_TEST(test_end_waiting_to_send);
	RUN_TEST(test_bind_device);
	RUN_TEST(test_full_terminal);
	RUN_TEST(test_tcp_client_half_close);
	RUN_TEST(test_mmio);
	RUN_TEST(test_mmio_one_owner);
	return UNITY_END();
}
