/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>

#include "document.h"
#include "json.h"
#include "text.h"

#define LABEL_PREFIX "org.project-ocre."
#define NEED_PREFIX  LABEL_PREFIX "need."

/* The document that is being read, for the messages */

struct document {
	const char *name;
	struct ocre_error *error;
	struct ocre_oci_json root;
};

/* Why the document is not valid. The function is for one text, with something of the document in quotes before it. */

#define INVALID(document, format, ...)                                                                                 \
	ocre_error_set((document)->error, OCRE_ERROR_FAILED, "The image is not valid: in the %s, " format,             \
		       (document)->name, __VA_ARGS__)

static int invalid(const struct document *document, const char *part, const char *text)
{
	if (part) {
		INVALID(document, "'%.64s' %s", part, text);
	} else {
		INVALID(document, "%s", text);
	}

	return -1;
}

static const struct media_type {
	const char *name;
	enum ocre_oci_media media;
} media_types[] = {
	{"application/vnd.oci.image.index.v1+json", OCRE_OCI_MEDIA_INDEX},
	{"application/vnd.oci.image.manifest.v1+json", OCRE_OCI_MEDIA_MANIFEST},
	{"application/vnd.oci.image.config.v1+json", OCRE_OCI_MEDIA_CONFIG},
	{"application/vnd.oci.image.layer.v1.tar", OCRE_OCI_MEDIA_TAR},
	{"application/vnd.oci.image.layer.v1.tar+gzip", OCRE_OCI_MEDIA_TAR_GZIP},
	{"application/vnd.oci.image.layer.v1.tar+zstd", OCRE_OCI_MEDIA_TAR_ZSTD},
	{"application/vnd.docker.distribution.manifest.list.v2+json", OCRE_OCI_MEDIA_INDEX},
	{"application/vnd.docker.distribution.manifest.v2+json", OCRE_OCI_MEDIA_MANIFEST},
	{"application/vnd.docker.container.image.v1+json", OCRE_OCI_MEDIA_CONFIG},
	{"application/vnd.docker.image.rootfs.diff.tar", OCRE_OCI_MEDIA_TAR},
	{"application/vnd.docker.image.rootfs.diff.tar.gzip", OCRE_OCI_MEDIA_TAR_GZIP},
	{"application/vnd.docker.image.rootfs.diff.tar.zstd", OCRE_OCI_MEDIA_TAR_ZSTD},
	{"application/vnd.wasm.config.v0+json", OCRE_OCI_MEDIA_WASM_CONFIG},
	{"application/vnd.oci.empty.v1+json", OCRE_OCI_MEDIA_EMPTY},
	{"application/wasm", OCRE_OCI_MEDIA_WASM},
};

static void no_memory(struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");
}

static int open_document(struct document *document, const char *text, size_t size)
{
	if (size > OCRE_OCI_MAX_DOCUMENT_SIZE) {
		INVALID(document, "it is larger than %d bytes", OCRE_OCI_MAX_DOCUMENT_SIZE);
		return -1;
	}

	if (ocre_oci_json_parse(text, size, &document->root)) {
		return invalid(document, NULL, "it is not JSON, or has too many levels");
	}

	return 0;
}

/* Gets a value with this type. Returns 1 on success, 0 if it is not there or null, negative if it is not valid. */

static int get(const struct document *document, const struct ocre_oci_json *object, const char *key,
	       enum ocre_oci_json_type type, struct ocre_oci_json *value)
{
	const int found = ocre_oci_json_get(object, key, value);

	if (found < 0) {
		return invalid(document, key, "is there twice");
	}

	if (!found || value->type == OCRE_OCI_JSON_NULL) {
		return 0;
	}

	if (value->type != type) {
		return invalid(document, key, "has the wrong type");
	}

	return 1;
}

/* The same, but it has to be there */

static int get_required(const struct document *document, const struct ocre_oci_json *object, const char *key,
			enum ocre_oci_json_type type, struct ocre_oci_json *value)
{
	const int found = get(document, object, key, type, value);

	if (!found) {
		invalid(document, key, "is missing");
	}

	return found == 1 ? 0 : -1;
}

/* Copies a string, or sets it to NULL if it is not there or empty */

