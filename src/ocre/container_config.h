/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef CONTAINER_CONFIG_H
#define CONTAINER_CONFIG_H

#include <stdbool.h>
#include <stddef.h>

/**
 * The settings of a container, as chosen when it was created. The strings can be NULL, and the arrays are
 * NULL-terminated and can be NULL.
 */
struct ocre_container_config {
	char *image;	    /* As the user wrote it */
	char *image_digest; /* "sha256:" and 64 hexadecimal digits */
	char *runtime;
	char *entrypoint; /* Empty if the one of the image was removed */
	bool detached;
	bool auto_remove;
	bool interactive;
	char *restart;
	char **argv;
	char **envp;
	char **capabilities;
	char **mounts;
	char **devices;
	char **no_needs;
};

/**
 * Encode the settings of a container, to save them.
 *
 * The format is a list of "name=value", where each one ends with a zero byte. An array has the same name more than
 * once. What has the default value, which is NULL or false, is left out, and also the empty arrays. It is described in
 * docs/how-it-works/StateInformation.md.
 *
 * @param config The settings
 * @param len Pointer to where the length will be stored
 * @return The encoded settings, to be freed by the caller, or NULL if there is no memory
 */
char *ocre_container_config_encode(const struct ocre_container_config *config, size_t *len);

/**
 * Decode the settings of a container.
 *
 * They can come from another version of Ocre: the ones that we do not know are ignored, and the missing ones have the
 * default value.
 *
 * @param data The encoded settings
 * @param len The length of the encoded settings
 * @param config Pointer to where the settings will be stored. To be cleared with ocre_container_config_clear(), even on
 * error.
 * @return 0 on success, -1 on error (errno is EINVAL if the data is not valid)
 */
int ocre_container_config_decode(const char *data, size_t len, struct ocre_container_config *config);

/**
 * Free what ocre_container_config_decode() allocated.
 *
 * @param config The settings
 */
void ocre_container_config_clear(struct ocre_container_config *config);

#endif /* CONTAINER_CONFIG_H */
