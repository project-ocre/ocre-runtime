/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The core of the virtual files, with a driver that does what the tests say */

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/vfs.h>
#include "../../../src/vfs/vfs_container.h"

#include "fail_alloc.h"
#include "worker.h"

#define LIST(...)  ((const char *[]){__VA_ARGS__, NULL})
#define READ_WRITE (OCRE_VFS_READ | OCRE_VFS_WRITE)
#define MS	   1000000

/* What the driver answers, and what it saw. The threads of a test only use it while the core calls the driver, except
 * for the ones that are atomic. */

static struct {
	int mount_result;
	const char *mount_error; /* What it tells if it fails, or NULL */
	const char *directory;
	bool read_only;
	int open_result;
	int poll_result; /* Atomic */
	int read_result; /* Atomic */
	int accept_result;
	int sync_result;
	int64_t timeout;

	int mounted;
	int opened;
	int reads; /* Atomic */
	int syncs;
	int inside;  /* Atomic */
	bool broken; /* Atomic. The core did not keep a rule */
	uint64_t offset;
	uint64_t offsets; /* The sum of the ones to write */
	size_t size;
	int flags;
	char path[64];
	char value[64];
	struct ocre_vfs_file *last; /* Atomic. The last one that open() got */
} driver;

static struct ocre_vfs *vfs;
static bool gives_up;

/* The functions of the driver also run in the threads of a test, where an assertion cannot end the test. They only
 * note what is wrong, and tearDown() looks at it. */

static void expect(bool condition)
{
	if (!condition) {
		__atomic_store_n(&driver.broken, true, __ATOMIC_SEQ_CST);
	}
}

/* Never two at the same time for the same container. Each function of the driver begins with enter() and ends with
 * leave(). In between, another thread gets its chance to come in, if the core does not stop it. */

static void enter(void)
{
	expect(__atomic_add_fetch(&driver.inside, 1, __ATOMIC_SEQ_CST) == 1);
	sched_yield();
}

static int leave(int result)
{
	__atomic_sub_fetch(&driver.inside, 1, __ATOMIC_SEQ_CST);

	return result;
}

static int fake_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	const char *value = ocre_vfs_option(options, "value");

	if (driver.mount_result) {
		if (driver.mount_error) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "%s", driver.mount_error);
		}

		return driver.mount_result;
	}

	strcpy(driver.value, value ? value : "missing");
	*mnt = &driver;
	driver.mounted++;

	return 0;
}

static void fake_unmount(void *mnt)
{
	TEST_ASSERT_EQUAL_PTR(&driver, mnt);
	TEST_ASSERT_EQUAL_INT(0, driver.opened);
	driver.mounted--;
}

static const char *fake_directory(void *mnt, bool *read_only)
{
	*read_only = driver.read_only;

	return driver.directory;
}

static int fake_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	enter();

	/* The first time, data is NULL. If it was not finished, it is called again with the same file. */

	if (!file->data) {
		file->data = &driver;
		strcpy(driver.path, path);
		driver.flags = file->flags;
		driver.opened++;
	}

	const int result = __atomic_load_n(&driver.open_result, __ATOMIC_SEQ_CST);

	/* Without -EAGAIN before, close() is not called */

	if (result && result != -EAGAIN && !__atomic_load_n(&driver.last, __ATOMIC_SEQ_CST)) {
		driver.opened--;
	}

	__atomic_store_n(&driver.last, file, __ATOMIC_SEQ_CST);

	return leave(result);
}

static void fake_close(struct ocre_vfs_file *file)
{
	enter();
	expect(file->data == &driver);
	driver.opened--;
	leave(0);
}

static ssize_t fake_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	enter();
	driver.offset = offset;
	driver.size = size;
	__atomic_add_fetch(&driver.reads, 1, __ATOMIC_SEQ_CST);

	return leave(__atomic_load_n(&driver.read_result, __ATOMIC_SEQ_CST));
}

static ssize_t fake_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	enter();
	driver.offset = offset;
	driver.size = size;
	driver.offsets += offset;

	return leave(__atomic_load_n(&driver.read_result, __ATOMIC_SEQ_CST));
}

static int fake_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	enter();
	expect(*timeout == OCRE_VFS_FOREVER);

	if (driver.timeout) {
		*timeout = driver.timeout;
	}

	return leave(__atomic_load_n(&driver.poll_result, __ATOMIC_SEQ_CST));
}

static int fake_accept(struct ocre_vfs_file *file, struct ocre_vfs_file *client)
{
	enter();

	if (!driver.accept_result) {
		client->data = &driver;
		driver.opened++;
	}

	return leave(driver.accept_result);
}

static int fake_shutdown(struct ocre_vfs_file *file, int how)
{
	enter();

	return leave(how == OCRE_VFS_WRITE ? 0 : -ENOTCONN);
}

static int fake_truncate(struct ocre_vfs_file *file, uint64_t size)
{
	enter();
	driver.offset = size;

	return leave(0);
}

static int fake_sync(struct ocre_vfs_file *file)
{
	enter();
	driver.syncs++;

	return leave(driver.sync_result);
}

static int fake_stat(void *mnt, const char *path, struct ocre_vfs_stat *st)
{
	enter();
	expect(st->type == OCRE_VFS_CHARACTER_DEVICE && !st->size && !st->mtime);

	if (!strcmp(path, "missing")) {
		return leave(-ENOENT);
	}

	st->type = OCRE_VFS_REGULAR_FILE;
	st->size = strlen(path);

	return leave(0);
}

static int fake_readdir(void *mnt, const char *path, unsigned int index, char *name, size_t size)
{
	enter();

	if (index) {
		return leave(-ENOENT);
	}

	strcpy(name, "entry");

	return leave(0);
}

static const char *const fake_options[] = {"value", "a,b", "flag", NULL};

static const struct ocre_vfs_driver fake_driver = {
	.name = "fake",
	.options = fake_options,
	.mount = fake_mount,
	.unmount = fake_unmount,
	.directory = fake_directory,
	.open = fake_open,
	.close = fake_close,
	.read = fake_read,
	.write = fake_write,
	.poll = fake_poll,
	.accept = fake_accept,
	.shutdown = fake_shutdown,
	.truncate = fake_truncate,
	.sync = fake_sync,
	.stat = fake_stat,
	.readdir = fake_readdir,
};

