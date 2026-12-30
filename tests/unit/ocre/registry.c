/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Images from a registry, and the passwords for it. The registry is in this process, so there is only http. The https
 * part is tested in platform/download.c.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ocre.h>
#include <ocre/platform/config.h>

#include "registry/login.h"
#include "registry/settings.h"
#include "util/base64.h"

#include "fail_alloc.h"
#include "fake_registry.h"
#include "files.h"
#include "oci/store.h"
#include "oci_fixture.h"
#include "ocre_fixture.h"

#define USER_LOGIN "dXNlcjpwYXNz" /* user:pass */

/* The parts of the image: the manifest, the settings and the layer */
#define MANIFEST   "383493baf18cd89ce7b20ca8d0be7b80b01817227a6b6c553ccd407ae2eefd4d"

/* The signature in signed.tar.gz */
#define BUNDLE	   "6286"

static int port;
static struct bytes tar;
static struct ocre_error error;
static struct fake_registry registry;
static char name[128];	 /* Of the image, in the registry */
static char stored[512]; /* What the library has told */
static char old_directory[512];
static int pauses;

/* Between two tries. The test does not wait. */
unsigned int __wrap_sleep(unsigned int seconds)
{
	pauses += (int)seconds;

	return 0;
}

static void write_settings(const char *format)
{
	char text[512];

	snprintf(text, sizeof(text), format, port, port);
	tmp_write("registries", text, strlen(text));
	TEST_ASSERT_EQUAL_INT(0, rename(tmp_path("registries"), CONFIG_OCRE_CONFIG_DIRECTORY "/registries"));
}

void setUp(void)
{
	ocre_fixture_set_up();

	/* The configuration is in a relative directory in this build */

	TEST_ASSERT_NOT_NULL(getcwd(old_directory, sizeof(old_directory)));
	TEST_ASSERT_EQUAL_INT(0, chdir(tmp_dir));
	TEST_ASSERT_EQUAL_INT(0, mkdir("src", 0755));
	TEST_ASSERT_EQUAL_INT(0, mkdir("src/ocre", 0755));
	TEST_ASSERT_EQUAL_INT(0, mkdir("src/ocre/etc", 0755));
	TEST_ASSERT_EQUAL_INT(0, mkdir(CONFIG_OCRE_CONFIG_DIRECTORY, 0755));

	/* There are no logins of the user who runs the tests */

	setenv("HOME", tmp_dir, 1);
	unsetenv("XDG_RUNTIME_DIR");
	unsetenv("http_proxy");

	stored[0] = '\0';
	pauses = 0;
	tar = read_archive("ocre-image.tar.gz");
	registry = (struct fake_registry){.data = (const char *)tar.data, .size = tar.size, .login = USER_LOGIN};
	port = fake_registry_start(&registry);
	snprintf(name, sizeof(name), "127.0.0.1:%d/user/hello:1.0", port);
}

void tearDown(void)
{
	fail_alloc_stop();
	fake_registry_stop();
	bytes_free(&tar);
	ocre_error_clear(&error);
	TEST_ASSERT_EQUAL_INT(0, chdir(old_directory));
	ocre_fixture_tear_down();
}

static void add_stored(void *arg, const char *image, const char *digest)
{
	TEST_ASSERT_EQUAL_PTR(stored, arg);
	snprintf(stored + strlen(stored), sizeof(stored) - strlen(stored), "%s %.11s\n", image ? image : "-", digest);
}

static void add_warning(void *arg, const char *text)
{
	TEST_ASSERT_EQUAL_PTR(stored, arg);
	snprintf(stored + strlen(stored), sizeof(stored) - strlen(stored), "Warning: %s\n", text);
}

static const struct ocre_image_options options = {.loaded = add_stored, .warning = add_warning, .arg = stored};

static int pull(const char *image)
{
	ocre_error_clear(&error);

	return ocre_context_pull_image(context, image, -1, &options, &error);
}

static void ignore_image(void *arg, const struct ocre_image *image)
{
	(void)arg;
	(void)image;
}

static bool has_image(const char *image)
{
	return !ocre_context_get_images(context, image, ignore_image, NULL, NULL);
}

