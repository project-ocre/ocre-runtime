/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ocre.h>

#include "../apps/image.h"
#include "../apps/shared_heap_wasm.h"
#include "../apps/sleep_wasm.h"
#include "../memory.h"

/* Tests for the daemonless library and command line, that do not make sense for the Ocre Library */

/* These must be run from the build directory of Ocre */
#define OCRE_PATH	 "./src/programs/daemonless/ocre"
#define OCRED_PATH	 "./src/programs/daemon/ocred/ocred"
#define OCRE_CLIENT_PATH "./src/programs/daemon/ocre"
#define WORKDIR		 "./src/ocre/var/lib/ocre"

/* It never exits by itself. So, if it exits, then it was killed, and the tests do not depend on how fast that is. */
#define SLEEP_IMAGE	 "sleep.wasm"

/* This one exits by itself after 5 seconds */
#define SLEEP5_IMAGE	 "sleep5_return0.wasm"

/* These are only here to not block forever if something is wrong. The machine can be very slow. */
#define TIMEOUT_S	 60
#define TIMEOUT		 "timeout 60 "
#define POLL_INTERVAL_US 20000
#define POLL_COUNT	 (TIMEOUT_S * 1000000 / POLL_INTERVAL_US)

#define CONCURRENCY	 16

static struct ocre_context *context;

void setUp(void)
{
	context = ocre_create_context(NULL);
}

void tearDown(void)
{
	ocre_destroy_context(context);
}

/* Helpers */

/* Run a shell command, and get its output. The output only ends when nothing else holds the pipe. */
static int run(const char *command, char *output, size_t size)
{
	size_t len = 0;

	FILE *f = popen(command, "r");
	TEST_ASSERT_NOT_NULL(f);

	while (len < size - 1) {
		struct pollfd pfd = {.fd = fileno(f), .events = POLLIN};
		TEST_ASSERT_EQUAL_INT_MESSAGE(1, poll(&pfd, 1, TIMEOUT_S * 1000), "The output did not end");

		ssize_t n = read(pfd.fd, output + len, size - 1 - len);
		if (n <= 0) {
			break;
		}
		len += n;
	}

	output[len] = '\0';

	int status = pclose(f);

	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

static void read_file(const char *path, char *data, size_t size)
{
	FILE *f = fopen(path, "r");
	TEST_ASSERT_NOT_NULL_MESSAGE(f, path);

	data[fread(data, 1, size - 1, f)] = '\0';

	fclose(f);
}

static bool wait_for_status(const char *id, ocre_container_status_t status)
{
	for (int i = 0; i < POLL_COUNT; i++) {
		struct ocre_container *container = ocre_context_get_container_by_id(context, id);
		if (container && ocre_container_get_status(container) == status) {
			return true;
		}

		usleep(POLL_INTERVAL_US);
	}

	return false;
}

/* Run a container in the foreground, with a process group for it, as a shell with a terminal does */
static pid_t run_foreground(const char *id, int ignored_signal)
{
	pid_t pid = fork();
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

	if (!pid) {
		setpgid(0, 0);
		if (ignored_signal) {
			signal(ignored_signal, SIG_IGN);
		}
		execl(OCRE_PATH, "ocre", "run", "-n", id, SLEEP_IMAGE, NULL);
		_exit(127);
	}

	TEST_ASSERT_TRUE(wait_for_status(id, OCRE_CONTAINER_STATUS_RUNNING));

	return pid;
}

/* Connect to the control socket of a container */
static int connect_control(const char *id)
{
	struct sockaddr_un address = {.sun_family = AF_UNIX};

	int len = snprintf(address.sun_path, sizeof(address.sun_path), WORKDIR "/containers/%s/ctl", id);
	TEST_ASSERT_LESS_THAN_INT(sizeof(address.sun_path), len);

	int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, s);
	TEST_ASSERT_EQUAL_INT(0, connect(s, (const struct sockaddr *)&address, sizeof(address)));

	return s;
}

/* Get the PID of the supervisor of the container, which owns the control socket */
static pid_t get_supervisor(const char *id)
{
	struct ucred peer;
	socklen_t len = sizeof(peer);
	int s = connect_control(id);

	TEST_ASSERT_EQUAL_INT(0, getsockopt(s, SOL_SOCKET, SO_PEERCRED, &peer, &len));
	TEST_ASSERT_GREATER_THAN_INT(1, peer.pid);
	close(s);

	return peer.pid;
}

/* A zombie is not alive */
static bool is_alive(pid_t pid)
{
	char path[64];
	char state = 'Z';

	snprintf(path, sizeof(path), "/proc/%d/stat", (int)pid);

	FILE *f = fopen(path, "r");
	if (!f) {
		return false;
	}

	TEST_ASSERT_EQUAL_INT(1, fscanf(f, "%*d (%*[^)]) %c", &state));
	fclose(f);

	return state != 'Z';
}

/* Get the PID of the process that runs the container. It is the only child of the supervisor. */
static pid_t get_process(const char *id)
{
	char path[64];
	struct dirent *entry;
	pid_t process = -1;
	const pid_t supervisor = get_supervisor(id);

	DIR *dir = opendir("/proc");
	TEST_ASSERT_NOT_NULL(dir);

	while (process < 0 && (entry = readdir(dir))) {
		int pid, parent;
		char state;

		snprintf(path, sizeof(path), "/proc/%.16s/stat", entry->d_name);

		FILE *f = atoi(entry->d_name) > 0 ? fopen(path, "r") : NULL;
		if (!f) {
			continue;
		}

		if (fscanf(f, "%d (%*[^)]) %c %d", &pid, &state, &parent) == 3 && parent == supervisor &&
		    state != 'Z') {
			process = pid;
		}

		fclose(f);
	}

	closedir(dir);
	TEST_ASSERT_GREATER_THAN_INT(1, process);

	return process;
}

static struct ocre_container *create(const char *image, const char *id, bool detached,
				     const struct ocre_container_args *args)
{
	struct ocre_container *container =
		ocre_context_create_container(context, image, NULL, id, detached, false, args, -1, -1, -1);
	TEST_ASSERT_NOT_NULL(container);

	return container;
}

static struct ocre_container *create_auto_remove(const char *image)
{
	struct ocre_container *container =
		ocre_context_create_container(context, image, NULL, "id", true, true, NULL, -1, -1, -1);
	TEST_ASSERT_NOT_NULL(container);

