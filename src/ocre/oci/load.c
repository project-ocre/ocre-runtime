/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/error.h>
#include <ocre/platform/config.h>
#include <ocre/platform/free_space.h>
#include <ocre/platform/memory.h>
#include <ocre/platform/sha256.h>

#include "../util/directory.h"
#include "../util/file.h"
#include "../util/rm_rf.h"
#include "../util/string_array.h"
#include "document.h"
#include "info.h"
#include "keys.h"
#include "layer.h"
#include "load.h"
#include "names.h"
#include "program.h"
#include "reference.h"
#include "signature.h"
#include "store.h"
#include "tar.h"
#include "wanted.h"

#ifndef O_CLOEXEC
/* There are no other processes, for example on Zephyr */
#define O_CLOEXEC 0
#endif

#define BLOBS		   "blobs/sha256/"
#define HEX_SIZE	   (2 * OCRE_OCI_DIGEST_SIZE)
#define LABEL_PREFIX	   "org.project-ocre."
#define NEED_PREFIX	   LABEL_PREFIX "need."
#define READ_SIZE	   4096

/* How many files can be read at the same time */
#define MAX_TEMPORARY_DIRS 1000

#define DEFAULT_SYSTEM	   "wasip1/"
#define DEFAULT_PLATFORM   DEFAULT_SYSTEM "wasm"

/* How many signatures are read to find a valid one. Somebody can sign the same image again and again. On a small
 * device, each check takes almost a second.
 */
#define MAX_SEARCHED	   32

/* A layer of the file that is in the storage now, so its part is not in the temporary directory anymore */
struct moved_layer {
	uint8_t digest[OCRE_OCI_DIGEST_SIZE]; /* As it came */
	char hex[HEX_SIZE + 1];		      /* The name of its file */
};

struct ocre_oci_load {
	struct ocre_oci_load_options options; /* Its texts are the next ones */
	char *images_dir;
	char **platforms;
	char **formats;
	char *name; /* Complete, or NULL */
	char *temporary_dir;
	struct ocre_oci_tar *tar;
	int fd;				    /* The part that is being stored, or -1 */
	uint8_t part[OCRE_OCI_DIGEST_SIZE]; /* Its digest */
	bool has_parts;
	bool in_index;
	bool selects; /* Only store what the images need, and not everything */
	struct ocre_oci_wanted wanted;
	bool is_fetched;    /* There is no file */
	bool is_old_docker; /* It has manifest.json, as each file of Docker */
	char *index;	    /* index.json */
	size_t index_size;
	struct moved_layer *moved;
	size_t moved_count;
	struct ocre_oci_keys keys;
	struct ocre_oci_signatures signatures; /* Of the current image */
	bool has_new_signatures;	       /* They are not stored yet */
};

/* An image on its way from the file to its directory. A text of a document has a zero after it. */
struct image {
	struct ocre_oci_descriptor descriptor; /* Of the manifest */
	char *index;			       /* NULL if there is none */
	size_t index_size;
	char *manifest_text;
	char *config_text;
	char *platform; /* In the index, or NULL */
	struct ocre_oci_manifest manifest;
	struct ocre_oci_config config;
	struct ocre_oci_files files;
	struct ocre_oci_info info;
	const struct ocre_oci_signatures *signatures;
};

static int no_memory(struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");

	return -1;
}

static int not_stored(struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "The image cannot be stored: %s", strerror(errno));

	return -1;
}

static int invalid(struct ocre_error *error, const char *problem)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "The file is not valid: %s", problem);

	return -1;
}

static void to_hex(const uint8_t *digest, char *hex)
{
	for (int i = 0; i < OCRE_OCI_DIGEST_SIZE; i++) {
		sprintf(hex + 2 * i, "%02x", digest[i]);
	}
}

/* Get a part that did not come with the file. Without a function for it, this does nothing. */
static int fetch_part(const struct ocre_oci_load *load, const struct ocre_oci_descriptor *descriptor, const char *path,
		      struct ocre_error *error)
{
	struct stat st;
	int ret;

	if (!load->options.fetch || !stat(path, &st)) {
		return 0;
	}

	const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);

	if (fd < 0) {
		return not_stored(error);
	}

	if (ocre_platform_reserve_space(fd, descriptor->size)) {
		ret = not_stored(error);
	} else {
		ret = load->options.fetch(load->options.fetch_context, descriptor, fd, error);
	}

	if (close(fd) && !ret) {
		ret = not_stored(error);
	}

	if (ret) {
		/* Otherwise, it would be there the next time */

		unlink(path);
	}

	return ret;
}

/* Returns the content of a document in the file, to be freed, or NULL on failure */
static char *read_document(const struct ocre_oci_load *load, const struct ocre_oci_descriptor *descriptor,
			   struct ocre_error *error)
{
	char hex[HEX_SIZE + 1];
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	struct stat st;
	size_t size = 0;
	char *text = NULL;

	to_hex(descriptor->digest, hex);

	char *path = ocre_util_path("%s/%s", load->temporary_dir, hex);
	if (!path) {
		no_memory(error);
		return NULL;
	}

	if (load->options.fetch && descriptor->size > OCRE_OCI_MAX_DOCUMENT_SIZE) {
		invalid(error, "a document is too large");
	} else if (fetch_part(load, descriptor, path, error)) {
		/* It has told why */
	} else if (stat(path, &st)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The file is not complete: sha256:%s is missing", hex);
	} else if (st.st_size > OCRE_OCI_MAX_DOCUMENT_SIZE) {
		invalid(error, "a document is too large");
	} else if (!(text = ocre_util_read_file(path, &size))) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The image cannot be read: %s", strerror(errno));
	}

	free(path);

	if (!text) {
		return NULL;
	}

	struct ocre_platform_sha256 *hash = ocre_platform_sha256_create();

	if (!hash || ocre_platform_sha256_update(hash, text, size) || ocre_platform_sha256_finish(hash, digest)) {
		no_memory(error);
	} else if (size != descriptor->size || memcmp(digest, descriptor->digest, sizeof(digest))) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The file is damaged: sha256:%s has another content", hex);
	} else {
		ocre_platform_sha256_destroy(hash);
		return text;
	}

	ocre_platform_sha256_destroy(hash);
	free(text);

	return NULL;
}

/* An entry for another platform is only skipped if there is one that fits */
static bool is_platform_right(const struct ocre_oci_load *load, const struct ocre_oci_index_entry *entry)
{
	return !entry->platform || !ocre_oci_platform_check(entry->platform, load->options.platforms, NULL);
}

/* Returns the size, or 0 if the file is not there */
static uint64_t get_stored_size(const struct ocre_oci_load *load, const char *name)
{
	struct stat st;

	char *path = ocre_util_path("%s/layers/%s", load->options.images_dir, name);
	const bool is_there = path && !stat(path, &st);

	free(path);

	return is_there ? (uint64_t)st.st_size : 0;
}

