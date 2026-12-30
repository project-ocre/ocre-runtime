/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <poll.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/error.h>
#include <ocre/platform/sha256.h>

#include "../util/directory.h"
#include "../util/file.h"
#include "digest.h"
#include "document.h"
#include "info.h"
#include "json.h"
#include "save.h"
#include "signature.h"
#include "store.h"

#ifndef O_CLOEXEC
/* There are no other processes, for example on Zephyr */
#define O_CLOEXEC 0
#endif

#define MANIFEST_TYPE "application/vnd.oci.image.manifest.v1+json"

#define BLOCK_SIZE    512
#define READ_SIZE     4096
#define HEX_SIZE      (2 * OCRE_OCI_DIGEST_SIZE)

/* The largest number with 11 octal digits */
#define MAX_TAR_SIZE  UINT64_C(077777777777)

/* A file in blobs/sha256 */
struct blob {
	char hex[HEX_SIZE + 1];
	char *path; /* Where it is stored, or NULL */
	char *text; /* The content, if it has no path */
	uint64_t size;
};

struct save {
	const char *images_dir;
	int fd;
	struct ocre_error *error;
	char *index; /* The entries of index.json */
	struct blob *blobs;
	size_t blobs_count;
};

static int no_memory(const struct save *save)
{
	ocre_error_set(save->error, OCRE_ERROR_FAILED, "There is not enough memory");

	return -1;
}

static int not_read(const struct save *save)
{
	ocre_error_set(save->error, OCRE_ERROR_FAILED, "The image cannot be read: %s", strerror(errno));

	return -1;
}

static void to_hex(const uint8_t *digest, char *hex)
{
	for (int i = 0; i < OCRE_OCI_DIGEST_SIZE; i++) {
		sprintf(hex + 2 * i, "%02x", digest[i]);
	}
}

/* This takes the path and the text of the blob */
static int append_blob(struct save *save, const struct blob *blob)
{
	struct blob *blobs = realloc(save->blobs, (save->blobs_count + 1) * sizeof(*blobs));

	if (!blobs) {
		free(blob->path);
		free(blob->text);
		return no_memory(save);
	}

	save->blobs = blobs;
	blobs[save->blobs_count++] = *blob;

	return 0;
}

static bool has_blob(const struct save *save, const char *hex)
{
	for (size_t i = 0; i < save->blobs_count; i++) {
		if (!strcmp(save->blobs[i].hex, hex)) {
			return true;
		}
	}

	return false;
}

/* Several images can have the same layer. It is only once in the file. This takes the path. */
static int add_blob(struct save *save, const uint8_t *digest, char *path, uint64_t size)
{
	struct blob blob = {.path = path, .size = size};
	struct stat st;

	if (!path) {
		return no_memory(save);
	}

	to_hex(digest, blob.hex);

	if (has_blob(save, blob.hex)) {
		free(path);
		return 0;
	}

	if (stat(path, &st)) {
		not_read(save);
		free(path);
		return -1;
	}

	if ((uint64_t)st.st_size != size || size > MAX_TAR_SIZE) {
		ocre_error_set(save->error, OCRE_ERROR_FAILED, "The image is damaged: sha256:%s has another size",
			       blob.hex);
		free(path);
		return -1;
	}

	return append_blob(save, &blob);
}

/* The type that a document says about itself. The older ones of OCI do not say it. */
static char *get_media_type(const char *text, size_t size, const char *default_type)
{
	struct ocre_oci_json object;
	struct ocre_oci_json value;

	if (ocre_oci_json_parse(text, size, &object) || ocre_oci_json_get(&object, "mediaType", &value) != 1 ||
	    value.type != OCRE_OCI_JSON_STRING) {
		return strdup(default_type);
	}

	/* It is written again as it is there, with its escapes */

	char *type = malloc(value.size + 1);
	if (type) {
		memcpy(type, value.text, value.size);
		type[value.size] = '\0';
	}

	return type;
}

/* Docker only looks at the first annotation, and the others at the second one, which is only the tag. The characters of
 * a name need no escape in JSON.
 */
static char *make_annotations(const char *name)
{
	const char *tag = name ? strrchr(name, ':') : NULL;

	return name ? ocre_util_path(",\"annotations\":{\"io.containerd.image.name\":\"%s\","
				     "\"org.opencontainers.image.ref.name\":\"%s\"}",
				     name, tag ? tag + 1 : name)
		    : strdup("");
}

/* What comes after the size begins with a ','. NULL if there was not enough memory for it. */
static int add_index_entry(struct save *save, const char *type, const char *hex, size_t size, const char *more)
{
	char *index =
		more && type
			? ocre_util_path("%s%s{\"mediaType\":\"%s\",\"digest\":\"sha256:%s\",\"size\":%zu%s}",
					 save->index ? save->index : "", save->index ? "," : "", type, hex, size, more)
			: NULL;

	if (!index) {
		return no_memory(save);
	}

	free(save->index);
	save->index = index;

	return 0;
}

