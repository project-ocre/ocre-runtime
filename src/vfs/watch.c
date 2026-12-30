/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>

#include <ocre/platform/config.h>
#include <ocre/platform/event.h>
#include <ocre/platform/log.h>

#include <ocre/vfs.h>

#include "drivers.h"

LOG_MODULE_REGISTER(vfs_watch, CONFIG_OCRE_LOG_LEVEL);

/*
 * One thread waits for the files of the host that the drivers use. It only exists while there is something to watch.
 */

/* Without the thread, or if it already waits for too many files, try again after this time */

#define FALLBACK_WAIT 20000000

#ifdef CONFIG_OCRE_VFS_NO_WATCH_THREAD

/* The system does not allow a thread that waits for these files. Who waits for one looks again from time to time. */

void ocre_vfs_watch(struct ocre_vfs_file *file, int fd, int events, int64_t *timeout)
{
	if (*timeout > FALLBACK_WAIT) {
		*timeout = FALLBACK_WAIT;
	}
}

void ocre_vfs_unwatch(struct ocre_vfs_file *file)
{
}

#else

/* After the thread failed, or could not be started, do not try again before this time. If not, who waits would start
 * a thread that fails, again and again. */

#define THREAD_RETRY INT64_C(1000000000)

struct watch {
	struct ocre_vfs_file *file;
	int fd;
	short events; /* 0 if nobody is interested now */
	bool removed;
	struct watch *next;
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t round_finished = PTHREAD_COND_INITIALIZER;
static struct watch *watches;
static size_t watches_count;
static bool running;
static bool waiting;	 /* The thread is in poll(), and uses the watches without the lock */
static size_t max_files; /* The system cannot wait for more. Only known after it failed. */
static unsigned int rounds;
static int event;
static int64_t retry_at; /* 0 if a thread can be started now */
static unsigned int program;

/* The thread is gone together with the program that had it, and so are the files */

static void check_program_locked(void)
{
	if (ocre_vfs_is_other_program(&program)) {
		watches = NULL;
		watches_count = 0;
		running = false;
		waiting = false;
		retry_at = 0;
	}
}

/* Returns false if there is not enough memory */

static bool run_round_locked(struct pollfd **pfds, struct watch ***active)
{
	size_t max = watches_count + 1;
	nfds_t count = 1;

	struct pollfd *new_pfds = realloc(*pfds, max * sizeof(**pfds));
	if (!new_pfds) {
		return false;
	}

	*pfds = new_pfds;

	struct watch **new_active = realloc(*active, max * sizeof(**active));
	if (!new_active) {
		return false;
	}

	*active = new_active;

	new_pfds[0] = (struct pollfd){.fd = event, .events = POLLIN};

	for (struct watch *watch = watches; watch; watch = watch->next) {
		if (watch->events) {
			new_active[count] = watch;
			new_pfds[count++] = (struct pollfd){.fd = watch->fd, .events = watch->events};
		}
	}

	waiting = true;
	pthread_mutex_unlock(&lock);

	int rc = poll(new_pfds, count, -1);

	pthread_mutex_lock(&lock);
	waiting = false;
	rounds++;
	pthread_cond_broadcast(&round_finished);

	if (rc < 0 && errno == EINTR) {
		return true;
	}

	/* There can be more files than the system can wait for, such as CONFIG_ZVFS_POLL_MAX on Zephyr. Everybody tries
	 * again, and then the last ones have to look by themselves. */

	const bool too_many = rc < 0 && count > 2;

	if (too_many) {
		max_files = count - 2;
		LOG_WRN("Failed to wait for %d files of the drivers: %d. Some of them are slower now", (int)count - 1,
			errno);
	} else if (rc < 0) {
		return false;
	}

	if (!too_many && new_pfds[0].revents) {
		ocre_platform_event_drain(event);
	}

	for (nfds_t i = 1; i < count; i++) {
		struct watch *watch = new_active[i];

		/* With the lock, because after ocre_vfs_unwatch() the file must not be used */

		if ((too_many || new_pfds[i].revents) && !watch->removed) {
			watch->events = 0;
			ocre_vfs_notify(watch->file);
		}
	}

	return true;
}

static void *watch_thread(void *arg)
{
	struct pollfd *pfds = NULL;
	struct watch **active = NULL;

	pthread_mutex_lock(&lock);

	while (watches) {
		if (!run_round_locked(&pfds, &active)) {
			/* Who is waiting has to try by itself from now on */

			LOG_ERR("Failed to wait for the files of the drivers: %d", errno);

			for (struct watch *watch = watches; watch; watch = watch->next) {
				watch->events = 0;
				ocre_vfs_notify(watch->file);
			}

			retry_at = ocre_vfs_now() + THREAD_RETRY;
			break;
		}
	}

	running = false;
	close(event);

	pthread_mutex_unlock(&lock);

	free(pfds);
	free(active);

	return NULL;
}

static bool start_thread_locked(void)
{
	pthread_t thread;

	if (running) {
		return true;
	}

	if (retry_at && ocre_vfs_now() < retry_at) {
		return false;
	}

	retry_at = ocre_vfs_now() + THREAD_RETRY;

	event = ocre_platform_event_create();
	if (event < 0) {
		LOG_WRN("Failed to create an event: %d", errno);
		return false;
	}

	/* On Zephyr, the attributes would have to exist for as long as the thread, because they have its stack */

	int rc = pthread_create(&thread, NULL, watch_thread, NULL);
	if (rc) {
		LOG_WRN("Failed to create the thread that waits for the files of the drivers: %d", rc);
		close(event);
		return false;
	}

	retry_at = 0;

	pthread_detach(thread);
	running = true;
	max_files = SIZE_MAX;

	return true;
}

static struct watch **find_locked(const struct ocre_vfs_file *file)
{
	struct watch **watch = &watches;

