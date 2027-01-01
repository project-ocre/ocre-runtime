/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The table of the files in an image */

#include <stdio.h>
#include <string.h>

#include <unity.h>

#include <ocre/platform/config.h>

#include "oci/files.h"

#include "fail_alloc.h"
#include "files.h"
#include "oci_fixture.h"

static struct ocre_oci_files files;

void setUp(void)
{
}

void tearDown(void)
{
	fail_alloc_stop();
	ocre_oci_files_free(&files);
}

/* The size is only there to recognize the entry */

static int add_link(unsigned int layer, enum ocre_oci_file_type type, const char *path, const char *link, uint64_t size)
{
	struct ocre_oci_file file = {
		.path = (char *)path,
		.link = (char *)link,
		.type = type,
		.layer = layer,
		.offset = 512,
		.size = size,
	};
	struct ocre_error error = {0};
	const int rc = ocre_oci_files_add(&files, &file, &error);

	return check_error(rc, &error);
}

static int add_file(unsigned int layer, const char *path, uint64_t size)
{
	return add_link(layer, OCRE_OCI_FILE, path, NULL, size);
}

static int add_directory(unsigned int layer, const char *path)
{
	return add_link(layer, OCRE_OCI_DIRECTORY, path, NULL, 0);
}

static void check_file(const char *path, uint64_t size)
{
	const struct ocre_oci_file *file = ocre_oci_files_find(&files, path);

	TEST_ASSERT_NOT_NULL_MESSAGE(file, path);
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_FILE, file->type);
	TEST_ASSERT_EQUAL_UINT64_MESSAGE(size, file->size, path);
}

static void check_missing(const char *path)
{
	TEST_ASSERT_NULL_MESSAGE(ocre_oci_files_find(&files, path), path);
}

static void test_paths(void)
{
	ASSERT_WORKS(add_directory(0, "./"));
	ASSERT_WORKS(add_file(0, "./hello.wasm", 1));
	ASSERT_WORKS(add_directory(0, "web/"));
	ASSERT_WORKS(add_file(0, "/web//index.html", 2));

	/* Its directory is not in the tar file */

	ASSERT_WORKS(add_file(0, "a/b/c", 3));

	TEST_ASSERT_EQUAL_size_t(4, files.count);
	check_file("hello.wasm", 1);
	check_file("/hello.wasm", 1);
	check_file("web/./index.html", 2);
	check_file("web/../../web/index.html", 2);
	check_file("a/x/../b/c", 3);
	check_missing("");
	check_missing("/");
	check_missing("hello");
	check_missing("hello.wasm2");
	check_missing("hello.wasm/x");
	check_missing("a/b");
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_DIRECTORY, ocre_oci_files_find(&files, "/web/")->type);
}

static void test_dots(void)
{
	static const char *const paths[] = {"..", "../x", "/../x", "a/../b", "a/.."};

	for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		ASSERT_FAILS("a file has '..' in its path", add_file(0, paths[i], 1));
	}

	ASSERT_FAILS("it has a file without a name", add_file(0, "/", 1));
	ASSERT_FAILS("it has a file without a name", add_link(0, OCRE_OCI_LINK, ".", "x", 0));
	TEST_ASSERT_EQUAL_size_t(0, files.count);
}

static void test_layers(void)
{
	ASSERT_WORKS(add_file(0, "a", 1));
	ASSERT_WORKS(add_directory(0, "d"));
	ASSERT_WORKS(add_file(0, "d/x", 2));
	ASSERT_WORKS(add_file(0, "e", 3));

	/* The last one wins */

	ASSERT_WORKS(add_file(1, "a", 4));
	check_file("a", 4);
	TEST_ASSERT_EQUAL_UINT(1, ocre_oci_files_find(&files, "a")->layer);

	/* Two directories have the files of both */

	ASSERT_WORKS(add_directory(1, "d"));
	ASSERT_WORKS(add_file(1, "d/y", 5));
	check_file("d/x", 2);
	check_file("d/y", 5);

	/* A file replaces a directory of a layer below with everything in it, and a directory replaces a file */

	ASSERT_WORKS(add_file(2, "d", 6));
	check_file("d", 6);
	check_missing("d/x");
	check_missing("d/y");
	ASSERT_WORKS(add_directory(2, "e"));
	ASSERT_WORKS(add_file(2, "e/z", 7));
	check_file("e/z", 7);
	TEST_ASSERT_EQUAL_size_t(4, files.count);
}

