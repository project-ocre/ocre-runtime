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
#include <ocre/platform/memory.h>

#include "container.h"
#include "container_config.h"
#include "container_directory.h"
#include "container_store.h"
#include "context.h"
#include "image.h"
#include "ocre.h"
#include "restart.h"
#include "util/names.h"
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
	char *working_directory;
	struct container_node *containers;
	void *shared_heap; /* NULL until a container needs it */
	size_t shared_heap_size;
	bool owns_shared_heap; /* it has to be freed with the context */
	bool keep_containers;  /* check keeps_containers() */
	bool has_ended_thread;
	pthread_t ended_thread; /* of a container that has removed itself */
};

struct container_node {
	struct ocre_container *container;
	char *working_directory;
	char **mounts;		     /* to know which volumes are used */
	bool kept;		     /* its directory stays when the context is destroyed */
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

static int lock_context(struct ocre_context *context)
{
	int rc = pthread_mutex_lock(&context->mutex);
	if (rc) {
		LOG_ERR("Failed to lock context mutex: rc=%d", rc);
		return -1;
	}

	join_ended_thread_locked(context);

	return 0;
}

static int ocre_context_remove_container_locked(struct ocre_context *context, struct ocre_container *container)
{
	int rc;
	struct container_node *node = NULL;
	struct container_node *elt = NULL;

	LL_FOREACH_SAFE(context->containers, node, elt)
	{
		if (node->container == container) {
			rc = ocre_container_destroy(container);
			if (rc) {
				LOG_ERR("Failed to destroy container: rc=%d", rc);
				return -1;
			}

#if CONFIG_OCRE_FILESYSTEM
			if (node->working_directory) {
				rc = ocre_container_directory_remove(node->working_directory);
				if (rc) {
					/* The container does not exist anymore, so we must not keep it in the list */

					LOG_WRN("Failed to remove container working directory '%s': rc=%d",
						node->working_directory, rc);
				}
			}
#endif

			free_node(context, node);

			return 0;
		}
	}

	return -1;
}

static void load_containers(struct ocre_context *context);

struct ocre_context *ocre_context_create(const char *workdir, void *shared_heap, size_t shared_heap_size,
					 bool keep_containers)
{
	int rc;

	struct ocre_context *context = malloc(sizeof(struct ocre_context));
	if (!context) {
		LOG_ERR("Failed to allocate memory for context: errno=%d", errno);
		return NULL;
	}

	memset(context, 0, sizeof(struct ocre_context));

	rc = pthread_mutex_init(&context->mutex, NULL);
	if (rc) {
		LOG_ERR("Failed to initialize context mutex: rc=%d", rc);
		goto error;
	}

	/* Set working directory */

	context->working_directory = strdup(workdir);
	if (!context->working_directory) {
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

struct ocre_container *ocre_context_get_container_by_id_locked(const struct ocre_context *context, const char *id)
{
	struct container_node *node;

	LL_FOREACH(context->containers, node)
	{
		const char *container_id = ocre_container_get_id(node->container);
		if (!container_id) {
			LOG_ERR("Failed to get container ID");
			return NULL;
		}

		if (!strcmp(container_id, id)) {
			return node->container;
		}
	}

	return NULL;
}

/* Stop or kill a container, but not because the user does not want it anymore. So it still starts after a reset. */
static int end_container(const struct container_node *node, int (*end)(struct ocre_container *container))
{
	ocre_container_set_directory(node->container, NULL);

	int rc = end(node->container);

	ocre_container_set_directory(node->container, node->kept ? node->working_directory : NULL);

	return rc;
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

	if (lock_context(context)) {
		return -1;
	}

	/* Remove all containers. The next context loads the ones that are kept from their directories. */

	LL_FOREACH_SAFE(context->containers, node, tmp)
	{
		if (node->kept) {
			free(node->working_directory);
			node->working_directory = NULL;
		}

		ocre_context_remove_container_locked(context, node->container);
	}

	pthread_mutex_unlock(&context->mutex);

	return ocre_context_close(context);
}

int ocre_context_close(struct ocre_context *context)
{
	struct container_node *node, *tmp;

	join_ended_thread_locked(context);

	/* The directories of the containers stay */

	LL_FOREACH_SAFE(context->containers, node, tmp)
	{
		if (ocre_container_destroy(node->container)) {
			LOG_ERR("Failed to destroy container");
		}

		free_node(context, node);
	}

	int rc = pthread_mutex_destroy(&context->mutex);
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

/* From now on, the container is there again after a reset */
static int save_container(const char *dir, const char *image, bool detached, const struct ocre_container_args *args)
{
	const struct ocre_container_config config = {
		.image = (char *)image,
		.runtime = (char *)args->runtime,
		.detached = detached,
		.interactive = args->interactive,
		.restart = (char *)args->restart,
		.argv = (char **)args->argv,
		.envp = (char **)args->envp,
		.capabilities = (char **)args->capabilities,
		.mounts = (char **)args->mounts,
		.devices = (char **)args->devices,
	};

	int rc = ocre_container_store_write_config(dir, &config);
	if (rc) {
		LOG_ERR("Failed to save container in '%s': errno=%d", dir, errno);
	}

	return rc;
}

/* If the container was not just created, its directory already exists. Otherwise it is created, but only if the
 * container has files or if it is kept.
 */
static struct ocre_container *add_container(struct ocre_context *context, const char *image, const char *container_id,
					    bool detached, const struct ocre_container_args *arguments,
					    enum origin origin)
{
	const char *computed_container_id = NULL;
	struct ocre_container *container = NULL;
	struct container_node *node = NULL;
	char *container_workdir = NULL;
	char *container_rootfs = NULL;
	char *image_path = NULL;
	char *volumes_dir = NULL;
	void *shared_heap = NULL;
	char random_id[OCRE_RANDOM_ID_SIZE];
	int rc;

	if (!context) {
		LOG_ERR("Invalid context");
		return NULL;
	}

	const bool load = origin != CREATED;
	const bool kept = keeps_containers(context) && !arguments->auto_remove;

	if (ocre_util_check_names(image, container_id)) {
		return NULL;
	}

	struct restart restart;

	if (ocre_restart_parse(arguments->restart, &restart)) {
		LOG_ERR("Invalid restart policy '%s'", arguments->restart);
		return NULL;
	}

	if (restart.policy != RESTART_NO && (!detached || arguments->auto_remove)) {
		LOG_ERR("Only a detached container that is not automatically removed can have a restart policy");
		return NULL;
	}

	if (lock_context(context)) {
		return NULL;
	}

	/* Container name checks */

	if (!container_id) {
		/* If no container ID is provided, generate a random one */

		if (ocre_util_make_unique_random_container_id(context, random_id)) {
			LOG_ERR("Failed to generate random container ID");
			goto error;
		}

		computed_container_id = random_id;
	} else if (ocre_context_get_container_by_id_locked(context, container_id)) {
		LOG_ERR("Container with ID '%s' already exists", container_id);
		goto error;
	} else {
		computed_container_id = container_id;
	}

	/* Allocate the node */

	node = malloc(sizeof(struct container_node));
	if (!node) {
		LOG_ERR("Failed to allocate memory for container node");
		goto error;
	}

	memset(node, 0, sizeof(struct container_node));

	if (arguments->mounts) {
		node->mounts = ocre_util_string_array_deep_dup(arguments->mounts);
		if (!node->mounts) {
			LOG_ERR("Failed to allocate memory for mounts");
			goto error;
		}
	}

	/* Build the full path to the image */

	image_path = malloc(strlen(context->working_directory) + strlen("/images/") + strlen(image) + 1);
	if (!image_path) {
		LOG_ERR("Failed to allocate memory for image path");
		goto error;
	}

	strcpy(image_path, context->working_directory);
	strcat(image_path, "/images/");
	strcat(image_path, image);

	// TODO: check if image exists

	volumes_dir = malloc(strlen(context->working_directory) + strlen("/" OCRE_VOLUMES_DIR) + 1);
	if (!volumes_dir) {
		LOG_ERR("Failed to allocate memory for volumes path");
		goto error;
	}

	sprintf(volumes_dir, "%s/" OCRE_VOLUMES_DIR, context->working_directory);

	/* Build the path to the working dir and create it */

#if CONFIG_OCRE_FILESYSTEM
	const bool has_filesystem = ocre_util_string_array_lookup(arguments->capabilities, "filesystem");

	if (has_filesystem || load || kept) {
		container_workdir = malloc(strlen(context->working_directory) + strlen("/containers/") +
					   strlen(computed_container_id) + 1);
		if (!container_workdir) {
			LOG_ERR("Failed to allocate memory for working directory");
			goto error;
		}

		snprintf(container_workdir,
			 strlen(context->working_directory) + strlen("/containers/") + strlen(computed_container_id) +
				 1,
			 "%s/containers/%s", context->working_directory, computed_container_id);

		rc = load ? 0 : mkdir(container_workdir, 0755);
		if (rc) {
			LOG_ERR("Failed to create working directory '%s': errno=%d", container_workdir, errno);

			/* If it already exists, it is not ours, so do not remove it */

			free(container_workdir);
			container_workdir = NULL;
			goto error;
		}
	}

	if (has_filesystem && origin != UNUSABLE) {
		/* The container only has access to a subdirectory, so there is room for its metadata */

		container_rootfs = malloc(strlen(container_workdir) + strlen(ROOTFS_DIR) + 1);
		if (!container_rootfs) {
			LOG_ERR("Failed to allocate memory for root filesystem path");
			goto error;
		}

		sprintf(container_rootfs, "%s" ROOTFS_DIR, container_workdir);

		rc = mkdir(container_rootfs, 0755);
		if (rc && !(load && errno == EEXIST)) {
			LOG_ERR("Failed to create root filesystem '%s': errno=%d", container_rootfs, errno);
			goto error;
		}
	}
#endif

#ifdef CONFIG_OCRE_SHARED_HEAP
	if (origin != UNUSABLE && ocre_util_string_array_lookup(arguments->capabilities, "ocre:shared_heap")) {
		shared_heap = get_shared_heap(context);
		if (!shared_heap) {
			goto error;
		}
	}
#endif

	/* Create the container */

	container =
		ocre_container_create(image_path, container_rootfs, context->working_directory, volumes_dir,
				      shared_heap, shared_heap ? context->shared_heap_size : 0, computed_container_id,
				      detached, arguments, origin == LOADED, origin != UNUSABLE);
	if (!container) {
		LOG_ERR("Failed to create container %s: errno=%d", computed_container_id, errno);
		goto error;
	}

	if (kept && !load && save_container(container_workdir, image, detached, arguments)) {
		ocre_container_destroy(container);
		container = NULL;
		goto error;
	}

	if (arguments->auto_remove) {
		ocre_container_set_auto_remove(container, context);
	}

	/* Add the container to the context */

	node->container = container;
	node->working_directory = container_workdir;
	node->kept = kept;

	if (kept) {
		ocre_container_set_directory(container, container_workdir);
	}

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
	}

	free(node);

	/* Fall-through on error */

success:
	free(image_path);
	free(container_rootfs);
	free(volumes_dir);

	rc = pthread_mutex_unlock(&context->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock context mutex: rc=%d", rc);
		return NULL;
	}

	return container;
}

struct ocre_container *ocre_context_create_container(struct ocre_context *context, const char *image,
						     const char *container_id, bool detached,
						     const struct ocre_container_args *arguments)
{
	static const struct ocre_container_args none = {0};

	return add_container(context, image, container_id, detached, arguments ? arguments : &none, CREATED);
}

/* Read the settings of a container that was saved */
static int read_config(const struct ocre_context *context, const char *id, struct ocre_container_config *config)
{
	const size_t size = strlen(context->working_directory) + strlen("/containers/") + strlen(id) + 1;

	memset(config, 0, sizeof(*config));

	char *dir = malloc(size);
	if (!dir) {
		return -1;
	}

	snprintf(dir, size, "%s/containers/%s", context->working_directory, id);

	int rc = ocre_container_store_read_config(dir, config);

	free(dir);

	return rc;
}

/* Load the containers that were saved before the last reset */
static void load_containers(struct ocre_context *context)
{
	char **ids;
	char *containers_dir = malloc(strlen(context->working_directory) + sizeof("/containers"));

	if (!containers_dir) {
		LOG_ERR("Failed to allocate memory for the path of the containers");
		return;
	}

	sprintf(containers_dir, "%s/containers", context->working_directory);

	if (ocre_container_store_list(containers_dir, &ids) < 0) {
		LOG_ERR("Failed to list the containers in '%s': errno=%d", containers_dir, errno);
	}

	free(containers_dir);

	for (int i = 0; ids && ids[i]; i++) {
		const struct ocre_container *container = NULL;
		struct ocre_container_config config;

		int rc = read_config(context, ids[i], &config);
		if (rc) {
			LOG_ERR("Failed to read the settings of container '%s': errno=%d", ids[i], errno);
		}

		const struct ocre_container_args arguments = {
			.runtime = config.runtime,
			.argv = (const char **)config.argv,
			.envp = (const char **)config.envp,
			.capabilities = (const char **)config.capabilities,
			.mounts = (const char **)config.mounts,
			.devices = (const char **)config.devices,
			.restart = config.restart,
			.interactive = config.interactive,
		};

		if (!rc) {
			container = add_container(context, config.image, ids[i], config.detached, &arguments, LOADED);
		}

		if (!container) {
			/* For example, this firmware does not have the runtime engine. Do not hide the container. Its
			 * image and its volumes are still used, because another firmware could run it again.
			 */

			const struct ocre_container_args mounts = {.mounts = arguments.mounts};
			const char *image = config.image && ocre_is_valid_name(config.image) ? config.image : "unknown";

			LOG_ERR("Container '%s' cannot be used. It can only be removed.", ids[i]);
			add_container(context, image, ids[i], config.detached, &mounts, UNUSABLE);
		}

		ocre_container_config_clear(&config);
	}

	ocre_util_string_array_free(ids);
}

struct ocre_container *ocre_context_load_container(struct ocre_context *context, const char *container_id,
						   const struct ocre_container_config *config, bool saved, int stdin_fd,
						   int stdout_fd, int stderr_fd)
{
	const struct ocre_container_args arguments = {
		.runtime = config->runtime,
		.argv = (const char **)config->argv,
		.envp = (const char **)config->envp,
		.capabilities = (const char **)config->capabilities,
		.mounts = (const char **)config->mounts,
		.devices = (const char **)config->devices,
		.stdin_fd = stdin_fd,
		.stdout_fd = stdout_fd,
		.stderr_fd = stderr_fd,
	};

	if (!container_id) {
		LOG_ERR("Invalid container ID");
		return NULL;
	}

	return add_container(context, config->image, container_id, config->detached, &arguments,
			     saved ? LOADED : PREPARED);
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

	if (lock_context(context)) {
		return -1;
	}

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

	pthread_mutex_unlock(&context->mutex);

	return ret;
}

int ocre_context_start_at_boot(struct ocre_context *context)
{
	int count;
	struct ocre_container **containers;

	if (!context) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	if (!keeps_containers(context)) {
		return 0;
	}

	int ret = get_containers_to_start(context, &containers, &count);

	for (int i = 0; i < count; i++) {
		LOG_INF("Starting container '%s'", ocre_container_get_id(containers[i]));

		if (ocre_container_start(containers[i])) {
			const ocre_container_status_t status = ocre_container_get_status(containers[i]);

			/* The user could have started or removed it at the same time, which is fine */

			if (status != OCRE_CONTAINER_STATUS_RUNNING && status != OCRE_CONTAINER_STATUS_UNKNOWN) {
				LOG_ERR("Failed to start container '%s'", ocre_container_get_id(containers[i]));
				ret = -1;
			}
		}

		ocre_container_release(containers[i]);
	}

	free(containers);

	return ret;
}

static bool is_active(ocre_container_status_t status)
{
	return status == OCRE_CONTAINER_STATUS_RUNNING || status == OCRE_CONTAINER_STATUS_PAUSED;
}

/* Returns 1 if some of them are still running, 0 if not, or -1 on error, also if one of them can never end. If end is
 * NULL, this only looks.
 */
static int end_containers(struct ocre_context *context, int (*end)(struct ocre_container *container))
{
	int running = 0;
	struct container_node *node;

	if (lock_context(context)) {
		return -1;
	}

	LL_FOREACH(context->containers, node)
	{
		ocre_container_status_t status = ocre_container_get_status(node->container);

		/* One that is stopped can be about to start again, if it has a restart policy. Otherwise this fails,
		 * which is fine.
		 */

		if (end && (is_active(status) || status == OCRE_CONTAINER_STATUS_STOPPED)) {
			const int rc = end_container(node, end);

			/* It can have started again just before this */

			status = ocre_container_get_status(node->container);

			if (rc && end == ocre_container_kill && status == OCRE_CONTAINER_STATUS_PAUSED) {
				LOG_ERR("Container '%s' stays paused", ocre_container_get_id(node->container));
				running = -1;
				break;
			}
		}

		running = is_active(status) ? 1 : running;
	}

	pthread_mutex_unlock(&context->mutex);

	return running;
}

static int64_t get_time_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

int ocre_context_stop_containers(struct ocre_context *context, int timeout_ms)
{
	int interval_us = 1000;

	if (!context) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	const int64_t deadline = get_time_ms() + (timeout_ms > 0 ? timeout_ms : 0);
	int running = end_containers(context, timeout_ms > 0 ? ocre_container_stop : ocre_container_kill);

	/* Most of the time they end at once, so do not wait for long at the beginning */

	while (running > 0 && get_time_ms() < deadline + KILL_TIMEOUT_MS) {
		usleep(interval_us);
		interval_us = 2 * interval_us < STOP_INTERVAL_US ? 2 * interval_us : STOP_INTERVAL_US;
		running = end_containers(context, get_time_ms() < deadline ? NULL : ocre_container_kill);
	}

	if (running > 0) {
		LOG_ERR("Some containers are still running after they were killed");
	}

	return running;
}

int ocre_context_remove_container(struct ocre_context *context, struct ocre_container *container)
{
	int rc = -1;

	if (!context || !container) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	if (lock_context(context)) {
		return -1;
	}

	rc = ocre_context_remove_container_locked(context, container);
	if (rc) {
		LOG_ERR("Failed to remove container: rc=%d", rc);
	}

	int ret = pthread_mutex_unlock(&context->mutex);
	if (ret) {
		LOG_ERR("Failed to unlock context mutex: rc=%d", ret);
		return -1;
	}

	return rc;
}

void ocre_context_container_ended(struct ocre_context *context, struct ocre_container *container)
{
	if (lock_context(context)) {
		return;
	}

	if (ocre_context_remove_container_locked(context, container)) {
		LOG_ERR("Failed to automatically remove container");
	} else {
		context->ended_thread = pthread_self();
		context->has_ended_thread = true;
	}

	pthread_mutex_unlock(&context->mutex);
}

int ocre_context_hold_container(struct ocre_context *context, struct ocre_container *container)
{
	const struct container_node *node = NULL;

	if (!context || !container) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	if (lock_context(context)) {
		return -1;
	}

	/* If it is not there, it could already be freed, so do not use it before */

	LL_SEARCH_SCALAR(context->containers, node, container, container);

	if (node) {
		ocre_container_hold(container);
	}

	pthread_mutex_unlock(&context->mutex);

	return node ? 0 : -1;
}

static bool uses_volume(const struct container_node *node, const char *name)
{
	return ocre_volume_is_in_mounts(node->mounts, name);
}

static bool uses_image(const struct container_node *node, const char *name)
{
	return !strcmp(ocre_container_get_image(node->container), name);
}

/* Remove something that the containers use, but only if none of them uses it */
static int remove_unused(struct ocre_context *context, const char *name,
			 bool (*is_used)(const struct container_node *node, const char *name),
			 int (*remove_it)(const char *workdir, const char *name))
{
	int ret = 0;
	const struct container_node *node = NULL;

	if (!context || !name) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	/* No container can be created until it is removed */

	if (lock_context(context)) {
		return -1;
	}

	LL_FOREACH(context->containers, node)
	{
		if (is_used(node, name)) {
			LOG_ERR("'%s' is used by container '%s'", name, ocre_container_get_id(node->container));
			ret = 1;
			break;
		}
	}

	if (!ret) {
		ret = remove_it(context->working_directory, name);
	}

	int rc = pthread_mutex_unlock(&context->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock context mutex: rc=%d", rc);
		return -1;
	}

	return ret;
}

int ocre_context_remove_volume(struct ocre_context *context, const char *name)
{
	return remove_unused(context, name, uses_volume, ocre_volume_remove);
}

int ocre_context_remove_image(struct ocre_context *context, const char *name)
{
	return remove_unused(context, name, uses_image, ocre_image_remove);
}

int ocre_context_get_images(struct ocre_context *context, const char *name,
			    void (*callback)(void *arg, const struct ocre_image *image), void *arg)
{
	if (!context || !callback) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	/* The working directory never changes, no need to lock */

	return ocre_image_list(context->working_directory, name, callback, arg);
}

int ocre_context_get_volumes(struct ocre_context *context, void (*callback)(void *arg, const char *name), void *arg)
{
	if (!context || !callback) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	return ocre_volume_list(context->working_directory, callback, arg);
}

int ocre_context_get_container_count(struct ocre_context *context)
{
	int rc;
	int count = 0;
	struct container_node *node = NULL;

	if (!context) {
		LOG_ERR("Invalid context");
		return -1;
	}

	if (lock_context(context)) {
		return -1;
	}

	LL_COUNT(context->containers, node, count);

	rc = pthread_mutex_unlock(&context->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock context mutex: rc=%d", rc);
		return -1;
	}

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

int ocre_context_get_containers(struct ocre_context *context, struct ocre_container **containers, int max_size)
{
	int rc;
	int count = 0;
	struct container_node *node = NULL;

	if (!context || !containers) {
		LOG_ERR("Invalid arguments");
		return -1;
	}

	if (lock_context(context)) {
		return -1;
	}

	LL_FOREACH(context->containers, node)
	{
		if (count >= max_size) {
			break;
		}

		containers[count++] = node->container;
	}

	rc = pthread_mutex_unlock(&context->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock context mutex: rc=%d", rc);
		return -1;
	}

	return count;
}

struct ocre_container *ocre_context_get_container_by_id(struct ocre_context *context, const char *id)
{
	int rc;

	if (!context || !id) {
		LOG_ERR("Invalid arguments");
		return NULL;
	}

	if (lock_context(context)) {
		return NULL;
	}

	struct ocre_container *ret = ocre_context_get_container_by_id_locked(context, id);

	rc = pthread_mutex_unlock(&context->mutex);
	if (rc) {
		LOG_ERR("Failed to unlock context mutex: rc=%d", rc);
		return NULL;
	}

	return ret;
}
