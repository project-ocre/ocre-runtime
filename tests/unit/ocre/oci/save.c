/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Images are saved in a file. ocre load reads it again, and the storage is the same. */

#define _GNU_SOURCE /* For make_pipe() */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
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

#include "fail_alloc.h"
#include "files.h"
#include "make_pipe.h"
#include "oci_fixture.h"
#include "skipped.h"

#define NAME	  "ghcr.io/user/hello:1.0"
#define NO_DIGEST "sha256:1111111111111111111111111111111111111111111111111111111111111111"

static const char *const wasm_only[] = {"wasip1/wasm", NULL};
static const char *const only_name[] = {NAME, NULL};

static char first[80];	/* The images are loaded here */
static char second[80]; /* And here again, after they were saved */
static char file_path[80];

/* 0 is never. Otherwise, the n-th call fails, or writes only a part. */
static int fail_write;
static bool short_writes;
static bool was_full; /* A pipe that does not block had no space */

ssize_t __real_write(int fd, const void *data, size_t len);
ssize_t __wrap_write(int fd, const void *data, size_t len);

ssize_t __wrap_write(int fd, const void *data, size_t len)
{
	if (fail_write && !--fail_write) {
		errno = ENOSPC;
		return -1;
	}

	const ssize_t written = __real_write(fd, data, short_writes && len > 100 ? 100 : len);

	if (written < 0 && errno == EAGAIN) {
		__atomic_store_n(&was_full, true, __ATOMIC_RELEASE);
	}

	return written;
}

void setUp(void)
{
	tmp_dir_create();
	tmp_mkdir("first");
	tmp_mkdir("second");
	snprintf(first, sizeof(first), "%s/first", tmp_dir);
	snprintf(second, sizeof(second), "%s/second", tmp_dir);
	snprintf(file_path, sizeof(file_path), "%s/file.tar", tmp_dir);
	fail_write = 0;
	short_writes = false;
}

void tearDown(void)
{
	fail_write = 0;
	short_writes = false;
	tmp_dir_remove();
}

static void load_bytes(const char *images_dir, const struct bytes *tar, const char *name, bool keep_compressed)
{
	const struct ocre_oci_load_options options = {
		.images_dir = images_dir,
		.config_dir = "/does/not/exist",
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
	size_t size;
	char *data = tmp_read_all("file.tar", &size);

	return bytes_take(data, size);
}

/* Everything that is in one of the directories is also in the other one. Returns how many files there are. */
static int compare_directories(const char *one, const char *other)
{
	char names[2][200];
	int count = 0;
	struct stat st;
	const struct dirent *entry;
	DIR *directory = opendir(tmp_path(one));

	TEST_ASSERT_NOT_NULL_MESSAGE(directory, one);

	while ((entry = readdir(directory))) {
		if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
			continue;
		}

		snprintf(names[0], sizeof(names[0]), "%s/%s", one, entry->d_name);
		snprintf(names[1], sizeof(names[1]), "%s/%s", other, entry->d_name);
		TEST_ASSERT_TRUE_MESSAGE(tmp_exists(names[1]), names[1]);
		TEST_ASSERT_EQUAL_INT(0, stat(tmp_path(names[0]), &st));

		if (S_ISDIR(st.st_mode)) {
			count += compare_directories(names[0], names[1]);
			continue;
		}

		size_t sizes[2];
		char *const data[2] = {tmp_read_all(names[0], &sizes[0]), tmp_read_all(names[1], &sizes[1])};

		TEST_ASSERT_EQUAL_size_t_MESSAGE(sizes[0], sizes[1], names[0]);
		TEST_ASSERT_TRUE_MESSAGE(!memcmp(data[0], data[1], sizes[0]), names[0]);
		free(data[0]);
		free(data[1]);
		count++;
	}

	closedir(directory);

	return count;
}

static void assert_same_storage(void)
{
	const int files = compare_directories("first", "second");

	TEST_ASSERT_GREATER_THAN_INT(3, files);
	TEST_ASSERT_EQUAL_INT(files, compare_directories("second", "first"));
}

/* The header of the next file in a tar file. NULL at the end. position is 0 for the first one. */
static const char *next_file(const struct bytes *tar, size_t *position)
{
	const char *header = (const char *)tar->data + *position;

	if (*position >= tar->size || !*header) {
		return NULL;
	}

	*position += 512 + (strtoul(header + 124, NULL, 8) + 511) / 512 * 512;

	return header;
}

static const char *const archives[] = {
	"ocre-image.tar.gz",
	"ocre-image-gzip.tar.gz",
	"ocre-image-platforms.tar.gz",
	"buildx.tar.gz",
	"buildx-gzip.tar.gz",
	"docker.tar.gz",
	"podman.tar.gz",
	"podman-gzip.tar.gz",
	"signed.tar.gz",
	"ocre-image-artifact.tar.gz",
};

