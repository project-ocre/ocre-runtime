/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Images from a registry, and the passwords for it. The registry is in this process, so there is only http. The https
 * part is tested in platform/download.c.
 */

#define _GNU_SOURCE

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ocre.h>
#include <ocre/platform/config.h>
#include <ocre/platform/download.h>

#include "registry/login.h"
#include "registry/settings.h"
#include "util/base64.h"

#include "fail_alloc.h"
#include "fake_registry.h"
#include "files.h"
#include "oci/keys.h"
#include "oci/store.h"
#include "oci_fixture.h"
#include "ocre_fixture.h"
#include "skipped.h"
#include "thread_value.h"

#define USER_LOGIN "dXNlcjpwYXNz" /* user:pass */

/* The parts of the image: the manifest, the settings and the layer */
#define MANIFEST   "383493baf18cd89ce7b20ca8d0be7b80b01817227a6b6c553ccd407ae2eefd4d"

/* The signature in signed.tar.gz */
#define BUNDLE	   "94fe"

static int port;
static struct bytes tar;
static struct bytes more; /* Another file of the registry */
static struct ocre_error error;
static struct fake_registry registry;
static char name[128];	  /* Of the image, in the registry */
static char stored[1024]; /* What the library has told */
static int pauses;

/* Between two tries. The test does not wait. */
unsigned int __wrap_sleep(unsigned int seconds)
{
	pauses += (int)seconds;

	return 0;
}

/* What is in the URL of the download for which the server is too slow, and how often it was tried. The test does not
 * wait for that.
 */
static const char *slow_url;
static int slow_downloads;

int __real_ocre_platform_download(struct ocre_platform_downloads *downloads,
				  const struct ocre_platform_request *request, struct ocre_error *problem);

int __wrap_ocre_platform_download(struct ocre_platform_downloads *downloads,
				  const struct ocre_platform_request *request, struct ocre_error *problem)
{
	if (!slow_url || !strstr(request->url, slow_url)) {
		return __real_ocre_platform_download(downloads, request, problem);
	}

	slow_downloads++;
	ocre_error_set(problem, OCRE_ERROR_FAILED, "too slow");

	return OCRE_PLATFORM_DOWNLOAD_TOO_SLOW;
}

/* The hidden directory of a download is there only as long as it runs */
static void assert_nothing_left(void)
{
	const struct dirent *entry;

	/* This can also be while the allocations of the library fail */

	fail_alloc_pause(true);

	DIR *directory = opendir(tmp_path("images"));

	TEST_ASSERT_NOT_NULL(directory);

	while ((entry = readdir(directory))) {
		TEST_ASSERT_NULL_MESSAGE(strstr(entry->d_name, "load"), entry->d_name);
	}

	closedir(directory);
	fail_alloc_pause(false);
}

struct ocre_platform_downloads *__real_ocre_platform_downloads_open(struct ocre_error *problem);

/* Before this, a signal ends the process at once, so there must be nothing to clean up */
struct ocre_platform_downloads *__wrap_ocre_platform_downloads_open(struct ocre_error *problem)
{
	assert_nothing_left();

	return __real_ocre_platform_downloads_open(problem);
}

/* Two threads change the logins: the second one comes when the first one is about to write. Then it has to wait, or it
 * is already done.
 */
static thread_value is_second;
static bool second_is_waiting;
static sem_t second_arrived;
static pthread_t second;
static void *(*second_function)(void *arg);

int __real_pthread_mutex_lock(pthread_mutex_t *mutex);

int __wrap_pthread_mutex_lock(pthread_mutex_t *mutex)
{
	if (thread_value_get(&is_second) && !second_is_waiting) {
		second_is_waiting = true;
		sem_post(&second_arrived);
	}

	return __real_pthread_mutex_lock(mutex);
}

int __real_fsync(int fd);

int __wrap_fsync(int fd)
{
	if (second_function) {
		void *(*function)(void *arg) = second_function;

		second_function = NULL;
		TEST_ASSERT_EQUAL_INT(0, pthread_create(&second, NULL, function, NULL));
		sem_wait(&second_arrived);
	}

	return __real_fsync(fd);
}

static void write_settings(const char *format)
{
	char text[512];

	snprintf(text, sizeof(text), format, port, port);
	tmp_write(CONFIG_FILE("registries"), text, strlen(text));
}