static void test_not_a_directory(void)
{
	ASSERT_WORKS(add_file(0, "a", 1));
	ASSERT_FAILS("it has the file '/a/b/c', but '/a' is not a directory", add_file(0, "a/b/c", 2));
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "link", "/etc", 0));
	ASSERT_FAILS("it has the file '/link/passwd', but '/link' is not a directory", add_file(1, "link/passwd", 2));

	/* The other way around, in the same layer */

	ASSERT_WORKS(add_file(1, "d/x", 2));
	ASSERT_FAILS("it has the file '/d/x', but '/d' is not a directory", add_file(1, "d", 2));
}

/* If nothing is left in a directory, it is still there. The layers do not have to name it. */
static void test_empty_directories(void)
{
	ASSERT_WORKS(add_file(0, "one/old", 1));
	ASSERT_WORKS(add_file(0, "all/of/old", 2));
	ASSERT_WORKS(add_file(1, "one/.wh.old", 0));
	ASSERT_WORKS(add_file(1, "all/of/.wh..wh..opq", 0));
	ASSERT_WORKS(check_error(ocre_oci_files_complete(&files, NULL), &(struct ocre_error){0}));
	check_missing("one/old");
	check_missing("all/of/old");

	static const char *const directories[] = {"one", "all", "all/of"};

	for (size_t i = 0; i < sizeof(directories) / sizeof(directories[0]); i++) {
		const struct ocre_oci_file *directory = ocre_oci_files_find(&files, directories[i]);

		TEST_ASSERT_NOT_NULL_MESSAGE(directory, directories[i]);
		TEST_ASSERT_EQUAL_INT(OCRE_OCI_DIRECTORY, directory->type);
	}

	/* Another layer can remove it too */

	ASSERT_WORKS(add_file(2, ".wh.all", 0));
	check_missing("all");
}

/* A layer that removes a file from a directory has this directory, in any order */
static void test_empty_directory_of_opaque_layer(void)
{
	static const char *const orders[][2] = {{"d/s/.wh.old", ".wh..wh..opq"}, {".wh..wh..opq", "d/s/.wh.old"}};

	for (size_t i = 0; i < 2; i++) {
		ocre_oci_files_free(&files);
		ASSERT_WORKS(add_directory(0, "d"));
		ASSERT_WORKS(add_directory(0, "d/s"));
		ASSERT_WORKS(add_file(0, "d/s/old", 1));
		ASSERT_WORKS(add_file(0, "other", 2));
		ASSERT_WORKS(add_file(1, orders[i][0], 0));
		ASSERT_WORKS(add_file(1, orders[i][1], 0));
		ASSERT_WORKS(check_error(ocre_oci_files_complete(&files, NULL), &(struct ocre_error){0}));
		TEST_ASSERT_NOT_NULL(ocre_oci_files_find(&files, "d"));
		TEST_ASSERT_NOT_NULL(ocre_oci_files_find(&files, "d/s"));
		check_missing("d/s/old");
		check_missing("other");
	}
}

static void test_whiteouts(void)
{
	ASSERT_WORKS(add_file(0, "a", 1));
	ASSERT_WORKS(add_file(0, "ab", 2));
	ASSERT_WORKS(add_file(0, "d/x", 3));
	ASSERT_WORKS(add_file(0, "d/s/y", 4));
	ASSERT_WORKS(add_file(0, "dd", 5));

	ASSERT_WORKS(add_file(1, ".wh.a", 0));
	ASSERT_WORKS(add_file(1, ".wh.missing", 0));
	check_missing("a");
	check_file("ab", 2);

	/* Only what the layers below have, also if it comes after the file in the same layer */

	ASSERT_WORKS(add_file(1, "d/new", 6));
	ASSERT_WORKS(add_file(1, "d/.wh..wh..opq", 0));
	ASSERT_WORKS(add_file(1, "d/.wh.new", 0));
	check_file("d/new", 6);
	check_missing("d/x");
	check_missing("d/s/y");
	check_file("dd", 5);

	/* A directory with everything in it */

	ASSERT_WORKS(add_file(2, "./.wh.d", 0));
	check_missing("d/new");
	check_file("dd", 5);

	/* The files of AUFS */

	ASSERT_WORKS(add_directory(2, ".wh..wh.plnk"));
	TEST_ASSERT_EQUAL_size_t(2, files.count);

	/* Everything */

	ASSERT_WORKS(add_file(3, ".wh..wh..opq", 0));
	TEST_ASSERT_EQUAL_size_t(0, files.count);

	ASSERT_FAILS("it removes a file without a name", add_file(3, ".wh.", 0));
	ASSERT_FAILS("it removes a file without a name", add_file(3, "d/.wh...", 0));
	ASSERT_FAILS("it removes a file without a name", add_file(3, ".wh..", 0));
}

