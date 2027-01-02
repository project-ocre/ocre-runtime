/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_CONTAINER_H
#define OCRE_CONTAINER_H

#include <stdbool.h>
#include <unistd.h>

#include <ocre/error.h>

/* Hack until Zephyr define those */
#ifndef STDIN_FILENO
#define STDIN_FILENO 0
#endif

#ifndef STDOUT_FILENO
#define STDOUT_FILENO 1
#endif

#ifndef STDERR_FILENO
#define STDERR_FILENO 2
#endif

/**
 * @name Exit status of a container
 *
 * The exit status given by ocre_container_wait() tells how the container ended. It has the same format as the one that
 * waitpid() gives for a process on Linux, but these macros are available on all the platforms.
 *
 * If OCRE_WIFEXITED() is true, the container ended by itself, and OCRE_WEXITSTATUS() is its exit code.
 *
 * If OCRE_WIFSIGNALED() is true, the container was terminated, and OCRE_WTERMSIG() is the reason.
 *
 * One, and only one of them is true. The exit status is zero only if the container ended by itself with exit code 0.
 *
 * @{
 */

/** True if the container ended by itself */
#define OCRE_WIFEXITED(status)	      (OCRE_WTERMSIG(status) == 0)

/** The exit code of a container that ended by itself: from 0 to 255. As in POSIX, the other bits are lost. */
#define OCRE_WEXITSTATUS(status)      (((status) >> 8) & 0xff)

/** True if the container was terminated */
#define OCRE_WIFSIGNALED(status)      (OCRE_WTERMSIG(status) != 0)

/** The reason why the container was terminated: one of the OCRE_SIGNAL_* values. With the daemon and daemonless
 * programs, it can also be another signal of the system that ended the process of the container, for example 11.
 */
#define OCRE_WTERMSIG(status)	      ((status) & 0x7f)

/** Terminated because of an error, such as an invalid memory access. Same value as SIGABRT. */
#define OCRE_SIGNAL_ABORT	      6

/** Terminated by ocre_container_kill(). Same value as SIGKILL. */
#define OCRE_SIGNAL_KILL	      9

/** Terminated by ocre_container_stop(), without a handler in the application. Same value as SIGTERM. */
#define OCRE_SIGNAL_TERM	      15

/** The exit code of a container that could not be executed. Same value as in the POSIX shell and posix_spawn(). */
#define OCRE_EXIT_CODE_NOT_EXECUTED   127

/** Make an exit status from an exit code and a signal. The signal is zero if it ended by itself. For the runtime
 * engines.
 */
#define OCRE_W_EXITCODE(code, signal) ((((code) & 0xff) << 8) | ((signal) & 0x7f))

/** @} */

/**
 * @brief The possible status of a container
 *
 * These are the states in the life of a container.
 *
 * A container that has ended is OCRE_CONTAINER_STATUS_EXITED or OCRE_CONTAINER_STATUS_STOPPED. This does not change
 * until it is started again, and both can be started and removed in the same way. ocre_container_wait() gives the exit
 * status.
 */
typedef enum {
	OCRE_CONTAINER_STATUS_UNKNOWN = 0, /**< Status is unknown */
	OCRE_CONTAINER_STATUS_CREATED,	   /**< Container has been created. */
	OCRE_CONTAINER_STATUS_RUNNING,	   /**< Container is currently running. */
	OCRE_CONTAINER_STATUS_PAUSED,	   /**< Container is currently paused. */
	OCRE_CONTAINER_STATUS_EXITED,	   /**< Container has ended by itself, also because of an error in it. */
	OCRE_CONTAINER_STATUS_STOPPED, /**< Container has ended after ocre_container_stop() or ocre_container_kill(). */
	OCRE_CONTAINER_STATUS_ERROR,   /**< An error occurred with the container. */
} ocre_container_status_t;

/**
 * @class ocre_container
 * @headerfile ocre.h <ocre/ocre.h>
 * @brief Ocre Container
 *
 * An opaque structure representing the container. It should be used to interact with Ocre Library and passed around as
 * pointers.
 *
 * An Ocre Container is created from an image. A runtime engine runs its program.
 */
