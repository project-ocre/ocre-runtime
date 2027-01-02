/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The driver for the files of an image. The list of the files is a fake. */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include <unity.h>

#include "../../../src/vfs/vfs_container.h"
#include "fail_alloc.h"
#include "files.h"

#define LIST(...) ((const char *const[]){__VA_ARGS__, NULL})

static struct ocre_vfs *vfs;
static char layer[512];
static const struct ocre_vfs_image *asked;

static const struct {
	const char *path;
	const char *real_path;
	enum ocre_vfs_type type;
	uint64_t offset;
	uint64_t size;
} entries[] = {
	{"web", "web", OCRE_VFS_DIRECTORY, 0, 0},
	{"web/index", "web/index", OCRE_VFS_REGULAR_FILE, 3, 5},
	{"web/empty", "web/empty", OCRE_VFS_REGULAR_FILE, 100, 0},
	{"web/sub", "web/sub", OCRE_VFS_DIRECTORY, 0, 0},
	{"link", "web", OCRE_VFS_DIRECTORY, 0, 0},
	{"link/index", "web/index", OCRE_VFS_REGULAR_FILE, 3, 5},
	{"a=,b", "a=,b", OCRE_VFS_REGULAR_FILE, 0, 3},
	{"lost", "lost", OCRE_VFS_REGULAR_FILE, 8, 100},
};

static int find(const struct ocre_vfs_image *image, const char *path, struct ocre_vfs_image_file *file)
{
	asked = image;

	for (size_t i = 0; i < sizeof(entries) / sizeof(entries[0]); i++) {
		if (!strcmp(entries[i].path, path)) {
			*file = (struct ocre_vfs_image_file){.path = entries[i].real_path,
							     .type = entries[i].type,
							     .layer_path = layer,
							     .offset = entries[i].offset,
							     .size = entries[i].size};
			return 0;
		}
	}

	return -ENOENT;
}

static int list(const struct ocre_vfs_image *image, const char *path, unsigned int index, char *name, size_t size)
{
	static const char *const names[] = {"index", "empty", "sub"};

	TEST_ASSERT_EQUAL_PTR(asked, image);

	if (strcmp(path, "web") || index >= 3) {
		return -ENOENT;
	}

	snprintf(name, size, "%s", names[index]);

	return 0;
}

static const struct ocre_vfs_image image = {.find = find, .list = list};

void setUp(void)
{
	/* First, because tearDown() also runs if the directory cannot be created */

	vfs = NULL;
	tmp_dir_create();
	tmp_write("layer", "...index...", 11);
	snprintf(layer, sizeof(layer), "%s", tmp_path("layer"));
}

void tearDown(void)
{
	fail_alloc_stop();

	if (vfs) {
		ocre_vfs_destroy(vfs);
	}

	tmp_dir_remove();
}

static void create(const char *const *devices)
{
	struct ocre_error error = {0};

	vfs = ocre_vfs_create_with_image(devices, &image, NULL, NULL, &error);
	TEST_ASSERT_NOT_NULL_MESSAGE(vfs, error.text);
	ocre_vfs_start(vfs);
}

static int open_file(const char *path, int flags, struct ocre_vfs_file **file)
{
	const struct ocre_vfs_mount *mount;
	const char *relative;

	TEST_ASSERT_EQUAL_INT(OCRE_VFS_INSIDE, ocre_vfs_find(vfs, path, &mount, &relative));

	return ocre_vfs_open(vfs, mount, relative, flags, false, NULL, file);
}

static int get_stat(const char *path, struct ocre_vfs_stat *st)
{
	const struct ocre_vfs_mount *mount;
	const char *relative;

	*st = (struct ocre_vfs_stat){0};
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_INSIDE, ocre_vfs_find(vfs, path, &mount, &relative));

	return ocre_vfs_path_stat(vfs, mount, relative, st);
}

static int get_name(const char *path, unsigned int index, char *name, size_t size)
{
	const struct ocre_vfs_mount *mount;
	const char *relative;

	TEST_ASSERT_EQUAL_INT(OCRE_VFS_INSIDE, ocre_vfs_find(vfs, path, &mount, &relative));

	return ocre_vfs_readdir(vfs, mount, relative, index, name, size);
}

