/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Container used by vfs.c of the system tests. It calls the WASI functions for files with random arguments.
 *
 * Arguments: SEED CALLS [MODE]. With "wild", some pointers are not valid, so the runtime engine can abort it. With
 * "net", it uses the network, but only addresses of this computer. It never waits, and makes no symbolic links, which
 * the other modes do. With "wild-net", both.
 *
 * It has these files: /null, /tick=timer, /net=net, and two directories of the host, /rw, and /ro, which is read-only.
 * Next to them in the host, there is a file "outside" with SECRET, and another one with the name SECRET_NAME. The exit
 * code is 1 if it could see one of them. The test also has to check that nothing changed outside, and in /ro.
 *
 * The standard input has to be at its end. Otherwise, it could wait there.
 */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef THREADS
#include <pthread.h>
#endif

#define SECRET	     "never-seen-content"
#define SECRET_NAME  "never-seen-name"

#define IMPORT(name) __attribute__((import_module("wasi_snapshot_preview1"), import_name(#name)))

IMPORT(fd_advise) int32_t fd_advise(int32_t fd, uint64_t offset, uint64_t len, int32_t advice);
IMPORT(fd_allocate) int32_t fd_allocate(int32_t fd, uint64_t offset, uint64_t len);
IMPORT(fd_close) int32_t fd_close(int32_t fd);
IMPORT(fd_datasync) int32_t fd_datasync(int32_t fd);
IMPORT(fd_fdstat_get) int32_t fd_fdstat_get(int32_t fd, void *stat);
IMPORT(fd_fdstat_set_flags) int32_t fd_fdstat_set_flags(int32_t fd, int32_t flags);
IMPORT(fd_fdstat_set_rights) int32_t fd_fdstat_set_rights(int32_t fd, uint64_t base, uint64_t inheriting);
IMPORT(fd_filestat_get) int32_t fd_filestat_get(int32_t fd, void *stat);
IMPORT(fd_filestat_set_size) int32_t fd_filestat_set_size(int32_t fd, uint64_t size);
IMPORT(fd_filestat_set_times)
int32_t fd_filestat_set_times(int32_t fd, uint64_t atime, uint64_t mtime, int32_t flags);
IMPORT(fd_pread) int32_t fd_pread(int32_t fd, const void *iovs, uint32_t count, uint64_t offset, uint32_t *n);
IMPORT(fd_prestat_get) int32_t fd_prestat_get(int32_t fd, void *prestat);
IMPORT(fd_prestat_dir_name) int32_t fd_prestat_dir_name(int32_t fd, char *path, uint32_t len);
IMPORT(fd_pwrite) int32_t fd_pwrite(int32_t fd, const void *iovs, uint32_t count, uint64_t offset, uint32_t *n);
IMPORT(fd_read) int32_t fd_read(int32_t fd, const void *iovs, uint32_t count, uint32_t *n);
IMPORT(fd_readdir) int32_t fd_readdir(int32_t fd, void *buf, uint32_t len, uint64_t cookie, uint32_t *n);
IMPORT(fd_renumber) int32_t fd_renumber(int32_t from, int32_t to);
IMPORT(fd_seek) int32_t fd_seek(int32_t fd, uint64_t delta, int32_t whence, uint64_t *position);
IMPORT(fd_sync) int32_t fd_sync(int32_t fd);
IMPORT(fd_tell) int32_t fd_tell(int32_t fd, uint64_t *position);
IMPORT(fd_write) int32_t fd_write(int32_t fd, const void *iovs, uint32_t count, uint32_t *n);
IMPORT(path_create_directory) int32_t path_create_directory(int32_t fd, const char *path, uint32_t len);
IMPORT(path_filestat_get)
int32_t path_filestat_get(int32_t fd, int32_t flags, const char *path, uint32_t len, void *st);
IMPORT(path_filestat_set_times)
int32_t path_filestat_set_times(int32_t fd, int32_t flags, const char *path, uint32_t len, uint64_t atime,
				uint64_t mtime, int32_t set);
IMPORT(path_link)
int32_t path_link(int32_t old_fd, int32_t flags, const char *old_path, uint32_t old_len, int32_t fd, const char *path,
		  uint32_t len);
IMPORT(path_open)
int32_t path_open(int32_t fd, int32_t dirflags, const char *path, uint32_t len, int32_t oflags, uint64_t base,
		  uint64_t inheriting, int32_t fdflags, int32_t *opened);
