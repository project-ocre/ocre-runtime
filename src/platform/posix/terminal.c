/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>

#include <ocre/platform/terminal.h>

/* The output can go to a pipe that nobody reads anymore. This is not a reason to leave the terminal as it is. */
static const int signals[OCRE_PLATFORM_TERMINAL_SIGNALS] = {SIGTERM, SIGHUP, SIGINT, SIGPIPE};

/* What the handlers of a program need. On a small device, all the programs share these variables, but each one has its
 * own handler and its own process ID. So each program has a place here, and never writes to the one of another program.
 */
struct holder {
	pthread_t waiting_thread;
	struct ocre_platform_signals *signals;
	pthread_t terminal_thread;
	pid_t pid; /* 0 if nobody has used this place yet */
	bool has_terminal;
};

#define MAX_HOLDERS 16

static struct holder holders[MAX_HOLDERS];

/* This is also called by the handler */
static struct holder *find_holder(pid_t pid)
{
	for (size_t i = 0; i < MAX_HOLDERS; i++) {
		if (__atomic_load_n(&holders[i].pid, __ATOMIC_ACQUIRE) == pid) {
			return &holders[i];
		}
	}

	return NULL;
}

/* The place of this program, or one that nobody needs anymore. Returns NULL if all of them are in use. A program keeps
 * its place until it ends: another one of its threads could get a signal just when it is not held anymore.
 */
static struct holder *get_holder(void)
{
	const pid_t pid = getpid();
	struct holder *holder = find_holder(pid);

	for (size_t i = 0; !holder && i < MAX_HOLDERS; i++) {
		pid_t old = __atomic_load_n(&holders[i].pid, __ATOMIC_ACQUIRE);

		if ((!old || (kill(old, 0) && errno == ESRCH)) &&
		    __atomic_compare_exchange_n(&holders[i].pid, &old, pid, false, __ATOMIC_ACQ_REL,
						__ATOMIC_ACQUIRE)) {
			holder = &holders[i];
		}
	}

	return holder;
}

/* A signal is for the whole program, so any thread can get it. The one that uses the terminal sees that it does not
 * wait anymore, so it has nothing else to do here. */
static void handle_signal(int signal)
{
	const int saved_errno = errno;
	const struct holder *holder = find_holder(getpid());

	if (holder && __atomic_load_n(&holder->has_terminal, __ATOMIC_ACQUIRE) &&
	    !pthread_equal(pthread_self(), holder->terminal_thread)) {
		pthread_kill(holder->terminal_thread, signal);
	}

	errno = saved_errno;
}

/* The signals that the program handles itself do not mean that the user wants to leave. They have to wait. */
static void block_handled_signals(const sigset_t *ending, sigset_t *mask)
{
	struct sigaction action;

	for (int i = 1; i < NSIG; i++) {
		if (!sigismember(ending, i) && !sigaction(i, NULL, &action) && action.sa_handler != SIG_DFL &&
		    action.sa_handler != SIG_IGN) {
			sigaddset(mask, i);
		}
	}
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
	const struct sigaction action = {.sa_handler = handle_signal};
	const struct sigaction ignore = {.sa_handler = SIG_IGN};

	sigemptyset(&blocked);

	for (int i = 0; i < OCRE_PLATFORM_TERMINAL_SIGNALS; i++) {
		sigaddset(&blocked, signals[i]);
	}

	pthread_sigmask(SIG_BLOCK, &blocked, &terminal->old_mask);

	terminal->wait_mask = terminal->old_mask;
	block_handled_signals(&blocked, &terminal->wait_mask);

	/* Without a place, only a signal that this thread gets ends the wait */

	struct holder *holder = get_holder();

	if (holder) {
		holder->terminal_thread = pthread_self();
		__atomic_store_n(&holder->has_terminal, true, __ATOMIC_RELEASE);
	}

	for (int i = 0; i < OCRE_PLATFORM_TERMINAL_SIGNALS; i++) {
		sigaction(signals[i], signals[i] == SIGPIPE ? &ignore : &action, &terminal->old_actions[i]);
	}

	terminal->raw = isatty(fd) && set_raw(fd, &terminal->old);
	terminal->input = terminal->raw || !isatty(fd) ? fd : -1;
}

/* The ones that somebody sends to end the program */
static const int ending_signals[] = {SIGTERM, SIGHUP, SIGINT};

#define ENDING_SIGNALS_COUNT (sizeof(ending_signals) / sizeof(ending_signals[0]))

/* A signal is for the whole program, so any thread can get it. Only the one that waits has to know. */
static void hold_signal(int signal)
{
	const int saved_errno = errno;
	const struct holder *holder = find_holder(getpid());

	if (holder) {
		const pthread_t thread = __atomic_load_n(&holder->waiting_thread, __ATOMIC_ACQUIRE);

		if (pthread_equal(pthread_self(), thread)) {
			holder->signals->arrived = signal;
		} else {
			pthread_kill(thread, signal);
		}
	}

	errno = saved_errno;
}

bool ocre_platform_signals_hold(struct ocre_platform_signals *signals)
{
	sigset_t blocked;
	struct sigaction old;
	const struct sigaction action = {.sa_handler = hold_signal};

	for (size_t i = 0; i < ENDING_SIGNALS_COUNT; i++) {
		if (sigaction(ending_signals[i], NULL, &old) || old.sa_handler != SIG_DFL) {
			return false;
		}
	}

	struct holder *holder = get_holder();
	if (!holder) {
		return false;
	}

	sigemptyset(&blocked);

	for (size_t i = 0; i < ENDING_SIGNALS_COUNT; i++) {
		sigaddset(&blocked, ending_signals[i]);
	}

	signals->arrived = 0;
	holder->signals = signals;
	__atomic_store_n(&holder->waiting_thread, pthread_self(), __ATOMIC_RELEASE);
	pthread_sigmask(SIG_BLOCK, &blocked, &signals->old_mask);
	signals->wait_mask = signals->old_mask;
	block_handled_signals(&blocked, &signals->wait_mask);

	for (size_t i = 0; i < ENDING_SIGNALS_COUNT; i++) {
		sigaction(ending_signals[i], &action, NULL);
	}

	return true;
}

void ocre_platform_signals_release(const struct ocre_platform_signals *signals)
{
	const struct sigaction action = {.sa_handler = SIG_DFL};

	for (size_t i = 0; i < ENDING_SIGNALS_COUNT; i++) {
		sigaction(ending_signals[i], &action, NULL);
	}

	if (signals->arrived) {
		raise(signals->arrived);
	}

	pthread_sigmask(SIG_SETMASK, &signals->old_mask, NULL);
}

ssize_t ocre_platform_terminal_read(const struct ocre_platform_terminal *terminal, void *data, size_t size)
{
	struct pollfd pfd = {.fd = terminal->input, .events = POLLIN};

	return ppoll(&pfd, 1, NULL, &terminal->wait_mask) < 0 ? -1 : read(terminal->input, data, size);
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

	struct holder *holder = find_holder(getpid());

	if (holder) {
		__atomic_store_n(&holder->has_terminal, false, __ATOMIC_RELEASE);
	}
}