/* Nothing is needed, except the name */

static const struct ocre_vfs_driver empty_driver = {.name = "empty"};

/* Always a directory of the host */

static const char *host_directory(void *mnt, bool *read_only)
{
	return "/host/dir";
}

static const struct ocre_vfs_driver host_driver = {.name = "host", .directory = host_directory};

/* A file that can only be read, and that has its own information */

static int plain_file_stat(struct ocre_vfs_file *file, struct ocre_vfs_stat *st)
{
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_CHARACTER_DEVICE, st->type);
	st->size = 7;

	return 0;
}

static const struct ocre_vfs_driver plain_driver = {
	.name = "plain",
	.read = fake_read,
	.file_stat = plain_file_stat,
};

/* Failures of pthreads. Each of these is the number of calls until one fails. */

static int fail_mutex, fail_cond, fail_attr;

int __real_pthread_mutex_init(pthread_mutex_t *mutex, const pthread_mutexattr_t *attr);
int __real_pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr);
int __real_pthread_condattr_init(pthread_condattr_t *attr);

int __wrap_pthread_mutex_init(pthread_mutex_t *mutex, const pthread_mutexattr_t *attr)
{
	return fail_mutex && !--fail_mutex ? ENOMEM : __real_pthread_mutex_init(mutex, attr);
}

int __wrap_pthread_cond_init(pthread_cond_t *cond, const pthread_condattr_t *attr)
{
	return fail_cond && !--fail_cond ? ENOMEM : __real_pthread_cond_init(cond, attr);
}

int __wrap_pthread_condattr_init(pthread_condattr_t *attr)
{
	return fail_attr && !--fail_attr ? ENOMEM : __real_pthread_condattr_init(attr);
}

static bool give_up(void *caller)
{
	expect(caller == &vfs);

	return __atomic_load_n(&gives_up, __ATOMIC_SEQ_CST);
}

void setUp(void)
{
	memset(&driver, 0, sizeof(driver));
	gives_up = false;
	vfs = NULL;
}

void tearDown(void)
{
	fail_alloc_stop();
	fail_mutex = fail_cond = fail_attr = 0;
	ocre_vfs_destroy(vfs);
	TEST_ASSERT_EQUAL_INT(0, driver.mounted);
	TEST_ASSERT_EQUAL_INT(0, driver.opened);
	TEST_ASSERT_FALSE_MESSAGE(driver.broken, "The driver saw something that the core must not do");
}

static struct ocre_vfs *create(const char *device)
{
	return ocre_vfs_create(LIST(device), NULL, give_up, NULL);
}

static struct ocre_vfs_file *open_file(const char *path, int flags, bool nonblock)
{
	const struct ocre_vfs_mount *mount;
	const char *relative;
	struct ocre_vfs_file *file = NULL;

	TEST_ASSERT_EQUAL_INT(OCRE_VFS_INSIDE, ocre_vfs_find(vfs, path, &mount, &relative));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_open(vfs, mount, relative, flags, nonblock, &vfs, &file));

	return file;
}

/* The same for most of the tests: one file of the driver, in a container that runs */

static struct ocre_vfs_file *open_started(void)
{
	vfs = create("/f=fake");
	TEST_ASSERT_NOT_NULL(vfs);
	ocre_vfs_start(vfs);

	return open_file("/f", READ_WRITE, false);
}

/* Registration */

static void test_register(void)
{
	static const struct ocre_vfs_driver no_name = {0}, empty_name = {.name = ""}, null = {.name = "null"},
					    other = {.name = "other"}, same_name = {.name = "fake"};

	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_register_driver(NULL));
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_register_driver(&no_name));
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_register_driver(&empty_name));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_register_driver(&fake_driver));
	TEST_ASSERT_EQUAL_INT(-EEXIST, ocre_vfs_register_driver(&same_name));
	TEST_ASSERT_EQUAL_INT(-EEXIST, ocre_vfs_register_driver(&null));

	fail_alloc_start(1);
	TEST_ASSERT_EQUAL_INT(-ENOMEM, ocre_vfs_register_driver(&other));
	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_NULL(create("/f=other"));
}

/* The text of a device */

static void test_options(void)
{
	static const struct {
		const char *device, *path, *value;
	} cases[] = {
		{"/f=fake", "/f", "missing"},
		{"/f=fake,flag", "/f", "missing"},
		{"/f=fake,value", "/f", ""},
		{"/f=fake,value=", "/f", ""},
		{"/f=fake,value=1", "/f", "1"},
		{"/f=fake,value=1,flag", "/f", "1"},
		{"/f=fake,flag,value=1", "/f", "1"},
		/* Only the first '=' separates */
		{"/f=fake,value=a=b", "/f", "a=b"},
		{"/f=fake,value= a b ", "/f", " a b "},
		{"/f=fake,value=a\\,b", "/f", "a,b"},
		{"/f=fake,value=a\\=b", "/f", "a=b"},
		{"/f=fake,value=a\\\\", "/f", "a\\"},
		{"/f=fake,value=\\x", "/f", "x"},
		/* There is nothing after it */
		{"/f=fake,value=a\\", "/f", "a\\"},
		{"/f=f\\ake,a\\,b,v\\alue=1", "/f", "1"},
		{"/a\\=b=fake", "/a=b", "missing"},
		{"/a\\,b=fake", "/a,b", "missing"},
		{"/a,b=fake", "/a,b", "missing"},
		{"/a\\\\b=fake", "/a\\b", "missing"},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct ocre_vfs_mount *mount;
		const char *relative;

		vfs = create(cases[i].device);
		TEST_ASSERT_NOT_NULL_MESSAGE(vfs, cases[i].device);
		TEST_ASSERT_EQUAL_STRING_MESSAGE(cases[i].value, driver.value, cases[i].device);
		TEST_ASSERT_EQUAL_INT(OCRE_VFS_INSIDE, ocre_vfs_find(vfs, cases[i].path, &mount, &relative));
		ocre_vfs_destroy(vfs);
		vfs = NULL;
	}
}

