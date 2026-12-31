/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Files with images are stored, as the programs in data/make_images.sh have written them */

#define _GNU_SOURCE

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include "oci/info.h"
#include "oci/keys.h"
#include "oci/load.h"
#include "oci/names.h"
#include "oci/store.h"
#include "util/rm_rf.h"

#include "fail_alloc.h"
#include "oci_fixture.h"

#define NAME "ghcr.io/user/hello:1.0"

static const char *const wasm_only[] = {"wasip1/wasm", NULL};
static const char *const arm_first[] = {"wasip1/arm/v8m", "wasip1/wasm", NULL};

static char dir[] = "/tmp/ocre-load-XXXXXX";
static struct bytes tar;
static struct ocre_oci_load_options options;
static struct ocre_oci_info info;
static char loaded[256]; /* The names, each with a space after it */

/* 0 is never. Otherwise, the n-th call fails, and all the ones after it, because the disk is full. */
static int fail_write;
static bool write_failed;

/* 0 is not known */
static uint64_t free_space;

/* How much was reserved, and what is the largest part that can be */
static uint64_t reserved;
static uint64_t max_reserved;

/* How large a program can be */
static size_t free_memory;
static char warning[128];

ssize_t __real_write(int fd, const void *data, size_t len);
ssize_t __wrap_write(int fd, const void *data, size_t len);

ssize_t __wrap_write(int fd, const void *data, size_t len)
{
	if (fail_write == 1) {
		write_failed = true;
		errno = ENOSPC;
		return -1;
	}

	fail_write -= fail_write ? 1 : 0;

	return __real_write(fd, data, len);
}

/* After a loss of the power, a file can only have its new name if its content and its directory were on the disk. The
 * first file of an image comes after all the layers.
 */

static int synced_files;
static bool layers_are_synced;

int __real_fsync(int fd);
int __wrap_fsync(int fd);

int __wrap_fsync(int fd)
{
	struct stat st;
	struct stat layers;
	char path[128];

	snprintf(path, sizeof(path), "%s/layers", dir);
	TEST_ASSERT_EQUAL_INT(0, fstat(fd, &st));

	if (S_ISREG(st.st_mode)) {
		synced_files++;
	} else if (!stat(path, &layers) && st.st_ino == layers.st_ino) {
		layers_are_synced = true;
	}

	return __real_fsync(fd);
}

int __real_rename(const char *path, const char *new_path);
int __wrap_rename(const char *path, const char *new_path);

int __wrap_rename(const char *path, const char *new_path)
{
	TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, synced_files, new_path);
	synced_files--;

	if (strstr(new_path, "/layers/")) {
		layers_are_synced = false;
	} else {
		TEST_ASSERT_TRUE_MESSAGE(layers_are_synced, new_path);
	}

	return __real_rename(path, new_path);
}

int __wrap_ocre_platform_get_free_space(const char *path, uint64_t *size);

int __wrap_ocre_platform_get_free_space(const char *path, uint64_t *size)
{
	TEST_ASSERT_EQUAL_STRING(dir, path);
	*size = free_space;

	return free_space ? 0 : -1;
}

void *__real_ocre_platform_malloc(size_t size);
void *__wrap_ocre_platform_malloc(size_t size);

void *__wrap_ocre_platform_malloc(size_t size)
{
	return size <= free_memory ? __real_ocre_platform_malloc(size) : NULL;
}

/* How often the library for the signatures has too little memory */
static int checks_without_memory;

enum ocre_platform_ecdsa_result __real_ocre_platform_ecdsa_verify(enum ocre_platform_ecdsa_curve curve,
								  const uint8_t *key, const uint8_t *signature,
								  const uint8_t *hash);
enum ocre_platform_ecdsa_result __wrap_ocre_platform_ecdsa_verify(enum ocre_platform_ecdsa_curve curve,
								  const uint8_t *key, const uint8_t *signature,
								  const uint8_t *hash);

enum ocre_platform_ecdsa_result __wrap_ocre_platform_ecdsa_verify(enum ocre_platform_ecdsa_curve curve,
								  const uint8_t *key, const uint8_t *signature,
								  const uint8_t *hash)
{
	if (checks_without_memory) {
		checks_without_memory--;
		return OCRE_PLATFORM_ECDSA_NOT_CHECKED;
	}

	return __real_ocre_platform_ecdsa_verify(curve, key, signature, hash);
}

int __wrap_ocre_platform_reserve_space(int fd, uint64_t size);

int __wrap_ocre_platform_reserve_space(int fd, uint64_t size)
{
	TEST_ASSERT_EQUAL_INT(0, lseek(fd, 0, SEEK_END));

	if (size > max_reserved) {
		errno = ENOSPC;
		return -1;
	}

	reserved += size;

	return 0;
}

static void set_warning(void *context, const char *text)
{
	TEST_ASSERT_EQUAL_PTR(dir, context);
	TEST_ASSERT_EQUAL_STRING("", loaded);
	TEST_ASSERT_EQUAL_STRING("", warning);
	snprintf(warning, sizeof(warning), "%s", text);
}

static void add_loaded(void *context, const char *name, const char *digest)
{
	TEST_ASSERT_EQUAL_INT(0, strncmp(digest, "sha256:", 7));
	TEST_ASSERT_EQUAL_PTR(dir, context);
	strcat(loaded, name);
	strcat(loaded, " ");
}

void setUp(void)
{
	strcpy(dir + strlen(dir) - 6, "XXXXXX");
	TEST_ASSERT_NOT_NULL(mkdtemp(dir));
	fail_write = 0;
	checks_without_memory = 0;
	ocre_oci_keys_require(false);
	free_space = 0;
	synced_files = 0;
	layers_are_synced = false;
	reserved = 0;
	max_reserved = UINT64_MAX;
	free_memory = 0;
	warning[0] = '\0';
	loaded[0] = '\0';
	options = (struct ocre_oci_load_options){
		.images_dir = dir,
		.config_dir = "/does/not/exist",
		.platforms = wasm_only,
		.max_size = 1024 * 1024,
		.loaded = add_loaded,
		.context = dir,
	};
}

void tearDown(void)
{
	fail_write = 0;
	bytes_free(&tar);
	ocre_oci_info_clear(&info);
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(dir));
}

static int load(size_t piece)
{
	struct ocre_error error = {0};
	struct ocre_oci_load *load = ocre_oci_load_create(&options, &error);
	int rc = load ? 0 : -1;

	for (size_t i = 0; !rc && i < tar.size; i += piece) {
		rc = ocre_oci_load_write(load, tar.data + i, piece < tar.size - i ? piece : tar.size - i, &error);
	}

	if (!rc) {
		rc = ocre_oci_load_finish(load, &error);
	}

	ocre_oci_load_destroy(load);

	return check_error(rc, &error);
}

/* The files in the storage, without the ones in a directory whose name is given */

static int count_files(const char *path)
{
	int count = 0;
	char name[512];
	const struct dirent *entry;
	DIR *d = opendir(path);

	while (d && (entry = readdir(d))) {
		struct stat st;

		if (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, "..")) {
			continue;
		}

		/* Nothing hidden is left */

		TEST_ASSERT_NOT_EQUAL_MESSAGE('.', entry->d_name[0], entry->d_name);
		snprintf(name, sizeof(name), "%s/%s", path, entry->d_name);
		TEST_ASSERT_EQUAL_INT(0, stat(name, &st));
		count += S_ISDIR(st.st_mode) ? count_files(name) : 1;
	}

	if (d) {
		closedir(d);
	}

	return count;
}

static struct bytes read_stored(const char *directory, const char *file)
{
	struct bytes bytes = {0};
	char path[512];
	char buffer[4096];
	size_t n;

	snprintf(path, sizeof(path), "%s/%s/%s", dir, directory, file);

	FILE *f = fopen(path, "rb");

