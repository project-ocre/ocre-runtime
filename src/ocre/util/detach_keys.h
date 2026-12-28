/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_DETACH_KEYS_H
#define OCRE_DETACH_KEYS_H

#include <stdbool.h>
#include <stddef.h>

/** The keys if the user does not choose others */
#define OCRE_DETACH_KEYS_DEFAULT "ctrl-x,d"

/** How many keys there can be at most */
#define OCRE_DETACH_KEYS_MAX	 8

/** The keys that leave a container without stopping it. They have to be typed one after the other. */
struct ocre_detach_keys {
	char keys[OCRE_DETACH_KEYS_MAX]; /**< What the terminal sends for each one */
	size_t count;			 /**< How many keys there are */

	/** What was typed until now, if these can be the first keys */
	char pending[OCRE_DETACH_KEYS_MAX];
	size_t pending_len; /**< How many of them were typed */
};

/**
 * Read the keys from a text like "ctrl-x,d".
 *
 * Each key is a character that is not a space or a comma, or "ctrl-" and one of a-z, @, [, \, ], ^ and _.
 *
 * @param keys Where to store them
 * @param text The text. NULL for the default keys.
 * @return 0 on success
 */
int ocre_util_detach_keys_parse(struct ocre_detach_keys *keys, const char *text);

/**
 * Look for the keys in the input.
 *
 * @param keys The keys
 * @param input What was typed
 * @param len Its length
 * @param output What to send to the container. It needs room for len + OCRE_DETACH_KEYS_MAX. If the keys were only
 * typed in part, they are held back until the next call.
 * @param output_len Pointer to where to store the length of the output
 * @return true if all the keys were typed
 */
bool ocre_util_detach_keys_match(struct ocre_detach_keys *keys, const char *input, size_t len, char *output,
				 size_t *output_len);

#endif /* OCRE_DETACH_KEYS_H */
