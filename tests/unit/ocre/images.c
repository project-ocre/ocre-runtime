/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Images of a context. Check ocre/context.h. The files with images are tested in oci/load.c and oci/save.c. */

#define _GNU_SOURCE

#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <unity.h>

#include <ocre/ocre.h>
#include <ocre/platform/ecdsa.h>

#include "oci/info.h"
#include "oci/store.h"
#include "oci_fixture.h"
#include "ocre_fixture.h"

#define NAME "ghcr.io/user/hello:1.0"

static char text[8192]; /* What the callbacks got */
static struct ocre_error error;

void setUp(void)
{
	ocre_fixture_set_up();
	text[0] = '\0';
}

void tearDown(void)
{
	fail_alloc_stop();
	ocre_error_clear(&error);
	ocre_fixture_tear_down();
}

static void add_text(const char *format, const char *first, const char *second)
{
	const size_t len = strlen(text);

	snprintf(text + len, sizeof(text) - len, format, first, second);
}

/* "NAME DIGEST PLATFORM CREATED", with 4 digits of the digest */
static void add_image(void *arg, const struct ocre_image *image)
{
	char digest[12];

	TEST_ASSERT_EQUAL_PTR(text, arg);
	snprintf(digest, sizeof(digest), "%s", image->digest ? image->digest : "-");
	add_text("%s %s ", image->name ? image->name : "-", digest);
	add_text("%s %s\n", image->platform ? image->platform : "-", image->created ? image->created : "-");
}

static void add_field(void *arg, const char *field, const char *value)
{
	TEST_ASSERT_EQUAL_PTR(text, arg);
	add_text("%s: %s\n", field, value);
}

static void add_name(void *arg, const char *name, const char *digest)
{
	TEST_ASSERT_EQUAL_INT(0, strncmp(digest, "sha256:", 7));
	TEST_ASSERT_EQUAL_PTR(text, arg);
	add_text("%s\n%s", name, "");
}

static const char *list(const char *name)
{
	text[0] = '\0';
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_get_images(context, name, add_image, text, &error), error.text);

	return text;
}

static void assert_listed(const char *line)
{
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(list(NULL), line), text);
}

static void assert_not_listed(const char *name)
{
	TEST_ASSERT_NULL_MESSAGE(strstr(list(NULL), name), text);
}

/* The code of the error has to be right too */
static void assert_error(int rc, int expected, enum ocre_error_code code, const char *reason)
{
	TEST_ASSERT_EQUAL_INT(expected, rc);
	TEST_ASSERT_EQUAL_STRING(reason, error.text);
	TEST_ASSERT_EQUAL_INT(code, error.code);
	ocre_error_clear(&error);
}

/* An open file with this content, without a name */
static int make_file(const struct bytes *content)
{
	FILE *file = tmpfile();

	TEST_ASSERT_NOT_NULL(file);
	TEST_ASSERT_EQUAL_size_t(content->size, fwrite(content->data, 1, content->size, file));
	TEST_ASSERT_EQUAL_INT(0, fflush(file));

	const int fd = dup(fileno(file));

	TEST_ASSERT_GREATER_OR_EQUAL_INT(0, fd);
	fclose(file);
	TEST_ASSERT_EQUAL_INT(0, lseek(fd, 0, SEEK_SET));

	return fd;
}

static bool has_temporary_dir(void)
{
	bool found = false;
	const struct dirent *entry;
	DIR *directory = opendir(tmp_path("images"));

	TEST_ASSERT_NOT_NULL(directory);

	while ((entry = readdir(directory))) {
		found = found || !strncmp(entry->d_name, ".load", strlen(".load"));
	}

	closedir(directory);

	return found;
}

static int load_file(const char *file, const char *name, const struct ocre_image_options *options)
{
	struct bytes tar = read_archive(file);
	const int fd = make_file(&tar);
	const int rc = ocre_context_load_image(context, fd, name, options, &error);

	bytes_free(&tar);
	close(fd);

	return rc;
}

