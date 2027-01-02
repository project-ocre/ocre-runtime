/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* What a container gets from the files of its image: the devices, and the copies in its volumes */

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ocre.h>
#include <ocre/platform/rename.h>

#include "../../../src/ocre/container_files.h"
#include "../../../src/ocre/oci/info.h"
#include "../../../src/ocre/util/rm_rf.h"
#include "../../../src/ocre/volume.h"
#include "../../../src/vfs/vfs_container.h"
#include "fail_alloc.h"
#include "files.h"
#include "oci_fixture.h"
#include "ocre_fixture.h"
#include "skipped.h"

#define LIST(...)  ((char *[]){__VA_ARGS__, NULL})

/* The smallest program, and something after it */

#define OTHER	   "\0asm\1\0\0\0other"
#define OTHER_SIZE (sizeof(OTHER) - 1)

static struct ocre_error error;
static char warnings[2048];

/* Another process that creates the same volume while the files are copied: once, and with this file if it has a name */

static bool other_was_faster;
static const char *other_file;
static int rename_errno;
static int rename_only; /* Only this call fails. 0 for all of them */
static int rename_calls;

int __real_ocre_platform_rename_new(const char *path, const char *new_path);

int __wrap_ocre_platform_rename_new(const char *path, const char *new_path)
{
	if (rename_errno && (!rename_only || rename_only == ++rename_calls)) {
		errno = rename_errno;
		return -1;
	}

	if (other_was_faster) {
		other_was_faster = false;
		TEST_ASSERT_EQUAL_INT(0, mkdir(new_path, 0755));

		if (other_file) {
			tmp_write(other_file, "other", 5);
		}
	}

	return __real_ocre_platform_rename_new(path, new_path);
}

/* The next calls work, and then the disk has an error. Negative if it has none. */
static int entries_before_error = -1;

struct dirent *__real_readdir(DIR *dir);

struct dirent *__wrap_readdir(DIR *dir)
{
	if (!entries_before_error) {
		errno = EIO;
		return NULL;
	}

	entries_before_error -= entries_before_error > 0;

	return __real_readdir(dir);
}

void setUp(void)
{
	ocre_fixture_set_up();
	error = (struct ocre_error){0};
	warnings[0] = '\0';
	other_was_faster = false;
	rename_errno = rename_only = rename_calls = 0;
}

void tearDown(void)
{
	fail_alloc_stop();
	ocre_error_clear(&error);
	ocre_fixture_tear_down();
}

static void write_layer(const char *digits, const struct bytes *tar)
{
	char path[100];

	mkdir(tmp_path("images/layers"), 0755);
	snprintf(path, sizeof(path), "images/layers/%s", digits);
	tmp_write(path, tar->data, tar->size);
}

static void store_files(struct ocre_oci_info info)
{
	static char digits[65];
	struct bytes tar = {0};

	memset(digits, 'a', 64);
	tar_add(&tar, '0', "image.wasm", "p");
	tar_add(&tar, '5', "web", "");
	tar_header(&tar, '0', "web/other.wasm", OTHER_SIZE, "");
	tar_content(&tar, OTHER, OTHER_SIZE);
	tar_add_link(&tar, '2', "web/link", "other.wasm");
	tar_add(&tar, '0', "web/index", "index");
	tar_add(&tar, '0', "data/settings", "settings");
	tar_add(&tar, '0', "data/sub/deep", "deep");
	tar_add(&tar, '0', "data/empty", "");
	tar_add_link(&tar, '2', "data/web", "../web");
	tar_add_link(&tar, '2', "data/lost", "nothing");
	tar_add_link(&tar, '2', "data/one", "/web/index");
	tar_add(&tar, '0', "var/lib/app/x", "x");
	tar_add(&tar, '0', "var/other", "o");
	tar_add(&tar, '5', "var/void", "");
	tar_add_link(&tar, '2', "current", "web");
	tar_add_link(&tar, '2', "broken", "nothing");
	tar_end(&tar);
	write_layer(digits, &tar);
	bytes_free(&tar);

	info.others = 1;
	info.program_layer = digits;
	store_image(tmp_dir, "files", &info);
}

static void add_warning(void *arg, const char *text)
{
	strcat(arg, text);
	strcat(arg, "\n");
}

static struct ocre_container *create(char **mounts, char **devices, char **capabilities)
{
	const struct ocre_container_args arguments = {
		.mounts = (const char **)mounts,
		.devices = (const char **)devices,
		.capabilities = (const char **)capabilities,
		.warning = add_warning,
		.warning_arg = warnings,
	};

	ocre_error_clear(&error);
	warnings[0] = '\0';

	return ocre_context_create_container(context, "files", "c", true, &arguments, &error);
}

static void assert_created(const char *devices, char **mounts, char **own_devices, char **capabilities)
{
	const struct ocre_container *container = create(mounts, own_devices, capabilities);
	char expected[1024];
	char *out = expected;

	TEST_ASSERT_NOT_NULL_MESSAGE(container, error.text);

	/* A '@' is the working directory */

	for (; *devices; devices++) {
		if (*devices == '@') {
			out += sprintf(out, "%s", tmp_dir);
		} else {
			*out++ = *devices;
		}
	}

	*out = '\0';
	TEST_ASSERT_EQUAL_STRING(expected, fake_last()->devices);
}

static void remove_it(void)
{
	ocre_error_clear(&error);
	ocre_context_remove_container(context, ocre_context_get_container_by_id(context, "c", NULL), &error);
	TEST_ASSERT_NULL_MESSAGE(error.text, error.text);
}

static void assert_file(const char *path, const char *text)
{
	char buffer[64] = "";

	tmp_read(path, buffer, sizeof(buffer) - 1);
	TEST_ASSERT_EQUAL_STRING(text, buffer);
}

#define IMAGE_WEB     "/web=image,src=web"
#define IMAGE_DATA    "/data=image,src=data"
#define IMAGE_VAR     "/var=image,src=var"
#define IMAGE_CURRENT "/current=image,src=current"
#define IMAGE_PROGRAM "/image.wasm=image,src=image.wasm"

/* The order is the one of the tar file. The directories that it does not have are at the end. */

