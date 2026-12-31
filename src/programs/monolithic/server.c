/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The server for NuttX and Zephyr. It runs the containers with the Ocre Library, and serves the requests of the ocre
 * command and of other clients. docs/how-it-works/ControlProtocol.md describes them, and execute.c executes them.
 *
 * Each request has its own thread, because it can take as long as a container runs. The main thread waits for new
 * clients, and for the ones that are gone.
 *
 * A client can send one request after the other. Between two of them, its connection has one of the places, but no
 * thread waits for it. If somebody else needs the place, the connection is closed.
 *
 * A thread stays for the next request, so there are as many as there were requests at the same time. Otherwise, each
 * request would allocate and free a stack, and the stacks of the containers that start in between would divide the
 * memory into parts that are too small for another one.
 *
 * Do not call the library while the mutex below is locked. Some of its functions take long, and it calls read_input(),
 * which needs the mutex too.
 */

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/ipc/transport.h>
#include <ocre/platform/config.h>
#include <ocre/platform/event.h>
#include <ocre/platform/local.h>
#include <ocre/platform/stream.h>
#include <ocre/platform/terminal.h>

#include "../common/answer.h"
#include "../common/execute.h"
#include "server.h"

#define RETRY_INTERVAL_MS 50

/* How long a client can take to send its request, or to receive the answer. Until then it has one of the places, and
 * the server cannot end.
 */
#define CLIENT_TIMEOUT_MS 10000

/* How long the containers can take to end when the server stops. Then they are killed. */
#define STOP_TIMEOUT_MS	  10000

/* Then, how often to look for new containers if there are still requests */
#define STOP_INTERVAL_MS  1000

/* The containers do not start by themselves without CONFIG_OCRE_KEEP_CONTAINERS */
#ifdef CONFIG_OCRE_START_DELAY
#define START_DELAY_MS (CONFIG_OCRE_START_DELAY * 1000)
#else
#define START_DELAY_MS 0
#endif

#define NEVER		INT64_MAX

/* How long a client can take to read the answer before it can lose its place. It still gets all of it. */
#define READ_TIMEOUT_MS 1000

struct client {
	bool has_thread; /* It waits for work if there is no request */
	pthread_t thread;

	bool used;
	int socket;
	int64_t idle_since; /* INT64_MAX if there is a request */
	bool continued;	    /* It was idle, and then it has sent something, or is gone */

	/* The rest is for one request */
	int fds[OCRE_IPC_STDIO_COUNT]; /* Negative if it did not send them, or if they are closed */

	/* These are known after the request was received */
	bool received;
	bool is_terminal;
	bool reads_input; /* The thread reads it, for "attach" */
	bool prints;	  /* It only copies output, so it can be interrupted if the user is gone */

	bool gone;     /* Nobody waits for the answer anymore */
	bool finished; /* The thread does not need this anymore */
	bool keep;     /* It has the answer, so there can be another request */

	struct ocre_container *foreground; /* The container that it waits for. It is killed if the user is gone. */
	bool killing;			   /* The main thread uses it now, so it must stay valid */
};

/* On NuttX, these keep their values after the program ends, so they are initialized each time that it starts */
static struct client clients[CONFIG_OCRE_MAX_COMMANDS];
static pthread_mutex_t mutex;
static pthread_cond_t killed;
static pthread_cond_t work; /* There is a new request, or the threads have to end */
static bool ending;
static struct ocre_context *context;
static volatile bool stopping;
static int listener = -1;
static int wake = -1; /* To end the poll() of the main thread */

static int64_t get_time_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void wake_up(void)
{
	ocre_platform_event_raise(wake);
}

/* The user does not wait for the answer anymore, but there can still be something to do. The mutex must be locked. */
static void forget_user(struct client *client)
{
	client->gone = true;

	for (int i = STDOUT_FILENO; i <= STDERR_FILENO; i++) {
		if (client->fds[i] >= 0) {
			ocre_platform_local_discard(client->fds[i]);
		}
	}
}

