/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * What the thread sanitizer must not report in test_vfs. This is only in the build for it.
 *
 * Some containers of this test have threads that use the same memory without a lock, on purpose. This is a mistake of
 * the container, and Ocre only has to survive it. So the memory of such a container is an exception, by its address.
 * All the data of Ocre is still checked, also in the functions that copy from and to this memory.
 */

#include <stddef.h>
#include <stdint.h>

#include <wasm_export.h>

/* This is part of the sanitizer, but it has no header */
void AnnotateBenignRaceSized(const char *file, int line, const volatile void *address, size_t size,
			     const char *description);

/* The runtime engine counts who uses a descriptor, and the last one frees it. The sanitizer does not see from this
 * count that the others have finished before. */
const char *__tsan_default_suppressions(void)
{
	return "race:^fd_object_release$\n";
}

wasm_module_inst_t __real_wasm_runtime_instantiate_ex2(const wasm_module_t module,
						       const struct InstantiationArgs2 *args, char *error,
						       uint32_t error_size);

/* There are no other threads in the container before this returns */
wasm_module_inst_t __wrap_wasm_runtime_instantiate_ex2(const wasm_module_t module,
						       const struct InstantiationArgs2 *args, char *error,
						       uint32_t error_size)
{
	wasm_module_inst_t instance = __real_wasm_runtime_instantiate_ex2(module, args, error, error_size);
	wasm_memory_inst_t memory = instance ? wasm_runtime_get_default_memory(instance) : NULL;

	/* Only containers with threads have shared memory. It never moves. */

	if (memory && wasm_memory_get_shared(memory)) {
		AnnotateBenignRaceSized(__FILE__, __LINE__, wasm_memory_get_base_address(memory),
					wasm_memory_get_max_page_count(memory) * wasm_memory_get_bytes_per_page(memory),
					"memory of a container");
	}

	return instance;
}