static void test_devices(void)
{
	store_files((struct ocre_oci_info){0});
	assert_created(IMAGE_PROGRAM " " IMAGE_WEB " " IMAGE_CURRENT " " IMAGE_DATA " " IMAGE_VAR, NULL, NULL, NULL);
	TEST_ASSERT_EQUAL_STRING("", warnings);
	remove_it();

	/* The user has something else in the same path, or inside */

	assert_created("/web=bind,src=@/volumes/v /data/sub=bind,src=@/volumes/w /var=null " IMAGE_PROGRAM
		       " " IMAGE_CURRENT " " IMAGE_DATA,
		       LIST("v:/web", "w:/data/sub"), LIST("/var=null"), NULL);

	/* The image does not need VOLUME for this */

	assert_file("volumes/v/index", "index");
	assert_file("volumes/w/deep", "deep");
	remove_it();

	TEST_ASSERT_NULL(create(NULL, LIST("/x=image,src=web"), NULL));
	TEST_ASSERT_EQUAL_STRING("The driver 'image' cannot be chosen, because Ocre uses it for the files of the image",
				 error.text);
	TEST_ASSERT_NULL(create(NULL, LIST("/x\\==image"), NULL));
	assert_created("/x=image2 " IMAGE_PROGRAM " " IMAGE_WEB " " IMAGE_CURRENT " " IMAGE_DATA " " IMAGE_VAR, NULL,
		       LIST("/x=image2"), NULL);
	remove_it();

	/* An image with only a program costs nothing */

	create_container("other");
	TEST_ASSERT_EQUAL_STRING("", fake_last()->devices);
}

static void test_volumes(void)
{
	store_files((struct ocre_oci_info){.volumes = LIST("/data", "/var/lib/app", "/nothing")});

	/* Neither */

	assert_created(IMAGE_PROGRAM " " IMAGE_WEB " " IMAGE_CURRENT " " IMAGE_DATA " " IMAGE_VAR, NULL, NULL, NULL);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(warnings, "cannot write in '/data'"), warnings);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(warnings, "cannot write in '/var/lib/app'"), warnings);
	remove_it();
	TEST_ASSERT_FALSE(tmp_exists("volumes"));

	/* A volume. The path is another way to write it. */

	assert_created("/data=bind,src=@/volumes/v " IMAGE_PROGRAM " " IMAGE_WEB " " IMAGE_CURRENT " " IMAGE_VAR,
		       LIST("v:/./data/"), NULL, NULL);
	assert_file("volumes/v/settings", "settings");
	assert_file("volumes/v/sub/deep", "deep");
	assert_file("volumes/v/empty", "");
	assert_file("volumes/v/web/index", "index");
	assert_file("volumes/v/one", "index");
	TEST_ASSERT_FALSE(tmp_exists("volumes/v/lost"));
	TEST_ASSERT_FALSE(tmp_exists("volumes/.c"));
	remove_it();

	/* Only once */

	tmp_write("volumes/v/settings", "mine", 4);
	remove(tmp_path("volumes/v/empty"));
	assert_created("/data=bind,src=@/volumes/v " IMAGE_PROGRAM " " IMAGE_WEB " " IMAGE_CURRENT " " IMAGE_VAR,
		       LIST("v:/data"), NULL, NULL);
	assert_file("volumes/v/settings", "mine");
	TEST_ASSERT_FALSE(tmp_exists("volumes/v/empty"));
	remove_it();

	/* A directory of the host, and a volume where the image has nothing */

	char host[600];

	tmp_mkdir("host");
	snprintf(host, sizeof(host), "%s:/data", tmp_path("host"));
	assert_created("/data=bind,src=@/host /nothing=bind,src=@/volumes/n " IMAGE_PROGRAM " " IMAGE_WEB
		       " " IMAGE_CURRENT " " IMAGE_VAR,
		       LIST(host, "n:/nothing"), NULL, NULL);
	TEST_ASSERT_FALSE(tmp_exists("host/settings"));
	TEST_ASSERT_TRUE(tmp_exists("volumes/n"));
}

/* The container could change the files in another way */

static void test_read_only_inside(void)
{
	char all[600], part[600], single[600], linked[600];

	store_files((struct ocre_oci_info){0});
	tmp_mkdir("host");
	tmp_mkdir("host/conf");
	tmp_mkdir("host2");
	tmp_write("host/conf/a=b", "a", 1);
	const bool has_links = tmp_symlink("host/conf", "link");

	snprintf(all, sizeof(all), "%s:/all", tmp_path("host"));
	snprintf(part, sizeof(part), "%s:/part:ro", tmp_path("host/conf"));
	snprintf(single, sizeof(single), "%s:/file:ro", tmp_path("host/conf/a=b"));
	snprintf(linked, sizeof(linked), "%s:/linked:ro", tmp_path("link"));

	char other[600], read_only[600];

	snprintf(other, sizeof(other), "%s:/other:ro", tmp_path("host2"));
	snprintf(read_only, sizeof(read_only), "%s:/all:ro", tmp_path("host"));

	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST(part, all, other, single), NULL, NULL), error.text);
	TEST_ASSERT_EQUAL_STRING(
		"The container can change '/part', because it is also inside of '/all', which is not read-only\n"
		"The container can change '/file', because it is also inside of '/all', which is not read-only\n",
		warnings);
	remove_it();

	/* Not every file system has links */

	if (has_links) {
		TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST(all, linked), NULL, NULL), error.text);
		TEST_ASSERT_EQUAL_STRING("The container can change '/linked', because it is also inside of '/all', "
					 "which is not read-only\n",
					 warnings);
		remove_it();
	}

	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST(part, read_only, other), NULL, LIST("filesystem")), error.text);
	TEST_ASSERT_EQUAL_STRING("", warnings);
	remove_it();

	/* The same directory twice */

	snprintf(other, sizeof(other), "%s:/other:ro", tmp_path("host"));
	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST(all, other), NULL, NULL), error.text);
	TEST_ASSERT_EQUAL_STRING(
		"The container can change '/other', because it is also mounted at '/all', which is not read-only\n",
		warnings);
	remove_it();

	/* With the driver, and its options in another order */

	char device[600];

	snprintf(device, sizeof(device), "/device=bind,ro,src=%s", tmp_path("host"));
	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST(all), LIST(device), NULL), error.text);
	TEST_ASSERT_EQUAL_STRING(
		"The container can change '/device', because it is also mounted at '/all', which is not read-only\n",
		warnings);
	remove_it();

	/* A part of the read-only directory. If it is at its own place, this is what the user wants. */

	snprintf(device, sizeof(device), "/device=bind,ro=,src=%s", tmp_path("host"));
	snprintf(part, sizeof(part), "%s:/device/conf", tmp_path("host/conf"));
	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST(part), LIST(device), NULL), error.text);
	TEST_ASSERT_EQUAL_STRING("", warnings);
	remove_it();
	snprintf(part, sizeof(part), "%s:/part", tmp_path("host/conf"));
	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST(part), LIST(device), NULL), error.text);
	TEST_ASSERT_EQUAL_STRING("The container can change a part of '/device', because it is also mounted at '/part', "
				 "which is not read-only\n",
				 warnings);
	remove_it();

	/* A new volume */

	snprintf(all, sizeof(all), "%s:/all", tmp_dir);
	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST(all, "new:/nothing:ro"), NULL, NULL), error.text);
	TEST_ASSERT_EQUAL_STRING(
		"The container can change '/nothing', because it is also inside of '/all', which is not read-only\n",
		warnings);
}

