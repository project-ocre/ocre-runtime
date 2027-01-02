/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Commands of the shell, as defined in docs/using/cli/ocre.md. The messages for humans are not checked. */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef __ZEPHYR__
#include <zephyr/sys/sys_getopt.h>
#else
#include <termios.h>
#endif
#include <unistd.h>

#include <unity.h>

#include <ocre/shell/shell.h>

#include <ocre/platform/memory.h>

#include "capture.h"
#include "fail_alloc.h"
#include "fake_ocre.h"
#include "files.h"
#include "make_pipe.h"
#include "skipped.h"

#define DIGEST	     "sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"
#define SHORT_DIGEST "ba7816bf8f01"
#define IMAGE(name_)                                                                                                   \
	((struct ocre_image){.name = (name_),                                                                          \
			     .digest = DIGEST,                                                                         \
			     .platform = "wasip1/wasm",                                                                \
			     .size = 27648,                                                                            \
			     .created = "2026-12-20T10:00:00Z"})

void setUp(void)
{
	fake_ocre_reset();
	tmp_dir_create();
}

void tearDown(void)
{
	/* If a test has failed in between, nobody would see it, and also nothing of the next tests */

	capture_stop();
	fail_alloc_stop();
	tmp_dir_remove();
}

static int cancel_fd = -1;

#ifdef OCRE_TEST_BOARD_DIRECTORY
#define SLOW_TEXT 8192
#else
#define SLOW_TEXT (3 * 65536) /* A pipe has at least one page, which can have 64 KB */
#endif

/* The other end of the output, for a program that reads it slowly: only when the shell has to wait for it */
static int slow_reader = -1;
static int polls;
static char *slow_text;
static size_t slow_len;

int __real_poll(struct pollfd *fds, nfds_t count, int timeout);

int __wrap_poll(struct pollfd *fds, nfds_t count, int timeout)
{
	if (slow_reader < 0) {
		return __real_poll(fds, count, timeout);
	}

	/* The first time, there is only a signal */

	if (!polls++) {
		errno = EINTR;
		return -1;
	}

	const ssize_t len = read(slow_reader, slow_text + slow_len, SLOW_TEXT - 1 - slow_len);

	TEST_ASSERT_GREATER_THAN_INT(0, len);
	slow_len += len;

	return __real_poll(fds, count, 0);
}

/* The same as in a new process */
static void reset_options(void)
{
#ifdef __ZEPHYR__
	/* The shell of Zephyr does this before each command */

	sys_getopt_init();
#else
	optind = 0;
	opterr = 0;
#endif
}

/* As the program of the user calls it. The output is captured. */
static int run_with(struct ocre_shell_io io, int argc, char *argv[])
{
	reset_options();

	/* The memory for the test itself is not the one that is missing */

	fail_alloc_pause(true);
	capture_start();
	fail_alloc_pause(false);
	io.out = captured_file(STDOUT_FILENO);
	io.err = captured_file(STDERR_FILENO);

	const int rc = ocre_shell(fake_context, &io, argc, argv);

	capture_stop();

	return rc;
}

/* Run with separate arguments. The strings are never modified, so it is fine to remove the const. */
static int run_args(const char *const *args)
{
	char *argv[32] = {"ocre"};
	int argc = 1;

	while (args[argc - 1]) {
		argv[argc] = (char *)args[argc - 1];
		argc++;
	}

	const int result = run_with((struct ocre_shell_io){.in = fake.input, .cancel = cancel_fd}, argc, argv);

	for (int i = 0; i < FAKE_OCRE_CONTAINERS; i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, fake.containers[i].held, "The container was not released");
	}

	return result;
}

/* Run with the arguments separated by spaces */
static int run(const char *command)
{
	static char buffer[1024];
	const char *args[31] = {NULL};
	int count = 0;

	snprintf(buffer, sizeof(buffer), "%s", command);

	for (char *arg = strtok(buffer, " "); arg; arg = strtok(NULL, " ")) {
		args[count++] = arg;
	}

	fake.calls[0] = '\0';

	return run_args(args);
}

static void add_container(const char *id, ocre_container_status_t status)
{
	for (int i = 0; i < FAKE_OCRE_CONTAINERS; i++) {
		if (!fake.containers[i].id) {
			fake.containers[i].id = id;
			fake.containers[i].image = "image.wasm";
			fake.containers[i].status = status;
			return;
		}
	}

	TEST_FAIL_MESSAGE("Too many containers");
}

/* It should fail without changing anything. There should be a message, but not in the standard output. */
#define ASSERT_REFUSED(command)                                                                                        \
	do {                                                                                                           \
		TEST_ASSERT_NOT_EQUAL_MESSAGE(0, run(command), command);                                               \
		TEST_ASSERT_EQUAL_STRING_MESSAGE("", fake.calls, command);                                             \
		TEST_ASSERT_EQUAL_STRING_MESSAGE("", captured_stdout, command);                                        \
		TEST_ASSERT_NOT_EQUAL_MESSAGE('\0', captured_stderr[0], command);                                      \
	} while (0)

#define ASSERT_ACCEPTED(command, expected_calls)                                                                       \
	do {                                                                                                           \
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, run(command), command);                                               \
		TEST_ASSERT_EQUAL_STRING_MESSAGE(expected_calls, fake.calls, command);                                 \
	} while (0)

/* General */

static void test_version(void)
{
	ASSERT_ACCEPTED("version", "");
	TEST_ASSERT_NOT_NULL(strstr(captured_stdout, ocre_build_configuration.version));

	/* This program does not tell what it is */
	TEST_ASSERT_NULL(strstr(captured_stdout, "Mode:"));
	TEST_ASSERT_NOT_NULL(strstr(captured_stdout, ocre_build_configuration.commit_id));
	TEST_ASSERT_NOT_NULL(strstr(captured_stdout, ocre_build_configuration.build_info));
	TEST_ASSERT_NOT_NULL(strstr(captured_stdout, ocre_build_configuration.build_date));
}

static void test_help(void)
{
	static const char *const commands[] = {"help", "container help", "image help", "volume help"};

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, run(commands[i]), commands[i]);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, "Usage: ocre"), commands[i]);
		TEST_ASSERT_EQUAL_STRING("", fake.calls);
	}
}

/* Another program can have made the output not wait. Nothing is lost then. */
static void test_slow_reader(void)
{
	int ends[2];
	char *argv[] = {"ocre", "version", NULL};
	static char filler[512];

	TEST_ASSERT_EQUAL_INT(0, run("version"));
	make_pipe(ends);
	TEST_ASSERT_EQUAL_INT(0, fcntl(ends[0], F_SETFL, O_NONBLOCK));
	TEST_ASSERT_EQUAL_INT(0, fcntl(ends[1], F_SETFL, O_NONBLOCK));

	size_t filled = 0;
	ssize_t len;

	while ((len = write(ends[1], filler, sizeof(filler))) > 0) {
		filled += len;
	}

	slow_text = ocre_platform_malloc(SLOW_TEXT);
	TEST_ASSERT_NOT_NULL(slow_text);
	slow_reader = ends[0];
	reset_options();

	const int rc = ocre_shell(
		fake_context,
		&(struct ocre_shell_io){.in = STDIN_FILENO, .cancel = -1, .out = ends[1], .err = STDERR_FILENO}, 2,
		argv);

	slow_reader = -1;

	TEST_ASSERT_EQUAL_INT(0, rc);
	TEST_ASSERT_GREATER_THAN_INT(1, polls);

	while ((len = read(ends[0], slow_text + slow_len, SLOW_TEXT - 1 - slow_len)) > 0) {
		slow_len += len;
	}

	TEST_ASSERT_LESS_THAN_size_t(SLOW_TEXT - 1, slow_len);
	slow_text[slow_len] = '\0';
	TEST_ASSERT_EQUAL_STRING(captured_stdout, slow_text + filled);
	ocre_platform_free(slow_text);

	close(ends[0]);
	close(ends[1]);
}

static void test_invalid_commands(void)
{
	ASSERT_REFUSED("");
	ASSERT_REFUSED("nothing");
	ASSERT_REFUSED("-x ps");
	ASSERT_REFUSED("-v");
	ASSERT_REFUSED("-v -v ps");
	ASSERT_REFUSED("container");
	ASSERT_REFUSED("image");
	ASSERT_REFUSED("image nothing");
	ASSERT_REFUSED("volume");
	ASSERT_REFUSED("volume nothing");
}

static void test_invalid_container_command(void)
{
	ASSERT_REFUSED("container nothing");
}

static void test_verbose(void)
{
	add_container("c", OCRE_CONTAINER_STATUS_RUNNING);
	ASSERT_ACCEPTED("-v kill c", "kill(c) ");
}

static int verbose_calls;
static bool verbose_was_first;

/* The output is captured now, so a failed assertion would not be seen */
static void count_verbose(void)
{
	verbose_was_first = fake.calls[0] == '\0';
	verbose_calls++;
}

static void test_set_verbose(void)
{
	const struct ocre_shell_io io = {.in = -1, .cancel = -1, .set_verbose = count_verbose};

	verbose_calls = 0;
	add_container("c", OCRE_CONTAINER_STATUS_RUNNING);

	for (int verbose = 0; verbose < 2; verbose++) {
		char *argv[] = {"ocre", verbose ? "-v" : "kill", verbose ? "kill" : "c", verbose ? "c" : NULL, NULL};

		fake.calls[0] = '\0';

		const int rc = run_with(io, 3 + verbose, argv);

		TEST_ASSERT_EQUAL_INT(0, rc);
		TEST_ASSERT_EQUAL_STRING("kill(c) ", fake.calls);
		TEST_ASSERT_EQUAL_INT(verbose, verbose_calls);

		/* It must be before the command */

		TEST_ASSERT_TRUE(!verbose || verbose_was_first);
	}
}

/* Create and run */

#define DEFAULTS "detached=0 fds=0,0,0 argv=[] envp=[] capabilities=[] mounts=[]"

static void test_create_defaults(void)
{
	ASSERT_ACCEPTED("create image.wasm", "create(image.wasm runtime=- id=- " DEFAULTS ") ");
	TEST_ASSERT_EQUAL_STRING("random\n", captured_stdout);
}

