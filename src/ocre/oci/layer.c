/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>
#include <ocre/platform/config.h>
#include <ocre/platform/sha256.h>

#ifdef CONFIG_OCRE_IMAGE_GZIP
#include <miniz.h>
#endif

#include "layer.h"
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
	TAR_CONTENT,   /* Only skipped, as the padding */
	TAR_END,       /* After two empty blocks, everything is ignored */
};

#ifdef CONFIG_OCRE_IMAGE_GZIP

enum gzip_state {
	GZIP_HEADER,
	GZIP_EXTRA_SIZE,
	GZIP_EXTRA,
	GZIP_NAME,
	GZIP_COMMENT,
	GZIP_HEADER_CRC,
	GZIP_DATA,
	GZIP_TRAILER,
};

#define GZIP_FLAG_HEADER_CRC 0x02
#define GZIP_FLAG_EXTRA	     0x04
#define GZIP_FLAG_NAME	     0x08
#define GZIP_FLAG_COMMENT    0x10
#define GZIP_FLAGS_UNKNOWN   0xe0

struct gzip {
	enum gzip_state state;
	bool complete; /* There was at least one member. Several can follow each other. */
	uint8_t flags;
	size_t count;	   /* Bytes that were read in this state */
	size_t extra_size; /* Of a part of the header that nobody needs */
	size_t position;   /* In the window */
	tinfl_decompressor inflator;
	uint8_t window[TINFL_LZ_DICT_SIZE];
};

#endif

