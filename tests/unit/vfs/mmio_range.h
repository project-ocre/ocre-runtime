/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_MMIO_RANGE_H
#define OCRE_TEST_MMIO_RANGE_H

#include <stdint.h>

/* In a firmware, these are constants. Here, the test sets them. */

extern uintptr_t mmio_start, mmio_end;

#define CONFIG_OCRE_VFS_MMIO_START mmio_start
#define CONFIG_OCRE_VFS_MMIO_END   mmio_end

#endif /* OCRE_TEST_MMIO_RANGE_H */