static void test_create_all_options(void)
{
	ASSERT_ACCEPTED("container create -d -n my-id -r some/runtime -v /a:/b:ro -v vol_1.x:/e/f -k networking -k "
			"my:capability "
			"-e A=1 -e B= -D /dev/null=null -D /a\\=b=driver,option=5 --rm image.wasm one two",
			"create(image.wasm runtime=some/runtime id=my-id detached=1 rm fds=0,0,0 argv=[one|two] "
			"envp=[A=1|B=] capabilities=[networking|my:capability] mounts=[/a:/b:ro|vol_1.x:/e/f] "
			"devices=[/dev/null=null|/a\\=b=driver,option=5]) ");
	TEST_ASSERT_EQUAL_STRING("my-id\n", captured_stdout);
}

static void test_create_entrypoint(void)
{
	const char *const none[] = {"run", "--entrypoint", "", "image", "/other.wasm", NULL};

	ASSERT_ACCEPTED("create --entrypoint /other.wasm image -v",
			"create(image runtime=- id=- detached=0 fds=0,0,0 argv=[-v] envp=[] capabilities=[] mounts=[] "
			"entrypoint=[/other.wasm]) ");

	/* An empty one is not the same as none */

	fake_ocre_reset();
	TEST_ASSERT_EQUAL_INT(0, run_args(none));
	TEST_ASSERT_EQUAL_STRING("create(image runtime=- id=- detached=0 fds=0,0,0 argv=[/other.wasm] envp=[] "
				 "capabilities=[] mounts=[] entrypoint=[]) start(random) ",
				 fake.calls);
	ASSERT_REFUSED("create --entrypoint a --entrypoint b image");
}

/* Everything after the image is for the container, also if it looks like an option */
static void test_create_arguments_of_the_container(void)
{
	const char *const args[] = {"create", "image", "-d", "-n", "x", "--", "", "with space", "-e", "--rm", NULL};

	TEST_ASSERT_EQUAL_INT(0, run_args(args));
	TEST_ASSERT_EQUAL_STRING("create(image runtime=- id=- detached=0 fds=0,0,0 "
				 "argv=[-d|-n|x|--||with space|-e|--rm] envp=[] capabilities=[] mounts=[]) ",
				 fake.calls);
}

static void test_create_many_values(void)
{
	const char *args[31] = {"create"};
	int count = 1;

	for (int i = 0; i < 13; i++) {
		args[count++] = "-e";
		args[count++] = "V=1";
	}
	args[count] = "image";

	TEST_ASSERT_EQUAL_INT(0, run_args(args));
	TEST_ASSERT_NOT_NULL(
		strstr(fake.calls, "envp=[V=1|V=1|V=1|V=1|V=1|V=1|V=1|V=1|V=1|V=1|V=1|V=1|V=1] capabilities=[]"));
}

static void test_create_invalid_options(void)
{
	static const char *const options[] = {
		/* No image */
		"",
		"-d",
		"-n id",
		/* No value */
		"-n",
		"-e",
		/* Only once */
		"-d -d image",
		"-n a -n b image",
		"-r a -r b image",
		"--rm --rm image",
		"--restart always --restart always image",
		"--restart",
		/* Unknown */
		"-x image",
		"--unknown image",
		"--rm=1 image",
		/* Names */
		"-n .a image",
		"-n A image",
		"-n a/b image",
		/* Mounts */
		"-v volume image",
		"-v volume: image",
		"-v volume:a image",
		"-v volume:/ image",
		"-v Volume:/a image",
		"-v ../volume:/a image",
		"-v .:/a image",
		"-v /a image",
		"-v /a:b image",
		"-v /a:/b:rw image",
		"-v /a:/ image",
		"-v /a: image",
		"-v :/a image",
		/* Devices */
		"-D",
		"-D /dev/null image",
		"-D /dev/null= image",
		"-D /dev/null=,a image",
		"-D dev/null=null image",
		"-D =null image",
		"-D /a\\=null image",
	};

	for (size_t i = 0; i < sizeof(options) / sizeof(options[0]); i++) {
		char command[128];

		snprintf(command, sizeof(command), "create %s", options[i]);
		ASSERT_REFUSED(command);

		snprintf(command, sizeof(command), "run %s", options[i]);
		ASSERT_REFUSED(command);
	}
}

static void test_create_failure(void)
{
	fake.create_fails = true;
	TEST_ASSERT_NOT_EQUAL(0, run("create image"));
	TEST_ASSERT_EQUAL_STRING("", captured_stdout);
	TEST_ASSERT_EQUAL_STRING("Failed to create container: " FAKE_OCRE_REASON "\n", captured_stderr);

	TEST_ASSERT_NOT_EQUAL(0, run("run image"));
	TEST_ASSERT_NULL(strstr(fake.calls, "start"));
}

/* Without memory, nothing is created, and the user is told */
static void test_create_without_memory(void)
{
	fail_alloc_start(1);
	int rc = run("create -v a:/b -D /x=null -k c -e A=1 image");
	TEST_ASSERT_TRUE(fail_alloc_stop());

	TEST_ASSERT_EQUAL_INT(1, rc);
	TEST_ASSERT_EQUAL_STRING("", fake.calls);
	TEST_ASSERT_NOT_NULL(strstr(captured_stderr, "Not enough memory"));

	fail_alloc_start(1);
	rc = run("run image");
	TEST_ASSERT_TRUE(fail_alloc_stop());

	TEST_ASSERT_EQUAL_INT(125, rc);
	TEST_ASSERT_EQUAL_STRING("", fake.calls);
}

/* A message that does not fit in the small buffer needs memory. Without it, the beginning is still there. */
static void test_long_message_without_memory(void)
{
	char command[512];
	char name[201];

	memset(name, 'A', sizeof(name) - 1);
	name[sizeof(name) - 1] = '\0';
	snprintf(command, sizeof(command), "volume rm %s", name);

	TEST_ASSERT_NOT_EQUAL(0, run(command));
	TEST_ASSERT_NOT_NULL(strstr(captured_stderr, name));
	TEST_ASSERT_NOT_NULL(strstr(captured_stderr, "cannot start with '.' or '-'\n"));

	fail_alloc_start(1);
	int rc = run(command);
	TEST_ASSERT_TRUE(fail_alloc_stop());

	TEST_ASSERT_NOT_EQUAL(0, rc);
	TEST_ASSERT_EQUAL_INT(127, strlen(captured_stderr));
	TEST_ASSERT_EQUAL_INT(0, strncmp(captured_stderr, "Invalid characters in volume name 'AAAA", 39));
}

static void test_run(void)
{
	ASSERT_ACCEPTED("run image", "create(image runtime=- id=- " DEFAULTS ") start(random) ");

	fake_ocre_reset();
	ASSERT_ACCEPTED("container run -d -n c image a",
			"create(image runtime=- id=c detached=1 fds=0,0,0 argv=[a] envp=[] capabilities=[] mounts=[]) "
			"start(c) ");
	TEST_ASSERT_EQUAL_STRING("c\n", captured_stdout);

	fake_ocre_reset();
	ASSERT_ACCEPTED("create -d --restart on-failure:3 image",
			"create(image runtime=- id=- detached=1 fds=0,0,0 argv=[] envp=[] "
			"capabilities=[] mounts=[] restart=on-failure:3) ");
	ASSERT_ACCEPTED("run --rm image", "create(image runtime=- id=- detached=0 rm fds=0,0,0 argv=[] envp=[] "
					  "capabilities=[] mounts=[]) start(random) ");
}

static void test_run_failure(void)
{
	fake.result = -1;
	TEST_ASSERT_NOT_EQUAL(0, run("run image"));
	TEST_ASSERT_NOT_NULL(strstr(fake.calls, "start(random)"));
	TEST_ASSERT_EQUAL_STRING("Failed to start container: " FAKE_OCRE_REASON "\n", captured_stderr);
}

/* The user has to tell these from each other in a script. The numbers are the ones of docs/using/cli/ocre.md. */
static void test_exit_status(void)
{
	static const struct {
		int exit_status;
		int expected;
	} cases[] = {
		{OCRE_W_EXITCODE(0, 0), 0},
		{OCRE_W_EXITCODE(3, 0), 3},
		{OCRE_W_EXITCODE(255, 0), 255},
		{OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL), 137},
		{OCRE_W_EXITCODE(0, OCRE_SIGNAL_TERM), 143},
		{OCRE_W_EXITCODE(0, OCRE_SIGNAL_ABORT), 134},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		/* The one that "run" creates is the first one too */

		fake_ocre_reset();
		fake.containers[0].exit_code = cases[i].exit_status;
		TEST_ASSERT_EQUAL_INT(cases[i].expected, run("run image"));
		TEST_ASSERT_EQUAL_STRING("", captured_stdout);

		/* It still runs, so this is only about the start */

		fake_ocre_reset();
		fake.containers[0].exit_code = cases[i].exit_status;
		TEST_ASSERT_EQUAL_INT(0, run("run -d image"));

		fake_ocre_reset();
		add_container("c", OCRE_CONTAINER_STATUS_EXITED);
		fake.containers[0].exit_code = cases[i].exit_status;
		TEST_ASSERT_EQUAL_INT(cases[i].expected, run("start c"));
		TEST_ASSERT_EQUAL_STRING("", captured_stdout);

		fake.containers[0].detached = true;
		TEST_ASSERT_EQUAL_INT(0, run("start c"));
		TEST_ASSERT_EQUAL_STRING("c\n", captured_stdout);

		/* The command has worked. The result is what it prints. */

		TEST_ASSERT_EQUAL_INT(0, run("wait c"));
	}
}

