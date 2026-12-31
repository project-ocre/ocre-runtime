/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_OCI_DOCUMENT_H
#define OCRE_OCI_DOCUMENT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "digest.h"
#include "needs.h"

struct ocre_error;

/**
 * @file
 * @brief The three JSON documents of an image: index, manifest and config
 *
 * They come from the network, so everything has a limit. The functions copy what they return, so the document can be
 * freed. A platform is always a text such as "wasip1/wasm/lime1". The older names "wasi" and "wasm32" are replaced by
 * "wasip1" and "wasm".
 */

/** Bytes of a document */
#define OCRE_OCI_MAX_DOCUMENT_SIZE (64 * 1024)

/** Layers of an image */
#define OCRE_OCI_MAX_LAYERS	   32

/** Entries of an index */
#define OCRE_OCI_MAX_MANIFESTS	   64

/** Arguments, variables, labels and others, of each */
#define OCRE_OCI_MAX_STRINGS	   256

/** What a file of an image is. The ones of Docker are the same as the ones of OCI. */
enum ocre_oci_media {
	OCRE_OCI_MEDIA_OTHER,
	OCRE_OCI_MEDIA_INDEX,
	OCRE_OCI_MEDIA_MANIFEST,
	OCRE_OCI_MEDIA_CONFIG,
	OCRE_OCI_MEDIA_WASM_CONFIG, /**< The config of a Wasm OCI Artifact */
	OCRE_OCI_MEDIA_EMPTY,	    /**< An artifact without a config has this, which is {} */
	OCRE_OCI_MEDIA_TAR,
	OCRE_OCI_MEDIA_TAR_GZIP,
	OCRE_OCI_MEDIA_TAR_ZSTD,
	OCRE_OCI_MEDIA_WASM, /**< The program itself, in a Wasm OCI Artifact */
};

/** Another file of the image */
struct ocre_oci_descriptor {
	enum ocre_oci_media media;
	uint8_t digest[OCRE_OCI_DIGEST_SIZE];
	uint64_t size; /**< At most INT64_MAX */
};

/** One entry of an index */
struct ocre_oci_index_entry {
	struct ocre_oci_descriptor descriptor;
	bool is_image;	   /**< false for a signature, or a record of the build */
	bool is_signature; /**< Only if the index says it, and if this build can check signatures */
	char *platform;	   /**< NULL if the index does not say it */
	char *name;	   /**< The name of the image, or only its tag. NULL without one. Only in index.json */
};

/** The entries of an index, in their order */
struct ocre_oci_index {
	size_t count;
	struct ocre_oci_index_entry *entries;
};

/** Which files the image has */
struct ocre_oci_manifest {
	bool is_artifact; /**< It is a Wasm OCI Artifact: one layer, which is the program, and no settings */
	struct ocre_oci_descriptor config;
	size_t layers_count;
	struct ocre_oci_descriptor *layers;
};

/** The settings of the image. Each array ends with NULL, and is never NULL. */
struct ocre_oci_config {
	char *platform;	   /**< NULL only for an artifact that does not say it */
	char *created;	   /**< As the image says it, or NULL */
	char *program;	   /**< Path of the program in the image, without a '/' at the start. NULL for an artifact */
	char *workdir;	   /**< NULL if the image does not say it */
	char *user;	   /**< The same */
	char *stop_signal; /**< The same */
	char **entrypoint;
	char **command;
	char **environment;
	char **volumes;
	char **ports;
	char **labels;	     /**< The name of each one, and then its value */
	const char *runtime; /**< The label org.project-ocre.runtime, or NULL */
	const char *aot;     /**< The label org.project-ocre.aot, or NULL */
	size_t needs_count;
	struct ocre_oci_need *needs;
	uint8_t (*diff_ids)[OCRE_OCI_DIGEST_SIZE]; /**< Of the tar files, one for each layer. NULL for an artifact */
};

/**
 * @brief Read an index: the one of a registry, or index.json
 *
 * @param text The document
 * @param size Its size
 * @param index Where to store the result. Free it with ocre_oci_index_free(), but not after a failure.
 * @param error Why it is not valid. Can be NULL.
 *
 * @return 0 on success, negative on failure
 */
int ocre_oci_index_parse(const char *text, size_t size, struct ocre_oci_index *index, struct ocre_error *error);

/** @brief Free the memory of an index */
void ocre_oci_index_free(struct ocre_oci_index *index);

/**
 * @brief Choose the image for this computer
 *
 * @param index The index
 * @param platforms The ones that Ocre runs, the best first, ending with NULL
 * @param error Which platforms there are, if none fits. Can be NULL.
 *
 * @return The entry, or NULL on failure. If only one image is there and does not say its platform, it is this one: its
 * config has to be checked anyway.
 */
const struct ocre_oci_index_entry *ocre_oci_index_select(const struct ocre_oci_index *index,
							 const char *const *platforms, struct ocre_error *error);

/** @brief Read a manifest. The same as for ocre_oci_index_parse(). Refuses layers that Ocre cannot read. */
int ocre_oci_manifest_parse(const char *text, size_t size, struct ocre_oci_manifest *manifest,
			    struct ocre_error *error);

/** @brief Free the memory of a manifest */
void ocre_oci_manifest_free(struct ocre_oci_manifest *manifest);

/**
 * @brief Read a config. The same as for ocre_oci_index_parse(). Refuses an image that does not say its program.
 *
 * @param text The document
 * @param size Its size
 * @param manifest The manifest of the same image
 * @param platform The one in the index, which must be the same, or NULL. It is not compared for an artifact, because
 * some tools write a wrong one
 * @param config Where to store the result. Free it with ocre_oci_config_free(), but not after a failure.
 * @param error Why it is not valid. Can be NULL.
 *
 * @return 0 on success, negative on failure
 */
int ocre_oci_config_parse(const char *text, size_t size, const struct ocre_oci_manifest *manifest, const char *platform,
			  struct ocre_oci_config *config, struct ocre_error *error);

/** @brief Free the memory of a config */
void ocre_oci_config_free(struct ocre_oci_config *config);

/**
 * @brief Check if Ocre runs the platform of an image
 *
 * @param platform The platform in the config
 * @param platforms The ones that Ocre runs, ending with NULL
 * @param error Which one it is, if it does not fit. Can be NULL.
 *
 * @return 0 on success, negative on failure
 */
int ocre_oci_platform_check(const char *platform, const char *const *platforms, struct ocre_error *error);

/** @brief Find out if this is a platform for compiled programs (AOT). These have the name of a processor. */
bool ocre_oci_is_compiled(const char *platform);

/**
 * @brief Check if Ocre runs the format of a compiled program
 *
 * @param format The label org.project-ocre.aot of the image, or NULL if there is none
 * @param formats The ones that Ocre runs, ending with NULL
 * @param error What to do, if it does not fit. Can be NULL.
 *
 * @return 0 on success, negative on failure
 */
int ocre_oci_format_check(const char *format, const char *const *formats, struct ocre_error *error);

#endif /* OCRE_OCI_DOCUMENT_H */