	TEST_ASSERT_NOT_NULL_MESSAGE(f, path);

	while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) {
		bytes_add(&bytes, buffer, n);
	}

	fclose(f);

	return bytes;
}

static void assert_digest_is(const char *directory, const char *file, const char *hex)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	char id[OCRE_OCI_IMAGE_DIR_SIZE];
	struct bytes bytes = read_stored(directory, file);

	make_digest(bytes.data, bytes.size, digest);
	ocre_oci_store_get_dir(digest, id);
	TEST_ASSERT_EQUAL_STRING(hex, id + strlen("sha256-"));
	bytes_free(&bytes);
}

/* Check everything that was stored: the digests, and the program where the settings say it is */

static void check_stored(const char *name, bool has_index, const char *program)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	char id[OCRE_OCI_IMAGE_DIR_SIZE];
	uint64_t size = 0;

	ocre_oci_info_clear(&info);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_oci_names_find(dir, name, digest), name);
	ocre_oci_store_get_dir(digest, id);
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_read_info(dir, id, &info));
	assert_digest_is(id, has_index ? "index" : "manifest", id + strlen("sha256-"));

	for (int i = 0; info.layers[i]; i++) {
		struct bytes layer = read_stored("layers", info.layers[i]);

		size += layer.size;
		assert_digest_is("layers", info.layers[i], info.layers[i]);

		if (!strcmp(info.layers[i], info.program_layer)) {
			TEST_ASSERT_EQUAL_UINT64(8, info.program_size);
			TEST_ASSERT_LESS_OR_EQUAL_UINT64(layer.size, info.program_offset + 8);
			TEST_ASSERT_EQUAL_MEMORY(program, layer.data + info.program_offset, 8);
		}

		bytes_free(&layer);
	}

	TEST_ASSERT_EQUAL_UINT64(size, info.size);
}

static void check_settings(void)
{
	TEST_ASSERT_EQUAL_STRING("hello.wasm", info.program);
	TEST_ASSERT_EQUAL_STRING("/hello.wasm", info.entrypoint[0]);
	TEST_ASSERT_NULL(info.entrypoint[1]);
	TEST_ASSERT_EQUAL_STRING("--port", info.command[0]);
	TEST_ASSERT_EQUAL_STRING("80", info.command[1]);
	TEST_ASSERT_NULL(info.command[2]);

	/* The order of the labels is not always the same */

	const int server = strncmp(info.needs[0], "server=", 7) ? 1 : 0;

	TEST_ASSERT_EQUAL_STRING("server=/dev/server=connection,about=Where to\\, or address", info.needs[server]);
	TEST_ASSERT_EQUAL_STRING("led=/dev/led=pin,out,optional", info.needs[!server]);
	TEST_ASSERT_NULL(info.needs[2]);
}

/* What the programs write, in small and large pieces */

static void test_programs(void)
{
	static const struct {
		const char *file;
		bool has_index;
		int files; /* names, 3 or 4 in the directory, and the layers */
		int compressed;
	} images[] = {
		{"ocre-image.tar.gz", false, 5, 0},
		{"ocre-image-gzip.tar.gz", false, 5, 1},
		{"ocre-image-platforms.tar.gz", true, 6, 0},
		{"buildx.tar.gz", true, 7, 0},
		{"buildx-gzip.tar.gz", false, 6, 2},
		{"docker.tar.gz", false, 6, 2},
		{"podman.tar.gz", false, 6, 0},
		{"podman-gzip.tar.gz", false, 6, 2},
	};
	static const size_t pieces[] = {1000000, 100, 4096};

	for (size_t i = 0; i < sizeof(images) / sizeof(images[0]); i++) {
		for (size_t j = 0; j < sizeof(pieces) / sizeof(pieces[0]); j++) {
			tar = read_archive(images[i].file);
			options.keep_compressed = j == 1;
			TEST_ASSERT_EQUAL_INT_MESSAGE(0, load(pieces[j]), images[i].file);
			TEST_ASSERT_EQUAL_STRING(NAME " ", loaded);
			check_stored(NAME, images[i].has_index, "\0asm\1\0\0\0");
			check_settings();
			TEST_ASSERT_EQUAL_INT_MESSAGE(images[i].files + (j == 1 ? images[i].compressed : 0),
						      count_files(dir), images[i].file);
			tearDown();
			setUp();
		}
	}
}

static void test_other_platform(void)
{
	tar = read_archive("ocre-image-platforms.tar.gz");
	options.platforms = arm_first;
	ASSERT_WORKS(load(4096));
	check_stored(NAME, true, "\0aot\6\0\0\0");
	check_settings();
	TEST_ASSERT_EQUAL_STRING("wasip1/arm/v8m", info.platform);
	TEST_ASSERT_EQUAL_STRING("wamr-6", info.aot);
}

/* The compiler of the program and the runtime engine have to be of the same version */
static void add_compiled(struct bytes *entries, const char *format, const char *layer, size_t layer_size)
{
	char text[1024];
	char hex[65];

	snprintf(text, sizeof(text),
		 "{\"os\":\"wasip1\",\"architecture\":\"arm\",\"variant\":\"v8m\",\"config\":{\"Entrypoint\":"
		 "[\"/hello.wasm\"],\"Labels\":{\"org.project-ocre.aot\":\"%s\"}},"
		 "\"rootfs\":{\"type\":\"layers\",\"diff_ids\":[\"sha256:%s\"]}}",
		 format, layer);

	const size_t size = strlen(text);

	add_part(&tar, text, size, hex);
	snprintf(text, sizeof(text),
		 "{\"schemaVersion\":2,\"config\":{\"mediaType\":\"application/vnd.oci.image.config.v1+json\","
		 "\"digest\":\"sha256:%s\",\"size\":%zu},\"layers\":[{\"mediaType\":"
		 "\"application/vnd.oci.image.layer.v1.tar\",\"digest\":\"sha256:%s\",\"size\":%zu}]}",
		 hex, size, layer, layer_size);

	const size_t manifest_size = strlen(text);

	add_part(&tar, text, manifest_size, hex);
	snprintf(text, sizeof(text),
		 "%s{\"mediaType\":\"application/vnd.oci.image.manifest.v1+json\",\"digest\":\"sha256:%s\","
		 "\"size\":%zu,\"platform\":{\"os\":\"wasip1\",\"architecture\":\"arm\",\"variant\":\"v8m\"}}",
		 entries->size ? "," : "", hex, manifest_size);
	bytes_add_text(entries, text);
}

/* One image can have a compiled program for each version of the runtime engine */
static void test_several_formats(void)
{
	static const char *const formats[][2] = {{"wamr-5", NULL}, {"wamr-6", NULL}, {"wamr-7", NULL}};
	static const char *const programs[] = {"\0aot\5\0\0\0", "\0aot\6\0\0\0"};

	for (int i = 0; i < 3; i++) {
		struct bytes entries = {0};
		struct bytes index = {0};
		struct bytes top = {0};
		char text[300];
		char hex[65];

		for (int j = 0; j < 2; j++) {
			struct bytes layer = {0};

			tar_header(&layer, '0', "hello.wasm", 8, "");
			tar_content(&layer, programs[j], 8);
			tar_end(&layer);
			add_part(&tar, layer.data, layer.size, hex);
			add_compiled(&entries, formats[j][0], hex, layer.size);
			bytes_free(&layer);
		}

		bytes_add_text(&index, "{\"schemaVersion\":2,\"manifests\":[");
		bytes_add(&index, entries.data, entries.size);
		bytes_add_text(&index, "]}");
		add_part(&tar, index.data, index.size, hex);
		snprintf(text, sizeof(text),
			 "{\"mediaType\":\"application/vnd.oci.image.index.v1+json\",\"digest\":\"sha256:%s\","
			 "\"size\":%zu,\"annotations\":{\"io.containerd.image.name\":\"a:1\"}}",
			 hex, index.size);
		bytes_add_text(&top, text);
		end_images(&tar, &top);
		options.platforms = arm_first;
		options.formats = formats[i];

		if (i < 2) {
			ASSERT_WORKS(load(4096));
			check_stored("a:1", true, programs[i]);
		} else {
			ASSERT_FAILS("The program is compiled for 'wamr-5', and this Ocre runs 'wamr-7'.", load(4096));
		}

		bytes_free(&entries);
		bytes_free(&index);
		tearDown();
		setUp();
	}
}

