/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <uthash/utlist.h>

#include <ocre/ocre.h>
#include <ocre/platform/config.h>
#include <ocre/platform/log.h>
#include <ocre/platform/lstat.h>
#include <ocre/platform/memory.h>

#include "container.h"
#include "container_config.h"
#include "container_directory.h"
#include "container_image.h"
#include "container_store.h"
#include "context.h"
#include "image.h"
#include "oci/load.h"
#include "oci/store.h"
#include "ocre.h"
#include "restart.h"
#include "util/directory.h"
#include "util/names.h"
#include "util/rm_rf.h"
#include "util/string_array.h"
#include "util/unique_random_id.h"
#include "volume.h"

/* The root filesystem of a container, in its directory */
#define ROOTFS_DIR	 "/rootfs"

/* How often ocre_context_stop_containers() looks if they have ended, at the most. It begins with less. */
#define STOP_INTERVAL_US 50000

/* How long a container has to end after it was killed. One that does not end, such as an AOT image that only
 * calculates, must not block the end of the application forever.
 */
#define KILL_TIMEOUT_MS	 5000

/* Where a new container in the list comes from */
enum origin {
	CREATED,
	PREPARED, /* It is new too, but it already has a directory */
	LOADED,
	UNUSABLE, /* It was saved, but it does not work here. The user can only remove it. */
};

LOG_MODULE_REGISTER(context, CONFIG_OCRE_LOG_LEVEL);

struct ocre_context {
	pthread_mutex_t mutex;
	pthread_mutex_t images_mutex; /* for whoever changes the images. Locked before the other one. */
	int saving;		      /* how many save images now, so none can be removed. Needs the first mutex. */
	char *working_directory;
	struct container_node *containers;
	void *shared_heap; /* NULL until a container needs it */
	size_t shared_heap_size;
	bool owns_shared_heap; /* it has to be freed with the context */
	bool keep_containers;  /* check keeps_containers() */
	bool unknown_list;     /* there can be saved containers that are not in the list */
	bool has_ended_thread;
	pthread_t ended_thread; /* of a container that has removed itself */
	int removing;		/* how many containers remove their files now, without the mutex */
};

struct container_node {
	struct ocre_container *container;
	char *working_directory;
	char **mounts;		     /* to know which volumes are used */
	char *image_digest;	     /* NULL if it was saved before version 0.9.0 */
	bool kept;		     /* its directory stays when the context is destroyed */
	bool unknown;		     /* its settings could not be read, so it can use anything */
	struct container_node *next; /* needed for singly- or doubly-linked lists */
};

/* If the option is not set, the compiler can remove everything that is only for this */
static bool keeps_containers(const struct ocre_context *context)
{
#ifdef CONFIG_OCRE_KEEP_CONTAINERS
	return context->keep_containers;
#else
	(void)context;

	return false;
#endif
}

/* The container must be already destroyed. Its directory is not changed. */
static void free_node(struct ocre_context *context, struct container_node *node)
{
	LL_DELETE(context->containers, node);

	free(node->working_directory);
	ocre_util_string_array_free(node->mounts);
	free(node->image_digest);
	free(node);
}

/* A thread cannot join itself, so somebody else has to free its stack. It is about to end, so this does not take long.
 */
static void join_ended_thread_locked(struct ocre_context *context)
{
	if (!context->has_ended_thread) {
		return;
	}

	int rc = pthread_join(context->ended_thread, NULL);
	if (rc) {
		LOG_ERR("Failed to join thread: rc=%d", rc);
	}

	context->has_ended_thread = false;
}

/* A mutex that is valid does not fail, so nobody has to decide what to do then */
static void lock_context(struct ocre_context *context)
{
	int rc = pthread_mutex_lock(&context->mutex);
	if (rc) {
		LOG_ERR("Failed to lock context mutex: rc=%d", rc);
	}

	join_ended_thread_locked(context);
}

static void unlock_context(struct ocre_context *context)
{
	int rc = pthread_mutex_unlock(&context->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock context mutex: rc=%d", rc);
	}
}

/* Returns -1 if something is left. If somebody else has removed the files, nothing is left, which is fine. */
static int remove_files(char *directory, struct ocre_error *error)
{
	int ret = 0;

#ifdef CONFIG_OCRE_FILESYSTEM
	if (directory && ocre_util_rm_rf(directory) && errno != ENOENT) {
		/* The container does not exist anymore. The next start tries this again. */

		LOG_WRN("Failed to remove container working directory '%s': errno=%d", directory, errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "The container was removed, but not all of its files");
		ret = -1;
	}
#else
	(void)error;
#endif

	free(directory);

	return ret;
}

/* The files are still there with another name, which is moved_files, to be given to remove_files() without the mutex. A
 * container can have many files, and nobody else should have to wait for this. Returns 1 if the container was removed,
 * but not all of its files.
 */