static int get_text(const struct document *document, const struct ocre_oci_json *object, const char *key, char **text)
{
	struct ocre_oci_json value;
	const int found = get(document, object, key, OCRE_OCI_JSON_STRING, &value);

	*text = NULL;

	if (found <= 0 || !value.size) {
		return found < 0 ? -1 : 0;
	}

	*text = malloc(value.size + 1);
	if (!*text) {
		no_memory(document->error);
		return -1;
	}

	if (ocre_oci_json_copy(&value, *text)) {
		invalid(document, key, "has a zero in it");
		free(*text);
		*text = NULL;
		return -1;
	}

	return 0;
}

static enum ocre_oci_media find_media(const struct ocre_oci_json *name)
{
	for (size_t i = 0; i < sizeof(media_types) / sizeof(media_types[0]); i++) {
		if (ocre_oci_json_is(name, media_types[i].name)) {
			return media_types[i].media;
		}
	}

	return OCRE_OCI_MEDIA_OTHER;
}

static int check_version(const struct document *document, enum ocre_oci_media expected)
{
	struct ocre_oci_json value;
	uint64_t version;

	if (get_required(document, &document->root, "schemaVersion", OCRE_OCI_JSON_NUMBER, &value)) {
		return -1;
	}

	if (ocre_oci_json_number(&value, &version) || version != 2) {
		return invalid(document, NULL, "only version 2 is supported");
	}

	const int found = get(document, &document->root, "mediaType", OCRE_OCI_JSON_STRING, &value);

	if (found < 0) {
		return -1;
	}

	/* A manifest of an older format, or an index in place of a manifest */

	if (found && find_media(&value) != expected) {
		INVALID(document, "its type is '%.*s'", (int)(value.size < 100 ? value.size : 100), value.text);
		return -1;
	}

	return 0;
}

/* One program could read it as a manifest, and another one as an index */

static int check_absent(const struct document *document, const char *key)
{
	struct ocre_oci_json value;

	if (ocre_oci_json_get(&document->root, key, &value)) {
		return invalid(document, key, "does not belong there");
	}

	return 0;
}

static int read_digest(const struct ocre_oci_json *value, uint8_t *digest)
{
	char text[OCRE_OCI_DIGEST_TEXT_SIZE + 1];

	if (value->type != OCRE_OCI_JSON_STRING || value->size >= sizeof(text) || ocre_oci_json_copy(value, text)) {
		return -1;
	}

	return ocre_oci_digest_parse(text, digest);
}

static int read_descriptor(const struct document *document, const struct ocre_oci_json *object,
			   struct ocre_oci_descriptor *descriptor)
{
	struct ocre_oci_json type;
	struct ocre_oci_json value;

	if (object->type != OCRE_OCI_JSON_OBJECT) {
		return invalid(document, NULL, "a list has something that is not an object");
	}

	if (get_required(document, object, "mediaType", OCRE_OCI_JSON_STRING, &type) ||
	    get_required(document, object, "digest", OCRE_OCI_JSON_STRING, &value)) {
		return -1;
	}

	descriptor->media = find_media(&type);

	if (read_digest(&value, descriptor->digest)) {
		return invalid(document, NULL, "a digest has to be 'sha256:' and 64 of 0-9 and a-f");
	}

	if (get_required(document, object, "size", OCRE_OCI_JSON_NUMBER, &value)) {
		return -1;
	}

	if (ocre_oci_json_number(&value, &descriptor->size)) {
		return invalid(document, NULL, "a size is not valid");
	}

	const bool is_document = descriptor->media >= OCRE_OCI_MEDIA_INDEX && descriptor->media <= OCRE_OCI_MEDIA_EMPTY;

	if (is_document && descriptor->size > OCRE_OCI_MAX_DOCUMENT_SIZE) {
		INVALID(document, "a manifest or a config is larger than %d bytes", OCRE_OCI_MAX_DOCUMENT_SIZE);
		return -1;
	}

	return 0;
}

/* Allocates an array for the elements. An empty one is an error. */

