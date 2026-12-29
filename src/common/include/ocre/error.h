/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_ERROR_H
#define OCRE_ERROR_H

/**
 * @brief Why a function has failed, for a program
 * @headerfile ocre.h <ocre/ocre.h>
 */
enum ocre_error_code {
	OCRE_ERROR_NONE = 0,  /**< There is no error */
	OCRE_ERROR_NOT_FOUND, /**< There is no such container, image or volume */
	OCRE_ERROR_EXISTS,    /**< There is already a container or an image with this name */
	OCRE_ERROR_IN_USE,    /**< The container is running, or somebody uses the image, the volume or the directory */
	OCRE_ERROR_NOT_RUNNING, /**< Only a running container can do this */
	OCRE_ERROR_FAILED, /**< Everything else, also if there is no memory. The text has the reason. Always the last.
			    */
};

/**
 * @brief The reason of a failure
 * @headerfile ocre.h <ocre/ocre.h>
 *
 * The functions that can tell a reason have a pointer to this structure as their last parameter. With NULL, they do not
 * tell it. Otherwise, the first thing that they do is to empty the structure, whatever is in it. So it does not have to
 * be initialized, and after a success there is no error in it. After a failure, there always is one. The text is
 * allocated, so clear the structure after each of these functions, and before you give it to the next one:
 *
 * @code
 * struct ocre_error error;
 *
 * if (ocre_container_start(container, &error)) {
 *     fprintf(stderr, "Failed to start container: %s\n", error.text);
 * }
 *
 * ocre_error_clear(&error);
 * @endcode
 */
struct ocre_error {
	enum ocre_error_code code; /**< The reason for a program */

	/** @brief The reason for the user
	 *
	 * NULL if there is no error, and never NULL if there is one. It is one line, or a list of lines with a line
	 * feed between them, without one at the end. There are no other control characters. The text can change in
	 * another version of Ocre, so a program only looks at the code.
	 */
	char *text;
};

/**
 * @brief Set the reason of a failure
 * @memberof ocre_error
 *
 * This is for the runtime engines and the drivers of virtual files. The structure must be valid: it is either empty, or
 * has an error that was set by this function. Ocre has already emptied the one that it gives to them, so they must not
 * do it.
 *
 * Only the first reason counts: if there is already one, it stays. So the function that finds the problem sets it, and
 * the ones that call it can still set a more general one, for the case that there is none. Each reason is also in the
 * log, at the level for debugging. Control characters in the text, for example from a name, are replaced by '?'.
 *
 * Who sets a reason, and then succeeds in another way, has to call ocre_error_clear().
 *
 * @param error The structure. With NULL, the reason is only in the log.
 * @param code The reason for a program. OCRE_ERROR_NONE, or a number that is not in the list, becomes
 * OCRE_ERROR_FAILED.
 * @param format The reason for the user, as for printf(). It has no limit. If there is no memory for it, the text only
 * says this.
 */
void ocre_error_set(struct ocre_error *error, enum ocre_error_code code, const char *format, ...)
	__attribute__((format(printf, 3, 4)));

/**
 * @brief Add a line to the reason of a failure
 * @memberof ocre_error
 *
 * After ocre_error_set(), for a list, such as all the things that are missing. Control characters are replaced by '?'.
 *
 * @param error The structure. Nothing happens if it is NULL, or if it has no error.
 * @param format The line, as for printf(), without a line feed
 */
void ocre_error_add_line(struct ocre_error *error, const char *format, ...) __attribute__((format(printf, 2, 3)));

/**
 * @brief Free the text of an error
 * @memberof ocre_error
 *
 * After this, the structure is empty. It can be called more than once.
 *
 * @param error The structure. Nothing happens if it is NULL.
 */
void ocre_error_clear(struct ocre_error *error);

#endif /* OCRE_ERROR_H */
