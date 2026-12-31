/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#define _GNU_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <grp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#include <ocre/ipc/address.h>
#include <ocre/ipc/key.h>
#include <ocre/ipc/tcp.h>
#include <ocre/ipc/transport.h>
#include <ocre/platform/local.h>
#include <ocre/platform/process_name.h>

#include "../../../ocre/oci/keys.h"
#include "../../common/local.h"
#include "../../common/supervisor.h"

#include "helper.h"
#include "log_file.h"
#include "pid_file.h"
#include "server.h"

/* Each one has a helper while there is a request. Half of the helpers can wait for containers. */
#define MAX_CONNECTIONS	    1024

/* Of these, the ones for clients in the network. So they cannot take the places of the local ones. */
#define MAX_REMOTE	    64

#define MAX_LISTENERS	    8

#define ACCEPT_RETRY_MS	    100
#define KILL_RETRY_MS	    50
#define SHUTDOWN_TIMEOUT_MS (OCRE_SUPERVISOR_STOP_TIMEOUT_MS + 5000)
#define HELPERS_TIMEOUT_MS  1000

static bool verbose;

/* The keys for the clients in the network. NULL if they do not need one. */
static const char *key_file;

static int usage(const char *argv0)
{
	fprintf(stderr, "Usage: %s [options]\n", argv0);
	fprintf(stderr, "\nStart the Ocre daemon.\n");
	fprintf(stderr, "\nOptions:\n");
	fprintf(stderr, "  -v                       Enable verbose logging\n");
	fprintf(stderr, "  -w WORKDIR               Specifies a working directory\n");
	fprintf(stderr, "  -H ADDRESS               Listen on unix://PATH, a path, or tcp://HOST:PORT. It can be\n");
	fprintf(stderr, "                           given several times (default: %s)\n", OCRE_IPC_DEFAULT_SOCKET_PATH);
	fprintf(stderr, "  -K KEY_FILE              Whoever uses a tcp:// address needs a key of this file\n");
	fprintf(stderr, "  --allow-tcp-without-key  Let everybody who can reach a tcp:// address control the daemon\n");
	fprintf(stderr, "  --only-signed-images     Refuse the images that no trusted key has signed\n");
	fprintf(stderr, "  -G GROUP                 The members of this group can also use the socket\n");
	fprintf(stderr, "  -P PID_FILE              Write the process ID to this file (default: none)\n");
	fprintf(stderr, "  -l LOG_FILE              Append the messages of the daemon to this file\n");
	fprintf(stderr, "  -h                       Display this help message\n");

	return 1;
}

/* Set an option that takes an argument and can be supplied only once */
static int set_option(const char **option, const char *name)
{
	if (*option) {
		fprintf(stderr, "%s can be set only once\n\n", name);
		return -1;
	}

	if (optarg[0] == '\0') {
		fprintf(stderr, "%s cannot be empty\n\n", name);
		return -1;
	}

	*option = optarg;

	return 0;
}

static int get_group(const char *name, gid_t *gid)
{
	/* cppcheck-suppress getgrnamCalled ; there are no other threads */
	const struct group *group = getgrnam(name);

	if (!group) {
		fprintf(stderr, "There is no group '%s'\n", name);
		return -1;
	}

	*gid = group->gr_gid;

	return 0;
}

/* The containers can use the terminal of the clients. If it is also our controlling terminal, and we are in the
 * background, we are not allowed to read from it.
 */
static void leave_terminal(void)
{
	/* If we lead the session, this would terminate it. But then no client can share our terminal. */

	if (getsid(0) == getpid()) {
		return;
	}

	int fd = open("/dev/tty", O_RDWR | O_CLOEXEC);
	if (fd >= 0) {
		ioctl(fd, TIOCNOTTY);
		close(fd);
	}
}

/* What the signals request */
static volatile sig_atomic_t stop_requested = 0;

static void terminate(int signum)
{
	(void)signum;

	stop_requested = 1;
}

static void child_ended(int signum)
{
	(void)signum;
}

