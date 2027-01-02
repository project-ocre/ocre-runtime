/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* On Linux, the linker replaces a function only in the program of one test. Here, all of them are in one firmware. So
 * there is one function for all the tests, which calls the one of the test that runs. If this one has none, or outside
 * of the tests, it calls the real one. The names come from unit_tests.h, which the build makes from unit_tests.py.
 */

#include <dirent.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifdef __NuttX__
#include <sys/random.h>
#endif

#include <ocre/platform/at.h>
#include <ocre/platform/clock.h>
#include <ocre/platform/download.h>
#include <ocre/platform/ecdsa.h>
#include <ocre/platform/free_space.h>
#include <ocre/platform/local.h>
#include <ocre/platform/lock.h>
#include <ocre/platform/memory.h>
#include <ocre/platform/random.h>
#include <ocre/platform/rename.h>
#include <ocre/platform/sha256.h>
#include <ocre/platform/stream.h>
#include <ocre/platform/terminal.h>

#include "board_wrap.h"
#include "unit_tests.h"
#include "util/rm_rf.h"

/* All the functions that a test can replace: what they return, their names, and their arguments. Only the ones that are
 * in the list of the tests for this system are used.
 */

#define REPLACED_accept(FUNCTION)                                                                                      \
	FUNCTION(int, accept, (int fd, struct sockaddr *address, socklen_t *size), (fd, address, size))
#define REPLACED_accept4(FUNCTION)                                                                                     \
	FUNCTION(int, accept4, (int fd, struct sockaddr *address, socklen_t *size, int flags),                         \
		 (fd, address, size, flags))
#define REPLACED_bind(FUNCTION)                                                                                        \
	FUNCTION(int, bind, (int fd, const struct sockaddr *address, socklen_t size), (fd, address, size))
#define REPLACED_clock_gettime(FUNCTION)                                                                               \
	FUNCTION(int, clock_gettime, (clockid_t clock, struct timespec * now), (clock, now))
#define REPLACED_closedir(FUNCTION) FUNCTION(int, closedir, (DIR * dir), (dir))
#define REPLACED_connect(FUNCTION)                                                                                     \
	FUNCTION(int, connect, (int fd, const struct sockaddr *address, socklen_t size), (fd, address, size))
#define REPLACED_eventfd(FUNCTION) FUNCTION(int, eventfd, (unsigned int value, int flags), (value, flags))
#define REPLACED_fallocate(FUNCTION)                                                                                   \
	FUNCTION(int, fallocate, (int fd, int mode, off_t offset, off_t size), (fd, mode, offset, size))
#define REPLACED_fdopendir(FUNCTION) FUNCTION(DIR *, fdopendir, (int fd), (fd))
#define REPLACED_fstat(FUNCTION)     FUNCTION(int, fstat, (int fd, struct stat *st), (fd, st))
#define REPLACED_fstatat(FUNCTION)                                                                                     \
	FUNCTION(int, fstatat, (int fd, const char *path, struct stat *st, int flags), (fd, path, st, flags))
#define REPLACED_fsync(FUNCTION) FUNCTION(int, fsync, (int fd), (fd))
#define REPLACED_getaddrinfo(FUNCTION)                                                                                 \
	FUNCTION(int, getaddrinfo,                                                                                     \
		 (const char *host, const char *service, const struct addrinfo *hints, struct addrinfo **result),      \
		 (host, service, hints, result))
#define REPLACED_getpeername(FUNCTION)                                                                                 \
	FUNCTION(int, getpeername, (int fd, struct sockaddr *address, socklen_t *size), (fd, address, size))
#define REPLACED_getrandom(FUNCTION)                                                                                   \
	FUNCTION(ssize_t, getrandom, (void *buffer, size_t size, unsigned int flags), (buffer, size, flags))
#define REPLACED_lseek(FUNCTION)		     FUNCTION(off_t, lseek, (int fd, off_t offset, int whence), (fd, offset, whence))
#define REPLACED_mkdir(FUNCTION)		     FUNCTION(int, mkdir, (const char *path, mode_t mode), (path, mode))
#define REPLACED_ocre_platform_clock_delay(FUNCTION) FUNCTION(int64_t, ocre_platform_clock_delay, (void), ())
#define REPLACED_ocre_platform_download(FUNCTION)                                                                      \
	FUNCTION(int, ocre_platform_download,                                                                          \
		 (struct ocre_platform_downloads * downloads, const struct ocre_platform_request *request,             \
		  struct ocre_error *error),                                                                           \
		 (downloads, request, error))
