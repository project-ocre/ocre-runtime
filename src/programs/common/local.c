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
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/ipc/transport.h>
#include <ocre/platform/local.h>
#include <ocre/platform/config.h>
#include <ocre/platform/lock.h>
#include <ocre/platform/log.h>

#include "../../ocre/container_directory.h"
#include "../../ocre/container_store.h"
#include "../../ocre/container.h"
#include "../../ocre/container_image.h"
#include "../../ocre/image.h"
#include "../../ocre/image_download.h"
#include "../../ocre/image_pull.h"
#include "../../ocre/registry/login.h"
#include "../../ocre/oci/keys.h"
#include "../../ocre/oci/load.h"
#include "../../ocre/oci/store.h"
#include "../../ocre/ocre.h"
#include "../../ocre/restart.h"
#include "../../ocre/util/config_directory.h"
#include "../../ocre/util/detach_keys.h"
#include "../../ocre/util/directory.h"
#include "../../ocre/util/names.h"
#include "../../ocre/util/string_array.h"
#include "../../ocre/util/unique_random_id.h"
#include "../../ocre/volume.h"
#include "../../vfs/vfs_container.h"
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

struct ending {
	char *id;
	pid_t pid;		       /* Zero if it is not visible here */
	unsigned long long start_time; /* Another process can get the same ID later */
};

struct local {
	char *workdir;
	char *containers_dir;
	char *images_dir;
	char *layers_dir;
	int lock;

	/* The helpers of the daemon see this too: after ocre_local_shut_down(), none of them starts a container */
	volatile bool *stopping;

	/* The supervisors that were told to end */
	struct ending *ending;
	size_t ending_count;
};

struct local *ocre_local_open(const char *workdir, bool shared, struct ocre_error *error)
{
	if (!workdir) {
		workdir = CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY;
	}

	struct local *local = calloc(1, sizeof(struct local));
	if (!local) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return NULL;
	}

	local->lock = -1;
	/* cppcheck-suppress invalidFunctionArg ; with MAP_ANONYMOUS, there is no file */
	local->stopping = mmap(NULL, sizeof(bool), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);

	if (local->stopping == MAP_FAILED) {
		local->stopping = NULL;
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		goto error;
	}

	/* The most common problem is that it belongs to another user, so tell this clearly */

	if (faccessat(AT_FDCWD, workdir, R_OK | W_OK | X_OK, AT_EACCESS) && errno != ENOENT) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to use working directory '%s': %s", workdir,
			       strerror(errno));
		goto error;
	}

	if (ocre_populate_context_workdir(workdir, error)) {
		goto error;
	}

	local->workdir = realpath(workdir, NULL);
	if (!local->workdir) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to get the path of '%s': %s", workdir,
			       strerror(errno));
		goto error;
	}

	local->containers_dir = ocre_store_path(local->workdir, "containers");
	local->images_dir = ocre_store_path(local->workdir, "images");
	local->layers_dir = ocre_store_path(local->workdir, "images/layers");
	if (!local->containers_dir || !local->images_dir || !local->layers_dir) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		goto error;
	}

	/* This one is also the lock for who changes the images */

	if (ocre_util_create_directory(local->layers_dir, error)) {
		goto error;
	}

	local->lock = ocre_platform_lock_directory(local->workdir, shared);
	if (local->lock < 0) {
		if (errno == EBUSY) {
			ocre_error_set(error, OCRE_ERROR_IN_USE,
				       "Working directory '%s' is in use by a daemon or by another program", workdir);
		} else {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to lock working directory '%s': %s", workdir,
				       strerror(errno));
		}

		goto error;
	}

	if (!shared) {
		/* If this fails, the containers can still be used */

		ocre_delete_container_workdirs(local->workdir);
		ocre_oci_keys_warn(ocre_util_get_config_directory(local->workdir));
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

	if (local->stopping) {
		munmap((void *)local->stopping, sizeof(bool));
	}

	while (local->ending_count) {
		free(local->ending[--local->ending_count].id);
	}

	free(local->ending);
	free(local->containers_dir);
	free(local->images_dir);
	free(local->layers_dir);
	free(local->workdir);
	free(local);
}

/* Create the directory of a container. This claims the ID, so it is the only thing that must be atomic. */
static char *create_directory(const struct local *local, const char *id, char random_id[OCRE_RANDOM_ID_SIZE],
			      struct ocre_error *error)
{
	for (int i = 0; i < OCRE_RANDOM_ID_TRIES; i++) {
		if (!id && ocre_util_generate_random_id(random_id)) {
			break;
		}

		char *path = ocre_store_path(local->containers_dir, id ? id : random_id);
		if (!path) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
			return NULL;
		}

		if (!mkdir(path, 0700)) {
			return path;
		}

		if (id || errno != EEXIST) {
			struct store_entry entry;
			const int saved_errno = errno;

			if (saved_errno != EEXIST) {
				fprintf(stderr, "Failed to create '%s': %s\n", path, strerror(saved_errno));
				ocre_error_set(error, OCRE_ERROR_FAILED,
					       "Failed to create the directory of the container: %s",
					       strerror(saved_errno));
			} else if (!ocre_store_open(local->containers_dir, id, &entry) || errno != ENOENT) {
				ocre_error_set(error, OCRE_ERROR_EXISTS, "Container with ID '%s' already exists", id);
				ocre_store_close(&entry);
			} else {
				ocre_error_set(error, OCRE_ERROR_EXISTS,
					       "'%s' already exists, but it is not a container. Remove it first", path);
			}

			free(path);
			return NULL;
		}

		free(path);
	}

	fprintf(stderr, "Failed to generate random container ID\n");
	ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to generate a random container ID");

	return NULL;
}

/* The lock is released when the file descriptor is closed, or when the process ends. If somebody else has it and the
 * operation has LOCK_NB, this returns -1 without an error.
 */
static int lock_directory(const char *path, int operation, struct ocre_error *error)
{
	int fd = path ? open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC) : -1;

	while (fd >= 0 && flock(fd, operation)) {
		const int saved_errno = errno;

		if (saved_errno != EINTR) {
			close(fd);
			fd = -1;
			errno = saved_errno;
		}
	}

	if (fd < 0 && !(operation & LOCK_NB && errno == EWOULDBLOCK)) {
		const int saved_errno = path ? errno : ENOMEM;

		fprintf(stderr, "Failed to lock '%s': %s\n", path ? path : "", strerror(saved_errno));
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to lock the working directory: %s",
			       strerror(saved_errno));
	}

	return fd;
}

