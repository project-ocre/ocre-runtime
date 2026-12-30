/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>

#include "tar.h"
#include "text.h"

#define BLOCK_SIZE	   512

/* The header of a file can be followed by an extension, with long names. More than this is not a name. */

#define MAX_EXTENSION_SIZE (16 * 1024)

/* A header of a tar file. The fields with numbers have octal digits. */

struct header {
	char name[100];
	char mode[8];
	char uid[8];
	char gid[8];
	char size[12];
	char mtime[12];
	char checksum[8];
	char type;
	char link[100];
	char magic[6];
	char version[2];
	char uname[32];
	char gname[32];
	char major[8];
	char minor[8];
	char prefix[155];
	char padding[12];
};

_Static_assert(sizeof(struct header) == BLOCK_SIZE, "a header has 512 bytes");

enum tar_state {
	TAR_HEADER,
	TAR_EXTENSION, /* The content is for the next header */
	TAR_CONTENT,   /* With the padding */
	TAR_END,       /* After two empty blocks, everything is ignored */
};

struct ocre_oci_tar {
	struct ocre_oci_tar_options options;
	struct ocre_error *error; /* Of the function that is running */
	enum tar_state state;
	unsigned int zero_blocks;
	uint64_t position; /* In the tar file */
	uint64_t left;	   /* Of the content with its padding */
	uint64_t content;  /* Of the content alone */
	union {
		struct header fields;
		uint8_t bytes[BLOCK_SIZE];
	} header;
	size_t header_size; /* How much of it is there */

	/* The extension that is being read */

	char extension_type;
	char *extension;
	size_t extension_size;
	size_t extension_used;

	/* What the extensions say about the next file */

	bool has_path;
	bool has_link;
	bool has_size;
	uint64_t size;
	char path[OCRE_OCI_MAX_PATH_SIZE + 1];
	char link[OCRE_OCI_MAX_PATH_SIZE + 1];
};

static int no_memory(struct ocre_oci_tar *tar)
{
	ocre_error_set(tar->error, OCRE_ERROR_FAILED, "There is not enough memory");

	return -1;
}

static int invalid(struct ocre_oci_tar *tar, const char *problem)
{
	tar->options.invalid(tar->options.context, problem, tar->error);

	return -1;
}

/* Reads a number of a header: octal digits, with spaces or zeros around them. GNU tar writes a large number as bytes,
 * and marks this with the highest bit. Returns negative if it is not valid. */

static int read_field(const char *field, size_t size, uint64_t *number)
{
	const uint8_t *bytes = (const uint8_t *)field;
	size_t i = 0;

	*number = 0;

	if (bytes[0] & 0x80) {
		*number = bytes[0] & 0x7f;

		for (i = 1; i < size; i++) {
			if (*number > INT64_MAX >> 8) {
				return -1;
			}

			*number = *number << 8 | bytes[i];
		}

		return 0;
	}

	while (i < size && field[i] == ' ') {
		i++;
	}

	/* At most 12 digits, so there is no overflow */

	for (; i < size && field[i] >= '0' && field[i] <= '7'; i++) {
		*number = *number << 3 | (uint64_t)(field[i] - '0');
	}

	for (; i < size; i++) {
		if (field[i] != ' ' && field[i] != '\0') {
			return -1;
		}
	}

	return 0;
}

static bool is_checksum_right(const struct ocre_oci_tar *tar)
{
	const uint8_t *checksum = (const uint8_t *)tar->header.fields.checksum;
	uint64_t expected;
	uint64_t sum = 0;

	/* It is calculated as if this field had spaces */

	for (const uint8_t *byte = tar->header.bytes; byte < tar->header.bytes + BLOCK_SIZE; byte++) {
		sum += byte >= checksum && byte < checksum + sizeof(tar->header.fields.checksum) ? ' ' : *byte;
	}

	return !read_field(tar->header.fields.checksum, sizeof(tar->header.fields.checksum), &expected) &&
	       sum == expected;
}

static int set_text(struct ocre_oci_tar *tar, char *text, const char *value, size_t size)
{
	if (size > OCRE_OCI_MAX_PATH_SIZE) {
		return invalid(tar, "a path is too long");
	}

	if (memchr(value, '\0', size)) {
		return invalid(tar, "a path has a zero in it");
	}

	memcpy(text, value, size);
	text[size] = '\0';

	return 0;
}

/* One record of an extension of POSIX, KEY=VALUE. The others are times, owners and similar. An empty value takes back
 * what was said before. */