	return container;
}

static bool wait_until_removed(void)
{
	for (int i = 0; i < POLL_COUNT; i++) {
		if (!ocre_context_get_container_count(context)) {
			return true;
		}

		usleep(POLL_INTERVAL_US);
	}

	return false;
}

/* Run a function in many processes at the same time, and count the ones that returned zero */
static int run_concurrently(int (*func)(void))
{
	int succeeded = 0;
	int go[2];
	pid_t pids[CONCURRENCY];

	TEST_ASSERT_EQUAL_INT(0, pipe(go));

	for (int i = 0; i < CONCURRENCY; i++) {
		pids[i] = fork();
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pids[i]);

		if (!pids[i]) {
			char c;

			/* Everybody gets an end of file at the same time */

			close(go[1]);
			ssize_t rc = read(go[0], &c, 1);
			(void)rc;
			_exit(func() ? 1 : 0);
		}
	}

	close(go[0]);
	close(go[1]);

	for (int i = 0; i < CONCURRENCY; i++) {
		int status;

		TEST_ASSERT_EQUAL_INT(pids[i], waitpid(pids[i], &status, 0));
		TEST_ASSERT_TRUE(WIFEXITED(status));
		succeeded += !WEXITSTATUS(status);
	}

	return succeeded;
}

/* The containers are shared between processes */

void test_detached_outlives_command(void)
{
	char output[1024];

	/* This would never end if the container kept our pipe */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " run -d -n id " SLEEP_IMAGE, output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\nid\tRUNNING\t" SLEEP_IMAGE "\n", output);

	/* It cannot be started or removed */

	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " start id 2>&1", output, sizeof(output)));
	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " rm id 2>&1", output, sizeof(output)));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " kill id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(TIMEOUT OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("137\n", output);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\nid\tSTOPPED\t" SLEEP_IMAGE "\n", output);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " rm id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\n", output);
}

void test_exit_code_is_kept(void)
{
	char output[1024];

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " run -n id return1.wasm", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("1\n", output);
}

void test_cli_wait(void)
{
	static const struct {
		const char *run;
		const char *wait;
	} commands[] = {
		{"run -n c return0.wasm", "0\n"},
		{"run -n c return1.wasm", "1\n"},
		{"run -n c -v /does/not/exist:/mnt return0.wasm", "127\n"}, /* Not executed */
		{"run -d -n c " SLEEP_IMAGE " >/dev/null && " OCRE_PATH " kill c", "137\n"},
	};
	char command[512];
	char output[1024];

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		snprintf(command, sizeof(command),
			 OCRE_PATH " %s >/dev/null 2>&1; " OCRE_PATH " wait c; " OCRE_PATH " rm c >/dev/null 2>&1",
			 commands[i].run);
		run(command, output, sizeof(output));
		TEST_ASSERT_EQUAL_STRING_MESSAGE(commands[i].wait, output, commands[i].run);
	}
}

void test_configuration_is_kept(void)
{
	char output[1024];

	TEST_ASSERT_EQUAL_INT(0,
			      run(OCRE_PATH " create -n id print_args.wasm one 'two words'", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " start id", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "argv[1]=one\nargv[2]=two words\n"));
}

void test_rootfs_is_kept(void)
{
	char output[2048];
	struct stat st;

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " run -n id -k filesystem filesystem.wasm", output, sizeof(output)));
	TEST_ASSERT_NULL(strstr(output, "Directory exists"));

	/* The container has its own directory, without the files that we use */

	TEST_ASSERT_EQUAL_INT(0, stat(WORKDIR "/containers/id/rootfs/folder/test.txt", &st));
	TEST_ASSERT_NOT_EQUAL_INT(0, stat(WORKDIR "/containers/id/rootfs/config", &st));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " start id", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "Directory exists"));

	/* There is no root filesystem if it was not requested */

	create("return0.wasm", "other", false, NULL);
	TEST_ASSERT_NOT_EQUAL_INT(0, stat(WORKDIR "/containers/other/rootfs", &st));
}

void test_detached_output_goes_to_the_log(void)
{
	char output[1024];

	/* More than once, because only the last output is kept */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " run -d -n id print_args.wasm hello", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " start id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " wait id", output, sizeof(output)));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " logs id 2>&1", output, sizeof(output)));

	char *line = strstr(output, "argv[1]=hello\n");
	TEST_ASSERT_NOT_NULL(line);
	TEST_ASSERT_NULL(strstr(line + 1, "argv[1]=hello\n"));

	/* There is no input, so this does not wait for us */

	TEST_ASSERT_EQUAL_INT(0, run("sleep 4 | " OCRE_PATH " run -d -n cat cat.wasm", output, sizeof(output)));
	TEST_ASSERT_TRUE(wait_for_status("cat", OCRE_CONTAINER_STATUS_STOPPED));
}

void test_foreground_uses_the_standard_streams(void)
{
	char output[1024];

	TEST_ASSERT_EQUAL_INT(0, run("echo hello | " OCRE_PATH " run cat.wasm", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("hello\n", output);

	/* They can also be closed */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " run -n id cat.wasm <&- >&- 2>&-", output, sizeof(output)));
	TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_STOPPED));
}

void test_containers_are_listed_by_age(void)
{
	char output[1024];

	create("return0.wasm", "c", false, NULL);
	create("return0.wasm", "a", false, NULL);
	create("return0.wasm", "b", false, NULL);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\n"
				 "c\tCREATED\treturn0.wasm\n"
				 "a\tCREATED\treturn0.wasm\n"
				 "b\tCREATED\treturn0.wasm\n",
				 output);
}

void test_container_replaced_by_another_process(void)
{
	char output[1024];

	struct ocre_container *container = create("return0.wasm", "id", false, NULL);
	TEST_ASSERT_EQUAL_STRING("return0.wasm", ocre_container_get_image(container));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " rm id", output, sizeof(output)));
	TEST_ASSERT_NULL(ocre_container_get_image(container));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_UNKNOWN, ocre_container_get_status(container));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_wait(container, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_context_remove_container(context, container));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " create -n id return1.wasm", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("return1.wasm", ocre_container_get_image(container));
}