/* An image or a volume must not be removed while a container that uses it is created, because it is not in the list of
 * containers yet. So shared is for who creates one, except if the others must not have the same devices.
 */
static int lock_containers(const struct local *local, bool shared, struct ocre_error *error)
{
	return lock_directory(local->containers_dir, shared ? LOCK_SH : LOCK_EX, error);
}

static int save(const char *dir, const struct ocre_container_config *config, struct ocre_error *error)
{
	struct timespec times[2];

	int rc = ocre_container_store_write_config(dir, config);
	const int saved_errno = errno;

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
			strerror(saved_errno));
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to save the container: %s", strerror(saved_errno));
	}

	return rc;
}

static char **get_ids(const struct local *local, struct ocre_error *error);
static void set_open_error(struct ocre_error *error, const char *id);

/* Remove what is left from the processes that were ended while they created or removed a container. This is not
 * possible while another one creates a container, and then the next command does it.
 */
static void clean_containers(const struct local *local)
{
	const int lock = lock_directory(local->containers_dir, LOCK_EX | LOCK_NB, NULL);

	if (lock >= 0) {
		/* If this fails, everything can still be used */

		ocre_delete_container_workdirs(local->workdir);
		ocre_volume_clean(local->workdir);
		close(lock);
	}
}

/* The next functions return zero on success. After a failure, the reason is in the error. */

/* Some devices, such as a pin, belong to one container until it is removed. While it runs, the kernel can prevent that
 * another one takes them. For the rest of the time, there are only the settings.
 */
static int check_devices(const struct local *local, const struct ocre_container_config *config,
			 struct ocre_error *error)
{
	int rc = 0;

	char **ids = get_ids(local, error);
	if (!ids) {
		return -1;
	}

	for (char **id = ids; !rc && *id; id++) {
		struct store_entry entry;
		struct ocre_container_config other;

		if (ocre_store_open(local->containers_dir, *id, &entry)) {
			/* It is fine if it was removed in the meantime. Otherwise, nobody knows what it has. */

			if (errno != ENOENT) {
				set_open_error(error, *id);
				rc = -1;
			}

			continue;
		}

		/* If the settings cannot be read, it cannot start either */

		if (!ocre_store_read_config(&entry, &other) && other.devices) {
			rc = ocre_vfs_conflict((const char *const *)config->devices, (const char *const *)other.devices,
					       error);
		}

		ocre_container_config_clear(&other);
		ocre_store_close(&entry);
	}

	ocre_util_string_array_free(ids);

	if (rc == -ENOMEM) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
	}

	return rc;
}

/* What the image adds becomes a setting of the container, as if the user had given it */
static int add_devices(struct ocre_container_config *config, const struct ocre_container_additions *additions,
		       struct ocre_error *error)
{
	for (char *const *device = additions->devices; device && *device; device++) {
		if (ocre_util_string_array_append(&config->devices, *device)) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
			return -1;
		}
	}

	return 0;
}

/* Tell if one of the mounts is a volume, and not a path */
static bool has_volume(char *const *mounts)
{
	while (mounts && *mounts && **mounts == '/') {
		mounts++;
	}

	return mounts && *mounts;
}

/* This also completes the settings */
static int create_container(const struct local *local, const char *chosen_id, struct ocre_container_config *config,
			    struct ocre_ipc_message *answer, struct ocre_error *error)
{
	int ret = -1;
	struct ocre_container_additions additions = {0};
	char random_id[OCRE_RANDOM_ID_SIZE];
	const char *id = chosen_id ? chosen_id : random_id;
	struct restart restart;

	if (ocre_util_check_container_id(chosen_id, error)) {
		return -1;
	}

	if (ocre_restart_parse(config->restart, &restart)) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "Invalid restart policy '%s'. Valid are no, on-failure[:MAX_RETRIES], always and "
			       "unless-stopped",
			       config->restart);
		return -1;
	}

	if (restart.policy != RESTART_NO && (!config->detached || config->auto_remove)) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "Only a detached container that is not automatically removed can have a restart policy");
		return -1;
	}

	clean_containers(local);

	/* If two of them were created at the same time, none of them would find the settings of the other one. And an
	 * empty volume could get the files of both images.
	 */

	const bool has_exclusive = ocre_vfs_conflict((const char *const *)config->devices, NULL, NULL);

	int lock = lock_containers(local, !has_exclusive && !has_volume(config->mounts), error);
	if (lock < 0) {
		return -1;
	}

	/* From now on, the container has this image, also if somebody else gives its name to another one. The lock
	 * keeps it here. What a client says about this does not count.
	 */

	free(config->image_digest);
	config->image_digest = ocre_container_image_find(local->workdir, config->image, error);
	if (!config->image_digest) {
		goto finish;
	}

	/* Before the check, which already mounts the devices, and so changes the level of an output */

	if (has_exclusive && check_devices(local, config, error)) {
		goto finish;
	}

	char *dir = create_directory(local, chosen_id, random_id, error);
	if (!dir) {
		goto finish;
	}

	if (!ocre_process_check(local->workdir, id, config, &additions, error) &&
	    !add_devices(config, &additions, error) && !save(dir, config, error)) {
		ocre_ipc_add(answer, "id", id);

		for (char **text = additions.warnings; text && *text; text++) {
			ocre_ipc_add(answer, "warning", *text);
		}

		ret = 0;
	} else if (ocre_container_directory_remove(dir)) {
		fprintf(stderr, "Failed to remove '%s'\n", dir);
	}

	free(dir);

finish:
	ocre_container_additions_clear(&additions);
	close(lock);

	return ret;
}

static int create(const struct local *local, const struct ocre_ipc_message *request, struct ocre_ipc_message *answer,
		  struct ocre_error *error)
{
	struct ocre_container_config config;
	int ret = -1;

	/* The fields are the ones of the file with the settings, and the ID, which is ignored there */

	if (ocre_container_config_decode(request->fields, request->size, &config)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to read the settings of the container: %s",
			       strerror(errno));
	} else {
		ret = create_container(local, ocre_ipc_get(request, "id"), &config, answer, error);
	}

	ocre_container_config_clear(&config);

	return ret;
}

