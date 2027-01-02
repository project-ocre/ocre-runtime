/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <pthread.h>

#include <zephyr/toolchain.h>

#include <ocre/shell/zephyr.h>

#include "../monolithic/remote.h"
#include "../monolithic/server.h"

#ifdef CONFIG_OCRE_REMOTE
/* What it waits for: a new client, the end, and for each client at most 6 events */
BUILD_ASSERT(CONFIG_ZVFS_POLL_MAX >= 2 + 6 * CONFIG_OCRE_REMOTE_MAX_CLIENTS,
	     "Set CONFIG_ZVFS_POLL_MAX to at least 2 + 6 * CONFIG_OCRE_REMOTE_MAX_CLIENTS");
#endif

/* The server waits for a new command, for the end of one, and for each one that runs. With less, poll() always fails.
 */
BUILD_ASSERT(CONFIG_ZVFS_POLL_MAX >= 2 + CONFIG_OCRE_MAX_COMMANDS,
	     "Set CONFIG_ZVFS_POLL_MAX to at least 2 + CONFIG_OCRE_MAX_COMMANDS");

/* The generator of native_sim always gives the same numbers, as for the downloads with https */

#if defined(CONFIG_OCRE_REMOTE) && !defined(CONFIG_OCRE_TLS_TEST_RANDOM) &&                                            \
	(!defined(CONFIG_CSPRNG_ENABLED) || defined(CONFIG_TEST_CSPRNG_GENERATOR) ||                                   \
	 defined(CONFIG_FAKE_ENTROPY_NATIVE_SIM))
#error "CONFIG_OCRE_REMOTE needs a source of random numbers in the hardware (zephyr,entropy in the devicetree)"
#endif

int ocre_shell_zephyr_listen(void)
{
	return ocred_server_open(NULL);
}

void ocre_shell_zephyr_serve(struct ocre_context *context)
{
	/* Nothing stops them */

#ifdef CONFIG_OCRE_REMOTE
	ocred_remote_start(NULL);
#endif

	ocred_server_run(context);
}

void ocred_interrupt_thread(pthread_t thread)
{
	/* The write() to a client that is gone returns by itself */

	ARG_UNUSED(thread);
}

int ocred_create_thread(pthread_t *thread, void *(*run)(void *arg), void *arg)
{
	/* Without attributes, the stack has CONFIG_DYNAMIC_THREAD_STACK_SIZE bytes, and is freed together with the
	 * thread
	 */

	return pthread_create(thread, NULL, run, arg);
}