static void test_list(void)
{
	const struct ocre_oci_info info = {.created = "2026-12-20T10:00:00Z"};

	store_image(tmp_dir, "other:1.0", &info);

	/* This is not an image */

	tmp_write("images/.download", "abc", 3);
	tmp_mkdir("images/directory");

	assert_listed("image.wasm:latest sha256:");
	assert_listed(" wasip1/wasm -\n");
	assert_listed("other:1.0 sha256:");
	assert_listed(" wasip1/wasm 2026-12-20T10:00:00Z\n");
	TEST_ASSERT_NULL(strstr(text, "download"));
	TEST_ASSERT_NULL(strstr(text, "directory"));

	/* Only one of them, also if it has two names */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_tag_image(context, "other:1.0", "second:2", &error));
	TEST_ASSERT_EQUAL_STRING_LEN("other:1.0 sha256:", list("other:1.0"), 17);
	TEST_ASSERT_NULL(strstr(text, "second:2"));

	char digest[72];

	snprintf(digest, sizeof(digest), "%s", store_image(tmp_dir, "other:1.0", &info));
	TEST_ASSERT_NOT_NULL(strstr(list(digest), "other:1.0 "));
	TEST_ASSERT_NOT_NULL(strstr(text, "second:2 "));
	TEST_ASSERT_NULL(strstr(text, "image.wasm"));
}

static void test_list_errors(void)
{
	const char *const names[] = {"missing", "directory", ".download", "../file", "", "A"};

	tmp_write("file", "abc", 3);
	tmp_write("images/.download", "abc", 3);
	tmp_mkdir("images/directory");

	for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		TEST_ASSERT_LESS_THAN_INT_MESSAGE(0, ocre_context_get_images(context, names[i], add_image, text, NULL),
						  names[i]);
	}

	assert_error(ocre_context_get_images(NULL, NULL, add_image, text, &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no function");
	assert_error(ocre_context_get_images(context, NULL, NULL, NULL, &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no function");
	TEST_ASSERT_EQUAL_STRING("", text);
}

/* If one cannot be read, the user still sees the others, and that something is wrong */
static void test_list_damaged(void)
{
	char path[128];

	snprintf(path, sizeof(path), "images/%s/info", store_image(tmp_dir, "damaged", NULL));
	path[strlen("images/sha256")] = '-';
	tmp_write(path, "x", 1);
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_get_images(context, NULL, add_image, text, &error));
	TEST_ASSERT_EQUAL_STRING_LEN("Image 'sha256:", error.text, 14);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(error.text, "' is damaged. Load it again, or remove it"), error.text);
	TEST_ASSERT_NOT_NULL(strstr(text, "image.wasm:latest "));
	TEST_ASSERT_NOT_NULL(strstr(text, "damaged:latest sha256:"));
	ocre_error_clear(&error);

	/* It goes away with the others that nobody uses */

	text[0] = '\0';
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_prune_images(context, true, false, add_image, text, &error),
				      error.text);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, "damaged:latest "), text);
	assert_not_listed("damaged:latest");
}

/* The power was lost while an image was loaded. Nobody else can remove what is left. */
static void test_clean_at_start(void)
{
	tmp_mkdir("images/.load-0");
	tmp_write("images/.load-0/part", "x", 1);
	TEST_ASSERT_TRUE(has_temporary_dir());
	TEST_ASSERT_EQUAL_INT(0, ocre_destroy_context(context));
	context = ocre_create_context(tmp_dir, &error);
	TEST_ASSERT_NOT_NULL_MESSAGE(context, error.text);
	TEST_ASSERT_FALSE(has_temporary_dir());
	assert_listed("image.wasm:latest ");
}

