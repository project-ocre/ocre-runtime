/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_CAPTURE_H
#define OCRE_TEST_CAPTURE_H

/** Standard output and standard error between capture_start() and capture_stop(), as strings */
extern char captured_stdout[];
extern char captured_stderr[];

/** What an error looks like in there. Zephyr has its own messages, and the option for the short ones in this test. */
#ifdef __ZEPHYR__
#define CAPTURED_ERROR(text) "E: " text
#else
#define CAPTURED_ERROR(text) "<err> ocre: " text
#endif

void capture_start(void);

/**
 * @brief What to write to for a function that gets its outputs as file descriptors, while the output is captured
 *
 * These are the standard output and the standard error. In Zephyr, both go to the same console, so there they are
 * others.
 *
 * @param number 1 or 2
 */
int captured_file(int number);

/** @brief The opposite: 1 or 2 if it is one of these, otherwise the file descriptor itself */
int captured_number(int fd);

/** Does nothing if the output is not captured, so tearDown() can call it after a test that failed in between */
void capture_stop(void);

#endif /* OCRE_TEST_CAPTURE_H */
