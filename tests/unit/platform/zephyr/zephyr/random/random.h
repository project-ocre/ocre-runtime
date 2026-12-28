/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_ZEPHYR_RANDOM_H
#define OCRE_TEST_ZEPHYR_RANDOM_H

#include <stddef.h>

void sys_rand_get(void *buffer, size_t size);
int sys_csrand_get(void *buffer, size_t size);

#endif /* OCRE_TEST_ZEPHYR_RANDOM_H */