/* These signals are blocked, except while waiting for them. Removes them from wait_mask. */
static void setup_signals(sigset_t *wait_mask)
{
	sigset_t signals;

	/* The second signal is not handled, so it is always possible to interrupt the shutdown */

	const struct sigaction terminate_action = {.sa_handler = terminate, .sa_flags = SA_RESETHAND};
	sigaction(SIGTERM, &terminate_action, NULL);
	sigaction(SIGINT, &terminate_action, NULL);

	const struct sigaction child_action = {.sa_handler = child_ended};
	sigaction(SIGCHLD, &child_action, NULL);

	sigemptyset(&signals);
	sigaddset(&signals, SIGTERM);
	sigaddset(&signals, SIGINT);
	sigaddset(&signals, SIGCHLD);
	pthread_sigmask(SIG_BLOCK, &signals, wait_mask);
	sigdelset(wait_mask, SIGTERM);
	sigdelset(wait_mask, SIGINT);
	sigdelset(wait_mask, SIGCHLD);

	/* The clients can use our terminal. Do not stop if we were started in its background. */

	signal(SIGPIPE, SIG_IGN);
	signal(SIGTTIN, SIG_IGN);
	signal(SIGTTOU, SIG_IGN);
}

struct listener {
	int fd;
	struct ocre_ipc_address address;
};

/* Where we wait for clients */
struct listeners {
	struct listener items[MAX_LISTENERS];
	int count;
};

static void print_address(const struct ocre_ipc_address *address)
{
	const bool brackets = strchr(address->host, ':');

	if (address->path) {
		fprintf(stderr, "'%s'", address->path);
	} else {
		fprintf(stderr, "'tcp://%s%s%s:%s'", brackets ? "[" : "", address->host, brackets ? "]" : "",
			address->port);
	}
}

static int listen_on(struct listener *listener, gid_t group)
{
	struct ocre_error error = {0};
	struct server server = {.listener = -1};

	if (listener->address.path) {
		const int rc = ocred_server_listen(&server, listener->address.path, group);

		listener->fd = server.listener;

		return rc;
	}

	listener->fd = ocre_ipc_tcp_listen(&listener->address, &error);

	if (listener->fd < 0) {
		fprintf(stderr, "%s\n", error.text);
		ocre_error_clear(&error);
		return -1;
	}

	return 0;
}

static void close_listeners(const struct listeners *listeners)
{
	for (int i = 0; i < listeners->count; i++) {
		close(listeners->items[i].fd);
	}
}

/* First the paths: after a socket is closed, another daemon can already have its own one there */
static void stop_listening(struct listeners *listeners)
{
	for (int i = 0; i < listeners->count; i++) {
		if (listeners->items[i].address.path) {
			unlink(listeners->items[i].address.path);
		}
	}

	close_listeners(listeners);
	listeners->count = 0;
}

/* Wait for clients on all the addresses, or on none */
static int start_listening(struct listeners *listeners, gid_t group)
{
	const int count = listeners->count;

	for (listeners->count = 0; listeners->count < count; listeners->count++) {
		if (listen_on(&listeners->items[listeners->count], group)) {
			stop_listening(listeners);
			return -1;
		}
	}

	return 0;
}

static int add_address(struct listeners *listeners, const char *text)
{
	struct ocre_error error = {0};

	if (listeners->count == MAX_LISTENERS) {
		fprintf(stderr, "There are more than %d addresses\n\n", MAX_LISTENERS);
		return -1;
	}

	if (ocre_ipc_address_parse(text, &listeners->items[listeners->count].address, &error)) {
		fprintf(stderr, "%s\n\n", error.text);
		ocre_error_clear(&error);
		return -1;
	}

	listeners->count++;

	return 0;
}

/* A new client gives its place back after the others that do nothing, because its request is maybe on the way. But if
 * it never sends one, it must not keep the place. For the ones in the network, their bridge has a limit for this.
 */
#define NEW_CLIENT_MS 10000

/* A client. If it is in the network, this is the connection to its bridge, which is another process of ours. */
struct connection {
	int socket;
	pid_t helper;	    /* The process with the current request, or zero */
	int64_t idle_since; /* When the last request ended. Zero for a new one in the network. */
	bool remote;
	pid_t bridge;	  /* Zero if it has already ended */
	int64_t end_time; /* When the bridge was told to end, or zero */
};

