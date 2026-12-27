/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The daemon for NuttX. It runs the containers with the Ocre Library, and serves the requests of the ocre program and
 * of other clients. docs/DaemonProtocol.md describes them, and execute.c executes them.
 *
 * Each request has its own thread, because it can take as long as a container runs. The main thread waits for new
 * clients, and for the ones that are gone.
 *
 * Do not call the library while the mutex below is locked. Some of its functions take long, and it calls read_input(),
 * which needs the mutex too.
 */

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/ipc/transport.h>
#include <ocre/platform/config.h>
#include <ocre/platform/stream.h>

#include "../common/answer.h"
#include "../common/execute.h"

#define LISTEN_BACKLOG	  4
#define RETRY_INTERVAL_MS 50

/* How long a client can take to send its request, or to receive the answer. Until then it has one of the places, and
 * ocred cannot end.
 */
#define CLIENT_TIMEOUT_MS 10000

/* How long the containers can take to end when ocred stops. Then they are killed. */
#define STOP_TIMEOUT_MS	  10000

/* Then, how often to look for new containers if there are still requests */
#define STOP_INTERVAL_MS  1000

/* The containers do not start by themselves without CONFIG_OCRE_KEEP_CONTAINERS */
#ifdef CONFIG_OCRE_START_DELAY
#define START_DELAY_MS (CONFIG_OCRE_START_DELAY * 1000)
#else
#define START_DELAY_MS 0
#endif

#define NEVER INT64_MAX

struct client {
	bool used;
	pthread_t thread;
	int socket;
	int fds[OCRE_IPC_STDIO_COUNT]; /* Negative if it did not send them, or if they are closed */

	/* These are known after the request was received */
	bool received;
	bool is_terminal;
	bool reads_input; /* The thread reads it, for "attach" */

	bool gone;     /* Nobody waits for the answer anymore */
	bool finished; /* The thread is about to end */

	struct ocre_container *foreground; /* The container that it waits for. It is killed if the user is gone. */
	bool killing;			   /* The main thread uses it now, so it must stay valid */
	struct ocre_container *input;	   /* It reads the input of this client. Only one client can do this. */
};

/* These keep their values after the program ends, so they are initialized each time that it starts */
static struct client clients[CONFIG_OCRE_MAX_COMMANDS];
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t killed = PTHREAD_COND_INITIALIZER;
static struct ocre_context *context;
static volatile sig_atomic_t stopping;
static int wake[2]; /* To end the poll() of the main thread */

static int64_t get_time_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);

	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void wake_up(void)
{
	const char byte = 0;

	/* If it is full, the main thread is going to wake up anyway */

	(void)write(wake[1], &byte, 1);
}

static void terminate(int signum)
{
	const int saved_errno = errno;

	(void)signum;

	stopping = 1;
	wake_up();
	errno = saved_errno;
}

/* The user does not wait for the answer anymore, but there can still be something to do. The mutex must be locked. */
static void forget_user(struct client *client)
{
	const int null_fd = open("/dev/null", O_WRONLY | O_CLOEXEC);

	client->gone = true;

	for (int i = STDOUT_FILENO; i <= STDERR_FILENO; i++) {
		if (null_fd >= 0 && client->fds[i] >= 0) {
			dup2(null_fd, client->fds[i]);
		}
	}

	if (null_fd >= 0) {
		close(null_fd);
	}
}

/* The next functions run in the thread of the client */

/* Only one client can give its input to a container. If it already reads the one of another client, this one has to
 * keep it.
 */
static void use_input(struct client *client, struct ocre_container *container)
{
	bool used = false;

	pthread_mutex_lock(&mutex);

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		used = used || (clients[i].used && clients[i].input == container);
	}

	if (!used) {
		client->input = container;
	}

	pthread_mutex_unlock(&mutex);

	if (!used) {
		ocre_container_set_input(container, client->fds[STDIN_FILENO]);
	}
}

/* The user has to get it back. If the container was removed, this fails, but then it is already closed. */
static void release_input(struct client *client)
{
	if (client->input) {
		ocre_container_set_input(client->input, -1);

		pthread_mutex_lock(&mutex);
		client->input = NULL;
		pthread_mutex_unlock(&mutex);
	}
}

