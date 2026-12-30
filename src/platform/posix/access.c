/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <stdio.h>
#include <unistd.h>

#include <ocre/platform/access.h>

bool ocre_platform_may_read_directory(const char *path, char *user, size_t size)
{
	char buffer[1024];
	struct passwd entry;
	struct passwd *found = NULL;

	/* Not access(): it does not know the capabilities of a process, such as CAP_DAC_READ_SEARCH of a service */

	if (!faccessat(AT_FDCWD, path, R_OK | X_OK, AT_EACCESS) || errno != EACCES) {
		return true;
	}

	if (!getpwuid_r(geteuid(), &entry, buffer, sizeof(buffer), &found) && found) {
		snprintf(user, size, "%s", entry.pw_name);
	} else {
		snprintf(user, size, "%ld", (long)geteuid());
	}

	return false;
}
