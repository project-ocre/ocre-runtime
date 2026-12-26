/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <strings.h>
#include <dirent.h>
#include <pthread.h>
#include <sys/stat.h>

#include <uthash/utlist.h>

#include <ocre/ocre.h>
#include <ocre/platform/lock.h>
#include <ocre/platform/log.h>
#include <ocre/runtime/wamr/wasip1.h>

#include "context.h"
#include "ocre.h"
#include "util/directory.h"
#include "util/rm_rf.h"

LOG_MODULE_REGISTER(ocre, CONFIG_OCRE_LOG_LEVEL);

/* List of runtime engines */

struct runtime_node {
	const struct ocre_runtime_vtable *runtime;
	bool initialized;
	struct runtime_node *next;
};

struct context_node {
	struct ocre_context *context;
	char *working_directory;
	int lock;
	struct context_node *next;
};

static struct runtime_node *runtimes = NULL;
static struct context_node *contexts = NULL;
static pthread_mutex_t contexts_mutex = PTHREAD_MUTEX_INITIALIZER;

int ocre_populate_context_workdir(const char *working_directory)
{
	int rc = -1;
	char *containers_path = NULL;
	char *images_path = NULL;

	rc = ocre_util_create_directory(working_directory);
	if (rc) {
		LOG_ERR("Failed to create Ocre working directory '%s': errno=%d", working_directory, errno);
		return -1;
	}

	containers_path = malloc(strlen(working_directory) + strlen("/containers") + 1);
	if (!containers_path) {
		LOG_ERR("Failed to allocate memory for container workdir path");
		rc = -1;
		goto finish;
	}

	sprintf(containers_path, "%s/containers", working_directory);

	rc = ocre_util_create_directory(containers_path);
	if (rc) {
		LOG_ERR("Failed to create Ocre containers directory '%s': errno=%d", containers_path, errno);
		goto finish;
	}

	images_path = malloc(strlen(working_directory) + strlen("/images") + 1);
	if (!images_path) {
		LOG_ERR("Failed to allocate memory for images path");
		rc = -1;
		goto finish;
	}

	sprintf(images_path, "%s/images", working_directory);

	rc = ocre_util_create_directory(images_path);
	if (rc) {
		LOG_ERR("Failed to create Ocre images directory '%s': errno=%d", images_path, errno);
		goto finish;
	}

finish:
	free(containers_path);
	free(images_path);

	return rc;
}

#if CONFIG_OCRE_FILESYSTEM
/* The daemonless program on Linux saves the settings of its containers, so they stay in the context until the user
 * removes them. Anything else is left from a process that did not exit cleanly.
 */
static bool is_saved_container(const char *name, const char *path)
{
	struct stat st;
	char *config_path;
	bool ret;

	if (name[0] == '.') {
		return false;
	}

	config_path = malloc(strlen(path) + strlen("/" OCRE_CONTAINER_CONFIG_FILE) + 1);
	if (!config_path) {
		return true;
	}

	sprintf(config_path, "%s/" OCRE_CONTAINER_CONFIG_FILE, path);

	ret = !stat(config_path, &st);

	free(config_path);

	return ret;
}

int ocre_delete_container_workdirs(const char *working_directory)
{
	int ret = -1;
	DIR *d = NULL;
	const struct dirent *dir = NULL;

	char *containers_path = malloc(strlen(working_directory) + strlen("/containers") + 1);
	if (!containers_path) {
		LOG_ERR("Failed to allocate memory for container workdir path");
		return -1;
	}

	sprintf(containers_path, "%s/containers", working_directory);

	d = opendir(containers_path);
	if (!d) {
		LOG_ERR("Failed to open directory '%s': errno=%d", containers_path, errno);
		goto finish;
	}

	while ((dir = readdir(d)) != NULL) {
		if (!strcmp(dir->d_name, ".") || !strcmp(dir->d_name, "..")) {
			continue;
		}

		char *container_workdir_path = malloc(strlen(containers_path) + strlen(dir->d_name) + 2);
		if (!container_workdir_path) {
			LOG_ERR("Failed to allocate memory for container workdir path");
			goto finish;
		}

		strcpy(container_workdir_path, containers_path);
		strcat(container_workdir_path, "/");
		strcat(container_workdir_path, dir->d_name);

		if (is_saved_container(dir->d_name, container_workdir_path)) {
			free(container_workdir_path);
			continue;
		}

		if (ocre_util_rm_rf(container_workdir_path)) {
			LOG_ERR("Failed to remove container workdir '%s': errno=%d", container_workdir_path, errno);
			free(container_workdir_path);
			goto finish;
		}

		free(container_workdir_path);
	}

	ret = 0;

finish:
	if (d) {
		closedir(d);
	}

	free(containers_path);

	return ret;
}
#endif