static void set_foreground(void *arg, struct ocre_container *container, bool keep)
{
	struct client *client = arg;

	if (container) {
		use_input(client, container);
	}

	pthread_mutex_lock(&mutex);

	client->foreground = keep ? NULL : container;

	while (client->killing) {
		pthread_cond_wait(&killed, &mutex);
	}

	pthread_mutex_unlock(&mutex);

	if (!container) {
		release_input(client);
	}

	/* The user could already be gone */

	wake_up();
}

/* What the user types, for "attach". For the other requests, it only tells if the client is gone, to cancel their wait.
 * Check ocre_container_attach() and ocre_container_wait().
 */
static ssize_t read_input(void *arg, void *data, size_t size)
{
	struct client *client = arg;
	struct pollfd pfd = {.fd = client->fds[STDIN_FILENO], .events = POLLIN};

	pthread_mutex_lock(&mutex);
	const bool gone = client->gone;
	pthread_mutex_unlock(&mutex);

	if (gone) {
		return -ECONNRESET;
	}

	/* This must not wait, but the terminal also belongs to other programs, so do not change its flags */

	if (!client->reads_input || poll(&pfd, 1, 0) <= 0) {
		return 0;
	}

	const ssize_t len = pfd.revents & POLLIN ? read(pfd.fd, data, size) : 0;

	if (len <= 0 && client->is_terminal) {
		/* The connection was closed. For a file or a pipe, this is only the end of the input. */

		pthread_mutex_lock(&mutex);
		forget_user(client);
		pthread_mutex_unlock(&mutex);
	}

	return len > 0 ? len : 0;
}

static bool ignore_output(void *arg, const void *data, size_t len)
{
	(void)arg;
	(void)data;
	(void)len;

	return true;
}

/* Receive the request and the files. Returns an error if it is not valid. Then it is the answer. If the client is gone
 * or takes too long, received is false after this. The main thread does not wait for the connection before that.
 */
static enum ocre_ipc_error receive_request(struct client *client, struct ocre_ipc_message *request)
{
	ssize_t n;
	size_t len = 0;
	size_t fd_count = 0;
	struct termios terminal;
	const int64_t deadline = get_time_ms() + CLIENT_TIMEOUT_MS;

	/* One more byte, to know if there is something after the largest request */

	const size_t size = OCRE_IPC_REQUEST_MAX + 1;

	char *data = malloc(size);

	*request = (struct ocre_ipc_message){.error = OCRE_IPC_ERROR_FAILED};

	do {
		struct pollfd pfd = {.fd = client->socket, .events = POLLIN};
		const int64_t remaining_ms = deadline - get_time_ms();

		n = data && remaining_ms > 0 && poll(&pfd, 1, remaining_ms) > 0
			    ? ocre_ipc_receive(client->socket, data + len, size - len, client->fds, &fd_count)
			    : 0;
		len += n > 0 ? n : 0;
	} while (n > 0 && len < size && !ocre_ipc_find_end(data, len));

	const bool too_many = n < 0 && errno == EPROTO;

	if (n > 0) {
		ocre_ipc_decode(data, len, false, request);
	}

	free(data);

