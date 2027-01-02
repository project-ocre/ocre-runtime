/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_FAKE_RUNTIME_H
#define OCRE_TEST_FAKE_RUNTIME_H

#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdbool.h>

#include <ocre/runtime/vtable.h>

#ifdef OCRE_TEST_BOARD_DIRECTORY
#define FAKE_CONTAINERS 24
#define FAKE_STRING	128
#else
#define FAKE_CONTAINERS 256
#define FAKE_STRING	256
#endif

/**
 * A runtime engine that runs no code. Each container just waits until the test calls fake_exit(), or until it is
 * killed.
 *
 * It checks that Ocre calls it in the way that is described in <ocre/runtime/vtable.h>.
 */

/** One for each call to create(). They are valid until the next fake_runtime_reset(). */
struct fake_container {
	/* What create() got. The paths are copies, and the arrays are the original pointers. */
	const struct ocre_runtime_vtable *runtime;
	char id[FAKE_STRING];
	char image_path[FAKE_STRING];
	char program[FAKE_STRING]; /**< The path in the image */
	uint64_t image_offset;
	uint64_t image_size;
	char context_workdir[FAKE_STRING];
	const char **argv;
	const char **envp;
	char devices[512];		/**< All the devices, separated by spaces */
	char capabilities[FAKE_STRING]; /**< All the capabilities, separated by spaces */
	void *shared_heap;
	size_t shared_heap_size;
	int fds[3]; /**< The first one is of the last run. -1 before it. */

	/* Number of calls */
	atomic_int executed;
	atomic_int stopped;
	atomic_int killed;
	int paused;
	int unpaused;
	int unpaused_before_request; /**< Calls of unpause() before stop() or kill() */
	atomic_int destroyed;

	/* What it is doing now */
	bool executing;
	bool ready; /**< The semaphore was posted in this run, or in the last one */
	bool is_paused;
	bool exit_requested;
	int exit_code;
};

/** What the fake should do. Everything is zero after fake_runtime_reset(). */
struct fake_runtime {
	pthread_mutex_t mutex;
	pthread_cond_t cond;

	bool create_fails;
	const char *create_error; /**< What create() tells if it fails, with the code NOT_FOUND. Can be NULL. */
	bool checks_files;	  /**< create() compares the virtual files with what the image needs */
	bool exit_at_once;	  /**< The containers exit with exit_code, without waiting for fake_exit() */
	bool never_ready;	  /**< The containers start, but do not post to the semaphore until this is false */
	bool ignores_kill; /**< kill() succeeds, but the containers continue, as code that only calculates can do */
	int exit_code;	   /**< Used by exit_at_once and by kill() */
	int init_result;   /**< Returned by init(). There is one more below for each of the others. */
	int deinit_result;
	int stop_result;
	int kill_result;
	int pause_result;
	int unpause_result;

	int init_count;
	int deinit_count;

	struct fake_container *containers; /**< FAKE_CONTAINERS of them. Check fake_runtime_free(). */
	int count;

	/** The first call that was not allowed by the interface. NULL if everything is fine. */
	const char *misuse;
};

extern struct fake_runtime fake;

/** Same as the default one, which is "wamr/wasip1", but does not support stop, pause and unpause */
extern const struct ocre_runtime_vtable fake_minimal_vtable;

/** @brief Forget everything. Should be called by setUp(). */
void fake_runtime_reset(void);

/** @brief From now on, each container can end. A test that failed can leave it so that this is not possible. */
void fake_runtime_let_end(void);

/**
 * @brief Use the place of the containers again, after all of them were destroyed
 *
 * For tests that need many, but not at the same time. What fake_last() returned before is not valid anymore.
 */
void fake_runtime_reuse(void);

/** @brief Free the containers. The boards do not have the memory to keep them for the other tests. */
void fake_runtime_free(void);

/** @brief Last created container */
struct fake_container *fake_last(void);

/** @brief Make a container exit */
void fake_exit(struct fake_container *container, int exit_code);

/** @brief Let the containers post to the semaphore. Check never_ready. */
void fake_set_ready(void);

/** @brief Wait until the container is executing for the nth time */
void fake_wait_executing(struct fake_container *container, int n);

#endif /* OCRE_TEST_FAKE_RUNTIME_H */