static void test_hard_links(void)
{
	ASSERT_WORKS(add_file(0, "d/a", 1));
	ASSERT_WORKS(add_link(1, OCRE_OCI_HARD_LINK, "b", "./d/a", 0));
	check_file("b", 1);
	TEST_ASSERT_EQUAL_UINT(0, ocre_oci_files_find(&files, "b")->layer);
	TEST_ASSERT_EQUAL_UINT64(512, ocre_oci_files_find(&files, "b")->offset);

	/* Another layer removes the first name. The second one was added by layer 1, so layer 1 cannot remove it. */

	ASSERT_WORKS(add_file(1, ".wh.d", 0));
	ASSERT_WORKS(add_file(1, ".wh.b", 0));
	check_file("b", 1);
	ASSERT_WORKS(add_file(2, ".wh.b", 0));
	check_missing("b");

	ASSERT_FAILS("'/c' is a link to nothing", add_link(2, OCRE_OCI_HARD_LINK, "c", "b", 0));
	ASSERT_FAILS("'/c' is a link to nothing", add_link(2, OCRE_OCI_HARD_LINK, "c", "../b", 0));
	ASSERT_FAILS("'/c' is a link to nothing", add_link(2, OCRE_OCI_HARD_LINK, "c", "c", 0));
	ASSERT_WORKS(add_directory(2, "e"));
	ASSERT_FAILS("'/c' is a link to nothing", add_link(2, OCRE_OCI_HARD_LINK, "c", "e", 0));
}

static void test_links(void)
{
	ASSERT_WORKS(add_file(0, "a/file", 1));
	ASSERT_WORKS(add_file(0, "file", 2));
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "a/near", "file", 0));
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "a/up", "../file", 0));
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "a/root", "/file", 0));
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "a/out", "../../../../file", 0));
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "directory", "a", 0));
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "nothing", "missing", 0));
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "empty", "", 0));
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "a/empty", "", 0));
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "top", "/", 0));
	ASSERT_WORKS(add_directory(0, "a"));
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "a/same", ".", 0));
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "a/same2", "./", 0));
	check_file("a/near", 1);
	check_file("a/same/file", 1);
	TEST_ASSERT_EQUAL_PTR(ocre_oci_files_find(&files, "a"), ocre_oci_files_find(&files, "a/same"));
	TEST_ASSERT_EQUAL_PTR(ocre_oci_files_find(&files, "a"), ocre_oci_files_find(&files, "a/same2"));
	TEST_ASSERT_NOT_NULL(ocre_oci_files_find(&files, "a/same"));
	check_file("a/up", 2);
	check_file("a/root", 2);
	check_file("a/out", 2);
	check_file("directory/near", 1);
	check_file("directory/../file", 2);
	check_file("top/a/file", 1);
	check_missing("nothing");
	check_missing("nothing/file");
	check_missing("empty");
	check_missing("a/empty");
	check_missing("a/near/x");
}

static void test_too_many_links(void)
{
	char name[8];
	char target[8];

	ASSERT_WORKS(add_file(0, "l0", 1));

	for (int i = 1; i <= 9; i++) {
		snprintf(name, sizeof(name), "l%d", i);
		snprintf(target, sizeof(target), "l%d", i - 1);
		ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, name, target, 0));
	}

	check_file("l8", 1);
	check_missing("l9");
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "loop", "loop", 0));
	check_missing("loop");
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "grows", "grows/x", 0));
	check_missing("grows");
}

/* The longest path, one that is longer, and links that make it longer */

static void test_long_paths(void)
{
	char path[OCRE_OCI_MAX_PATH_SIZE + 2];
	char link[OCRE_OCI_MAX_PATH_SIZE + 1];

	memset(path, 'a', sizeof(path));
	path[OCRE_OCI_MAX_PATH_SIZE] = '\0';
	ASSERT_WORKS(add_file(0, path, 1));
	check_file(path, 1);
	path[OCRE_OCI_MAX_PATH_SIZE] = 'a';
	path[OCRE_OCI_MAX_PATH_SIZE + 1] = '\0';
	check_missing(path);

	memset(link, 'b', sizeof(link));
	link[OCRE_OCI_MAX_PATH_SIZE - 1] = '\0';
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "l", link, 0));
	ASSERT_WORKS(add_link(0, OCRE_OCI_LINK, "d/l", link, 0));
	check_missing("l/x");
	check_missing("l/xxxxx");
	check_missing("d/l");
}