void test_long_names(void)
{
	char id[257];

	/* As long as the name of a directory can be, which is more than what fits in the address of a socket */

	memset(id, 'a', sizeof(id));
	id[255] = '\0';

	struct ocre_container *container = create(SLEEP_IMAGE, id, true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));

	id[255] = 'a';
	id[256] = '\0';

	TEST_ASSERT_NULL(ocre_context_create_container(context, SLEEP_IMAGE, NULL, id, true, false, NULL, -1, -1, -1));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_long_working_directory(void)
{
	char name[201];
	char output[4096];
	char command[2048];

	memset(name, 'd', sizeof(name) - 1);
	name[sizeof(name) - 1] = '\0';

	snprintf(command, sizeof(command),
		 "rm -rf ./%s && " OCRE_PATH " -w ./%s ps && cp " WORKDIR "/images/" SLEEP_IMAGE " ./%s/images", name,
		 name, name);
	TEST_ASSERT_EQUAL_INT(0, run(command, output, sizeof(output)));

	snprintf(command, sizeof(command),
		 OCRE_PATH " -w ./%s run -d -n id " SLEEP_IMAGE " && " OCRE_PATH " -w ./%s ps id | grep RUNNING", name,
		 name);
	TEST_ASSERT_EQUAL_INT(0, run(command, output, sizeof(output)));

	snprintf(command, sizeof(command), OCRE_PATH " -w ./%s kill id && " OCRE_PATH " -w ./%s wait id && rm -rf ./%s",
		 name, name, name);
	TEST_ASSERT_EQUAL_INT(0, run(command, output, sizeof(output)));
}

#ifndef OCRE_TEST_SANITIZER
/* It is less than 1 MB, and more than 8 MB if the stack of the container has the default size of the system */
void test_memory_of_the_process(void)
{
	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	int memory = anonymous_memory_kb(get_process("id"));
	int supervisor_memory = anonymous_memory_kb(get_supervisor("id"));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));

	TEST_ASSERT_LESS_THAN_INT(4 * 1024, memory);
	TEST_ASSERT_LESS_THAN_INT(1024, supervisor_memory);
}
#endif

/* Failures */

/* The process of the container crashes, for example because of an error in the runtime engine */
void test_process_crashed(void)
{
	char output[1024];

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, kill(get_process("id"), SIGABRT));

	/* It is known how it ended */

	TEST_ASSERT_EQUAL_INT(0, run(TIMEOUT OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("134\n", output);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));
}

/* The container can be killed even if its process does not react */
void test_process_hangs(void)
{
	char output[1024];

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, kill(get_process("id"), SIGSTOP));

	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_EQUAL_INT(0, run(TIMEOUT OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("137\n", output);
}

void test_supervisor_killed(void)
{
	int status;
	struct stat st;

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	pid_t process = get_process("id");
	TEST_ASSERT_EQUAL_INT(0, kill(get_supervisor("id"), SIGKILL));

	/* It is not running, even if nobody could say so. There can be a zombie, if nobody collects it. */

	TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_STOPPED));

	for (int i = 0; i < POLL_COUNT && is_alive(process); i++) {
		usleep(POLL_INTERVAL_US);
	}

	TEST_ASSERT_FALSE(is_alive(process));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_TRUE(OCRE_WIFSIGNALED(status));
	TEST_ASSERT_EQUAL_INT(OCRE_SIGNAL_KILL, OCRE_WTERMSIG(status));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_kill(container));

	/* It can be used again, even if the old control socket is still there */

	TEST_ASSERT_EQUAL_INT(0, stat(WORKDIR "/containers/id/ctl", &st));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_NOT_EQUAL_INT(0, stat(WORKDIR "/containers/id/ctl", &st));
}

/* Who is already waiting also gets the result */
void test_supervisor_killed_while_waiting(void)
{
	char output[1024];

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	pid_t supervisor = get_supervisor("id");
	pid_t killer = fork();
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, killer);

	if (!killer) {
		sleep(1);
		_exit(kill(supervisor, SIGKILL) ? 1 : 0);
	}

	TEST_ASSERT_EQUAL_INT(0, run(TIMEOUT OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("137\n", output);
	TEST_ASSERT_EQUAL_INT(killer, waitpid(killer, NULL, 0));
}

/* The command can be killed at any time. The process of the container must never wait for it forever. */
void test_command_killed_while_starting(void)
{
	for (int i = 0; i < 40; i++) {
		struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);

		pid_t pid = fork();
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

		if (!pid) {
			close(STDOUT_FILENO);
			execl(OCRE_PATH, "ocre", "start", "id", NULL);
			_exit(127);
		}

		usleep(i * 500);
		kill(pid, SIGKILL);
		TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, NULL, 0));

		/* Either it runs, or it can be started */

		if (ocre_container_get_status(container) != OCRE_CONTAINER_STATUS_RUNNING) {
			ocre_container_start(container);
		}

		TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

		/* This is much faster than waiting for the container to notice that it was killed */

		TEST_ASSERT_EQUAL_INT(0, kill(get_supervisor("id"), SIGKILL));
		TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));
	}
}

void test_start_fails(void)
{
	int status;

	TEST_ASSERT_EQUAL_INT(0, link(WORKDIR "/images/return1.wasm", WORKDIR "/images/removed.wasm"));

	struct ocre_container *container = create("removed.wasm", "id", false, NULL);

	TEST_ASSERT_EQUAL_INT(0, unlink(WORKDIR "/images/removed.wasm"));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_CREATED, ocre_container_get_status(container));

	/* It works if the reason is gone */

	TEST_ASSERT_EQUAL_INT(0, link(WORKDIR "/images/return1.wasm", WORKDIR "/images/removed.wasm"));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	/* The result of the last run is kept if it fails again */

	TEST_ASSERT_EQUAL_INT(0, unlink(WORKDIR "/images/removed.wasm"));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(1, OCRE_WEXITSTATUS(status));
}