void setUp(void)
{
	ocre_fixture_set_up();

	config_directory_create();

	/* There are no logins of the user who runs the tests */

	setenv("HOME", tmp_dir, 1);
	unsetenv("XDG_RUNTIME_DIR");
	unsetenv("http_proxy");

	ocre_oci_keys_require(false);
	stored[0] = '\0';
	pauses = 0;
	slow_url = NULL;
	slow_downloads = 0;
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
	bytes_free(&more);
	ocre_error_clear(&error);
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

/* On Linux, the signatures are kept for "ocre save". On a board, a question takes longer, so without a key, the
 * registry is not asked for them.
 */
#ifdef OCRE_TEST_BOARD_DIRECTORY
#define IF_KEPT(line) ""
#else
#define IF_KEPT(line) line
#endif

/* What a public image needs */
#define ALL_PARTS                                                                                                      \
	"/v2/user/hello/manifests/1.0\n"                                                                               \
	"/v2/user/hello/blobs/8ef1\n" IF_KEPT("/v2/user/hello/referrers/3834\n") "/v2/user/hello/blobs/a67f\n"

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
	assert_log("/v2/user/hello/manifests/1.0\n" IF_KEPT("/v2/user/hello/referrers/3834\n"));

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
	assert_log(
		"/v2/user/hello/manifests/1.0\n"
		"/v2/user/hello/manifests/3834\n"
		"/v2/user/hello/blobs/8ef1\n" IF_KEPT("/v2/user/hello/referrers/1b63\n") "/v2/user/hello/blobs/a67f\n");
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

static void assert_completed(const char *settings, const char *image, const char *expected)
{
	char *full_name = NULL;

	write_settings(settings);

	const int rc = ocre_registry_complete_name(CONFIG_DIRECTORY, image, &full_name, &error);

	TEST_ASSERT_EQUAL_INT_MESSAGE(expected ? 1 : 0, rc, image);

	if (expected) {
		TEST_ASSERT_EQUAL_STRING(expected, full_name);
	} else {
		TEST_ASSERT_NULL(full_name);
	}

	free(full_name);
}

static void test_complete_name(void)
{
	static const char *const never[] = {
		"ghcr.io/user/hello", "localhost/hello", "localhost:5000/hello", "sha256:" MANIFEST, "Hello", "",
	};

	assert_completed("", "hello", NULL);
	assert_completed("docker.io=plain-http\n", "hello", NULL);
	assert_completed("docker.io=default\n", "hello", "docker.io/library/hello");
	assert_completed("docker.io=default\n", "hello:1.0", "docker.io/library/hello:1.0");
	assert_completed("docker.io=default\n", "user/hello", "docker.io/user/hello");
	assert_completed("docker.io=default=user\n", "hello", "docker.io/user/hello");
	assert_completed("a.b=plain-http\nghcr.io=plain-http,default\n", "hello", "ghcr.io/hello");
	assert_completed("ghcr.io=default=project-ocre/samples\n", "hello:0.9",
			 "ghcr.io/project-ocre/samples/hello:0.9");

	for (size_t i = 0; i < sizeof(never) / sizeof(never[0]); i++) {
		assert_completed("docker.io=default\n", never[i], NULL);
	}
}

static void test_two_default_registries(void)
{
	char *full_name = NULL;

	write_settings("docker.io=default\nghcr.io=default=user\n");
	TEST_ASSERT_LESS_THAN_INT(0, ocre_registry_complete_name(CONFIG_DIRECTORY, "hello", &full_name, &error));
	TEST_ASSERT_NULL(full_name);
	TEST_ASSERT_EQUAL_STRING("Both 'docker.io' and 'ghcr.io' are the default registry", error.text);

	/* Also for a name that does not need it, because the file is wrong */

	ASSERT_REFUSED("Both 'docker.io' and 'ghcr.io' are the default registry", name);

	/* But not for an image that is here, if the user gives its digest or its exact name */

	write_settings("");
	ASSERT_PULLED(name);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_tag_image(context, name, "hello:1.0", &error));
	write_settings("docker.io=default\nghcr.io=default=user\n");
	TEST_ASSERT_TRUE(has_image("sha256:" MANIFEST));
	TEST_ASSERT_TRUE(has_image("hello@sha256:" MANIFEST));
	TEST_ASSERT_TRUE(has_image("hello:1.0"));
	TEST_ASSERT_FALSE(has_image("hello:2.0"));
}

/* The image has the full name, and it is found with the short one */
static void test_default_registry(void)
{
	const struct ocre_image_options before_a_container = {.if_registry = true, .loaded = add_stored, .arg = stored};

	/* Without one, there is nothing to download before a container is created */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_pull_image(context, "hello:1.0", -1, &before_a_container, &error));
	assert_log("");

	write_settings("127.0.0.1:%d=default=user\n");
	ASSERT_PULLED("hello:1.0");
	TEST_ASSERT_TRUE(has_image(name));
	TEST_ASSERT_TRUE(has_image("hello:1.0"));
	TEST_ASSERT_FALSE(has_image("hello:2.0"));

	/* It is asked for again, because the name belongs to the registry */

	registry.status = "500 Error";
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_pull_image(context, "hello:1.0", -1, &before_a_container, &error));
	ocre_error_clear(&error);

	/* But not if the user has given this name to an image */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_tag_image(context, name, "hello:1.0", &error));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_pull_image(context, "hello:1.0", -1, &before_a_container, &error));

	/* It is not a success if nobody knows whether the image is here */

	TEST_ASSERT_EQUAL_INT(0, rename(tmp_path("images/names"), tmp_path("names")));
	tmp_mkdir("images/names");
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_pull_image(context, "hello:1.0", -1, &before_a_container, &error));
	TEST_ASSERT_EQUAL(OCRE_ERROR_FAILED, error.code);
	ocre_error_clear(&error);
	TEST_ASSERT_EQUAL_INT(0, rmdir(tmp_path("images/names")));
	TEST_ASSERT_EQUAL_INT(0, rename(tmp_path("names"), tmp_path("images/names")));

	/* This removes the name of the user, and then the one of the registry */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, "hello:1.0", &error));
	TEST_ASSERT_TRUE(has_image(name));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, "hello:1.0", &error));
	TEST_ASSERT_FALSE(has_image(name));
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
	TEST_ASSERT_EQUAL_STRING_LEN(
#ifdef __NuttX__
		"http://registry-1.docker.io:80/v2/user/hello/manifests/latest\n", registry.log, 62);
#else
		"http://registry-1.docker.io/v2/user/hello/manifests/latest\n", registry.log, 59);
#endif
}

static void test_token(void)
{
	registry.access = FAKE_TOKEN;
	ASSERT_PULLED(name);
	assert_log("/v2/user/hello/manifests/1.0\n"
		   "/token?service=the%20registry&scope=repository:user/hello:pull\n"
		   "/v2/user/hello/manifests/1.0 (Bearer good-token)\n"
		   "/v2/user/hello/blobs/8ef1 (Bearer good-token)\n" IF_KEPT(
			   "/v2/user/hello/referrers/3834 (Bearer good-token)\n") "/v2/user/hello/blobs/a67f (Bearer "
										  "good-token)\n");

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
		   "localhost/cdn/blobs/8ef1\n" IF_KEPT(
			   "/v2/user/hello/referrers/3834 (Bearer good-token)\n") "/v2/user/hello/blobs/a67f (Bearer "
										  "good-token)\n"
										  "localhost/cdn/blobs/a67f\n");
}

