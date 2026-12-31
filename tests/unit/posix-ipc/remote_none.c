/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The client of a system that is only a server in the network */

#include <string.h>

#include <unity.h>

#include <ocre/ipc/remote.h>

void setUp(void)
{
}

void tearDown(void)
{
}

static void test_call(void)
{
	const struct ocre_ipc_address address = {.host = "device.example", .port = "7376"};
	const struct ocre_ipc_message request = {0};
	const struct ocre_ipc_message empty = {0};
	struct ocre_ipc_message answer;
	struct ocre_error error = {0};
	struct ocre_ipc_remote *idle = NULL;

	memset(&answer, 0xaa, sizeof(answer));
	TEST_ASSERT_EQUAL_INT(-1, ocre_ipc_remote_call(&address, NULL, &idle, &request, NULL, NULL, &answer, &error));
	TEST_ASSERT_EQUAL_STRING("This system cannot connect to 'tcp://device.example:7376'", error.text);
	ocre_error_clear(&error);

	/* The caller clears it, also after a failure */

	TEST_ASSERT_EQUAL_MEMORY(&empty, &answer, sizeof(answer));

	/* The client also does this without a connection */

	TEST_ASSERT_NULL(idle);
	ocre_ipc_remote_close(idle, true);
	ocre_ipc_clear(&answer);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_call);

	return UNITY_END();
}