#define ASSERT_PULLED(image) TEST_ASSERT_EQUAL_INT_MESSAGE(0, pull(image), error.text)

#define ASSERT_REFUSED(expected, image)                                                                                \
	do {                                                                                                           \
		TEST_ASSERT_LESS_THAN_INT(0, pull(image));                                                             \
		TEST_ASSERT_EQUAL_STRING(expected, error.text);                                                        \
	} while (0)

#define ASSERT_CREATE_FAILS(expected)                                                                                  \
	do {                                                                                                           \
		TEST_ASSERT_NULL(create());                                                                            \
		TEST_ASSERT_EQUAL_STRING(expected, error.text);                                                        \
	} while (0)

/* The image needs a server, which does not matter here */
static struct ocre_container *create(void)
{
	const struct ocre_container_args arguments = {.no_needs = (const char *[]){"all", NULL}};

	ocre_error_clear(&error);

	return ocre_context_create_container(context, name, "c", true, &arguments, &error);
}

static void assert_log(const char *expected)
{
	TEST_ASSERT_EQUAL_STRING(expected, registry.log);
	registry.log[0] = '\0';
}

/* What a public image needs */
#define ALL_PARTS                                                                                                      \
	"/v2/user/hello/manifests/1.0\n"                                                                               \
	"/v2/user/hello/blobs/8ef1\n"                                                                                  \
	"/v2/user/hello/referrers/3834\n"                                                                              \
	"/v2/user/hello/blobs/a67f\n"

static void test_pull(void)
{
	char expected[256];

	snprintf(expected, sizeof(expected), "%s sha256:3834\n", name);
	ASSERT_PULLED(name);
	TEST_ASSERT_EQUAL_STRING(expected, stored);
	TEST_ASSERT_TRUE(has_image(name));
	assert_log(ALL_PARTS);

	/* If it is already here, only the tag can be another one */

	ASSERT_PULLED(name);
	assert_log("/v2/user/hello/manifests/1.0\n"
		   "/v2/user/hello/referrers/3834\n");

	/* Without the callbacks and the error */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_pull_image(context, name, -1, NULL, NULL));
	registry.status = "404 Not Found";
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_pull_image(context, name, -1, NULL, NULL));
	TEST_ASSERT_TRUE(has_image(name));
}

/* With an index, the right manifest is found by its digest */
static void test_platforms(void)
{
	bytes_free(&tar);
	tar = read_archive("ocre-image-platforms.tar.gz");
	registry.data = (const char *)tar.data;
	registry.size = tar.size;
	ASSERT_PULLED(name);
	assert_log("/v2/user/hello/manifests/1.0\n"
		   "/v2/user/hello/manifests/3834\n"
		   "/v2/user/hello/blobs/8ef1\n"
		   "/v2/user/hello/referrers/1b63\n"
		   "/v2/user/hello/blobs/a67f\n");
}

static void test_digest(void)
{
	snprintf(name, sizeof(name), "127.0.0.1:%d/user/hello@sha256:" MANIFEST, port);
	ASSERT_PULLED(name);
	TEST_ASSERT_EQUAL_STRING("- sha256:3834\n", stored);
	TEST_ASSERT_TRUE(has_image(name));
	TEST_ASSERT_TRUE(has_image("sha256:" MANIFEST));

	/* It is another one now, with a digest that is not right */

	registry.damaged = "3834";
	ASSERT_REFUSED("The data does not match its digest", name);
}

static void test_names(void)
{
	ASSERT_REFUSED("'http://x/a.tar' is a URL, not the name of an image. To load a file from there: ocre load "
		       "http://x/a.tar",
		       "http://x/a.tar");
	ASSERT_REFUSED("There is no local image 'user/hello:1.0'. To download one, give the full name, such as "
		       "ghcr.io/user/hello:1.0",
		       "user/hello:1.0");
	TEST_ASSERT_LESS_THAN_INT(0, pull("ghcr.io/User"));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_pull_image(NULL, name, -1, NULL, NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_pull_image(context, NULL, -1, NULL, NULL));
	assert_log("");
}

