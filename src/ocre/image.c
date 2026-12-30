/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include "image.h"
#include "oci/digest.h"
#include "oci/info.h"
#include "oci/keys.h"
#include "oci/load.h"
#include "oci/names.h"
#include "oci/reference.h"
#include "oci/requirements.h"
#include "oci/save.h"
#include "oci/signature.h"
#include "oci/store.h"
#include "ocre.h"
#include "registry/settings.h"
#include "util/config_directory.h"
#include "util/directory.h"
#include "util/string_array.h"

LOG_MODULE_REGISTER(image, CONFIG_OCRE_LOG_LEVEL);

/* The tar file of a layer. This is only against files that never end. */
#define MAX_LAYER_SIZE ((uint64_t)1 << 30)

static char *get_images_dir(const char *workdir, struct ocre_error *error)
{
	char *path = ocre_util_path("%s/" OCRE_IMAGES_DIR, workdir);

	if (!path) {
		LOG_ERR("Failed to allocate memory for the path of the images");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	}

	return path;
}

int ocre_image_find(const char *workdir, const char *images_dir, const char *name, uint8_t *digest, char **found,
		    struct ocre_error *error)
{
	char *full_name = NULL;
	struct ocre_error problem = {0};

	/* Without looking at the settings: a mistake there does not matter for an image that the user has loaded */

	if (strchr(name, '@')) {
		/* Only the digest counts */

		return ocre_oci_store_find(images_dir, name, digest, found, error);
	}

	int ret = ocre_oci_store_find_exact(images_dir, name, digest, found, error);

	if (ret) {
		return ret > 0 ? 0 : -1;
	}

	const int completed =
		ocre_registry_complete_name(ocre_util_get_config_directory(workdir), name, &full_name, error);

	if (completed <= 0) {
		return completed ? -1 : ocre_oci_store_find(images_dir, name, digest, found, error);
	}

	/* The one that "ocre pull" gets. Only after it, the names that Docker and Podman use in their files. */

	ret = ocre_oci_store_find(images_dir, full_name, digest, found, &problem);

	if (ret && problem.code == OCRE_ERROR_NOT_FOUND) {
		struct ocre_error other = {0};

		ret = ocre_oci_store_find(images_dir, name, digest, found, &other);

		if (ret && other.code != OCRE_ERROR_NOT_FOUND) {
			ocre_error_clear(&problem);
			problem = other;
		} else {
			ocre_error_clear(&other);
		}
	}

	if (ret) {
		ocre_error_set(error, problem.code, "%s", problem.text);
	}

	ocre_error_clear(&problem);
	free(full_name);

	return ret;
}

static void get_digest(const uint8_t *digest, char *text)
{
	ocre_oci_store_get_dir(digest, text);
	text[strlen("sha256")] = ':';
}

static void report_errno(struct ocre_error *error, const char *what)
{
	const int saved_errno = errno;

	LOG_ERR("%s: errno=%d", what, saved_errno);
	ocre_error_set(error, OCRE_ERROR_FAILED, "%s: %s", what, strerror(saved_errno));
}

/* List */

struct listing {
	const uint8_t *digest; /* Only this one. NULL for all */
	const char *name;      /* Only this name. NULL for all */
	void (*callback)(void *arg, const struct ocre_image *image);
	void *arg;
	struct ocre_error *error;
	bool failed;
};

static int list_image(void *arg, const struct ocre_oci_image *stored)
{
	struct listing *listing = arg;
	char digest[OCRE_OCI_IMAGE_DIR_SIZE];

	if ((listing->digest && memcmp(listing->digest, stored->digest, OCRE_OCI_DIGEST_SIZE)) ||
	    (listing->name && (!stored->name || strcmp(listing->name, stored->name)))) {
		return 0;
	}

	get_digest(stored->digest, digest);

	struct ocre_image image = {.name = stored->name, .digest = digest};

	/* The user needs its digest to remove it */

	if (stored->info) {
		image.platform = stored->info->platform;
		image.size = stored->info->size;
		image.created = stored->info->created;
	} else {
		listing->failed = true;

		if (stored->error == EINVAL) {
			ocre_error_set(listing->error, OCRE_ERROR_FAILED,
				       "Image '%s' is damaged. Load it again, or remove it", digest);
		} else {
			ocre_error_set(listing->error, OCRE_ERROR_FAILED, "Failed to read image '%s': %s", digest,
				       strerror(stored->error));
		}
	}

	listing->callback(listing->arg, &image);

	return 0;
}