/* The storage can have several servers, and the program must only arrive once */
static void test_several_redirections(void)
{
	char address[64];

	snprintf(address, sizeof(address), "http://localhost:%d/cdn", port);
	registry.redirection = address;
	registry.cdn_redirections = 2;
	ASSERT_PULLED(name);
	TEST_ASSERT_EQUAL_INT(0, registry.cdn_redirections);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, "localhost/cdn/blobs/8ef1\nlocalhost/cdn/next/blobs/8ef1\n"
							  "localhost/cdn/next/blobs/8ef1\n"),
				     registry.log);
}

/* A registry on this computer needs no encryption, but the server that wants the password can be anywhere. Nothing
 * may be sent there. The second one only looks like this computer.
 */
static void test_token_without_encryption(void)
{
	static const char *const servers[] = {"192.0.2.1", "localhost:80@192.0.2.1", "[::1]@192.0.2.1",
					      "localhost.example"};
	char challenge[256];

	registry.access = FAKE_LOGIN;
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, log_in("user", "pass"), error.text);
	registry.challenge = challenge;

	for (size_t i = 0; i < sizeof(servers) / sizeof(servers[0]); i++) {
		snprintf(challenge, sizeof(challenge), "WWW-Authenticate: Bearer realm=\"http://%s/token\"",
			 servers[i]);
		ASSERT_REFUSED("The registry wants the login without encryption, which is not allowed", name);
	}
}

/* On this computer, it can have the usual port, which is not in the URL */
static void test_local_token_without_port(void)
{
	static const char *const servers[] = {"localhost", "127.0.0.1", "[::1]", "[::1]:80", "LOCALHOST:80"};
	char challenge[256];

	registry.access = FAKE_LOGIN;
	registry.challenge = challenge;
	slow_url = "/token";

	for (size_t i = 0; i < 2 * sizeof(servers) / sizeof(servers[0]); i++) {
		snprintf(challenge, sizeof(challenge), "WWW-Authenticate: Bearer realm=\"http://%s/token%s\"",
			 servers[i / 2], i % 2 ? "?a=b" : "");
		slow_downloads = 0;
		TEST_ASSERT_LESS_THAN_INT(0, pull(name));
		TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, slow_downloads, error.text);
	}
}

/* The storage says where to send the password. Nobody does that, or every server to which a registry redirects could
 * get it.
 */
static void test_storage_wants_password(void)
{
	char address[64];
	char bearer[128];

	snprintf(address, sizeof(address), "http://localhost:%d/cdn", port);
	snprintf(bearer, sizeof(bearer), "WWW-Authenticate: Bearer realm=\"http://localhost:%d/stolen\"\r\n", port);
	registry.access = FAKE_LOGIN;
	registry.redirection = address;
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, log_in("user", "pass"), error.text);

	for (int i = 0; i < 2; i++) {
		registry.cdn_header = i ? "WWW-Authenticate: Basic realm=\"x\"\r\n" : bearer;
		registry.log[0] = '\0';
		ASSERT_REFUSED("The server answered with the status 401", name);
		assert_log("/v2/user/hello/manifests/1.0\n"
			   "/token?service=the%20registry&scope=repository:user/hello:pull (Basic " USER_LOGIN ")\n"
			   "/v2/user/hello/manifests/1.0 (Bearer good-token)\n"
			   "/v2/user/hello/blobs/8ef1 (Bearer good-token)\n"
			   "localhost/cdn/blobs/8ef1\n");
	}
}

/* A redirection to the same server still needs the token. This one never ends. */
static void test_redirection_loop(void)
{
	registry.access = FAKE_TOKEN;
	registry.redirection = "/v2/again";
	ASSERT_REFUSED("Too many redirections. The maximum is 10", name);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, "/v2/again/blobs/8ef1 (Bearer good-token)\n"), registry.log);
}

/* Sign the image, and trust this key. "trusted.pem" is the right one. */
static void use_signed_image(const char *key)
{
	bytes_free(&tar);
	tar = read_archive("signed.tar.gz");
	registry.data = (const char *)tar.data;
	registry.size = tar.size;

	if (key) {
		ocre_oci_keys_require(true);

		struct bytes text = read_data(key);

		mkdir(tmp_path(CONFIG_FILE("trust")), 0755);
		tmp_write(CONFIG_FILE("trust/key.pem"), text.data, text.size);
		bytes_free(&text);
	}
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

	/* The same if nothing of this part has arrived */

	registry.cut_size = 0;
	TEST_ASSERT_LESS_THAN_INT(0, pull(name));
	TEST_ASSERT_EQUAL_INT(10, pauses);
}

/* Each part is a new request, so the connection can also be lost before its first byte, or before any answer */
static void test_lost_before_the_first_byte(void)
{
	registry.cut = "a67f";
	registry.cuts = 1;
	registry.hang_ups = 2;
	ASSERT_PULLED(name);
	TEST_ASSERT_EQUAL_INT(3, pauses);
	TEST_ASSERT_NULL_MESSAGE(strstr(registry.log, "bytes="), registry.log);
}

