/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include <uthash/utlist.h>

#include <ocre/ocre.h>
#include <ocre/ipc/transport.h>
#include <ocre/output.h>
#include <ocre/platform/config.h>
#include <ocre/platform/lock.h>

#include "../../ocre/util/names.h"
#include "../../ocre/util/rm_rf.h"
#include "../../ocre/util/string_array.h"

#include "process.h"
#include "state.h"

/*
 * Implementation of the Ocre Library API that keeps the containers in the working directory.
 *
 * There is no daemon: each container runs in its own process, which is a fork of the one that starts it. Any process
 * that uses the same working directory can manage the container. It controls a running one through a socket, and all
 * the rest is in files. Check state.h for them. The structures below are only handles for the containers.
 *
 * This is for the ocre program, which has a single thread. It is not safe to start containers from a program with more
 * threads, because the other ones do not exist in the new process, and could have been holding a lock.
 */

#define RANDOM_ID_LEN	      7
#define RANDOM_ID_RETRY_COUNT 100

#define STDIO_COUNT	      3

/* First number for our copies of the file descriptors, so they do not clash with the ones of the new process */
#define FIRST_COPY_FD	      10

#define CONTAINERS_DIR	      "containers"

/* Someone could connect while the process is busy with another request */
#define CONTROL_BACKLOG	      16

struct ocre_container {
	struct ocre_context *context;
	char *id;
	char *dir;
	char *image; /**< Owns the string returned to the user. NULL until needed. */
	int stdio[STDIO_COUNT];
	struct ocre_container *next;
};

struct ocre_context {
	pthread_mutex_t mutex;
	char *working_directory;
	char *absolute_directory;
	char *images_dir;
	char *volumes_dir;
	char *containers_dir;
	int lock;
	struct ocre_container *containers;
};

/* Library functions, from library.h */

int ocre_initialize(const struct ocre_runtime_vtable *const vtable[])
{
	/* The runtime is only initialized in the processes of the containers */

	(void)vtable;

	return 0;
}

void ocre_deinitialize(void)
{
}

static int create_directory(const char *path)
{
	if (mkdir(path, 0755) && errno != EEXIST) {
		fprintf(stderr, "Failed to create directory '%s': %s\n", path, strerror(errno));
		return -1;
	}

	return 0;
}

static void free_context(struct ocre_context *context)
{
	ocre_unlock_directory(context->lock);
	pthread_mutex_destroy(&context->mutex);
	free(context->working_directory);
	free(context->absolute_directory);
	free(context->images_dir);
	free(context->volumes_dir);
	free(context->containers_dir);
	free(context);
}

struct ocre_context *ocre_create_context(const char *workdir)
{
	if (!workdir) {
		workdir = CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY;
	}

	struct ocre_context *context = calloc(1, sizeof(struct ocre_context));
	if (!context) {
		fprintf(stderr, "Failed to allocate memory for context\n");
		return NULL;
	}

	context->lock = -1;
	pthread_mutex_init(&context->mutex, NULL);

	if (create_directory(workdir)) {
		goto error;
	}

	context->working_directory = strdup(workdir);
	context->absolute_directory = realpath(workdir, NULL);
	if (!context->working_directory || !context->absolute_directory) {
		fprintf(stderr, "Failed to get the path of '%s': %s\n", workdir, strerror(errno));
		goto error;
	}

	context->images_dir = state_path(context->absolute_directory, "images");
	context->volumes_dir = state_path(context->absolute_directory, "volumes");
	context->containers_dir = state_path(context->absolute_directory, CONTAINERS_DIR);
	if (!context->images_dir || !context->volumes_dir || !context->containers_dir ||
	    create_directory(context->images_dir) || create_directory(context->containers_dir)) {
		goto error;
	}

	/* Other processes like us can use the directory at the same time, but not the daemon */

	context->lock = ocre_lock_directory(context->absolute_directory, true);
	if (context->lock < 0) {
		if (errno == EBUSY) {
			fprintf(stderr, "Working directory '%s' is in use by a daemon\n", workdir);
		} else {
			fprintf(stderr, "Failed to lock working directory '%s': %s\n", workdir, strerror(errno));
		}
		goto error;
	}

