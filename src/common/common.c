/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stddef.h>
#include <string.h>

#include <ocre/common.h>

#include "version.h"
#include "build_info.h"
#include "commit_id.h"

/* Constant build information */

const struct ocre_config ocre_build_configuration = {
	.build_info = OCRE_BUILD_HOST_INFO,
	.version = OCRE_VERSION_STRING,
	.commit_id = GIT_COMMIT_ID,
	.build_date = OCRE_BUILD_DATE,
};

static int is_valid_name(const char *id, size_t len)
{
	/* Cannot be empty or start with a dot '.'. A name that starts with a hyphen '-' would be taken for an option
	 * by the commands.
	 */

	if (len == 0 || id[0] == '.' || id[0] == '-') {
		return 0;
	}

	/* Can only contain lowercase letters, digits, dots, underscores, and hyphens. The functions of <ctype.h> depend
	 * on the locale, and are not defined for a char above 127.
	 */

	for (size_t i = 0; i < len; i++) {
		const char c = id[i];

		if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-') {
			continue;
		}

		return 0;
	}

	return 1;
}

int ocre_is_valid_name(const char *id)
{
	/* Cannot be NULL */

	return id && is_valid_name(id, strlen(id));
}

const char *ocre_check_mount(const char *mount)
{
	const char *colon = strchr(mount, ':');
	if (!colon) {
		return "must be <source>:<destination>[:ro]";
	}

	if (mount[0] != '/' && !is_valid_name(mount, colon - mount)) {
		return "source must be absolute path or the name of a volume";
	}

	if (colon[1] != '/') {
		return "destination must be absolute path";
	}

	/* We do not like anything to be mounted at '/'. We handle it with the 'filesystem' capability. */

	if (colon[2] == '\0' || colon[2] == ':') {
		return "destination must not be '/'";
	}

	const char *option = strchr(colon + 1, ':');
	if (option && strcmp(option, ":ro")) {
		return "the only option is 'ro'";
	}

	return NULL;
}

const char *ocre_check_device(const char *device)
{
	const char *c = device;

	/* A '\' takes away the meaning of the next character */

	while (*c && *c != '=') {
		c += c[0] == '\\' && c[1] ? 2 : 1;
	}

	if (!c[0] || !c[1] || c[1] == ',') {
		return "must be PATH=DRIVER[,OPTION[=VALUE]]...";
	}

	if (device[0] != '/') {
		return "path must be absolute";
	}

	return NULL;
}
