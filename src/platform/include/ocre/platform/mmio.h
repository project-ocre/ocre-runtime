/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_MMIO_H
#define OCRE_PLATFORM_MMIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @file mmio.h
 * @brief The registers of a device, for the driver "mmio" of the virtual files
 *
 * Only for a system where a program has to map them first. Everywhere else, the driver uses their address.
 */

struct ocre_error;

/** Registers that are in use. Each platform defines what is in it. */
struct ocre_platform_mmio;

/**
 * @brief Map registers, so that this program can use them
 *
 * Nobody else can have one of them until ocre_platform_mmio_close(), also in another process.
 *
 * @param address The physical address of the first one
 * @param size How many bytes there are to the end of the last one
 * @param read_only They are only read
 * @param[out] mapping What to give to ocre_platform_mmio_close()
 * @param[out] registers Where this program finds the first one
 * @param error The reason of a failure. Check ocre_error_set()
 *
 * @return 0 on success, or a negative errno value: -EBUSY if somebody already has one of them
 */
int ocre_platform_mmio_open(uintptr_t address, size_t size, bool read_only, struct ocre_platform_mmio **mapping,
			    uintptr_t *registers, struct ocre_error *error);

/**
 * @brief Stop using registers. They keep what was written.
 *
 * @param mapping The one from ocre_platform_mmio_open(). It is not valid anymore
 */
void ocre_platform_mmio_close(struct ocre_platform_mmio *mapping);

#endif /* OCRE_PLATFORM_MMIO_H */
