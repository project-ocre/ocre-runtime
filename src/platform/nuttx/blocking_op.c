/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <pthread.h>

#include <platform_api_extension.h>

/* The runtime engine interrupts a container that is blocked with a signal, and installs the handler for it only once
 * after the boot. On NuttX, all the programs have the same variables, but the handler is lost when a program exits. So
 * the next program that uses Ocre would wait forever when it kills a container.
 *
 * Use the implementation of the engine, but install the handler each time that it is initialized.
 */

static int ocre_platform_engine_blocking_op_init(void);

#define os_blocking_op_init ocre_platform_engine_blocking_op_init
#include <posix_blocking_op.c>
#undef os_blocking_op_init

int os_blocking_op_init(void)
{
	g_blocking_op_inited = false;

	return ocre_platform_engine_blocking_op_init();
}
