/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FAKE_FDTABLE_H
#define FAKE_FDTABLE_H

#include <stdint.h>

/* The part of the interface of Zephyr that we use */

struct fd_op_vtable {
	int unused;
};

#define ZVFS_MODE_IFSOCK 0140000

void *zvfs_get_fd_obj_and_vtable(int fd, const struct fd_op_vtable **vtable, void *lock);
void zvfs_finalize_typed_fd(int fd, void *obj, const struct fd_op_vtable *vtable, uint32_t mode);

#endif /* FAKE_FDTABLE_H */
