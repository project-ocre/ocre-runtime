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
#include <unistd.h>

#include <uthash/utlist.h>

#include <ocre/ocre.h>
#include <ocre/platform/config.h>
#include <ocre/platform/lock.h>
#include <ocre/platform/log.h>
#include <ocre/runtime/wamr/wasip1.h>

#include "context.h"
#include "log_buffer.h"
#include "oci/document.h"
#include "oci/keys.h"
#include "oci/store.h"
#include "ocre.h"
#include "util/config_directory.h"
#include "util/directory.h"
#include "util/rm_rf.h"
#include "util/string_array.h"
#include "volume.h"

#ifdef CONFIG_OCRE_VFS
#include "../vfs/vfs_container.h"
#endif

LOG_MODULE_REGISTER(ocre, CONFIG_OCRE_LOG_LEVEL);

/* List of runtime engines */

struct runtime_node {
	const struct ocre_runtime_vtable *runtime;
	bool initialized;
	struct runtime_node *next;
};

struct context_node {
	struct ocre_context *context;
	int lock;
	struct context_node *next;
};

static struct runtime_node *runtimes = NULL;
static struct context_node *contexts = NULL;
static pthread_mutex_t contexts_mutex = PTHREAD_MUTEX_INITIALIZER;

/* A mutex that is valid does not fail, so nobody has to decide what to do then */
static void lock_contexts(void)
{
	int rc = pthread_mutex_lock(&contexts_mutex);
	if (rc) {
		LOG_ERR("Failed to lock mutex: rc=%d", rc);
	}
}

static void unlock_contexts(void)
{
	int rc = pthread_mutex_unlock(&contexts_mutex);
	if (rc) {
		LOG_ERR("Failed to unlock mutex: rc=%d", rc);
	}
}

int ocre_populate_context_workdir(const char *working_directory, struct ocre_error *error)
{
	static const char *const names[] = {"", "/" OCRE_CONTAINERS_DIR, "/" OCRE_IMAGES_DIR};

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		char *path = ocre_util_path("%s%s", working_directory, names[i]);

		int rc = path ? ocre_util_create_directory(path, error) : -1;
		if (!path) {
			LOG_ERR("Failed to allocate memory for the path of the working directory");
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		}

		free(path);

		if (rc) {
			return -1;
		}
	}

	return 0;
}

#ifdef CONFIG_OCRE_FILESYSTEM
/* The daemonless program on Linux saves the settings of its containers, and so does the library if it keeps them. They
 * stay until the user removes them, also the ones with a name that is not allowed anymore. Anything else is left from a
 * process that did not exit cleanly. In doubt, it stays.
 */
static bool is_saved_container(const char *path)
{
	struct stat st;
	char *config = ocre_util_path("%s/" OCRE_CONTAINER_CONFIG_FILE, path);
	const bool saved = !config || !stat(config, &st) || (errno != ENOENT && errno != ENOTDIR);

	free(config);

	return saved;
}

int ocre_delete_container_workdirs(const char *working_directory)
{
	int ret = -1;
	bool failed = false;
	DIR *d = NULL;
	const struct dirent *dir = NULL;

	char *containers_path = ocre_util_path("%s/" OCRE_CONTAINERS_DIR, working_directory);
	if (!containers_path) {
		LOG_ERR("Failed to allocate memory for container workdir path");
		return -1;
	}

	d = opendir(containers_path);
	if (!d) {
		LOG_ERR("Failed to open directory '%s': errno=%d", containers_path, errno);
		goto finish;
	}

	while ((dir = readdir(d)) != NULL) {
		if (!strcmp(dir->d_name, ".") || !strcmp(dir->d_name, "..")) {
			continue;
		}

		char *container_workdir_path = ocre_util_path("%s/%s", containers_path, dir->d_name);
		if (!container_workdir_path) {
			LOG_ERR("Failed to allocate memory for container workdir path");
			goto finish;
		}

		/* A name with a dot is for something that is being removed */

		if (dir->d_name[0] != '.' && is_saved_container(container_workdir_path)) {
			free(container_workdir_path);
			continue;
		}

		/* The others still have to be removed. A container that ends can remove its own one at the same time.
		 */

		if (ocre_util_rm_rf(container_workdir_path) && errno != ENOENT) {
			LOG_ERR("Failed to remove container workdir '%s': errno=%d", container_workdir_path, errno);
			failed = true;
		}

		free(container_workdir_path);
	}

	ret = failed ? -1 : 0;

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
			free(node);

			return 0;
		}
	}

	return -1;
}

/* If the power was lost while an image was loaded, a part of it is still there. Without it, everything works too. */
static void clean_images(const char *workdir)
{
	char *path = ocre_util_path("%s/" OCRE_IMAGES_DIR, workdir);

	if (!path || ocre_oci_store_clean(path, true)) {
		LOG_WRN("Failed to clean the images: errno=%d", errno);
	}

	free(path);
}

