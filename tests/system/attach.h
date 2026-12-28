/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Tests of "ocre attach", for the daemon and for daemonless. OCRE_CLI has the path of the command line. */

#include <fcntl.h>
#include <poll.h>
#include <pty.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include <unity.h>

#define ATTACH_TIMEOUT_MS 10000

/* What a person has: a command that runs in a terminal */
struct terminal {
	pid_t pid;
	int fd;
	char output[8192];
	size_t len;
};

static void terminal_start(struct terminal *terminal, const char *command)
{
	terminal->len = 0;
	terminal->output[0] = '\0';
	terminal->pid = forkpty(&terminal->fd, NULL, NULL, NULL);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, terminal->pid);

	if (!terminal->pid) {
		execl("/bin/sh", "sh", "-c", command, NULL);
		_exit(127);
	}
}

/* Returns false if there is nothing else to read */
static bool terminal_read(struct terminal *terminal, int timeout_ms)
{
	struct pollfd pfd = {.fd = terminal->fd, .events = POLLIN};

	if (poll(&pfd, 1, timeout_ms) != 1) {
		return false;
	}

	ssize_t len =
		read(terminal->fd, terminal->output + terminal->len, sizeof(terminal->output) - 1 - terminal->len);
	if (len <= 0) {
		return false;
	}

	terminal->len += len;
	terminal->output[terminal->len] = '\0';

	return true;
}

/* Wait until this appears, and forget everything until there */
static void terminal_expect(struct terminal *terminal, const char *text)
{
	char *found;

	while (!(found = strstr(terminal->output, text))) {
		TEST_ASSERT_TRUE_MESSAGE(terminal_read(terminal, ATTACH_TIMEOUT_MS), terminal->output);
	}

	found += strlen(text);
	terminal->len -= found - terminal->output;
	memmove(terminal->output, found, terminal->len + 1);
}

/* The message comes before the terminal gives each key to the container. Until then, it would show them itself. */
static void terminal_expect_attached(struct terminal *terminal)
{
	struct termios attributes;

	terminal_expect(terminal, "Attached to 'id'");

	for (int i = 0; i < ATTACH_TIMEOUT_MS; i++) {
		TEST_ASSERT_EQUAL_INT(0, tcgetattr(terminal->fd, &attributes));

		if (!(attributes.c_lflag & ICANON)) {
			return;
		}

		usleep(1000);
	}

	TEST_FAIL_MESSAGE("The terminal does not change");
}

/* Wait for what the user sees while typing, and for what the container writes then. If the computer is busy, Linux can
 * deliver the echo of a terminal later than the output.
 */
static void terminal_expect_echo(struct terminal *terminal, const char *echo, const char *output)
{
	char usual[64];
	char late[64];

	snprintf(usual, sizeof(usual), "%s%s", echo, output);
	snprintf(late, sizeof(late), "%s%s", output, echo);

	while (!strstr(terminal->output, usual) && !strstr(terminal->output, late)) {
		TEST_ASSERT_TRUE_MESSAGE(terminal_read(terminal, ATTACH_TIMEOUT_MS), terminal->output);
	}

	terminal_expect(terminal, strstr(terminal->output, usual) ? usual : late);
}

static void terminal_type(const struct terminal *terminal, const char *text)
{
	TEST_ASSERT_EQUAL_INT(strlen(text), write(terminal->fd, text, strlen(text)));
}

/* Wait until the command ends. Returns its status. */
static int terminal_end(struct terminal *terminal)
{
	int status;

	while (terminal_read(terminal, ATTACH_TIMEOUT_MS)) {
	}

	/* If it is still running, this makes the test fail instead of hanging */

	usleep(200000);
	if (waitpid(terminal->pid, &status, WNOHANG) != terminal->pid) {
		kill(terminal->pid, SIGKILL);
		waitpid(terminal->pid, &status, 0);
		status = -1;
	}

	close(terminal->fd);

	return status == -1 ? -1 : WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

static void attach_run(const char *command, const char *expected)
{
	char output[1024];

	run(command, output, sizeof(output));
	TEST_ASSERT_EQUAL_STRING_MESSAGE(expected, output, command);
}

static void assert_running(void)
{
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING,
			  ocre_container_get_status(ocre_context_get_container_by_id(context, "id", NULL)));
}