/* Not a number that a container usually returns */
static void test_exit_status_of_failures(void)
{
	static const char *const not_started[] = {"run",	   "run -x image", "run -n",	    "start",
						  "start missing", "start c c",	   "container run", "container start"};
	static const char *const failed[] = {
		"",	     "nothing",	     "-x ps",	      "create",	    "create -x image",
		"container", "wait missing", "pause missing", "rm missing", "ps missing",
		"image",     "volume rm"};

	add_container("c", OCRE_CONTAINER_STATUS_EXITED);

	for (size_t i = 0; i < sizeof(not_started) / sizeof(not_started[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(125, run(not_started[i]), not_started[i]);
	}

	for (size_t i = 0; i < sizeof(failed) / sizeof(failed[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(1, run(failed[i]), failed[i]);
	}

	/* It is created, but it does not start */

	fake.result = -1;
	TEST_ASSERT_EQUAL_INT(125, run("run image"));
	TEST_ASSERT_EQUAL_INT(125, run("start c"));
	TEST_ASSERT_EQUAL_INT(1, run("pause c"));

	fake_ocre_reset();
	fake.create_fails = true;
	TEST_ASSERT_EQUAL_INT(125, run("run image"));
	TEST_ASSERT_EQUAL_INT(1, run("create image"));
}

static void test_missing_value(void)
{
	static const struct {
		const char *command;
		const char *message;
	} cases[] = {
		{"create -n", "Option '-n' needs a value\n"},
		{"run -d -e", "Option '-e' needs a value\n"},
		{"create --restart", "Option '--restart' needs a value\n"},
		{"create -x image", "Invalid option '-x'\n"},
		{"create --unknown image", "Invalid option '--unknown'\n"},
		{"stop -t", "Option '-t' needs a value\n"},
		{"stop -x c", "Invalid option '-x'\n"},
		{"stop --nothing c", "Invalid option '--nothing'\n"},
		{"attach --detach-keys", "Option '--detach-keys' needs a value\n"},
		{"attach -xy c", "Invalid option '-x'\n"},
		{"load --platform=wasip1/wasm -xy", "Invalid option '-x'\n"},
		{"load --platform=wasip1/wasm --xy -xy", "Invalid option '--xy'\n"},
		{"image ls --digests=yes -dq", "Invalid option '--digests=yes'\n"},
		{"load --platform=a -xy=", "Invalid option '-x'\n"},
		{"attach --unknown c", "Invalid option '--unknown'\n"},
		{"logs -x c", "Invalid option '-x'\n"},
		{"ps -ax", "Invalid option '-x'\n"},
		{"ps --all=yes", "Invalid option '--all=yes'\n"},
		{"logs --all c", "Invalid option '--all'\n"},
		{"image inspect --all a", "Invalid option '--all'\n"},
		{"image prune --all", "Invalid option '--all'\n"},
		{"image save --all a", "Invalid option '--all'\n"},
	};

	add_container("c", OCRE_CONTAINER_STATUS_RUNNING);

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		ASSERT_REFUSED(cases[i].command);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, cases[i].message), cases[i].command);
	}
}

/* The message must not have the option before it */
static void test_invalid_option_after_another_one(void)
{
	ASSERT_REFUSED("load --platform=wasip1/wasm -x");
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, "Invalid option '-x'\n"), captured_stderr);
}

/* Commands with one container */

static const struct {
	const char *command;
	const char *call;
	const char *action; /**< For the message */
} container_commands[] = {
	{"start", "start(c) ", "start"}, {"kill", "kill(c) ", "kill"},	  {"rm", "remove(c) ", "remove"},
	{"stop", "stop(c) ", "stop"},	 {"pause", "pause(c) ", "pause"}, {"unpause", "unpause(c) ", "unpause"},
};

#define CONTAINER_COMMANDS (sizeof(container_commands) / sizeof(container_commands[0]))

/* The library decides if this is possible, and tells why not */
static void test_container_commands_in_each_status(void)
{
	add_container("c", OCRE_CONTAINER_STATUS_UNKNOWN);

	/* Otherwise "start" waits for it, and does not print its ID */

	fake.containers[0].detached = true;

	for (size_t i = 0; i < CONTAINER_COMMANDS; i++) {
		for (int status = 0; status < 7; status++) {
			char command[64];

			fake.containers[0].status = status;
			snprintf(command, sizeof(command), "container %s c", container_commands[i].command);

			ASSERT_ACCEPTED(command, container_commands[i].call);
			TEST_ASSERT_EQUAL_STRING("c\n", captured_stdout);
		}
	}
}

static void test_stop(void)
{
	static const char *const invalid[] = {"stop -t c",    "stop -t 1",	    "stop -t -1 c", "stop -t x c",
					      "stop -t 1x c", "stop -t 99999999 c", "stop -x c",    "stop c -t 1"};

	add_container("c", OCRE_CONTAINER_STATUS_RUNNING);

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		ASSERT_REFUSED(invalid[i]);
	}

	ASSERT_ACCEPTED("stop c", "stop(c) ");
	TEST_ASSERT_EQUAL_INT(10000, fake.stop_timeout_ms);
	TEST_ASSERT_EQUAL_STRING("c\n", captured_stdout);

	/* All the ways to write an option */

	ASSERT_ACCEPTED("stop -t 3 c", "stop(c) ");
	TEST_ASSERT_EQUAL_INT(3000, fake.stop_timeout_ms);
	ASSERT_ACCEPTED("stop -t60 c", "stop(c) ");
	TEST_ASSERT_EQUAL_INT(60000, fake.stop_timeout_ms);
	ASSERT_ACCEPTED("stop -t 0 -- c", "stop(c) ");
	TEST_ASSERT_EQUAL_INT(0, fake.stop_timeout_ms);
}

/* The user does not want to wait anymore. A container that is not detached ends too, as on Linux. */
static void test_cancel(void)
{
	/* A container that was killed ends after 3 seconds, if the user still waits for this */

	static const struct {
		const char *command;
		const char *calls; /* The last ones */
		int times;	   /* That the user does not want to wait */
		int time_ms;
	} cases[] = {
		{"wait c", "wait(c) ", 1, 0},
		{"logs -f c", "logs(c follow=1) ", 1, 0},
		{"stop c", "stop(c) ", 1, 0},
		{"kill c", "kill(c) ", 1, 0},
		{"start c", "start(c) kill(c) wait(c) ", 1, 3000},
		{"start c", "start(c) kill(c) wait(c) ", 2, 0},
		{"run image", "start(random) kill(random) wait(random) ", 1, 3000},
		{"run image", "start(random) kill(random) wait(random) ", 2, 0},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		int ends[2];
		const char *command = cases[i].command;
		const bool kill = !strcmp(command, "kill c");

		fake_ocre_reset();
		fake.cancelled = cases[i].times;
		fake.kill_delay_ms = 3000;
		add_container("c", !strcmp(command, "start c") ? OCRE_CONTAINER_STATUS_EXITED
							       : OCRE_CONTAINER_STATUS_RUNNING);

		make_pipe(ends);
		TEST_ASSERT_EQUAL_INT(0, fcntl(ends[0], F_SETFL, O_NONBLOCK));
		cancel_fd = ends[0];
		const int rc = run(command);
		cancel_fd = -1;
		close(ends[0]);
		close(ends[1]);

		const size_t len = strlen(cases[i].calls);

		TEST_ASSERT_EQUAL_INT_MESSAGE(130, rc, command);
		TEST_ASSERT_GREATER_OR_EQUAL_size_t(len, strlen(fake.calls));
		TEST_ASSERT_EQUAL_STRING(cases[i].calls, fake.calls + strlen(fake.calls) - len);
		TEST_ASSERT_EQUAL_STRING_MESSAGE("", captured_stdout, command);
		TEST_ASSERT_EQUAL_STRING_MESSAGE(kill ? "Container 'c' was killed, but it has not ended yet\n" : "",
						 captured_stderr, command);
		TEST_ASSERT_EQUAL_INT_MESSAGE(cases[i].time_ms, fake.time_ms, command);
	}

	/* With --rm, it can already be gone. This is not a problem for the user. */

	fake_ocre_reset();
	fake.cancelled = 1;
	fake.gone_after_kill = true;
	tmp_write("cancel", "", 0);
	cancel_fd = open(tmp_path("cancel"), O_RDONLY);
	TEST_ASSERT_EQUAL_INT(130, run("run --rm image"));
	close(cancel_fd);
	cancel_fd = -1;
	TEST_ASSERT_EQUAL_STRING("", captured_stdout);
	TEST_ASSERT_EQUAL_STRING("", captured_stderr);

	/* A detached container goes on, and nobody has waited for it */

	fake_ocre_reset();
	fake.cancelled = 1;
	ASSERT_ACCEPTED("run -d image", "create(image runtime=- id=- detached=1 fds=0,0,0 argv=[] envp=[] "
					"capabilities=[] mounts=[]) start(random) ");
}

static void test_container_commands_report_failure(void)
{
	add_container("c", OCRE_CONTAINER_STATUS_UNKNOWN);
	fake.result = -1;

	for (size_t i = 0; i < CONTAINER_COMMANDS; i++) {
		for (int status = 0; status < 7; status++) {
			char command[64];
			char expected[64];

			fake.containers[0].status = status;
			snprintf(command, sizeof(command), "container %s c", container_commands[i].command);
			TEST_ASSERT_NOT_EQUAL_MESSAGE(0, run(command), command);

			/* It must not look as if it had worked */

			TEST_ASSERT_EQUAL_STRING_MESSAGE("", captured_stdout, command);
			snprintf(expected, sizeof(expected), "Failed to %s container: " FAKE_OCRE_REASON "\n",
				 container_commands[i].action);
			TEST_ASSERT_EQUAL_STRING(expected, captured_stderr);
		}
	}
}

static void test_container_commands_wrong_arguments(void)
{
	static const char *const commands[] = {"start",	  "kill", "rm",	  "stop",  "pause",
					       "unpause", "wait", "logs", "attach"};

	/* This status is not enough for all of them, but they have to fail before */

	add_container("c", OCRE_CONTAINER_STATUS_EXITED);

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		char command[64];

		ASSERT_REFUSED(commands[i]);
		snprintf(command, sizeof(command), "%s c c", commands[i]);
		ASSERT_REFUSED(command);
		snprintf(command, sizeof(command), "%s missing", commands[i]);
		ASSERT_REFUSED(command);
	}

	ASSERT_REFUSED("ps c c");
	ASSERT_REFUSED("ps missing");
}

/* Somebody else can remove the container after we have found it */
static void test_container_is_gone(void)
{
	static const char *const commands[] = {"start c",   "kill c", "rm c",	"stop c",   "pause c",
					       "unpause c", "wait c", "logs c", "attach c", "ps c"};

	add_container("c", OCRE_CONTAINER_STATUS_RUNNING);
	fake.containers[0].gone = true;

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		ASSERT_REFUSED(commands[i]);
	}
}

