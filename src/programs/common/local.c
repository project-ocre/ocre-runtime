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
#include "../../ocre/util/detach_keys.h"
#include "../../ocre/util/directory.h"
#include "../../ocre/util/names.h"
#include "../../ocre/util/string_array.h"
#include "../../ocre/util/unique_random_id.h"
#include "../../ocre/volume.h"
#include "answer.h"
#include "local.h"
#include "output.h"
#include "process.h"
#include "store.h"
#include "supervisor.h"

/* How long to wait for a process that is starting or ending */
#define RETRY_INTERVAL_US  2000
#define RETRY_COUNT	   (30 * 1000000 / RETRY_INTERVAL_US)

#define CANCEL_INTERVAL_US 100000

/* The image of a container that cannot be read, or that does not answer. The Ocre Library uses the same one. */
#define UNKNOWN_IMAGE	   "unknown"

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

/* Create the directory of a container. This claims the ID, so it is the only thing that must be atomic. Sets the error
 * if somebody else already has the ID.
 */
static char *create_directory(const struct local *local, const char *id, char random_id[OCRE_RANDOM_ID_SIZE],
			      enum ocre_ipc_error *exists)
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

			*exists = error == EEXIST ? OCRE_IPC_ERROR_EXISTS : *exists;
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

/* Why something could not be done with an image or a volume */
static enum ocre_ipc_error find_reason(const struct local *local, const char *directory, const char *name)
{
	char *path = ocre_util_path("%s/%s/%s", local->workdir, directory, name);
	const bool exists = !path || !access(path, F_OK);

	free(path);

	/* The name must not tell anything about the other files */

	return exists && ocre_is_valid_name(name) ? OCRE_IPC_ERROR_FAILED : OCRE_IPC_ERROR_NOT_FOUND;
}

static enum ocre_ipc_error create_container(const struct local *local, const char *chosen_id,
					    const struct ocre_container_config *config, struct ocre_ipc_message *answer)
{
	enum ocre_ipc_error ret = OCRE_IPC_ERROR_FAILED;
	char random_id[OCRE_RANDOM_ID_SIZE];
	const char *id = chosen_id ? chosen_id : random_id;
	struct restart restart;

	if (ocre_util_check_names(config->image, chosen_id)) {
		return ret;
	}

	if (ocre_restart_parse(config->restart, &restart)) {
		fprintf(stderr,
			"Invalid restart policy '%s'. Valid are 'no', 'on-failure[:MAX_RETRIES]', 'always' and "
			"'unless-stopped'\n",
			config->restart);
		return ret;
	}

	if (restart.policy != RESTART_NO && (!config->detached || config->auto_remove)) {
		fprintf(stderr,
			"Only a detached container that is not automatically removed can have a restart policy\n");
		return ret;
	}

	int lock = lock_containers(local, true);
	if (lock < 0) {
		return ret;
	}

	char *dir = create_directory(local, chosen_id, random_id, &ret);
	if (!dir) {
		goto finish;
	}

	if (!ocre_process_check(local->workdir, id, config) && !save(dir, config)) {
		ocre_ipc_add(answer, "id", id);
		ret = OCRE_IPC_OK;
	} else {
		ret = find_reason(local, OCRE_IMAGES_DIR, config->image);

		if (ocre_container_directory_remove(dir)) {
			fprintf(stderr, "Failed to remove '%s'\n", dir);
		}
	}

	free(dir);

finish:
	close(lock);

	return ret;
}

static enum ocre_ipc_error create(const struct local *local, const struct ocre_ipc_message *request,
				  struct ocre_ipc_message *answer)
{
	struct ocre_container_config config;
	enum ocre_ipc_error ret = OCRE_IPC_ERROR_FAILED;

	/* The fields are the ones of the file with the settings, and the ID, which is ignored there */

	if (ocre_container_config_decode(request->fields, request->size, &config)) {
		fprintf(stderr, "Failed to read the settings of the container: %s\n", strerror(errno));
	} else {
		ret = create_container(local, ocre_ipc_get(request, "id"), &config, answer);
	}