static int get_digest(const struct save *save, const void *data, size_t size, uint8_t *digest)
{
	struct ocre_platform_sha256 *hash = ocre_platform_sha256_create();
	const int rc =
		!hash || ocre_platform_sha256_update(hash, data, size) || ocre_platform_sha256_finish(hash, digest);

	ocre_platform_sha256_destroy(hash);

	return rc ? no_memory(save) : 0;
}

/* Add a file that is not stored. This takes the text, which is NULL if there was not enough memory for it. */
static int add_text(struct save *save, char *text, char *hex)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	struct blob blob = {.text = text};

	if (!text) {
		return no_memory(save);
	}

	blob.size = strlen(text);

	if (get_digest(save, text, (size_t)blob.size, digest)) {
		free(text);
		return -1;
	}

	to_hex(digest, blob.hex);
	strcpy(hex, blob.hex);

	if (has_blob(save, hex)) {
		free(text);
		return 0;
	}

	return append_blob(save, &blob);
}

/* A signature is a small image, which names the other one. Only its content is stored, so this makes the rest again. */
static int add_signature(struct save *save, const char *bundle, const char *type, const char *subject, size_t size)
{
	char bundle_hex[HEX_SIZE + 1];
	char config_hex[HEX_SIZE + 1];
	char hex[HEX_SIZE + 1];

	if (add_text(save, strdup(bundle), bundle_hex) || add_text(save, strdup("{}"), config_hex)) {
		return -1;
	}

	char *manifest = ocre_util_path(
		"{\"schemaVersion\":2,\"mediaType\":\"" MANIFEST_TYPE "\",\"artifactType\":\"" OCRE_OCI_SIGNATURE_TYPE
		"\",\"config\":{\"mediaType\":\"application/vnd.oci.empty.v1+json\",\"digest\":\"sha256:%s\","
		"\"size\":2},\"layers\":[{\"mediaType\":\"" OCRE_OCI_SIGNATURE_TYPE "\",\"digest\":\"sha256:%s\","
		"\"size\":%zu}],\"subject\":{\"mediaType\":\"%s\",\"digest\":\"sha256:%s\",\"size\":%zu}}",
		config_hex, bundle_hex, strlen(bundle), type, subject, size);
	const size_t manifest_size = manifest ? strlen(manifest) : 0;

	return add_text(save, manifest, hex) || add_index_entry(save, MANIFEST_TYPE, hex, manifest_size,
								",\"artifactType\":\"" OCRE_OCI_SIGNATURE_TYPE "\"")
		       ? -1
		       : 0;
}

static int add_signatures(struct save *save, const char *dir, const char *type, const char *subject, size_t size)
{
	int ret = 0;
	struct ocre_oci_signatures signatures;

	if (ocre_oci_signatures_read(save->images_dir, dir, &signatures)) {
		return not_read(save);
	}

	for (size_t i = 0; i < signatures.size && !ret; i += strlen(signatures.text + i) + 1) {
		ret = add_signature(save, signatures.text + i, type, subject, size);
	}

	ocre_oci_signatures_free(&signatures);

	return ret;
}

static int add_layers(struct save *save, const struct ocre_oci_manifest *manifest, const struct ocre_oci_info *info)
{
	for (size_t i = 0; i < manifest->layers_count; i++) {
		const struct ocre_oci_descriptor *layer = &manifest->layers[i];
		const bool is_gzip = layer->media == OCRE_OCI_MEDIA_TAR_GZIP;
		char hex[HEX_SIZE + 1];
		struct stat st;

		if (!info->layers || !info->layers[i]) {
			ocre_error_set(save->error, OCRE_ERROR_FAILED, "The image is damaged: it has other layers");
			return -1;
		}

		to_hex(layer->digest, hex);

		char *path = ocre_util_path("%s/layers/%s%s", save->images_dir, is_gzip ? hex : info->layers[i],
					    is_gzip ? ".gz" : "");

		if (path && is_gzip && stat(path, &st) && errno == ENOENT) {
			ocre_error_set(save->error, OCRE_ERROR_FAILED,
				       "The layers were compressed. Build the image with 'compression=uncompressed' "
				       "to save it");
			free(path);
			return -1;
		}

		if (add_blob(save, layer->digest, path, layer->size)) {
			return -1;
		}
	}

	return 0;
}

/* The manifest is the image itself, or the index lists it. Otherwise, the file would name something that is not there.
 */