/* Docker Hub has another name in the network. Without https, the proxy sees the complete URL. */
static void test_docker_hub(void)
{
	char proxy[64];
	struct ocre_image_options plain = options;

	snprintf(proxy, sizeof(proxy), "http://127.0.0.1:%d", port);
	setenv("http_proxy", proxy, 1);
	plain.plain_http = true;
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_pull_image(context, "docker.io/user/hello", -1, &plain, &error),
				      error.text);
	TEST_ASSERT_EQUAL_STRING("docker.io/user/hello:latest sha256:3834\n", stored);
	TEST_ASSERT_EQUAL_INT(
		0, strncmp(registry.log, "http://registry-1.docker.io/v2/user/hello/manifests/latest\n", 59));
}

static void test_token(void)
{
	registry.access = FAKE_TOKEN;
	ASSERT_PULLED(name);
	assert_log("/v2/user/hello/manifests/1.0\n"
		   "/token?service=the%20registry&scope=repository:user/hello:pull\n"
		   "/v2/user/hello/manifests/1.0 (Bearer good-token)\n"
		   "/v2/user/hello/blobs/8ef1 (Bearer good-token)\n"
		   "/v2/user/hello/referrers/3834 (Bearer good-token)\n"
		   "/v2/user/hello/blobs/a67f (Bearer good-token)\n");

	registry.token = "{\"access_token\":\"good-token\"}";
	ASSERT_PULLED(name);
}

/* A registry can answer anything */
static void test_wrong_token(void)
{
	static const char *const tokens[] = {
		"", "[]", "{\"token\":3}", "{\"token\":\"\"}", "{\"token\":\"a\\r\\nX-Header: b\"}",
	};
	static const char *const challenges[] = {
		"WWW-Authenticate: Bearer",
		"WWW-Authenticate: Bearer service=\"x\"",
		"WWW-Authenticate: Bearer realm",
	};

	registry.access = FAKE_TOKEN;

	for (size_t i = 0; i < sizeof(tokens) / sizeof(tokens[0]); i++) {
		registry.token = tokens[i];
		ASSERT_REFUSED("The registry has sent no token", name);
	}

	for (size_t i = 0; i < sizeof(challenges) / sizeof(challenges[0]); i++) {
		registry.challenge = challenges[i];
		TEST_ASSERT_LESS_THAN_INT(0, pull(name));
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, i ? "does not tell where to get a token" : ""),
					     error.text);
	}

	/* Without any way to log in */

	registry.challenge = "WWW-Authenticate: Digest realm=\"x\"";
	TEST_ASSERT_LESS_THAN_INT(0, pull(name));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "does not exist, or it is private"), error.text);
}

static int log_in(const char *user, const char *password)
{
	char host[64];

	snprintf(host, sizeof(host), "127.0.0.1:%d", port);
	ocre_error_clear(&error);

	return ocre_context_login(context, host, user, password, &error);
}

static void check_private(void)
{
	char missing[256];
	char wrong[256];

	snprintf(missing, sizeof(missing), "'%s' does not exist, or it is private", name);
	snprintf(wrong, sizeof(wrong), "'127.0.0.1:%d' does not accept this user and password", port);

	ASSERT_REFUSED(missing, name);
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_FOUND, error.code);

	/* A wrong password is not saved */

	TEST_ASSERT_LESS_THAN_INT(0, log_in("user", "wrong"));
	TEST_ASSERT_EQUAL_STRING(wrong, error.text);
	ASSERT_REFUSED(missing, name);

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, log_in("user", "pass"), error.text);
	registry.log[0] = '\0';
	ASSERT_PULLED(name);

	/* The password was changed */

	registry.login = "eDp5";
	ASSERT_REFUSED(wrong, name);
	registry.login = USER_LOGIN;

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, log_in(NULL, NULL), error.text);
	ASSERT_REFUSED(missing, name);
	TEST_ASSERT_LESS_THAN_INT(0, log_in(NULL, NULL));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_FOUND, error.code);
}

static void test_private_with_token(void)
{
	registry.access = FAKE_LOGIN;
	check_private();
}

static void test_private_with_password(void)
{
	registry.access = FAKE_BASIC;
	check_private();
}