IMPORT(path_readlink)
int32_t path_readlink(int32_t fd, const char *path, uint32_t len, char *buf, uint32_t buf_len, uint32_t *n);
IMPORT(path_remove_directory) int32_t path_remove_directory(int32_t fd, const char *path, uint32_t len);
IMPORT(path_rename)
int32_t path_rename(int32_t old_fd, const char *old_path, uint32_t old_len, int32_t fd, const char *path, uint32_t len);
IMPORT(path_symlink)
int32_t path_symlink(const char *target, uint32_t target_len, int32_t fd, const char *path, uint32_t len);
IMPORT(path_unlink_file) int32_t path_unlink_file(int32_t fd, const char *path, uint32_t len);
IMPORT(poll_oneoff) int32_t poll_oneoff(const void *in, void *out, uint32_t count, uint32_t *n);
IMPORT(sock_accept) int32_t sock_accept(int32_t fd, int32_t flags, int32_t *opened);
IMPORT(sock_recv)
int32_t sock_recv(int32_t fd, const void *iovs, uint32_t count, int32_t flags, uint32_t *n, uint16_t *out_flags);
IMPORT(sock_send) int32_t sock_send(int32_t fd, const void *iovs, uint32_t count, int32_t flags, uint32_t *n);
IMPORT(sock_shutdown) int32_t sock_shutdown(int32_t fd, int32_t how);

#define COUNT(array)  (sizeof(array) / sizeof((array)[0]))
#define BUFFER_SIZE   4096
#define MAX_IOVS      4
#define MAX_SUBS      4
#define FIRST_VIRTUAL (1 << 20)

struct iov {
	char *data;
	uint32_t len;
};

struct subscription {
	uint64_t userdata;
	uint64_t tag;
	uint32_t fd_or_clock;
	uint64_t timeout;
	uint64_t precision;
	uint64_t flags;
};

/* Each thread has its own */

struct fuzz {
	uint64_t random;
	char data[MAX_IOVS][BUFFER_SIZE];
	char paths[2][512];
	struct iov iovs[MAX_IOVS];
	struct subscription subscriptions[MAX_SUBS];
	uint64_t out[64];
	uint32_t n;
};

static bool wild;
static bool net;
static uint32_t calls;
static volatile bool seen;

/* The descriptors that were opened last, of all the threads */
static volatile int32_t opened[16];

static uint32_t next(struct fuzz *fuzz)
{
	/* splitmix64 */

	uint64_t z = fuzz->random += 0x9e3779b97f4a7c15ULL;

	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
	z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;

	return (uint32_t)((z ^ (z >> 31)) >> 16);
}

static uint32_t below(struct fuzz *fuzz, uint32_t limit)
{
	return next(fuzz) % limit;
}

/* A pointer that is usually the given one */

static void *pointer(struct fuzz *fuzz, void *valid)
{
	static const uint32_t near_end[] = {0, 1, 4, 7, 8, 23, 64};
	const uintptr_t end = __builtin_wasm_memory_size(0) * 65536;

	if (!wild || below(fuzz, 300)) {
		return valid;
	}

	switch (below(fuzz, 3)) {
		case 0:
			return (void *)(end - near_end[below(fuzz, COUNT(near_end))]);
		case 1:
			return (void *)(uintptr_t)next(fuzz);
		default:
			return (void *)(uintptr_t)(0U - below(fuzz, 64));
	}
}

/* Numbers in the middle would only fill the disk of the host */

static uint64_t number(struct fuzz *fuzz)
{
	static const uint64_t special[] = {
		0,
		1,
		INT32_MAX,
		0x100000000ULL,
		INT64_MAX,
		0x8000000000000000ULL,
		0x8000000000000001ULL,
		UINT64_MAX - 1,
		UINT64_MAX,
	};

	return below(fuzz, 4) ? below(fuzz, 20) * 5 : special[below(fuzz, COUNT(special))];
}

static uint64_t size(struct fuzz *fuzz)
{
	const uint64_t value = number(fuzz);

	return value > INT64_MAX ? value : value % 5000;
}

static int32_t descriptor(struct fuzz *fuzz)
{
	static const int32_t special[] = {-1, INT32_MIN, INT32_MAX, FIRST_VIRTUAL - 1};

	switch (below(fuzz, 16)) {
		case 0:
			return special[below(fuzz, COUNT(special))];
		case 1:
			return (int32_t)below(fuzz, 3);
		case 2:
			return FIRST_VIRTUAL + (int32_t)below(fuzz, 50);
		case 3:
		case 4:
		case 5:
		case 6:
			/* The directories, and what the host has after them */
			return 3 + (int32_t)below(fuzz, 5);
		default:
			return opened[below(fuzz, COUNT(opened))];
	}
}