static int connect_supervisor(const struct store_entry *entry)
{
	char control[64];

	/* The path of a socket is limited to 107 characters, so do not use the one of the working directory */

	snprintf(control, sizeof(control), "/proc/self/fd/%d/" STORE_CONTROL_FILE, entry->dir);

	return ocre_platform_local_connect(control);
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
		removed = ocre_store_remove(local->containers_dir, id, NULL) >= 0;
	}

	ocre_container_config_clear(&config);

	return removed;
}

/* The error after ocre_store_open(), which sets errno */
static void set_open_error(struct ocre_error *error, const char *id)
{
	const int saved_errno = errno;

	if (saved_errno == ENOENT) {
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "Container '%s' does not exist", id);
	} else {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to open container '%s': %s", id,
			       strerror(saved_errno));
	}
}

/* Either connect to the supervisor of a container, or make sure that there is none, by getting the lock */
static int find(const struct local *local, enum ocre_ipc_request request, const char *id, bool keep_abandoned,
		struct store_entry *entry, int *s, struct ocre_error *error)
{
	const bool exclusive = request == OCRE_IPC_START || request == OCRE_IPC_REMOVE;

	for (int i = 0; i < RETRY_COUNT; i++) {
		*s = -1;

		if (ocre_store_open(local->containers_dir, id, entry)) {
			set_open_error(error, id);
			return -1;
		}

		if (!ocre_store_lock(entry, exclusive)) {
			if (!keep_abandoned && remove_abandoned(local, id, entry)) {
				ocre_store_close(entry);
				ocre_error_set(error, OCRE_ERROR_NOT_FOUND, "Container '%s' does not exist", id);
				return -1;
			}

			return 0;
		}

		*s = connect_supervisor(entry);
		if (*s >= 0) {
			return 0;
		}

		/* It is starting or ending, or somebody else is reading the files */

		ocre_store_close(entry);
		usleep(RETRY_INTERVAL_US);
	}

	fprintf(stderr, "The supervisor of container '%s' does not answer\n", id);
	ocre_error_set(error, OCRE_ERROR_FAILED, "The supervisor of container '%s' does not answer", id);

	return -1;
}

/* Get the IDs of the containers, from the oldest to the newest. Returns NULL on failure. */
static char **get_ids(const struct local *local, struct ocre_error *error)
{
	char **ids;
	int count = 0;

	int total = ocre_container_store_list(local->containers_dir, &ids);
	if (total < 0) {
		const int saved_errno = errno;

		fprintf(stderr, "Failed to open '%s': %s\n", local->containers_dir, strerror(saved_errno));
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to list the containers: %s", strerror(saved_errno));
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

/* Go through the settings of the containers. Returns what the function returned, and -1 on error. If it is not 0, this
 * is the end, and id is a copy of the ID.
 */
static int find_user(const struct local *local,
		     bool (*uses)(const struct ocre_container_config *config, const char *what), const char *what,
		     char **id, struct ocre_error *error)
{
	int ret = 0;

	char **ids = get_ids(local, error);
	if (!ids) {
		return -1;
	}

	for (size_t i = 0; !ret && ids[i]; i++) {
		struct store_entry entry;
		struct ocre_container_config config;

		if (ocre_store_open(local->containers_dir, ids[i], &entry)) {
			if (errno != ENOENT) {
				/* Nobody knows what it uses */

				set_open_error(error, ids[i]);
				ret = -1;
			}

			/* Otherwise, it was removed in the meantime */

			continue;
		}

		if (ocre_store_read_config(&entry, &config)) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to read the settings of container '%s'",
				       ids[i]);
			ret = -1;
		} else if (uses(&config, what)) {
			*id = strdup(ids[i]);
			ret = *id ? 1 : -1;
		}

		ocre_container_config_clear(&config);
		ocre_store_close(&entry);
	}

	ocre_util_string_array_free(ids);

	return ret;
}

static bool uses_volume(const struct ocre_container_config *config, const char *name)
{
	return ocre_volume_is_in_mounts(config->mounts, name);
}

