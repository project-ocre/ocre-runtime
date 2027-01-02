/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_FAKE_OCRE_H
#define OCRE_TEST_FAKE_OCRE_H

#include <stdbool.h>

#include <ocre/ocre.h>

#define FAKE_OCRE_CONTAINERS 4
#define FAKE_OCRE_IMAGES     4
#define FAKE_OCRE_VOLUMES    4

/** The error of each function that fails */
#define FAKE_OCRE_REASON     "This is the reason"

struct ocre_container {
	int foreground[2];
	const char *id; /**< NULL if there is no such container */
	const char *image;
	ocre_container_status_t status;
	bool detached;
	bool removed;  /**< Somebody has removed it after it was listed. As with the daemon, the pointer is still valid.
			*/
	bool gone;     /**< The same, but the pointer is not valid anymore */
	int exit_code; /**< The exit status, as ocre_container_wait() gives it */
	int held;      /**< How many times it was not released yet */
};

/** What the shell sees through the public functions of the Ocre Library */
struct fake_ocre {
	struct ocre_container containers[FAKE_OCRE_CONTAINERS];
	struct ocre_image images[FAKE_OCRE_IMAGES];
	const char *volumes[FAKE_OCRE_VOLUMES];
	const char *fields[8];	   /**< What an image says: a name, and its value, and so on */
	const char *loaded[3];	   /**< The names of the images in a file */
	const char *warnings[3];   /**< About the image of a new container */
	bool has_registry;	   /* There can be something to download before a container is created */
	const char *saved_content; /**< What is written to a file with images */

	int input;  /**< The file descriptor of the input of the shell. 0 is the standard input. */
	int result; /**< Returned by the functions that change something. Zero is success. */
	bool create_fails;
	bool list_fails;
	int cancelled; /**< How many times the user does not want to wait anymore, if it is possible to tell this */
	bool gone_after_kill; /**< The killed container is removed before kill() returns */
	int stop_timeout_ms;  /**< What the last "stop" has told the library */
	int kill_delay_ms;    /**< How long a container still runs after it was killed */
	int kill_time_ms;     /**< When the killed container ends */
	struct ocre_container *killed;
	int time_ms; /**< usleep() only changes this */

	/** Everything that was called to change something, for example "create(...) start(id) " */
	char calls[4096];
};

extern struct fake_ocre fake;

/** Any address is fine. The shell can only pass it to the Ocre Library. */
extern struct ocre_context *const fake_context;

void fake_ocre_reset(void);

#endif /* OCRE_TEST_FAKE_OCRE_H */