static void test_wait(void)
{
	static const ocre_container_status_t statuses[] = {
		OCRE_CONTAINER_STATUS_CREATED, OCRE_CONTAINER_STATUS_RUNNING, OCRE_CONTAINER_STATUS_PAUSED,
		OCRE_CONTAINER_STATUS_EXITED,  OCRE_CONTAINER_STATUS_STOPPED,
	};

	add_container("c", OCRE_CONTAINER_STATUS_CREATED);
	fake.containers[0].exit_code = OCRE_W_EXITCODE(42, 0);

	for (size_t i = 0; i < sizeof(statuses) / sizeof(statuses[0]); i++) {
		fake.containers[0].status = statuses[i];
		ASSERT_ACCEPTED("wait c", "wait(c) ");
		TEST_ASSERT_EQUAL_STRING("42\n", captured_stdout);
	}

	fake.containers[0].exit_code = OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL);
	ASSERT_ACCEPTED("wait c", "wait(c) ");
	TEST_ASSERT_EQUAL_STRING("137\n", captured_stdout);

	fake.result = -1;
	TEST_ASSERT_NOT_EQUAL(0, run("wait c"));
	TEST_ASSERT_EQUAL_STRING("", captured_stdout);
	TEST_ASSERT_EQUAL_STRING("Failed to wait for container: " FAKE_OCRE_REASON "\n", captured_stderr);
}

/* The shortcuts have to do the same as the complete commands */
static void test_shortcuts(void)
{
	static const struct {
		const char *shortcut;
		const char *command;
		ocre_container_status_t status;
	} shortcuts[] = {
		{"ps", "container ps", OCRE_CONTAINER_STATUS_RUNNING},
		{"ps c", "container ps c", OCRE_CONTAINER_STATUS_RUNNING},
		{"ps", "ps -a", OCRE_CONTAINER_STATUS_EXITED},
		{"ps", "ps --all", OCRE_CONTAINER_STATUS_EXITED},
		{"ps c", "ps -a c", OCRE_CONTAINER_STATUS_EXITED},
		{"create -n x image", "container create -n x image", OCRE_CONTAINER_STATUS_RUNNING},
		{"run -d -n x image", "container run -d -n x image", OCRE_CONTAINER_STATUS_RUNNING},
		{"start c", "container start c", OCRE_CONTAINER_STATUS_CREATED},
		{"wait c", "container wait c", OCRE_CONTAINER_STATUS_EXITED},
		{"kill c", "container kill c", OCRE_CONTAINER_STATUS_RUNNING},
		{"stop c", "container stop c", OCRE_CONTAINER_STATUS_RUNNING},
		{"pause c", "container pause c", OCRE_CONTAINER_STATUS_RUNNING},
		{"unpause c", "container unpause c", OCRE_CONTAINER_STATUS_PAUSED},
		{"rm c", "container rm c", OCRE_CONTAINER_STATUS_EXITED},
		{"images", "image ls", OCRE_CONTAINER_STATUS_EXITED},
		{"load http://host/a", "image load http://host/a", OCRE_CONTAINER_STATUS_EXITED},
		{"save a", "image save a", OCRE_CONTAINER_STATUS_EXITED},
	};

	for (size_t i = 0; i < sizeof(shortcuts) / sizeof(shortcuts[0]); i++) {
		char calls[1024];
		char output[1024];

		for (int j = 0; j < 2; j++) {
			fake_ocre_reset();
			fake.images[0] = IMAGE("image.wasm");
			add_container("c", shortcuts[i].status);

			fake.loaded[0] = "a:latest";
			fake.saved_content = "x";

			/* So that "start" prints its ID, as the others */

			fake.containers[0].detached = true;

			TEST_ASSERT_EQUAL_INT_MESSAGE(0, run(j ? shortcuts[i].command : shortcuts[i].shortcut),
						      shortcuts[i].shortcut);

			if (j == 0) {
				snprintf(calls, sizeof(calls), "%s", fake.calls);
				snprintf(output, sizeof(output), "%s", captured_stdout);
			}
		}

		TEST_ASSERT_NOT_EQUAL_MESSAGE('\0', output[0], shortcuts[i].shortcut);
		TEST_ASSERT_EQUAL_STRING_MESSAGE(calls, fake.calls, shortcuts[i].shortcut);
		TEST_ASSERT_EQUAL_STRING_MESSAGE(output, captured_stdout, shortcuts[i].shortcut);
	}
}

/* List containers */

/* Check that there is a line with all of these */
static bool has_line(const char *a, const char *b, const char *c)
{
	char output[4096];

	snprintf(output, sizeof(output), "%s", captured_stdout);

	for (const char *line = strtok(output, "\n"); line; line = strtok(NULL, "\n")) {
		if (strstr(line, a) && strstr(line, b) && strstr(line, c)) {
			return true;
		}
	}

	return false;
}

static int count_lines(void)
{
	int count = 0;

	for (const char *p = captured_stdout; *p; p++) {
		count += *p == '\n';
	}

	return count;
}

static void test_ps(void)
{
	ASSERT_ACCEPTED("ps", "");
	TEST_ASSERT_EQUAL_INT(1, count_lines());

	add_container("first", OCRE_CONTAINER_STATUS_CREATED);
	add_container("second", OCRE_CONTAINER_STATUS_RUNNING);
	fake.containers[1].image = "other.wasm";

	ASSERT_ACCEPTED("ps", "");
	TEST_ASSERT_EQUAL_INT(3, count_lines());
	TEST_ASSERT_TRUE(has_line("first", "CREATED", "image.wasm"));
	TEST_ASSERT_TRUE(has_line("second", "RUNNING", "other.wasm"));

	ASSERT_ACCEPTED("ps second", "");
	TEST_ASSERT_EQUAL_INT(2, count_lines());
	TEST_ASSERT_TRUE(has_line("second", "RUNNING", "other.wasm"));
}

static void test_ps_while_removed(void)
{
	add_container("first", OCRE_CONTAINER_STATUS_RUNNING);
	add_container("gone", OCRE_CONTAINER_STATUS_RUNNING);
	add_container("last", OCRE_CONTAINER_STATUS_EXITED);
	fake.containers[1].removed = true;
	ASSERT_ACCEPTED("ps", "");
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\nfirst\tRUNNING\timage.wasm\nlast\tEXITED\timage.wasm\n",
				 captured_stdout);
	TEST_ASSERT_EQUAL_STRING("", captured_stderr);
	ASSERT_REFUSED("ps gone");

	/* In the meantime, there is another one with the same name */

	add_container("gone", OCRE_CONTAINER_STATUS_CREATED);
	ASSERT_ACCEPTED("ps gone", "");
}

static void test_ps_statuses(void)
{
	static const char *const names[] = {NULL, "CREATED", "RUNNING", "PAUSED", "EXITED", "STOPPED", "ERROR"};

	add_container("c", OCRE_CONTAINER_STATUS_UNKNOWN);

	for (int status = 1; status < 7; status++) {
		fake.containers[0].status = status;
		ASSERT_ACCEPTED("ps c", "");
		TEST_ASSERT_TRUE_MESSAGE(has_line("c", names[status], "image.wasm"), names[status]);
	}
}

static void test_ps_failures(void)
{
	add_container("first", OCRE_CONTAINER_STATUS_UNKNOWN);
	add_container("second", OCRE_CONTAINER_STATUS_RUNNING);

	/* For example, if the daemon is newer and has another status */

	ASSERT_ACCEPTED("ps", "");
	TEST_ASSERT_TRUE(has_line("first", "UNKNOWN", "image.wasm"));
	TEST_ASSERT_TRUE(has_line("second", "RUNNING", "image.wasm"));

	/* This one was removed in the meantime, which is not a failure */

	fake.containers[0].gone = true;
	ASSERT_ACCEPTED("ps", "");
	TEST_ASSERT_FALSE(has_line("first", "", ""));
	TEST_ASSERT_TRUE(has_line("second", "RUNNING", "image.wasm"));

	fake.list_fails = true;
	TEST_ASSERT_NOT_EQUAL(0, run("ps"));
	TEST_ASSERT_EQUAL_STRING("Failed to list containers: " FAKE_OCRE_REASON "\n", captured_stderr);
}

/* Images */

static void test_image_ls(void)
{
	fake.images[0] = IMAGE("ghcr.io/user/hello:1.0");
	fake.images[1] = (struct ocre_image){.name = "a:1", .digest = "sha256:0123456789abcdef", .size = 5000000000};
	fake.images[2] = IMAGE(NULL);

	ASSERT_ACCEPTED("image ls", "");
	TEST_ASSERT_EQUAL_STRING("NAME                    DIGEST        PLATFORM     SIZE    CREATED\n"
				 "ghcr.io/user/hello:1.0  ba7816bf8f01  wasip1/wasm  27 KB   2026-12-20\n"
				 "a:1                     0123456789ab  -            4.7 GB  -\n"
				 "<none>                  ba7816bf8f01  wasip1/wasm  27 KB   2026-12-20\n",
				 captured_stdout);

	ASSERT_ACCEPTED("images ghcr.io/user/hello:1.0", "");
	TEST_ASSERT_TRUE(has_line("ghcr.io/user/hello:1.0", SHORT_DIGEST, "27 KB"));
	TEST_ASSERT_EQUAL_INT(2, count_lines());

	ASSERT_ACCEPTED("images --digests", "");
	TEST_ASSERT_TRUE(has_line("ghcr.io/user/hello:1.0", " " DIGEST " ", "27 KB"));

	/* An image without a name can only be used with its digest */

	ASSERT_ACCEPTED("images -q", "");
	TEST_ASSERT_EQUAL_STRING("ghcr.io/user/hello:1.0\na:1\n" DIGEST "\n", captured_stdout);

	ASSERT_REFUSED("image ls missing");
	TEST_ASSERT_EQUAL_STRING("Failed to get image: " FAKE_OCRE_REASON "\n", captured_stderr);
}