static void test_compiled_format(void)
{
	static const char *const right[] = {"other-1", "wamr-6", NULL};
	static const char *const wrong[] = {"wamr-7", NULL};
	static const char *const arm_only[] = {"wasip1/arm/v8m", NULL};

	tar = read_archive("ocre-image-platforms.tar.gz");
	options.platforms = arm_first;
	options.formats = right;
	ASSERT_WORKS(load(4096));
	check_stored(NAME, true, "\0aot\6\0\0\0");
	ocre_oci_info_clear(&info);

	/* After an update of Ocre, the one that is here is not right anymore */

	options.formats = wrong;
	ASSERT_FAILS("This image is already here, with the program for 'wasip1/arm/v8m'. Remove it first", load(4096));
	tearDown();
	setUp();

	/* Then the portable one is taken */

	tar = read_archive("ocre-image-platforms.tar.gz");
	options.platforms = arm_first;
	options.formats = wrong;
	ASSERT_WORKS(load(4096));
	check_stored(NAME, true, "\0asm\1\0\0\0");
	tearDown();
	setUp();

	/* Without one, the user has to know the reason */

	tar = read_archive("ocre-image-platforms.tar.gz");
	options.platforms = arm_only;
	options.formats = wrong;
	ASSERT_FAILS("The program is compiled for 'wamr-6', and this Ocre runs 'wamr-7'.", load(4096));
	TEST_ASSERT_EQUAL_INT(0, count_files(dir));
}

static void test_no_platform(void)
{
	static const char *const riscv[] = {"wasip1/riscv64", NULL};

	tar = read_archive("ocre-image.tar.gz");
	options.platforms = riscv;
	TEST_ASSERT_EQUAL_INT(-1, load(4096));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error_text, "wasip1/wasm"), error_text);
	TEST_ASSERT_EQUAL_INT(0, count_files(dir));
}

/* The program of another runtime engine can be anything. Without one, the engine would read what comes after it. */
static void test_program_of_another_engine(void)
{
	static const char *const script[] = {"sample/script", NULL};

	for (size_t length = 0; length < 2; length++) {
		struct bytes layer = {0};
		struct bytes images = {0};
		char text[1024];
		char hex[65];

		tar_header(&layer, '0', "run", length, "");
		tar_content(&layer, "x", length);
		tar_end(&layer);
		add_part(&tar, layer.data, layer.size, hex);
		snprintf(text, sizeof(text),
			 "{\"os\":\"sample\",\"architecture\":\"script\",\"config\":{\"Entrypoint\":[\"/run\"]},"
			 "\"rootfs\":{\"type\":\"layers\",\"diff_ids\":[\"sha256:%s\"]}}",
			 hex);

		const size_t config_size = strlen(text);
		char config[65];

		add_part(&tar, text, config_size, config);
		snprintf(text, sizeof(text),
			 "{\"schemaVersion\":2,\"config\":{\"mediaType\":\"application/vnd.oci.image.config.v1+json\","
			 "\"digest\":\"sha256:%s\",\"size\":%zu},\"layers\":[{\"mediaType\":"
			 "\"application/vnd.oci.image.layer.v1.tar\",\"digest\":\"sha256:%s\",\"size\":%zu}]}",
			 config, config_size, hex, layer.size);

		const size_t manifest_size = strlen(text);

		add_part(&tar, text, manifest_size, hex);
		snprintf(text, sizeof(text),
			 "{\"mediaType\":\"application/vnd.oci.image.manifest.v1+json\",\"digest\":\"sha256:%s\","
			 "\"size\":%zu,\"annotations\":{\"io.containerd.image.name\":\"a:1\"}}",
			 hex, manifest_size);
		bytes_add_text(&images, text);
		end_images(&tar, &images);
		bytes_free(&layer);
		options.platforms = script;

		if (length) {
			ASSERT_WORKS(load(4096));
		} else {
			ASSERT_FAILS("'/run' is empty", load(4096));
			TEST_ASSERT_EQUAL_INT(0, count_files(dir));
		}

		tearDown();
		setUp();
	}
}

static void test_huge_file(void)
{
	tar_add_record(&tar, 'x', "size", "9223372036854775799");
	tar_add(&tar, '0', "blobs/sha256/x", "");
	tar_end(&tar);
	ASSERT_FAILS("The file is not valid: it is too large", load(4096));
	TEST_ASSERT_EQUAL_INT(0, count_files(dir));
}

static void test_artifact(void)
{
	tar = read_archive("ocre-image-artifact.tar.gz");
	ASSERT_WORKS(load(4096));
	check_stored(NAME, false, "\0asm\1\0\0\0");
	TEST_ASSERT_NULL(info.program);
	TEST_ASSERT_NULL(info.entrypoint);
	TEST_ASSERT_EQUAL_STRING("wasip1/wasm", info.platform);
	TEST_ASSERT_EQUAL_UINT64(0, info.program_offset);
}

static void test_zstd(void)
{
	tar = read_archive("buildx-zstd.tar.gz");
	ASSERT_FAILS("is compressed with zstd", load(4096));
	TEST_ASSERT_EQUAL_INT(0, count_files(dir));
	TEST_ASSERT_EQUAL_STRING("", loaded);
}

/* The same image two times, and under another name: it is stored once. Another image has the same layer. */

static void use_key(const char *name)
{
	ocre_oci_keys_require(true);

	char path[128];
	struct bytes key = read_data(name);

	options.config_dir = dir;
	snprintf(path, sizeof(path), "%s/trust", dir);
	mkdir(path, 0755);
	snprintf(path, sizeof(path), "%s/trust/key.pem", dir);

	FILE *file = fopen(path, "wb");

	TEST_ASSERT_NOT_NULL(file);
	TEST_ASSERT_EQUAL_size_t(key.size, fwrite(key.data, 1, key.size, file));
	TEST_ASSERT_EQUAL_INT(0, fclose(file));
	bytes_free(&key);
}

static bool has_signature(void)
{
	struct stat st;
	char path[256];

	snprintf(path, sizeof(path), "%s/sha256-%s/signature", dir,
		 "383493baf18cd89ce7b20ca8d0be7b80b01817227a6b6c553ccd407ae2eefd4d");

	return !stat(path, &st);
}

#define NOT_SIGNED  "The image is not signed, and this Ocre only accepts signed images"
#define NOT_CHECKED "The signature cannot be checked. Probably there is not enough memory"
#define NOT_OURS    "The image is signed with a key that this Ocre does not trust"

/* Of ocre-image, and of cosign and oras */
static void test_signature(void)
{
	static const char *const files[][3] = {{"signed.tar.gz", "trusted.pem", "other.pem"},
					       {"cosign.tar.gz", "other.pem", "trusted.pem"}};

	for (int i = 0; i < 2; i++) {
		tar = read_archive(files[i][0]);

		/* oras does not keep the complete name */

		options.name = NAME;
		use_key(files[i][2]);
		ASSERT_FAILS(NOT_OURS, load(tar.size));
		TEST_ASSERT_EQUAL_STRING("", loaded);
		TEST_ASSERT_FALSE(has_signature());
		use_key(files[i][1]);
		ASSERT_WORKS(load(7));
		TEST_ASSERT_TRUE(has_signature());
		ASSERT_WORKS(load(7));

		/* It is here already, but this key was never asked for it */

		use_key(files[i][2]);
		ASSERT_FAILS(NOT_OURS, load(tar.size));
		tearDown();
		setUp();
	}
}