struct tar {
	enum tar_state state;
	unsigned int zero_blocks;
	uint64_t position; /* In the tar file */
	uint64_t left;	   /* Of the content with its padding */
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

struct ocre_oci_layer {
	struct ocre_oci_layer_options options;
	enum ocre_oci_media media;
	uint64_t size; /* From the manifest */
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	uint8_t diff_id[OCRE_OCI_DIGEST_SIZE];
	uint64_t received;
	uint64_t unpacked;
	bool failed;
	struct ocre_platform_sha256 *hash;     /* Of what arrives */
	struct ocre_platform_sha256 *tar_hash; /* Of the tar file, only for gzip. Otherwise it is the same. */
#ifdef CONFIG_OCRE_IMAGE_GZIP
	struct gzip *gzip; /* Only for gzip */
#endif
	struct ocre_error *error; /* Of the function that is running */
	struct tar tar;
};

_Static_assert(OCRE_PLATFORM_SHA256_SIZE == OCRE_OCI_DIGEST_SIZE, "a digest is a SHA-256 hash");

static int no_memory(struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");

	return -1;
}

static int invalid(struct ocre_oci_layer *layer, const char *problem)
{
	ocre_error_set(layer->error, OCRE_ERROR_FAILED, "The image is not valid: layer %u: %s",
		       layer->options.index + 1, problem);

	return -1;
}

static int too_large(struct ocre_oci_layer *layer)
{
	ocre_error_set(layer->error, OCRE_ERROR_FAILED,
		       "The image is not valid: layer %u is larger than %" PRIu64 " bytes", layer->options.index + 1,
		       layer->options.max_size);

	return -1;
}

/* Tar */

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

static bool is_checksum_right(const struct tar *tar)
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

static int set_text(struct ocre_oci_layer *layer, char *text, const char *value, size_t size)
{
	if (size > OCRE_OCI_MAX_PATH_SIZE) {
		return invalid(layer, "a path is too long");
	}

	if (memchr(value, '\0', size)) {
		return invalid(layer, "a path has a zero in it");
	}

	memcpy(text, value, size);
	text[size] = '\0';

	return 0;
}

/* One record of an extension of POSIX, KEY=VALUE. The others are times, owners and similar. An empty value takes back
 * what was said before. */

static int read_record(struct ocre_oci_layer *layer, const char *key, size_t key_size, const char *value, size_t size)
{
	struct tar *tar = &layer->tar;
	const bool is_path = key_size == 4 && !memcmp(key, "path", 4);
	const bool is_link = key_size == 8 && !memcmp(key, "linkpath", 8);
	const bool is_size = key_size == 4 && !memcmp(key, "size", 4);

	if (key_size > 11 && !memcmp(key, "GNU.sparse.", 11)) {
		return invalid(layer, "it has a sparse file");
	}

	if ((is_path || is_link || is_size) && tar->extension_type == 'g') {
		return invalid(layer, "all its files have the same name or size");
	}

	if (is_path) {
		tar->has_path = size;
		return set_text(layer, tar->path, value, size);
	}

	if (is_link) {
		tar->has_link = size;
		return set_text(layer, tar->link, value, size);
	}

	if (is_size) {
		tar->has_size = size;
		tar->size = 0;

		for (size_t i = 0; i < size; i++) {
			if (!ocre_oci_is_digit(value[i]) || tar->size > (INT64_MAX - 9) / 10) {
				return invalid(layer, "the size of a file is not a number");
			}

			tar->size = tar->size * 10 + (uint64_t)(value[i] - '0');
		}
	}

	return 0;
}

/* Each record is "LENGTH KEY=VALUE\n", and the length is the one of all of this */

static int read_records(struct ocre_oci_layer *layer)
{
	const char *text = layer->tar.extension;
	const char *end = text + layer->tar.extension_size;

	while (text < end) {
		const size_t left = end - text;
		size_t digits = 0;
		size_t length = 0;

		while (digits < left && ocre_oci_is_digit(text[digits]) && length <= left) {
			length = length * 10 + (size_t)(text[digits++] - '0');
		}

		if (!digits || length > left || length < digits + 2 || text[digits] != ' ' ||
		    text[length - 1] != '\n') {
			return invalid(layer, "it has an extension that is damaged");
		}

		const char *key = text + digits + 1;
		const char *equals = memchr(key, '=', length - digits - 2);

		if (!equals) {
			return invalid(layer, "it has an extension that is damaged");
		}

		if (read_record(layer, key, equals - key, equals + 1, text + length - 1 - (equals + 1))) {
			return -1;
		}

		text += length;
	}

	return 0;
}

static int finish_extension(struct ocre_oci_layer *layer)
{
	struct tar *tar = &layer->tar;
	int rc;

	/* The ones of GNU tar are only the text. A zero ends it. */

	const size_t len = strnlen(tar->extension, tar->extension_size);

	if (tar->extension_type == 'L') {
		tar->has_path = true;
		rc = set_text(layer, tar->path, tar->extension, len);
	} else if (tar->extension_type == 'K') {
		tar->has_link = true;
		rc = set_text(layer, tar->link, tar->extension, len);
	} else {
		rc = read_records(layer);
	}

	free(tar->extension);
	tar->extension = NULL;

	return rc;
}

static int start_extension(struct ocre_oci_layer *layer, char type, uint64_t size)
{
	struct tar *tar = &layer->tar;

	if (size > MAX_EXTENSION_SIZE) {
		return invalid(layer, "it has an extension that is too large");
	}

	tar->extension = malloc((size_t)size + 1);
	if (!tar->extension) {
		return no_memory(layer->error);
	}

	tar->extension_type = type;
	tar->extension_size = (size_t)size;
	tar->extension_used = 0;
	tar->state = TAR_EXTENSION;

	return 0;
}

/* The names of a header, if no extension has said them. A name ends at a zero, or at the end of the field. */

static void read_names(struct tar *tar)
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

static int read_type(struct ocre_oci_layer *layer, enum ocre_oci_file_type *type)
{
	const struct tar *tar = &layer->tar;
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
				layer->error, OCRE_ERROR_FAILED,
				"The image has the device or named pipe '/%.256s', which is not possible in Ocre",
				tar->path);
			return -1;
		default:
			return invalid(layer, "it has a sparse file, or something else that is not a file");
	}
}

static int read_header(struct ocre_oci_layer *layer)
{
	struct tar *tar = &layer->tar;
	const char type = tar->header.fields.type;
	uint64_t size;

	if (!is_checksum_right(tar)) {
		return invalid(layer, "it is not a tar file, or it is damaged");
	}

	if (read_field(tar->header.fields.size, sizeof(tar->header.fields.size), &size)) {
		return invalid(layer, "the size of a file is not a number");
	}

	if (type == 'x' || type == 'g' || type == 'L' || type == 'K') {
		if (start_extension(layer, type, size)) {
			return -1;
		}
	} else {
		struct ocre_oci_file file = {.path = tar->path, .link = tar->link, .layer = layer->options.index};

		read_names(tar);

		if (read_type(layer, &file.type)) {
			return -1;
		}

		/* Some programs write the size of the target into the header of a link, but there is no content */

		size = file.type != OCRE_OCI_FILE ? 0 : tar->has_size ? tar->size : size;

		/* Also before the content arrives. After this, there is no overflow in the next steps. */

		if (size > layer->options.max_size || tar->position > layer->options.max_size - size) {
			return too_large(layer);
		}

		file.offset = tar->position;
		file.size = size;

		if (ocre_oci_files_add(layer->options.files, &file, layer->error)) {
			return -1;
		}

		tar->has_path = false;
		tar->has_link = false;
		tar->has_size = false;
		tar->state = TAR_CONTENT;
	}

	tar->left = (size + BLOCK_SIZE - 1) & ~(uint64_t)(BLOCK_SIZE - 1);

	return 0;
}

