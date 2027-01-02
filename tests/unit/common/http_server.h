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
 * - /file and everything that starts with it: the data. If the request has "Range: bytes=N-", only from there
 * - /private: error 401 with the header WWW-Authenticate, or the data if the request has "Authorization: Bearer abc"
 * - /redirect: redirects to /file
 * - /redirect-absolute: the same, but with the complete URL
 * - /redirect-local: redirects to file:///etc/passwd
 * - /redirect-nowhere: a redirection without a new URL, but with the data as its text
 * - /incomplete: closes the connection in the middle of the data
 * - /redirect-private: redirects to /private
 * - /stall: sends the first half of the data, and then nothing until the client is gone
 * - anything else: error 404
 *
 * @param data What to serve. It must be valid until the server is stopped.
 * @param size Size of the data
 *
 * @return The port. On failure, the test fails.
 */
int http_server_start(const void *data, size_t size);

/**
 * @brief Answer the requests with a function, instead of with the paths above
 *
 * It is called in the thread of the server.
 *
 * @param handler Gets the complete head of the request. Returns the complete answer, which is freed with
 * ocre_platform_free() after it was sent, and stores its size. If it returns NULL, the connection is closed without an
 * answer. NULL for the paths above.
 * @param arg For the handler
 */
void http_server_set_handler(char *(*handler)(void *arg, const char *request, size_t *size), void *arg);

/**
 * @brief Stop the server, and forget the handler
 *
 * Without a server, this does nothing: tearDown() also runs if setUp() has failed before it started the server.
 */
void http_server_stop(void);

/** @brief Get the first line of the last request */
const char *http_server_last_request(void);

#endif /* OCRE_TEST_HTTP_SERVER_H */
