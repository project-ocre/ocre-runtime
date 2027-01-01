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
#include <ocre/runtime/vtable.h>

#include <wasm_export.h>

/**
 * @file
 * @brief Virtual files for the containers, with the drivers of ocre/vfs.h
 *
 * The WASI functions of the runtime engine are replaced. The new ones handle the virtual files, and call the original
 * ones for everything else. A container that does not need this always goes directly to the original ones.
 *
 * Without CONFIG_OCRE_VFS, the runtime engine serves everything alone, and there is nothing to create. So struct
 * wasi_vfs is then always NULL, and these functions do nothing.
 */

/** The virtual files of one instance. For all the functions, NULL means that the container does not have any. */
struct wasi_vfs;

#ifdef CONFIG_OCRE_VFS

/**
 * @brief Replace the WASI functions
 *
 * To be called after initializing the runtime engine, and before loading modules.
 *
 * @return False on failure
 */
bool ocre_wasi_vfs_init(void);

/**
 * @brief The opposite of ocre_wasi_vfs_init(). To be called before the runtime engine is destroyed.
 */
void ocre_wasi_vfs_deinit(void);

/**
 * @brief Create the virtual files of a container
 *
 * @param module The module of the container
 * @param devices What to mount. This is not always the list in args
 * @param args What was given to the runtime engine
 * @param[in,out] dir_map_list The directories of the devices are stored here. It must be empty, and ends with NULL. It
 * has to be given to the runtime engine after this, without changes. The caller has to free it, also on error.
 * @param[in,out] dir_map_list_len How many there are, without the NULL
 *
 * @return The virtual files. NULL on failure, with the reason in the error of args.
 */
struct wasi_vfs *ocre_wasi_vfs_create(wasm_module_t module, const char *const *devices,
				      const struct ocre_runtime_create_args *args, char ***dir_map_list,
				      size_t *dir_map_list_len);

/**
 * @brief Free the virtual files of a container
 */
void ocre_wasi_vfs_destroy(struct wasi_vfs *wasi);

/**
 * @brief Let an instance use the virtual files, until ocre_wasi_vfs_detach()
 *
 * If it already needed them while it was created, this does nothing.
 *
 * @return False on failure. Then ocre_wasi_vfs_detach() is still needed.
 */
bool ocre_wasi_vfs_attach(struct wasi_vfs *wasi, wasm_module_inst_t module_inst);

/**
 * @brief Let everything that waits for a virtual file fail, because the instance has to end
 *
 * Call it before destroying the instance: it wakes up all its threads. It can also be called at any time, from any
 * thread.
 */
void ocre_wasi_vfs_interrupt(struct wasi_vfs *wasi);

/**
 * @brief Call it after wasm_runtime_interrupt(), so that a thread that waits for a virtual file handles it
 */
void ocre_wasi_vfs_wake(struct wasi_vfs *wasi);

/**
 * @brief The opposite of ocre_wasi_vfs_attach()
 *
 * Call it after destroying the instance, or if it could not be created.
 */
void ocre_wasi_vfs_detach(struct wasi_vfs *wasi);

#else

/* Check the comment of this file */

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