	if (!data) {
		ocre_ipc_add(request, "message", "Not enough memory");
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

	client->received = !data || n > 0 || too_many;
	client->is_terminal = !tcgetattr(client->fds[STDIN_FILENO], &terminal);
	client->reads_input = request->request == OCRE_IPC_ATTACH;

	pthread_mutex_unlock(&mutex);
	wake_up();

	return request->error;
}

static void execute(struct client *client, const struct ocre_ipc_message *request, struct ocre_ipc_message *answer)
{
	const struct ocre_platform_stream input = {.read = read_input, .write = ignore_output, .arg = client};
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

/* This is also for a client that does not read. If it fails, the client is gone. */
static void send_answer(int s, const struct ocre_ipc_message *answer)
{
	char *data = NULL;
	size_t len = 0;
	size_t sent = 0;
	struct pollfd pfd = {.fd = s, .events = POLLOUT};
	const int64_t deadline = get_time_ms() + CLIENT_TIMEOUT_MS;

	/* Without memory for it, the client only sees that the connection is closed */

	if (ocre_ipc_encode(answer, true, &data, &len)) {
		return;
	}

	while (sent < len) {
		const ssize_t n = send(s, data + sent, len - sent, MSG_NOSIGNAL | MSG_DONTWAIT);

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
}

static void *client_thread(void *arg)
{
	struct client *client = arg;
	struct ocre_ipc_message request;
	struct ocre_ipc_message answer = {0};

	/* Until the main thread has stored the ID of this one */

	pthread_mutex_lock(&mutex);
	pthread_mutex_unlock(&mutex);

	struct ocre_ipc_message *result = receive_request(client, &request) ? &request : &answer;

	if (client->received && result == &answer) {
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
		send_answer(client->socket, result);
	}

	ocre_ipc_clear(&answer);
	ocre_ipc_clear(&request);

	pthread_mutex_lock(&mutex);
	client->finished = true;
	pthread_mutex_unlock(&mutex);
	wake_up();

	return NULL;
}

/* The next functions are for the main thread */

static int create_thread(struct client *client)
{
	pthread_attr_t attr;
	sigset_t signals, old_signals;

	/* The signals are for the main thread. This thread also creates the ones of the containers. */

	sigemptyset(&signals);
	sigaddset(&signals, SIGTERM);
	sigaddset(&signals, SIGINT);

	pthread_attr_init(&attr);
	pthread_attr_setstacksize(&attr, CONFIG_OCRE_COMMAND_STACK_SIZE);
	pthread_sigmask(SIG_BLOCK, &signals, &old_signals);

	const int rc = pthread_create(&client->thread, &attr, client_thread, client);

	pthread_sigmask(SIG_SETMASK, &old_signals, NULL);
	pthread_attr_destroy(&attr);

	return rc;
}

static void accept_client(int listener)
{
	const int s = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
	if (s < 0) {
		return;
	}

	pthread_mutex_lock(&mutex);

	struct client *client = NULL;
	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS && !client; i++) {
		client = clients[i].used ? NULL : &clients[i];
	}

	if (client) {
		*client = (struct client){.used = true, .socket = s, .fds = {-1, -1, -1}};

		if (create_thread(client)) {
			client->used = false;
			client = NULL;
		}
	}

	pthread_mutex_unlock(&mutex);

	if (!client) {
		struct ocre_ipc_message answer = {.error = OCRE_IPC_ERROR_BUSY};

		/* This always fits in the buffer of the socket, so it does not wait for the client */

		ocre_ipc_add(&answer, "message", "Too many commands are running");
		send_answer(s, &answer);
		ocre_ipc_clear(&answer);
		close(s);
	}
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

/* Wait until something happens, and take care of it */
static void process(int listener, int timeout_ms)
{
	struct pollfd pfds[2 + CONFIG_OCRE_MAX_COMMANDS] = {
		{.fd = listener, .events = POLLIN},
		{.fd = wake[0], .events = POLLIN},
	};

	pthread_mutex_lock(&mutex);

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		const struct client *client = &clients[i];
		const bool active = client->used && client->received && !client->gone && !client->finished;

		/* This only tells if it was closed at the other end. A client can shut down its side after the request.
		 */

		pfds[2 + i] = (struct pollfd){.fd = active ? client->socket : -1};
	}

	pthread_mutex_unlock(&mutex);

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		if (kill_foreground(&clients[i]) && (timeout_ms < 0 || timeout_ms > RETRY_INTERVAL_MS)) {
			timeout_ms = RETRY_INTERVAL_MS;
		}
	}

	if (poll(pfds, 2 + CONFIG_OCRE_MAX_COMMANDS, timeout_ms) < 0) {
		return;
	}

	if (pfds[1].revents) {
		char bytes[16];

		(void)read(wake[0], bytes, sizeof(bytes));
	}

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		struct client *client = &clients[i];

		pthread_mutex_lock(&mutex);

		if (pfds[2 + i].revents & (POLLHUP | POLLERR)) {
			forget_user(client);
		}

		const bool finished = client->used && client->finished;

		pthread_mutex_unlock(&mutex);

		if (finished) {
			pthread_join(client->thread, NULL);
			close(client->socket);

			if (client->fds[STDIN_FILENO] >= 0) {
				close(client->fds[STDIN_FILENO]);
			}

			client->used = false;
		}
	}