static void test_invalid_devices(void)
{
	static const char *const invalid[] = {
		"",
		"=",
		"/f",
		"/f=",
		"/f\\=fake",
		"/f=,value",
		"/f=missing",
		"/f=Fake",
		"/f=fake ",
		"f=fake",
		"=fake",
		"/=fake",
		"/..=fake",
		"/a/../..=fake",
		"/f=fake,",
		"/f=fake,,flag",
		"/f=fake,flag,",
		"/f=fake,=1",
		"/f=fake,other",
		"/f=fake,flag,flag",
		"/f=fake,value=1,value=1",
		"/f=fake,a,b",
		/* This driver has no options */
		"/f=empty,flag",
	};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		/* The one before has to be unmounted */

		TEST_ASSERT_NULL_MESSAGE(ocre_vfs_create(LIST("/ok=fake", invalid[i]), NULL, NULL, NULL), invalid[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, driver.mounted, invalid[i]);
	}

	TEST_ASSERT_NULL(ocre_vfs_create(LIST("/a/b=fake", "/a//./b/=fake"), NULL, NULL, NULL));

	driver.mount_result = -EPERM;
	TEST_ASSERT_NULL(create("/f=fake"));
}

static void test_errors(void)
{
	static const struct {
		const char *device;
		int result;
		const char *driver_error;
		const char *text;
	} cases[] = {
		{"/f", 0, NULL, "Invalid device '/f': it has to be PATH=DRIVER[,OPTION[=VALUE]]..."},
		{"/f=nothing", 0, NULL, "There is no driver 'nothing'"},
		{"/f=fake,other", 0, NULL, "The driver 'fake' does not have the option 'other'"},
		{"/f=fake,flag,flag", 0, NULL, "The option 'flag' was given twice"},
		{"/a//./b/=fake", 0, NULL, "There are two devices in '/a//./b/'"},
		{"/=fake", 0, NULL, "Only a directory can be mounted on '/'"},
		{"/f=number,n=4", 0, NULL, "Invalid value for the option 'n': '4'"},
		/* The reason of the driver is better than the number that it returns */
		{"/f=fake", -EPERM, "This is the reason", "This is the reason"},
		{"/f=fake", -EPERM, NULL, "Cannot mount '/f=fake': %s"},
		{"/f=fake", -ENOMEM, NULL, "Not enough memory"},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char expected[128];
		struct ocre_error error = {0};

		/* Each system has its own text for the number */

		snprintf(expected, sizeof(expected), cases[i].text, strerror(-cases[i].result));

		/* The first one also has to be unmounted. Only the last one can fail. */

		driver.mount_result = cases[i].result;
		driver.mount_error = cases[i].driver_error;
		TEST_ASSERT_NULL_MESSAGE(
			ocre_vfs_create(cases[i].result ? LIST(cases[i].device) : LIST("/a/b=fake", cases[i].device),
					NULL, NULL, &error),
			cases[i].device);
		TEST_ASSERT_EQUAL_INT(OCRE_ERROR_FAILED, error.code);
		TEST_ASSERT_EQUAL_STRING(expected, error.text);
		TEST_ASSERT_EQUAL_INT(0, driver.mounted);
		ocre_error_clear(&error);
	}

	struct ocre_error error = {0};

	driver.mount_result = 0;
	vfs = ocre_vfs_create(LIST("/f=fake"), NULL, NULL, &error);
	TEST_ASSERT_NOT_NULL(vfs);
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NONE, error.code);
	TEST_ASSERT_NULL(error.text);
}

static int number_result;
static uint64_t number_value;

static int number_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	number_value = 42;
	number_result = ocre_vfs_option_number(options, "n", 5, UINT64_MAX - 1, &number_value, error);

	return error ? number_result : 0;
}

static const char *const number_options[] = {"n", NULL};
static const struct ocre_vfs_driver number_driver = {
	.name = "number",
	.options = number_options,
	.mount = number_mount,
};

static void test_option_number(void)
{
	static const struct {
		const char *device;
		int result;
		uint64_t value;
	} cases[] = {
		{"/f=number", 0, 42},
		{"/f=number,n=5", 0, 5},
		{"/f=number,n=0005", 0, 5},
		{"/f=number,n=010", 0, 10},
		{"/f=number,n=0xff", 0, 255},
		{"/f=number,n=0XaBcD", 0, 0xabcd},
		{"/f=number,n=18446744073709551614", 0, UINT64_MAX - 1},
		{"/f=number,n=0xfffffffffffffffe", 0, UINT64_MAX - 1},
		{"/f=number,n=4", -EINVAL, 42},
		{"/f=number,n=18446744073709551615", -EINVAL, 42},
		{"/f=number,n=18446744073709551616", -EINVAL, 42},
		{"/f=number,n=18446744073709551621", -EINVAL, 42},
		{"/f=number,n=0x10000000000000005", -EINVAL, 42},
		{"/f=number,n", -EINVAL, 42},
		{"/f=number,n=", -EINVAL, 42},
		{"/f=number,n=0x", -EINVAL, 42},
		{"/f=number,n=-6", -EINVAL, 42},
		{"/f=number,n=+6", -EINVAL, 42},
		{"/f=number,n= 6", -EINVAL, 42},
		{"/f=number,n=6 ", -EINVAL, 42},
		{"/f=number,n=6a", -EINVAL, 42},
		{"/f=number,n=0xg", -EINVAL, 42},
		{"/f=number,n=6.0", -EINVAL, 42},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		ocre_vfs_destroy(create(cases[i].device));
		TEST_ASSERT_EQUAL_INT_MESSAGE(cases[i].result, number_result, cases[i].device);
		TEST_ASSERT_TRUE_MESSAGE(cases[i].value == number_value, cases[i].device);
	}
}

/* Paths */

static void test_join(void)
{
	static const struct {
		const char *base, *path, *expected;
		int result;
	} cases[] = {
		{"/", "", "/", 0},
		{"/", ".", "/", 0},
		{"/", "./.", "/", 0},
		{"/", "a", "/a", 0},
		{"/", "a//b/./c/", "/a/b/c", 0},
		{"/", "a/../b", "/b", 0},
		{"/", "a/b/../../c", "/c", 0},
		{"/", "a/b/../..", "/", 0},
		{"/a", "", "/a", 0},
		{"/a", "b/..", "/a", 0},
		{"/a/b", "c/../d", "/a/b/d", 0},
		{"/a", "...", "/a/...", 0},
		{"/a", "..b/.c", "/a/..b/.c", 0},
		{"/", "..", NULL, -EPERM},
		{"/", "a/../..", NULL, -EPERM},
		{"/a", "../a", NULL, -EPERM},
		{"/a", "./..", NULL, -EPERM},
		{"/a", "/b", NULL, -EPERM},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char *result = NULL;

		TEST_ASSERT_EQUAL_INT_MESSAGE(
			cases[i].result, ocre_vfs_join(cases[i].base, cases[i].path, strlen(cases[i].path), &result),
			cases[i].path);

		if (cases[i].expected) {
			TEST_ASSERT_EQUAL_STRING(cases[i].expected, result);
		}

		free(result);
	}

	char *result;

	/* The path does not need to end with 0, but it cannot have one */

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_join("/", "abc", 2, &result));
	TEST_ASSERT_EQUAL_STRING("/ab", result);
	free(result);
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_join("/", "a\0b", 3, &result));

	fail_alloc_start(1);
	TEST_ASSERT_EQUAL_INT(-ENOMEM, ocre_vfs_join("/", "a", 1, &result));
}