/* Before version 0.9.0, an image was a file with any name */
static void test_old_files(void)
{
	tmp_write("images/old.wasm", "abc", 3);
	assert_listed("old.wasm - - -\n");

	/* It is not an image, so it can only be removed */

	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_get_images(context, "old.wasm", add_image, text, NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_inspect_image(context, "old.wasm", add_field, text, NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, "old.wasm", &error));
	TEST_ASSERT_FALSE(tmp_exists("images/old.wasm"));

	/* If there also is an image with this name, it is the image */

	tmp_write("images/image.wasm", "abc", 3);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, "image.wasm", &error));
	assert_not_listed("image.wasm:latest");
	TEST_ASSERT_TRUE(tmp_exists("images/image.wasm"));

	/* These belong to the images */

	const char *const others[] = {"names", "layers", "../images/image.wasm"};

	for (size_t i = 0; i < sizeof(others) / sizeof(others[0]); i++) {
		TEST_ASSERT_LESS_THAN_INT_MESSAGE(0, ocre_context_remove_image(context, others[i], NULL), others[i]);
	}

	TEST_ASSERT_TRUE(tmp_exists("images/names"));
	TEST_ASSERT_TRUE(tmp_exists("images/image.wasm"));
}

static void test_load(void)
{
	const struct ocre_image_options options = {.loaded = add_name, .arg = text};

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, load_file("ocre-image.tar.gz", NULL, &options), error.text);
	TEST_ASSERT_EQUAL_STRING(NAME "\n", text);
	assert_listed(NAME " sha256:");

	/* With another name, it is the same image */

	text[0] = '\0';
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, load_file("ocre-image.tar.gz", "short", &options), error.text);
	TEST_ASSERT_EQUAL_STRING("short:latest\n", text);
	assert_listed("short:latest sha256:");
	assert_listed(NAME " sha256:");

	/* A container can use it */

	struct ocre_container *container = ocre_context_create_container(
		context, "short", "c", true,
		&(const struct ocre_container_args){.no_needs = (const char *[]){"all", NULL}}, &error);

	TEST_ASSERT_NOT_NULL_MESSAGE(container, error.text);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
}

/* The best one that Ocre can run, or what the user wants */
static void test_load_platform(void)
{
	const struct ocre_image_options aot = {.platform = "wasip1/arm/v8m"};
	const struct ocre_image_options missing = {.platform = "wasip1/riscv64"};

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, load_file("ocre-image-platforms.tar.gz", "a", NULL), error.text);
	TEST_ASSERT_NOT_NULL(strstr(list("a"), " wasip1/wasm "));

	/* It is the same image, and a container could already use its program */

	assert_error(load_file("ocre-image-platforms.tar.gz", "b", &aot), -1, OCRE_ERROR_EXISTS,
		     "This image is already here, with the program for 'wasip1/wasm'. Remove it first");
	assert_not_listed("b:latest");
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, "a", NULL));
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, load_file("ocre-image-platforms.tar.gz", "b", &aot), error.text);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(list("b"), " wasip1/arm/v8m "), text);
	TEST_ASSERT_LESS_THAN_INT(0, load_file("ocre-image-platforms.tar.gz", "c", &missing));
	ocre_error_clear(&error);
	assert_not_listed("c:latest");
}