/* How long a bridge can take to end if its client does nothing. This is more than what it gives the client. */
#define END_TIMEOUT_MS 1000

struct connections {
	struct connection items[MAX_CONNECTIONS];
	int count;
	int remote_count;
	int helper_count;
	bool ending; /* No more requests */
};

static void remove_connection(struct connections *connections, int i)
{
	close(connections->items[i].socket);
	connections->remote_count -= connections->items[i].remote;
	connections->items[i] = connections->items[--connections->count];
}

/* How long a client can take to read the answer before it can lose its place. It still gets all of it. */
#define READ_TIMEOUT_MS 1000

/* Returns true if this connection has no request, but its client did not read the last answer yet. Then there is maybe
 * no space for the message that the connection is closed. The ones in the network are for their bridge.
 */
static bool is_reading(const struct connection *connection)
{
	return !connection->helper && !connection->remote && !ocre_platform_local_is_read(connection->socket);
}

/* Close a connection without a helper. If there is a request already, nobody has read it, and this is the answer. */
static void refuse_connection(struct connections *connections, int i, const struct ocre_ipc_message *answer)
{
	char *data;
	size_t len;

	if (!ocre_ipc_encode(answer, true, &data, &len)) {
		/* This only fails if the client is gone, or if it did not read the last answer for a long time */

		send(connections->items[i].socket, data, len, MSG_NOSIGNAL | MSG_DONTWAIT);
		free(data);
	}

	remove_connection(connections, i);
}

/* Close a connection between two requests. Then the client knows that it can send the next one again. */
static void end_connection(struct connections *connections, int i)
{
	const struct ocre_ipc_message answer = {.error = OCRE_IPC_ERROR_CLOSING};

	refuse_connection(connections, i, &answer);
}

/* The bridge ends as soon as its client does not wait for an answer. Its connection is removed after that. */
static void end_bridge(struct connection *connection)
{
	if (connection->bridge) {
		kill(connection->bridge, SIGTERM);
	}

	connection->end_time = ocred_server_now();
}

/* The other children are the supervisors of the containers, which have lost their parent */
static void collect_children(struct connections *connections)
{
	pid_t pid;
	int status;

	while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
		for (int i = 0; i < connections->count; i++) {
			struct connection *connection = &connections->items[i];

			if (connection->bridge == pid) {
				/* We see the end of its connection, but maybe there is still a helper */

				connection->bridge = 0;
				break;
			}

			if (connection->helper != pid) {
				continue;
			}

			connection->helper = 0;
			connection->idle_since = ocred_server_now();
			connections->helper_count--;

			if (!WIFEXITED(status) || WEXITSTATUS(status)) {
				remove_connection(connections, i);
			} else if (connections->ending) {
				end_connection(connections, i);
			}

			break;
		}
	}
}

/* A new process only needs one connection. The others would stay open if we close them. */
static void start_child(const struct listeners *listeners, struct local *local, const struct connections *connections,
			int socket)
{
	for (int i = 0; i < connections->count; i++) {
		if (connections->items[i].socket != socket) {
			close(connections->items[i].socket);
		}
	}

	/* A new daemon can use the directory and the socket, even if we are still waiting for a container */

	close_listeners(listeners);
	ocre_local_unlock(local);

	/* The signals of the terminal are for the daemon, which kills the containers. Then the client still gets the
	 * result.
	 */

	setpgid(0, 0);
	signal(SIGINT, SIG_IGN);
}

/* Start the process for a request, which is already there. If this fails, the connection is removed. */
static void start_helper(const struct listeners *listeners, struct local *local, struct connections *connections,
			 const sigset_t *wait_mask, int i)
{
	struct connection *connection = &connections->items[i];

	/* Leave some for the clients that can kill the containers */

	const bool can_wait = connections->helper_count < MAX_CONNECTIONS / 2;

	fflush(NULL);

	const pid_t pid = fork();

	if (pid < 0) {
		struct ocre_ipc_message answer = {.error = OCRE_IPC_ERROR_FAILED};

		perror("fork");
		ocre_ipc_add(&answer, "message", "The daemon cannot start a process for the request");
		refuse_connection(connections, i, &answer);
		ocre_ipc_clear(&answer);
		return;
	}

	if (pid) {
		connection->helper = pid;
		connections->helper_count++;
		return;
	}

	start_child(listeners, local, connections, connection->socket);

	/* Until it has the whole request. Check stop_containers(). */

	signal(SIGTERM, SIG_DFL);
	signal(SIGCHLD, SIG_DFL);
	pthread_sigmask(SIG_SETMASK, wait_mask, NULL);

	const bool keep = ocred_helper_run(local, connection->socket, can_wait, verbose);

	ocre_local_close(local);
	exit(keep ? 0 : 1);
}

