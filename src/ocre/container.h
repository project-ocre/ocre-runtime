/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>

#include <ocre/ocre.h>

struct ocre_container;

/* volumes_dir is the directory of the named volumes. It is only needed if there are any in the mounts. */
struct ocre_container *ocre_container_create(const char *img_path, const char *workdir, const char *volumes_dir,
					     const char *runtime, const char *container_id, bool detached,
					     const struct ocre_container_args *arguments, int stdin_fd, int stdout_fd,
					     int stderr_fd);
int ocre_container_destroy(struct ocre_container *container);

/* The container is removed from the context by ocre_container_start(), when it exits or if it fails to start */
void ocre_container_set_auto_remove(struct ocre_container *container, struct ocre_context *context);