static void test_load_errors(void)
{
	struct bytes tar = read_archive("ocre-image.tar.gz");
	int ends[2];

	assert_error(ocre_context_load_image(NULL, 0, NULL, NULL, &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no file");
	assert_error(ocre_context_load_image(context, -1, NULL, NULL, &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no file");

	/* The other end of a pipe cannot be read */

	TEST_ASSERT_EQUAL_INT(0, pipe(ends));
	assert_error(ocre_context_load_image(context, ends[1], NULL, NULL, &error), -1, OCRE_ERROR_FAILED,
		     "Failed to read the file: Bad file descriptor");
	close(ends[0]);
	close(ends[1]);

	/* A name that is not valid, and only a part of the file */

	TEST_ASSERT_LESS_THAN_INT(0, load_file("ocre-image.tar.gz", "A/b", NULL));
	ocre_error_clear(&error);
	tar.size /= 2;

	const int fd = make_file(&tar);

	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_load_image(context, fd, NULL, NULL, &error));
	ocre_error_clear(&error);
	close(fd);
	bytes_free(&tar);
	assert_not_listed("user/hello");

	/* And nothing is left */

	TEST_ASSERT_FALSE(has_temporary_dir());
}

static void test_save(void)
{
	char digest[80];
	int ends[2];
	const char *const names[] = {NAME, NULL};
	const char *const missing[] = {NAME, "missing", NULL};
	const struct bytes nothing = {0};

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, load_file("buildx.tar.gz", NULL, NULL), error.text);
	snprintf(digest, sizeof(digest), "%s", list(NAME));

	const int fd = make_file(&nothing);

	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_save_image(context, missing, fd, &error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_FOUND, error.code);
	ocre_error_clear(&error);
	TEST_ASSERT_EQUAL_INT(0, lseek(fd, 0, SEEK_CUR));

	/* After it was removed, the file has the same one */

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_save_image(context, names, fd, &error), error.text);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_image(context, NAME, &error));
	assert_not_listed("user/hello");
	TEST_ASSERT_EQUAL_INT(0, lseek(fd, 0, SEEK_SET));
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_load_image(context, fd, NULL, NULL, &error), error.text);
	TEST_ASSERT_EQUAL_STRING_LEN(digest, list(NAME), strlen(digest));
	close(fd);

	TEST_ASSERT_EQUAL_INT(0, pipe(ends));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_save_image(context, names, ends[0], NULL));
	close(ends[0]);
	close(ends[1]);

	const char *const none[] = {NULL};

	assert_error(ocre_context_save_image(NULL, names, 1, &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no name or file");
	assert_error(ocre_context_save_image(context, none, 1, &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no name or file");
	assert_error(ocre_context_save_image(context, NULL, 1, &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no name or file");
	assert_error(ocre_context_save_image(context, names, -1, &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no name or file");
}

static int save_worker(void *fd)
{
	const char *const names[] = {NAME, NULL};

	const int rc = ocre_context_save_image(context, names, *(int *)fd, NULL);

	/* The other end sees that this is the end */

	close(*(int *)fd);

	return rc;
}

/* Whoever reads the file can stop. The images stay, and everything else still works. */
static void test_save_to_slow_reader(void)
{
	static char buffer[4096];
	static const char reason[] = "Images are being saved. Try again when this is done";
	int ends[2];
	struct worker worker;

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, load_file("buildx.tar.gz", NULL, NULL), error.text);
	TEST_ASSERT_EQUAL_INT(0, pipe(ends));
	TEST_ASSERT_EQUAL_INT(4096, fcntl(ends[1], F_SETPIPE_SZ, 4096));
	worker_start(&worker, save_worker, &ends[1]);

	/* When there is something to read, it is running. And it cannot end, because the file is larger. */

	struct pollfd pfd = {.fd = ends[0], .events = POLLIN};

	TEST_ASSERT_EQUAL_INT(1, poll(&pfd, 1, 30000));
	assert_error(ocre_context_remove_image(context, NAME, &error), 1, OCRE_ERROR_IN_USE, reason);
	assert_error(ocre_context_prune_images(context, true, false, add_image, text, &error), 1, OCRE_ERROR_IN_USE,
		     reason);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_tag_image(context, NAME, "other", &error), error.text);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, load_file("ocre-image.tar.gz", "second", NULL), error.text);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, create_container("c"), NULL));

	size_t size = 0;
	ssize_t len;

	while ((len = read(ends[0], buffer, sizeof(buffer))) > 0) {
		size += len;
	}

	TEST_ASSERT_EQUAL_INT(0, worker_join(&worker));
	TEST_ASSERT_GREATER_THAN(4096, size);
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_remove_image(context, NAME, &error), error.text);
	close(ends[0]);
}

static void test_inspect(void)
{
	char *const list[] = {"first", "second", NULL};
	const struct ocre_oci_info info = {
		.created = "2026-12-20T10:00:00Z",
		.size = 12,
		.program = "bin/hello.wasm",
		.entrypoint = (char *[]){"/bin/hello.wasm", "-v", NULL},
		.command = (char **)list,
		.environment = (char *[]){"A=1", "B=2", NULL},
		.volumes = (char *[]){"/data", NULL},
		.ports = (char *[]){"80/tcp", NULL},
		.needs = (char *[]){"led=/dev/led=pin,out", NULL},
		.labels = (char *[]){"version=1.0", NULL},
	};
	char expected[2048];

	snprintf(expected, sizeof(expected), "name: %s\ndigest: %s\n%s", "hello:1.0",
		 store_image(tmp_dir, "hello:1.0", &info),
		 "platform: wasip1/wasm\n"
		 "runtime: wamr/wasip1\n"
		 "size: 12\n"
		 "created: 2026-12-20T10:00:00Z\n"
		 "program: /bin/hello.wasm\n"
		 "program_size: 1\n"
		 "entrypoint: /bin/hello.wasm\n"
		 "entrypoint: -v\n"
		 "cmd: first\n"
		 "cmd: second\n"
		 "env: A=1\n"
		 "env: B=2\n"
		 "volume: /data\n"
		 "port: 80/tcp\n"
		 "need: led=/dev/led=pin,out\n"
		 "label: version=1.0\n"
		 "warning: ");

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_inspect_image(context, "hello:1.0", add_field, text, &error),
				      error.text);
	TEST_ASSERT_EQUAL_STRING_LEN(expected, text, strlen(expected));

	/* It writes to a directory without a volume */

	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text + strlen(expected), "/data"), text);
	TEST_ASSERT_NULL_MESSAGE(strstr(strstr(text, "warning: ") + 1, "warning: "), text);
}