/* If the image is there already, only its name is needed. If a file of it is missing, it is stored again. */
static bool is_stored(const struct ocre_oci_load *load, const struct ocre_oci_index_entry *entry)
{
	char id[OCRE_OCI_IMAGE_DIR_SIZE];
	struct ocre_oci_info info;
	uint64_t size = 0;

	ocre_oci_store_get_dir(entry->descriptor.digest, id);

	bool stored = !ocre_oci_store_read_info(load->options.images_dir, id, &info);

	for (char *const *layer = info.layers; stored && layer && *layer; layer++) {
		size += get_stored_size(load, *layer);
	}

	stored = stored && size == info.size;

	for (char *const *file = info.compressed; stored && file && *file; file++) {
		stored = get_stored_size(load, *file) > 0;
	}

	ocre_oci_info_clear(&info);

	return stored;
}

/* Selecting the parts. If something is wrong with a document, everything is stored, and the end of the file finds the
 * reason. */

static int want_images(struct ocre_oci_load *load, const char *text, size_t size, bool is_first)
{
	struct ocre_oci_index index;
	int ret = 0;

	if (ocre_oci_index_parse(text, size, &index, NULL)) {
		return -1;
	}

	for (size_t i = 0; i < index.count && !ret; i++) {
		const struct ocre_oci_index_entry *entry = &index.entries[i];

		/* Only index.json can have another index in it */

		if (is_first && entry->is_signature) {
			ret = ocre_oci_wanted_add(&load->wanted, &entry->descriptor);
		} else if (entry->is_image && is_platform_right(load, entry) &&
			   (is_first ? !is_stored(load, entry) : entry->descriptor.media == OCRE_OCI_MEDIA_MANIFEST)) {
			ret = ocre_oci_wanted_add(&load->wanted, &entry->descriptor);
		}
	}

	ocre_oci_index_free(&index);

	return ret;
}

static int want_layers(struct ocre_oci_load *load, const char *text, size_t size)
{
	struct ocre_oci_manifest manifest;
	struct ocre_oci_descriptor bundle;
	uint8_t subject[OCRE_OCI_DIGEST_SIZE];

	if (!ocre_oci_signature_parse(text, size, subject, &bundle)) {
		return ocre_oci_wanted_add(&load->wanted, &bundle);
	}

	if (ocre_oci_manifest_parse(text, size, &manifest, NULL)) {
		return -1;
	}

	int ret = ocre_oci_wanted_add(&load->wanted, &manifest.config);

	for (size_t i = 0; i < manifest.layers_count && !ret; i++) {
		ret = ocre_oci_wanted_add(&load->wanted, &manifest.layers[i]);
	}

	ocre_oci_manifest_free(&manifest);

	return ret;
}

/* A layer or a config can come before the manifest that names it. Then it does not need more space. The documents that
 * name others are not looked at, because then nobody would read them. */
static void find_early_parts(struct ocre_oci_load *load)
{
	for (size_t i = 0; i < load->wanted.count; i++) {
		struct ocre_oci_wanted_part *part = &load->wanted.parts[i];
		const enum ocre_oci_media media = part->descriptor.media;
		char hex[HEX_SIZE + 1];
		struct stat st;

		if (part->has_arrived || media == OCRE_OCI_MEDIA_INDEX || media == OCRE_OCI_MEDIA_MANIFEST) {
			continue;
		}

		to_hex(part->descriptor.digest, hex);

		char *path = ocre_util_path("%s/%s", load->temporary_dir, hex);

		if (path && !stat(path, &st)) {
			ocre_oci_wanted_set_arrived(&load->wanted, part);
		}

		free(path);
	}
}

static int check_free_space(const struct ocre_oci_load *load, uint64_t size, struct ocre_error *error)
{
	uint64_t free_size;

	if (ocre_platform_get_free_space(load->options.images_dir, &free_size) || size <= free_size) {
		return 0;
	}

	ocre_error_set(error, OCRE_ERROR_FAILED,
		       "There is not enough space. The image needs %llu KB, and %llu KB are free",
		       (unsigned long long)size / 1024, (unsigned long long)free_size / 1024);

	return -1;
}

/* A part is complete, and it can name others */
static int select_parts(struct ocre_oci_load *load, struct ocre_error *error)
{
	struct ocre_oci_wanted_part *part = ocre_oci_wanted_find(&load->wanted, load->part);

	if (!part || part->has_arrived) {
		return 0;
	}

	const struct ocre_oci_descriptor descriptor = part->descriptor;
	const bool is_index = descriptor.media == OCRE_OCI_MEDIA_INDEX;

	ocre_oci_wanted_set_arrived(&load->wanted, part);

	if (!is_index && descriptor.media != OCRE_OCI_MEDIA_MANIFEST) {
		return 0;
	}

	char *text = read_document(load, &descriptor, NULL);

	load->selects = text && !(is_index ? want_images(load, text, (size_t)descriptor.size, false)
					   : want_layers(load, text, (size_t)descriptor.size));
	free(text);

	if (!load->selects) {
		return 0;
	}

	find_early_parts(load);

	return check_free_space(load, ocre_oci_wanted_get_size(&load->wanted), error);
}

/* A part can only be left out if everything that could name it is known */
static bool is_needed(const struct ocre_oci_load *load, const uint8_t *digest)
{
	return !load->selects || load->wanted.documents || ocre_oci_wanted_find(&load->wanted, digest);
}

/* Reading the file */

static int close_part(struct ocre_oci_load *load, struct ocre_error *error)
{
	const int fd = load->fd;

	load->fd = -1;

	if (load->in_index) {
		load->in_index = false;
		load->selects = !load->has_parts && !want_images(load, load->index, load->index_size, true);
	}

	if (fd < 0) {
		return 0;
	}

	if (close(fd)) {
		return not_stored(error);
	}

	return load->selects ? select_parts(load, error) : 0;
}