/* Before version 0.9.0, an image was a single file here. The user has to know that it is not used anymore. */
static int list_old_files(const char *images_dir, void (*callback)(void *arg, const struct ocre_image *image),
			  void *arg)
{
	int ret = 0;
	const struct dirent *entry;
	DIR *d = opendir(images_dir);

	if (!d) {
		return -1;
	}

	while (!ret && (errno = 0, entry = readdir(d))) {
		struct stat st;
		char *path;

		if (!strcmp(entry->d_name, "names") || !ocre_is_valid_name(entry->d_name)) {
			continue;
		}

		path = ocre_util_path("%s/%s", images_dir, entry->d_name);

		if (!path) {
			ret = -1;
		} else if (!stat(path, &st) && S_ISREG(st.st_mode)) {
			const struct ocre_image image = {.name = entry->d_name, .size = st.st_size};

			callback(arg, &image);
		}

		free(path);
	}

	const int saved_errno = errno;

	closedir(d);
	errno = saved_errno;

	return ret || saved_errno ? -1 : 0;
}

int ocre_image_list(const char *workdir, const char *name, void (*callback)(void *arg, const struct ocre_image *image),
		    void *arg, struct ocre_error *error)
{
	int ret = -1;
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	char *complete_name = NULL;
	char *images_dir = get_images_dir(workdir, error);

	if (!images_dir) {
		return -1;
	}

	if (!name || !ocre_image_find(workdir, images_dir, name, digest, &complete_name, error)) {
		struct listing listing = {
			.digest = name ? digest : NULL,
			.name = complete_name,
			.callback = callback,
			.arg = arg,
			.error = error,
		};

		/* What cannot be read does not hide the rest */

		ret = ocre_oci_store_list(images_dir, list_image, &listing);

		if (ret) {
			report_errno(error, "Failed to read the images");
		}

		if (!name && list_old_files(images_dir, callback, arg)) {
			report_errno(error, "Failed to read the images");
			ret = -1;
		}

		ret = listing.failed ? -1 : ret;
	}

	free(complete_name);
	free(images_dir);

	return ret;
}

/* Inspect */

struct inspection {
	void (*callback)(void *arg, const char *field, const char *value);
	void *arg;
	const uint8_t *digest;
};

static void show(const struct inspection *inspection, const char *field, const char *value)
{
	if (value) {
		inspection->callback(inspection->arg, field, value);
	}
}

static void show_all(const struct inspection *inspection, const char *field, char *const *values)
{
	for (; values && *values; values++) {
		show(inspection, field, *values);
	}
}

static void show_number(const struct inspection *inspection, const char *field, uint64_t value)
{
	char text[24];

	snprintf(text, sizeof(text), "%" PRIu64, value);
	show(inspection, field, text);
}

static int show_name(void *arg, const char *name, const uint8_t *digest)
{
	const struct inspection *inspection = arg;

	if (!memcmp(digest, inspection->digest, OCRE_OCI_DIGEST_SIZE)) {
		show(inspection, "name", name);
	}

	return 0;
}

/* What everybody who creates a container would be told */
static void show_warnings(const struct inspection *inspection, const char *name, const struct ocre_oci_info *info)
{
	static const char *const all[] = {"all", NULL};
	struct ocre_error problem = {0};
	struct ocre_oci_requirements requirements = {0};
	struct ocre_oci_given given = {.image = name, .volumes = (const char *const *)info->volumes};

	if (ocre_oci_requirements_check((const char *const *)info->needs, &given, &requirements, &problem)) {
		/* What is only missing is in the needs, and that is a list. The rest is something that only a newer
		 * version can do.
		 */

		if (problem.text && !strchr(problem.text, '\n')) {
			show(inspection, "warning", problem.text);
		}

		ocre_oci_requirements_clear(&requirements);
		given.no_needs = all;
		(void)ocre_oci_requirements_check((const char *const *)info->needs, &given, &requirements, NULL);
	}

	show_all(inspection, "warning", requirements.warnings);
	ocre_oci_requirements_clear(&requirements);
	ocre_error_clear(&problem);
}

