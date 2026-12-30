/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <pwd.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "user_directory.h"

/* In $XDG_DATA_HOME, and in $HOME */
#define DATA_NAME "/ocre"
#define HOME_NAME "/.local/share/ocre"

#ifndef UID_MAP_FILE
#define UID_MAP_FILE "/proc/self/uid_map"
#endif

/* In a user namespace, as the one of "podman unshare", root is only a user who has this name there. The files of the
 * real root, such as / and /home, then belong to a user who does not exist. Outside of a namespace, this is an ordinary
 * one.
 */
static bool is_real_root(uid_t uid)
{
	static const char *const files[] = {UID_MAP_FILE, "/proc/sys/kernel/overflowuid"};
	unsigned long numbers[2][3] = {{0}, {65534}};

	for (int i = 0; i < 2; i++) {
		FILE *file = fopen(files[i], "re");

		if (file) {
			/* The first user in the namespace, who this is outside, and how many follow */

			(void)fscanf(file, "%lu %lu %lu", &numbers[i][0], &numbers[i][1], &numbers[i][2]);
			fclose(file);
		}
	}

	/* Without a map, or if it has all the users, there is no namespace */

	return numbers[0][2] && numbers[0][2] != UINT32_MAX && uid == numbers[1][0];
}

/* Check if our directory in one from the environment is really for this user. If it does not exist, the first of its
 * parents that does is what counts. Root can write everywhere, so for root, all of them must belong to root. Otherwise,
 * root would use the settings of somebody else. In a namespace, what is above can also belong to the real root.
 */
static bool is_ours(const char *parent, const char *name)
{
	char *path;
	bool ret = false;
	bool found = false;
	struct stat st;

	if (!parent || parent[0] != '/' || asprintf(&path, "%s%s", parent, name) < 0) {
		return false;
	}

	for (bool last = false; !last;) {
		last = path[1] == '\0';

		if (!stat(path, &st)) {
			const bool good = geteuid() == 0 ? st.st_uid == 0 || (found && is_real_root(st.st_uid))
							 : found || !access(path, W_OK | X_OK);

			ret = found ? ret && good : good;
			found = true;
		}

		if (!last) {
			char *slash = strrchr(path, '/');
			slash[slash == path ? 1 : 0] = '\0';
		}
	}

	free(path);

	return ret;
}

static char *choose(void)
{
	char *path;
	const char *data = getenv("XDG_DATA_HOME");
	const char *home = getenv("HOME");

	if (is_ours(data, DATA_NAME)) {
		return asprintf(&path, "%s" DATA_NAME, data) < 0 ? NULL : path;
	}

	/* This one must already be there. Otherwise root would create the home of somebody else. */

	if (!home || access(home, F_OK) || !is_ours(home, HOME_NAME)) {
		/* cppcheck-suppress getpwuidCalled ; there are no other threads */
		const struct passwd *user = getpwuid(geteuid());

		home = user ? user->pw_dir : NULL;
	}

	if (!home || home[0] != '/') {
		fprintf(stderr, "This user has no home directory\n");
		return NULL;
	}

	return asprintf(&path, "%s" HOME_NAME, home) < 0 ? NULL : path;
}

static int create_with_parents(char *path)
{
	for (char *end = strchr(path + 1, '/');; end = strchr(end + 1, '/')) {
		if (end) {
			*end = '\0';
		}

		if (mkdir(path, 0700) && errno != EEXIST) {
			fprintf(stderr, "Failed to create directory '%s': %s\n", path, strerror(errno));
			return -1;
		}

		if (!end) {
			return 0;
		}

		*end = '/';
	}
}

char *ocre_user_directory_create(void)
{
	char *path = choose();

	if (path && !create_with_parents(path)) {
		return path;
	}

	fprintf(stderr, "Use the option '-w' to choose another working directory\n");
	free(path);

	return NULL;
}