void test_attach_input(void)
{
	static struct terminal terminal;

	attach_run(OCRE_CLI " run -d -i -n id cat.wasm", "id\n");

	/* The user sees what they type, and what the container writes */

	terminal_start(&terminal, OCRE_CLI " attach id; echo status=$?; stty -a");
	terminal_expect_attached(&terminal);
	terminal_type(&terminal, "helo\177lo\r");
	terminal_expect_echo(&terminal, "helo\b \blo\r\r\n", "hello\r\n");

	/* Ctrl-X alone does not leave */

	terminal_type(&terminal, "\030x\r");
	terminal_expect(&terminal, "\030x\r\n");
	assert_running();

	terminal_type(&terminal, "\030");
	terminal_type(&terminal, "d");
	terminal_expect(&terminal, "still running");
	terminal_expect(&terminal, "status=0");

	/* The terminal is as before */

	terminal_expect(&terminal, " icanon ");
	terminal_expect(&terminal, " echo ");
	TEST_ASSERT_EQUAL_INT(0, terminal_end(&terminal));

	/* The log only has what the container wrote */

	assert_running();
	attach_run(OCRE_CLI " logs id", "hello\n\030x\n");
}

/* As in the console of many small devices, where there is no job control */
void test_attach_without_controlling_terminal(void)
{
	static struct terminal terminal;

	attach_run(OCRE_CLI " run -d -i -n id cat.wasm", "id\n");
	terminal_start(&terminal, "setsid -w " OCRE_CLI " attach id; echo status=$?");
	terminal_expect_attached(&terminal);
	terminal_type(&terminal, "hello\r");
	terminal_expect_echo(&terminal, "hello\r\r\n", "hello\r\n");
	terminal_type(&terminal, "\030");
	terminal_type(&terminal, "d");
	terminal_expect(&terminal, "still running");
	terminal_expect(&terminal, "status=0");
	TEST_ASSERT_EQUAL_INT(0, terminal_end(&terminal));
	assert_running();
}

void test_attach_several(void)
{
	static struct terminal first, second;

	attach_run(OCRE_CLI " run -d -i -n id cat.wasm", "id\n");
	terminal_start(&first, OCRE_CLI " attach id");
	terminal_start(&second, OCRE_CLI " attach --detach-keys ctrl-p,ctrl-q id");
	terminal_expect_attached(&first);
	terminal_expect_attached(&second);
	usleep(300000);

	/* All of them can type, and see the same */

	terminal_type(&first, "one\r");
	terminal_expect_echo(&first, "one\r\r\n", "one\r\n");
	terminal_expect_echo(&second, "one\r\r\n", "one\r\n");
	terminal_type(&second, "two\r");
	terminal_expect_echo(&first, "two\r\r\n", "two\r\n");
	terminal_expect_echo(&second, "two\r\r\n", "two\r\n");

	/* If one leaves, or its terminal is closed, the others go on */

	terminal_type(&second, "\020\021");
	terminal_expect(&second, "still running");
	TEST_ASSERT_EQUAL_INT(0, terminal_end(&second));

	terminal_start(&second, OCRE_CLI " attach id");
	terminal_expect_attached(&second);
	TEST_ASSERT_EQUAL_INT(0, kill(second.pid, SIGKILL));
	TEST_ASSERT_EQUAL_INT(128 + SIGKILL, terminal_end(&second));

	terminal_type(&first, "three\r");
	terminal_expect_echo(&first, "three\r\r\n", "three\r\n");

	/* Ctrl-C kills the container */

	terminal_type(&first, "\003");
	TEST_ASSERT_EQUAL_INT(0, terminal_end(&first));
	attach_run("timeout 5 " OCRE_CLI " wait id", "137\n");
}

void test_attach_streams(void)
{
	attach_run(OCRE_CLI " run -d -i -n id cat.wasm -e", "id\n");

	/* It copies the input to stderr. What is in stdout is only what a user would see while typing. */

	attach_run("(echo hello; sleep 1; " OCRE_CLI " kill id > /dev/null) | " OCRE_CLI " attach id 2>&1 > /dev/null",
		   "hello\n");
}

