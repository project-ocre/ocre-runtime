/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <ocre/ocre.h>

#include "../command.h"

static int usage(const struct ocre_shell_session *session)
{
	ocre_shell_message(session, "Usage: %s image rm <IMAGE>\n", session->name);
	ocre_shell_message(session, "\nRemoves an image from local storage.\n");
	return -1;
}

/* cppcheck-suppress constParameterPointer */
int ocre_shell_cmd_image_rm(const struct ocre_shell_session *session, int argc, char **argv)
{
	int ret = 0;

	if (argc == 2) {
		/* Check if the provided image ID is valid */

		if (argv[1] && !ocre_is_valid_name(argv[1])) {
			ocre_shell_message(session,
					   "Invalid characters in image ID '%s'. Valid are [a-z0-9_-.] (lowercase "
					   "alphanumeric) and cannot start with '.'\n",
					   argv[1]);
			return -1;
		}

		ret = ocre_context_remove_image(session->context, argv[1]);
		if (ret > 0) {
			ocre_shell_message(session, "Image '%s' is used by a container. Remove the container first.\n",
					   argv[1]);
			ret = -1;
		} else if (ret) {
			ocre_shell_message(session, "Failed to remove image '%s'\n", argv[1]);
		}
	} else {
		ocre_shell_message(session, "'%s image rm' requires exactly one argument\n\n", session->name);
		return usage(session);
	}

	return ret;
}