static int ocre_context_remove_container_locked(struct ocre_context *context, struct ocre_container *container,
						char **moved_files, struct ocre_error *error)
{
	int ret = 0;
	struct container_node *node = NULL;
	struct container_node *elt = NULL;

	LL_FOREACH_SAFE(context->containers, node, elt)
	{
		if (node->container == container) {
			if (ocre_container_destroy(container, error)) {
				return -1;
			}

#ifdef CONFIG_OCRE_FILESYSTEM
			if (node->working_directory) {
				*moved_files = ocre_container_directory_move(node->working_directory);
				if (!*moved_files) {
					/* They have to be removed where they are. Without the mutex, somebody could
					 * already have a new container with the same name there.
					 */

					ret = remove_files(node->working_directory, error) ? 1 : 0;
					node->working_directory = NULL;
				}
			}
#else
			(void)moved_files;
#endif

			free_node(context, node);

			return ret;
		}
	}

	/* It could already be freed, so do not ask it for its name */

	ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "The container does not exist");

	return -1;
}

static void load_containers(struct ocre_context *context);

struct ocre_context *ocre_context_create(const char *workdir, void *shared_heap, size_t shared_heap_size,
					 bool keep_containers, struct ocre_error *error)
{
	int rc;

	struct ocre_context *context = malloc(sizeof(struct ocre_context));
	if (!context) {
		LOG_ERR("Failed to allocate memory for context: errno=%d", errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return NULL;
	}

	memset(context, 0, sizeof(struct ocre_context));

	rc = pthread_mutex_init(&context->mutex, NULL);
	if (rc) {
		LOG_ERR("Failed to initialize context mutex: rc=%d", rc);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to initialize the context: %s", strerror(rc));
		goto error;
	}

	rc = pthread_mutex_init(&context->images_mutex, NULL);
	if (rc) {
		LOG_ERR("Failed to initialize the mutex of the images: rc=%d", rc);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to initialize the context: %s", strerror(rc));
		pthread_mutex_destroy(&context->mutex);
		goto error;
	}

	/* Set working directory */

	context->working_directory = strdup(workdir);
	if (!context->working_directory) {
		LOG_ERR("Failed to allocate memory for the path of the working directory");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		pthread_mutex_destroy(&context->images_mutex);
		pthread_mutex_destroy(&context->mutex);
		goto error;
	}

	context->shared_heap = shared_heap;
	context->shared_heap_size = shared_heap_size;

	/* Initialize containers list */

	context->containers = NULL;
	context->keep_containers = keep_containers;

	if (keeps_containers(context)) {
		load_containers(context);
	}

	return context;

error:
	free(context);

	return NULL;
};

static struct container_node *find_node(const struct ocre_context *context, const struct ocre_container *container)
{
	struct container_node *node = context->containers;

	while (node && node->container != container) {
		node = node->next;
	}

	return node;
}

static struct ocre_container *get_container_by_id_locked(const struct ocre_context *context, const char *id)
{
	struct container_node *node;

	LL_FOREACH(context->containers, node)
	{
		if (!strcmp(ocre_container_get_id(node->container), id)) {
			return node->container;
		}
	}

	return NULL;
}

int ocre_context_destroy(struct ocre_context *context)
{
	struct container_node *node, *tmp;

	/* Kill all the containers. After this, none of them starts again. The ones that remove themselves need the
	 * context for it, so it is not locked while they end.
	 */

	if (ocre_context_stop_containers(context, 0)) {
		LOG_ERR("Cannot destroy the context, because some of its containers do not end");
		return -1;
	}

	lock_context(context);

	/* They are not in the list anymore, but their threads still use the context */

	while (context->removing) {
		unlock_context(context);
		usleep(1000);
		lock_context(context);
	}

	/* Remove all containers. The next context loads the ones that are kept from their directories. */

	LL_FOREACH_SAFE(context->containers, node, tmp)
	{
		if (node->kept) {
			free(node->working_directory);
			node->working_directory = NULL;
		}

		char *moved_files = NULL;

		ocre_context_remove_container_locked(context, node->container, &moved_files, NULL);
		(void)remove_files(moved_files, NULL);
	}

	unlock_context(context);

	return ocre_context_close(context);
}

int ocre_context_close(struct ocre_context *context)
{
	struct container_node *node, *tmp;

	join_ended_thread_locked(context);

	/* The directories of the containers stay */

	LL_FOREACH_SAFE(context->containers, node, tmp)
	{
		if (ocre_container_destroy(node->container, NULL)) {
			LOG_ERR("Failed to destroy container '%s'", ocre_container_get_id(node->container));
		}

		free_node(context, node);
	}

	int rc = pthread_mutex_destroy(&context->images_mutex);
	if (!rc) {
		rc = pthread_mutex_destroy(&context->mutex);
	}

	if (rc) {
		LOG_ERR("Failed to destroy context mutex: rc=%d", rc);
		return -1;
	}

	if (context->owns_shared_heap) {
		ocre_platform_free(context->shared_heap);
	}

	free(context->working_directory);
	free(context);

	return 0;
};

#ifdef CONFIG_OCRE_SHARED_HEAP
/* Get the memory for the ocre:shared_heap capability. The containers of the context have it in common. */
static void *get_shared_heap(struct ocre_context *context)
{
	if (context->shared_heap) {
		return context->shared_heap;
	}

	context->shared_heap = ocre_platform_malloc(CONFIG_OCRE_SHARED_HEAP_BUF_SIZE);
	if (!context->shared_heap) {
		LOG_ERR("Failed to allocate memory for the shared heap of size %zu",
			(size_t)CONFIG_OCRE_SHARED_HEAP_BUF_SIZE);
		return NULL;
	}

	memset(context->shared_heap, 0, CONFIG_OCRE_SHARED_HEAP_BUF_SIZE);
	context->owns_shared_heap = true;
	context->shared_heap_size = CONFIG_OCRE_SHARED_HEAP_BUF_SIZE;

	return context->shared_heap;
}
#endif

/* If Ocre stops before it removes its containers, for example because of a reset, their directories are still there.
 * And a device without a source of random numbers can get the same ones again after each boot.
 */
static int container_directory_exists(const struct ocre_context *context, const char *id)
{
	struct stat st;

	char *path = ocre_util_path("%s/" OCRE_CONTAINERS_DIR "/%s", context->working_directory, id);
	if (!path) {
		return -1;
	}

	int exists = ocre_platform_lstat(path, &st) == 0;

	free(path);

	return exists;
}

/* Get a random ID that no container of the context has. Returns 0 on success. */
static int make_unique_random_id_locked(const struct ocre_context *context, char id[OCRE_RANDOM_ID_SIZE])
{
	for (int i = 0; i < OCRE_RANDOM_ID_TRIES; i++) {
		if (ocre_util_generate_random_id(id)) {
			return -1;
		}

		if (get_container_by_id_locked(context, id)) {
			continue;
		}

		int exists = container_directory_exists(context, id);
		if (exists <= 0) {
			return exists;
		}
	}

	/* Gave up */

	return -1;
}

/* Returns 0 on success, and -1 if there is no memory */
static int add_all(char ***array, char *const *texts)
{
	for (; texts && *texts; texts++) {
		if (ocre_util_string_array_append(array, *texts)) {
			return -1;
		}
	}

	return 0;
}

/* If the container was not just created, its directory already exists. Otherwise it is created, but only if the
 * container has files or if it is kept. The file descriptors of stdio are the default ones if they are 0 or negative.
 */
static struct ocre_container *add_container(struct ocre_context *context, const char *container_id,
					    const struct ocre_container_config *config, const int stdio[3],
					    enum origin origin, struct ocre_container_additions *additions,
					    struct ocre_error *error)
{
	const char *computed_container_id = NULL;
	struct ocre_container *container = NULL;
	struct container_node *node = NULL;
	char *container_workdir = NULL;
	char *container_rootfs = NULL;
	char *image_digest = NULL;
	char **all_devices = NULL;
	struct ocre_container_config own = *config;
	void *shared_heap = NULL;
	char random_id[OCRE_RANDOM_ID_SIZE];
	int rc;

	const bool load = origin != CREATED;
	const bool kept = keeps_containers(context) && !config->auto_remove;

	if (ocre_util_check_container_id(container_id, error)) {
		return NULL;
	}

	struct restart restart;

	if (ocre_restart_parse(config->restart, &restart)) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "Invalid restart policy '%s'. Valid are no, on-failure[:MAX_RETRIES], always and "
			       "unless-stopped",
			       config->restart);
		return NULL;
	}

	if (restart.policy != RESTART_NO && (!config->detached || config->auto_remove)) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "Only a detached container that is not automatically removed can have a restart policy");
		return NULL;
	}

	lock_context(context);

	/* Container name checks */

	if (!container_id) {
		/* If no container ID is provided, generate a random one */

		if (make_unique_random_id_locked(context, random_id)) {
			LOG_ERR("Failed to generate random container ID");
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to generate a random container ID");
			goto error;
		}

		computed_container_id = random_id;
	} else if (get_container_by_id_locked(context, container_id)) {
		ocre_error_set(error, OCRE_ERROR_EXISTS, "Container with ID '%s' already exists", container_id);
		goto error;
	} else {
		computed_container_id = container_id;
	}

	/* Allocate the node */

	node = malloc(sizeof(struct container_node));
	if (!node) {
		LOG_ERR("Failed to allocate memory for container node");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		goto error;
	}

	memset(node, 0, sizeof(struct container_node));

	if (config->mounts) {
		node->mounts = ocre_util_string_array_deep_dup((const char **)config->mounts);
		if (!node->mounts) {
			LOG_ERR("Failed to allocate memory for mounts");
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
			goto error;
		}
	}

	/* From now on, the container has this image, also if somebody else gives its name to another one */

	if (origin == CREATED) {
		image_digest = ocre_container_image_find(context->working_directory, config->image, error);
		if (!image_digest) {
			goto error;
		}

		own.image_digest = image_digest;
	}

	node->image_digest = own.image_digest ? strdup(own.image_digest) : NULL;
	if (own.image_digest && !node->image_digest) {
		LOG_ERR("Failed to allocate memory for the digest of the image");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		goto error;
	}

	/* Build the path to the working dir and create it */