/* Shows nothing if there are no trusted keys, or if none of them is right. It is still possible to look at an image if
 * something is wrong with the keys.
 */
static int show_signature(const struct inspection *inspection, const char *workdir, const char *images_dir,
			  const char *dir, struct ocre_error *error)
{
	const char *key = NULL;
	struct ocre_oci_keys keys;
	struct ocre_oci_signatures signatures;
	struct ocre_error problem = {0};

	if (ocre_oci_keys_read(ocre_util_get_config_directory(workdir), &keys, &problem)) {
		show(inspection, "warning", problem.text ? problem.text : "There is not enough memory");
		ocre_error_clear(&problem);
		return 0;
	}

	if (ocre_oci_signatures_read(images_dir, dir, &signatures)) {
		report_errno(error, "Failed to read the image");
		ocre_oci_keys_free(&keys);
		return -1;
	}

	const enum ocre_oci_signature_result result =
		ocre_oci_signatures_check(&signatures, inspection->digest, &keys, &key);

	if (result == OCRE_OCI_SIGNED) {
		show(inspection, "signature", key);
	}

	ocre_oci_signatures_free(&signatures);
	ocre_oci_keys_free(&keys);

	return result == OCRE_OCI_NOT_CHECKED ? ocre_oci_signature_explain(result, error) : 0;
}

int ocre_image_inspect(const char *workdir, const char *name,
		       void (*callback)(void *arg, const char *field, const char *value), void *arg,
		       struct ocre_error *error)
{
	int ret = -1;
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	char dir[OCRE_OCI_IMAGE_DIR_SIZE];
	struct ocre_oci_info info = {0};
	char *images_dir = get_images_dir(workdir, error);
	const struct inspection inspection = {.callback = callback, .arg = arg, .digest = digest};

	if (!images_dir) {
		return -1;
	}

	if (ocre_image_find(workdir, images_dir, name, digest, NULL, error)) {
		goto finish;
	}

	ocre_oci_store_get_dir(digest, dir);

	if (ocre_oci_store_read_info(images_dir, dir, &info) ||
	    ocre_oci_names_list(images_dir, show_name, (void *)&inspection)) {
		report_errno(error, "Failed to read the image");
		goto finish;
	}

	/* An artifact has a platform too */

	const struct ocre_runtime_vtable *runtime =
		info.runtime ? ocre_get_runtime(info.runtime) : ocre_choose_runtime(info.platform, info.aot, NULL);

	if (show_signature(&inspection, workdir, images_dir, dir, error)) {
		goto finish;
	}

	get_digest(digest, dir);
	show(&inspection, "digest", dir);
	show(&inspection, "platform", info.platform);

	if (runtime) {
		show(&inspection, "runtime", runtime->runtime_name);
	}

	show_number(&inspection, "size", info.size);
	show(&inspection, "created", info.created);

	if (info.program) {
		char *program = ocre_util_path("/%s", info.program);

		show(&inspection, "program", program);
		free(program);
	}

	show_number(&inspection, "program_size", info.program_size);
	show_all(&inspection, "entrypoint", info.entrypoint);
	show_all(&inspection, "cmd", info.command);
	show_all(&inspection, "env", info.environment);
	show_all(&inspection, "volume", info.volumes);
	show_all(&inspection, "port", info.ports);
	show_all(&inspection, "need", info.needs);
	show_all(&inspection, "label", info.labels);
	show_warnings(&inspection, name, &info);
	ret = 0;

finish:
	ocre_oci_info_clear(&info);
	free(images_dir);

	return ret;
}

/* Tag and remove */

int ocre_image_tag(const char *workdir, const char *name, const char *new_name, struct ocre_error *error)
{
	int ret = -1;
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	char *images_dir = get_images_dir(workdir, error);
	char *complete_name = images_dir ? ocre_oci_reference_get_name(new_name, error) : NULL;

	if (complete_name && !ocre_image_find(workdir, images_dir, name, digest, NULL, error)) {
		ret = ocre_oci_names_set(images_dir, complete_name, digest);

		if (ret) {
			report_errno(error, "Failed to save the name");
		}
	}

	free(complete_name);
	free(images_dir);

	return ret;
}

