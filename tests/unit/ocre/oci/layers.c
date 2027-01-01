/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The layers of an image: tar, gzip, and the digests. Everything here comes in pieces, and most of it is damaged. */

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <unity.h>

#include <ocre/platform/sha256.h>

#include "oci/layer.h"

#include "fail_alloc.h"
#include "oci_fixture.h"

static struct layer_test test;
static struct ocre_oci_files files;
static struct bytes tar;
static struct bytes gzip;

/* Which call to a function for the hash fails. 0 is none of them. */

static int fail_hash;

struct ocre_platform_sha256 *__real_ocre_platform_sha256_create(void);
int __real_ocre_platform_sha256_update(struct ocre_platform_sha256 *hash, const void *data, size_t size);
int __real_ocre_platform_sha256_finish(struct ocre_platform_sha256 *hash, uint8_t *result);

static bool should_hash_fail(void)
{
	return fail_hash && !--fail_hash;
}

struct ocre_platform_sha256 *__wrap_ocre_platform_sha256_create(void)
{
	return should_hash_fail() ? NULL : __real_ocre_platform_sha256_create();
}

int __wrap_ocre_platform_sha256_update(struct ocre_platform_sha256 *hash, const void *data, size_t size)
{
	return should_hash_fail() ? -1 : __real_ocre_platform_sha256_update(hash, data, size);
}

int __wrap_ocre_platform_sha256_finish(struct ocre_platform_sha256 *hash, uint8_t *result)
{
	return should_hash_fail() ? -1 : __real_ocre_platform_sha256_finish(hash, result);
}

void setUp(void)
{
	test = (struct layer_test){.media = OCRE_OCI_MEDIA_TAR};
	fail_hash = 0;
}

void tearDown(void)
{
	fail_alloc_stop();
	ocre_oci_files_free(&files);
	bytes_free(&test.tar);
	bytes_free(&tar);
	bytes_free(&gzip);
}

static int read_again(const struct bytes *input)
{
	ocre_oci_files_free(&files);

	return read_layer(&test, input, &files);
}

/* A layer that has all the kinds of entries which are valid */

static void make_tar(void)
{
	tar_add_record(&tar, 'g', "comment", "nobody reads this");
	tar_add(&tar, '5', "web/", "");
	tar_add(&tar, '0', "hello.wasm", "0123456789");
	tar_add(&tar, '0', "empty", "");
	tar_add_record(&tar, 'x', "path", "web/index.html");
	tar_add(&tar, '0', "other", "<html>");
	tar_add_link(&tar, '2', "web/link", "index.html");
	tar_add_link(&tar, '1', "web/same", "hello.wasm");
	tar_add(&tar, 'L', "././@LongLink", "a/name/from/gnu");
	tar_add(&tar, 'K', "././@LongLink", "a/target/from/gnu");
	tar_add_link(&tar, '2', "short", "short");
	tar_end(&tar);
}

static void check_content(const char *path, const char *content)
{
	const struct ocre_oci_file *file = ocre_oci_files_find(&files, path);

	TEST_ASSERT_NOT_NULL_MESSAGE(file, path);
	TEST_ASSERT_EQUAL_UINT64(strlen(content), file->size);
	TEST_ASSERT_LESS_OR_EQUAL_UINT64(test.tar.size, file->offset + file->size);

	if (file->size) {
		TEST_ASSERT_EQUAL_MEMORY(content, test.tar.data + file->offset, file->size);
	}
}

static void check_tar(void)
{
	TEST_ASSERT_EQUAL_size_t(tar.size, test.tar.size);
	TEST_ASSERT_EQUAL_MEMORY(tar.data, test.tar.data, tar.size);
	TEST_ASSERT_EQUAL_size_t(7, files.count);
	check_content("hello.wasm", "0123456789");
	check_content("empty", "");
	check_content("web/index.html", "<html>");
	check_content("web/link", "<html>");
	check_content("web/same", "0123456789");

	const struct ocre_oci_file *link = &files.files[6];

	TEST_ASSERT_EQUAL_STRING("a/name/from/gnu", link->path);
	TEST_ASSERT_EQUAL_STRING("a/target/from/gnu", link->link);
}