#ifdef CONFIG_OCRE_FILESYSTEM
	const bool has_filesystem = ocre_util_string_array_lookup((const char **)config->capabilities, "filesystem");

	if (has_filesystem || load || kept) {
		container_workdir = ocre_util_path("%s/" OCRE_CONTAINERS_DIR "/%s", context->working_directory,
						   computed_container_id);
		if (!container_workdir) {
			LOG_ERR("Failed to allocate memory for working directory");
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
			goto error;
		}

		rc = load ? 0 : mkdir(container_workdir, 0755);
		if (rc) {
			const int saved_errno = errno;

			LOG_ERR("Failed to create working directory '%s': errno=%d", container_workdir, saved_errno);
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to create the directory of the container: %s",
				       strerror(saved_errno));

			/* If it already exists, it is not ours, so do not remove it */

			free(container_workdir);
			container_workdir = NULL;
			goto error;
		}
	}

	if (has_filesystem && origin != UNUSABLE) {
		/* The container only has access to a subdirectory, so there is room for its metadata */

		container_rootfs = ocre_util_path("%s" ROOTFS_DIR, container_workdir);
		if (!container_rootfs) {
			LOG_ERR("Failed to allocate memory for root filesystem path");
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
			goto error;
		}

		rc = mkdir(container_rootfs, 0755);
		if (rc && !(load && errno == EEXIST)) {
			const int saved_errno = errno;

			LOG_ERR("Failed to create root filesystem '%s': errno=%d", container_rootfs, saved_errno);
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to create the directory of the container: %s",
				       strerror(saved_errno));
			goto error;
		}
	}
