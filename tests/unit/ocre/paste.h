/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_PASTE_H
#define OCRE_TEST_PASTE_H

#include <fcntl.h>
#include <stdatomic.h>
#include <stddef.h>
#include <sys/types.h>

#include <unity.h>

/* For the tests where the user pastes a long text */

/**
 * INPUT_SIZE is how much fits before the container. PASTE_SIZE is more than this, but it fits into the keyboard. For a
 * user with many pipes, Linux only makes pipes of 8192 bytes. AT_ONCE_LINES lines of 60 characters are for a container
 * that reads at once. On the boards, all of them fit before the container.
 */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define INPUT_SIZE    1024
#define PASTE_SIZE    2000
#define KEYBOARD_SIZE 2048
#define AT_ONCE_LINES 16
#else
#define INPUT_SIZE    4096
#define PASTE_SIZE    8000
#define KEYBOARD_SIZE 8192
#define AT_ONCE_LINES 50
#endif
#define AT_ONCE_SIZE (AT_ONCE_LINES * 60)

/** @brief Give the input of the container its size. On Zephyr, Ocre does this itself. */
static inline void set_input_size(int fd)
{
#ifdef __ZEPHYR__
	(void)fd;
#else
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fcntl(fd, F_SETPIPE_SZ, INPUT_SIZE));
#endif
}

/* The firmware for Zephyr has no ioctl() that tells how much waits in a pipe. So the tests count it themselves. */
static struct {
	const int *ends; /* NULL if it is not used */
	atomic_int unread;
} counted_keys[2];

/** @brief Count the bytes in this keyboard from now on. It has to be empty. */
static inline void count_keys(size_t index, const int *ends)
{
	counted_keys[index].ends = ends;
	counted_keys[index].unread = 0;
}

/** @brief For the functions that replace write() and read(), with what the real one has returned */
static inline void keys_moved(int fd, int end, ssize_t len)
{
	for (size_t i = 0; i < 2 && len > 0; i++) {
		if (counted_keys[i].ends && counted_keys[i].ends[end] == fd) {
			counted_keys[i].unread += end ? (int)len : -(int)len;
		}
	}
}

/** @brief Returns how many bytes of this keyboard nobody has read yet */
static inline int count_unread(const int *ends)
{
	for (size_t i = 0; i < 2; i++) {
		if (counted_keys[i].ends == ends) {
			return counted_keys[i].unread;
		}
	}

	TEST_FAIL_MESSAGE("Nobody counts the bytes of this keyboard");

	return -1;
}

#endif /* OCRE_TEST_PASTE_H */