static void test_read(void)
{
	char buffer[16];
	struct ocre_vfs_file *file;
	struct ocre_vfs_file *other;

	create(LIST("/web=image,src=web", "/one=image,src=a\\=\\,b"));
	TEST_ASSERT_EQUAL_INT(0, open_file("/web/index", OCRE_VFS_READ, &file));
	TEST_ASSERT_EQUAL_INT(0, open_file("/one", OCRE_VFS_READ, &other));

	/* Never what is after the file in the layer */

	TEST_ASSERT_EQUAL_INT(5, ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL));
	TEST_ASSERT_EQUAL_MEMORY("index", buffer, 5);
	TEST_ASSERT_EQUAL_INT(2, ocre_vfs_read(file, buffer, 2, 1, false, NULL));
	TEST_ASSERT_EQUAL_MEMORY("nd", buffer, 2);
	TEST_ASSERT_EQUAL_INT(3, ocre_vfs_read(other, buffer, sizeof(buffer), 0, false, NULL));
	TEST_ASSERT_EQUAL_MEMORY("...", buffer, 3);
	TEST_ASSERT_EQUAL_INT(1, ocre_vfs_read(file, buffer, sizeof(buffer), 4, false, NULL));
	TEST_ASSERT_EQUAL_MEMORY("x", buffer, 1);
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_read(file, buffer, sizeof(buffer), 5, false, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_read(file, buffer, sizeof(buffer), UINT64_C(1) << 63, false, NULL));
	ocre_vfs_close(other);
	ocre_vfs_close(file);

	TEST_ASSERT_EQUAL_INT(0, open_file("/web/empty", OCRE_VFS_READ, &file));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL));
	ocre_vfs_close(file);
}