#endif

#ifdef CONFIG_OCRE_SHARED_HEAP
	if (origin != UNUSABLE &&
	    ocre_util_string_array_lookup((const char **)config->capabilities, "ocre:shared_heap")) {
		shared_heap = get_shared_heap(context);
		if (!shared_heap) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory for the shared heap");
			goto error;
		}
	}
#endif

	/* Create the container */

	container =
		ocre_container_create(container_rootfs, context->working_directory, kept ? container_workdir : NULL,
				      shared_heap, shared_heap ? context->shared_heap_size : 0, computed_container_id,
				      &own, stdio, origin == LOADED, origin != UNUSABLE, additions, error);
	if (!container) {
		goto error;
	}

	/* What the image has added is saved, as if the user had given it */

	if (additions && add_all(&all_devices, config->devices) + add_all(&all_devices, additions->devices)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		ocre_container_destroy(container, NULL);
		container = NULL;
		goto error;
	}

	own.devices = additions ? all_devices : config->devices;

	/* It keeps its runtime engine, also if another version of the program has more of them */

	own.runtime = (char *)ocre_container_get_runtime(container);

	/* From now on, the container is there again after a reset */

	if (kept && !load && ocre_container_store_write_config(container_workdir, &own)) {
		const int saved_errno = errno;

		LOG_ERR("Failed to save container in '%s': errno=%d", container_workdir, saved_errno);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to save the container: %s", strerror(saved_errno));
		ocre_container_destroy(container, NULL);
		container = NULL;
		goto error;
	}

	ocre_container_set_context(container, context, config->auto_remove);

	/* Add the container to the context */

	node->container = container;
	node->working_directory = container_workdir;
	node->kept = kept;

	LL_APPEND(context->containers, node);

	goto success;

error:
	if (container_workdir && !load) {
		rc = ocre_container_directory_remove(container_workdir);
		if (rc) {
			LOG_ERR("Failed to remove container working directory '%s': rc=%d", container_workdir, rc);
		}
	}

	free(container_workdir);

	if (node) {
		ocre_util_string_array_free(node->mounts);
		free(node->image_digest);
	}

	free(node);

	/* Fall-through on error */

success:
	free(image_digest);
	ocre_util_string_array_free(all_devices);
	free(container_rootfs);

	unlock_context(context);

	return container;
}