/* It exists already, for example because its first container has nothing there */

static void test_empty_volume(void)
{
	store_files((struct ocre_oci_info){0});
	tmp_mkdir("volumes");
	tmp_mkdir("volumes/v");

	struct stat before, after;

	TEST_ASSERT_EQUAL_INT(0, stat(tmp_path("volumes/v"), &before));
	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST("v:/data"), NULL, NULL), error.text);
	assert_file("volumes/v/settings", "settings");
	assert_file("volumes/v/sub/deep", "deep");
	TEST_ASSERT_FALSE(tmp_exists("volumes/.c"));

	/* A container can have it open */

	TEST_ASSERT_EQUAL_INT(0, stat(tmp_path("volumes/v"), &after));
	TEST_ASSERT_EQUAL_UINT64(before.st_ino, after.st_ino);
	remove_it();

	/* What cannot be moved does not stay anywhere */

	tmp_mkdir("volumes/w");
	rename_errno = EIO;
	TEST_ASSERT_NULL(create(LIST("w:/data"), NULL, NULL));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "Failed to fill"), error.text);
	TEST_ASSERT_FALSE(tmp_exists("volumes/w/settings"));
	TEST_ASSERT_FALSE(tmp_exists("volumes/.c"));

	/* If only a part can be moved, the next container moves the rest, also if its image has nothing there. A
	 * container could already have changed the first files, so they never go back. The first call is for the hidden
	 * directory itself, and there are five entries. */

	for (rename_only = 2; rename_only <= 6; rename_only++) {
		rename_errno = EIO;
		rename_calls = 0;
		TEST_ASSERT_NULL(create(LIST("w:/data"), NULL, NULL));
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "Failed to fill"), error.text);
		TEST_ASSERT_EQUAL(rename_only == 2, ocre_volume_is_empty(tmp_dir, "w"));
		TEST_ASSERT_FALSE(tmp_exists("volumes/.c"));
		TEST_ASSERT_TRUE(tmp_exists("volumes/.=w"));

		const bool is_there = tmp_exists("volumes/w/settings");

		if (is_there) {
			tmp_write("volumes/w/settings", "changed", 7);
		}

		rename_errno = 0;
		TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST("w:/nothing"), NULL, NULL), error.text);
		assert_file("volumes/w/settings", is_there ? "changed" : "settings");
		assert_file("volumes/w/sub/deep", "deep");
		TEST_ASSERT_FALSE(tmp_exists("volumes/.=w"));
		remove_it();
		ocre_util_rm_rf(tmp_path("volumes/w"));
		tmp_mkdir("volumes/w");
	}

	/* The next volume with this name does not get what is left of this one */

	rename_errno = EIO;
	rename_only = 3;
	rename_calls = 0;
	TEST_ASSERT_NULL(create(LIST("w:/data"), NULL, NULL));
	rename_errno = 0;
	TEST_ASSERT_TRUE(tmp_exists("volumes/.=w"));
	TEST_ASSERT_EQUAL_INT(0, ocre_volume_remove(tmp_dir, "w", &error));
	TEST_ASSERT_FALSE(tmp_exists("volumes/.=w"));
	TEST_ASSERT_FALSE(tmp_exists("volumes/w"));
	tmp_mkdir("volumes/w");

	/* If the power was lost before, this is finished first, so nobody uses a volume with only a part of the files
	 */

	tmp_mkdir("volumes/.=w");
	tmp_write("volumes/.=w/other", "other", 5);
	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST("w:/nothing"), NULL, NULL), error.text);
	assert_file("volumes/w/other", "other");
	TEST_ASSERT_FALSE(tmp_exists("volumes/.=w"));
	remove_it();
	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path("volumes/w/other")));
	tmp_mkdir("volumes/.=w");
	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST("w:/data"), NULL, NULL), error.text);
	assert_file("volumes/w/settings", "settings");
	assert_file("volumes/w/sub/deep", "deep");
	TEST_ASSERT_FALSE(tmp_exists("volumes/.c"));
	remove_it();
}

/* There is no space for the prefix of the hidden directory */
static void test_longest_name(void)
{
	char name[NAME_MAX + 1] = {0};
	char mount[NAME_MAX + 10];

	store_files((struct ocre_oci_info){0});
	memset(name, 'n', NAME_MAX);
	snprintf(mount, sizeof(mount), "%s:/data", name);

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST(mount), NULL, NULL), error.text);
		remove_it();
	}

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_volume_remove(tmp_dir, name, &error), error.text);
	TEST_ASSERT_EQUAL_INT(-1, ocre_volume_remove(tmp_dir, name, &error));
	TEST_ASSERT_EQUAL(OCRE_ERROR_NOT_FOUND, error.code);
}

/* The power is lost while the files are moved */

