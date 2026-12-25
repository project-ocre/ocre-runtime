/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * What the thread sanitizer must not report in test_context. This is only in the build for it.
 *
 * The stress test kills containers at every possible moment, also just when they end by themselves. The runtime engine
 * does not use a lock in some of these places:
 *
 * - set_exception_visitor: a container is killed with an exception. When its main function returns, its own thread
 *   reads the exception, and clears the one that means a normal end. The container ends in both cases.
 * - wasm_cluster_search_exec_env: to kill a container, the runtime engine looks for it in the list of all of them.
 *   Another container that ends takes its only element out of its own list without the lock. The element is not freed
 *   before the search is over, because its owner needs the lock of the list of all the containers for this.
 * - os_thread_signal_init: each thread saves the old signal handlers of the process in the same global variables.
 */

const char *__tsan_default_suppressions(void)
{
	return "race:^set_exception_visitor$\n"
	       "race:^wasm_cluster_search_exec_env$\n"
	       "race:^os_thread_signal_init$\n";
}
