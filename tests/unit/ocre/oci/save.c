/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Images are saved in a file. ocre load reads it again, and the storage is the same. */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include "oci/load.h"
#include "oci/names.h"
#include "oci/save.h"
#include "oci/store.h"
#include "util/rm_rf.h"

#include "fail_alloc.h"
#include "oci_fixture.h"

#define NAME	  "ghcr.io/user/hello:1.0"
#define NO_DIGEST "sha256:1111111111111111111111111111111111111111111111111111111111111111"

static const char *const wasm_only[] = {"wasip1/wasm", NULL};
static const char *const only_name[] = {NAME, NULL};

static char dir[] = "/tmp/ocre-save-XXXXXX";
static char first[64];	/* The images are loaded here */
static char second[64]; /* And here again, after they were saved */
static char file_path[64];

/* 0 is never. Otherwise, the n-th call fails, or writes only a part. */
static int fail_write;
static bool short_writes;

ssize_t __real_write(int fd, const void *data, size_t len);
ssize_t __wrap_write(int fd, const void *data, size_t len);

ssize_t __wrap_write(int fd, const void *data, size_t len)
{
	if (fail_write && !--fail_write) {
		errno = ENOSPC;
		return -1;
	}

	return __real_write(fd, data, short_writes && len > 100 ? 100 : len);
}

void setUp(void)
{
	strcpy(dir + strlen(dir) - 6, "XXXXXX");
	TEST_ASSERT_NOT_NULL(mkdtemp(dir));
	snprintf(first, sizeof(first), "%s/first", dir);
	snprintf(second, sizeof(second), "%s/second", dir);
	snprintf(file_path, sizeof(file_path), "%s/file.tar", dir);
	TEST_ASSERT_EQUAL_INT(0, mkdir(first, 0755));
	TEST_ASSERT_EQUAL_INT(0, mkdir(second, 0755));
	fail_write = 0;
	short_writes = false;
}

void tearDown(void)
{
	fail_write = 0;
	short_writes = false;
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(dir));
}

static void load_bytes(const char *images_dir, const struct bytes *tar, const char *name, bool keep_compressed)
{
	const struct ocre_oci_load_options options = {
		.images_dir = images_dir,
		.name = name,
		.platforms = wasm_only,
		.max_size = 1024 * 1024,
		.keep_compressed = keep_compressed,
	};
	struct ocre_error error = {0};
	struct ocre_oci_load *load = ocre_oci_load_create(&options, &error);

	TEST_ASSERT_NOT_NULL_MESSAGE(load, error.text);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_oci_load_write(load, tar->data, tar->size, &error), error.text);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_oci_load_finish(load, &error), error.text);
	ocre_oci_load_destroy(load);
}

static void load_archive(const char *archive, const char *name, bool keep_compressed)
{
	struct bytes tar = read_archive(archive);

	load_bytes(first, &tar, name, keep_compressed);
	bytes_free(&tar);
}

static int save(const char *const *names)
{
	struct ocre_error error = {0};
	const int fd = open(file_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);

	const int rc = ocre_oci_save(first, names, fd, &error);

	close(fd);

	return check_error(rc, &error);
}

static struct bytes read_saved(void)
{
	struct bytes bytes = {0};
	char buffer[4096];
	size_t n;
	FILE *file = fopen(file_path, "rb");

	TEST_ASSERT_NOT_NULL(file);

	while ((n = fread(buffer, 1, sizeof(buffer), file)) > 0) {
		bytes_add(&bytes, buffer, n);
	}

	fclose(file);

	return bytes;
}

static void run(const char *format, const char *a, const char *b)
{
	char command[512];

	snprintf(command, sizeof(command), format, a, b);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, system(command), command);
}

static void assert_same_storage(void)
{
	run("diff -r %s %s", first, second);
}

static void test_programs(void)
{
	static const char *const archives[] = {
		"ocre-image.tar.gz", "ocre-image-gzip.tar.gz", "ocre-image-platforms.tar.gz",
		"buildx.tar.gz",     "buildx-gzip.tar.gz",     "docker.tar.gz",
		"podman.tar.gz",     "podman-gzip.tar.gz",     "ocre-image-artifact.tar.gz",
	};

	for (size_t i = 0; i < sizeof(archives) / sizeof(archives[0]); i++) {
		load_archive(archives[i], NULL, true);
		ASSERT_WORKS(save(only_name));

		struct bytes saved = read_saved();

		TEST_ASSERT_EQUAL_size_t(0, saved.size % 512);
		load_bytes(second, &saved, NULL, true);
		assert_same_storage();

		/* GNU tar has nothing to say about it, and finds the documents at the start */

		run("test -z \"$(tar tf %s 2>&1 >/dev/null)\"%s", file_path, "");
		run("test \"$(tar tf %s | sed -n 2p)\" = %s", file_path, "index.json");
		bytes_free(&saved);
		tearDown();
		setUp();
	}
}

/* Docker reads one annotation with the name, and Podman and skopeo the other one. A tar file ends with two empty
 * blocks.
 */