	return context;

error:
	free_context(context);

	return NULL;
}

static void free_container(struct ocre_container *container)
{
	free(container->id);
	free(container->dir);
	free(container->image);
	free(container);
}

int ocre_destroy_context(struct ocre_context *context)
{
	struct ocre_container *container, *tmp;

	if (!context) {
		return -1;
	}

	/* Only the handles are destroyed. The containers are still in the working directory. */

	LL_FOREACH_SAFE(context->containers, container, tmp)
	{
		LL_DELETE(context->containers, container);
		free_container(container);
	}

	free_context(context);

	return 0;
}

/* Helpers */

/* Get the handle for a container, or create it if needed. So there is always a single handle for each container. */
static struct ocre_container *get_handle_locked(struct ocre_context *context, const char *id)
{
	struct ocre_container *container;

	LL_FOREACH(context->containers, container)
	{
		if (!strcmp(container->id, id)) {
			return container;
		}
	}

	container = calloc(1, sizeof(struct ocre_container));
	if (!container) {
		fprintf(stderr, "Failed to allocate memory for container\n");
		return NULL;
	}

	container->id = strdup(id);
	container->dir = state_path(context->containers_dir, id);
	if (!container->id || !container->dir) {
		fprintf(stderr, "Failed to allocate memory for container ID\n");
		free_container(container);
		return NULL;
	}

	container->context = context;

	for (int i = 0; i < STDIO_COUNT; i++) {
		container->stdio[i] = i;
	}

	LL_APPEND(context->containers, container);

	return container;
}

static bool container_exists(const struct ocre_context *context, const char *id, struct timespec *created)
{
	struct stat st;
	bool exists = false;
	char *dir = ocre_is_valid_name(id) ? state_path(context->containers_dir, id) : NULL;
	char *config = dir ? state_path(dir, STATE_CONFIG_FILE) : NULL;

	if (config && !stat(config, &st)) {
		exists = true;
		if (created) {
			*created = st.st_mtim;
		}
	}

	free(config);
	free(dir);

	return exists;
}

/* Get how long the ID of a container can be, so the path of its control socket fits in the address of a socket. This
 * depends on how the working directory was specified, because its path is used as it is.
 */
static int get_max_id_length(const struct ocre_context *context)
{
	return (int)sizeof(((struct sockaddr_un *)0)->sun_path) - 1 - (int)strlen(context->working_directory) -
	       (int)strlen("/" CONTAINERS_DIR "/"
			   "/" STATE_CONTROL_FILE);
}

/* Check the length of the ID of a new container. NULL is a random one. */
static int check_id_length(const struct ocre_context *context, const char *id)
{
	const int max = get_max_id_length(context);

	if (max < RANDOM_ID_LEN) {
		fprintf(stderr,
			"The path of the working directory '%s' is too long for the control sockets of the "
			"containers. Use a shorter one. For example, relative to the current directory.\n",
			context->working_directory);
		return -1;
	}

	if (id && strlen(id) > (size_t)max) {
		fprintf(stderr,
			"Container ID '%s' is too long. It can have up to %d characters in the working directory "
			"'%s'.\n",
			id, max, context->working_directory);
		return -1;
	}

	return 0;
}

static char *get_control_path(const struct ocre_container *container)
{
	char *path;
	const struct ocre_context *context = container->context;

	/* It was checked when the container was created, but maybe with another path for the same directory */

	if ((int)strlen(container->id) > get_max_id_length(context)) {
		fprintf(stderr,
			"The path of the working directory '%s' is too long to control container '%s'. Use a shorter "
			"path for the same directory. For example, relative to the current directory.\n",
			context->working_directory, container->id);
		return NULL;
	}

	if (asprintf(&path, "%s/" CONTAINERS_DIR "/%s/" STATE_CONTROL_FILE, context->working_directory, container->id) <
	    0) {
		fprintf(stderr, "Failed to allocate memory for path\n");
		return NULL;
	}

	return path;
}

static char *get_image_path(const struct ocre_context *context, const char *image)
{
	return state_path(context->images_dir, image);
}