/* All the names, and a runtime engine that this Ocre does not have */
static void test_inspect_names(void)
{
	const struct ocre_oci_info info = {.runtime = "other/engine"};
	char digest[80];

	snprintf(digest, sizeof(digest), "%s", store_image(tmp_dir, "hello:1.0", &info));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_tag_image(context, "hello:1.0", "hello:latest", NULL));
	digest[strlen("sha256:") + 12] = '\0';
	TEST_ASSERT_EQUAL_INT(0, ocre_context_inspect_image(context, digest, add_field, text, &error));
	TEST_ASSERT_NOT_NULL(strstr(text, "name: hello:1.0\n"));
	TEST_ASSERT_NOT_NULL(strstr(text, "name: hello:latest\n"));
	TEST_ASSERT_NULL(strstr(text, "runtime: "));
	TEST_ASSERT_NULL(strstr(text, "warning: "));
}

/* Ocre cannot create a container from this one. What the user can still give is not a warning. */
static void test_inspect_newer(void)
{
	const struct ocre_oci_info info = {.needs = (char *[]){"x=/dev/x=new-protocol", NULL}};

	store_image(tmp_dir, "newer", &info);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_inspect_image(context, "newer", add_field, text, &error));
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, "warning: The image needs a newer Ocre: "), text);
}

/* The library for the signatures fails */
static bool cannot_check;

enum ocre_platform_ecdsa_result __real_ocre_platform_ecdsa_verify(enum ocre_platform_ecdsa_curve curve,
								  const uint8_t *key, const uint8_t *signature,
								  const uint8_t *hash);
enum ocre_platform_ecdsa_result __wrap_ocre_platform_ecdsa_verify(enum ocre_platform_ecdsa_curve curve,
								  const uint8_t *key, const uint8_t *signature,
								  const uint8_t *hash);

