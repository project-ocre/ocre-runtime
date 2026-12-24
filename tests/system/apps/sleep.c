/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Container that never exits by itself */

#include <stdint.h>

#define IMPORT(name)	__attribute__((import_module("wasi_snapshot_preview1"), import_name(#name)))

#define CLOCK_MONOTONIC 1
#define HOUR_NS		3600000000000

/* The tag that says that this is a clock is 0 */
struct subscription {
	uint64_t userdata;
	uint64_t tag;
	uint32_t clock;
	uint64_t timeout;
	uint64_t precision;
	uint64_t flags;
};

struct event {
	uint64_t data[4];
};

_Static_assert(sizeof(struct subscription) == 48, "Not the size of a subscription in WASI");
_Static_assert(sizeof(struct event) == 32, "Not the size of an event in WASI");

IMPORT(poll_oneoff)
int32_t poll_oneoff(const struct subscription *in, struct event *out, uint32_t count, uint32_t *events);

void _start(void)
{
	const struct subscription subscription = {.clock = CLOCK_MONOTONIC, .timeout = HOUR_NS};
	struct event event;
	uint32_t events;

	while (1) {
		poll_oneoff(&subscription, &event, 1, &events);
	}
}
