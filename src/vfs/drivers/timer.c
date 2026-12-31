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
#include <time.h>

#include <ocre/platform/clock.h>
#include <ocre/platform/config.h>

#include "../drivers.h"

/*
 * The drivers timer and timerfd. Each time that the file is opened, it is another timer. There is no thread or
 * interrupt: poll() tells how much time is left.
 */

/* In nanoseconds */

struct timer_mount {
	int64_t first; /* 0 if it does not start when it is opened */
	int64_t period;
};

struct timer {
	int64_t next;	   /* When it expires. 0 if it is not running */
	int64_t period;	   /* 0 if it only expires once */
	bool follows_date; /* next is a date, and not the time of ocre_vfs_now() */
	bool realtime;	   /* Only for timerfd: the clock of the absolute times */
};

static int64_t date_now(void)
{
	struct timespec now;

	clock_gettime(CLOCK_REALTIME, &now);

	return (int64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

/* Instead of an overflow, it is the largest number. For a timer, this is about 292 years. */

static int64_t add(int64_t a, int64_t b)
{
	return a > 0 && b > INT64_MAX - a ? INT64_MAX : a + b;
}

/* When a time starts that must not be too short, on the clock of the timer */

static int64_t start_time(bool follows_date)
{
	return (follows_date ? date_now() : ocre_vfs_now()) + ocre_platform_clock_delay();
}

/* How long until it expires. Negative if this was before. Only if it is running. */

static int64_t time_left(const struct timer *timer)
{
	return timer->next - (timer->follows_date ? date_now() : ocre_vfs_now());
}

/* How many times it expired since the last time that this was not 0 */

static int64_t expirations(const struct timer *timer)
{
	const int64_t left = timer->next ? time_left(timer) : 1;

	if (left > 0) {
		return 0;
	}

	return timer->period ? -left / timer->period + 1 : 1;
}

static void restart(struct timer *timer, int64_t count)
{
	timer->next = timer->period ? add(timer->next + (count - 1) * timer->period, timer->period) : 0;
}

/* Without options, mnt is NULL */

static int timer_open(void *mnt, const char *path, struct ocre_vfs_file *file)
{
	const struct timer_mount *mount = mnt;
	struct timer *timer = calloc(1, sizeof(*timer));

	if (!timer) {
		return -ENOMEM;
	}

	if (mount && mount->first) {
		timer->next = start_time(false) + mount->first;
		timer->period = mount->period;
	}

	file->data = timer;

	return 0;
}

static void timer_close(struct ocre_vfs_file *file)
{
	free(file->data);
}

/*
 * The driver timer, with text:
 *
 * - Write "every TIME", "every TIME after TIME" or "once TIME" to start it, and "stop" to stop it. The options every,
 *   after and once start it when it is opened.
 * - A time is a number with the unit us, ms or s. Without a unit, it is in milliseconds.
 * - A read waits until it expires, and returns how many times it expired since the last read, as a line of text.
 * - If it is not running, there is nothing to wait for, so a read returns the end of the file.
 */

/* About 10 years, in nanoseconds */

#define MAX_TIME (INT64_C(10) * 365 * 24 * 3600 * 1000000000)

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

static int timer_mount(const struct ocre_vfs_options *options, void **mnt, struct ocre_error *error)
{
	int64_t every = 0, after = 0, once = 0;

	if (!parse_option(options, "every", &every) || !parse_option(options, "after", &after) ||
	    !parse_option(options, "once", &once) || (every && once) || (after && !every)) {
		ocre_error_set(
			error, OCRE_ERROR_FAILED,
			"The options are every=TIME with after=TIME, or once=TIME. A time is a number that is not 0, "
			"with us, ms or s");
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

static ssize_t timer_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	struct timer *timer = file->data;

	if (!timer->next) {
		return 0;
	}

	int64_t count = expirations(timer);
	if (!count) {
		return -EAGAIN;
	}

	char text[24];

	/* The C library of Zephyr may not be able to print 64 bits. The next read gets the rest. */

	count = count < LONG_MAX ? count : LONG_MAX;

	int len = snprintf(text, sizeof(text), "%lu\n", (unsigned long)count);

	/* Do not lose the count if it does not fit */

	if ((size_t)len > size) {
		return -EMSGSIZE;
	}

	restart(timer, count);
	memcpy(buffer, text, len);

	return len;
}

static ssize_t timer_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	struct timer *timer = file->data;
	char text[80];

	const ssize_t done = ocre_vfs_first_line(buffer, size, text, sizeof(text));
	if (done < 0) {
		return done;
	}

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

		timer->next = start_time(false) + first;
		timer->period = period;
	}

	/* Another thread can be waiting for the previous time */

	ocre_vfs_notify(file);

	return done;
}

static int timer_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	const struct timer *timer = file->data;
	int64_t left = timer->next ? time_left(timer) : 0;

	if (left <= 0) {
		return OCRE_VFS_READ | OCRE_VFS_WRITE;
	}

	*timeout = left;

	return OCRE_VFS_WRITE;
}

static const char *const timer_options[] = {"every", "after", "once", NULL};

const struct ocre_vfs_driver ocre_vfs_timer_driver = {
	.name = "timer",
	.flags = OCRE_VFS_REACHES_NOTHING,
	.options = timer_options,
	.mount = timer_mount,
	.unmount = free,
	.open = timer_open,
	.close = timer_close,
	.read = timer_read,
	.write = timer_write,
	.poll = timer_poll,
};

