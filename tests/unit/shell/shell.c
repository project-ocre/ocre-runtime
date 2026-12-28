/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Commands of the shell, as defined in docs/using/cli/ocre.md. The messages for humans are not checked. */

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/shell/shell.h>

#include "capture.h"
#include "fail_alloc.h"
#include "fake_ocre.h"
#include "files.h"

#define SHA256_OF_ABC "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"

void setUp(void)
{
	fake_ocre_reset();
	tmp_dir_create();
}

void tearDown(void)
{
	fail_alloc_stop();
	tmp_dir_remove();
}

static int cancel_fd = -1;

/* Run with separate arguments. The strings are never modified, so it is fine to remove the const. */
static int run_args(const char *const *args)
{
	char *argv[32] = {"ocre"};
	int argc = 1;

	while (args[argc - 1]) {
		argv[argc] = (char *)args[argc - 1];
		argc++;
	}

	/* The same as in a new process. In Zephyr, the shell also does this before each command. */

	optind = 0;
	opterr = 0;

	capture_start();
	int result =
		ocre_shell(fake_context,
			   &(struct ocre_shell_io){
				   .in = STDIN_FILENO, .cancel = cancel_fd, .out = STDOUT_FILENO, .err = STDERR_FILENO},
			   argc, argv);
	capture_stop();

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
	const struct ocre_shell_io io = {
		.in = -1, .cancel = -1, .out = STDOUT_FILENO, .err = STDERR_FILENO, .set_verbose = count_verbose};

	verbose_calls = 0;
	add_container("c", OCRE_CONTAINER_STATUS_RUNNING);

	for (int verbose = 0; verbose < 2; verbose++) {
		char *argv[] = {"ocre", verbose ? "-v" : "kill", verbose ? "kill" : "c", verbose ? "c" : NULL, NULL};

		optind = 0;
		fake.calls[0] = '\0';

		capture_start();
		int rc = ocre_shell(fake_context, &io, 3 + verbose, argv);
		capture_stop();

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
		"Image",
		"../image",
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
	static const char *const not_started[] = {"run",       "run -x image",	"run -n",
						  "run Image", "start",		"start missing",
						  "start c c", "container run", "container start"};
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
		{"attach --unknown c", "Invalid option '--unknown'\n"},
		{"logs -x c", "Invalid option '-x'\n"},
	};

	add_container("c", OCRE_CONTAINER_STATUS_RUNNING);

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		ASSERT_REFUSED(cases[i].command);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, cases[i].message), cases[i].command);
	}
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

	/* It is only killed if it does not end in time */

	ASSERT_ACCEPTED("stop -t 60 c", "stop(c) ");

	fake.ignores_stop = true;
	fake.containers[0].status = OCRE_CONTAINER_STATUS_RUNNING;
	ASSERT_ACCEPTED("stop -t 0 c", "stop(c) kill(c) ");
	TEST_ASSERT_EQUAL_INT(0, fake.time_ms);

	/* Exactly after this time, also if it does not look all the time */

	fake.containers[0].status = OCRE_CONTAINER_STATUS_RUNNING;
	ASSERT_ACCEPTED("stop -t 3 c", "stop(c) kill(c) ");
	TEST_ASSERT_EQUAL_INT(3000, fake.time_ms);

	/* The other ways to write an option */

	fake.ignores_stop = false;
	fake.containers[0].status = OCRE_CONTAINER_STATUS_RUNNING;
	ASSERT_ACCEPTED("stop -t60 c", "stop(c) ");

	fake.containers[0].status = OCRE_CONTAINER_STATUS_RUNNING;
	ASSERT_ACCEPTED("stop -t 1 -- c", "stop(c) ");
}

