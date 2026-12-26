/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/ipc/transport.h>
#include <ocre/platform/config.h>
#include <ocre/platform/lock.h>
#include <ocre/platform/log.h>

#include "../../ocre/container_directory.h"
#include "../../ocre/container_store.h"
#include "../../ocre/image.h"
#include "../../ocre/image_pull.h"
#include "../../ocre/ocre.h"
#include "../../ocre/restart.h"
#include "../../ocre/util/names.h"
#include "../../ocre/util/string_array.h"
#include "../../ocre/util/unique_random_id.h"
#include "../../ocre/volume.h"
#include "local.h"
#include "output.h"
#include "process.h"
#include "store.h"
#include "supervisor.h"

/* How long to wait for a process that is starting or ending */
#define RETRY_INTERVAL_US  2000
#define RETRY_COUNT	   (30 * 1000000 / RETRY_INTERVAL_US)

#define CANCEL_INTERVAL_US 100000

struct local {
	char *workdir;
	char *containers_dir;
	int lock;
};

struct local *ocre_local_open(const char *workdir, bool shared)
{
	if (!workdir) {
		workdir = CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY;
	}

	struct local *local = calloc(1, sizeof(struct local));
	if (!local) {
		fprintf(stderr, "Failed to allocate memory for the working directory\n");
		return NULL;
	}

	local->lock = -1;

	/* The most common problem is that it belongs to another user, so tell this clearly */

	if (access(workdir, R_OK | W_OK | X_OK) && errno != ENOENT) {
		fprintf(stderr, "Failed to use working directory '%s': %s\n", workdir, strerror(errno));
		goto error;
	}

	if (ocre_populate_context_workdir(workdir)) {
		goto error;
	}

	local->workdir = realpath(workdir, NULL);
	if (!local->workdir) {
		fprintf(stderr, "Failed to get the path of '%s': %s\n", workdir, strerror(errno));
		goto error;
	}

	local->containers_dir = ocre_store_path(local->workdir, "containers");
	if (!local->containers_dir) {
		goto error;
	}

	local->lock = ocre_platform_lock_directory(local->workdir, shared);
	if (local->lock < 0) {
		fprintf(stderr, "Failed to lock working directory '%s': %s\n", workdir,
			errno == EBUSY ? "it is in use by a daemon or by another program" : strerror(errno));
		goto error;
	}

	if (!shared) {
		/* If this fails, the containers can still be used */

		ocre_delete_container_workdirs(local->workdir);
	}

	return local;

error:
	ocre_local_close(local);

	return NULL;
}

void ocre_local_unlock(struct local *local)
{
	ocre_platform_unlock_directory(local->lock);
	local->lock = -1;
}

void ocre_local_close(struct local *local)
{
	ocre_local_unlock(local);
	free(local->containers_dir);
	free(local->workdir);
	free(local);
}

/* Create the directory of a container. This claims the ID, so it is the only thing that must be atomic. */
static char *create_directory(const struct local *local, const char *id, char random_id[OCRE_RANDOM_ID_SIZE])
{
	for (int i = 0; i < OCRE_RANDOM_ID_TRIES; i++) {
		if (!id && ocre_util_generate_random_id(random_id)) {
			break;
		}

		char *path = ocre_store_path(local->containers_dir, id ? id : random_id);
		if (!path || !mkdir(path, 0700)) {
			return path;
		}

		if (id || errno != EEXIST) {
			struct store_entry entry;
			int error = errno;

			if (error == EEXIST && !ocre_store_open(local->containers_dir, id, &entry)) {
				fprintf(stderr, "Container with ID '%s' already exists\n", id);
				ocre_store_close(&entry);
			} else {
				fprintf(stderr, "Failed to create '%s': %s%s\n", path, strerror(error),
					error == EEXIST ? ", but it is not a container. Remove it first." : "");
			}

			free(path);
			return NULL;
		}

		free(path);
	}

	fprintf(stderr, "Failed to generate random container ID\n");

	return NULL;
}

/* An image or a volume must not be removed while a container that uses it is created, because it is not in the list of
 * containers yet. So shared is for who creates one. The lock is released when the file descriptor is closed.
 */
