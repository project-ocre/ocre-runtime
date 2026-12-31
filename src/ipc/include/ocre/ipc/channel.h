/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_IPC_CHANNEL_H
#define OCRE_IPC_CHANNEL_H

#include <poll.h>
#include <stdbool.h>
#include <stddef.h>

#include <ocre/ipc/protocol.h>
#include <ocre/platform/tls.h>

/**
 * @file
 * @brief A connection that carries messages, and also the three standard streams of the client. Both ends use this.
 *
 * docs/how-it-works/ControlProtocol.md describes the blocks of the streams. Nothing here waits: the owner calls poll()
 * with what ocre_ipc_channel_get_events() tells, and then ocre_ipc_channel_handle().
 */

/** How much of a stream can be on its way. The receiver has a buffer of this size. */
#ifndef OCRE_IPC_STREAM_WINDOW
#define OCRE_IPC_STREAM_WINDOW 16384
#endif

/** Largest part of a stream that is read or written at once. If poll() says that a pipe is writable, this much does not
 * block.
 */
#ifndef OCRE_IPC_STREAM_CHUNK
#define OCRE_IPC_STREAM_CHUNK 4096
#endif

/** What the lines of the blocks need in the buffer, besides one chunk */
#define OCRE_IPC_CHANNEL_LINES 160

/** How many file descriptors to wait for: the connection, and the files */
#define OCRE_IPC_CHANNEL_PFDS  (1 + OCRE_IPC_STDIO_COUNT)

/** One of the standard streams, in the connection and at this end */
struct ocre_ipc_stream {
	int fd;	       /**< Negative if there is nothing to copy anymore */
	bool receives; /**< It comes from the connection, and goes to the file */
	bool ended;    /**< The other end has said that nothing more comes */
	bool send_end; /**< We still have to say it */
	size_t window; /**< How much the sender can still send */
	size_t grant;  /**< How much more the sender could send, but we did not tell it yet */

	/** What was received, but not written to the file yet. This is a ring. */
	char *data;
	size_t start;
	size_t len;
};

/** One end of the connection */
struct ocre_ipc_channel {
	int socket;
	struct ocre_platform_tls *tls; /**< NULL if there is no encryption */

	/** What we know about the key. Without encryption, it is always OCRE_PLATFORM_TLS_READY. */
	enum ocre_platform_tls_status tls_status;

	int error; /**< Why ocre_ipc_channel_handle() failed. Zero if the other end has closed the connection. */

	/** Why a part of what was received is not in the files, as in errno. Zero if it is all there, or if nobody
	 * reads the file anymore.
	 */
	int write_error;

	/** The last message, and whether it is complete. The owner can read it until ocre_ipc_channel_start(). On the
	 * client, there can still be a part of the streams that is not in the files yet. Check
	 * ocre_ipc_channel_is_written().
	 */
	char *message;
	size_t message_len;
	bool has_message;

	size_t out_len; /**< What is not sent yet */

	/** The last ocre_ipc_channel_handle() has read from a file, and there was less than what fits in a block. So
	 * if more comes soon, it could go into one block together.
	 */
	bool read_little;

	/** The owner can set this to read from the files later. ocre_ipc_channel_drain() reads them anyway. */
	bool collecting;

	/** The owner can take the files after the connection is not used anymore. It then closes them, and sets them
	 * to a negative value.
	 */
	struct ocre_ipc_stream streams[OCRE_IPC_STDIO_COUNT];

	/* The rest is internal */

	size_t message_size;
	size_t message_max;

	/** What comes next in the connection */
	enum {
		OCRE_IPC_CHANNEL_MESSAGE, /**< The next bytes are a message */
		OCRE_IPC_CHANNEL_PAUSED,  /**< There is a message, and the owner did not say how to go on */
		OCRE_IPC_CHANNEL_BLOCKS,  /**< The blocks of the streams */
		OCRE_IPC_CHANNEL_IGNORE,  /**< Nothing that is of interest */
	} state;