/* What is still in the buffers would be written by both processes */
static pid_t flush_and_fork(void)
{
	fflush(NULL);

	pid_t pid = fork();
	if (pid < 0) {
		perror("fork");
	}

	return pid;
}

static int wait_child(pid_t pid)
{
	int status;

	while (waitpid(pid, &status, 0) < 0) {
		if (errno != EINTR) {
			perror("waitpid");
			return -1;
		}
	}

	return WIFEXITED(status) && !WEXITSTATUS(status) ? 0 : -1;
}

/* Let the actual runtime check the arguments, the image and the mounts of a container that is being created. This is in
 * another process, because an invalid image could crash it.
 */
static int check_container(const struct ocre_context *context, const char *dir, const struct ocre_ipc_request *config)
{
	char *image_path = get_image_path(context, config->image);
	if (!image_path) {
		return -1;
	}

	pid_t pid = flush_and_fork();
	if (!pid) {
		const struct process_params params = {
			.id = strrchr(dir, '/') + 1,
			.image_path = image_path,
			.container_dir = dir,
			.volumes_dir = context->volumes_dir,
			.config = config,
		};

		exit(process_check(&params) ? 1 : 0);
	}

	free(image_path);

	return pid < 0 ? -1 : wait_child(pid);
}

static int generate_random_id(char *id)
{
	uint8_t bytes[RANDOM_ID_LEN];

	if (getrandom(bytes, sizeof(bytes), 0) != sizeof(bytes)) {
		perror("getrandom");
		return -1;
	}

	for (int i = 0; i < RANDOM_ID_LEN; i++) {
		id[i] = "0123456789abcdef"[bytes[i] & 0xf];
	}

	id[RANDOM_ID_LEN] = '\0';

	return 0;
}

/* The containers are listed by the time of this file. The one set by the kernel only changes a few hundred times per
 * second, so it can be the same for containers that were created one after the other.
 */
static int set_creation_time(const char *dir)
{
	struct timespec times[2];
	char *config = state_path(dir, STATE_CONFIG_FILE);
	if (!config) {
		return -1;
	}

	clock_gettime(CLOCK_REALTIME, &times[0]);
	times[1] = times[0];

	int rc = utimensat(AT_FDCWD, config, times, 0);
	if (rc) {
		fprintf(stderr, "Failed to set the time of '%s': %s\n", config, strerror(errno));
	}

	free(config);

	return rc;
}

