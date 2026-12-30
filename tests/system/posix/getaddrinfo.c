/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <netdb.h>
#include <stddef.h>

/* How much stack the C library needs depends on the computer. For "localhost", it is often less than 14 KB, but a
 * plugin of the name service can need more than 80 KB. So this always uses twice as much, in the thread of the
 * container.
 */
#define STACK_USED (160 * 1024)

int __real_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **list);
int __wrap_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **list);

int __wrap_getaddrinfo(const char *node, const char *service, const struct addrinfo *hints, struct addrinfo **list)
{
	volatile char stack[STACK_USED];

	/* The end first, as a function that is called here would do. Every page, because one of them is the guard. */

	for (size_t i = sizeof(stack); i > 0; i -= 1024) {
		stack[i - 1] = 0;
	}

	return __real_getaddrinfo(node, service, hints, list);
}