/* A piece can end at every place */

static void test_tar_pieces(void)
{
	make_tar();

	for (test.piece = 1; test.piece <= 1100; test.piece++) {
		ASSERT_WORKS(read_again(&tar));
		check_tar();
	}

	test.piece = 0;
	ASSERT_WORKS(read_again(&tar));
	check_tar();
}

/* Without a second empty block at the end, without any, and with more after them */

static void test_tar_end(void)
{
	make_tar();
	tar.size -= 512;
	ASSERT_WORKS(read_again(&tar));
	check_tar();
	tar.size -= 512;
	ASSERT_WORKS(read_again(&tar));
	check_tar();
	tar_end(&tar);
	bytes_add_text(&tar, "Nobody reads this");
	ASSERT_WORKS(read_again(&tar));
	check_tar();
	bytes_free(&tar);

	/* An empty layer, which some tools make for each line of a Containerfile */

	tar_end(&tar);
	ASSERT_WORKS(read_again(&tar));
	TEST_ASSERT_EQUAL_size_t(0, files.count);
}

/* It ends in the middle of an entry, at every place */

static void test_tar_incomplete(void)
{
	tar_add_record(&tar, 'x', "path", "name");
	tar_add(&tar, '0', "a", "content");

	const size_t size = tar.size;

	for (tar.size = 1; tar.size < size; tar.size++) {
		if (tar.size == 1024) {
			continue;
		}

		ASSERT_FAILS("layer 1: the tar file is not complete", read_again(&tar));
	}

	ASSERT_WORKS(read_again(&tar));
	check_content("name", "content");
}

static void test_names(void)
{
	char path[256];

	/* The longest one without an extension: 155 and 100 characters, without a zero at the end of a field */

	memset(path, 'p', 155);
	path[155] = '/';
	memset(path + 156, 'n', 100);

	uint8_t *header = tar_header(&tar, '0', "", 0, "");

	memset(header, 'n', 100);
	memset(header + 345, 'p', 155);
	tar_checksum(header);
	header = tar_header(&tar, '2', "link", 0, "");
	memset(header + 157, 't', 100);
	tar_checksum(header);

	/* In the format of GNU, these bytes are something else */

	header = tar_header(&tar, '0', "gnu", 0, "");
	memcpy(header + 257, "ustar  ", 8);
	memset(header + 345, '1', 12);
	tar_checksum(header);

	/* The oldest format has no type */

	header = tar_header(&tar, '\0', "old/", 0, "");
	memset(header + 257, 0, 8);
	tar_checksum(header);
	header = tar_header(&tar, '\0', "old/file", 0, "");
	memset(header + 257, 0, 8);
	tar_checksum(header);
	tar_end(&tar);

	ASSERT_WORKS(read_again(&tar));
	TEST_ASSERT_EQUAL_size_t(5, files.count);
	TEST_ASSERT_EQUAL_size_t(256, strlen(files.files[0].path));
	TEST_ASSERT_EQUAL_MEMORY(path, files.files[0].path, 256);
	TEST_ASSERT_EQUAL_size_t(100, strlen(files.files[1].link));
	TEST_ASSERT_EQUAL_STRING("gnu", files.files[2].path);
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_DIRECTORY, files.files[3].type);
	TEST_ASSERT_EQUAL_INT(OCRE_OCI_FILE, files.files[4].type);
}

/* An extension is only for the next file. A second one replaces the first, and an empty value takes it back. */

static void test_extensions(void)
{
	tar_add_record(&tar, 'x', "path", "one");
	tar_add_record(&tar, 'x', "path", "two");
	tar_add(&tar, '0', "a", "a");
	tar_add(&tar, '0', "b", "b");
	tar_add_record(&tar, 'x', "path", "three");
	tar_add_record(&tar, 'x', "path", "");
	tar_add(&tar, '0', "c", "c");

	/* The size of the extension is the right one, and not the one of the header */

	tar_add_record(&tar, 'x', "size", "4");
	tar_header(&tar, '0', "d", 0, "");
	tar_content(&tar, "dddd", 4);
	tar_add_record(&tar, 'x', "linkpath", "target");
	tar_add_link(&tar, '2', "e", "x");
	tar_add(&tar, 'x', "extension", "13 mtime=1.5\n19 uname=a\nb=c\nd=e\n");
	tar_add(&tar, '7', "f", "f");
	tar_end(&tar);

	ASSERT_WORKS(read_again(&tar));
	TEST_ASSERT_EQUAL_size_t(6, files.count);
	check_content("two", "a");
	check_content("b", "b");
	check_content("c", "c");
	check_content("d", "dddd");
	TEST_ASSERT_EQUAL_STRING("target", files.files[4].link);
	check_content("f", "f");
}

