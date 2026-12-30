/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <ocre/platform/config.h>
#include <ocre/platform/log.h>

#include <ocre/vfs.h>

#include "drivers.h"
#include "vfs_container.h"

LOG_MODULE_REGISTER(vfs, CONFIG_OCRE_LOG_LEVEL);

#define NS_PER_S 1000000000

/* A thread that waits checks this often if it has to give up, in case that nobody called ocre_vfs_wake(). The unit
 * tests make it long, so that a wake-up that is missing does not pass as a slow one. */

#ifndef OCRE_VFS_MAX_WAIT
#define OCRE_VFS_MAX_WAIT NS_PER_S
#endif

/* If a driver says that it is ready, but it is not, do not use the whole CPU */

#define RETRY_WAIT 1000000

struct option {
	const char *name;
	const char *value;
};

struct ocre_vfs_options {
	const char *context_workdir;
	const struct ocre_vfs_image *image; /* NULL if there is none */
	size_t count;
	struct option *items;
};

struct ocre_vfs_mount {
	char *path;
	const struct ocre_vfs_driver *driver; /* NULL if it is not mounted yet */
	void *data;
	const char *host_path; /* NULL if it is not a directory of the host */
	bool read_only;	       /* Only for directories of the host */
};

struct ocre_vfs {
	struct ocre_vfs_mount *mounts;
	size_t mounts_count;
	bool (*give_up)(void *caller);

	/* Held while calling a driver */

	pthread_mutex_t driver_lock;

	/* Protects what is below. Can be taken with driver_lock held, but not the other way around. */

	pthread_mutex_t lock;
	pthread_cond_t cond;
	uint32_t generation;
	bool interrupted;
	struct ocre_vfs_waker waker;
	unsigned int waker_users;
	bool raised;
};

struct open_file {
	struct ocre_vfs_file public; /* Has to be the first */
	struct ocre_vfs *vfs;
	const struct ocre_vfs_mount *mount;
	char *path;
	uint64_t position; /* Protected by driver_lock */
	unsigned int refs;
	bool closed;
};

/* Drivers */

static const struct ocre_vfs_driver *const builtin_drivers[] = {
#ifdef CONFIG_OCRE_VFS_NULL
	&ocre_vfs_null_driver,
#endif
#ifdef CONFIG_OCRE_VFS_RANDOM
	&ocre_vfs_random_driver,
#endif
#ifdef CONFIG_OCRE_VFS_TIMER
	&ocre_vfs_timer_driver,
#endif
#ifdef CONFIG_OCRE_VFS_TIMERFD
	&ocre_vfs_timerfd_driver,
#endif
#ifdef CONFIG_OCRE_VFS_TCP_CLIENT
	&ocre_vfs_tcp_client_driver,
#endif
#ifdef CONFIG_OCRE_VFS_TCP_SERVER
	&ocre_vfs_tcp_server_driver,
#endif
#ifdef CONFIG_OCRE_VFS_NET
	&ocre_vfs_net_driver,
#endif
#ifdef CONFIG_OCRE_VFS_BIND
	&ocre_vfs_bind_driver,
#endif
#ifdef CONFIG_OCRE_VFS_MESSAGES
	&ocre_vfs_messages_driver,
#endif
#ifdef CONFIG_OCRE_VFS_STREAM
	&ocre_vfs_stream_driver,
#endif
#ifdef CONFIG_OCRE_VFS_PIPE
	&ocre_vfs_pipe_driver,
#endif
#ifdef CONFIG_OCRE_VFS_GPIO
	&ocre_vfs_gpio_driver,
#endif
#ifdef CONFIG_OCRE_VFS_MMIO
	&ocre_vfs_mmio_driver,
#endif
	NULL,
};

struct registered_driver {
	const struct ocre_vfs_driver *driver;
	struct registered_driver *next;
};

static struct registered_driver *registered_drivers;

static const struct ocre_vfs_driver *get_driver(const char *name)
{
	for (const struct ocre_vfs_driver *const *driver = builtin_drivers; *driver; driver++) {
		if (!strcmp((*driver)->name, name)) {
			return *driver;
		}
	}

	for (struct registered_driver *item = registered_drivers; item; item = item->next) {
		if (!strcmp(item->driver->name, name)) {
			return item->driver;
		}
	}

	return NULL;
}

/* How many programs have ended without removing their containers */

static unsigned int ended_programs;

void ocre_vfs_forget(void)
{
	__atomic_add_fetch(&ended_programs, 1, __ATOMIC_SEQ_CST);
}

bool ocre_vfs_is_other_program(unsigned int *program)
{
	const unsigned int now = __atomic_load_n(&ended_programs, __ATOMIC_SEQ_CST);
	const bool ret = *program != now;

	*program = now;

	return ret;
}

int ocre_vfs_register_driver(const struct ocre_vfs_driver *driver)
{
	if (!driver || !driver->name || !*driver->name) {
		return -EINVAL;
	}

	/* On NuttX, it is still there when the user starts the same program again */

	const struct ocre_vfs_driver *existing = get_driver(driver->name);

	if (existing == driver) {
		return 0;
	}

	if (existing || !strcmp(driver->name, OCRE_VFS_IMAGE_DRIVER)) {
		return -EEXIST;
	}

	struct registered_driver *item = malloc(sizeof(*item));
	if (!item) {
		return -ENOMEM;
	}

	item->driver = driver;
	item->next = registered_drivers;
	registered_drivers = item;

	return 0;
}

/* Options */