static void *create_array(const struct document *document, const struct ocre_oci_json *array, const char *key,
			  size_t max, size_t element_size, size_t *count)
{
	struct ocre_oci_json_position position = {0};
	struct ocre_oci_json value;

	*count = 0;

	while (ocre_oci_json_next(array, &position, NULL, &value)) {
		++*count;
	}

	if (!*count || *count > max) {
		INVALID(document, "'%s' has %zu entries. It can have 1 to %zu", key, *count, max);
		*count = 0;
		return NULL;
	}

	void *elements = calloc(*count, element_size);

	if (!elements) {
		no_memory(document->error);
		*count = 0;
	}

	return elements;
}

/* Reads OS/ARCHITECTURE[/VARIANT] with the names that Ocre has for them. NULL if it is not there. */

/* These are shown to the user, and compared. No real one has other characters. */
static bool is_platform_part(const char *text)
{
	return text[strspn(text, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._-")] == '\0';
}

static int read_platform(const struct document *document, const struct ocre_oci_json *object, char **platform)
{
	static const char *const keys[] = {"os", "architecture", "variant"};
	char *parts[] = {NULL, NULL, NULL};
	size_t size = 0;
	int rc = -1;

	*platform = NULL;

	for (int i = 0; i < 3; i++) {
		if (get_text(document, object, keys[i], &parts[i])) {
			goto finish;
		}

		if (parts[i] && !is_platform_part(parts[i])) {
			invalid(document, keys[i], "can only have letters, digits, '.', '_' and '-'");
			goto finish;
		}

		size += parts[i] ? strlen(parts[i]) + 1 : 0;
	}

	if (!parts[0] || !parts[1]) {
		rc = 0;
		goto finish;
	}

	const char *os = strcmp(parts[0], "wasi") ? parts[0] : "wasip1";
	const char *architecture = strcmp(parts[1], "wasm32") ? parts[1] : "wasm";

	/* "wasip1" is longer than "wasi" */

	size += 2;

	*platform = malloc(size);
	if (!*platform) {
		no_memory(document->error);
		goto finish;
	}

	snprintf(*platform, size, "%s/%s%s%s", os, architecture, parts[2] ? "/" : "", parts[2] ? parts[2] : "");
	rc = 0;

finish:
	for (int i = 0; i < 3; i++) {
		free(parts[i]);
	}

	return rc;
}

/* Index */

static int read_name(const struct document *document, const struct ocre_oci_json *object, char **name)
{
	struct ocre_oci_json annotations;
	const int found = get(document, object, "annotations", OCRE_OCI_JSON_OBJECT, &annotations);

	if (found <= 0) {
		return found;
	}

	/* The second one often only has the tag */

	if (get_text(document, &annotations, "io.containerd.image.name", name)) {
		return -1;
	}

	return *name ? 0 : get_text(document, &annotations, "org.opencontainers.image.ref.name", name);
}

static int read_entry(const struct document *document, const struct ocre_oci_json *object,
		      struct ocre_oci_index_entry *entry)
{
	struct ocre_oci_json value;

	if (read_descriptor(document, object, &entry->descriptor) || read_name(document, object, &entry->name)) {
		return -1;
	}

	int found = get(document, object, "platform", OCRE_OCI_JSON_OBJECT, &value);

	if (found < 0 || (found && read_platform(document, &value, &entry->platform))) {
		return -1;
	}

	/* A signature says what it is with this type. A record of the build has no real platform. */

	found = get(document, object, "artifactType", OCRE_OCI_JSON_STRING, &value);
	if (found < 0) {
		return -1;
	}

	entry->is_image = (entry->descriptor.media == OCRE_OCI_MEDIA_INDEX ||
			   entry->descriptor.media == OCRE_OCI_MEDIA_MANIFEST) &&
			  (!found || !value.size || find_media(&value) == OCRE_OCI_MEDIA_WASM_CONFIG) &&
			  (!entry->platform || strcmp(entry->platform, "unknown/unknown"));

	return 0;
}

int ocre_oci_index_parse(const char *text, size_t size, struct ocre_oci_index *index, struct ocre_error *error)
{
	struct document document = {.name = "index", .error = error};
	struct ocre_oci_json_position position = {0};
	struct ocre_oci_json manifests;
	struct ocre_oci_json value;

	*index = (struct ocre_oci_index){0};

	if (open_document(&document, text, size) || check_version(&document, OCRE_OCI_MEDIA_INDEX) ||
	    check_absent(&document, "config") || check_absent(&document, "layers") ||
	    get_required(&document, &document.root, "manifests", OCRE_OCI_JSON_ARRAY, &manifests)) {
		return -1;
	}

	index->entries = create_array(&document, &manifests, "manifests", OCRE_OCI_MAX_MANIFESTS,
				      sizeof(*index->entries), &index->count);
	if (!index->entries) {
		return -1;
	}

	for (size_t i = 0; ocre_oci_json_next(&manifests, &position, NULL, &value); i++) {
		if (read_entry(&document, &value, &index->entries[i])) {
			ocre_oci_index_free(index);
			return -1;
		}
	}

	return 0;
}

void ocre_oci_index_free(struct ocre_oci_index *index)
{
	for (size_t i = 0; i < index->count; i++) {
		free(index->entries[i].platform);
		free(index->entries[i].name);
	}

	free(index->entries);
	*index = (struct ocre_oci_index){0};
}

/* Adds a text to a list. If it is full, the rest is left out. */

static void add_to_list(char *list, size_t size, const char *separator, const char *text)
{
	const size_t len = strlen(list);

	snprintf(list + len, size - len, "%s%s", len ? separator : "", text);
}

/* The messages about the platforms are the same for an index and a config */

static void refuse_platform(const char *found, const char *const *platforms, struct ocre_error *error)
{
	char list[128] = "";

	for (; *platforms; platforms++) {
		add_to_list(list, sizeof(list), ", ", *platforms);
	}

	ocre_error_set(error, OCRE_ERROR_FAILED, "The image has %s. Ocre runs: %s", found, list);
}

const struct ocre_oci_index_entry *ocre_oci_index_select(const struct ocre_oci_index *index,
							 const char *const *platforms, struct ocre_error *error)
{
	const struct ocre_oci_index_entry *unnamed = NULL;
	char list[256] = "";
	size_t images = 0;

	for (const char *const *platform = platforms; *platform; platform++) {
		for (size_t i = 0; i < index->count; i++) {
			const struct ocre_oci_index_entry *entry = &index->entries[i];

			if (entry->is_image && entry->platform && !strcmp(entry->platform, *platform)) {
				return entry;
			}
		}
	}

	for (size_t i = 0; i < index->count; i++) {
		const struct ocre_oci_index_entry *entry = &index->entries[i];

		if (!entry->is_image) {
			continue;
		}

		images++;

		if (entry->platform) {
			add_to_list(list, sizeof(list), " and ", entry->platform);
		} else {
			unnamed = entry;
		}
	}

	if (images == 1 && unnamed) {
		return unnamed;
	}

	refuse_platform(list[0] ? list : "no platform", platforms, error);

	return NULL;
}

int ocre_oci_platform_check(const char *platform, const char *const *platforms, struct ocre_error *error)
{
	for (const char *const *other = platforms; *other; other++) {
		if (!strcmp(*other, platform)) {
			return 0;
		}
	}

	refuse_platform(platform, platforms, error);

	return -1;
}

bool ocre_oci_is_compiled(const char *platform)
{
	static const char system[] = "wasip1/";
	static const char portable[] = "wasm";

	if (strncmp(platform, system, strlen(system))) {
		/* The programs of another runtime engine. Only this one knows what they are. */

		return false;
	}

	platform += strlen(system);

	return strncmp(platform, portable, strlen(portable)) ||
	       (platform[strlen(portable)] != '\0' && platform[strlen(portable)] != '/');
}

int ocre_oci_format_check(const char *format, const char *const *formats, struct ocre_error *error)
{
	char list[128] = "";

	for (const char *const *other = formats; *other; other++) {
		if (format && !strcmp(*other, format)) {
			return 0;
		}

		add_to_list(list, sizeof(list), ", ", *other);
	}

	if (!format) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The program is compiled, but the image has no label 'org.project-ocre.aot' with its "
			       "format");
	} else if (!*list) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The program is compiled, and this Ocre runs only WebAssembly");
	} else {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The program is compiled for '%s', and this Ocre runs '%s'. Compile it again with the "
			       "compiler of this version",
			       format, list);
	}

	return -1;
}