static int add_entry(void *context, const struct ocre_oci_file *file, struct ocre_error *error)
{
	struct ocre_oci_load *load = context;
	char text[OCRE_OCI_DIGEST_TEXT_SIZE + 1];
	const char *path = file->path;

	if (close_part(load, error)) {
		return -1;
	}

	if (!strncmp(path, "./", 2)) {
		path += 2;
	}

	if (file->type != OCRE_OCI_FILE) {
		return 0;
	}

	if (!strcmp(path, "index.json")) {
		if (load->index || file->size > OCRE_OCI_MAX_DOCUMENT_SIZE) {
			return invalid(error, load->index ? "it has two index.json" : "index.json is too large");
		}

		load->index = calloc(1, (size_t)file->size + 1);
		load->in_index = true;

		return load->index ? 0 : no_memory(error);
	}

	if (!strcmp(path, "manifest.json")) {
		load->is_old_docker = true;
		return 0;
	}

	/* Nothing else is stored, so no name in the file can become a path here */

	if (strncmp(path, BLOBS, strlen(BLOBS)) || strlen(path) != strlen(BLOBS) + HEX_SIZE) {
		return 0;
	}

	snprintf(text, sizeof(text), "sha256:%s", path + strlen(BLOBS));
	if (ocre_oci_digest_parse(text, load->part)) {
		return 0;
	}

	load->has_parts = true;

	if (!is_needed(load, load->part)) {
		return 0;
	}

	char *target = ocre_util_path("%s/%s", load->temporary_dir, path + strlen(BLOBS));
	if (!target) {
		return no_memory(error);
	}

	load->fd = open(target, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	free(target);

	/* ocre_oci_load_destroy() closes the file */

	return load->fd < 0 || ocre_platform_reserve_space(load->fd, file->size) ? not_stored(error) : 0;
}

static int write_all(int fd, const void *data, size_t size)
{
	const char *bytes = data;

	while (size) {
		const ssize_t written = write(fd, bytes, size);

		if (written < 0 && errno == EINTR) {
			continue;
		}

		if (written <= 0) {
			errno = written ? errno : ENOSPC;
			return -1;
		}

		bytes += written;
		size -= (size_t)written;
	}

	return 0;
}

static int add_content(void *context, const void *data, size_t size, struct ocre_error *error)
{
	struct ocre_oci_load *load = context;

	if (load->in_index) {
		/* The size in the header was checked */

		memcpy(load->index + load->index_size, data, size);
		load->index_size += size;
	} else if (load->fd >= 0 && write_all(load->fd, data, size)) {
		return not_stored(error);
	}

	return 0;
}

static void report_invalid(void *context, const char *problem, struct ocre_error *error)
{
	(void)context;
	invalid(error, problem);
}

static int too_large(void *context, struct ocre_error *error)
{
	(void)context;

	return invalid(error, "it is too large");
}

static int create_temporary_dir(struct ocre_oci_load *load, struct ocre_error *error)
{
	/* Several can be read at the same time. A random name would not work on a device without random numbers. */

	for (int i = 0; i < MAX_TEMPORARY_DIRS; i++) {
		free(load->temporary_dir);
		load->temporary_dir = ocre_util_path("%s/.load-%d", load->options.images_dir, i);
		if (!load->temporary_dir) {
			return no_memory(error);
		}

		/* The settings can have secrets in the environment variables */

		if (!mkdir(load->temporary_dir, 0700)) {
			return 0;
		}

		if (errno != EEXIST) {
			break;
		}
	}

	not_stored(error);

	/* It is not ours */

	free(load->temporary_dir);
	load->temporary_dir = NULL;

	return -1;
}

struct ocre_oci_load *ocre_oci_load_create(const struct ocre_oci_load_options *options, struct ocre_error *error)
{
	struct ocre_oci_load *load = calloc(1, sizeof(*load));

	if (!load) {
		no_memory(error);
		return NULL;
	}

	const struct ocre_oci_tar_options tar_options = {
		.max_size = INT64_MAX,
		.entry = add_entry,
		.content = add_content,
		.invalid = report_invalid,
		.too_large = too_large,
		.context = load,
	};

	load->options = *options;
	load->options.name = NULL;
	load->options.images_dir = load->images_dir = strdup(options->images_dir);
	load->platforms = ocre_util_string_array_deep_dup((const char **)options->platforms);
	load->options.platforms = (const char *const *)load->platforms;
	load->formats = options->formats ? ocre_util_string_array_deep_dup((const char **)options->formats) : NULL;
	load->options.formats = (const char *const *)load->formats;
	load->fd = -1;

	if (!load->images_dir || !load->platforms || (options->formats && !load->formats)) {
		no_memory(error);
		ocre_oci_load_destroy(load);
		return NULL;
	}

	const bool needs_keys = ocre_oci_keys_are_required();

	/* If they are not required, they only choose which signatures are kept */

	if ((options->name && !(load->name = ocre_oci_reference_get_name(options->name, error))) ||
	    (ocre_oci_keys_read(options->config_dir, &load->keys, needs_keys ? error : NULL) && needs_keys)) {
		ocre_oci_load_destroy(load);
		return NULL;
	}

	load->tar = ocre_oci_tar_create(&tar_options);
	if (!load->tar) {
		no_memory(error);
	}

	if (!load->tar || create_temporary_dir(load, error)) {
		ocre_oci_load_destroy(load);
		return NULL;
	}

	return load;
}

int ocre_oci_load_write(struct ocre_oci_load *load, const void *data, size_t size, struct ocre_error *error)
{
	return ocre_oci_tar_write(load->tar, data, size, error);
}

/* Storing the images */

static int write_output(void *context, const void *data, size_t size)
{
	const int *fd = context;

	return *fd < 0 ? 0 : write_all(*fd, data, size);
}

static int read_input(int fd, struct ocre_oci_layer *layer, struct ocre_error *error)
{
	ssize_t count;
	int ret = 0;
	char *buffer = malloc(READ_SIZE);

	if (!buffer) {
		return no_memory(error);
	}

	while (!ret && (count = read(fd, buffer, READ_SIZE))) {
		if (count < 0) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The image cannot be read: %s", strerror(errno));
			ret = -1;
		} else if (ocre_oci_layer_write(layer, buffer, (size_t)count, error)) {
			ret = -1;
		}
	}

	free(buffer);

	return ret ? ret : ocre_oci_layer_finish(layer, error);
}

/* Check a layer, add its files to the table, and unpack it to new_path if that is not NULL */
static int check_layer(const struct ocre_oci_load *load, struct image *image, unsigned int index,
		       const struct ocre_oci_descriptor *descriptor, const char *path, const char *new_path,
		       struct ocre_error *error)
{
	int output = -1;
	const struct ocre_oci_layer_options options = {
		.descriptor = descriptor,
		.diff_id = image->config.diff_ids ? image->config.diff_ids[index] : NULL,
		.max_size = load->options.max_size,
		.index = index,
		.files = &image->files,
		.write = write_output,
		.context = &output,
	};
	int ret = -1;

	const int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		if (errno == ENOENT) {
			ocre_error_set(error, OCRE_ERROR_FAILED,
				       "The file is not complete: layer %u of the image is missing", index + 1);
		} else {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The image cannot be read: %s", strerror(errno));
		}

		return -1;
	}

	if (new_path) {
		output = open(new_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	}

	if (new_path && output < 0) {
		not_stored(error);
	} else {
		struct ocre_oci_layer *layer = ocre_oci_layer_create(&options, error);

		ret = layer ? read_input(fd, layer, error) : -1;
		ocre_oci_layer_destroy(layer);
	}

	if (output >= 0) {
		if (!ret && fsync(output)) {
			ret = not_stored(error);
		}

		if (close(output) && !ret) {
			ret = not_stored(error);
		}
	}

	close(fd);

	return ret;
}

/* A file that is complete, but maybe not on the disk */
static int move_file(const char *path, const char *new_path, struct ocre_error *error)
{
	const int fd = open(path, O_RDWR | O_CLOEXEC);

	if (fd < 0 || fsync(fd)) {
		not_stored(error);

		if (fd >= 0) {
			close(fd);
		}

		return -1;
	}

	close(fd);

	return rename(path, new_path) ? not_stored(error) : 0;
}