const char *ocre_vfs_option(const struct ocre_vfs_options *options, const char *name)
{
	for (size_t i = 0; i < options->count; i++) {
		if (!strcmp(options->items[i].name, name)) {
			return options->items[i].value;
		}
	}

	return NULL;
}

const char *ocre_vfs_context_workdir(const struct ocre_vfs_options *options)
{
	return options->context_workdir;
}

const struct ocre_vfs_image *ocre_vfs_get_image(const struct ocre_vfs_options *options)
{
	return options->image;
}

int ocre_vfs_option_number(const struct ocre_vfs_options *options, const char *name, uint64_t min, uint64_t max,
			   uint64_t *value, struct ocre_error *error)
{
	const char *text = ocre_vfs_option(options, name);
	uint64_t number = 0;

	if (!text) {
		return 0;
	}

	if (!*text) {
		goto invalid;
	}

	const bool hex = text[0] == '0' && (text[1] == 'x' || text[1] == 'X') && text[2];
	const unsigned int base = hex ? 16 : 10;

	for (const char *c = hex ? text + 2 : text; *c; c++) {
		static const char digits[] = "0123456789abcdef";
		const char *position = strchr(digits, tolower((unsigned char)*c));
		const unsigned int digit = position ? (unsigned int)(position - digits) : base;

		if (digit >= base || number > (UINT64_MAX - digit) / base) {
			goto invalid;
		}

		number = number * base + digit;
	}

	if (number < min || number > max) {
		goto invalid;
	}

	*value = number;

	return 0;

invalid:
	ocre_error_set(error, OCRE_ERROR_FAILED, "Invalid value for the option '%s': '%s'", name, text);

	return -EINVAL;
}

static bool is_option_known(const struct ocre_vfs_driver *driver, const char *name)
{
	for (const char *const *option = driver->options; option && *option; option++) {
		if (!strcmp(*option, name)) {
			return true;
		}
	}

	return false;
}

/* Cuts a token at the first of the delimiters, and removes the '\'. Moves text to what follows, and returns the
 * delimiter. */

static char cut_token(char **text, const char *delimiters, char **token)
{
	char *in = *text;
	char *out = in;

	*token = in;

	while (*in && !strchr(delimiters, *in)) {
		if (*in == '\\' && in[1]) {
			in++;
		}

		*out++ = *in++;
	}

	char delimiter = *in;

	*text = delimiter ? in + 1 : in;
	*out = '\0';

	return delimiter;
}

static int parse_options(const struct ocre_vfs_driver *driver, char *text, struct ocre_vfs_options *options,
			 struct ocre_error *error)
{
	size_t max = 1;

	for (const char *c = text; *c; c++) {
		max += *c == ',';
	}

	options->count = 0;
	options->items = malloc(max * sizeof(*options->items));
	if (!options->items) {
		return -ENOMEM;
	}

	for (char delimiter = ','; delimiter;) {
		char *name;
		char *value = "";

		delimiter = cut_token(&text, "=,", &name);
		if (delimiter == '=') {
			delimiter = cut_token(&text, ",", &value);
		}

		if (!is_option_known(driver, name)) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The driver '%s' does not have the option '%s'",
				       driver->name, name);
			return -EINVAL;
		}

		if (ocre_vfs_option(options, name)) {
			ocre_error_set(error, OCRE_ERROR_FAILED, "The option '%s' was given twice", name);
			return -EINVAL;
		}

		options->items[options->count++] = (struct option){.name = name, .value = value};
	}

	return 0;
}

/* Paths */

int ocre_vfs_join(const char *base, const char *path, size_t path_len, char **result)
{
	size_t base_len = strlen(base);

	if (memchr(path, '\0', path_len)) {
		return -EINVAL;
	}

	if (path_len && *path == '/') {
		return -EPERM;
	}

	/* "/" is handled as an empty string until the end */

	if (base_len == 1) {
		base_len = 0;
	}

	char *joined = malloc(base_len + path_len + 2);
	if (!joined) {
		return -ENOMEM;
	}

	memcpy(joined, base, base_len);

	size_t len = base_len;
	const char *end = path + path_len;

	while (path < end) {
		const char *slash = memchr(path, '/', end - path);
		size_t part = (slash ? slash : end) - path;

		if (part == 2 && !memcmp(path, "..", 2)) {
			if (len == base_len) {
				free(joined);
				return -EPERM;
			}

			while (joined[--len] != '/') {
			}
		} else if (part && !(part == 1 && *path == '.')) {
			joined[len++] = '/';
			memcpy(joined + len, path, part);
			len += part;
		}

		path += part + (slash ? 1 : 0);
	}

	if (!len) {
		joined[len++] = '/';
	}

	joined[len] = '\0';
	*result = joined;

	return 0;
}

/* If path is below parent, returns the rest without the first '/'. If it is the same, returns "". Otherwise NULL. */

static const char *path_below(const char *parent, const char *path)
{
	/* Everything is below "/". This is like the others, but without a name before the '/'. */

	size_t len = parent[1] ? strlen(parent) : 0;

	if (strncmp(parent, path, len)) {
		return NULL;
	}

	if (path[len] == '/') {
		return path + len + 1;
	}

	return path[len] ? NULL : path + len;
}

