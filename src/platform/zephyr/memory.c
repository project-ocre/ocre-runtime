/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdlib.h>

#include <ocre/platform/memory.h>

#include <zephyr/kernel.h>
#include <zephyr/multi_heap/shared_multi_heap.h>

#ifdef CONFIG_SHARED_MULTI_HEAP
void *ocre_platform_malloc(size_t size)
{
	return shared_multi_heap_aligned_alloc(SMH_REG_ATTR_EXTERNAL, 32, size);
}

void ocre_platform_free(void *ptr)
{
	shared_multi_heap_free(ptr);
}

void *ocre_platform_realloc(void *ptr, size_t size)
{
	return shared_multi_heap_realloc(SMH_REG_ATTR_EXTERNAL, ptr, size);
}

#else

#ifndef CONFIG_SOC_POSIX
#warning CONFIG_SHARED_MULTI_HEAP is not defined. Using internal RAM
#endif

void *ocre_platform_malloc(size_t size)
{
	/* Note that Zephyr does not use the C11 aligned_alloc(). The aligned_alloc
	implementation here is just a wrapper around sys_heap_aligned_alloc which does not
	have the `the size be an integral multiple of alignment` requirement and so can be used
	without any checks. */
	return aligned_alloc(8, size);
}

void ocre_platform_free(void *ptr)
{
	free(ptr);
}

void *ocre_platform_realloc(void *ptr, size_t size)
{
	return realloc(ptr, size);
}

#endif
