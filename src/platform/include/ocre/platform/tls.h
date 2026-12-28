/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_PLATFORM_TLS_H
#define OCRE_PLATFORM_TLS_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

/**
 * @file
 * @brief A TCP connection with encryption, where both sides have the same key
 *
 * It is always TLS 1.3 with a pre-shared key and an ephemeral key exchange. So whoever gets the key later cannot
 * read what was recorded before. Nothing here waits: the socket has O_NONBLOCK, and the caller uses poll().
 */

/** The longest name of a key, without the zero byte */
#define OCRE_PLATFORM_TLS_NAME_MAX 64

/** Size of a key in bytes */
#define OCRE_PLATFORM_TLS_KEY_SIZE 32

/** A key that both sides have */
struct ocre_platform_tls_key {
	char name[OCRE_PLATFORM_TLS_NAME_MAX + 1]; /**< Everybody in the network can see it */
	unsigned char key[OCRE_PLATFORM_TLS_KEY_SIZE];
};

/** Get the key with this name. Returns 0 on success. */
typedef int (*ocre_platform_tls_find_t)(void *arg, const char *name, struct ocre_platform_tls_key *key);

/** What is known about the other side, or what the handshake waits for */
enum ocre_platform_tls_status {
	OCRE_PLATFORM_TLS_READY,      /**< The other side has the same key */
	OCRE_PLATFORM_TLS_WANT_READ,  /**< Try again when there is something to receive */
	OCRE_PLATFORM_TLS_WANT_WRITE, /**< Try again when it is possible to send */
	OCRE_PLATFORM_TLS_REFUSED,    /**< The other side has another key, or does not know its name */
	OCRE_PLATFORM_TLS_NO_TLS,     /**< The other side does not speak TLS */
	OCRE_PLATFORM_TLS_FAILED,     /**< Anything else, also if the other side is gone */
};

/** The encryption of a connection */
struct ocre_platform_tls;

/**
 * @brief Prepare a connection
 *
 * @param socket The socket. It is not closed.
 * @param key The key of a client. It is copied. NULL for a server.
 * @param find For a server: where it gets the key of its client from
 * @param arg For this function
 *
 * @return NULL on failure
 */
struct ocre_platform_tls *ocre_platform_tls_open(int socket, const struct ocre_platform_tls_key *key,
						 ocre_platform_tls_find_t find, void *arg);

/**
 * @brief Check the key, together with the other side. Before this has succeeded, nothing can be sent or received.
 */
enum ocre_platform_tls_status ocre_platform_tls_handshake(struct ocre_platform_tls *tls);

/**
 * @brief The same as recv(). If there is nothing now, errno is EAGAIN.
 */
ssize_t ocre_platform_tls_receive(struct ocre_platform_tls *tls, void *data, size_t size);

/**
 * @brief The same as send(). After EAGAIN, the next call has to begin with the same data.
 */
ssize_t ocre_platform_tls_send(struct ocre_platform_tls *tls, const void *data, size_t len);

/**
 * @brief Check if there is something to receive that poll() does not tell, because it was already read from the socket
 */
bool ocre_platform_tls_has_data(const struct ocre_platform_tls *tls);

/**
 * @brief Tell the other side that nothing more comes, if this is possible now
 */
void ocre_platform_tls_shutdown(struct ocre_platform_tls *tls);

/**
 * @brief Free the memory, and remove the keys from it
 */
void ocre_platform_tls_close(struct ocre_platform_tls *tls);

#endif /* OCRE_PLATFORM_TLS_H */