void test_invalid_configuration(void)
{
	const struct ocre_container_args args = {.mounts = (const char *[]){"/tmp:relative", NULL}};

	/* None of these leaves anything behind */

	TEST_ASSERT_NULL(
		ocre_context_create_container(context, "return0.wasm", "none", "id", false, false, NULL, -1, -1, -1));
	TEST_ASSERT_NULL(
		ocre_context_create_container(context, "return0.wasm", NULL, "id", false, false, &args, -1, -1, -1));
	TEST_ASSERT_NULL(
		ocre_context_create_container(context, "missing.wasm", NULL, "id", false, false, NULL, -1, -1, -1));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_invalid_names(void)
{
	char output[1024];

	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " create -n ../x return0.wasm 2>&1", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "container ID '../x'"));

	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " create -n id ../x.wasm 2>&1", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "image ID '../x.wasm'"));

	TEST_ASSERT_LESS_THAN_INT(0, access(WORKDIR "/x", F_OK));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_directory_that_is_not_a_container(void)
{
	char output[1024];

	/* For example, left by a daemon that crashed */

	TEST_ASSERT_EQUAL_INT(0, mkdir(WORKDIR "/containers/id", 0755));
	TEST_ASSERT_EQUAL_INT(0, mkdir(WORKDIR "/containers/id/rootfs", 0755));

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "id"));
	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " create -n id return0.wasm 2>&1", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "is not a container"));

	TEST_ASSERT_EQUAL_INT(0, rmdir(WORKDIR "/containers/id/rootfs"));
	TEST_ASSERT_EQUAL_INT(0, rmdir(WORKDIR "/containers/id"));
}

void test_ocre_api_is_refused(void)
{
	const struct ocre_container_args args = {.capabilities = (const char *[]){"filesystem", "ocre:api", NULL}};

	TEST_ASSERT_NULL(
		ocre_context_create_container(context, "blinky.wasm", NULL, NULL, true, false, &args, -1, -1, -1));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

/* Signals */

void test_interrupt_foreground(void)
{
	int status;
	pid_t pid = run_foreground("id", 0);

	/* The same as Ctrl-C */

	TEST_ASSERT_EQUAL_INT(0, kill(-pid, SIGINT));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_TRUE(WIFSIGNALED(status));

	TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_STOPPED));
}

void test_kill_foreground_command(void)
{
	int status;
	pid_t pid = run_foreground("id", 0);

	/* It does not have a chance to tell the process of the container */

	TEST_ASSERT_EQUAL_INT(0, kill(pid, SIGKILL));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));

	TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_STOPPED));
}

void test_foreground_ignores_hang_up(void)
{
	int status;
	pid_t pid = run_foreground("id", SIGHUP);

	/* The same as closing the terminal, if it was started with nohup */

	TEST_ASSERT_EQUAL_INT(0, kill(-pid, SIGHUP));
	usleep(500000);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING,
			  ocre_container_get_status(ocre_context_get_container_by_id(context, "id")));

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(ocre_context_get_container_by_id(context, "id")));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_TRUE(WIFEXITED(status));
}

void test_detached_survives_interrupt(void)
{
	pid_t pid = fork();
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

	if (!pid) {
		/* The shell is still in the process group after the command is done */

		setpgid(0, 0);
		int rc = system(OCRE_PATH " run -d -n id " SLEEP_IMAGE " > /dev/null");
		kill(0, SIGINT);
		_exit(rc);
	}

	int status;
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_TRUE(WIFSIGNALED(status));

	usleep(500000);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING,
			  ocre_container_get_status(ocre_context_get_container_by_id(context, "id")));
}

/* For example, when the system shuts down. It must not be the same as if the process was killed. */
void test_terminate_supervisor(void)
{
	char status[16];
	struct stat st;

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	TEST_ASSERT_EQUAL_INT(0, kill(get_supervisor("id"), SIGTERM));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));

	read_file(WORKDIR "/containers/id/status", status, sizeof(status));
	TEST_ASSERT_EQUAL_INT(OCRE_W_EXITCODE(0, OCRE_SIGNAL_KILL), atoi(status));
	TEST_ASSERT_NOT_EQUAL_INT(0, stat(WORKDIR "/containers/id/ctl", &st));
}

/* Control socket */

void test_control_socket(void)
{
	struct stat st;

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);

	/* It only exists while the container runs */

	TEST_ASSERT_NOT_EQUAL_INT(0, stat(WORKDIR "/containers/id/ctl", &st));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, stat(WORKDIR "/containers/id/ctl", &st));
	TEST_ASSERT_TRUE(S_ISSOCK(st.st_mode));

	/* Nobody else can use it */

	TEST_ASSERT_EQUAL_INT(0, stat(WORKDIR "/containers/id", &st));
	TEST_ASSERT_EQUAL_HEX(0700, st.st_mode & 0777);

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));
	TEST_ASSERT_NOT_EQUAL_INT(0, stat(WORKDIR "/containers/id/ctl", &st));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_kill(container));
}

void test_silent_and_invalid_clients(void)
{
	char c;
	char output[128];

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	/* It gives up on the ones that do not send anything, or only a part of a request */

	int silent = connect_control("id");
	int half = connect_control("id");
	TEST_ASSERT_EQUAL_INT(2, write(half, "\x58\x20", 2));

	/* It refuses what is not a request, and then hangs up */

	int invalid = connect_control("id");
	TEST_ASSERT_EQUAL_INT(4, write(invalid, "ping", 4));

	TEST_ASSERT_GREATER_THAN_INT(0, read(invalid, output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, read(invalid, output, sizeof(output)));
	close(invalid);

	/* The others do not disturb who comes later */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));

	const int sockets[] = {silent, half};

	for (size_t i = 0; i < sizeof(sockets) / sizeof(sockets[0]); i++) {
		TEST_ASSERT_LESS_OR_EQUAL_INT(0, read(sockets[i], &c, 1));
		close(sockets[i]);
	}

	/* A client that is still there does not prevent the container from exiting */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	silent = connect_control("id");
	TEST_ASSERT_EQUAL_INT(0, kill(get_supervisor("id"), SIGTERM));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));
	close(silent);
}

/* Races between processes */

static int create_same_id(void)
{
	return ocre_context_create_container(context, "return0.wasm", NULL, "id", false, false, NULL, -1, -1, -1) ? 0
														  : -1;
}

static int create_random_id(void)
{
	return ocre_context_create_container(context, "return0.wasm", NULL, NULL, false, false, NULL, -1, -1, -1) ? 0
														  : -1;
}

static int start_same_id(void)
{
	return ocre_container_start(ocre_context_get_container_by_id(context, "id"));
}

static int remove_same_id(void)
{
	return ocre_context_remove_container(context, ocre_context_get_container_by_id(context, "id"));
}