static void assert_place(enum ocre_vfs_place place, const char *path, const char *expected)
{
	const struct ocre_vfs_mount *mount = NULL;
	const char *relative = NULL;

	TEST_ASSERT_EQUAL_INT_MESSAGE(place, ocre_vfs_find(vfs, path, &mount, &relative), path);

	if (expected) {
		TEST_ASSERT_NOT_NULL(mount);
		TEST_ASSERT_EQUAL_STRING_MESSAGE(expected, relative, path);
	}
}

static void test_find(void)
{
	/* In both orders */

	for (int i = 0; i < 2; i++) {
		vfs = ocre_vfs_create(i ? LIST("/a/b=fake", "/a/b/c/d=fake", "/a/b/host=host", "//e/./f/=fake")
					: LIST("/e/f=fake", "/a/b/host=host", "/a/b/c/d=fake", "/a/b=fake"),
				      NULL, NULL, NULL);
		TEST_ASSERT_NOT_NULL(vfs);

		assert_place(OCRE_VFS_ABOVE, "/", NULL);
		assert_place(OCRE_VFS_ABOVE, "/a", NULL);
		assert_place(OCRE_VFS_OUTSIDE, "/ab", NULL);
		assert_place(OCRE_VFS_OUTSIDE, "/a/bc", NULL);
		assert_place(OCRE_VFS_OUTSIDE, "/e/x", NULL);
		assert_place(OCRE_VFS_OUTSIDE, "/a/b/host", NULL);
		assert_place(OCRE_VFS_OUTSIDE, "/a/b/host/x", NULL);
		assert_place(OCRE_VFS_INSIDE, "/a/b", "");
		assert_place(OCRE_VFS_INSIDE, "/a/b/c", "c");
		assert_place(OCRE_VFS_INSIDE, "/a/b/x/y", "x/y");
		assert_place(OCRE_VFS_INSIDE, "/a/b/c/d", "");
		assert_place(OCRE_VFS_INSIDE, "/a/b/c/d/x", "x");
		assert_place(OCRE_VFS_INSIDE, "/e/f", "");
		ocre_vfs_destroy(vfs);
		vfs = NULL;
	}
}

