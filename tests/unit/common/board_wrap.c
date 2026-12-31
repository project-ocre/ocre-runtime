/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* On Linux, the linker replaces a function only in the program of one test. Here, all of them are in one firmware. So
 * there is one function for all the tests, which calls the one of the test that runs. If this one has none, or outside
 * of the tests, it calls the real one. Check board_test.h.
 */

#include <dirent.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <ocre/platform/ecdsa.h>
#include <ocre/platform/random.h>
#include <ocre/platform/sha256.h>

#include "board_wrap.h"

/* All the functions of UNIT_TEST_WRAP() and UNIT_TEST_WRAP_CALL(): what they return, their names, and their arguments
 */

#define FUNCTIONS(FUNCTION, CALL)                                                                                      \
	FUNCTION(enum ocre_platform_ecdsa_result, ocre_platform_ecdsa_check_key,                                       \
		 (enum ocre_platform_ecdsa_curve curve, const uint8_t *key), (curve, key))                             \
	FUNCTION(int, ocre_platform_ecdsa_hash,                                                                        \
		 (enum ocre_platform_ecdsa_curve curve, const void *start, size_t start_size, const void *data,        \
		  size_t size, uint8_t *hash),                                                                         \
		 (curve, start, start_size, data, size, hash))                                                         \
	FUNCTION(enum ocre_platform_ecdsa_result, ocre_platform_ecdsa_verify,                                          \
		 (enum ocre_platform_ecdsa_curve curve, const uint8_t *key, const uint8_t *signature,                  \
		  const uint8_t *hash),                                                                                \
		 (curve, key, signature, hash))                                                                        \
	FUNCTION(int, ocre_platform_random_try, (void *buffer, size_t size, bool secure), (buffer, size, secure))      \
	FUNCTION(struct ocre_platform_sha256 *, ocre_platform_sha256_create, (void), ())                               \
	FUNCTION(int, ocre_platform_sha256_finish, (struct ocre_platform_sha256 * hash, uint8_t * result),             \
		 (hash, result))                                                                                       \
	FUNCTION(int, ocre_platform_sha256_update,                                                                     \
		 (struct ocre_platform_sha256 * hash, const void *data, size_t size), (hash, data, size))              \
	FUNCTION(int, pthread_create,                                                                                  \
		 (pthread_t * thread, const pthread_attr_t *attr, void *(*function)(void *), void *arg),               \
		 (thread, attr, function, arg))                                                                        \
	FUNCTION(struct dirent *, readdir, (DIR * dir), (dir))                                                         \
	CALL(int, fsync, (int fd), (fd))                                                                               \
	CALL(int, rename, (const char *path, const char *new_path), (path, new_path))                                  \
	CALL(ssize_t, write, (int fd, const void *data, size_t size), (fd, data, size))

enum {
#define NAME(type, name, parameters, arguments) INDEX_##name,
	FUNCTIONS(NAME, NAME) COUNT
#undef NAME
};

/* The ones of the current test. NULL if it has none. */
static void (*current[COUNT])(void);

#define DEFINE(wrapper, real, type, name, parameters, arguments)                                                       \
	type real parameters;                                                                                          \
	type wrapper parameters;                                                                                       \
                                                                                                                       \
	type wrapper parameters                                                                                        \
	{                                                                                                              \
		type(*const replacement) parameters = (type(*) parameters)current[INDEX_##name];                       \
                                                                                                                       \
		return replacement ? replacement arguments : real arguments;                                           \
	}

#define DEFINE_FUNCTION(type, name, parameters, arguments)                                                             \
	DEFINE(__wrap_##name, __real_##name, type, name, parameters, arguments)

/* For its signals, NuttX has already given the name __wrap_write() to the write() that everybody calls. So this
 * replaces that one.
 */
#ifdef __NuttX__
#define DEFINE_CALL(type, name, parameters, arguments)                                                                 \
	DEFINE(__wrap___wrap_##name, __real___wrap_##name, type, name, parameters, arguments)
#else
#define DEFINE_CALL DEFINE_FUNCTION
#endif

FUNCTIONS(DEFINE_FUNCTION, DEFINE_CALL)

/* The list of the tests has all of this. Here, only what they replace is needed. A test that this system does not have
 * is NULL.
 */

#define UNIT_TEST(name, file)
#define UNIT_TEST_DATA(file)
#define UNIT_TEST_NUTTX(name, file)
#define UNIT_TEST_ONLY_LINUX(name)
#define UNIT_TEST_WRAP_ALL(name)
#define UNIT_TEST_WRAP_CALL(test, function) UNIT_TEST_WRAP(test, function)
#define UNIT_TEST_ZEPHYR(name, file)

#define UNIT_TEST_WRAP(test, function) void test##_wrap_##function(void) __attribute__((weak));
#include "../boards.inc"

#undef UNIT_TEST_WRAP
#define UNIT_TEST_WRAP(test, function) {#test, INDEX_##function, test##_wrap_##function},

static const struct {
	const char *test;
	int index;
	void (*function)(void);
} replacements[] = {
#include "../boards.inc"
};

void board_wrap_start(const char *test)
{
	memset(current, 0, sizeof(current));

	for (size_t i = 0; test && i < sizeof(replacements) / sizeof(replacements[0]); i++) {
		if (!strcmp(replacements[i].test, test)) {
			current[replacements[i].index] = replacements[i].function;
		}
	}
}