/* Create the files of a container, in a directory that is not visible as a container yet */
static int populate_container(const char *dir, const struct ocre_ipc_request *config)
{
	int ret = -1;
	const struct container_state state = {.status = OCRE_CONTAINER_STATUS_CREATED};
	char *lock = state_path(dir, STATE_LOCK_FILE);
	char *rootfs = state_path(dir, STATE_ROOTFS_DIR);

	if (!lock || !rootfs || state_write_config(dir, config) || set_creation_time(dir)) {
		goto finish;
	}

	int fd = open(lock, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
	if (fd < 0) {
		fprintf(stderr, "Failed to create '%s': %s\n", lock, strerror(errno));
		goto finish;
	}

	/* Nobody else knows about it yet, so there is no need to lock it */

	int rc = state_write(dir, fd, &state);

	close(fd);

	if (rc) {
		goto finish;
	}

	if (string_array_lookup((const char **)config->capabilities, "filesystem") && create_directory(rootfs)) {
		goto finish;
	}

	ret = 0;

finish:
	free(lock);
	free(rootfs);

	return ret;
}

/* Make the new container visible, with its final ID. This claims the ID, so it is the only thing that must be atomic.
 */
static int publish_container(const struct ocre_context *context, const char *new_dir, const char *id)
{
	char *dir = state_path(context->containers_dir, id);
	if (!dir) {
		return -1;
	}

	/* This fails if there is a directory there, unless it is empty */

	int rc = rename(new_dir, dir);
	int error = errno;

	free(dir);
	errno = error;

	return rc;
}

/* Context functions, from context.h */

struct ocre_container *ocre_context_create_container(struct ocre_context *context, const char *image,
						     const char *const runtime, const char *container_id, bool detached,
						     bool auto_remove, const struct ocre_container_args *arguments,
						     int stdin_fd, int stdout_fd, int stderr_fd)
{
	char random_id[RANDOM_ID_LEN + 1];
	struct ocre_container *container = NULL;

	if (!context) {
		return NULL;
	}

	if (check_names(image, container_id)) {
		return NULL;
	}

	if (arguments && string_array_lookup(arguments->capabilities, "ocre:api")) {
		fprintf(stderr, "The 'ocre:api' capability needs the containers to be in the same process. Use the "
				"Ocre daemon instead.\n");
		return NULL;
	}

	if (runtime && !process_has_runtime(runtime)) {
		fprintf(stderr, "Invalid runtime '%s'\n", runtime);
		return NULL;
	}

	if (check_id_length(context, container_id)) {
		return NULL;
	}

	/* Not strictly needed, but the error is better, and it is much faster than checking the image */

	if (container_id && container_exists(context, container_id, NULL)) {
		fprintf(stderr, "Container with ID '%s' already exists\n", container_id);
		return NULL;
	}

	/* The configuration is not modified, so it is safe to remove the const */

	const struct ocre_ipc_request config = {
		.command = OCRE_IPC_CREATE_CONTAINER,
		.image = (char *)image,
		.runtime = (char *)runtime,
		.detached = detached,
		.auto_remove = auto_remove,
		.argv = arguments ? (char **)arguments->argv : NULL,
		.envp = arguments ? (char **)arguments->envp : NULL,
		.capabilities = arguments ? (char **)arguments->capabilities : NULL,
		.mounts = arguments ? (char **)arguments->mounts : NULL,
	};

	char *new_dir = state_path(context->containers_dir, ".new-XXXXXX");
	if (!new_dir) {
		return NULL;
	}

	if (!mkdtemp(new_dir)) {
		fprintf(stderr, "Failed to create directory '%s': %s\n", new_dir, strerror(errno));
		free(new_dir);
		return NULL;
	}

	if (populate_container(new_dir, &config) || check_container(context, new_dir, &config)) {
		goto error;
	}

	for (int i = 0;; i++) {
		if (!container_id && generate_random_id(random_id)) {
			goto error;
		}

		const char *id = container_id ? container_id : random_id;

		if (!publish_container(context, new_dir, id)) {
			container_id = id;
			break;
		}

		if (errno != ENOTEMPTY && errno != EEXIST) {
			fprintf(stderr, "Failed to create container '%s': %s\n", id, strerror(errno));
			goto error;
		}

		if (container_id && container_exists(context, id, NULL)) {
			fprintf(stderr, "Container with ID '%s' already exists\n", id);
			goto error;
		}

		if (container_id || i >= RANDOM_ID_RETRY_COUNT) {
			fprintf(stderr, "'%s/%s' already exists, but it is not a container. Remove it first.\n",
				context->containers_dir, id);
			goto error;
		}
	}

	free(new_dir);

	pthread_mutex_lock(&context->mutex);

	container = get_handle_locked(context, container_id);
	if (container) {
		const int stdio[STDIO_COUNT] = {stdin_fd, stdout_fd, stderr_fd};

		for (int i = 0; i < STDIO_COUNT; i++) {
			container->stdio[i] = stdio[i] < 0 ? i : stdio[i];
		}
	}

	pthread_mutex_unlock(&context->mutex);

	return container;

error:
	if (rm_rf(new_dir)) {
		fprintf(stderr, "Failed to remove '%s'\n", new_dir);
	}

	free(new_dir);

	return NULL;
}

struct ocre_container *ocre_context_get_container_by_id(struct ocre_context *context, const char *id)
{
	if (!context || !id || !container_exists(context, id, NULL)) {
		return NULL;
	}

	pthread_mutex_lock(&context->mutex);

	struct ocre_container *container = get_handle_locked(context, id);

	pthread_mutex_unlock(&context->mutex);

	return container;
}

int ocre_context_remove_container(struct ocre_context *context, struct ocre_container *container)
{
	if (!context || !container) {
		return -1;
	}

	int lock = state_lock(container->dir);
	if (lock < 0) {
		fprintf(stderr, "Failed to remove container '%s': %s\n", container->id,
			errno == EBUSY ? "it is in use" : strerror(errno));
		return -1;
	}

	int rc = state_remove(container->dir);

	close(lock);

	if (!rc) {
		pthread_mutex_lock(&context->mutex);

		LL_DELETE(context->containers, container);
		free_container(container);

		pthread_mutex_unlock(&context->mutex);
	}

	return rc;
}

struct listed_container {
	char *id;
	struct timespec created;
};

static int compare_containers(const void *a, const void *b)
{
	const struct listed_container *first = a;
	const struct listed_container *second = b;

	if (first->created.tv_sec != second->created.tv_sec) {
		return first->created.tv_sec < second->created.tv_sec ? -1 : 1;
	}

	if (first->created.tv_nsec != second->created.tv_nsec) {
		return first->created.tv_nsec < second->created.tv_nsec ? -1 : 1;
	}

	return strcmp(first->id, second->id);
}

static void free_list(struct listed_container *list, int count)
{
	for (int i = 0; i < count; i++) {
		free(list[i].id);
	}

	free(list);
}

/* List the containers in the working directory, from the oldest to the newest. Returns the number of containers. */
static int list_containers(const struct ocre_context *context, struct listed_container **list)
{
	int count = 0;
	const struct dirent *entry;
	struct timespec created;

	*list = NULL;

	DIR *dir = opendir(context->containers_dir);
	if (!dir) {
		fprintf(stderr, "Failed to open '%s': %s\n", context->containers_dir, strerror(errno));
		return -1;
	}

	while ((entry = readdir(dir))) {
		if (!container_exists(context, entry->d_name, &created)) {
			continue;
		}

		struct listed_container *new_list = realloc(*list, (count + 1) * sizeof(struct listed_container));
		if (!new_list) {
			goto error;
		}

		*list = new_list;

		(*list)[count].created = created;
		(*list)[count].id = strdup(entry->d_name);
		if (!(*list)[count].id) {
			goto error;
		}

		count++;
	}

	closedir(dir);

	if (count) {
		qsort(*list, count, sizeof(struct listed_container), compare_containers);
	}

	return count;

error:
	fprintf(stderr, "Failed to allocate memory for the list of containers\n");
	closedir(dir);
	free_list(*list, count);
	*list = NULL;

	return -1;
}

int ocre_context_get_container_count(struct ocre_context *context)
{
	struct listed_container *list;

	if (!context) {
		return -1;
	}

	int count = list_containers(context, &list);

	free_list(list, count);

	return count;
}

int ocre_context_get_containers(struct ocre_context *context, struct ocre_container **containers, int max_size)
{
	int ret = 0;
	struct listed_container *list;

	if (!context || !containers) {
		return -1;
	}

	int count = list_containers(context, &list);
	if (count < 0) {
		return -1;
	}

	pthread_mutex_lock(&context->mutex);

	for (int i = 0; i < count && i < max_size; i++) {
		containers[i] = get_handle_locked(context, list[i].id);
		if (!containers[i]) {
			ret = -1;
			break;
		}

		ret++;
	}

	pthread_mutex_unlock(&context->mutex);

	free_list(list, count);

	return ret;
}

const char *ocre_context_get_working_directory(const struct ocre_context *context)
{
	return context ? context->working_directory : NULL;
}

/* Container functions, from container.h */

/* Open the file for one of the standard streams of the process of the container */
static int open_stream(const struct ocre_container *container, bool detached, int stream)
{
	/* A detached container should not hold the terminal or the pipes of who started it. So, unless told otherwise,
	 * it has no input, and its output only goes to the log.
	 */

	if (detached && container->stdio[stream] == stream) {
		return open("/dev/null", O_RDWR | O_CLOEXEC);
	}

	int fd = fcntl(container->stdio[stream], F_DUPFD_CLOEXEC, 0);

	/* It could be closed. This is common if we are run by a daemon. */

	return fd < 0 && errno == EBADF ? open("/dev/null", O_RDWR | O_CLOEXEC) : fd;
}

static void close_all(int *fds, int count)
{
	for (int i = 0; i < count; i++) {
		if (fds[i] >= 0) {
			close(fds[i]);
			fds[i] = -1;
		}
	}
}

/* Move a file descriptor away from the numbers used by the new process. The original is always closed. */
static int move_fd(int fd)
{
	int copy = fd < 0 ? -1 : fcntl(fd, F_DUPFD_CLOEXEC, FIRST_COPY_FD);
	int error = errno;

	if (fd >= 0) {
		close(fd);
	}

	errno = error;

	return copy;
}

/* Create the control socket of a container. The caller must hold the lock, so the one that could be there was left by a
 * process that did not exit cleanly.
 */
static int listen_control(const char *path)
{
	struct sockaddr_un address;

	if (ocre_ipc_address(path, &address)) {
		errno = ENAMETOOLONG;
		return -1;
	}

	if (unlink(path) && errno != ENOENT) {
		return -1;
	}

	int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
	if (s < 0) {
		return -1;
	}

	/* Only our user can get to it, because of the permissions of the directory of the container */

	if (bind(s, (const struct sockaddr *)&address, sizeof(address)) || listen(s, CONTROL_BACKLOG)) {
		int error = errno;
		close(s);
		errno = error;
		return -1;
	}

	return s;
}

/* Close everything that the process of the container does not need. This could keep other things open for as long as
 * the container runs.
 */
static void close_from(int first)
{
	if (close_range(first, ~0U, 0)) {
		/* The kernel is too old for this */

		for (int fd = first; fd < sysconf(_SC_OPEN_MAX); fd++) {
			close(fd);
		}
	}
}

/* Runs in the first new process, and only returns in the second one, which is the process of the container */
static void enter_process(const int *fds, bool detached)
{
	sigset_t mask;

	/* A detached container must survive the terminal */

	if (detached && setsid() < 0) {
		_exit(1);
	}

	/* It is not a child of the process that starts the container, so nobody needs to wait for it */

	pid_t pid = fork();
	if (pid) {
		_exit(pid < 0 ? 1 : 0);
	}

	/* The process handles these. Do not lose the ones that arrive before it is ready for them. */

	sigemptyset(&mask);
	sigaddset(&mask, SIGTERM);
	sigaddset(&mask, SIGINT);
	sigaddset(&mask, SIGHUP);
	sigaddset(&mask, SIGQUIT);
	sigprocmask(SIG_SETMASK, &mask, NULL);

	for (int i = 0; i < PROCESS_FD_COUNT; i++) {
		if (dup2(fds[i], i) < 0) {
			_exit(1);
		}
	}

	close_from(PROCESS_FD_COUNT);
}

/* Start the process of a container, and wait until the container runs. Returns a socket that must be open for as long
 * as a container that is not detached should run.
 */
static int start_process(const struct ocre_container *container, int lock, const struct ocre_ipc_request *config)
{
	int ret = -1;
	int result = -1;
	int pair[2] = {-1, -1};
	int fds[PROCESS_FD_COUNT];
	ssize_t len;

	for (int i = 0; i < PROCESS_FD_COUNT; i++) {
		fds[i] = -1;
	}

	char *image_path = get_image_path(container->context, config->image);
	char *control_path = get_control_path(container);

	if (!image_path || !control_path) {
		goto finish;
	}

	int control = listen_control(control_path);
	if (control < 0) {
		fprintf(stderr, "Failed to create the control socket '%s': %s\n", control_path, strerror(errno));
		goto finish;
	}

	fds[PROCESS_CONTROL_FD] = move_fd(control);

	if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair)) {
		perror("socketpair");
		goto finish;
	}

	for (int i = 0; i < STDIO_COUNT; i++) {
		fds[i] = move_fd(open_stream(container, config->detached, i));
	}

	fds[PROCESS_LOCK_FD] = fcntl(lock, F_DUPFD_CLOEXEC, FIRST_COPY_FD);
	fds[PROCESS_WORKDIR_LOCK_FD] = fcntl(container->context->lock, F_DUPFD_CLOEXEC, FIRST_COPY_FD);
	fds[PROCESS_PARENT_FD] = move_fd(pair[1]);

	for (int i = 0; i < PROCESS_FD_COUNT; i++) {
		if (fds[i] < 0) {
			perror("Failed to open the files of the container");
			goto finish;
		}
	}

	pid_t pid = flush_and_fork();
	if (pid < 0) {
		goto finish;
	}

	if (!pid) {
		const struct process_params params = {
			.id = container->id,
			.image_path = image_path,
			.container_dir = container->dir,
			.volumes_dir = container->context->volumes_dir,
			.control_path = control_path,
			.config = config,

			/* The user wants the output to go directly to the file descriptors that were explicitly set */

			.keep_stdout = container->stdio[STDOUT_FILENO] == STDOUT_FILENO,
			.keep_stderr = container->stdio[STDERR_FILENO] == STDERR_FILENO,
		};

		/* This end belongs to the parent, so we know when it exits */

		close(pair[0]);

		enter_process(fds, config->detached);

		exit(process_run(&params) ? 1 : 0);
	}

	/* Now only the new process has the other end, so we also know if it crashes */

	close_all(fds, PROCESS_FD_COUNT);

	if (wait_child(pid)) {
		goto finish;
	}

	do {
		len = recv(pair[0], &result, sizeof(result), 0);
	} while (len < 0 && errno == EINTR);

	if (len == sizeof(result) && !result) {
		ret = pair[0];
		pair[0] = -1;
	} else {
		/* Wait for the process to exit, so it does not hold the lock anymore */

		while (len > 0 || (len < 0 && errno == EINTR)) {
			len = recv(pair[0], &result, sizeof(result), 0);
		}
	}