/* An entry that replaces another one counts too, because it also takes time */

static void test_limit(void)
{
	char name[16];
	char message[96];

	for (int i = 0; i < CONFIG_OCRE_IMAGE_MAX_FILES; i++) {
		snprintf(name, sizeof(name), "%d", i % 2 ? i : 0);
		ASSERT_WORKS(add_file(0, name, i));
	}

	TEST_ASSERT_EQUAL_size_t(CONFIG_OCRE_IMAGE_MAX_FILES / 2 + 1, files.count);
	snprintf(message, sizeof(message), "The image has too many files. This Ocre can use %d",
		 CONFIG_OCRE_IMAGE_MAX_FILES);
	ASSERT_FAILS(message, add_file(0, "x", 1));
}

static void test_without_memory(void)
{
	static const struct {
		enum ocre_oci_file_type type;
		const char *link;
		int allocations; /* For the first file, there is also the table */
	} cases[] = {{OCRE_OCI_FILE, NULL, 2}, {OCRE_OCI_LINK, "a", 3}};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		for (int n = 1; n <= cases[i].allocations; n++) {
			struct ocre_oci_file file = {.path = "a", .link = (char *)cases[i].link, .type = cases[i].type};
			struct ocre_error error = {0};

			fail_alloc_start(n);

			const int rc = ocre_oci_files_add(&files, &file, &error);

			TEST_ASSERT_TRUE(fail_alloc_stop());
			ASSERT_FAILS("There is not enough memory", check_error(rc, &error));
			ocre_oci_files_free(&files);
		}
	}

	ASSERT_WORKS(add_file(0, "a", 1));
	fail_alloc_start(1);
	TEST_ASSERT_NULL(ocre_oci_files_find(&files, "a"));
	TEST_ASSERT_TRUE(fail_alloc_stop());
}

static const char *child(const char *directory, unsigned int index)
{
	const char *name = ocre_oci_files_get_child(&files, directory, index);

	return name ? name : "(none)";
}

/* Many layers do not have the directories */

static void test_directories(void)
{
	ASSERT_WORKS(add_file(0, "a/b/c/d", 1));
	ASSERT_WORKS(add_file(0, "a/b/e", 2));
	ASSERT_WORKS(add_directory(0, "a/b"));
	ASSERT_WORKS(add_file(0, "ab", 3));
	TEST_ASSERT_NULL(ocre_oci_files_find(&files, "a"));

	struct ocre_error error = {0};

	ASSERT_WORKS(check_error(ocre_oci_files_complete(&files, &error), &error));
	TEST_ASSERT_EQUAL_size_t(6, files.count);
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_DIRECTORY, ocre_oci_files_find(&files, "a")->type);
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_DIRECTORY, ocre_oci_files_find(&files, "a/b/c")->type);
	TEST_ASSERT_EQUAL_STRING("ab", child("", 0));
	TEST_ASSERT_EQUAL_STRING("a", child("", 1));
	TEST_ASSERT_EQUAL_STRING("(none)", child("", 2));
	TEST_ASSERT_EQUAL_STRING("b", child("a", 0));
	TEST_ASSERT_EQUAL_STRING("(none)", child("a", 1));
	TEST_ASSERT_EQUAL_STRING("e", child("a/b", 0));
	TEST_ASSERT_EQUAL_STRING("c", child("a/b", 1));
	TEST_ASSERT_EQUAL_STRING("(none)", child("a/b", 2));
	TEST_ASSERT_EQUAL_STRING("(none)", child("no", 0));

	/* The second time, there is nothing to add */

	ASSERT_WORKS(check_error(ocre_oci_files_complete(&files, &error), &error));
	TEST_ASSERT_EQUAL_size_t(6, files.count);
}

static void test_too_many_directories(void)
{
	char path[32];
	struct ocre_error error = {0};

	for (int i = 0; i < CONFIG_OCRE_IMAGE_MAX_FILES / 2 + 1; i++) {
		snprintf(path, sizeof(path), "%d/x", i);
		ASSERT_WORKS(add_file(0, path, 1));
	}

	ASSERT_FAILS("too many files", check_error(ocre_oci_files_complete(&files, &error), &error));
}

static int read_file(const char *name, unsigned int layer)
{
	struct ocre_error error = {0};

	return check_error(ocre_oci_files_read(&files, tmp_path(name), layer, &error), &error);
}

/* The layers that are stored */