struct ocre_container;

/**
 * @brief Start a container
 * @memberof ocre_container
 *
 * Starts a container in the context. The container must be in the CREATED, EXITED or STOPPED states. Calling this
 * function on a container on other states will result in error.
 *
 * If the container is detached, this returns as soon as it runs. Otherwise, it only returns when the container has
 * ended. Zero then only means that it was started: use ocre_container_start_and_wait() to get the exit status.
 *
 * The runtime engine prepares the container after it is started. If it fails, for example because the host directory of
 * a mount does not exist, this function still succeeds, and the container exits with OCRE_EXIT_CODE_NOT_EXECUTED.
 *
 * If the container was created with auto_remove, the pointer is not valid anymore after this function returns, unless
 * ocre_context_hold_container() was called before.
 *
 * If the container has a restart policy and is about to start again, it starts now.
 *
 * @param container A pointer to the container to start
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_IN_USE if it is already running or paused
 *
 * @return Zero on success, non-zero on failure
 */
int ocre_container_start(struct ocre_container *container, struct ocre_error *error);

/**
 * @brief Start a container, and get how it ended if it is not detached
 * @memberof ocre_container
 *
 * The same as ocre_container_start(). A container that is not detached has ended when this returns, and with
 * auto_remove it is already removed. So this is the only way to always get its exit status.
 *
 * The wait can be cancelled, as in ocre_container_wait(). Then the container has started, and it goes on. In a client
 * of the daemon, this can also happen just before the start. Then ocre_container_kill() fails with
 * OCRE_ERROR_NOT_RUNNING for a moment, and nobody tells if the start fails: check ocre_container_get_status(). From
 * then on, its output is handled as the one of a detached container. Only what it writes at this moment can still go to
 * the files of ocre_container_set_foreground(). With auto_remove, the container is still removed when it ends, so call
 * ocre_context_hold_container() before this if you need the pointer after it.
 *
 * If this program is a client of the daemon, and it ends or crashes while it waits here, the daemon kills the
 * container. But not if there is a cancel_fd: then the container goes on also in this case.
 *
 * @param container A pointer to the container to start
 * @param[out] status A pointer to store the exit status of a container that is not detached, as in
 * ocre_container_wait(). It is 0 for a detached container, which still runs. It means nothing if this fails. Can be
 * NULL
 * @param cancel_fd A file descriptor to stop waiting, as in ocre_container_wait(). -1 if this cannot be cancelled.
 * @param[out] error Why it failed, or NULL if you do not need it. The same as in ocre_container_start(). It is empty if
 * this was cancelled
 *
 * @return Zero on success, 1 if it was cancelled, negative on failure
 */
int ocre_container_start_and_wait(struct ocre_container *container, int *status, int cancel_fd,
				  struct ocre_error *error);

/**
 * @brief Release a container that was held with ocre_context_hold_container()
 * @memberof ocre_container
 *
 * After this, the pointer is not valid anymore if the container was removed.
 *
 * @param container A pointer to the container. Nothing happens if it is NULL.
 */
void ocre_container_release(struct ocre_container *container);

/**
 * @brief Get the status of a container
 * @memberof ocre_container
 *
 * Returns the status of a container in the context.
 *
 * @param container A pointer to the container to get the status of
 *
 * @return The status of the container. UNKNOWN on failure
 */
ocre_container_status_t ocre_container_get_status(struct ocre_container *container);

/**
 * @brief Get the ID of a container
 * @memberof ocre_container
 *
 * Returns a pointer to a C string containing the ID of the container. This string is owned by the container and is
 * valid until the container is destroyed. Should not be modified or freed by the caller.
 *
 * @param container A pointer to the container to get the ID of
 *
 * @return A pointer to the ID string, or NULL on failure
 */
const char *ocre_container_get_id(const struct ocre_container *container);

/**
 * @brief Get the image of a container
 * @memberof ocre_container
 *
 * Returns a pointer to a C string containing the image of the container. This string is owned by the container and is
 * valid until the container is destroyed. Should not be modified or freed by the caller.
 *
 * @param container A pointer to the container to get the image of
 *
 * @return A pointer to the image string, or NULL on failure
 */
