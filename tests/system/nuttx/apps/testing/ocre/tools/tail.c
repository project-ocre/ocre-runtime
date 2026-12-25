/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* tail -c SIZE FILE: write the last bytes of a file. The shell of NuttX does not have this command, and test_cli.py
 * needs it.
 */

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int main(int argc, char *argv[])
{
	char buffer[128];
	ssize_t len = -1;

	int fd = argc == 4 && !strcmp(argv[1], "-c") ? open(argv[3], O_RDONLY) : -1;
	if (fd < 0) {
		return 1;
	}

	if (lseek(fd, -strtol(argv[2], NULL, 10), SEEK_END) >= 0) {
		while ((len = read(fd, buffer, sizeof(buffer))) > 0 && write(STDOUT_FILENO, buffer, len) == len) {
		}
	}

	close(fd);

	return len ? 1 : 0;
}