static void test_programs(void)
{
	for (size_t i = 0; i < sizeof(archives) / sizeof(archives[0]); i++) {
		load_archive(archives[i], NULL, true);
		ASSERT_WORKS(save(only_name));

		struct bytes saved = read_saved();

		TEST_ASSERT_EQUAL_size_t(0, saved.size % 512);
		load_bytes(second, &saved, NULL, true);
		assert_same_storage();

		/* The documents are at the start */

		size_t position = 0;

		TEST_ASSERT_EQUAL_STRING("oci-layout", next_file(&saved, &position));
		TEST_ASSERT_EQUAL_STRING("index.json", next_file(&saved, &position));
		bytes_free(&saved);
		tearDown();
		setUp();
	}
}

#ifndef OCRE_TEST_BOARD_DIRECTORY
/* GNU tar has nothing to say about the files */
static void test_gnu_tar(void)
{
	char command[256];

	for (size_t i = 0; i < sizeof(archives) / sizeof(archives[0]); i++) {
		load_archive(archives[i], NULL, true);
		ASSERT_WORKS(save(only_name));
		snprintf(command, sizeof(command), "test -z \"$(tar tf %s 2>&1 >/dev/null)\"", file_path);
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, system(command), command);
		snprintf(command, sizeof(command), "test \"$(tar tf %s | sed -n 2p)\" = index.json", file_path);
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, system(command), command);
		tearDown();
		setUp();
	}
}
#else
SKIPPED_TEST(test_gnu_tar, "A board does not have this program. test_programs and test_format check the same files.")
#endif

/* Docker reads the annotation with the name, and Podman and skopeo the one with the tag. A tar file ends with two empty
 * blocks.
 */

static void test_format(void)
{
	static const char expected[] = "\"annotations\":{\"io.containerd.image.name\":\"" NAME "\","
				       "\"org.opencontainers.image.ref.name\":\"1.0\"}}]}";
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

	while (next_file(&saved, &position)) {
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

struct reader {
	int fd;
	size_t expected; /* Then it stops */
	struct bytes bytes;
};

/* Only start when the pipe is full */
static void *read_slowly(void *arg)
{
	struct reader *reader = arg;
	char buffer[1000];
	ssize_t count;
	struct pollfd pfd = {.fd = reader->fd, .events = POLLIN};

	while (!__atomic_load_n(&was_full, __ATOMIC_ACQUIRE)) {
		usleep(1000);
	}

	while (reader->bytes.size < reader->expected && poll(&pfd, 1, 30000) == 1 &&
	       (count = read(reader->fd, buffer, sizeof(buffer))) > 0) {
		bytes_add(&reader->bytes, buffer, (size_t)count);
	}

	return NULL;
}

/* The remote control gives such a pipe */

static void test_pipe_that_does_not_block(void)
{
	struct ocre_error error = {0};
	struct reader reader = {0};
	pthread_t thread;
	int ends[2];

	load_archive("podman.tar.gz", NULL, true);
	ASSERT_WORKS(save(only_name));

	struct bytes saved = read_saved();

	was_full = false;
	make_pipe(ends);
	TEST_ASSERT_EQUAL_INT(0, fcntl(ends[1], F_SETFL, O_NONBLOCK));
	reader.fd = ends[0];
	reader.expected = saved.size;
	TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, read_slowly, &reader));

	const int rc = ocre_oci_save(first, only_name, ends[1], &error);

	TEST_ASSERT_TRUE(__atomic_exchange_n(&was_full, true, __ATOMIC_ACQ_REL));
	TEST_ASSERT_EQUAL_INT(0, pthread_join(thread, NULL));

	struct pollfd more = {.fd = ends[0], .events = POLLIN};

	TEST_ASSERT_EQUAL_INT(0, poll(&more, 1, 0));
	close(ends[1]);
	close(ends[0]);
	ASSERT_WORKS(check_error(rc, &error));
	TEST_ASSERT_EQUAL_size_t(saved.size, reader.bytes.size);
	TEST_ASSERT_EQUAL_MEMORY(saved.data, reader.bytes.data, saved.size);
	bytes_free(&saved);
	bytes_free(&reader.bytes);
}

/* Several images, and two names of the same one. What they share is only once in the file. */

static void test_several(void)
{
	static const char *const names[] = {NAME, "hello", "hello:2", NULL};
	const char *name, *other;

	load_archive("ocre-image.tar.gz", NULL, true);
	load_archive("ocre-image.tar.gz", "hello", true);
	load_archive("podman.tar.gz", "hello:2", true);
	ASSERT_WORKS(save(names));

	struct bytes saved = read_saved();

	load_bytes(second, &saved, NULL, true);
	assert_same_storage();

	for (size_t position = 0; (name = next_file(&saved, &position));) {
		size_t next = position;

		while ((other = next_file(&saved, &next))) {
			TEST_ASSERT_TRUE_MESSAGE(strcmp(name, other), name);
		}
	}

	bytes_free(&saved);
}

static void do_nothing(const char *name)
{
}

/* The same layer was compressed in two ways. Each image gets its own file back. */