/* The next functions run in the thread of the client */

static void set_foreground(void *arg, struct ocre_container *container, bool keep)
{
	struct client *client = arg;

	pthread_mutex_lock(&mutex);

	client->foreground = keep ? NULL : container;

	while (client->killing) {
		pthread_cond_wait(&killed, &mutex);
	}

	pthread_mutex_unlock(&mutex);

	/* The user could already be gone */

	wake_up();
}

/* What the user types, for "attach". For the other requests, it only tells if the client is gone, to cancel their wait.
 * Check ocre_container_attach() and ocre_container_wait().
 */
static ssize_t read_input(void *arg, void *data, size_t size)
{
	struct client *client = arg;

	pthread_mutex_lock(&mutex);
	const bool gone = client->gone;
	pthread_mutex_unlock(&mutex);

	if (gone) {
		return -ECONNRESET;
	}

	if (!client->reads_input) {
		return 0;
	}

	const ssize_t len = ocre_platform_read_available(client->fds[STDIN_FILENO], data, size);

	if (len < 0 && errno == EAGAIN) {
		return 0;
	}

	if (len <= 0 && client->is_terminal) {
		/* The connection was closed. For a file or a pipe, this is only the end of the input. */

		pthread_mutex_lock(&mutex);
		forget_user(client);
		pthread_mutex_unlock(&mutex);
	}

	return len > 0 ? len : 0;
}

/* Receive the request and the files. Returns an error if it is not valid. Then it is the answer. If the client is gone
 * or takes too long, received is false after this. The main thread does not wait for the connection before that.
 */
static enum ocre_ipc_error receive_request(struct client *client, struct ocre_ipc_message *request)
{
	ssize_t n;
	size_t len = 0;
	size_t fd_count = 0;
	const int64_t deadline = get_time_ms() + CLIENT_TIMEOUT_MS;

	/* One more byte, to know if there is something after the largest request */

	const size_t size = OCRE_IPC_REQUEST_MAX + 1;

	char *data = malloc(size);

	*request = (struct ocre_ipc_message){.error = OCRE_IPC_ERROR_FAILED};

	do {
		struct pollfd pfd = {.fd = client->socket, .events = POLLIN};
		const int64_t remaining_ms = deadline - get_time_ms();

		n = data && remaining_ms > 0 && poll(&pfd, 1, remaining_ms) > 0
			    ? ocre_platform_local_receive(client->socket, data + len, size - len, client->fds,
							  &fd_count)
			    : 0;
		len += n > 0 ? n : 0;
	} while (n > 0 && len < size && !ocre_ipc_find_end(data, len));

	const bool too_many = n < 0 && errno == EPROTO;
	const int no_files = n < 0 && (errno == EMFILE || errno == ENOMEM) ? errno : 0;

	if (n > 0) {
		ocre_ipc_decode(data, len, false, request);
	}

	free(data);

	if (!data) {
		ocre_ipc_add(request, "message", "Not enough memory");
	} else if (no_files) {
		ocre_ipc_add(request, "message", strerror(no_files));
	}

	if (!request->error && ocre_ipc_get(request, "streams")) {
		/* The clients on this system can send files, and the others are not connected to this socket */

		ocre_ipc_clear(request);
		request->error = OCRE_IPC_ERROR_UNKNOWN_FIELD;
		ocre_ipc_add(request, "message", "The field 'streams' is not possible here");
	}

	const size_t expected = ocre_ipc_get_info(request->request)->files ? OCRE_IPC_STDIO_COUNT : 0;

	if (too_many || (n > 0 && !request->error && fd_count != expected)) {
		char message[80];

		snprintf(message, sizeof(message), "Expected %zu file descriptors, but got %s%zu", expected,
			 too_many ? "more than " : "", fd_count);
		ocre_ipc_clear(request);
		request->error = OCRE_IPC_ERROR_MALFORMED;
		ocre_ipc_add(request, "message", message);
	}

	pthread_mutex_lock(&mutex);