enum ocre_platform_ecdsa_result __wrap_ocre_platform_ecdsa_verify(enum ocre_platform_ecdsa_curve curve,
								  const uint8_t *key, const uint8_t *signature,
								  const uint8_t *hash)
{
	return cannot_check ? OCRE_PLATFORM_ECDSA_NOT_CHECKED
			    : __real_ocre_platform_ecdsa_verify(curve, key, signature, hash);
}

/* If it is not known who has signed it, this is an error, and not the same as an image without a signature */
static void test_inspect_signature(void)
{
	static const char *const directories[] = {"src", "src/ocre", "src/ocre/etc", CONFIG_OCRE_CONFIG_DIRECTORY,
						  CONFIG_OCRE_CONFIG_DIRECTORY "/trust"};
	char old_directory[256];
	struct bytes key = read_data("trusted.pem");

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, load_file("signed.tar.gz", "signed", NULL), error.text);

	/* The configuration is in a relative directory in this build */

	TEST_ASSERT_NOT_NULL(getcwd(old_directory, sizeof(old_directory)));
	TEST_ASSERT_EQUAL_INT(0, chdir(tmp_dir));

	for (size_t i = 0; i < sizeof(directories) / sizeof(directories[0]); i++) {
		TEST_ASSERT_EQUAL_INT_MESSAGE(0, mkdir(directories[i], 0755), directories[i]);
	}

	tmp_write("key", key.data, key.size);
	TEST_ASSERT_EQUAL_INT(0, rename("key", CONFIG_OCRE_CONFIG_DIRECTORY "/trust/key.pem"));
	bytes_free(&key);

	cannot_check = true;

	const int failed = ocre_context_inspect_image(context, "signed", add_field, text, &error);

	cannot_check = false;
	assert_error(failed, -1, OCRE_ERROR_FAILED,
		     "The signature cannot be checked. Probably there is not enough memory");
	TEST_ASSERT_NULL_MESSAGE(strstr(text, "signature: "), text);

	const int rc = ocre_context_inspect_image(context, "signed", add_field, text, &error);

	TEST_ASSERT_EQUAL_INT(0, chdir(old_directory));
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, error.text);
	TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, "signature: "), text);
}

