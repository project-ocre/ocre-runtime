/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <ocre/error.h>

#include "../util/base64.h"
#include "../util/directory.h"
#include "../util/file.h"
#include "digest.h"
#include "json.h"
#include "keys.h"
#include "signature.h"

/* What the text of a signature has to be. The same key can also sign other statements about an image, for example that
 * it has a known error. They do not mean that somebody has accepted it.
 */
#define PAYLOAD_TYPE   "application/vnd.in-toto+json"
#define STATEMENT_TYPE "https://in-toto.io/Statement/v1"
#define SIGNED_TYPE    "https://sigstore.dev/cosign/sign/v1"

static bool get(const struct ocre_oci_json *object, const char *key, enum ocre_oci_json_type type,
		struct ocre_oci_json *value)
{
	return ocre_oci_json_get(object, key, value) == 1 && value->type == type;
}

static bool get_is(const struct ocre_oci_json *object, const char *key, const char *text)
{
	struct ocre_oci_json value;

	return get(object, key, OCRE_OCI_JSON_STRING, &value) && ocre_oci_json_is(&value, text);
}

static bool get_digest(const struct ocre_oci_json *object, uint8_t *digest)
{
	char text[OCRE_OCI_DIGEST_TEXT_SIZE + 1];
	struct ocre_oci_json value;

	return get(object, "digest", OCRE_OCI_JSON_STRING, &value) && value.size < sizeof(text) &&
	       !ocre_oci_json_copy(&value, text) && !ocre_oci_digest_parse(text, digest);
}

int ocre_oci_signature_parse(const char *text, size_t size, uint8_t subject[OCRE_OCI_DIGEST_SIZE],
			     struct ocre_oci_descriptor *bundle)
{
	struct ocre_oci_json document;
	struct ocre_oci_json layers;
	struct ocre_oci_json value;
	struct ocre_oci_json bundle_size;
	struct ocre_oci_json_position position = {0};

	if (ocre_oci_json_parse(text, size, &document) || !get(&document, "subject", OCRE_OCI_JSON_OBJECT, &value) ||
	    !get_digest(&value, subject) || !get(&document, "layers", OCRE_OCI_JSON_ARRAY, &layers) ||
	    !ocre_oci_json_next(&layers, &position, NULL, &value) || value.type != OCRE_OCI_JSON_OBJECT ||
	    !get_is(&value, "mediaType", OCRE_OCI_SIGNATURE_TYPE) || !get_digest(&value, bundle->digest) ||
	    !get(&value, "size", OCRE_OCI_JSON_NUMBER, &bundle_size) ||
	    ocre_oci_json_number(&bundle_size, &bundle->size) || bundle->size > OCRE_OCI_MAX_SIGNATURE_SIZE) {
		return -1;
	}

	/* Nobody else has to know this type */

	bundle->media = OCRE_OCI_MEDIA_OTHER;

	return 0;
}

/* The list */

int ocre_oci_signatures_add(struct ocre_oci_signatures *signatures, const char *bundle, size_t size)
{
	if (memchr(bundle, '\0', size)) {
		/* This is not JSON */

		return 0;
	}

	for (size_t i = 0; i < signatures->size; i += strlen(signatures->text + i) + 1) {
		if (strlen(signatures->text + i) == size && !memcmp(signatures->text + i, bundle, size)) {
			return 0;
		}
	}

	char *text = realloc(signatures->text, signatures->size + size + 1);

	if (!text) {
		return -1;
	}

	memcpy(text + signatures->size, bundle, size);
	signatures->text = text;
	signatures->size += size + 1;
	signatures->count++;
	text[signatures->size - 1] = '\0';

	return 0;
}

int ocre_oci_signatures_read(const char *images_dir, const char *dir, struct ocre_oci_signatures *signatures)
{
	*signatures = (struct ocre_oci_signatures){0};

	char *path = ocre_util_path("%s/%s/signature", images_dir, dir);

	if (!path) {
		errno = ENOMEM;
		return -1;
	}

	signatures->text = ocre_util_read_file(path, &signatures->size);

	const int saved_errno = errno;

	free(path);

	if (!signatures->text) {
		errno = saved_errno;
		return saved_errno == ENOENT ? 0 : -1;
	}

	for (size_t i = 0; i < signatures->size; i++) {
		signatures->count += !signatures->text[i];
	}

	return 0;
}

void ocre_oci_signatures_free(struct ocre_oci_signatures *signatures)
{
	free(signatures->text);
	*signatures = (struct ocre_oci_signatures){0};
}

/* The check */

/* A number of a signature, without zeros before it */
struct number {
	const uint8_t *data;
	size_t size;
};

/* Read one number of a signature: 0x02, its length, and its bytes, the largest first. It has a zero before it if the
 * first bit would look like a sign, and no other zeros. Returns what follows, or NULL if it is not valid. Zero is not.
 */