static void test_half_filled_volume(void)
{
	tmp_mkdir("volumes");
	tmp_mkdir("volumes/v");
	tmp_write("volumes/v/one", "changed", 7);
	tmp_mkdir("volumes/.=v");
	tmp_write("volumes/.=v/one", "1", 1);
	tmp_write("volumes/.=v/two", "2", 1);
	tmp_mkdir("volumes/.=v/sub");
	tmp_write("volumes/.=v/sub/three", "3", 1);
	tmp_mkdir("volumes/.=missing");
	tmp_write("volumes/.=missing/one", "1", 1);

	ocre_volume_clean(tmp_dir);
	assert_file("volumes/v/one", "changed");
	assert_file("volumes/v/two", "2");
	assert_file("volumes/v/sub/three", "3");
	TEST_ASSERT_FALSE(tmp_exists("volumes/.=v"));
	TEST_ASSERT_FALSE(tmp_exists("volumes/.=missing"));
	TEST_ASSERT_FALSE(tmp_exists("volumes/missing"));

	/* Without memory, a part of the files can already be there. The next one moves the rest. */

	for (int i = 1, failed = true; failed; i++) {
		ocre_util_rm_rf(tmp_path("volumes/v"));
		ocre_util_rm_rf(tmp_path("volumes/.=v"));
		tmp_mkdir("volumes/v");
		tmp_mkdir("volumes/.=v");
		tmp_write("volumes/.=v/one", "1", 1);
		tmp_write("volumes/.=v/two", "2", 1);
		fail_alloc_start(i);
		ocre_volume_clean(tmp_dir);
		failed = fail_alloc_stop();
		TEST_ASSERT_TRUE(failed || (tmp_exists("volumes/v/one") && tmp_exists("volumes/v/two")));
		TEST_ASSERT_TRUE(tmp_exists("volumes/v/one") != tmp_exists("volumes/.=v/one"));
		TEST_ASSERT_TRUE(tmp_exists("volumes/v/two") != tmp_exists("volumes/.=v/two"));
		ocre_volume_clean(tmp_dir);
		assert_file("volumes/v/one", "1");
		assert_file("volumes/v/two", "2");
		TEST_ASSERT_FALSE(tmp_exists("volumes/.=v"));
	}
}

static void count_volume(void *arg, const char *name)
{
	TEST_ASSERT_EQUAL_STRING("v", name);
	(*(int *)arg)++;
}

/* How many times somebody gets something from an empty directory: "." and "..", but not with every file system */
static int count_first_entries(const char *name)
{
	int count = 0;
	DIR *directory = opendir(tmp_path(name));

	TEST_ASSERT_NOT_NULL(directory);

	while (__real_readdir(directory)) {
		count++;
	}

	closedir(directory);

	return count;
}

/* The end of a directory that cannot be read is not its end */
static void test_read_error(void)
{
	bool failed = true;
	int count = 0;

	tmp_mkdir("volumes");

	const int first = count_first_entries("volumes");

	for (int i = 0; failed; i++) {
		ocre_util_rm_rf(tmp_path("volumes/v"));
		ocre_util_rm_rf(tmp_path("volumes/.=v"));
		tmp_mkdir("volumes/v");
		tmp_mkdir("volumes/.=v");
		tmp_write("volumes/.=v/one", "1", 1);
		tmp_write("volumes/.=v/two", "2", 1);
		error = (struct ocre_error){0};
		entries_before_error = i;

		const int rc = ocre_volume_create(tmp_dir, "v", NULL, NULL, "c", &error);

		failed = !entries_before_error;
		entries_before_error = -1;
		TEST_ASSERT_TRUE(rc || (tmp_exists("volumes/v/one") && tmp_exists("volumes/v/two")));
		TEST_ASSERT_TRUE(tmp_exists("volumes/v/one") != tmp_exists("volumes/.=v/one"));
		TEST_ASSERT_TRUE(tmp_exists("volumes/v/two") != tmp_exists("volumes/.=v/two"));
		TEST_ASSERT_TRUE(!i || i > first + 1 || rc);
		ocre_error_clear(&error);

		/* The next one moves the rest */

		TEST_ASSERT_EQUAL_INT(0, ocre_volume_create(tmp_dir, "v", NULL, NULL, "c", &error));
		assert_file("volumes/v/one", "1");
		assert_file("volumes/v/two", "2");
		TEST_ASSERT_FALSE(tmp_exists("volumes/.=v"));
	}

	/* The reason is not that the directory is not empty */

	entries_before_error = 0;

	const int removed = ocre_util_rm_rf(tmp_path("volumes/v"));
	const int remove_errno = errno;

	entries_before_error = -1;
	TEST_ASSERT_EQUAL_INT(-1, removed);
	TEST_ASSERT_EQUAL_INT(EIO, remove_errno);

	/* This one could have files */

	ocre_util_rm_rf(tmp_path("volumes/v"));
	tmp_mkdir("volumes/v");
	TEST_ASSERT_TRUE(ocre_volume_is_empty(tmp_dir, "v"));

	for (int i = 0; i <= first; i++) {
		entries_before_error = i;

		const bool empty = ocre_volume_is_empty(tmp_dir, "v");

		entries_before_error = -1;
		TEST_ASSERT_FALSE(empty);
	}

	for (int i = 0; i <= first + 1; i++) {
		entries_before_error = i;

		const int rc = ocre_volume_list(tmp_dir, count_volume, &count, &error);

		entries_before_error = -1;
		TEST_ASSERT_EQUAL_INT(-1, rc);
		TEST_ASSERT_EQUAL_STRING(with_reason("Failed to read the volumes", EIO), error.text);
		ocre_error_clear(&error);
	}

	count = 0;
	TEST_ASSERT_EQUAL_INT(0, ocre_volume_list(tmp_dir, count_volume, &count, &error));
	TEST_ASSERT_EQUAL_INT(1, count);
}

/* Nothing is copied for a container that cannot change it */