static int read_record(struct ocre_oci_tar *tar, const char *key, size_t key_size, const char *value, size_t size)
{
	const bool is_path = key_size == 4 && !memcmp(key, "path", 4);
	const bool is_link = key_size == 8 && !memcmp(key, "linkpath", 8);
	const bool is_size = key_size == 4 && !memcmp(key, "size", 4);

	if (key_size > 11 && !memcmp(key, "GNU.sparse.", 11)) {
		return invalid(tar, "it has a sparse file");
	}

	if ((is_path || is_link || is_size) && tar->extension_type == 'g') {
		return invalid(tar, "all its files have the same name or size");
	}

	if (is_path) {
		tar->has_path = size;
		return set_text(tar, tar->path, value, size);
	}

	if (is_link) {
		tar->has_link = size;
		return set_text(tar, tar->link, value, size);
	}

	if (is_size) {
		tar->has_size = size;
		tar->size = 0;

		for (size_t i = 0; i < size; i++) {
			if (!ocre_oci_is_digit(value[i]) || tar->size > (INT64_MAX - 9) / 10) {
				return invalid(tar, "the size of a file is not a number");
			}

			tar->size = tar->size * 10 + (uint64_t)(value[i] - '0');
		}
	}

	return 0;
}

/* Each record is "LENGTH KEY=VALUE\n", and the length is the one of all of this */

static int read_records(struct ocre_oci_tar *tar)
{
	const char *text = tar->extension;
	const char *end = text + tar->extension_size;

	while (text < end) {
		const size_t left = end - text;
		size_t digits = 0;
		size_t length = 0;

		while (digits < left && ocre_oci_is_digit(text[digits]) && length <= left) {
			length = length * 10 + (size_t)(text[digits++] - '0');
		}

		if (!digits || length > left || length < digits + 2 || text[digits] != ' ' ||
		    text[length - 1] != '\n') {
			return invalid(tar, "it has an extension that is damaged");
		}

		const char *key = text + digits + 1;
		const char *equals = memchr(key, '=', length - digits - 2);

		if (!equals) {
			return invalid(tar, "it has an extension that is damaged");
		}

		if (read_record(tar, key, equals - key, equals + 1, text + length - 1 - (equals + 1))) {
			return -1;
		}

		text += length;
	}

	return 0;
}

static int finish_extension(struct ocre_oci_tar *tar)
{
	int rc;

	/* The ones of GNU tar are only the text. A zero ends it. */

	const size_t len = strnlen(tar->extension, tar->extension_size);

	if (tar->extension_type == 'L') {
		tar->has_path = true;
		rc = set_text(tar, tar->path, tar->extension, len);
	} else if (tar->extension_type == 'K') {
		tar->has_link = true;
		rc = set_text(tar, tar->link, tar->extension, len);
	} else {
		rc = read_records(tar);
	}

	free(tar->extension);
	tar->extension = NULL;

	return rc;
}

static int start_extension(struct ocre_oci_tar *tar, char type, uint64_t size)
{
	if (size > MAX_EXTENSION_SIZE) {
		return invalid(tar, "it has an extension that is too large");
	}

	tar->extension = malloc((size_t)size + 1);
	if (!tar->extension) {
		return no_memory(tar);
	}

	tar->extension_type = type;
	tar->extension_size = (size_t)size;
	tar->extension_used = 0;
	tar->state = TAR_EXTENSION;

	return 0;
}

/* The names of a header, if no extension has said them. A name ends at a zero, or at the end of the field. */

static void read_names(struct ocre_oci_tar *tar)
{
	const struct header *header = &tar->header.fields;

	if (!tar->has_path) {
		size_t len = 0;

		/* Only with this magic. GNU tar has other fields there. */

		if (!memcmp(header->magic, "ustar", sizeof(header->magic)) && header->prefix[0]) {
			len = strnlen(header->prefix, sizeof(header->prefix));
			memcpy(tar->path, header->prefix, len);
			tar->path[len++] = '/';
		}

		const size_t name_len = strnlen(header->name, sizeof(header->name));

		memcpy(tar->path + len, header->name, name_len);
		tar->path[len + name_len] = '\0';
	}

	if (!tar->has_link) {
		const size_t len = strnlen(header->link, sizeof(header->link));

		memcpy(tar->link, header->link, len);
		tar->link[len] = '\0';
	}
}

static int read_type(struct ocre_oci_tar *tar, enum ocre_oci_file_type *type)
{
	const size_t len = strlen(tar->path);

	switch (tar->header.fields.type) {
		case '\0':
			/* The oldest format has no type for a directory */

			*type = len && tar->path[len - 1] == '/' ? OCRE_OCI_DIRECTORY : OCRE_OCI_FILE;
			return 0;
		case '0':
		case '7':
			*type = OCRE_OCI_FILE;
			return 0;
		case '1':
			*type = OCRE_OCI_HARD_LINK;
			return 0;
		case '2':
			*type = OCRE_OCI_LINK;
			return 0;
		case '5':
			*type = OCRE_OCI_DIRECTORY;
			return 0;
		case '3':
		case '4':
		case '6':
			ocre_error_set(
				tar->error, OCRE_ERROR_FAILED,
				"The image has the device or named pipe '/%.256s', which is not possible in Ocre",
				tar->path);
			return -1;
		default:
			return invalid(tar, "it has a sparse file, or something else that is not a file");
	}
}

/* Everybody who has a .wasm file tries this once */
static int check_wasm(struct ocre_oci_tar *tar)
{
	if (memcmp(&tar->header, "\0asm", 4)) {
		return 0;
	}

	return invalid(tar, "it is a WebAssembly file, and not an image. To make one: "
			    "ocre-image build -t hello -o hello.tar FILE.wasm");
}