/* Only the token server gets the password, and the other servers get nothing */
static void test_redirection(void)
{
	char address[64];

	snprintf(address, sizeof(address), "http://localhost:%d/cdn", port);
	registry.access = FAKE_LOGIN;
	registry.redirection = address;
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, log_in("user", "pass"), error.text);
	registry.log[0] = '\0';
	ASSERT_PULLED(name);
	assert_log("/v2/user/hello/manifests/1.0\n"
		   "/token?service=the%20registry&scope=repository:user/hello:pull (Basic " USER_LOGIN ")\n"
		   "/v2/user/hello/manifests/1.0 (Bearer good-token)\n"
		   "/v2/user/hello/blobs/8ef1 (Bearer good-token)\n"
		   "localhost/cdn/blobs/8ef1\n"
		   "/v2/user/hello/referrers/3834 (Bearer good-token)\n"
		   "/v2/user/hello/blobs/a67f (Bearer good-token)\n"
		   "localhost/cdn/blobs/a67f\n");
}

/* A redirection to the same server still needs the token. This one never ends. */
static void test_redirection_loop(void)
{
	registry.access = FAKE_TOKEN;
	registry.redirection = "/v2/again";
	ASSERT_REFUSED("Too many redirections. The maximum is 10", name);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, "/v2/again/blobs/8ef1 (Bearer good-token)\n"), registry.log);
}

static void test_lost_connection(void)
{
	registry.cut = "a67f";
	registry.cuts = 2;
	registry.cut_size = 100;
	ASSERT_PULLED(name);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, " bytes=100-\n"), registry.log);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, " bytes=200-\n"), registry.log);
	TEST_ASSERT_EQUAL_INT(2, pauses);
}

/* It sends all again, and what is already here is skipped */
static void test_lost_connection_without_range(void)
{
	registry.cut = "a67f";
	registry.cuts = 1;
	registry.cut_size = 100;
	registry.ignores_range = true;
	ASSERT_PULLED(name);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, " bytes=100-\n"), registry.log);
}

static void test_connection_is_always_lost(void)
{
	registry.cut = "a67f";
	registry.cuts = 100;
	registry.cut_size = 100;
	TEST_ASSERT_LESS_THAN_INT(0, pull(name));
	TEST_ASSERT_EQUAL_INT(5, pauses);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, " bytes=500-\n"), registry.log);
	TEST_ASSERT_NULL_MESSAGE(strstr(registry.log, " bytes=600-\n"), registry.log);
	TEST_ASSERT_FALSE(has_image(name));

	/* If nothing at all has arrived, it is not this problem */

	registry.cut_size = 0;
	TEST_ASSERT_LESS_THAN_INT(0, pull(name));
	TEST_ASSERT_EQUAL_INT(5, pauses);
}

static void test_status(void)
{
	registry.status = "500 Internal Server Error";
	ASSERT_REFUSED("The server answered with the status 500", name);

	registry.status = "429 Too Many Requests";
	ASSERT_REFUSED("The registry allows no more downloads now. Try again later", name);

	registry.header = "Retry-After: 60\r\n";
	ASSERT_REFUSED("The registry allows no more downloads now. Try again in 60 seconds", name);

	registry.header = "Retry-After: Fri, 31 Dec 1999 23:59:59 GMT\r\n";
	ASSERT_REFUSED("The registry allows no more downloads now. Try again later", name);

	registry.status = NULL;
	registry.header = NULL;
	registry.missing = "a67f";
	ASSERT_REFUSED("The registry has no image for this name anymore", name);
	TEST_ASSERT_EQUAL_INT(0, pauses);
	TEST_ASSERT_FALSE(has_image(name));
}

static void test_wrong_data(void)
{
	registry.damaged = "a67f";
	ASSERT_REFUSED("The data does not match its digest", name);
	registry.damaged = "8ef1";
	ASSERT_REFUSED("The data does not match its digest", name);
	TEST_ASSERT_FALSE(has_image(name));

	/* Without a digest, the manifest can be anything */

	registry.damaged = "3834";
	TEST_ASSERT_LESS_THAN_INT(0, pull(name));
}

static void test_warning(void)
{
	registry.header = "Warning: 299 - \"This \\\"image\\\" is old\"\r\n"
			  "Warning: 199 - \"Another code\"\r\n"
			  "Warning: 299 - no text\r\n"
			  "Warning: 299 - \"\r\n"
			  "Warning: 299 - \"\x1b[31mred\"\r\n";
	ASSERT_PULLED(name);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, strncmp(stored, "Warning: This \"image\" is old\n127.0.0.1:", 39), stored);
}