static void test_wrong_extensions(void)
{
	static const struct {
		char type;
		const char *content;
		const char *message;
	} cases[] = {
		{'x', "path=a\n", "it has an extension that is damaged"},
		{'x', "10path=a\n", "it has an extension that is damaged"},
		{'x', "10 path=ab", "it has an extension that is damaged"},
		{'x', "10 path=ab\n", "it has an extension that is damaged"},
		{'x', "9 path=ab\n", "it has an extension that is damaged"},
		{'x', "99999999999999999999999 path=a\n", "it has an extension that is damaged"},
		{'x', "0 \n", "it has an extension that is damaged"},
		{'x', "2 \n", "it has an extension that is damaged"},
		{'x', "3 \n", "it has an extension that is damaged"},
		{'x', "7 path\n", "it has an extension that is damaged"},
		{'x', "11 size=ab\n", "the size of a file is not a number"},
		{'x', "11 size=-1\n", "the size of a file is not a number"},
		{'x', "28 size=9223372036854775808\n", "the size of a file is not a number"},
		{'x', "39 size=999999999999999999999999999999\n", "the size of a file is not a number"},
		{'x', "22 GNU.sparse.major=1\n", "it has a sparse file"},
		{'g', "10 path=a\n", "all its files have the same name or size"},
		{'g', "14 linkpath=a\n", "all its files have the same name or size"},
		{'g', "10 size=1\n", "all its files have the same name or size"},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		bytes_free(&tar);
		tar_add(&tar, cases[i].type, "extension", cases[i].content);
		tar_add(&tar, '0', "a", "a");
		TEST_ASSERT_EQUAL_INT_MESSAGE(-1, read_again(&tar), cases[i].content);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error_text, cases[i].message), error_text);
	}

	/* A zero in a name */

	bytes_free(&tar);
	tar_header(&tar, 'x', "extension", 12, "");
	tar_content(&tar, "12 path=a\0b\n", 12);
	tar_add(&tar, '0', "a", "a");
	ASSERT_FAILS("a path has a zero in it", read_again(&tar));
}

/* The longest name, a longer one, and the largest extension */

static void test_extension_limits(void)
{
	char text[OCRE_OCI_MAX_PATH_SIZE + 2];

	memset(text, 'a', sizeof(text));
	text[OCRE_OCI_MAX_PATH_SIZE] = '\0';
	tar_add_record(&tar, 'x', "path", text);
	tar_add(&tar, 'K', "long", text);
	tar_add_link(&tar, '2', "a", "b");
	ASSERT_WORKS(read_again(&tar));
	TEST_ASSERT_EQUAL_STRING(text, files.files[0].path);
	TEST_ASSERT_EQUAL_STRING(text, files.files[0].link);

	text[OCRE_OCI_MAX_PATH_SIZE] = 'a';
	text[OCRE_OCI_MAX_PATH_SIZE + 1] = '\0';

	for (int i = 0; i < 2; i++) {
		bytes_free(&tar);

		if (i) {
			tar_add(&tar, 'L', "long", text);
		} else {
			tar_add_record(&tar, 'x', "path", text);
		}

		ASSERT_FAILS("a path is too long", read_again(&tar));
	}

	for (int size = 16 * 1024; size <= 16 * 1024 + 1; size++) {
		bytes_free(&tar);
		tar_header(&tar, 'x', "extension", size, "");
		bytes_add(&tar, NULL, size);
		ASSERT_FAILS(size == 16 * 1024 ? "damaged" : "it has an extension that is too large", read_again(&tar));
	}

	/* Refused before anything is allocated for it */

	bytes_free(&tar);
	tar_header(&tar, 'L', "extension", 077777777777, "");
	ASSERT_FAILS("it has an extension that is too large", read_again(&tar));
}