#define REPLACED_ocre_platform_downloads_open(FUNCTION)                                                                \
	FUNCTION(struct ocre_platform_downloads *, ocre_platform_downloads_open, (struct ocre_error * error), (error))
#define REPLACED_ocre_platform_ecdsa_check_key(FUNCTION)                                                               \
	FUNCTION(enum ocre_platform_ecdsa_result, ocre_platform_ecdsa_check_key,                                       \
		 (enum ocre_platform_ecdsa_curve curve, const uint8_t *key), (curve, key))
#define REPLACED_ocre_platform_ecdsa_hash(FUNCTION)                                                                    \
	FUNCTION(int, ocre_platform_ecdsa_hash,                                                                        \
		 (enum ocre_platform_ecdsa_curve curve, const void *start, size_t start_size, const void *data,        \
		  size_t size, uint8_t *hash),                                                                         \
		 (curve, start, start_size, data, size, hash))
#define REPLACED_ocre_platform_ecdsa_verify(FUNCTION)                                                                  \
	FUNCTION(enum ocre_platform_ecdsa_result, ocre_platform_ecdsa_verify,                                          \
		 (enum ocre_platform_ecdsa_curve curve, const uint8_t *key, const uint8_t *signature,                  \
		  const uint8_t *hash),                                                                                \
		 (curve, key, signature, hash))
#define REPLACED_ocre_platform_get_free_space(FUNCTION)                                                                \
	FUNCTION(int, ocre_platform_get_free_space, (const char *path, uint64_t *size), (path, size))
#define REPLACED_ocre_platform_is_stream(FUNCTION)	 FUNCTION(bool, ocre_platform_is_stream, (int fd), (fd))
#define REPLACED_ocre_platform_is_terminal(FUNCTION)	 FUNCTION(bool, ocre_platform_is_terminal, (int fd), (fd))
#define REPLACED_ocre_platform_local_is_wanted(FUNCTION) FUNCTION(bool, ocre_platform_local_is_wanted, (int end), (end))
#define REPLACED_ocre_platform_local_pipe(FUNCTION)                                                                    \
	FUNCTION(int, ocre_platform_local_pipe, (int ends[2], size_t size), (ends, size))
#define REPLACED_ocre_platform_lock_directory(FUNCTION)                                                                \
	FUNCTION(int, ocre_platform_lock_directory, (const char *path, bool shared), (path, shared))
#define REPLACED_ocre_platform_malloc(FUNCTION) FUNCTION(void *, ocre_platform_malloc, (size_t size), (size))
#define REPLACED_ocre_platform_open_stream(FUNCTION)                                                                   \
	FUNCTION(int, ocre_platform_open_stream, (const struct ocre_platform_stream *stream), (stream))
#define REPLACED_ocre_platform_random(FUNCTION)                                                                        \
	FUNCTION(int, ocre_platform_random, (void *buffer, size_t size), (buffer, size))
#define REPLACED_ocre_platform_random_try(FUNCTION)                                                                    \
	FUNCTION(int, ocre_platform_random_try, (void *buffer, size_t size, bool secure), (buffer, size, secure))
#define REPLACED_ocre_platform_read_available(FUNCTION)                                                                \
	FUNCTION(ssize_t, ocre_platform_read_available, (int fd, void *data, size_t size), (fd, data, size))
#define REPLACED_ocre_platform_rename_new(FUNCTION)                                                                    \
	FUNCTION(int, ocre_platform_rename_new, (const char *path, const char *new_path), (path, new_path))
#define REPLACED_ocre_platform_reserve_space(FUNCTION)                                                                 \
	FUNCTION(int, ocre_platform_reserve_space, (int fd, uint64_t size), (fd, size))