/* A layer that is there can be damaged. Then the one of the file replaces it. */
static bool is_intact(const char *path, const uint8_t *digest)
{
	uint8_t found[OCRE_OCI_DIGEST_SIZE];
	ssize_t count = -1;

	const int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return false;
	}

	char *buffer = malloc(READ_SIZE);
	struct ocre_platform_sha256 *hash = ocre_platform_sha256_create();

	while (buffer && hash && (count = read(fd, buffer, READ_SIZE)) > 0) {
		if (ocre_platform_sha256_update(hash, buffer, (size_t)count)) {
			count = -1;
			break;
		}
	}

	const bool intact =
		!count && !ocre_platform_sha256_finish(hash, found) && !memcmp(found, digest, sizeof(found));

	ocre_platform_sha256_destroy(hash);
	free(buffer);
	close(fd);

	return intact;
}

static bool was_moved(const struct ocre_oci_load *load, const uint8_t *digest, const char *hex)
{
	for (size_t i = 0; i < load->moved_count; i++) {
		if (!memcmp(load->moved[i].digest, digest, OCRE_OCI_DIGEST_SIZE) && !strcmp(load->moved[i].hex, hex)) {
			return true;
		}
	}

	return false;
}

static int add_moved(struct ocre_oci_load *load, const uint8_t *digest, const char *hex, struct ocre_error *error)
{
	struct moved_layer *moved = realloc(load->moved, (load->moved_count + 1) * sizeof(*moved));

	if (!moved) {
		return no_memory(error);
	}

	load->moved = moved;
	moved = &moved[load->moved_count++];
	memcpy(moved->digest, digest, sizeof(moved->digest));
	strcpy(moved->hex, hex);

	return 0;
}

/* A layer that is here does not have to be fetched, but its files are not known, so it is read again. For that, it has
 * to be the same as in the registry. Returns its path, to be freed, or NULL if there is no memory.
 */
static char *get_stored_path(const struct ocre_oci_load *load, const struct ocre_oci_descriptor *descriptor)
{
	char hex[HEX_SIZE + 1];

	to_hex(descriptor->digest, hex);

	return ocre_util_path("%s/layers/%s%s", load->options.images_dir, hex,
			      descriptor->media == OCRE_OCI_MEDIA_TAR_GZIP ? ".gz" : "");
}

/* Get the layers that are not here. Before the first one, check that there is space for all of them. */
static int fetch_layers(const struct ocre_oci_load *load, const struct image *image, struct ocre_error *error)
{
	int ret = 0;
	struct ocre_oci_wanted missing = {0};

	/* The tar file has a maximum, and one that is compressed is smaller */

	for (unsigned int i = 0; i < image->manifest.layers_count; i++) {
		if (image->manifest.layers[i].size > load->options.max_size) {
			ocre_error_set(error, OCRE_ERROR_FAILED,
				       "The image is not valid: layer %u is larger than %llu bytes", i + 1,
				       (unsigned long long)load->options.max_size);
			return -1;
		}
	}

	for (unsigned int i = 0; i < image->manifest.layers_count && !ret; i++) {
		const struct ocre_oci_descriptor *layer = &image->manifest.layers[i];
		char *stored = get_stored_path(load, layer);

		if (!stored || (!is_intact(stored, layer->digest) && ocre_oci_wanted_add(&missing, layer))) {
			ret = no_memory(error);
		}

		free(stored);
	}

	ret = ret ? ret : check_free_space(load, ocre_oci_wanted_get_size(&missing), error);

	for (size_t i = 0; i < missing.count && !ret; i++) {
		char hex[HEX_SIZE + 1];

		to_hex(missing.parts[i].descriptor.digest, hex);

		char *path = ocre_util_path("%s/%s", load->temporary_dir, hex);

		ret = path ? fetch_part(load, &missing.parts[i].descriptor, path, error) : no_memory(error);
		free(path);
	}

	ocre_oci_wanted_clear(&missing);

	return ret;
}

/* The part of the file goes into the storage */
static int store_new_layer(struct ocre_oci_load *load, struct image *image, unsigned int index, const char *target,
			   const char *compressed, struct ocre_error *error)
{
	const struct ocre_oci_descriptor *descriptor = &image->manifest.layers[index];
	const bool is_gzip = descriptor->media == OCRE_OCI_MEDIA_TAR_GZIP;
	const char *hex = image->info.layers[index];
	char blob[HEX_SIZE + 1];
	struct stat st;
	int ret = -1;

	to_hex(descriptor->digest, blob);

	char *source = ocre_util_path("%s/%s", load->temporary_dir, blob);

	if (source && load->options.fetch && stat(source, &st)) {
		/* It was not fetched, because it is here */

		free(source);
		source = get_stored_path(load, descriptor);
	}

	char *unpacked = ocre_util_path("%s/.%s", load->temporary_dir, hex);

	if (!source || !unpacked) {
		no_memory(error);
	} else {
		const bool exists =
			is_intact(target, image->config.diff_ids ? image->config.diff_ids[index] : descriptor->digest);

		ret = check_layer(load, image, index, descriptor, source, is_gzip && !exists ? unpacked : NULL, error);

		if (!ret && !exists) {
			ret = move_file(is_gzip ? unpacked : source, target, error);
		}

		if (!ret && compressed && !is_intact(compressed, descriptor->digest)) {
			ret = move_file(source, compressed, error);
		}
	}

	free(source);
	free(unpacked);

	return ret ? ret : add_moved(load, descriptor->digest, hex, error);
}

/* Another image of the file has this layer too, or this one has it twice. Only its names are still needed. */
static int read_moved_layer(const struct ocre_oci_load *load, struct image *image, unsigned int index,
			    const char *target, struct ocre_error *error)
{
	struct ocre_oci_descriptor descriptor = image->manifest.layers[index];

	if (descriptor.media == OCRE_OCI_MEDIA_TAR_GZIP && image->config.diff_ids) {
		descriptor.media = OCRE_OCI_MEDIA_TAR;
		descriptor.size = get_stored_size(load, image->info.layers[index]);
		memcpy(descriptor.digest, image->config.diff_ids[index], sizeof(descriptor.digest));
	}

	return check_layer(load, image, index, &descriptor, target, NULL, error);
}