/* Get a file of the archive. The caller must not free it. */
static const char *find_in_archive(const char *name, size_t *size)
{
	for (size_t i = 0; i + 512 <= tar.size && tar.data[i];) {
		const char *header = (const char *)tar.data + i;

		*size = strtoul(header + 124, NULL, 8);

		if (!strcmp(header, name)) {
			return header + 512;
		}

		i += 512 + (*size + 511) / 512 * 512;
	}

	TEST_FAIL_MESSAGE(name);

	return NULL;
}

/* Returns a bundle of signatures.txt, to be freed */
static char *read_bundle(const char *name)
{
	struct bytes lines = read_data("signatures.txt");

	bytes_add(&lines, "", 1);

	char *line = strstr((char *)lines.data, name);

	TEST_ASSERT_NOT_NULL(line);
	line = strchr(line, '\t') + 1;

	char *bundle = strndup(line, strcspn(line, "\n"));

	bytes_free(&lines);

	return bundle;
}

/* Make the file of an image with the first signature this number of times, each one with more spaces, and then the last
 * one.
 */
static void sign_often(const char *first, int count, const char *last)
{
	size_t size;
	struct bytes archive = {0};
	struct bytes entries = {0};

	tar = read_archive("ocre-image.tar.gz");

	const char *index = find_in_archive("index.json", &size);
	const char *start = memchr(index, '[', size);
	const char *end = memrchr(index, ']', size);

	bytes_add(&entries, start + 1, (size_t)(end - start - 1));

	/* Everything except this file, and the empty blocks at the end */

	const char *next = index + (size + 511) / 512 * 512;
	size_t end_size = 0;

	bytes_add(&archive, tar.data, (size_t)(index - 512 - (const char *)tar.data));

	while (next[end_size]) {
		end_size += 512 + (strtoul(next + end_size + 124, NULL, 8) + 511) / 512 * 512;
	}

	bytes_add(&archive, next, end_size);

	for (int i = 0; i <= count; i++) {
		char hex[65];
		char text[1024];
		char *bundle = read_bundle(i < count ? first : last);
		const int len = snprintf(NULL, 0, "%s%*s", bundle, i, "");
		char *with_spaces = malloc((size_t)len + 1);

		sprintf(with_spaces, "%s%*s", bundle, i, "");
		add_part(&archive, with_spaces, (size_t)len, hex);
		free(with_spaces);
		free(bundle);
		snprintf(text, sizeof(text),
			 "{\"subject\":{\"digest\":\"sha256:"
			 "383493baf18cd89ce7b20ca8d0be7b80b01817227a6b6c553ccd407ae2eefd4d\"},\"layers\":[{"
			 "\"mediaType\":"
			 "\"application/vnd.dev.sigstore.bundle.v0.3+json\",\"digest\":\"sha256:%s\",\"size\":%d}]}",
			 hex, len);

		const size_t manifest_size = strlen(text);

		add_part(&archive, text, manifest_size, hex);
		snprintf(text, sizeof(text),
			 ",{\"mediaType\":\"application/vnd.oci.image.manifest.v1+json\",\"digest\":\"sha256:%s\","
			 "\"size\":%zu,\"artifactType\":\"application/vnd.dev.sigstore.bundle.v0.3+json\"}",
			 hex, manifest_size);
		bytes_add_text(&entries, text);
	}

	end_images(&archive, &entries);
	bytes_free(&tar);
	tar = archive;
}

static int count_signatures(void)
{
	int count = 0;
	struct bytes text =
		read_stored("sha256-383493baf18cd89ce7b20ca8d0be7b80b01817227a6b6c553ccd407ae2eefd4d", "signature");

	for (size_t i = 0; i < text.size; i++) {
		count += !text.data[i];
	}

	bytes_free(&text);

	return count;
}

/* When a key is replaced, the images are signed with both, so they have to stay valid without the first one */
static void test_several_signatures(void)
{
	/* The valid one is the last of 11, and there is only room for 8 */

	static const int counts[] = {1, 7, 8, 10};

	for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
		sign_often("other key", counts[i], "right");
		use_key("trusted.pem");
		ASSERT_WORKS(load(tar.size));
		TEST_ASSERT_EQUAL_INT(counts[i] < 7 ? counts[i] + 1 : 8, count_signatures());

		/* The other key takes the place of this one. The next file has no signature, so it uses the stored
		 * ones. */

		bytes_free(&tar);
		tar = read_archive("ocre-image.tar.gz");
		ASSERT_WORKS(load(tar.size));
		use_key("other.pem");
		ASSERT_WORKS(load(tar.size));
		tearDown();
		setUp();
	}

	/* The valid ones are more important than the others */

	sign_often("right", 9, "other key");
	use_key("trusted.pem");
	ASSERT_WORKS(load(tar.size));
	TEST_ASSERT_EQUAL_INT(8, count_signatures());
	tearDown();
	setUp();

	/* Without a key, nobody knows which one will be the right one, so they are the first ones */

	sign_often("other key", 10, "right");
	ASSERT_WORKS(load(tar.size));
	TEST_ASSERT_EQUAL_INT(8, count_signatures());
	use_key("trusted.pem");
	ASSERT_WORKS(load(tar.size));
	TEST_ASSERT_EQUAL_INT(8, count_signatures());
}

/* The signature can come later, with or without a key */
static void test_later_signature(void)
{
	for (int i = 0; i < 2; i++) {
		tar = read_archive("ocre-image.tar.gz");
		ASSERT_WORKS(load(tar.size));
		TEST_ASSERT_FALSE(has_signature());

		if (i) {
			use_key("trusted.pem");
			ASSERT_FAILS(NOT_SIGNED, load(tar.size));
		}

		bytes_free(&tar);
		tar = read_archive("signed.tar.gz");
		ASSERT_WORKS(load(tar.size));
		TEST_ASSERT_TRUE(has_signature());

		/* It stays, also if another file with the image does not have it */

		bytes_free(&tar);
		tar = read_archive("ocre-image.tar.gz");
		ASSERT_WORKS(load(tar.size));
		TEST_ASSERT_TRUE(has_signature());
		tearDown();
		setUp();
	}
}

/* Then nobody knows if the image is signed, so it is refused, but not as one of somebody else */
static void test_signature_without_memory(void)
{
	tar = read_archive("signed.tar.gz");
	use_key("trusted.pem");
	checks_without_memory = 2;
	ASSERT_FAILS(NOT_CHECKED, load(tar.size));
	TEST_ASSERT_EQUAL_STRING("", loaded);
	TEST_ASSERT_FALSE(has_signature());

	/* If it is not required, the image is stored with it, and can be checked later */

	ocre_oci_keys_require(false);
	ASSERT_WORKS(load(tar.size));
	TEST_ASSERT_TRUE(has_signature());
	TEST_ASSERT_EQUAL_INT(0, checks_without_memory);
	ocre_oci_keys_require(true);

	/* The stored one, and then the one in the file */

	checks_without_memory = 2;
	ASSERT_FAILS(NOT_CHECKED, load(tar.size));
	ASSERT_WORKS(load(tar.size));
	bytes_free(&tar);
	tearDown();
	setUp();

	/* One of somebody else after it changes nothing */

	sign_often("right", 1, "other key");
	use_key("trusted.pem");
	checks_without_memory = 1;
	ASSERT_FAILS(NOT_CHECKED, load(tar.size));
	ASSERT_WORKS(load(tar.size));
}

/* Each check takes a while on a small device, so an image cannot keep it busy for as long as it likes */
static void test_too_many_signatures(void)
{
	sign_often("other key", 31, "right");
	use_key("trusted.pem");
	ASSERT_WORKS(load(tar.size));
	tearDown();
	setUp();
	sign_often("other key", 32, "right");
	use_key("trusted.pem");
	ASSERT_FAILS(NOT_OURS, load(tar.size));
}

