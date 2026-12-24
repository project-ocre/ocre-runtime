/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_CLIENT_ATTACH_H
#define OCRE_CLIENT_ATTACH_H

#include <stdbool.h>

#include "../../../ocre/util/detach_keys.h"

struct ocre_attach {
	/** What the user has: input, stdout and stderr */
	int user[3];

	/** The other ends of the pipes of the container, in the same order. They are closed when not needed anymore. */
	int container[3];

	bool has_input; /**< The container wants the input */
	struct ocre_detach_keys keys;

	/** Called if the user presses Ctrl-C */
	void (*interrupt)(void *arg);
	void *arg;
};

/**
 * @brief Copy everything between the user and the container
 *
 * If the input of the user is a terminal, each key is sent immediately, and the keys to leave are recognized. The
 * terminal is restored before this returns.
 *
 * @return 0 if the container closed its output, 1 if the user typed the keys to leave, -1 on failure
 */
int ocre_attach_run(struct ocre_attach *attach);

#endif /* OCRE_CLIENT_ATTACH_H */