enum ocre_vfs_place ocre_vfs_find(struct ocre_vfs *vfs, const char *path, const struct ocre_vfs_mount **mount,
				  const char **relative)
{
	const struct ocre_vfs_mount *best = NULL;
	bool above = false;

	for (size_t i = 0; i < vfs->mounts_count; i++) {
		const struct ocre_vfs_mount *item = &vfs->mounts[i];

		if (path_below(item->path, path)) {
			if (!best || strlen(item->path) > strlen(best->path)) {
				best = item;
			}
		} else if (path_below(path, item->path)) {
			above = true;
		}
	}

	if (best && best->driver && !best->host_path) {
		*mount = best;
		*relative = path_below(best->path, path);
		return OCRE_VFS_INSIDE;
	}

	return above ? OCRE_VFS_ABOVE : OCRE_VFS_OUTSIDE;
}

/* The first part of the path of a mount below path, or NULL */

static const char *child_name(const struct ocre_vfs_mount *mount, const char *path, size_t *len)
{
	const char *rest = path_below(path, mount->path);

	if (!rest || !*rest) {
		return NULL;
	}

	*len = strcspn(rest, "/");

	return rest;
}

/* Several mounts can be below the same child. Only the first one counts. */

static bool is_child_repeated(struct ocre_vfs *vfs, const char *path, size_t index, const char *name, size_t len)
{
	for (size_t i = 0; i < index; i++) {
		size_t other_len;
		const char *other = child_name(&vfs->mounts[i], path, &other_len);

		if (other && other_len == len && !memcmp(other, name, len)) {
			return true;
		}
	}

	return false;
}

int ocre_vfs_child(struct ocre_vfs *vfs, const char *path, unsigned int index, char *name, size_t size)
{
	for (size_t i = 0; i < vfs->mounts_count; i++) {
		size_t len;
		const char *child = child_name(&vfs->mounts[i], path, &len);

		if (!child || is_child_repeated(vfs, path, i, child, len) || index--) {
			continue;
		}

		if (len >= size) {
			return -ENAMETOOLONG;
		}

		memcpy(name, child, len);
		name[len] = '\0';

		return 0;
	}

	return -ENOENT;
}

bool ocre_vfs_has_child(struct ocre_vfs *vfs, const char *path, const char *name, size_t name_len)
{
	return is_child_repeated(vfs, path, vfs->mounts_count, name, name_len);
}

/* Mounts */

static int add_mount(struct ocre_vfs *vfs, const char *path, struct ocre_vfs_mount **mount)
{
	char *full;

	if (*path != '/') {
		return -EINVAL;
	}

	while (*path == '/') {
		path++;
	}

	int rc = ocre_vfs_join("/", path, strlen(path), &full);
	if (rc) {
		return rc == -EPERM ? -EINVAL : rc;
	}

	for (size_t i = 0; i < vfs->mounts_count; i++) {
		if (!strcmp(vfs->mounts[i].path, full)) {
			free(full);
			return -EEXIST;
		}
	}

	struct ocre_vfs_mount *mounts = realloc(vfs->mounts, (vfs->mounts_count + 1) * sizeof(*mounts));
	if (!mounts) {
		free(full);
		return -ENOMEM;
	}

	vfs->mounts = mounts;
	*mount = &mounts[vfs->mounts_count++];
	**mount = (struct ocre_vfs_mount){.path = full};

	return 0;
}

const char *ocre_vfs_directory(struct ocre_vfs *vfs, unsigned int index, const char **path, bool *read_only)
{
	for (size_t i = 0; i < vfs->mounts_count; i++) {
		const struct ocre_vfs_mount *mount = &vfs->mounts[i];

		if (mount->host_path && !index--) {
			*path = mount->path;
			*read_only = mount->read_only;
			return mount->host_path;
		}
	}

	return NULL;
}

/* Cuts a copy of a device into its parts. The options have to be freed, also after a failure. */
static int parse_device(const char *device, char *copy, char **path, const struct ocre_vfs_driver **driver,
			struct ocre_vfs_options *options, struct ocre_error *error)
{
	char *text = copy;
	char *name;

	if (cut_token(&text, "=", path) != '=') {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "Invalid device '%s': it has to be PATH=DRIVER[,OPTION[=VALUE]]...", device);
		return -EINVAL;
	}

	const char delimiter = cut_token(&text, ",", &name);

	/* This one is not in the list, so nobody finds it without an image */

	*driver = options->image && !strcmp(name, OCRE_VFS_IMAGE_DRIVER) ? &ocre_vfs_image_driver : get_driver(name);
	if (!*driver) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There is no driver '%s'", name);
		return -ENODEV;
	}

	return delimiter ? parse_options(*driver, text, options, error) : 0;
}

static int mount_device(struct ocre_vfs *vfs, const char *device, const struct ocre_vfs_image *image,
			const char *context_workdir, struct ocre_error *error)
{
	struct ocre_vfs_options options = {.context_workdir = context_workdir, .image = image};
	const struct ocre_vfs_driver *driver;
	char *copy = strdup(device);
	char *path;

	if (!copy) {
		return -ENOMEM;
	}

	int rc = parse_device(device, copy, &path, &driver, &options, error);
	if (rc) {
		goto finish;
	}

	struct ocre_vfs_mount *mount;

	rc = add_mount(vfs, path, &mount);
	if (rc == -EEXIST) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "There are two devices in '%s'", path);
	}

	if (rc) {
		goto finish;
	}

	if (driver->mount) {
		rc = driver->mount(&options, &mount->data, error);
		if (rc) {
			goto finish;
		}
	}

	/* Without a driver it is not unmounted, so set it only now */

	mount->driver = driver;

	if (driver->directory) {
		mount->host_path = driver->directory(mount->data, &mount->read_only);
	}

	/* The root directory has to be a directory of the host, or only have mounts */

	if (!strcmp(mount->path, "/") && !mount->host_path) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Only a directory can be mounted on '/'");
		rc = -EINVAL;
	}