static void test_children(void)
{
	char name[6];

	vfs = ocre_vfs_create(LIST("/a/b=fake", "/a/c/d=fake", "/a/c/e=fake", "/longer=fake", "/a/host=host"), NULL,
			      NULL, NULL);
	TEST_ASSERT_NOT_NULL(vfs);

	/* The ones that lead to more than one mount are only there once */

	static const char *const expected[] = {"b", "c", "host"};

	for (unsigned int i = 0; i < 3; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_vfs_child(vfs, "/a", i, name, sizeof(name)));
		TEST_ASSERT_EQUAL_STRING(expected[i], name);
	}

	TEST_ASSERT_EQUAL_INT(-ENOENT, ocre_vfs_child(vfs, "/a", 3, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-ENOENT, ocre_vfs_child(vfs, "/a/b", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_child(vfs, "/", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_STRING("a", name);
	TEST_ASSERT_EQUAL_INT(-ENAMETOOLONG, ocre_vfs_child(vfs, "/", 1, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_child(vfs, "/", 1, (char[7]){0}, 7));

	TEST_ASSERT_TRUE(ocre_vfs_has_child(vfs, "/a", "c", 1));
	TEST_ASSERT_TRUE(ocre_vfs_has_child(vfs, "/a", "cx", 1));
	TEST_ASSERT_FALSE(ocre_vfs_has_child(vfs, "/a", "d", 1));
	TEST_ASSERT_FALSE(ocre_vfs_has_child(vfs, "/a", "hos", 3));
}

static void test_directory(void)
{
	const char *path = NULL;
	bool read_only = false;

	driver.directory = "/host/one";
	driver.read_only = true;
	vfs = ocre_vfs_create(LIST("/null=null", "/one=fake"), NULL, NULL, NULL);
	TEST_ASSERT_NOT_NULL(vfs);

	TEST_ASSERT_EQUAL_STRING("/host/one", ocre_vfs_directory(vfs, 0, &path, &read_only));
	TEST_ASSERT_EQUAL_STRING("/one", path);
	TEST_ASSERT_TRUE(read_only);
	TEST_ASSERT_NULL(ocre_vfs_directory(vfs, 1, &path, &read_only));

	/* The runtime engine serves it */

	assert_place(OCRE_VFS_OUTSIDE, "/one", NULL);
	assert_place(OCRE_VFS_OUTSIDE, "/one/x", NULL);
	ocre_vfs_destroy(vfs);

	/* Only a directory can be there */

	vfs = create("/=fake");
	TEST_ASSERT_NOT_NULL(vfs);
	TEST_ASSERT_EQUAL_STRING("/host/one", ocre_vfs_directory(vfs, 0, &path, &read_only));
	TEST_ASSERT_EQUAL_STRING("/", path);
}

/* Resources */

static void test_create_without_devices(void)
{
	vfs = ocre_vfs_create(NULL, NULL, NULL, NULL);
	TEST_ASSERT_NOT_NULL(vfs);
	assert_place(OCRE_VFS_OUTSIDE, "/", NULL);
	ocre_vfs_destroy(vfs);
	vfs = ocre_vfs_create((const char *[]){NULL}, NULL, NULL, NULL);
	TEST_ASSERT_NOT_NULL(vfs);

	ocre_vfs_destroy(NULL);
}

static void test_create_fails(void)
{
	bool failed = true;
	int count = 0;

	/* Every allocation, until all of them work */

	while (failed) {
		fail_alloc_start(++count);
		vfs = ocre_vfs_create(LIST("/a=fake,value=1", "/b/c=fake", "/d=fake,flag"), NULL, NULL, NULL);
		failed = fail_alloc_stop();
		TEST_ASSERT_TRUE_MESSAGE(failed == !vfs, "Without memory, it has to fail");
		TEST_ASSERT_EQUAL_INT(failed ? 0 : 3, driver.mounted);
	}

	/* At least the text, the options and the path of each one */

	TEST_ASSERT_GREATER_THAN_INT(10, count);
	ocre_vfs_destroy(vfs);
	vfs = NULL;

	for (int i = 1; i <= 2; i++) {
		fail_mutex = i;
		TEST_ASSERT_NULL(create("/f=fake"));
	}

	fail_cond = 1;
	TEST_ASSERT_NULL(create("/f=fake"));
	fail_attr = 1;
	TEST_ASSERT_NULL(create("/f=fake"));
}

static void test_open_fails(void)
{
	const struct ocre_vfs_mount *mount;
	const char *relative;
	struct ocre_vfs_file *file = NULL;

	vfs = create("/f=fake");
	ocre_vfs_start(vfs);
	ocre_vfs_find(vfs, "/f", &mount, &relative);

	for (int i = 1; i <= 2; i++) {
		fail_alloc_start(i);
		TEST_ASSERT_EQUAL_INT(-ENOMEM, ocre_vfs_open(vfs, mount, "", READ_WRITE, false, &vfs, &file));
		TEST_ASSERT_TRUE(fail_alloc_stop());
	}

	/* The driver already released what it had, and close() is not called */

	driver.open_result = -EPERM;
	TEST_ASSERT_EQUAL_INT(-EPERM, ocre_vfs_open(vfs, mount, "", READ_WRITE, false, &vfs, &file));
	TEST_ASSERT_EQUAL_INT(0, driver.opened);

	/* An error that is not -EAGAIN also fails without waiting */

	driver.last = NULL;
	TEST_ASSERT_EQUAL_INT(-EPERM, ocre_vfs_open(vfs, mount, "", READ_WRITE, true, &vfs, &file));
	TEST_ASSERT_EQUAL_INT(0, driver.opened);
}

/* Files */

static void test_open(void)
{
	vfs = create("/f=fake");
	ocre_vfs_start(vfs);

	struct ocre_vfs_file *file = open_file("/f/x", OCRE_VFS_READ | OCRE_VFS_CREATE, false);
	struct ocre_vfs_file *other = open_file("/f", OCRE_VFS_WRITE | OCRE_VFS_TRUNC | OCRE_VFS_APPEND, false);

	TEST_ASSERT_TRUE(file != other);
	TEST_ASSERT_EQUAL_INT(2, driver.opened);
	TEST_ASSERT_EQUAL_STRING("", driver.path);
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_WRITE | OCRE_VFS_TRUNC | OCRE_VFS_APPEND, driver.flags);

	driver.read_result = 3;
	TEST_ASSERT_EQUAL_INT(3, ocre_vfs_read(file, driver.path, 8, 5, false, &vfs));
	TEST_ASSERT_TRUE(driver.size == 8 && driver.offset == 5);
	TEST_ASSERT_EQUAL_INT(-EBADF, ocre_vfs_write(file, "x", 1, 0, false, &vfs));
	TEST_ASSERT_EQUAL_INT(3, ocre_vfs_write(other, "abcd", 4, 6, false, &vfs));
	TEST_ASSERT_TRUE(driver.size == 4 && driver.offset == 6);
	TEST_ASSERT_EQUAL_INT(-EBADF, ocre_vfs_read(other, driver.path, 8, 0, false, &vfs));

	/* Nothing to read or to write is not for the driver, which could take it for a message or for a command */

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_read(file, driver.path, 0, 1, false, &vfs));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_write(other, "", 0, 2, false, &vfs));
	TEST_ASSERT_TRUE(driver.size == 4 && driver.offset == 6);
	TEST_ASSERT_EQUAL_INT(-EBADF, ocre_vfs_write(file, "", 0, 0, false, &vfs));

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_truncate(other, 9));
	TEST_ASSERT_TRUE(driver.offset == 9);
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_truncate(file, 9));

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_sync(other));
	TEST_ASSERT_EQUAL_INT(1, driver.syncs);
	driver.sync_result = -EIO;
	TEST_ASSERT_EQUAL_INT(-EIO, ocre_vfs_sync(file));

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_shutdown(file, OCRE_VFS_WRITE));
	TEST_ASSERT_EQUAL_INT(-ENOTCONN, ocre_vfs_shutdown(file, OCRE_VFS_READ));

	struct ocre_vfs_stat st;

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_file_stat(file, &st));
	TEST_ASSERT_TRUE(st.type == OCRE_VFS_REGULAR_FILE && st.size == 1);

	ocre_vfs_close(file);
	ocre_vfs_close(other);
}