static bool uses_image(const struct ocre_container_config *config, const char *digest)
{
	return config->image_digest && !strcmp(config->image_digest, digest);
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int find_image_user(void *arg, const char *digest, char **id, struct ocre_error *error)
{
	return find_user(arg, uses_image, digest, id, error);
}

/* Remove a volume, but only if no container uses it */
static int remove_volume(const struct local *local, const char *name, struct ocre_error *error)
{
	char *id = NULL;

	int lock = lock_containers(local, false, error);
	if (lock < 0) {
		return -1;
	}

	int rc = find_user(local, uses_volume, name, &id, error);
	if (rc > 0) {
		ocre_error_set(error, OCRE_ERROR_IN_USE, "Volume '%s' is used by container '%s'", name, id);
	} else if (!rc) {
		rc = ocre_volume_remove(local->workdir, name, error);
	}

	free(id);
	close(lock);

	return rc;
}

/* Only one process at a time can change the images, or the logins for the registries */
static int lock_images(const struct local *local, struct ocre_error *error)
{
	return lock_directory(local->layers_dir, LOCK_EX, error);
}

/* Remove what is left from the processes that did not end by themselves while they loaded an image. All the others have
 * the working directory locked. This keeps the lock for one that loads, and then returns it. The lock of the program
 * for the working directory is a file in it, and not the directory.
 */
static int clean_images(const struct local *local, bool keep, struct ocre_error *error)
{
	int lock = lock_directory(local->workdir, LOCK_EX | LOCK_NB, NULL);

	if (lock >= 0) {
		int images = lock_images(local, error);

		if (images >= 0) {
			/* If this fails, everything can still be used */

			(void)ocre_oci_store_clean(local->images_dir, true);
			close(images);
		}

		close(lock);
	}

	clean_containers(local);

	return keep ? lock_directory(local->workdir, LOCK_SH, error) : 0;
}

/* The locks to remove images. No container can be created until then. Returns 1 if somebody saves images. */
static int lock_to_remove(const struct local *local, int locks[3], struct ocre_error *error)
{
	locks[0] = lock_images(local, error);
	locks[1] = locks[0] < 0 ? -1 : lock_directory(local->images_dir, LOCK_EX | LOCK_NB, error);

	if (locks[0] >= 0 && locks[1] < 0 && errno == EWOULDBLOCK) {
		ocre_error_set(error, OCRE_ERROR_IN_USE, OCRE_IMAGES_ARE_SAVED);
		return 1;
	}

	locks[2] = locks[1] < 0 ? -1 : lock_containers(local, false, error);

	return locks[2] < 0 ? -1 : 0;
}

static void unlock_all(const int locks[3])
{
	for (int i = 0; i < 3; i++) {
		if (locks[i] >= 0) {
			close(locks[i]);
		}
	}
}

static int remove_image(struct local *local, const char *name, struct ocre_error *error)
{
	int locks[3] = {-1, -1, -1};
	const struct ocre_image_users users = {.find = find_image_user, .arg = local};
	int rc = lock_to_remove(local, locks, error);

	if (!rc) {
		rc = ocre_image_remove(local->workdir, name, &users, error);
	}

	unlock_all(locks);

	return rc;
}

static int prune_images(struct local *local, const struct ocre_ipc_message *request, struct ocre_ipc_message *answer,
			struct ocre_error *error)
{
	int locks[3] = {-1, -1, -1};
	const bool dry_run = ocre_ipc_get(request, "dry_run");
	const struct ocre_image_users users = {.find = find_image_user, .arg = local};

	if (!dry_run) {
		clean_images(local, false, error);
	}

	int rc = lock_to_remove(local, locks, error);

	if (!rc) {
		rc = ocre_image_prune(local->workdir, ocre_ipc_get(request, "all"), dry_run, &users,
				      ocre_answer_add_image, answer, error);
	}

	unlock_all(locks);

	return rc;
}

static int tag_image(const struct local *local, const struct ocre_ipc_message *request, struct ocre_error *error)
{
	int lock = lock_images(local, error);
	if (lock < 0) {
		return -1;
	}

	const int rc =
		ocre_image_tag(local->workdir, ocre_ipc_get(request, "name"), ocre_ipc_get(request, "new_name"), error);

	close(lock);

	return rc;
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

static int start_cancelling(const int *fds, int client, struct ocre_error *error)
{
	pthread_t thread;
	static int files[2];

	/* This process is only for this request, so the thread ends together with it. Also give up if the daemon ends.
	 */

	prctl(PR_SET_PDEATHSIG, SIGTERM);

	files[0] = client;
	files[1] = fds[STDERR_FILENO];

	if (pthread_create(&thread, NULL, cancel_download, files)) {
		fprintf(stderr, "Failed to create a thread\n");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to create a thread");
		return -1;
	}

	pthread_detach(thread);

	return 0;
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
static int start_watching(int client, pthread_t *thread, struct ocre_error *error)
{
	if (client >= 0 && pthread_create(thread, NULL, end_process, (void *)(intptr_t)client)) {
		fprintf(stderr, "Failed to create a thread\n");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to create a thread");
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

/* Read the file, which can come from the user or from a server. If the user leaves, this process ends. */
static struct ocre_oci_load *read_images(const struct local *local, const struct ocre_ipc_message *request,
					 const struct ocre_image_options *options, const int *fds, int client,
					 struct ocre_error *error)
{
	pthread_t thread = 0;
	const char *url = ocre_ipc_get(request, "url");
	const char *name = ocre_ipc_get(request, "name");

	if (url) {
		return client >= 0 && start_cancelling(fds, client, error)
			       ? NULL
			       : ocre_image_download(local->workdir, name, options, url, fds[STDERR_FILENO], error);
	}

	struct ocre_oci_load *load = ocre_image_load(local->workdir, name, options, NULL, error);

	if (!load) {
		return NULL;
	}

	int rc = start_watching(client, &thread, error);

	if (!rc) {
		rc = ocre_image_load_read(load, fds[STDIN_FILENO], error);
		stop_watching(client, thread);
	}

	if (rc) {
		ocre_oci_load_destroy(load);
		return NULL;
	}

	return load;
}

static int load_images(const struct local *local, const struct ocre_ipc_message *request, const int *fds, int client,
		       struct ocre_ipc_message *answer, struct ocre_error *error)
{
	int ret = -1;
	const struct ocre_image_options options = {
		.platform = ocre_ipc_get(request, "platform"),
		.loaded = ocre_answer_add_loaded,
		.warning = ocre_answer_add_warning,
		.arg = answer,
	};

	int lock = clean_images(local, true, error);
	if (lock < 0) {
		return -1;
	}

	struct ocre_oci_load *load = read_images(local, request, &options, fds, client, error);

	if (load) {
		int images = lock_images(local, error);

		if (images >= 0) {
			ret = ocre_oci_load_finish(load, error);
			close(images);
		}
	}

	ocre_oci_load_destroy(load);
	close(lock);

	return ret;
}

static int pull_image(const struct local *local, const struct ocre_ipc_message *request, const int *fds, int client,
		      struct ocre_ipc_message *answer, struct ocre_error *error)
{
	int ret = -1;
	const struct ocre_image_options options = {
		.platform = ocre_ipc_get(request, "platform"),
		.plain_http = ocre_ipc_get(request, "plain_http"),
		.loaded = ocre_answer_add_loaded,
		.warning = ocre_answer_add_warning,
		.arg = answer,
	};

	if (ocre_ipc_get(request, "if_registry")) {
		const int possible = ocre_image_pull_is_possible(local->workdir, ocre_ipc_get(request, "name"), error);

		if (possible <= 0) {
			return possible;
		}
	}

	int lock = clean_images(local, true, error);
	if (lock < 0) {
		return -1;
	}

	struct ocre_image_pull *pull = client >= 0 && start_cancelling(fds, client, error)
					       ? NULL
					       : ocre_image_pull_start(local->workdir, ocre_ipc_get(request, "name"),
								       fds[STDERR_FILENO], &options, error);

	if (pull) {
		int images = lock_images(local, error);

		if (images >= 0) {
			ret = ocre_oci_load_finish(ocre_image_pull_get_load(pull), error);
			close(images);
		}
	}

	ocre_image_pull_end(pull);
	close(lock);

	return ret;
}

static int log_in(const struct local *local, const struct ocre_ipc_message *request, struct ocre_error *error)
{
	char *login = NULL;
	const char *user = ocre_ipc_get(request, "user");

	if (user && !(login = ocre_registry_login_encode(user, ocre_ipc_get(request, "password")))) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	int ret = -1;
	const char *registry = ocre_ipc_get(request, "registry");

	/* The answer of the registry can take a while, so nobody waits for it */

	if (!ocre_image_check_login(local->workdir, registry, login, error)) {
		const int lock = lock_images(local, error);

		if (lock >= 0) {
			ret = ocre_registry_login_save(local->workdir, registry, login, error);
			close(lock);
		}
	}

	free(login);

	return ret;
}

/* Whoever reads the file can be very slow, or stop. So the others only cannot remove the images until then. */
static int save_images(const struct local *local, const struct ocre_ipc_message *request, const int *fds, int client,
		       struct ocre_error *error)
{
	int ret = -1;
	pthread_t thread = 0;
	const char **names = ocre_answer_get_list(request, "name");

	if (!names) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return -1;
	}

	int lock = lock_directory(local->images_dir, LOCK_SH, error);

	if (lock >= 0 && !start_watching(client, &thread, error)) {
		ret = ocre_image_save(local->workdir, names, fds[STDOUT_FILENO], error);
		stop_watching(client, thread);
	}

	if (lock >= 0) {
		close(lock);
	}

	free(names);

	return ret;
}

static int print_logs(const struct local *local, const struct ocre_ipc_message *request, const int *fds, int client,
		      struct ocre_error *error)
{
	pthread_t thread = 0;
	struct store_entry entry;
	const char *id = ocre_ipc_get(request, "id");

	if (ocre_store_open(local->containers_dir, id, &entry)) {
		set_open_error(error, id);
		return -1;
	}

	ocre_store_close(&entry);

	if (start_watching(client, &thread, error)) {
		return -1;
	}

	char *dir = ocre_store_path(local->containers_dir, id);

	const int rc = dir ? ocre_output_print(dir, ocre_ipc_get(request, "follow"), fds[1], fds[2]) : -1;

	free(dir);
	stop_watching(client, thread);

	if (rc) {
		/* The details are in our messages */

		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to copy the log of container '%s'", id);
	}

	return rc;
}

/* Start the supervisor of a container, and wait until it is ready. This closes the container.
 *
 * Returns the socket to send a request to it, or negative on failure.
 */
static int start_supervisor(const struct local *local, const char *id, struct store_entry *entry, bool boot,
			    struct ocre_error *error)
{
	int pair[2];
	char ready;
	ssize_t len = -1;

	/* We have the lock of the container, so whoever looks for it after this finds it running */

	if (*local->stopping) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Container '%s' cannot start, because the daemon is stopping",
			       id);
		ocre_store_close(entry);
		return -1;
	}

	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair)) {
		perror("socketpair");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to start the supervisor of container '%s'", id);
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
		fprintf(stderr, "Failed to start the supervisor of container '%s'\n", id);
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to start the supervisor of container '%s'", id);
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

	clean_containers(local);

	char **ids = get_ids(local, NULL);
	if (!ids) {
		return -1;
	}

	for (char **id = ids; *id; id++) {
		int s;
		struct store_entry entry;
		struct ocre_error error = {0};

		if (find(local, OCRE_IPC_START, *id, false, &entry, &s, &error)) {
			/* It is fine if somebody has removed it in the meantime */

			if (error.code != OCRE_ERROR_NOT_FOUND) {
				fprintf(stderr, "%s\n", error.text);
				ret = -1;
			}

			ocre_error_clear(&error);
			continue;
		}

		if (s < 0 && should_boot(&entry)) {
			fprintf(stderr, "Starting container '%s'\n", *id);

			s = start_supervisor(local, *id, &entry, true, NULL);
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

/* With "--rm", a container is also removed if it could not start. There was no supervisor to do it. */
static void remove_not_started(const struct local *local, const char *id)
{
	struct store_entry entry;
	struct store_status status;
	struct ocre_container_config config;

	if (ocre_store_open(local->containers_dir, id, &entry)) {
		return;
	}

	if (!ocre_store_lock(&entry, true)) {
		if (!ocre_store_read_config(&entry, &config) && config.auto_remove &&
		    ocre_store_read_status(&entry, &status)) {
			ocre_store_remove(local->containers_dir, id, NULL);
		}

		ocre_container_config_clear(&config);
	}

	ocre_store_close(&entry);
}

/* Serve a request for a container that is not running */
static int serve(const struct local *local, const struct store_entry *entry, enum ocre_ipc_request request,
		 const char *id, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	struct store_status status = {0};
	struct ocre_container_config config;
	const bool started = !ocre_store_read_status(entry, &status);

	switch (request) {
		case OCRE_IPC_CONTAINERS:
			if (ocre_store_read_config(entry, &config)) {
				ocre_error_set(error, OCRE_ERROR_FAILED,
					       "Failed to read the settings of container '%s'", id);
			} else {
				ocre_answer_add_container(answer, id, config.image,
							  ocre_answer_get_status(started, status.stopped),
							  config.detached);
			}

			ocre_container_config_clear(&config);

			return answer->fields ? 0 : -1;
		case OCRE_IPC_REMOVE:
			return ocre_store_remove(local->containers_dir, id, error) ? -1 : 0;
		case OCRE_IPC_WAIT:
			if (!started) {
				ocre_error_set(error, OCRE_ERROR_NOT_RUNNING, "Container '%s' has not started", id);
				return -1;
			}

			/* Without a status, it did not end by itself */

			ocre_answer_add_exit_status(answer, status.exit_status == STORE_STATUS_UNKNOWN
								    ? OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL)
								    : status.exit_status);

			return 0;
		default:
			/* Nothing else is possible if it is not running */

			ocre_error_set(error, OCRE_ERROR_NOT_RUNNING, "Container '%s' is not %s", id,
				       request == OCRE_IPC_UNPAUSE ? "paused" : "running");
			return -1;
	}
}

/* Serve a request for one container. If its supervisor refuses it, the answer already has the reason, and not the
 * error.
 */
static int call_container(const struct local *local, const struct ocre_ipc_message *request, const int *fds, int client,
			  const sigset_t *mask, struct ocre_ipc_message *answer, struct ocre_error *error)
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
		if (find(local, request->request, id, tries > 0, &entry, &s, error)) {
			return -1;
		}

		if (s < 0 && start) {
			s = start_supervisor(local, id, &entry, false, error);
			if (s < 0) {
				remove_not_started(local, id);
				return -1;
			}

			/* This one is for us, so never start the container a second time */

			tries = 2;
		} else if (s < 0) {
			rc = serve(local, &entry, request->request, id, answer, error);
			ocre_store_close(&entry);
			return rc;
		}

		rc = ocre_ipc_exchange(s, request, fds, client, mask, answer, error);
		close(s);
		ocre_store_close(&entry);

		if (!rc) {
			return answer->error ? -1 : 0;
		}

		ocre_ipc_clear(answer);
	}

	if (rc > 0) {
		fprintf(stderr, "The connection to container '%s' was closed before the answer\n", id);
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The connection to container '%s' was closed before the answer", id);
	}

	return -1;
}

/* Add what there is to know about a container to the answer. If it is running, it tells it itself. */
static int describe(const struct local *local, const char *id, int client, struct ocre_ipc_message *answer,
		    struct ocre_error *error)
{
	static const char *const names[] = {"id", "image", "status", "detached"};
	struct ocre_error problem = {0};
	struct ocre_ipc_message info = {0};
	struct ocre_ipc_message request = {.request = OCRE_IPC_CONTAINERS};

	ocre_ipc_add(&request, "id", id);

	const int rc = request.failed ? -1 : call_container(local, &request, NULL, client, NULL, &info, &problem);
	const bool exists = problem.code != OCRE_ERROR_NOT_FOUND;

	for (size_t i = 0; !rc && i < sizeof(names) / sizeof(names[0]); i++) {
		ocre_ipc_add(answer, names[i], ocre_ipc_get(&info, names[i]));
	}

	answer->failed = answer->failed || info.failed;

	/* If there is something wrong with it, the user still has to see it, to remove it */

	if (!exists) {
		ocre_error_set(error, problem.code, "%s", problem.text);
	} else if (rc) {
		ocre_answer_add_container(answer, id, UNKNOWN_IMAGE, OCRE_CONTAINER_STATUS_ERROR, false);
	}

	ocre_error_clear(&problem);
	ocre_ipc_clear(&request);
	ocre_ipc_clear(&info);

	return exists ? 0 : -1;
}

static int list(const struct local *local, int client, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	char **ids = get_ids(local, error);
	if (!ids) {
		return -1;
	}

	for (char **id = ids; *id; id++) {
		/* It could have been removed in the meantime */

		describe(local, *id, client, answer, NULL);
	}

	ocre_util_string_array_free(ids);

	return 0;
}

#define CHUNK_SIZE     4096
#define PENDING_SIZE   (16 * CHUNK_SIZE)

/* While the container does not take the input, how long to wait before the rest is lost */
#define STUCK_AFTER_MS 1000

/* The terminal of the container has space for 4095 characters of a line, and forgets the others */
#define LINE_MAX_LEN   1024

/* In a terminal: end the program, end the input, and do not look for a special meaning in the next character */
#define CTRL_C	       0x03
#define CTRL_D	       0x04
#define CTRL_V	       0x16
#define DELETE	       0x7f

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
	bool input_open;

	/* What the container did not take yet */
	char pending[PENDING_SIZE];
	size_t pending_len;
	int64_t taken_ms; /* When it has taken something, or when the first one of these arrived */
	size_t line_len;  /* Since the terminal of the container has the last complete line. Only without a terminal. */
};