static int wait_same_id(void)
{
	int status;

	if (ocre_container_wait(ocre_context_get_container_by_id(context, "id"), &status)) {
		return -1;
	}

	/* Each of the waiters tries to start it again as soon as possible */

	return ocre_container_start(ocre_context_get_container_by_id(context, "id"));
}

void test_concurrent_create(void)
{
	TEST_ASSERT_EQUAL_INT(1, run_concurrently(create_same_id));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));

	TEST_ASSERT_EQUAL_INT(CONCURRENCY, run_concurrently(create_random_id));
	TEST_ASSERT_EQUAL_INT(1 + CONCURRENCY, ocre_context_get_container_count(context));
}

static int open_new_directory(void)
{
	return ocre_create_context("./new") ? 0 : -1;
}

void test_concurrent_first_use(void)
{
	char output[1024];

	/* All of them try to create the directories. It is hard to make them collide, so try more than once. */

	for (int i = 0; i < 50; i++) {
		TEST_ASSERT_EQUAL_INT(0, run("rm -rf ./new", output, sizeof(output)));
		TEST_ASSERT_EQUAL_INT(CONCURRENCY, run_concurrently(open_new_directory));
	}
}

void test_concurrent_start_and_remove(void)
{
	/* Some of the waiters can be late, so it must exit by itself */

	create(SLEEP5_IMAGE, "id", true, NULL);

	TEST_ASSERT_EQUAL_INT(1, run_concurrently(start_same_id));

	struct ocre_container *container = ocre_context_get_container_by_id(context, "id");
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	/* Nobody can remove it while it runs */

	TEST_ASSERT_EQUAL_INT(0, run_concurrently(remove_same_id));

	/* Waiting for it must not prevent it from being started again. The late ones wait for the next run, so there
	 * can be many runs. Kill each one, or this can take longer than a minute.
	 */

	pid_t killer = fork();
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, killer);

	while (!killer) {
		usleep(300000);
		ocre_container_kill(container);
	}

	TEST_ASSERT_GREATER_THAN_INT(0, run_concurrently(wait_same_id));
	TEST_ASSERT_EQUAL_INT(0, kill(killer, SIGKILL));
	TEST_ASSERT_EQUAL_INT(killer, waitpid(killer, NULL, 0));

	/* The last one might have been killed already */

	ocre_container_kill(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));
	TEST_ASSERT_EQUAL_INT(1, run_concurrently(remove_same_id));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

/* The daemon cannot use the same directory at the same time */

static pid_t start_daemon(const char *socket_path)
{
	pid_t pid = fork();
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, pid);

	if (!pid) {
		char pid_file[64];

		snprintf(pid_file, sizeof(pid_file), "/tmp/ocre-test-%d.pid", (int)getpid());
		execl(OCRED_PATH, "ocred", "-H", socket_path, "-P", pid_file, NULL);
		_exit(127);
	}

	return pid;
}

void test_daemon_in_the_same_directory(void)
{
	int status;
	char command[256];
	char output[1024];
	char socket_path[64];

	snprintf(socket_path, sizeof(socket_path), "/tmp/ocre-test-%d.sock", (int)getpid());

	/* The containers are in the directory, so it does not matter which program has created or started them */

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	/* But the daemon needs the directory only for itself, and this process is using it */

	pid_t pid = start_daemon(socket_path);
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_TRUE(WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(1, WEXITSTATUS(status));

	ocre_destroy_context(context);

	pid = start_daemon(socket_path);

	/* This prints the header even if it fails, so wait first until the daemon is ready */

	snprintf(command, sizeof(command),
		 "for i in $(seq 100); do " OCRE_CLIENT_PATH
		 " -H %s ps 2>/dev/null | grep id && break; sleep 0.1; done",
		 socket_path);
	int list_rc = run(command, output, sizeof(output));
	bool listed = !list_rc && !strcmp(output, "id\tRUNNING\t" SLEEP_IMAGE "\n");

	int rc = run(OCRE_PATH " ps 2>&1", output, sizeof(output));

	/* It kills all the containers when it is stopped */

	kill(pid, SIGTERM);
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_TRUE(listed);
	TEST_ASSERT_NOT_EQUAL_INT(0, rc);
	TEST_ASSERT_NOT_NULL(strstr(output, "in use by a daemon"));

	context = ocre_create_context(NULL);
	TEST_ASSERT_NOT_NULL(context);
	container = ocre_context_get_container_by_id(context, "id");
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));
}