static void test_small_drivers(void)
{
	const struct ocre_vfs_mount *mount;
	const char *relative;
	struct ocre_vfs_file *file;
	struct ocre_vfs_stat st;
	int64_t timeout = 0;
	char name[8];

	vfs = ocre_vfs_create(LIST("/empty=empty", "/plain=plain", "/f=fake"), NULL, NULL, NULL);
	TEST_ASSERT_NOT_NULL(vfs);

	/* Nothing can be done with it, but it is there */

	ocre_vfs_find(vfs, "/empty", &mount, &relative);
	TEST_ASSERT_EQUAL_INT(-EACCES, ocre_vfs_open(vfs, mount, "", OCRE_VFS_READ, false, NULL, &file));
	TEST_ASSERT_EQUAL_INT(-EACCES, ocre_vfs_open(vfs, mount, "", OCRE_VFS_WRITE, false, NULL, &file));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_path_stat(vfs, mount, "", &st));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_CHARACTER_DEVICE, st.type);
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, ocre_vfs_path_stat(vfs, mount, "x", &st));
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, ocre_vfs_readdir(vfs, mount, "", 0, name, sizeof(name)));

	/* Neither for reading, nor for writing */

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_open(vfs, mount, "", 0, false, NULL, &file));
	TEST_ASSERT_EQUAL_INT(-ENOTSOCK, ocre_vfs_accept(file, false, NULL, &file));
	TEST_ASSERT_EQUAL_INT(-ENOTSOCK, ocre_vfs_shutdown(file, READ_WRITE));
	TEST_ASSERT_EQUAL_INT(READ_WRITE, ocre_vfs_poll(file, &timeout));
	TEST_ASSERT_TRUE(timeout == OCRE_VFS_FOREVER);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_file_stat(file, &st));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_sync(file));
	ocre_vfs_close(file);

	ocre_vfs_find(vfs, "/plain", &mount, &relative);
	TEST_ASSERT_EQUAL_INT(-EACCES, ocre_vfs_open(vfs, mount, "", READ_WRITE, false, NULL, &file));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_open(vfs, mount, "", OCRE_VFS_READ, false, NULL, &file));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_file_stat(file, &st));
	TEST_ASSERT_TRUE(st.size == 7);
	ocre_vfs_close(file);

	ocre_vfs_find(vfs, "/f", &mount, &relative);
	TEST_ASSERT_EQUAL_INT(-ENOENT, ocre_vfs_path_stat(vfs, mount, "missing", &st));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_readdir(vfs, mount, "", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_STRING("entry", name);
	TEST_ASSERT_EQUAL_INT(-ENOENT, ocre_vfs_readdir(vfs, mount, "", 1, name, sizeof(name)));
}

/* A server can only have accept(). Its clients cannot be read, because the driver does not have the function. */

static const struct ocre_vfs_driver server_driver = {
	.name = "fake-server",
	.close = fake_close,
	.accept = fake_accept,
};

static void test_accept(void)
{
	struct ocre_vfs_file *client = NULL;

	vfs = create("/s=fake-server");
	ocre_vfs_start(vfs);

	struct ocre_vfs_file *server = open_file("/s", READ_WRITE, false);

	server->data = &driver;
	driver.opened++;

	for (int i = 1; i <= 2; i++) {
		fail_alloc_start(i);
		TEST_ASSERT_EQUAL_INT(-ENOMEM, ocre_vfs_accept(server, false, &vfs, &client));
		TEST_ASSERT_TRUE(fail_alloc_stop());
	}

	driver.accept_result = -EAGAIN;
	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_accept(server, true, &vfs, &client));
	driver.accept_result = -EMFILE;
	TEST_ASSERT_EQUAL_INT(-EMFILE, ocre_vfs_accept(server, false, &vfs, &client));
	driver.accept_result = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_accept(server, false, &vfs, &client));
	TEST_ASSERT_EQUAL_INT(READ_WRITE, client->flags);

	char byte;

	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_read(client, &byte, 1, 0, false, &vfs));
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_write(client, "x", 1, 0, false, &vfs));

	ocre_vfs_close(client);
	ocre_vfs_close(server);
}

static void test_references(void)
{
	struct ocre_vfs_file *file = open_started();
	int64_t timeout;

	/* While somebody else uses it, only new operations fail */

	ocre_vfs_get(file);
	ocre_vfs_get(file);
	ocre_vfs_close(file);
	TEST_ASSERT_EQUAL_INT(1, driver.opened);
	TEST_ASSERT_EQUAL_INT(-EBADF, ocre_vfs_poll(file, &timeout));
	TEST_ASSERT_EQUAL_INT(-EBADF, ocre_vfs_write(file, "x", 1, 0, false, &vfs));
	ocre_vfs_put(file);
	TEST_ASSERT_EQUAL_INT(1, driver.opened);
	ocre_vfs_put(file);
	TEST_ASSERT_EQUAL_INT(0, driver.opened);
}

/* Waiting */

static int read_one(void *file)
{
	char byte;

	return (int)ocre_vfs_read(file, &byte, 1, 0, false, &vfs);
}

static void set_result(int *result, int value)
{
	__atomic_store_n(result, value, __ATOMIC_SEQ_CST);
}

static void test_nonblock(void)
{
	struct ocre_vfs_file *file = open_started();

	driver.read_result = -EAGAIN;
	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_read(file, driver.path, 1, 0, true, &vfs));
	TEST_ASSERT_EQUAL_INT(-EAGAIN, ocre_vfs_write(file, "x", 1, 0, true, &vfs));
	ocre_vfs_close(file);

	/* Opening continues later, and then the driver has to handle it */

	driver.open_result = -EAGAIN;
	file = open_file("/f", READ_WRITE, true);
	TEST_ASSERT_EQUAL_INT(1, driver.opened);
	ocre_vfs_close(file);
}

static void test_notify(void)
{
	struct ocre_vfs_file *file = open_started();
	struct worker worker;

	set_result(&driver.read_result, -EAGAIN);
	worker_start(&worker, read_one, file);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));

	/* Something else changed: it asks the driver again, and continues to wait */

	const int reads = __atomic_load_n(&driver.reads, __ATOMIC_SEQ_CST);

	ocre_vfs_notify(file);
	while (__atomic_load_n(&driver.reads, __ATOMIC_SEQ_CST) == reads) {
		usleep(1000);
	}
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));

	set_result(&driver.read_result, 1);
	ocre_vfs_notify(file);
	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));
	ocre_vfs_close(file);
}

static void test_timeout(void)
{
	struct ocre_vfs_file *file = open_started();
	struct worker worker;

	/* Without any notification, the driver is asked again after the time that it gave */

	const int64_t start = ocre_vfs_now();

	driver.timeout = 50 * MS;
	set_result(&driver.read_result, -EAGAIN);
	worker_start(&worker, read_one, file);
	while (__atomic_load_n(&driver.reads, __ATOMIC_SEQ_CST) < 2) {
		usleep(1000);
	}
	TEST_ASSERT_TRUE(ocre_vfs_now() - start >= 50 * MS);

	set_result(&driver.read_result, 1);
	TEST_ASSERT_EQUAL_INT(1, worker_join(&worker));

	/* A driver that is wrong: it says that it is ready. This must not use the whole processor. */

	const int before = driver.reads;
	const int64_t second_start = ocre_vfs_now();

	driver.timeout = 0;
	set_result(&driver.poll_result, OCRE_VFS_READ);
	set_result(&driver.read_result, -EAGAIN);
	worker_start(&worker, read_one, file);
	while (__atomic_load_n(&driver.reads, __ATOMIC_SEQ_CST) < before + 10) {
		usleep(1000);
	}
	TEST_ASSERT_TRUE(ocre_vfs_now() - second_start >= 9 * MS);
	set_result(&driver.read_result, 0);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));

	ocre_vfs_close(file);
}