static void test_read_only_volume(void)
{
	store_files((struct ocre_oci_info){.volumes = LIST("/data")});

	for (int i = 0; i < 2; i++) {
		assert_created("/data=image,src=data /var/lib/app=image,src=var/lib/app "
			       "/nothing=bind,src=@/volumes/n,ro " IMAGE_PROGRAM " " IMAGE_WEB " " IMAGE_CURRENT
			       " " IMAGE_VAR,
			       LIST("v:/./data/:ro", "w:/var/lib/app:ro", "n:/nothing:ro"), NULL, NULL);
		TEST_ASSERT_EQUAL_STRING("The container cannot write in '/data', because it is mounted with 'ro'\n",
					 warnings);
		TEST_ASSERT_TRUE(tmp_exists("volumes/v"));
		TEST_ASSERT_FALSE(tmp_exists("volumes/v/settings"));
		remove_it();
	}

	/* Without files in the image, the container has to see what others write into the volume */

	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST("v:/var/void:ro"), NULL, NULL), error.text);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(fake_last()->devices, "/var/void=bind,src="), fake_last()->devices);
	remove_it();

	/* A link to a directory with files */

	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST("v:/current:ro"), NULL, NULL), error.text);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(fake_last()->devices, IMAGE_CURRENT), fake_last()->devices);
	remove_it();

	/* With its own root directory, there is no copy either */

	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST("v:/data:ro"), NULL, LIST("filesystem")), error.text);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(fake_last()->devices, IMAGE_DATA), fake_last()->devices);
	TEST_ASSERT_FALSE(tmp_exists("containers/c/rootfs/data"));
	remove_it();

	/* The option can also have an empty value */

	char root[600];

	tmp_mkdir("other");

	for (int i = 0; i < 2; i++) {
		snprintf(root, sizeof(root), i ? "/data=bind,src=%s,ro=" : "/data=bind,ro=,src=%s", tmp_path("other"));
		TEST_ASSERT_NOT_NULL_MESSAGE(create(NULL, LIST(root), NULL), error.text);
		TEST_ASSERT_EQUAL_STRING("The container cannot write in '/data', because it is mounted with 'ro'\n",
					 warnings);
		remove_it();
	}

	/* The path ends with a '\\', which is not for the ',' after it */

	tmp_mkdir("end\\");
	snprintf(root, sizeof(root), "/data=bind,src=%s\\,ro", tmp_path("end\\"));
	TEST_ASSERT_NOT_NULL_MESSAGE(create(NULL, LIST(root), NULL), error.text);
	TEST_ASSERT_EQUAL_STRING("The container cannot write in '/data', because it is mounted with 'ro'\n", warnings);
	remove_it();

	/* A '\\' can be before any character */

	snprintf(root, sizeof(root), "/data=b\\ind,src=%s,\\r\\o", tmp_path("other"));
	TEST_ASSERT_NOT_NULL_MESSAGE(create(NULL, LIST(root), NULL), error.text);
	TEST_ASSERT_EQUAL_STRING("The container cannot write in '/data', because it is mounted with 'ro'\n", warnings);
	remove_it();

	/* Another mount for the same path can be writable. A ',' in a path is not an option. */

	snprintf(root, sizeof(root), "/=bind,ro,src=%s", tmp_path("other"));
	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST("v:/data"), LIST(root), NULL), error.text);
	TEST_ASSERT_EQUAL_STRING("", warnings);
	remove_it();
	ocre_util_rm_rf(tmp_path("volumes/v"));
	tmp_mkdir("a,ro,b");

	char source[600];

	snprintf(source, sizeof(source), "%s:/data", tmp_path("a,ro,b"));
	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST(source), NULL, NULL), error.text);
	TEST_ASSERT_EQUAL_STRING("", warnings);
	remove_it();
	tmp_mkdir("volumes/v");

	/* As soon as there is something in the volume, it counts */

	tmp_write("volumes/v/mine", "mine", 4);
	assert_created("/data=bind,src=@/volumes/v,ro " IMAGE_PROGRAM " " IMAGE_WEB " " IMAGE_CURRENT " " IMAGE_VAR,
		       LIST("v:/data:ro"), NULL, NULL);
}

/* One of the mounts fills the volume, so all of them have to show it */
static void test_volume_mounted_twice(void)
{
	store_files((struct ocre_oci_info){0});

	for (int i = 0; i < 2; i++) {
		TEST_ASSERT_NOT_NULL_MESSAGE(
			create(i ? LIST("v:/data", "v:/web:ro") : LIST("v:/web:ro", "v:/data"), NULL, NULL),
			error.text);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(fake_last()->devices, "/web=bind,src="), fake_last()->devices);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(fake_last()->devices, "/data=bind,src="), fake_last()->devices);
		assert_file("volumes/v/settings", "settings");
		remove_it();
		ocre_util_rm_rf(tmp_path("volumes/v"));
	}

	/* If nobody fills it, both read the image */

	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST("v:/web:ro", "v:/data:ro"), NULL, NULL), error.text);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(fake_last()->devices, IMAGE_WEB), fake_last()->devices);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(fake_last()->devices, IMAGE_DATA), fake_last()->devices);
	remove_it();
}

/* The container is gone, but the user has to know that something is left */
static void test_files_stay(void)
{
	store_files((struct ocre_oci_info){0});

	struct ocre_container *container = create(NULL, NULL, LIST("filesystem"));

	TEST_ASSERT_NOT_NULL_MESSAGE(container, error.text);
	entries_before_error = 0;

	const int rc = ocre_context_remove_container(context, container, &error);

	entries_before_error = -1;
	TEST_ASSERT_EQUAL_INT(-1, rc);
	TEST_ASSERT_EQUAL_STRING("The container was removed, but not all of its files", error.text);
	ocre_error_clear(&error);
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "c", NULL));
}

static void test_own_volumes(void)
{
	store_files((struct ocre_oci_info){
		.volumes = LIST("/data", "/data/sub", "/var/lib/app", "/nothing/at/all", "/used/by/user")});
	assert_created("/=bind,src=@/containers/c/rootfs /used=bind,src=@/volumes/v "
		       "/var/lib/app=bind,src=@/containers/c/volumes/var/lib/app " IMAGE_PROGRAM " " IMAGE_WEB
		       " " IMAGE_CURRENT " " IMAGE_VAR,
		       LIST("v:/used"), NULL, LIST("filesystem"));
	TEST_ASSERT_EQUAL_STRING("", warnings);
	assert_file("containers/c/rootfs/data/settings", "settings");
	assert_file("containers/c/rootfs/data/sub/deep", "deep");
	assert_file("containers/c/volumes/var/lib/app/x", "x");
	TEST_ASSERT_FALSE(tmp_exists("containers/c/volumes/var/other"));

	/* The program must not reach what is mounted again at the next start: it could put a link there */

	TEST_ASSERT_FALSE(tmp_exists("containers/c/rootfs/var"));
	TEST_ASSERT_TRUE(tmp_exists("containers/c/rootfs/nothing/at/all"));
	TEST_ASSERT_FALSE(tmp_exists("containers/c/rootfs/used"));
	TEST_ASSERT_FALSE(tmp_exists("containers/c/rootfs/web"));
	remove_it();
	TEST_ASSERT_FALSE(tmp_exists("containers/c"));
}