	ocre_container_config_clear(&config);

	return ret;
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
	bool removed = false;
	struct store_status status;
	struct ocre_container_config config;

	if (ocre_store_read_status(entry, &status) || status.exit_status != STORE_STATUS_UNKNOWN) {
		return false;
	}

	if (!ocre_store_read_config(entry, &config) && config.auto_remove && !ocre_store_lock(entry, true)) {
		removed = !ocre_store_remove(local->containers_dir, id);
	}

	ocre_container_config_clear(&config);

	return removed;
}

/* Either connect to the supervisor of a container, or make sure that there is none, by getting the lock */
static enum ocre_ipc_error find(const struct local *local, enum ocre_ipc_request request, const char *id,
				bool keep_abandoned, struct store_entry *entry, int *s)
{
	const bool exclusive = request == OCRE_IPC_START || request == OCRE_IPC_REMOVE;

	for (int i = 0; i < RETRY_COUNT; i++) {
		*s = -1;

		if (ocre_store_open(local->containers_dir, id, entry)) {
			return OCRE_IPC_ERROR_NOT_FOUND;
		}

		if (!ocre_store_lock(entry, exclusive)) {
			if (!keep_abandoned && remove_abandoned(local, id, entry)) {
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

	fprintf(stderr, "Container '%s' is in use\n", id);

	return OCRE_IPC_ERROR_FAILED;
}

/* Get the IDs of the containers, from the oldest to the newest. Returns NULL on failure. */
static char **get_ids(const struct local *local)
{
	char **ids;
	int count = 0;

	int total = ocre_container_store_list(local->containers_dir, &ids);
	if (total < 0) {
		fprintf(stderr, "Failed to open '%s': %s\n", local->containers_dir, strerror(errno));
		return NULL;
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

	return ids;
}

/* Returns 1 if a container uses the image or the volume, and negative on failure */
static int is_used(const struct local *local, bool image, const char *name)
{
	int ret = 0;

	char **ids = get_ids(local);
	if (!ids) {
		return -1;
	}

	for (char **id = ids; !ret && *id; id++) {
		struct store_entry entry;
		struct ocre_container_config config;

		if (ocre_store_open(local->containers_dir, *id, &entry)) {
			/* It was removed in the meantime */

			continue;
		}

		if (ocre_store_read_config(&entry, &config)) {
			ret = -1;
		} else if (image ? !strcmp(config.image, name) : ocre_volume_is_in_mounts(config.mounts, name)) {
			fprintf(stderr, "'%s' is used by container '%s'\n", name, *id);
			ret = 1;
		}

		ocre_container_config_clear(&config);
		ocre_store_close(&entry);
	}

	ocre_util_string_array_free(ids);

	return ret;
}

/* Remove an image or a volume, but only if no container uses it */
static enum ocre_ipc_error remove_unused(const struct local *local, bool image, const char *name)
{
	int lock = lock_containers(local, false);
	if (lock < 0) {
		return OCRE_IPC_ERROR_FAILED;
	}

	int rc = is_used(local, image, name);
	if (!rc) {
		rc = image ? ocre_image_remove(local->workdir, name) : ocre_volume_remove(local->workdir, name);
	}

	close(lock);

	if (rc >= 0) {
		return rc ? OCRE_IPC_ERROR_IN_USE : OCRE_IPC_OK;
	}

	return find_reason(local, image ? OCRE_IMAGES_DIR : OCRE_VOLUMES_DIR, name);
}

static void add_image(void *arg, const struct ocre_image *image)
{
	char size[32];

	snprintf(size, sizeof(size), "%ju", (uintmax_t)image->size);

	ocre_ipc_add(arg, "name", image->name);
	ocre_ipc_add(arg, "size", size);
	ocre_ipc_add(arg, "sha256", image->sha256);
}

static void add_volume(void *arg, const char *name)
{
	ocre_ipc_add(arg, "name", name);
}

static void wait_until_gone(int client)
{
	struct pollfd pfd = {.fd = client};

	while (poll(&pfd, 1, -1) <= 0) {
	}
}

/* If the client is gone, end the download in the same way as if the user had interrupted it. The argument is the
 * client, and the file for the messages.
 */
static void *cancel_download(void *arg)
{
	const int *files = arg;

	wait_until_gone(files[0]);

	/* The download could be blocked while it writes a message to a terminal that nobody reads. The signal does not
	 * end this: dprintf() tries again.
	 */

	dup2(open("/dev/null", O_WRONLY | O_CLOEXEC), files[1]);

	for (;;) {
		/* The download could be about to start. After it, the signal is ignored. */

		kill(getpid(), SIGTERM);
		usleep(CANCEL_INTERVAL_US);
	}

	return NULL;
}

static enum ocre_ipc_error pull(const struct local *local, const struct ocre_ipc_message *request, const int *fds,
				int client)
{
	pthread_t thread;

	if (client >= 0) {
		static int files[2];

		/* This process is only for this request, so the thread ends together with it. Also give up if the
		 * daemon ends.
		 */

		prctl(PR_SET_PDEATHSIG, SIGTERM);

		files[0] = client;
		files[1] = fds[STDERR_FILENO];

		if (pthread_create(&thread, NULL, cancel_download, files)) {
			fprintf(stderr, "Failed to create a thread\n");
			return OCRE_IPC_ERROR_FAILED;
		}

		pthread_detach(thread);
	}

	const int rc = ocre_image_pull(local->workdir, ocre_ipc_get(request, "url"), ocre_ipc_get(request, "name"),
				       fds[STDERR_FILENO]);

	return rc < 0 ? OCRE_IPC_ERROR_FAILED : rc ? OCRE_IPC_ERROR_EXISTS : OCRE_IPC_OK;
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

static enum ocre_ipc_error print_logs(const struct local *local, const struct ocre_ipc_message *request, const int *fds,
				      int client)
{
	pthread_t thread = 0;
	struct store_entry entry;
	const char *id = ocre_ipc_get(request, "id");

	if (ocre_store_open(local->containers_dir, id, &entry)) {
		return OCRE_IPC_ERROR_NOT_FOUND;
	}

	ocre_store_close(&entry);

	if (start_watching(client, &thread)) {
		return OCRE_IPC_ERROR_FAILED;
	}

	char *dir = ocre_store_path(local->containers_dir, id);

	const int rc = dir ? ocre_output_print(dir, ocre_ipc_get(request, "follow"), fds[1], fds[2]) : -1;

	free(dir);
	stop_watching(client, thread);

	return rc ? OCRE_IPC_ERROR_FAILED : OCRE_IPC_OK;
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

static bool should_boot(const struct store_entry *entry)
{
	struct restart restart;
	struct store_status status;
	struct ocre_container_config config;

	const bool started = !ocre_store_read_status(entry, &status);

	bool ret = !ocre_store_read_config(entry, &config) && !ocre_restart_parse(config.restart, &restart) &&
		   ocre_restart_at_boot(&restart, started, !ocre_store_get_restart(entry));

	ocre_container_config_clear(&config);

	return ret;
}

int ocre_local_boot(struct local *local)
{
	int ret = 0;

	char **ids = get_ids(local);
	if (!ids) {
		return -1;
	}

	for (char **id = ids; *id; id++) {
		int s;
		struct store_entry entry;

		enum ocre_ipc_error error = find(local, OCRE_IPC_START, *id, false, &entry, &s);
		if (error) {
			/* It is fine if somebody has removed it in the meantime */

			ret = error == OCRE_IPC_ERROR_NOT_FOUND ? ret : -1;
			continue;
		}

		if (s < 0 && should_boot(&entry)) {
			fprintf(stderr, "Starting container '%s'\n", *id);

			s = start_supervisor(local, *id, &entry, true);
			ret = s < 0 ? -1 : ret;
		}

		if (s >= 0) {
			close(s);
		}

		ocre_store_close(&entry);
	}

	ocre_util_string_array_free(ids);

	return ret;
}

/* Serve a request for a container that is not running */
static enum ocre_ipc_error serve(const struct local *local, const struct store_entry *entry,
				 enum ocre_ipc_request request, const char *id, struct ocre_ipc_message *answer)
{
	struct store_status status = {0};
	struct ocre_container_config config;
	const bool started = !ocre_store_read_status(entry, &status);

	switch (request) {
		case OCRE_IPC_CONTAINERS:
			if (!ocre_store_read_config(entry, &config)) {
				ocre_answer_add_container(answer, id, config.image,
							  ocre_answer_get_status(started, status.stopped),
							  config.detached);
			}

			ocre_container_config_clear(&config);

			return answer->fields ? OCRE_IPC_OK : OCRE_IPC_ERROR_FAILED;
		case OCRE_IPC_REMOVE:
			return ocre_store_remove(local->containers_dir, id) ? OCRE_IPC_ERROR_FAILED : OCRE_IPC_OK;
		case OCRE_IPC_WAIT:
			if (!started) {
				return OCRE_IPC_ERROR_NOT_RUNNING;
			}

			/* Without a status, it did not end by itself */

			ocre_answer_add_exit_status(answer, status.exit_status == STORE_STATUS_UNKNOWN
								    ? OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL)
								    : status.exit_status);

			return OCRE_IPC_OK;
		default:
			/* Nothing else is possible if it is not running */

			return OCRE_IPC_ERROR_NOT_RUNNING;
	}
}

/* Serve a request for one container */
static enum ocre_ipc_error call_container(const struct local *local, const struct ocre_ipc_message *request,
					  const int *fds, int client, struct ocre_ipc_message *answer)
{
	int s;
	int rc = 0;
	struct store_entry entry;
	const char *id = ocre_ipc_get(request, "id");
	const bool start = request->request == OCRE_IPC_START;

	/* If the supervisor ends before it answers, then the result is in the files. In this case, do not remove the
	 * container before getting it. But there is no other try if the client is gone.
	 */

	for (int tries = 0; tries < 2 && rc >= 0; tries++) {
		enum ocre_ipc_error error = find(local, request->request, id, tries > 0, &entry, &s);
		if (error) {
			return error;
		}

		if (s < 0 && start) {
			s = start_supervisor(local, id, &entry, false);
			if (s < 0) {
				return OCRE_IPC_ERROR_FAILED;
			}

			/* This one is for us, so never start the container a second time */

			tries = 2;
		} else if (s < 0) {
			error = serve(local, &entry, request->request, id, answer);
			ocre_store_close(&entry);
			return error;
		}

		rc = ocre_ipc_exchange(s, request, fds, client, answer);
		close(s);
		ocre_store_close(&entry);

		if (!rc) {
			if (answer->error == OCRE_IPC_ERROR_IN_USE) {
				fprintf(stderr, "Container '%s' is running\n", id);
			}

			return answer->error;
		}

		ocre_ipc_clear(answer);
	}

	if (rc > 0) {
		fprintf(stderr, "The connection to container '%s' was closed before the answer\n", id);
	}

	return OCRE_IPC_ERROR_FAILED;
}

/* Add what there is to know about a container to the answer. If it is running, it tells it itself. */
static enum ocre_ipc_error describe(const struct local *local, const char *id, int client,
				    struct ocre_ipc_message *answer)
{
	static const char *const names[] = {"id", "image", "status", "detached"};
	enum ocre_ipc_error error = OCRE_IPC_ERROR_FAILED;
	struct ocre_ipc_message info = {0};
	struct ocre_ipc_message request = {.request = OCRE_IPC_CONTAINERS};

	ocre_ipc_add(&request, "id", id);

	if (!request.failed) {
		error = call_container(local, &request, NULL, client, &info);
	}

	for (size_t i = 0; !error && i < sizeof(names) / sizeof(names[0]); i++) {
		ocre_ipc_add(answer, names[i], ocre_ipc_get(&info, names[i]));
	}

	answer->failed = answer->failed || info.failed;

	ocre_ipc_clear(&request);
	ocre_ipc_clear(&info);

	/* If there is something wrong with it, the user still has to see it, to remove it */

	if (error && error != OCRE_IPC_ERROR_NOT_FOUND) {
		ocre_answer_add_container(answer, id, UNKNOWN_IMAGE, OCRE_CONTAINER_STATUS_ERROR, false);
		error = OCRE_IPC_OK;
	}

	return error;
}

static enum ocre_ipc_error list(const struct local *local, int client, struct ocre_ipc_message *answer)
{
	char **ids = get_ids(local);
	if (!ids) {
		return OCRE_IPC_ERROR_FAILED;
	}

	for (char **id = ids; *id; id++) {
		/* It could have been removed in the meantime */

		describe(local, *id, client, answer);
	}

	ocre_util_string_array_free(ids);

	return OCRE_IPC_OK;
}

/* Somebody who is attached to a container. The first file of each three is the input. */
struct attached {
	const struct local *local;
	const char *id;
	const int *user;
	int container[OCRE_IPC_STDIO_COUNT]; /* Our ends of the pipes. Negative if closed. */
	const sigset_t *wait_mask;
	struct ocre_detach_keys keys;
	bool terminal;	/* The input is typed by a user, so the keys and Ctrl-C are special */
	bool has_input; /* The container wants the input */
};

/* What to do after copying some data, besides leaving (1) and failing (-1) */
#define CONTINUE   2

#define CHUNK_SIZE 4096
#define CTRL_C	   0x03

/* A signal can arrive during a write that has already taken a part of the data. Then the write does not fail. */
static volatile sig_atomic_t signal_arrived;

static void handle_signal(int signum)
{
	(void)signum;

	signal_arrived = 1;
}

static void close_end(int *fd)
{
	if (*fd >= 0) {
		close(*fd);
		*fd = -1;
	}
}

/* Returns 1 if there is something to do, 0 to try again, and negative if a signal has ended this */
static int wait_for(const struct attached *attached, struct pollfd *pfds, nfds_t count)
{
	if (ppoll(pfds, count, NULL, attached->wait_mask) >= 0) {
		return 1;
	}

	if (errno == EINTR) {
		return attached->wait_mask ? -1 : 0;
	}

	perror("poll");

	return -1;
}

static int write_all(const struct attached *attached, int fd, const char *data, size_t len)
{
	/* Who reads this can have stopped, for example a container that never reads its input. The user must still be
	 * able to leave.
	 */

	while (len) {
		sigset_t blocked;
		struct pollfd pfd = {.fd = fd, .events = POLLOUT};

		if (wait_for(attached, &pfd, 1) < 0) {
			return -1;
		}

		/* A terminal can still block, if there is not enough space for all of it */

		pthread_sigmask(SIG_SETMASK, attached->wait_mask, &blocked);
		ssize_t written = signal_arrived ? 0 : write(fd, data, len);
		const int error = errno;
		pthread_sigmask(SIG_SETMASK, &blocked, NULL);

		if (signal_arrived || (written < 0 && error != EINTR && error != EAGAIN)) {
			return -1;
		}

		data += written > 0 ? written : 0;
		len -= written > 0 ? written : 0;
	}

	return 0;
}

static int copy_output(struct attached *attached, int i)
{
	char data[CHUNK_SIZE];

	ssize_t len = read(attached->container[i], data, sizeof(data));
	if (len < 0) {
		return errno == EINTR ? CONTINUE : -1;
	}

	if (len == 0) {
		close_end(&attached->container[i]);
		return CONTINUE;
	}

	return write_all(attached, attached->user[i], data, len) ? -1 : CONTINUE;
}

/* The user has typed Ctrl-C. If this fails, the container has already ended. */
static void interrupt(const struct attached *attached)
{
	struct ocre_ipc_message answer = {0};
	struct ocre_ipc_message request = {.request = OCRE_IPC_KILL};

	ocre_ipc_add(&request, "id", attached->id);

	if (!request.failed) {
		call_container(attached->local, &request, NULL, -1, &answer);
	}

	ocre_ipc_clear(&answer);
	ocre_ipc_clear(&request);
}

static int copy_input(struct attached *attached, bool *open)
{
	size_t len;
	char typed[CHUNK_SIZE];
	char data[CHUNK_SIZE + OCRE_DETACH_KEYS_MAX];
	const char *ctrl_c = NULL;
	bool left = false;

	ssize_t count = read(attached->user[0], typed, sizeof(typed));
	if (count < 0) {
		return errno == EINTR || errno == EAGAIN ? CONTINUE : -1;
	}

	if (count == 0) {
		/* We can still show the output */

		*open = false;
		close_end(&attached->container[0]);
		return CONTINUE;
	}

	if (attached->terminal) {
		left = ocre_util_detach_keys_match(&attached->keys, typed, count, data, &len);
		ctrl_c = len ? memchr(data, CTRL_C, len) : NULL;
		len = ctrl_c ? (size_t)(ctrl_c - data) : len;
	} else {
		memcpy(data, typed, count);
		len = count;
	}

	if (attached->has_input && attached->container[0] >= 0 &&
	    write_all(attached, attached->container[0], data, len)) {
		close_end(&attached->container[0]);
	}

	if (ctrl_c) {
		interrupt(attached);
	}

	return left ? 1 : CONTINUE;
}

/* Copy everything between the user and the container. Returns 0 if the container closed its output, 1 if the user typed
 * the keys to leave, and negative on failure.
 */
static int copy(struct attached *attached)
{
	bool input_open = attached->terminal || attached->has_input;

	while (!signal_arrived && (attached->container[1] >= 0 || attached->container[2] >= 0)) {
		struct pollfd pfds[] = {
			{.fd = input_open ? attached->user[0] : -1, .events = POLLIN},
			{.fd = attached->container[1], .events = POLLIN},
			{.fd = attached->container[2], .events = POLLIN},
		};

		int rc = wait_for(attached, pfds, OCRE_IPC_STDIO_COUNT);
		if (rc < 0) {
			return -1;
		}

		if (!rc) {
			continue;
		}

		rc = CONTINUE;

		for (int i = 1; i < OCRE_IPC_STDIO_COUNT && rc == CONTINUE; i++) {
			if (pfds[i].revents) {
				rc = copy_output(attached, i);
			}
		}

		if (rc == CONTINUE && pfds[0].revents) {
			rc = copy_input(attached, &input_open);
		}

		if (rc != CONTINUE) {
			return rc;
		}
	}

	return signal_arrived ? -1 : 0;
}

/* The same, but it fails if the user wants to end the command with a signal */
static int copy_until_signal(struct attached *attached)
{
	static const int signals[] = {SIGTERM, SIGHUP, SIGINT};
	struct sigaction old_actions[sizeof(signals) / sizeof(signals[0])];
	const struct sigaction action = {.sa_handler = handle_signal};

	if (!attached->wait_mask) {
		return copy(attached);
	}

	/* The client has blocked them, so nothing is lost before this */

	signal_arrived = 0;

	for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
		sigaction(signals[i], &action, &old_actions[i]);
	}

	const int rc = copy(attached);

	for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
		sigaction(signals[i], &old_actions[i], NULL);
	}

	return rc;
}

/* The supervisor must never wait for the user. So it gets pipes, and this copies the data between them and the files of
 * the user, until the container ends or the user leaves.
 */
static enum ocre_ipc_error attach(const struct local *local, const struct ocre_ipc_message *request, const int *fds,
				  int client, const sigset_t *wait_mask, struct ocre_ipc_message *answer)
{
	pthread_t thread = 0;
	int theirs[] = {-1, -1, -1};
	enum ocre_ipc_error ret = OCRE_IPC_ERROR_FAILED;
	const char *keys = ocre_ipc_get(request, "keys");
	struct ocre_ipc_message accepted = {0};
	struct attached attached = {
		.local = local,
		.id = ocre_ipc_get(request, "id"),
		.user = fds,
		.container = {-1, -1, -1},
		.wait_mask = wait_mask,
		.terminal = ocre_ipc_get(request, "terminal"),
	};

	if (ocre_util_detach_keys_parse(&attached.keys, keys)) {
		fprintf(stderr, "Invalid keys '%s'. They are for example 'ctrl-x,d'\n", keys);
		return ret;
	}

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		int ends[2];

		if (pipe2(ends, O_CLOEXEC)) {
			perror("pipe2");
			goto finish;
		}

		/* The first one is the end to read from */

		attached.container[i] = ends[i == 0 ? 1 : 0];
		theirs[i] = ends[i == 0 ? 0 : 1];
	}

	if (start_watching(client, &thread)) {
		goto finish;
	}

	ret = call_container(local, request, theirs, client, &accepted);
	attached.has_input = ocre_ipc_get(&accepted, "input");
	ocre_ipc_clear(&accepted);

	/* The supervisor has its own copies. Without this, we would never know that it closed them. */

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		close_end(&theirs[i]);
	}

	if (!ret) {
		const int rc = copy_until_signal(&attached);

		ret = rc < 0 ? OCRE_IPC_ERROR_FAILED : OCRE_IPC_OK;
		ocre_ipc_add(answer, "left", rc > 0 ? "1" : NULL);
	}

	stop_watching(client, thread);

finish:
	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		close_end(&theirs[i]);
		close_end(&attached.container[i]);
	}

	return ret;
}

