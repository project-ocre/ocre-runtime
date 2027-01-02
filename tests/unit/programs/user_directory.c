/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The default working directory of daemonless in the packages, as described in docs/using/Packages.md */

#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <unity.h>

#include "capture.h"
#include "files.h"
#include "../../../src/programs/daemonless/user_directory.h"

#define OTHER_USER 65001

/* The home directory in the password database. NULL if the user is not there. */
static const char *database_home;

struct passwd *__wrap_getpwuid(uid_t uid)
{
	static struct passwd entry;

	entry.pw_uid = uid;
	entry.pw_dir = (char *)database_home;

	return database_home ? &entry : NULL;
}

static char *result;

/* Instead of the one in /proc. Check CMakeLists.txt. */
static void write_map(const char *text)
{
	FILE *file = fopen(UID_MAP_FILE, "w");

	TEST_ASSERT_NOT_NULL(file);
	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fputs(text, file));
	TEST_ASSERT_EQUAL_INT(0, fclose(file));
}

void setUp(void)
{
	tmp_dir_create();
	TEST_ASSERT_EQUAL_INT(0, chmod(tmp_dir, 0755));
	unsetenv("HOME");
	unsetenv("XDG_DATA_HOME");
	database_home = NULL;
	result = NULL;

	/* The one of these tests can be another one, for example in a container of Podman without root */

	char map[256] = "";
	FILE *file = fopen("/proc/self/uid_map", "r");

	TEST_ASSERT_NOT_NULL(file);
	map[fread(map, 1, sizeof(map) - 1, file)] = '\0';
	fclose(file);
	write_map(map);
}

void tearDown(void)
{
	free(result);
	tmp_dir_remove();
}

static void assert_created(const char *name)
{
	capture_start();
	result = ocre_user_directory_create();
	capture_stop();

	TEST_ASSERT_NOT_NULL_MESSAGE(result, captured_stderr);
	TEST_ASSERT_EQUAL_STRING(tmp_path(name), result);
	TEST_ASSERT_EQUAL_STRING("", captured_stderr);
	TEST_ASSERT_TRUE(tmp_exists(name));
	free(result);
	result = NULL;
}

static void assert_mode(mode_t mode, const char *name)
{
	struct stat st;

	TEST_ASSERT_EQUAL_INT(0, stat(tmp_path(name), &st));
	TEST_ASSERT_EQUAL_HEX32(mode, st.st_mode & 0777);
}

static void test_home(void)
{
	tmp_mkdir("home");
	TEST_ASSERT_EQUAL_INT(0, chmod(tmp_path("home"), 0755));
	setenv("HOME", tmp_path("home"), 1);
	assert_created("home/.local/share/ocre");

	/* Only for this user, but nothing changes in what was already there */

	assert_mode(0755, "home");
	assert_mode(0700, "home/.local");
	assert_mode(0700, "home/.local/share");
	assert_mode(0700, "home/.local/share/ocre");

	TEST_ASSERT_EQUAL_INT(0, chmod(tmp_path("home/.local/share"), 0755));
	assert_created("home/.local/share/ocre");
	assert_mode(0755, "home/.local/share");
}

static void test_data_home(void)
{
	tmp_mkdir("home");
	setenv("HOME", tmp_path("home"), 1);
	setenv("XDG_DATA_HOME", tmp_path("a/b"), 1);
	assert_created("a/b/ocre");
	assert_mode(0700, "a");
	TEST_ASSERT_FALSE(tmp_exists("home/.local"));

	/* The specification says to ignore a relative path */

	setenv("XDG_DATA_HOME", "a/c", 1);
	assert_created("home/.local/share/ocre");
	setenv("XDG_DATA_HOME", "", 1);
	assert_created("home/.local/share/ocre");
}

static void test_password_database(void)
{
	char home[256];

	snprintf(home, sizeof(home), "%s", tmp_path("database"));
	tmp_mkdir("database");
	database_home = home;
	assert_created("database/.local/share/ocre");
	setenv("HOME", "", 1);
	assert_created("database/.local/share/ocre");
}