/* Returns true if the bridge gives its place back soon. It does not if its client still receives the output of the last
 * request, and maybe does not read it at all. We do not know this.
 */
static bool is_ending(const struct connection *connection, int64_t now)
{
	return connection->end_time && !connection->helper && now - connection->end_time < END_TIMEOUT_MS;
}

/* If there are too many in the network, it does not help if a local one goes */
static bool needs_remote_place(const struct connections *connections, bool remote)
{
	return remote && connections->remote_count == MAX_REMOTE;
}

/* Returns true if somebody can give a place back soon, but nothing wakes us up for this */
static bool expects_place(const struct connections *connections, bool remote, int64_t now)
{
	const bool only_remote = needs_remote_place(connections, remote);

	for (int i = 0; i < connections->count; i++) {
		const struct connection *connection = &connections->items[i];

		/* It is no reason to wait if somebody reads for longer than this, because find_idle() takes them */

		if (is_ending(connection, now) ||
		    (!only_remote && now - connection->idle_since < READ_TIMEOUT_MS && is_reading(connection))) {
			return true;
		}
	}

	return false;
}

/* Find the connection that did not have a request for the longest time. One whose client still reads the last answer,
 * and that for at least this time, is only for when there is no other one. Returns -1 if there is none, or if one is
 * ending already.
 */
static int find_idle(const struct connections *connections, bool remote, int64_t now, int read_ms)
{
	int found = -1;
	int reading = -1;

	for (int i = 0; i < connections->count; i++) {
		const struct connection *connection = &connections->items[i];

		if (connection->remote != remote || connection->helper || !connection->idle_since) {
			continue;
		}

		if (is_ending(connection, now)) {
			return -1;
		}

		if (connection->end_time) {
			continue;
		}

		if (found >= 0 && connection->idle_since >= connections->items[found].idle_since) {
			continue;
		}

		if (!is_reading(connection)) {
			found = i;
		} else if (now - connection->idle_since >= read_ms &&
			   (reading < 0 || connection->idle_since < connections->items[reading].idle_since)) {
			reading = i;
		}
	}

	return found >= 0 ? found : reading;
}

/* If there are too many open files, close a connection that nobody uses now. This cannot wait until somebody has read
 * an answer, because the new client is already there. Returns false if this does not help.
 */
static bool give_file_back(struct connections *connections)
{
	const bool full = errno == EMFILE || errno == ENFILE;
	const int idle = full ? find_idle(connections, false, ocred_server_now(), 0) : -1;

	if (idle >= 0) {
		end_connection(connections, idle);
	}

	return idle >= 0;
}

/* Start the process for a client in the network. For us, it is the client. Returns its connection. */
static int start_bridge(const struct listeners *listeners, struct local *local, struct connections *connections,
			const sigset_t *wait_mask, int client, pid_t *bridge)
{
	int ends[2];

	while (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends)) {
		if (!give_file_back(connections)) {
			perror("socketpair");
			return -1;
		}
	}

	fflush(NULL);

	*bridge = fork();

	if (*bridge < 0) {
		perror("fork");
		close(ends[0]);
		close(ends[1]);
		return -1;
	}

	if (!*bridge) {
		start_child(listeners, local, connections, -1);
		ocre_local_close(local);
		close(ends[0]);
		signal(SIGTERM, SIG_DFL);
		signal(SIGCHLD, SIG_DFL);
		pthread_sigmask(SIG_SETMASK, wait_mask, NULL);
		ocred_remote_run(client, ends[1], key_file, verbose);
		exit(0);
	}

	close(ends[1]);

	return ends[0];
}