/* The runtime engine cannot do these. They must fail, and the container must keep running. */
void test_cli_not_supported_by_the_runtime(void)
{
	static const char *const commands[] = {"container stop id", "container pause id", "stop id", "pause id"};
	char command[256];
	char output[1024];

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " container run -d -n id " SLEEP_IMAGE, output, sizeof(output)));

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		snprintf(command, sizeof(command), OCRE_PATH " %s 2>&1", commands[i]);
		TEST_ASSERT_NOT_EQUAL_INT_MESSAGE(0, run(command, output, sizeof(output)), commands[i]);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(output, "its runtime engine does not support it"), output);

		TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " container ps id", output, sizeof(output)));
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(output, "id\tRUNNING\t" SLEEP_IMAGE "\n"), commands[i]);
	}

	/* The command line already refuses this one, because the container is not paused. But not the library. */

	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " container unpause id 2>&1", output, sizeof(output)));

	struct ocre_container *container = ocre_context_get_container_by_id(context, "id");
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_unpause(container));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " container kill id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " container wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " container rm id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_working_directory_option(void)
{
	char output[1024];

	create("return0.wasm", "id", false, NULL);

	TEST_ASSERT_EQUAL_INT(
		0, run("rm -rf ./other && mkdir ./other && " OCRE_PATH " -w ./other ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\n", output);

	TEST_ASSERT_EQUAL_INT(0, run("cp " WORKDIR "/images/return1.wasm ./other/images && " OCRE_PATH
				     " -w ./other run -n new return1.wasm && " OCRE_PATH " -w ./other wait new",
				     output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("1\n", output);
	TEST_ASSERT_NULL(ocre_context_get_container_by_id(context, "new"));
}

/* Returns the value that was in the shared heap of the working directory, and adds one to it */
static int use_shared_heap(const char *workdir)
{
	char command[512];
	char output[1024];

	snprintf(command, sizeof(command),
		 OCRE_PATH " -w %s run -n heap -k ocre:shared_heap shared_heap.wasm && " OCRE_PATH
			   " -w %s wait heap && " OCRE_PATH " -w %s rm heap",
		 workdir, workdir, workdir);
	TEST_ASSERT_EQUAL_INT(0, run(command, output, sizeof(output)));

	return atoi(output);
}

void test_shared_heap_of_each_working_directory(void)
{
	char output[1024];

	write_image(context, "shared_heap.wasm", shared_heap_wasm, sizeof(shared_heap_wasm));
	TEST_ASSERT_EQUAL_INT(0, run("rm -rf ./other && mkdir ./other && " OCRE_PATH " -w ./other ps && cp " WORKDIR
				     "/images/shared_heap.wasm ./other/images",
				     output, sizeof(output)));

	/* They can have any value at the beginning */

	int first = use_shared_heap(WORKDIR);
	int other = use_shared_heap("./other");

	TEST_ASSERT_EQUAL_INT((first + 1) % 256, use_shared_heap(WORKDIR));
	TEST_ASSERT_EQUAL_INT((other + 1) % 256, use_shared_heap("./other"));

	/* It is the same directory with another name */

	TEST_ASSERT_EQUAL_INT((other + 2) % 256, use_shared_heap("./src/../other/."));

	remove_image(context, "shared_heap.wasm");
}

#define OCRE_CLI OCRE_PATH
#include "../attach.h"

void test_logs(void)
{
	char output[2048];

	/* There is nothing before it starts */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " create -n id print_args.wasm hello", output, sizeof(output)));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " logs id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("", output);

	/* In the foreground, the output goes to both. Only the one of the last run is kept. */

	for (int i = 0; i < 2; i++) {
		char logs[2048];

		TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " start id", output, sizeof(output)));
		char *end = strstr(output, "argv[1]=hello\n");
		TEST_ASSERT_NOT_NULL(end);

		/* The command also prints the ID */

		end[strlen("argv[1]=hello\n")] = '\0';

		TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " logs id", logs, sizeof(logs)));
		TEST_ASSERT_EQUAL_STRING(output, logs);
	}

	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " logs unknown 2>&1", output, sizeof(output)));
	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " logs 2>&1", output, sizeof(output)));
}

void test_logs_streams(void)
{
	char output[1024];

	/* This copies the input to the standard error */

	TEST_ASSERT_EQUAL_INT(
		0, run("echo hello | " OCRE_PATH " run -n id cat.wasm -e 2>&1 >/dev/null", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("hello\n", output);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " logs id 2>/dev/null", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("", output);
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " logs id 2>&1 >/dev/null", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("hello\n", output);
}

void test_logs_follow(void)
{
	char output[1024];

	/* Two readers get everything, also what is written after they start, and they stop with the container. It is
	 * removed at the same time.
	 */

	TEST_ASSERT_EQUAL_INT(0, run("(sleep 0.3; echo one; sleep 0.7; echo two) | " OCRE_PATH
				     " run --rm -n id cat.wasm > /dev/null & sleep 0.6; " OCRE_PATH
				     " logs -f id & " OCRE_PATH " logs -f id; wait",
				     output, sizeof(output)));

	TEST_ASSERT_EQUAL_size_t(strlen("one\ntwo\n") * 2, strlen(output));

	char *two = strstr(output, "two\n");
	TEST_ASSERT_NOT_NULL(two);
	TEST_ASSERT_NOT_NULL(strstr(two + 1, "two\n"));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
}

void test_large_output(void)
{
	char output[1024];

	/* Nothing is lost in the foreground, even if it is slow, and more than what the log keeps */

	TEST_ASSERT_EQUAL_INT(0, run("seq 300000 > large.txt; " OCRE_PATH " run -n id cat.wasm < large.txt"
				     " | (sleep 1; cat) | cmp - large.txt && echo same",
				     output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("same\n", output);

	/* The log has the end of it */

	TEST_ASSERT_EQUAL_INT(
		0, run(OCRE_PATH " logs id > logs.txt; tail -c $(stat -c %s logs.txt) large.txt | cmp - logs.txt"
				 " && test $(stat -c %s logs.txt) -gt 500000 && test $(stat -c %s logs.txt) -lt 1048576"
				 " && echo same; rm -f logs.txt large.txt",
		       output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("same\n", output);
}

void test_output_reader_gone(void)
{
	char output[1024];

	/* The container is told that nobody reads its output, so it exits by itself */

	TEST_ASSERT_EQUAL_INT(
		0, run("yes | " TIMEOUT OCRE_PATH " run -n id cat.wasm | head -n 1", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("y\n", output);
	TEST_ASSERT_EQUAL_INT(0, run(TIMEOUT OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("1\n", output);
}

void test_kill_with_endless_output(void)
{
	char output[1024];

	/* The container writes all the time, but this does not prevent the other commands */

	TEST_ASSERT_EQUAL_INT(0,
			      run("(yes | " OCRE_PATH " run -n id cat.wasm > /dev/null) & sleep 1; timeout 5 " OCRE_PATH
				  " kill id > /dev/null; echo $?; timeout 5 " OCRE_PATH " wait id",
				  output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("0\n137\n", output);
}

void test_kill_with_blocked_output(void)
{
	char output[1024];

	/* Nobody reads the output, but the pipe is open, so the container is blocked. */

	TEST_ASSERT_EQUAL_INT(0, run("(yes | " OCRE_PATH " run -n id cat.wasm) | (sleep 1; " OCRE_PATH
				     " kill id > /dev/null; " TIMEOUT OCRE_PATH " wait id)",
				     output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("137\n", output);
}

/* Count the lines with this text in the log of the container */
static int count_in_log(const char *text)
{
	int count = 0;
	static char log[65536];

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " logs id 2>&1", log, sizeof(log)));

	for (const char *s = log; (s = strstr(s, text)); s++) {
		count++;
	}

	return count;
}

static bool wait_for_log(const char *text, int count)
{
	for (int i = 0; i < POLL_COUNT; i++) {
		if (count_in_log(text) >= count) {
			return true;
		}

		usleep(POLL_INTERVAL_US);
	}

	return false;
}

/* Wait until there is no supervisor that can start the container again */
static bool wait_until_given_up(void)
{
	for (int i = 0; i < POLL_COUNT; i++) {
		if (access(WORKDIR "/containers/id/restart", F_OK)) {
			return true;
		}

		usleep(POLL_INTERVAL_US);
	}

	return false;
}

void test_restart_always(void)
{
	int count;
	char output[1024];

	/* The supervisor does not keep the output of the command open */

	TEST_ASSERT_EQUAL_INT(
		0, run(OCRE_PATH " run -d -n id --restart always print_args.wasm marker", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);

	/* The log has the output of all the runs */

	TEST_ASSERT_TRUE(wait_for_log("marker", 4));

	/* It is probably waiting to start again */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " kill id", output, sizeof(output)));
	TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_STOPPED));
	count = count_in_log("marker");
	usleep(2500000);
	TEST_ASSERT_EQUAL_INT(count, count_in_log("marker"));
	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " kill id 2>/dev/null", output, sizeof(output)));

	/* The user can start it again, and the log starts from the beginning */

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " start id", output, sizeof(output)));
	TEST_ASSERT_LESS_THAN_INT(count, count_in_log("marker"));
	TEST_ASSERT_TRUE(wait_for_log("marker", 3));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " kill id", output, sizeof(output)));
	TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_STOPPED));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " rm id", output, sizeof(output)));
}