struct ocre_container *ocre_context_create_container(struct ocre_context *context, const char *image,
						     const char *container_id, bool detached,
						     const struct ocre_container_args *arguments,
						     struct ocre_error *error)
{
	static const struct ocre_container_args none = {0};

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context");
		return NULL;
	}

	if (!arguments) {
		arguments = &none;
	}

	/* The settings are only read */

	const struct ocre_container_config config = {
		.image = (char *)image,
		.runtime = (char *)arguments->runtime,
		.entrypoint = (char *)arguments->entrypoint,
		.detached = detached,
		.auto_remove = arguments->auto_remove,
		.interactive = arguments->interactive,
		.restart = (char *)arguments->restart,
		.argv = (char **)arguments->argv,
		.envp = (char **)arguments->envp,
		.capabilities = (char **)arguments->capabilities,
		.mounts = (char **)arguments->mounts,
		.devices = (char **)arguments->devices,
		.no_needs = (char **)arguments->no_needs,
	};
	const int stdio[3] = {arguments->stdin_fd, arguments->stdout_fd, arguments->stderr_fd};

	struct ocre_container_additions additions = {0};
	struct ocre_container *container =
		add_container(context, container_id, &config, stdio, CREATED, &additions, error);

	for (char **text = additions.warnings; container && arguments->warning && text && *text; text++) {
		arguments->warning(arguments->warning_arg, *text);
	}

	ocre_container_additions_clear(&additions);

	return container;
}

/* Load the containers that were saved before the last reset */
static void load_containers(struct ocre_context *context)
{
	static const int stdio[3] = {0};
	char **ids = NULL;
	char *containers_dir = ocre_util_path("%s/" OCRE_CONTAINERS_DIR, context->working_directory);

	if (!containers_dir) {
		LOG_ERR("Failed to allocate memory for the path of the containers");
		context->unknown_list = true;
		return;
	}

	if (ocre_container_store_list(containers_dir, &ids) < 0) {
		LOG_ERR("Failed to list the containers in '%s': errno=%d", containers_dir, errno);
		context->unknown_list = true;
	}

	for (int i = 0; ids && ids[i]; i++) {
		const struct ocre_container *container = NULL;
		struct ocre_container_config config = {0};
		struct ocre_error error = {0};
		char *dir = ocre_util_path("%s/%s", containers_dir, ids[i]);
		const bool unknown = !dir || ocre_container_store_read_config(dir, &config);

		if (unknown) {
			ocre_error_set(&error, OCRE_ERROR_FAILED, "Failed to read its settings: %s", strerror(errno));
		} else {
			container = add_container(context, ids[i], &config, stdio, LOADED, NULL, &error);
		}

		free(dir);

		if (!container) {
			/* For example, this firmware does not have the runtime engine. Do not hide the container. Its
			 * image and its volumes are still used, because another firmware could run it again.
			 */

			const struct ocre_container_config unusable = {
				.image = ocre_container_image_check(&config) < 0 ? "unknown" : config.image,
				.image_digest = config.image_digest,
				.detached = config.detached,
				.mounts = config.mounts,
			};

			LOG_ERR("Container '%s' cannot be used. It can only be removed. %s", ids[i], error.text);
			container = add_container(context, ids[i], &unusable, stdio, UNUSABLE, NULL, NULL);

			struct container_node *node = find_node(context, container);

			if (node) {
				node->unknown = unknown;
			} else {
				context->unknown_list = true;
			}
		}

		ocre_error_clear(&error);
		ocre_container_config_clear(&config);
	}

	free(containers_dir);
	ocre_util_string_array_free(ids);
}

struct ocre_container *ocre_context_load_container(struct ocre_context *context, const char *container_id,
						   const struct ocre_container_config *config, int stdin_fd,
						   int stdout_fd, int stderr_fd,
						   struct ocre_container_additions *additions, struct ocre_error *error)
{
	const int stdio[3] = {stdin_fd, stdout_fd, stderr_fd};

	if (!container_id) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no container ID");
		return NULL;
	}

	/* The caller does these for the container */

	struct ocre_container_config own = *config;

	own.auto_remove = false;
	own.interactive = false;
	own.restart = NULL;

	return add_container(context, container_id, &own, stdio, additions ? PREPARED : LOADED, additions, error);
}

/* Get the containers that have to start, and hold them. Returns 0 on success. With an error, there can still be some of
 * them in the list.
 */
static int get_containers_to_start(struct ocre_context *context, struct ocre_container ***containers, int *count)
{
	int size;
	int ret = 0;
	struct container_node *node;

	*containers = NULL;
	*count = 0;

	lock_context(context);

	LL_COUNT(context->containers, node, size);

	*containers = calloc(size + 1, sizeof(struct ocre_container *));
	if (!*containers) {
		LOG_ERR("Failed to allocate memory for the list of containers");
		ret = -1;
	}

	LL_FOREACH(*containers ? context->containers : NULL, node)
	{
		/* It has another status if the user has already started it */

		if (!node->kept || ocre_container_get_status(node->container) != OCRE_CONTAINER_STATUS_CREATED) {
			continue;
		}

		int restart = ocre_container_store_get_restart(node->working_directory);
		if (restart < 0) {
			LOG_ERR("Failed to find out if container '%s' has to start: errno=%d",
				ocre_container_get_id(node->container), errno);
			ret = -1;
		} else if (restart) {
			ocre_container_hold(node->container);
			(*containers)[(*count)++] = node->container;
		}
	}

	unlock_context(context);

	return ret;
}