static bool is_full(const struct connections *connections, bool remote)
{
	return connections->count == MAX_CONNECTIONS || (remote && connections->remote_count == MAX_REMOTE);
}

/* If there is no place for a new client, find who has to give one back. Returns -1 if this is not possible now. */
static int find_place(const struct connections *connections, bool remote, int64_t now)
{
	const bool only_remote = needs_remote_place(connections, remote);
	const int local = only_remote ? -1 : find_idle(connections, false, now, READ_TIMEOUT_MS);

	return local >= 0 ? local : find_idle(connections, true, now, READ_TIMEOUT_MS);
}

/* Returns false if we have to wait before the next try */
static bool accept_client(const struct listeners *listeners, const struct listener *listener, struct local *local,
			  struct connections *connections, const sigset_t *wait_mask)
{
	const bool remote = !listener->address.path;

	if (is_full(connections, remote)) {
		const int i = find_place(connections, remote, ocred_server_now());

		if (i < 0 || connections->items[i].remote) {
			/* The new client has to wait until the bridge has ended */

			if (i >= 0) {
				end_bridge(&connections->items[i]);
			}

			return true;
		}

		end_connection(connections, i);
	}

	int s;

	do {
		s = accept4(listener->fd, NULL, NULL, SOCK_CLOEXEC);
	} while (s < 0 && give_file_back(connections));

	if (s < 0) {
		if (errno == EAGAIN || errno == EINTR || errno == ECONNABORTED) {
			return true;
		}

		/* Probably out of file descriptors. Avoid a busy loop. */

		perror("accept");

		return false;
	}

	struct connection connection = {
		.socket = s,
		.remote = remote,
		.idle_since = remote ? 0 : ocred_server_now() + NEW_CLIENT_MS,
	};

	if (remote) {
		connection.socket = start_bridge(listeners, local, connections, wait_mask, s, &connection.bridge);
		close(s);
	}

	if (connection.socket >= 0) {
		connections->items[connections->count++] = connection;
		connections->remote_count += remote;
	}

	return true;
}

/* A connection without a request has something to read. This is the next request, or the end. */
static void handle_connection(const struct listeners *listeners, struct local *local, struct connections *connections,
			      const sigset_t *wait_mask, int i)
{
	char byte;
	const ssize_t n = recv(connections->items[i].socket, &byte, 1, MSG_PEEK | MSG_DONTWAIT);

	if (n > 0) {
		start_helper(listeners, local, connections, wait_mask, i);
	} else if (!n || (errno != EAGAIN && errno != EINTR)) {
		remove_connection(connections, i);
	}
}

static void serve(const struct listeners *listeners, struct local *local, struct connections *connections,
		  const sigset_t *wait_mask)
{
	bool wait = false;
	static struct pollfd pfds[MAX_LISTENERS + MAX_CONNECTIONS];

	while (!stop_requested) {
		bool retry_soon = wait;
		const int64_t now = ocred_server_now();
		const int count = connections->count;
		struct pollfd *clients = pfds + listeners->count;
		const struct timespec retry = {.tv_nsec = ACCEPT_RETRY_MS * 1000000};

		for (int i = 0; i < listeners->count; i++) {
			const struct listener *listener = &listeners->items[i];
			const bool remote = !listener->address.path;
			const bool full = is_full(connections, remote) && find_place(connections, remote, now) < 0;

			/* If the place does not come, somebody else has to give one back */

			retry_soon = retry_soon || (full && expects_place(connections, remote, now));
			pfds[i] = (struct pollfd){.fd = full || wait ? -1 : listener->fd, .events = POLLIN};
		}

		for (int i = 0; i < count; i++) {
			const struct connection *connection = &connections->items[i];

			clients[i] = (struct pollfd){
				.fd = connection->helper ? -1 : connection->socket,
				.events = POLLIN,
			};
		}

		const int rc = ppoll(pfds, listeners->count + count, retry_soon ? &retry : NULL, wait_mask);

		wait = false;

		/* From the last one, because the last one takes the place of one that is removed. So this is before
		 * anything else that removes or adds some.
		 */

		for (int i = count - 1; rc > 0 && i >= 0; i--) {
			if (clients[i].revents) {
				handle_connection(listeners, local, connections, wait_mask, i);
			}
		}

		collect_children(connections);

		for (int i = 0; rc > 0 && i < listeners->count; i++) {
			if (pfds[i].revents &&
			    !accept_client(listeners, &listeners->items[i], local, connections, wait_mask)) {
				wait = true;
			}
		}
	}
}