void ocre_local_call(struct local *local, const struct ocre_ipc_message *request, const int *fds, int client,
		     const sigset_t *wait_mask, struct ocre_ipc_message *answer)
{
	const char *id = ocre_ipc_get(request, "id");
	const char *name = ocre_ipc_get(request, "name");

	*answer = (struct ocre_ipc_message){0};

	switch (request->request) {
		case OCRE_IPC_INFO:
			ocre_ipc_add(answer, "version", ocre_build_configuration.version);
			ocre_ipc_add(answer, "workdir", local->workdir);
			break;
		case OCRE_IPC_CREATE:
			answer->error = create(local, request, answer);
			break;
		case OCRE_IPC_REMOVE_VOLUME:
		case OCRE_IPC_REMOVE_IMAGE:
			answer->error = remove_unused(local, request->request == OCRE_IPC_REMOVE_IMAGE, name);
			break;
		case OCRE_IPC_IMAGES:
			if (ocre_image_list(local->workdir, name, add_image, answer)) {
				answer->error = name ? OCRE_IPC_ERROR_NOT_FOUND : OCRE_IPC_ERROR_FAILED;
			}
			break;
		case OCRE_IPC_VOLUMES:
			if (ocre_volume_list(local->workdir, add_volume, answer)) {
				answer->error = OCRE_IPC_ERROR_FAILED;
			}
			break;
		case OCRE_IPC_PULL:
			answer->error = pull(local, request, fds, client);
			break;
		case OCRE_IPC_ATTACH:
			answer->error = attach(local, request, fds, client, wait_mask, answer);
			break;
		case OCRE_IPC_LOGS:
			answer->error = print_logs(local, request, fds, client);
			break;
		case OCRE_IPC_CONTAINERS:
			answer->error = id ? describe(local, id, client, answer) : list(local, client, answer);
			break;
		default:
			answer->error = call_container(local, request, fds, client, answer);
			break;
	}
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
	char **ids = get_ids(local);

	for (char **id = ids; id && *id; id++) {
		if (shut_down(local, *id, force)) {
			running++;
		}
	}

	ocre_util_string_array_free(ids);

	return running;
}