const char *ocre_container_get_image(const struct ocre_container *container);

/**
 * @brief Pause a container
 * @memberof ocre_container
 *
 * Pauses a container in the context. The container must be in the RUNNING state, otherwise it will fail.
 *
 * With the daemon and daemonless programs on Linux, the system suspends the process of the container. Otherwise, also
 * in ocred on NuttX, the runtime engine does it. The built-in one cannot stop an AOT image while it calculates, but
 * only at the end of its next call to the system that can wait. This function does not wait for it, so the state is
 * already PAUSED.
 *
 * @param container A pointer to the container to pause
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_RUNNING if its state is another one
 *
 * @return Zero on success, non-zero on failure
 */
int ocre_container_pause(struct ocre_container *container, struct ocre_error *error);

/**
 * @brief Unpause a container
 * @memberof ocre_container
 *
 * Unpauses a container in the context. The container must be in the PAUSED state, otherwise it will fail.
 *
 * @param container A pointer to the container to unpause
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_RUNNING if its state is another one
 *
 * @return Zero on success, non-zero on failure
 */
int ocre_container_unpause(struct ocre_container *container, struct ocre_error *error);

/**
 * @brief Gracefully stop a container
 * @memberof ocre_container
 *
 * Stops a container in the context. The container must be in the RUNNING or PAUSED state, or be about to start again
 * because of its restart policy, otherwise it will fail. If it is paused, it continues. It does not start again until
 * ocre_container_start().
 *
 * This asks the container to end, as SIGTERM does for a program of the operating system, and returns. If the
 * application has a handler for the signal, it can finish its work first, and it decides when to end and with which
 * exit code. If not, the container ends immediately, and its exit status is OCRE_SIGNAL_TERM.
 *
 * It is possible that a container does not end. So wait for some time, and then use ocre_container_kill().
 *
 * @param container A pointer to the container to stop
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_RUNNING if it is not running
 *
 * @return Zero on success, non-zero on failure
 */
int ocre_container_stop(struct ocre_container *container, struct ocre_error *error);

/**
 * @brief Forcefully terminate a container
 * @memberof ocre_container
 *
 * Terminates a container in the context. The container must be in the RUNNING or PAUSED state, or be about to start
 * again because of its restart policy, otherwise it will fail. It does not start again until ocre_container_start().
 *
 * This returns before the container has ended, which usually takes a moment. Until then, it cannot be removed or
 * started again, so use ocre_container_wait() first.
 *
 * @param container A pointer to the container to terminate
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_RUNNING if it is not running
 *
 * @return Zero on success, non-zero on failure
 */
int ocre_container_kill(struct ocre_container *container, struct ocre_error *error);

/**
 * @brief Stop a container, and wait until it has ended
 * @memberof ocre_container
 *
 * The same as ocre_container_stop(), but if the container takes too long, it is killed. This only is about the current
 * run: if somebody else starts the container again after it has ended, nothing happens to the new run.
 *
 * If the wait is cancelled, the container is not killed anymore, but it was already asked to end.
 *
 * @param container A pointer to the container to stop
 * @param timeout_ms How long the container has until it is killed, in milliseconds. With 0, it is killed directly after
 * it was asked to end.
 * @param cancel_fd A file descriptor to cancel the wait, as in ocre_container_wait(). -1 if this cannot be cancelled.
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_RUNNING if it is not running. It is
 * empty if this was cancelled
 *
 * @return Zero if it has ended, 1 if the wait was cancelled, negative on failure, also if the container was killed and
 * has not ended #OCRE_KILL_TIMEOUT_MS later
 */
int ocre_container_stop_and_wait(struct ocre_container *container, int timeout_ms, int cancel_fd,
				 struct ocre_error *error);

/**
 * @brief Forcefully terminate a container, and wait until it has ended
 * @memberof ocre_container
 *
 * The same as ocre_container_kill(), but then the container can be removed or started again.
 *
 * @param container A pointer to the container to terminate
 * @param cancel_fd A file descriptor to cancel the wait, as in ocre_container_wait(). -1 if this cannot be cancelled.
 * @param[out] error Why it failed, or NULL if you do not need it. The same as in ocre_container_stop_and_wait()
 *
 * @return The same as ocre_container_stop_and_wait()
 */