/* Tell systemd that the clients can connect. The service has "Type=notify". Without systemd, this does nothing. */
static void notify_ready(void)
{
	static const char message[] = "READY=1";
	struct sockaddr_un address = {.sun_family = AF_UNIX};

	const char *path = getenv("NOTIFY_SOCKET");
	const size_t len = path ? strlen(path) : 0;

	if (!len) {
		return;
	}

	const int s = len < sizeof(address.sun_path) ? socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0) : -1;

	if (s >= 0) {
		memcpy(address.sun_path, path, len);

		if (path[0] == '@') {
			address.sun_path[0] = '\0'; /* It has no file */
		}
	}

	if (s < 0 || sendto(s, message, sizeof(message) - 1, 0, (const struct sockaddr *)&address,
			    offsetof(struct sockaddr_un, sun_path) + len) < 0) {
		fprintf(stderr, "Failed to tell systemd that the daemon is ready: %s\n",
			len < sizeof(address.sun_path) ? strerror(errno) : "the path is too long");
	}

	if (s >= 0) {
		close(s);
	}

	/* It is not for the other processes */

	unsetenv("NOTIFY_SOCKET");
}

/* From now on, no request begins. The clients that wait for an answer still get it. */
static void end_connections(struct connections *connections)
{
	connections->ending = true;

	for (int i = connections->count - 1; i >= 0; i--) {
		if (connections->items[i].remote) {
			end_bridge(&connections->items[i]);
		}

		if (!connections->items[i].helper) {
			end_connection(connections, i);
		}
	}
}

/* Ask the helpers that did not get the whole request yet to end. The others ignore the signal. */
static void end_helpers(const struct connections *connections)
{
	for (int i = 0; i < connections->count; i++) {
		if (connections->items[i].helper) {
			kill(connections->items[i].helper, SIGTERM);
		}
	}
}

static void stop_containers(struct local *local, struct connections *connections)
{
	const int helpers_end = HELPERS_TIMEOUT_MS / KILL_RETRY_MS;
	int failures = 0;

	for (int i = 0; i < SHUTDOWN_TIMEOUT_MS / KILL_RETRY_MS && failures < OCRE_SHUTDOWN_FAILURES; i++) {
		/* A helper could be about to start one, but do not wait long for a client that sends nothing */

		if (i == helpers_end) {
			end_helpers(connections);
		}

		const int running = ocre_local_shut_down(local, false);

		if (!running && (!connections->count || i > helpers_end)) {
			return;
		}

		failures += running < 0;

		usleep(KILL_RETRY_MS * 1000);
		collect_children(connections);
	}

	/* If the containers are not known, the helpers did not get the signal yet. None of them must wait for a request
	 * after us.
	 */

	end_helpers(connections);
	ocre_local_shut_down(local, true);
}