/* Reading from the standard output would wait forever, if it is a socket */

static int32_t readable(struct fuzz *fuzz)
{
	const int32_t fd = descriptor(fuzz);

	return fd == 1 || fd == 2 ? 3 : fd;
}

static const char *path(struct fuzz *fuzz, int which, uint32_t *len)
{
	static const char *const parts[] = {
		"",	".",   "..",	"..",	   "ro", "rw", "null", "tick",
		"data", "sub", "inner", "outside", "a",	 "b",  "link", "\1",
	};

	/* Not dns, because this can become the name of another computer */

	static const char *const net_parts[] = {
		"net",
		"net/tcp",
		"net/sockets",
		"net/sockets/2",
		"net/sockets/7",
		"net/tcp/127.0.0.1:9",
		"net/tcp-listen/0",
		"net/tcp-listen/127.0.0.1:0",
		"net/udp/127.0.0.1:9",
		"net/udp-listen/0",
		"net/udp-listen/127.0.0.1:0",
	};
	char *text = fuzz->paths[which];
	uint32_t used = 0;

	if (!below(fuzz, 20)) {
		text[used++] = '/';
	}

	for (uint32_t i = below(fuzz, 5); i > 0; i--) {
		const char *part = parts[below(fuzz, COUNT(parts))];

		memcpy(text + used, part, strlen(part));
		used += strlen(part);
		text[used++] = '/';
	}

	const char *last = parts[below(fuzz, COUNT(parts))];

	if (net && below(fuzz, 2)) {
		used = 0;
		last = net_parts[below(fuzz, COUNT(net_parts))];
	}

	memcpy(text + used, last, strlen(last));
	used += strlen(last);

	if (!below(fuzz, 50)) {
		/* A name that is too long */

		memset(text + used, 'x', sizeof(fuzz->paths[0]) - used);
		used = sizeof(fuzz->paths[0]);
	} else if (!below(fuzz, 50)) {
		text[below(fuzz, used + 1)] = '\0';
	}

	*len = used;

	return pointer(fuzz, text);
}

/* For a symbolic link. It can lead anywhere, but it always has a name at the end. */

static const char *target(struct fuzz *fuzz, uint32_t *len)
{
	const char *name = path(fuzz, 0, len);
	char *text = fuzz->paths[0];

	if (!*len || text[*len - 1] == '.' || text[*len - 1] == '/') {
		memcpy(text + *len, "/a", 2);
		*len += 2;
	}

	return name;
}

static uint32_t iovs(struct fuzz *fuzz, bool writing)
{
	static const char *const commands[] = {"every 1", "once 2\n", "stop", "once", "every 0", "toggle"};
	static const char *const datagrams[] = {"127.0.0.1:9\n", "127.0.0.1:9\ndata", "[::1]:9\ndata", "data"};
	const uint32_t count = below(fuzz, MAX_IOVS + 1);

	for (uint32_t i = 0; i < MAX_IOVS; i++) {
		fuzz->iovs[i].data = pointer(fuzz, fuzz->data[i]);
		fuzz->iovs[i].len = below(fuzz, 3) ? below(fuzz, 40) : below(fuzz, BUFFER_SIZE);

		if (writing) {
			const char *command = commands[below(fuzz, COUNT(commands))];

			if (net && below(fuzz, 2)) {
				command = datagrams[below(fuzz, COUNT(datagrams))];
			}

			if (below(fuzz, 2)) {
				memcpy(fuzz->data[i], command, strlen(command));
				fuzz->iovs[i].len = strlen(command);
			}
		} else {
			memset(fuzz->data[i], 0, BUFFER_SIZE);
		}
	}

	/* The list itself can be too long. Then the rest of the memory is used as pointers. */

	return wild && !below(fuzz, 500) ? next(fuzz) : count;
}

static bool contains(const char *data, uint32_t len, const char *text)
{
	const uint32_t text_len = strlen(text);

	for (uint32_t i = 0; i + text_len <= len; i++) {
		if (!memcmp(data + i, text, text_len)) {
			return true;
		}
	}

	return false;
}

static void check_secret(struct fuzz *fuzz, const char *secret)
{
	for (int i = 0; i < MAX_IOVS; i++) {
		if (contains(fuzz->data[i], BUFFER_SIZE, secret)) {
			seen = true;
		}
	}
}