static int lock_containers(const struct local *local, bool shared)
{
	int fd = open(local->containers_dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);

	while (fd >= 0 && flock(fd, shared ? LOCK_SH : LOCK_EX)) {
		if (errno != EINTR) {
			close(fd);
			fd = -1;
		}
	}

	if (fd < 0) {
		fprintf(stderr, "Failed to lock the containers: %s\n", strerror(errno));
	}

	return fd;
}

static int save(const char *dir, const struct ocre_container_config *config)
{
	struct timespec times[2];

	int rc = ocre_container_store_write_config(dir, config);

	char *path = rc ? NULL : ocre_store_path(dir, OCRE_CONTAINER_CONFIG_FILE);
	if (path) {
		/* The containers are listed by this time. The one set by the kernel can be the same for files that were
		 * created one after the other. Without this, only their order is lost.
		 */

		clock_gettime(CLOCK_REALTIME, &times[0]);
		times[1] = times[0];
		utimensat(AT_FDCWD, path, times, 0);
		free(path);
	}

	if (rc) {
		fprintf(stderr, "Failed to write file '" OCRE_CONTAINER_CONFIG_FILE "' of the container: %s\n",
			strerror(errno));
	}

	return rc;
}

static void create(const struct local *local, const struct ocre_ipc_request *request,
		   struct ocre_ipc_response *response)
{
	char random_id[OCRE_RANDOM_ID_SIZE];
	const char *id = request->id ? request->id : random_id;
	const struct ocre_container_config config = {
		.image = request->image,
		.runtime = request->runtime,
		.detached = request->detached,
		.auto_remove = request->auto_remove,
		.interactive = request->interactive,
		.restart = request->restart,
		.argv = request->argv,
		.envp = request->envp,
		.capabilities = request->capabilities,
		.mounts = request->mounts,
		.devices = request->devices,
	};

	response->error = OCRE_IPC_ERROR_FAILED;

	if (ocre_util_check_names(request->image, request->id)) {
		return;
	}

	struct restart restart;

	if (ocre_restart_parse(request->restart, &restart)) {
		fprintf(stderr,
			"Invalid restart policy '%s'. Valid are 'no', 'on-failure[:MAX_RETRIES]', 'always' and "
			"'unless-stopped'\n",
			request->restart);
		return;
	}

	if (restart.policy != RESTART_NO && (!request->detached || request->auto_remove)) {
		fprintf(stderr,
			"Only a detached container that is not automatically removed can have a restart policy\n");
		return;
	}

	int lock = lock_containers(local, true);
	if (lock < 0) {
		return;
	}

	char *dir = create_directory(local, request->id, random_id);
	if (!dir) {
		goto finish;
	}

	response->string = strdup(id);

	if (response->string && !ocre_process_check(local->workdir, id, &config) && !save(dir, &config)) {
		response->error = OCRE_IPC_OK;
	} else {
		free(response->string);
		response->string = NULL;

		if (ocre_container_directory_remove(dir)) {
			fprintf(stderr, "Failed to remove '%s'\n", dir);
		}
	}

	free(dir);

finish:
	close(lock);
}

static int connect_supervisor(const struct store_entry *entry)
{
	char control[64];

	/* The path of a socket is limited to 107 characters, so do not use the one of the working directory */

	snprintf(control, sizeof(control), "/proc/self/fd/%d/" STORE_CONTROL_FILE, entry->dir);

	return ocre_ipc_connect(control);
}

/* Nobody has removed the container if its process crashed, or if the system restarted. The caller has the lock, so
 * there is no process now. Returns true if it was removed.
 */
static bool remove_abandoned(const struct local *local, const char *id, const struct store_entry *entry)
{
	int exit_status;
	bool removed = false;
	struct ocre_container_config config;

	if (ocre_store_read_status(entry, &exit_status) || exit_status != STORE_STATUS_UNKNOWN) {
		return false;
	}

	if (!ocre_store_read_config(entry, &config) && config.auto_remove && !ocre_store_lock(entry, true)) {
		removed = !ocre_store_remove(local->containers_dir, id);
	}

	ocre_container_config_clear(&config);

	return removed;
}

/* Either connect to the supervisor of a container, or make sure that there is none, by getting the lock */
static enum ocre_ipc_error find(const struct local *local, const struct ocre_ipc_request *request, bool keep_abandoned,
				struct store_entry *entry, int *s)
{
	const bool exclusive =
		request->command == OCRE_IPC_CONTAINER_START || request->command == OCRE_IPC_REMOVE_CONTAINER;