static void test_wrong_headers(void)
{
	static const struct {
		size_t offset;
		const char *bytes;
		size_t size;
		const char *message; /* NULL if it is valid */
	} cases[] = {
		{124, "00000000008 ", 12, "the size of a file is not a number"},
		{124, "-0000000001 ", 12, "the size of a file is not a number"},
		{124, "0000001 1   ", 12, "the size of a file is not a number"},
		{124, "         0 \0", 12, NULL},
		{124, "\0\0\0\0\0\0\0\0\0\0\0\0", 12, NULL},
		{124, "\x80\0\0\0\0\0\0\0\0\0\0\0", 12, NULL},
		{124, "\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff", 12, "the size of a file is not a number"},
		{124, "\x80\0\0\1\0\0\0\0\0\0\0\0", 12, "the size of a file is not a number"},
		{124, "\x80\0\0\0\x80\0\0\0\0\0\0\0", 12, "the size of a file is not a number"},
		{124, "\x80\0\0\0\x7f\xff\xff\xff\xff\xff\xff\xff", 12, "layer 1 is larger than"},
		{156, "3", 1, "The image has the device or named pipe '/a', which is not possible in Ocre"},
		{156, "4", 1, "device or named pipe"},
		{156, "6", 1, "device or named pipe"},
		{156, "S", 1, "it has a sparse file, or something else"},
		{156, "M", 1, "it has a sparse file, or something else"},
		{156, "V", 1, "it has a sparse file, or something else"},
	};

	test.max_size = 1 << 20;

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		bytes_free(&tar);

		uint8_t *header = tar_header(&tar, '0', "a", 0, "");

		memcpy(header + cases[i].offset, cases[i].bytes, cases[i].size);
		tar_checksum(header);

		if (cases[i].message) {
			ASSERT_FAILS(cases[i].message, read_again(&tar));
		} else {
			ASSERT_WORKS(read_again(&tar));
		}
	}

	/* The checksum is wrong, or is not a number */

	bytes_free(&tar);
	tar_header(&tar, '0', "a", 0, "")[500] = 1;
	ASSERT_FAILS("it is not a tar file, or it is damaged", read_again(&tar));
	bytes_free(&tar);
	tar_header(&tar, '0', "a", 0, "")[148] = 'x';
	ASSERT_FAILS("it is not a tar file, or it is damaged", read_again(&tar));
	bytes_free(&tar);
	tar_header(&tar, '0', "a", 0, "");
	bytes_add(&tar, NULL, 512);
	tar_header(&tar, '0', "b", 0, "");
	ASSERT_FAILS("it has an empty block between its files", read_again(&tar));
}

/* The other entries have no content, whatever their size says */

static void test_size_of_links(void)
{
	tar_add(&tar, '0', "a", "content");
	tar_header(&tar, '1', "b", 7, "a");
	tar_header(&tar, '2', "c", 7, "a");
	tar_header(&tar, '5', "d", 7, "");
	tar_add(&tar, '0', "e", "last");
	ASSERT_WORKS(read_again(&tar));
	TEST_ASSERT_EQUAL_size_t(5, files.count);
	check_content("b", "content");
	check_content("c", "content");
	check_content("e", "last");
}

static void test_files_error(void)
{
	tar_add(&tar, '0', "../a", "");
	ASSERT_FAILS("a file has '..' in its path", read_again(&tar));
}

/* The second layer has its own number, in the table and in the message */

static void test_index(void)
{
	tar_add(&tar, '0', "a", "a");
	test.index = 1;
	ASSERT_WORKS(read_again(&tar));
	TEST_ASSERT_EQUAL_UINT(1, files.files[0].layer);
	tar.size--;
	ASSERT_FAILS("The image is not valid: layer 2: the tar file is not complete", read_again(&tar));
}