int main(int argc, char *argv[])
{
	int ret = 1;
	int opt;
	const char *workdir = NULL;
	const char *pid_file = NULL;
	const char *log_file = NULL;
	sigset_t wait_mask;
	const char *group = NULL;
	gid_t gid = -1;
	int allow_without_key = 0;
	int only_signed_images = 0;
	bool remote = false;
	static struct listeners listeners;
	const struct option long_options[] = {
		{"allow-tcp-without-key", no_argument, &allow_without_key, 1},
		{"only-signed-images", no_argument, &only_signed_images, 1},
		{0},
	};

	argv = ocre_platform_keep_arguments(argc, argv);

	while ((opt = getopt_long(argc, argv, "+hvw:H:K:G:P:l:", long_options, NULL)) != -1) {
		int rc = 0;

		switch (opt) {
			case 0:
				break;
			case 'v':
				verbose = true;
				break;
			case 'w':
				rc = set_option(&workdir, "Working directory");
				break;
			case 'H':
				rc = add_address(&listeners, optarg);
				break;
			case 'K':
				rc = set_option(&key_file, "Key file");
				break;
			case 'G':
				rc = set_option(&group, "Group");
				break;
			case 'P':
				rc = set_option(&pid_file, "PID file");
				break;
			case 'l':
				rc = set_option(&log_file, "Log file");
				break;
			case 'h':
				usage(argv[0]);
				return 0;
			default:
				rc = -1;
				break;
		}

		if (rc) {
			return usage(argv[0]);
		}
	}

	if (optind < argc) {
		fprintf(stderr, "Unexpected argument '%s'\n\n", argv[optind]);
		return usage(argv[0]);
	}

	if (!listeners.count && add_address(&listeners, OCRE_IPC_DEFAULT_SOCKET_PATH)) {
		return 1;
	}

	for (int i = 0; i < listeners.count; i++) {
		remote = remote || !listeners.items[i].address.path;
	}

	if (key_file && allow_without_key) {
		fprintf(stderr, "Use either a key or --allow-tcp-without-key\n\n");
		return usage(argv[0]);
	}

	if (key_file && !remote) {
		fprintf(stderr, "The key is only for a tcp:// address, and there is none\n\n");
		return usage(argv[0]);
	}

	if (remote && !key_file && !allow_without_key) {
		fprintf(stderr,
			"Everybody who can reach a tcp:// address could control this daemon. Use -K KEY_FILE. If you "
			"do not want a key, use --allow-tcp-without-key\n");
		return 1;
	}

	/* The file is read again for each client, but it is better to find an error now */

	struct ocre_error error = {0};

	if (key_file && ocre_ipc_key_read(key_file, NULL, NULL, &error)) {
		fprintf(stderr, "%s\n", error.text);
		ocre_error_clear(&error);
		return 1;
	}

	if (only_signed_images) {
		ocre_oci_keys_require(true);
	}

	if (ocred_server_reserve_stdio()) {
		return 1;
	}

	if (group && get_group(group, &gid)) {
		return 1;
	}

	setup_signals(&wait_mask);
	leave_terminal();

	if (log_file) {
		if (ocred_log_file_open(log_file)) {
			return 1;
		}

		sigdelset(&wait_mask, SIGHUP);
	}

	if (pid_file && ocred_pid_file_acquire(pid_file)) {
		return 1;
	}

	/* Do this before touching the working directory, as it could be in use by another daemon */

	if (start_listening(&listeners, gid)) {
		goto finish_pid_file;
	}

	struct local *local = ocre_local_open(workdir, false, &error);
	if (!local) {
		fprintf(stderr, "%s\n", error.text);
		ocre_error_clear(&error);
		goto finish_socket;
	}

	/* The processes of the containers are started by the helpers, which do not wait for them */

	prctl(PR_SET_CHILD_SUBREAPER, 1);

	ocred_log_file_start();

	/* The first client has to wait until this is done, so it already sees them running */

	ocre_local_boot(local);

	fprintf(stderr, "Ocre daemon started, listening on ");

	for (int i = 0; i < listeners.count; i++) {
		fprintf(stderr, i ? ", " : "");
		print_address(&listeners.items[i].address);
	}

	fprintf(stderr, "\n");
	notify_ready();

	if (remote && !key_file) {
		fprintf(stderr,
			"Warning: there is no key, so everybody who can reach the tcp:// address can control this "
			"daemon\n");
	}

	static struct connections connections;

	serve(&listeners, local, &connections, &wait_mask);

	fprintf(stderr, "Ocre daemon stopping\n");

	/* From now on, the signals are not handled */

	pthread_sigmask(SIG_SETMASK, &wait_mask, NULL);

	/* The containers can take some seconds to stop, and nobody should start another one */

	stop_listening(&listeners);
	end_connections(&connections);
	stop_containers(local, &connections);

	ocre_local_close(local);
	ocred_pid_file_release();

	return 0;

finish_socket:
	stop_listening(&listeners);

finish_pid_file:
	ocred_pid_file_release();

	return ret;
}
