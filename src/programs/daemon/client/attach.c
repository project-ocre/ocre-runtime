/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include "attach.h"

#define CHUNK_SIZE 4096
#define CTRL_C	   0x03

enum result {
	CONTINUE = 2,
};

static volatile sig_atomic_t interrupted;

static void handle_signal(int signal)
{
	(void)signal;

	interrupted = 1;
}

static void close_end(int *fd)
{
	if (*fd >= 0) {
		close(*fd);
		*fd = -1;
	}
}

/* The signals are blocked, except while waiting. This is the mask to wait with. */
static const sigset_t *wait_mask;

static int write_all(int fd, const char *data, size_t len)
{
	int ret = 0;
	sigset_t blocked;

	/* Who reads this can have stopped, for example a container that never reads its input. The user must still be
	 * able to leave, so the signals also end the write.
	 */

	pthread_sigmask(SIG_SETMASK, wait_mask, &blocked);

	while (len && !ret) {
		ssize_t written = interrupted ? -1 : write(fd, data, len);
		if (written < 0) {
			ret = interrupted || errno != EINTR ? -1 : 0;
			continue;
		}

		data += written;
		len -= written;
	}

	pthread_sigmask(SIG_SETMASK, &blocked, NULL);

	return ret;
}

/* Get every key immediately. Only the input changes, not how the output is shown. */
static int set_raw(int fd, struct termios *old)
{
	/* If we are in the background, the terminal is not for us. But some systems have no job control, for example in
	 * the console of a small device, and then this fails.
	 */

	const pid_t foreground = tcgetpgrp(fd);

	if ((foreground >= 0 && foreground != getpgrp()) || tcgetattr(fd, old)) {
		return -1;
	}

	struct termios raw = *old;

	raw.c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR | ICRNL | IXON);
	raw.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
	raw.c_cc[VMIN] = 1;
	raw.c_cc[VTIME] = 0;

	return tcsetattr(fd, TCSANOW, &raw);
}

/* Copy the output of the container */
static int copy_output(struct ocre_attach *attach, int i)
{
	char data[CHUNK_SIZE];

	ssize_t len = read(attach->container[i], data, sizeof(data));
	if (len < 0) {
		return errno == EINTR ? CONTINUE : -1;
	}

	if (len == 0) {
		close_end(&attach->container[i]);
		return CONTINUE;
	}

	return write_all(attach->user[i], data, len) ? -1 : CONTINUE;
}

static int copy_input(struct ocre_attach *attach, bool terminal, bool *open)
{
	size_t output_len;
	char data[CHUNK_SIZE];
	char output[CHUNK_SIZE + OCRE_DETACH_KEYS_MAX];
	const char *interrupt = NULL;

	ssize_t len = read(attach->user[0], data, sizeof(data));
	if (len < 0) {
		return errno == EINTR ? CONTINUE : -1;
	}

	if (len == 0) {
		/* We can still show the output */

		*open = false;
		close_end(&attach->container[0]);
		return CONTINUE;
	}

	if (!terminal) {
		/* Not typed by a user, so no key is special */

		if (attach->container[0] >= 0 && write_all(attach->container[0], data, len)) {
			close_end(&attach->container[0]);
		}

		return CONTINUE;
	}

	bool left = ocre_util_detach_keys_match(&attach->keys, data, len, output, &output_len);

	if (output_len) {
		interrupt = memchr(output, CTRL_C, output_len);
	}

	const size_t before = interrupt ? (size_t)(interrupt - output) : output_len;

	if (attach->has_input && attach->container[0] >= 0 && write_all(attach->container[0], output, before)) {
		close_end(&attach->container[0]);
	}

	if (interrupt) {
		attach->interrupt(attach->arg);
	}

	return left ? 1 : CONTINUE;
}

static int copy(struct ocre_attach *attach, bool terminal)
{
	bool input_open = terminal || attach->has_input;

	while (attach->container[1] >= 0 || attach->container[2] >= 0) {
		int rc = CONTINUE;
		struct pollfd pfds[] = {
			{.fd = input_open ? attach->user[0] : -1, .events = POLLIN},
			{.fd = attach->container[1], .events = POLLIN},
			{.fd = attach->container[2], .events = POLLIN},
		};

		if (interrupted) {
			return -1;
		}

		if (ppoll(pfds, sizeof(pfds) / sizeof(pfds[0]), NULL, wait_mask) < 0) {
			if (errno == EINTR) {
				continue;
			}

			perror("poll");
			return -1;
		}

		for (int i = 1; i < 3 && rc == CONTINUE; i++) {
			if (pfds[i].revents) {
				rc = copy_output(attach, i);
			}
		}

		if (rc == CONTINUE && pfds[0].revents) {
			rc = copy_input(attach, terminal, &input_open);
		}

		if (rc != CONTINUE) {
			return rc;
		}
	}

	return 0;
}

int ocre_attach_run(struct ocre_attach *attach)
{
	static const int signals[] = {SIGTERM, SIGHUP, SIGINT, SIGPIPE};
	const struct sigaction action = {.sa_handler = handle_signal};
	const struct sigaction ignore = {.sa_handler = SIG_IGN};
	struct sigaction old_actions[sizeof(signals) / sizeof(signals[0])];
	struct termios old_terminal;
	sigset_t mask, old_mask;

	/* The terminal has to be restored in any case, so nothing should end the process before that */

	interrupted = 0;
	sigemptyset(&mask);

	for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
		sigaction(signals[i], signals[i] == SIGPIPE ? &ignore : &action, &old_actions[i]);
		sigaddset(&mask, signals[i]);
	}

	pthread_sigmask(SIG_BLOCK, &mask, &old_mask);

	const bool terminal = isatty(attach->user[0]) && !set_raw(attach->user[0], &old_terminal);

	wait_mask = &old_mask;

	int ret = copy(attach, terminal);

	if (terminal) {
		tcsetattr(attach->user[0], TCSANOW, &old_terminal);
	}

	pthread_sigmask(SIG_SETMASK, &old_mask, NULL);

	for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
		sigaction(signals[i], &old_actions[i], NULL);
	}

	for (int i = 0; i < 3; i++) {
		close_end(&attach->container[i]);
	}

	return ret;
}