static void test_image_sizes(void)
{
	static const struct {
		uint64_t size;
		const char *text;
	} sizes[] = {
		{0, "0 B"},
		{1023, "1023 B"},
		{1024, "1 KB"},
		{1536, "2 KB"},
		{27000, "26 KB"},
		{1048575, "1.0 MB"},
		{1048576, "1.0 MB"},
		{1500000, "1.4 MB"},
		{1073741824, "1.0 GB"},
		{UINT64_C(1) << 42, "4096.0 GB"},
	};

	for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
		char expected[32];

		snprintf(expected, sizeof(expected), "  %s  ", sizes[i].text);
		fake.images[0] = (struct ocre_image){.name = "a", .digest = DIGEST, .size = sizes[i].size};
		ASSERT_ACCEPTED("images", "");
		TEST_ASSERT_TRUE_MESSAGE(has_line("a  ", expected, ""), captured_stdout);
	}
}

static void test_image_ls_empty(void)
{
	ASSERT_ACCEPTED("images", "");
	TEST_ASSERT_EQUAL_STRING("NAME  DIGEST  PLATFORM  SIZE  CREATED\n", captured_stdout);
	ASSERT_ACCEPTED("images -q", "");
	TEST_ASSERT_EQUAL_STRING("", captured_stdout);
}

/* The files of older versions are not images, but the user has to know that they still need space */
static void test_image_old_files(void)
{
	fake.images[0] = IMAGE("a:1");
	fake.images[1] = (struct ocre_image){.name = "old.wasm", .size = 3};

	ASSERT_ACCEPTED("images", "");
	TEST_ASSERT_NOT_NULL(strstr(captured_stdout,
				    "\n\nImages of older versions, which cannot be used anymore: old.wasm"
				    "\nTo remove one: ocre image rm NAME\n"));
	ASSERT_ACCEPTED("images -q", "");
	TEST_ASSERT_EQUAL_STRING("a:1\n", captured_stdout);
	ASSERT_ACCEPTED("images --porcelain", "");
	TEST_ASSERT_NULL(strstr(captured_stdout, "old.wasm"));
}

static void test_image_wrong_arguments(void)
{
	static const char *const commands[] = {
		"image ls a b",
		"image ls -x",
		"image ls --porcelain -q",
		"image rm",
		"image tag",
		"image tag a",
		"image tag a b c",
		"image inspect",
		"image inspect a b",
		"image inspect -f",
		"image inspect -x a",
		"image prune a",
		"image prune -x",
		"image save",
		"image save -o",
		"image save -x a",
		"image load a b",
		"image load -i a b",
		"image load -t",
		"image load --platform",
		"image load --x a",
		"image pull",
		"image pull a b",
		"image pull -x a",
		"image pull --platform",
	};

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(1, run(commands[i]), commands[i]);
		TEST_ASSERT_EQUAL_STRING_MESSAGE("", fake.calls, commands[i]);
		TEST_ASSERT_EQUAL_STRING_MESSAGE("", captured_stdout, commands[i]);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, "Usage: ocre image "), commands[i]);
	}

	/* The user knows which option it is */

	run("image load --platform");
	TEST_ASSERT_EQUAL_STRING_LEN("Option '--platform' needs a value\n", captured_stderr, 34);
	run("image load --x a");
	TEST_ASSERT_EQUAL_STRING_LEN("Invalid option '--x'\n", captured_stderr, 21);
	run("image prune -ax");
	TEST_ASSERT_EQUAL_STRING_LEN("Invalid option '-x'\n", captured_stderr, 20);

	/* The daemon stopped */

	fake.list_fails = true;
	ASSERT_REFUSED("image ls");
	TEST_ASSERT_EQUAL_STRING("Failed to list images: " FAKE_OCRE_REASON "\n", captured_stderr);
	TEST_ASSERT_EQUAL_STRING("", captured_stdout);
	ASSERT_REFUSED("image ls a");

	/* Only one image cannot be read */

	fake.images[0] = IMAGE("a:1");
	TEST_ASSERT_EQUAL_INT(1, run("image ls"));
	TEST_ASSERT_TRUE(has_line("a:1", SHORT_DIGEST, ""));
	TEST_ASSERT_EQUAL_STRING("Failed to list images: " FAKE_OCRE_REASON "\n", captured_stderr);
}

static void test_image_rm(void)
{
	ASSERT_ACCEPTED("image rm a", "remove_image(a) ");
	ASSERT_ACCEPTED("image rm a b:1", "remove_image(a) remove_image(b:1) ");

	/* With 1, a container uses it. The others are still removed. */

	for (fake.result = -1; fake.result <= 1; fake.result += 2) {
		TEST_ASSERT_EQUAL_INT(1, run("image rm a b"));
		TEST_ASSERT_EQUAL_STRING("remove_image(a) remove_image(b) ", fake.calls);
		TEST_ASSERT_EQUAL_STRING("Failed to remove image: " FAKE_OCRE_REASON "\n"
					 "Failed to remove image: " FAKE_OCRE_REASON "\n",
					 captured_stderr);
	}
}

static void test_image_tag(void)
{
	ASSERT_ACCEPTED("image tag a b:1", "tag(a b:1) ");
	fake.result = -1;
	TEST_ASSERT_EQUAL_INT(1, run("image tag a b"));
	TEST_ASSERT_EQUAL_STRING("Failed to tag image: " FAKE_OCRE_REASON "\n", captured_stderr);
}

static void test_image_inspect(void)
{
	static const char *const fields[] = {"name", "a:1", "env", "A=\n\\\x1b[31m\x7f", "env", "B=caf\xc3\xa9", NULL};

	memcpy(fake.fields, fields, sizeof(fields));
	ASSERT_ACCEPTED("image inspect a", "inspect(a) ");
	TEST_ASSERT_EQUAL_STRING("name: a:1\nenv: A=\\n\\\\\\x1b[31m\\x7f\nenv: B=caf\xc3\xa9\n", captured_stdout);
	ASSERT_ACCEPTED("image inspect -f name a", "inspect(a) ");
	TEST_ASSERT_EQUAL_STRING("a:1\n", captured_stdout);
	ASSERT_ACCEPTED("image inspect -f missing a", "inspect(a) ");
	TEST_ASSERT_EQUAL_STRING("", captured_stdout);

	fake.result = -1;
	TEST_ASSERT_EQUAL_INT(1, run("image inspect a"));
	TEST_ASSERT_EQUAL_STRING("Failed to inspect image: " FAKE_OCRE_REASON "\n", captured_stderr);
}

static void test_image_prune(void)
{
	ASSERT_ACCEPTED("image prune", "prune(all=0 dry_run=0) ");
	TEST_ASSERT_EQUAL_STRING("0 images, 0 B\n", captured_stdout);

	fake.images[0] = IMAGE(NULL);
	ASSERT_ACCEPTED("image prune -n", "prune(all=0 dry_run=1) ");
	TEST_ASSERT_EQUAL_STRING("sha256:" SHORT_DIGEST "\n1 image, 27 KB\n", captured_stdout);

	fake.images[1] = IMAGE("a:1");
	ASSERT_ACCEPTED("image prune -a", "prune(all=1 dry_run=0) ");
	TEST_ASSERT_EQUAL_STRING("sha256:" SHORT_DIGEST "\na:1\n2 images, 54 KB\n", captured_stdout);

	/* It fails after some were removed */

	fake.result = -1;
	TEST_ASSERT_EQUAL_INT(1, run("image prune -a -n"));
	TEST_ASSERT_EQUAL_STRING("sha256:" SHORT_DIGEST "\na:1\n2 images, 54 KB\n", captured_stdout);
	TEST_ASSERT_EQUAL_STRING("Failed to remove images: " FAKE_OCRE_REASON "\n", captured_stderr);
}

/* Run a command with this file as its input */
static int run_with_input(const char *command, const char *path)
{
	const int fd = open(path, O_RDONLY);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	fake.input = fd;

	const int result = run(command);

	fake.input = STDIN_FILENO;
	close(fd);

	return result;
}

static const struct ocre_shell_io terminal_io = {.in = STDIN_FILENO, .cancel = -1, .prints = true, .terminal = true};

/* The command has to be refused there */
static void refuse_in_terminal(const char *command, const char *argument, const char *message)
{
	fake.calls[0] = '\0';

	const int rc =
		run_with(terminal_io, argument ? 3 : 2, (char *[]){"ocre", (char *)command, (char *)argument, NULL});

	TEST_ASSERT_EQUAL_INT(1, rc);
	TEST_ASSERT_EQUAL_STRING("", fake.calls);
	TEST_ASSERT_EQUAL_STRING_LEN(message, captured_stderr, strlen(message));
}

static void test_image_load(void)
{
	char command[256];

	tmp_write("a.tar", "content", 7);
	fake.loaded[0] = "a:1";
	fake.loaded[1] = "b:2";

	snprintf(command, sizeof(command), "load %s", tmp_path("a.tar"));
	ASSERT_ACCEPTED(command, "load(content name=- platform=-) ");
	TEST_ASSERT_EQUAL_STRING("Loaded a:1\nLoaded b:2\n", captured_stdout);
	snprintf(command, sizeof(command), "load -t c --platform wasip1/arm -i %s", tmp_path("a.tar"));
	ASSERT_ACCEPTED(command, "load(content name=c platform=wasip1/arm) ");

	/* The standard input, but nobody can type an image */

	TEST_ASSERT_EQUAL_INT(0, run_with_input("load", tmp_path("a.tar")));
	TEST_ASSERT_EQUAL_STRING("load(stdin contentname=- platform=-) ", fake.calls);
	refuse_in_terminal("load", NULL, "'ocre image load' needs a file or a URL here\n");

	ASSERT_ACCEPTED("load HTTP://host/a", "download(HTTP://host/a fd=2 name=- platform=-) ");
	ASSERT_ACCEPTED("load -t c https://host/a", "download(https://host/a fd=2 name=c platform=-) ");
	ASSERT_ACCEPTED("load ftp://host/a", "download(ftp://host/a fd=2 name=- platform=-) ");

	snprintf(command, sizeof(command), "load %s", tmp_path("missing"));
	TEST_ASSERT_EQUAL_INT(1, run(command));
	TEST_ASSERT_EQUAL_STRING("", fake.calls);
	snprintf(command, sizeof(command), "/missing': %s\n", strerror(ENOENT));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, command), captured_stderr);

	fake.result = -1;
	snprintf(command, sizeof(command), "load %s", tmp_path("a.tar"));
	TEST_ASSERT_EQUAL_INT(1, run(command));
	TEST_ASSERT_EQUAL_STRING("Failed to load image: " FAKE_OCRE_REASON "\n", captured_stderr);
	TEST_ASSERT_EQUAL_INT(1, run("load http://host/a"));
	TEST_ASSERT_EQUAL_STRING("Failed to load image: " FAKE_OCRE_REASON "\n", captured_stderr);
}