/* Manifest */

static int check_layer(const struct document *document, const struct ocre_oci_manifest *manifest, size_t index,
		       const struct ocre_oci_json *object)
{
	const enum ocre_oci_media media = manifest->layers[index].media;
	struct ocre_oci_json type;

	if (media == OCRE_OCI_MEDIA_TAR_ZSTD) {
		ocre_error_set(document->error, OCRE_ERROR_FAILED,
			       "Layer %zu is compressed with zstd. Build the image with 'compression=gzip' or "
			       "'compression=uncompressed'",
			       index + 1);
		return -1;
	}

	if (manifest->is_artifact ? media == OCRE_OCI_MEDIA_WASM
				  : media == OCRE_OCI_MEDIA_TAR || media == OCRE_OCI_MEDIA_TAR_GZIP) {
		return 0;
	}

	if (!get_required(document, object, "mediaType", OCRE_OCI_JSON_STRING, &type)) {
		ocre_error_set(document->error, OCRE_ERROR_FAILED,
			       "Layer %zu has the type '%.*s', which Ocre does not read", index + 1,
			       (int)(type.size < 100 ? type.size : 100), type.text);
	}

	return -1;
}

/* An image says what it is with the type of its config. An artifact can also have a type of its own. */

static int read_kind(const struct document *document, struct ocre_oci_manifest *manifest)
{
	struct ocre_oci_json type;

	if (manifest->config.media == OCRE_OCI_MEDIA_CONFIG) {
		return 0;
	}

	manifest->is_artifact = true;

	if (manifest->config.media == OCRE_OCI_MEDIA_WASM_CONFIG) {
		return 0;
	}

	const int found = get(document, &document->root, "artifactType", OCRE_OCI_JSON_STRING, &type);

	if (found == 1 && manifest->config.media == OCRE_OCI_MEDIA_EMPTY &&
	    find_media(&type) == OCRE_OCI_MEDIA_WASM_CONFIG) {
		return 0;
	}

	if (found >= 0) {
		ocre_error_set(document->error, OCRE_ERROR_FAILED, "This is not an image of a container, but '%.*s'",
			       found ? (int)(type.size < 100 ? type.size : 100) : 5, found ? type.text : "other");
	}

	return -1;
}

