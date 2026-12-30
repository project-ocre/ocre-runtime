/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/platform/config.h>
#include <ocre/platform/event.h>
#include <ocre/platform/log.h>

#include <ocre/vfs.h>

#include "../../vfs/vfs_container.h"

/* Not part of the public interface of WAMR */

#include <wasm_runtime_common.h>
#include <wasm_runtime.h>
#include <wasmtime_ssp.h>
#include <libc_wasi_wrapper.h>
#include <libc_errno.h>
#include <rights.h>

#include <unistd.h>

#include "wasi_vfs.h"

LOG_MODULE_REGISTER(wasi_vfs, CONFIG_OCRE_LOG_LEVEL);

/* 0, 1 and 2 are stdin, stdout and stderr, and then WAMR has the directories in order */

#define FIRST_PREOPEN_FD  3

/* WAMR gives low numbers to its files. These are never the same. */

#define FIRST_VIRTUAL_FD  (1 << 20)

/* If the data for a driver is in several pieces, they are put together in a buffer of up to this size. The largest
 * datagram fits, with a line that has its address. */

#define MAX_BOUNCE_SIZE	  (65536 + 64)

#define MAX_SUBSCRIPTIONS 1024

/* A longer path is refused, also together with the directory that it is relative to. It is copied, and the copy stays
 * for as long as a directory is open. In a firmware, this memory is the one of all the containers. */

#define MAX_PATH_SIZE	  4096

/* A directory entry with the longest name is smaller */

#define MIN_DIR_SIZE	  1024

#define NS_PER_S	  1000000000

/* The same as in the functions of WAMR */

#define NATIVE_STACK_SIZE (32 * 1024)

/* Directory entries that are not from WAMR have this bit in their cookie. The rest is an index. */

#define VIRTUAL_COOKIE	  (UINT64_C(1) << 63)

#define DEVICE_ID	  UINT64_C(0x6f637265766673)

/* What cannot be done in a read-only directory. WAMR opens a file for writing also if it has to be synchronized. A link
 * in another directory would make it possible to write to the file. */

#define RIGHTS_TO_CHANGE                                                                                               \
	((wasi_rights_t)(__WASI_RIGHT_FD_DATASYNC | __WASI_RIGHT_FD_WRITE | __WASI_RIGHT_FD_ALLOCATE |                 \
			 __WASI_RIGHT_PATH_CREATE_DIRECTORY | __WASI_RIGHT_PATH_CREATE_FILE |                          \
			 __WASI_RIGHT_PATH_LINK_SOURCE | __WASI_RIGHT_PATH_LINK_TARGET |                               \
			 __WASI_RIGHT_PATH_RENAME_SOURCE | __WASI_RIGHT_PATH_RENAME_TARGET |                           \
			 __WASI_RIGHT_PATH_FILESTAT_SET_SIZE | __WASI_RIGHT_PATH_FILESTAT_SET_TIMES |                  \
			 __WASI_RIGHT_FD_FILESTAT_SET_SIZE | __WASI_RIGHT_FD_FILESTAT_SET_TIMES |                      \
			 __WASI_RIGHT_PATH_SYMLINK | __WASI_RIGHT_PATH_REMOVE_DIRECTORY |                              \
			 __WASI_RIGHT_PATH_UNLINK_FILE))

/* A virtual file or directory, or a directory of WAMR, whose path has to be known */

enum fd_type {
	FD_FILE,
	FD_DIRECTORY,
	FD_HOST_DIRECTORY,
};

struct fd_entry_vfs {
	wasi_fd_t fd;
	enum fd_type type;
	bool preopened;
	bool over_host_fd; /* The same number is also open in WAMR, but hidden. See fd_renumber */
	bool read_only;	   /* Only for directories of the host */
	char *path;	   /* Only for directories */

	/* Only for files */

	struct ocre_vfs_file *file;
	enum ocre_vfs_type file_type;
	uint64_t inode;
	wasi_fdflags_t flags;
	uint64_t offset;
};

struct wasi_vfs {
	struct ocre_vfs *vfs;
	wasm_module_t module;
	bool attached;
	bool failed; /* To attach it. It is not tried again for the same instance. */
	struct wasi_vfs *next;
	pthread_mutex_t lock;
	struct fd_entry_vfs *fds;
	size_t fds_count;
	size_t files_count;    /* What CONFIG_OCRE_VFS_MAX_FILES limits, with the reserved ones */
	size_t reserved_count; /* There is room for them in the table, but they are not there yet */
	wasi_fd_t next_fd;

	/* The directories of the host, which the runtime engine opens before the container starts. ocre_vfs_directory()
	 * has them, in the same order. */

	size_t preopens_count;
	bool has_root;

	/* An event of the host. It has a number in WAMR, to be able to wait for it together with other files. The
	 * container must not see it. The same number is used for the root directory if WAMR does not have one. */

	wasi_fd_t event_fd;
	int event;
};

struct iovec_app {
	uint32_t offset;
	uint32_t len;
};

struct prestat_app {
	wasi_preopentype_t type;
	uint32_t name_len;
};

static void *context_key;

/* The context of the instances without virtual files */
static struct wasi_vfs none;

/* To find the virtual files of an instance that does not have a context yet */
static struct wasi_vfs *all;
static sem_t all_sem; /* Used as a mutex, because these are scarce on Zephyr */

/* Defines a function that replaces one of WAMR, and the pointer to the one of WAMR */