finish:
	close_all(fds, PROCESS_FD_COUNT);

	if (pair[0] >= 0) {
		close(pair[0]);
	}

	if (ret < 0 && control_path) {
		unlink(control_path);
	}

	free(control_path);
	free(image_path);

	return ret;
}

int ocre_container_start(struct ocre_container *container)
{
	int ret = -1;
	int lock = -1;
	int waiter = -1;
	struct ocre_ipc_request config;
	struct container_state state;

	if (!container) {
		return -1;
	}

	if (state_read_config(container->dir, &config)) {
		goto finish;
	}

	lock = state_lock(container->dir);
	if (lock < 0) {
		fprintf(stderr, "Failed to start container '%s': %s\n", container->id,
			errno == EBUSY ? "it is in use" : strerror(errno));
		goto finish;
	}

	/* The container can exit and be removed at any time after it is started. So get everything that we need to wait
	 * for it now.
	 */

	waiter = state_open_lock(container->dir);

	if (waiter < 0 || state_read_locked(container->dir, &state)) {
		fprintf(stderr, "Failed to read the state of container '%s'\n", container->id);
		goto finish;
	}

	int parent = start_process(container, lock, &config);
	if (parent < 0) {
		fprintf(stderr, "Failed to start container '%s'\n", container->id);

		if (config.auto_remove) {
			state_remove(container->dir);
		} else {
			/* As if we have never tried */

			state_write(container->dir, lock, &state);
		}

		goto finish;
	}

	/* From now on, only the process of the container holds the lock */

	close(lock);
	lock = -1;

	if (config.detached || !state_wait(waiter, &state)) {
		ret = 0;
	} else {
		fprintf(stderr, "Failed to wait for container '%s'\n", container->id);
	}

	close(parent);

finish:
	if (lock >= 0) {
		close(lock);
	}

	if (waiter >= 0) {
		close(waiter);
	}

	ocre_ipc_request_clear(&config);

	return ret;
}