static void assert_file(const char *name, const char *expected)
{
	char content[32] = "";

	TEST_ASSERT_EQUAL_size_t(strlen(expected), tmp_read(name, content, sizeof(content) - 1));
	TEST_ASSERT_EQUAL_STRING(expected, content);
}

static void test_image_save(void)
{
	char command[256];

	tmp_write("a.tar", "the old file", 12);
	fake.saved_content = "content";

	/* If it fails, the old one is still there, and nothing else */

	snprintf(command, sizeof(command), "save -o %s a b:1", tmp_path("a.tar"));
	fake.result = -1;
	TEST_ASSERT_EQUAL_INT(1, run(command));
	TEST_ASSERT_EQUAL_STRING("Failed to save image: " FAKE_OCRE_REASON "\n", captured_stderr);
	assert_file("a.tar", "the old file");
	TEST_ASSERT_FALSE(tmp_exists("a.tar.partial-0"));
	fake.result = 0;
	ASSERT_ACCEPTED(command, "save(file names=[a|b:1]) ");
	TEST_ASSERT_EQUAL_STRING("", captured_stdout);
	assert_file("a.tar", "content");
	TEST_ASSERT_FALSE(tmp_exists("a.tar.partial-0"));

	/* The device lost its power in an earlier try. Nothing of this may be in the new file. */

	tmp_write("a.tar.partial-0", "longer than the new one", 23);
	ASSERT_ACCEPTED(command, "save(file names=[a|b:1]) ");
	assert_file("a.tar", "content");

	/* The standard output, but not a terminal */

	ASSERT_ACCEPTED("save a", "save(stdout names=[a]) ");
	TEST_ASSERT_EQUAL_STRING("content", captured_stdout);
	refuse_in_terminal("save", "a", "'ocre image save' does not write to a terminal. Use '-o FILE'\n");

#ifndef __ZEPHYR__
	/* A device is not replaced by a file. Zephyr has no files for its devices. */

	ASSERT_ACCEPTED("save -o /dev/null a", "save(file names=[a]) ");
	fake.result = -1;
	TEST_ASSERT_EQUAL_INT(1, run("save -o /dev/null a"));
	TEST_ASSERT_EQUAL_INT(0, access("/dev/null", W_OK));
	TEST_ASSERT_EQUAL_INT(-1, access("/dev/null.partial-0", F_OK));
#endif

	fake.result = -1;
	TEST_ASSERT_EQUAL_INT(1, run("save a"));

	snprintf(command, sizeof(command), "save -o %s a", tmp_path("missing/a.tar"));
	TEST_ASSERT_EQUAL_INT(1, run(command));
	TEST_ASSERT_EQUAL_STRING("", fake.calls);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, "Failed to create '"), captured_stderr);
}

#ifndef __ZEPHYR__
/* Another one can save to the same file now. Its file could also be a link to something else. */
static void test_image_save_at_the_same_time(void)
{
	char command[256];

	fake.saved_content = "content";
	tmp_write("other", "of the user", 11);

	if (!tmp_symlink("other", "a.tar.partial-0")) {
		tmp_write("a.tar.partial-0", "not complete", 12);
	}

	tmp_write("a.tar.partial-1", "not complete", 12);
	snprintf(command, sizeof(command), "save -o %s a b:1", tmp_path("a.tar"));
	ASSERT_ACCEPTED(command, "save(file names=[a|b:1]) ");
	assert_file("a.tar", "content");
	assert_file("other", "of the user");
	assert_file("a.tar.partial-1", "not complete");
	TEST_ASSERT_FALSE(tmp_exists("a.tar.partial-2"));
}
#else
SKIPPED_TEST(test_image_save_at_the_same_time, "Zephyr ignores O_EXCL")
#endif

static void test_pull(void)
{
	fake.loaded[0] = "x:1";
	fake.warnings[0] = "It is old";
	ASSERT_ACCEPTED("pull ghcr.io/a", "pull(ghcr.io/a fd=2 name=- platform=-) ");
	TEST_ASSERT_EQUAL_STRING("sha256:0123\n", captured_stdout);
	TEST_ASSERT_EQUAL_STRING("Warning: It is old\n", captured_stderr);
	ASSERT_ACCEPTED("image pull --plain-http --platform wasip1/arm ghcr.io/a",
			"pull(ghcr.io/a fd=2 http name=- platform=wasip1/arm) ");

	fake.warnings[0] = NULL;
	fake.result = -1;
	TEST_ASSERT_EQUAL_INT(1, run("pull ghcr.io/a"));
	TEST_ASSERT_EQUAL_STRING("Failed to pull 'ghcr.io/a': " FAKE_OCRE_REASON "\n", captured_stderr);
}

#define CREATED(image)                                                                                                 \
	"create(" image " runtime=- id=- detached=0 fds=0,0,0 argv=[] envp=[] capabilities=[] mounts=[]) "
#define PULLED(image) "pull(" image " fd=2 if_registry name=- platform=-) "

/* The library knows if a name without a registry can be downloaded */
static void test_pull_policy(void)
{
	static const struct {
		const char *command;
		const char *calls;
		bool is_here;
	} cases[] = {
		{"create ghcr.io/a:1", PULLED("ghcr.io/a:1") CREATED("ghcr.io/a:1"), false},
		{"create ghcr.io/a:1", CREATED("ghcr.io/a:1"), true},
		{"create --pull missing ghcr.io/a:1", PULLED("ghcr.io/a:1") CREATED("ghcr.io/a:1"), false},
		{"create --pull always ghcr.io/a:1", PULLED("ghcr.io/a:1") CREATED("ghcr.io/a:1"), true},
		{"create --pull never ghcr.io/a:1", CREATED("ghcr.io/a:1"), false},
		{"create a:1", PULLED("a:1") CREATED("a:1"), false},
		{"create --pull always user/a:1", PULLED("user/a:1") CREATED("user/a:1"), false},
		{"create --pull always localhost/a", PULLED("localhost/a") CREATED("localhost/a"), false},
		{"create --pull always sha256:0123", PULLED("sha256:0123") CREATED("sha256:0123"), false},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		fake_ocre_reset();
		fake.has_registry = true;
		fake.images[0] = cases[i].is_here ? IMAGE("ghcr.io/a:1") : (struct ocre_image){0};
		ASSERT_ACCEPTED(cases[i].command, cases[i].calls);
	}

	/* The result of the command is only what the container is */

	TEST_ASSERT_NULL(strstr(captured_stdout, "sha256"));
	ASSERT_REFUSED("create --pull newer ghcr.io/a:1");
	ASSERT_REFUSED("create --pull");

	fake.result = -1;
	TEST_ASSERT_EQUAL_INT(125, run("run --pull always ghcr.io/a:1"));
	TEST_ASSERT_EQUAL_STRING(PULLED("ghcr.io/a:1"), fake.calls);
	TEST_ASSERT_EQUAL_STRING("Failed to pull 'ghcr.io/a:1': " FAKE_OCRE_REASON "\n", captured_stderr);
}

static void test_login(void)
{
	const size_t large_size = 5000;
	char *large = ocre_platform_malloc(large_size);
	static const char *const commands[] = {
		"login",      "login ghcr.io",	       "login -u me",		"login -u",
		"login -x",   "login -u me a.io b.io", "login a.io -u me b.io", "logout",
		"logout a b",
	};

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		ASSERT_REFUSED(commands[i]);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, "Usage: ocre log"), commands[i]);
	}

	/* Only the first line, as for the other programs */

	tmp_write("password", "secret word\r\nrest\n", 19);
	TEST_ASSERT_EQUAL_INT(0, run_with_input("login ghcr.io -u me --password-stdin", tmp_path("password")));
	TEST_ASSERT_EQUAL_STRING("login(ghcr.io me secret word)", fake.calls);
	TEST_ASSERT_EQUAL_INT(0, run_with_input("login --password-stdin -u me ghcr.io", tmp_path("password")));
	TEST_ASSERT_EQUAL_STRING("login(ghcr.io me secret word)", fake.calls);
	TEST_ASSERT_EQUAL_STRING("", captured_stdout);
	TEST_ASSERT_EQUAL_STRING("", captured_stderr);

	tmp_write("password", "", 0);
	TEST_ASSERT_EQUAL_INT(1, run_with_input("login ghcr.io -u me --password-stdin", tmp_path("password")));
	TEST_ASSERT_EQUAL_STRING("The password is empty\n", captured_stderr);

	TEST_ASSERT_NOT_NULL(large);
	memset(large, 'x', large_size);
	tmp_write("password", large, large_size);
	TEST_ASSERT_EQUAL_INT(1, run_with_input("login ghcr.io -u me --password-stdin", tmp_path("password")));
	TEST_ASSERT_EQUAL_STRING("Failed to read the password\n", captured_stderr);
	TEST_ASSERT_EQUAL_STRING("", fake.calls);

	/* A line with an end is enough, also if there is much more after it, or if nobody closes the input */

	memcpy(large, "secret\n", 7);
	tmp_write("password", large, large_size);
	ocre_platform_free(large);
	TEST_ASSERT_EQUAL_INT(0, run_with_input("login ghcr.io -u me --password-stdin", tmp_path("password")));
	TEST_ASSERT_EQUAL_STRING("login(ghcr.io me secret)", fake.calls);

	int ends[2];

	make_pipe(ends);
	TEST_ASSERT_EQUAL_INT(7, write(ends[1], "secret\n", 7));
	fake.input = ends[0];

	const int rc = run("login ghcr.io -u me --password-stdin");

	fake.input = STDIN_FILENO;
	TEST_ASSERT_EQUAL_INT(0, rc);
	TEST_ASSERT_EQUAL_STRING("login(ghcr.io me secret)", fake.calls);
	close(ends[0]);
	close(ends[1]);

	tmp_write("password", "sec\0ret\n", 8);
	TEST_ASSERT_EQUAL_INT(1, run_with_input("login ghcr.io -u me --password-stdin", tmp_path("password")));
	TEST_ASSERT_EQUAL_STRING("Failed to read the password\n", captured_stderr);

	/* Nobody can answer */

	ASSERT_REFUSED("login ghcr.io -u me");

	ASSERT_ACCEPTED("logout ghcr.io", "login(ghcr.io - -)");
	fake.result = -1;
	TEST_ASSERT_EQUAL_INT(1, run("logout ghcr.io"));
	TEST_ASSERT_EQUAL_STRING("Failed to log out: " FAKE_OCRE_REASON "\n", captured_stderr);
}