	client->received = !data || n > 0 || too_many || no_files;
	client->is_terminal = ocre_platform_is_terminal(client->fds[STDIN_FILENO]);
	client->reads_input = request->request == OCRE_IPC_ATTACH;

	pthread_mutex_unlock(&mutex);
	wake_up();

	return request->error;
}

static void execute(struct client *client, const struct ocre_ipc_message *request, struct ocre_ipc_message *answer)
{
	const struct ocre_platform_stream input = {.read = read_input, .arg = client};
	const struct ocred_execution execution = {
		.context = context,
		.fds = client->fds,
		.input = ocre_platform_open_stream(&input),
		.set_foreground = set_foreground,
		.arg = client,
	};

	if (execution.input < 0) {
		struct ocre_error error = {0};

		ocre_error_set(&error, OCRE_ERROR_FAILED, "Failed to open the input: %s", strerror(errno));
		ocre_answer_set_error(answer, &error);
		ocre_error_clear(&error);
		return;
	}

	ocred_execute(&execution, request, answer);
	close(execution.input);
}

/* This is also for a client that does not read. Returns false if it does not have all of it. */
static bool send_answer(int s, const struct ocre_ipc_message *answer)
{
	char *data = NULL;
	size_t len = 0;
	size_t sent = 0;
	struct pollfd pfd = {.fd = s, .events = POLLOUT};
	const int64_t deadline = get_time_ms() + CLIENT_TIMEOUT_MS;

	/* Without memory for it, the client only sees that the connection is closed */

	if (ocre_ipc_encode(answer, true, &data, &len)) {
		return false;
	}

	while (sent < len) {
		const ssize_t n = send(s, data + sent, len - sent, MSG_DONTWAIT);

		if (n > 0) {
			sent += n;
			continue;
		}

		const int64_t left = deadline - get_time_ms();

		if (!n || errno != EAGAIN || left <= 0 || (poll(&pfd, 1, left) < 0 && errno != EINTR)) {
			break;
		}
	}

	free(data);

	return sent == len;
}

static void serve_client(struct client *client)
{
	bool keep = false;
	struct ocre_ipc_message request;
	struct ocre_ipc_message answer = {0};

	struct ocre_ipc_message *result = receive_request(client, &request) ? &request : &answer;

	if (client->received && result == &answer) {
		pthread_mutex_lock(&mutex);
		client->prints = request.request == OCRE_IPC_LOGS || request.request == OCRE_IPC_ATTACH;
		pthread_mutex_unlock(&mutex);

		execute(client, &request, &answer);
	}

	pthread_mutex_lock(&mutex);

	/* Some file systems only write to the storage when the file is closed. The main thread still uses the others.
	 */

	for (int i = STDOUT_FILENO; i <= STDERR_FILENO; i++) {
		if (client->fds[i] >= 0) {
			close(client->fds[i]);
			client->fds[i] = -1;
		}
	}

	pthread_mutex_unlock(&mutex);

	if (client->received) {
		keep = send_answer(client->socket, result) && !ocre_ipc_is_last(result->error);
	}

	ocre_ipc_clear(&answer);
	ocre_ipc_clear(&request);

	pthread_mutex_lock(&mutex);
	client->finished = true;
	client->keep = keep;
	pthread_mutex_unlock(&mutex);
	wake_up();
}

/* The mutex must be locked */
static bool has_work(const struct client *client)
{
	return client->used && client->idle_since == INT64_MAX && !client->finished;
}

static void *client_thread(void *arg)
{
	struct client *client = arg;

	for (;;) {
		pthread_mutex_lock(&mutex);

		while (!ending && !has_work(client)) {
			pthread_cond_wait(&work, &mutex);
		}

		const bool end = !has_work(client);

		pthread_mutex_unlock(&mutex);

		if (end) {
			return NULL;
		}

		serve_client(client);
	}
}

/* The next functions are for the main thread */

