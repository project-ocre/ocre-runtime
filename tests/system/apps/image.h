/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_APPS_IMAGE_H
#define OCRE_TEST_APPS_IMAGE_H

#include <stdint.h>
#include <stdio.h>

#include <fcntl.h>
#include <unistd.h>

#include <unity.h>
#include <ocre/ocre.h>

/* The images of the programs in this directory are embedded in the tests */

static inline void remove_image(const struct ocre_context *context, const char *name)
{
	char path[256];

	snprintf(path, sizeof(path), "%s/images/%s", ocre_context_get_working_directory(context), name);
	unlink(path);
}

static inline void write_image(const struct ocre_context *context, const char *name, const uint8_t *data, size_t size)
{
	char path[256];

	snprintf(path, sizeof(path), "%s/images/%s", ocre_context_get_working_directory(context), name);

	/* The functions from stdio.h do not use the filesystem of Zephyr on native_sim */

	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	TEST_ASSERT_EQUAL(size, write(fd, data, size));
	TEST_ASSERT_EQUAL_INT(0, close(fd));
}

#endif /* OCRE_TEST_APPS_IMAGE_H */