#define WASI_FUNCTION(name, params)                                                                                    \
	static wasi_errno_t(*host_##name) params;                                                                      \
	static wasi_errno_t vfs_##name params

/* Helpers */

static bool attach_locked(struct wasi_vfs *wasi, wasm_module_inst_t module_inst);

static struct wasi_vfs *get_wasi_vfs(wasm_exec_env_t exec_env)
{
	return wasm_runtime_get_context(wasm_runtime_get_module_inst(exec_env), context_key);
}

static void lock_all(void)
{
	/* WAMR uses signals to interrupt blocking operations */

	while (sem_wait(&all_sem) && errno == EINTR) {
	}
}

/* A module can have functions that run while it is being instantiated, or before a thread starts. There the context is
 * not set yet, but they must not get around the virtual files.
 */
static struct wasi_vfs *find_and_attach(wasm_module_inst_t module_inst)
{
	wasm_module_t module = wasm_runtime_get_module(module_inst);

	/* The instance of a new thread gets everything of WASI only after its start function. Until then, the functions
	 * of WAMR fail, so it cannot open anything there.
	 */

	if (!wasm_runtime_get_wasi_ctx(module_inst)) {
		return NULL;
	}

	lock_all();

	struct wasi_vfs *wasi = all;
	while (wasi && wasi->module != module) {
		wasi = wasi->next;
	}

	if (wasi && !attach_locked(wasi, module_inst)) {
		/* What is read-only is already protected, so it does not matter that the function continues */

		wasm_runtime_set_exception(module_inst, "failed to prepare the virtual files");
		wasi = NULL;
	}

	sem_post(&all_sem);

	return wasi;
}

/* The same, to be called only once, at the beginning of each function that replaces one of WAMR. NULL means to call the
 * one of WAMR.
 *
 * Containers that are compiled ahead of time call the functions directly. If one of them overflowed the native stack,
 * the signal handler would leave it in the middle, with its locks. So, WAMR checks the stack before. If there is not
 * enough for us, there is also not enough for the function of WAMR, which has a larger margin than what we use. It
 * raises the exception.
 */
static struct wasi_vfs *enter_wasi_vfs(wasm_exec_env_t exec_env)
{
#if defined(OS_ENABLE_HW_BOUND_CHECK) && WASM_DISABLE_STACK_HW_BOUND_CHECK == 0
	if (!wasm_runtime_detect_native_stack_overflow_size(exec_env, NATIVE_STACK_SIZE)) {
		return NULL;
	}
#endif

	struct wasi_vfs *wasi = get_wasi_vfs(exec_env);

	if (!wasi) {
		wasi = find_and_attach(wasm_runtime_get_module_inst(exec_env));
	}

	return wasi == &none ? NULL : wasi;
}

static struct fd_table *get_fd_table(wasm_exec_env_t exec_env)
{
	return wasm_runtime_get_wasi_ctx(wasm_runtime_get_module_inst(exec_env))->curfds;
}

/* The pointers were converted, but only their first byte was checked */

static bool is_valid(wasm_exec_env_t exec_env, const void *ptr, uint64_t size)
{
	return wasm_runtime_validate_native_addr(wasm_runtime_get_module_inst(exec_env), (void *)ptr, size);
}

static wasi_errno_t to_wasi_errno(int rc)
{
	return rc < 0 ? convert_errno(-rc) : __WASI_ESUCCESS;
}

static wasi_filetype_t to_wasi_type(enum ocre_vfs_type type)
{
	switch (type) {
		case OCRE_VFS_REGULAR_FILE:
			return __WASI_FILETYPE_REGULAR_FILE;
		case OCRE_VFS_DIRECTORY:
			return __WASI_FILETYPE_DIRECTORY;
		case OCRE_VFS_SOCKET_STREAM:
			return __WASI_FILETYPE_SOCKET_STREAM;
		case OCRE_VFS_SOCKET_DGRAM:
			return __WASI_FILETYPE_SOCKET_DGRAM;
		default:
			return __WASI_FILETYPE_CHARACTER_DEVICE;
	}
}

static uint64_t to_inode(const char *path)
{
	uint64_t hash = UINT64_C(0xcbf29ce484222325);

	while (*path) {
		hash = (hash ^ (uint8_t)*path++) * UINT64_C(0x100000001b3);
	}

	/* 0 is not valid */

	return hash ? hash : 1;
}

/* The inode is for a driver that does not give the file a number */

static void to_wasi_stat(const struct ocre_vfs_stat *st, uint64_t inode, wasi_filestat_t *out)
{
	memset(out, 0, sizeof(*out));
	out->st_dev = DEVICE_ID;
	out->st_ino = st->id ? st->id : inode;
	out->st_filetype = to_wasi_type(st->type);
	out->st_nlink = 1;
	out->st_size = st->size;
	out->st_atim = st->mtime;
	out->st_mtim = st->mtime;
	out->st_ctim = st->mtime;
}

/* A thread gives up waiting if the container ends, or if it has to run the handler for a signal */

static bool has_to_give_up(void *exec_env)
{
	/* Another thread can set the exception at this moment, so this needs the function with a lock */

	return wasm_copy_exception((WASMModuleInstance *)wasm_runtime_get_module_inst(exec_env), NULL) ||
	       wasm_runtime_is_interrupted(exec_env);
}

/* To be called at the end of each function that can wait, if it did not call the one of the runtime engine, which does
 * the same. It runs the handler for a signal, if there is one to run. This is code of the container: it can change
 * everything, even the address of its memory. So no locks, and no pointers to its memory after this.
 */
static wasi_errno_t leave_wasi_vfs(wasm_exec_env_t exec_env, wasi_errno_t err)
{
	wasm_runtime_handle_interrupt(exec_env);

	return err;
}

/* Table of file descriptors. The functions ending with _locked need the lock. */

static struct fd_entry_vfs *find_fd_locked(struct wasi_vfs *wasi, wasi_fd_t fd)
{
	for (size_t i = 0; i < wasi->fds_count; i++) {
		if (wasi->fds[i].fd == fd) {
			return &wasi->fds[i];
		}
	}

	return NULL;
}

/* Makes room for one more, in addition to the reserved ones */

static bool grow_locked(struct wasi_vfs *wasi)
{
	struct fd_entry_vfs *fds = realloc(wasi->fds, (wasi->fds_count + wasi->reserved_count + 1) * sizeof(*fds));

	if (!fds) {
		return false;
	}

	wasi->fds = fds;

	return true;
}

/* Adds a directory of the host, which is already limited by the runtime engine, or a preopened one. Takes ownership of
 * what entry has, also if it fails. */

static int add_directory_fd(struct wasi_vfs *wasi, const struct fd_entry_vfs *entry)
{
	pthread_mutex_lock(&wasi->lock);
	bool has_room = grow_locked(wasi);

	if (has_room) {
		wasi->fds[wasi->fds_count++] = *entry;
	}

	pthread_mutex_unlock(&wasi->lock);

	if (!has_room) {
		free(entry->path);
	}

	return has_room ? 0 : -ENOMEM;
}

/* Everything that can fail in the table has to happen before the driver opens or accepts something. If not, the driver
 * would already have changed something, such as the size of a file, and a client that it accepted would be lost.
 *
 * After this, call either add_reserved() or cancel_reserved(). */

static int reserve_fd(struct wasi_vfs *wasi)
{
	int rc = 0;

	pthread_mutex_lock(&wasi->lock);

	if (wasi->files_count >= CONFIG_OCRE_VFS_MAX_FILES) {
		rc = -EMFILE;
	} else if (!grow_locked(wasi)) {
		rc = -ENOMEM;
	} else {
		wasi->files_count++;
		wasi->reserved_count++;
	}

	pthread_mutex_unlock(&wasi->lock);

	return rc;
}

static void cancel_reserved(struct wasi_vfs *wasi)
{
	pthread_mutex_lock(&wasi->lock);
	wasi->files_count--;
	wasi->reserved_count--;
	pthread_mutex_unlock(&wasi->lock);
}

/* Takes ownership of what entry has, and returns its number */

static wasi_fd_t add_reserved(struct wasi_vfs *wasi, struct fd_entry_vfs *entry)
{
	pthread_mutex_lock(&wasi->lock);

	do {
		entry->fd = wasi->next_fd;
		wasi->next_fd = wasi->next_fd == INT32_MAX ? FIRST_VIRTUAL_FD : wasi->next_fd + 1;
	} while (find_fd_locked(wasi, entry->fd));

	wasi->reserved_count--;
	wasi->fds[wasi->fds_count++] = *entry;

	pthread_mutex_unlock(&wasi->lock);

	return entry->fd;
}

/* The caller has to release what the entry has */

static void remove_fd_locked(struct wasi_vfs *wasi, struct fd_entry_vfs *entry)
{
	if (entry->type != FD_HOST_DIRECTORY && !entry->preopened) {
		wasi->files_count--;
	}

	*entry = wasi->fds[--wasi->fds_count];
}

static void release_fd(struct fd_entry_vfs *entry)
{
	if (entry->file) {
		ocre_vfs_close(entry->file);
	}

	free(entry->path);
}

/* What a fd is for the functions that do not use paths */

enum fd_kind {
	KIND_HOST,
	KIND_FILE,
	KIND_DIRECTORY,
	KIND_CLOSED, /* The number is used for the event */
};

/* For files, entry is a copy, and has a reference to the file: release it with ocre_vfs_put(). For directories, entry
 * is not set. */

static enum fd_kind get_fd(struct wasi_vfs *wasi, wasi_fd_t fd, struct fd_entry_vfs *entry)
{
	enum fd_kind kind = KIND_HOST;

	if (!wasi) {
		return kind;
	}

	pthread_mutex_lock(&wasi->lock);

	const struct fd_entry_vfs *found = find_fd_locked(wasi, fd);

	if (!found) {
		/* An invalid virtual number is also not valid for WAMR */

		kind = fd == wasi->event_fd ? KIND_CLOSED : KIND_HOST;
	} else if (found->type == FD_FILE) {
		kind = KIND_FILE;
		*entry = *found;
		ocre_vfs_get(entry->file);
	} else if (found->type == FD_DIRECTORY) {
		kind = KIND_DIRECTORY;
	}

	pthread_mutex_unlock(&wasi->lock);

	return kind;
}

/* The answer for a file is always the same */

static bool answer_fd(wasm_exec_env_t exec_env, wasi_fd_t fd, wasi_errno_t file_answer, wasi_errno_t directory_answer,
		      wasi_errno_t *answer)
{
	struct fd_entry_vfs entry;

	switch (get_fd(enter_wasi_vfs(exec_env), fd, &entry)) {
		case KIND_FILE:
			ocre_vfs_put(entry.file);
			*answer = file_answer;
			return true;
		case KIND_DIRECTORY:
			*answer = directory_answer;
			return true;
		case KIND_CLOSED:
			*answer = __WASI_EBADF;
			return true;
		default:
			return false;
	}
}

/* Path resolution */

enum place {
	PLACE_HOST,    /* Call WAMR with fd, path and path_len */
	PLACE_NOWHERE, /* It is not inside any directory */
	PLACE_ABOVE, /* A directory, with virtual files below. It can also exist in the host: then fd is not negative */
	PLACE_VIRTUAL, /* Served by a driver */
};

struct location {
	enum place place;
	char *full; /* Absolute path. NULL if it is not known. */
	char *copy; /* Of the path that the container gave. NULL if it does not have virtual files. */
	wasi_fd_t fd;
	const char *path;
	uint32_t path_len;
	bool read_only; /* The directory of the host is read-only */
	const struct ocre_vfs_mount *mount;
	const char *relative;
};

static void free_location(struct location *location)
{
	free(location->full);
	free(location->copy);
	location->full = NULL;
	location->copy = NULL;
}

/* The directory of WAMR where the path is */

static const struct fd_entry_vfs *find_preopen_locked(struct wasi_vfs *wasi, const char *path, const char **relative)
{
	const struct fd_entry_vfs *best = NULL;
	size_t best_len = 0;

	for (size_t i = 0; i < wasi->fds_count; i++) {
		const struct fd_entry_vfs *entry = &wasi->fds[i];

		if (entry->type != FD_HOST_DIRECTORY || !entry->preopened) {
			continue;
		}

		size_t len = strcmp(entry->path, "/") ? strlen(entry->path) : 0;

		if (strncmp(entry->path, path, len) || (path[len] && path[len] != '/') || (best && len <= best_len)) {
			continue;
		}

		best = entry;
		best_len = len;
	}

	if (best) {
		*relative = path + best_len;

		while (**relative == '/') {
			(*relative)++;
		}

		if (!**relative) {
			*relative = ".";
		}
	}

	return best;
}

/* The location already has the descriptor and the path of the container */

static wasi_errno_t locate_locked(struct wasi_vfs *wasi, wasi_fd_t dirfd, const char *path, uint32_t path_len,
				  struct location *location)
{
	const struct fd_entry_vfs *dir = find_fd_locked(wasi, dirfd);

	if (!dir) {
		return dirfd == wasi->event_fd ? __WASI_EBADF : __WASI_ESUCCESS;
	}

	if (dir->type == FD_FILE) {
		return __WASI_ENOTDIR;
	}

	location->read_only = dir->read_only;

	int rc = ocre_vfs_join(dir->path, path, path_len, &location->full);
	if (rc) {
		/* Let WAMR find out what is wrong */

		if (dir->type == FD_HOST_DIRECTORY && rc != -ENOMEM) {
			return __WASI_ESUCCESS;
		}

		return rc == -EPERM ? __WASI_ENOTCAPABLE : to_wasi_errno(rc);
	}

	/* With a link to its own directory, each directory that is opened from the last one has a longer path */

	if (strlen(location->full) > MAX_PATH_SIZE) {
		return __WASI_ENAMETOOLONG;
	}

	enum ocre_vfs_place place = ocre_vfs_find(wasi->vfs, location->full, &location->mount, &location->relative);

	if (place == OCRE_VFS_INSIDE) {
		location->place = PLACE_VIRTUAL;
		return __WASI_ESUCCESS;
	}

	/* It can be in another directory of WAMR, for example when a directory of the host is mounted on it */

	const char *relative, *ignored;
	const struct fd_entry_vfs *preopen = find_preopen_locked(wasi, location->full, &relative);

	if (dir->type == FD_DIRECTORY || (preopen && preopen != find_preopen_locked(wasi, dir->path, &ignored))) {
		location->fd = preopen ? preopen->fd : -1;
		location->path = preopen ? relative : NULL;
		location->path_len = preopen ? strlen(relative) : 0;
		location->read_only = preopen && preopen->read_only;
	}

	if (place == OCRE_VFS_ABOVE) {
		location->place = PLACE_ABOVE;
	} else if (location->fd < 0) {
		location->place = PLACE_NOWHERE;
	}

	return __WASI_ESUCCESS;
}

static wasi_errno_t locate(struct wasi_vfs *wasi, wasi_fd_t dirfd, const char *path, uint32_t path_len,
			   struct location *location)
{
	if (!wasi) {
		*location = (struct location){.place = PLACE_HOST, .fd = dirfd, .path = path, .path_len = path_len};
		return __WASI_ESUCCESS;
	}

	*location = (struct location){.place = PLACE_NOWHERE, .fd = -1};

	if (path_len > MAX_PATH_SIZE) {
		return __WASI_ENAMETOOLONG;
	}

	/* Another thread of the container could change the path after it was checked, and before WAMR reads it */

	char *copy = malloc((size_t)path_len + 1);
	if (!copy) {
		return __WASI_ENOMEM;
	}

	memcpy(copy, path, path_len);
	copy[path_len] = '\0';

	location->place = PLACE_HOST;
	location->fd = dirfd;
	location->path = copy;
	location->path_len = path_len;

	pthread_mutex_lock(&wasi->lock);
	wasi_errno_t err = locate_locked(wasi, dirfd, copy, path_len, location);
	pthread_mutex_unlock(&wasi->lock);

	location->copy = copy;

	if (err) {
		free_location(location);
	}

	return err;
}

/* Takes the absolute path out of the location, for a directory that stays open. The block was allocated for the path
 * of the container, which can be much longer: "././././dev" is "/dev". */

static char *take_full(struct location *location)
{
	char *full = location->full;
	char *smaller = realloc(full, strlen(full) + 1);

	location->full = NULL;

	if (smaller) {
		return smaller;
	}

	return full;
}

/* The usual errors. A program that creates a directory often continues if it already exists. */

static wasi_errno_t answer_change(struct wasi_vfs *wasi, const struct location *location, wasi_errno_t answer)
{
	struct ocre_vfs_stat st;

	if (!ocre_vfs_is_read_only(location->mount) ||
	    (answer == __WASI_EEXIST && !ocre_vfs_path_stat(wasi->vfs, location->mount, location->relative, &st))) {
		return answer;
	}

	return __WASI_EROFS;
}

/* For the functions that change a path, which is only possible in the host */

static wasi_errno_t locate_to_change(struct wasi_vfs *wasi, wasi_fd_t dirfd, const char *path, uint32_t path_len,
				     wasi_errno_t virtual_answer, struct location *location)
{
	wasi_errno_t err = locate(wasi, dirfd, path, path_len, location);

	if (!err) {
		switch (location->place) {
			case PLACE_HOST:
				if (!location->read_only) {
					return __WASI_ESUCCESS;
				}

				err = __WASI_EROFS;
				break;
			case PLACE_NOWHERE:
				err = __WASI_EROFS;
				break;
			case PLACE_VIRTUAL:
				err = answer_change(wasi, location, virtual_answer);
				break;
			default:
				err = virtual_answer;
				break;
		}
	}

	free_location(location);

	return err;
}

/* Preopened directories */

WASI_FUNCTION(fd_prestat_get, (wasm_exec_env_t exec_env, wasi_fd_t fd, struct prestat_app *prestat))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);

	if (!wasi || fd != wasi->event_fd) {
		return host_fd_prestat_get(exec_env, fd, prestat);
	}

	struct location location;

	if (wasi->has_root || locate(wasi, fd, ".", 1, &location)) {
		return __WASI_EBADF;
	}

	free_location(&location);

	if (!is_valid(exec_env, prestat, sizeof(*prestat))) {
		return __WASI_EFAULT;
	}

	prestat->type = __WASI_PREOPENTYPE_DIR;
	prestat->name_len = 1;

	return __WASI_ESUCCESS;
}