/* The documents are asked for with their name, and not in parts. So they start again. */
static void test_lost_documents(void)
{
	registry.cut = "3834";
	registry.cuts = 1;
	registry.cut_size = 100;
	registry.hang_ups = 1;
	registry.lost_lists = 2;
	use_signed_image("trusted.pem");
	ASSERT_PULLED(name);
	assert_log("/v2/user/hello/manifests/1.0\n"
		   "/v2/user/hello/manifests/1.0\n"
		   "/v2/user/hello/manifests/1.0\n"
		   "/v2/user/hello/blobs/8ef1\n"
		   "/v2/user/hello/referrers/3834\n"
		   "/v2/user/hello/referrers/3834\n"
		   "/v2/user/hello/referrers/3834\n"
		   "/v2/user/hello/manifests/e359\n"
		   "/v2/user/hello/blobs/" BUNDLE "\n"
		   "/v2/user/hello/blobs/a67f\n");
	TEST_ASSERT_EQUAL_INT(4, pauses);

	/* Not forever */

	registry.hang_ups = 100;
	TEST_ASSERT_LESS_THAN_INT(0, pull(name));
	TEST_ASSERT_EQUAL_INT(9, pauses);
}

/* All of the data is here, so it does not matter how the connection has ended */
static void test_lost_after_the_last_byte(void)
{
	registry.no_end = "a67f";
	ASSERT_PULLED(name);
	assert_log(ALL_PARTS);
	TEST_ASSERT_EQUAL_INT(0, pauses);

	/* But the digest has to be right */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, name, NULL));
	registry.damaged = "a67f";
	ASSERT_REFUSED("The data does not match its digest", name);
}

/* The server had enough time already */
static void test_too_slow(void)
{
	slow_url = "a67f";
	ASSERT_REFUSED("too slow", name);
	TEST_ASSERT_EQUAL_INT(1, slow_downloads);
	TEST_ASSERT_EQUAL_INT(0, pauses);
}

static void test_wrong_size(void)
{
	/* The size of the layer in the manifest is one byte more than it has */

	char *manifest = memmem(tar.data, tar.size, "\"layers\"", strlen("\"layers\""));

	TEST_ASSERT_NOT_NULL(manifest);

	char *size = strstr(manifest, "\"size\"");

	TEST_ASSERT_NOT_NULL(size);
	size += strcspn(size, "0123456789");
	size += strspn(size, "0123456789") - 1;
	TEST_ASSERT_NOT_EQUAL('9', *size);
	++*size;
	ASSERT_REFUSED("The registry has another size for a part of the image than its manifest", name);
	TEST_ASSERT_EQUAL_INT(1, pauses);
}

/* It is refused before there is a file for it, and before the registry is asked for it */
static void test_huge_layer(void)
{
	static const char media[] = "\"mediaType\":\"application/vnd.oci.image.manifest.v1+json\",";
	char *manifest = memmem(tar.data, tar.size, "{\"config\"", strlen("{\"config\""));

	TEST_ASSERT_NOT_NULL(manifest);

	/* The type is not necessary. Its place is for a longer number, and for spaces. */

	char *end = strstr(manifest, "}],") + strlen("}],");
	char *unused = strstr(end, media);
	const size_t rest = strlen(unused) - strlen(media);
	char text[128];

	TEST_ASSERT_EQUAL_PTR(end, unused);
	snprintf(text, sizeof(text), "%.*s%*s", (int)rest, unused + strlen(media), 64, "");
	memmove(strstr(manifest, "2048}],"), "1073741825}],", strlen("1073741825}],"));
	memcpy(end + 6, text, strlen(media) - 6 + rest);
	ASSERT_REFUSED("The image is not valid: layer 1 is larger than 1073741824 bytes", name);
	TEST_ASSERT_NULL_MESSAGE(strstr(registry.log, "a67f"), registry.log);
}

/* The memory of a small device can be in many pieces. None of the documents needs a large one, only because it could be
 * large.
 */
static void test_small_memory(void)
{
#ifdef __NuttX__
	/* Its web client needs 8344 bytes */

	const size_t largest = 8400;
#else
	const size_t largest = 8192;
#endif

	registry.access = FAKE_TOKEN;
	fail_alloc_above(largest);
	ASSERT_PULLED(name);
	TEST_ASSERT_FALSE(fail_alloc_stop());
}

static void test_status(void)
{
	registry.status = "500 Internal Server Error";
	ASSERT_REFUSED("The server answered with the status 500", name);

	registry.status = "429 Too Many Requests";
	ASSERT_REFUSED("The registry allows no more downloads now. Try again later", name);

	registry.header = "Retry-After: 60\r\n";
	ASSERT_REFUSED("The registry allows no more downloads now. Try again in 60 seconds", name);

	static const char *const others[] = {"Fri, 31 Dec 1999 23:59:59 GMT", "-1", "", "86401",
					     "99999999999999999999999"};

	for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
		char header[80];

		snprintf(header, sizeof(header), "Retry-After: %s\r\n", others[i]);
		registry.header = header;
		ASSERT_REFUSED("The registry allows no more downloads now. Try again later", name);
	}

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

/* A registry sends the same one with each answer, and it can send as many as it wants */
static void test_many_warnings(void)
{
	char header[1600] = "Warning: 299 - \"";
	size_t count = 0;

	/* The 512th byte is in the middle of a character */

	for (int i = 0; i < 300; i++) {
		strcat(header, i ? "\xc3\xa9" : "x");
	}

	strcat(header, "\"\r\n");

	for (int i = 0; i < 20; i++) {
		sprintf(header + strlen(header), "Warning: 299 - \"%d\"\r\n", i / 2);
	}

	registry.header = header;
	ASSERT_PULLED(name);

	for (const char *next = stored; (next = strstr(next, "Warning: ")); next++) {
		count++;
	}

	TEST_ASSERT_EQUAL_size_t(8, count);
	TEST_ASSERT_EQUAL_size_t(strlen("Warning: ") + 511, strcspn(stored, "\n"));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(stored, "\nWarning: 0\nWarning: 1\n"), stored);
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
		   "/v2/hub/user/hello/blobs/8ef1\n" IF_KEPT(
			   "/v2/hub/user/hello/referrers/3834\n") "/v2/hub/user/hello/blobs/a67f\n");
}

