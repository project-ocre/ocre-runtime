/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* yes: write "y" until nobody reads it. The shell of NuttX does not have this command, and test_cli.py needs it. */

#include <unistd.h>

int main(void)
{
	while (write(STDOUT_FILENO, "y\n", 2) == 2) {
	}

	return 0;
}
