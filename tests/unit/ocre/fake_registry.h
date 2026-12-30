/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_TEST_FAKE_REGISTRY_H
#define OCRE_TEST_FAKE_REGISTRY_H

#include <stdbool.h>
#include <stddef.h>

/**
 * @file
 * @brief A registry with one image, which can do what the real ones do, and also what they should not do
 *
 * It has the image for all the names, as if it was on several servers. "localhost" is another server than "127.0.0.1".
 */
struct fake_registry {
	const char *data; /**< A tar file with the layout of OCI */
	size_t size;

	enum {
		FAKE_PUBLIC,
		FAKE_BASIC, /**< The login is necessary for each request */
		FAKE_TOKEN, /**< A token is necessary, and everybody gets one */
		FAKE_LOGIN, /**< The same, but only with the login */
	} access;

	const char *login;	  /**< In base64 */
	const char *challenge;	  /**< The header, instead of the right one */
	const char *token;	  /**< The answer with the token, instead of the right one */
	const char *without_path; /**< There is no image if this is in the path */
	const char *header;	  /**< One more line in the answer with the manifest */
	const char *status;	  /**< What the manifest gives instead, such as "500 Error" */
	const char *redirection;  /**< Where the blobs are, instead of here. The path follows. */
	const char *damaged;	  /**< The first digits of a part that is not what it should be */
	const char *missing;	  /**< The first digits of a part that is not there */

	bool has_no_referrers; /**< It is an old one, so the list of the signatures has the tag "sha256-DIGEST" */

	const char *cut;    /**< The first digits of the part with which the connection ends too early */
	int cuts;	    /**< How many times */
	size_t cut_size;    /**< After how many bytes */
	bool ignores_range; /**< Always sends all of it */

	/** What was asked for, one in each line, with 4 digits of each digest, and what came with it */
	char log[8192];
};

/** @brief Start it. Returns the port. */
int fake_registry_start(struct fake_registry *registry);

/** @brief Stop it */
void fake_registry_stop(void);

#endif /* OCRE_TEST_FAKE_REGISTRY_H */