/* Go to the next name of a path, which is not "." */
static const char *next_name(const char *path)
{
	for (;;) {
		path += strspn(path, "/");

		if (path[0] != '.' || (path[1] != '/' && path[1] != '\0')) {
			return path;
		}

		path++;
	}
}

/* Compare two paths. A repeated '/' is the same as one, and the one at the end and the name "." do not count. Where
 * there are no file locks, such as on Zephyr, only this stops two contexts from using the same directory.
 */
static bool is_same_directory(const char *a, const char *b)
{
	if ((a[0] == '/') != (b[0] == '/')) {
		return false;
	}

	for (;;) {
		a = next_name(a);
		b = next_name(b);

		const size_t len = strcspn(a, "/");

		if (len != strcspn(b, "/") || strncmp(a, b, len)) {
			return false;
		}

		if (!len) {
			return true;
		}

		a += len;
		b += len;
	}
}

static int ocre_destroy_context_locked(struct ocre_context *context)
{
	int rc;
	struct context_node *node = NULL;
	struct context_node *elt = NULL;

	LL_FOREACH_SAFE(contexts, node, elt)
	{
		if (node->context == context) {
			rc = ocre_context_destroy(context);
			if (rc) {
				LOG_ERR("Failed to destroy context: rc=%d", rc);
				return rc;
			}

			LL_DELETE(contexts, node);

			ocre_platform_unlock_directory(node->lock);
			free(node->working_directory);
			free(node);

			return 0;
		}
	}

	return -1;
}

struct ocre_context *ocre_create_context(const char *workdir)
{
	int rc;
	struct context_node *add = NULL;
	struct context_node *elt;
	struct ocre_context *context = NULL;

	if (!workdir) {
		workdir = CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY;
		LOG_INF("Using default working directory: %s", workdir);
	}

	rc = pthread_mutex_lock(&contexts_mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
		return NULL;
	}

	LL_FOREACH(contexts, elt)
	{
		if (is_same_directory(elt->working_directory, workdir)) {
			LOG_INF("Context already exists for working directory: %s", workdir);
			goto error;
		}
	}

	add = malloc(sizeof(struct context_node));
	if (!add) {
		LOG_ERR("Failed to allocate memory for context node: errno=%d", errno);
		goto error;
	}

	memset(add, 0, sizeof(struct context_node));
	add->lock = -1;

	add->working_directory = strdup(workdir);
	if (!add->working_directory) {
		LOG_ERR("Failed to allocate memory for working directory: errno=%d", errno);
		goto error;
	}

	/* Initialize working directory */

	rc = ocre_populate_context_workdir(add->working_directory);
	if (rc) {
		LOG_ERR("Failed to populate Ocre working directory: rc=%d", rc);
		goto error;
	}

	/* Another process could be running containers from this directory: do not touch them */

	add->lock = ocre_platform_lock_directory(add->working_directory, false);
	if (add->lock < 0) {
		if (errno == EBUSY) {
			LOG_ERR("Working directory '%s' is in use by another process", add->working_directory);
		} else {
			LOG_ERR("Failed to lock working directory '%s': errno=%d", add->working_directory, errno);
		}

		goto error;
	}

#if CONFIG_OCRE_FILESYSTEM
	ocre_delete_container_workdirs(add->working_directory);
#endif

	context = ocre_context_create(add->working_directory, NULL, 0, true);
	if (!context) {
		LOG_ERR("Failed to create Ocre context");
		goto error;
	}

	add->context = context;

	LL_APPEND(contexts, add);

	goto finish;

error:
	if (add) {
		ocre_platform_unlock_directory(add->lock);
		free(add->working_directory);
	}