static void test_mirror(void)
{
	char image[] = "registry.example.com/user/hello:1.0";

	write_settings("# The first one is not here\n\n"
		       "other.example.com=mirror=127.0.0.1:1\n"
		       "registry.example.com=mirror=127.0.0.1:%d/hub\r\n");
	ASSERT_PULLED(image);
	TEST_ASSERT_EQUAL_STRING("registry.example.com/user/hello:1.0 sha256:3834\n", stored);
	assert_log("/v2/hub/user/hello/manifests/1.0\n"
		   "/v2/hub/user/hello/blobs/8ef1\n"
		   "/v2/hub/user/hello/referrers/3834\n"
		   "/v2/hub/user/hello/blobs/a67f\n");
}

/* The mirror does not have it, or does not answer, or loses the connection. Then the real one is asked. */
static void test_mirror_fails(void)
{
	write_settings("127.0.0.1:%d=mirror=localhost:%d/hub\n");
	registry.without_path = "/hub/";
	ASSERT_PULLED(name);
	assert_log("localhost/v2/hub/user/hello/manifests/1.0\n"
		   "/v2/user/hello/manifests/1.0\n"
		   "localhost/v2/hub/user/hello/blobs/8ef1\n"
		   "/v2/user/hello/blobs/8ef1\n"
		   "localhost/v2/hub/user/hello/referrers/3834\n"
		   "localhost/v2/hub/user/hello/manifests/tag-3834\n"
		   "localhost/v2/hub/user/hello/blobs/a67f\n"
		   "/v2/user/hello/blobs/a67f\n");

	write_settings("127.0.0.1:%d=mirror=127.0.0.1:1\n");
	ASSERT_PULLED(name);

	/* The user hears about the real one, which is more important */

	registry.status = "500 Error";
	ASSERT_REFUSED("The server answered with the status 500", name);
}

/* Sign the image, and trust this key. "trusted.pem" is the right one. */
static void use_signed_image(const char *key)
{
	bytes_free(&tar);
	tar = read_archive("signed.tar.gz");
	registry.data = (const char *)tar.data;
	registry.size = tar.size;

	if (key) {
		struct bytes text = read_data(key);

		mkdir(CONFIG_OCRE_CONFIG_DIRECTORY "/trust", 0755);
		tmp_write("key", text.data, text.size);
		TEST_ASSERT_EQUAL_INT(0, rename(tmp_path("key"), CONFIG_OCRE_CONFIG_DIRECTORY "/trust/key.pem"));
		bytes_free(&text);
	}
}

#define NOT_SIGNED "The image is not signed, and this Ocre only accepts signed images"

/* It is asked for before the layers, so an image that is refused costs little */
static void test_signature(void)
{
	use_signed_image("trusted.pem");
	ASSERT_PULLED(name);
	assert_log("/v2/user/hello/manifests/1.0\n"
		   "/v2/user/hello/blobs/8ef1\n"
		   "/v2/user/hello/referrers/3834\n"
		   "/v2/user/hello/manifests/a6b6\n"
		   "/v2/user/hello/blobs/" BUNDLE "\n"
		   "/v2/user/hello/blobs/a67f\n");

	/* It is here now */

	ASSERT_PULLED(name);
	assert_log("/v2/user/hello/manifests/1.0\n");
	TEST_ASSERT_NOT_NULL(create());
}

static void test_signature_of_old_registry(void)
{
	use_signed_image("trusted.pem");
	registry.has_no_referrers = true;
	ASSERT_PULLED(name);
	assert_log("/v2/user/hello/manifests/1.0\n"
		   "/v2/user/hello/blobs/8ef1\n"
		   "/v2/user/hello/referrers/3834\n"
		   "/v2/user/hello/manifests/tag-3834\n"
		   "/v2/user/hello/manifests/a6b6\n"
		   "/v2/user/hello/blobs/" BUNDLE "\n"
		   "/v2/user/hello/blobs/a67f\n");
}