static void test_wrong_key(void)
{
	tar = read_archive("signed.tar.gz");
	use_key("needs.txt");
	ASSERT_FAILS("/trust/key.pem' is not a public key of the type ECDSA P-384 or P-521", load(tar.size));
	ocre_oci_keys_require(false);
	ASSERT_WORKS(load(tar.size));
	TEST_ASSERT_TRUE(has_signature());
}

/* Then everything is accepted, but the signatures of the keys are still the ones that are kept */
static void test_keys_that_are_not_required(void)
{
	tar = read_archive("ocre-image.tar.gz");
	use_key("trusted.pem");
	ocre_oci_keys_require(false);
	ASSERT_WORKS(load(tar.size));
	TEST_ASSERT_FALSE(has_signature());

	/* No key has made one of these */

	bytes_free(&tar);
	sign_often("other key", 2, "other key");
	ASSERT_WORKS(load(tar.size));
	TEST_ASSERT_EQUAL_INT(3, count_signatures());
	tearDown();
	setUp();

	/* The right one is the last of 11, and there is only room for 8 */

	sign_often("other key", 10, "right");
	use_key("trusted.pem");
	ocre_oci_keys_require(false);
	ASSERT_WORKS(load(tar.size));
	TEST_ASSERT_EQUAL_INT(8, count_signatures());
	ocre_oci_keys_require(true);
	bytes_free(&tar);
	tar = read_archive("ocre-image.tar.gz");
	ASSERT_WORKS(load(tar.size));
}

static void test_share(void)
{
	tar = read_archive("ocre-image.tar.gz");
	ASSERT_WORKS(load(4096));
	ASSERT_WORKS(load(4096));
	options.name = "other";
	ASSERT_WORKS(load(4096));
	TEST_ASSERT_EQUAL_STRING(NAME " " NAME " other:latest ", loaded);
	TEST_ASSERT_EQUAL_INT(5, count_files(dir));
	check_stored("other:latest", false, "\0asm\1\0\0\0");
	bytes_free(&tar);

	/* The old image stays, without this name */

	tar = read_archive("ocre-image-gzip.tar.gz");
	options.name = NULL;
	ASSERT_WORKS(load(4096));
	TEST_ASSERT_EQUAL_STRING("other:latest " NAME " ", loaded + 2 * strlen(NAME " "));
	check_stored("other:latest", false, "\0asm\1\0\0\0");
	check_stored("ghcr.io/user/hello:1.0", false, "\0asm\1\0\0\0");
	TEST_ASSERT_GREATER_THAN_INT(7, count_files(dir));
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_clean(dir, true));
	check_stored("other:latest", false, "\0asm\1\0\0\0");
	check_stored(NAME, false, "\0asm\1\0\0\0");
}

static void test_name(void)
{
	tar = read_archive("ocre-image.tar.gz");
	options.name = "Not/Valid";
	TEST_ASSERT_EQUAL_INT(-1, load(4096));
	options.name = "hello@sha256:1111111111111111111111111111111111111111111111111111111111111111";
	ASSERT_FAILS("a name with a digest", load(4096));
	TEST_ASSERT_EQUAL_INT(0, count_files(dir));
}

/* The next ones only have what is necessary to reach the error */

static void make_file(const char *index)
{
	bytes_free(&tar);
	tar_add(&tar, '0', "index.json", index);
	tar_end(&tar);
}

#define HEX_1		   "1111111111111111111111111111111111111111111111111111111111111111"
#define MANIFEST	   "\"mediaType\":\"application/vnd.oci.image.manifest.v1+json\",\"size\":2,"
#define ENTRY(annotations) "{" MANIFEST "\"digest\":\"sha256:" HEX_1 "\"" annotations "}"
#define INDEX(entries)	   "{\"schemaVersion\":2,\"manifests\":[" entries "]}"
#define NAMED(name)	   ENTRY(",\"annotations\":{\"org.opencontainers.image.ref.name\":\"" name "\"}")

static void test_file_without_name(void)
{
	make_file(INDEX(ENTRY("")));
	ASSERT_FAILS("has no name. Give it one with '-t NAME'", load(4096));

	/* Some programs only write the tag */

	make_file(INDEX(NAMED("1.0")));
	ASSERT_FAILS("has no name. Give it one with '-t NAME'", load(4096));

	options.name = "hello";
	ASSERT_FAILS("The file is not complete: sha256:" HEX_1 " is missing", load(4096));
	TEST_ASSERT_EQUAL_INT(0, count_files(dir));
}

static void test_several_images(void)
{
	make_file(INDEX(NAMED("a:1") "," NAMED("b:1")));
	options.name = "hello";
	ASSERT_FAILS("The file has 2 images, so they cannot get one name", load(4096));
}

static void test_wrong_document(void)
{
	make_file(INDEX(NAMED("a:1")));
	tar.size -= 1024;
	tar_add(&tar, '0', "blobs/sha256/" HEX_1, "{}");
	tar_end(&tar);
	ASSERT_FAILS("The file is damaged: sha256:" HEX_1 " has another content", load(4096));
	TEST_ASSERT_EQUAL_INT(0, count_files(dir));
}

static void test_not_an_image(void)
{
	tar_add(&tar, '0', "hello.txt", "hello");
	tar_end(&tar);
	ASSERT_FAILS("it has no index.json, so it is not an image", load(4096));

	bytes_free(&tar);
	tar_add(&tar, '0', "manifest.json", "[]");
	tar_end(&tar);
	ASSERT_FAILS("it has the old format of Docker", load(4096));

	bytes_free(&tar);
	bytes_add(&tar, "hello", 5);
	bytes_add(&tar, NULL, 600);
	ASSERT_FAILS("The file is not valid: it is not a tar file", load(4096));

	/* The program alone, also if it is smaller than one header of a tar file */

	for (int size = 8; size <= 1032; size += 1024) {
		bytes_free(&tar);
		bytes_add(&tar, "\0asm\1\0\0\0", 8);
		bytes_add(&tar, NULL, size - 8);
		ASSERT_FAILS(
			"The file is not valid: it is a WebAssembly file, and not an image. To make one: ocre-image",
			load(4096));
		ASSERT_FAILS("it is a WebAssembly file, and not an image", load(3));
	}

	make_file("[]");
	TEST_ASSERT_EQUAL_INT(-1, load(4096));

	bytes_free(&tar);
	tar_add(&tar, '0', "index.json", "{}");
	tar_add(&tar, '0', "./index.json", "{}");
	tar_end(&tar);
	ASSERT_FAILS("it has two index.json", load(4096));
	TEST_ASSERT_EQUAL_INT(0, count_files(dir));
}

/* A name in the file is never a path here */

static void test_paths(void)
{
	static const char *const names[] = {
		"/tmp/ocre-load-evil",
		"../ocre-load-evil",
		"blobs/sha256/../../../../../ocre-load-evil",
		/* As long as a digest */
		"blobs/sha256/../../../../../../../../../../../../../../..//tmp/ocre-load-evil",
		"blobs/sha256/",
		"names",
		"layers/" HEX_1,
	};

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		tar_add(&tar, '0', names[i], "evil");
	}

	TEST_ASSERT_EQUAL_size_t(strlen("blobs/sha256/" HEX_1), strlen(names[3]));
	tar_end(&tar);
	ASSERT_FAILS("it has no index.json", load(4096));
	TEST_ASSERT_EQUAL_INT(0, count_files(dir));
	TEST_ASSERT_EQUAL_INT(-1, access("/tmp/ocre-load-evil", F_OK));
}

/* The connection was lost. No part of the image is there. */