#ifndef __ZEPHYR__
struct typist {
	const char *keys;
	int user; /* The side of the terminal with the keyboard */
	int terminal;
	int messages; /* What the program writes */
	int filled;   /* How many bytes are already there */
};

/* Nobody types a password before the terminal is ready. Until then, the terminal itself would use some of the keys. */
static void *type_keys(void *arg)
{
	struct termios settings;
	const struct typist *typist = arg;
	char messages[1];
	int tries = 5000;

	while (!tcgetattr(typist->terminal, &settings) && (settings.c_lflag & (ECHO | ICANON | ISIG)) && --tries) {
		__real_poll(NULL, 0, 1); /* usleep() is the one of fake_ocre.c */
	}

	/* Only what is there to fill it, and not the question that comes then */

	for (int i = 0; i < typist->filled; i += read(typist->messages, messages, 1) > 0) {
	}

	return write(typist->user, typist->keys, strlen(typist->keys)) < 0 || !tries ? NULL : arg;
}

/* Log in at a terminal where the user types these keys. Returns the exit status. */
static int log_in_at_terminal(const char *keys)
{
	int rc;
	struct ocre_shell_io io = terminal_io;
	int messages[2];
	const int user = posix_openpt(O_RDWR | O_NOCTTY);

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, user);
	TEST_ASSERT_EQUAL_INT(0, grantpt(user) || unlockpt(user));
	io.in = open(ptsname(user), O_RDWR | O_NOCTTY);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, io.in);

	/* There is no room for a message yet. So the terminal has to be ready before the question for the password. */

	TEST_ASSERT_EQUAL_INT(0, pipe(messages));
	TEST_ASSERT_EQUAL_INT(0, fcntl(messages[0], F_SETFL, O_NONBLOCK) || fcntl(messages[1], F_SETFL, O_NONBLOCK));
	int filled = 0;
	while (write(messages[1], "", 1) > 0) {
		filled++;
	}
	TEST_ASSERT_EQUAL_INT(0, fcntl(messages[1], F_SETFL, 0));
	io.err = messages[1];

	void *typed;
	pthread_t thread;
	struct termios old, after;
	struct typist typist = {
		.keys = keys, .user = user, .terminal = io.in, .messages = messages[0], .filled = filled};

	TEST_ASSERT_EQUAL_INT(0, tcgetattr(io.in, &old));
	TEST_ASSERT_TRUE(old.c_lflag & ECHO);
	TEST_ASSERT_EQUAL_INT(0, pthread_create(&thread, NULL, type_keys, &typist));

	fake.calls[0] = '\0';
	reset_options();
	rc = ocre_shell(fake_context, &io, 5, (char *[]){"ocre", "login", "-u", "me", "ghcr.io", NULL});

	TEST_ASSERT_EQUAL_INT(0, pthread_join(thread, &typed));
	TEST_ASSERT_NOT_NULL(typed);

	/* It is as before */

	TEST_ASSERT_EQUAL_INT(0, tcgetattr(io.in, &after));
	TEST_ASSERT_EQUAL_HEX(old.c_lflag, after.c_lflag);
	TEST_ASSERT_EQUAL_HEX(old.c_iflag, after.c_iflag);

	char text[64] = "";

	TEST_ASSERT_GREATER_THAN_INT(0, read(messages[0], text, sizeof(text) - 1));
	TEST_ASSERT_EQUAL_STRING_LEN("Password: \n", text, 11);

	close(messages[0]);
	close(messages[1]);
	close(io.in);
	close(user);

	return rc;
}

static void test_login_at_terminal(void)
{
	TEST_ASSERT_EQUAL_INT(0, log_in_at_terminal("\x7fsecrx\x7f"
						    "ey\bt\r"));
	TEST_ASSERT_EQUAL_STRING("login(ghcr.io me secret)", fake.calls);

	TEST_ASSERT_EQUAL_INT(1, log_in_at_terminal("secret\x03"));
	TEST_ASSERT_EQUAL_STRING("", fake.calls);
	TEST_ASSERT_EQUAL_INT(1, log_in_at_terminal("\x04"));
	TEST_ASSERT_EQUAL_STRING("", fake.calls);

	/* It would be visible */

	TEST_ASSERT_EQUAL_INT(
		1,
		run_with(terminal_io, 6, (char *[]){"ocre", "login", "-u", "me", "--password-stdin", "ghcr.io", NULL}));
	TEST_ASSERT_EQUAL_STRING("", fake.calls);
}
#else
SKIPPED_TEST(test_login_at_terminal,
	     "Zephyr has no pseudo terminals. The end-to-end test test_login types the same keys in its shell.")
#endif

/* Warnings do not change the result, and the other output is only the ID */
static void test_create_needs(void)
{
	fake.images[0] = IMAGE("ghcr.io/user/hello:1.0");
	fake.warnings[0] = "The first one";
	fake.warnings[1] = "The second one";
	ASSERT_ACCEPTED("create -n c --no-need led --no-need all ghcr.io/user/hello:1.0",
			"create(ghcr.io/user/hello:1.0 runtime=- id=c detached=0 fds=0,0,0 argv=[] envp=[] "
			"capabilities=[] mounts=[] no_needs=[led|all]) ");
	TEST_ASSERT_EQUAL_STRING("c\n", captured_stdout);
	TEST_ASSERT_EQUAL_STRING("Warning: The first one\nWarning: The second one\n", captured_stderr);
}

static void test_logs(void)
{
	add_container("c", OCRE_CONTAINER_STATUS_UNKNOWN);

	/* It does not depend on the status, because the logs are kept until the container is removed */

	for (int status = 1; status < 7; status++) {
		fake.containers[0].status = status;
		ASSERT_ACCEPTED("logs c", "logs(c follow=0 cancel=-1 fds=1,2) ");
		ASSERT_ACCEPTED("logs -f c", "logs(c follow=1 cancel=-1 fds=1,2) ");
	}

	/* Only the output of the container, so that it is possible to redirect it */

	TEST_ASSERT_EQUAL_STRING("", captured_stdout);

	ASSERT_REFUSED("logs -x c");
	ASSERT_REFUSED("logs c -f");

	fake.result = -1;
	TEST_ASSERT_NOT_EQUAL(0, run("logs c"));
	TEST_ASSERT_EQUAL_STRING("Failed to get the logs of container: " FAKE_OCRE_REASON "\n", captured_stderr);
}

static void test_attach(void)
{
	add_container("c", OCRE_CONTAINER_STATUS_RUNNING);

	ASSERT_ACCEPTED("attach c", "attach(c fds=0,1,2 keys=-) ");
	ASSERT_ACCEPTED("container attach --detach-keys ctrl-p,ctrl-q c", "attach(c fds=0,1,2 keys=ctrl-p,ctrl-q) ");
	ASSERT_REFUSED("attach --detach-keys c");
	fake.calls[0] = '\0';
	TEST_ASSERT_NOT_EQUAL(0, run_args((const char *[]){"attach", "--detach-keys", "", "c", NULL}));
	TEST_ASSERT_EQUAL_STRING("", fake.calls);
	ASSERT_REFUSED("attach -x c");
	ASSERT_REFUSED("attach c d");

	/* The user has left */

	fake.result = 1;
	ASSERT_ACCEPTED("attach c", "attach(c fds=0,1,2 keys=-) ");
	TEST_ASSERT_NOT_NULL(strstr(captured_stderr, "still running"));

	fake.result = -1;
	TEST_ASSERT_NOT_EQUAL(0, run("attach c"));
	TEST_ASSERT_EQUAL_STRING("Failed to attach to container: " FAKE_OCRE_REASON "\n", captured_stderr);

	/* Only if it is possible, the user has to know how to leave */

	for (int status = 0; status < 7; status++) {
		const bool active = status == OCRE_CONTAINER_STATUS_RUNNING || status == OCRE_CONTAINER_STATUS_PAUSED;

		fake.result = active ? 0 : -1;
		fake.containers[0].status = status;

		const int result = run_with(terminal_io, 3, (char *[]){"ocre", "attach", "c", NULL});

		TEST_ASSERT_EQUAL_INT(active ? 0 : 1, result);
		TEST_ASSERT_EQUAL_STRING(active ? "Attached to 'c'. To leave it running, type Ctrl-X, then D. "
						  "Ctrl-C kills it.\n"
						: "Failed to attach to container: " FAKE_OCRE_REASON "\n",
					 captured_stderr);
	}

	fake.result = 0;
	fake.containers[0].status = OCRE_CONTAINER_STATUS_RUNNING;

	/* There is no keyboard, for example with MCUmgr */

	const struct ocre_shell_io io = {.in = -1, .cancel = -1};

	fake.calls[0] = '\0';

	int rc = run_with(io, 3, (char *[]){"ocre", "attach", "c", NULL});

	TEST_ASSERT_NOT_EQUAL(0, rc);
	TEST_ASSERT_EQUAL_STRING("", fake.calls);
	TEST_ASSERT_NOT_NULL(strstr(captured_stderr, "not possible to attach"));

	rc = run_with(io, 4, (char *[]){"ocre", "logs", "-f", "c", NULL});

	TEST_ASSERT_NOT_EQUAL(0, rc);
	TEST_ASSERT_EQUAL_STRING("", fake.calls);
}