static void test_digest_and_size(void)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE] = {1};

	make_tar();
	test.digest = digest;
	ASSERT_FAILS("layer 1: its content has another digest", read_again(&tar));
	test.digest = NULL;
	test.diff_id = digest;
	ASSERT_FAILS("layer 1: its content has another digest", read_again(&tar));
	test.diff_id = NULL;
	test.size = tar.size + 1;
	ASSERT_FAILS("layer 1: it is smaller than the manifest says", read_again(&tar));
	test.size = tar.size - 1;
	ASSERT_FAILS("layer 1: it is larger than the manifest says", read_again(&tar));
	test.size = 1;
	test.piece = 512;
	ASSERT_FAILS("layer 1: it is larger than the manifest says", read_again(&tar));
	test.size = 0;
	test.max_size = tar.size;
	ASSERT_WORKS(read_again(&tar));
	test.max_size--;
	ASSERT_FAILS("layer 1 is larger than", read_again(&tar));

	/* A file that is too large is refused at its header, and not when its content is there */

	bytes_free(&tar);
	tar_header(&tar, '0', "a", 1 << 30, "");
	ASSERT_FAILS("layer 1 is larger than", read_again(&tar));
	TEST_ASSERT_EQUAL_size_t(0, files.count);
}

/* A program is only stored */

static void test_wasm(void)
{
	bytes_add(&tar, "\0asm\1\0\0\0", 8);
	test.media = OCRE_OCI_MEDIA_WASM;

	for (test.piece = 0; test.piece < 8; test.piece++) {
		ASSERT_WORKS(read_layer(&test, &tar, NULL));
		TEST_ASSERT_EQUAL_size_t(8, test.tar.size);
	}

	test.max_size = 7;
	ASSERT_FAILS("layer 1 is larger than 7 bytes", read_layer(&test, &tar, NULL));
}

/* All the parts of the header are optional */

static void test_gzip(void)
{
	make_tar();
	test.media = OCRE_OCI_MEDIA_TAR_GZIP;
	test.plain = &tar;

	for (int flags = 0; flags < 32; flags++) {
		bytes_free(&gzip);
		gzip = make_gzip(&tar, (uint8_t)flags);

		for (test.piece = 0; test.piece <= 24; test.piece++) {
			ASSERT_WORKS(read_again(&gzip));
			check_tar();
		}
	}
}

/* An extra part that is empty */

static void test_gzip_empty_extra(void)
{
	make_tar();
	test.media = OCRE_OCI_MEDIA_TAR_GZIP;
	test.plain = &tar;
	gzip = make_gzip(&tar, 4);
	gzip.data[10] = 0;
	memmove(gzip.data + 12, gzip.data + 15, gzip.size - 15);
	gzip.size -= 3;
	ASSERT_WORKS(read_again(&gzip));
	check_tar();
}

/* What a real program compresses, with each size of the pieces. The assertions of the library are active. */

static void test_gzip_pieces(void)
{
	gzip = read_data("buildx.tar.gz");
	test.media = OCRE_OCI_MEDIA_TAR_GZIP;

	/* The first time only tells the content */

	ASSERT_FAILS("another digest", read_again(&gzip));
	tar = test.tar;
	test.tar = (struct bytes){0};
	test.plain = &tar;

	for (test.piece = 1; test.piece <= gzip.size; test.piece++) {
		ASSERT_WORKS(read_again(&gzip));
		TEST_ASSERT_EQUAL_size_t(tar.size, test.tar.size);
		TEST_ASSERT_EQUAL_MEMORY(tar.data, test.tar.data, tar.size);
	}
}

/* Several gzip files one after the other are one, as pigz and estargz write them */

static void test_gzip_members(void)
{
	make_tar();

	struct bytes first = {.data = tar.data, .size = 1000};
	struct bytes second = {.data = tar.data + 1000, .size = tar.size - 1000};
	struct bytes empty = {0};
	struct bytes parts[] = {make_gzip(&first, 8), make_gzip(&empty, 0), make_gzip(&second, 0)};

	for (int i = 0; i < 3; i++) {
		bytes_add(&gzip, parts[i].data, parts[i].size);
		bytes_free(&parts[i]);
	}

	test.media = OCRE_OCI_MEDIA_TAR_GZIP;
	test.plain = &tar;

	for (test.piece = 0; test.piece < 20; test.piece++) {
		ASSERT_WORKS(read_again(&gzip));
		check_tar();
	}

	bytes_add_text(&gzip, "\x1f");
	ASSERT_FAILS("the gzip file is not complete", read_again(&gzip));
	gzip.data[gzip.size - 1] = 0;
	ASSERT_FAILS("it is not a gzip file, or it is damaged", read_again(&gzip));
}