int ocre_container_kill_and_wait(struct ocre_container *container, int cancel_fd, struct ocre_error *error);

/** How long a container that was killed can take until it has ended, in milliseconds. A container that is a thread can
 * take forever, for example if it is an AOT image that never calls a function of the system.
 */
#define OCRE_KILL_TIMEOUT_MS 10000

/**
 * @brief Wait for a container to exit
 * @memberof ocre_container
 *
 * If the container is EXITED or STOPPED, returns the exit status of the container.
 *
 * If the container is RUNNING or PAUSED, waits for the container to exit. This also returns if the container is going
 * to start again because of its restart policy.
 *
 * If the container is in other states, it will fail.
 *
 * If the wait is cancelled, nothing happens to the container. This is for example for a program that has to end, or
 * whose user does not want to wait anymore. If the container has already ended, this is not cancelled.
 *
 * The exit status tells how the container ended. Use OCRE_WIFEXITED(), OCRE_WEXITSTATUS(), OCRE_WIFSIGNALED() and
 * OCRE_WTERMSIG() to read it.
 *
 * @param container A pointer to the container to wait for
 * @param[out] status A pointer to store the exit status of the container. Can be NULL. If this is cancelled or fails,
 * it does not change.
 * @param cancel_fd A file descriptor to cancel the wait, for example one end of a pipe. -1 if this cannot be cancelled.
 * The wait is cancelled when there is something to read, or when the other end is closed. It does not matter what there
 * is, and this function can read it. The file descriptor must not block (O_NONBLOCK). The Ocre Library only looks at it
 * from time to time, so it can take half a second.
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_RUNNING if it was never started. It is
 * empty if this was cancelled
 *
 * @return Zero on success, 1 if it was cancelled, negative on failure
 */
int ocre_container_wait(struct ocre_container *container, int *status, int cancel_fd, struct ocre_error *error);

/**
 * @brief Write the logs of a container to files
 * @memberof ocre_container
 *
 * The logs have the end of the output of the container since the user last started it. The output is not logged if its
 * file descriptors were explicitly set in ocre_context_create_container().
 *
 * Note: This is supported by the daemon and by the daemonless program on Linux, and by the Ocre Library on Zephyr and
 * NuttX if CONFIG_OCRE_CONTAINER_LOG_SIZE is not zero. The Ocre Library on Linux does not support it, because the
 * containers write directly to the standard output.
 *
 * @param container A pointer to the container to get the logs of
 * @param follow Also write the new output, and only return when the container is not running, and is not going to start
 * again because of its restart policy
 * @param cancel_fd A file descriptor to stop following, as in ocre_container_wait(). -1 if this cannot be cancelled.
 * @param stdout_fd The file descriptor for the standard output of the container
 * @param stderr_fd The file descriptor for the standard error of the container
 * @param[out] error Why it failed, or NULL if you do not need it. It is empty if this was cancelled
 *
 * @return Zero on success, also if nobody reads the files until the end, 1 if it was cancelled, negative on failure
 */
int ocre_container_logs(struct ocre_container *container, bool follow, int cancel_fd, int stdout_fd, int stderr_fd,
			struct ocre_error *error);