static int check_manifest(const struct save *save, const uint8_t *digest, const uint8_t *image, const char *text,
			  size_t size)
{
	struct ocre_oci_index index;
	bool is_right = false;

	if (!text) {
		is_right = !memcmp(digest, image, OCRE_OCI_DIGEST_SIZE);
	} else if (ocre_oci_index_parse(text, size, &index, save->error)) {
		return -1;
	} else {
		for (size_t i = 0; i < index.count && !is_right; i++) {
			is_right = !memcmp(digest, index.entries[i].descriptor.digest, OCRE_OCI_DIGEST_SIZE);
		}

		ocre_oci_index_free(&index);
	}

	if (!is_right) {
		ocre_error_set(save->error, OCRE_ERROR_FAILED,
			       "The image is damaged: its manifest has another content");
	}

	return is_right ? 0 : -1;
}

/* Add the manifest, and what it lists. Without an index, this is NULL. */
static int add_manifest(struct save *save, const char *dir, const uint8_t *image, const char *index, size_t index_size,
			const char *text, size_t size, const struct ocre_oci_info *info)
{
	struct ocre_oci_manifest manifest;
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];

	if (get_digest(save, text, size, digest) || check_manifest(save, digest, image, index, index_size) ||
	    ocre_oci_manifest_parse(text, size, &manifest, save->error)) {
		return -1;
	}

	const int ret =
		add_blob(save, digest, ocre_util_path("%s/%s/manifest", save->images_dir, dir), size) ||
				add_blob(save, manifest.config.digest,
					 ocre_util_path("%s/%s/config", save->images_dir, dir), manifest.config.size) ||
				add_layers(save, &manifest, info)
			? -1
			: 0;

	ocre_oci_manifest_free(&manifest);

	return ret;
}

static int read_file(const struct save *save, const char *dir, const char *name, char **text, size_t *size)
{
	char *path = ocre_util_path("%s/%s/%s", save->images_dir, dir, name);

	*text = path ? ocre_util_read_file(path, size) : NULL;

	const int error = errno;

	free(path);
	errno = error;

	return !path ? no_memory(save) : *text || error == ENOENT ? 0 : not_read(save);
}

static int add_image(struct save *save, const uint8_t *digest, const char *name)
{
	char dir[OCRE_OCI_IMAGE_DIR_SIZE];
	struct ocre_oci_info info;
	char *index = NULL;
	char *manifest = NULL;
	size_t index_size = 0;
	size_t manifest_size = 0;
	int ret = -1;

	ocre_oci_store_get_dir(digest, dir);

	if (ocre_oci_store_read_info(save->images_dir, dir, &info)) {
		if (errno == ENOENT) {
			ocre_error_set(save->error, OCRE_ERROR_NOT_FOUND, "Image 'sha256:%s' does not exist",
				       dir + strlen("sha256-"));
		} else {
			not_read(save);
		}
	} else if (read_file(save, dir, "index", &index, &index_size) ||
		   read_file(save, dir, "manifest", &manifest, &manifest_size)) {
		/* It has its error */
	} else if (!manifest) {
		not_read(save);
	} else {
		char *type = index ? get_media_type(index, index_size, "application/vnd.oci.image.index.v1+json")
				   : get_media_type(manifest, manifest_size, MANIFEST_TYPE);
		char *annotations = make_annotations(name);
		const char *hex = dir + strlen("sha256-");
		const size_t size = index ? index_size : manifest_size;

		ret = add_index_entry(save, type, hex, size, annotations) ||
				      (index &&
				       add_blob(save, digest, ocre_util_path("%s/%s/index", save->images_dir, dir),
						index_size)) ||
				      add_manifest(save, dir, digest, index, index_size, manifest, manifest_size,
						   &info) ||
				      add_signatures(save, dir, type, hex, size)
			      ? -1
			      : 0;
		free(annotations);
		free(type);
	}

	free(index);
	free(manifest);
	ocre_oci_info_clear(&info);

	return ret;
}

static int find_image(struct save *save, const char *text)
{
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	char *name;

	if (ocre_oci_store_find(save->images_dir, text, digest, &name, save->error)) {
		return -1;
	}

	const int ret = add_image(save, digest, name);

	free(name);

	return ret;
}

/* After EAGAIN, wait until there is space. If nobody reads anymore, the next write() finds out. */
static bool wait_for_reader(int fd)
{
	struct pollfd pfd = {.fd = fd, .events = POLLOUT};
	int rc;

	do {
		rc = poll(&pfd, 1, -1);
	} while (rc < 0 && errno == EINTR);

	return rc > 0;
}

static int write_all(const struct save *save, const void *data, size_t size)
{
	const char *bytes = data;

	while (size) {
		const ssize_t written = write(save->fd, bytes, size);

		if (written < 0 && (errno == EINTR || (errno == EAGAIN && wait_for_reader(save->fd)))) {
			continue;
		}

		if (written <= 0) {
			ocre_error_set(save->error, OCRE_ERROR_FAILED, "The file cannot be written: %s",
				       strerror(written ? errno : ENOSPC));
			return -1;
		}

		bytes += written;
		size -= (size_t)written;
	}

	return 0;
}

