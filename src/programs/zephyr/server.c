/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <pthread.h>

#include <ocre/shell/zephyr.h>

#include "../monolithic/server.h"

int ocre_shell_zephyr_listen(void)
{
	return ocred_server_open(NULL);
}

void ocre_shell_zephyr_serve(struct ocre_context *context)
{
	/* Nothing stops it */

	ocred_server_run(context);
}

int ocred_create_thread(pthread_t *thread, void *(*run)(void *arg), void *arg)
{
	/* Without attributes, the stack has CONFIG_DYNAMIC_THREAD_STACK_SIZE bytes, and is freed together with the
	 * thread
	 */

	return pthread_create(thread, NULL, run, arg);
}