static void test_read(void)
{
	char content[1500];
	struct bytes tar = {0};

	memset(content, 'x', sizeof(content));
	content[sizeof(content) - 1] = '\0';
	tar_add(&tar, '0', "large", content);
	tar_add(&tar, '0', "empty", "");
	tar_add_record(&tar, 'x', "path", "from/extension");
	tar_add(&tar, '0', "short", "abc");
	tar_add(&tar, '0', "old", "old");
	tar_end(&tar);
	tmp_dir_create();
	tmp_write("low", tar.data, tar.size);
	ASSERT_WORKS(read_file("low", 0));
	check_file("large", sizeof(content) - 1);
	check_file("empty", 0);
	check_file("from/extension", 3);
	check_file("old", 3);

	const struct ocre_oci_file *file = ocre_oci_files_find(&files, "from/extension");

	TEST_ASSERT_EQUAL_MEMORY("abc", tar.data + file->offset, 3);

	struct bytes high = {0};

	tar_add(&high, '0', ".wh.old", "");
	tar_add(&high, '0', "large", "new");
	tar_end(&high);
	tmp_write("high", high.data, high.size);
	ASSERT_WORKS(read_file("high", 1));
	TEST_ASSERT_NULL(ocre_oci_files_find(&files, "old"));
	check_file("large", 3);
	TEST_ASSERT_EQUAL_UINT(1, ocre_oci_files_find(&files, "large")->layer);
	bytes_free(&high);

	/* Damaged ones: it ends in the content of a file or in a header, or it is something else */

	ocre_oci_files_free(&files);
	tmp_write("low", tar.data, 512);
	ASSERT_FAILS("The image is damaged: a layer is not complete", read_file("low", 0));
	tmp_write("low", tar.data, 512 + 1535);
	ASSERT_FAILS("The image is damaged: a layer is not complete", read_file("low", 0));
	tmp_write("low", tar.data, 100);
	ASSERT_FAILS("The image is damaged: the tar file is not complete", read_file("low", 0));

	/* With 32 bits, these sizes would be 0, and back to the header */

	const uint64_t large_sizes[] = {(uint64_t)1 << 32, ((uint64_t)1 << 32) - 512};

	for (int i = 0; i < 2; i++) {
		struct bytes large = {0};

		tar_header(&large, '0', "large", large_sizes[i], "");
		tar_end(&large);
		tmp_write("low", large.data, large.size);
		ASSERT_FAILS("The image is damaged: a layer is not complete", read_file("low", 0));
		bytes_free(&large);
	}
	tmp_write("low", content, sizeof(content));
	ASSERT_FAILS("The image is damaged: it is not a tar file", read_file("low", 0));
	ASSERT_FAILS("Failed to read the files of the image", read_file("no", 0));
	tmp_mkdir("directory");
	ASSERT_FAILS("Failed to read the files of the image", read_file("directory", 0));

	/* The end of this one is not a number that a computer can have */

	struct bytes huge = {0};

	tar_add_record(&huge, 'x', "size", "9223372036854775799");
	tar_add(&huge, '0', "huge", "");
	tar_end(&huge);
	tmp_write("huge", huge.data, huge.size);
	ASSERT_FAILS("The image is damaged: a layer is too large", read_file("huge", 0));
	bytes_free(&huge);
	tmp_write("low", tar.data, tar.size);

	bool failed = true;

	for (int i = 1; failed; i++) {
		ocre_oci_files_free(&files);
		fail_alloc_start(i);

		const int rc = ocre_oci_files_read(&files, tmp_path("low"), 0, NULL);
		const int completed = rc ? -1 : ocre_oci_files_complete(&files, NULL);

		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -1 : 0, completed);
	}

	bytes_free(&tar);
	tmp_dir_remove();
}

int main(void)
{
	UNITY_BEGIN();

	RUN_TEST(test_paths);
	RUN_TEST(test_dots);
	RUN_TEST(test_layers);
	RUN_TEST(test_not_a_directory);
	RUN_TEST(test_empty_directories);
	RUN_TEST(test_empty_directory_of_opaque_layer);
	RUN_TEST(test_whiteouts);
	RUN_TEST(test_hard_links);
	RUN_TEST(test_links);
	RUN_TEST(test_too_many_links);
	RUN_TEST(test_long_paths);
	RUN_TEST(test_limit);
	RUN_TEST(test_without_memory);

	RUN_TEST(test_directories);
	RUN_TEST(test_too_many_directories);
	RUN_TEST(test_read);
	return UNITY_END();
}