/* Returns 1 if a container uses the image, -1 on error */
static int check_unused(const uint8_t *digest, const char *name, const struct ocre_image_users *users,
			struct ocre_error *error)
{
	char *id = NULL;
	char text[OCRE_OCI_IMAGE_DIR_SIZE];

	get_digest(digest, text);

	const int rc = users->find(users->arg, text, &id, error);

	if (rc > 0) {
		ocre_error_set(error, OCRE_ERROR_IN_USE, "Image '%s' is used by container '%s'", name, id ? id : "");
	}

	free(id);

	return rc;
}

/* A file from before version 0.9.0. Returns 1 if there is none. */
static int remove_old_file(const char *images_dir, const char *name, struct ocre_error *error)
{
	struct stat st;
	int ret = 1;

	if (!strcmp(name, "names") || !ocre_is_valid_name(name)) {
		return 1;
	}

	char *path = ocre_util_path("%s/%s", images_dir, name);

	if (!path) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	if (!stat(path, &st) && S_ISREG(st.st_mode)) {
		ret = unlink(path);

		if (ret) {
			report_errno(error, "Failed to remove the file");
		}
	}

	free(path);

	return ret;
}

int ocre_image_remove(const char *workdir, const char *name, const struct ocre_image_users *users,
		      struct ocre_error *error)
{
	int ret = -1;
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	char *complete_name = NULL;
	struct ocre_error problem = {0};
	char *images_dir = get_images_dir(workdir, error);

	if (!images_dir) {
		return -1;
	}

	if (ocre_image_find(workdir, images_dir, name, digest, &complete_name, &problem)) {
		ret = problem.code == OCRE_ERROR_NOT_FOUND ? remove_old_file(images_dir, name, error) : 1;

		if (ret > 0) {
			ocre_error_set(error, problem.code, "%s", problem.text);
			ret = -1;
		}

		goto finish;
	}

	/* The image stays if it has another name */

	const int has_other = complete_name ? ocre_oci_store_has_name(images_dir, digest, complete_name) : 0;

	ret = has_other ? 0 : check_unused(digest, name, users, error);

	if (has_other < 0 || (!ret && ocre_oci_store_remove(images_dir, digest, complete_name))) {
		report_errno(error, "Failed to remove the image");
		ret = -1;
	}

finish:
	ocre_error_clear(&problem);
	free(complete_name);
	free(images_dir);

	return ret;
}

/* Prune */

struct candidates {
	bool all;
	bool failed;
	size_t count;
	struct candidate {
		uint8_t digest[OCRE_OCI_DIGEST_SIZE];
		uint64_t size;
		char *name;
	} *items;
};

static int add_candidate(void *arg, const struct ocre_oci_image *image)
{
	struct candidates *candidates = arg;

	if (!image->info && image->error == ENOMEM) {
		candidates->failed = true;
		return 1;
	}

	if (image->name && !candidates->all) {
		return 0;
	}

	for (size_t i = 0; i < candidates->count; i++) {
		if (!memcmp(candidates->items[i].digest, image->digest, OCRE_OCI_DIGEST_SIZE)) {
			/* This is only another name */

			return 0;
		}
	}

	struct candidate *larger = realloc(candidates->items, (candidates->count + 1) * sizeof(*larger));

	if (!larger) {
		candidates->failed = true;
		return 1;
	}

	struct candidate *item = &larger[candidates->count];

	candidates->items = larger;
	memcpy(item->digest, image->digest, OCRE_OCI_DIGEST_SIZE);
	item->size = image->info ? image->info->size : 0;
	item->name = image->name ? strdup(image->name) : NULL;
	candidates->count++;
	candidates->failed = image->name && !item->name;

	return candidates->failed ? 1 : 0;
}

