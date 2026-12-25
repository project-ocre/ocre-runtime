/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_RESTART_H
#define OCRE_RESTART_H

#include <stdbool.h>
#include <stdint.h>

/*
 * The rules to start a container again after it exits
 */

enum restart_policy {
	RESTART_NO,
	RESTART_ON_FAILURE,
	RESTART_ALWAYS,
	RESTART_UNLESS_STOPPED, /**< Like always, but if the user stopped it, it also does not start at boot */
};

struct restart {
	enum restart_policy policy;
	unsigned int max_retries; /**< Only for RESTART_ON_FAILURE. 0 if there is no limit. */

	/* What happened since the user started the container */
	unsigned int retries;
	int delay_ms; /**< How long to wait before the next start */
};

/**
 * @brief Read a policy: "no", "on-failure", "on-failure:MAX_RETRIES", "always" or "unless-stopped"
 *
 * @param string The policy. NULL is the same as "no".
 *
 * @return 0 on success, negative if there is no such policy
 */
int ocre_restart_parse(const char *string, struct restart *restart);

/**
 * @brief Decide what to do with a container that has exited, and was not stopped by the user
 *
 * @param exit_status 0 on success. Everything else is a failure.
 * @param run_ms How long it was running
 *
 * @return True if it should start again, after waiting for delay_ms
 */
bool ocre_restart_next(struct restart *restart, int exit_status, int64_t run_ms);

/**
 * @brief Decide if a container that is not running should start at boot, which is when the daemon or the system starts
 *
 * @param started The container has run before
 * @param stopped The user has stopped it since then
 */
bool ocre_restart_at_boot(const struct restart *restart, bool started, bool stopped);

#endif /* OCRE_RESTART_H */
