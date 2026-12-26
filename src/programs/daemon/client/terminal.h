/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_CLIENT_TERMINAL_H
#define OCRE_CLIENT_TERMINAL_H

#include <signal.h>
#include <stdbool.h>
#include <termios.h>

#define OCRE_CLIENT_TERMINAL_SIGNALS 4

/* The terminal of the user, while they are attached to a container */
struct ocre_client_terminal {
	int input; /**< What the container can read. Negative if we are in the background, because then it is not for
		      us. */
	bool raw;  /**< It is a terminal, and gives every key immediately */

	/** The signals to block while waiting. If one of the others arrives, the user wants to end this. */
	sigset_t wait_mask;

	sigset_t old_mask;
	struct termios old;
	struct sigaction old_actions[OCRE_CLIENT_TERMINAL_SIGNALS];
};

/**
 * @brief If this is a terminal, let it give every key immediately. Close it in any case with
 * ocre_client_terminal_close().
 *
 * From now on, the signals that would end the process only end what waits with the mask, so that the terminal can be
 * restored.
 */
void ocre_client_terminal_open(struct ocre_client_terminal *terminal, int fd);

/**
 * @brief Restore the terminal and the signals
 */
void ocre_client_terminal_close(const struct ocre_client_terminal *terminal);

#endif /* OCRE_CLIENT_TERMINAL_H */