int ocre_image_prune(const char *workdir, bool all, bool dry_run, const struct ocre_image_users *users,
		     void (*callback)(void *arg, const struct ocre_image *image), void *arg, struct ocre_error *error)
{
	int ret = 0;
	struct candidates candidates = {.all = all};
	char *images_dir = get_images_dir(workdir, error);

	if (!images_dir) {
		return -1;
	}

	/* One that cannot be read does not hide the others */

	const int rc = ocre_oci_store_list(images_dir, add_candidate, &candidates);

	if (candidates.failed) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		ret = -1;
	} else if (rc) {
		report_errno(error, "Failed to read all the images");
	}

	for (size_t i = 0; i < candidates.count && !ret; i++) {
		char digest[OCRE_OCI_IMAGE_DIR_SIZE];
		struct ocre_error used = {0};
		const struct candidate *item = &candidates.items[i];

		get_digest(item->digest, digest);
		ret = check_unused(item->digest, digest, users, &used);

		if (ret > 0) {
			ocre_error_clear(&used);
			ret = 0;
			continue;
		}

		if (ret) {
			ocre_error_set(error, used.code, "%s", used.text);
		} else if (!dry_run && ocre_oci_store_remove(images_dir, item->digest, NULL)) {
			report_errno(error, "Failed to remove an image");
			ret = -1;
		} else {
			const struct ocre_image image = {.name = item->name, .digest = digest, .size = item->size};

			callback(arg, &image);
		}

		ocre_error_clear(&used);
	}

	for (size_t i = 0; i < candidates.count; i++) {
		free(candidates.items[i].name);
	}

	free(candidates.items);
	free(images_dir);

	return ret || rc ? -1 : 0;
}

/* Load and save */

struct ocre_oci_load *ocre_image_load(const char *workdir, const char *name, const struct ocre_image_options *options,
				      const struct ocre_image_source *source, struct ocre_error *error)
{
	char **platforms = NULL;
	char **formats = NULL;
	struct ocre_oci_load *load = NULL;
	char *images_dir = get_images_dir(workdir, error);

	if (!images_dir) {
		return NULL;
	}

	if (ocre_get_platforms(&platforms, &formats)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		goto finish;
	}

	const char *const chosen[] = {options ? options->platform : NULL, NULL};
	const struct ocre_oci_load_options all = {
		.images_dir = images_dir,
		.config_dir = ocre_util_get_config_directory(workdir),
		.name = name,
		.platforms = chosen[0] ? chosen : (const char *const *)platforms,
		/* The one that the user has chosen can be for another device, with another version */
		.formats = chosen[0] ? NULL : (const char *const *)formats,
		.max_size = MAX_LAYER_SIZE,
#ifdef __linux__
		.keep_compressed = true,
#endif
		.loaded = options ? options->loaded : NULL,
#ifndef __linux__
		.warning = options && !options->platform ? options->warning : NULL,
#endif
		.context = options ? options->arg : NULL,
		.nameless = source && !name,
		.fetch = source ? source->fetch : NULL,
		.find_signatures = source ? source->find_signatures : NULL,
		.fetch_context = source ? source->arg : NULL,
	};

	load = ocre_oci_load_create(&all, error);

finish:
	ocre_util_string_array_free(platforms);
	ocre_util_string_array_free(formats);
	free(images_dir);

	return load;
}

int ocre_image_load_read(struct ocre_oci_load *load, int fd, struct ocre_error *error)
{
	int ret = -1;
	const size_t size = 4096;
	char *buffer = malloc(size);

	if (!buffer) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	for (;;) {
		const ssize_t len = read(fd, buffer, size);

		if (len < 0 && errno == EINTR) {
			continue;
		}

		if (len < 0) {
			report_errno(error, "Failed to read the file");
		} else if (!len) {
			ret = 0;
		}

		if (len <= 0 || ocre_oci_load_write(load, buffer, len, error)) {
			break;
		}
	}

	free(buffer);

	return ret;
}

int ocre_image_save(const char *workdir, const char *const *names, int fd, struct ocre_error *error)
{
	char *images_dir = get_images_dir(workdir, error);

	if (!images_dir) {
		return -1;
	}

	size_t count = 0;
	int ret = -1;

	while (names[count]) {
		count++;
	}

	/* The file has the names that the images really have */

	char **found = calloc(count + 1, sizeof(char *));

	for (size_t i = 0; found && i < count; i++) {
		uint8_t digest[OCRE_OCI_DIGEST_SIZE];

		if (ocre_image_find(workdir, images_dir, names[i], digest, &found[i], error) ||
		    (!found[i] && !(found[i] = strdup(names[i])))) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
			goto finish;
		}
	}

	if (found) {
		ret = ocre_oci_save(images_dir, (const char *const *)found, fd, error);
	} else {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	}

finish:
	for (size_t i = 0; found && i < count; i++) {
		free(found[i]);
	}

	free(found);
	free(images_dir);

	return ret;
}