WASI_FUNCTION(fd_prestat_dir_name, (wasm_exec_env_t exec_env, wasi_fd_t fd, char *path, uint32_t path_len))
{
	const struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);

	if (!wasi || fd != wasi->event_fd) {
		return host_fd_prestat_dir_name(exec_env, fd, path, path_len);
	}

	if (wasi->has_root) {
		return __WASI_EBADF;
	}

	if (path_len < 1) {
		return __WASI_EINVAL;
	}

	*path = '/';

	return __WASI_ESUCCESS;
}

/* Reading and writing */

struct transfer {
	void *data;
	size_t size;
	void *bounce;
	bool cut; /* Not everything fits into the buffer */
};

static bool get_piece(wasm_module_inst_t module_inst, const struct iovec_app *iovecs, uint32_t index, char **data,
		      size_t *size)
{
	/* Another thread can change it, so read it only once */

	struct iovec_app iovec = *(const volatile struct iovec_app *)&iovecs[index];

	if (!wasm_runtime_validate_app_addr(module_inst, iovec.offset, iovec.len)) {
		return false;
	}

	*data = wasm_runtime_addr_app_to_native(module_inst, iovec.offset);
	*size = iovec.len;

	return true;
}

/* The driver gets only one buffer for each read or write of the container */

static wasi_errno_t begin_transfer(wasm_exec_env_t exec_env, const struct iovec_app *iovecs, uint32_t count,
				   bool writing, struct transfer *transfer)
{
	wasm_module_inst_t module_inst = wasm_runtime_get_module_inst(exec_env);
	size_t pieces = 0;
	size_t total = 0;
	char *data;
	size_t size;

	*transfer = (struct transfer){0};

	if (count && !is_valid(exec_env, iovecs, (uint64_t)count * sizeof(*iovecs))) {
		return __WASI_EFAULT;
	}

	for (uint32_t i = 0; i < count; i++) {
		if (!get_piece(module_inst, iovecs, i, &data, &size)) {
			return __WASI_EFAULT;
		}

		if (!size) {
			continue;
		}

		if (!pieces++) {
			transfer->data = data;
			transfer->size = size;
		}

		const size_t room = MAX_BOUNCE_SIZE - total;

		transfer->cut = transfer->cut || (pieces > 1 && size > room);
		total += size < room ? size : room;
	}

	if (pieces <= 1 || transfer->size >= total) {
		return __WASI_ESUCCESS;
	}

	transfer->bounce = malloc(total);
	if (!transfer->bounce) {
		return __WASI_ENOMEM;
	}

	transfer->data = transfer->bounce;
	transfer->size = total;

	if (!writing) {
		return __WASI_ESUCCESS;
	}

	size_t done = 0;

	for (uint32_t i = 0; i < count && done < total; i++) {
		if (!get_piece(module_inst, iovecs, i, &data, &size)) {
			free(transfer->bounce);
			return __WASI_EFAULT;
		}

		size = size < total - done ? size : total - done;
		memcpy((char *)transfer->bounce + done, data, size);
		done += size;
	}

	transfer->size = done;

	return __WASI_ESUCCESS;
}

static wasi_errno_t end_transfer(wasm_exec_env_t exec_env, const struct iovec_app *iovecs, uint32_t count,
				 struct transfer *transfer, size_t read_size)
{
	wasm_module_inst_t module_inst = wasm_runtime_get_module_inst(exec_env);
	wasi_errno_t err = __WASI_ESUCCESS;
	size_t done = 0;

	for (uint32_t i = 0; transfer->bounce && i < count && done < read_size; i++) {
		char *data;
		size_t size;

		if (!get_piece(module_inst, iovecs, i, &data, &size)) {
			err = __WASI_EFAULT;
			break;
		}

		size = size < read_size - done ? size : read_size - done;
		memcpy(data, (char *)transfer->bounce + done, size);
		done += size;
	}

	free(transfer->bounce);

	return err;
}

/* offset is NULL to use the position of the file. Releases the entry. */

static wasi_errno_t transfer_file(struct wasi_vfs *wasi, wasm_exec_env_t exec_env, struct fd_entry_vfs *entry,
				  const struct iovec_app *iovecs, uint32_t count, bool writing, const uint64_t *offset,
				  uint32_t *done)
{
	bool nonblock = entry->flags & __WASI_FDFLAG_NONBLOCK;
	uint64_t position = offset ? *offset : entry->offset;
	struct transfer transfer;
	ssize_t rc = 0;
	wasi_errno_t err = __WASI_ESUCCESS;

	if (!is_valid(exec_env, done, sizeof(*done))) {
		err = __WASI_EFAULT;
		goto finish;
	}

	if (offset && entry->file_type != OCRE_VFS_REGULAR_FILE) {
		err = __WASI_ESPIPE;
		goto finish;
	}

	err = begin_transfer(exec_env, iovecs, count, writing, &transfer);
	if (err) {
		goto finish;
	}

	if (writing && !offset && (entry->flags & __WASI_FDFLAG_APPEND) && entry->file_type == OCRE_VFS_REGULAR_FILE) {
		struct ocre_vfs_stat st;

		rc = ocre_vfs_file_stat(entry->file, &st);
		position = st.size;
	}

	if (writing && transfer.cut && entry->file_type == OCRE_VFS_SOCKET_DGRAM) {
		/* A stream can write only a part. A datagram cannot. */

		rc = -EMSGSIZE;
	}

	if (rc >= 0 && transfer.size) {
		rc = writing ? ocre_vfs_write(entry->file, transfer.data, transfer.size, position, nonblock, exec_env)
			     : ocre_vfs_read(entry->file, transfer.data, transfer.size, position, nonblock, exec_env);
	}

	/* A driver with an error must not make us use what is after the buffer */

	if (rc > 0 && (size_t)rc > transfer.size) {
		rc = -EIO;
	}

	err = end_transfer(exec_env, iovecs, count, &transfer, !writing && rc > 0 ? rc : 0);
	if (rc < 0) {
		err = to_wasi_errno(rc);
	}

	if (err) {
		goto finish;
	}

	*done = (uint32_t)rc;

	if (!offset && entry->file_type == OCRE_VFS_REGULAR_FILE) {
		pthread_mutex_lock(&wasi->lock);

		struct fd_entry_vfs *current = find_fd_locked(wasi, entry->fd);
		if (current && current->file == entry->file) {
			current->offset = position + rc;
		}

		pthread_mutex_unlock(&wasi->lock);
	}

finish:
	ocre_vfs_put(entry->file);

	return leave_wasi_vfs(exec_env, err);
}

WASI_FUNCTION(fd_read,
	      (wasm_exec_env_t exec_env, wasi_fd_t fd, const struct iovec_app *iovecs, uint32_t count, uint32_t *done))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct fd_entry_vfs entry;

	switch (get_fd(wasi, fd, &entry)) {
		case KIND_FILE:
			return transfer_file(wasi, exec_env, &entry, iovecs, count, false, NULL, done);
		case KIND_DIRECTORY:
			return __WASI_EISDIR;
		case KIND_CLOSED:
			return __WASI_EBADF;
		default:
			return host_fd_read(exec_env, fd, iovecs, count, done);
	}
}

WASI_FUNCTION(fd_write,
	      (wasm_exec_env_t exec_env, wasi_fd_t fd, const struct iovec_app *iovecs, uint32_t count, uint32_t *done))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct fd_entry_vfs entry;

	switch (get_fd(wasi, fd, &entry)) {
		case KIND_FILE:
			return transfer_file(wasi, exec_env, &entry, iovecs, count, true, NULL, done);
		case KIND_DIRECTORY:
		case KIND_CLOSED:
			return __WASI_EBADF;
		default:
			return host_fd_write(exec_env, fd, iovecs, count, done);
	}
}

WASI_FUNCTION(fd_pread, (wasm_exec_env_t exec_env, wasi_fd_t fd, const struct iovec_app *iovecs, uint32_t count,
			 wasi_filesize_t offset, uint32_t *done))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct fd_entry_vfs entry;

	switch (get_fd(wasi, fd, &entry)) {
		case KIND_FILE:
			return transfer_file(wasi, exec_env, &entry, iovecs, count, false, &offset, done);
		case KIND_DIRECTORY:
			return __WASI_EISDIR;
		case KIND_CLOSED:
			return __WASI_EBADF;
		default:
			return host_fd_pread(exec_env, fd, iovecs, count, offset, done);
	}
}

WASI_FUNCTION(fd_pwrite, (wasm_exec_env_t exec_env, wasi_fd_t fd, const struct iovec_app *iovecs, uint32_t count,
			  wasi_filesize_t offset, uint32_t *done))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct fd_entry_vfs entry;

	switch (get_fd(wasi, fd, &entry)) {
		case KIND_FILE:
			return transfer_file(wasi, exec_env, &entry, iovecs, count, true, &offset, done);
		case KIND_DIRECTORY:
		case KIND_CLOSED:
			return __WASI_EBADF;
		default:
			return host_fd_pwrite(exec_env, fd, iovecs, count, offset, done);
	}
}

WASI_FUNCTION(sock_recv, (wasm_exec_env_t exec_env, wasi_fd_t fd, const struct iovec_app *iovecs, uint32_t count,
			  uint32_t flags, uint32_t *done, wasi_roflags_t *out_flags))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct fd_entry_vfs entry;

	switch (get_fd(wasi, fd, &entry)) {
		case KIND_FILE:
			break;
		case KIND_DIRECTORY:
			return __WASI_ENOTSOCK;
		case KIND_CLOSED:
			return __WASI_EBADF;
		default:
			return host_sock_recv(exec_env, fd, iovecs, count, flags, done, out_flags);
	}

	wasi_errno_t err = __WASI_ESUCCESS;

	if (entry.file_type != OCRE_VFS_SOCKET_STREAM && entry.file_type != OCRE_VFS_SOCKET_DGRAM) {
		err = __WASI_ENOTSOCK;
	} else if (flags) {
		err = __WASI_ENOTSUP;
	} else if (!is_valid(exec_env, out_flags, sizeof(*out_flags))) {
		err = __WASI_EFAULT;
	}

	if (err) {
		ocre_vfs_put(entry.file);
		return err;
	}

	*out_flags = 0;

	return transfer_file(wasi, exec_env, &entry, iovecs, count, false, NULL, done);
}

WASI_FUNCTION(sock_send, (wasm_exec_env_t exec_env, wasi_fd_t fd, const struct iovec_app *iovecs, uint32_t count,
			  uint32_t flags, uint32_t *done))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct fd_entry_vfs entry;

	switch (get_fd(wasi, fd, &entry)) {
		case KIND_FILE:
			break;
		case KIND_DIRECTORY:
			return __WASI_ENOTSOCK;
		case KIND_CLOSED:
			return __WASI_EBADF;
		default:
			return host_sock_send(exec_env, fd, iovecs, count, flags, done);
	}

	if (entry.file_type != OCRE_VFS_SOCKET_STREAM && entry.file_type != OCRE_VFS_SOCKET_DGRAM) {
		ocre_vfs_put(entry.file);
		return __WASI_ENOTSOCK;
	}

	return transfer_file(wasi, exec_env, &entry, iovecs, count, true, NULL, done);
}

/* Only to reserve the numbers before the container gets its first descriptor */

WASI_FUNCTION(sock_open, (wasm_exec_env_t exec_env, wasi_fd_t pool, uint32_t family, uint32_t type, wasi_fd_t *fd))
{
	enter_wasi_vfs(exec_env);

	return host_sock_open(exec_env, pool, family, type, fd);
}

WASI_FUNCTION(sock_accept, (wasm_exec_env_t exec_env, wasi_fd_t fd, uint32_t flags, wasi_fd_t *new_fd))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct fd_entry_vfs entry;
	wasi_errno_t err = __WASI_EFAULT;

	switch (get_fd(wasi, fd, &entry)) {
		case KIND_FILE:
			break;
		case KIND_DIRECTORY:
			return __WASI_ENOTSOCK;
		case KIND_CLOSED:
			return __WASI_EBADF;
		default:
			return host_sock_accept(exec_env, fd, flags, new_fd);
	}

	if (is_valid(exec_env, new_fd, sizeof(*new_fd))) {
		struct fd_entry_vfs client = {
			.type = FD_FILE,
			.file_type = OCRE_VFS_SOCKET_STREAM,
			.inode = entry.inode,
			.flags = flags & __WASI_FDFLAG_NONBLOCK,
		};
		int rc = reserve_fd(wasi);

		if (!rc) {
			rc = ocre_vfs_accept(entry.file, entry.flags & __WASI_FDFLAG_NONBLOCK, exec_env, &client.file);

			if (rc) {
				cancel_reserved(wasi);
			} else {
				*new_fd = add_reserved(wasi, &client);
			}
		}

		err = to_wasi_errno(rc);
	}

	ocre_vfs_put(entry.file);

	return leave_wasi_vfs(exec_env, err);
}