static void test_needs(void)
{
	store_files((struct ocre_oci_info){
		.volumes = LIST("/data"),
		.needs = LIST("a=/web=directory,ro", "b=/web/index=file,ro", "c=/data=directory,ro")});
	TEST_ASSERT_NOT_NULL_MESSAGE(create(NULL, NULL, NULL), error.text);
	remove_it();
	TEST_ASSERT_NOT_NULL_MESSAGE(create(NULL, NULL, LIST("filesystem")), error.text);
	remove_it();

	/* Something else hides them */

	TEST_ASSERT_NULL(create(NULL, LIST("/web=null"), NULL));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "/web/index"), error.text);

	/* The root directory of the container is below the files of the image */

	store_files((struct ocre_oci_info){.needs = LIST("a=/web=directory")});
	TEST_ASSERT_NULL(create(NULL, NULL, LIST("filesystem")));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "-v VOLUME:/web"), error.text);
	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST("v:/web"), NULL, LIST("filesystem")), error.text);
	remove_it();

	store_files((struct ocre_oci_info){.volumes = LIST("/data"),
					   .needs = LIST("a=/data=directory", "b=/data/sub=directory")});
	TEST_ASSERT_NULL(create(NULL, NULL, NULL));
	TEST_ASSERT_NOT_NULL_MESSAGE(create(NULL, NULL, LIST("filesystem")), error.text);
	remove_it();

	/* It is a file, and not a directory */

	store_files((struct ocre_oci_info){.needs = LIST("a=/web/index=directory,ro")});
	TEST_ASSERT_NULL(create(NULL, NULL, NULL));
	store_files((struct ocre_oci_info){.needs = LIST("a=/web=file,ro")});
	TEST_ASSERT_NULL(create(NULL, NULL, NULL));
	store_files((struct ocre_oci_info){.needs = LIST("a=/no=file,ro")});
	TEST_ASSERT_NULL(create(NULL, NULL, NULL));
}

/* The path is there, but only its driver knows what it serves */

static void test_protocols(void)
{
	fake.checks_files = true;
	store_files((struct ocre_oci_info){.needs = LIST("a=/dev/a=timer", "b=/dev/b=random")});
	TEST_ASSERT_NOT_NULL_MESSAGE(create(NULL, LIST("/dev/a=timer", "/dev/b=random"), NULL), error.text);
	TEST_ASSERT_EQUAL_STRING("", warnings);
	remove_it();

	/* All of them are told */

	TEST_ASSERT_NULL(create(NULL, LIST("/dev/a=random", "/dev/b=timer"), NULL));
	TEST_ASSERT_EQUAL_STRING("The image needs 'timer' in '/dev/a', and the driver 'random' gives 'random' ('a')\n"
				 "The image needs 'random' in '/dev/b', and the driver 'timer' gives 'timer' ('b')",
				 error.text);
}

/* The ones of the user and of the image count */

static void test_variables(void)
{
	struct ocre_container_args arguments = {0};

	store_files((struct ocre_oci_info){.environment = LIST("OF_IMAGE=1"),
					   .needs = LIST("a=env=OF_IMAGE", "b=env=OF_USER")});
	TEST_ASSERT_NULL(create(NULL, NULL, NULL));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "-e OF_USER=VALUE files"), error.text);
	TEST_ASSERT_NULL_MESSAGE(strstr(error.text, "OF_IMAGE"), error.text);
	ocre_error_clear(&error);
	arguments.envp = (const char *[]){"OF_USER=2", NULL};
	TEST_ASSERT_NOT_NULL_MESSAGE(ocre_context_create_container(context, "files", "c", true, &arguments, &error),
				     error.text);
}

/* Another container creates the volume at the same time */

static void test_race(void)
{
	store_files((struct ocre_oci_info){.volumes = LIST("/data")});
	other_was_faster = true;
	other_file = "volumes/v/other";
	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST("v:/data"), NULL, NULL), error.text);
	assert_file("volumes/v/other", "other");
	TEST_ASSERT_FALSE(tmp_exists("volumes/v/settings"));
	TEST_ASSERT_FALSE(tmp_exists("volumes/.c"));
	remove_it();

	/* With ":ro", it leaves the volume empty. Then it still gets the files. */

	other_was_faster = true;
	other_file = NULL;
	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST("e:/data"), NULL, NULL), error.text);
	TEST_ASSERT_FALSE(other_was_faster);
	assert_file("volumes/e/settings", "settings");
	assert_file("volumes/e/sub/deep", "deep");
	TEST_ASSERT_FALSE(tmp_exists("volumes/.c"));
	TEST_ASSERT_FALSE(tmp_exists("volumes/.=e"));
	remove_it();
	rename_errno = EIO;
	TEST_ASSERT_NULL(create(LIST("w:/data"), NULL, NULL));
	TEST_ASSERT_NOT_NULL(strstr(error.text, strerror(EIO)));
	TEST_ASSERT_FALSE(tmp_exists("volumes/w"));
	TEST_ASSERT_FALSE(tmp_exists("volumes/.c"));
}

/* What is left from a loss of the power does not matter, and is removed */

static void test_leftovers(void)
{
	store_files((struct ocre_oci_info){.volumes = LIST("/data")});
	tmp_mkdir("volumes");
	tmp_mkdir("volumes/.c");
	tmp_write("volumes/.c/settings", "half", 4);
	tmp_mkdir("volumes/.other");
	tmp_mkdir("volumes/.other/sub");
	tmp_mkdir("volumes/old");
	TEST_ASSERT_NOT_NULL_MESSAGE(create(LIST("v:/data"), NULL, NULL), error.text);
	assert_file("volumes/v/settings", "settings");
	TEST_ASSERT_TRUE(tmp_exists("volumes/.other"));

	/* If it cannot be removed, its files must not get into the new volume. Here, root can remove everything, so the
	 * memory is missing. */

	char digits[65] = "";

	memset(digits, 'a', sizeof(digits) - 1);

	const struct ocre_oci_info info = {.layers = (char *[]){digits, NULL}, .others = 1};
	struct ocre_error reason = {0};
	struct ocre_image_files *files = ocre_container_files_open(tmp_path("images"), &info, &reason);

	TEST_ASSERT_NOT_NULL_MESSAGE(files, reason.text);

	tmp_mkdir("volumes/.d");
	tmp_write("volumes/.d/settings", "half", 4);

	bool failed = true;

	for (int i = 1; failed; i++) {
		fail_alloc_start(i);

		const int rc = ocre_volume_create(tmp_dir, "w", files, "/missing", "d", &reason);

		failed = fail_alloc_stop();
#ifdef OCRE_TEST_BOARD_DIRECTORY
		/* There, functions such as unlinkat() and lstat() need memory too, and ocre_util_rm_rf() calls them
		 * again */

		TEST_ASSERT_TRUE(rc == 1 || (rc == -1 && failed));
		TEST_ASSERT_EQUAL_INT(rc == 1, tmp_exists("volumes/w"));

		if (failed && rc == 1) {
			TEST_ASSERT_FALSE(tmp_exists("volumes/w/settings"));
			TEST_ASSERT_EQUAL_INT(0, ocre_volume_remove(tmp_dir, "w", NULL));
			tmp_mkdir("volumes/.d");
			tmp_write("volumes/.d/settings", "half", 4);
		}
#else
		TEST_ASSERT_EQUAL_INT(failed ? -1 : 1, rc);
		TEST_ASSERT_EQUAL_INT(!failed, tmp_exists("volumes/w"));
#endif
		ocre_error_clear(&reason);
	}

	ocre_container_files_close(files);
	TEST_ASSERT_FALSE(tmp_exists("volumes/w/settings"));

	ocre_volume_clean(tmp_dir);
	TEST_ASSERT_FALSE(tmp_exists("volumes/.other"));
	TEST_ASSERT_TRUE(tmp_exists("volumes/old"));
	assert_file("volumes/v/settings", "settings");
	ocre_volume_clean(tmp_path("nothing"));
}

