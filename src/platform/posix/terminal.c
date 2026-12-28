/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <signal.h>
#include <unistd.h>

#include <ocre/platform/terminal.h>

/* The output can go to a pipe that nobody reads anymore. This is not a reason to leave the terminal as it is. */
static const int signals[OCRE_PLATFORM_TERMINAL_SIGNALS] = {SIGTERM, SIGHUP, SIGINT, SIGPIPE};

/* Who waits sees that there was a signal, so there is nothing else to do */
static void handle_signal(int signal)
{
	(void)signal;
}

/* Get every key immediately. Only the input changes, not how the output is shown. */
static bool set_raw(int fd, struct termios *old)
{
	/* If we are in the background, the terminal is not for us. But some systems have no job control, for example in
	 * the console of a small device, and then this fails.
	 */

	const pid_t foreground = tcgetpgrp(fd);

	if ((foreground >= 0 && foreground != getpgrp()) || tcgetattr(fd, old)) {
		return false;
	}

	struct termios raw = *old;

	raw.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
	raw.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
	raw.c_cc[VMIN] = 1;
	raw.c_cc[VTIME] = 0;

	return !tcsetattr(fd, TCSANOW, &raw);
}

void ocre_platform_terminal_open(struct ocre_platform_terminal *terminal, int fd)
{
	sigset_t blocked;
	struct sigaction other;
	const struct sigaction action = {.sa_handler = handle_signal};
	const struct sigaction ignore = {.sa_handler = SIG_IGN};

	sigemptyset(&blocked);

	for (int i = 0; i < OCRE_PLATFORM_TERMINAL_SIGNALS; i++) {
		sigaddset(&blocked, signals[i]);
	}

	pthread_sigmask(SIG_BLOCK, &blocked, &terminal->old_mask);

	/* The signals that the program handles itself do not mean that the user wants to leave. They have to wait. */

	terminal->wait_mask = terminal->old_mask;

	for (int i = 1; i < NSIG; i++) {
		if (!sigismember(&blocked, i) && !sigaction(i, NULL, &other) && other.sa_handler != SIG_DFL &&
		    other.sa_handler != SIG_IGN) {
			sigaddset(&terminal->wait_mask, i);
		}
	}

	for (int i = 0; i < OCRE_PLATFORM_TERMINAL_SIGNALS; i++) {
		sigaction(signals[i], signals[i] == SIGPIPE ? &ignore : &action, &terminal->old_actions[i]);
	}

	terminal->raw = isatty(fd) && set_raw(fd, &terminal->old);
	terminal->input = terminal->raw || !isatty(fd) ? fd : -1;
}

void ocre_platform_terminal_close(const struct ocre_platform_terminal *terminal)
{
	if (terminal->raw) {
		tcsetattr(terminal->input, TCSANOW, &terminal->old);
	}

	pthread_sigmask(SIG_SETMASK, &terminal->old_mask, NULL);

	for (int i = 0; i < OCRE_PLATFORM_TERMINAL_SIGNALS; i++) {
		sigaction(signals[i], &terminal->old_actions[i], NULL);
	}
}