finish:
	free(options.items);
	free(copy);

	return rc;
}

#ifdef CONFIG_OCRE_VFS_CONFLICT

/* Compares a device with all the ones of another container */
static int compare_device(const struct ocre_vfs_driver *driver, const struct ocre_vfs_options *options,
			  const char *const *others, struct ocre_error *error)
{
	int rc = 0;

	for (; !rc && *others; others++) {
		struct ocre_vfs_options other_options = {0};
		const struct ocre_vfs_driver *other_driver;
		char *copy = strdup(*others);
		char *path;

		if (!copy) {
			return -ENOMEM;
		}

		rc = parse_device(*others, copy, &path, &other_driver, &other_options, NULL);
		if (!rc && driver == other_driver) {
			rc = driver->conflict(options, &other_options, error);
		} else if (rc != -ENOMEM) {
			/* A container that cannot start has nothing */

			rc = 0;
		}

		free(other_options.items);
		free(copy);
	}

	return rc;
}

int ocre_vfs_conflict(const char *const *devices, const char *const *others, struct ocre_error *error)
{
	int rc = 0;

	for (; !rc && devices && *devices; devices++) {
		struct ocre_vfs_options options = {0};
		const struct ocre_vfs_driver *driver;
		char *copy = strdup(*devices);
		char *path;

		if (!copy) {
			return -ENOMEM;
		}

		rc = parse_device(*devices, copy, &path, &driver, &options, NULL);
		if (!rc && driver->conflict) {
			rc = others ? compare_device(driver, &options, others, error) : -EBUSY;
		} else if (rc != -ENOMEM) {
			/* If something is wrong with it, ocre_vfs_create() tells it */

			rc = 0;
		}

		free(options.items);
		free(copy);
	}

	return rc;
}

#endif /* CONFIG_OCRE_VFS_CONFLICT */

static int init_cond(pthread_cond_t *cond)
{
	pthread_condattr_t attr;

	/* Zephyr reads it to know if it is already initialized */

	memset(&attr, 0, sizeof(attr));

	int rc = pthread_condattr_init(&attr);
	if (rc) {
		return rc;
	}

	rc = pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
	if (!rc) {
		rc = pthread_cond_init(cond, &attr);
	}

	pthread_condattr_destroy(&attr);

	return rc;
}

struct ocre_vfs *ocre_vfs_create(const char *const *devices, const char *context_workdir, bool (*give_up)(void *caller),
				 struct ocre_error *error)
{
	return ocre_vfs_create_with_image(devices, NULL, context_workdir, give_up, error);
}

struct ocre_vfs *ocre_vfs_create_with_image(const char *const *devices, const struct ocre_vfs_image *image,
					    const char *context_workdir, bool (*give_up)(void *caller),
					    struct ocre_error *error)
{
	struct ocre_vfs *vfs = calloc(1, sizeof(*vfs));

	if (!vfs) {
		LOG_ERR("Failed to allocate memory for the virtual files");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return NULL;
	}

	vfs->give_up = give_up;
	vfs->interrupted = true;

	/* Zephyr has a limited number of these */

	int rc = pthread_mutex_init(&vfs->driver_lock, NULL);
	if (rc) {
		goto error_free;
	}

	rc = pthread_mutex_init(&vfs->lock, NULL);
	if (rc) {
		goto error_driver_lock;
	}

	rc = init_cond(&vfs->cond);
	if (rc) {
		goto error_lock;
	}

	for (const char *const *device = devices; device && *device; device++) {
		rc = mount_device(vfs, *device, image, context_workdir, error);
		if (rc) {
			/* Only if there is no better reason */

			if (rc == -ENOMEM) {
				LOG_ERR("Not enough memory for the device '%s'", *device);
				ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
			}

			ocre_error_set(error, OCRE_ERROR_FAILED, "Cannot mount '%s': %s", *device, strerror(-rc));
			ocre_vfs_destroy(vfs);
			return NULL;
		}
	}

	return vfs;

error_lock:
	pthread_mutex_destroy(&vfs->lock);

error_driver_lock:
	pthread_mutex_destroy(&vfs->driver_lock);

error_free:
	LOG_ERR("Failed to initialize the virtual files: rc=%d", rc);
	ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to initialize the virtual files: %s", strerror(rc));
	free(vfs);

	return NULL;
}

void ocre_vfs_destroy(struct ocre_vfs *vfs)
{
	if (!vfs) {
		return;
	}

	for (size_t i = 0; i < vfs->mounts_count; i++) {
		struct ocre_vfs_mount *mount = &vfs->mounts[i];

		if (mount->driver && mount->driver->unmount) {
			mount->driver->unmount(mount->data);
		}

		free(mount->path);
	}

	free(vfs->mounts);
	pthread_cond_destroy(&vfs->cond);
	pthread_mutex_destroy(&vfs->lock);
	pthread_mutex_destroy(&vfs->driver_lock);
	free(vfs);
}

/* Waiting */

int64_t ocre_vfs_now(void)
{
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);

	return (int64_t)now.tv_sec * NS_PER_S + now.tv_nsec;
}

static void changed_locked(struct ocre_vfs *vfs)
{
	vfs->generation++;
	pthread_cond_broadcast(&vfs->cond);

	if (vfs->waker_users && !vfs->raised) {
		vfs->raised = true;
		vfs->waker.raise(vfs->waker.arg);
	}
}