static void test_kill_waits(void)
{
	int ends[2];
	struct ocre_shell_io io = {.in = -1, .cancel = -1, .out = STDOUT_FILENO, .err = STDERR_FILENO};
	char *argv[] = {"ocre", "kill", "c", NULL};

	add_container("c", OCRE_CONTAINER_STATUS_RUNNING);
	fake.kill_delay_ms = 7000;
	ASSERT_ACCEPTED("kill c", "kill(c) ");
	TEST_ASSERT_EQUAL_INT(7000, fake.time_ms);

	/* Also if "ocre stop" has to kill it */

	fake.ignores_stop = true;
	fake.containers[0].status = OCRE_CONTAINER_STATUS_RUNNING;
	ASSERT_ACCEPTED("stop -t 1 c", "stop(c) kill(c) ");
	TEST_ASSERT_EQUAL_INT(15000, fake.time_ms);

	/* It does not end. The first time, nobody can tell that this takes too long. The second time, the user has
	 * done it.
	 */

	TEST_ASSERT_EQUAL_INT(0, pipe(ends));
	TEST_ASSERT_EQUAL_INT(0, fcntl(ends[0], F_SETFL, O_NONBLOCK));

	for (int i = 0; i < 2; i++) {
		fake.kill_delay_ms = 1000000;
		fake.time_ms = 0;
		fake.calls[0] = '\0';
		fake.containers[0].status = OCRE_CONTAINER_STATUS_RUNNING;

		if (i) {
			io.in = io.cancel = ends[0];
			TEST_ASSERT_EQUAL_INT(1, write(ends[1], "x", 1));
		}

		optind = 0;
		capture_start();
		int rc = ocre_shell(fake_context, &io, 3, argv);
		capture_stop();

		TEST_ASSERT_EQUAL_INT(i ? 130 : 1, rc);
		TEST_ASSERT_EQUAL_STRING("kill(c) ", fake.calls);
		TEST_ASSERT_EQUAL_STRING("", captured_stdout);
		TEST_ASSERT_NOT_NULL(strstr(captured_stderr, "has not ended yet"));
		TEST_ASSERT_EQUAL_INT(i ? 0 : 10000, fake.time_ms);
	}

	close(ends[0]);
	close(ends[1]);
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
		{"start c", "start(c) kill(c) wait(c) ", 1, 3000},
		{"start c", "start(c) kill(c) wait(c) ", 2, 0},
		{"run image", "start(random) kill(random) wait(random) ", 1, 3000},
		{"run image", "start(random) kill(random) wait(random) ", 2, 0},
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		int ends[2];
		const char *command = cases[i].command;
		const bool stop = !strcmp(command, "stop c");

		fake_ocre_reset();
		fake.cancelled = cases[i].times;
		fake.ignores_stop = true;
		fake.kill_delay_ms = 3000;
		add_container("c", !strcmp(command, "start c") ? OCRE_CONTAINER_STATUS_EXITED
							       : OCRE_CONTAINER_STATUS_RUNNING);

		TEST_ASSERT_EQUAL_INT(0, pipe(ends));
		TEST_ASSERT_EQUAL_INT(0, fcntl(ends[0], F_SETFL, O_NONBLOCK));

		/* This one does not wait in the library */

		if (stop) {
			TEST_ASSERT_EQUAL_INT(1, write(ends[1], "x", 1));
		}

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
		TEST_ASSERT_EQUAL_STRING_MESSAGE("", captured_stderr, command);
		TEST_ASSERT_EQUAL_INT_MESSAGE(cases[i].time_ms, fake.time_ms, command);
	}

	/* With --rm, it can already be gone. This is not a problem for the user. */

	fake_ocre_reset();
	fake.cancelled = 1;
	fake.gone_after_kill = true;
	cancel_fd = open("/dev/null", O_RDONLY);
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
	};

	for (size_t i = 0; i < sizeof(shortcuts) / sizeof(shortcuts[0]); i++) {
		char calls[1024];
		char output[1024];

		for (int j = 0; j < 2; j++) {
			fake_ocre_reset();
			fake.images[0] = (struct ocre_image){.name = "image.wasm", .size = 3, .sha256 = SHA256_OF_ABC};
			add_container("c", shortcuts[i].status);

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
	fake.images[0] = (struct ocre_image){.name = "abc.wasm", .size = 3, .sha256 = SHA256_OF_ABC};
	fake.images[1] = (struct ocre_image){.name = "large", .size = 5000000000, .sha256 = ""};

	ASSERT_ACCEPTED("image ls", "");
	TEST_ASSERT_TRUE(has_line(SHA256_OF_ABC, "\t3\t", "abc.wasm"));
	TEST_ASSERT_TRUE(has_line("\t5000000000\t", "large", ""));
	TEST_ASSERT_EQUAL_INT(3, count_lines());

	ASSERT_ACCEPTED("image ls abc.wasm", "");
	TEST_ASSERT_TRUE(has_line(SHA256_OF_ABC, "\t3\t", "abc.wasm"));
	TEST_ASSERT_EQUAL_INT(2, count_lines());

	ASSERT_REFUSED("image ls missing");
	TEST_ASSERT_EQUAL_STRING("Failed to get image: " FAKE_OCRE_REASON "\n", captured_stderr);
}

static void test_image_ls_empty(void)
{
	ASSERT_ACCEPTED("images", "");
	TEST_ASSERT_EQUAL_INT(1, count_lines());
}

static void test_image_wrong_arguments(void)
{
	ASSERT_REFUSED("image ls a b");
	ASSERT_REFUSED("image ls ../file");
	ASSERT_REFUSED("image rm");
	ASSERT_REFUSED("image rm a b");
	ASSERT_REFUSED("image rm ../file");
	ASSERT_REFUSED("image pull");

	/* The daemon stopped */

	fake.list_fails = true;
	ASSERT_REFUSED("image ls");
	TEST_ASSERT_EQUAL_STRING("Failed to list images: " FAKE_OCRE_REASON "\n", captured_stderr);
	ASSERT_REFUSED("image ls a");
}

static void test_image_rm(void)
{
	ASSERT_ACCEPTED("image rm a", "remove_image(a) ");

	/* With 1, a container uses it */

	for (fake.result = -1; fake.result <= 1; fake.result += 2) {
		TEST_ASSERT_EQUAL_INT(1, run("image rm a"));
		TEST_ASSERT_EQUAL_STRING("Failed to remove image: " FAKE_OCRE_REASON "\n", captured_stderr);
	}
}

static void test_image_pull(void)
{
	ASSERT_ACCEPTED("image pull http://host/path/a.wasm", "pull(http://host/path/a.wasm a.wasm fd=2) ");
	TEST_ASSERT_EQUAL_STRING("a.wasm\n", captured_stdout);
	TEST_ASSERT_NOT_NULL(strstr(captured_stderr, "Digest: abc\n"));

	ASSERT_ACCEPTED("pull http://host/path/a.wasm b.wasm", "pull(http://host/path/a.wasm b.wasm fd=2) ");
	TEST_ASSERT_EQUAL_STRING("b.wasm\n", captured_stdout);
}

static void test_image_pull_errors(void)
{
	/* No valid name */

	ASSERT_REFUSED("pull a");
	ASSERT_REFUSED("pull http://host/");
	ASSERT_REFUSED("pull http://host/A");
	ASSERT_REFUSED("pull http://host/a ../a");
	ASSERT_REFUSED("pull http://host/a b c");

	/* With 1, it already exists */

	for (fake.result = -1; fake.result <= 1; fake.result += 2) {
		TEST_ASSERT_EQUAL_INT(1, run("pull http://host/a"));
		TEST_ASSERT_EQUAL_STRING("", captured_stdout);
		TEST_ASSERT_EQUAL_STRING("Pulling 'a' from 'http://host/a'\n"
					 "Failed to download 'http://host/a': " FAKE_OCRE_REASON "\n",
					 captured_stderr);
	}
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

	const struct ocre_shell_io terminal = {
		.in = STDIN_FILENO, .cancel = -1, .terminal = true, .out = STDOUT_FILENO, .err = STDERR_FILENO};

	for (int status = 0; status < 7; status++) {
		const bool active = status == OCRE_CONTAINER_STATUS_RUNNING || status == OCRE_CONTAINER_STATUS_PAUSED;

		fake.result = active ? 0 : -1;
		fake.containers[0].status = status;
		optind = 0;
		capture_start();
		TEST_ASSERT_EQUAL_INT(active ? 0 : 1,
				      ocre_shell(fake_context, &terminal, 3, (char *[]){"ocre", "attach", "c", NULL}));
		capture_stop();
		TEST_ASSERT_EQUAL_STRING(active ? "Attached to 'c'. To leave it running, type Ctrl-X, then D. "
						  "Ctrl-C kills it.\n"
						: "Failed to attach to container: " FAKE_OCRE_REASON "\n",
					 captured_stderr);
	}

	fake.result = 0;
	fake.containers[0].status = OCRE_CONTAINER_STATUS_RUNNING;

	/* There is no keyboard, for example with MCUmgr */

	const struct ocre_shell_io io = {.in = -1, .cancel = -1, .out = STDOUT_FILENO, .err = STDERR_FILENO};

	fake.calls[0] = '\0';
	optind = 0;
	capture_start();
	int rc = ocre_shell(fake_context, &io, 3, (char *[]){"ocre", "attach", "c", NULL});
	capture_stop();

	TEST_ASSERT_NOT_EQUAL(0, rc);
	TEST_ASSERT_EQUAL_STRING("", fake.calls);
	TEST_ASSERT_NOT_NULL(strstr(captured_stderr, "not possible to attach"));

	optind = 0;
	capture_start();
	rc = ocre_shell(fake_context, &io, 4, (char *[]){"ocre", "logs", "-f", "c", NULL});
	capture_stop();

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

		optind = 0;
		capture_start();
		ocre_shell(fake_context, &io, argc, argv);
		capture_stop();

		/* Nothing in the console */

		TEST_ASSERT_EQUAL_STRING("", captured_stdout);
		TEST_ASSERT_EQUAL_STRING("", captured_stderr);

		for (int j = 0; j < 2; j++) {
			ssize_t len = pread(fds[j], text[j], sizeof(text[j]) - 1, 0);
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
	optind = 0;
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
	fake.images[0] = (struct ocre_image){.name = "abc.wasm", .size = 3, .sha256 = SHA256_OF_ABC};
	fake.images[1] = (struct ocre_image){.name = "empty", .size = 0, .sha256 = ""};
	fake.volumes[0] = "data";
	fake.volumes[1] = "other";

	ASSERT_ACCEPTED("ps --porcelain", "");
	TEST_ASSERT_EQUAL_STRING("a\tRUNNING\timage.wasm\t1\nb\tEXITED\timage.wasm\t0\n", captured_stdout);
	ASSERT_ACCEPTED("container ps --porcelain b", "");
	TEST_ASSERT_EQUAL_STRING("b\tEXITED\timage.wasm\t0\n", captured_stdout);

	ASSERT_ACCEPTED("images --porcelain", "");
	TEST_ASSERT_EQUAL_STRING("abc.wasm\t3\t" SHA256_OF_ABC "\nempty\t0\t\n", captured_stdout);
	ASSERT_ACCEPTED("image ls --porcelain abc.wasm", "");
	TEST_ASSERT_EQUAL_STRING("abc.wasm\t3\t" SHA256_OF_ABC "\n", captured_stdout);

	ASSERT_ACCEPTED("volume ls --porcelain", "");
	TEST_ASSERT_EQUAL_STRING("data\nother\n", captured_stdout);
}

static void test_porcelain_errors(void)
{
	add_container("a", OCRE_CONTAINER_STATUS_RUNNING);

	ASSERT_REFUSED("ps --porcelain missing");
	ASSERT_REFUSED("ps --porcelain a b");
	ASSERT_REFUSED("ps a --porcelain");
	ASSERT_REFUSED("ps --porcelain --porcelain");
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
	RUN_TEST(test_invalid_commands);
	RUN_TEST(test_invalid_container_command);
	RUN_TEST(test_verbose);
	RUN_TEST(test_set_verbose);
	RUN_TEST(test_create_defaults);
	RUN_TEST(test_create_all_options);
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
	RUN_TEST(test_container_commands_in_each_status);
	RUN_TEST(test_stop);
	RUN_TEST(test_kill_waits);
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
	RUN_TEST(test_image_pull);
	RUN_TEST(test_image_pull_errors);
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
