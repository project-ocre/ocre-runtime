/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_HTTP_SERVER_H
#define OCRE_TEST_HTTP_SERVER_H

#include <stddef.h>

/**
 * @brief Start a web server in a thread of this process
 *
 * It only listens on 127.0.0.1, and serves these paths:
 *
 * - /file and everything that starts with it: the data
 * - /redirect: redirects to /file
 * - /redirect-absolute: the same, but with the complete URL
 * - /redirect-local: redirects to file:///etc/passwd
 * - /redirect-nowhere: a redirection without a new URL, but with the data as its text
 * - /incomplete: closes the connection in the middle of the data
 * - /stall: sends the first half of the data, and then nothing until the client is gone
 * - anything else: error 404
 *
 * @param data What to serve. It must be valid until the server is stopped.
 * @param size Size of the data
 *
 * @return The port. Aborts on failure.
 */
int http_server_start(const void *data, size_t size);

/** @brief Stop the server */
void http_server_stop(void);

/** @brief Get the first line of the last request */
const char *http_server_last_request(void);

#endif /* OCRE_TEST_HTTP_SERVER_H */