void ocre_vfs_notify(struct ocre_vfs_file *file)
{
	struct ocre_vfs *vfs = ((struct open_file *)file)->vfs;

	pthread_mutex_lock(&vfs->lock);
	changed_locked(vfs);
	pthread_mutex_unlock(&vfs->lock);
}

void ocre_vfs_start(struct ocre_vfs *vfs)
{
	pthread_mutex_lock(&vfs->lock);
	vfs->interrupted = false;
	pthread_mutex_unlock(&vfs->lock);
}

void ocre_vfs_interrupt(struct ocre_vfs *vfs)
{
	pthread_mutex_lock(&vfs->lock);
	vfs->interrupted = true;
	changed_locked(vfs);
	pthread_mutex_unlock(&vfs->lock);
}

void ocre_vfs_wake(struct ocre_vfs *vfs)
{
	pthread_mutex_lock(&vfs->lock);
	changed_locked(vfs);
	pthread_mutex_unlock(&vfs->lock);
}

uint32_t ocre_vfs_generation(struct ocre_vfs *vfs)
{
	pthread_mutex_lock(&vfs->lock);
	uint32_t generation = vfs->generation;
	pthread_mutex_unlock(&vfs->lock);

	return generation;
}

int ocre_vfs_wait(struct ocre_vfs *vfs, uint32_t generation, int64_t timeout, void *caller)
{
	/* If this changes later, the generation does too */

	if (vfs->give_up && vfs->give_up(caller)) {
		return -EINTR;
	}

	int64_t until = ocre_vfs_now() + (timeout < OCRE_VFS_MAX_WAIT ? timeout : OCRE_VFS_MAX_WAIT);
	struct timespec ts = {.tv_sec = until / NS_PER_S, .tv_nsec = until % NS_PER_S};

	pthread_mutex_lock(&vfs->lock);

	while (!vfs->interrupted && vfs->generation == generation) {
		if (pthread_cond_timedwait(&vfs->cond, &vfs->lock, &ts)) {
			break;
		}
	}

	bool interrupted = vfs->interrupted;

	pthread_mutex_unlock(&vfs->lock);

	return interrupted || (vfs->give_up && vfs->give_up(caller)) ? -EINTR : 0;
}

void ocre_vfs_set_waker(struct ocre_vfs *vfs, const struct ocre_vfs_waker *waker)
{
	pthread_mutex_lock(&vfs->lock);
	vfs->waker = *waker;
	pthread_mutex_unlock(&vfs->lock);
}

int ocre_vfs_wait_begin(struct ocre_vfs *vfs, uint32_t generation)
{
	int rc = 0;

	pthread_mutex_lock(&vfs->lock);

	/* If the waker is still raised for others, it would wake up this thread again and again */

	while (!vfs->interrupted && vfs->generation == generation && vfs->raised) {
		pthread_cond_wait(&vfs->cond, &vfs->lock);
	}

	if (vfs->interrupted) {
		rc = -EINTR;
	} else if (vfs->generation != generation) {
		rc = 1;
	} else {
		vfs->waker_users++;
	}

	pthread_mutex_unlock(&vfs->lock);

	return rc;
}

void ocre_vfs_wait_end(struct ocre_vfs *vfs)
{
	pthread_mutex_lock(&vfs->lock);

	if (!--vfs->waker_users && vfs->raised) {
		vfs->waker.drain(vfs->waker.arg);
		vfs->raised = false;
		pthread_cond_broadcast(&vfs->cond);
	}

	pthread_mutex_unlock(&vfs->lock);
}

/* Files */

static int stat_locked(const struct ocre_vfs_mount *mount, const char *path, struct ocre_vfs_stat *st)
{
	*st = (struct ocre_vfs_stat){.type = OCRE_VFS_CHARACTER_DEVICE};

	if (mount->driver->stat) {
		return mount->driver->stat(mount->data, path, st);
	}

	return *path ? -ENOTDIR : 0;
}

/* Protocols. A text such as "connection,ro" is the name of one, and its words. */

static bool serves(const struct ocre_vfs_driver *driver, const char *protocol)
{
	if (!driver->protocols) {
		return !strcmp(driver->name, protocol);
	}

	for (const char *const *item = driver->protocols; *item; item++) {
		if (!strcmp(*item, protocol)) {
			return true;
		}
	}

	return false;
}

const struct ocre_vfs_driver *ocre_vfs_driver_for(const char *protocol, unsigned int index)
{
	for (const struct ocre_vfs_driver *const *driver = builtin_drivers; *driver; driver++) {
		if (serves(*driver, protocol) && !index--) {
			return *driver;
		}
	}

	for (struct registered_driver *item = registered_drivers; item; item = item->next) {
		if (serves(item->driver, protocol) && !index--) {
			return item->driver;
		}
	}

	return NULL;
}

static bool has_name(const char *served, const char *protocol)
{
	const size_t len = strlen(protocol);

	return !strncmp(served, protocol, len) && (!served[len] || served[len] == ',');
}

static bool has_word(const char *served, const char *word)
{
	const char *next = strchr(served, ',');

	while (next) {
		if (has_name(next + 1, word)) {
			return true;
		}

		next = strchr(next + 1, ',');
	}

	return false;
}

static bool needs_word(const struct ocre_vfs_need *need, const char *word)
{
	for (const char *const *item = need->words; *item; item++) {
		if (!strcmp(*item, word)) {
			return true;
		}
	}

	return false;
}

