/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../drivers.h"

/*
 * Each time that the file is opened, it is another timer.
 *
 * - Write "every TIME", "every TIME after TIME" or "once TIME" to start it, and "stop" to stop it. The options every,
 *   after and once start it when it is opened.
 * - A time is a number with the unit us, ms or s. Without a unit, it is in milliseconds.
 * - A read waits until it expires, and returns how many times it expired since the last read, as a line of text.
 * - If it is not running, there is nothing to wait for, so a read returns the end of the file.
 *
 * There is no thread or interrupt: poll() tells how much time is left.
 */

/* About 10 years, in nanoseconds */

#define MAX_TIME (INT64_C(10) * 365 * 24 * 3600 * 1000000000)

/* In nanoseconds */

struct timer_mount {
	int64_t first; /* 0 if it does not start when it is opened */
	int64_t period;
};

struct timer {
	int64_t next;	/* When it expires. 0 if it is not running */
	int64_t period; /* 0 if it only expires once */
};

static void timer_set(struct timer *timer, int64_t first, int64_t period)
{
	timer->next = ocre_vfs_now() + first;
	timer->period = period;
}

/* Returns what follows, or NULL if it is not a valid time */

static const char *parse_time(const char *text, int64_t *time)
{
	static const struct {
		const char *name;
		int64_t ns;
	} units[] = {{"us", 1000}, {"ms", 1000000}, {"s", 1000000000}};
	int64_t unit = 1000000;
	int64_t number = 0;

	if (*text < '0' || *text > '9') {
		return NULL;
	}

	for (; *text >= '0' && *text <= '9'; text++) {
		if (number > MAX_TIME / 10) {
			return NULL;
		}

		number = number * 10 + (*text - '0');
	}

	for (size_t i = 0; i < sizeof(units) / sizeof(units[0]); i++) {
		const size_t len = strlen(units[i].name);

		if (!strncmp(text, units[i].name, len)) {
			unit = units[i].ns;
			text += len;
			break;
		}
	}

	if (!number || number > MAX_TIME / unit) {
		return NULL;
	}

	*time = number * unit;

	return text;
}

/* Returns false if it has another value. If it was not given, the time does not change. */

static bool parse_option(const struct ocre_vfs_options *options, const char *name, int64_t *time)
{
	const char *text = ocre_vfs_option(options, name);

	if (!text) {
		return true;
	}

	const char *end = parse_time(text, time);

	return end && !*end;
}

static int timer_mount(const struct ocre_vfs_options *options, void **mnt)
{
	int64_t every = 0, after = 0, once = 0;

	if (!parse_option(options, "every", &every) || !parse_option(options, "after", &after) ||
	    !parse_option(options, "once", &once) || (every && once) || (after && !every)) {
		return -EINVAL;
	}

	struct timer_mount *mount = malloc(sizeof(*mount));
	if (!mount) {
		return -ENOMEM;
	}

	mount->first = after ? after : every ? every : once;
	mount->period = every;
	*mnt = mount;

	return 0;
}

static int timer_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	const struct timer_mount *mount = mnt;
	struct timer *timer = calloc(1, sizeof(*timer));

	if (!timer) {
		return -ENOMEM;
	}

	if (mount->first) {
		timer_set(timer, mount->first, mount->period);
	}

	file->data = timer;

	return 0;
}

static void timer_close(struct ocre_vfs_file *file)
{
	free(file->data);
}

static ssize_t timer_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	struct timer *timer = file->data;

	if (!timer->next) {
		return 0;
	}

	int64_t late = ocre_vfs_now() - timer->next;
	if (late < 0) {
		return -EAGAIN;
	}

	int64_t count = timer->period ? late / timer->period + 1 : 1;
	char text[24];

	/* The C library of Zephyr may not be able to print 64 bits */

	int len = snprintf(text, sizeof(text), "%lu\n", (unsigned long)(count < LONG_MAX ? count : LONG_MAX));

	/* Do not lose the count if it does not fit */

	if ((size_t)len > size) {
		return -EMSGSIZE;
	}

	timer->next = timer->period ? timer->next + count * timer->period : 0;
	memcpy(buffer, text, len);

	return len;
}

static ssize_t timer_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	struct timer *timer = file->data;
	char text[80];

	if (size >= sizeof(text)) {
		return -EINVAL;
	}

	memcpy(text, buffer, size);
	text[size] = '\0';
	text[strcspn(text, "\n")] = '\0';

	if (!strcmp(text, "stop")) {
		timer->next = 0;
	} else {
		const bool periodic = !strncmp(text, "every ", 6);
		int64_t first;

		if (!periodic && strncmp(text, "once ", 5)) {
			return -EINVAL;
		}

		const char *end = parse_time(strchr(text, ' ') + 1, &first);
		const int64_t period = periodic && end ? first : 0;

		if (period && !strncmp(end, " after ", 7)) {
			end = parse_time(end + 7, &first);
		}

		if (!end || *end) {
			return -EINVAL;
		}

		timer_set(timer, first, period);
	}

	/* Another thread can be waiting for the previous time */

	ocre_vfs_notify(file);

	return (ssize_t)size;
}

/* cppcheck-suppress constParameterCallback ; this is the type of the callback */
static int timer_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	const struct timer *timer = file->data;
	int64_t left = timer->next ? timer->next - ocre_vfs_now() : 0;

	if (left <= 0) {
		return OCRE_VFS_READ | OCRE_VFS_WRITE;
	}

	*timeout = left;

	return OCRE_VFS_WRITE;
}

static const char *const timer_options[] = {"every", "after", "once", NULL};

const struct ocre_vfs_driver ocre_vfs_timer_driver = {
	.name = "timer",
	.options = timer_options,
	.mount = timer_mount,
	.unmount = free,
	.open = timer_open,
	.close = timer_close,
	.read = timer_read,
	.write = timer_write,
	.poll = timer_poll,
};
