/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <grp.h>
#include <pwd.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <ocre/platform/access.h>
#include <ocre/platform/peer.h>

/* Get the information about the directory of a file */
static int stat_directory(const char *path, struct stat *st)
{
	char *directory = strdup(path);
	char *slash = directory ? strrchr(directory, '/') : NULL;

	if (slash) {
		slash[slash == directory ? 1 : 0] = '\0';
	}

	int rc = directory ? stat(slash ? directory : ".", st) : -1;

	free(directory);

	return rc;
}

/* The daemon of the system has its own user. Its socket is /run/ocre/ocre.sock. Only root can create a directory in
 * /run, so root has decided who owns this one, and nobody else can create files in it.
 */
static bool is_owner_of_directory(const char *path, uid_t user)
{
	struct stat st;

	return path && !stat_directory(path, &st) && st.st_uid == user && !(st.st_mode & S_IWOTH);
}

int ocre_platform_check_peer(int socket, const char *system_path, struct ocre_error *error)
{
	struct ucred peer;
	socklen_t len = sizeof(peer);

	if (getsockopt(socket, SOL_SOCKET, SO_PEERCRED, &peer, &len)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "Failed to get the user of the control socket: %s",
			       strerror(errno));
		return -1;
	}

	if (peer.uid != 0 && peer.uid != geteuid() && !is_owner_of_directory(system_path, peer.uid)) {
		ocre_error_set(error, OCRE_ERROR_FAILED, "The control socket belongs to another user (%ld)",
			       (long)peer.uid);
		return -1;
	}

	return 0;
}

char *ocre_platform_explain_access(const char *path)
{
	int len = -1;
	char *text = NULL;
	struct stat st;
	mode_t group_bit = S_IWGRP;
	char buffer[4096];
	struct group group_entry;
	struct group *group = NULL;
	struct passwd user_entry;
	struct passwd *user = NULL;

	/* Without access to its directory, only the directory is known */

	if (stat(path, &st)) {
		group_bit = S_IXGRP;

		if (stat_directory(path, &st)) {
			return NULL;
		}
	}

	if ((st.st_mode & group_bit) && st.st_gid != 0 &&
	    !getgrgid_r(st.st_gid, &group_entry, buffer, sizeof(buffer), &group) && group) {
		len = asprintf(&text,
			       "Only the members of the group '%s' can use it. To join it, run 'sudo usermod -aG %s "
			       "\"$USER\"' and log in again",
			       group->gr_name, group->gr_name);
	} else if (!getpwuid_r(st.st_uid, &user_entry, buffer, sizeof(buffer), &user) && user) {
		len = asprintf(&text, "Only the user '%s' can use it", user->pw_name);
	}

	return len < 0 ? NULL : text;
}

bool ocre_platform_is_private(int fd)
{
	struct stat st;

	return !fstat(fd, &st) && (st.st_uid == geteuid() || st.st_uid == 0) && !(st.st_mode & (S_IRWXG | S_IRWXO));
}