/*
 * The driver timerfd, which works like the timerfd of Linux. A read returns the number as 8 bytes, or waits, also if
 * the timer is not running. All the numbers are little-endian, as in the container.
 *
 * There is no ioctl() in WASI, so what is written sets the timer. Its size says what it is. The page of the driver
 * describes it.
 */

/* What is written to choose the clock, as timerfd_create() does. It has the number of WASI for the clock. */

#define CLOCK_SIZE 4

/* What is written for timerfd_settime(), and where its parts are. A time has 8 bytes, in nanoseconds. */

enum {
	SET_FLAGS = 0, /* 4 bytes, and 4 that are 0 */
	SET_FIRST = 8,
	SET_PERIOD = 16,
	SET_NOW = 24, /* What each clock shows in the container, only for an absolute time */
	SET_SIZE = 40,
};

#define SET_ABSOLUTE 1

/* If somebody changes the date, nothing tells it. So look at it each second. */

#define DATE_CHECK   INT64_C(1000000000)

static uint64_t get_number(const uint8_t *data, size_t size)
{
	uint64_t number = 0;

	while (size--) {
		number = number << 8 | data[size];
	}

	return number;
}

static ssize_t timerfd_read(struct ocre_vfs_file *file, void *buffer, size_t size, uint64_t offset)
{
	struct timer *timer = file->data;
	uint8_t *data = buffer;

	if (size < sizeof(uint64_t)) {
		return -EINVAL;
	}

	int64_t count = expirations(timer);
	if (!count) {
		return -EAGAIN;
	}

	restart(timer, count);

	for (size_t i = 0; i < sizeof(uint64_t); i++) {
		data[i] = (uint8_t)((uint64_t)count >> (8 * i));
	}

	return sizeof(uint64_t);
}

static int timerfd_set_clock(struct timer *timer, const uint8_t *data)
{
	const uint64_t clock = get_number(data, CLOCK_SIZE);

	if (clock > 1) {
		return -EINVAL;
	}

	*timer = (struct timer){.realtime = !clock};

	return 0;
}

static int timerfd_set(struct timer *timer, const uint8_t *data)
{
	const uint64_t flags = get_number(data + SET_FLAGS, 8);
	const int64_t first = (int64_t)get_number(data + SET_FIRST, 8);
	const int64_t period = (int64_t)get_number(data + SET_PERIOD, 8);

	if (flags & ~(uint64_t)SET_ABSOLUTE || first < 0 || period < 0) {
		return -EINVAL;
	}

#ifdef OCRE_PLATFORM_CONTAINER_WITHOUT_DATE
	const bool follows_date = false;
#else
	const bool follows_date = flags && timer->realtime;
#endif
	int64_t next = 0;

	if (first) {
		next = add(start_time(follows_date), first);

		if (flags) {
			/* The clocks of the container can be different from the ones here, as on Zephyr */

			const int64_t now = (int64_t)get_number(data + SET_NOW + (timer->realtime ? 0 : 8), 8);

			if (now < 0) {
				return -EINVAL;
			}

			next -= now;
		}

		/* 0 would mean that it is not running */

		next = next > 0 ? next : 1;
	}

	timer->next = next;
	timer->period = period;
	timer->follows_date = follows_date;

	return 0;
}

static ssize_t timerfd_write(struct ocre_vfs_file *file, const void *buffer, size_t size, uint64_t offset)
{
	int rc = -EINVAL;

	if (size == CLOCK_SIZE) {
		rc = timerfd_set_clock(file->data, buffer);
	} else if (size == SET_SIZE) {
		rc = timerfd_set(file->data, buffer);
	}

	if (rc) {
		return rc;
	}

	/* Another thread can be waiting for the previous time */

	ocre_vfs_notify(file);

	return (ssize_t)size;
}

/* It is never ready to be written, as on Linux. A write does not wait for this. */

static int timerfd_poll(struct ocre_vfs_file *file, int64_t *timeout)
{
	const struct timer *timer = file->data;

	if (!timer->next) {
		return 0;
	}

	int64_t left = time_left(timer);

	if (left <= 0) {
		return OCRE_VFS_READ;
	}

	*timeout = timer->follows_date && left > DATE_CHECK ? DATE_CHECK : left;

	return 0;
}

/* For timerfd_gettime(). It cannot be read, because a read is for who waits for the timer. */

static int timerfd_file_stat(struct ocre_vfs_file *file, struct ocre_vfs_stat *st)
{
	const struct timer *timer = file->data;
	int64_t left = timer->next ? time_left(timer) : 0;

	if (left <= 0) {
		left = timer->next && timer->period ? timer->period - -left % timer->period : 0;
	}

	if (left > 0) {
		/* Not more than what the program has set. And 0 would mean that it is not running. */

		left -= ocre_platform_clock_delay();
		left = left > 0 ? left : 1;
	}

	st->size = (uint64_t)timer->period;
	st->mtime = (uint64_t)left;

	return 0;
}

const struct ocre_vfs_driver ocre_vfs_timerfd_driver = {
	.name = "timerfd",
	.flags = OCRE_VFS_REACHES_NOTHING,
	.open = timer_open,
	.close = timer_close,
	.read = timerfd_read,
	.write = timerfd_write,
	.poll = timerfd_poll,
	.file_stat = timerfd_file_stat,
};