static int read_header(struct ocre_oci_tar *tar)
{
	const char type = tar->header.fields.type;
	uint64_t size;

	if (!is_checksum_right(tar)) {
		return check_wasm(tar) ? -1 : invalid(tar, "it is not a tar file, or it is damaged");
	}

	if (read_field(tar->header.fields.size, sizeof(tar->header.fields.size), &size)) {
		return invalid(tar, "the size of a file is not a number");
	}

	if (type == 'x' || type == 'g' || type == 'L' || type == 'K') {
		if (start_extension(tar, type, size)) {
			return -1;
		}
	} else {
		struct ocre_oci_file file = {.path = tar->path, .link = tar->link};

		read_names(tar);

		if (read_type(tar, &file.type)) {
			return -1;
		}

		/* Some programs write the size of the target into the header of a link, but there is no content */

		size = file.type != OCRE_OCI_FILE ? 0 : tar->has_size ? tar->size : size;

		/* Also before the content arrives. After this, there is no overflow in the next steps. */

		if (size > tar->options.max_size || tar->position > tar->options.max_size - size) {
			return tar->options.too_large(tar->options.context, tar->error);
		}

		file.offset = tar->position;
		file.size = size;

		if (tar->options.entry(tar->options.context, &file, tar->error)) {
			return -1;
		}

		tar->has_path = false;
		tar->has_link = false;
		tar->has_size = false;
		tar->content = size;
		tar->state = TAR_CONTENT;
	}

	tar->left = (size + BLOCK_SIZE - 1) & ~(uint64_t)(BLOCK_SIZE - 1);

	return 0;
}

static int finish_block(struct ocre_oci_tar *tar)
{
	size_t i = 0;

	tar->header_size = 0;

	while (i < BLOCK_SIZE && !tar->header.bytes[i]) {
		i++;
	}

	if (i == BLOCK_SIZE) {
		if (++tar->zero_blocks == 2) {
			tar->state = TAR_END;
		}

		return 0;
	}

	if (tar->zero_blocks) {
		return invalid(tar, "it has an empty block between its files");
	}

	return read_header(tar);
}

static int read_data(struct ocre_oci_tar *tar, const uint8_t *data, size_t size)
{
	while (size && tar->state != TAR_END) {
		size_t part = size;

		if (tar->state == TAR_HEADER) {
			part = part < BLOCK_SIZE - tar->header_size ? part : BLOCK_SIZE - tar->header_size;
			memcpy(tar->header.bytes + tar->header_size, data, part);
			tar->header_size += part;
			tar->position += part;

			if (tar->header_size == BLOCK_SIZE && finish_block(tar)) {
				return -1;
			}
		} else {
			part = part < tar->left ? part : (size_t)tar->left;

			if (tar->state == TAR_EXTENSION) {
				/* Without the padding */

				const size_t missing = tar->extension_size - tar->extension_used;
				const size_t used = part < missing ? part : missing;

				memcpy(tar->extension + tar->extension_used, data, used);
				tar->extension_used += used;
			} else if (tar->content) {
				const size_t used = part < tar->content ? part : (size_t)tar->content;

				tar->content -= used;

				if (tar->options.content &&
				    tar->options.content(tar->options.context, data, used, tar->error)) {
					return -1;
				}
			}

			tar->left -= part;
			tar->position += part;
		}

		/* Also right after the header of an empty file */

		if (!tar->left && tar->state != TAR_HEADER && tar->state != TAR_END) {
			if (tar->state == TAR_EXTENSION && finish_extension(tar)) {
				return -1;
			}

			tar->state = TAR_HEADER;
		}

		data += part;
		size -= part;
	}

	return 0;
}

struct ocre_oci_tar *ocre_oci_tar_create(const struct ocre_oci_tar_options *options)
{
	struct ocre_oci_tar *tar = calloc(1, sizeof(*tar));

	if (tar) {
		tar->options = *options;
	}

	return tar;
}

int ocre_oci_tar_write(struct ocre_oci_tar *tar, const void *data, size_t size, struct ocre_error *error)
{
	tar->error = error;

	return read_data(tar, data, size);
}

uint64_t ocre_oci_tar_skip(struct ocre_oci_tar *tar)
{
	if (tar->state != TAR_CONTENT) {
		return 0;
	}

	const uint64_t rest = tar->left;

	tar->position += rest;
	tar->left = 0;
	tar->content = 0;
	tar->state = TAR_HEADER;

	return rest;
}

int ocre_oci_tar_finish(struct ocre_oci_tar *tar, struct ocre_error *error)
{
	tar->error = error;

	if (tar->state != TAR_END && (tar->state != TAR_HEADER || tar->header_size)) {
		/* It can be smaller than one header */

		const bool is_wasm = tar->state == TAR_HEADER && tar->header_size >= 4 && check_wasm(tar);

		return is_wasm ? -1 : invalid(tar, "the tar file is not complete");
	}

	return 0;
}

void ocre_oci_tar_destroy(struct ocre_oci_tar *tar)
{
	if (!tar) {
		return;
	}

	free(tar->extension);
	free(tar);
}