int ocre_context_start_at_boot(struct ocre_context *context)
{
	int count;
	struct ocre_container **containers;
	static const struct ocre_container_files files = {.at_boot = true};

	if (!context) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	if (!keeps_containers(context)) {
		return 0;
	}

	int ret = get_containers_to_start(context, &containers, &count);

	for (int i = 0; i < count; i++) {
		struct ocre_error error;

		LOG_INF("Starting container '%s'", ocre_container_get_id(containers[i]));

		if (ocre_container_start_with_files(containers[i], &files, NULL, -1, &error)) {
			/* The user could have started, stopped or removed it at the same time, which is fine */

			if (ocre_container_get_status(containers[i]) == OCRE_CONTAINER_STATUS_CREATED) {
				LOG_ERR("Failed to start container '%s': %s", ocre_container_get_id(containers[i]),
					error.text);
				ret = -1;
			}
		}

		ocre_error_clear(&error);
		ocre_container_release(containers[i]);
	}

	free(containers);

	return ret;
}

/* What end_containers() does with the ones that are running */
enum action {
	CHECK,
	STOP,
	KILL,
};

static bool is_active(ocre_container_status_t status)
{
	return status == OCRE_CONTAINER_STATUS_RUNNING || status == OCRE_CONTAINER_STATUS_PAUSED;
}

/* Returns 1 if some of them are still running, 0 if not, or -1 if one of them can never end. This is not because the
 * user does not want them anymore, so they still start after a reset.
 */
static int end_containers(struct ocre_context *context, enum action action)
{
	int running = 0;
	struct container_node *node;

	lock_context(context);

	LL_FOREACH(context->containers, node)
	{
		ocre_container_status_t status = ocre_container_get_status(node->container);

		/* One that has ended by itself can be about to start again, if it has a restart policy. Otherwise this
		 * fails, which is fine.
		 */

		if (action != CHECK && (is_active(status) || status == OCRE_CONTAINER_STATUS_EXITED)) {
			const int rc = ocre_container_end(node->container, action == KILL, false, NULL);

			/* It can have started again just before this */

			status = ocre_container_get_status(node->container);

			if (rc && action == KILL && status == OCRE_CONTAINER_STATUS_PAUSED) {
				LOG_ERR("Container '%s' stays paused", ocre_container_get_id(node->container));
				running = -1;
				break;
			}
		}

		running = is_active(status) ? 1 : running;
	}

	unlock_context(context);

	return running;
}

int ocre_context_stop_containers(struct ocre_context *context, int timeout_ms)
{
	int interval_us = 1000;

	if (!context) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	const int64_t deadline = ocre_now_ms() + (timeout_ms > 0 ? timeout_ms : 0);
	int running = end_containers(context, timeout_ms > 0 ? STOP : KILL);

	/* Most of the time they end at once, so do not wait for long at the beginning */

	while (running > 0 && ocre_now_ms() < deadline + KILL_TIMEOUT_MS) {
		usleep(interval_us);
		interval_us = 2 * interval_us < STOP_INTERVAL_US ? 2 * interval_us : STOP_INTERVAL_US;
		running = end_containers(context, ocre_now_ms() < deadline ? CHECK : KILL);
	}

	if (running > 0) {
		LOG_ERR("Some containers are still running after they were killed");
	}

	return running;
}

int ocre_context_remove_container(struct ocre_context *context, struct ocre_container *container,
				  struct ocre_error *error)
{
	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context || !container) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context or no container");
		return -1;
	}

	char *moved_files = NULL;

	lock_context(context);

	int rc = ocre_context_remove_container_locked(context, container, &moved_files, error);

	unlock_context(context);

	return remove_files(moved_files, error) || rc ? -1 : 0;
}

void ocre_context_join_ended_threads(struct ocre_context *context)
{
	const struct container_node *node = NULL;

	lock_context(context);

	LL_FOREACH(context->containers, node)
	{
		ocre_container_join_ended_thread(node->container);
	}

	unlock_context(context);
}

void ocre_context_container_ended(struct ocre_context *context, struct ocre_container *container)
{
	char *moved_files = NULL;
	struct ocre_error error = {0};

	lock_context(context);

	const int rc = ocre_context_remove_container_locked(context, container, &moved_files, &error);

	context->removing++;

	unlock_context(context);

	if (rc < 0) {
		LOG_ERR("Failed to automatically remove container: %s", error.text);
	}

	(void)remove_files(moved_files, NULL);

	/* Only now, because the next one who locks the context waits until this thread has ended */

	lock_context(context);

	context->removing--;

	if (rc >= 0) {
		context->ended_thread = pthread_self();
		context->has_ended_thread = true;
	}

	unlock_context(context);

	ocre_error_clear(&error);
}