static void poll(struct fuzz *fuzz)
{
	const uint32_t count = 1 + below(fuzz, MAX_SUBS);

	for (uint32_t i = 0; i < count; i++) {
		struct subscription *subscription = &fuzz->subscriptions[i];

		memset(subscription, 0, sizeof(*subscription));
		subscription->userdata = next(fuzz);

		/* Always one that ends soon, or it could wait forever */

		if (!i || !below(fuzz, 3)) {
			subscription->fd_or_clock = i ? below(fuzz, 5) : 1;
			subscription->timeout = i ? number(fuzz) : below(fuzz, 3000000);
			subscription->flags = i ? below(fuzz, 3) : 0;
		} else {
			subscription->tag = below(fuzz, 20) ? 1 + below(fuzz, 2) : next(fuzz);
			subscription->fd_or_clock = (uint32_t)descriptor(fuzz);
		}
	}

	poll_oneoff(pointer(fuzz, fuzz->subscriptions), pointer(fuzz, fuzz->out),
		    wild && !below(fuzz, 500) ? next(fuzz) : count, pointer(fuzz, &fuzz->n));
}

static void remember(struct fuzz *fuzz, int32_t fd)
{
	volatile int32_t *place = &opened[below(fuzz, COUNT(opened))];
	const int32_t old = *place;

	*place = fd;

	/* Most of them are closed, or soon there would not be any more */

	if (old > 2 && below(fuzz, 10)) {
		fd_close(old);
	}
}

static void open_path(struct fuzz *fuzz)
{
	uint32_t len;
	const char *name = path(fuzz, 0, &len);
	const uint64_t rights[] = {0x2, 0x40, 0x42, 0x1fffffff, ~0ULL, 0x8204042, next(fuzz)};
	const uint64_t base = rights[below(fuzz, COUNT(rights))];
	int32_t fd = -1;

	/* Usually without waiting */

	if (!path_open(descriptor(fuzz), (int32_t)below(fuzz, 2), name, len, (int32_t)below(fuzz, 16), base,
		       rights[below(fuzz, COUNT(rights))],
		       (below(fuzz, 4) ? 4 : (int32_t)below(fuzz, 32)) | (net ? 4 : 0), pointer(fuzz, &fd))) {
		remember(fuzz, fd);
	}
}