	if (pfds[0].revents) {
		accept_client(listener);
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

/* The containers can finish their work, and start again the next time. The clients get the answers. */
static void stop(void)
{
	ocre_context_stop_containers(context, STOP_TIMEOUT_MS);

	/* These clients have waited for a container, or they still wait for a download. If one of them has started
	 * another container in the meantime, nobody waits for this one.
	 */

	while (has_clients()) {
		process(-1, STOP_INTERVAL_MS);
		ocre_context_stop_containers(context, 0);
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

static int listen_clients(void)
{
	struct sockaddr_un address;

	if (ocre_ipc_address(CONFIG_OCRE_SOCKET_PATH, &address)) {
		fprintf(stderr, "Invalid path of a socket: '%s'\n", CONFIG_OCRE_SOCKET_PATH);
		return -1;
	}

	const int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (s < 0) {
		perror("socket");
		return -1;
	}

	if (bind(s, (const struct sockaddr *)&address, sizeof(address)) || listen(s, LISTEN_BACKLOG)) {
		fprintf(stderr, "Failed to listen on '%s': %s\n", CONFIG_OCRE_SOCKET_PATH,
			errno == EADDRINUSE ? "ocred is already running" : strerror(errno));
		close(s);
		return -1;
	}

	return s;
}

static int run(int listener, const char *workdir)
{
	int ret = -1;
	const struct sigaction action = {.sa_handler = terminate};

	memset(clients, 0, sizeof(clients));
	stopping = 0;

	if (pipe2(wake, O_CLOEXEC | O_NONBLOCK)) {
		perror("pipe2");
		return -1;
	}

	sigaction(SIGTERM, &action, NULL);
	sigaction(SIGINT, &action, NULL);
	signal(SIGPIPE, SIG_IGN);

	if (ocre_initialize(NULL)) {
		goto finish_pipe;
	}

	struct ocre_error error;

	context = ocre_create_context(workdir, &error);
	if (!context) {
		fprintf(stderr, "Failed to create Ocre context: %s\n", error.text);
		ocre_error_clear(&error);
		goto finish;
	}

	fprintf(stderr, "Ocre daemon started, listening on '%s'\n", CONFIG_OCRE_SOCKET_PATH);

	/* If a container resets the device each time, the user can remove it now */

	int64_t start_time = get_time_ms() + START_DELAY_MS;

	while (!stopping) {
		process(listener, start_containers(&start_time));
	}

	fprintf(stderr, "Ocre daemon stopping\n");

	stop();

	/* The containers that are kept are there again the next time */

	ret = ocre_destroy_context(context);

finish:
	ocre_deinitialize();

finish_pipe:
	/* A signal could still write to it */

	signal(SIGTERM, SIG_IGN);
	signal(SIGINT, SIG_IGN);
	close(wake[0]);
	close(wake[1]);

	return ret;
}

static int usage(const char *argv0)
{
	fprintf(stderr, "Usage: %s [options]\n", argv0);
	fprintf(stderr, "\nStart the Ocre daemon, which runs the containers of the 'ocre' command.\n");
	fprintf(stderr, "\nOptions:\n");
	fprintf(stderr, "  -w WORKDIR  Specifies a working directory (default: %s)\n",
		CONFIG_OCRE_DEFAULT_WORKING_DIRECTORY);
	fprintf(stderr, "  -h          Display this help message\n");

	return EXIT_FAILURE;
}

int main(int argc, char *argv[])
{
	int opt;
	const char *workdir = NULL;

	while ((opt = getopt(argc, argv, "hw:")) != -1) {
		if (opt == 'h') {
			usage(argv[0]);
			return EXIT_SUCCESS;
		}

		if (opt != 'w') {
			return usage(argv[0]);
		}

		workdir = optarg;
	}

	if (optind < argc) {
		fprintf(stderr, "Unexpected argument '%s'\n\n", argv[optind]);
		return usage(argv[0]);
	}

	/* A container that is not detached must not get what is typed in the terminal */

	const int null_fd = open("/dev/null", O_RDONLY);
	if (null_fd < 0 || dup2(null_fd, STDIN_FILENO) < 0) {
		perror("/dev/null");
		return EXIT_FAILURE;
	}

	if (null_fd != STDIN_FILENO) {
		close(null_fd);
	}

	/* This also makes sure that there is only one, before it changes the variables */

	const int listener = listen_clients();
	if (listener < 0) {
		return EXIT_FAILURE;
	}

	const int rc = run(listener, workdir);

	close(listener);

	return rc ? EXIT_FAILURE : EXIT_SUCCESS;
}