#define REPLACED_ocre_platform_sha256_create(FUNCTION)                                                                 \
	FUNCTION(struct ocre_platform_sha256 *, ocre_platform_sha256_create, (void), ())
#define REPLACED_ocre_platform_sha256_finish(FUNCTION)                                                                 \
	FUNCTION(int, ocre_platform_sha256_finish, (struct ocre_platform_sha256 * hash, uint8_t * result),             \
		 (hash, result))
#define REPLACED_ocre_platform_sha256_update(FUNCTION)                                                                 \
	FUNCTION(int, ocre_platform_sha256_update,                                                                     \
		 (struct ocre_platform_sha256 * hash, const void *data, size_t size), (hash, data, size))
#define REPLACED_ocre_util_rm_rf(FUNCTION) FUNCTION(int, ocre_util_rm_rf, (const char *path), (path))
#define REPLACED_open(FUNCTION)		   FUNCTION(int, open, (const char *path, int flags, mode_t mode), (path, flags, mode))
#define REPLACED_openat(FUNCTION)                                                                                      \
	FUNCTION(int, openat, (int fd, const char *path, int flags, mode_t mode), (fd, path, flags, mode))
#define REPLACED_poll(FUNCTION)                                                                                        \
	FUNCTION(int, poll, (struct pollfd * fds, nfds_t count, int timeout), (fds, count, timeout))
#define REPLACED_pthread_cond_destroy(FUNCTION) FUNCTION(int, pthread_cond_destroy, (pthread_cond_t * cond), (cond))
#define REPLACED_pthread_cond_init(FUNCTION)                                                                           \
	FUNCTION(int, pthread_cond_init, (pthread_cond_t * cond, const pthread_condattr_t *attr), (cond, attr))
#define REPLACED_pthread_cond_timedwait(FUNCTION)                                                                      \
	FUNCTION(int, pthread_cond_timedwait,                                                                          \
		 (pthread_cond_t * cond, pthread_mutex_t * mutex, const struct timespec *end), (cond, mutex, end))
#define REPLACED_pthread_cond_wait(FUNCTION)                                                                           \
	FUNCTION(int, pthread_cond_wait, (pthread_cond_t * cond, pthread_mutex_t * mutex), (cond, mutex))
#define REPLACED_pthread_condattr_init(FUNCTION)                                                                       \
	FUNCTION(int, pthread_condattr_init, (pthread_condattr_t * attr), (attr))
#define REPLACED_pthread_create(FUNCTION)                                                                              \
	FUNCTION(int, pthread_create,                                                                                  \
		 (pthread_t * thread, const pthread_attr_t *attr, void *(*function)(void *), void *arg),               \
		 (thread, attr, function, arg))
#define REPLACED_pthread_join(FUNCTION) FUNCTION(int, pthread_join, (pthread_t thread, void **result), (thread, result))
#define REPLACED_pthread_mutex_destroy(FUNCTION)                                                                       \
	FUNCTION(int, pthread_mutex_destroy, (pthread_mutex_t * mutex), (mutex))
#define REPLACED_pthread_mutex_init(FUNCTION)                                                                          \
	FUNCTION(int, pthread_mutex_init, (pthread_mutex_t * mutex, const pthread_mutexattr_t *attr), (mutex, attr))
#define REPLACED_pthread_mutex_lock(FUNCTION)	FUNCTION(int, pthread_mutex_lock, (pthread_mutex_t * mutex), (mutex))
#define REPLACED_pthread_mutex_unlock(FUNCTION) FUNCTION(int, pthread_mutex_unlock, (pthread_mutex_t * mutex), (mutex))
#define REPLACED_read(FUNCTION)			FUNCTION(ssize_t, read, (int fd, void *data, size_t size), (fd, data, size))
#define REPLACED_readdir(FUNCTION)		FUNCTION(struct dirent *, readdir, (DIR * dir), (dir))
#define REPLACED_recvmsg(FUNCTION)                                                                                     \
	FUNCTION(ssize_t, recvmsg, (int fd, struct msghdr *message, int flags), (fd, message, flags))
#define REPLACED_rename(FUNCTION) FUNCTION(int, rename, (const char *path, const char *new_path), (path, new_path))
#define REPLACED_renameat(FUNCTION)                                                                                    \
	FUNCTION(int, renameat, (int fd, const char *path, int new_fd, const char *new_path),                          \
		 (fd, path, new_fd, new_path))
