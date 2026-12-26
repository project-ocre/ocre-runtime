/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_VFS_DRIVERS_H
#define OCRE_VFS_DRIVERS_H

#include <ocre/vfs.h>

/* The drivers of Ocre */

extern const struct ocre_vfs_driver ocre_vfs_null_driver;
extern const struct ocre_vfs_driver ocre_vfs_timer_driver;
extern const struct ocre_vfs_driver ocre_vfs_timerfd_driver;
extern const struct ocre_vfs_driver ocre_vfs_tcp_client_driver;
extern const struct ocre_vfs_driver ocre_vfs_tcp_server_driver;
extern const struct ocre_vfs_driver ocre_vfs_net_driver;
extern const struct ocre_vfs_driver ocre_vfs_bind_driver;
extern const struct ocre_vfs_driver ocre_vfs_messages_driver;
extern const struct ocre_vfs_driver ocre_vfs_stream_driver;
extern const struct ocre_vfs_driver ocre_vfs_pipe_driver;

/* Only on Zephyr and NuttX */

extern const struct ocre_vfs_driver ocre_vfs_gpio_driver;

/* Only on Zephyr */

extern const struct ocre_vfs_driver ocre_vfs_mmio_driver;

#endif /* OCRE_VFS_DRIVERS_H */