static void test_wrong_gzip(void)
{
	static const struct {
		size_t offset;
		uint8_t byte;
	} cases[] = {{0, 0x1e}, {1, 0x8c}, {2, 7}, {3, 0x20}, {3, 0x80}, {10, 7}, {11, 0xff}};

	tar_add(&tar, '0', "a", "a");
	gzip = make_gzip(&tar, 0);
	test.media = OCRE_OCI_MEDIA_TAR_GZIP;
	test.plain = &tar;
	ASSERT_WORKS(read_again(&gzip));

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const uint8_t old = gzip.data[cases[i].offset];

		gzip.data[cases[i].offset] = cases[i].byte;
		ASSERT_FAILS("layer 1: it is not a gzip file, or it is damaged", read_again(&gzip));
		gzip.data[cases[i].offset] = old;
	}

	while (--gzip.size) {
		ASSERT_FAILS("layer 1: the gzip file is not complete", read_again(&gzip));
	}

	/* A plain tar file with the wrong type, and the other way around */

	ASSERT_FAILS("it is not a gzip file, or it is damaged", read_again(&tar));
	bytes_free(&gzip);
	gzip = make_gzip(&tar, 0);
	test.media = OCRE_OCI_MEDIA_TAR;
	bytes_add(&gzip, NULL, 1024);
	ASSERT_FAILS("it is not a tar file, or it is damaged", read_again(&gzip));
}

static void set_bits(uint8_t *data, size_t *bit, unsigned int value, int count)
{
	for (int i = 0; i < count; i++, (*bit)++) {
		data[*bit / 8] |= ((value >> i) & 1) << (*bit % 8);
	}
}

/* 13 bits become 258 bytes: a file of 800 bytes unpacks to 129 KB. A board has the memory for this. */

static void test_gzip_bomb(void)
{
	const int codes = 500; /* Each one is 258 bytes */
	size_t bit = 80;

	/* All of the memory at once, because the address sanitizer also keeps what was freed */

	bytes_add(&gzip, "\x1f\x8b\x08\0\0\0\0\0\0\xff", 10);
	bytes_add(&gzip, NULL, (3 + 8 + codes * 13 + 7 + 7) / 8 + 8);

	/* The last block, with the codes that are always the same. The first byte is a letter, and then it is repeated.
	 */

	set_bits(gzip.data, &bit, 3, 3);
	set_bits(gzip.data, &bit, 0x89, 8);

	for (int i = 0; i < codes; i++) {
		set_bits(gzip.data, &bit, 0xa3, 8);
		set_bits(gzip.data, &bit, 0, 5);
	}

	test.max_size = 1 << 16;

	/* As a tar file, it stops at the first header already. Empty blocks reach the limit. */

	test.media = OCRE_OCI_MEDIA_TAR_GZIP;
	ASSERT_FAILS("it is not a tar file, or it is damaged", read_again(&gzip));
	gzip.data[10] = 0x63;
	gzip.data[11] &= 0xf8;
	ASSERT_FAILS("The image is not valid: layer 1 is larger than 65536 bytes", read_again(&gzip));
	TEST_ASSERT_LESS_OR_EQUAL_size_t(1 << 16, test.tar.size);
	TEST_ASSERT_GREATER_THAN_size_t((1 << 16) - 32768, test.tar.size);
}

/* It points to data before the start of the file. Nothing of the memory comes out. */