static void test_not_complete(void)
{
	tar = read_archive("buildx.tar.gz");

	const size_t size = tar.size;

	for (tar.size = 0; tar.size < size - 10240; tar.size += 512) {
		TEST_ASSERT_EQUAL_INT(-1, load(4096));
		TEST_ASSERT_EQUAL_INT(0, count_files(dir));
	}

	tar.size = size;
	ASSERT_WORKS(load(4096));
}

static void to_text(const void *data, size_t size, char *text)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	char id[OCRE_OCI_IMAGE_DIR_SIZE];

	make_digest(data, size, digest);
	ocre_oci_store_get_dir(digest, id);
	strcpy(text, id + strlen("sha256-"));
}

static void add_blob(const void *data, size_t size, char *hex)
{
	char name[100];

	to_text(data, size, hex);
	snprintf(name, sizeof(name), "blobs/sha256/%s", hex);
	tar_header(&tar, '0', name, size, "");
	tar_content(&tar, data, size);
}

/* An image with one layer, which has two files with these names */

static void make_image(const char *entrypoint, const char *first, const char *second)
{
	struct bytes layer = {0};
	char layer_hex[65], config_hex[65], manifest_hex[65];
	char config[512], manifest[1024], index[1024];

	tar_add(&layer, '0', first, "x");
	tar_add(&layer, '0', second, "x");
	tar_end(&layer);
	add_blob(layer.data, layer.size, layer_hex);
	snprintf(config, sizeof(config),
		 "{\"os\":\"wasip1\",\"architecture\":\"wasm\",\"config\":{\"Entrypoint\":[\"%s\"]},"
		 "\"rootfs\":{\"type\":\"layers\",\"diff_ids\":[\"sha256:%s\"]}}",
		 entrypoint, layer_hex);
	add_blob(config, strlen(config), config_hex);
	snprintf(manifest, sizeof(manifest),
		 "{\"schemaVersion\":2,\"config\":{\"mediaType\":\"application/vnd.oci.image.config.v1+json\","
		 "\"digest\":\"sha256:%s\",\"size\":%zu},\"layers\":[{\"mediaType\":"
		 "\"application/vnd.oci.image.layer.v1.tar\",\"digest\":\"sha256:%s\",\"size\":%zu}]}",
		 config_hex, strlen(config), layer_hex, layer.size);
	add_blob(manifest, strlen(manifest), manifest_hex);
	snprintf(index, sizeof(index),
		 "{\"schemaVersion\":2,\"manifests\":[{\"mediaType\":\"application/vnd.oci.image.manifest.v1+json\","
		 "\"digest\":\"sha256:%s\",\"size\":%zu}]}",
		 manifest_hex, strlen(manifest));
	tar_add(&tar, '0', "index.json", index);
	tar_end(&tar);
	bytes_free(&layer);
}

/* The path of the program is wrong. The layer was already stored, and goes away again. */

static void test_no_program(void)
{
	options.name = "hello";
	make_image("/hello.wasm", "readme", "app/hello.wasm");
	ASSERT_FAILS("The image has no file '/hello.wasm'. It has: '/app/hello.wasm'", load(4096));
	TEST_ASSERT_EQUAL_INT(0, count_files(dir));
	bytes_free(&tar);

	make_image("/hello.wasm", "readme", "app.wasm/readme");
	ASSERT_FAILS("The image has no file '/hello.wasm'", load(4096));
	TEST_ASSERT_NULL_MESSAGE(strstr(error_text, "It has"), error_text);
	bytes_free(&tar);

	make_image("/app", "readme", "app/hello.wasm");
	ASSERT_FAILS("The image has no file '/app'. It has: '/app/hello.wasm'", load(4096));
	bytes_free(&tar);

	make_image("/readme", "readme", "hello.wasm");
	ASSERT_FAILS("'/readme' is not a WebAssembly file", load(4096));
	TEST_ASSERT_EQUAL_INT(0, count_files(dir));
}

/* The documents are there, but a layer is not */

static void test_missing_layer(void)
{
	tar = read_archive("ocre-image.tar.gz");
	ASSERT_WORKS(load(4096));
	check_stored(NAME, false, "\0asm\1\0\0\0");

	/* The name of its file in the tar file becomes another one, with the right checksum */

	for (size_t i = 0; i < tar.size; i += 512) {
		if (strstr((const char *)tar.data + i, info.layers[0]) == (const char *)tar.data + i + 13) {
			tar.data[i] = 'x';
			tar_checksum(tar.data + i);
		}
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(dir));
	TEST_ASSERT_EQUAL_INT(0, mkdir(dir, 0755));
	ASSERT_FAILS("The file is not complete: layer 1 of the image is missing", load(4096));
	TEST_ASSERT_EQUAL_INT(0, count_files(dir));
}

/* Read the file until all its parts have arrived, and count the ones that were stored. The rest is as for load(). */
static int count_parts(void)
{
	struct ocre_error error = {0};
	struct ocre_oci_load *load = ocre_oci_load_create(&options, &error);
	DIR *d = opendir(dir);
	const struct dirent *entry;
	int count = 0;

	TEST_ASSERT_NOT_NULL(load);
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_load_write(load, tar.data, tar.size, &error));

	while ((entry = readdir(d))) {
		if (!strncmp(entry->d_name, ".load-", 6)) {
			char path[512];
			DIR *parts;

			snprintf(path, sizeof(path), "%s/%s", dir, entry->d_name);
			parts = opendir(path);
			TEST_ASSERT_NOT_NULL(parts);

			while ((entry = readdir(parts))) {
				count += entry->d_name[0] != '.';
			}

			closedir(parts);
			break;
		}
	}

	closedir(d);
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_load_finish(load, &error));
	ocre_oci_load_destroy(load);

	return count;
}

/* If the list is at the start, the program for another processor is never stored */

static void test_only_needed_parts(void)
{
	/* The index, and a manifest, a config and a layer for each platform. One manifest is before the one that is
	 * needed. */

	tar = read_archive("ocre-image-platforms.tar.gz");
	TEST_ASSERT_LESS_OR_EQUAL_INT(5, count_parts());
	check_stored(NAME, true, "\0asm\1\0\0\0");
	ocre_oci_info_clear(&info);

	/* Now the image is here, so only its name is needed */

	options.name = "again";
	TEST_ASSERT_EQUAL_INT(0, count_parts());
	check_stored("again:latest", true, "\0asm\1\0\0\0");
	bytes_free(&tar);

	/* Here it is at the end. There are two layers, a config and a manifest. */

	options.name = NULL;
	tar = read_archive("docker.tar.gz");
	TEST_ASSERT_EQUAL_INT(4, count_parts());
}

/* An image that does not fit is refused before its layers */

/* The layer and the config can come before the manifest that names them. They do not need their space twice. */
static void test_early_parts(void)
{
	struct bytes layer = make_layer("hello.wasm");
	struct bytes documents = {0};
	struct bytes entries = {0};
	struct bytes index = {0};
	const struct bytes *const layers[] = {&layer};
	char hex[65];

	add_part(&documents, layer.data, layer.size, hex);
	add_image_documents(&documents, &entries, "a:1", layers, NULL, 1);
	bytes_add_text(&index, "{\"schemaVersion\":2,\"manifests\":[");
	bytes_add(&index, entries.data, entries.size);
	bytes_add_text(&index, "]}");
	tar_header(&tar, '0', "index.json", index.size, "");
	tar_content(&tar, index.data, index.size);
	bytes_add(&tar, documents.data, documents.size);
	tar_end(&tar);
	free_space = 1;
	ASSERT_WORKS(load(512));
	check_stored("a:1", false, "\0asm\1\0\0\0");
	bytes_free(&layer);
	bytes_free(&documents);
	bytes_free(&entries);
	bytes_free(&index);
}