/* The mirror does not have it, or does not answer, or loses the connection. Then the real one is asked. */
static void test_mirror_fails(void)
{
	write_settings("127.0.0.1:%d=mirror=localhost:%d/hub\n");
	registry.without_path = "/hub/";
	ASSERT_PULLED(name);
	assert_log(
		"localhost/v2/hub/user/hello/manifests/1.0\n"
		"/v2/user/hello/manifests/1.0\n"
		"localhost/v2/hub/user/hello/blobs/8ef1\n"
		"/v2/user/hello/blobs/8ef1\n" IF_KEPT("localhost/v2/hub/user/hello/referrers/3834\n") IF_KEPT(
			"localhost/v2/hub/user/hello/manifests/tag-3834\n") "localhost/v2/hub/user/hello/blobs/a67f\n"
									    "/v2/user/hello/blobs/a67f\n");

	write_settings("127.0.0.1:%d=mirror=127.0.0.1:1\n");
	ASSERT_PULLED(name);

	/* The user hears about the real one, which is more important */

	registry.status = "500 Error";
	ASSERT_REFUSED("The server answered with the status 500", name);
}

/* The mirror has the image, but it is damaged, or something else answers for it. Then the real one starts again. */
static void test_damaged_mirror(void)
{
	static const char *const parts[] = {"8ef1", "a67f"};

	write_settings("127.0.0.1:%d=mirror=localhost:%d/hub\n");
	registry.web_page = "/hub/user/hello/manifests/1.0";
	ASSERT_PULLED(name);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, "\n/v2/user/hello/manifests/1.0\n"), registry.log);

	/* The page of the mirror is not used if the real one does not work */

	registry.status = "500 Error";
	ASSERT_REFUSED("The server answered with the status 500", name);
	registry.status = NULL;
	registry.web_page = NULL;

	for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
		char expected[64];

		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, name, NULL));
		registry.damaged = parts[i];
		registry.damaged_path = "/hub/";
		registry.log[0] = '\0';
		ASSERT_PULLED(name);
		snprintf(expected, sizeof(expected), "\n/v2/user/hello/blobs/%s\n", parts[i]);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, expected), registry.log);
	}

	/* It loses the connection each time, so the first part of it is here. The real one sends all of it. */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, name, NULL));
	registry.damaged = NULL;
	registry.cut = "a67f";
	registry.cuts = 6;
	registry.cut_size = 100;
	registry.log[0] = '\0';
	ASSERT_PULLED(name);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, "a67f bytes=500-\n/v2/user/hello/blobs/a67f\n"),
				     registry.log);

	/* If both are wrong, the user hears about the real one */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, name, NULL));
	registry.damaged = "a67f";
	registry.damaged_path = NULL;
	ASSERT_REFUSED("The data does not match its digest", name);
	registry.web_page = "/manifests/1.0";
	TEST_ASSERT_LESS_THAN_INT(0, pull(name));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "is not JSON"), error.text);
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
		   "/v2/user/hello/manifests/e359\n"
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
		   "/v2/user/hello/manifests/e359\n"
		   "/v2/user/hello/blobs/" BUNDLE "\n"
		   "/v2/user/hello/blobs/a67f\n");
}

/* A registry can send all that belongs to the image, and in several pages */
static void test_many_referrers(void)
{
	static const char *const others[] = {
		"<http://localhost:1/x>; rel=\"next\"",
		"<//localhost/x>; rel=\"next\"",
		"</v2/x>; rel=\"last\"",
		"</v2/x",
		"nothing",
	};
	char complete[128];

	/* The key is the one of the second page */

	use_signed_image("other.pem");
	more = read_archive("cosign.tar.gz");
	registry.more = (const char *)more.data;
	registry.more_size = more.size;
	registry.others = 100;
	ASSERT_PULLED(name);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, "\n/v2/user/hello/page-2\n"), registry.log);

	/* The one of the first page was kept too, and is enough when it takes the place of the other one */

	use_signed_image("trusted.pem");
	TEST_ASSERT_NOT_NULL_MESSAGE(create(), error.text);
	TEST_ASSERT_EQUAL_INT(
		0, ocre_context_remove_container(context, ocre_context_get_container_by_id(context, "c", NULL), NULL));

	/* Only another page of the same registry is asked for */

	use_signed_image("other.pem");
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, name, NULL));

	for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
		registry.link = others[i];
		registry.log[0] = '\0';
		ASSERT_REFUSED("The image is signed with a key that this Ocre does not trust", name);
		TEST_ASSERT_NULL_MESSAGE(strstr(registry.log, "/x"), registry.log);
	}

	snprintf(complete, sizeof(complete), "</first>; rel=first, <http://127.0.0.1:%d/v2/user/hello/page-2>;rel=next",
		 port);
	registry.link = complete;
	ASSERT_PULLED(name);
}

