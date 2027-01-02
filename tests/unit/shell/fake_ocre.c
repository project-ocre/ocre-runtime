/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <unity.h>

#include "capture.h"
#include "fake_ocre.h"

struct fake_ocre fake;

static int context_address;
struct ocre_context *const fake_context = (struct ocre_context *)&context_address;

void fake_ocre_reset(void)
{
	memset(&fake, 0, sizeof(fake));
}

/* This replaces the one of the C library, so the tests do not have to wait */
int usleep(useconds_t usec)
{
	fake.time_ms += (int)(usec / 1000);

	return 0;
}

static void record(const char *fmt, ...)
{
	size_t len = strlen(fake.calls);
	va_list args;

	va_start(args, fmt);
	vsnprintf(fake.calls + len, sizeof(fake.calls) - len, fmt, args);
	va_end(args);
}

static void check_context(const struct ocre_context *context)
{
	if (context != fake_context) {
		record("WRONG_CONTEXT ");
	}
}

static void record_strings(const char *name, const char **strings)
{
	record(" %s=[", name);

	for (size_t i = 0; strings && strings[i]; i++) {
		record("%s%s", i ? "|" : "", strings[i]);
	}

	record("]");
}

/* What all the functions do with their last parameter */
static int fail(struct ocre_error *error, int rc)
{
	if (error) {
		*error = (struct ocre_error){0};

		if (rc) {
			ocre_error_set(error, OCRE_ERROR_FAILED, FAKE_OCRE_REASON);
		}
	}

	return rc;
}

/* Context */

struct ocre_container *ocre_context_create_container(struct ocre_context *context, const char *image,
						     const char *container_id, bool detached,
						     const struct ocre_container_args *arguments,
						     struct ocre_error *error)
{
	check_context(context);

	record("create(%s runtime=%s id=%s detached=%d%s fds=%d,%d,%d", image,
	       arguments->runtime ? arguments->runtime : "-", container_id ? container_id : "-", detached,
	       arguments->auto_remove ? " rm" : "", arguments->stdin_fd, arguments->stdout_fd, arguments->stderr_fd);
	record_strings("argv", arguments->argv);
	record_strings("envp", arguments->envp);
	record_strings("capabilities", arguments->capabilities);
	record_strings("mounts", arguments->mounts);

	if (arguments->devices && arguments->devices[0]) {
		record_strings("devices", arguments->devices);
	}

	if (arguments->no_needs && arguments->no_needs[0]) {
		record_strings("no_needs", arguments->no_needs);
	}

	if (arguments->entrypoint) {
		record(" entrypoint=[%s]", arguments->entrypoint);
	}

	if (arguments->restart) {
		record(" restart=%s", arguments->restart);
	}

	if (arguments->interactive) {
		record(" interactive");
	}

	record(") ");

	if (fail(error, fake.create_fails)) {
		return NULL;
	}

	for (int i = 0; fake.warnings[i]; i++) {
		arguments->warning(arguments->warning_arg, fake.warnings[i]);
	}

	/* The strings of the command line are valid until the end of the test */

	for (int i = 0; i < FAKE_OCRE_CONTAINERS; i++) {
		if (!fake.containers[i].id) {
			fake.containers[i].id = container_id ? container_id : "random";
			fake.containers[i].image = image;
			fake.containers[i].detached = detached;
			fake.containers[i].status = OCRE_CONTAINER_STATUS_CREATED;
			return &fake.containers[i];
		}
	}

	/* The test needs a larger table. To fail here would look like a failure that the test asked for. */

	abort();
}

struct ocre_container *ocre_context_get_container_by_id(struct ocre_context *context, const char *id,
							struct ocre_error *error)
{
	check_context(context);
	fail(error, 0);

	for (int i = 0; i < FAKE_OCRE_CONTAINERS; i++) {
		if (fake.containers[i].id && !fake.containers[i].removed && !strcmp(fake.containers[i].id, id)) {
			return &fake.containers[i];
		}
	}