static void test_free_space(void)
{
	struct ocre_error error = {0};
	struct ocre_oci_load *file;
	size_t position = 0;
	int rc = 0;

	/* The config and the layer need two blocks */

	tar = read_archive("ocre-image.tar.gz");
	free_space = 8191;
	file = ocre_oci_load_create(&options, &error);
	TEST_ASSERT_NOT_NULL(file);

	for (; !rc && position < tar.size; position += 512) {
		rc = ocre_oci_load_write(file, tar.data + position, 512, &error);
	}

	ocre_oci_load_destroy(file);
	ASSERT_FAILS("There is not enough space. The image needs 8 KB, and 7 KB are free", check_error(rc, &error));
	TEST_ASSERT_LESS_THAN_size_t(tar.size - 2048 - 1024, position);
	TEST_ASSERT_EQUAL_INT(0, count_files(dir));

	free_space = 8192;
	ASSERT_WORKS(load(4096));
}

/* Several images have the same layer, and one has it twice. It is only once in the file, as ocre save writes it. */

static void test_same_layer(void)
{
	static const char *const names[] = {"a:1", "b:1", "c:1"};

	for (int compressed = 0; compressed < 3; compressed++) {
		struct bytes entries = {0};
		struct bytes base = make_layer("hello.wasm");
		struct bytes other = make_layer("other");
		struct bytes base_gzip = make_gzip(&base, 0);
		struct bytes other_gzip = make_gzip(&other, 0);
		const struct bytes *const layers[][2] = {{&base}, {&other, &base}, {&base, &base}};
		const struct bytes *const gzip[][2] = {
			{&base_gzip}, {&other_gzip, &base_gzip}, {&base_gzip, &base_gzip}};
		char hex[65];

		add_part(&tar, compressed ? base_gzip.data : base.data, compressed ? base_gzip.size : base.size, hex);
		add_part(&tar, compressed ? other_gzip.data : other.data, compressed ? other_gzip.size : other.size,
			 hex);

		for (int i = 0; i < 3; i++) {
			add_image_documents(&tar, &entries, names[i], layers[i], compressed ? gzip[i] : NULL,
					    i ? 2 : 1);
		}

		end_images(&tar, &entries);
		options.keep_compressed = compressed == 2;
		ASSERT_WORKS(load(4096));
		TEST_ASSERT_EQUAL_STRING("a:1 b:1 c:1 ", loaded);

		for (int i = 0; i < 3; i++) {
			check_stored(names[i], false, "\0asm\1\0\0\0");
		}

		/* The names, three files of each image, and the layers */

		TEST_ASSERT_EQUAL_INT(1 + 9 + (compressed == 2 ? 4 : 2), count_files(dir));
		bytes_free(&base);
		bytes_free(&other);
		bytes_free(&base_gzip);
		bytes_free(&other_gzip);
		tearDown();
		setUp();
	}
}

static void run(const char *format, const char *file)
{
	char command[512];

	snprintf(command, sizeof(command), format, dir, file);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, system(command), command);
}

/* Something is wrong with the image that is here. The same file repairs it. */

static void test_repair(void)
{
	static const char *const damages[] = {"rm %s/layers/%s", "echo x >> %s/layers/%s",
					      "for f in %s/sha256-*/info; do echo x > $f; done # %s",
					      "rm %s/layers/*.gz # %s"};

	tar = read_archive("podman-gzip.tar.gz");
	options.keep_compressed = true;
	ASSERT_WORKS(load(4096));
	check_stored(NAME, false, "\0asm\1\0\0\0");

	const int files = count_files(dir);
	char layer[65];

	snprintf(layer, sizeof(layer), "%s", info.layers[0]);

	for (size_t i = 0; i < sizeof(damages) / sizeof(damages[0]); i++) {
		run(damages[i], layer);
		ASSERT_WORKS(load(4096));
		check_stored(NAME, false, "\0asm\1\0\0\0");
		TEST_ASSERT_EQUAL_INT_MESSAGE(files, count_files(dir), damages[i]);
	}

	/* Another image has the same layer, and a byte of it has changed. The image that needs it has to be new,
	 * because nobody reads all the layers only to find out that everything is right.
	 */

	run("rm -r %s/sha256-* # %s", "");
	run("printf x | dd of=%s/layers/%s conv=notrunc 2> /dev/null", layer);
	ASSERT_WORKS(load(4096));
	check_stored(NAME, false, "\0asm\1\0\0\0");
}

/* The image was here at the start of the file, so its parts are left out. At the end it is gone. */

static void test_removed_meanwhile(void)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	struct ocre_error error = {0};

	tar = read_archive("ocre-image.tar.gz");
	ASSERT_WORKS(load(4096));
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_names_find(dir, NAME, digest));

	struct ocre_oci_load *again = ocre_oci_load_create(&options, &error);

	TEST_ASSERT_NOT_NULL(again);
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_load_write(again, tar.data, tar.size, &error));
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_remove(dir, digest, NULL));

	const int rc = ocre_oci_load_finish(again, &error);

	ocre_oci_load_destroy(again);
	ASSERT_FAILS("Somebody has removed the image in the meantime. Load it again", check_error(rc, &error));
	ASSERT_WORKS(load(4096));
	check_stored(NAME, false, "\0asm\1\0\0\0");
}

/* The settings can have secrets, and other users could read them before they are stored */

static void test_private(void)
{
	struct ocre_oci_load *load = ocre_oci_load_create(&options, NULL);
	char path[128];
	struct stat st;

	TEST_ASSERT_NOT_NULL(load);
	snprintf(path, sizeof(path), "%s/.load-0", dir);
	TEST_ASSERT_EQUAL_INT(0, stat(path, &st));
	TEST_ASSERT_EQUAL_HEX(0700, st.st_mode & 0777);
	ocre_oci_load_destroy(load);
}

/* A byte is wrong somewhere: either it is in something that nobody needs, or there is no image */

static void test_damaged(void)
{
	int refused = 0;

	tar = read_archive("docker.tar.gz");

	for (size_t i = 0; i < tar.size; i += 97) {
		tar.data[i] ^= 1;
		loaded[0] = '\0';

		if (load(4096)) {
			TEST_ASSERT_EQUAL_INT(0, count_files(dir));
			refused++;
		} else {
			check_stored(NAME, false, "\0asm\1\0\0\0");
			check_settings();
		}

		tar.data[i] ^= 1;
		TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(dir));
		TEST_ASSERT_EQUAL_INT(0, mkdir(dir, 0755));
	}

	TEST_ASSERT_GREATER_THAN_INT(10, refused);
}

/* There is already an image, and the disk is full at each write once. The old image does not change. */

static void test_no_space(void)
{
	int n = 1;

	tar = read_archive("ocre-image.tar.gz");
	options.name = "old";
	ASSERT_WORKS(load(4096));
	bytes_free(&tar);

	const int files = count_files(dir);

	tar = read_archive("podman-gzip.tar.gz");
	options.name = NULL;
	options.keep_compressed = true;

	for (;; n++) {
		fail_write = n;
		write_failed = false;

		const int rc = load(4096);

		if (!write_failed) {
			TEST_ASSERT_EQUAL_INT(0, rc);
			break;
		}

		TEST_ASSERT_EQUAL_INT(-1, rc);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error_text, "No space left on device"), error_text);
		check_stored("old:latest", false, "\0asm\1\0\0\0");

		/* Nothing is left, also if the last write failed, which is the one of the name */

		TEST_ASSERT_EQUAL_INT(files, count_files(dir));
	}

	TEST_ASSERT_GREATER_THAN_INT(8, n);
	check_stored("old:latest", false, "\0asm\1\0\0\0");
	check_stored(NAME, false, "\0asm\1\0\0\0");
}

