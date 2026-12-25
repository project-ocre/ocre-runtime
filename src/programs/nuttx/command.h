/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_NUTTX_COMMAND_H
#define OCRE_NUTTX_COMMAND_H

#include <stdint.h>

/*
 * What the ocre command and ocred send to each other, on a local socket
 *
 * The threads and the file descriptors of NuttX belong to a program, and the ones of the containers have to exist for
 * longer than a command. So ocred has the Ocre Library and the command line, and the ocre command only sends its
 * arguments there. Both programs are always in the same firmware, so there are no versions.
 *
 * 1. ocre sends a struct command_header, with its standard streams, and then the arguments. Each one ends with a zero.
 * 2. If the user types Ctrl-C, ocre sends the byte COMMAND_INTERRUPT. If it closes the connection, the user is gone.
 * 3. ocred sends the exit status of the command, as an int32_t. Before that, it has written all the output.
 */

struct command_header {
	uint32_t size; /**< Of all the arguments, in bytes */
};

/** Larger than any command that can be typed */
#define COMMAND_MAX_SIZE	   4096

#define COMMAND_INTERRUPT	   '\x03'

#define COMMAND_FD_COUNT	   3

/** Results that the command line does not have */
#define COMMAND_RESULT_INTERRUPTED 130	/**< As in the POSIX shell */
#define COMMAND_RESULT_BUSY	   (-2) /**< The command did not run */

#endif /* OCRE_NUTTX_COMMAND_H */