/* Find a place for a request, if possible one that already has a thread. The mutex must be locked. */
static struct client *find_free_client(void)
{
	struct client *found = NULL;

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS && !(found && found->has_thread); i++) {
		if (!clients[i].used && (!found || clients[i].has_thread)) {
			found = &clients[i];
		}
	}

	return found;
}

/* Prepare a place for the next request. The mutex must be locked. */
static void reset_client(struct client *client, int s, int64_t idle_since)
{
	*client = (struct client){
		.has_thread = client->has_thread,
		.thread = client->thread,
		.used = true,
		.socket = s,
		.idle_since = idle_since,
		.fds = {-1, -1, -1},
	};
}

/* Close a connection between two requests. Its thread does not know it. */
static void close_idle(struct client *client)
{
	const struct ocre_ipc_message answer = {.error = OCRE_IPC_ERROR_CLOSING};

	/* If there is a request already, nobody has read it, so the client sends it again. But if the client did not
	 * read the last answer yet, this could have to wait, and the main thread must not do that. It still gets that
	 * answer, and then the end.
	 */

	if (ocre_platform_local_is_read(client->socket)) {
		send_answer(client->socket, &answer);
	}

	close(client->socket);

	pthread_mutex_lock(&mutex);
	client->used = false;
	pthread_mutex_unlock(&mutex);
}

/* If there is no free place, use the one of the client that did not send a request for the longest time. One that still
 * reads the last answer is only for when there is no other one.
 */
static void make_place(void)
{
	struct client *oldest = NULL;
	struct client *reading = NULL;

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		struct client *client = &clients[i];

		if (!client->used) {
			return;
		}

		if (client->idle_since == INT64_MAX) {
			continue;
		}

		struct client **found = ocre_platform_local_is_read(client->socket) ? &oldest : &reading;

		if (!*found || client->idle_since < (*found)->idle_since) {
			*found = client;
		}
	}

	if (oldest || reading) {
		close_idle(oldest ? oldest : reading);
	}
}

/* Returns true if all the places are taken, but maybe not for long. One of the clients can be reading the last answer.
 * Or it was idle, and is possibly gone: its thread finds out if this is the end or a request.
 */
static bool is_place_uncertain(void)
{
	bool uncertain = false;
	bool available = false;
	const int64_t now = get_time_ms();

	pthread_mutex_lock(&mutex);

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		const struct client *client = &clients[i];
		const bool idle = client->used && client->idle_since != INT64_MAX;
		const bool reading = idle && now - client->idle_since < READ_TIMEOUT_MS &&
				     !ocre_platform_local_is_read(client->socket);

		available = available || !client->used || (idle && !reading);
		uncertain = uncertain || reading || (client->continued && !client->received);
	}

	pthread_mutex_unlock(&mutex);

	return uncertain && !available;
}

/* Returns false if we have to wait before the next try */
static bool accept_client(void)
{
	if (is_place_uncertain()) {
		return false;
	}

	const int s = ocre_platform_local_accept(listener);
	if (s < 0) {
		return errno == EAGAIN || errno == EINTR || errno == ECONNABORTED;
	}

	make_place();
	pthread_mutex_lock(&mutex);

	struct client *client = find_free_client();
	const bool busy = !client;

	if (client) {
		reset_client(client, s, INT64_MAX);

		if (client->has_thread) {
			pthread_cond_broadcast(&work);
		} else if (ocred_create_thread(&client->thread, client_thread, client)) {
			client->used = false;
			client = NULL;
		} else {
			client->has_thread = true;
		}
	}

	pthread_mutex_unlock(&mutex);

	if (!client) {
		struct ocre_ipc_message answer = {.error = busy ? OCRE_IPC_ERROR_BUSY : OCRE_IPC_ERROR_FAILED};

		/* This always fits in the buffer of the socket, so it does not wait for the client */

		ocre_ipc_add(&answer, "message",
			     busy ? "Too many commands are running" : "Not enough memory to run the command");
		send_answer(s, &answer);
		ocre_ipc_clear(&answer);
		close(s);
	}

	return true;
}