/**
 * @brief Connect to a container that is already running
 * @memberof ocre_container
 *
 * This writes the new output of the container to the files, and sends the input to the container. It returns when the
 * container stops, and is not going to start again because of its restart policy. More than one can be connected at the
 * same time, and all of them get the same output. If one of them is too slow, it misses a part of the output.
 *
 * The container only gets the input if it is detached and was created as interactive.
 *
 * If the input is a terminal, the container is killed with Ctrl-C, and there are keys to leave without stopping it.
 * With Ctrl-D at the start of a line, the container finds the end of its input. On Zephyr and NuttX, this is final for
 * all who are connected. On Linux, the container can read again after it.
 *
 * Note: This is supported by the daemon and by the daemonless program on Linux, and by the Ocre Library on NuttX and
 * Zephyr if CONFIG_OCRE_CONTAINER_LOG_SIZE is not zero.
 *
 * @param container A pointer to the container
 * @param stdin_fd The file descriptor to read the input from. On NuttX and Zephyr, it must not block. If it fails with
 * something else than EAGAIN, the user is gone, which is the same as to leave.
 * @param stdout_fd The file descriptor for the standard output of the container
 * @param stderr_fd The file descriptor for the standard error of the container
 * @param detach_keys The keys to leave, separated by commas, such as "ctrl-x,d". This is also the default, if it is
 * NULL. On NuttX and Zephyr, it must be empty if the input is not a terminal. Then everything is sent to the container,
 * without looking for any keys.
 * @param[out] error Why it failed, or NULL if you do not need it. OCRE_ERROR_NOT_RUNNING if it is not running
 *
 * @return Zero if the container stopped, 1 if the user left or nobody reads the output anymore, negative on failure
 */
int ocre_container_attach(struct ocre_container *container, int stdin_fd, int stdout_fd, int stderr_fd,
			  const char *detach_keys, struct ocre_error *error);

/**
 * @brief Choose where a container that is not detached writes to
 * @memberof ocre_container
 *
 * Use this if ocre_container_start() is not always called from the same terminal. For example, on Zephyr there can be
 * several shells, and on NuttX ocred runs the commands of several terminals. This is only for the next time that the
 * container starts. While the container runs, it fails in the Ocre Library, because the output belongs to who started
 * it. In a client of the daemon, it is for the next start. ocre_container_start_and_wait() forgets it at its end, so
 * call this after it has returned.
 *
 * The file descriptors are not copied. Keep them open until the container has ended.
 *
 * It only changes something where the output of the containers is logged: check ocre_container_logs(). Otherwise, the
 * containers always write to the output of this program.
 *
 * @param container A pointer to the container
 * @param stdout_fd The file descriptor for the standard output. Negative for the one of this program.
 * @param stderr_fd The file descriptor for the standard error. Negative for the one of this program.
 *
 * @return Zero on success, non-zero on failure
 */
int ocre_container_set_foreground(struct ocre_container *container, int stdout_fd, int stderr_fd);

/**
 * @brief Choose what a container that is not detached reads as its standard input
 * @memberof ocre_container
 *
 * Use this if ocre_container_start() is not always called from the same terminal. Call it before
 * ocre_container_start(), and with -1 after it, so that the container does not keep the terminal open. It can also be
 * called while the container runs. But if the container is already waiting for input, it still gets this from the old
 * one.
 *
 * On NuttX, the container has its own copy of the file descriptor. So the caller can close it, and still has to do
 * this.
 *
 * On Zephyr, a container cannot read a terminal itself, so ocre_container_start_and_wait() and ocre_container_start()
 * do it. The file descriptor must be valid until they return, and a new one is only for the next time that the
 * container starts. In a file descriptor of ocre_platform_open_stream(), such as a shell, somebody types: it must not
 * block, the container gets complete lines, and Ctrl-C is ignored, so look for it yourself. From others, such as a
 * socket, the container gets everything as it is.
 *
 * This is only for a container that was created with -1 as its standard input. Before the first call, this is the one
 * of this program. For a detached container, use ocre_container_attach().
 *
 * The Ocre Library has this on NuttX, and on Zephyr if CONFIG_OCRE_CONTAINER_LOG_SIZE is not zero. On Linux, it always
 * fails. In a client of the daemon, it is only for the next time that the container starts, as for
 * ocre_container_set_foreground().
 *
 * @param container A pointer to the container
 * @param stdin_fd The file descriptor to read from. With a negative number, the container has no input: it only finds
 * the end of the file.
 *
 * @return Zero on success, non-zero on failure
 */
int ocre_container_set_input(struct ocre_container *container, int stdin_fd);

/**
 * @brief Get detached mode
 * @memberof ocre_container
 *
 * A detached container runs in the background: ocre_container_start() does not wait for its end.
 *
 * @param container A pointer to the container
 *
 * @return true if container is detached, false otherwise
 */
bool ocre_container_is_detached(struct ocre_container *container);

#endif /* OCRE_CONTAINER_H */