	fail(error, -1);

	return NULL;
}

int ocre_context_hold_container(struct ocre_context *context, struct ocre_container *container)
{
	check_context(context);

	if (container->gone) {
		return -1;
	}

	container->held++;

	return 0;
}

void ocre_container_release(struct ocre_container *container)
{
	if (container) {
		container->held--;
	}
}

int ocre_context_remove_container(struct ocre_context *context, struct ocre_container *container,
				  struct ocre_error *error)
{
	check_context(context);
	record("remove(%s) ", container->id);

	return fail(error, fake.result);
}

int ocre_context_remove_volume(struct ocre_context *context, const char *name, struct ocre_error *error)
{
	check_context(context);
	record("remove_volume(%s) ", name);

	return fail(error, fake.result);
}

int ocre_context_remove_image(struct ocre_context *context, const char *name, struct ocre_error *error)
{
	check_context(context);
	record("remove_image(%s) ", name);

	return fail(error, fake.result);
}

static int load(const char *name, const struct ocre_image_options *options, struct ocre_error *error)
{
	record("name=%s platform=%s) ", name ? name : "-", options->platform ? options->platform : "-");

	for (int i = 0; options->loaded && fake.loaded[i]; i++) {
		options->loaded(options->arg, fake.loaded[i], "sha256:0123");
	}

	return fail(error, fake.result);
}

int ocre_context_download_image(struct ocre_context *context, const char *url, const char *name, int messages_fd,
				const struct ocre_image_options *options, struct ocre_error *error)
{
	check_context(context);
	record("download(%s fd=%d ", url, captured_number(messages_fd));

	return load(name, options, error);
}

int ocre_context_pull_image(struct ocre_context *context, const char *name, int messages_fd,
			    const struct ocre_image_options *options, struct ocre_error *error)
{
	check_context(context);

	if (options->if_registry && !fake.has_registry) {
		return 0;
	}

	record("pull(%s fd=%d %s%s", name, captured_number(messages_fd), options->plain_http ? "http " : "",
	       options->if_registry ? "if_registry " : "");

	for (int i = 0; fake.warnings[i]; i++) {
		options->warning(options->arg, fake.warnings[i]);
	}

	return load(NULL, options, error);
}

int ocre_context_login(struct ocre_context *context, const char *registry, const char *user, const char *password,
		       struct ocre_error *error)
{
	check_context(context);
	record("login(%s %s %s)", registry, user ? user : "-", password ? password : "-");

	return fail(error, fake.result);
}

int ocre_context_load_image(struct ocre_context *context, int fd, const char *name,
			    const struct ocre_image_options *options, struct ocre_error *error)
{
	char content[64] = "";

	check_context(context);
	TEST_ASSERT_GREATER_OR_EQUAL(0, read(fd, content, sizeof(content) - 1));
	record("load(%s %s", fd == fake.input ? "stdin" : content, fd == fake.input ? content : "");

	return load(name, options, error);
}

int ocre_context_save_image(struct ocre_context *context, const char *const *names, int fd, struct ocre_error *error)
{
	check_context(context);
	record("save(%s", captured_number(fd) == STDOUT_FILENO ? "stdout" : "file");
	record_strings("names", (const char **)names);
	record(") ");

	if (fake.saved_content) {
		TEST_ASSERT_EQUAL(strlen(fake.saved_content),
				  write(fd, fake.saved_content, strlen(fake.saved_content)));
	}

	return fail(error, fake.result);
}

int ocre_context_tag_image(struct ocre_context *context, const char *name, const char *new_name,
			   struct ocre_error *error)
{
	check_context(context);
	record("tag(%s %s) ", name, new_name);

	return fail(error, fake.result);
}