int ocre_oci_manifest_parse(const char *text, size_t size, struct ocre_oci_manifest *manifest, struct ocre_error *error)
{
	struct document document = {.name = "manifest", .error = error};
	struct ocre_oci_json_position position = {0};
	struct ocre_oci_json layers;
	struct ocre_oci_json value;

	*manifest = (struct ocre_oci_manifest){0};

	if (open_document(&document, text, size) || check_version(&document, OCRE_OCI_MEDIA_MANIFEST) ||
	    check_absent(&document, "manifests") ||
	    get_required(&document, &document.root, "config", OCRE_OCI_JSON_OBJECT, &value) ||
	    read_descriptor(&document, &value, &manifest->config) || read_kind(&document, manifest) ||
	    get_required(&document, &document.root, "layers", OCRE_OCI_JSON_ARRAY, &layers)) {
		return -1;
	}

	/* An artifact has exactly one file */

	manifest->layers = create_array(&document, &layers, "layers", manifest->is_artifact ? 1 : OCRE_OCI_MAX_LAYERS,
					sizeof(*manifest->layers), &manifest->layers_count);
	if (!manifest->layers) {
		return -1;
	}

	for (size_t i = 0; ocre_oci_json_next(&layers, &position, NULL, &value); i++) {
		if (read_descriptor(&document, &value, &manifest->layers[i]) ||
		    check_layer(&document, manifest, i, &value)) {
			ocre_oci_manifest_free(manifest);
			return -1;
		}
	}

	return 0;
}

void ocre_oci_manifest_free(struct ocre_oci_manifest *manifest)
{
	free(manifest->layers);
	*manifest = (struct ocre_oci_manifest){0};
}

/* Config */

enum list {
	LIST_VALUES, /* The strings of an array */
	LIST_KEYS,   /* The keys of an object, whose values are empty objects */
	LIST_PAIRS,  /* The keys of an object, each with its value, which is a string */
};

/* Reads strings into one block: the array, which ends with NULL, and then the texts */

