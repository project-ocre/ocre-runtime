/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_FAIL_ALLOC_H
#define OCRE_TEST_FAIL_ALLOC_H

#include <stdbool.h>
#include <stddef.h>

/**
 * @brief Make one of the next memory allocations fail
 *
 * Only affects the current thread. The other allocations work as usual.
 *
 * @param n Which one: 1 is the next call to malloc(), calloc(), realloc() or strdup()
 */
void fail_alloc_start(int n);

/**
 * @brief Make all the allocations fail that are larger than this, until fail_alloc_stop()
 *
 * The memory of a small device can be in many pieces. Then only small blocks are left.
 */
void fail_alloc_above(size_t size);

/**
 * @brief Do not fail any more allocations
 *
 * @return true if an allocation failed since fail_alloc_start() or fail_alloc_above()
 */
bool fail_alloc_stop(void);

#endif /* OCRE_TEST_FAIL_ALLOC_H */