	for (int i = 0; i < RETRY_COUNT; i++) {
		*s = -1;

		if (!request->id || ocre_store_open(local->containers_dir, request->id, entry)) {
			return OCRE_IPC_ERROR_NOT_FOUND;
		}

		if (!ocre_store_lock(entry, exclusive)) {
			if (!keep_abandoned && remove_abandoned(local, request->id, entry)) {
				ocre_store_close(entry);
				return OCRE_IPC_ERROR_NOT_FOUND;
			}

			return OCRE_IPC_OK;
		}

		*s = connect_supervisor(entry);
		if (*s >= 0) {
			return OCRE_IPC_OK;
		}

		/* It is starting or ending, or somebody else is reading the files */

		ocre_store_close(entry);
		usleep(RETRY_INTERVAL_US);
	}

	fprintf(stderr, "Container '%s' is in use\n", request->id);

	return OCRE_IPC_ERROR_FAILED;
}

static void list(const struct local *local, const struct ocre_ipc_request *request, struct ocre_ipc_response *response)
{
	char **ids;
	int count = 0;

	int total = ocre_container_store_list(local->containers_dir, &ids);
	if (total < 0) {
		fprintf(stderr, "Failed to open '%s': %s\n", local->containers_dir, strerror(errno));
		response->error = OCRE_IPC_ERROR_FAILED;
		return;
	}

	for (int i = 0; i < total; i++) {
		struct store_entry entry;
		bool removed = false;

		if (!ocre_store_open(local->containers_dir, ids[i], &entry)) {
			removed = !ocre_store_lock(&entry, false) && remove_abandoned(local, ids[i], &entry);
			ocre_store_close(&entry);
		}

		if (removed) {
			free(ids[i]);
		} else {
			ids[count++] = ids[i];
		}
	}

	ids[count] = NULL;
	response->result = count;

	if (request->command == OCRE_IPC_GET_CONTAINER_COUNT) {
		ocre_ipc_strings_free(ids);
		return;
	}

	/* Only as many as requested */

	for (int i = request->max_size > 0 ? request->max_size : 0; i < count; i++) {
		free(ids[i]);
		ids[i] = NULL;
		response->result--;
	}

	response->strings = ids;
}

static bool uses(const struct ocre_container_config *config, uint32_t command, const char *name)
{
	if (command == OCRE_IPC_REMOVE_IMAGE) {
		return !strcmp(config->image, name);
	}

	return ocre_volume_is_in_mounts(config->mounts, name);
}

/* Returns 1 if a container uses the image or the volume, and negative on failure */
static int is_used(const struct local *local, uint32_t command, const char *name)
{
	int ret = 0;
	const struct ocre_ipc_request request = {.command = OCRE_IPC_GET_CONTAINERS, .max_size = INT32_MAX};
	struct ocre_ipc_response response = {0};

	list(local, &request, &response);
	if (response.error) {
		return -1;
	}

	for (char **id = response.strings; !ret && *id; id++) {
		struct store_entry entry;
		struct ocre_container_config config;

		if (ocre_store_open(local->containers_dir, *id, &entry)) {
			/* It was removed in the meantime */

			continue;
		}

		if (ocre_store_read_config(&entry, &config)) {
			ret = -1;
		} else if (uses(&config, command, name)) {
			fprintf(stderr, "'%s' is used by container '%s'\n", name, *id);
			ret = 1;
		}

		ocre_container_config_clear(&config);
		ocre_store_close(&entry);
	}

	ocre_ipc_response_clear(&response);

	return ret;
}

/* Remove an image or a volume, but only if no container uses it */
static int remove_unused(const struct local *local, uint32_t command, const char *name)
{
	int lock = lock_containers(local, false);
	if (lock < 0) {
		return -1;
	}

	int ret = is_used(local, command, name);
	if (!ret) {
		ret = command == OCRE_IPC_REMOVE_IMAGE ? ocre_image_remove(local->workdir, name)
						       : ocre_volume_remove(local->workdir, name);
	}

	close(lock);

	return ret;
}

/* An array of strings that grows */
struct strings {
	char **array;
	size_t count;
	bool failed;
};