WASI_FUNCTION(sock_shutdown, (wasm_exec_env_t exec_env, wasi_fd_t fd, uint32_t how))
{
	struct fd_entry_vfs entry;

	switch (get_fd(enter_wasi_vfs(exec_env), fd, &entry)) {
		case KIND_FILE:
			break;
		case KIND_DIRECTORY:
			return __WASI_ENOTSOCK;
		case KIND_CLOSED:
			return __WASI_EBADF;
		default:
			return host_sock_shutdown(exec_env, fd, how);
	}

	int rc = ocre_vfs_shutdown(entry.file, (how & __WASI_SHUT_RD ? OCRE_VFS_READ : 0) |
						       (how & __WASI_SHUT_WR ? OCRE_VFS_WRITE : 0));
	ocre_vfs_put(entry.file);

	return to_wasi_errno(rc);
}

/* Position */

WASI_FUNCTION(fd_seek, (wasm_exec_env_t exec_env, wasi_fd_t fd, wasi_filedelta_t delta, uint32_t whence,
			wasi_filesize_t *new_offset))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct fd_entry_vfs entry;
	wasi_errno_t err = __WASI_ESUCCESS;
	int64_t base = 0;

	switch (get_fd(wasi, fd, &entry)) {
		case KIND_FILE:
			break;
		case KIND_DIRECTORY:
		case KIND_CLOSED:
			return __WASI_EBADF;
		default:
			return host_fd_seek(exec_env, fd, delta, whence, new_offset);
	}

	if (!is_valid(exec_env, new_offset, sizeof(*new_offset))) {
		err = __WASI_EFAULT;
	} else if (entry.file_type != OCRE_VFS_REGULAR_FILE) {
		err = __WASI_ESPIPE;
	} else if (whence == __WASI_WHENCE_CUR) {
		base = (int64_t)entry.offset;
	} else if (whence == __WASI_WHENCE_END) {
		struct ocre_vfs_stat st;

		err = to_wasi_errno(ocre_vfs_file_stat(entry.file, &st));
		base = (int64_t)st.size;
	} else if (whence != __WASI_WHENCE_SET) {
		err = __WASI_EINVAL;
	}

	if (!err && (delta > 0 ? base > INT64_MAX - delta : base + delta < 0)) {
		err = __WASI_EINVAL;
	}

	if (!err) {
		pthread_mutex_lock(&wasi->lock);

		struct fd_entry_vfs *current = find_fd_locked(wasi, fd);
		if (current && current->file == entry.file) {
			current->offset = (uint64_t)(base + delta);
		}

		pthread_mutex_unlock(&wasi->lock);

		*new_offset = (uint64_t)(base + delta);
	}

	ocre_vfs_put(entry.file);

	return err;
}

WASI_FUNCTION(fd_tell, (wasm_exec_env_t exec_env, wasi_fd_t fd, wasi_filesize_t *offset))
{
	struct fd_entry_vfs entry;

	switch (get_fd(enter_wasi_vfs(exec_env), fd, &entry)) {
		case KIND_FILE:
			break;
		case KIND_DIRECTORY:
		case KIND_CLOSED:
			return __WASI_EBADF;
		default:
			return host_fd_tell(exec_env, fd, offset);
	}

	ocre_vfs_put(entry.file);

	if (!is_valid(exec_env, offset, sizeof(*offset))) {
		return __WASI_EFAULT;
	}

	if (entry.file_type != OCRE_VFS_REGULAR_FILE) {
		return __WASI_ESPIPE;
	}

	*offset = entry.offset;

	return __WASI_ESUCCESS;
}

/* Information */

static wasi_rights_t file_rights(const struct fd_entry_vfs *entry)
{
	wasi_rights_t rights =
		entry->file_type == OCRE_VFS_REGULAR_FILE ? RIGHTS_REGULAR_FILE_BASE : RIGHTS_SOCKET_BASE;

	/* Without this, the C library thinks that all the character devices are terminals */

	if (entry->file_type == OCRE_VFS_CHARACTER_DEVICE) {
		rights |= __WASI_RIGHT_FD_TELL;
	}

	if (!(entry->file->flags & OCRE_VFS_READ)) {
		rights &= ~(wasi_rights_t)__WASI_RIGHT_FD_READ;
	}

	if (!(entry->file->flags & OCRE_VFS_WRITE)) {
		rights &= ~(wasi_rights_t)__WASI_RIGHT_FD_WRITE;
	}

	return rights;
}

static wasi_errno_t (*host_fd_fdstat_get)(wasm_exec_env_t exec_env, wasi_fd_t fd, wasi_fdstat_t *stat);

/* The C library does not ask for the rights that the directory does not have. Then open() would work, and write() fail.
 * Do not tell that they are missing, so that open() can fail. */

static wasi_errno_t get_host_fdstat(struct wasi_vfs *wasi, wasm_exec_env_t exec_env, wasi_fd_t fd, wasi_fdstat_t *stat)
{
	wasi_errno_t err = host_fd_fdstat_get(exec_env, fd, stat);

	if (!err && wasi) {
		pthread_mutex_lock(&wasi->lock);

		const struct fd_entry_vfs *entry = find_fd_locked(wasi, fd);
		if (entry && entry->read_only) {
			stat->fs_rights_base |= RIGHTS_TO_CHANGE & RIGHTS_DIRECTORY_BASE;
			stat->fs_rights_inheriting |= RIGHTS_TO_CHANGE & RIGHTS_DIRECTORY_INHERITING;
		}

		pthread_mutex_unlock(&wasi->lock);
	}

	return err;
}

WASI_FUNCTION(fd_fdstat_get, (wasm_exec_env_t exec_env, wasi_fd_t fd, wasi_fdstat_t *stat))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct fd_entry_vfs entry;
	wasi_fdstat_t result = {0};

	switch (get_fd(wasi, fd, &entry)) {
		case KIND_FILE:
			result.fs_filetype = to_wasi_type(entry.file_type);
			result.fs_flags = entry.flags;
			result.fs_rights_base = file_rights(&entry);
			ocre_vfs_put(entry.file);
			break;
		case KIND_DIRECTORY:
			result.fs_filetype = __WASI_FILETYPE_DIRECTORY;
			result.fs_rights_base = RIGHTS_DIRECTORY_BASE;
			result.fs_rights_inheriting = RIGHTS_DIRECTORY_INHERITING;
			break;
		case KIND_CLOSED:
			return __WASI_EBADF;
		default:
			return get_host_fdstat(wasi, exec_env, fd, stat);
	}

	if (!is_valid(exec_env, stat, sizeof(*stat))) {
		return __WASI_EFAULT;
	}

	*stat = result;

	return __WASI_ESUCCESS;
}

WASI_FUNCTION(fd_fdstat_set_flags, (wasm_exec_env_t exec_env, wasi_fd_t fd, uint32_t flags))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	wasi_errno_t answer;

	if (!answer_fd(exec_env, fd, __WASI_ESUCCESS, __WASI_ESUCCESS, &answer)) {
		return host_fd_fdstat_set_flags(exec_env, fd, flags);
	}

	pthread_mutex_lock(&wasi->lock);

	struct fd_entry_vfs *entry = find_fd_locked(wasi, fd);
	if (entry && entry->type == FD_FILE) {
		entry->flags = flags & (__WASI_FDFLAG_APPEND | __WASI_FDFLAG_NONBLOCK);
	}

	pthread_mutex_unlock(&wasi->lock);

	return answer;
}

WASI_FUNCTION(fd_filestat_get, (wasm_exec_env_t exec_env, wasi_fd_t fd, wasi_filestat_t *stat))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct fd_entry_vfs entry;
	struct ocre_vfs_stat st = {.type = OCRE_VFS_DIRECTORY};
	uint64_t inode = DEVICE_ID;
	int rc = 0;

	switch (get_fd(wasi, fd, &entry)) {
		case KIND_FILE:
			/* A driver can change the type after connecting, but not for a file that is open */

			rc = ocre_vfs_file_stat(entry.file, &st);
			st.type = entry.file_type;
			inode = entry.inode;
			ocre_vfs_put(entry.file);
			break;
		case KIND_DIRECTORY: {
			struct location location;
			wasi_errno_t err = locate(wasi, fd, ".", 1, &location);

			if (err) {
				return err;
			}

			inode = to_inode(location.full);
			free_location(&location);
			break;
		}
		case KIND_CLOSED:
			return __WASI_EBADF;
		default:
			return host_fd_filestat_get(exec_env, fd, stat);
	}

	if (rc) {
		return to_wasi_errno(rc);
	}

	if (!is_valid(exec_env, stat, sizeof(*stat))) {
		return __WASI_EFAULT;
	}

	to_wasi_stat(&st, inode, stat);

	return __WASI_ESUCCESS;
}

/* Saves a virtual file. Returns false for a file of the runtime engine. */

static bool sync_fd(wasm_exec_env_t exec_env, wasi_fd_t fd, wasi_errno_t *answer)
{
	struct fd_entry_vfs entry;

	switch (get_fd(enter_wasi_vfs(exec_env), fd, &entry)) {
		case KIND_FILE:
			*answer = to_wasi_errno(ocre_vfs_sync(entry.file));
			ocre_vfs_put(entry.file);
			return true;
		case KIND_DIRECTORY:
			*answer = __WASI_ESUCCESS;
			return true;
		case KIND_CLOSED:
			*answer = __WASI_EBADF;
			return true;
		default:
			return false;
	}
}

WASI_FUNCTION(fd_datasync, (wasm_exec_env_t exec_env, wasi_fd_t fd))
{
	wasi_errno_t answer;

	return sync_fd(exec_env, fd, &answer) ? answer : host_fd_datasync(exec_env, fd);
}

WASI_FUNCTION(fd_sync, (wasm_exec_env_t exec_env, wasi_fd_t fd))
{
	wasi_errno_t answer;

	return sync_fd(exec_env, fd, &answer) ? answer : host_fd_sync(exec_env, fd);
}

/* Functions that do not do anything for virtual files */

WASI_FUNCTION(fd_fdstat_set_rights,
	      (wasm_exec_env_t exec_env, wasi_fd_t fd, wasi_rights_t base, wasi_rights_t inheriting))
{
	wasi_errno_t answer;

	return answer_fd(exec_env, fd, __WASI_ENOTSUP, __WASI_ENOTSUP, &answer)
		       ? answer
		       : host_fd_fdstat_set_rights(exec_env, fd, base, inheriting);
}

WASI_FUNCTION(fd_advise,
	      (wasm_exec_env_t exec_env, wasi_fd_t fd, wasi_filesize_t offset, wasi_filesize_t len, uint32_t advice))
{
	wasi_errno_t answer;

	return answer_fd(exec_env, fd, __WASI_ESUCCESS, __WASI_EBADF, &answer)
		       ? answer
		       : host_fd_advise(exec_env, fd, offset, len, advice);
}

WASI_FUNCTION(fd_allocate, (wasm_exec_env_t exec_env, wasi_fd_t fd, wasi_filesize_t offset, wasi_filesize_t len))
{
	wasi_errno_t answer;

	return answer_fd(exec_env, fd, __WASI_ENOTSUP, __WASI_EBADF, &answer)
		       ? answer
		       : host_fd_allocate(exec_env, fd, offset, len);
}