/* What to do after copying some data, besides leaving (1) and failing (-1) */
#define CONTINUE 2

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

/* The timeout is in milliseconds, or negative to wait forever. Returns 1 if there is something to do or the time is
 * over, 0 to try again, and negative if a signal has ended this.
 */
static int wait_for(const struct attached *attached, struct pollfd *pfds, nfds_t count, int64_t timeout)
{
	const struct timespec ts = {.tv_sec = timeout / 1000, .tv_nsec = timeout % 1000 * 1000000};

	if (ppoll(pfds, count, timeout < 0 ? NULL : &ts, attached->wait_mask) >= 0) {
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
	/* Who reads this can have stopped. The user must still be able to leave. */

	while (len) {
		sigset_t blocked;
		struct pollfd pfd = {.fd = fd, .events = POLLOUT};

		if (wait_for(attached, &pfd, 1, -1) < 0) {
			return -1;
		}

		/* A terminal can still block, if there is not enough space for all of it */

		pthread_sigmask(SIG_SETMASK, attached->wait_mask, &blocked);
		ssize_t written = signal_arrived ? 0 : write(fd, data, len);
		const int error = errno;
		pthread_sigmask(SIG_SETMASK, &blocked, NULL);

		if (signal_arrived || (written < 0 && error != EINTR && error != EAGAIN)) {
			errno = error;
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

	if (!write_all(attached, attached->user[i], data, len)) {
		return CONTINUE;
	}

	/* If nobody reads the output anymore, this is the same as if the user leaves */

	return !signal_arrived && errno == EPIPE ? 1 : -1;
}

/* The user has typed Ctrl-C. If this fails, the container has already ended. */
static void interrupt(const struct attached *attached)
{
	struct ocre_ipc_message answer = {0};
	struct ocre_ipc_message request = {.request = OCRE_IPC_KILL};

	ocre_ipc_add(&request, "id", attached->id);

	if (!request.failed) {
		call_container(attached->local, &request, NULL, -1, NULL, &answer, NULL);
	}

	ocre_ipc_clear(&answer);
	ocre_ipc_clear(&request);
}

/* The input of the container is a terminal, but this one does not come from a keyboard. So the characters must not do
 * anything there. A part of a long line is sent with Ctrl-D, which only ends the input at the start of a line.
 */
static size_t escape_input(struct attached *attached, const char *data, size_t len, char *out)
{
	const char *start = out;

	for (size_t i = 0; i < len; i++) {
		const unsigned char c = data[i];

		if ((c < ' ' && c != '\n' && c != '\t') || c == DELETE) {
			*out++ = CTRL_V;
		}

		*out++ = data[i];
		attached->line_len = c == '\n' ? 0 : attached->line_len + 1;

		if (attached->line_len == LINE_MAX_LEN) {
			*out++ = CTRL_D;
			attached->line_len = 0;
		}
	}

	return out - start;
}

/* If the user has typed or pasted more than what fits, how long the container still has time to take some of it before
 * the rest is lost. Zero if the time is over, and negative if there is enough space.
 */
static int64_t get_time_left(const struct attached *attached)
{
	if (sizeof(attached->pending) - attached->pending_len >= CHUNK_SIZE + OCRE_DETACH_KEYS_MAX) {
		return -1;
	}

	const int64_t left = attached->taken_ms + STUCK_AFTER_MS - ocre_now_ms();

	return left > 0 ? left : 0;
}

/* This never waits, because the user must still be able to leave, and there can be output in the meantime */
static void send_pending(struct attached *attached)
{
	const ssize_t written = write(attached->container[0], attached->pending, attached->pending_len);

	if (written > 0) {
		attached->pending_len -= written;
		attached->taken_ms = ocre_now_ms();
		memmove(attached->pending, attached->pending + written, attached->pending_len);
	} else if (errno != EAGAIN && errno != EINTR) {
		close_end(&attached->container[0]);
		attached->pending_len = 0;
	}
}

static int copy_input(struct attached *attached)
{
	size_t len;
	char typed[CHUNK_SIZE];

	/* Without a terminal, each character can need two more */

	char data[3 * CHUNK_SIZE];
	const char *ctrl_c = NULL;
	bool left = false;

	_Static_assert(sizeof(data) >= sizeof(typed) + OCRE_DETACH_KEYS_MAX, "The keys to leave do not fit");

	ssize_t count = read(attached->user[0], typed, sizeof(typed));
	if (count < 0) {
		return errno == EINTR || errno == EAGAIN ? CONTINUE : -1;
	}

	if (count == 0) {
		/* We can still show the output. The container also gets the last line if it has no end. */

		if (attached->line_len) {
			attached->pending[attached->pending_len++] = CTRL_D;
		}

		attached->input_open = false;
		return CONTINUE;
	}

	if (attached->terminal) {
		left = ocre_util_detach_keys_match(&attached->keys, typed, count, data, &len);
		ctrl_c = len ? memchr(data, CTRL_C, len) : NULL;
		len = ctrl_c ? (size_t)(ctrl_c - data) : len;
	} else {
		len = escape_input(attached, typed, count, data);
	}

	if (attached->has_input && attached->container[0] >= 0) {
		/* If the container does not read what is typed, the rest is lost, as in every terminal. Without a
		 * terminal, there is always enough space.
		 */

		const size_t space = sizeof(attached->pending) - attached->pending_len;

		if (!attached->pending_len) {
			attached->taken_ms = ocre_now_ms();
		}

		len = len < space ? len : space;
		memcpy(attached->pending + attached->pending_len, data, len);
		attached->pending_len += len;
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
	attached->input_open = attached->terminal || attached->has_input;

	while (!signal_arrived && (attached->container[1] >= 0 || attached->container[2] >= 0)) {
		/* Only if there is space. But if the container takes nothing, read the keys of a terminal anyway. */

		const bool pending = attached->pending_len > 0;
		const int64_t left = attached->input_open && attached->terminal ? get_time_left(attached) : -1;
		const bool reads = attached->input_open && (attached->terminal ? left <= 0 : !pending);
		struct pollfd pfds[] = {
			{.fd = reads ? attached->user[0] : -1, .events = POLLIN},
			{.fd = attached->container[1], .events = POLLIN},
			{.fd = attached->container[2], .events = POLLIN},
			{.fd = pending ? attached->container[0] : -1, .events = POLLOUT},
		};

		if (!pending && !attached->input_open) {
			close_end(&attached->container[0]);
		}

		int rc = wait_for(attached, pfds, sizeof(pfds) / sizeof(pfds[0]), reads ? -1 : left);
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
			rc = copy_input(attached);
		}

		if (rc == 1 && attached->pending_len) {
			/* What was typed just before the keys to leave is also for the container */

			send_pending(attached);
		}

		if (rc != CONTINUE) {
			return rc;
		}

		if (pfds[OCRE_IPC_STDIO_COUNT].revents) {
			send_pending(attached);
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
static int attach(const struct local *local, const struct ocre_ipc_message *request, const int *fds, int client,
		  const sigset_t *wait_mask, struct ocre_ipc_message *answer, struct ocre_error *error)
{
	pthread_t thread = 0;
	int theirs[] = {-1, -1, -1};
	int ret = -1;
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
		ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid keys '%s'. They are for example 'ctrl-x,d'", keys);
		return ret;
	}

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		int ends[2];

		if (pipe2(ends, O_CLOEXEC)) {
			perror("pipe2");
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to create a pipe");
			goto finish;
		}

		/* The first one is the end to read from */

		attached.container[i] = ends[i == 0 ? 1 : 0];
		theirs[i] = ends[i == 0 ? 0 : 1];
	}

	if (fcntl(attached.container[0], F_SETFL, O_WRONLY | O_NONBLOCK)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to prepare the input: %s", strerror(errno));
		goto finish;
	}

	if (start_watching(client, &thread, error)) {
		goto finish;
	}

	ret = call_container(local, request, theirs, client, NULL, &accepted, error);
	attached.has_input = ocre_ipc_get(&accepted, "input");

	if (accepted.error) {
		/* It has the reason */

		*answer = accepted;
	} else {
		ocre_ipc_clear(&accepted);
	}

	/* The supervisor has its own copies. Without this, we would never know that it closed them. */

	for (int i = 0; i < OCRE_IPC_STDIO_COUNT; i++) {
		close_end(&theirs[i]);
	}

	if (!ret) {
		const int rc = copy_until_signal(&attached);

		ret = rc < 0 ? -1 : 0;
		ocre_ipc_add(answer, "left", rc > 0 ? "1" : NULL);

		if (ret && signal_arrived) {
			/* The same as with the daemon */

			ocre_error_set(error, OCRE_ERROR_FAILED, "Interrupted by a signal");
		} else if (ret) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to copy the output of container '%s'",
				       attached.id);
		}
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
	int rc = 0;
	struct ocre_error error = {0};
	const char *id = ocre_ipc_get(request, "id");
	const char *name = ocre_ipc_get(request, "name");

	*answer = (struct ocre_ipc_message){0};

	switch (request->request) {
		case OCRE_IPC_INFO:
			ocre_ipc_add(answer, "version", ocre_build_configuration.version);
			ocre_ipc_add(answer, "workdir", local->workdir);
			break;
		case OCRE_IPC_CREATE:
			rc = create(local, request, answer, &error);
			break;
		case OCRE_IPC_REMOVE_VOLUME:
			rc = remove_volume(local, name, &error);
			break;
		case OCRE_IPC_REMOVE_IMAGE:
			rc = remove_image(local, name, &error);
			break;
		case OCRE_IPC_PRUNE_IMAGES:
			rc = prune_images(local, request, answer, &error);
			break;
		case OCRE_IPC_TAG_IMAGE:
			rc = tag_image(local, request, &error);
			break;
		case OCRE_IPC_INSPECT_IMAGE:
			rc = ocre_image_inspect(local->workdir, name, ocre_answer_add_image_field, answer, &error);
			break;
		case OCRE_IPC_IMAGES:
			rc = ocre_image_list(local->workdir, name, ocre_answer_add_image, answer, &error);
			break;
		case OCRE_IPC_VOLUMES:
			rc = ocre_volume_list(local->workdir, ocre_answer_add_volume, answer, &error);
			break;
		case OCRE_IPC_PULL:
			rc = pull_image(local, request, fds, client, answer, &error);
			break;
		case OCRE_IPC_LOGIN:
		case OCRE_IPC_LOGOUT:
			rc = log_in(local, request, &error);
			break;
		case OCRE_IPC_LOAD:
			rc = load_images(local, request, fds, client, answer, &error);
			break;
		case OCRE_IPC_SAVE:
			rc = save_images(local, request, fds, client, &error);
			break;
		case OCRE_IPC_ATTACH:
			rc = attach(local, request, fds, client, wait_mask, answer, &error);
			break;
		case OCRE_IPC_LOGS:
			rc = print_logs(local, request, fds, client, &error);
			break;
		case OCRE_IPC_CONTAINERS:
			rc = id ? describe(local, id, client, answer, &error) : list(local, client, answer, &error);
			break;
		default:
			rc = call_container(local, request, fds, client, wait_mask, answer, &error);
			break;
	}

	/* If the supervisor has refused it, its answer already has the reason */

	if (rc && !answer->error) {
		ocre_error_set(&error, OCRE_ERROR_FAILED, "The reason is not known");
		ocre_answer_set_error(answer, &error);
	}

	ocre_error_clear(&error);
}

/* Get the process of a supervisor. Returns zero if it is not visible here, for example if the daemon is in a container
 * of Docker and the supervisor is not. Returns negative if it does not accept connections. It can be suspended, and
 * then this must not wait for it.
 */
static pid_t get_supervisor(const struct store_entry *entry)
{
	pid_t pid = -1;
	struct ucred peer;
	socklen_t len = sizeof(peer);
	struct sockaddr_un address = {.sun_family = AF_UNIX};
	const int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);

	snprintf(address.sun_path, sizeof(address.sun_path), "/proc/self/fd/%d/" STORE_CONTROL_FILE, entry->dir);

	if (s >= 0 && !connect(s, (const struct sockaddr *)&address, sizeof(address))) {
		pid = !getsockopt(s, SOL_SOCKET, SO_PEERCRED, &peer, &len) && peer.pid > 0 ? peer.pid : 0;
	}

	if (s >= 0) {
		close(s);
	}

	return pid;
}

/* When a process was started, in a unit of the system. Returns zero if this is not known, or if it has ended. */
static unsigned long long get_start_time(pid_t pid)
{
	char path[32];
	char text[512] = "";

	snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);

	FILE *file = fopen(path, "re");
	if (!file) {
		return 0;
	}

	const size_t len = fread(text, 1, sizeof(text) - 1, file);

	fclose(file);
	text[len] = '\0';

	/* It is number 22. The second one is the name, which can have any character, in parentheses. */

	const char *field = strrchr(text, ')');

	for (int i = 2; field && i < 22; i++) {
		field = strchr(field + 1, ' ');
	}

	return field ? strtoull(field, NULL, 10) : 0;
}

static const struct ending *find_ending(const struct local *local, const char *id)
{
	for (size_t i = 0; i < local->ending_count; i++) {
		if (!strcmp(local->ending[i].id, id)) {
			return &local->ending[i];
		}
	}

	return NULL;
}

/* If there is no memory, it is only told again to end */
static void add_ending(struct local *local, const char *id, pid_t pid)
{
	struct ending *ending = realloc(local->ending, (local->ending_count + 1) * sizeof(*ending));

	if (!ending) {
		return;
	}

	local->ending = ending;
	ending[local->ending_count].id = strdup(id);
	ending[local->ending_count].pid = pid;
	ending[local->ending_count].start_time = pid ? get_start_time(pid) : 0;

	if (ending[local->ending_count].id) {
		local->ending_count++;
	}
}

/* Returns 1 if there was still a supervisor, 0 if not, and -1 if there can be one that we cannot end */
static int shut_down(struct local *local, const char *id, bool force)
{
	struct store_entry entry;

	if (ocre_store_open(local->containers_dir, id, &entry)) {
		/* It is only certain that it does not run if it was removed */

		return errno == ENOENT ? 0 : -1;
	}

	/* This also finds a supervisor that is not ready for requests yet */

	const bool running = ocre_store_lock(&entry, false);
	const struct ending *ending = find_ending(local, id);
	pid_t pid = ending ? ending->pid : -1;

	/* Only once. If it does not react, there would soon be too many connections, and nobody could get in. */

	if (running && !ending) {
		pid = get_supervisor(&entry);

		if (pid > 0) {
			kill(pid, SIGTERM);
		} else if (!pid) {
			fprintf(stderr, "Container '%s' keeps running, because its supervisor is not visible here\n",
				id);
		}

		if (pid >= 0) {
			add_ending(local, id, pid);
		}
	}

	if (running && force) {
		/* Somebody could have started the container again. If this one does not accept a connection, it is
		 * the one from before, or it has just started. Then the next try finds it.
		 */

		const pid_t current = get_supervisor(&entry);

		if (current >= 0) {
			pid = current;
		} else if (ending && pid > 0 && get_start_time(pid) != ending->start_time) {
			pid = -1;
		}

		/* A signal to 0 would be for ourselves */

		if (pid > 0) {
			kill(pid, SIGKILL);
		}
	}

	ocre_store_close(&entry);

	if (!running) {
		return 0;
	}

	return pid ? 1 : -1;
}

int ocre_local_shut_down(struct local *local, bool force)
{
	int running = 0;
	bool others = false;

	*local->stopping = true;

	/* If somebody has removed the directory, there is no way to find the containers anymore */

	if (access(local->containers_dir, F_OK) && errno == ENOENT) {
		return 0;
	}

	char **ids = get_ids(local, NULL);
	if (!ids) {
		return -1;
	}

	for (char **id = ids; *id; id++) {
		const int rc = shut_down(local, *id, force);

		running += rc > 0;
		others |= rc < 0;
	}

	ocre_util_string_array_free(ids);

	return !running && others ? -1 : running;
}