/* The volumes stay if the runtime engine fails, because somebody else could already use them */

static void test_failed_create(void)
{
	store_files((struct ocre_oci_info){.volumes = LIST("/data")});
	fake.create_fails = true;
	TEST_ASSERT_NULL(create(LIST("v:/data", "w:/nothing"), NULL, LIST("filesystem")));
	assert_file("volumes/v/settings", "settings");
	TEST_ASSERT_TRUE(tmp_exists("volumes/w"));
	TEST_ASSERT_FALSE(tmp_exists("containers/c"));
	fake.create_fails = false;

	/* A file is there */

	tmp_write("volumes/file", "abc", 3);
	TEST_ASSERT_NULL(create(LIST("file:/data"), NULL, NULL));
	assert_file("volumes/file", "abc");
}

static struct ocre_image_files *open_files(const struct bytes *tar)
{
	char layer[] = "layer";
	const struct ocre_oci_info info = {.layers = LIST(layer)};

	write_layer(layer, tar);

	return ocre_container_files_open(tmp_path("images"), &info, &error);
}

/* The links of an image can lead around in a circle */

static void test_circle(void)
{
	struct bytes tar = {0};

	tar_add(&tar, '0', "data/a", "a");
	tar_add_link(&tar, '2', "data/again", "/data");
	tar_add_link(&tar, '2', "data/self", "self");
	tar_end(&tar);

	struct ocre_image_files *files = open_files(&tar);

	bytes_free(&tar);
	TEST_ASSERT_NOT_NULL_MESSAGE(files, error.text);
	tmp_mkdir("target");

	const int rc = ocre_container_files_copy(files, "/data", tmp_path("target"), &error);

	TEST_ASSERT_EQUAL_INT(-1, rc);
	TEST_ASSERT_TRUE_MESSAGE(strstr(error.text, "lead to more than") || strstr(error.text, strerror(ENAMETOOLONG)),
				 error.text);
	assert_file("target/again/again/a", "a");
	TEST_ASSERT_EQUAL_INT(0, ocre_container_files_copy(files, "/no", tmp_path("target"), NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_files_copy(NULL, "/data", tmp_path("target"), NULL));
	ocre_container_files_close(files);
	ocre_container_files_close(NULL);
	TEST_ASSERT_NULL(ocre_container_files_get_image(NULL));
	TEST_ASSERT_NULL(ocre_container_files_get_table(NULL));
}

static void test_copy_fails(void)
{
	struct bytes tar = {0};

	tar_add(&tar, '0', "data/sub/b", "b");
	tar_add(&tar, '0', "data/a", "abc");
	tar_end(&tar);

	struct ocre_image_files *files = open_files(&tar);

	TEST_ASSERT_NOT_NULL_MESSAGE(files, error.text);

	/* There is no such directory */

	TEST_ASSERT_EQUAL_INT(-1, ocre_container_files_copy(files, "/data", tmp_path("no"), &error));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "Failed to copy '/data' of the image: "), error.text);
	ocre_error_clear(&error);

	/* The layer has become shorter, or it is not there */

	tmp_mkdir("other");
	tmp_write("images/layers/layer", tar.data, 600);
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_files_copy(files, "/data", tmp_path("other"), &error));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, strerror(EIO)), error.text);
	ocre_error_clear(&error);
	remove(tmp_path("images/layers/layer"));
	tmp_mkdir("last");
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_files_copy(files, "/data", tmp_path("last"), &error));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, strerror(ENOENT)), error.text);
	ocre_container_files_close(files);
	bytes_free(&tar);
}

#ifndef __ZEPHYR__
static void test_copy_does_not_overwrite(void)
{
	struct bytes tar = {0};

	tar_add(&tar, '0', "data/a", "abc");
	tar_end(&tar);

	struct ocre_image_files *files = open_files(&tar);

	TEST_ASSERT_NOT_NULL_MESSAGE(files, error.text);
	tmp_mkdir("target");
	tmp_write("target/a", "mine", 4);
	TEST_ASSERT_EQUAL_INT(-1, ocre_container_files_copy(files, "/data", tmp_path("target"), NULL));
	assert_file("target/a", "mine");
	ocre_container_files_close(files);
	bytes_free(&tar);
}
#else
SKIPPED_TEST(test_copy_does_not_overwrite, "Zephyr ignores O_EXCL")
#endif

static void test_damaged_image(void)
{
	store_files((struct ocre_oci_info){0});
	tmp_write("images/layers/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "abc", 3);
	TEST_ASSERT_NULL(create(NULL, NULL, NULL));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "The image is damaged: "), error.text);
	remove(tmp_path("images/layers/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
	TEST_ASSERT_NULL(create(NULL, NULL, NULL));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "Failed to read the files of the image: "), error.text);
	TEST_ASSERT_FALSE(tmp_exists("containers/c"));
}

/* What the driver asks for */

