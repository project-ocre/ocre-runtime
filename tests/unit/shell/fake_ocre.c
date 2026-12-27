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

/* Context */

struct ocre_container *ocre_context_create_container(struct ocre_context *context, const char *image,
						     const char *container_id, bool detached,
						     const struct ocre_container_args *arguments)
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

	if (arguments->restart) {
		record(" restart=%s", arguments->restart);
	}

	if (arguments->interactive) {
		record(" interactive");
	}

	record(") ");

	if (fake.create_fails) {
		return NULL;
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

struct ocre_container *ocre_context_get_container_by_id(struct ocre_context *context, const char *id)
{
	check_context(context);

	for (int i = 0; i < FAKE_OCRE_CONTAINERS; i++) {
		if (fake.containers[i].id && !fake.containers[i].removed && !strcmp(fake.containers[i].id, id)) {
			return &fake.containers[i];
		}
	}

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

int ocre_context_remove_container(struct ocre_context *context, struct ocre_container *container)
{
	check_context(context);
	record("remove(%s) ", container->id);

	return fake.result;
}

int ocre_context_remove_volume(struct ocre_context *context, const char *name)
{
	check_context(context);
	record("remove_volume(%s) ", name);

	return fake.result;
}

int ocre_context_remove_image(struct ocre_context *context, const char *name)
{
	check_context(context);
	record("remove_image(%s) ", name);

	return fake.result;
}

int ocre_context_pull_image(struct ocre_context *context, const char *url, const char *name, int messages_fd)
{
	check_context(context);
	record("pull(%s %s fd=%d) ", url, name, messages_fd);

	if (!fake.result) {
		fake.images[0] = (struct ocre_image){.name = name, .size = 3, .sha256 = "abc"};
	}

	return fake.result;
}

int ocre_context_get_images(struct ocre_context *context, const char *name,
			    void (*callback)(void *arg, const struct ocre_image *image), void *arg)
{
	int count = 0;

	check_context(context);

	for (int i = 0; i < FAKE_OCRE_IMAGES; i++) {
		const struct ocre_image *image = &fake.images[i];

		if (image->name && (!name || !strcmp(image->name, name))) {
			callback(arg, image);
			count++;
		}
	}

	return fake.list_fails || (name && !count) ? -1 : 0;
}

int ocre_context_get_volumes(struct ocre_context *context, void (*callback)(void *arg, const char *name), void *arg)
{
	check_context(context);

	for (int i = 0; i < FAKE_OCRE_VOLUMES; i++) {
		if (fake.volumes[i]) {
			callback(arg, fake.volumes[i]);
		}
	}

	return fake.list_fails ? -1 : 0;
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
				void (*callback)(void *arg, const struct ocre_container_info *info), void *arg)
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

	return fake.list_fails || (id && !count) ? -1 : 0;
}

/* Container */

static int change(const char *name, const struct ocre_container *container)
{
	record("%s(%s) ", name, container->id);

	return fake.result;
}

int ocre_container_start_and_wait(struct ocre_container *container, int *status, int cancel_fd)
{
	if (fake.cancelled && cancel_fd >= 0 && !container->detached) {
		container->status = OCRE_CONTAINER_STATUS_RUNNING;
		fake.cancelled--;
		change("start", container);
		return 1;
	}

	if (status) {
		*status = container->detached ? 0 : container->exit_code;
	}

	return change("start", container);
}

bool ocre_container_is_detached(struct ocre_container *container)
{
	return container->detached;
}

int ocre_container_stop(struct ocre_container *container)
{
	int rc = change("stop", container);

	if (!rc && !fake.ignores_stop) {
		container->status = OCRE_CONTAINER_STATUS_STOPPED;
	}

	return rc;
}

int ocre_container_logs(struct ocre_container *container, bool follow, int cancel_fd, int stdout_fd, int stderr_fd)
{
	if (fake.cancelled && follow && cancel_fd >= 0) {
		record("logs(%s follow=1) ", container->id);
		return 1;
	}

	record("logs(%s follow=%d cancel=%d fds=%d,%d) ", container->id, follow, cancel_fd, stdout_fd, stderr_fd);

	return fake.result;
}

int ocre_container_set_foreground(struct ocre_container *container, int stdout_fd, int stderr_fd)
{
	container->foreground[0] = stdout_fd;
	container->foreground[1] = stderr_fd;

	return 0;
}

int ocre_container_attach(struct ocre_container *container, int stdin_fd, int stdout_fd, int stderr_fd,
			  const char *detach_keys)
{
	record("attach(%s fds=%d,%d,%d keys=%s) ", container->id, stdin_fd, stdout_fd, stderr_fd,
	       detach_keys ? detach_keys : "-");

	return fake.result;
}

int ocre_container_kill(struct ocre_container *container)
{
	int rc = change("kill", container);

	if (!rc) {
		fake.kill_time_ms = fake.time_ms + fake.kill_delay_ms;
		fake.killed = container;
		container->gone = fake.gone_after_kill;
	}

	return rc;
}

int ocre_container_pause(struct ocre_container *container)
{
	return change("pause", container);
}

int ocre_container_unpause(struct ocre_container *container)
{
	return change("unpause", container);
}

int ocre_container_wait(struct ocre_container *container, int *status, int cancel_fd)
{
	if (!fake.result && status) {
		*status = container->exit_code;
	}

	const int rc = change("wait", container);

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