ocre_container_status_t ocre_container_get_status(struct ocre_container *container)
{
	struct container_state state;

	if (!container || state_read(container->dir, &state)) {
		return OCRE_CONTAINER_STATUS_UNKNOWN;
	}

	return state.status;
}

const char *ocre_container_get_id(const struct ocre_container *container)
{
	return container ? container->id : NULL;
}

const char *ocre_container_get_image(const struct ocre_container *container)
{
	struct ocre_ipc_request config;
	const char *image = NULL;

	if (!container) {
		return NULL;
	}

	/* Same as in the library, the container is only const for the user */

	struct ocre_container *mutable_container = (struct ocre_container *)container;

	pthread_mutex_lock(&container->context->mutex);

	/* Always read it, because the container could have been replaced by another one with the same ID. But keep the
	 * string if it did not change, because the user might still be using it.
	 */

	if (!state_read_config(container->dir, &config)) {
		if (!container->image || strcmp(container->image, config.image)) {
			free(mutable_container->image);
			mutable_container->image = config.image;
			config.image = NULL;
		}

		image = container->image;
	}

	ocre_ipc_request_clear(&config);

	pthread_mutex_unlock(&container->context->mutex);

	return image;
}

bool ocre_container_is_detached(struct ocre_container *container)
{
	struct ocre_ipc_request config;

	if (!container) {
		return false;
	}

	bool detached = !state_read_config(container->dir, &config) && config.detached;

	ocre_ipc_request_clear(&config);

	return detached;
}