static int store_layer(struct ocre_oci_load *load, struct image *image, unsigned int index, struct ocre_error *error)
{
	const struct ocre_oci_descriptor *descriptor = &image->manifest.layers[index];
	const bool is_gzip = descriptor->media == OCRE_OCI_MEDIA_TAR_GZIP;
	const char *images_dir = load->options.images_dir;
	char **names = image->info.compressed;
	char blob[HEX_SIZE + 1];
	char hex[HEX_SIZE + 1];
	char *compressed = NULL;
	struct stat st;
	int ret = -1;

	/* It is stored under the digest of what is in it, so it is there only once. The same content can be compressed
	 * in several ways, so that file has its own digest.
	 */

	to_hex(descriptor->digest, blob);
	to_hex(image->config.diff_ids ? image->config.diff_ids[index] : descriptor->digest, hex);

	char *target = ocre_util_path("%s/layers/%s", images_dir, hex);
	const bool keep = is_gzip && load->options.keep_compressed;

	image->info.layers[index] = strdup(hex);

	if (keep) {
		while (*names) {
			names++;
		}

		*names = ocre_util_path("%s.gz", blob);
		compressed = ocre_util_path("%s/layers/%s.gz", images_dir, blob);
	}

	if (!target || !image->info.layers[index] || (keep && (!*names || !compressed))) {
		no_memory(error);
	} else {
		ret = was_moved(load, descriptor->digest, hex)
			      ? read_moved_layer(load, image, index, target, error)
			      : store_new_layer(load, image, index, target, compressed, error);

		if (!ret && stat(target, &st)) {
			ret = not_stored(error);
		}

		if (!ret) {
			image->info.size += (uint64_t)st.st_size;
		}
	}

	free(target);
	free(compressed);

	return ret;
}

/* The files that the container can need besides its program. Without any, nobody has to read the names again. */
static uint64_t count_others(const struct ocre_oci_files *files, const struct ocre_oci_file *program)
{
	uint64_t count = 0;

	for (size_t i = 0; i < files->count; i++) {
		const struct ocre_oci_file *file = &files->files[i];
		const size_t len = strlen(file->path);
		const bool is_above = file->type == OCRE_OCI_DIRECTORY && !strncmp(program->path, file->path, len) &&
				      program->path[len] == '/';

		count += file != program && !is_above;
	}

	return count;
}

/* Find the program, and check that it is one */
static int find_program(const struct ocre_oci_load *load, struct image *image, struct ocre_error *error)
{
	struct ocre_oci_info *info = &image->info;
	unsigned int layer = 0;
	uint64_t offset = 0;
	uint64_t size = info->size;

	if (!image->manifest.is_artifact) {
		/* It could have too many directories, and a container is too late to find out */

		if (ocre_oci_files_complete(&image->files, error)) {
			return -1;
		}

		const struct ocre_oci_file *file = ocre_oci_program_find(&image->files, image->config.program, error);

		if (!file) {
			return -1;
		}

		info->others = count_others(&image->files, file);
		layer = file->layer;
		offset = file->offset;
		size = file->size;
	}

	info->program_offset = offset;
	info->program_size = size;
	info->program_layer = strdup(info->layers[layer]);

	char *path = ocre_util_path("%s/layers/%s", load->options.images_dir, info->layers[layer]);
	if (!path || !info->program_layer) {
		free(path);
		return no_memory(error);
	}

	const int rc = ocre_oci_program_read(path, offset, size, image->config.program ? image->config.program : "",
					     info->platform, error);

	free(path);

	return rc;
}

static int copy_text(char **target, const char *text)
{
	*target = text ? strdup(text) : NULL;

	return text && !*target ? -1 : 0;
}

static int copy_list(char ***target, char *const *list)
{
	*target = list ? ocre_util_string_array_deep_dup((const char **const)list) : NULL;

	return list && !*target ? -1 : 0;
}

/* The labels are one list in the config: a name, and then its value. The needs have a list of their own. */
static int copy_labels(struct ocre_oci_info *info, char *const *labels)
{
	size_t count = 0;
	size_t needs = 0;
	size_t others = 0;

	while (labels && labels[count]) {
		count += 2;
	}

	info->needs = calloc(count / 2 + 1, sizeof(char *));
	info->labels = calloc(count / 2 + 1, sizeof(char *));

	if (!info->needs || !info->labels) {
		return -1;
	}

	for (size_t i = 0; i < count; i += 2) {
		const char *name = labels[i];
		char **item = &info->labels[others];

		if (!strcmp(name, LABEL_PREFIX "runtime") || !strcmp(name, LABEL_PREFIX "aot")) {
			continue;
		}

		if (!strncmp(name, NEED_PREFIX, strlen(NEED_PREFIX))) {
			/* An empty one has only removed the need of the image below */

			if (!*labels[i + 1]) {
				continue;
			}

			name += strlen(NEED_PREFIX);
			item = &info->needs[needs++];
		} else {
			others++;
		}

		*item = ocre_util_path("%s=%s", name, labels[i + 1]);
		if (!*item) {
			return -1;
		}
	}

	return 0;
}

static int make_info(struct image *image, struct ocre_error *error)
{
	const struct ocre_oci_config *config = &image->config;
	struct ocre_oci_info *info = &image->info;

	/* An artifact does not have to say its platform. Then it is the usual one. */

	const char *platform = config->platform ? config->platform : DEFAULT_PLATFORM;

	info->layers = calloc(image->manifest.layers_count + 1, sizeof(char *));
	info->compressed = calloc(image->manifest.layers_count + 1, sizeof(char *));

	if (!info->layers || !info->compressed || copy_text(&info->platform, platform) ||
	    copy_text(&info->created, config->created) || copy_text(&info->runtime, config->runtime) ||
	    copy_text(&info->aot, config->aot) || copy_text(&info->workdir, config->workdir) ||
	    copy_text(&info->program, config->program) || copy_list(&info->entrypoint, config->entrypoint) ||
	    copy_list(&info->command, config->command) || copy_list(&info->environment, config->environment) ||
	    copy_list(&info->volumes, config->volumes) || copy_list(&info->ports, config->ports) ||
	    copy_labels(info, config->labels)) {
		return no_memory(error);
	}

	return 0;
}

/* The file with the settings is the last one: with it, the directory is an image */
static int write_directory(const char *dir, const struct image *image, struct ocre_error *error)
{
	size_t size;
	int ret = -1;

	if (ocre_util_create_directory(dir, error)) {
		return -1;
	}

	char *info = ocre_oci_info_encode(&image->info, &size);
	if (!info) {
		return no_memory(error);
	}

	if ((!image->index || !ocre_util_replace_file(dir, "index", image->index, image->index_size)) &&
	    !ocre_util_replace_file(dir, "manifest", image->manifest_text, (size_t)image->descriptor.size) &&
	    !ocre_util_replace_file(dir, "config", image->config_text, (size_t)image->manifest.config.size) &&
	    (!image->signatures->text ||
	     !ocre_util_replace_file(dir, "signature", image->signatures->text, image->signatures->size)) &&
	    !ocre_util_replace_file(dir, "info", info, size)) {
		ret = 0;
	} else {
		not_stored(error);
	}

	free(info);

	return ret;
}

static void free_image(struct image *image)
{
	free(image->index);
	free(image->manifest_text);
	free(image->config_text);
	free(image->platform);
	ocre_oci_manifest_free(&image->manifest);
	ocre_oci_config_free(&image->config);
	ocre_oci_files_free(&image->files);
	ocre_oci_info_clear(&image->info);
}