/* The keys are for the shell, and not for the container */
void test_attach_in_background(void)
{
	static struct terminal terminal;

	attach_run(OCRE_CLI " run -d -i -n id cat.wasm", "id\n");
	terminal_start(&terminal, "bash -c 'set -m; " OCRE_CLI
				  " attach id & sleep 1; stty -a; read line; echo \"got <$line>\"; kill %1; wait %1'");
	terminal_expect(&terminal, "Attached");
	terminal_expect(&terminal, " icanon ");
	terminal_expect(&terminal, " echo ");
	terminal_type(&terminal, "hello\r");
	terminal_expect(&terminal, "got <hello>");
	terminal_end(&terminal);

	assert_running();
	attach_run(OCRE_CLI " logs id", "");
}

/* Somebody ends the command with a signal. The user still needs the terminal. */
void test_attach_terminated(void)
{
	static struct terminal terminal;

	attach_run(OCRE_CLI " run -d -i -n id cat.wasm", "id\n");
	terminal_start(&terminal, "sh -c 'echo pid=$$; exec " OCRE_CLI " attach id'; echo status=$?; stty -a");
	terminal_expect(&terminal, "pid=");

	while (!strchr(terminal.output, '\n')) {
		TEST_ASSERT_TRUE(terminal_read(&terminal, ATTACH_TIMEOUT_MS));
	}

	const pid_t pid = atoi(terminal.output);

	terminal_expect_attached(&terminal);
	terminal_type(&terminal, "hello\r");
	terminal_expect_echo(&terminal, "hello\r\r\n", "hello\r\n");
	TEST_ASSERT_EQUAL_INT(0, kill(pid, SIGTERM));
	terminal_expect(&terminal, "status=1");
	terminal_expect(&terminal, " icanon ");
	terminal_expect(&terminal, " echo ");
	TEST_ASSERT_EQUAL_INT(0, terminal_end(&terminal));
	assert_running();
}

/* One signal must be enough. The command cannot write anything here, because nobody reads the terminal. */
static void terminate_attached(const char *command)
{
	int status = 0;
	pid_t ended = 0;
	static struct terminal terminal;

	terminal_start(&terminal, command);
	usleep(1500000);
	TEST_ASSERT_EQUAL_INT(0, waitpid(terminal.pid, &status, WNOHANG));
	TEST_ASSERT_EQUAL_INT(0, kill(terminal.pid, SIGTERM));

	for (int i = 0; i < 300 && !ended; i++) {
		usleep(10000);
		ended = waitpid(terminal.pid, &status, WNOHANG);
	}

	if (!ended) {
		kill(terminal.pid, SIGKILL);
		waitpid(terminal.pid, &status, 0);
	}

	close(terminal.fd);
	TEST_ASSERT_TRUE_MESSAGE(ended, "The signal was lost");
	TEST_ASSERT_EQUAL_INT(1, WIFEXITED(status) ? WEXITSTATUS(status) : -1);
	assert_running();
}

void test_attach_terminated_with_a_full_terminal(void)
{
	attach_run("((while sleep 0.02 && seq 2000; do :; done) | " OCRE_CLI
		   " run -n id cat.wasm > /dev/null 2>&1 &) ; sleep 1",
		   "");
	terminate_attached("exec " OCRE_CLI " attach id 2> /dev/null");
}

void test_attach_terminated_while_nobody_reads_the_input(void)
{
	/* Complete lines, because the terminal of the container drops what does not fit in a line */

	attach_run(OCRE_CLI " run -d -i -n id " SLEEP_IMAGE "; rm -f input; mkfifo input", "id\n");
	terminate_attached("yes > input & exec " OCRE_CLI " attach id < input 2> /dev/null");
	attach_run("rm input", "");
}

static volatile sig_atomic_t alarms;

static void handle_alarm(int signum)
{
	(void)signum;

	alarms++;
}