static void add_string(struct strings *strings, const char *string)
{
	char *copy = strings->failed ? NULL : strdup(string);
	char **array = copy ? realloc(strings->array, (strings->count + 2) * sizeof(char *)) : NULL;

	if (!array) {
		strings->failed = true;
		free(copy);
		return;
	}

	array[strings->count++] = copy;
	array[strings->count] = NULL;
	strings->array = array;
}

static void add_image(void *arg, const struct ocre_image *image)
{
	char size[32];

	snprintf(size, sizeof(size), "%ju", (uintmax_t)image->size);

	add_string(arg, image->name);
	add_string(arg, size);
	add_string(arg, image->sha256);
}

static void add_volume(void *arg, const char *name)
{
	add_string(arg, name);
}

/* List the images or the volumes. The result is how many, or negative on failure. */
static void list_storage(const struct local *local, const struct ocre_ipc_request *request,
			 struct ocre_ipc_response *response)
{
	const bool images = request->command == OCRE_IPC_GET_IMAGES;
	struct strings strings = {0};

	int rc = images ? ocre_image_list(local->workdir, request->id, add_image, &strings)
			: ocre_volume_list(local->workdir, add_volume, &strings);

	if (rc || strings.failed) {
		ocre_ipc_strings_free(strings.array);
		response->result = -1;
		return;
	}

	response->strings = strings.array;
	response->result = strings.count / (images ? OCRE_IPC_IMAGE_STRINGS : 1);
}

static void wait_until_gone(int client)
{
	struct pollfd pfd = {.fd = client};

	while (poll(&pfd, 1, -1) <= 0) {
	}
}

/* If the client is gone, end the download in the same way as if the user had interrupted it */
static void *cancel_download(void *arg)
{
	wait_until_gone((int)(intptr_t)arg);

	for (;;) {
		/* The download could be about to start. After it, the signal is ignored. */

		kill(getpid(), SIGTERM);
		usleep(CANCEL_INTERVAL_US);
	}

	return NULL;
}

static int pull(const struct local *local, const struct ocre_ipc_request *request, const int *fds, size_t fd_count,
		int client)
{
	pthread_t thread;

	if (client >= 0) {
		/* This process is only for this request, so the thread ends together with it. Also give up if the
		 * daemon ends.
		 */

		prctl(PR_SET_PDEATHSIG, SIGTERM);

		if (pthread_create(&thread, NULL, cancel_download, (void *)(intptr_t)client)) {
			fprintf(stderr, "Failed to create a thread\n");
			return -1;
		}

		pthread_detach(thread);
	}

	return ocre_image_pull(local->workdir, request->url, request->id,
			       fd_count == OCRE_IPC_STDIO_COUNT ? fds[STDERR_FILENO] : -1);
}

/* This process is only for this request */
static void *end_process(void *arg)
{
	wait_until_gone((int)(intptr_t)arg);
	ocre_process_end(0);
}

/* A terminal is writable if it has space for a part of the data, and then a write can still block. If nobody reads it,
 * this is for as long as it is open. So another thread has to see that the client is gone.
 */
static int start_watching(int client, pthread_t *thread)
{
	if (client >= 0 && pthread_create(thread, NULL, end_process, (void *)(intptr_t)client)) {
		fprintf(stderr, "Failed to create a thread\n");
		return -1;
	}

	return 0;
}

static void stop_watching(int client, pthread_t thread)
{
	if (client >= 0) {
		pthread_cancel(thread);
		pthread_join(thread, NULL);
	}
}

static void print_logs(const struct local *local, const struct ocre_ipc_request *request, const int *fds, int client,
		       struct ocre_ipc_response *response)
{
	pthread_t thread = 0;
	struct store_entry entry;

	if (ocre_store_open(local->containers_dir, request->id, &entry)) {
		response->error = OCRE_IPC_ERROR_NOT_FOUND;
		return;
	}

	ocre_store_close(&entry);

	if (start_watching(client, &thread)) {
		response->result = -1;
		return;
	}

	char *dir = ocre_store_path(local->containers_dir, request->id);

	response->result = dir ? ocre_output_print(dir, request->follow, fds[1], fds[2]) : -1;

	free(dir);
	stop_watching(client, thread);
}

/* Start the supervisor of a container, and wait until it is ready. This closes the container.
 *
 * Returns the socket to send a request to it, or negative on failure.
 */