static int read_config(const struct ocre_oci_load *load, struct image *image, struct ocre_error *error)
{
	image->manifest_text = read_document(load, &image->descriptor, error);
	if (!image->manifest_text ||
	    ocre_oci_manifest_parse(image->manifest_text, (size_t)image->descriptor.size, &image->manifest, error)) {
		return -1;
	}

	image->config_text = read_document(load, &image->manifest.config, error);
	if (!image->config_text || ocre_oci_config_parse(image->config_text, (size_t)image->manifest.config.size,
							 &image->manifest, image->platform, &image->config, error)) {
		return -1;
	}

	return 0;
}

static int check_platform(const struct ocre_oci_load *load, const struct image *image, struct ocre_error *error)
{
	const struct ocre_oci_config *config = &image->config;

	/* An artifact is decided by its file, because some tools write a wrong platform */

	if (image->manifest.is_artifact) {
		return 0;
	}

	if (ocre_oci_platform_check(config->platform, load->options.platforms, error)) {
		return -1;
	}

	return load->options.formats && ocre_oci_is_compiled(config->platform)
		       ? ocre_oci_format_check(config->aot, load->options.formats, error)
		       : 0;
}

static int store_image(struct ocre_oci_load *load, struct image *image, const char *dir, struct ocre_error *error)
{
	if (read_config(load, image, error) || check_platform(load, image, error) || make_info(image, error)) {
		return -1;
	}

	for (size_t i = 0; i < image->manifest.layers_count; i++) {
		if (store_layer(load, image, (unsigned int)i, error)) {
			return -1;
		}
	}

	if (find_program(load, image, error)) {
		return -1;
	}

	/* The names of the layers have to be on the disk before the image is */

	char *layers_dir = ocre_util_path("%s/layers", load->options.images_dir);
	if (!layers_dir) {
		return no_memory(error);
	}

	ocre_util_sync_directory(layers_dir);
	free(layers_dir);

	return write_directory(dir, image, error);
}

/* Only the config has the format of a compiled program. If something is not valid, this is found out later. */
static bool has_right_format(const struct ocre_oci_load *load, const struct ocre_oci_index_entry *entry)
{
	struct image image = {.descriptor = entry->descriptor};
	const bool right = !read_config(load, &image, NULL) && !check_platform(load, &image, NULL);

	free_image(&image);

	return right;
}

/* There can be several compiled programs for one platform, for other versions of the runtime engine, and a portable one
 */
static const struct ocre_oci_index_entry *select_entry(const struct ocre_oci_load *load,
						       const struct ocre_oci_index *index, struct ocre_error *error)
{
	for (const char *const *platform = load->options.platforms; *platform; platform++) {
		const bool is_compiled = ocre_oci_is_compiled(*platform);

		for (size_t i = 0; i < index->count; i++) {
			const struct ocre_oci_index_entry *entry = &index->entries[i];

			if (entry->is_image && entry->platform && !strcmp(entry->platform, *platform) &&
			    (!is_compiled || has_right_format(load, entry))) {
				return entry;
			}
		}
	}

	/* None is right, so this one gives the reason */

	return ocre_oci_index_select(index, load->options.platforms, error);
}

/* Go from an entry of index.json to the manifest, if there is another index between them */
static int find_manifest(const struct ocre_oci_load *load, const struct ocre_oci_index_entry *entry,
			 struct image *image, struct ocre_error *error)
{
	struct ocre_oci_index index;
	int ret = -1;

	image->descriptor = entry->descriptor;

	if (entry->descriptor.media != OCRE_OCI_MEDIA_INDEX) {
		return copy_text(&image->platform, entry->platform) ? no_memory(error) : 0;
	}

	image->index = read_document(load, &entry->descriptor, error);
	image->index_size = (size_t)entry->descriptor.size;

	if (!image->index || ocre_oci_index_parse(image->index, image->index_size, &index, error)) {
		return -1;
	}

	const struct ocre_oci_index_entry *selected = select_entry(load, &index, error);

	if (selected && selected->descriptor.media == OCRE_OCI_MEDIA_INDEX) {
		invalid(error, "an index has another index in it");
	} else if (selected) {
		image->descriptor = selected->descriptor;
		ret = copy_text(&image->platform, selected->platform) ? no_memory(error) : 0;
	}

	ocre_oci_index_free(&index);

	return ret;
}

/* Some programs only write the tag into the file */
static bool is_name(const char *text)
{
	return text && strpbrk(text, "/:");
}

/* The digest is the same, so everything is the same. But it can be the one of an index with several platforms, and only
 * the program for one of them is here. A container could use it, so this does not replace it.
 */
static int check_stored(const struct ocre_oci_load *load, const char *dir, struct ocre_error *error)
{
	int ret = -1;
	struct ocre_oci_info info;

	if (ocre_oci_store_read_info(load->options.images_dir, dir, &info)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The image that is here cannot be read: %s", strerror(errno));
	} else if (info.program && info.platform &&
		   (ocre_oci_platform_check(info.platform, load->options.platforms, NULL) ||
		    (load->options.formats && ocre_oci_is_compiled(info.platform) &&
		     ocre_oci_format_check(info.aot, load->options.formats, NULL)))) {
		ocre_error_set(error, OCRE_ERROR_EXISTS,
			       "This image is already here, with the program for '%s'. Remove it first", info.platform);
	} else {
		ret = 0;
	}

	ocre_oci_info_clear(&info);

	return ret;
}

static bool has_info(const char *dir)
{
	struct stat st;

	char *path = ocre_util_path("%s/info", dir);
	const bool exists = path && !stat(path, &st);

	free(path);

	return exists;
}

/* It was here when the list of the file arrived, so its parts were not stored */
static bool was_left_out(const struct ocre_oci_load *load, const struct ocre_oci_index_entry *entry)
{
	return load->selects && !ocre_oci_wanted_find(&load->wanted, entry->descriptor.digest);
}

/* Signatures */

#ifdef OCRE_PLATFORM_HAS_ECDSA

/* Get the bundle of a signature, if it is for this image */
static int read_signature(const struct ocre_oci_load *load, const struct ocre_oci_index_entry *entry,
			  const uint8_t *digest, struct ocre_oci_signatures *signatures, struct ocre_error *error)
{
	struct ocre_oci_descriptor descriptor;
	uint8_t subject[OCRE_OCI_DIGEST_SIZE];
	char *manifest = read_document(load, &entry->descriptor, error);

	if (!manifest) {
		return -1;
	}

	const bool found = !ocre_oci_signature_parse(manifest, (size_t)entry->descriptor.size, subject, &descriptor) &&
			   !memcmp(subject, digest, sizeof(subject));

	free(manifest);

	char *bundle = found ? read_document(load, &descriptor, error) : NULL;
	int ret = found && !bundle ? -1 : 0;

	if (bundle && ocre_oci_signatures_add(signatures, bundle, (size_t)descriptor.size)) {
		ret = no_memory(error);
	}

	free(bundle);

	return ret;
}