static void test_two_at_once(void)
{
	struct ocre_oci_load *loads[2];

	tar = read_archive("docker.tar.gz");

	for (int i = 0; i < 2; i++) {
		loads[i] = ocre_oci_load_create(&options, NULL);
		TEST_ASSERT_NOT_NULL(loads[i]);
	}

	/* The pieces arrive in turn */

	for (size_t done = 0; done < tar.size; done += 100) {
		const size_t size = tar.size - done < 100 ? tar.size - done : 100;

		TEST_ASSERT_EQUAL_INT(0, ocre_oci_load_write(loads[0], tar.data + done, size, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_oci_load_write(loads[1], tar.data + done, size, NULL));
	}

	/* The first one that ends does not take anything from the other one */

	for (int i = 0; i < 2; i++) {
		loaded[0] = '\0';
		TEST_ASSERT_EQUAL_INT(0, ocre_oci_load_finish(loads[i], NULL));
		TEST_ASSERT_EQUAL_STRING(NAME " ", loaded);
		ocre_oci_load_destroy(loads[i]);
	}

	check_stored(NAME, false, "\0asm\1\0\0\0");
}

static void test_reserve(void)
{
	tar = read_archive("docker.tar.gz");
	TEST_ASSERT_EQUAL_INT(0, load(tar.size));

	const uint64_t needed = reserved;

	/* The largest part does not fit anymore */

	TEST_ASSERT_GREATER_THAN_UINT64(512, needed);
	TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(dir));
	TEST_ASSERT_EQUAL_INT(0, mkdir(dir, 0755));
	max_reserved = 512;
	loaded[0] = '\0';
	ASSERT_FAILS("The image cannot be stored: No space left on device", load(tar.size));
	TEST_ASSERT_EQUAL_STRING("", loaded);
}

static void test_no_memory_for_program(void)
{
	/* The program has 8 bytes, and one more is needed */

	static const char text[] = "The program has 1 KB, and no free block of memory is large enough";

	tar = read_archive("docker.tar.gz");
	options.warning = set_warning;

	/* The second time, the image is already here */

	for (int i = 0; i < 2; i++) {
		free_memory = 8;
		TEST_ASSERT_EQUAL_INT(0, load(tar.size));
		TEST_ASSERT_EQUAL_STRING(text, warning);
		TEST_ASSERT_EQUAL_STRING(NAME " ", loaded);
		warning[0] = '\0';
		loaded[0] = '\0';
		free_memory = 9;
		TEST_ASSERT_EQUAL_INT(0, load(tar.size));
		TEST_ASSERT_EQUAL_STRING("", warning);
		TEST_ASSERT_EQUAL_STRING(NAME " ", loaded);
		loaded[0] = '\0';
	}

	check_stored(NAME, false, "\0asm\1\0\0\0");
}

static void test_no_memory(void)
{
	bool failed = true;
	int n;

	tar = read_archive("docker.tar.gz");

	for (n = 1; failed; n++) {
		struct ocre_error error = {0};

		loaded[0] = '\0';
		fail_alloc_start(n);

		struct ocre_oci_load *load = ocre_oci_load_create(&options, &error);
		int rc = load ? ocre_oci_load_write(load, tar.data, tar.size, &error) : -1;

		rc = rc ? rc : ocre_oci_load_finish(load, &error);
		failed = fail_alloc_stop();
		ocre_oci_load_destroy(load);
		check_error(rc, &error);

		if (rc) {
			TEST_ASSERT_TRUE(failed);
		} else {
			check_stored(NAME, false, "\0asm\1\0\0\0");
			check_settings();
		}

		TEST_ASSERT_EQUAL_INT(0, ocre_util_rm_rf(dir));
		TEST_ASSERT_EQUAL_INT(0, mkdir(dir, 0755));
	}

	TEST_ASSERT_GREATER_THAN_INT(50, n);
}

static void write_stored(const char *name, const char *text)
{
	char path[512];

	snprintf(path, sizeof(path), "%s/%s", dir, name);

	FILE *file = fopen(path, "w");

	TEST_ASSERT_NOT_NULL_MESSAGE(file, path);
	fputs(text, file);
	fclose(file);
}

static void make_stored_dir(const char *name)
{
	char path[512];

	snprintf(path, sizeof(path), "%s/%s", dir, name);
	TEST_ASSERT_EQUAL_INT(0, mkdir(path, 0755));
}

/* What a loss of the power can leave */

static void test_clean(void)
{
	tar = read_archive("ocre-image.tar.gz");
	ASSERT_WORKS(load(4096));

	const int files = count_files(dir);

	make_stored_dir("sha256-" HEX_1);
	write_stored("sha256-" HEX_1 "/manifest", "{}");
	write_stored("layers/" HEX_1, "x");
	write_stored("layers/" HEX_1 ".gz", "x");
	TEST_ASSERT_EQUAL_INT(files + 3, count_files(dir));
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_clean(dir, false));
	TEST_ASSERT_EQUAL_INT(files, count_files(dir));

	/* Somebody could be loading an image now. What is not ours stays. */

	make_stored_dir(".load-1234567");
	write_stored(".load-1234567/x", "x");
	write_stored(".names", "x");
	write_stored("old.wasm", "x");
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_clean(dir, false));

	char path[512];

	snprintf(path, sizeof(path), "%s/.load-1234567/x", dir);
	TEST_ASSERT_EQUAL_INT(0, access(path, F_OK));
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_clean(dir, true));
	TEST_ASSERT_EQUAL_INT(files + 1, count_files(dir));
	check_stored(NAME, false, "\0asm\1\0\0\0");
}

/* An image that cannot be read could need any layer */

static void test_clean_damaged(void)
{
	make_stored_dir("layers");
	make_stored_dir("sha256-" HEX_1);
	write_stored("sha256-" HEX_1 "/info", "damaged");
	write_stored("layers/" HEX_1, "x");
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_clean(dir, true));
	TEST_ASSERT_EQUAL_INT(2, count_files(dir));
}

static void test_clean_empty(void)
{
	TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_clean(dir, true));
	TEST_ASSERT_EQUAL_INT(-1, ocre_oci_store_clean("/tmp/ocre-load-nothing", true));
	TEST_ASSERT_EQUAL_INT(ENOENT, errno);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_programs);
	RUN_TEST(test_other_platform);
	RUN_TEST(test_several_formats);
	RUN_TEST(test_compiled_format);
	RUN_TEST(test_no_platform);
	RUN_TEST(test_only_needed_parts);
	RUN_TEST(test_early_parts);
	RUN_TEST(test_free_space);
	RUN_TEST(test_program_of_another_engine);
	RUN_TEST(test_huge_file);
	RUN_TEST(test_artifact);
	RUN_TEST(test_zstd);
	RUN_TEST(test_signature);
	RUN_TEST(test_several_signatures);
	RUN_TEST(test_too_many_signatures);
	RUN_TEST(test_later_signature);
	RUN_TEST(test_signature_without_memory);
	RUN_TEST(test_wrong_key);
	RUN_TEST(test_keys_that_are_not_required);
	RUN_TEST(test_share);
	RUN_TEST(test_name);
	RUN_TEST(test_file_without_name);
	RUN_TEST(test_several_images);
	RUN_TEST(test_wrong_document);
	RUN_TEST(test_not_an_image);
	RUN_TEST(test_paths);
	RUN_TEST(test_not_complete);
	RUN_TEST(test_no_program);
	RUN_TEST(test_missing_layer);
	RUN_TEST(test_damaged);
	RUN_TEST(test_no_space);
	RUN_TEST(test_two_at_once);
	RUN_TEST(test_same_layer);
	RUN_TEST(test_repair);
	RUN_TEST(test_removed_meanwhile);
	RUN_TEST(test_private);
	RUN_TEST(test_reserve);
	RUN_TEST(test_no_memory_for_program);
	RUN_TEST(test_no_memory);
	RUN_TEST(test_clean);
	RUN_TEST(test_clean_damaged);
	RUN_TEST(test_clean_empty);
	return UNITY_END();
}