static const uint8_t *read_number(const uint8_t *data, const uint8_t *end, struct number *number)
{
	if (end - data < 3 || data[0] != 0x02) {
		return NULL;
	}

	size_t size = data[1];

	data += 2;

	if (!size || size > (size_t)(end - data) || data[0] & 0x80) {
		return NULL;
	}

	if (!data[0]) {
		data++;
		size--;

		if (!size || !(data[0] & 0x80)) {
			return NULL;
		}
	}

	*number = (struct number){.data = data, .size = size};

	return data + size;
}

/* Two numbers in a list: 0x30, and the length of the rest. A length from 128 on has 0x81 before it. */
static bool read_numbers(const uint8_t *data, size_t size, struct number *r, struct number *s)
{
	const uint8_t *end = data + size;
	const size_t header_size = size > 2 && data[1] == 0x81 ? 3 : 2;

	if (size < header_size || data[0] != 0x30 || data[header_size - 1] != size - header_size ||
	    (size - header_size >= 128) != (header_size == 3)) {
		return false;
	}

	data = read_number(data + header_size, end, r);
	data = data ? read_number(data, end, s) : NULL;

	return data == end;
}

/* A signature does not say which type of key has made it, but the size of its larger number does. This can only be
 * wrong once in 2^250 signatures. If it is smaller, it is from P-256. The numbers get the size of the curve. Returns
 * false if this build does not have it.
 */
static bool find_curve(const struct number *r, const struct number *s, enum ocre_platform_ecdsa_curve *curve,
		       uint8_t numbers[2 * OCRE_PLATFORM_ECDSA_MAX_SIZE])
{
	const size_t larger = r->size > s->size ? r->size : s->size;

	*curve = larger > 48 ? OCRE_PLATFORM_ECDSA_P521 : OCRE_PLATFORM_ECDSA_P384;

	const size_t size = ocre_platform_ecdsa_get_size(*curve);

	if (larger <= 32 || larger > size) {
		return false;
	}

	memset(numbers, 0, 2 * size);
	memcpy(numbers + size - r->size, r->data, r->size);
	memcpy(numbers + 2 * size - s->size, s->data, s->size);

	return true;
}

/* The signature is for this text: "DSSEv1", and the type and the content, each with its length before it. Returns 0 on
 * success, -1 on failure.
 */
static int hash_payload(enum ocre_platform_ecdsa_curve curve, const uint8_t *payload, size_t size, uint8_t *hash)
{
	char start[sizeof(PAYLOAD_TYPE) + 40];
	const int len = snprintf(start, sizeof(start), "DSSEv1 %zu " PAYLOAD_TYPE " %zu ", strlen(PAYLOAD_TYPE), size);

	return ocre_platform_ecdsa_hash(curve, start, (size_t)len, payload, size, hash);
}

/* The statement can be about several files */
static bool is_about(const struct ocre_oci_json *statement, const uint8_t *digest)
{
	char hex[2 * OCRE_OCI_DIGEST_SIZE + 1];
	struct ocre_oci_json subjects;
	struct ocre_oci_json subject;
	struct ocre_oci_json digests;
	struct ocre_oci_json_position position = {0};

	for (int i = 0; i < OCRE_OCI_DIGEST_SIZE; i++) {
		snprintf(hex + 2 * i, 3, "%02x", digest[i]);
	}

	if (!get(statement, "subject", OCRE_OCI_JSON_ARRAY, &subjects)) {
		return false;
	}

	while (ocre_oci_json_next(&subjects, &position, NULL, &subject)) {
		if (subject.type == OCRE_OCI_JSON_OBJECT && get(&subject, "digest", OCRE_OCI_JSON_OBJECT, &digests) &&
		    get_is(&digests, "sha256", hex)) {
			return true;
		}
	}

	return false;
}

static uint8_t *decode(const struct ocre_oci_json *object, const char *key, size_t *size)
{
	struct ocre_oci_json value;
	uint8_t *data = NULL;

	errno = 0;

	if (get(object, key, OCRE_OCI_JSON_STRING, &value)) {
		/* base64 has nothing that needs an escape, except a '/', which can have one */

		char *text = malloc(value.size + 1);

		if (text && !ocre_oci_json_copy(&value, text)) {
			data = ocre_util_base64_decode(text, strlen(text), size);
		}

		free(text);
	}

	return data;
}