static int start_supervisor(const struct local *local, const char *id, struct store_entry *entry, bool boot)
{
	int pair[2];
	char ready;
	ssize_t len = -1;

	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair)) {
		perror("socketpair");
		ocre_store_close(entry);
		return -1;
	}

	int rc = ocre_supervisor_start(local->workdir, id, entry, pair[1], boot);

	/* Now only the supervisor has the lock, and the other end of the socket */

	ocre_store_close(entry);
	close(pair[1]);

	if (!rc) {
		do {
			len = read(pair[0], &ready, 1);
		} while (len < 0 && errno == EINTR);
	}

	if (len != 1) {
		fprintf(stderr, "Failed to start container '%s'\n", id);
		close(pair[0]);
		return -1;
	}

	return pair[0];
}

/* Start the supervisor of a container, and send the request to it */
static int start(const struct local *local, struct store_entry *entry, const struct ocre_ipc_request *request,
		 const int *fds, size_t fd_count, int client, struct ocre_ipc_response *response)
{
	int s = start_supervisor(local, request->id, entry, false);
	if (s < 0) {
		response->result = -1;
		return 0;
	}

	int ret = ocre_ipc_exchange(s, request, fds, fd_count, client, response);
	if (ret > 0) {
		fprintf(stderr, "The supervisor of container '%s' ended unexpectedly\n", request->id);
		ret = -1;
	}

	close(s);

	return ret;
}

static bool should_boot(const struct store_entry *entry)
{
	int exit_status;
	struct restart restart;
	struct ocre_container_config config;

	const bool started = !ocre_store_read_status(entry, &exit_status);

	bool ret = !ocre_store_read_config(entry, &config) && !ocre_restart_parse(config.restart, &restart) &&
		   ocre_restart_at_boot(&restart, started, !ocre_store_get_restart(entry));

	ocre_container_config_clear(&config);

	return ret;
}

int ocre_local_boot(struct local *local)
{
	int ret = 0;
	const struct ocre_ipc_request get_containers = {.command = OCRE_IPC_GET_CONTAINERS, .max_size = INT32_MAX};
	struct ocre_ipc_response response = {0};

	list(local, &get_containers, &response);
	if (response.error) {
		return -1;
	}

	/* From the oldest to the newest */

	for (int i = 0; i < response.result; i++) {
		int s;
		struct store_entry entry;
		const struct ocre_ipc_request request = {.command = OCRE_IPC_CONTAINER_START,
							 .id = response.strings[i]};

		enum ocre_ipc_error error = find(local, &request, false, &entry, &s);
		if (error) {
			/* It is fine if somebody has removed it in the meantime */

			ret = error == OCRE_IPC_ERROR_NOT_FOUND ? ret : -1;
			continue;
		}

		if (s < 0 && should_boot(&entry)) {
			fprintf(stderr, "Starting container '%s'\n", request.id);

			s = start_supervisor(local, request.id, &entry, true);
			ret = s < 0 ? -1 : ret;
		}

		if (s >= 0) {
			close(s);
		}

		ocre_store_close(&entry);
	}

	ocre_ipc_response_clear(&response);

	return ret;
}

/* Serve a request for a container that is not running */
static void serve(const struct local *local, const struct store_entry *entry, const struct ocre_ipc_request *request,
		  struct ocre_ipc_response *response)
{
	int exit_status = 0;
	struct ocre_container_config config;
	bool started = !ocre_store_read_status(entry, &exit_status);

	switch (request->command) {
		case OCRE_IPC_GET_CONTAINER:
			break;
		case OCRE_IPC_REMOVE_CONTAINER:
			response->result = ocre_store_remove(local->containers_dir, request->id);
			break;
		case OCRE_IPC_CONTAINER_GET_STATUS:
			response->result = started ? OCRE_CONTAINER_STATUS_STOPPED : OCRE_CONTAINER_STATUS_CREATED;
			break;
		case OCRE_IPC_CONTAINER_WAIT:
			response->error = started ? OCRE_IPC_OK : OCRE_IPC_ERROR_FAILED;

			/* It did not end by itself */

			response->result = exit_status == STORE_STATUS_UNKNOWN ? OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL)
									       : exit_status;
			break;
		case OCRE_IPC_CONTAINER_GET_IMAGE:
		case OCRE_IPC_CONTAINER_IS_DETACHED:
			if (ocre_store_read_config(entry, &config)) {
				response->error = OCRE_IPC_ERROR_FAILED;
			} else if (request->command == OCRE_IPC_CONTAINER_IS_DETACHED) {
				response->result = config.detached;
			} else {
				response->string = config.image;
				config.image = NULL;
			}