void test_restart_on_failure(void)
{
	int status;
	const struct ocre_container_args args = {.restart = "on-failure:2"};

	/* It fails three times */

	struct ocre_container *container = create("return1.wasm", "id", true, &args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, access(WORKDIR "/containers/id/restart", F_OK));
	TEST_ASSERT_TRUE(wait_until_given_up());
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(1, OCRE_WEXITSTATUS(status));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container));

	/* This is not a failure */

	container = create("return0.wasm", "id", true, &args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_TRUE(wait_until_given_up());
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));
}

void test_restart_after_crash(void)
{
	const struct ocre_container_args args = {.restart = "on-failure"};

	struct ocre_container *container = create(SLEEP_IMAGE, "id", true, &args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	for (int i = 0; i < 3; i++) {
		pid_t pid = get_process("id");

		TEST_ASSERT_EQUAL_INT(0, kill(pid, SIGKILL));

		/* There are at least 100 ms before it starts again */

		TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_STOPPED));
		TEST_ASSERT_TRUE(wait_for_status("id", OCRE_CONTAINER_STATUS_RUNNING));
		TEST_ASSERT_NOT_EQUAL_INT(pid, get_process("id"));
	}

	/* This is what the user wants, even if it is a failure */

	TEST_ASSERT_EQUAL_INT(0, ocre_container_kill(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, NULL));
	usleep(1000000);
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_STOPPED, ocre_container_get_status(container));
}

void test_restart_removed_while_waiting(void)
{
	const struct ocre_container_args args = {.restart = "always"};

	struct ocre_container *container = create("return0.wasm", "id", true, &args);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	/* It cannot be removed in the moments when it is running */

	bool removed = false;

	for (int i = 0; i < POLL_COUNT && !removed; i++) {
		removed = !ocre_context_remove_container(context, container);
	}

	TEST_ASSERT_TRUE(removed);
	usleep(1000000);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	TEST_ASSERT_NOT_EQUAL_INT(0, access(WORKDIR "/containers/id", F_OK));
}

void test_restart_invalid(void)
{
	static const char *const invalid[] = {
		"-d --restart sometimes",
		"-d --restart on-failure:x",
		"--restart always",
		"-d --rm --restart always",
	};
	char command[256];
	char output[1024];

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		snprintf(command, sizeof(command), OCRE_PATH " create %s return0.wasm 2>/dev/null", invalid[i]);
		TEST_ASSERT_NOT_EQUAL_INT_MESSAGE(0, run(command, output, sizeof(output)), invalid[i]);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " create --rm --restart no return0.wasm", output, sizeof(output)));
}

void test_cli_auto_remove(void)
{
	char output[1024];

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " run --rm print_args.wasm --rm", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "argv[1]=--rm\n"));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " create --rm -n id return1.wasm", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " start id", output, sizeof(output)));

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " run -d --rm -n id " SLEEP_IMAGE, output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("id\n", output);
	TEST_ASSERT_EQUAL_INT(1, ocre_context_get_container_count(context));

	/* If someone is already waiting, it gets the exit code */

	TEST_ASSERT_EQUAL_INT(
		0, run("(sleep 1; " OCRE_PATH " kill id > /dev/null) & " OCRE_PATH " wait id", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("137\n", output);

	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\n", output);

	TEST_ASSERT_NOT_EQUAL_INT(0, run(OCRE_PATH " run --unknown return0.wasm 2>&1", output, sizeof(output)));
	TEST_ASSERT_NOT_NULL(strstr(output, "Invalid option '--unknown'"));
}

void test_auto_remove_exit_code(void)
{
	int status;
	int in[2];
	int out[2];

	/* It fails as soon as there is something to be written, because nobody reads the output */

	TEST_ASSERT_EQUAL_INT(0, pipe2(in, O_CLOEXEC));
	TEST_ASSERT_EQUAL_INT(0, pipe2(out, O_CLOEXEC));
	close(out[0]);

	struct ocre_container *container = ocre_context_create_container(context, "cat.wasm", NULL, "id", true, true,
									 NULL, in[0], out[1], STDERR_FILENO);
	TEST_ASSERT_NOT_NULL(container);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

	pid_t pid = fork();
	if (!pid) {
		usleep(500000);
		_exit(write(in[1], "x", 1) != 1);
	}

	TEST_ASSERT_EQUAL_INT(0, ocre_container_wait(container, &status));
	TEST_ASSERT_TRUE(OCRE_WIFEXITED(status));
	TEST_ASSERT_EQUAL_INT(1, OCRE_WEXITSTATUS(status));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, NULL, 0));

	close(in[0]);
	close(in[1]);
	close(out[1]);
}

void test_auto_remove_short_containers(void)
{
	/* These can exit before anybody notices that they have started */

	for (int i = 0; i < 50; i++) {
		struct ocre_container *container = ocre_context_create_container(context, "return0.wasm", NULL, "id",
										 i % 2, true, NULL, -1, -1, -1);
		TEST_ASSERT_NOT_NULL(container);
		TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));

		TEST_ASSERT_TRUE(wait_until_removed());
	}
}

