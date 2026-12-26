/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FAKE_HTTP_H
#define FAKE_HTTP_H

#include <stdbool.h>
#include <stddef.h>

/** What the server answers */
struct fake_answer {
	int status;
	const char *const *parts; /**< The body, as it arrives. NULL-terminated. Each one goes to the callback alone. */
	int result;		  /**< Negative if the connection fails after all the parts */
	const char *headers;	  /**< Complete lines, each one with \\n. NULL if there is none. */
	size_t headers_part;	  /**< How much of them arrives at once. 0 for everything. */
	bool no_length;		  /**< The server does not tell the length of the body */
	bool chunked;		  /**< It tells the length of each part instead */
	const struct fake_answer *next; /**< The answer to the next request. NULL if it is the same. */
};

extern struct fake_answer fake_answer;

/** What was requested the last time */
extern char fake_request[4096];

/** How many requests there were */
extern int fake_requests;

#endif /* FAKE_HTTP_H */