/* Tells if a protocol with its words is enough for the program */
static bool fits(const char *served, const struct ocre_vfs_need *need)
{
	/* The program only reads or only writes, and more than this does not disturb it. "lost" changes what it reads.
	 */

	static const char *const limits[] = {"ro", "wo", "lost"};
	bool has_width = false;

	if (!has_name(served, need->protocol)) {
		return false;
	}

	for (size_t i = 0; i < sizeof(limits) / sizeof(limits[0]); i++) {
		if (has_word(served, limits[i]) && !needs_word(need, limits[i])) {
			return false;
		}
	}

	for (const char *const *word = need->words; *word; word++) {
		has_width = has_width || !strncmp(*word, "width=", strlen("width="));

		if (strcmp(*word, "ro") && strcmp(*word, "wo") && !has_word(served, *word)) {
			return false;
		}
	}

	return has_width || strcmp(need->protocol, "registers") || has_word(served, "width=4");
}

/* Protocols that are a directory. All the others of Ocre are one file. */
static bool is_directory_protocol(const char *protocol)
{
	static const char *const names[] = {"directory", "network", "pin", "topics"};

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		if (!strcmp(names[i], protocol)) {
			return true;
		}
	}

	return false;
}

/* The protocol of a need with its words, as an image writes it. If it is too long, the end is missing. */
static void write_need(const struct ocre_vfs_need *need, char *text, size_t size)
{
	size_t len = snprintf(text, size, "%s", need->protocol);

	for (const char *const *word = need->words; *word && len < size; word++) {
		len += snprintf(text + len, size - len, ",%s", *word);
	}
}

int ocre_vfs_check(struct ocre_vfs *vfs, const struct ocre_vfs_need *need, struct ocre_error *error)
{
	const struct ocre_vfs_mount *mount = NULL;

	for (size_t i = 0; i < vfs->mounts_count; i++) {
		if (!strcmp(vfs->mounts[i].path, need->path)) {
			mount = &vfs->mounts[i];
		}
	}

	if (!mount) {
		return OCRE_VFS_MISSING;
	}

	const struct ocre_vfs_driver *driver = mount->driver;
	const char *served = driver->protocol	 ? driver->protocol(mount->data)
			     : driver->protocols ? driver->protocols[0]
						 : driver->name;

	if (fits(served, need)) {
		return OCRE_VFS_FITS;
	}

	/* What is behind these two can be everything, but a file is never a directory */

	const bool own = strchr(need->protocol, '.');
	const bool same_kind = own || is_directory_protocol(need->protocol) == (mount->host_path != NULL);

	if (!strcmp(driver->name, "null") && same_kind) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "'%s' discards everything, because its driver is 'null'",
			       need->path);
		return OCRE_VFS_UNKNOWN;
	}

	if (!strcmp(driver->name, "bind") && same_kind && !serves(driver, need->protocol)) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "Ocre cannot check that '%s' works like a %s, because its driver is 'bind'", need->path,
			       need->protocol);
		return OCRE_VFS_UNKNOWN;
	}

	char text[128];

	write_need(need, text, sizeof(text));

	if (has_name(served, need->protocol)) {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The image needs '%s' in '%s', and these options of the driver '%s' give '%s' ('%s')",
			       text, need->path, driver->name, served, need->name);
	} else {
		ocre_error_set(error, OCRE_ERROR_FAILED,
			       "The image needs '%s' in '%s', and the driver '%s' gives '%s' ('%s')", text, need->path,
			       driver->name, served, need->name);
	}

	return -EPROTOTYPE;
}

bool ocre_vfs_is_read_only(const struct ocre_vfs_mount *mount)
{
	return mount->driver->flags & OCRE_VFS_READ_ONLY;
}

int ocre_vfs_path_stat(struct ocre_vfs *vfs, const struct ocre_vfs_mount *mount, const char *path,
		       struct ocre_vfs_stat *st)
{
	pthread_mutex_lock(&vfs->driver_lock);
	int rc = stat_locked(mount, path, st);
	pthread_mutex_unlock(&vfs->driver_lock);

	return rc;
}

static int file_stat_locked(struct open_file *file, struct ocre_vfs_stat *st)
{
	const struct ocre_vfs_driver *driver = file->mount->driver;

	if (!driver->file_stat) {
		return stat_locked(file->mount, file->path, st);
	}

	*st = (struct ocre_vfs_stat){.type = OCRE_VFS_CHARACTER_DEVICE};

	return driver->file_stat(&file->public, st);
}

int ocre_vfs_file_stat(struct ocre_vfs_file *public, struct ocre_vfs_stat *st)
{
	struct open_file *file = (struct open_file *)public;

	pthread_mutex_lock(&file->vfs->driver_lock);
	int rc = file_stat_locked(file, st);
	pthread_mutex_unlock(&file->vfs->driver_lock);

	return rc;
}

int ocre_vfs_readdir(struct ocre_vfs *vfs, const struct ocre_vfs_mount *mount, const char *path, unsigned int index,
		     char *name, size_t size)
{
	if (!mount->driver->readdir) {
		return -ENOTDIR;
	}

	pthread_mutex_lock(&vfs->driver_lock);
	int rc = mount->driver->readdir(mount->data, path, index, name, size);
	pthread_mutex_unlock(&vfs->driver_lock);

	return rc;
}

void ocre_vfs_get(struct ocre_vfs_file *public)
{
	struct open_file *file = (struct open_file *)public;

	pthread_mutex_lock(&file->vfs->lock);
	file->refs++;
	pthread_mutex_unlock(&file->vfs->lock);
}