/* A program that uses the library can have its own signals. They do not mean that the user wants to leave. */
void test_attach_with_other_signals(void)
{
	struct sigaction old_action;
	const struct sigaction action = {.sa_handler = handle_alarm};
	const struct itimerval often = {.it_interval = {.tv_usec = 20000}, .it_value = {.tv_usec = 20000}};
	const struct itimerval never = {0};

	attach_run(OCRE_CLI " run -d -i -n id cat.wasm", "id\n");
	attach_run("(sleep 1; " OCRE_CLI " kill id) > /dev/null 2>&1 &", "");

	struct ocre_container *container = ocre_context_get_container_by_id(context, "id", NULL);
	int null_fd = open("/dev/null", O_RDWR | O_CLOEXEC);

	alarms = 0;
	sigaction(SIGALRM, &action, &old_action);
	setitimer(ITIMER_REAL, &often, NULL);

	const int rc = ocre_container_attach(container, null_fd, null_fd, null_fd, NULL, NULL);

	setitimer(ITIMER_REAL, &never, NULL);
	sigaction(SIGALRM, &old_action, NULL);
	close(null_fd);

	TEST_ASSERT_EQUAL_INT(0, rc);
	TEST_ASSERT_GREATER_THAN_INT(0, alarms);
}

void test_attach_without_input(void)
{
	static struct terminal terminal;

	/* Only the output, because the input comes from somewhere else */

	attach_run("((sleep 2; echo one; sleep 1) | " OCRE_CLI " run -n id cat.wasm > /dev/null 2>&1 &) ; sleep 1", "");
	terminal_start(&terminal, OCRE_CLI " attach id");
	terminal_expect_attached(&terminal);
	terminal_type(&terminal, "two\r");
	terminal_expect(&terminal, "\r\none\r\n");

	/* It ends together with the container */

	TEST_ASSERT_EQUAL_INT(0, terminal_end(&terminal));
	TEST_ASSERT_NULL(strstr(terminal.output, "two"));
	attach_run(OCRE_CLI " wait id", "0\n");
}

void test_attach_slow_reader(void)
{
	/* The container writes much more than what fits in a pipe, and one of the clients does not read anything. The
	 * container does not wait for it.
	 */

	attach_run("(sleep 1; seq 200000) | timeout 20 " OCRE_CLI
		   " run -n id cat.wasm > large.txt & sleep 0.5; " OCRE_CLI
		   " attach id < /dev/null | (sleep 15; cat > /dev/null) & timeout 12 " OCRE_CLI
		   " wait id; seq 200000 | cmp - large.txt && echo same; rm large.txt",
		   "0\nsame\n");
}

void test_attach_many_times(void)
{
	/* Each one ends without saying goodbye. More than the number of clients at the same time. */

	attach_run(OCRE_CLI " run -d -i -n id cat.wasm", "id\n");
	attach_run("for i in $(seq 20); do timeout -s KILL 0.1 " OCRE_CLI
		   " attach id < /dev/null 2>&1 | grep Failed; done",
		   "");
	assert_running();
}

void test_attach_fails(void)
{
	attach_run(OCRE_CLI " create -n id return0.wasm", "id\n");
	attach_run(OCRE_CLI " attach id 2>&1 || echo failed",
		   "Failed to attach to container: Container 'id' is not running\nfailed\n");
	attach_run(OCRE_CLI " attach unknown 2>/dev/null || echo failed", "failed\n");
	attach_run(OCRE_CLI " run -d -n other " SLEEP_IMAGE, "other\n");
	attach_run(OCRE_CLI " attach --detach-keys nothing other 2>&1 | grep -c 'Invalid keys'", "1\n");
	attach_run(OCRE_CLI " kill other; " OCRE_CLI " wait other; " OCRE_CLI " rm other", "other\n137\nother\n");
}

#define RUN_ATTACH_TESTS()                                                                                             \
	do {                                                                                                           \
		RUN_TEST(test_attach_input);                                                                           \
		RUN_TEST(test_attach_without_controlling_terminal);                                                    \
		RUN_TEST(test_attach_several);                                                                         \
		RUN_TEST(test_attach_streams);                                                                         \
		RUN_TEST(test_attach_in_background);                                                                   \
		RUN_TEST(test_attach_terminated);                                                                      \
		RUN_TEST(test_attach_terminated_with_a_full_terminal);                                                 \
		RUN_TEST(test_attach_terminated_while_nobody_reads_the_input);                                         \
		RUN_TEST(test_attach_with_other_signals);                                                              \
		RUN_TEST(test_attach_without_input);                                                                   \
		RUN_TEST(test_attach_slow_reader);                                                                     \
		RUN_TEST(test_attach_many_times);                                                                      \
		RUN_TEST(test_attach_fails);                                                                           \
	} while (0)