int ocre_context_hold_container(struct ocre_context *context, struct ocre_container *container)
{
	const struct container_node *node = NULL;

	if (!context || !container) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	lock_context(context);

	/* If it is not there, it could already be freed, so do not use it before */

	LL_SEARCH_SCALAR(context->containers, node, container, container);

	if (node) {
		ocre_container_hold(container);
	}

	unlock_context(context);

	return node ? 0 : -1;
}

/* Every function of the API begins with this */
static int check_arguments(bool valid, const char *missing, struct ocre_error *error)
{
	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!valid) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context or no %s", missing);
	}

	return valid ? 0 : -1;
}

/* Before something is removed: it could belong to a container whose settings are not known. Returns -1 then. */
static int check_all_known_locked(const struct ocre_context *context, struct ocre_error *error)
{
	const struct container_node *node = NULL;

	LL_FOREACH(context->containers, node)
	{
		if (node->unknown) {
			ocre_error_set(
				error, OCRE_ERROR_FAILED,
				"The settings of container '%s' cannot be read, so it could use this. Restart, or "
				"remove the container",
				ocre_container_get_id(node->container));
			return -1;
		}
	}

	if (context->unknown_list) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The saved containers could not be read, so one of them could use this. Restart first");
		return -1;
	}

	return 0;
}

int ocre_context_remove_volume(struct ocre_context *context, const char *name, struct ocre_error *error)
{
	int ret = 0;
	const struct container_node *node = NULL;

	if (check_arguments(context && name, "name", error)) {
		return -1;
	}

	/* No container can be created until it is removed */

	lock_context(context);

	LL_FOREACH(context->containers, node)
	{
		if (ocre_volume_is_in_mounts(node->mounts, name)) {
			ocre_error_set(error, OCRE_ERROR_IN_USE, "Volume '%s' is used by container '%s'", name,
				       ocre_container_get_id(node->container));
			ret = 1;
			break;
		}
	}

	if (!ret) {
		ret = check_all_known_locked(context, error);
	}

	if (!ret) {
		ret = ocre_volume_remove(context->working_directory, name, error);
	}

	unlock_context(context);

	return ret;
}

/* The caller has locked the context */
static int find_image_user(void *arg, const char *digest, char **id, struct ocre_error *error)
{
	const struct ocre_context *context = arg;
	const struct container_node *node = NULL;

	LL_FOREACH(context->containers, node)
	{
		if (node->image_digest && !strcmp(node->image_digest, digest)) {
			*id = strdup(ocre_container_get_id(node->container));

			if (!*id) {
				ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
				return -1;
			}

			return 1;
		}
	}

	return check_all_known_locked(context, error);
}

static void lock_images(struct ocre_context *context)
{
	const int rc = pthread_mutex_lock(&context->images_mutex);

	if (rc) {
		LOG_ERR("Failed to lock the images: rc=%d", rc);
	}
}

static void unlock_images(struct ocre_context *context)
{
	const int rc = pthread_mutex_unlock(&context->images_mutex);

	if (rc) {
		LOG_ERR("Failed to unlock the images: rc=%d", rc);
	}
}

/* No container can be created until the images are removed. Returns 1 if somebody needs the images now. */
static int lock_to_remove(struct ocre_context *context, struct ocre_error *error)
{
	lock_images(context);
	lock_context(context);

	if (!context->saving) {
		return 0;
	}

	unlock_context(context);
	unlock_images(context);
	ocre_error_set(error, OCRE_ERROR_IN_USE, OCRE_IMAGES_ARE_SAVED);

	return 1;
}

int ocre_context_remove_image(struct ocre_context *context, const char *name, struct ocre_error *error)
{
	const struct ocre_image_users users = {.find = find_image_user, .arg = context};

	if (check_arguments(context && name, "name", error)) {
		return -1;
	}

	int ret = lock_to_remove(context, error);

	if (!ret) {
		ret = ocre_image_remove(context->working_directory, name, &users, error);
		unlock_context(context);
		unlock_images(context);
	}

	return ret;
}

int ocre_context_prune_images(struct ocre_context *context, bool all, bool dry_run,
			      void (*callback)(void *arg, const struct ocre_image *image), void *arg,
			      struct ocre_error *error)
{
	const struct ocre_image_users users = {.find = find_image_user, .arg = context};

	if (check_arguments(context && callback, "function", error)) {
		return -1;
	}

	int ret = lock_to_remove(context, error);

	if (!ret) {
		ret = ocre_image_prune(context->working_directory, all, dry_run, &users, callback, arg, error);
		unlock_context(context);
		unlock_images(context);
	}

	return ret;
}

int ocre_context_tag_image(struct ocre_context *context, const char *name, const char *new_name,
			   struct ocre_error *error)
{
	if (check_arguments(context && name && new_name, "name", error)) {
		return -1;
	}

	lock_images(context);

	const int ret = ocre_image_tag(context->working_directory, name, new_name, error);

	unlock_images(context);

