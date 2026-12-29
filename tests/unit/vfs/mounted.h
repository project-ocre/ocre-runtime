/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_MOUNTED_H
#define OCRE_TEST_MOUNTED_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <ocre/vfs.h>
#include "../../../src/vfs/vfs_container.h"

/* One virtual file in a container that runs, to test a driver through the core as a container would */

#define MOUNTED_PATH "/f"

/** NULL if nothing is mounted */
extern struct ocre_vfs *mounted_vfs;

/** @brief Mount "/f=DEVICE", and start. Returns false if it is refused. */
bool mounted_create(const char *device);

/**
 * @brief Mount "/f=DEVICE" again and again, and each time another allocation of memory fails
 *
 * It must be refused each time, until no allocation fails anymore. Then it is mounted.
 */
void mounted_create_no_memory(const char *device);

/** @brief Unmount it, if there is something. For tearDown(). */
void mounted_destroy(void);

/** @brief Open it. Returns 0, or a negative errno value. */
int mounted_open(int flags, bool nonblock, struct ocre_vfs_file **file);

/** @brief Open "/f/PATH" */
int mounted_open_path(const char *path, int flags, bool nonblock, struct ocre_vfs_file **file);

/** @brief Get the name of an entry of the directory "/f/PATH" */
int mounted_readdir(const char *path, unsigned int index, char *name, size_t size);

/** @brief The same as mounted_open(), but it has to work */
struct ocre_vfs_file *mounted_file(int flags, bool nonblock);

/** @brief Get information about "/f/PATH", or about "/f" if it is "" */
int mounted_stat(const char *path, struct ocre_vfs_stat *st);

/** @brief Tell if "/f" is what a program needs that has the protocol PROTOCOL, with one word. The word can be NULL. */
bool mounted_fits(const char *protocol, const char *word);

/** @brief Read text without waiting. Fails if it is not the expected one. */
void mounted_expect(struct ocre_vfs_file *file, const char *text);

/** @brief Write text without waiting. Returns the size, or a negative errno value. */
int mounted_write(struct ocre_vfs_file *file, const char *text);

#endif /* OCRE_TEST_MOUNTED_H */