/* As sudo can do it */
static void test_root_with_the_environment_of_another_user(void)
{
	char home[256];

	if (geteuid() != 0) {
		TEST_IGNORE_MESSAGE("This is only for root");
	}

	snprintf(home, sizeof(home), "%s", tmp_path("root"));
	tmp_mkdir("root");
	tmp_mkdir("user");
	TEST_ASSERT_EQUAL_INT(0, chown(tmp_path("user"), OTHER_USER, OTHER_USER));
	database_home = home;

	setenv("HOME", tmp_path("user"), 1);
	assert_created("root/.local/share/ocre");

	/* Also if this directory does not exist yet */

	setenv("XDG_DATA_HOME", tmp_path("user/data"), 1);
	assert_created("root/.local/share/ocre");

	unsetenv("XDG_DATA_HOME");
	TEST_ASSERT_EQUAL_INT(0, rmdir(tmp_path("user")));

	/* The home belongs to root, as for a user of SFTP, but what is in it does not */

	tmp_mkdir("user");
	tmp_mkdir("user/.local");
	TEST_ASSERT_EQUAL_INT(0, chown(tmp_path("user/.local"), OTHER_USER, OTHER_USER));
	assert_created("root/.local/share/ocre");
	tmp_mkdir("user/.local/share");
	tmp_mkdir("user/.local/share/ocre");
	assert_created("root/.local/share/ocre");
	TEST_ASSERT_EQUAL_INT(0, chown(tmp_path("user/.local"), 0, 0));
	TEST_ASSERT_EQUAL_INT(0, chown(tmp_path("user/.local/share/ocre"), OTHER_USER, OTHER_USER));
	assert_created("root/.local/share/ocre");
	TEST_ASSERT_EQUAL_INT(0, rmdir(tmp_path("user/.local/share/ocre")));
	TEST_ASSERT_EQUAL_INT(0, rmdir(tmp_path("user/.local/share")));
	TEST_ASSERT_EQUAL_INT(0, rmdir(tmp_path("user/.local")));
	TEST_ASSERT_EQUAL_INT(0, rmdir(tmp_path("user")));

	/* The home of somebody who is not there anymore */

	assert_created("root/.local/share/ocre");
	TEST_ASSERT_FALSE(tmp_exists("user"));
}

/* The number that the kernel shows for a user who is not in the namespace */
static uid_t get_unknown_user(void)
{
	unsigned int number = 0;
	FILE *f = fopen("/proc/sys/kernel/overflowuid", "r");

	TEST_ASSERT_NOT_NULL(f);
	TEST_ASSERT_EQUAL_INT(1, fscanf(f, "%u", &number));
	fclose(f);

	return number;
}

/* The user is root in "podman unshare", but the directories above the home belong to the real root, who has no name
 * there */
static void test_root_of_a_namespace(void)
{
	char home[256];

	if (geteuid() != 0) {
		TEST_IGNORE_MESSAGE("This is only for root");
	}

	snprintf(home, sizeof(home), "%s", tmp_path("root"));
	tmp_mkdir("root");
	tmp_mkdir("home");
	tmp_mkdir("home/user");
	TEST_ASSERT_EQUAL_INT(0, chown(tmp_path("home"), get_unknown_user(), 65534));
	database_home = home;
	setenv("HOME", tmp_path("home/user"), 1);

	/* This number can also be an ordinary user, who could replace the directory */

	write_map("         0          0 4294967295\n");
	assert_created("root/.local/share/ocre");
	write_map("         0       1000          1\n         1     100000      65536\n");
	assert_created("home/user/.local/share/ocre");

	/* The home of another user is still not ours, and neither is one of the real root */

	TEST_ASSERT_EQUAL_INT(0, chown(tmp_path("home"), OTHER_USER, OTHER_USER));
	assert_created("root/.local/share/ocre");
	TEST_ASSERT_EQUAL_INT(0, chown(tmp_path("home"), get_unknown_user(), 65534));
	setenv("XDG_DATA_HOME", tmp_path("home"), 1);
	assert_created("home/user/.local/share/ocre");
}

/* As with "su -p" to a user who is not root */
static void test_user_with_the_environment_of_root(void)
{
	int status;
	char home[256];

	if (geteuid() != 0) {
		TEST_IGNORE_MESSAGE("Only root can use more than one user");
	}

	snprintf(home, sizeof(home), "%s", tmp_path("user"));
	tmp_mkdir("root");
	tmp_mkdir("user");
	TEST_ASSERT_EQUAL_INT(0, chown(tmp_path("user"), OTHER_USER, OTHER_USER));
	database_home = home;
	setenv("HOME", tmp_path("root"), 1);

	pid_t pid = fork();
	if (!pid) {
		if (setgid(OTHER_USER) || setuid(OTHER_USER)) {
			_exit(2);
		}

		const char *path = ocre_user_directory_create();
		_exit(path && !strcmp(path, tmp_path("user/.local/share/ocre")) ? 0 : 1);
	}

	TEST_ASSERT_EQUAL_INT(pid, waitpid(pid, &status, 0));
	TEST_ASSERT_EQUAL_INT(0, status);
}

static void assert_fails(const char *message)
{
	capture_start();
	result = ocre_user_directory_create();
	capture_stop();

	TEST_ASSERT_NULL(result);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(captured_stderr, message), captured_stderr);
	TEST_ASSERT_NOT_NULL(strstr(captured_stderr, "'-w'"));
}

static void test_no_home(void)
{
	/* The user is not in the database, or has no directory there */

	assert_fails("no home directory");
	database_home = "";
	assert_fails("no home directory");

	/* There is something else with this name */

	tmp_write("file", "", 0);
	setenv("HOME", tmp_path("file"), 1);
	assert_fails("Failed to create directory");
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_home);
	RUN_TEST(test_data_home);
	RUN_TEST(test_password_database);
	RUN_TEST(test_root_with_the_environment_of_another_user);
	RUN_TEST(test_root_of_a_namespace);
	RUN_TEST(test_user_with_the_environment_of_root);
	RUN_TEST(test_no_home);
	return UNITY_END();
}