static int finish_block(struct ocre_oci_layer *layer)
{
	struct tar *tar = &layer->tar;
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
		return invalid(layer, "it has an empty block between its files");
	}

	return read_header(layer);
}

static int read_tar(struct ocre_oci_layer *layer, const uint8_t *data, size_t size)
{
	struct tar *tar = &layer->tar;

	while (size && tar->state != TAR_END) {
		size_t part = size;

		if (tar->state == TAR_HEADER) {
			part = part < BLOCK_SIZE - tar->header_size ? part : BLOCK_SIZE - tar->header_size;
			memcpy(tar->header.bytes + tar->header_size, data, part);
			tar->header_size += part;
			tar->position += part;

			if (tar->header_size == BLOCK_SIZE && finish_block(layer)) {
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
			}

			tar->left -= part;
			tar->position += part;
		}

		/* Also right after the header of an empty file */

		if (!tar->left && tar->state != TAR_HEADER && tar->state != TAR_END) {
			if (tar->state == TAR_EXTENSION && finish_extension(layer)) {
				return -1;
			}

			tar->state = TAR_HEADER;
		}

		data += part;
		size -= part;
	}

	return 0;
}

/* What the tar file has, or the program */

static int put_output(struct ocre_oci_layer *layer, const uint8_t *data, size_t size)
{
	if (size > layer->options.max_size - layer->unpacked) {
		return too_large(layer);
	}

	layer->unpacked += size;

	if (layer->tar_hash && ocre_platform_sha256_update(layer->tar_hash, data, size)) {
		return invalid(layer, "its digest cannot be calculated");
	}

	if (layer->options.write && layer->options.write(layer->options.context, data, size) < 0) {
		ocre_error_set(layer->error, OCRE_ERROR_FAILED, "Layer %u of the image cannot be stored",
			       layer->options.index + 1);
		return -1;
	}

	return layer->media == OCRE_OCI_MEDIA_WASM ? 0 : read_tar(layer, data, size);
}

#ifdef CONFIG_OCRE_IMAGE_GZIP

/* Gzip. The checksum at its end is not checked, because the digest of the tar file is. */

static void start_member(struct gzip *gzip)
{
	gzip->state = GZIP_HEADER;
	gzip->count = 0;
	gzip->position = 0;
	tinfl_init(&gzip->inflator);
}

static bool has_part(const struct gzip *gzip, enum gzip_state part)
{
	switch (part) {
		case GZIP_EXTRA_SIZE:
			return gzip->flags & GZIP_FLAG_EXTRA;
		case GZIP_EXTRA:
			return gzip->flags & GZIP_FLAG_EXTRA && gzip->extra_size;
		case GZIP_NAME:
			return gzip->flags & GZIP_FLAG_NAME;
		case GZIP_COMMENT:
			return gzip->flags & GZIP_FLAG_COMMENT;
		case GZIP_HEADER_CRC:
			return gzip->flags & GZIP_FLAG_HEADER_CRC;
		default:
			return true;
	}
}

/* Goes to the next part of the header that is there. The states have the same order as the parts. */

static void next_part(struct gzip *gzip)
{
	gzip->count = 0;

	do {
		gzip->state++;
	} while (!has_part(gzip, gzip->state));
}

/* Reads one byte that is not compressed data. Returns negative if it is not valid. */