WASI_FUNCTION(fd_filestat_set_size, (wasm_exec_env_t exec_env, wasi_fd_t fd, wasi_filesize_t size))
{
	struct fd_entry_vfs entry;
	int rc;

	switch (get_fd(enter_wasi_vfs(exec_env), fd, &entry)) {
		case KIND_FILE:
			rc = ocre_vfs_truncate(entry.file, size);
			ocre_vfs_put(entry.file);
			return to_wasi_errno(rc);
		case KIND_DIRECTORY:
		case KIND_CLOSED:
			return __WASI_EBADF;
		default:
			return host_fd_filestat_set_size(exec_env, fd, size);
	}
}

WASI_FUNCTION(fd_filestat_set_times,
	      (wasm_exec_env_t exec_env, wasi_fd_t fd, wasi_timestamp_t atim, wasi_timestamp_t mtim, uint32_t flags))
{
	wasi_errno_t answer;

	return answer_fd(exec_env, fd, __WASI_EPERM, __WASI_EPERM, &answer)
		       ? answer
		       : host_fd_filestat_set_times(exec_env, fd, atim, mtim, flags);
}

/* Closing */

WASI_FUNCTION(fd_close, (wasm_exec_env_t exec_env, wasi_fd_t fd))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);

	if (!wasi) {
		return host_fd_close(exec_env, fd);
	}

	pthread_mutex_lock(&wasi->lock);

	struct fd_entry_vfs *found = find_fd_locked(wasi, fd);
	struct fd_entry_vfs entry = {0};

	if (found) {
		entry = *found;
		remove_fd_locked(wasi, found);
	}

	pthread_mutex_unlock(&wasi->lock);

	if (!found && fd == wasi->event_fd) {
		return __WASI_EBADF;
	}

	bool close_host = !found || entry.type == FD_HOST_DIRECTORY || (entry.over_host_fd && fd != wasi->event_fd);

	if (found) {
		release_fd(&entry);
	}

	return close_host ? host_fd_close(exec_env, fd) : __WASI_ESUCCESS;
}

/* Like dup2() and closing from. Used by freopen(). */

WASI_FUNCTION(fd_renumber, (wasm_exec_env_t exec_env, wasi_fd_t from, wasi_fd_t to))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct fd_entry_vfs replaced = {0};
	wasi_errno_t err = __WASI_ESUCCESS;

	if (!wasi) {
		return host_fd_renumber(exec_env, from, to);
	}

	pthread_mutex_lock(&wasi->lock);

	struct fd_entry_vfs *from_entry = find_fd_locked(wasi, from);
	struct fd_entry_vfs *to_entry = find_fd_locked(wasi, to);
	bool from_virtual = from_entry && from_entry->type != FD_HOST_DIRECTORY;
	bool to_virtual = to_entry && to_entry->type != FD_HOST_DIRECTORY;
	bool to_is_host = !to_virtual || to_entry->over_host_fd;

	if ((!from_entry && from == wasi->event_fd) || (!to_entry && to == wasi->event_fd)) {
		err = __WASI_EBADF;
	} else if (from == to) {
		wasi_fdstat_t stat;

		if (!from_virtual) {
			err = wasmtime_ssp_fd_fdstat_get(exec_env, get_fd_table(exec_env), from, &stat);
		}
	} else if (from_virtual) {
		wasi_fdstat_t stat;

		/* Leave the file of WAMR open, but hidden, so that it does not use the same number again */

		if (!to_virtual) {
			err = wasmtime_ssp_fd_fdstat_get(exec_env, get_fd_table(exec_env), to, &stat);
		}

		if (!err && from_entry->over_host_fd && from != wasi->event_fd) {
			err = wasmtime_ssp_fd_close(
				exec_env, get_fd_table(exec_env),
				wasm_runtime_get_wasi_ctx(wasm_runtime_get_module_inst(exec_env))->prestats, from);
		}

		if (!err) {
			from_entry->fd = to;
			from_entry->over_host_fd = to_is_host || to == wasi->event_fd;

			if (to_entry) {
				replaced = *to_entry;
				remove_fd_locked(wasi, to_entry);
			}
		}
	} else if (!to_is_host || to == wasi->event_fd) {
		/* WAMR cannot use this number */

		err = __WASI_ENOTSUP;
	} else {
		err = host_fd_renumber(exec_env, from, to);

		if (!err) {
			if (from_entry) {
				from_entry->fd = to;
			}

			if (to_entry) {
				replaced = *to_entry;
				remove_fd_locked(wasi, to_entry);
			}
		}
	}

	pthread_mutex_unlock(&wasi->lock);

	release_fd(&replaced);

	return err;
}

/* Paths */

static wasi_errno_t open_virtual(struct wasi_vfs *wasi, wasm_exec_env_t exec_env, struct location *location,
				 uint32_t oflags, wasi_rights_t rights, wasi_fdflags_t fdflags, wasi_fd_t *fd)
{
	struct ocre_vfs_stat st = {.type = OCRE_VFS_DIRECTORY};
	struct fd_entry_vfs entry = {.inode = to_inode(location->full)};
	int rc = 0;

	if (location->place == PLACE_VIRTUAL) {
		rc = ocre_vfs_path_stat(wasi->vfs, location->mount, location->relative, &st);
	}

	if (rc == -ENOENT && (oflags & __WASI_O_CREAT)) {
		st.type = OCRE_VFS_REGULAR_FILE;
		rc = 0;
	} else if (!rc && (oflags & __WASI_O_CREAT) && (oflags & __WASI_O_EXCL)) {
		rc = -EEXIST;
	}

	if (!rc && st.type == OCRE_VFS_DIRECTORY) {
		if (oflags & (__WASI_O_CREAT | __WASI_O_TRUNC) ||
		    ((rights & __WASI_RIGHT_FD_WRITE) && !(oflags & __WASI_O_DIRECTORY))) {
			rc = -EISDIR;
		}

		entry.type = FD_DIRECTORY;
		rc = rc ? rc : reserve_fd(wasi);
	} else if (!rc && (oflags & __WASI_O_DIRECTORY)) {
		rc = -ENOTDIR;
	} else if (!rc) {
		int flags = ((rights & __WASI_RIGHT_FD_READ) ? OCRE_VFS_READ : 0) |
			    ((rights & __WASI_RIGHT_FD_WRITE) ? OCRE_VFS_WRITE : 0) |
			    ((oflags & __WASI_O_CREAT) ? OCRE_VFS_CREATE : 0) |
			    ((oflags & __WASI_O_TRUNC) ? OCRE_VFS_TRUNC : 0) |
			    ((fdflags & __WASI_FDFLAG_APPEND) ? OCRE_VFS_APPEND : 0);

		entry.type = FD_FILE;
		entry.file_type = st.type;
		entry.flags = fdflags & (__WASI_FDFLAG_APPEND | __WASI_FDFLAG_NONBLOCK);
		rc = reserve_fd(wasi);

		if (!rc) {
			rc = ocre_vfs_open(wasi->vfs, location->mount, location->relative, flags,
					   fdflags & __WASI_FDFLAG_NONBLOCK, exec_env, &entry.file);

			if (rc) {
				cancel_reserved(wasi);
			}
		}
	}

	if (rc) {
		return to_wasi_errno(rc);
	}

	if (entry.type == FD_DIRECTORY) {
		entry.path = take_full(location);
	}

	*fd = add_reserved(wasi, &entry);

	return __WASI_ESUCCESS;
}

static wasi_errno_t (*host_path_open)(wasm_exec_env_t exec_env, wasi_fd_t dirfd, uint32_t dirflags, const char *path,
				      uint32_t path_len, uint32_t oflags, wasi_rights_t base, wasi_rights_t inheriting,
				      uint32_t fdflags, wasi_fd_t *fd);

/* WAMR does not allow changes in a read-only directory. This only makes sure that the errors are the usual ones, and
 * does not ask WAMR for rights that the directory does not have. */

static wasi_errno_t open_host(wasm_exec_env_t exec_env, const struct location *location, uint32_t dirflags,
			      uint32_t oflags, wasi_rights_t base, wasi_rights_t inheriting, uint32_t fdflags,
			      wasi_fd_t *fd)
{
	bool create = oflags & __WASI_O_CREAT;

	if (location->read_only) {
		if ((oflags & __WASI_O_TRUNC) || (create && (oflags & __WASI_O_EXCL)) ||
		    ((base & __WASI_RIGHT_FD_WRITE) && !(oflags & __WASI_O_DIRECTORY))) {
			return __WASI_EROFS;
		}

		oflags &= ~(uint32_t)__WASI_O_CREAT;
		base &= ~RIGHTS_TO_CHANGE;
		inheriting &= ~RIGHTS_TO_CHANGE;
	}

	/* Not with the function for the container, because fd is not in its memory */

	wasi_errno_t err =
		wasmtime_ssp_path_open(exec_env, get_fd_table(exec_env), location->fd, dirflags, location->path,
				       location->path_len, oflags, base, inheriting, fdflags, fd);

	return location->read_only && create && err == __WASI_ENOENT ? __WASI_EROFS : err;
}

/* If a directory was opened, remember its path */

static wasi_errno_t track_directory(struct wasi_vfs *wasi, wasm_exec_env_t exec_env, struct location *location,
				    wasi_fd_t fd)
{
	wasi_fdstat_t stat;

	if (!location->full || wasmtime_ssp_fd_fdstat_get(exec_env, get_fd_table(exec_env), fd, &stat) ||
	    stat.fs_filetype != __WASI_FILETYPE_DIRECTORY) {
		return __WASI_ESUCCESS;
	}

	struct fd_entry_vfs entry = {
		.fd = fd,
		.type = FD_HOST_DIRECTORY,
		.read_only = location->read_only,
		.path = take_full(location),
	};

	int rc = add_directory_fd(wasi, &entry);
	if (rc) {
		host_fd_close(exec_env, fd);
	}

	return to_wasi_errno(rc);
}

WASI_FUNCTION(path_open,
	      (wasm_exec_env_t exec_env, wasi_fd_t dirfd, uint32_t dirflags, const char *path, uint32_t path_len,
	       uint32_t oflags, wasi_rights_t base, wasi_rights_t inheriting, uint32_t fdflags, wasi_fd_t *fd))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct location location;

	if (!wasi) {
		return host_path_open(exec_env, dirfd, dirflags, path, path_len, oflags, base, inheriting, fdflags, fd);
	}

	if (!is_valid(exec_env, fd, sizeof(*fd))) {
		return __WASI_EFAULT;
	}

	/* Another thread of the container could change it in its memory, so it is only written there at the end */

	wasi_fd_t opened = -1;
	wasi_errno_t err = locate(wasi, dirfd, path, path_len, &location);

	if (!err) {
		switch (location.place) {
			case PLACE_NOWHERE:
				err = oflags & __WASI_O_CREAT ? __WASI_EROFS : __WASI_ENOENT;
				break;
			case PLACE_VIRTUAL:
				err = open_virtual(wasi, exec_env, &location, oflags, base, fdflags, &opened);
				break;
			case PLACE_ABOVE:
				/* Use the directory of the host if it exists, to see also what it has */

				err = __WASI_ENOENT;
				if (location.fd >= 0 && !(oflags & (__WASI_O_CREAT | __WASI_O_TRUNC))) {
					err = open_host(exec_env, &location, dirflags, oflags | __WASI_O_DIRECTORY,
							base, inheriting, fdflags, &opened);
				}

				err = err ? open_virtual(wasi, exec_env, &location, oflags, base, fdflags, &opened)
					  : track_directory(wasi, exec_env, &location, opened);
				break;
			default:
				err = open_host(exec_env, &location, dirflags, oflags, base, inheriting, fdflags,
						&opened);
				if (!err) {
					err = track_directory(wasi, exec_env, &location, opened);
				}
				break;
		}
	}

	*fd = err ? (wasi_fd_t)-1 : opened;

	free_location(&location);

	return leave_wasi_vfs(exec_env, err);
}

