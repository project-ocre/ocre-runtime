/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_TERMINAL_H
#define OCRE_PLATFORM_TERMINAL_H

#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>
#include <termios.h>

/** How many signals would end the process: SIGTERM, SIGHUP, SIGINT and SIGPIPE */
#define OCRE_PLATFORM_TERMINAL_SIGNALS 4

/** The terminal of the user, while they are attached to a container */
struct ocre_platform_terminal {
	int input; /**< What the container can read. Negative if we are in the background, because then it is not for
		      us. */
	bool raw;  /**< It is a terminal, and gives every key immediately */

	/** The signals to block while waiting. If one of the others arrives, the user wants to end this. */
	sigset_t wait_mask;

	sigset_t old_mask;  /**< What ocre_platform_terminal_close() restores, as the next two */
	struct termios old; /**< Only if it is raw */
	struct sigaction old_actions[OCRE_PLATFORM_TERMINAL_SIGNALS];
};

/**
 * @brief If this is a terminal, let it give every key immediately. Close it in any case with
 * ocre_platform_terminal_close().
 *
 * From now on, the signals that would end the process only end what waits with the mask, so that the terminal can be
 * restored. It does not matter which thread gets them. Only one thread can use this at the same time.
 */
void ocre_platform_terminal_open(struct ocre_platform_terminal *terminal, int fd);

/**
 * @brief Restore the terminal and the signals
 */
void ocre_platform_terminal_close(const struct ocre_platform_terminal *terminal);

/**
 * @brief Wait for something that the user types, and read it
 *
 * @return Same as read(). If a signal has arrived that would end the process, -1, and errno is EINTR.
 */
ssize_t ocre_platform_terminal_read(const struct ocre_platform_terminal *terminal, void *data, size_t size);

/**
 * @brief Find out if this is a terminal
 */
bool ocre_platform_is_terminal(int fd);

/** The signals of the user that end this program, while a container uses its terminal */
struct ocre_platform_signals {
	/** The signals to block while waiting. If one of the others arrives, the wait has to end. */
	sigset_t wait_mask;

	volatile sig_atomic_t arrived; /**< Its number. 0 if there was none */

	sigset_t old_mask; /**< What ocre_platform_signals_release() restores */
};

/**
 * @brief From now on, SIGTERM, SIGHUP and SIGINT do not end the program
 *
 * They only end a wait with the mask. Only one thread can use this at the same time.
 *
 * @param signals Until ocre_platform_signals_release()
 *
 * @return false if the program ignores one of them or handles it itself, or if too many programs do this at the same
 * time. Then nothing has changed, and there is nothing to release.
 */
bool ocre_platform_signals_hold(struct ocre_platform_signals *signals);

/** @brief The opposite of ocre_platform_signals_hold(). If one has arrived, it ends the program now. */
void ocre_platform_signals_release(const struct ocre_platform_signals *signals);

/**
 * @brief Read what is there, without waiting, from a file descriptor that can also block
 *
 * @return Same as read(). If there is nothing yet, -1, and errno is EAGAIN.
 */
ssize_t ocre_platform_read_available(int fd, void *data, size_t size);

#endif /* OCRE_PLATFORM_TERMINAL_H */
