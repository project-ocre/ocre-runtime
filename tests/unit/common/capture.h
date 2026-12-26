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

void capture_start(void);

/** Does nothing if the output is not captured, so tearDown() can call it after a test that failed in between */
void capture_stop(void);

#endif /* OCRE_TEST_CAPTURE_H */