/* The fields of the format of POSIX. The time is always the same, so the same images give the same file. */
static int write_header(const struct save *save, const char *name, uint64_t size)
{
	char header[BLOCK_SIZE] = {0};
	unsigned int checksum = 0;

	snprintf(header, 100, "%s", name);
	memcpy(header + 100, "0000644", 8);
	memcpy(header + 108, "0000000", 8);
	memcpy(header + 116, "0000000", 8);
	snprintf(header + 124, 12, "%011" PRIo64, size);
	memcpy(header + 136, "00000000000", 12);
	memset(header + 148, ' ', 8);
	header[156] = '0';
	memcpy(header + 257, "ustar", 6);
	memcpy(header + 263, "00", 2);

	for (size_t i = 0; i < sizeof(header); i++) {
		checksum += (unsigned char)header[i];
	}

	snprintf(header + 148, 7, "%06o", checksum);

	return write_all(save, header, sizeof(header));
}

/* A file ends with zeros, up to the next block */
static int write_padding(const struct save *save, uint64_t size)
{
	static const char zeros[BLOCK_SIZE];

	return write_all(save, zeros, (BLOCK_SIZE - size % BLOCK_SIZE) % BLOCK_SIZE);
}

static int write_text(const struct save *save, const char *name, const char *text)
{
	const size_t size = strlen(text);

	return write_header(save, name, size) || write_all(save, text, size) || write_padding(save, size) ? -1 : 0;
}

static int write_blob(const struct save *save, const struct blob *blob, char *buffer)
{
	char name[100];
	char hex[HEX_SIZE + 1] = "";
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	uint64_t left = blob->size;
	int ret;

	snprintf(name, sizeof(name), "blobs/sha256/%s", blob->hex);

	if (blob->text) {
		return write_text(save, name, blob->text);
	}

	const int fd = open(blob->path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return not_read(save);
	}

	struct ocre_platform_sha256 *hash = ocre_platform_sha256_create();
	if (!hash) {
		close(fd);
		return no_memory(save);
	}

	ret = write_header(save, name, blob->size);

	while (!ret && left) {
		const ssize_t count = read(fd, buffer, left < READ_SIZE ? (size_t)left : READ_SIZE);

		if (count <= 0) {
			errno = count ? errno : EIO;
			ret = not_read(save);
		} else {
			ret = ocre_platform_sha256_update(hash, buffer, (size_t)count)
				      ? no_memory(save)
				      : write_all(save, buffer, (size_t)count);
			left -= (uint64_t)count;
		}
	}

	close(fd);

	if (!ret && ocre_platform_sha256_finish(hash, digest)) {
		ret = no_memory(save);
	}

	ocre_platform_sha256_destroy(hash);

	if (ret) {
		return ret;
	}

	/* Nobody could load such a file, and the user has to know this now */

	to_hex(digest, hex);

	if (strcmp(hex, blob->hex)) {
		ocre_error_set(save->error, OCRE_ERROR_FAILED, "The image is damaged: sha256:%s has another content",
			       blob->hex);
		return -1;
	}

	return write_padding(save, blob->size);
}

static int write_file(const struct save *save)
{
	static const char zeros[2 * BLOCK_SIZE];
	char *index = ocre_util_path("{\"schemaVersion\":2,\"mediaType\":\"application/vnd.oci.image.index.v1+json\","
				     "\"manifests\":[%s]}",
				     save->index);
	char *buffer = malloc(READ_SIZE);
	int ret;

	if (!index || !buffer) {
		ret = no_memory(save);
	} else {
		ret = write_text(save, "oci-layout", "{\"imageLayoutVersion\":\"1.0.0\"}") ||
				      write_text(save, "index.json", index)
			      ? -1
			      : 0;
	}

	for (size_t i = 0; !ret && i < save->blobs_count; i++) {
		ret = write_blob(save, &save->blobs[i], buffer);
	}

	free(index);
	free(buffer);

	return ret ? ret : write_all(save, zeros, sizeof(zeros));
}

int ocre_oci_save(const char *images_dir, const char *const *names, int fd, struct ocre_error *error)
{
	struct save save = {.images_dir = images_dir, .fd = fd, .error = error};
	int ret = 0;

	for (size_t i = 0; !ret && names[i]; i++) {
		ret = find_image(&save, names[i]);
	}

	if (!ret && !save.index) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no image to save");
		ret = -1;
	}

	if (!ret) {
		ret = write_file(&save);
	}

	for (size_t i = 0; i < save.blobs_count; i++) {
		free(save.blobs[i].path);
		free(save.blobs[i].text);
	}

	free(save.blobs);
	free(save.index);

	return ret;
}