	free(add);

finish:
	rc = pthread_mutex_unlock(&contexts_mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
	}

	return context;
};

int ocre_destroy_context(struct ocre_context *context)
{
	int rc = -1;

	if (!context) {
		LOG_ERR("Invalid context");
		return -1;
	}

	rc = pthread_mutex_lock(&contexts_mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
		return -1;
	}

	int ret = 0;

	rc = ocre_destroy_context_locked(context);
	if (rc) {
		LOG_ERR("Failed to destroy context: rc=%d", rc);
		ret = -1;
	}

	rc = pthread_mutex_unlock(&contexts_mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
		return -1;
	}

	return ret;
};

int ocre_initialize(const struct ocre_runtime_vtable *const vtable[])
{
	LOG_INF("Ocre version %s", ocre_build_configuration.version);
	LOG_INF("Commit ID: %s", ocre_build_configuration.commit_id);
	LOG_INF("Build information: %s", ocre_build_configuration.build_info);
	LOG_INF("Build date: %s", ocre_build_configuration.build_date);

	/* Reinitialize the static variables */

	runtimes = NULL;
	contexts = NULL;

	/* Add the built-in runtime engine to the list */

	struct runtime_node *wamr = malloc(sizeof(struct runtime_node));
	if (!wamr) {
		LOG_ERR("Failed to allocate memory for the runtime engine");
		return -1;
	}

	memset(wamr, 0, sizeof(struct runtime_node));
	wamr->runtime = &ocre_wamr_vtable;

	LL_APPEND(runtimes, wamr);

	/* Add extra runtime engines */

	if (vtable) {
		for (int i = 0; vtable[i] != NULL; i++) {
			struct runtime_node *elt;
			LL_FOREACH(runtimes, elt)
			{
				if (!strcmp(elt->runtime->runtime_name, vtable[i]->runtime_name)) {
					LOG_ERR("Runtime '%s' already registered", vtable[i]->runtime_name);
					goto error;
				}
			}

			struct runtime_node *add = malloc(sizeof(struct runtime_node));
			if (!add) {
				LOG_ERR("Failed to allocate memory for the runtime engine");
				goto error;
			}

			memset(add, 0, sizeof(struct runtime_node));
			add->runtime = vtable[i];

			LL_APPEND(runtimes, add);

			LOG_INF("Registered '%s'", vtable[i]->runtime_name);
		}
	}

	/* Initialize all runtime engines in the list */

	struct runtime_node *elt, *tmp;

	LL_FOREACH(runtimes, elt)
	{
		if (elt->runtime->init && elt->runtime->init()) {
			LOG_ERR("Failed to initialize '%s'", elt->runtime->runtime_name);
			ocre_deinitialize();
			return -1;
		}

		elt->initialized = true;

		LOG_INF("Initialized '%s'", elt->runtime->runtime_name);
	}

	return 0;

error:
	LL_FOREACH_SAFE(runtimes, elt, tmp)
	{
		LL_DELETE(runtimes, elt);

		free(elt);
	}

	return -1;
}

const struct ocre_runtime_vtable *ocre_get_runtime(const char *name)
{
	if (!name) {
		return NULL;
	}

	struct runtime_node *elt;

	LL_FOREACH(runtimes, elt)
	{
		if (!strcmp(elt->runtime->runtime_name, name)) {
			return elt->runtime;
		}
	}

	return NULL;
}

void ocre_deinitialize(void)
{
	struct context_node *c_node, *c_tmp;

	/* Destroy all contexts */

	LL_FOREACH_SAFE(contexts, c_node, c_tmp)
	{
		if (ocre_destroy_context_locked(c_node->context)) {
			LOG_ERR("Failed to destroy context %p", c_node->context);
		}
	}

	/* A container that does not end is still inside its runtime engine */

	if (contexts) {
		LOG_ERR("The runtime engines stay, because they still have containers");
		return;
	}

	/* Deinitialize all runtime engines */

	while (runtimes) {
		struct runtime_node *node = runtimes;

		LL_DELETE(runtimes, node);

		if (node->initialized && node->runtime->deinit && node->runtime->deinit()) {
			LOG_ERR("Failed to deinitialize '%s'", node->runtime->runtime_name);
		}

		free(node);
	}
}
