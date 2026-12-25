/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "../command.h"

/* Wait until a container that was killed has ended. Returns non-zero, with a message for the user, if it does not end
 * and the user does not want to wait anymore, or cannot tell it.
 */
int ocre_shell_wait_until_killed(const struct ocre_shell_session *session, struct ocre_container *container);

int ocre_shell_cmd_container_stop(const struct ocre_shell_session *session, int argc, char **argv);