/* On Zephyr there can be several shells, and on NuttX several terminals. Each command has to answer in its own one. */
static void test_separate_shells(void)
{
	static const struct {
		const char *command;
		const char *out;
		const char *err;
	} cases[] = {
		{"ps", "c\tRUNNING\timage.wasm\n", NULL},
		{"kill c", "c\n", NULL},
		{"kill nothing", NULL, "Failed to get container: " FAKE_OCRE_REASON "\n"},
		{"nothing", NULL, "Usage: ocre"},
	};

	add_container("c", OCRE_CONTAINER_STATUS_RUNNING);

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		char command[64];
		char text[2][2048];
		char *argv[4] = {"ocre"};
		int argc = 1;
		const struct ocre_shell_io io = {
			.in = -1,
			.cancel = -1,
			.out = open(tmp_path("out"), O_RDWR | O_CREAT | O_TRUNC, 0600),
			.err = open(tmp_path("err"), O_RDWR | O_CREAT | O_TRUNC, 0600),
		};
		const int fds[] = {io.out, io.err};
		const char *const expected[] = {cases[i].out, cases[i].err};

		snprintf(command, sizeof(command), "%s", cases[i].command);
		for (char *arg = strtok(command, " "); arg; arg = strtok(NULL, " ")) {
			argv[argc++] = arg;
		}

		reset_options();
		capture_start();
		ocre_shell(fake_context, &io, argc, argv);
		capture_stop();

		/* Nothing in the console */

		TEST_ASSERT_EQUAL_STRING("", captured_stdout);
		TEST_ASSERT_EQUAL_STRING("", captured_stderr);

		for (int j = 0; j < 2; j++) {
			TEST_ASSERT_EQUAL_INT(0, lseek(fds[j], 0, SEEK_SET));

			ssize_t len = read(fds[j], text[j], sizeof(text[j]) - 1);
			TEST_ASSERT_GREATER_OR_EQUAL_INT(0, len);
			text[j][len] = '\0';
			close(fds[j]);

			if (expected[j]) {
				TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text[j], expected[j]), text[j]);
			} else {
				TEST_ASSERT_EQUAL_STRING("", text[j]);
			}
		}
	}

	/* Also the commands that only pass the file descriptors on */

	const struct ocre_shell_io io = {.in = -1, .cancel = -1, .out = 7, .err = 8};
	fake.calls[0] = '\0';
	reset_options();
	TEST_ASSERT_EQUAL_INT(0, ocre_shell(fake_context, &io, 3, (char *[]){"ocre", "logs", "c", NULL}));
	TEST_ASSERT_EQUAL_STRING("logs(c follow=0 cancel=-1 fds=7,8) ", fake.calls);
}

/* Volumes */

static void test_volume_ls(void)
{
	ASSERT_ACCEPTED("volume ls", "");
	TEST_ASSERT_EQUAL_STRING("NAME\n", captured_stdout);

	fake.volumes[0] = "data";
	fake.volumes[1] = "other";

	ASSERT_ACCEPTED("volume ls", "");
	TEST_ASSERT_EQUAL_STRING("NAME\ndata\nother\n", captured_stdout);
}

/* For programs: only the entries, and one tab between the fields. Scripts depend on this, so do not change it. */
static void test_porcelain(void)
{
	/* An empty list */

	ASSERT_ACCEPTED("ps --porcelain", "");
	TEST_ASSERT_EQUAL_STRING("", captured_stdout);
	ASSERT_ACCEPTED("image ls --porcelain", "");
	TEST_ASSERT_EQUAL_STRING("", captured_stdout);
	ASSERT_ACCEPTED("volume ls --porcelain", "");
	TEST_ASSERT_EQUAL_STRING("", captured_stdout);

	add_container("a", OCRE_CONTAINER_STATUS_RUNNING);
	add_container("b", OCRE_CONTAINER_STATUS_EXITED);
	fake.containers[0].detached = true;
	fake.images[0] = IMAGE("a:1");
	fake.images[1] = (struct ocre_image){.digest = DIGEST};
	fake.volumes[0] = "data";
	fake.volumes[1] = "other";

	ASSERT_ACCEPTED("ps --porcelain", "");
	TEST_ASSERT_EQUAL_STRING("a\tRUNNING\timage.wasm\t1\nb\tEXITED\timage.wasm\t0\n", captured_stdout);
	ASSERT_ACCEPTED("ps -a --porcelain", "");
	TEST_ASSERT_EQUAL_STRING("a\tRUNNING\timage.wasm\t1\nb\tEXITED\timage.wasm\t0\n", captured_stdout);
	ASSERT_ACCEPTED("ps --porcelain --all --porcelain b", "");
	TEST_ASSERT_EQUAL_STRING("b\tEXITED\timage.wasm\t0\n", captured_stdout);
	ASSERT_ACCEPTED("container ps --porcelain b", "");
	TEST_ASSERT_EQUAL_STRING("b\tEXITED\timage.wasm\t0\n", captured_stdout);

	ASSERT_ACCEPTED("images --porcelain", "");
	TEST_ASSERT_EQUAL_STRING("a:1\t27648\t" DIGEST "\twasip1/wasm\t2026-12-20T10:00:00Z\n\t0\t" DIGEST "\t\t\n",
				 captured_stdout);
	ASSERT_ACCEPTED("image ls --porcelain a:1", "");
	TEST_ASSERT_EQUAL_STRING("a:1\t27648\t" DIGEST "\twasip1/wasm\t2026-12-20T10:00:00Z\n", captured_stdout);

	ASSERT_ACCEPTED("volume ls --porcelain", "");
	TEST_ASSERT_EQUAL_STRING("data\nother\n", captured_stdout);
}

static void test_porcelain_errors(void)
{
	add_container("a", OCRE_CONTAINER_STATUS_RUNNING);

	ASSERT_REFUSED("ps --porcelain missing");
	ASSERT_REFUSED("ps --porcelain a b");
	ASSERT_REFUSED("ps a --porcelain");
	ASSERT_REFUSED("image ls --porcelain missing");
	ASSERT_REFUSED("image ls --porcelain a b");
	ASSERT_REFUSED("volume ls --porcelain a");

	fake.containers[0].id = NULL;
	fake.list_fails = true;
	ASSERT_REFUSED("ps --porcelain");
	ASSERT_REFUSED("image ls --porcelain");
	ASSERT_REFUSED("volume ls --porcelain");
}

static void test_volume_rm(void)
{
	fake.volumes[0] = "c";
	fake.volumes[1] = "a";

	ASSERT_ACCEPTED("volume rm a", "remove_volume(a) ");
	/* With 1, a container uses it */

	for (fake.result = -1; fake.result <= 1; fake.result += 2) {
		TEST_ASSERT_EQUAL_INT(1, run("volume rm a"));
		TEST_ASSERT_EQUAL_STRING("Failed to remove volume: " FAKE_OCRE_REASON "\n", captured_stderr);
	}
}

static void test_volume_wrong_arguments(void)
{
	fake.volumes[0] = "a";
	fake.volumes[1] = "b";

	ASSERT_REFUSED("volume ls a");
	ASSERT_REFUSED("volume rm");
	ASSERT_REFUSED("volume rm a b");
	ASSERT_REFUSED("volume rm ../images");
	ASSERT_REFUSED("volume rm ..");
	ASSERT_REFUSED("volume rm .");

	/* The daemon stopped */

	fake.volumes[0] = NULL;
	fake.volumes[1] = NULL;
	fake.list_fails = true;
	ASSERT_REFUSED("volume ls");
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_version);
	RUN_TEST(test_help);
	RUN_TEST(test_slow_reader);
	RUN_TEST(test_invalid_commands);
	RUN_TEST(test_invalid_container_command);
	RUN_TEST(test_verbose);
	RUN_TEST(test_set_verbose);
	RUN_TEST(test_create_defaults);
	RUN_TEST(test_create_all_options);
	RUN_TEST(test_create_entrypoint);
	RUN_TEST(test_create_arguments_of_the_container);
	RUN_TEST(test_create_many_values);
	RUN_TEST(test_create_invalid_options);
	RUN_TEST(test_create_failure);
	RUN_TEST(test_run);
	RUN_TEST(test_run_failure);
	RUN_TEST(test_create_without_memory);
	RUN_TEST(test_long_message_without_memory);
	RUN_TEST(test_exit_status);
	RUN_TEST(test_exit_status_of_failures);
	RUN_TEST(test_missing_value);
	RUN_TEST(test_invalid_option_after_another_one);
	RUN_TEST(test_container_commands_in_each_status);
	RUN_TEST(test_stop);
	RUN_TEST(test_cancel);
	RUN_TEST(test_container_commands_report_failure);
	RUN_TEST(test_container_commands_wrong_arguments);
	RUN_TEST(test_container_is_gone);
	RUN_TEST(test_wait);
	RUN_TEST(test_shortcuts);
	RUN_TEST(test_ps);
	RUN_TEST(test_ps_while_removed);
	RUN_TEST(test_ps_statuses);
	RUN_TEST(test_ps_failures);
	RUN_TEST(test_image_ls);
	RUN_TEST(test_image_ls_empty);
	RUN_TEST(test_image_wrong_arguments);
	RUN_TEST(test_image_rm);
	RUN_TEST(test_image_sizes);
	RUN_TEST(test_image_old_files);
	RUN_TEST(test_image_tag);
	RUN_TEST(test_image_inspect);
	RUN_TEST(test_image_prune);
	RUN_TEST(test_image_load);
	RUN_TEST(test_image_save);
	RUN_TEST(test_image_save_at_the_same_time);
	RUN_TEST(test_create_needs);
	RUN_TEST(test_pull);
	RUN_TEST(test_pull_policy);
	RUN_TEST(test_login);
	RUN_TEST(test_login_at_terminal);
	RUN_TEST(test_logs);
	RUN_TEST(test_attach);
	RUN_TEST(test_separate_shells);
	RUN_TEST(test_volume_ls);
	RUN_TEST(test_volume_rm);
	RUN_TEST(test_porcelain);
	RUN_TEST(test_porcelain_errors);
	RUN_TEST(test_volume_wrong_arguments);
	return UNITY_END();
}