static int write_one(void *file)
{
	return (int)ocre_vfs_write(file, "x", 1, 0, false, &vfs);
}

static int accept_one(void *file)
{
	struct ocre_vfs_file *client;

	return ocre_vfs_accept(file, false, &vfs, &client);
}

static int open_one(void *arg)
{
	const struct ocre_vfs_mount *mount;
	const char *relative;
	struct ocre_vfs_file *file;

	ocre_vfs_find(vfs, "/f", &mount, &relative);

	return ocre_vfs_open(vfs, mount, "", READ_WRITE, false, &vfs, &file);
}

/* Everything that waits, and every reason to stop */

static void test_interrupt(void)
{
	static int (*const functions[])(void *file) = {read_one, write_one, accept_one, open_one};

	for (int reason = 0; reason < 3; reason++) {
		for (size_t i = 0; i < sizeof(functions) / sizeof(functions[0]); i++) {
			struct worker worker;

			setUp();

			struct ocre_vfs_file *file = open_started();
			const bool opening = functions[i] == open_one;

			driver.last = NULL;
			set_result(&driver.read_result, -EAGAIN);
			set_result(&driver.open_result, -EAGAIN);
			driver.accept_result = -EAGAIN;
			worker_start(&worker, functions[i], file);
			TEST_ASSERT_TRUE(worker_wait_blocked(&worker));

			int expected = -EINTR;

			if (reason == 0) {
				ocre_vfs_interrupt(vfs);
			} else if (reason == 1) {
				__atomic_store_n(&gives_up, true, __ATOMIC_SEQ_CST);
				ocre_vfs_wake(vfs);
			} else if (opening) {
				/* It cannot be closed yet, but it can fail */

				expected = -ECONNREFUSED;
				set_result(&driver.open_result, -ECONNREFUSED);
				ocre_vfs_notify(__atomic_load_n(&driver.last, __ATOMIC_SEQ_CST));
			} else {
				expected = -EBADF;
				ocre_vfs_get(file);
				ocre_vfs_close(file);
			}

			TEST_ASSERT_EQUAL_INT(expected, worker_join(&worker));

			/* If it could not be opened, it was also closed */

			TEST_ASSERT_EQUAL_INT(1, driver.opened);

			if (expected == -EBADF) {
				ocre_vfs_put(file);
			} else {
				ocre_vfs_close(file);
			}

			tearDown();
			vfs = NULL;
		}
	}
}

static void test_not_started(void)
{
	/* Before the container starts, and after it was interrupted, nothing waits */

	vfs = create("/f=fake");
	struct ocre_vfs_file *file = open_file("/f", READ_WRITE, false);

	set_result(&driver.read_result, -EAGAIN);
	TEST_ASSERT_EQUAL_INT(-EINTR, read_one(file));
	TEST_ASSERT_EQUAL_INT(-EINTR, ocre_vfs_wait(vfs, ocre_vfs_generation(vfs), OCRE_VFS_FOREVER, &vfs));
	TEST_ASSERT_EQUAL_INT(-EINTR, ocre_vfs_wait_begin(vfs, ocre_vfs_generation(vfs)));

	ocre_vfs_start(vfs);

	/* The answer changed before it waits */

	const uint32_t generation = ocre_vfs_generation(vfs);

	ocre_vfs_wake(vfs);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_wait(vfs, generation, OCRE_VFS_FOREVER, &vfs));
	TEST_ASSERT_EQUAL_INT(1, ocre_vfs_wait_begin(vfs, generation));

	gives_up = true;
	TEST_ASSERT_EQUAL_INT(-EINTR, ocre_vfs_wait(vfs, generation, OCRE_VFS_FOREVER, &vfs));
	gives_up = false;

	ocre_vfs_close(file);
}

/* The waker */

static int raised, drained;

static void raise_waker(void *arg)
{
	TEST_ASSERT_EQUAL_PTR(&raised, arg);
	raised++;
}

static void drain_waker(void *arg)
{
	drained++;
}

static int wait_begin(void *arg)
{
	return ocre_vfs_wait_begin(vfs, *(uint32_t *)arg);
}

static void test_waker(void)
{
	struct ocre_vfs_file *file = open_started();
	struct worker worker;

	raised = drained = 0;
	ocre_vfs_set_waker(vfs, &(struct ocre_vfs_waker){.raise = raise_waker, .drain = drain_waker, .arg = &raised});

	/* Nobody waits with it */

	ocre_vfs_notify(file);
	TEST_ASSERT_EQUAL_INT(0, raised);

	uint32_t generation = ocre_vfs_generation(vfs);

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_wait_begin(vfs, generation));
	ocre_vfs_wait_end(vfs);
	TEST_ASSERT_TRUE(!raised && !drained);

	/* Two threads. It stays raised until both noticed. */

	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_wait_begin(vfs, generation));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_wait_begin(vfs, generation));
	ocre_vfs_notify(file);
	ocre_vfs_notify(file);
	TEST_ASSERT_EQUAL_INT(1, raised);
	TEST_ASSERT_EQUAL_INT(1, ocre_vfs_wait_begin(vfs, generation));
	ocre_vfs_wait_end(vfs);
	TEST_ASSERT_EQUAL_INT(0, drained);

	/* In between, another one that already knows it has to wait until it is not raised anymore */

	generation = ocre_vfs_generation(vfs);
	worker_start(&worker, wait_begin, &generation);
	TEST_ASSERT_TRUE(worker_wait_blocked(&worker));
	ocre_vfs_wait_end(vfs);
	TEST_ASSERT_EQUAL_INT(1, drained);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));

	ocre_vfs_interrupt(vfs);
	TEST_ASSERT_EQUAL_INT(2, raised);
	ocre_vfs_wait_end(vfs);
	TEST_ASSERT_EQUAL_INT(2, drained);

	ocre_vfs_close(file);
}

/* Many threads at the same time. The driver checks that it is never called twice, and the sanitizer the rest. */

