/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_SAVE_H
#define OCRE_OCI_SAVE_H

struct ocre_error;

/**
 * @file
 * @brief Writes images to a file that ocre load, Docker, Podman and skopeo read
 */

/**
 * @brief Write a tar file with the image layout of OCI
 *
 * index.json comes before the images, so ocre load can refuse the image before the layers arrive. Everything is checked
 * before the first byte is written. Nobody else can remove an image at the same time: the caller has to make sure of
 * that.
 *
 * @param images_dir The directory of the images
 * @param names The images, ending with NULL. Each is a name, or "sha256:" with a complete digest, and then the image
 * has no name in the file.
 * @param fd Where to write to. It can be a pipe or a socket.
 * @param error Why it failed. Can be NULL.
 *
 * @return 0 on success, negative on failure. Then a part of the file could already be written.
 */
int ocre_oci_save(const char *images_dir, const char *const *names, int fd, struct ocre_error *error);

#endif /* OCRE_OCI_SAVE_H */
