/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TESTS_H
#define OCRE_TESTS_H

#include <stddef.h>

struct ocre_test_image {
	const char *name;
	const unsigned char *data;
	size_t size;
};

/* The last one has no name. They are in images.c, which is created by build.sh. */
extern const struct ocre_test_image ocre_test_images[];

int ocre_test_suite(void);

#endif /* OCRE_TESTS_H */