static void test_wrong_signature(void)
{
	use_signed_image("other.pem");
	ASSERT_REFUSED("The image is signed with a key that this Ocre does not trust", name);
	TEST_ASSERT_NULL_MESSAGE(strstr(registry.log, "a67f"), registry.log);
	TEST_ASSERT_FALSE(has_image(name));

	/* It is not possible to know if it is signed */

	use_signed_image("trusted.pem");
	registry.missing = "a6b6";
	ASSERT_REFUSED("The registry has no image for this name anymore", name);
	registry.missing = NULL;
	registry.damaged = BUNDLE;
	ASSERT_REFUSED("The data does not match its digest", name);
	registry.damaged = NULL;

	bytes_free(&tar);
	tar = read_archive("ocre-image.tar.gz");
	registry.data = (const char *)tar.data;
	registry.size = tar.size;
	ASSERT_REFUSED(NOT_SIGNED, name);
	registry.has_no_referrers = true;
	ASSERT_REFUSED(NOT_SIGNED, name);
	TEST_ASSERT_FALSE(has_image(name));
}

/* Somebody signs an image that is already here, or the key comes later */
static void test_later_signature(void)
{
	ASSERT_PULLED(name);
	use_signed_image("trusted.pem");
	ASSERT_CREATE_FAILS(NOT_SIGNED);
	registry.log[0] = '\0';
	ASSERT_PULLED(name);
	assert_log("/v2/user/hello/manifests/1.0\n"
		   "/v2/user/hello/referrers/3834\n"
		   "/v2/user/hello/manifests/a6b6\n"
		   "/v2/user/hello/blobs/" BUNDLE "\n");
	TEST_ASSERT_NOT_NULL(create());
	TEST_ASSERT_EQUAL_INT(
		0, ocre_context_remove_container(context, ocre_context_get_container_by_id(context, "c", NULL), NULL));

	/* Without this key, the image is still here, but nobody can use it anymore */

	use_signed_image("other.pem");
	ASSERT_CREATE_FAILS("The image is signed with a key that this Ocre does not trust");
	ASSERT_REFUSED("The image is signed with a key that this Ocre does not trust", name);
	TEST_ASSERT_TRUE(has_image(name));
}

/* A mirror can have the image, but not its signature. Then the registry itself is important, but only with a key. */
static void test_signature_not_in_mirror(void)
{
	use_signed_image(NULL);
	write_settings("127.0.0.1:%d=mirror=localhost:%d/hub\n");
	registry.without_path = "/hub/user/hello/referrers";
	registry.has_no_referrers = false;
	ASSERT_PULLED(name);
	TEST_ASSERT_NULL_MESSAGE(strstr(registry.log, "\n/v2/user/hello/referrers"), registry.log);
	use_signed_image("trusted.pem");
	ASSERT_PULLED(name);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, "\n/v2/user/hello/referrers"), registry.log);
}

static void test_signature_without_memory(void)
{
	int rc = -1;

	use_signed_image("trusted.pem");

	for (int i = 1; rc; i++) {
		fail_alloc_start(i);
		rc = pull(name);

		if (!fail_alloc_stop()) {
			TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, error.text);
		} else if (rc) {
			TEST_ASSERT_NOT_NULL(error.text);
			TEST_ASSERT_FALSE(has_image(name));
		}
	}
}

