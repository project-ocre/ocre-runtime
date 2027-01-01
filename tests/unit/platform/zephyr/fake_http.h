/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FAKE_HTTP_H
#define FAKE_HTTP_H

#include <poll.h>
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
	bool chunked;		  /**< It sends chunks instead. Then the parts also have the lines with the lengths. */
	const struct fake_answer *next; /**< The answer to the next request. NULL if it is the same. */
};

extern struct fake_answer fake_answer;

/** What was requested the last time */
extern char fake_request[4096];

/** Its Host header */
extern char fake_host[128];

/** The lines that the caller has added to the header, without the last end. Empty if there is none. */
extern char fake_header[256];

/** The time limit that the HTTP client got for it, in milliseconds */
extern int fake_timeout;

/** How many requests there were */
extern int fake_requests;

/** How many times the download waited for data of a server without TLS */
extern int fake_waits;

/** Such a server sends nothing more after the download waited this many times. 0 if never. */
extern int fake_silent_after;

/** How long each of these waits takes, in seconds */
extern int fake_delay;

/** How many more sockets cannot be created, because Zephyr has no place for another connection */
extern int fake_no_place;

/** The name of the server also has an address of the other family */
extern bool fake_second_address;

/** How long the download has waited for a place, in milliseconds */
extern int fake_slept;

/** poll() of the download for a server without TLS. The fake HTTP client does not use the socket. */
int __wrap_poll(struct pollfd *fds, nfds_t count, int timeout);

#endif /* FAKE_HTTP_H */