WASI_FUNCTION(path_filestat_get, (wasm_exec_env_t exec_env, wasi_fd_t dirfd, uint32_t flags, const char *path,
				  uint32_t path_len, wasi_filestat_t *stat))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct ocre_vfs_stat st = {.type = OCRE_VFS_DIRECTORY};
	struct location location;

	if (!is_valid(exec_env, stat, sizeof(*stat))) {
		return __WASI_EFAULT;
	}

	wasi_errno_t err = locate(wasi, dirfd, path, path_len, &location);

	if (!err) {
		switch (location.place) {
			case PLACE_NOWHERE:
				err = __WASI_ENOENT;
				break;
			case PLACE_VIRTUAL:
				err = to_wasi_errno(
					ocre_vfs_path_stat(wasi->vfs, location.mount, location.relative, &st));
				if (!err) {
					to_wasi_stat(&st, to_inode(location.full), stat);
				}
				break;
			case PLACE_ABOVE:
				if (location.fd < 0 ||
				    host_path_filestat_get(exec_env, location.fd, flags, location.path,
							   location.path_len, stat) ||
				    stat->st_filetype != __WASI_FILETYPE_DIRECTORY) {
					to_wasi_stat(&st, to_inode(location.full), stat);
				}
				break;
			default:
				err = host_path_filestat_get(exec_env, location.fd, flags, location.path,
							     location.path_len, stat);
				break;
		}
	}

	free_location(&location);

	return err;
}

WASI_FUNCTION(path_readlink, (wasm_exec_env_t exec_env, wasi_fd_t dirfd, const char *path, uint32_t path_len, char *buf,
			      uint32_t buf_len, uint32_t *used))
{
	struct location location;
	wasi_errno_t err = locate(enter_wasi_vfs(exec_env), dirfd, path, path_len, &location);

	if (!err) {
		switch (location.place) {
			case PLACE_NOWHERE:
				err = __WASI_ENOENT;
				break;
			case PLACE_HOST:
				err = host_path_readlink(exec_env, location.fd, location.path, location.path_len, buf,
							 buf_len, used);
				break;
			default:
				err = __WASI_EINVAL;
				break;
		}
	}

	free_location(&location);

	return err;
}

WASI_FUNCTION(path_create_directory, (wasm_exec_env_t exec_env, wasi_fd_t dirfd, const char *path, uint32_t path_len))
{
	struct location location;
	wasi_errno_t err = locate_to_change(enter_wasi_vfs(exec_env), dirfd, path, path_len, __WASI_EEXIST, &location);

	if (!err) {
		err = host_path_create_directory(exec_env, location.fd, location.path, location.path_len);
		free_location(&location);
	}

	return err;
}

WASI_FUNCTION(path_unlink_file, (wasm_exec_env_t exec_env, wasi_fd_t dirfd, const char *path, uint32_t path_len))
{
	struct location location;
	wasi_errno_t err = locate_to_change(enter_wasi_vfs(exec_env), dirfd, path, path_len, __WASI_EBUSY, &location);

	if (!err) {
		err = host_path_unlink_file(exec_env, location.fd, location.path, location.path_len);
		free_location(&location);
	}

	return err;
}

WASI_FUNCTION(path_remove_directory, (wasm_exec_env_t exec_env, wasi_fd_t dirfd, const char *path, uint32_t path_len))
{
	struct location location;
	wasi_errno_t err = locate_to_change(enter_wasi_vfs(exec_env), dirfd, path, path_len, __WASI_EBUSY, &location);

	if (!err) {
		err = host_path_remove_directory(exec_env, location.fd, location.path, location.path_len);
		free_location(&location);
	}

	return err;
}

WASI_FUNCTION(path_filestat_set_times,
	      (wasm_exec_env_t exec_env, wasi_fd_t dirfd, uint32_t flags, const char *path, uint32_t path_len,
	       wasi_timestamp_t atim, wasi_timestamp_t mtim, uint32_t fstflags))
{
	struct location location;
	wasi_errno_t err = locate_to_change(enter_wasi_vfs(exec_env), dirfd, path, path_len, __WASI_EPERM, &location);

	if (!err) {
		err = host_path_filestat_set_times(exec_env, location.fd, flags, location.path, location.path_len, atim,
						   mtim, fstflags);
		free_location(&location);
	}

	return err;
}

WASI_FUNCTION(path_symlink, (wasm_exec_env_t exec_env, const char *target, uint32_t target_len, wasi_fd_t dirfd,
			     const char *path, uint32_t path_len))
{
	struct location location;
	wasi_errno_t err = locate_to_change(enter_wasi_vfs(exec_env), dirfd, path, path_len, __WASI_EEXIST, &location);

	if (!err) {
		err = host_path_symlink(exec_env, target, target_len, location.fd, location.path, location.path_len);
		free_location(&location);
	}

	return err;
}

WASI_FUNCTION(path_rename, (wasm_exec_env_t exec_env, wasi_fd_t old_dirfd, const char *old_path, uint32_t old_path_len,
			    wasi_fd_t new_dirfd, const char *new_path, uint32_t new_path_len))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct location from, to;
	wasi_errno_t err = locate_to_change(wasi, old_dirfd, old_path, old_path_len, __WASI_EBUSY, &from);

	if (err) {
		return err;
	}

	err = locate_to_change(wasi, new_dirfd, new_path, new_path_len, __WASI_EBUSY, &to);
	if (!err) {
		err = host_path_rename(exec_env, from.fd, from.path, from.path_len, to.fd, to.path, to.path_len);
		free_location(&to);
	}

	free_location(&from);

	return err;
}

WASI_FUNCTION(path_link, (wasm_exec_env_t exec_env, wasi_fd_t old_dirfd, uint32_t old_flags, const char *old_path,
			  uint32_t old_path_len, wasi_fd_t new_dirfd, const char *new_path, uint32_t new_path_len))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct location from, to;
	wasi_errno_t err = locate_to_change(wasi, old_dirfd, old_path, old_path_len, __WASI_EXDEV, &from);

	if (err) {
		return err;
	}

	err = locate_to_change(wasi, new_dirfd, new_path, new_path_len, __WASI_EEXIST, &to);
	if (!err) {
		err = host_path_link(exec_env, from.fd, old_flags, from.path, from.path_len, to.fd, to.path,
				     to.path_len);
		free_location(&to);
	}

	free_location(&from);

	return err;
}

/* Listing directories: first the virtual entries, and then the ones of the host, if the directory also exists there */

struct dir_buffer {
	char *data;
	size_t size;
	size_t used;
};

/* If the last entry does not fit, it is cut. The C library asks for it again. Returns false when it is full. */

static bool put_dirent(struct dir_buffer *buffer, uint64_t next, uint64_t inode, wasi_filetype_t type, const char *name,
		       size_t name_len)
{
	__wasi_dirent_t dirent;

	memset(&dirent, 0, sizeof(dirent));
	dirent.d_next = next;
	dirent.d_ino = inode;
	dirent.d_namlen = name_len;
	dirent.d_type = type;

	const struct {
		const void *data;
		size_t size;
	} parts[] = {{&dirent, sizeof(dirent)}, {name, name_len}};

	for (int i = 0; i < 2; i++) {
		size_t left = buffer->size - buffer->used;
		size_t size = parts[i].size < left ? parts[i].size : left;

		memcpy(buffer->data + buffer->used, parts[i].data, size);
		buffer->used += size;
	}

	return buffer->used < buffer->size;
}

static bool is_dots(const char *name, size_t len)
{
	return (len == 1 && name[0] == '.') || (len == 2 && name[0] == '.' && name[1] == '.');
}

/* Finds the virtual entry with this index. The entries of a driver are after what is mounted on its directory. */

static int get_virtual_dirent(struct wasi_vfs *wasi, const struct location *location, bool with_dots,
			      unsigned int index, char *name, size_t size, bool *hidden)
{
	*hidden = false;

	if (with_dots) {
		if (index < 2) {
			strcpy(name, index ? ".." : ".");
			return 0;
		}

		index -= 2;
	}

	unsigned int mounted = 0;
	int rc;

	while (!(rc = ocre_vfs_child(wasi->vfs, location->full, mounted, name, size))) {
		if (mounted++ == index) {
			return 0;
		}
	}

	if (rc != -ENOENT || location->place != PLACE_VIRTUAL) {
		return rc;
	}

	rc = ocre_vfs_readdir(wasi->vfs, location->mount, location->relative, index - mounted, name, size);
	if (!rc) {
		*hidden = ocre_vfs_has_child(wasi->vfs, location->full, name, strlen(name)) ||
			  is_dots(name, strlen(name));
	}

	return rc == -ENOTDIR ? -ENOENT : rc;
}

static void put_virtual_name(struct wasi_vfs *wasi, const struct location *location, uint64_t next, const char *name,
			     struct dir_buffer *buffer)
{
	struct ocre_vfs_stat st = {.type = OCRE_VFS_DIRECTORY};
	uint64_t inode = 1;
	char *full;

	if (!is_dots(name, strlen(name)) && !ocre_vfs_join(location->full, name, strlen(name), &full)) {
		const struct ocre_vfs_mount *mount;
		const char *relative;

		if (ocre_vfs_find(wasi->vfs, full, &mount, &relative) == OCRE_VFS_INSIDE) {
			ocre_vfs_path_stat(wasi->vfs, mount, relative, &st);
		}

		inode = st.id ? st.id : to_inode(full);
		free(full);
	} else {
		inode = to_inode(location->full);
	}

	put_dirent(buffer, next, inode, to_wasi_type(st.type), name, strlen(name));
}

static wasi_errno_t put_host_dirents(struct wasi_vfs *wasi, wasm_exec_env_t exec_env, wasi_fd_t fd,
				     const struct location *location, uint64_t cookie, struct dir_buffer *buffer)
{
	wasi_errno_t err = __WASI_ESUCCESS;

	/* As large as what is asked for, so that this is usually one call. On Zephyr, WAMR cannot continue to read a
	 * directory in another one.
	 */

	size_t chunk_size = buffer->size < MAX_BOUNCE_SIZE ? buffer->size : MAX_BOUNCE_SIZE;

	/* At least one entry has to fit */

	chunk_size = chunk_size > MIN_DIR_SIZE ? chunk_size : MIN_DIR_SIZE;
	bool more = true;

	char *chunk = malloc(chunk_size);
	if (!chunk) {
		return __WASI_ENOMEM;
	}

	while (more && buffer->used < buffer->size) {
		size_t used = 0;

		err = wasmtime_ssp_fd_readdir(exec_env, get_fd_table(exec_env), fd, chunk, chunk_size, cookie, &used);
		if (err) {
			break;
		}

		more = used == chunk_size;

		size_t position = 0;
		__wasi_dirent_t dirent;

		while (used - position >= sizeof(dirent)) {
			memcpy(&dirent, chunk + position, sizeof(dirent));

			const char *name = chunk + position + sizeof(dirent);

			if (used - position - sizeof(dirent) < dirent.d_namlen) {
				break;
			}

			if (!ocre_vfs_has_child(wasi->vfs, location->full, name, dirent.d_namlen) &&
			    !put_dirent(buffer, dirent.d_next, dirent.d_ino, dirent.d_type, name, dirent.d_namlen)) {
				break;
			}

			position += sizeof(dirent) + dirent.d_namlen;
			cookie = dirent.d_next;
		}

		/* A name that is longer than the buffer is not possible, but do not try forever */

		if (!position) {
			break;
		}
	}

	free(chunk);

	return err;
}