int ocre_context_inspect_image(struct ocre_context *context, const char *name,
			       void (*callback)(void *arg, const char *field, const char *value), void *arg,
			       struct ocre_error *error)
{
	check_context(context);
	record("inspect(%s) ", name);

	for (int i = 0; !fake.result && fake.fields[i]; i += 2) {
		callback(arg, fake.fields[i], fake.fields[i + 1]);
	}

	return fail(error, fake.result);
}

int ocre_context_prune_images(struct ocre_context *context, bool all, bool dry_run,
			      void (*callback)(void *arg, const struct ocre_image *image), void *arg,
			      struct ocre_error *error)
{
	check_context(context);
	record("prune(all=%d dry_run=%d) ", all, dry_run);

	for (int i = 0; i < FAKE_OCRE_IMAGES && fake.images[i].digest; i++) {
		callback(arg, &fake.images[i]);
	}

	return fail(error, fake.result);
}

int ocre_context_get_images(struct ocre_context *context, const char *name,
			    void (*callback)(void *arg, const struct ocre_image *image), void *arg,
			    struct ocre_error *error)
{
	int count = 0;

	check_context(context);

	for (int i = 0; i < FAKE_OCRE_IMAGES; i++) {
		const struct ocre_image *image = &fake.images[i];

		if ((image->name || image->digest) && (!name || (image->name && !strcmp(image->name, name)))) {
			callback(arg, image);
			count++;
		}
	}

	if (name && !count && !fake.list_fails) {
		*error = (struct ocre_error){0};
		ocre_error_set(error, OCRE_ERROR_NOT_FOUND, FAKE_OCRE_REASON);
		return -1;
	}

	return fail(error, fake.list_fails ? -1 : 0);
}

int ocre_context_get_volumes(struct ocre_context *context, void (*callback)(void *arg, const char *name), void *arg,
			     struct ocre_error *error)
{
	check_context(context);

	for (int i = 0; i < FAKE_OCRE_VOLUMES; i++) {
		if (fake.volumes[i]) {
			callback(arg, fake.volumes[i]);
		}
	}

	return fail(error, fake.list_fails ? -1 : 0);
}

int ocre_context_get_container_count(struct ocre_context *context)
{
	int count = 0;

	check_context(context);

	for (int i = 0; i < FAKE_OCRE_CONTAINERS; i++) {
		count += fake.containers[i].id != NULL;
	}

	return fake.list_fails ? -1 : count;
}

int ocre_context_get_containers(struct ocre_context *context, const char *id,
				void (*callback)(void *arg, const struct ocre_container_info *info), void *arg,
				struct ocre_error *error)
{
	int count = 0;

	check_context(context);

	for (int i = 0; i < FAKE_OCRE_CONTAINERS; i++) {
		const struct ocre_container *container = &fake.containers[i];
		const struct ocre_container_info info = {
			.id = container->id,
			.image = container->image,
			.status = container->status,
			.detached = container->detached,
		};

		if (container->id && !container->removed && !container->gone && (!id || !strcmp(container->id, id))) {
			callback(arg, &info);
			count++;
		}
	}

	return fail(error, fake.list_fails || (id && !count) ? -1 : 0);
}

/* Container */

static int change(const char *name, const struct ocre_container *container, struct ocre_error *error)
{
	record("%s(%s) ", name, container->id);

	return fail(error, fake.result);
}

int ocre_container_start_and_wait(struct ocre_container *container, int *status, int cancel_fd,
				  struct ocre_error *error)
{
	if (fake.cancelled && cancel_fd >= 0 && !container->detached) {
		container->status = OCRE_CONTAINER_STATUS_RUNNING;
		fake.cancelled--;
		change("start", container, NULL);
		fail(error, 0);
		return 1;
	}

	if (status) {
		*status = container->detached ? 0 : container->exit_code;
	}

	return change("start", container, error);
}

bool ocre_container_is_detached(struct ocre_container *container)
{
	return container->detached;
}