static int read_list(const struct document *document, const struct ocre_oci_json *object, const char *name,
		     enum list list, char ***result)
{
	struct ocre_oci_json_position position = {0};
	struct ocre_oci_json values;
	struct ocre_oci_json key;
	struct ocre_oci_json value;
	size_t size = 0;
	size_t count = 0;
	const int found =
		get(document, object, name, list == LIST_VALUES ? OCRE_OCI_JSON_ARRAY : OCRE_OCI_JSON_OBJECT, &values);

	if (found < 0) {
		return -1;
	}

	while (found && ocre_oci_json_next(&values, &position, &key, &value)) {
		if (list != LIST_KEYS && value.type != OCRE_OCI_JSON_STRING) {
			return invalid(document, name, "has something that is not a string");
		}

		/* At most what the document has, so there is no overflow */

		size += list == LIST_VALUES ? 0 : key.size + 1;
		size += list == LIST_KEYS ? 0 : value.size + 1;
		count++;
	}

	if (count > OCRE_OCI_MAX_STRINGS) {
		INVALID(document, "'%s' has more than %d entries", name, OCRE_OCI_MAX_STRINGS);
		return -1;
	}

	const size_t pointers = (list == LIST_PAIRS ? 2 * count : count) + 1;
	char **strings = malloc(pointers * sizeof(*strings) + size);

	if (!strings) {
		no_memory(document->error);
		return -1;
	}

	char *text = (char *)(strings + pointers);
	size_t used = 0;

	position = (struct ocre_oci_json_position){0};

	while (count-- && ocre_oci_json_next(&values, &position, &key, &value)) {
		const struct ocre_oci_json *const parts[] = {list == LIST_VALUES ? NULL : &key,
							     list == LIST_KEYS ? NULL : &value};

		for (int i = 0; i < 2; i++) {
			if (!parts[i]) {
				continue;
			}

			if (ocre_oci_json_copy(parts[i], text)) {
				invalid(document, name, "has a string with a zero in it");
				free(strings);
				return -1;
			}

			strings[used++] = text;
			text += parts[i]->size + 1;
		}
	}

	strings[used] = NULL;
	*result = strings;

	return 0;
}

/* A label of Ocre must not be there twice */

static int set_label(const struct document *document, const char **label, const char *name, const char *value)
{
	if (*label) {
		INVALID(document, "the label '%.64s' is there twice", name);
		return -1;
	}

	*label = value;

	return 0;
}

static int read_need(const struct document *document, const char *name, const char *value,
		     struct ocre_oci_config *config)
{
	for (size_t i = 0; i < config->needs_count; i++) {
		if (!strcmp(config->needs[i].name, name)) {
			INVALID(document, "the need '%.64s' is there twice", name);
			return -1;
		}
	}

	if (config->needs_count == OCRE_OCI_MAX_NEEDS) {
		ocre_error_set(document->error, OCRE_ERROR_FAILED, "The image is not valid: it has more than %d needs",
			       OCRE_OCI_MAX_NEEDS);
		return -1;
	}

	struct ocre_oci_need item;
	const int rc = ocre_oci_need_parse(name, value, &item, document->error);

	if (rc) {
		return rc < 0 ? -1 : 0;
	}

	struct ocre_oci_need *needs = realloc(config->needs, (config->needs_count + 1) * sizeof(*needs));

	if (!needs) {
		no_memory(document->error);
		ocre_oci_need_free(&item);
		return -1;
	}

	config->needs = needs;
	needs[config->needs_count++] = item;

	return 0;
}

static int read_labels(const struct document *document, struct ocre_oci_config *config)
{
	for (char **label = config->labels; *label; label += 2) {
		const char *name = label[0];
		const char *value = label[1];
		int rc = 0;

		if (!strcmp(name, LABEL_PREFIX "runtime")) {
			rc = set_label(document, &config->runtime, name, value);
		} else if (!strcmp(name, LABEL_PREFIX "aot")) {
			rc = set_label(document, &config->aot, name, value);
		} else if (!strncmp(name, NEED_PREFIX, sizeof(NEED_PREFIX) - 1)) {
			rc = read_need(document, name + sizeof(NEED_PREFIX) - 1, value, config);
		}

		if (rc) {
			return -1;
		}
	}

	return 0;
}