WASI_FUNCTION(fd_readdir,
	      (wasm_exec_env_t exec_env, wasi_fd_t fd, void *buf, uint32_t buf_len, uint64_t cookie, uint32_t *used))
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);
	struct location location = {.place = PLACE_HOST, .fd = fd, .path = ".", .path_len = 1};

	if (!wasi) {
		return host_fd_readdir(exec_env, fd, buf, buf_len, cookie, used);
	}

	pthread_mutex_lock(&wasi->lock);

	const struct fd_entry_vfs *entry = find_fd_locked(wasi, fd);
	bool is_host = !entry || entry->type == FD_HOST_DIRECTORY;
	wasi_errno_t err = locate_locked(wasi, fd, ".", 1, &location);

	pthread_mutex_unlock(&wasi->lock);

	if (err) {
		return err;
	}

	if (is_host && location.place != PLACE_ABOVE) {
		free_location(&location);
		return host_fd_readdir(exec_env, fd, buf, buf_len, cookie, used);
	}

	struct dir_buffer buffer = {.data = buf, .size = buf_len};

	if (!is_valid(exec_env, used, sizeof(*used))) {
		err = __WASI_EFAULT;
	}

	if (!cookie) {
		cookie = VIRTUAL_COOKIE;
	}

	while (!err && (cookie & VIRTUAL_COOKIE) && buffer.used < buffer.size) {
		char name[256];
		bool hidden;
		unsigned int index = (unsigned int)(cookie & ~VIRTUAL_COOKIE);
		int rc = get_virtual_dirent(wasi, &location, !is_host, index, name, sizeof(name), &hidden);

		if (rc == -ENOENT) {
			cookie = 0;
			break;
		}

		if (rc) {
			err = to_wasi_errno(rc);
			break;
		}

		cookie++;

		if (!hidden) {
			put_virtual_name(wasi, &location, cookie, name, &buffer);
		}
	}

	if (!err && !(cookie & VIRTUAL_COOKIE) && is_host) {
		err = put_host_dirents(wasi, exec_env, fd, &location, cookie, &buffer);
	}

	if (!err) {
		*used = (uint32_t)buffer.used;
	}

	free_location(&location);

	return err;
}

/* Waiting for several files */

struct poll_state {
	struct wasi_vfs *wasi;
	const wasi_subscription_t *in;
	uint32_t count;
	struct ocre_vfs_file **files; /* For each subscription, the virtual file, or NULL */
	wasi_errno_t *errors;	      /* For each subscription, an error that is already known */
	wasi_subscription_t *host_in;
	wasi_event_t *host_out;
	size_t host_count;
	int64_t start;
	wasi_event_t *out;
	size_t out_count;
};

static void add_event(struct poll_state *state, const wasi_subscription_t *subscription, wasi_errno_t error,
		      bool hangup)
{
	wasi_event_t *event = &state->out[state->out_count++];

	memset(event, 0, sizeof(*event));
	event->userdata = subscription->userdata;
	event->type = subscription->u.type;
	event->error = error;

	if (subscription->u.type != __WASI_EVENTTYPE_CLOCK && !error) {
		event->u.fd_readwrite.nbytes = 1;
		event->u.fd_readwrite.flags = hangup ? __WASI_EVENT_FD_READWRITE_HANGUP : 0;
	}
}

/* Time left for a clock, in nanoseconds */

static int64_t clock_left(const struct poll_state *state, const __wasi_subscription_clock_t *clock)
{
	uint64_t passed = (uint64_t)(ocre_vfs_now() - state->start);
	uint64_t timeout = clock->timeout;

	if (timeout <= passed) {
		return 0;
	}

	return timeout - passed > INT64_MAX ? OCRE_VFS_FOREVER : (int64_t)(timeout - passed);
}

/* Replaces an absolute time by how long it is until then. WAMR does the same, also only once at the beginning. */

static wasi_errno_t make_relative(__wasi_subscription_clock_t *clock)
{
	uint64_t now;

	if (clock->clock_id != __WASI_CLOCK_REALTIME && clock->clock_id != __WASI_CLOCK_MONOTONIC) {
		return __WASI_ENOTSUP;
	}

	if (!(clock->flags & __WASI_SUBSCRIPTION_CLOCK_ABSTIME)) {
		return __WASI_ESUCCESS;
	}

	wasi_errno_t err = os_clock_time_get(clock->clock_id, clock->precision, &now);
	if (err) {
		return err;
	}

	clock->timeout = clock->timeout > now ? clock->timeout - now : 0;
	clock->flags &= ~__WASI_SUBSCRIPTION_CLOCK_ABSTIME;

	return __WASI_ESUCCESS;
}

/* Adds the events of the virtual files and of the clocks. Returns how long to wait if there are none. */

static int64_t check_virtual(struct poll_state *state)
{
	int64_t shortest = OCRE_VFS_FOREVER;

	for (uint32_t i = 0; i < state->count; i++) {
		const wasi_subscription_t *subscription = &state->in[i];
		int64_t left = OCRE_VFS_FOREVER;

		if (state->errors[i]) {
			add_event(state, subscription, state->errors[i], false);
		} else if (subscription->u.type == __WASI_EVENTTYPE_CLOCK) {
			left = clock_left(state, &subscription->u.u.clock);
			if (!left) {
				add_event(state, subscription, __WASI_ESUCCESS, false);
			}
		} else if (state->files[i]) {
			int events = ocre_vfs_poll(state->files[i], &left);
			int wanted = subscription->u.type == __WASI_EVENTTYPE_FD_READ ? OCRE_VFS_READ : OCRE_VFS_WRITE;

			if (events < 0) {
				add_event(state, subscription, to_wasi_errno(events), false);
			} else if (events & (wanted | OCRE_VFS_HANGUP)) {
				add_event(state, subscription, __WASI_ESUCCESS, events & OCRE_VFS_HANGUP);
			}
		}

		shortest = left < shortest ? left : shortest;
	}

	return shortest;
}

/* Waits in WAMR for its files, and also for the event. For each one, userdata is the index. */

static wasi_errno_t poll_host(wasm_exec_env_t exec_env, struct poll_state *state, int64_t timeout)
{
	size_t count = state->host_count;
	size_t events = 0;

	/* WAMR counts in milliseconds. If less is left, do not use the whole CPU. */

	if (timeout > 0) {
		timeout = timeout < NS_PER_S ? timeout + 999999 : NS_PER_S;
	}

	state->host_in[count++] = (wasi_subscription_t){
		.userdata = UINT64_MAX,
		.u = {.type = __WASI_EVENTTYPE_FD_READ, .u.fd_readwrite.fd = state->wasi->event_fd},
	};
	state->host_in[count++] = (wasi_subscription_t){
		.userdata = UINT64_MAX,
		.u = {.type = __WASI_EVENTTYPE_CLOCK,
		      .u.clock = {.clock_id = __WASI_CLOCK_MONOTONIC, .timeout = (uint64_t)timeout}},
	};

	wasi_errno_t err = wasmtime_ssp_poll_oneoff(exec_env, get_fd_table(exec_env), state->host_in, state->host_out,
						    count, &events);

	for (size_t i = 0; !err && i < events; i++) {
		if (state->host_out[i].userdata == UINT64_MAX) {
			continue;
		}

		wasi_event_t *event = &state->out[state->out_count++];

		*event = state->host_out[i];
		event->userdata = state->in[event->userdata].userdata;
	}

	return err;
}

static wasi_errno_t poll_all(wasm_exec_env_t exec_env, struct poll_state *state)
{
	struct ocre_vfs *vfs = state->wasi->vfs;

	for (;;) {
		uint32_t generation = ocre_vfs_generation(vfs);

		/* If this changes later, the generation does too */

		if (has_to_give_up(exec_env)) {
			return __WASI_EINTR;
		}

		int64_t timeout = check_virtual(state);
		wasi_errno_t err = __WASI_ESUCCESS;

		if (state->out_count) {
			/* Without waiting, check also the others. If not, they could be ignored forever. */

			return state->host_count ? poll_host(exec_env, state, 0) : __WASI_ESUCCESS;
		}

		if (!state->host_count) {
			err = to_wasi_errno(ocre_vfs_wait(vfs, generation, timeout, exec_env));
		} else {
			int rc = ocre_vfs_wait_begin(vfs, generation);

			if (rc < 0) {
				return to_wasi_errno(rc);
			}

			if (!rc) {
				err = poll_host(exec_env, state, timeout);
				ocre_vfs_wait_end(vfs);
			}
		}

		if (err || state->out_count) {
			return err;
		}
	}
}

WASI_FUNCTION(poll_oneoff, (wasm_exec_env_t exec_env, const wasi_subscription_t *in, wasi_event_t *out, uint32_t count,
			    uint32_t *out_count))
{
	struct poll_state state = {.wasi = enter_wasi_vfs(exec_env), .count = count};
	wasi_errno_t err = __WASI_ENOMEM;
	bool only_host = true;

	if (!state.wasi || !count) {
		return host_poll_oneoff(exec_env, in, out, count, out_count);
	}

	if (count > MAX_SUBSCRIPTIONS) {
		return __WASI_EINVAL;
	}

	if (!is_valid(exec_env, in, (uint64_t)count * sizeof(*in)) ||
	    !is_valid(exec_env, out, (uint64_t)count * sizeof(*out)) ||
	    !is_valid(exec_env, out_count, sizeof(*out_count))) {
		return __WASI_EFAULT;
	}

	wasi_subscription_t *in_copy = malloc(count * sizeof(*in_copy));

	state.files = calloc(count, sizeof(*state.files));
	state.errors = calloc(count, sizeof(*state.errors));
	state.host_in = malloc((count + 2) * sizeof(*state.host_in));
	state.host_out = malloc((count + 2) * sizeof(*state.host_out));

	/* Each subscription gives one event, or two if WAMR finds a file that was closed */

	state.out = malloc((2 * count + 2) * sizeof(*state.out));
	state.in = in_copy;
	state.start = ocre_vfs_now();

	if (!in_copy || !state.files || !state.errors || !state.host_in || !state.host_out || !state.out) {
		goto finish;
	}

	memcpy(in_copy, in, count * sizeof(*in_copy));

	for (uint32_t i = 0; i < count; i++) {
		struct fd_entry_vfs entry;

		if (in_copy[i].u.type == __WASI_EVENTTYPE_CLOCK) {
			state.errors[i] = make_relative(&in_copy[i].u.u.clock);
			continue;
		}

		if (in_copy[i].u.type != __WASI_EVENTTYPE_FD_READ && in_copy[i].u.type != __WASI_EVENTTYPE_FD_WRITE) {
			state.errors[i] = __WASI_EINVAL;
			continue;
		}

		switch (get_fd(state.wasi, in_copy[i].u.u.fd_readwrite.fd, &entry)) {
			case KIND_FILE:
				state.files[i] = entry.file;
				only_host = false;
				break;
			case KIND_DIRECTORY:
			case KIND_CLOSED:
				state.errors[i] = __WASI_EBADF;
				only_host = false;
				break;
			default:
				state.host_in[state.host_count] = in_copy[i];
				state.host_in[state.host_count++].userdata = i;
				break;
		}
	}

	if (only_host) {
		err = host_poll_oneoff(exec_env, in, out, count, out_count);
		goto finish;
	}

	err = poll_all(exec_env, &state);
	if (!err) {
		if (state.out_count > count) {
			state.out_count = count;
		}

		memcpy(out, state.out, state.out_count * sizeof(*out));
		*out_count = (uint32_t)state.out_count;
	}

finish:
	for (uint32_t i = 0; state.files && i < count; i++) {
		if (state.files[i]) {
			ocre_vfs_put(state.files[i]);
		}
	}

	free(state.out);
	free(state.host_out);
	free(state.host_in);
	free(state.errors);
	free(state.files);
	free(in_copy);

	/* The function of the runtime engine already did it */

	return only_host ? err : leave_wasi_vfs(exec_env, err);
}

/* The other threads have to finish too, and WAMR only wakes up the ones that are waiting in its own functions */

static void (*host_proc_exit)(wasm_exec_env_t exec_env, uint32_t code);

static void vfs_proc_exit(wasm_exec_env_t exec_env, uint32_t code)
{
	struct wasi_vfs *wasi = enter_wasi_vfs(exec_env);

	host_proc_exit(exec_env, code);

	if (wasi) {
		ocre_vfs_interrupt(wasi->vfs);
	}
}

/* Registration */

/* The versions of clang-format do not agree about this one */
/* clang-format off */
#define REPLACE(name) {#name, (void *)vfs_##name, (void **)&host_##name}
/* clang-format on */