void test_auto_remove_failures(void)
{
	char output[1024];

	/* Interrupted */

	struct ocre_container *container = create_auto_remove(SLEEP_IMAGE);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, kill(get_supervisor("id"), SIGTERM));
	TEST_ASSERT_TRUE(wait_until_removed());

	/* It does not start */

	TEST_ASSERT_EQUAL_INT(0, link(WORKDIR "/images/return0.wasm", WORKDIR "/images/removed.wasm"));
	container = create_auto_remove("removed.wasm");
	TEST_ASSERT_EQUAL_INT(0, unlink(WORKDIR "/images/removed.wasm"));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_get_container_count(context));

	/* It is already running, so it must not be removed by who fails to start it */

	container = create_auto_remove(SLEEP_IMAGE);
	TEST_ASSERT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_NOT_EQUAL_INT(0, ocre_container_start(container));
	TEST_ASSERT_EQUAL(OCRE_CONTAINER_STATUS_RUNNING, ocre_container_get_status(container));

	/* If its process is killed, it is removed by the next command */

	TEST_ASSERT_EQUAL_INT(0, kill(get_supervisor("id"), SIGKILL));
	TEST_ASSERT_TRUE(wait_until_removed());
	TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " ps", output, sizeof(output)));
	TEST_ASSERT_EQUAL_STRING("ID\tSTATUS\tIMAGE\n", output);
}

static int create_sleep_image(void)
{
	FILE *f = fopen(WORKDIR "/images/" SLEEP_IMAGE, "w");
	if (!f) {
		return -1;
	}

	size_t written = fwrite(sleep_wasm, 1, sizeof(sleep_wasm), f);

	return fclose(f) || written != sizeof(sleep_wasm) ? -1 : 0;
}

/* A container cannot be created while a volume is removed, and the other way around. Otherwise, the volume could be
 * removed just before the container is in the list of the ones that use it.
 */
void test_volume_lock(void)
{
	static const char create_command[] = " create -n id -v test-lock:/data return0.wasm 2>&1";
	static const char remove_command[] = " volume rm test-lock 2>&1";
	char output[1024];
	const char *const commands[] = {create_command, remove_command};
	const int held[] = {LOCK_EX, LOCK_SH};

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		char command[256];

		/* As another process that does the opposite */

		int fd = open(WORKDIR "/containers", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
		TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
		TEST_ASSERT_EQUAL_INT(0, flock(fd, held[i]));

		snprintf(command, sizeof(command), "timeout 1 " OCRE_PATH "%s", commands[i]);
		TEST_ASSERT_EQUAL_INT(124, run(command, output, sizeof(output)));

		close(fd);

		snprintf(command, sizeof(command), TIMEOUT OCRE_PATH "%s", commands[i]);

		if (i == 1) {
			/* The container still uses it */

			TEST_ASSERT_NOT_EQUAL_INT(0, run(command, output, sizeof(output)));
			TEST_ASSERT_NOT_NULL(strstr(output, "is used by a container"));
			TEST_ASSERT_EQUAL_INT(0, run(OCRE_PATH " rm id", output, sizeof(output)));
		}

		TEST_ASSERT_EQUAL_INT_MESSAGE(0, run(command, output, sizeof(output)), output);
	}
}

int main(void)
{
	if (create_sleep_image()) {
		perror("Failed to create the image '" SLEEP_IMAGE "'");
		return 1;
	}

	UNITY_BEGIN();
	RUN_TEST(test_detached_outlives_command);
	RUN_TEST(test_exit_code_is_kept);
	RUN_TEST(test_cli_wait);
	RUN_TEST(test_configuration_is_kept);
	RUN_TEST(test_rootfs_is_kept);
	RUN_TEST(test_detached_output_goes_to_the_log);
	RUN_TEST(test_foreground_uses_the_standard_streams);
	RUN_TEST(test_containers_are_listed_by_age);
	RUN_TEST(test_container_replaced_by_another_process);
	RUN_TEST(test_long_names);
	RUN_TEST(test_long_working_directory);
#ifndef OCRE_TEST_SANITIZER
	RUN_TEST(test_memory_of_the_process);
#endif
	RUN_TEST(test_process_crashed);
	RUN_TEST(test_process_hangs);
	RUN_TEST(test_supervisor_killed);
	RUN_TEST(test_supervisor_killed_while_waiting);
	RUN_TEST(test_command_killed_while_starting);
	RUN_TEST(test_start_fails);
	RUN_TEST(test_invalid_configuration);
	RUN_TEST(test_invalid_names);
	RUN_TEST(test_directory_that_is_not_a_container);
	RUN_TEST(test_ocre_api_is_refused);
	RUN_TEST(test_interrupt_foreground);
	RUN_TEST(test_kill_foreground_command);
	RUN_TEST(test_foreground_ignores_hang_up);
	RUN_TEST(test_detached_survives_interrupt);
	RUN_TEST(test_terminate_supervisor);
	RUN_TEST(test_control_socket);
	RUN_TEST(test_silent_and_invalid_clients);
	RUN_TEST(test_concurrent_create);
	RUN_TEST(test_concurrent_first_use);
	RUN_TEST(test_concurrent_start_and_remove);
	RUN_TEST(test_daemon_in_the_same_directory);
	RUN_TEST(test_cli_not_supported_by_the_runtime);
	RUN_TEST(test_working_directory_option);
	RUN_TEST(test_shared_heap_of_each_working_directory);
	RUN_ATTACH_TESTS();
	RUN_TEST(test_logs);
	RUN_TEST(test_logs_streams);
	RUN_TEST(test_logs_follow);
	RUN_TEST(test_large_output);
	RUN_TEST(test_output_reader_gone);
	RUN_TEST(test_kill_with_endless_output);
	RUN_TEST(test_kill_with_blocked_output);
	RUN_TEST(test_restart_always);
	RUN_TEST(test_restart_on_failure);
	RUN_TEST(test_restart_after_crash);
	RUN_TEST(test_restart_removed_while_waiting);
	RUN_TEST(test_restart_invalid);
	RUN_TEST(test_cli_auto_remove);
	RUN_TEST(test_auto_remove_exit_code);
	RUN_TEST(test_auto_remove_short_containers);
	RUN_TEST(test_auto_remove_failures);
	RUN_TEST(test_volume_lock);
	return UNITY_END();
}