static void test_gzip_before_start(void)
{
	size_t bit = 80;

	bytes_add(&gzip, "\x1f\x8b\x08\0\0\0\0\0\0\xff", 10);
	bytes_add(&gzip, NULL, (3 + 8 + 5 + 13 + 7 + 7) / 8 + 8);
	set_bits(gzip.data, &bit, 3, 3);
	set_bits(gzip.data, &bit, 0xa3, 8);
	set_bits(gzip.data, &bit, 0x17, 5);
	set_bits(gzip.data, &bit, 0xfff, 13);
	test.media = OCRE_OCI_MEDIA_TAR_GZIP;
	TEST_ASSERT_EQUAL_INT(-1, read_again(&gzip));

	for (size_t i = 0; i < test.tar.size; i++) {
		TEST_ASSERT_EQUAL_HEX8(0, test.tar.data[i]);
	}
}

static int refuse_data(void *context, const void *data, size_t size)
{
	(void)context;
	(void)data;
	(void)size;

	errno = ENOSPC;

	return -1;
}

static void test_failed_layer(void)
{
	const struct ocre_oci_descriptor descriptor = {.media = OCRE_OCI_MEDIA_TAR, .size = 1024};
	const uint8_t diff_id[OCRE_OCI_DIGEST_SIZE] = {0};
	const struct ocre_oci_layer_options options = {
		.descriptor = &descriptor,
		.diff_id = diff_id,
		.max_size = 1024,
		.files = &files,
		.write = refuse_data,
	};
	struct ocre_error error = {0};
	struct ocre_oci_layer *layer = ocre_oci_layer_create(&options, &error);

	TEST_ASSERT_NOT_NULL(layer);
	ASSERT_FAILS("Layer 1 of the image cannot be stored: No space left on device",
		     check_error(ocre_oci_layer_write(layer, "a", 1, &error), &error));

	/* Nothing more is possible */

	ASSERT_FAILS("it has already failed", check_error(ocre_oci_layer_write(layer, "a", 1, &error), &error));
	ASSERT_FAILS("it has already failed", check_error(ocre_oci_layer_finish(layer, &error), &error));
	ocre_oci_layer_destroy(layer);
	ocre_oci_layer_destroy(NULL);
}

/* Without write, the layer is only checked */

static void test_check_only(void)
{
	struct ocre_oci_descriptor descriptor = {.media = OCRE_OCI_MEDIA_TAR};
	struct ocre_error error = {0};

	tar_add(&tar, '0', "a", "a");
	descriptor.size = tar.size;
	make_digest(tar.data, tar.size, descriptor.digest);

	const struct ocre_oci_layer_options options = {
		.descriptor = &descriptor,
		.diff_id = descriptor.digest,
		.max_size = tar.size,
		.files = &files,
	};
	struct ocre_oci_layer *layer = ocre_oci_layer_create(&options, &error);

	TEST_ASSERT_NOT_NULL(layer);
	ASSERT_WORKS(check_error(ocre_oci_layer_write(layer, tar.data, tar.size, &error), &error));
	ASSERT_WORKS(check_error(ocre_oci_layer_finish(layer, &error), &error));
	ocre_oci_layer_destroy(layer);
}

static void test_hash_fails(void)
{
	static const char *const messages[] = {"There is not enough memory",	  "There is not enough memory",
					       "its digest cannot be calculated", "its digest cannot be calculated",
					       "its digest cannot be calculated", "its digest cannot be calculated"};

	tar_add(&tar, '0', "a", "a");
	gzip = make_gzip(&tar, 0);
	test.media = OCRE_OCI_MEDIA_TAR_GZIP;
	test.plain = &tar;

	/* The fixture itself needs six calls for the two digests */

	for (int i = 0; i < 6; i++) {
		fail_hash = 7 + i;
		ASSERT_FAILS(messages[i], read_again(&gzip));
		TEST_ASSERT_EQUAL_INT(0, fail_hash);
	}

	fail_hash = 13;
	ASSERT_WORKS(read_again(&gzip));
}

/* Every allocation of a layer fails once */