static void free_file(struct open_file *file)
{
	free(file->path);
	free(file);
}

void ocre_vfs_put(struct ocre_vfs_file *public)
{
	struct open_file *file = (struct open_file *)public;
	struct ocre_vfs *vfs = file->vfs;

	pthread_mutex_lock(&vfs->lock);
	bool last = !--file->refs;
	pthread_mutex_unlock(&vfs->lock);

	if (!last) {
		return;
	}

	if (file->mount->driver->close) {
		pthread_mutex_lock(&vfs->driver_lock);
		file->mount->driver->close(public);
		pthread_mutex_unlock(&vfs->driver_lock);
	}

	free_file(file);
}

void ocre_vfs_close(struct ocre_vfs_file *public)
{
	struct open_file *file = (struct open_file *)public;

	pthread_mutex_lock(&file->vfs->lock);
	file->closed = true;
	changed_locked(file->vfs);
	pthread_mutex_unlock(&file->vfs->lock);

	ocre_vfs_put(public);
}

static bool is_closed(struct open_file *file)
{
	pthread_mutex_lock(&file->vfs->lock);
	bool closed = file->closed;
	pthread_mutex_unlock(&file->vfs->lock);

	return closed;
}

static int poll_locked(struct open_file *file, int64_t *timeout)
{
	const struct ocre_vfs_driver *driver = file->mount->driver;

	*timeout = OCRE_VFS_FOREVER;

	return driver->poll ? driver->poll(&file->public, timeout) : OCRE_VFS_READ | OCRE_VFS_WRITE;
}

int ocre_vfs_poll(struct ocre_vfs_file *public, int64_t *timeout)
{
	struct open_file *file = (struct open_file *)public;

	if (is_closed(file)) {
		return -EBADF;
	}

	pthread_mutex_lock(&file->vfs->driver_lock);
	int events = poll_locked(file, timeout);
	pthread_mutex_unlock(&file->vfs->driver_lock);

	return events;
}

/* What can be done with a file, and may have to wait */

struct operation {
	enum {
		OPEN,
		ACCEPT,
		READ,
		WRITE
	} type;
	struct open_file *client;
	void *read_buffer;
	const void *write_buffer;
	size_t size;
	uint64_t offset;
};

/* Read or write, at the offset or at the position of the file */
static ssize_t transfer_locked(struct open_file *file, const struct operation *op)
{
	const struct ocre_vfs_driver *driver = file->mount->driver;
	const bool uses_position = op->offset == OCRE_VFS_POSITION || op->offset == OCRE_VFS_END;
	uint64_t offset = uses_position ? file->position : op->offset;

	if (op->offset == OCRE_VFS_END) {
		struct ocre_vfs_stat st;
		const int rc = file_stat_locked(file, &st);

		if (rc) {
			return rc;
		}

		offset = st.size;
	}

	const ssize_t rc = op->type == READ ? driver->read(&file->public, op->read_buffer, op->size, offset)
					    : driver->write(&file->public, op->write_buffer, op->size, offset);

	/* A driver with an error can return more */

	if (uses_position && rc >= 0 && (size_t)rc <= op->size) {
		file->position = offset + rc;
	}

	return rc;
}

static ssize_t try_locked(struct open_file *file, const struct operation *op)
{
	const struct ocre_vfs_driver *driver = file->mount->driver;

	switch (op->type) {
		case OPEN:
			return driver->open(file->mount->data, file->path, &file->public);
		case ACCEPT:
			return driver->accept(&file->public, &op->client->public);
		case READ:
		case WRITE:
			return transfer_locked(file, op);
	}

	return -EINVAL;
}

/* Events that make it possible to try again */

static int events_of(const struct operation *op)
{
	switch (op->type) {
		case ACCEPT:
		case READ:
			return OCRE_VFS_READ | OCRE_VFS_HANGUP;
		case WRITE:
			return OCRE_VFS_WRITE | OCRE_VFS_HANGUP;
		default:
			return OCRE_VFS_READ | OCRE_VFS_WRITE | OCRE_VFS_HANGUP;
	}
}

/* started tells if the operation returned -EAGAIN at least once */

static ssize_t run(struct open_file *file, const struct operation *op, bool nonblock, void *caller, bool *started)
{
	struct ocre_vfs *vfs = file->vfs;

	for (;;) {
		int64_t timeout = OCRE_VFS_FOREVER;
		uint32_t generation = ocre_vfs_generation(vfs);

		if (is_closed(file)) {
			return -EBADF;
		}

		pthread_mutex_lock(&vfs->driver_lock);

		ssize_t rc = try_locked(file, op);

		if (rc == -EAGAIN && !nonblock && (poll_locked(file, &timeout) & events_of(op))) {
			timeout = RETRY_WAIT;
		}

		pthread_mutex_unlock(&vfs->driver_lock);

		if (rc != -EAGAIN) {
			return rc;
		}

		if (started) {
			*started = true;
		}

		if (nonblock) {
			return rc;
		}

		int wait_rc = ocre_vfs_wait(vfs, generation, timeout, caller);
		if (wait_rc) {
			return wait_rc;
		}
	}
}

static struct open_file *new_file(struct ocre_vfs *vfs, const struct ocre_vfs_mount *mount, const char *path, int flags)
{
	struct open_file *file = calloc(1, sizeof(*file));

	if (!file) {
		return NULL;
	}

	file->path = strdup(path);
	if (!file->path) {
		free(file);
		return NULL;
	}

