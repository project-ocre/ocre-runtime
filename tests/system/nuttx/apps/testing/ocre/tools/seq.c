/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* seq LAST: write the numbers from 1, one in each line. The shell of NuttX does not have this command, and test_cli.py
 * needs it.
 */

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char *argv[])
{
	const long last = argc == 2 ? strtol(argv[1], NULL, 10) : 0;

	for (long i = 1; i <= last; i++) {
		printf("%ld\n", i);
	}

	return last && !fflush(stdout) ? 0 : 1;
}