static void test_settings(void)
{
	static const char *const invalid[] = {
		"docker.io",
		"docker.io=",
		"=plain-http",
		"docker.io=mirror",
		"docker.io=mirror=",
		"docker.io=ca=",
		"docker.io=plain-http=1",
		"docker.io=other",
		"docker.io=plain-http,",
		"docker.io=mirror=/x",
	};
	char text[256];
	struct ocre_registry_settings settings;

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		snprintf(text, sizeof(text), "# %%d %%d\n%s\n", invalid[i]);
		write_settings(text);
		snprintf(text, sizeof(text),
			 "Line 2 of '" CONFIG_OCRE_CONFIG_DIRECTORY "/registries' is not valid: '%s'", invalid[i]);
		ASSERT_REFUSED(text, name);
	}

	tmp_write("a,b.pem", "first", 5);
	tmp_write("c.pem", "second", 6);
	write_settings("x:%d=plain-http,ca=a\\,b.pem,ca=c.pem,mirror=y.z/p\ny:1=ca=missing.pem");
	snprintf(text, sizeof(text), "x:%d", port);
	TEST_ASSERT_EQUAL_INT(0, ocre_registry_settings_read(CONFIG_OCRE_CONFIG_DIRECTORY, text, &settings, &error));
	TEST_ASSERT_TRUE(settings.plain_http);
	TEST_ASSERT_EQUAL_STRING("first\nsecond", settings.certificates);
	TEST_ASSERT_EQUAL_STRING("y.z/p", settings.mirror);
	ocre_registry_settings_clear(&settings);

	ocre_error_clear(&error);
	TEST_ASSERT_LESS_THAN_INT(0,
				  ocre_registry_settings_read(CONFIG_OCRE_CONFIG_DIRECTORY, "y:1", &settings, &error));
	TEST_ASSERT_EQUAL_STRING("Failed to read the certificates 'missing.pem': No such file or directory",
				 error.text);
	ocre_registry_settings_clear(&settings);
	ocre_error_clear(&error);

	/* It is there, but it is something else */

	TEST_ASSERT_EQUAL_INT(0, unlink(CONFIG_OCRE_CONFIG_DIRECTORY "/registries"));
	TEST_ASSERT_EQUAL_INT(0, mkdir(CONFIG_OCRE_CONFIG_DIRECTORY "/registries", 0755));
	TEST_ASSERT_LESS_THAN_INT(0, pull(name));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "Failed to read '"), error.text);
}

/* The files of Docker and Podman are only read */
static void test_login_files(void)
{
	struct stat st;
	static const char docker[] =
		"{\"auths\":{\"https://index.docker.io/v1/\":{\"auth\":\"YTpi\"},"
		"\"both.io\":{\"auth\":\"YTpi\"},\"helper.io\":{},\"bad.io\":{\"auth\":\"a\\nb\"}},"
		"\"credsStore\":\"x\"}";
	static const char podman[] =
		"{\"auths\":{\"both.io\":{\"auth\":\"Yzpk\"},\"quay.io/user\":{\"auth\":\"Yzpk\"}}}";
	static const struct {
		const char *host;
		const char *login;
	} expected[] = {
		{"docker.io", "YTpi"}, {"both.io", "Yzpk"}, {"helper.io", NULL},
		{"bad.io", NULL},      {"quay.io", NULL},   {"other.io", NULL},
	};

	tmp_mkdir(".docker");
	tmp_mkdir("run");
	tmp_mkdir("run/containers");
	tmp_write(".docker/config.json", docker, strlen(docker));
	tmp_write("run/containers/auth.json", podman, strlen(podman));
	setenv("XDG_RUNTIME_DIR", tmp_path("run"), 1);

	for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
		char *login = ocre_registry_login_find(tmp_dir, expected[i].host);

		if (expected[i].login) {
			TEST_ASSERT_EQUAL_STRING_MESSAGE(expected[i].login, login, expected[i].host);
		} else {
			TEST_ASSERT_NULL_MESSAGE(login, expected[i].host);
		}

		free(login);
	}

	/* Ours is the first one, and nobody else can read it */

	TEST_ASSERT_EQUAL_INT(0, ocre_registry_login_save(tmp_dir, "both.io", "ZTpm", &error));
	TEST_ASSERT_EQUAL_INT(0, ocre_registry_login_save(tmp_dir, "a.io", "ZTpm", &error));
	TEST_ASSERT_EQUAL_INT(0, ocre_registry_login_save(tmp_dir, "both.io", "Zzpo", &error));
	TEST_ASSERT_EQUAL_INT(0, stat(tmp_path("auth.json"), &st));
	TEST_ASSERT_EQUAL_INT(0600, st.st_mode & 0777);

	char *login = ocre_registry_login_find(tmp_dir, "both.io");

	TEST_ASSERT_EQUAL_STRING("Zzpo", login);
	free(login);

	/* A damaged file is not replaced, because somebody could have written it */

	tmp_write("auth.json", "{\"auths\":[]}", 12);
	TEST_ASSERT_LESS_THAN_INT(0, ocre_registry_login_save(tmp_dir, "a.io", "ZTpm", &error));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "Failed to read '"), error.text);
}

