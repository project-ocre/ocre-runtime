/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* The encryption of the firmware, with the part that it does not need: the client. So a test on a board can have both
 * ends. Everything else is the code under test.
 */

#include <ocre/platform/tls.h>

#define ocre_platform_tls_open open_end_of_server

static struct ocre_platform_tls *open_end_of_server(int socket, const struct ocre_platform_tls_key *key,
						    ocre_platform_tls_find_t find, void *arg);

#include "../../../src/platform/common/tls_mbedtls.c"

#undef ocre_platform_tls_open

struct ocre_platform_tls *ocre_platform_tls_open(int socket, const struct ocre_platform_tls_key *key,
						 ocre_platform_tls_find_t find, void *arg)
{
	if (!key) {
		return open_end_of_server(socket, key, find, arg);
	}

	struct ocre_platform_tls *tls = calloc(1, sizeof(*tls));

	if (!tls) {
		return NULL;
	}

	tls->socket = socket;
	mbedtls_ssl_config_init(&tls->config);
	mbedtls_ssl_init(&tls->ssl);

	if (psa_crypto_init() != PSA_SUCCESS ||
	    mbedtls_ssl_config_defaults(&tls->config, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
					MBEDTLS_SSL_PRESET_DEFAULT)) {
		ocre_platform_tls_close(tls);
		return NULL;
	}

#if MBEDTLS_VERSION_NUMBER < 0x04000000
	mbedtls_ssl_conf_rng(&tls->config, get_random, NULL);
#endif

	mbedtls_ssl_conf_min_tls_version(&tls->config, MBEDTLS_SSL_VERSION_TLS1_3);
	mbedtls_ssl_conf_max_tls_version(&tls->config, MBEDTLS_SSL_VERSION_TLS1_3);
	mbedtls_ssl_conf_tls13_key_exchange_modes(&tls->config, MBEDTLS_SSL_TLS1_3_KEY_EXCHANGE_MODE_PSK_EPHEMERAL);
	mbedtls_ssl_conf_ciphersuites(&tls->config, ciphers);

	if (mbedtls_ssl_conf_psk(&tls->config, key->key, sizeof(key->key), (const unsigned char *)key->name,
				 strlen(key->name)) ||
	    mbedtls_ssl_setup(&tls->ssl, &tls->config)) {
		ocre_platform_tls_close(tls);
		return NULL;
	}

	mbedtls_ssl_set_bio(&tls->ssl, tls, send_data, receive_data, NULL);

	return tls;
}