/* Returns true if its thread possibly still writes to somebody who does not read. Then try it again later. */
static bool interrupt_output(const struct client *client)
{
	pthread_mutex_lock(&mutex);

	const bool blocked = client->used && client->gone && client->prints && !client->finished;

	if (blocked) {
		ocred_interrupt_thread(client->thread);
	}

	pthread_mutex_unlock(&mutex);

	return blocked;
}

/* If the user is gone. Returns true if this has to be tried again later. */
static bool kill_foreground(struct client *client)
{
	struct ocre_container *container = NULL;

	pthread_mutex_lock(&mutex);

	if (client->gone) {
		container = client->foreground;
		client->killing = container != NULL;
	}

	pthread_mutex_unlock(&mutex);

	if (!container) {
		return false;
	}

	/* If this fails, it could be about to start */

	const bool again = ocre_container_kill(container, NULL);

	pthread_mutex_lock(&mutex);

	client->killing = false;

	if (!again) {
		client->foreground = NULL;
	}

	pthread_cond_broadcast(&killed);
	pthread_mutex_unlock(&mutex);

	return again;
}

/* The thread is ready with a request */
static void finish_client(struct client *client)
{
	if (client->fds[STDIN_FILENO] >= 0) {
		close(client->fds[STDIN_FILENO]);
	}

	if (!client->keep) {
		close(client->socket);
	}

	pthread_mutex_lock(&mutex);

	if (client->keep) {
		reset_client(client, client->socket, get_time_ms());
	} else {
		client->used = false;
	}

	pthread_mutex_unlock(&mutex);

	if (stopping && client->used) {
		close_idle(client);
	}
}

/* A client between two requests has sent something, or is gone. Its thread finds out which one it is. */
static void continue_client(struct client *client)
{
	pthread_mutex_lock(&mutex);
	client->idle_since = INT64_MAX;
	client->continued = true;
	pthread_cond_broadcast(&work);
	pthread_mutex_unlock(&mutex);
}

/* Wait until something happens, and take care of it */
static void process(int timeout_ms)
{
	static bool must_wait;

	struct pollfd pfds[2 + CONFIG_OCRE_MAX_COMMANDS] = {
		/* While it stops, new clients have to wait. Without memory or a place for one, the listener would
		 * always be ready, and then nothing else could run and give it back.
		 */

		{.fd = stopping || must_wait ? -1 : listener, .events = POLLIN},
		{.fd = wake, .events = POLLIN},
	};

	pthread_mutex_lock(&mutex);

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		const struct client *client = &clients[i];
		const bool active = client->used && client->received && !client->gone && !client->finished;
		const bool idle = client->used && client->idle_since != INT64_MAX;

		/* With a request, this only tells if it was closed at the other end. A client can shut down its side
		 * after the last one.
		 */

		pfds[2 + i] = (struct pollfd){
			.fd = active || idle ? client->socket : -1,
			.events = idle ? POLLIN : 0,
		};
	}

	pthread_mutex_unlock(&mutex);

	bool again = must_wait;

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		again = kill_foreground(&clients[i]) || again;
		again = interrupt_output(&clients[i]) || again;
	}

	if (again && (timeout_ms < 0 || timeout_ms > RETRY_INTERVAL_MS)) {
		timeout_ms = RETRY_INTERVAL_MS;
	}

	must_wait = false;

	if (poll(pfds, 2 + CONFIG_OCRE_MAX_COMMANDS, timeout_ms) < 0) {
		if (errno == EINTR) {
			return;
		}

		/* This has a high priority, so without a pause nothing else would run. The clients can still end. */

		usleep(RETRY_INTERVAL_MS * 1000);

		for (int i = 0; i < 2 + CONFIG_OCRE_MAX_COMMANDS; i++) {
			pfds[i].revents = 0;
		}
	}

	if (pfds[1].revents) {
		ocre_platform_event_drain(wake);
	}

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		struct client *client = &clients[i];

		if (client->used && client->idle_since != INT64_MAX) {
			if (pfds[2 + i].revents) {
				continue_client(client);
			}

			continue;
		}

		pthread_mutex_lock(&mutex);

		if (pfds[2 + i].revents & (POLLHUP | POLLERR)) {
			forget_user(client);
		}

		const bool finished = client->used && client->finished;

		pthread_mutex_unlock(&mutex);

		if (finished) {
			finish_client(client);
		}
	}

	if (pfds[0].revents) {
		must_wait = !accept_client();
	}
}

