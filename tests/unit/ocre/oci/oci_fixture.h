/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_OCI_FIXTURE_H
#define OCRE_TEST_OCI_FIXTURE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <unity.h>

#include <ocre/error.h>

#include "oci/document.h"
#include "oci/files.h"

/** Bytes that grow */
struct bytes {
	uint8_t *data;
	size_t size;
};

/** @brief Add data, or zeros if it is NULL */
void bytes_add(struct bytes *bytes, const void *data, size_t size);
void bytes_add_text(struct bytes *bytes, const char *text);
void bytes_free(struct bytes *bytes);

/** @brief Make them from memory of malloc(), which is freed here */
struct bytes bytes_take(char *data, size_t size);

/** @brief Read a file of the directory data */
struct bytes read_data(const char *name);

/** @brief Add the header of a tar file, which is returned to change it. Call tar_checksum() after a change. */
uint8_t *tar_header(struct bytes *tar, char type, const char *name, uint64_t size, const char *link);
void tar_checksum(uint8_t *header);

/** @brief Add content with its padding */
void tar_content(struct bytes *tar, const void *data, size_t size);

/** @brief Add a file with the text as its content, or something else without content */
void tar_add(struct bytes *tar, char type, const char *name, const char *text);
void tar_add_link(struct bytes *tar, char type, const char *name, const char *link);

/** @brief Add an extension of POSIX with one record */
void tar_add_record(struct bytes *tar, char type, const char *key, const char *value);

/** @brief Add the two empty blocks at the end */
void tar_end(struct bytes *tar);

/** @brief Make a gzip file without compression, with these flags in its header and the fields for them */
struct bytes make_gzip(const struct bytes *content, uint8_t flags);

void make_digest(const void *data, size_t size, uint8_t *digest);

/** @brief Add a part of an image. hex gets the 64 digits of its digest, and a zero. */
void add_part(struct bytes *tar, const void *data, size_t size, char *hex);

/** @brief Make a layer with the program /hello.wasm, or with an empty file of another name */
struct bytes make_layer(const char *name);

/**
 * @brief Add the documents of an image that starts /hello.wasm. The layers have to be added with add_part().
 *
 * @param tar The file
 * @param entries What index.json will list. Give it to end_images()
 * @param name The name of the image
 * @param layers The tar files of its layers, up to 4
 * @param gzip The same ones as they are in the file, or NULL if they are not compressed
 * @param count How many layers
 */
void add_image_documents(struct bytes *tar, struct bytes *entries, const char *name, const struct bytes *const *layers,
			 const struct bytes *const *gzip, int count);

/** @brief Add index.json, and the end of the tar file. Frees the entries. */
void end_images(struct bytes *tar, struct bytes *entries);

/** How to read a layer */
struct layer_test {
	enum ocre_oci_media media;
	size_t piece;	   /**< How many bytes to give at once. 0 is everything */
	uint64_t max_size; /**< 0 is no limit */
	unsigned int index;
	const uint8_t *digest;	   /**< NULL is the right one */
	const uint8_t *diff_id;	   /**< NULL is the right one, for plain */
	const struct bytes *plain; /**< The tar file in a gzip file */
	uint64_t size;		   /**< What the manifest says. 0 is the right one */
	struct bytes tar;	   /**< What came out. Free it with bytes_free() */
};

/** @brief Read a complete layer. Returns 0 on success, negative on failure. The reason is in error_text. */
int read_layer(struct layer_test *test, const struct bytes *input, struct ocre_oci_files *files);

/** @brief Read a compressed tar file of the directory data. Returns it without the compression. */
struct bytes read_archive(const char *name);

/** The reason of the last failure of read_layer() and check_error(). It is empty after a success. */
extern char error_text[1024];

/** @brief Take the error, for error_text, and check that there is one exactly if rc is negative. Returns rc. */
int check_error(int rc, struct ocre_error *error);

#define ASSERT_FAILS(expected, call)                                                                                   \
	do {                                                                                                           \
		TEST_ASSERT_LESS_THAN_INT(0, call);                                                                    \
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error_text, expected), error_text);                                \
	} while (0)

#define ASSERT_WORKS(call) TEST_ASSERT_EQUAL_INT_MESSAGE(0, call, error_text)

#endif /* OCRE_TEST_OCI_FIXTURE_H */
