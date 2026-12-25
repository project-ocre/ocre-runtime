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
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "user_directory.h"

/* Check if a directory from the environment is really for this user. If it does not exist, the first of its parents
 * that does is what counts. Root can write everywhere, so the directory must also belong to root.
 */
static bool is_ours(const char *path)
{
	struct stat st = {0};

	if (!path || path[0] != '/') {
		return false;
	}

	char *existing = strdup(path);
	if (!existing) {
		return false;
	}

	while (stat(existing, &st) && existing[1] != '\0') {
		char *slash = strrchr(existing, '/');
		slash[slash == existing ? 1 : 0] = '\0';
	}

	const bool ret = geteuid() == 0 ? st.st_uid == 0 : !access(existing, W_OK | X_OK);

	free(existing);

	return ret;
}

static char *choose(void)
{
	char *path;
	const char *data = getenv("XDG_DATA_HOME");
	const char *home = getenv("HOME");

	if (is_ours(data)) {
		return asprintf(&path, "%s/ocre", data) < 0 ? NULL : path;
	}

	/* This one must already be there. Otherwise root would create the home of somebody else. */

	if (!home || access(home, F_OK) || !is_ours(home)) {
		/* cppcheck-suppress getpwuidCalled ; there are no other threads */
		const struct passwd *user = getpwuid(geteuid());

		home = user ? user->pw_dir : NULL;
	}

	if (!home || home[0] != '/') {
		fprintf(stderr, "This user has no home directory\n");
		return NULL;
	}

	return asprintf(&path, "%s/.local/share/ocre", home) < 0 ? NULL : path;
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