/* The registry answers the question now, but it was older when the image was signed */
static void test_signature_only_has_tag(void)
{
	use_signed_image("trusted.pem");
	registry.has_no_referrers = true;
	registry.answers_referrers = true;
	ASSERT_PULLED(name);
	assert_log("/v2/user/hello/manifests/1.0\n"
		   "/v2/user/hello/blobs/8ef1\n"
		   "/v2/user/hello/referrers/3834\n"
		   "/v2/user/hello/manifests/tag-3834\n"
		   "/v2/user/hello/manifests/e359\n"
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
	registry.missing = "e359";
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
		   "/v2/user/hello/manifests/e359\n"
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

/* The one that signed.tar.gz has is from the first key, and the registry itself also has one from the other key */
static void use_second_signature(void)
{
	more = read_archive("cosign.tar.gz");
	registry.more = (const char *)more.data;
	registry.more_size = more.size;
	registry.without_more = "/hub/";
}

/* The mirror is older than the signature with the new key */
static void test_signature_of_other_key_in_mirror(void)
{
	use_signed_image("other.pem");
	use_second_signature();
	write_settings("127.0.0.1:%d=mirror=localhost:%d/hub\n");
	ASSERT_PULLED(name);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, "localhost/v2/hub/user/hello/referrers/3834\n"),
				     registry.log);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, "\n/v2/user/hello/referrers/3834\n"), registry.log);

	/* Both were kept */

	use_signed_image("trusted.pem");
	TEST_ASSERT_NOT_NULL_MESSAGE(create(), error.text);
	TEST_ASSERT_EQUAL_INT(
		0, ocre_context_remove_container(context, ocre_context_get_container_by_id(context, "c", NULL), NULL));

	/* If the one of the mirror is right, nobody else is asked */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, name, NULL));
	registry.log[0] = '\0';
	ASSERT_PULLED(name);
	TEST_ASSERT_NULL_MESSAGE(strstr(registry.log, "\n/v2/user/hello/"), registry.log);

	/* Neither of them has one with the right key */

	use_signed_image("other.pem");
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, name, NULL));
	registry.without_more = "/";
	ASSERT_REFUSED("The image is signed with a key that this Ocre does not trust", name);
}

/* The key was replaced, and the registry only has the new signature. The old one is still here. */
static void test_stored_signature_stays(void)
{
	for (int i = 0; i < 2; i++) {
		use_signed_image("trusted.pem");
		ASSERT_PULLED(name);

		/* The same image, only with the signature of the other key */

		use_signed_image("other.pem");
		bytes_free(&tar);
		tar = read_archive("cosign.tar.gz");
		registry.data = (const char *)tar.data;
		registry.size = tar.size;
		ocre_oci_keys_require(i);
		ASSERT_PULLED(name);

		for (int key = 0; key < 2; key++) {
			use_signed_image(key ? "trusted.pem" : "other.pem");
			TEST_ASSERT_NOT_NULL_MESSAGE(create(), error.text);
			TEST_ASSERT_EQUAL_INT(
				0, ocre_context_remove_container(
					   context, ocre_context_get_container_by_id(context, "c", NULL), NULL));
		}

		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, name, NULL));
	}
}

/* Then every image is accepted. The signature is also downloaded, to tell who has made it. */
static void test_signature_not_required(void)
{
	use_signed_image("trusted.pem");
	ocre_oci_keys_require(false);
	ASSERT_PULLED(name);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(registry.log, BUNDLE), registry.log);
	ocre_oci_keys_require(true);
	TEST_ASSERT_NOT_NULL_MESSAGE(create(), error.text);
	TEST_ASSERT_EQUAL_INT(
		0, ocre_context_remove_container(context, ocre_context_get_container_by_id(context, "c", NULL), NULL));

	/* It is not an error if it cannot be downloaded, or if it is from somebody else */

	for (int i = 0; i < 3; i++) {
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, name, NULL));
		use_signed_image(i == 2 ? "other.pem" : "trusted.pem");
		ocre_oci_keys_require(false);
		registry.missing = i == 0 ? "e359" : NULL;
		registry.damaged = i == 1 ? BUNDLE : NULL;
		ASSERT_PULLED(name);
		TEST_ASSERT_NOT_NULL_MESSAGE(create(), error.text);
		TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(
						 context, ocre_context_get_container_by_id(context, "c", NULL), NULL));
	}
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
		"docker.io=mirror=http://a.b",
		"docker.io=mirror=../../x",
		"docker.io=mirror=a.b/X",
		"docker.io=mirror=a.b/",
		"docker.io=default=",
		"docker.io=default=User",
		"docker.io=default=user/",
		"docker.io=default=/user",
		"docker.io=default=user:1.0",
		"ghcr.io/user=plain-http",
		"https://ghcr.io=plain-http",
		"\xef\xbb\xbfghcr.io=plain-http",
	};
	char text[256];
	struct ocre_registry_settings settings;

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		snprintf(text, sizeof(text), "# %%d %%d\n%s\n", invalid[i]);
		write_settings(text);
		snprintf(text, sizeof(text), "Line 2 of '%s/registries' is not valid: '%s'", CONFIG_DIRECTORY,
			 invalid[i]);
		ASSERT_REFUSED(text, name);
	}

	tmp_write("a,b.pem", "first", 5);
	tmp_write("c.pem", "second", 6);
	snprintf(text, sizeof(text), "x:%%d=plain-http,ca=%s/a\\,b.pem,ca=%s/c.pem,mirror=y.z/p\ny:1=ca=%s/missing.pem",
		 tmp_dir, tmp_dir, tmp_dir);
	write_settings(text);
	snprintf(text, sizeof(text), "x:%d", port);
	TEST_ASSERT_EQUAL_INT(0, ocre_registry_settings_read(CONFIG_DIRECTORY, text, &settings, &error));
	TEST_ASSERT_TRUE(settings.plain_http);
	TEST_ASSERT_EQUAL_STRING("first\nsecond", settings.certificates);
	TEST_ASSERT_EQUAL_STRING("y.z/p", settings.mirror);
	ocre_registry_settings_clear(&settings);

	ocre_error_clear(&error);
	TEST_ASSERT_LESS_THAN_INT(0, ocre_registry_settings_read(CONFIG_DIRECTORY, "y:1", &settings, &error));
	snprintf(text, sizeof(text), "Failed to read the certificates '%s/missing.pem': %s", tmp_dir, strerror(ENOENT));
	TEST_ASSERT_EQUAL_STRING(text, error.text);
	ocre_registry_settings_clear(&settings);
	ocre_error_clear(&error);

	/* It is there, but it is something else */

	TEST_ASSERT_EQUAL_INT(0, unlink(tmp_path(CONFIG_FILE("registries"))));
	TEST_ASSERT_EQUAL_INT(0, mkdir(tmp_path(CONFIG_FILE("registries")), 0755));
	TEST_ASSERT_LESS_THAN_INT(0, pull(name));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "Failed to read '"), error.text);
}