static int read_environment(const struct document *document, const struct ocre_oci_config *config)
{
	for (char **variable = config->environment; *variable; variable++) {
		const char *equals = strchr(*variable, '=');

		if (!equals || equals == *variable) {
			return invalid(document, *variable, "is not NAME=VALUE");
		}
	}

	return 0;
}

/* They become directories of the host, so ".." must not be in one. Each one is only there once in the list. */

static int read_volumes(const struct document *document, struct ocre_oci_config *config)
{
	size_t count = 0;

	for (char **volume = config->volumes; *volume; volume++) {
		bool found = false;
		char *path = *volume;
		const bool is_absolute = *path == '/';

		if (!is_absolute || ocre_oci_clean_path(path) || !*path) {
			ocre_error_set(document->error, OCRE_ERROR_FAILED,
				       "The image is not valid: a volume is not the absolute path of a directory");
			return -1;
		}

		/* There is room for the '/', because one was there before */

		memmove(path + 1, path, strlen(path) + 1);
		*path = '/';

		for (size_t i = 0; i < count; i++) {
			found = found || !strcmp(config->volumes[i], path);
		}

		if (!found) {
			config->volumes[count++] = path;
		}
	}

	config->volumes[count] = NULL;

	return 0;
}

static int read_program(const struct document *document, struct ocre_oci_config *config)
{
	char *const *words = config->entrypoint[0] ? config->entrypoint : config->command;

	if (!words[0] || !words[0][0]) {
		ocre_error_set(document->error, OCRE_ERROR_FAILED,
			       "The image does not say which program to run. Add to the Containerfile: "
			       "ENTRYPOINT [\"/hello.wasm\"]");
		return -1;
	}

	if (!strcmp(words[0], "/bin/sh") && words[1] && !strcmp(words[1], "-c")) {
		ocre_error_set(document->error, OCRE_ERROR_FAILED,
			       "The image runs a shell, '/bin/sh -c'. Write the entrypoint as a list: "
			       "ENTRYPOINT [\"/hello.wasm\"]");
		return -1;
	}

	const char *workdir = words[0][0] == '/' || !config->workdir ? "" : config->workdir;
	const size_t size = strlen(workdir) + strlen(words[0]) + 2;

	config->program = malloc(size);
	if (!config->program) {
		no_memory(document->error);
		return -1;
	}

	snprintf(config->program, size, "%s/%s", workdir, words[0]);

	if (ocre_oci_clean_path(config->program) || !config->program[0]) {
		ocre_error_set(document->error, OCRE_ERROR_FAILED, "The program of the image has the path '%.256s'",
			       words[0]);
		return -1;
	}

	return 0;
}

static int read_diff_ids(const struct document *document, size_t layers_count, struct ocre_oci_config *config)
{
	struct ocre_oci_json_position position = {0};
	struct ocre_oci_json rootfs;
	struct ocre_oci_json values;
	struct ocre_oci_json value;
	size_t count;

	if (get_required(document, &document->root, "rootfs", OCRE_OCI_JSON_OBJECT, &rootfs) ||
	    get_required(document, &rootfs, "type", OCRE_OCI_JSON_STRING, &value) ||
	    get_required(document, &rootfs, "diff_ids", OCRE_OCI_JSON_ARRAY, &values)) {
		return -1;
	}

	if (!ocre_oci_json_is(&value, "layers")) {
		return invalid(document, NULL, "the type of 'rootfs' is not 'layers'");
	}

	config->diff_ids =
		create_array(document, &values, "diff_ids", OCRE_OCI_MAX_LAYERS, sizeof(*config->diff_ids), &count);
	if (!config->diff_ids) {
		return -1;
	}

	if (count != layers_count) {
		INVALID(document, "'diff_ids' has %zu entries, but there are %zu layers", count, layers_count);
		return -1;
	}

	for (size_t i = 0; ocre_oci_json_next(&values, &position, NULL, &value); i++) {
		if (read_digest(&value, config->diff_ids[i])) {
			return invalid(document, NULL, "a digest has to be 'sha256:' and 64 of 0-9 and a-f");
		}
	}

	return 0;
}