/* Add the ones of another list, as long as there is room. Returns 0 on success, -1 if there is not enough memory */
static int add_signatures(struct ocre_oci_signatures *signatures, const struct ocre_oci_signatures *others)
{
	int ret = 0;

	for (size_t i = 0; i < others->size && !ret && signatures->count < OCRE_OCI_MAX_SIGNATURES;
	     i += strlen(others->text + i) + 1) {
		ret = ocre_oci_signatures_add(signatures, others->text + i, strlen(others->text + i));
	}

	return ret;
}

/* The signatures that do not count, and why. They are kept too: another key can come later, or replace this one, and
 * the image can go to another device.
 */
struct other_signatures {
	struct ocre_oci_signatures list;
	enum ocre_oci_signature_result best;
	struct ocre_error problem; /* Why one could not be read */
};

/* Look for the signatures of an image. The ones of a trusted key are the first that are kept. */
static void search_signatures(struct ocre_oci_load *load, const struct ocre_oci_index *index, const uint8_t *digest,
			      struct other_signatures *others)
{
	int searched = 0;

	for (size_t i = 0; i < index->count && searched < MAX_SEARCHED; i++) {
		struct ocre_oci_signatures one = {0};

		if (!index->entries[i].is_signature) {
			continue;
		}

		if (load->signatures.count + others->list.count >= OCRE_OCI_MAX_SIGNATURES &&
		    (load->signatures.count || !load->keys.count)) {
			break;
		}

		searched++;

		/* If one cannot be read, another one can still be right */

		(void)read_signature(load, &index->entries[i], digest, &one, &others->problem);

		const enum ocre_oci_signature_result result =
			load->keys.count ? ocre_oci_signatures_check(&one, digest, &load->keys, NULL)
					 : OCRE_OCI_NOT_SIGNED;

		/* Without enough memory, it is not possible to tell more */

		if (others->best != OCRE_OCI_NOT_CHECKED && (result == OCRE_OCI_NOT_CHECKED || result < others->best)) {
			others->best = result;
		}

		if (add_signatures(result == OCRE_OCI_SIGNED ? &load->signatures : &others->list, &one)) {
			no_memory(&others->problem);
		}

		ocre_oci_signatures_free(&one);
	}
}

static int read_stored_signatures(struct ocre_oci_load *load, const uint8_t *digest, struct ocre_error *error)
{
	char dir[OCRE_OCI_IMAGE_DIR_SIZE];

	ocre_oci_store_get_dir(digest, dir);

	if (ocre_oci_signatures_read(load->options.images_dir, dir, &load->signatures)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The image that is here cannot be read: %s", strerror(errno));
		return -1;
	}

	return 0;
}

/* Ask the registry. Each question takes a while on a small device, and "ocre save" is not for it, so there this is only
 * done if there is a key.
 */
static int find_signatures(const struct ocre_oci_load *load, const uint8_t *digest, size_t *next,
			   struct ocre_oci_index *index, struct ocre_error *error)
{
	char *text = NULL;
	size_t size = 0;
	int ret = 0;
	const bool needed = ocre_oci_keys_are_required();

	if (needed) {
		ret = load->options.find_signatures(load->options.fetch_context, digest, true, next, &text, &size,
						    error);
	} else if (load->keys.count || load->options.keep_compressed) {
		(void)load->options.find_signatures(load->options.fetch_context, digest, load->keys.count > 0, next,
						    &text, &size, NULL);
	}

	/* If somebody needs it, tell what is wrong with it, or that there is not enough memory */

	if (text && ocre_oci_index_parse(text, size, index, needed ? error : NULL)) {
		*index = (struct ocre_oci_index){0};
		ret = needed ? -1 : 0;
	}

	free(text);

	return ret;
}

/* Without a valid signature, tell why the image is refused. Otherwise, keep also the ones that do not count. */
static int finish_signatures(struct ocre_oci_load *load, const struct other_signatures *others, int ret,
			     struct ocre_error *error)
{
	const struct ocre_error *problem = &others->problem;

	if (load->signatures.count || !ocre_oci_keys_are_required()) {
		/* The image can be used without them */

		return add_signatures(&load->signatures, &others->list) ? 1 : 0;
	}

	if (!ret && !problem->text) {
		return ocre_oci_signature_explain(others->best, error);
	}

	ocre_error_set(error, problem->code, "%s", problem->text ? problem->text : "There is not enough memory");

	return -1;
}

/* Get the signatures of an image, and check them if this is required. The index is the one of the file, or NULL
 * for a registry.
 */
static int get_signatures(struct ocre_oci_load *load, const struct ocre_oci_index_entry *entry,
			  const struct ocre_oci_index *index, struct ocre_error *error)
{
	const uint8_t *digest = entry->descriptor.digest;
	struct other_signatures others = {.best = OCRE_OCI_NOT_SIGNED};
	size_t next = 0;
	int ret;

	ocre_oci_signatures_free(&load->signatures);
	load->has_new_signatures = false;

	/* The image can be here already, and somebody has signed it later, or trusts another key now */

	if (is_stored(load, entry)) {
		if (read_stored_signatures(load, digest, error)) {
			return -1;
		}

		const enum ocre_oci_signature_result result =
			load->keys.count ? ocre_oci_signatures_check(&load->signatures, digest, &load->keys, NULL)
			: load->signatures.count > 0 ? OCRE_OCI_SIGNED
						     : OCRE_OCI_NOT_SIGNED;

		if (result == OCRE_OCI_SIGNED) {
			return 0;
		}

		others.best = result;
		others.list = load->signatures;
		load->signatures = (struct ocre_oci_signatures){0};
	}

	const size_t stored_size = others.list.size;

	/* The registry can have a signature that its mirror does not have */

	do {
		struct ocre_oci_index found = {0};

		ocre_error_clear(&others.problem);
		ret = index ? 0 : find_signatures(load, digest, &next, &found, &others.problem);

		if (!ret) {
			search_signatures(load, index ? index : &found, digest, &others);
		}

		ocre_oci_index_free(&found);
	} while (load->keys.count && !load->signatures.count && next);

	const bool is_new = load->signatures.count || others.list.size > stored_size;

	ret = finish_signatures(load, &others, ret, error);
	load->has_new_signatures = is_new && !ret;
	ocre_oci_signatures_free(&others.list);
	ocre_error_clear(&others.problem);

	return ret < 0 ? -1 : 0;
}

#else

/* They are not kept, also not for "ocre save" */
static int get_signatures(struct ocre_oci_load *load, const struct ocre_oci_index_entry *entry,
			  const struct ocre_oci_index *index, struct ocre_error *error)
{
	(void)load;
	(void)entry;
	(void)index;
	(void)error;

	return 0;
}

#endif

/* The memory of a small device can be in many pieces, so only an allocation tells if the program fits. It is loaded
 * later, and there can be more memory then. So this is not an error.
 */
