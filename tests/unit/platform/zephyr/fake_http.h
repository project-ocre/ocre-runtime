/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FAKE_HTTP_H
#define FAKE_HTTP_H

#include <stddef.h>

/** What the server answers */
struct fake_answer {
	int status;
	const char *const *parts; /**< The body, as it arrives. NULL-terminated. Each one goes to the callback alone. */
	int result;		  /**< Negative if the connection fails after all the parts */
};

extern struct fake_answer fake_answer;

/** What was requested */
extern char fake_request[256];

#endif /* FAKE_HTTP_H */