static void test_driver(void)
{
	char name[4];
	struct bytes tar = {0};
	struct ocre_vfs_image_file file;

	tar_add(&tar, '0', "web/a", "abc");
	tar_add(&tar, '0', "web/long", "");
	tar_add_link(&tar, '2', "link", "web");
	tar_end(&tar);

	struct ocre_image_files *files = open_files(&tar);

	bytes_free(&tar);
	TEST_ASSERT_NOT_NULL_MESSAGE(files, error.text);

	const struct ocre_vfs_image *image = ocre_container_files_get_image(files);

	TEST_ASSERT_EQUAL_INT(0, image->find(image, "link/a", &file));
	TEST_ASSERT_EQUAL_STRING("web/a", file.path);
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_REGULAR_FILE, file.type);
	TEST_ASSERT_EQUAL_STRING(tmp_path("images/layers/layer"), file.layer_path);
	TEST_ASSERT_EQUAL_UINT64(512, file.offset);
	TEST_ASSERT_EQUAL_UINT64(3, file.size);
	TEST_ASSERT_EQUAL_INT(0, image->find(image, "link", &file));
	TEST_ASSERT_EQUAL_STRING("web", file.path);
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_DIRECTORY, file.type);
	TEST_ASSERT_EQUAL_INT(-ENOENT, image->find(image, "no", &file));
	TEST_ASSERT_EQUAL_INT(0, image->list(image, "web", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_STRING("a", name);
	TEST_ASSERT_EQUAL_INT(-ENAMETOOLONG, image->list(image, "web", 1, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-ENOENT, image->list(image, "web", 2, name, sizeof(name)));
	ocre_container_files_close(files);
}

static struct ocre_container *create_with(const char *entrypoint, char **argv)
{
	const struct ocre_container_args arguments = {.entrypoint = entrypoint, .argv = (const char **)argv};

	ocre_error_clear(&error);

	return ocre_context_create_container(context, "files", "c", true, &arguments, &error);
}

static void assert_program(const char *entrypoint, char **argv, const char *program, const char *argument)
{
	TEST_ASSERT_NOT_NULL_MESSAGE(create_with(entrypoint, argv), error.text);

	const struct fake_container *container = fake_last();
	const bool other = !strcmp(program, "web/other.wasm");

	/* The runtime engine shows the text of the user as the name */

	TEST_ASSERT_EQUAL_UINT64(other ? OTHER_SIZE : 1, container->image_size);
	TEST_ASSERT_EQUAL_UINT64(other ? 1024 + 512 + 512 : 0, container->image_offset);
	TEST_ASSERT_EQUAL_STRING(entrypoint && *entrypoint ? entrypoint
				 : argv			   ? argv[0]
							   : "/image.wasm",
				 container->program);
	TEST_ASSERT_EQUAL_STRING(argument, container->argv[0]);
	remove_it();
}

static void assert_no_program(const char *entrypoint, char **argv, const char *message)
{
	TEST_ASSERT_NULL(create_with(entrypoint, argv));
	TEST_ASSERT_EQUAL_STRING(message, error.text);
	TEST_ASSERT_FALSE(tmp_exists("containers/c"));
}

/* Another program of the same image */

static void test_entrypoint(void)
{
	store_files((struct ocre_oci_info){.workdir = "/web"});
	assert_program("/web/other.wasm", NULL, "web/other.wasm", NULL);
	assert_program("/web/link", LIST("-v"), "web/other.wasm", "-v");
	assert_program("other.wasm", NULL, "web/other.wasm", NULL);
	assert_program("", LIST("/web/other.wasm", "a"), "web/other.wasm", "a");
	assert_no_program("/no.wasm", NULL, "The image has no file '/no.wasm'. It has: '/image.wasm'");
	assert_no_program("/web", NULL, "The image has no file '/web'. It has: '/image.wasm'");
	assert_no_program("/", NULL, "'/' cannot be the path of a program in the image");
	assert_no_program("../image.wasm", NULL, "'../image.wasm' cannot be the path of a program in the image");
	assert_no_program("/web/index", NULL, "'/web/index' is not a WebAssembly file");

	/* Only CMD. Its arguments replace the program. */

	store_files((struct ocre_oci_info){.command = LIST("/image.wasm", "80")});
	assert_program(NULL, NULL, "image.wasm", "80");
	assert_program(NULL, LIST("/web/other.wasm", "-v"), "web/other.wasm", "-v");
	assert_no_program(NULL, LIST("-v"), "The image has no file '/-v'. It has: '/image.wasm'");
}

static void test_entrypoint_without_memory(void)
{
	bool failed = true;

	store_files((struct ocre_oci_info){0});

	for (int i = 1; failed; i++) {
		fail_alloc_start(i);

		const struct ocre_container *container = create_with("/web/other.wasm", NULL);

		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_MESSAGE(failed, !container, error.text);
		TEST_ASSERT_EQUAL(failed, !!error.text);
		TEST_ASSERT_FALSE(failed && tmp_exists("containers/c"));
	}
}

static void test_no_memory(void)
{
	bool failed = true;
	char device[600];

	snprintf(device, sizeof(device), "/all=bind,ro,src=%s", tmp_dir);
	store_files((struct ocre_oci_info){.volumes = LIST("/data", "/var/lib/app"),
					   .needs = LIST("a=/web/index=file,ro")});

	for (int i = 1; failed; i++) {
		fail_alloc_start(i);

		const struct ocre_container *container = create(LIST("v:/data"), LIST(device), LIST("filesystem"));

		failed = fail_alloc_stop();

		if (failed) {
			/* Without memory for the volume, there is none, or a complete one */

			char number[48];

			snprintf(number, sizeof(number), "allocation %d", i);
			TEST_ASSERT_NULL_MESSAGE(container, number);
			TEST_ASSERT_NOT_NULL_MESSAGE(error.text, number);
			TEST_ASSERT_FALSE(tmp_exists("containers/c"));
			TEST_ASSERT_TRUE(!tmp_exists("volumes/v") || tmp_exists("volumes/v/sub/deep"));
		} else {
			TEST_ASSERT_NOT_NULL_MESSAGE(container, error.text);
			assert_file("volumes/v/sub/deep", "deep");
			assert_file("containers/c/volumes/var/lib/app/x", "x");
		}
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_devices);
	RUN_TEST(test_volumes);
	RUN_TEST(test_read_only_inside);
	RUN_TEST(test_empty_volume);
	RUN_TEST(test_longest_name);
	RUN_TEST(test_half_filled_volume);
	RUN_TEST(test_read_error);
	RUN_TEST(test_read_only_volume);
	RUN_TEST(test_volume_mounted_twice);
	RUN_TEST(test_files_stay);
	RUN_TEST(test_own_volumes);
	RUN_TEST(test_needs);
	RUN_TEST(test_protocols);
	RUN_TEST(test_variables);
	RUN_TEST(test_race);
	RUN_TEST(test_leftovers);
	RUN_TEST(test_failed_create);
	RUN_TEST(test_circle);
	RUN_TEST(test_copy_fails);
	RUN_TEST(test_copy_does_not_overwrite);
	RUN_TEST(test_damaged_image);
	RUN_TEST(test_driver);
	RUN_TEST(test_entrypoint);
	RUN_TEST(test_entrypoint_without_memory);
	RUN_TEST(test_no_memory);
	return UNITY_END();
}
