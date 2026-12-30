/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>

#include "files.h"
#include "text.h"

/* A layer removes a file of the layers below with an empty file, whose name is this and the one of the file */

#define WHITEOUT	 ".wh."
#define WHITEOUT_SIZE	 (sizeof(WHITEOUT) - 1)
#define WHITEOUT_OPAQUE	 ".wh..wh..opq"

#define MAX_LINKS	 8

#define PATH_BUFFER_SIZE (OCRE_OCI_MAX_PATH_SIZE + 1)

static bool is_below(const char *path, const char *directory, size_t directory_len)
{
	return !strncmp(path, directory, directory_len) && (!directory_len || path[directory_len] == '/');
}

static struct ocre_oci_file *lookup(const struct ocre_oci_files *files, const char *path, size_t len)
{
	for (size_t i = 0; i < files->count; i++) {
		if (!strncmp(files->files[i].path, path, len) && !files->files[i].path[len]) {
			return &files->files[i];
		}
	}

	return NULL;
}

static void free_file(struct ocre_oci_file *file)
{
	free(file->path);
	free(file->link);
}

/* Removes what the layers below have in this directory, and with itself also the path. An empty path is the root. */

static void remove_below(struct ocre_oci_files *files, const char *path, unsigned int layer, bool itself)
{
	const size_t len = strlen(path);
	size_t kept = 0;

	for (size_t i = 0; i < files->count; i++) {
		struct ocre_oci_file *file = &files->files[i];

		if (file->added < layer && (is_below(file->path, path, len) || (itself && !strcmp(file->path, path)))) {
			free_file(file);
			continue;
		}

		files->files[kept++] = *file;
	}

	files->count = kept;
}

/* Everything above a file has to be a directory, but it does not have to be in the table. If it is a link, other
 * programs write through it. This looks at the table only once, because a path can have hundreds of levels. */

static int check_above(const struct ocre_oci_files *files, const char *path, struct ocre_error *error)
{
	for (size_t i = 0; i < files->count; i++) {
		const struct ocre_oci_file *file = &files->files[i];

		if (file->type != OCRE_OCI_DIRECTORY && is_below(path, file->path, strlen(file->path))) {
			ocre_error_set(
				error, OCRE_ERROR_FAILED,
				"The image is not valid: it has the file '/%.256s', but '/%.256s' is not a directory",
				path, file->path);
			return -1;
		}
	}

	return 0;
}

static int check_empty(const struct ocre_oci_files *files, const char *path, struct ocre_error *error)
{
	const size_t len = strlen(path);

	for (size_t i = 0; i < files->count; i++) {
		if (is_below(files->files[i].path, path, len)) {
			ocre_error_set(
				error, OCRE_ERROR_FAILED,
				"The image is not valid: it has the file '/%.256s', but '/%.256s' is not a directory",
				files->files[i].path, path);
			return -1;
		}
	}

	return 0;
}

static int no_memory(struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "There is not enough memory");

	return -1;
}

/* Puts it into the table, which owns the path and the link after this, also after a failure */

static int put(struct ocre_oci_files *files, struct ocre_oci_file *file, struct ocre_error *error)
{
	struct ocre_oci_file *old = lookup(files, file->path, strlen(file->path));

	if (old) {
		free_file(old);
		*old = *file;
		return 0;
	}

	if (files->count == files->capacity) {
		const size_t capacity = files->capacity ? 2 * files->capacity : 4;
		struct ocre_oci_file *array = realloc(files->files, capacity * sizeof(*array));

		if (!array) {
			free_file(file);
			return no_memory(error);
		}

		files->files = array;
		files->capacity = capacity;
	}

	files->files[files->count++] = *file;

	return 0;
}

/* Adds the missing directories of a path, beginning with the deepest one. The path is cut for this. If a directory is
 * there, somebody else cares about the ones above it. It belongs to this layer now, so this layer cannot remove it
 * anymore. */

static int add_parents(struct ocre_oci_files *files, char *path, unsigned int layer, struct ocre_error *error)
{
	char *slash;

	while ((slash = strrchr(path, '/'))) {
		*slash = '\0';

		struct ocre_oci_file *old = lookup(files, path, strlen(path));

		if (old) {
			old->added = old->type == OCRE_OCI_DIRECTORY ? layer : old->added;
			return 0;
		}

		const struct ocre_oci_file directory = {.path = path, .type = OCRE_OCI_DIRECTORY, .layer = layer};

		if (ocre_oci_files_add(files, &directory, error)) {
			return -1;
		}
	}

	return 0;
}