/* The shell only passes on what the user wants */
static int end_and_wait(const char *name, struct ocre_container *container, int cancel_fd, struct ocre_error *error)
{
	if (fake.cancelled && cancel_fd >= 0) {
		fake.cancelled--;
		change(name, container, NULL);
		fail(error, 0);
		return 1;
	}

	return change(name, container, error);
}

int ocre_container_stop_and_wait(struct ocre_container *container, int timeout_ms, int cancel_fd,
				 struct ocre_error *error)
{
	fake.stop_timeout_ms = timeout_ms;

	return end_and_wait("stop", container, cancel_fd, error);
}

int ocre_container_kill_and_wait(struct ocre_container *container, int cancel_fd, struct ocre_error *error)
{
	return end_and_wait("kill", container, cancel_fd, error);
}

int ocre_container_logs(struct ocre_container *container, bool follow, int cancel_fd, int stdout_fd, int stderr_fd,
			struct ocre_error *error)
{
	if (fake.cancelled && follow && cancel_fd >= 0) {
		record("logs(%s follow=1) ", container->id);
		fail(error, 0);
		return 1;
	}

	record("logs(%s follow=%d cancel=%d fds=%d,%d) ", container->id, follow, cancel_fd, captured_number(stdout_fd),
	       captured_number(stderr_fd));

	return fail(error, fake.result);
}

int ocre_container_set_foreground(struct ocre_container *container, int stdout_fd, int stderr_fd)
{
	container->foreground[0] = stdout_fd;
	container->foreground[1] = stderr_fd;

	return 0;
}

int ocre_container_set_input(struct ocre_container *container, int stdin_fd)
{
	record("input(%s %d) ", container->id, stdin_fd);

	return 0;
}

int ocre_container_attach(struct ocre_container *container, int stdin_fd, int stdout_fd, int stderr_fd,
			  const char *detach_keys, struct ocre_error *error)
{
	record("attach(%s fds=%d,%d,%d keys=%s) ", container->id, stdin_fd, captured_number(stdout_fd),
	       captured_number(stderr_fd), detach_keys ? detach_keys : "-");

	/* With 1, the user has left it running, which is not an error */

	return fake.result > 0 ? fake.result : fail(error, fake.result);
}

int ocre_container_kill(struct ocre_container *container, struct ocre_error *error)
{
	int rc = change("kill", container, error);

	if (!rc) {
		fake.kill_time_ms = fake.time_ms + fake.kill_delay_ms;
		fake.killed = container;
		container->gone = fake.gone_after_kill;
	}

	return rc;
}

int ocre_container_pause(struct ocre_container *container, struct ocre_error *error)
{
	return change("pause", container, error);
}

int ocre_container_unpause(struct ocre_container *container, struct ocre_error *error)
{
	return change("unpause", container, error);
}

int ocre_container_wait(struct ocre_container *container, int *status, int cancel_fd, struct ocre_error *error)
{
	if (!fake.result && status) {
		*status = container->exit_code;
	}

	const int rc = change("wait", container, NULL);

	fail(error, container->gone ? -1 : fake.cancelled && cancel_fd >= 0 ? 0 : rc);

	if (container->gone) {
		return -1;
	}

	if (fake.cancelled && cancel_fd >= 0) {
		fake.cancelled--;
		return 1;
	}

	if (container == fake.killed) {
		fake.time_ms = fake.kill_time_ms;
	}

	return rc;
}

ocre_container_status_t ocre_container_get_status(struct ocre_container *container)
{
	if (container == fake.killed && fake.time_ms >= fake.kill_time_ms) {
		container->status = OCRE_CONTAINER_STATUS_STOPPED;
		fake.killed = NULL;
	}

	return container->status;
}

const char *ocre_container_get_id(const struct ocre_container *container)
{
	return container->id;
}

const char *ocre_container_get_image(const struct ocre_container *container)
{
	return container->removed ? NULL : container->image;
}