/* Find the key that has made a signature */
static enum ocre_oci_signature_result find_signer(const uint8_t *signature, size_t size, const uint8_t *payload,
						  size_t payload_size, const struct ocre_oci_keys *keys,
						  const char **name)
{
	struct number r;
	struct number s;
	enum ocre_platform_ecdsa_curve curve;
	uint8_t numbers[2 * OCRE_PLATFORM_ECDSA_MAX_SIZE];
	uint8_t hash[OCRE_PLATFORM_ECDSA_MAX_HASH_SIZE];

	if (!read_numbers(signature, size, &r, &s) || !find_curve(&r, &s, &curve, numbers)) {
		return OCRE_OCI_SIGNED_BY_OTHERS;
	}

	if (hash_payload(curve, payload, payload_size, hash)) {
		return OCRE_OCI_NOT_CHECKED;
	}

	for (size_t i = 0; i < keys->count; i++) {
		if (keys->keys[i].curve != curve) {
			continue;
		}

		switch (ocre_platform_ecdsa_verify(curve, keys->keys[i].point, numbers, hash)) {
			case OCRE_PLATFORM_ECDSA_RIGHT:
				*name = keys->keys[i].name;
				return OCRE_OCI_SIGNED;
			case OCRE_PLATFORM_ECDSA_WRONG:
				break;
			default:
				return OCRE_OCI_NOT_CHECKED;
		}
	}

	return OCRE_OCI_SIGNED_BY_OTHERS;
}

/* Find the key for the signature of a text. The format of the bundle only allows one, and says that everything else has
 * to be refused. This also keeps the number of checks small: each one takes a while on a small device.
 */
static enum ocre_oci_signature_result find_key(const struct ocre_oci_json *envelope, const uint8_t *payload,
					       size_t payload_size, const struct ocre_oci_keys *keys, const char **name)
{
	size_t size;
	struct ocre_oci_json list;
	struct ocre_oci_json entry;
	struct ocre_oci_json second;
	struct ocre_oci_json_position position = {0};

	if (!get(envelope, "signatures", OCRE_OCI_JSON_ARRAY, &list) ||
	    !ocre_oci_json_next(&list, &position, NULL, &entry) || entry.type != OCRE_OCI_JSON_OBJECT ||
	    ocre_oci_json_next(&list, &position, NULL, &second)) {
		return OCRE_OCI_NOT_SIGNED;
	}

	uint8_t *signature = decode(&entry, "sig", &size);

	if (!signature) {
		return errno == ENOMEM ? OCRE_OCI_NOT_CHECKED : OCRE_OCI_NOT_SIGNED;
	}

	const enum ocre_oci_signature_result result = find_signer(signature, size, payload, payload_size, keys, name);

	free(signature);

	return result;
}

static enum ocre_oci_signature_result check_bundle(const char *bundle, const uint8_t *digest,
						   const struct ocre_oci_keys *keys, const char **name)
{
	size_t size;
	enum ocre_oci_signature_result result = OCRE_OCI_NOT_SIGNED;
	struct ocre_oci_json document;
	struct ocre_oci_json envelope;
	struct ocre_oci_json statement;

	if (ocre_oci_json_parse(bundle, strlen(bundle), &document) ||
	    !get(&document, "dsseEnvelope", OCRE_OCI_JSON_OBJECT, &envelope) ||
	    !get_is(&envelope, "payloadType", PAYLOAD_TYPE)) {
		return OCRE_OCI_NOT_SIGNED;
	}

	uint8_t *payload = decode(&envelope, "payload", &size);

	if (!payload) {
		return errno == ENOMEM ? OCRE_OCI_NOT_CHECKED : OCRE_OCI_NOT_SIGNED;
	}

	/* First what it says, because this is fast */

	if (!ocre_oci_json_parse((const char *)payload, size, &statement) &&
	    get_is(&statement, "_type", STATEMENT_TYPE) && get_is(&statement, "predicateType", SIGNED_TYPE) &&
	    is_about(&statement, digest)) {
		result = find_key(&envelope, payload, size, keys, name);
	}

	free(payload);

	return result;
}

enum ocre_oci_signature_result ocre_oci_signatures_check(const struct ocre_oci_signatures *signatures,
							 const uint8_t digest[OCRE_OCI_DIGEST_SIZE],
							 const struct ocre_oci_keys *keys, const char **name)
{
	const char *key;
	enum ocre_oci_signature_result best = OCRE_OCI_NOT_SIGNED;

	for (size_t i = 0; best != OCRE_OCI_SIGNED && i < signatures->size; i += strlen(signatures->text + i) + 1) {
		const enum ocre_oci_signature_result result =
			check_bundle(signatures->text + i, digest, keys, name ? name : &key);

		if (result == OCRE_OCI_NOT_CHECKED) {
			return result;
		}

		best = result < best ? result : best;
	}

	return best;
}

int ocre_oci_signature_explain(enum ocre_oci_signature_result result, struct ocre_error *error)
{
	ocre_error_set(error, OCRE_ERROR_FAILED, "%s",
		       result == OCRE_OCI_NOT_CHECKED
			       ? "The signature cannot be checked. Probably there is not enough memory"
		       : result == OCRE_OCI_SIGNED_BY_OTHERS
			       ? "The image is signed with a key that this Ocre does not trust"
			       : "The image is not signed, and this Ocre only accepts signed images");

	return -1;
}