static void check_memory(const struct ocre_oci_load *load, const char *id)
{
	struct ocre_oci_info info;

	if (!load->options.warning) {
		return;
	}

	if (!ocre_oci_store_read_info(load->options.images_dir, id, &info) && info.program) {
		void *program = info.program_size < SIZE_MAX ? ocre_platform_malloc(info.program_size + 1) : NULL;

		if (!program) {
			char text[96];

			snprintf(text, sizeof(text),
				 "The program has %llu KB, and no free block of memory is large enough",
				 (unsigned long long)(info.program_size + 1023) / 1024);
			load->options.warning(load->options.context, text);
		}

		ocre_platform_free(program);
	}

	ocre_oci_info_clear(&info);
}

static int load_entry(struct ocre_oci_load *load, const struct ocre_oci_index *index,
		      const struct ocre_oci_index_entry *entry, struct ocre_error *error)
{
	struct image image = {.signatures = &load->signatures};
	char id[OCRE_OCI_IMAGE_DIR_SIZE];
	bool is_new = false;
	int ret = -1;

	if (!load->name && !load->options.nameless && !is_name(entry->name)) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The image in the file has no name. Give it one with '-t NAME'");
		return -1;
	}

	ocre_oci_store_get_dir(entry->descriptor.digest, id);

	const bool nameless = load->options.nameless;
	char *name = nameless	  ? NULL
		     : load->name ? strdup(load->name)
				  : ocre_oci_reference_get_name(entry->name, error);
	char *dir = ocre_util_path("%s/%s", load->options.images_dir, id);

	if ((!name && !nameless) || !dir) {
		if (!dir || load->name) {
			no_memory(error);
		}
	} else if (!load->is_fetched && get_signatures(load, entry, index, error)) {
		/* It has told why. For a registry, this was done before the layers. */
	} else if (is_stored(load, entry)) {
		ret = check_stored(load, id, error);

		if (!ret && load->has_new_signatures &&
		    ocre_util_replace_file(dir, "signature", load->signatures.text, load->signatures.size)) {
			ret = not_stored(error);
		}
	} else if (was_left_out(load, entry)) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "Somebody has removed the image in the meantime. Load it again");
	} else {
		is_new = !has_info(dir);
		ret = find_manifest(load, entry, &image, error) || store_image(load, &image, dir, error) ? -1 : 0;

		if (ret) {
			/* Also the layers that were already stored. If this fails, the next one that cleans removes
			 * them. */

			(void)ocre_oci_store_clean(load->options.images_dir, false);
		}
	}

	if (!ret && name && ocre_oci_names_set(load->options.images_dir, name, entry->descriptor.digest)) {
		ret = not_stored(error);

		/* Nobody would find it without its name, and it needs space */

		if (is_new) {
			(void)ocre_oci_store_remove(load->options.images_dir, entry->descriptor.digest, NULL);
		}
	}

	if (!ret) {
		check_memory(load, id);
	}

	if (!ret && load->options.loaded) {
		char digest[OCRE_OCI_DIGEST_TEXT_SIZE + 1] = "sha256:";

		to_hex(entry->descriptor.digest, digest + strlen(digest));
		load->options.loaded(load->options.context, name, digest);
	}

	free_image(&image);
	free(name);
	free(dir);

	return ret;
}

static int load_images(struct ocre_oci_load *load, const struct ocre_oci_index *index, struct ocre_error *error)
{
	size_t count = 0;

	for (size_t i = 0; i < index->count; i++) {
		count += index->entries[i].is_image && is_platform_right(load, &index->entries[i]);
	}

	if (!count) {
		/* This says which platforms there are */

		ocre_oci_index_select(index, load->options.platforms, error);
		return -1;
	}

	if (count > 1 && load->name) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The file has %zu images, so they cannot get one name", count);
		return -1;
	}

	for (size_t i = 0; i < index->count; i++) {
		const struct ocre_oci_index_entry *entry = &index->entries[i];

		if (entry->is_image && is_platform_right(load, entry) && load_entry(load, index, entry, error)) {
			return -1;
		}
	}

	return 0;
}

/* The registry has no index.json, so this makes one */
static int make_index(struct ocre_oci_load *load, const struct ocre_oci_descriptor *image)
{
	char hex[HEX_SIZE + 1];

	to_hex(image->digest, hex);
	load->is_fetched = true;
	load->index = ocre_util_path("{\"schemaVersion\":2,\"manifests\":[{\"mediaType\":"
				     "\"application/vnd.oci.image.%s.v1+json\",\"digest\":\"sha256:%s\","
				     "\"size\":%llu}]}",
				     image->media == OCRE_OCI_MEDIA_INDEX ? "index" : "manifest", hex,
				     (unsigned long long)image->size);
	load->index_size = load->index ? strlen(load->index) : 0;

	return load->index ? 0 : -1;
}

int ocre_oci_load_fetch(struct ocre_oci_load *load, const struct ocre_oci_descriptor *descriptor,
			struct ocre_error *error)
{
	int ret = 0;
	struct image image = {0};
	const struct ocre_oci_index_entry entry = {.descriptor = *descriptor, .is_image = true};

	if (make_index(load, descriptor)) {
		return no_memory(error);
	}

	if (is_stored(load, &entry)) {
		ret = get_signatures(load, &entry, NULL, error);
	} else if (find_manifest(load, &entry, &image, error) || read_config(load, &image, error) ||
		   check_platform(load, &image, error) || get_signatures(load, &entry, NULL, error) ||
		   fetch_layers(load, &image, error)) {
		ret = -1;
	}

	free_image(&image);

	return ret;
}

int ocre_oci_load_finish(struct ocre_oci_load *load, struct ocre_error *error)
{
	struct ocre_oci_index index;

	if (!load->is_fetched && (ocre_oci_tar_finish(load->tar, error) || close_part(load, error))) {
		return -1;
	}

	if (!load->index) {
		return invalid(error, load->is_old_docker
					      ? "it has the old format of Docker. Save it with Docker 25 or later, or "
						"with 'podman save --format oci-archive'"
					      : "it has no index.json, so it is not an image");
	}

	char *layers_dir = ocre_util_path("%s/layers", load->options.images_dir);
	if (!layers_dir) {
		return no_memory(error);
	}

	int ret = ocre_util_create_directory(layers_dir, error);

	if (!ret && !(ret = ocre_oci_index_parse(load->index, load->index_size, &index, error))) {
		ret = load_images(load, &index, error);
		ocre_oci_index_free(&index);
	}

	free(layers_dir);

	return ret;
}

void ocre_oci_load_destroy(struct ocre_oci_load *load)
{
	if (!load) {
		return;
	}

	if (load->fd >= 0) {
		close(load->fd);
	}

	/* If there was no memory, the next step could need this */

	ocre_oci_wanted_clear(&load->wanted);
	ocre_oci_tar_destroy(load->tar);

	if (load->temporary_dir) {
		ocre_util_rm_rf(load->temporary_dir);
	}

	ocre_oci_signatures_free(&load->signatures);
	ocre_oci_keys_free(&load->keys);
	free(load->temporary_dir);
	free(load->index);
	free(load->moved);
	free(load->images_dir);
	ocre_util_string_array_free(load->platforms);
	ocre_util_string_array_free(load->formats);
	free(load->name);
	free(load);
}