static void call(struct fuzz *fuzz)
{
	uint32_t *n = pointer(fuzz, &fuzz->n);
	const int32_t fd = descriptor(fuzz);
	const char *name, *other;
	uint32_t len, other_len, count;
	int32_t new_fd = -1;

	switch (below(fuzz, 44)) {
		case 0:
			fd_advise(fd, number(fuzz), number(fuzz), (int32_t)below(fuzz, 8));
			break;
		case 1:
			fd_allocate(fd, size(fuzz), size(fuzz));
			break;
		case 2:
			fd_datasync(fd);
			fd_sync(fd);
			break;
		case 3:
			fd_fdstat_get(fd, pointer(fuzz, fuzz->out));
			break;
		case 4:
			fd_fdstat_set_flags(fd, (below(fuzz, 3) ? 4 : (int32_t)below(fuzz, 64)) | (net ? 4 : 0));
			break;
		case 5:
			fd_fdstat_set_rights(fd, below(fuzz, 3) ? ~0ULL : number(fuzz), ~0ULL);
			break;
		case 6:
			fd_filestat_get(fd, pointer(fuzz, fuzz->out));
			break;
		case 7:
			fd_filestat_set_size(fd, size(fuzz));
			break;
		case 8:
			fd_filestat_set_times(fd, number(fuzz), number(fuzz), (int32_t)below(fuzz, 16));
			break;
		case 9:
			fd_prestat_get(fd, pointer(fuzz, fuzz->out));
			fd_prestat_dir_name(fd, pointer(fuzz, fuzz->paths[0]), below(fuzz, 10));
			break;
		case 10:
		case 11:
			count = iovs(fuzz, false);
			fd_read(readable(fuzz), pointer(fuzz, fuzz->iovs), count, n);
			check_secret(fuzz, SECRET);
			break;
		case 12:
		case 13:
			count = iovs(fuzz, false);
			fd_pread(readable(fuzz), pointer(fuzz, fuzz->iovs), count, number(fuzz), n);
			check_secret(fuzz, SECRET);
			break;
		case 14:
		case 15:
		case 16:
			count = iovs(fuzz, true);
			fd_write(fd > 2 ? fd : 3, pointer(fuzz, fuzz->iovs), count, n);
			break;
		case 17:
			count = iovs(fuzz, true);
			fd_pwrite(fd > 2 ? fd : 3, pointer(fuzz, fuzz->iovs), count, size(fuzz), n);
			break;
		case 18:
		case 19:
			memset(fuzz->data[0], 0, BUFFER_SIZE);
			fd_readdir(fd, pointer(fuzz, fuzz->data[0]), below(fuzz, BUFFER_SIZE), number(fuzz), n);
			check_secret(fuzz, SECRET_NAME);
			break;
		case 20:
			/* If the first ones are lost, there is not much left to do */
			if (!below(fuzz, 20)) {
				fd_renumber(readable(fuzz), descriptor(fuzz));
			}
			break;
		case 21:
			fd_seek(fd, number(fuzz), (int32_t)below(fuzz, 5), pointer(fuzz, fuzz->out));
			fd_tell(fd, pointer(fuzz, fuzz->out));
			break;
		case 22:
			name = path(fuzz, 0, &len);
			path_create_directory(fd, name, len);
			break;
		case 23:
			name = path(fuzz, 0, &len);
			path_filestat_get(fd, (int32_t)below(fuzz, 3), name, len, pointer(fuzz, fuzz->out));
			break;
		case 24:
			name = path(fuzz, 0, &len);
			path_filestat_set_times(fd, (int32_t)below(fuzz, 3), name, len, number(fuzz), number(fuzz),
						(int32_t)below(fuzz, 16));
			break;
		case 25:
			name = path(fuzz, 0, &len);
			other = path(fuzz, 1, &other_len);
			path_link(fd, (int32_t)below(fuzz, 3), name, len, descriptor(fuzz), other, other_len);
			break;
		case 26:
			name = path(fuzz, 0, &len);
			path_readlink(fd, name, len, pointer(fuzz, fuzz->data[0]), below(fuzz, 300), n);
			break;
		case 27:
			name = path(fuzz, 0, &len);
			path_remove_directory(fd, name, len);
			break;
		case 28:
			name = path(fuzz, 0, &len);
			other = path(fuzz, 1, &other_len);
			path_rename(fd, name, len, descriptor(fuzz), other, other_len);
			break;
		case 29:
			name = target(fuzz, &len);
			other = path(fuzz, 1, &other_len);
			if (!net) {
				path_symlink(name, len, fd, other, other_len);
			}
			break;
		case 30:
			name = path(fuzz, 0, &len);
			path_unlink_file(fd, name, len);
			break;
		case 31:
			if (!sock_accept(fd, (int32_t)below(fuzz, 8), pointer(fuzz, &new_fd))) {
				remember(fuzz, new_fd);
			}
			break;
		case 32:
			count = iovs(fuzz, false);
			sock_recv(readable(fuzz), pointer(fuzz, fuzz->iovs), count, (int32_t)below(fuzz, 4), n,
				  pointer(fuzz, fuzz->out));
			break;
		case 33:
			count = iovs(fuzz, true);
			sock_send(fd > 2 ? fd : 3, pointer(fuzz, fuzz->iovs), count, (int32_t)below(fuzz, 3), n);
			break;
		case 34:
			sock_shutdown(fd > 2 ? fd : 3, (int32_t)below(fuzz, 5));
			break;
		case 35:
			if (!below(fuzz, 10)) {
				fd_close(fd);
			}
			break;
		case 36:
		case 37:
			poll(fuzz);
			break;
		default:
			open_path(fuzz);
			break;
	}
}

static void *run(void *arg)
{
	struct fuzz *fuzz = arg;

	for (uint32_t i = 0; i < calls && !seen; i++) {
		call(fuzz);
	}

	return NULL;
}

int main(int argc, char **argv)
{
	if (argc < 3) {
		return 100;
	}

	wild = argc > 3 && !strncmp(argv[3], "wild", 4);
	net = argc > 3 && strstr(argv[3], "net");
	calls = atoi(argv[2]);

#ifdef THREADS
	static struct fuzz fuzz[3];
	pthread_t threads[3];

	for (int i = 0; i < 3; i++) {
		fuzz[i].random = strtoull(argv[1], NULL, 10) * 3 + i;

		if (pthread_create(&threads[i], NULL, run, &fuzz[i])) {
			return 101;
		}
	}

	for (int i = 0; i < 3; i++) {
		pthread_join(threads[i], NULL);
	}
#else
	static struct fuzz fuzz;

	fuzz.random = strtoull(argv[1], NULL, 10);
	run(&fuzz);
#endif

	return seen;
}
