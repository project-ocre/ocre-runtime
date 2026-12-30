/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef FAKE_TLS_H
#define FAKE_TLS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* TLS sockets that behave as the ones of Zephyr. They are not encrypted. */

struct fake_tls {
	/* What the test chooses */

	uint32_t problems; /**< What is wrong with the certificate of the server, as in Mbed TLS */
	int error;	   /**< errno of a handshake that fails for another reason */

	int receive_error; /**< errno of recv(). EAGAIN is its time limit. */
	int closed_after; /**< The server closes the connection after we waited for data this many times. 0 if never. */

	/* What was requested for the last socket */

	int protocol;
	int verify;	  /**< -1 if it was not set */
	bool has_timeout; /**< For recv() */
	bool has_send_timeout;
	char hostname[128];
	int handshakes; /**< The ones that were successful */
	int waits;	/**< How many times we waited for data */
	int discarded;	/**< How many connections do not stay in Zephyr after close() */
	int tunnels;	/**< How many TLS sockets have used another connection */

	/* The certificates that are trusted */

	const void *certificates;
	size_t certificates_len;
	int tag;

	/* The ones with the next tag, which are only for one download */

	const char *special;
	const char *last_special; /**< The ones of the last download that had some. They stay here. */
	int tags;		  /**< How many tags the last socket has */
};

extern struct fake_tls fake_tls;

#endif /* FAKE_TLS_H */