static const struct {
	const char *name;
	void *function;
	void **host_function;
} replacements[] = {
	REPLACE(fd_prestat_get),
	REPLACE(fd_prestat_dir_name),
	REPLACE(fd_read),
	REPLACE(fd_write),
	REPLACE(fd_pread),
	REPLACE(fd_pwrite),
	REPLACE(sock_recv),
	REPLACE(sock_send),
	REPLACE(sock_open),
	REPLACE(sock_accept),
	REPLACE(sock_shutdown),
	REPLACE(fd_seek),
	REPLACE(fd_tell),
	REPLACE(fd_fdstat_get),
	REPLACE(fd_fdstat_set_flags),
	REPLACE(fd_filestat_get),
	REPLACE(fd_datasync),
	REPLACE(fd_sync),
	REPLACE(fd_fdstat_set_rights),
	REPLACE(fd_advise),
	REPLACE(fd_allocate),
	REPLACE(fd_filestat_set_size),
	REPLACE(fd_filestat_set_times),
	REPLACE(fd_close),
	REPLACE(fd_renumber),
	REPLACE(path_open),
	REPLACE(path_filestat_get),
	REPLACE(path_readlink),
	REPLACE(path_create_directory),
	REPLACE(path_unlink_file),
	REPLACE(path_remove_directory),
	REPLACE(path_filestat_set_times),
	REPLACE(path_symlink),
	REPLACE(path_rename),
	REPLACE(path_link),
	REPLACE(fd_readdir),
	REPLACE(poll_oneoff),
	REPLACE(proc_exit),
};

#define REPLACEMENTS_COUNT (sizeof(replacements) / sizeof(replacements[0]))

/* WAMR keeps pointers to them */

static NativeSymbol symbols[REPLACEMENTS_COUNT];

uint32_t get_libc_wasi_export_apis(NativeSymbol **p_libc_wasi_apis);

bool ocre_wasi_vfs_init(void)
{
	NativeSymbol *host_symbols;
	uint32_t host_count = get_libc_wasi_export_apis(&host_symbols);

	for (size_t i = 0; i < REPLACEMENTS_COUNT; i++) {
		uint32_t j = 0;

		while (j < host_count && strcmp(host_symbols[j].symbol, replacements[i].name)) {
			j++;
		}

		if (j == host_count) {
			LOG_ERR("WAMR does not have the function '%s'", replacements[i].name);
			return false;
		}

		*replacements[i].host_function = host_symbols[j].func_ptr;
		symbols[i] = host_symbols[j];
		symbols[i].func_ptr = replacements[i].function;
	}

	if (sem_init(&all_sem, 0, 1)) {
		LOG_ERR("Failed to initialize semaphore: errno=%d", errno);
		return false;
	}

	context_key = wasm_runtime_create_context_key(NULL);
	if (!context_key) {
		LOG_ERR("Failed to create the context key for the virtual files");
		sem_destroy(&all_sem);
		return false;
	}

	/* What is registered last is found first */

	if (!wasm_runtime_register_natives("wasi_unstable", symbols, REPLACEMENTS_COUNT) ||
	    !wasm_runtime_register_natives("wasi_snapshot_preview1", symbols, REPLACEMENTS_COUNT)) {
		LOG_ERR("Failed to register the functions for the virtual files");
		ocre_wasi_vfs_deinit();
		return false;
	}

	return true;
}

void ocre_wasi_vfs_deinit(void)
{
	if (context_key) {
		wasm_runtime_destroy_context_key(context_key);
		context_key = NULL;
		sem_destroy(&all_sem);
	}
}

/* Instances */

/* Adds a directory of a device to the ones of WAMR */

static bool add_directory(struct wasi_vfs *wasi, const char *path, const char *host_path, char ***dir_map_list,
			  size_t *dir_map_list_len, struct ocre_error *error)
{
	/* WAMR would not find the end */

	if (strchr(path, ':')) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The path of a directory cannot have ':': '%s'", path);
		return false;
	}

	char **list = realloc(*dir_map_list, (*dir_map_list_len + 2) * sizeof(*list));
	if (!list) {
		LOG_ERR("Failed to allocate memory for the directories");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return false;
	}

	*dir_map_list = list;
	list[*dir_map_list_len] = NULL;

	size_t size = strlen(path) + strlen(host_path) + sizeof("::");
	char *mapping = malloc(size);
	if (!mapping) {
		LOG_ERR("Failed to allocate memory for the directories");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return false;
	}

	snprintf(mapping, size, "%s::%s", path, host_path);
	list[(*dir_map_list_len)++] = mapping;
	list[*dir_map_list_len] = NULL;

	wasi->preopens_count++;
	wasi->has_root = wasi->has_root || !strcmp(path, "/");

	return true;
}

struct wasi_vfs *ocre_wasi_vfs_create(wasm_module_t module, const char *const *devices,
				      const struct ocre_runtime_create_args *args, char ***dir_map_list,
				      size_t *dir_map_list_len)
{
	struct ocre_error *error = args->error;
	struct wasi_vfs *wasi = calloc(1, sizeof(*wasi));

	if (!wasi) {
		LOG_ERR("Failed to allocate memory for the virtual files");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Not enough memory");
		return NULL;
	}

	if (pthread_mutex_init(&wasi->lock, NULL)) {
		LOG_ERR("Failed to initialize mutex");
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to initialize the virtual files");
		free(wasi);
		return NULL;
	}

	wasi->event = -1;

	wasi->vfs =
		ocre_vfs_create_with_image(devices, args->image_files, args->context_workdir, has_to_give_up, error);
	if (!wasi->vfs || (args->check_files && args->check_files(args->check_files_arg, wasi->vfs))) {
		goto error;
	}

	const char *path, *host_path;
	bool read_only;

	/* The order has to be the same as in WAMR */

	for (unsigned int i = 0; (host_path = ocre_vfs_directory(wasi->vfs, i, &path, &read_only)); i++) {
		if (!add_directory(wasi, path, host_path, dir_map_list, dir_map_list_len, error)) {
			goto error;
		}
	}

	wasi->module = module;

	lock_all();
	wasi->next = all;
	all = wasi;
	sem_post(&all_sem);

	return wasi;

error:
	ocre_wasi_vfs_destroy(wasi);

	return NULL;
}

void ocre_wasi_vfs_destroy(struct wasi_vfs *wasi)
{
	if (!wasi) {
		return;
	}

	lock_all();

	for (struct wasi_vfs **item = &all; *item; item = &(*item)->next) {
		if (*item == wasi) {
			*item = wasi->next;
			break;
		}
	}

	sem_post(&all_sem);

	ocre_vfs_destroy(wasi->vfs);
	pthread_mutex_destroy(&wasi->lock);
	free(wasi);
}

static void close_event(struct wasi_vfs *wasi)
{
	if (wasi->event >= 0) {
		close(wasi->event);
		wasi->event = -1;
	}
}

static void raise_event(void *arg)
{
	const struct wasi_vfs *wasi = arg;

	ocre_platform_event_raise(wasi->event);
}

static void drain_event(void *arg)
{
	const struct wasi_vfs *wasi = arg;

	ocre_platform_event_drain(wasi->event);
}

/* WAMR sees the event as another standard input, which it never closes */
static bool insert_event(struct wasi_vfs *wasi, struct fd_table *fd_table)
{
	wasi->event = ocre_platform_event_create();
	if (wasi->event < 0) {
		LOG_ERR("Failed to create an event: errno=%d", errno);
		return false;
	}

	os_file_handle handle = os_convert_stdin_handle(wasi->event);

	if (!os_is_handle_valid(&handle) || !fd_table_insert_existing(fd_table, wasi->event_fd, handle, true)) {
		LOG_ERR("Failed to add an event to the runtime engine");
		close_event(wasi);
		return false;
	}

	return true;
}

/* From here on, WAMR does not allow changes in the directory, or in what is opened from it */

static bool make_read_only(struct fd_table *fd_table, wasi_fd_t fd)
{
	wasi_fdstat_t stat;

	return !wasmtime_ssp_fd_fdstat_get(NULL, fd_table, fd, &stat) &&
	       !wasmtime_ssp_fd_fdstat_set_rights(NULL, fd_table, fd, stat.fs_rights_base & ~RIGHTS_TO_CHANGE,
						  stat.fs_rights_inheriting & ~RIGHTS_TO_CHANGE);
}

static void detach_locked(struct wasi_vfs *wasi)
{
	for (size_t i = 0; i < wasi->fds_count; i++) {
		release_fd(&wasi->fds[i]);
	}

	free(wasi->fds);
	wasi->fds = NULL;
	wasi->fds_count = 0;
	wasi->files_count = 0;
	wasi->reserved_count = 0;
	wasi->attached = false;
	wasi->failed = false;
	close_event(wasi);
}

static bool add_preopens(struct wasi_vfs *wasi)
{
	for (size_t i = 0; i <= wasi->preopens_count; i++) {
		bool is_root = i == wasi->preopens_count;
		const char *path = "/";
		bool read_only = false;

		if (is_root && wasi->has_root) {
			break;
		}

		if (!is_root) {
			ocre_vfs_directory(wasi->vfs, (unsigned int)i, &path, &read_only);
		}

		struct fd_entry_vfs entry = {
			.fd = FIRST_PREOPEN_FD + (wasi_fd_t)i,
			.type = is_root ? FD_DIRECTORY : FD_HOST_DIRECTORY,
			.preopened = true,
			.over_host_fd = is_root,
			.read_only = read_only,
			.path = strdup(path),
		};

		if (!entry.path || add_directory_fd(wasi, &entry)) {
			LOG_ERR("Failed to allocate memory for the directories");
			return false;
		}
	}

	return true;
}

static bool attach_locked(struct wasi_vfs *wasi, wasm_module_inst_t module_inst)
{
	struct fd_table *fd_table = wasm_runtime_get_wasi_ctx(module_inst)->curfds;

	if (wasi->attached || wasi->failed) {
		return wasi->attached;
	}

	/* This has to be the first thing. If something else fails, the instance can still continue for a moment. */

	const char *path;
	bool read_only;

	for (unsigned int i = 0; ocre_vfs_directory(wasi->vfs, i, &path, &read_only); i++) {
		if (read_only && !make_read_only(fd_table, FIRST_PREOPEN_FD + (wasi_fd_t)i)) {
			LOG_ERR("Failed to make the directory '%s' read-only", path);
			wasi->failed = true;
			return false;
		}
	}

	wasi->event_fd = FIRST_PREOPEN_FD + (wasi_fd_t)wasi->preopens_count;
	wasi->next_fd = FIRST_VIRTUAL_FD;

	if (!insert_event(wasi, fd_table) || !add_preopens(wasi)) {
		/* WAMR can have the event already, so it has to exist until the instance is destroyed */

		wasi->failed = true;
		return false;
	}

	ocre_vfs_set_waker(wasi->vfs, &(struct ocre_vfs_waker){
					      .raise = raise_event,
					      .drain = drain_event,
					      .arg = wasi,
				      });
	wasm_runtime_set_context_spread(module_inst, context_key, wasi);
	ocre_vfs_start(wasi->vfs);
	wasi->attached = true;

	return true;
}

bool ocre_wasi_vfs_attach(struct wasi_vfs *wasi, wasm_module_inst_t module_inst)
{
	if (!wasi) {
		wasm_runtime_set_context_spread(module_inst, context_key, &none);
		return true;
	}

	lock_all();
	bool ok = attach_locked(wasi, module_inst);
	sem_post(&all_sem);

	return ok;
}

void ocre_wasi_vfs_interrupt(struct wasi_vfs *wasi)
{
	if (wasi) {
		ocre_vfs_interrupt(wasi->vfs);
	}
}

void ocre_wasi_vfs_detach(struct wasi_vfs *wasi)
{
	if (!wasi) {
		return;
	}

	lock_all();
	detach_locked(wasi);
	sem_post(&all_sem);
}

void ocre_wasi_vfs_wake(struct wasi_vfs *wasi)
{
	if (wasi) {
		ocre_vfs_wake(wasi->vfs);
	}
}