static void test_two_compressions(void)
{
	static const char *const names[] = {"a:1", "b:1", NULL};
	struct bytes layer = make_layer("hello.wasm");
	struct bytes gzip[] = {make_gzip(&layer, 0), make_gzip(&layer, 8)};
	const struct bytes *const layers[] = {&layer};
	char hex[65];

	/* They can also have the same size */

	for (int same_size = 0; same_size < 2; same_size++) {
		if (same_size) {
			bytes_free(&gzip[1]);
			gzip[1] = make_gzip(&layer, 0);
			gzip[1].data[4] = 9; /* The time */
		}

		for (int i = 0; i < 2; i++) {
			struct bytes tar = {0};
			struct bytes entries = {0};
			const struct bytes *const one[] = {&gzip[i]};

			add_part(&tar, gzip[i].data, gzip[i].size, hex);
			add_image_documents(&tar, &entries, names[i], layers, one, 1);
			end_images(&tar, &entries);
			load_bytes(first, &tar, NULL, true);
			bytes_free(&tar);
		}

		TEST_ASSERT_EQUAL_INT(3, tmp_for_each("first/layers/*", do_nothing));
		ASSERT_WORKS(save(names));

		struct bytes saved = read_saved();

		load_bytes(second, &saved, NULL, true);
		assert_same_storage();
		bytes_free(&saved);
		tearDown();
		setUp();
	}

	bytes_free(&layer);
	bytes_free(&gzip[0]);
	bytes_free(&gzip[1]);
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

	for (size_t i = 0; i < saved.size; i++) {
		TEST_ASSERT_FALSE(!strncmp((const char *)saved.data + i, "annotations", strlen("annotations")));
	}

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

static void append_line(const char *name)
{
	tmp_append(name, "\n", 1);
}

static void append_text(const char *name)
{
	tmp_append(name, "x", 1);
}

/* Nothing is written if a file of the image has changed */

/* It is still a manifest, but not the one of this image. So the file would have nothing with the right digest. */
static void test_changed_manifest(void)
{
	static const char *const names[] = {"ocre-image.tar.gz", "ocre-image-platforms.tar.gz"};

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		load_archive(names[i], NULL, true);
		ASSERT_WORKS(save(only_name));
		TEST_ASSERT_EQUAL_INT(1, tmp_for_each("first/sha256-*/manifest", append_line));
		ASSERT_FAILS("The image is damaged: its manifest has another content", save(only_name));
		tearDown();
		setUp();
	}
}

static void test_damaged(void)
{
	static const char *const files[] = {"first/layers/*", "first/sha256-*/manifest", "first/sha256-*/config",
					    "first/sha256-*/info"};

	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		load_archive("ocre-image.tar.gz", NULL, true);
		TEST_ASSERT_EQUAL_INT(1, tmp_for_each(files[i], append_text));
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, save(only_name), files[i]);

		struct bytes saved = read_saved();

		TEST_ASSERT_EQUAL_size_t(0, saved.size);
		bytes_free(&saved);
		TEST_ASSERT_EQUAL_INT(1, tmp_for_each(files[i], tmp_unlink));
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, save(only_name), files[i]);
		tearDown();
		setUp();
	}
}

/* The size is right, so this is only found while the file is written */

static void test_changed_byte(void)
{
	load_archive("ocre-image.tar.gz", NULL, true);
	TEST_ASSERT_EQUAL_INT(1, tmp_for_each("first/layers/*", tmp_change));
	ASSERT_FAILS("The image is damaged: sha256:", save(only_name));
	ASSERT_FAILS(" has another content", save(only_name));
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

static void test_no_memory_for(const char *archive)
{
	bool failed = true;
	int n;

	load_archive(archive, NULL, true);

	const int fd = open(file_path, O_WRONLY | O_CREAT, 0644);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);

	for (n = 1; failed; n++) {
		struct ocre_error error = {0};

		TEST_ASSERT_EQUAL_INT(0, lseek(fd, 0, SEEK_SET));
		fail_alloc_start(n);

		const int rc = ocre_oci_save(first, only_name, fd, &error);

		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -1 : 0, check_error(rc, &error));
	}

	close(fd);
	TEST_ASSERT_GREATER_THAN_INT(30, n);
}

static void test_no_memory(void)
{
	test_no_memory_for("ocre-image-platforms.tar.gz");
	tearDown();
	setUp();
	test_no_memory_for("signed.tar.gz");
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_programs);
	RUN_TEST(test_gnu_tar);
	RUN_TEST(test_format);
	RUN_TEST(test_same_file);
	RUN_TEST(test_pipe_that_does_not_block);
	RUN_TEST(test_several);
	RUN_TEST(test_two_compressions);
	RUN_TEST(test_digest);
	RUN_TEST(test_compressed);
	RUN_TEST(test_not_found);
	RUN_TEST(test_changed_manifest);
	RUN_TEST(test_damaged);
	RUN_TEST(test_changed_byte);
	RUN_TEST(test_no_space);
	RUN_TEST(test_no_memory);
	return UNITY_END();
}