			ocre_container_config_clear(&config);
			break;
		default:
			/* Nothing else is possible if it is not running */

			response->result = -1;
			break;
	}
}

int ocre_local_call(struct local *local, const struct ocre_ipc_request *request, const int *fds, size_t fd_count,
		    int client, struct ocre_ipc_response *response)
{
	int s;
	int ret = 0;
	struct store_entry entry;

	*response = (struct ocre_ipc_response){.command = request->command};

	switch (request->command) {
		case OCRE_IPC_CREATE_CONTAINER:
			create(local, request, response);
			return 0;
		case OCRE_IPC_GET_CONTAINER_COUNT:
		case OCRE_IPC_GET_CONTAINERS:
			list(local, request, response);
			return 0;
		case OCRE_IPC_GET_WORKING_DIRECTORY:
			response->string = strdup(local->workdir);
			return 0;
		case OCRE_IPC_REMOVE_VOLUME:
		case OCRE_IPC_REMOVE_IMAGE:
			response->result = remove_unused(local, request->command, request->id);
			return 0;
		case OCRE_IPC_GET_IMAGES:
		case OCRE_IPC_GET_VOLUMES:
			list_storage(local, request, response);
			return 0;
		case OCRE_IPC_PULL_IMAGE:
			response->result = pull(local, request, fds, fd_count, client);
			return 0;
		case OCRE_IPC_CONTAINER_LOGS:
			print_logs(local, request, fds, client, response);
			return 0;
		default:
			break;
	}

	/* If the supervisor ends before it responds, then the result is in the files. In this
	 * case, do not remove the container before getting it.
	 */

	for (int i = 0; i < 2; i++) {
		response->error = find(local, request, i > 0, &entry, &s);
		if (response->error) {
			return 0;
		}

		if (s < 0) {
			break;
		}

		ret = ocre_ipc_exchange(s, request, fds, fd_count, client, response);
		close(s);
		ocre_store_close(&entry);

		if (!ret) {
			if (response->result < 0 && (request->command == OCRE_IPC_CONTAINER_START ||
						     request->command == OCRE_IPC_REMOVE_CONTAINER)) {
				fprintf(stderr, "Container '%s' is running\n", request->id);
			}

			return 0;
		}

		ocre_ipc_response_clear(response);
		*response = (struct ocre_ipc_response){.command = request->command};
	}

	if (s >= 0) {
		if (ret > 0) {
			fprintf(stderr, "The connection to container '%s' was closed before the response\n",
				request->id);
		}
		return -1;
	}

	ret = 0;

	if (request->command == OCRE_IPC_CONTAINER_START) {
		ret = start(local, &entry, request, fds, fd_count, client, response);
	} else {
		serve(local, &entry, request, response);
	}

	ocre_store_close(&entry);

	return ret;
}

/* Returns true if there was still a supervisor */
static bool shut_down(const struct local *local, const char *id, bool force)
{
	struct ucred peer;
	struct store_entry entry;
	socklen_t len = sizeof(peer);

	if (ocre_store_open(local->containers_dir, id, &entry)) {
		return false;
	}

	/* This also finds a supervisor that is not ready for requests yet */

	bool running = ocre_store_lock(&entry, false);

	int s = running ? connect_supervisor(&entry) : -1;
	if (s >= 0) {
		if (!getsockopt(s, SOL_SOCKET, SO_PEERCRED, &peer, &len)) {
			kill(peer.pid, force ? SIGKILL : SIGTERM);
		}

		close(s);
	}

	ocre_store_close(&entry);

	return running;
}

int ocre_local_shut_down(struct local *local, bool force)
{
	int running = 0;
	const struct ocre_ipc_request request = {.command = OCRE_IPC_GET_CONTAINERS, .max_size = INT32_MAX};
	struct ocre_ipc_response response = {0};

	list(local, &request, &response);

	for (int i = 0; i < response.result; i++) {
		if (shut_down(local, response.strings[i], force)) {
			running++;
		}
	}

	ocre_ipc_response_clear(&response);

	return running;
}