static void test_login_arguments(void)
{
	static const char *const invalid[] = {"", "ghcr", "ghcr.io/user", "https://ghcr.io", "ghcr.io\nx", "GHCR"};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_LESS_THAN_INT(0, ocre_context_login(context, invalid[i], "a", "b", &error));
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "is not the name of a registry"), error.text);
		ocre_error_clear(&error);
	}

	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_login(NULL, "ghcr.io", "a", "b", NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_login(context, NULL, "a", "b", NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_login(context, "ghcr.io", "a", NULL, NULL));
	assert_log("");
}

static void test_base64(void)
{
	static const char *const texts[][2] = {
		{"", ""},	 {"f", "Zg=="},	       {"fo", "Zm8="},
		{"foo", "Zm9v"}, {"foob", "Zm9vYg=="}, {"\xff\xef\xbe", "/+++"},
	};
	static const char *const invalid[] = {"Z", "Zg=", "Zg==Zg==", "Z===", "Zm 9", "====", "Zm9v\n"};
	size_t size;

	for (size_t i = 0; i < sizeof(texts) / sizeof(texts[0]); i++) {
		char *encoded = ocre_util_base64_encode(texts[i][0], strlen(texts[i][0]));
		uint8_t *decoded = ocre_util_base64_decode(texts[i][1], strlen(texts[i][1]), &size);

		TEST_ASSERT_EQUAL_STRING(texts[i][1], encoded);
		TEST_ASSERT_EQUAL_STRING(texts[i][0], decoded);
		TEST_ASSERT_EQUAL_size_t(strlen(texts[i][0]), size);
		free(encoded);
		free(decoded);
	}

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		TEST_ASSERT_NULL_MESSAGE(ocre_util_base64_decode(invalid[i], strlen(invalid[i]), &size), invalid[i]);
	}
}

static void test_without_memory(void)
{
	bool failed = true;

	registry.access = FAKE_LOGIN;
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, log_in("user", "pass"), error.text);
	write_settings("127.0.0.1:%d=mirror=127.0.0.1:%d/hub\n");
	registry.without_path = "/hub/";

	for (int n = 1; failed; n++) {
		fail_alloc_start(n);

		const int rc = pull(name);

		failed = fail_alloc_stop();
		TEST_ASSERT_TRUE_MESSAGE(failed || !rc, error.text);
		TEST_ASSERT_EQUAL_INT(!rc, has_image(name));

		if (!rc && failed) {
			TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, name, NULL));
		}

		/* If only the end has no memory, the image is there, but its hidden directory stays until the next
		 * start */

		TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_clean(tmp_path("images"), true));

		registry.log[0] = '\0';
	}

	failed = true;

	for (int n = 1; failed; n++) {
		fail_alloc_start(n);

		const int rc = log_in("user", "pass");

		failed = fail_alloc_stop();
		TEST_ASSERT_TRUE(failed || !rc);
	}
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_pull);
	RUN_TEST(test_platforms);
	RUN_TEST(test_digest);
	RUN_TEST(test_names);
	RUN_TEST(test_docker_hub);
	RUN_TEST(test_token);
	RUN_TEST(test_wrong_token);
	RUN_TEST(test_private_with_token);
	RUN_TEST(test_private_with_password);
	RUN_TEST(test_redirection);
	RUN_TEST(test_redirection_loop);
	RUN_TEST(test_lost_connection);
	RUN_TEST(test_lost_connection_without_range);
	RUN_TEST(test_connection_is_always_lost);
	RUN_TEST(test_status);
	RUN_TEST(test_wrong_data);
	RUN_TEST(test_warning);
	RUN_TEST(test_mirror);
	RUN_TEST(test_mirror_fails);
	RUN_TEST(test_signature);
	RUN_TEST(test_signature_of_old_registry);
	RUN_TEST(test_wrong_signature);
	RUN_TEST(test_later_signature);
	RUN_TEST(test_signature_not_in_mirror);
	RUN_TEST(test_signature_without_memory);
	RUN_TEST(test_settings);
	RUN_TEST(test_login_files);
	RUN_TEST(test_login_arguments);
	RUN_TEST(test_base64);
	RUN_TEST(test_without_memory);
	return UNITY_END();
}