static bool has_clients(void)
{
	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		if (clients[i].used) {
			return true;
		}
	}

	return false;
}

void ocred_server_finish(void)
{
	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		if (clients[i].used && clients[i].idle_since != INT64_MAX) {
			close_idle(&clients[i]);
		}
	}

	ocre_context_stop_containers(context, STOP_TIMEOUT_MS);

	/* The ones who only show output could wait forever for somebody who reads it */

	pthread_mutex_lock(&mutex);

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		if (clients[i].used && clients[i].prints && !clients[i].finished) {
			forget_user(&clients[i]);
		}
	}

	pthread_mutex_unlock(&mutex);

	/* These clients have waited for a container, or they still wait for a download. If one of them has started
	 * another container in the meantime, nobody waits for this one.
	 */

	while (has_clients()) {
		process(STOP_INTERVAL_MS);
		ocre_context_stop_containers(context, 0);
	}

	pthread_mutex_lock(&mutex);
	ending = true;
	pthread_cond_broadcast(&work);
	pthread_mutex_unlock(&mutex);

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		if (clients[i].has_thread) {
			pthread_join(clients[i].thread, NULL);
		}
	}
}

/* Start the containers that were running before, when it is time. Returns how long to wait for this, or -1. */
static int start_containers(int64_t *start_time)
{
	if (*start_time == NEVER) {
		return -1;
	}

	const int64_t now = get_time_ms();
	if (now < *start_time) {
		return *start_time - now;
	}

	*start_time = NEVER;

	if (ocre_context_start_at_boot(context)) {
		fprintf(stderr, "Failed to start some of the containers\n");
	}

	return -1;
}

/* Zephyr has only a few of these. Without this, it would look for them at their first use, and the threads would never
 * wait if there is none. */
static int create_locks(void)
{
	int rc = pthread_mutex_init(&mutex, NULL);

	if (!rc) {
		rc = pthread_cond_init(&killed, NULL);

		if (!rc) {
			rc = pthread_cond_init(&work, NULL);

			if (rc) {
				pthread_cond_destroy(&killed);
			}
		}

		if (rc) {
			pthread_mutex_destroy(&mutex);
		}
	}

	errno = rc;

	return rc ? -1 : 0;
}

int ocred_server_open(const char *path)
{
	/* This also makes sure that there is only one, before it changes the variables */

	const int new_listener = ocre_platform_local_listen(path);
	if (new_listener < 0) {
		return -1;
	}

	const int event = ocre_platform_event_create();
	if (event < 0 || create_locks()) {
		const int saved_errno = errno;

		if (event >= 0) {
			close(event);
		}

		close(new_listener);
		errno = saved_errno;
		return -1;
	}

	memset(clients, 0, sizeof(clients));
	stopping = false;
	ending = false;
	listener = new_listener;
	wake = event;

	return 0;
}

void ocred_server_run(struct ocre_context *new_context)
{
	context = new_context;

	/* If a container resets the device each time, the user can remove it now */

	int64_t start_time = get_time_ms() + START_DELAY_MS;

	while (!stopping) {
		process(start_containers(&start_time));
	}
}

void ocred_server_stop(void)
{
	const int saved_errno = errno;

	stopping = true;
	wake_up();
	errno = saved_errno;
}

void ocred_server_close(void)
{
	close(wake);
	close(listener);
	pthread_cond_destroy(&work);
	pthread_cond_destroy(&killed);
	pthread_mutex_destroy(&mutex);
}