static int use_files(void *arg)
{
	const struct ocre_vfs_mount *mount;
	const char *relative;

	if (ocre_vfs_find(vfs, "/f", &mount, &relative) != OCRE_VFS_INSIDE) {
		return 1;
	}

	for (int i = 0; i < 300; i++) {
		struct ocre_vfs_file *file;
		char byte;

		if (ocre_vfs_open(vfs, mount, relative, READ_WRITE, i % 2, &vfs, &file)) {
			return 1;
		}

		ocre_vfs_read(file, &byte, 1, 0, i % 3, &vfs);
		ocre_vfs_notify(file);
		ocre_vfs_close(file);
	}

	return 0;
}

static ssize_t write_there(struct ocre_vfs_file *file, uint64_t offset)
{
	return ocre_vfs_write(file, "data", 4, offset, false, NULL);
}

static int write_many(void *file)
{
	for (int i = 0; i < 1000; i++) {
		expect(write_there(file, OCRE_VFS_POSITION) == 4);
	}

	return 0;
}

static void test_position(void)
{
	char buffer[4];
	uint64_t position = 0;
	struct worker workers[2];
	struct ocre_vfs_file *file = open_started();

	driver.read_result = 4;

	TEST_ASSERT_EQUAL_INT(4, write_there(file, OCRE_VFS_POSITION));
	TEST_ASSERT_EQUAL_UINT64(0, driver.offset);
	TEST_ASSERT_EQUAL_INT(4, write_there(file, 100));
	TEST_ASSERT_EQUAL_UINT64(100, driver.offset);
	TEST_ASSERT_EQUAL_INT(4, ocre_vfs_read(file, buffer, 4, OCRE_VFS_POSITION, false, NULL));
	TEST_ASSERT_EQUAL_UINT64(4, driver.offset);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_seek(file, -3, SEEK_CUR, &position));
	TEST_ASSERT_EQUAL_UINT64(5, position);

	/* These do not move it */

	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_seek(file, -6, SEEK_CUR, &position));
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_seek(file, INT64_MAX, SEEK_CUR, &position));
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_seek(file, 0, 7, &position));
	driver.read_result = -EIO;
	TEST_ASSERT_EQUAL_INT(-EIO, write_there(file, OCRE_VFS_POSITION));
	driver.read_result = 5;
	TEST_ASSERT_EQUAL_INT(5, write_there(file, OCRE_VFS_POSITION));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_seek(file, 0, SEEK_CUR, &position));
	TEST_ASSERT_EQUAL_UINT64(5, position);

	/* No two writes get the same position */

	driver.read_result = 4;
	driver.offsets = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_seek(file, 0, SEEK_SET, &position));
	worker_start(&workers[0], write_many, file);
	worker_start(&workers[1], write_many, file);
	TEST_ASSERT_EQUAL_INT(0, worker_join(&workers[0]));
	TEST_ASSERT_EQUAL_INT(0, worker_join(&workers[1]));
	TEST_ASSERT_EQUAL_UINT64(4 * 1999 * 1000, driver.offsets);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_seek(file, 0, SEEK_CUR, &position));
	TEST_ASSERT_EQUAL_UINT64(8000, position);
	ocre_vfs_close(file);
}

/* The size of the file of the driver is the length of its path */
static void test_end(void)
{
	uint64_t position = 0;

	vfs = create("/f=fake");
	TEST_ASSERT_NOT_NULL(vfs);
	ocre_vfs_start(vfs);

	const uint64_t size = strlen("three");
	struct ocre_vfs_file *file = open_file("/f/three", READ_WRITE, false);

	driver.read_result = 4;
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_seek(file, 50, SEEK_SET, &position));
	TEST_ASSERT_EQUAL_INT(4, write_there(file, OCRE_VFS_END));
	TEST_ASSERT_EQUAL_UINT64(size, driver.offset);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_seek(file, 0, SEEK_CUR, &position));
	TEST_ASSERT_EQUAL_UINT64(size + 4, position);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_seek(file, 7, SEEK_END, &position));
	TEST_ASSERT_EQUAL_UINT64(size + 7, position);
	TEST_ASSERT_EQUAL_INT(-EINVAL, ocre_vfs_seek(file, -(int64_t)size - 1, SEEK_END, &position));
	ocre_vfs_close(file);
}

static void test_threads(void)
{
	struct worker workers[4];

	vfs = create("/f=fake");
	ocre_vfs_start(vfs);

	for (int i = 0; i < 4; i++) {
		worker_start(&workers[i], use_files, NULL);
	}

	for (int i = 0; i < 4; i++) {
		TEST_ASSERT_EQUAL_INT(0, worker_join(&workers[i]));
	}
}

static void test_now(void)
{
	int64_t last = ocre_vfs_now();

	TEST_ASSERT_TRUE(last > 0);

	for (int i = 0; i < 1000; i++) {
		const int64_t now = ocre_vfs_now();

		TEST_ASSERT_TRUE(now >= last);
		last = now;
	}
}

int main(void)
{
	static const struct ocre_vfs_driver *const drivers[] = {
		&fake_driver, &empty_driver, &host_driver, &plain_driver, &server_driver, &number_driver,
	};

	/* Not with an assertion, which needs a test that it can end */

	for (size_t i = 0; i < sizeof(drivers) / sizeof(drivers[0]); i++) {
		if (ocre_vfs_register_driver(drivers[i])) {
			return 1;
		}
	}

	UNITY_BEGIN();
	RUN_TEST(test_register);
	RUN_TEST(test_options);
	RUN_TEST(test_invalid_devices);
	RUN_TEST(test_errors);
	RUN_TEST(test_option_number);
	RUN_TEST(test_join);
	RUN_TEST(test_find);
	RUN_TEST(test_children);
	RUN_TEST(test_directory);
	RUN_TEST(test_create_without_devices);
	RUN_TEST(test_create_fails);
	RUN_TEST(test_open_fails);
	RUN_TEST(test_open);
	RUN_TEST(test_small_drivers);
	RUN_TEST(test_accept);
	RUN_TEST(test_references);
	RUN_TEST(test_nonblock);
	RUN_TEST(test_notify);
	RUN_TEST(test_timeout);
	RUN_TEST(test_interrupt);
	RUN_TEST(test_not_started);
	RUN_TEST(test_waker);
	RUN_TEST(test_position);
	RUN_TEST(test_end);
	RUN_TEST(test_threads);
	RUN_TEST(test_now);

	return UNITY_END();
}