static int read_gzip_byte(struct gzip *gzip, uint8_t byte)
{
	static const uint8_t magic[] = {0x1f, 0x8b, 8};
	const size_t index = gzip->count++;

	switch (gzip->state) {
		case GZIP_HEADER:
			if (index < sizeof(magic) && byte != magic[index]) {
				return -1;
			}

			if (index == sizeof(magic)) {
				gzip->flags = byte;

				if (byte & GZIP_FLAGS_UNKNOWN) {
					return -1;
				}
			}

			if (index == 9) {
				next_part(gzip);
			}

			return 0;
		case GZIP_EXTRA_SIZE:
			if (!index) {
				gzip->extra_size = byte;
				return 0;
			}

			gzip->extra_size |= (size_t)byte << 8;
			next_part(gzip);
			return 0;
		case GZIP_EXTRA:
			if (index + 1 == gzip->extra_size) {
				next_part(gzip);
			}

			return 0;
		case GZIP_NAME:
		case GZIP_COMMENT:
			if (!byte) {
				next_part(gzip);
			}

			return 0;
		case GZIP_HEADER_CRC:
			if (index) {
				next_part(gzip);
			}

			return 0;
		default:
			/* The checksum and the size at the end */

			if (index == 7) {
				gzip->complete = true;
				start_member(gzip);
			}

			return 0;
	}
}

/* Decompresses until the data or this member ends. Returns how many bytes were used, or negative on failure. */

static ptrdiff_t inflate_data(struct ocre_oci_layer *layer, const uint8_t *data, size_t size)
{
	struct gzip *gzip = layer->gzip;
	tinfl_status status;
	size_t used = 0;

	do {
		size_t in_size = size - used;
		size_t out_size = TINFL_LZ_DICT_SIZE - gzip->position;
		const uint8_t *out = gzip->window + gzip->position;

		status = tinfl_decompress(&gzip->inflator, data + used, &in_size, gzip->window,
					  gzip->window + gzip->position, &out_size, TINFL_FLAG_HAS_MORE_INPUT);

		if (status < TINFL_STATUS_DONE) {
			return invalid(layer, "it is not a gzip file, or it is damaged");
		}

		used += in_size;
		gzip->position = (gzip->position + out_size) % TINFL_LZ_DICT_SIZE;

		if (put_output(layer, out, out_size)) {
			return -1;
		}
	} while (status == TINFL_STATUS_HAS_MORE_OUTPUT);

	if (status == TINFL_STATUS_DONE) {
		gzip->state = GZIP_TRAILER;
		gzip->count = 0;
	}

	return (ptrdiff_t)used;
}

static int read_gzip(struct ocre_oci_layer *layer, const uint8_t *data, size_t size)
{
	while (size) {
		ptrdiff_t used = 1;

		if (layer->gzip->state == GZIP_DATA) {
			used = inflate_data(layer, data, size);
			if (used < 0) {
				return -1;
			}
		} else if (read_gzip_byte(layer->gzip, *data)) {
			return invalid(layer, "it is not a gzip file, or it is damaged");
		}

		data += used;
		size -= (size_t)used;
	}

	return 0;
}

static int create_gzip(struct ocre_oci_layer *layer)
{
	layer->tar_hash = ocre_platform_sha256_create();

	/* The window is set to zero, because damaged data can point to what was never written */

	layer->gzip = calloc(1, sizeof(*layer->gzip));

	if (!layer->tar_hash || !layer->gzip) {
		return no_memory(layer->error);
	}

	start_member(layer->gzip);

	return 0;
}

static bool is_gzip_complete(const struct gzip *gzip)
{
	return gzip->complete && gzip->state == GZIP_HEADER && !gzip->count;
}

#else

static int create_gzip(struct ocre_oci_layer *layer)
{
	ocre_error_set(layer->error, OCRE_ERROR_FAILED,
		       "Layer %u is compressed with gzip, and this firmware cannot read it. Build the image with "
		       "'compression=uncompressed'",
		       layer->options.index + 1);

	return -1;
}

#endif

/* Layer */

struct ocre_oci_layer *ocre_oci_layer_create(const struct ocre_oci_layer_options *options, struct ocre_error *error)
{
	const enum ocre_oci_media media = options->descriptor->media;
	struct ocre_oci_layer *layer = calloc(1, sizeof(*layer));

	if (!layer) {
		no_memory(error);
		return NULL;
	}

	layer->options = *options;
	layer->media = media;
	layer->size = options->descriptor->size;
	memcpy(layer->digest, options->descriptor->digest, sizeof(layer->digest));

	if (options->diff_id) {
		memcpy(layer->diff_id, options->diff_id, sizeof(layer->diff_id));
	}

	layer->error = error;
	layer->hash = ocre_platform_sha256_create();

	if (!layer->hash) {
		no_memory(error);
		ocre_oci_layer_destroy(layer);
		return NULL;
	}