static void test_inspect_errors(void)
{
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_inspect_image(context, "missing", add_field, text, &error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_FOUND, error.code);
	ocre_error_clear(&error);
	assert_error(ocre_context_inspect_image(NULL, "image.wasm", add_field, text, &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no name or function");
	assert_error(ocre_context_inspect_image(context, NULL, add_field, text, &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no name or function");
	assert_error(ocre_context_inspect_image(context, "image.wasm", NULL, NULL, &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no name or function");
	TEST_ASSERT_EQUAL_STRING("", text);
}

static void test_tag(void)
{
	char first[256];

	store_image(tmp_dir, "other", NULL);
	snprintf(first, sizeof(first), "%s", strchr(list("image.wasm"), ' '));

	/* A name that another image has goes to this one. The other one is still there. */

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_tag_image(context, "image.wasm", "other", &error), error.text);
	TEST_ASSERT_EQUAL_STRING(first, strchr(list("other"), ' '));
	TEST_ASSERT_EQUAL_STRING(first, strchr(list("image.wasm"), ' '));
	assert_listed("- sha256:");

	/* Again, and with its own name */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_tag_image(context, "image.wasm", "other:latest", NULL));
	TEST_ASSERT_EQUAL_INT(0, ocre_context_tag_image(context, "other", "other", NULL));

	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_tag_image(context, "missing", "x", &error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_FOUND, error.code);
	ocre_error_clear(&error);
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_tag_image(context, "image.wasm", "X/y", NULL));
	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_tag_image(context, "image.wasm", "sha256:0123456789ab", NULL));
	assert_error(ocre_context_tag_image(NULL, "a", "b", &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no name");
	assert_error(ocre_context_tag_image(context, NULL, "b", &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no name");
	assert_error(ocre_context_tag_image(context, "a", NULL, &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no name");
}

/* The last name of an image that a container uses stays */
static void test_remove(void)
{
	char digest[80];
	struct ocre_container *container = create_container("c");

	TEST_ASSERT_EQUAL_INT(0, ocre_context_tag_image(context, "image.wasm", "other", NULL));
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_remove_image(context, "image.wasm", &error), error.text);
	assert_not_listed("image.wasm");
	assert_error(ocre_context_remove_image(context, "other", &error), 1, OCRE_ERROR_IN_USE,
		     "Image 'other' is used by container 'c'");
	assert_listed("other:latest ");

	/* Also with the digest, which would remove all its names */

	snprintf(digest, sizeof(digest), "%s", store_image(tmp_dir, "image.wasm", NULL));
	TEST_ASSERT_EQUAL_INT(1, ocre_context_remove_image(context, digest, NULL));
	assert_listed("image.wasm:latest ");
	assert_listed("other:latest ");

	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_remove_image(context, digest, &error), error.text);
	TEST_ASSERT_EQUAL_STRING("", list(NULL));

	TEST_ASSERT_LESS_THAN_INT(0, ocre_context_remove_image(context, "other", &error));
	TEST_ASSERT_EQUAL_INT(OCRE_ERROR_NOT_FOUND, error.code);
	ocre_error_clear(&error);
}

/* The name went to another image. The container still needs the old one. */
static void test_remove_moved_name(void)
{
	struct ocre_container *container = create_container("c");

	store_image(tmp_dir, "new", NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_tag_image(context, "new", "image.wasm", NULL));
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_remove_image(context, "image.wasm", &error), error.text);
	assert_listed("- sha256:");

	/* Without its name, only its container protects it */

	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_prune_images(context, false, false, add_image, text, &error),
				      error.text);
	assert_listed("- sha256:");
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));
	text[0] = '\0';
	TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_prune_images(context, false, false, add_image, text, &error),
				      error.text);
	TEST_ASSERT_EQUAL_STRING_LEN("- sha256:", text, 9);
	TEST_ASSERT_NULL(strstr(text + 9, "sha256:"));
	assert_not_listed("- sha256:");
	assert_listed("new:latest ");
}

static void test_prune(void)
{
	struct ocre_container *container = create_container("c");

	store_image(tmp_dir, "a", NULL);
	store_image(tmp_dir, "b", NULL);
	TEST_ASSERT_EQUAL_INT(0, ocre_context_tag_image(context, "a", "a:2", NULL));

	/* All of them have a name */

	TEST_ASSERT_EQUAL_INT(0, ocre_context_prune_images(context, false, false, add_image, text, NULL));
	TEST_ASSERT_EQUAL_STRING("", text);

	/* It only says what it would do. Each image is there once. */

	for (int i = 0; i < 2; i++) {
		text[0] = '\0';
		TEST_ASSERT_EQUAL_INT_MESSAGE(
			0, ocre_context_prune_images(context, true, i == 0, add_image, text, &error), error.text);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, "a:latest "), text);
		TEST_ASSERT_NOT_NULL_MESSAGE(strstr(text, "b:latest "), text);
		TEST_ASSERT_NULL_MESSAGE(strstr(text, "a:2"), text);
		TEST_ASSERT_NULL_MESSAGE(strstr(text, "image.wasm"), text);
		TEST_ASSERT_EQUAL_INT(i == 0, strstr(list(NULL), "a:2 ") != NULL);
	}

	assert_listed("image.wasm:latest ");
	TEST_ASSERT_EQUAL_INT(0, ocre_context_remove_container(context, container, NULL));

	assert_error(ocre_context_prune_images(NULL, false, false, add_image, text, &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no function");
	assert_error(ocre_context_prune_images(context, false, false, NULL, NULL, &error), -1, OCRE_ERROR_FAILED,
		     "There is no context or no function");
}

/* Without memory, each function fails and tells it, or does everything */
static void test_without_memory(void)
{
	const char *const names[] = {NAME, NULL};
	struct bytes tar = read_archive("ocre-image.tar.gz");
	const int fd = make_file(&tar);
	const int null = open("/dev/null", O_WRONLY | O_CLOEXEC);

	for (int function = 0; function < 7; function++) {
		bool failed = true;

		for (int n = 1; failed; n++) {
			int rc = 0;

			/* If the last try has failed in the middle, the name could already be gone */

			TEST_ASSERT_EQUAL_INT(0, lseek(fd, 0, SEEK_SET));
			TEST_ASSERT_EQUAL_INT_MESSAGE(0, ocre_context_load_image(context, fd, NULL, NULL, &error),
						      error.text);
			TEST_ASSERT_EQUAL_INT(0, lseek(fd, 0, SEEK_SET));
			text[0] = '\0';
			fail_alloc_start(n);

			switch (function) {
				case 0:
					rc = ocre_context_get_images(context, NULL, add_image, text, NULL);
					break;
				case 1:
					rc = ocre_context_inspect_image(context, NAME, add_field, text, NULL);
					break;
				case 2:
					rc = ocre_context_save_image(context, names, null, NULL);
					break;
				case 3:
					rc = ocre_context_tag_image(context, NAME, "a", NULL);
					break;
				case 4:
					rc = ocre_context_load_image(context, fd, "b", NULL, NULL);
					break;
				case 5:
					rc = ocre_context_prune_images(context, true, true, add_image, text, NULL);
					break;
				default:
					rc = ocre_context_remove_image(context, NAME, NULL);
					break;
			}

			failed = fail_alloc_stop();

			/* What an image says about itself can be shorter, because a warning is not worth a failure. If
			 * there is no memory to select what is needed of a file, everything is stored.
			 */

			const bool can_succeed = function == 1 || function == 4;

			if (!can_succeed || !failed) {
				char call[32];

				snprintf(call, sizeof(call), "Function %d, allocation %d", function, n);
				TEST_ASSERT_EQUAL_INT_MESSAGE(failed, rc != 0, call);
			}

			TEST_ASSERT_LESS_THAN_INT(1, rc);

			/* Without memory, it also could not remove its files. This happens at the next start. */

			TEST_ASSERT_EQUAL_INT(0, ocre_oci_store_clean(tmp_path("images"), true));

			if (function == 4) {
				TEST_ASSERT_EQUAL_INT(!rc, strstr(list(NULL), "b:latest ") != NULL);
				(void)ocre_context_remove_image(context, "b", NULL);
			}
		}

		TEST_ASSERT_EQUAL_INT(function != 6, strstr(list(NULL), NAME) != NULL);
	}

	close(null);
	close(fd);
	bytes_free(&tar);
}

int main(void)
{
	UNITY_BEGIN();
	RUN_TEST(test_list);
	RUN_TEST(test_list_errors);
	RUN_TEST(test_list_damaged);
	RUN_TEST(test_clean_at_start);
	RUN_TEST(test_old_files);
	RUN_TEST(test_load);
	RUN_TEST(test_load_platform);
	RUN_TEST(test_load_errors);
	RUN_TEST(test_save);
	RUN_TEST(test_save_to_slow_reader);
	RUN_TEST(test_inspect);
	RUN_TEST(test_inspect_names);
	RUN_TEST(test_inspect_newer);
	RUN_TEST(test_inspect_signature);
	RUN_TEST(test_inspect_errors);
	RUN_TEST(test_tag);
	RUN_TEST(test_remove);
	RUN_TEST(test_remove_moved_name);
	RUN_TEST(test_prune);
	RUN_TEST(test_without_memory);
	return UNITY_END();
}