/* The name begins with ".wh.". Returns negative if this is not valid. The directory stays, also if nothing is left in
 * it.
 */

static int remove_file(struct ocre_oci_files *files, char *path, char *name, unsigned int layer,
		       struct ocre_error *error)
{
	if (!strcmp(name, WHITEOUT_OPAQUE)) {
		/* The directory without the '/', or the root directory */

		char *end = name == path ? name : name - 1;
		const char old = *end;

		*end = '\0';
		remove_below(files, path, layer, false);
		*end = old;

		return add_parents(files, path, layer, error);
	}

	const char *removed = name + WHITEOUT_SIZE;

	/* Files of an old system for the layers, which has no meaning here */

	if (!strncmp(removed, WHITEOUT, WHITEOUT_SIZE)) {
		return 0;
	}

	if (!*removed || !strcmp(removed, ".") || !strcmp(removed, "..")) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The image is not valid: it removes a file without a name");
		return -1;
	}

	memmove(name, removed, strlen(removed) + 1);
	remove_below(files, path, layer, true);

	return add_parents(files, path, layer, error);
}

/* A hard link is a second name for a file that is already there */

static int resolve_hard_link(const struct ocre_oci_files *files, struct ocre_oci_file *file, struct ocre_error *error)
{
	const struct ocre_oci_file *target =
		ocre_oci_clean_path(file->link) ? NULL : lookup(files, file->link, strlen(file->link));

	if (!target || target->type != OCRE_OCI_FILE) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The image is not valid: '/%.256s' is a link to nothing",
			       file->path);
		return -1;
	}

	file->type = OCRE_OCI_FILE;
	file->layer = target->layer;
	file->offset = target->offset;
	file->size = target->size;
	free(file->link);
	file->link = NULL;

	return 0;
}

static int check_entry(const struct ocre_oci_files *files, struct ocre_oci_file *file, struct ocre_error *error)
{
	if (check_above(files, file->path, error)) {
		return -1;
	}

	if (file->type == OCRE_OCI_HARD_LINK && resolve_hard_link(files, file, error)) {
		return -1;
	}

	return 0;
}

static int add_copy(struct ocre_oci_files *files, struct ocre_oci_file *file, struct ocre_error *error)
{
	if (ocre_oci_clean_path(file->path)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The image is not valid: a file has '..' in its path");
		goto failed;
	}

	char *slash = strrchr(file->path, '/');
	char *name = slash ? slash + 1 : file->path;
	const bool is_whiteout = !strncmp(name, WHITEOUT, WHITEOUT_SIZE);

	/* The root directory is always there */

	if (!*name && file->type != OCRE_OCI_DIRECTORY) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The image is not valid: it has a file without a name");
		goto failed;
	}

	if (is_whiteout || !*name) {
		const int rc = is_whiteout ? remove_file(files, file->path, name, file->added, error) : 0;

		free_file(file);
		return rc;
	}

	if (check_entry(files, file, error)) {
		goto failed;
	}

	/* Another layer can replace a directory with a file. If both are directories, they have the files of both. */

	if (file->type != OCRE_OCI_DIRECTORY) {
		remove_below(files, file->path, file->added, false);

		if (check_empty(files, file->path, error)) {
			goto failed;
		}
	}

	return put(files, file, error);

failed:
	free_file(file);

	return -1;
}

int ocre_oci_files_add(struct ocre_oci_files *files, const struct ocre_oci_file *entry, struct ocre_error *error)
{
	struct ocre_oci_file file = *entry;

	/* This also counts what is replaced, so many entries with the same name cannot take a lot of time */

	if (files->entries++ == CONFIG_OCRE_IMAGE_MAX_FILES) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The image has too many files. This Ocre can use %d",
			       CONFIG_OCRE_IMAGE_MAX_FILES);
		return -1;
	}

	const bool is_link = entry->type == OCRE_OCI_LINK || entry->type == OCRE_OCI_HARD_LINK;

	file.added = entry->layer;
	file.path = strdup(entry->path);
	file.link = is_link ? strdup(entry->link) : NULL;

	if (!file.path || (is_link && !file.link)) {
		free_file(&file);
		return no_memory(error);
	}

	return add_copy(files, &file, error);
}