#ifndef OCRE_TEST_BOARD_DIRECTORY
#define PODMAN_LOGIN "Yzpk"

/* The files of Docker and Podman are only read */
static void test_logins_of_others(void)
{
	static const char docker[] =
		"{\"auths\":{\"https://index.docker.io/v1/\":{\"auth\":\"YTpi\"},"
		"\"both.io\":{\"auth\":\"YTpi\"},\"helper.io\":{},\"bad.io\":{\"auth\":\"a\\nb\"}},"
		"\"credsStore\":\"x\"}";
	static const char podman[] = "{\"auths\":{\"both.io\":{\"auth\":\"" PODMAN_LOGIN
				     "\"},\"quay.io/user\":{\"auth\":\"" PODMAN_LOGIN "\"}}}";
	static const struct {
		const char *host;
		const char *login;
	} expected[] = {
		{"docker.io", "YTpi"}, {"both.io", PODMAN_LOGIN}, {"helper.io", NULL},
		{"bad.io", NULL},      {"quay.io", NULL},	  {"other.io", NULL},
	};

	tmp_mkdir(".docker");
	tmp_mkdir("run");
	tmp_mkdir("run/containers");
	tmp_write(".docker/config.json", docker, strlen(docker));
	tmp_write("run/containers/auth.json", podman, strlen(podman));
	setenv("XDG_RUNTIME_DIR", tmp_path("run"), 1);

	for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
		char *login = ocre_registry_login_find(tmp_dir, expected[i].host, NULL);

		if (expected[i].login) {
			TEST_ASSERT_EQUAL_STRING_MESSAGE(expected[i].login, login, expected[i].host);
		} else {
			TEST_ASSERT_NULL_MESSAGE(login, expected[i].host);
		}

		free(login);
	}

	/* Ours is the first one, but if it is damaged, the others can still have a login */

	TEST_ASSERT_EQUAL_INT(0, ocre_registry_login_save(tmp_dir, "both.io", "ZTpm", &error));

	char *login = ocre_registry_login_find(tmp_dir, "both.io", NULL);

	TEST_ASSERT_EQUAL_STRING("ZTpm", login);
	free(login);
	tmp_write("auth.json", "{\"auths\":[]}", 12);
	login = ocre_registry_login_find(tmp_dir, "both.io", &error);
	TEST_ASSERT_EQUAL_STRING(PODMAN_LOGIN, login);
	free(login);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "/auth.json' are not used: it is not valid"), error.text);

	/* A directory that is not there is not a problem */

	ocre_error_clear(&error);
	tmp_write("auth.json", "{}", 2);
	setenv("HOME", "/dev/null", 1);
	TEST_ASSERT_NULL(ocre_registry_login_find(tmp_dir, "other.io", &error));
	TEST_ASSERT_NULL(error.text);
}
#else
SKIPPED_TEST(test_logins_of_others, "A board has no Docker and no Podman")
#endif

static void test_login_files(void)
{
	struct stat st;

	TEST_ASSERT_EQUAL_INT(0, ocre_registry_login_save(tmp_dir, "both.io", "ZTpm", &error));
	TEST_ASSERT_EQUAL_INT(0, ocre_registry_login_save(tmp_dir, "a.io", "ZTpm", &error));
	TEST_ASSERT_EQUAL_INT(0, ocre_registry_login_save(tmp_dir, "both.io", "Zzpo", &error));
	TEST_ASSERT_EQUAL_INT(0, stat(tmp_path("auth.json"), &st));
#ifndef __ZEPHYR__
	/* Nobody else can read it. The file systems of Zephyr have no permissions. */

	TEST_ASSERT_EQUAL_INT(0600, st.st_mode & 0777);
#endif

	char *login = ocre_registry_login_find(tmp_dir, "both.io", NULL);

	TEST_ASSERT_EQUAL_STRING("Zzpo", login);
	free(login);

	/* A damaged file is not replaced, because somebody could have written it */

	tmp_write("auth.json", "{\"auths\":[]}", 12);
	TEST_ASSERT_LESS_THAN_INT(0, ocre_registry_login_save(tmp_dir, "a.io", "ZTpm", &error));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "/auth.json': it is not valid"), error.text);
	ocre_error_clear(&error);
	TEST_ASSERT_NULL(ocre_registry_login_find(tmp_dir, "both.io", &error));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "/auth.json' are not used: it is not valid"), error.text);
}

/* Without this, the registry only tells that there is no such image */
static void test_damaged_logins(void)
{
	registry.access = FAKE_LOGIN;
	tmp_write("auth.json", "{", 1);
	TEST_ASSERT_LESS_THAN_INT(0, pull(name));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "does not exist, or it is private"), error.text);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, strncmp(stored, "Warning: The logins in '", 24), stored);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(stored, "/auth.json' are not used: it is not valid\n"), stored);
}

