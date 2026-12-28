/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Which daemons the client trusts, as defined in <ocre/platform/peer.h>. Each user has its own process here. */

#define _GNU_SOURCE

#include <grp.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ipc/transport.h>
#include <ocre/platform/local.h>
#include <ocre/platform/local_address.h>

#define DIRECTORY  "/tmp/ocre-test-system"
#define OTHER_PATH DIRECTORY "/other.sock"

#define ROOT	   0
#define SYSTEM	   65001 /* The user of the daemon, and its group */
#define USER	   65002
#define FALSE_USER 65003

/* How the client ends */
enum {
	SERVED,
	REFUSED,
	NOT_IN_GROUP, /* With a message that tells how to join it */
	ONLY_FOR_ROOT,
	UNEXPECTED,
};

void setUp(void)
{
	if (geteuid() != 0) {
		TEST_IGNORE_MESSAGE("Only root can use more than one user");
	}
}

void tearDown(void)
{
	unlink(OCRE_IPC_DEFAULT_SOCKET_PATH);
	unlink(OTHER_PATH);
	rmdir(DIRECTORY);
}

/* The system and the other processes only see the user, but the process can be root again at its end */
static void become(uid_t user, bool in_group)
{
	const gid_t group = SYSTEM;

	if (setgroups(in_group ? 1 : 0, &group) || setresgid(user, user, ROOT) || setresuid(user, user, ROOT)) {
		_exit(UNEXPECTED);
	}

	prctl(PR_SET_PDEATHSIG, SIGKILL);
}

/* Answers one request. Returns the process, when it is ready. It exits with 0 if it did not get anything. */
static pid_t start_daemon(const char *path, uid_t user)
{
	int ready[2];
	char byte;

	TEST_ASSERT_EQUAL_INT(0, pipe(ready));

	pid_t pid = fork();
	if (!pid) {
		static const char answer[] = "ocre 1 ok\nversion=7\n\n";
		struct sockaddr_un address;
		char buffer[64];

		become(user, true);
		umask(0);

		int s = socket(AF_UNIX, SOCK_STREAM, 0);

		if (ocre_platform_local_address(path, &address) ||
		    bind(s, (struct sockaddr *)&address, sizeof(address)) || listen(s, 1) ||
		    write(ready[1], "", 1) != 1) {
			_exit(UNEXPECTED);
		}

		int client = accept(s, NULL, NULL);
		if (recv(client, buffer, sizeof(buffer), 0) <= 0) {
			_exit(0);
		}

		ocre_platform_local_send(client, answer, sizeof(answer) - 1, NULL, 0);
		_exit(1);
	}

	close(ready[1]);
	TEST_ASSERT_EQUAL_INT(1, read(ready[0], &byte, 1));
	close(ready[0]);

	return pid;
}

/* Only exists in the build for the coverage report */
extern int __llvm_profile_write_file(void) __attribute__((weak));

/* Not exit(), because the leak check cannot look into a process of another user. So the coverage is written here, and
 * only root can create the file.
 */
static void end_client(int result)
{
	if (__llvm_profile_write_file && (seteuid(ROOT) || __llvm_profile_write_file())) {
		result = UNEXPECTED;
	}

	_exit(result);
}

static int run_client(const char *path, uid_t user, bool in_group)
{
	int status;

	fflush(stdout);

	pid_t pid = fork();
	if (!pid) {
		const struct ocre_ipc_message request = {.request = OCRE_IPC_INFO};
		struct ocre_ipc_message answer;

		become(user, in_group);
		struct ocre_error error = {0};
		int rc = ocre_ipc_call(path, &request, NULL, NULL, &answer, &error);

		if (!rc) {
			const char *version = ocre_ipc_get(&answer, "version");

			end_client(version && !strcmp(version, "7") ? SERVED : UNEXPECTED);
		}

		if (strstr(error.text, "belongs to another user")) {
			end_client(REFUSED);
		}

		if (strstr(error.text, "run 'sudo usermod -aG daemon \"$USER\"' and log in again")) {
			end_client(NOT_IN_GROUP);
		}

		end_client(strstr(error.text, ": Permission denied. Only the user 'root' can use it") ? ONLY_FOR_ROOT
												      : UNEXPECTED);
	}

	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));

	return WIFEXITED(status) ? WEXITSTATUS(status) : UNEXPECTED;
}

static void check(int expected, const char *path, mode_t directory_mode, uid_t daemon, uid_t client)
{
	int status;

	TEST_ASSERT_EQUAL_INT(0, mkdir(DIRECTORY, 0700));
	TEST_ASSERT_EQUAL_INT(0, chown(DIRECTORY, SYSTEM, SYSTEM));
	TEST_ASSERT_EQUAL_INT(0, chmod(DIRECTORY, directory_mode));

	pid_t pid = start_daemon(path, daemon);

	TEST_ASSERT_EQUAL_INT(expected, run_client(path, client, true));
	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));

	/* Who is not trusted does not even get the request */

	TEST_ASSERT_EQUAL_INT(expected == SERVED ? 1 : 0, WEXITSTATUS(status));

	tearDown();
}

static void test_system_daemon(void)
{
	check(SERVED, OCRE_IPC_DEFAULT_SOCKET_PATH, 0750, SYSTEM, USER);
	check(SERVED, OCRE_IPC_DEFAULT_SOCKET_PATH, 0750, SYSTEM, ROOT);
}

static void test_own_and_root_daemon(void)
{
	check(SERVED, OTHER_PATH, 0770, USER, USER);
	check(SERVED, OTHER_PATH, 0770, ROOT, USER);
}

static void test_false_daemon(void)
{
	/* The user of the system daemon is only trusted at the path of the system */

	check(REFUSED, OTHER_PATH, 0750, SYSTEM, USER);
	check(REFUSED, OTHER_PATH, 0750, SYSTEM, ROOT);

	/* Somebody else is never trusted, even if there was a way to create the socket */

	check(REFUSED, OCRE_IPC_DEFAULT_SOCKET_PATH, 0770, FALSE_USER, USER);
	check(REFUSED, OCRE_IPC_DEFAULT_SOCKET_PATH, 0770, FALSE_USER, ROOT);

	/* As in /tmp. Then to own the directory means nothing. */

	check(REFUSED, OCRE_IPC_DEFAULT_SOCKET_PATH, 01777, SYSTEM, USER);
}

static void test_not_in_the_group(void)
{
	const struct group *group = getgrnam("daemon");

	TEST_ASSERT_NOT_NULL(group);

	/* The directory hides the socket */

	TEST_ASSERT_EQUAL_INT(0, mkdir(DIRECTORY, 0750));
	TEST_ASSERT_EQUAL_INT(0, chown(DIRECTORY, 0, group->gr_gid));
	TEST_ASSERT_EQUAL_INT(NOT_IN_GROUP, run_client(OCRE_IPC_DEFAULT_SOCKET_PATH, USER, false));

	/* Never tell somebody to join the group of root */

	TEST_ASSERT_EQUAL_INT(0, chown(DIRECTORY, 0, 0));
	TEST_ASSERT_EQUAL_INT(ONLY_FOR_ROOT, run_client(OCRE_IPC_DEFAULT_SOCKET_PATH, USER, false));
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_system_daemon);
	RUN_TEST(test_own_and_root_daemon);
	RUN_TEST(test_false_daemon);
	RUN_TEST(test_not_in_the_group);
	return UNITY_END();
}
