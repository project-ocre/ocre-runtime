/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* head -n COUNT: write the first lines of the input, and exit. The shell of NuttX does not have this command, and
 * test_cli.py needs it.
 */

#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
	char c;

	if (argc != 3 || strcmp(argv[1], "-n")) {
		return 1;
	}

	for (long count = strtol(argv[2], NULL, 10); count > 0;) {
		if (read(STDIN_FILENO, &c, 1) != 1) {
			break;
		}

		if (write(STDOUT_FILENO, &c, 1) != 1) {
			return 1;
		}

		count -= c == '\n';
	}

	return 0;
}