/* Ask the process of a running container to do something with it. Returns the result of the runtime engine. */
static int control(const struct ocre_container *container, uint32_t command, const char *operation)
{
	int ret = -1;
	struct container_state state;
	struct ocre_ipc_response response;

	if (!container) {
		return -1;
	}

	if (state_read(container->dir, &state) || state.status != OCRE_CONTAINER_STATUS_RUNNING) {
		fprintf(stderr, "Container '%s' is not running\n", container->id);
		return -1;
	}

	char *path = get_control_path(container);
	if (!path) {
		return -1;
	}

	int s = ocre_ipc_connect(path);
	if (s < 0) {
		fprintf(stderr, "Failed to connect to container '%s' at '%s': %s\n", container->id, path,
			strerror(errno));
		free(path);
		return -1;
	}

	free(path);

	const struct ocre_ipc_request request = {.command = command, .id = container->id};

	if (ocre_ipc_exchange(s, &request, NULL, 0, &response)) {
		fprintf(stderr, "Failed to %s container '%s'\n", operation, container->id);
	} else if (response.error) {
		fprintf(stderr, "Failed to %s container '%s': %s\n", operation, container->id,
			ocre_ipc_strerror(response.error));
	} else {
		ret = response.result;

		if (response.string) {
			fprintf(stderr, "%s\n", response.string);
		} else if (ret) {
			fprintf(stderr, "Failed to %s container '%s'\n", operation, container->id);
		}
	}

	ocre_ipc_response_clear(&response);
	close(s);

	return ret;
}