static void test_without_memory(void)
{
	bool failed = true;
	int count = 0;

	tar_add_record(&tar, 'x', "path", "b");
	tar_add(&tar, '0', "a", "a");
	gzip = make_gzip(&tar, 0);

	const struct ocre_oci_descriptor descriptor = {.media = OCRE_OCI_MEDIA_TAR_GZIP, .size = gzip.size};
	const uint8_t diff_id[OCRE_OCI_DIGEST_SIZE] = {0};
	const struct ocre_oci_layer_options options = {
		.descriptor = &descriptor,
		.diff_id = diff_id,
		.max_size = tar.size,
		.files = &files,
	};

	for (int n = 1; failed; n++) {
		struct ocre_error error = {0};

		fail_alloc_start(n);

		struct ocre_oci_layer *layer = ocre_oci_layer_create(&options, &error);
		const int rc = layer ? ocre_oci_layer_write(layer, gzip.data, gzip.size, &error) : -1;

		failed = fail_alloc_stop();
		TEST_ASSERT_EQUAL_INT(failed ? -1 : 0, check_error(rc, &error));
		ocre_oci_layer_destroy(layer);
		ocre_oci_files_free(&files);

		if (failed) {
			TEST_ASSERT_EQUAL_STRING("There is not enough memory", error_text);
			count++;
		}
	}

	TEST_ASSERT_EQUAL_INT(8, count);
}

static void test_program(void)
{
	static const struct {
		const char *head;
		size_t size;
		bool compiled;
		const char *message;
	} cases[] = {
		{"\0asm\1\0\0\0", 8, false, NULL},
		{"\0aot\6\0\0\0", 8, true, NULL},
		{"\0asm\1\0\0\0", 8, true,
		 "'/a.wasm' is WebAssembly, but the image says that it is compiled for a processor"},
		{"\0aot\6\0\0\0", 8, false,
		 "'/a.wasm' is compiled for a processor (AOT), but the image says that it is WebAssembly"},
		{"\0asm\x0d\0\1\0", 8, false,
		 "'/a.wasm' is a component (wasip2). Ocre runs modules: build it for wasip1"},
		{"\0asm\x0d\0\1\0", 8, true,
		 "'/a.wasm' is a component (wasip2). Ocre runs modules: build it for wasip1"},
		{"\x7f"
		 "ELF\2\1\1\0",
		 8, false, "'/a.wasm' is a program for Linux, not WebAssembly"},
		{"\x7f"
		 "ELF",
		 4, true, "'/a.wasm' is a program for Linux, not WebAssembly"},
		{"\0asm\2\0\0\0", 8, false, "'/a.wasm' is not a WebAssembly file"},
		{"\0asm\1\0\0", 7, false, "'/a.wasm' is not a WebAssembly file"},
		{"\0aot\6", 5, true, "'/a.wasm' is not a WebAssembly file"},
		{"", 0, false, "'/a.wasm' is not a WebAssembly file"},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		struct ocre_error error = {0};
		const int rc =
			ocre_oci_program_check("a.wasm", cases[i].head, cases[i].size, cases[i].compiled, &error);

		TEST_ASSERT_EQUAL_INT(cases[i].message ? -1 : 0, check_error(rc, &error));
		TEST_ASSERT_EQUAL_STRING(cases[i].message ? cases[i].message : "", error_text);
	}
}

int main(void)
{
	UNITY_BEGIN();

	RUN_TEST(test_tar_pieces);
	RUN_TEST(test_tar_end);
	RUN_TEST(test_tar_incomplete);
	RUN_TEST(test_names);
	RUN_TEST(test_extensions);
	RUN_TEST(test_wrong_extensions);
	RUN_TEST(test_extension_limits);
	RUN_TEST(test_wrong_headers);
	RUN_TEST(test_size_of_links);
	RUN_TEST(test_files_error);
	RUN_TEST(test_index);
	RUN_TEST(test_digest_and_size);
	RUN_TEST(test_wasm);
	RUN_TEST(test_gzip);
	RUN_TEST(test_gzip_empty_extra);
	RUN_TEST(test_gzip_pieces);
	RUN_TEST(test_gzip_members);
	RUN_TEST(test_wrong_gzip);
	RUN_TEST(test_gzip_bomb);
	RUN_TEST(test_gzip_before_start);
	RUN_TEST(test_failed_layer);
	RUN_TEST(test_check_only);
	RUN_TEST(test_hash_fails);
	RUN_TEST(test_without_memory);
	RUN_TEST(test_program);

	return UNITY_END();
}