static void test_format(void)
{
	static const char expected[] = "\"annotations\":{\"io.containerd.image.name\":\"" NAME "\","
				       "\"org.opencontainers.image.ref.name\":\"" NAME "\"}}]}";
	static const char zeros[1024];

	load_archive("ocre-image.tar.gz", NULL, true);
	ASSERT_WORKS(save(only_name));

	struct bytes saved = read_saved();

	/* The header and the content of oci-layout, and then the header of index.json */

	const char *index = (const char *)saved.data + 3 * 512;

	TEST_ASSERT_EQUAL_MEMORY("oci-layout", saved.data, sizeof("oci-layout"));
	TEST_ASSERT_EQUAL_MEMORY("{\"schemaVersion\":2,\"mediaType\":\"application/vnd.oci.image.index.v1+json\",",
				 index, 68);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(index, expected), index);

	/* A layer also ends with empty blocks, so go from header to header */

	size_t position = 0;

	while (position < saved.size && saved.data[position]) {
		position += 512 + (strtoul((const char *)saved.data + position + 124, NULL, 8) + 511) / 512 * 512;
	}

	TEST_ASSERT_EQUAL_size_t(saved.size, position + sizeof(zeros));
	TEST_ASSERT_EQUAL_MEMORY(zeros, saved.data + position, sizeof(zeros));
	bytes_free(&saved);
}

/* The same image gives the same file, also if each write only takes a part, as with a pipe */

static void test_same_file(void)
{
	load_archive("podman.tar.gz", NULL, true);
	ASSERT_WORKS(save(only_name));

	struct bytes saved = read_saved();

	short_writes = true;
	ASSERT_WORKS(save(only_name));
	short_writes = false;

	struct bytes again = read_saved();

	TEST_ASSERT_EQUAL_size_t(saved.size, again.size);
	TEST_ASSERT_EQUAL_MEMORY(saved.data, again.data, saved.size);
	bytes_free(&saved);
	bytes_free(&again);
}

/* Several images, and two names of the same one. What they share is only once in the file. */

static void test_several(void)
{
	static const char *const names[] = {NAME, "hello", "hello:2", NULL};

	load_archive("ocre-image.tar.gz", NULL, true);
	load_archive("ocre-image.tar.gz", "hello", true);
	load_archive("podman.tar.gz", "hello:2", true);
	ASSERT_WORKS(save(names));

	struct bytes saved = read_saved();

	load_bytes(second, &saved, NULL, true);
	assert_same_storage();
	run("test $(tar tf %s | sort | uniq -d | wc -l) = 0%s", file_path, "");
	bytes_free(&saved);
}

/* With its digest, the image gets no name */

static void test_digest(void)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	char text[OCRE_OCI_IMAGE_DIR_SIZE];
	const char *const names[] = {text, NULL};

	load_archive("ocre-image.tar.gz", NULL, true);
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_names_find(first, NAME, digest));
	ocre_oci_store_get_dir(digest, text);
	text[strlen("sha256")] = ':';
	ASSERT_WORKS(save(names));

	struct bytes saved = read_saved();

	run("! grep -q annotations %s%s", file_path, "");
	load_bytes(second, &saved, NAME, true);
	assert_same_storage();
	bytes_free(&saved);
}

/* A board does not keep the compressed file */

static void test_compressed(void)
{
	load_archive("podman-gzip.tar.gz", NULL, false);
	ASSERT_FAILS("The layers were compressed. Build the image with 'compression=uncompressed' to save it",
		     save(only_name));

	struct bytes saved = read_saved();

	TEST_ASSERT_EQUAL_size_t(0, saved.size);
	bytes_free(&saved);
}

static void test_not_found(void)
{
	static const char *const digest[] = {NO_DIGEST, NULL};
	static const char *const invalid[] = {"Not/Valid", NULL};
	static const char *const nothing[] = {NULL};

	ASSERT_FAILS("Image '" NAME "' does not exist", save(only_name));
	ASSERT_FAILS("Image '" NO_DIGEST "' does not exist", save(digest));
	TEST_ASSERT_EQUAL_INT(-1, save(invalid));
	ASSERT_FAILS("There is no image to save", save(nothing));
}

/* Nothing is written if a file of the image has changed */

static void test_damaged(void)
{
	static const char *const files[] = {"layers/*", "sha256-*/manifest", "sha256-*/config", "sha256-*/info"};

	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		load_archive("ocre-image.tar.gz", NULL, true);
		run("for f in %s/%s; do echo x >> $f; done", first, files[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, save(only_name), files[i]);

		struct bytes saved = read_saved();

		TEST_ASSERT_EQUAL_size_t(0, saved.size);
		bytes_free(&saved);
		run("rm %s/%s", first, files[i]);
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, save(only_name), files[i]);
		tearDown();
		setUp();
	}
}

static void test_no_space(void)
{
	int n = 1;

	load_archive("podman.tar.gz", NULL, true);

	for (;; n++) {
		fail_write = n;

		const int rc = save(only_name);

		if (fail_write) {
			TEST_ASSERT_EQUAL_INT(0, rc);
			break;
		}

		TEST_ASSERT_EQUAL_INT(-1, rc);
		TEST_ASSERT_EQUAL_STRING("The file cannot be written: No space left on device", error_text);
	}

	TEST_ASSERT_GREATER_THAN_INT(15, n);
}

static void test_no_memory(void)
{
	bool failed = true;
	int n;

	load_archive("ocre-image-platforms.tar.gz", NULL, true);

	const int fd = open("/dev/null", O_WRONLY);

	for (n = 1; failed; n++) {
		struct ocre_error error = {0};

		fail_alloc_start(n);

		const int rc = ocre_oci_save(first, only_name, fd, &error);

		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -1 : 0, check_error(rc, &error));
	}

	close(fd);
	TEST_ASSERT_GREATER_THAN_INT(30, n);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_programs);
	RUN_TEST(test_format);
	RUN_TEST(test_same_file);
	RUN_TEST(test_several);
	RUN_TEST(test_digest);
	RUN_TEST(test_compressed);
	RUN_TEST(test_not_found);
	RUN_TEST(test_damaged);
	RUN_TEST(test_no_space);
	RUN_TEST(test_no_memory);
	return UNITY_END();
}
