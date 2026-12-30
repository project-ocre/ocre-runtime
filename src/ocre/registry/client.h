/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_REGISTRY_CLIENT_H
#define OCRE_REGISTRY_CLIENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../oci/document.h"
#include "../oci/reference.h"

struct ocre_error;

/**
 * @file
 * @brief Reads one image from a registry, as in the OCI Distribution Specification
 *
 * It asks the mirror first, if there is one. Everything that arrives is compared with its digest. A password or a token
 * only goes to the server that it is for.
 */

/** How to reach the registry */
struct ocre_registry_options {
	const char *workdir;			      /**< With the passwords */
	const char *config_dir;			      /**< With the settings of the registries */
	bool plain_http;			      /**< Use http and not https */
	int messages;				      /**< For the progress of the layers, or negative */
	void (*warning)(void *arg, const char *text); /**< The registry has something to say. Can be NULL. */
	void *arg;				      /**< For warning() */
};

/** One image in a registry */
struct ocre_registry;

/**
 * @brief Prepare to read an image
 *
 * Until it is closed, signals and other downloads are as with ocre_platform_downloads_open().
 *
 * @param reference The image. It needs a host, and must be valid until this is closed.
 * @param options Its texts must be valid as long as well
 * @param error Why it failed. Can be NULL.
 *
 * @return The image, or NULL on failure
 */
struct ocre_registry *ocre_registry_open(const struct ocre_oci_reference *reference,
					 const struct ocre_registry_options *options, struct ocre_error *error);

/**
 * @brief Get the document that the name of the image means: a manifest, or an index with several platforms
 *
 * @param registry The image
 * @param[out] descriptor What it is
 * @param[out] text The document with a zero after it, to be freed by the caller
 * @param error Why it failed. Can be NULL.
 *
 * @return 0 on success, negative on failure
 */
int ocre_registry_get_image(struct ocre_registry *registry, struct ocre_oci_descriptor *descriptor, char **text,
			    struct ocre_error *error);

/**
 * @brief Get the index with the signatures of an image, and maybe other things that belong to it
 *
 * @param registry The image
 * @param digest Its digest
 * @param needed If the mirror has no signature, also ask the registry itself. It can be out of reach.
 * @param[in,out] next Which server to ask first. 0 for the first one. Then the one after the last that was asked, or 0
 * if there is no other. The registry itself can have signatures that its mirror does not have.
 * @param[out] text The document with a zero after it, to be freed by the caller. NULL if there is none.
 * @param[out] size Its size
 * @param error Why it failed. Can be NULL.
 *
 * @return 0 on success, negative on failure
 */
int ocre_registry_find_signatures(struct ocre_registry *registry, const uint8_t digest[OCRE_OCI_DIGEST_SIZE],
				  bool needed, size_t *next, char **text, size_t *size, struct ocre_error *error);

/**
 * @brief Write a part of the image to a file
 *
 * If the connection is lost, it goes on where it was, up to 5 times. If the server is too slow, it does not try again.
 *
 * @return 0 on success, negative on failure
 */
int ocre_registry_get_part(struct ocre_registry *registry, const struct ocre_oci_descriptor *part, int fd,
			   struct ocre_error *error);

/** @brief Check the user and the password. Returns 0 if the registry accepts them, negative on failure */
int ocre_registry_check_login(const char *host, const char *login, const struct ocre_registry_options *options,
			      struct ocre_error *error);

/** @brief Free the memory. After this, a signal that has canceled the download can end the process. */
void ocre_registry_close(struct ocre_registry *registry);

#endif /* OCRE_REGISTRY_CLIENT_H */
