/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_LINE_H
#define OCRE_LINE_H

#include <stdbool.h>
#include <stddef.h>

/** Size of a line, with the new line at its end. What is typed after this is ignored. */
#define OCRE_LINE_MAX	   128

/** How many characters ocre_util_line_type() can give to show in the terminal */
#define OCRE_LINE_ECHO_MAX 4

/** A line that the user is typing in a terminal. On Linux, the kernel does this. */
struct ocre_line {
	char text[OCRE_LINE_MAX]; /**< Without a zero byte at the end */
	size_t len;
	bool after_return; /**< The last character was a carriage return, so a new line after it is the same key */
};

/**
 * Add a character to the line, or delete the last one.
 *
 * @param line The line. Set it to zero before the first character.
 * @param c What was typed
 * @param echo What to show in the terminal, with room for OCRE_LINE_ECHO_MAX characters. A new line is only "\n".
 * @param echo_len Pointer to where to store the length of the echo
 * @return true if the line is complete. Then its text ends with a new line, or without one after Ctrl-D. If it has no
 * text at all, this is the end of the input. The caller has to set the length to zero before the next character.
 */
bool ocre_util_line_type(struct ocre_line *line, char c, char *echo, size_t *echo_len);

#endif /* OCRE_LINE_H */