int ocre_container_kill(struct ocre_container *container)
{
	return control(container, OCRE_IPC_CONTAINER_KILL, "kill");
}

int ocre_container_stop(struct ocre_container *container)
{
	return control(container, OCRE_IPC_CONTAINER_STOP, "stop");
}

int ocre_container_pause(struct ocre_container *container)
{
	return control(container, OCRE_IPC_CONTAINER_PAUSE, "pause");
}

int ocre_container_unpause(struct ocre_container *container)
{
	return control(container, OCRE_IPC_CONTAINER_UNPAUSE, "unpause");
}

int ocre_container_wait(struct ocre_container *container, int *status)
{
	int ret = -1;
	struct container_state state;

	if (!container) {
		return -1;
	}

	/* From here, it can be removed, and we still get its exit status */

	int lock = state_open_lock(container->dir);
	if (lock < 0) {
		return -1;
	}

	if ((!state_read(container->dir, &state) && state.status == OCRE_CONTAINER_STATUS_CREATED) ||
	    state_wait(lock, &state) || state.status != OCRE_CONTAINER_STATUS_STOPPED) {
		goto finish;
	}

	if (status) {
		*status = state.exit_status;
	}

	ret = 0;

finish:
	close(lock);

	return ret;
}

static bool is_running(void *arg)
{
	return ocre_container_get_status(arg) == OCRE_CONTAINER_STATUS_RUNNING;
}

int ocre_container_logs(struct ocre_container *container, bool follow, int stdout_fd, int stderr_fd)
{
	if (!container || !container_exists(container->context, container->id, NULL)) {
		return -1;
	}

	return ocre_output_print(container->dir, follow, stdout_fd, stderr_fd, is_running, container);
}