/* The answer does not matter, but it must not go on forever */
static void test_long_answer_to_login(void)
{
	registry.login_size = 64 * 1024;
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, log_in("user", "pass"), error.text);
	registry.login_size++;
	TEST_ASSERT_LESS_THAN_INT(0, log_in("user", "pass"));
	TEST_ASSERT_EQUAL_STRING("The registry sends more data than it should", error.text);
}

static void *log_out(void *arg)
{
	(void)arg;
	thread_value_set(&is_second, 1);

	const int rc = ocre_context_login(context, "a.io", NULL, NULL, NULL);

	if (!second_is_waiting) {
		sem_post(&second_arrived);
	}

	thread_value_set(&is_second, 0);

	return rc ? (void *)1 : NULL;
}

/* The file has the logins of all the registries, so each change needs the one before it */
static void test_two_logins(void)
{
	void *result;

	TEST_ASSERT_EQUAL_INT(0, ocre_registry_login_save(tmp_dir, "a.io", "ZTpm", &error));
	TEST_ASSERT_EQUAL_INT(0, sem_init(&second_arrived, 0, 0));
	second_function = log_out;
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, log_in("user", "pass"), error.text);
	TEST_ASSERT_EQUAL_INT(0, pthread_join(second, &result));
	TEST_ASSERT_NULL(result);
	TEST_ASSERT_TRUE(second_is_waiting);
	TEST_ASSERT_EQUAL_INT(0, sem_destroy(&second_arrived));

	/* The first one did not bring back what the second one has removed */

	TEST_ASSERT_NULL(ocre_registry_login_find(tmp_dir, "a.io", NULL));
	snprintf(name, sizeof(name), "127.0.0.1:%d", port);

	char *login = ocre_registry_login_find(tmp_dir, name, NULL);

	TEST_ASSERT_EQUAL_STRING(USER_LOGIN, login);
	free(login);
}

/* A name can begin as an address of this computer. Without https, others could read the password. */
static void test_local_names(void)
{
	static const struct {
		const char *host;
		bool http;
	} hosts[] = {
		{"127.0.0.1:%d", true}, {"localhost:%d", true},		  {"127.1.2.3:%d", true},
		{"[::1]:%d", true},	{"127.example.com", false},	  {"127.0.0.1.example.com:%d", false},
		{"[::2]:%d", false},	{"localhost.example.com", false},
	};
	char proxy[64];
	char host[64];
	char image[128];

	/* The proxy sees the complete address with http, and nothing of this with https */

	snprintf(proxy, sizeof(proxy), "http://127.0.0.1:%d", port);
	setenv("http_proxy", proxy, 1);
	setenv("https_proxy", "http://127.0.0.1:1", 1);
	setenv("no_proxy", "", 1);

	for (size_t i = 0; i < sizeof(hosts) / sizeof(hosts[0]); i++) {
		snprintf(host, sizeof(host), hosts[i].host, port);
		snprintf(image, sizeof(image), "%s/user/hello", host);
		registry.log[0] = '\0';
		TEST_ASSERT_EQUAL_INT_MESSAGE(hosts[i].http ? 0 : -1, pull(image) ? -1 : 0, image);
		TEST_ASSERT_EQUAL_INT_MESSAGE(!hosts[i].http, !registry.log[0], registry.log);
	}

	unsetenv("https_proxy");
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
	RUN_TEST(test_complete_name);
	RUN_TEST(test_two_default_registries);
	RUN_TEST(test_default_registry);
	RUN_TEST(test_docker_hub);
	RUN_TEST(test_token);
	RUN_TEST(test_wrong_token);
	RUN_TEST(test_private_with_token);
	RUN_TEST(test_private_with_password);
	RUN_TEST(test_redirection);
	RUN_TEST(test_several_redirections);
	RUN_TEST(test_token_without_encryption);
	RUN_TEST(test_local_token_without_port);
	RUN_TEST(test_storage_wants_password);
	RUN_TEST(test_redirection_loop);
	RUN_TEST(test_lost_connection);
	RUN_TEST(test_lost_connection_without_range);
	RUN_TEST(test_connection_is_always_lost);
	RUN_TEST(test_lost_before_the_first_byte);
	RUN_TEST(test_lost_documents);
	RUN_TEST(test_lost_after_the_last_byte);
	RUN_TEST(test_too_slow);
	RUN_TEST(test_wrong_size);
	RUN_TEST(test_huge_layer);
	RUN_TEST(test_small_memory);
	RUN_TEST(test_status);
	RUN_TEST(test_wrong_data);
	RUN_TEST(test_warning);
	RUN_TEST(test_many_warnings);
	RUN_TEST(test_mirror);
	RUN_TEST(test_mirror_fails);
	RUN_TEST(test_damaged_mirror);
	RUN_TEST(test_signature);
	RUN_TEST(test_signature_of_old_registry);
	RUN_TEST(test_many_referrers);
	RUN_TEST(test_signature_only_has_tag);
	RUN_TEST(test_wrong_signature);
	RUN_TEST(test_later_signature);
	RUN_TEST(test_signature_not_in_mirror);
	RUN_TEST(test_signature_of_other_key_in_mirror);
	RUN_TEST(test_stored_signature_stays);
	RUN_TEST(test_signature_not_required);
	RUN_TEST(test_signature_without_memory);
	RUN_TEST(test_settings);
	RUN_TEST(test_logins_of_others);
	RUN_TEST(test_login_files);
	RUN_TEST(test_damaged_logins);
	RUN_TEST(test_long_answer_to_login);
	RUN_TEST(test_two_logins);
	RUN_TEST(test_local_names);
	RUN_TEST(test_login_arguments);
	RUN_TEST(test_base64);
	RUN_TEST(test_without_memory);
	return UNITY_END();
}