#define REPLACED_rmdir(FUNCTION)       FUNCTION(int, rmdir, (const char *path), (path))
#define REPLACED_sem_destroy(FUNCTION) FUNCTION(int, sem_destroy, (sem_t * sem), (sem))
#define REPLACED_sem_init(FUNCTION)                                                                                    \
	FUNCTION(int, sem_init, (sem_t * sem, int shared, unsigned int value), (sem, shared, value))
#define REPLACED_send(FUNCTION)                                                                                        \
	FUNCTION(ssize_t, send, (int fd, const void *data, size_t size, int flags), (fd, data, size, flags))
#define REPLACED_sendmsg(FUNCTION)                                                                                     \
	FUNCTION(ssize_t, sendmsg, (int fd, const struct msghdr *message, int flags), (fd, message, flags))
#define REPLACED_sendto(FUNCTION)                                                                                      \
	FUNCTION(ssize_t, sendto,                                                                                      \
		 (int fd, const void *data, size_t size, int flags, const struct sockaddr *address,                    \
		  socklen_t address_size),                                                                             \
		 (fd, data, size, flags, address, address_size))
#define REPLACED_setsockopt(FUNCTION)                                                                                  \
	FUNCTION(int, setsockopt, (int fd, int level, int option, const void *value, socklen_t size),                  \
		 (fd, level, option, value, size))
#define REPLACED_sleep(FUNCTION)	FUNCTION(unsigned int, sleep, (unsigned int seconds), (seconds))
#define REPLACED_socket(FUNCTION)	FUNCTION(int, socket, (int family, int type, int protocol), (family, type, protocol))
#define REPLACED_unlinkat(FUNCTION)	FUNCTION(int, unlinkat, (int fd, const char *path, int flags), (fd, path, flags))
#define REPLACED_usleep(FUNCTION)	FUNCTION(int, usleep, (useconds_t us), (us))
#define REPLACED_write(FUNCTION)	FUNCTION(ssize_t, write, (int fd, const void *data, size_t size), (fd, data, size))
#define REPLACED_zvfs_eventfd(FUNCTION) FUNCTION(int, zvfs_eventfd, (unsigned int value, int flags), (value, flags))

enum {
#define NAME(type, name, parameters, arguments) INDEX_##name,
	UNIT_TEST_FUNCTIONS(NAME) COUNT
};

/* The ones of the current test. NULL if it has none. */
static void (*current[COUNT])(void);

#define DEFINE_(new, real, type, name, parameters, arguments)                                                          \
	type real parameters;                                                                                          \
	type new parameters;                                                                                           \
                                                                                                                       \
	type new parameters                                                                                            \
	{                                                                                                              \
		type(*const replacement) parameters = (type(*) parameters)current[INDEX_##name];                       \
                                                                                                                       \
		return replacement ? replacement arguments : real arguments;                                           \
	}

#define DEFINE(type, name, parameters, arguments)                                                                      \
	DEFINE_EXPANDED(NEW_##name, REAL_##name, type, name, parameters, arguments)
#define DEFINE_EXPANDED(new, real, type, name, parameters, arguments)                                                  \
	DEFINE_(new, real, type, name, parameters, arguments)

UNIT_TEST_FUNCTIONS(DEFINE)

/* The build gives this name to __wrap_function() of a test */

#define DECLARE(test, function) void test##_wrap_##function(void);
UNIT_TEST_REPLACEMENTS(DECLARE)

#define DESCRIBE(test, function) {#test, INDEX_##function, test##_wrap_##function},

static const struct {
	const char *test;
	int index;
	void (*function)(void);
} replacements[] = {UNIT_TEST_REPLACEMENTS(DESCRIBE)};

void board_wrap_start(const char *test)
{
	memset(current, 0, sizeof(current));

	for (size_t i = 0; test && i < sizeof(replacements) / sizeof(replacements[0]); i++) {
		if (!strcmp(replacements[i].test, test)) {
			current[replacements[i].index] = replacements[i].function;
		}
	}
}