struct ocre_context *ocre_create_context(const char *workdir, struct ocre_error *error)
{
	struct context_node *add = NULL;
	struct context_node *elt;
	struct ocre_context *context = NULL;

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!workdir) {
		workdir = CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY;
		LOG_INF("Using default working directory: %s", workdir);
	}

	lock_contexts();

	LL_FOREACH(contexts, elt)
	{
		if (is_same_directory(ocre_context_get_working_directory(elt->context), workdir)) {
			ocre_error_set(error, OCRE_ERROR_IN_USE,
				       "Working directory '%s' is in use by another context of this program", workdir);
			goto error;
		}
	}

	add = malloc(sizeof(struct context_node));
	if (!add) {
		LOG_ERR("Failed to allocate memory for context node: errno=%d", errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		goto error;
	}

	memset(add, 0, sizeof(struct context_node));
	add->lock = -1;

	/* Initialize working directory */

	if (ocre_populate_context_workdir(workdir, error)) {
		goto error;
	}

	/* Another process could be running containers from this directory: do not touch them */

	add->lock = ocre_platform_lock_directory(workdir, false);
	if (add->lock < 0) {
		if (errno == EBUSY) {
			ocre_error_set(error, OCRE_ERROR_IN_USE, "Working directory '%s' is in use by another process",
				       workdir);
		} else {
			const int saved_errno = errno;

			LOG_ERR("Failed to lock working directory '%s': errno=%d", workdir, saved_errno);
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to lock working directory '%s': %s", workdir,
				       strerror(saved_errno));
		}

		goto error;
	}

#ifdef CONFIG_OCRE_FILESYSTEM
	ocre_delete_container_workdirs(workdir);
	ocre_volume_clean(workdir);
#endif

	clean_images(workdir);
	ocre_oci_keys_warn(ocre_util_get_config_directory(workdir));

	context = ocre_context_create(workdir, NULL, 0, true, error);
	if (!context) {
		goto error;
	}

	add->context = context;

	LL_APPEND(contexts, add);

	goto finish;

error:
	if (add) {
		ocre_platform_unlock_directory(add->lock);
	}

	free(add);

finish:
	unlock_contexts();

	return context;
};

int ocre_destroy_context(struct ocre_context *context)
{
	if (!context) {
		LOG_ERR("Invalid context");
		return -1;
	}

	lock_contexts();

	int rc = ocre_destroy_context_locked(context);
	if (rc) {
		LOG_ERR("Failed to destroy context: rc=%d", rc);
	}

	unlock_contexts();

	return rc ? -1 : 0;
};

int ocre_initialize(const struct ocre_runtime_vtable *const vtable[])
{
	LOG_INF("Ocre version %s", ocre_build_configuration.version);
	LOG_INF("Commit ID: %s", ocre_build_configuration.commit_id);
	LOG_INF("Build information: %s", ocre_build_configuration.build_info);
	LOG_INF("Build date: %s", ocre_build_configuration.build_date);

	/* On NuttX, the variables stay when a program ends. If it did not call ocre_deinitialize(), for example because
	 * of Ctrl-C, what they point to does not work anymore. */

	static pid_t program;

	if (runtimes && program != getpid()) {
		LOG_WRN("The last program did not clean up. Its memory is lost until the device starts again");

		/* One of its threads can have had these */

		pthread_mutex_init(&contexts_mutex, NULL);
		ocre_log_buffer_forget();
#ifdef CONFIG_OCRE_VFS
		ocre_vfs_forget();
#endif
	}

	program = getpid();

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

/* The programs for Linux load and show images in a process that never starts the runtime engine, because only the
 * processes of the containers need it. So before ocre_initialize(), there is already the included one. */
static const struct runtime_node *get_runtimes(void)
{
	static const struct runtime_node included = {.runtime = &ocre_wamr_vtable};

	return runtimes ? runtimes : &included;
}

const struct ocre_runtime_vtable *ocre_get_runtime(const char *name)
{
	if (!name) {
		return NULL;
	}

	const struct runtime_node *const first = get_runtimes();
	const struct runtime_node *elt;

	LL_FOREACH(first, elt)
	{
		if (!strcmp(elt->runtime->runtime_name, name)) {
			return elt->runtime;
		}
	}

	return NULL;
}

int ocre_get_platforms(char ***platforms, char ***formats)
{
	const struct runtime_node *const first = get_runtimes();
	const struct runtime_node *elt;

	/* So that they exist, also if they are empty */

	*platforms = calloc(1, sizeof(char *));
	*formats = calloc(1, sizeof(char *));

	if (!*platforms || !*formats) {
		return -1;
	}

	LL_FOREACH(first, elt)
	{
		for (const char *const *platform = elt->runtime->platforms; platform && *platform; platform++) {
			if (ocre_util_string_array_append(platforms, *platform)) {
				return -1;
			}
		}

		if (elt->runtime->aot && ocre_util_string_array_append(formats, elt->runtime->aot)) {
			return -1;
		}
	}

	return 0;
}

static void explain_choice(const char *platform, const char *aot, struct ocre_error *error)
{
	char **platforms = NULL;
	char **formats = NULL;

	if (ocre_get_platforms(&platforms, &formats)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	} else if (!ocre_oci_platform_check(platform, (const char *const *)platforms, error)) {
		/* So it is the format */

		ocre_oci_format_check(aot, (const char *const *)formats, error);
	}

	/* Each of them is known, but not to the same runtime engine. This changes nothing if there is an error. */

	ocre_error_set(error, OCRE_ERROR_FAILED, "No runtime engine runs '%s' together with '%s'", platform,
		       aot ? aot : "no format");

	ocre_util_string_array_free(platforms);
	ocre_util_string_array_free(formats);
}

const struct ocre_runtime_vtable *ocre_choose_runtime(const char *platform, const char *aot, struct ocre_error *error)
{
	const struct runtime_node *const first = get_runtimes();
	const struct runtime_node *elt;
	const bool is_compiled = ocre_oci_is_compiled(platform);

	LL_FOREACH(first, elt)
	{
		const struct ocre_runtime_vtable *runtime = elt->runtime;

		if (runtime->platforms && !ocre_oci_platform_check(platform, runtime->platforms, NULL) &&
		    (!is_compiled || (aot && runtime->aot && !strcmp(aot, runtime->aot)))) {
			return runtime;
		}
	}

	explain_choice(platform, aot, error);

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
