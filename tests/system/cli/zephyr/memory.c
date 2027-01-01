/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/sys_heap.h>

/* "kernel heap" only shows one of the heaps. Ocre also uses the one of the C library and the external RAM. */
static int used_memory(const struct shell *sh, size_t argc, char **argv)
{
	size_t used = 0;
	struct sys_heap **heaps;
	const int count = sys_heap_array_get(&heaps);

	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	if (count <= 0 || count >= CONFIG_SYS_HEAP_ARRAY_SIZE) {
		shell_error(sh, "There are %d heaps, and there is only space for %d", count,
			    CONFIG_SYS_HEAP_ARRAY_SIZE);
		return -ENOSPC;
	}

	for (int i = 0; i < count; i++) {
		struct sys_memory_stats stats;
		const int rc = sys_heap_runtime_stats_get(heaps[i], &stats);

		if (rc) {
			shell_error(sh, "Cannot read heap %d: %d", i, rc);
			return rc;
		}

		used += stats.allocated_bytes;
	}

	shell_print(sh, "%zu", used);

	return 0;
}

SHELL_CMD_REGISTER(used_memory, NULL, "Show how much memory is used in all the heaps", used_memory);