/* Compare with a form that has a 0 for each digit. Returns the rest of the text, or NULL. */
static const char *skip_form(const char *text, const char *form)
{
	for (; *form; form++, text++) {
		if (*form == '0' ? *text < '0' || *text > '9' : *text != *form) {
			return NULL;
		}
	}

	return text;
}

/* As in RFC 3339, such as 2026-12-30T09:15:00.123Z */
static bool is_date(const char *text)
{
	text = skip_form(text, "0000-00-00T00:00:00");

	if (text && *text == '.') {
		text = skip_form(text, ".0");

		if (text) {
			text += strspn(text, "0123456789");
		}
	}

	if (text && (*text == '+' || *text == '-')) {
		text = skip_form(text + 1, "00:00");

		return text && !*text;
	}

	return text && !strcmp(text, "Z");
}

static int read_config(struct document *document, const char *text, size_t size,
		       const struct ocre_oci_manifest *manifest, const char *platform, struct ocre_oci_config *config)
{
	struct ocre_oci_json settings = {.type = OCRE_OCI_JSON_OBJECT, .text = "{}", .size = 2};

	if (open_document(document, text, size) || read_platform(document, &document->root, &config->platform) ||
	    get_text(document, &document->root, "created", &config->created)) {
		return -1;
	}

	/* It is only shown to the user, so without it the image still works */

	if (config->created && !is_date(config->created)) {
		free(config->created);
		config->created = NULL;
	}

	/* An artifact has no settings, also if somebody writes them there. wkg says "wasip2" for modules too, and only
	 * the file tells what it is: later, a component is refused. */

	if (manifest->is_artifact) {
		if (config->platform && !strcmp(config->platform, "wasip2/wasm")) {
			strcpy(config->platform, "wasip1/wasm");
		}
	} else {
		if (!config->platform) {
			return invalid(document, NULL, "it does not say its platform");
		}

		if (platform && strcmp(platform, config->platform)) {
			INVALID(document, "the platform is '%.64s', but in the index it is '%.64s'", config->platform,
				platform);
			return -1;
		}

		struct ocre_oci_json value;
		const int found = get(document, &document->root, "config", OCRE_OCI_JSON_OBJECT, &value);

		if (found < 0) {
			return -1;
		}

		settings = found ? value : settings;
	}

	if (read_list(document, &settings, "Entrypoint", LIST_VALUES, &config->entrypoint) ||
	    read_list(document, &settings, "Cmd", LIST_VALUES, &config->command) ||
	    read_list(document, &settings, "Env", LIST_VALUES, &config->environment) ||
	    read_list(document, &settings, "Volumes", LIST_KEYS, &config->volumes) ||
	    read_list(document, &settings, "ExposedPorts", LIST_KEYS, &config->ports) ||
	    read_list(document, &settings, "Labels", LIST_PAIRS, &config->labels) ||
	    get_text(document, &settings, "WorkingDir", &config->workdir) ||
	    get_text(document, &settings, "User", &config->user) ||
	    get_text(document, &settings, "StopSignal", &config->stop_signal)) {
		return -1;
	}

	if (manifest->is_artifact) {
		return 0;
	}

	return read_program(document, config) || read_environment(document, config) || read_volumes(document, config) ||
			       read_labels(document, config) || read_diff_ids(document, manifest->layers_count, config)
		       ? -1
		       : 0;
}

int ocre_oci_config_parse(const char *text, size_t size, const struct ocre_oci_manifest *manifest, const char *platform,
			  struct ocre_oci_config *config, struct ocre_error *error)
{
	struct document document = {.name = "config", .error = error};

	*config = (struct ocre_oci_config){0};

	if (read_config(&document, text, size, manifest, platform, config)) {
		ocre_oci_config_free(config);
		return -1;
	}

	return 0;
}

void ocre_oci_config_free(struct ocre_oci_config *config)
{
	for (size_t i = 0; i < config->needs_count; i++) {
		ocre_oci_need_free(&config->needs[i]);
	}

	free(config->needs);
	free(config->diff_ids);
	free(config->platform);
	free(config->created);
	free(config->program);
	free(config->workdir);
	free(config->user);
	free(config->stop_signal);
	free(config->entrypoint);
	free(config->command);
	free(config->environment);
	free(config->volumes);
	free(config->ports);
	free(config->labels);
	*config = (struct ocre_oci_config){0};
}