	while (*watch && (*watch)->file != file) {
		watch = &(*watch)->next;
	}

	return watch;
}

static bool is_full_locked(void)
{
	size_t count = 0;

	for (const struct watch *watch = watches; watch; watch = watch->next) {
		count += watch->events != 0;
	}

	return count >= max_files;
}

void ocre_vfs_watch(struct ocre_vfs_file *file, int fd, int events, int64_t *timeout)
{
	short poll_events = (short)((events & OCRE_VFS_READ ? POLLIN : 0) | (events & OCRE_VFS_WRITE ? POLLOUT : 0));

	pthread_mutex_lock(&lock);
	check_program_locked();

	struct watch *watch = *find_locked(file);

	if (!watch) {
		watch = calloc(1, sizeof(*watch));
		if (watch) {
			watch->file = file;
			watch->next = watches;
			watches = watch;
			watches_count++;
		}
	}

	if (!watch || !start_thread_locked() || (!watch->events && is_full_locked())) {
		if (*timeout > FALLBACK_WAIT) {
			*timeout = FALLBACK_WAIT;
		}
	} else if (watch->fd != fd || watch->events != poll_events) {
		/* All the threads that wait for this file share the watch. If the driver now leaves out an event that
		 * did not happen before, it has happened in the meantime, and another thread can wait for it. */

		const bool notify = watch->events && (watch->fd != fd || (watch->events & ~poll_events));

		watch->fd = fd;
		watch->events = poll_events;

		if (waiting) {
			ocre_platform_event_raise(event);
		}

		if (notify) {
			ocre_vfs_notify(file);
		}
	}

	pthread_mutex_unlock(&lock);
}

void ocre_vfs_unwatch(struct ocre_vfs_file *file)
{
	pthread_mutex_lock(&lock);
	check_program_locked();

	struct watch **position = find_locked(file);
	struct watch *watch = *position;

	if (watch) {
		*position = watch->next;
		watches_count--;
		watch->removed = true;

		/* The files that could not be watched are gone. The next ones can try. */

		if (!watches) {
			retry_at = 0;
		}

		if (waiting) {
			unsigned int round = rounds;

			ocre_platform_event_raise(event);

			while (rounds == round) {
				pthread_cond_wait(&round_finished, &lock);
			}
		}
	}

	pthread_mutex_unlock(&lock);

	free(watch);
}

#endif /* CONFIG_OCRE_VFS_NO_WATCH_THREAD */