	file->public.flags = flags;
	file->vfs = vfs;
	file->mount = mount;
	file->refs = 1;

	return file;
}

int ocre_vfs_open(struct ocre_vfs *vfs, const struct ocre_vfs_mount *mount, const char *path, int flags, bool nonblock,
		  void *caller, struct ocre_vfs_file **public)
{
	const struct ocre_vfs_driver *driver = mount->driver;
	bool started = false;

	/* A server can be opened for reading, to accept connections */

	if (((flags & OCRE_VFS_READ) && !driver->read && !driver->accept) ||
	    ((flags & OCRE_VFS_WRITE) && !driver->write && !driver->accept)) {
		return ocre_vfs_is_read_only(mount) ? -EROFS : -EACCES;
	}

	struct open_file *file = new_file(vfs, mount, path, flags);
	if (!file) {
		return -ENOMEM;
	}

	if (driver->open) {
		const struct operation op = {.type = OPEN};
		int rc = (int)run(file, &op, nonblock, caller, &started);

		if (rc && !(rc == -EAGAIN && nonblock)) {
			if (started) {
				ocre_vfs_put(&file->public);
			} else {
				free_file(file);
			}

			return rc;
		}
	}

	*public = &file->public;

	return 0;
}

int ocre_vfs_accept(struct ocre_vfs_file *public, bool nonblock, void *caller, struct ocre_vfs_file **client)
{
	struct open_file *file = (struct open_file *)public;

	if (!file->mount->driver->accept) {
		return -ENOTSOCK;
	}

	struct open_file *new_client = new_file(file->vfs, file->mount, file->path, OCRE_VFS_READ | OCRE_VFS_WRITE);
	if (!new_client) {
		return -ENOMEM;
	}

	const struct operation op = {.type = ACCEPT, .client = new_client};
	int rc = (int)run(file, &op, nonblock, caller, NULL);

	if (rc) {
		free_file(new_client);
		return rc;
	}

	*client = &new_client->public;

	return 0;
}

ssize_t ocre_vfs_read(struct ocre_vfs_file *public, void *buffer, size_t size, uint64_t offset, bool nonblock,
		      void *caller)
{
	struct open_file *file = (struct open_file *)public;
	const struct operation op = {.type = READ, .read_buffer = buffer, .size = size, .offset = offset};

	if (!(public->flags & OCRE_VFS_READ)) {
		return -EBADF;
	}

	if (!file->mount->driver->read) {
		return -EINVAL;
	}

	/* The drivers do not agree about what nothing is: one message, the end of the file, or an error */

	if (!size) {
		return 0;
	}

	return run(file, &op, nonblock, caller, NULL);
}

ssize_t ocre_vfs_write(struct ocre_vfs_file *public, const void *buffer, size_t size, uint64_t offset, bool nonblock,
		       void *caller)
{
	struct open_file *file = (struct open_file *)public;
	const struct operation op = {.type = WRITE, .write_buffer = buffer, .size = size, .offset = offset};

	if (!(public->flags & OCRE_VFS_WRITE)) {
		return -EBADF;
	}

	if (!file->mount->driver->write) {
		return -EINVAL;
	}

	if (!size) {
		return 0;
	}

	return run(file, &op, nonblock, caller, NULL);
}

int ocre_vfs_seek(struct ocre_vfs_file *public, int64_t delta, int whence, uint64_t *position)
{
	struct open_file *file = (struct open_file *)public;
	struct ocre_vfs_stat st = {0};
	int64_t base = 0;
	int rc = 0;

	pthread_mutex_lock(&file->vfs->driver_lock);

	if (whence == SEEK_CUR) {
		base = (int64_t)file->position;
	} else if (whence == SEEK_END) {
		rc = file_stat_locked(file, &st);
		base = (int64_t)st.size;
	} else if (whence != SEEK_SET) {
		rc = -EINVAL;
	}

	if (!rc && (delta > 0 ? base > INT64_MAX - delta : base + delta < 0)) {
		rc = -EINVAL;
	}

	if (!rc) {
		file->position = (uint64_t)(base + delta);
		*position = file->position;
	}

	pthread_mutex_unlock(&file->vfs->driver_lock);

	return rc;
}

int ocre_vfs_shutdown(struct ocre_vfs_file *public, int how)
{
	struct open_file *file = (struct open_file *)public;

	if (!file->mount->driver->shutdown) {
		return -ENOTSOCK;
	}

	pthread_mutex_lock(&file->vfs->driver_lock);
	int rc = file->mount->driver->shutdown(public, how);
	pthread_mutex_unlock(&file->vfs->driver_lock);

	return rc;
}

int ocre_vfs_truncate(struct ocre_vfs_file *public, uint64_t size)
{
	struct open_file *file = (struct open_file *)public;

	if (!(public->flags & OCRE_VFS_WRITE) || !file->mount->driver->truncate) {
		return -EINVAL;
	}

	pthread_mutex_lock(&file->vfs->driver_lock);
	int rc = file->mount->driver->truncate(public, size);
	pthread_mutex_unlock(&file->vfs->driver_lock);

	return rc;
}

int ocre_vfs_sync(struct ocre_vfs_file *public)
{
	struct open_file *file = (struct open_file *)public;

	if (!file->mount->driver->sync) {
		return 0;
	}

	pthread_mutex_lock(&file->vfs->driver_lock);
	int rc = file->mount->driver->sync(public);
	pthread_mutex_unlock(&file->vfs->driver_lock);

	return rc;
}