	return ret;
}

int ocre_context_store_images(struct ocre_context *context, struct ocre_oci_load *load, struct ocre_error *error)
{
	lock_images(context);

	const int ret = ocre_oci_load_finish(load, error);

	unlock_images(context);

	return ret;
}

int ocre_context_load_image(struct ocre_context *context, int fd, const char *name,
			    const struct ocre_image_options *options, struct ocre_error *error)
{
	int ret = -1;

	if (check_arguments(context && fd >= 0, "file", error)) {
		return -1;
	}

	struct ocre_oci_load *load = ocre_image_load(context->working_directory, name, options, NULL, error);

	if (load && !ocre_image_load_read(load, fd, error)) {
		ret = ocre_context_store_images(context, load, error);
	}

	ocre_oci_load_destroy(load);

	return ret;
}

int ocre_context_save_image(struct ocre_context *context, const char *const *names, int fd, struct ocre_error *error)
{
	if (check_arguments(context && names && *names && fd >= 0, "name or file", error)) {
		return -1;
	}

	/* Whoever reads the file can be very slow, or stop. So the others only cannot remove the images until then. */

	lock_context(context);
	context->saving++;
	unlock_context(context);

	const int ret = ocre_image_save(context->working_directory, names, fd, error);

	lock_context(context);
	context->saving--;
	unlock_context(context);

	return ret;
}

int ocre_context_inspect_image(struct ocre_context *context, const char *name,
			       void (*callback)(void *arg, const char *field, const char *value), void *arg,
			       struct ocre_error *error)
{
	if (check_arguments(context && name && callback, "name or function", error)) {
		return -1;
	}

	return ocre_image_inspect(context->working_directory, name, callback, arg, error);
}

int ocre_context_get_images(struct ocre_context *context, const char *name,
			    void (*callback)(void *arg, const struct ocre_image *image), void *arg,
			    struct ocre_error *error)
{
	if (check_arguments(context && callback, "function", error)) {
		return -1;
	}

	/* The working directory never changes, no need to lock */

	return ocre_image_list(context->working_directory, name, callback, arg, error);
}

int ocre_context_get_volumes(struct ocre_context *context, void (*callback)(void *arg, const char *name), void *arg,
			     struct ocre_error *error)
{
	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context || !callback) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context or no function");
		return -1;
	}

	return ocre_volume_list(context->working_directory, callback, arg, error);
}

int ocre_context_get_container_count(struct ocre_context *context)
{
	int count = 0;
	struct container_node *node = NULL;

	if (!context) {
		LOG_ERR("Invalid context");
		return -1;
	}

	lock_context(context);

	LL_COUNT(context->containers, node, count);

	unlock_context(context);

	return count;
}

const char *ocre_context_get_working_directory(const struct ocre_context *context)
{
	if (!context) {
		return NULL;
	}

	/* We never change this, no need to lock */

	return context->working_directory;
}

int ocre_context_get_containers(struct ocre_context *context, const char *id,
				void (*callback)(void *arg, const struct ocre_container_info *info), void *arg,
				struct ocre_error *error)
{
	int size;
	int count = 0;
	bool found = false;
	struct container_node *node = NULL;

	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context || !callback) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context or no function");
		return -1;
	}

	/* The callback can use the context, so it must not be locked then */

	lock_context(context);

	LL_COUNT(context->containers, node, size);

	struct ocre_container **containers = calloc(size + 1, sizeof(struct ocre_container *));

	LL_FOREACH(containers ? context->containers : NULL, node)
	{
		if (!id || !strcmp(ocre_container_get_id(node->container), id)) {
			ocre_container_hold(node->container);
			containers[count++] = node->container;
		}
	}

	unlock_context(context);

	if (!containers) {
		LOG_ERR("Failed to allocate memory for the list of containers");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	for (int i = 0; i < count; i++) {
		const struct ocre_container_info info = {
			.id = ocre_container_get_id(containers[i]),
			.image = ocre_container_get_image(containers[i]),
			.status = ocre_container_get_status(containers[i]),
			.detached = ocre_container_is_detached(containers[i]),
		};

		/* It could have been removed in the meantime */

		if (info.status != OCRE_CONTAINER_STATUS_UNKNOWN) {
			callback(arg, &info);
			found = true;
		}

		ocre_container_release(containers[i]);
	}

	free(containers);

	if (id && !found) {
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "Container '%s' does not exist", id);
		return -1;
	}

	return 0;
}

struct ocre_container *ocre_context_get_container_by_id(struct ocre_context *context, const char *id,
							struct ocre_error *error)
{
	if (error) {
		*error = (struct ocre_error){0};
	}

	if (!context || !id) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no context or no container ID");
		return NULL;
	}

	lock_context(context);

	struct ocre_container *ret = get_container_by_id_locked(context, id);

	unlock_context(context);

	if (!ret) {
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "Container '%s' does not exist", id);
	}

	return ret;
}