static void test_information(void)
{
	char name[16];
	struct ocre_vfs_stat st;

	create(LIST("/web=image,src=web", "/link=image,src=link", "/one=image,src=a\\=\\,b"));
	TEST_ASSERT_EQUAL_INT(0, get_stat("/web", &st));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_DIRECTORY, st.type);
	TEST_ASSERT_EQUAL_INT(0, get_stat("/link/index", &st));
	TEST_ASSERT_EQUAL_INT(OCRE_VFS_REGULAR_FILE, st.type);
	TEST_ASSERT_EQUAL_UINT64(5, st.size);
	TEST_ASSERT_EQUAL_INT(-ENOENT, get_stat("/web/no", &st));

	/* The names come from the real directory */

	TEST_ASSERT_EQUAL_INT(0, get_name("/link", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_STRING("index", name);
	TEST_ASSERT_EQUAL_INT(0, get_name("/web", 2, name, sizeof(name)));
	TEST_ASSERT_EQUAL_STRING("sub", name);
	TEST_ASSERT_EQUAL_INT(-ENOENT, get_name("/web", 3, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-ENOENT, get_name("/web/no", 0, name, sizeof(name)));
	TEST_ASSERT_EQUAL_INT(-ENOTDIR, get_name("/one", 0, name, sizeof(name)));
}

static void test_changes(void)
{
	struct ocre_vfs_file *file;

	create(LIST("/web=image,src=web"));
	TEST_ASSERT_EQUAL_INT(-EROFS, open_file("/web/index", OCRE_VFS_WRITE, &file));
	TEST_ASSERT_EQUAL_INT(-EROFS, open_file("/web/index", OCRE_VFS_READ | OCRE_VFS_WRITE, &file));
	TEST_ASSERT_EQUAL_INT(-EROFS, open_file("/web/index", OCRE_VFS_READ | OCRE_VFS_TRUNC, &file));
	TEST_ASSERT_EQUAL_INT(-EROFS, open_file("/web/no", OCRE_VFS_READ | OCRE_VFS_CREATE, &file));
	TEST_ASSERT_EQUAL_INT(-ENOENT, open_file("/web/no", OCRE_VFS_READ, &file));
	TEST_ASSERT_EQUAL_INT(-EISDIR, open_file("/web/sub", OCRE_VFS_READ, &file));

	/* It is already there, so there is nothing to create */

	TEST_ASSERT_EQUAL_INT(0, open_file("/web/index", OCRE_VFS_READ | OCRE_VFS_CREATE, &file));
	ocre_vfs_close(file);
}

static void test_damaged_layer(void)
{
	char buffer[16];
	struct ocre_vfs_file *file;

	create(LIST("/lost=image,src=lost"));
	TEST_ASSERT_EQUAL_INT(0, open_file("/lost", OCRE_VFS_READ, &file));
	TEST_ASSERT_EQUAL_INT(3, ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_vfs_read(file, buffer, sizeof(buffer), 3, false, NULL));
	ocre_vfs_close(file);

	remove(layer);
	TEST_ASSERT_EQUAL_INT(-ENOENT, open_file("/lost", OCRE_VFS_READ, &file));
	mkdir(layer, 0755);

	/* Zephyr does not open a directory, and NuttX has no position in it */

	ssize_t rc = open_file("/lost", OCRE_VFS_READ, &file);

	if (!rc) {
		rc = ocre_vfs_read(file, buffer, sizeof(buffer), 0, false, NULL);
		ocre_vfs_close(file);
	}

	TEST_ASSERT_TRUE(rc == -EISDIR || rc == -EINVAL);
}

static bool fits(const char *path, const char *protocol, const char *word)
{
	struct ocre_error error = {0};
	const struct ocre_vfs_need need = {.name = "x", .path = path, .protocol = protocol, .words = LIST(word)};
	const int rc = ocre_vfs_check(vfs, &need, &error);

	ocre_error_clear(&error);

	return rc == OCRE_VFS_FITS;
}

static void test_protocols(void)
{
	create(LIST("/web=image,src=web", "/one=image,src=web/index"));
	TEST_ASSERT_TRUE(fits("/web", "directory", "ro"));
	TEST_ASSERT_FALSE(fits("/web", "directory", NULL));
	TEST_ASSERT_FALSE(fits("/web", "file", "ro"));
	TEST_ASSERT_TRUE(fits("/one", "file", "ro"));
	TEST_ASSERT_FALSE(fits("/one", "file", NULL));
	TEST_ASSERT_FALSE(fits("/one", "directory", "ro"));
}

static void test_mount(void)
{
	struct ocre_error error = {0};
	static const struct ocre_vfs_driver same_name = {.name = OCRE_VFS_IMAGE_DRIVER};

	/* Nobody can choose it without an image, or replace it */

	TEST_ASSERT_NULL(ocre_vfs_create(LIST("/web=image,src=web"), NULL, NULL, &error));
	TEST_ASSERT_EQUAL_STRING("There is no driver 'image'", error.text);
	ocre_error_clear(&error);
	TEST_ASSERT_EQUAL_INT(-EEXIST, ocre_vfs_register_driver(&same_name));

	/* What is not there cannot be mounted */

	TEST_ASSERT_NULL(ocre_vfs_create_with_image(LIST("/x=image,src=no"), &image, NULL, NULL, &error));
	ocre_error_clear(&error);
	TEST_ASSERT_NULL(ocre_vfs_create_with_image(LIST("/x=image"), &image, NULL, NULL, &error));
	ocre_error_clear(&error);
}

static void test_no_memory(void)
{
	bool failed = true;
	struct ocre_vfs_stat st;
	struct ocre_vfs_file *file;

	for (int i = 1; failed; i++) {
		fail_alloc_start(i);
		vfs = ocre_vfs_create_with_image(LIST("/web=image,src=web"), &image, NULL, NULL, NULL);
		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL(failed, !vfs);
	}

	ocre_vfs_start(vfs);
	failed = true;

	for (int i = 1; failed; i++) {
		fail_alloc_start(i);

		const int rc = open_file("/web/index", OCRE_VFS_READ, &file);

		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -ENOMEM : 0, rc);
	}

	ocre_vfs_close(file);
	fail_alloc_start(1);

	const int rc = get_stat("/web/index", &st);

	TEST_ASSERT_TRUE(fail_alloc_stop());
	TEST_ASSERT_EQUAL_INT(-ENOMEM, rc);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_read);
	RUN_TEST(test_information);
	RUN_TEST(test_changes);
	RUN_TEST(test_damaged_layer);
	RUN_TEST(test_protocols);
	RUN_TEST(test_mount);
	RUN_TEST(test_no_memory);
	return UNITY_END();
}