	if (media == OCRE_OCI_MEDIA_TAR_GZIP && create_gzip(layer)) {
		ocre_oci_layer_destroy(layer);
		return NULL;
	}

	return layer;
}

int ocre_oci_layer_write(struct ocre_oci_layer *layer, const void *data, size_t size, struct ocre_error *error)
{
	int rc;

	layer->error = error;

	if (layer->failed) {
		return invalid(layer, "it has already failed");
	}

	if (size > layer->size - layer->received) {
		rc = invalid(layer, "it is larger than the manifest says");
	} else if (ocre_platform_sha256_update(layer->hash, data, size)) {
		rc = invalid(layer, "its digest cannot be calculated");
#ifdef CONFIG_OCRE_IMAGE_GZIP
	} else if (layer->gzip) {
		rc = read_gzip(layer, data, size);
#endif
	} else {
		rc = put_output(layer, data, size);
	}

	layer->received += size;
	layer->failed = rc;

	return rc;
}

static int compare_digest(struct ocre_oci_layer *layer, struct ocre_platform_sha256 *hash, const uint8_t *expected,
			  uint8_t *digest)
{
	if (hash && ocre_platform_sha256_finish(hash, digest)) {
		return invalid(layer, "its digest cannot be calculated");
	}

	if (memcmp(digest, expected, OCRE_OCI_DIGEST_SIZE)) {
		return invalid(layer, "its content has another digest");
	}

	return 0;
}

int ocre_oci_layer_finish(struct ocre_oci_layer *layer, struct ocre_error *error)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];

	layer->error = error;

	if (layer->failed) {
		return invalid(layer, "it has already failed");
	}

	layer->failed = true;

	if (layer->received != layer->size) {
		return invalid(layer, "it is smaller than the manifest says");
	}

	/* First the digest, because it finds everything that was damaged on the way */

	if (compare_digest(layer, layer->hash, layer->digest, digest)) {
		return -1;
	}

	if (layer->media == OCRE_OCI_MEDIA_WASM) {
		return 0;
	}

#ifdef CONFIG_OCRE_IMAGE_GZIP
	if (layer->gzip && !is_gzip_complete(layer->gzip)) {
		return invalid(layer, "the gzip file is not complete");
	}
#endif

	if (layer->tar.state != TAR_END && (layer->tar.state != TAR_HEADER || layer->tar.header_size)) {
		return invalid(layer, "the tar file is not complete");
	}

	return compare_digest(layer, layer->tar_hash, layer->diff_id, digest);
}

void ocre_oci_layer_destroy(struct ocre_oci_layer *layer)
{
	if (!layer) {
		return;
	}

	ocre_platform_sha256_destroy(layer->hash);
	ocre_platform_sha256_destroy(layer->tar_hash);
#ifdef CONFIG_OCRE_IMAGE_GZIP
	free(layer->gzip);
#endif
	free(layer->tar.extension);
	free(layer);
}

int ocre_oci_program_check(const char *path, const void *head, size_t size, bool compiled, struct ocre_error *error)
{
	static const uint8_t module[] = {0, 'a', 's', 'm', 1, 0, 0, 0};
	static const uint8_t component[] = {0, 'a', 's', 'm', 0x0d, 0, 1, 0};
	static const uint8_t aot[] = {0, 'a', 'o', 't'};
	static const uint8_t elf[] = {0x7f, 'E', 'L', 'F'};
	const char *problem = "is not a WebAssembly file";

	if (size >= sizeof(module) && !memcmp(head, module, sizeof(module))) {
		if (!compiled) {
			return 0;
		}

		problem = "is WebAssembly, but the image says that it is compiled for a processor";
	} else if (size >= sizeof(module) && !memcmp(head, aot, sizeof(aot))) {
		if (compiled) {
			return 0;
		}

		problem = "is compiled for a processor (AOT), but the image says that it is WebAssembly";
	} else if (size >= sizeof(component) && !memcmp(head, component, sizeof(component))) {
		problem = "is a component (wasip2). Ocre runs modules: build it for wasip1";
	} else if (size >= sizeof(elf) && !memcmp(head, elf, sizeof(elf))) {
		problem = "is a program for Linux, not WebAssembly";
	}

	ocre_error_set(error, OCRE_ERROR_FAILED, "'/%.256s' %s", path, problem);

	return -1;
}