/* Replaces the start of the path, with this length, by the target of the link. Returns negative if it is too long. */

static int follow_link(char *path, size_t len, const char *link)
{
	const size_t link_len = strlen(link);
	const size_t rest = strlen(path + len) + 1;

	if (link_len + rest > PATH_BUFFER_SIZE) {
		return -1;
	}

	memmove(path + link_len, path + len, rest);
	memcpy(path, link, link_len);

	return 0;
}

/* Removes the last part of a path with this length, and returns the new length */

static size_t parent(const char *path, size_t len)
{
	while (len && path[len - 1] != '/') {
		len--;
	}

	return len ? len - 1 : 0;
}

const struct ocre_oci_file *ocre_oci_files_find(const struct ocre_oci_files *files, const char *path)
{
	const struct ocre_oci_file *file = NULL;
	const size_t path_len = strlen(path);
	int links = 0;

	if (path_len > OCRE_OCI_MAX_PATH_SIZE) {
		errno = ENOENT;
		return NULL;
	}

	/* The first half has what was already resolved, and the second one the rest */

	char *resolved = malloc(2 * PATH_BUFFER_SIZE);

	if (!resolved) {
		errno = ENOMEM;
		return NULL;
	}

	char *rest = resolved + PATH_BUFFER_SIZE;
	size_t len = 0;

	memcpy(rest, path, path_len + 1);

	while (*rest) {
		const size_t start = strspn(rest, "/");
		const size_t part = strcspn(rest + start, "/");
		const char *name = rest + start;
		const size_t old_len = len;

		if (part == 2 && !memcmp(name, "..", 2)) {
			len = parent(resolved, len);
			file = len ? lookup(files, resolved, len) : NULL;
		} else if (part && !(part == 1 && *name == '.')) {
			if (len + (len > 0) + part > OCRE_OCI_MAX_PATH_SIZE) {
				file = NULL;
				break;
			}

			if (len) {
				resolved[len++] = '/';
			}

			memcpy(resolved + len, name, part);
			len += part;
			file = lookup(files, resolved, len);
		}

		if (file && file->type == OCRE_OCI_LINK) {
			/* It is relative to the directory where it is, or to the root directory of the image */

			len = file->link[0] == '/' ? 0 : old_len;

			if (!*file->link || ++links > MAX_LINKS || follow_link(rest, start + part, file->link)) {
				file = NULL;
				break;
			}

			/* This is the result if the target is only "." */

			file = len ? lookup(files, resolved, len) : NULL;
			continue;
		}

		memmove(rest, rest + start + part, strlen(rest + start + part) + 1);

		/* Only a directory has something below it. It can be missing in the table. */

		if (*rest && file && file->type != OCRE_OCI_DIRECTORY) {
			file = NULL;
			break;
		}
	}

	free(resolved);

	if (!file) {
		errno = ENOENT;
	}

	return file;
}

int ocre_oci_files_complete(struct ocre_oci_files *files, struct ocre_error *error)
{
	const size_t count = files->count;

	for (size_t i = 0; i < count; i++) {
		char *path = strdup(files->files[i].path);

		if (!path) {
			return no_memory(error);
		}

		const int rc = add_parents(files, path, files->files[i].layer, error);

		free(path);

		if (rc) {
			return -1;
		}
	}

	return 0;
}

const char *ocre_oci_files_get_child(const struct ocre_oci_files *files, const char *directory, unsigned int index)
{
	const size_t len = strlen(directory);

	for (size_t i = 0; i < files->count; i++) {
		const char *path = files->files[i].path;

		if (!is_below(path, directory, len)) {
			continue;
		}

		const char *name = path + len + (len > 0);

		if (!strchr(name, '/') && !index--) {
			return name;
		}
	}

	return NULL;
}

void ocre_oci_files_free(struct ocre_oci_files *files)
{
	for (size_t i = 0; i < files->count; i++) {
		free_file(&files->files[i]);
	}

	free(files->files);
	*files = (struct ocre_oci_files){0};
}
