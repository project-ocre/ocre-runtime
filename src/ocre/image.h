/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef IMAGE_H
#define IMAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct ocre_error;
struct ocre_image;
struct ocre_image_options;

/**
 * @file
 * @brief The images of a working directory
 *
 * The functions of the same names in ocre/context.h describe what they do. Here, the caller has to make sure that
 * nobody else changes the images at the same time, and that no container is created or removed. This is not necessary
 * to list and to inspect them.
 */

/** Why no image can be removed now */
#define OCRE_IMAGES_ARE_SAVED "Images are being saved. Try again when this is done"

/** Tells which containers use an image */
struct ocre_image_users {
	/**
	 * Find a container that uses this image. Returns 1 if there is one, with a copy of its ID to be freed by the
	 * caller, 0 if not, and -1 on error.
	 */
	int (*find)(void *arg, const char *digest, char **id, struct ocre_error *error);
	void *arg;
};

/**
 * @brief Find an image by its name, also with the default registry of the user, or by its digest
 *
 * As ocre_oci_store_find(). The first choice is an image with exactly this name, and then the one of the default
 * registry, as for ocre_image_pull_is_possible().
 */
int ocre_image_find(const char *workdir, const char *images_dir, const char *name, uint8_t *digest, char **found,
		    struct ocre_error *error);

/**
 * @brief Call a function for each image, or only for the ones with this name or digest
 *
 * @param name NULL for all of them
 * @param callback The image is only valid during the call
 *
 * @return 0 on success, -1 on error
 */
int ocre_image_list(const char *workdir, const char *name, void (*callback)(void *arg, const struct ocre_image *image),
		    void *arg, struct ocre_error *error);

/** @brief Call a function for each field that 'ocre image inspect' shows. Returns 0 on success, -1 on error. */
int ocre_image_inspect(const char *workdir, const char *name,
		       void (*callback)(void *arg, const char *field, const char *value), void *arg,
		       struct ocre_error *error);

/** @brief Give one more name to an image. If another image has it, it loses it. Returns 0 on success, -1 on error. */
int ocre_image_tag(const char *workdir, const char *name, const char *new_name, struct ocre_error *error);

/** @return 0 on success, 1 if a container uses it, -1 on error */
int ocre_image_remove(const char *workdir, const char *name, const struct ocre_image_users *users,
		      struct ocre_error *error);

/**
 * @brief Remove the images without a name that no container uses
 *
 * @param all Also remove the ones with a name that no container uses
 * @param dry_run Only call the function, and remove nothing
 * @param callback Called for each image that is removed. It is only valid during the call.
 *
 * @return 0 on success, -1 on error
 */
int ocre_image_prune(const char *workdir, bool all, bool dry_run, const struct ocre_image_users *users,
		     void (*callback)(void *arg, const struct ocre_image *image), void *arg, struct ocre_error *error);

/** A file with images that is being read. Check oci/load.h */
struct ocre_oci_load;
struct ocre_oci_descriptor;

/** Where the images come from, if it is not a file. Check struct ocre_oci_load_options */
struct ocre_image_source {
	int (*fetch)(void *arg, const struct ocre_oci_descriptor *part, int fd, struct ocre_error *error);
	int (*find_signatures)(void *arg, const uint8_t *digest, bool needed, size_t *next, char **text, size_t *size,
			       struct ocre_error *error);
	void *arg;
};

/**
 * @brief Start to read a file with images. This and writing to it do not need any lock, but the end does.
 *
 * @param name The name for the image. NULL for the one in the file. With a source, the image then gets no name.
 * @param source NULL for a file
 *
 * @return To be destroyed with ocre_oci_load_destroy(), or NULL on failure
 */
struct ocre_oci_load *ocre_image_load(const char *workdir, const char *name, const struct ocre_image_options *options,
				      const struct ocre_image_source *source, struct ocre_error *error);

/**
 * @brief Read a file with images from a file descriptor, until its end
 *
 * After this, only ocre_oci_load_finish() is missing.
 */
int ocre_image_load_read(struct ocre_oci_load *load, int fd, struct ocre_error *error);

/** @brief Write a file with these images. The array ends with NULL. Returns 0 on success, -1 on error. */
int ocre_image_save(const char *workdir, const char *const *names, int fd, struct ocre_error *error);

#endif /* IMAGE_H */