	bool is_client;
	bool draining;

	/** On the daemon: the streams have ended, but the blocks that were on their way can still come. The next
	 * message is behind them.
	 */
	bool finished;

	/* The current block */
	char line[32];
	size_t line_len;
	int block_stream;
	size_t block_left;

	char in[OCRE_IPC_STREAM_CHUNK];
	size_t in_len;
	char out[OCRE_IPC_STREAM_CHUNK + OCRE_IPC_CHANNEL_LINES];
};

/**
 * @brief Use a connection for messages and streams
 *
 * @param channel It is initialized
 * @param socket The connection. It must have O_NONBLOCK. It is not closed.
 * @param tls The encryption, or NULL. It then belongs to the channel.
 * @param message_max Size of the largest message. A longer one is complete as soon as it has one byte more.
 */
void ocre_ipc_channel_open(struct ocre_ipc_channel *channel, int socket, struct ocre_platform_tls *tls,
			   size_t message_max);

/**
 * @brief Tell the other side that we send nothing more. It can still read what was sent before.
 */
void ocre_ipc_channel_shutdown(const struct ocre_ipc_channel *channel);

/**
 * @brief Close the files of the streams, if they belong to the channel, and free the memory
 */
void ocre_ipc_channel_close(struct ocre_ipc_channel *channel);

/**
 * @brief Say what comes after the last message
 *
 * With files, the blocks of the streams follow. On the daemon, the files are the other ends of the ones that the
 * container uses. They then belong to the channel, and must have O_NONBLOCK. On the client, they are the files of the
 * user, and stay as they are.
 *
 * @param files The three files, or NULL if there are no streams. Then everything else that comes is ignored, and the
 * files that belong to the channel are closed.
 * @param is_client True for the client, false for the daemon
 *
 * @return 0 on success. If there is no memory, negative, and the files still belong to the caller.
 */
int ocre_ipc_channel_start(struct ocre_ipc_channel *channel, const int files[OCRE_IPC_STDIO_COUNT], bool is_client);

/**
 * @brief Say that the last message was answered, and that the next one follows. This ends the streams.
 *
 * The files that belong to the channel are closed.
 */
void ocre_ipc_channel_finish(struct ocre_ipc_channel *channel);

/**
 * @brief Check if there is a part of a message or of a block, or a message that was not used yet
 */
bool ocre_ipc_channel_is_receiving(const struct ocre_ipc_channel *channel);

/**
 * @brief Get what to wait for before ocre_ipc_channel_handle()
 */
void ocre_ipc_channel_get_events(const struct ocre_ipc_channel *channel, struct pollfd pfds[OCRE_IPC_CHANNEL_PFDS]);

/**
 * @brief Copy what is available. This also checks the key, if there is encryption. After ocre_ipc_channel_start(), the
 * first call needs no events.
 *
 * @return 0 on success. Negative if the connection cannot be used anymore: the other end is gone, or it has sent
 * something that is not valid.
 */
int ocre_ipc_channel_handle(struct ocre_ipc_channel *channel, const struct pollfd pfds[OCRE_IPC_CHANNEL_PFDS]);

/**
 * @brief Check if everything that was received is in the files
 */
bool ocre_ipc_channel_is_written(const struct ocre_ipc_channel *channel);

/**
 * @brief Send a message, or a part of it
 *
 * @return How many bytes were taken. The rest has to wait until there is space again.
 */
size_t ocre_ipc_channel_send(struct ocre_ipc_channel *channel, const char *data, size_t len);

/**
 * @brief Finish the streams that we send. Everything that belongs to them is already in the files.
 *
 * @return True if everything was read. Otherwise, call this again after ocre_ipc_channel_handle().
 */
bool ocre_ipc_channel_drain(struct ocre_ipc_channel *channel);

#endif /* OCRE_IPC_CHANNEL_H */
