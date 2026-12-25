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

LOG_MODULE_REGISTER(vfs_watch, CONFIG_OCRE_LOG_LEVEL);

/*
 * One thread waits for the files of the host that the drivers use. It only exists while there is something to watch.
 */

/* Without the thread, try again after this time */

#define FALLBACK_WAIT 20000000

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
static bool waiting; /* The thread is in poll(), and uses the watches without the lock */
static unsigned int rounds;
static int event;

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

	if (rc < 0) {
		return errno == EINTR;
	}

	if (new_pfds[0].revents) {
		ocre_platform_event_drain(event);
	}

	for (nfds_t i = 1; i < count; i++) {
		struct watch *watch = new_active[i];

		/* With the lock, because after ocre_vfs_unwatch() the file must not be used */

		if (new_pfds[i].revents && !watch->removed) {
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

	pthread_detach(thread);
	running = true;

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

void ocre_vfs_watch(struct ocre_vfs_file *file, int fd, int events, int64_t *timeout)
{
	short poll_events = (short)((events & OCRE_VFS_READ ? POLLIN : 0) | (events & OCRE_VFS_WRITE ? POLLOUT : 0));

	pthread_mutex_lock(&lock);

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

	if (!watch || !start_thread_locked()) {
		if (*timeout > FALLBACK_WAIT) {
			*timeout = FALLBACK_WAIT;
		}
	} else if (watch->fd != fd || watch->events != poll_events) {
		watch->fd = fd;
		watch->events = poll_events;

		if (waiting) {
			ocre_platform_event_raise(event);
		}
	}

	pthread_mutex_unlock(&lock);
}

void ocre_vfs_unwatch(struct ocre_vfs_file *file)
{
	pthread_mutex_lock(&lock);

	struct watch **position = find_locked(file);
	struct watch *watch = *position;

	if (watch) {
		*position = watch->next;
		watches_count--;
		watch->removed = true;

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
