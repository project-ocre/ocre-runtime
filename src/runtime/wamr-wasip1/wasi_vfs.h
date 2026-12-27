/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef WASI_VFS_H
#define WASI_VFS_H

#include <stdbool.h>

#include <ocre/error.h>
#include <ocre/platform/config.h>

#include <wasm_export.h>

/*
 * Virtual files for the containers, with the drivers of <ocre/vfs.h>.
 *
 * The WASI functions of WAMR are replaced. The new ones handle the virtual files, and call WAMR for everything else. A
 * container that does not need this always goes directly to WAMR.
 */

struct wasi_vfs;

#if CONFIG_OCRE_VFS

/* To be called after initializing WAMR, and before loading modules */

bool ocre_wasi_vfs_init(void);
void ocre_wasi_vfs_deinit(void);

/* context_workdir is the working directory of the context.
 *
 * The directories of the devices are stored in dir_map_list, which must be empty, and ends with NULL. It has to be
 * given to WAMR after this, without changes. The caller has to free it, also on error. error gets the
 * reason, and can be NULL.
 */
struct wasi_vfs *ocre_wasi_vfs_create(wasm_module_t module, const char *const *devices, const char *context_workdir,
				      char ***dir_map_list, size_t *dir_map_list_len, struct ocre_error *error);
void ocre_wasi_vfs_destroy(struct wasi_vfs *wasi);

/* For all of these, NULL means that the container does not have virtual files.
 *
 * Between attach and detach, the instance uses the virtual files. If it already needed them while it was created,
 * attach does nothing. Before destroying the instance, call interrupt, which wakes up all its threads. It can also be
 * called at any time, from any thread. After wasm_runtime_interrupt(), call wake, so that a thread that waits for a
 * virtual file handles it. Call detach after destroying the instance, or if it could not be created.
 */
bool ocre_wasi_vfs_attach(struct wasi_vfs *wasi, wasm_module_inst_t module_inst);
void ocre_wasi_vfs_interrupt(struct wasi_vfs *wasi);
void ocre_wasi_vfs_wake(struct wasi_vfs *wasi);
void ocre_wasi_vfs_detach(struct wasi_vfs *wasi);

#else

/* Without the virtual files, WAMR serves everything alone, and there is nothing to create. So wasi is always NULL. */

static inline bool ocre_wasi_vfs_init(void)
{
	return true;
}

static inline void ocre_wasi_vfs_deinit(void)
{
}

static inline void ocre_wasi_vfs_destroy(struct wasi_vfs *wasi)
{
	(void)wasi;
}

static inline bool ocre_wasi_vfs_attach(struct wasi_vfs *wasi, wasm_module_inst_t module_inst)
{
	(void)wasi;
	(void)module_inst;

	return true;
}

static inline void ocre_wasi_vfs_interrupt(struct wasi_vfs *wasi)
{
	(void)wasi;
}

static inline void ocre_wasi_vfs_wake(struct wasi_vfs *wasi)
{
	(void)wasi;
}

static inline void ocre_wasi_vfs_detach(struct wasi_vfs *wasi)
{
	(void)wasi;
}

#endif /* CONFIG_OCRE_VFS */

#endif /* WASI_VFS_H */
