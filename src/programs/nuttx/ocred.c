/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The daemon for NuttX. It has the Ocre Library, and runs the commands that the ocre program sends. Check command.h.
 *
 * Each command has its own thread, because it can take as long as a container runs. The main thread waits for new
 * commands, and for the users who type Ctrl-C or are gone.
 *
 * Do not call the library while the mutex below is locked. The library has its own locks, and waits with them for the
 * threads that read the logs. These threads need the mutex to look for Ctrl-C.
 */

#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include <nuttx/tls.h>

#include <ocre/ocre.h>
#include <ocre/platform/config.h>
#include <ocre/platform/stream.h>
#include <ocre/shell/shell.h>

#include "command.h"

#define LISTEN_BACKLOG	   4
#define RETRY_INTERVAL_MS  50

/* How long a client can take to send its command. Until then it has one of the places for the commands, and ocred
 * cannot end.
 */
#define RECEIVE_TIMEOUT_MS 10000

/* How long the containers can take to end when ocred stops. Then they are killed. */
#define STOP_TIMEOUT_MS	   10000

/* Then, how often to look for new containers if there are still commands */
#define STOP_INTERVAL_MS   1000

/* The containers do not start by themselves without CONFIG_OCRE_KEEP_CONTAINERS */
#ifdef CONFIG_OCRE_START_DELAY
#define START_DELAY_MS (CONFIG_OCRE_START_DELAY * 1000)
#else
#define START_DELAY_MS 0
#endif

/* What the user types while a short command runs is for the next one */
#define CANCEL_AFTER_MS 1000

#define NEVER		INT64_MAX

struct command {
	bool used;
	pthread_t thread;
	int socket;
	int fds[COMMAND_FD_COUNT];
	bool is_terminal;
	bool has_signals; /* The terminal sends SIGINT for Ctrl-C as soon as it is typed */

	bool received;	/* There can only be interrupts in the socket */
	bool responded; /* The user has got the result */
	bool finished;	/* The thread is about to end */

	bool interrupted; /* The user has typed Ctrl-C */
	bool gone;	  /* Nobody waits for the command anymore */

	int64_t start_time;
	struct getopt_s options;
	bool reading; /* The command looks for Ctrl-C by itself */
	bool watched; /* The main thread can still be in poll() with the terminal */

	struct ocre_container *foreground; /* The container that it waits for. Ctrl-C kills it. */
	bool killing;			   /* The main thread uses it now, so it must stay valid */
	struct ocre_container *input;	   /* It reads the input of this command. Only one command can do this. */
};

/* These keep their values after the program ends, so they are initialized each time that it starts */
static struct command commands[CONFIG_OCRE_MAX_COMMANDS];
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

/* The command of the calling thread, or NULL if it has none. The mutex must be locked. */
static struct command *find_command(void)
{
	const pthread_t self = pthread_self();

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		if (commands[i].used && pthread_equal(commands[i].thread, self)) {
			return &commands[i];
		}
	}

	return NULL;
}

/* The command of the calling thread. Only the threads of the commands call the shell. */
static struct command *get_command(void)
{
	pthread_mutex_lock(&mutex);

	struct command *command = find_command();

	pthread_mutex_unlock(&mutex);

	if (!command) {
		/* Better than to use the memory after the commands */

		abort();
	}

	return command;
}

/* Returns false if the container already reads the input of another command, which has to keep it */
static bool use_input(struct command *command, struct ocre_container *container)
{
	bool used = false;

	pthread_mutex_lock(&mutex);

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		used = used || (commands[i].used && commands[i].input == container);
	}

	if (!used) {
		command->input = container;
	}

	pthread_mutex_unlock(&mutex);

	return !used;
}

/* The next functions are for the shell. Check shell.h. */

struct getopt_s *ocred_getopt_variables(void)
{
	return &get_command()->options;
}

int ocred_getopt_long(int argc, char *const argv[], const char *options, const struct option *long_options, int *index)
{
	struct command *command = get_command();
	struct getopt_s *shared = &task_get_info()->ta_getopt;

	/* The shell asks to stop at the first argument that is not an option, as the standard says. This is always so
	 * here, and '+' would be one more option.
	 */

	if (*options == '+') {
		options++;
	}

	pthread_mutex_lock(&mutex);

	*shared = command->options;

	const int option =
		long_options ? getopt_long(argc, argv, options, long_options, index) : getopt(argc, argv, options);

	command->options = *shared;

	pthread_mutex_unlock(&mutex);

	return option;
}

int ocred_getopt(int argc, char *const argv[], const char *options)
{
	return ocred_getopt_long(argc, argv, options, NULL, NULL);
}

int ocred_container_start_and_wait(struct ocre_container *container, int *status, int cancel_fd,
				   struct ocre_error *error)
{
	struct command *command = get_command();

	/* The main thread kills the container when the user does not want to wait anymore. Check kill_foreground(). */

	(void)cancel_fd;

	if (ocre_container_is_detached(container)) {
		return ocre_container_start_and_wait(container, status, -1, error);
	}

	/* The shell holds the container until the command ends */

	const bool has_input = use_input(command, container);
	if (has_input) {
		ocre_container_set_input(container, command->fds[STDIN_FILENO]);
	}

	pthread_mutex_lock(&mutex);
	command->foreground = container;
	pthread_mutex_unlock(&mutex);

	const int rc = ocre_container_start_and_wait(container, status, -1, error);

	pthread_mutex_lock(&mutex);

	command->foreground = NULL;

	while (command->killing) {
		pthread_cond_wait(&killed, &mutex);
	}

	pthread_mutex_unlock(&mutex);

	if (has_input) {
		/* The user has to get it back. If the container was removed, this fails, but then it is already closed.
		 */

		ocre_container_set_input(container, -1);

		pthread_mutex_lock(&mutex);
		command->input = NULL;
		pthread_mutex_unlock(&mutex);
	}

	return rc;
}

int ocred_container_attach(struct ocre_container *container, int stdin_fd, int stdout_fd, int stderr_fd,
			   const char *detach_keys, struct ocre_error *error)
{
	struct termios terminal, raw;
	const struct command *command = get_command();
	const int fd = command->fds[STDIN_FILENO];

	if (!command->is_terminal) {
		/* There are no keys then */

		return ocre_container_attach(container, stdin_fd, stdout_fd, stderr_fd, "", error);
	}

	/* The library needs each key immediately, and writes what the user should see. But Ctrl-C is still a signal. */

	tcgetattr(fd, &terminal);
	raw = terminal;
	raw.c_lflag &= ~(ICANON | ECHO);
	tcsetattr(fd, TCSANOW, &raw);

	const int rc = ocre_container_attach(container, stdin_fd, stdout_fd, stderr_fd, detach_keys, error);

	tcsetattr(fd, TCSANOW, &terminal);

	return rc;
}

/* The user does not wait for the command anymore, but it can still have something to do. The mutex must be locked. */
static void forget_user(struct command *command)
{
	const int null_fd = open("/dev/null", O_WRONLY | O_CLOEXEC);

	command->gone = true;

	for (int i = STDOUT_FILENO; i <= STDERR_FILENO; i++) {
		if (null_fd >= 0 && command->fds[i] >= 0) {
			dup2(null_fd, command->fds[i]);
		}
	}

	if (null_fd >= 0) {
		close(null_fd);
	}
}

/* What only has something to read after Ctrl-C, or if the user is gone */
static ssize_t read_interrupt(void *arg, void *data, size_t size)
{
	ssize_t len = 0;
	struct command *command = arg;

	pthread_mutex_lock(&mutex);

	if (!command->reading) {
		command->reading = true;
		wake_up();
	}

	if (command->gone) {
		/* Without its user, a container continues */

		len = -ECONNRESET;
	} else if (command->interrupted && command->is_terminal && size) {
		*(char *)data = COMMAND_INTERRUPT;
		command->interrupted = false;
		len = 1;
	} else if (command->interrupted) {
		/* What comes from a file or a pipe has no special keys, so only stop the command */

		len = -ECONNRESET;
	}

	pthread_mutex_unlock(&mutex);

	return len;
}

static ssize_t read_input(void *arg, void *data, size_t size)
{
	struct command *command = arg;
	struct pollfd pfd = {.fd = command->fds[STDIN_FILENO], .events = POLLIN};

	ssize_t len = read_interrupt(arg, data, size);
	if (len) {
		return len;
	}

	/* By default, only one thread can use poll() with a connection. For the second one it fails, as if the user was
	 * gone. So the main thread has to stop first. Until then, there is nothing to read.
	 */

	pthread_mutex_lock(&mutex);
	const bool watched = command->watched;
	pthread_mutex_unlock(&mutex);

	/* This must not wait, but the terminal also belongs to other programs, so do not change its flags */

	if (watched || poll(&pfd, 1, 0) <= 0) {
		return 0;
	}

	len = pfd.revents & POLLIN ? read(pfd.fd, data, size) : 0;

	if (len <= 0 && command->is_terminal) {
		/* The connection was closed. For a file or a pipe, this is only the end of the input. */

		pthread_mutex_lock(&mutex);
		forget_user(command);
		pthread_mutex_unlock(&mutex);
	}

	return len > 0 ? len : 0;
}

/* The same for a terminal that does not send a signal for Ctrl-C. The other keys are lost. */
static ssize_t read_cancel(void *arg, void *data, size_t size)
{
	const struct command *command = arg;

	if (get_time_ms() - command->start_time < CANCEL_AFTER_MS) {
		return 0;
	}

	const ssize_t len = read_input(arg, data, size);

	return len > 0 && !memchr(data, COMMAND_INTERRUPT, len) ? 0 : len;
}

static bool ignore_output(void *arg, const void *data, size_t len)
{
	(void)arg;
	(void)data;
	(void)len;

	return true;
}

/* Runs in the thread of the command */
static int execute(struct command *command, int argc, char *argv[])
{
	int ret = -1;

	command->start_time = get_time_ms();

	const struct ocre_platform_stream input = {.read = read_input, .write = ignore_output, .arg = command};
	const struct ocre_platform_stream cancel = {
		.read = !command->is_terminal || command->has_signals ? read_interrupt : read_cancel,
		.write = ignore_output,
		.arg = command,
	};

	struct ocre_shell_io io = {
		.in = ocre_platform_open_stream(&input),
		.cancel = ocre_platform_open_stream(&cancel),
		.terminal = command->is_terminal,
		.out = command->fds[STDOUT_FILENO],
		.err = command->fds[STDERR_FILENO],
		.mode = "daemon",
	};

	if (io.in < 0 || io.cancel < 0) {
		dprintf(io.err, "Failed to open the input: %s\n", strerror(errno));
	} else {
		ret = ocre_shell(context, &io, argc, argv);
	}

	if (io.in >= 0) {
		close(io.in);
	}

	if (io.cancel >= 0) {
		close(io.cancel);
	}

	return ret;
}

/* Wait for the next part of a command. Returns false if the client takes too long. The main thread does not wait for
 * this connection until the command is complete.
 */
static bool wait_for_client(int s, int64_t deadline)
{
	struct pollfd pfd = {.fd = s, .events = POLLIN};
	const int64_t remaining_ms = deadline - get_time_ms();

	return remaining_ms > 0 && poll(&pfd, 1, remaining_ms) > 0;
}

static int receive_header(struct command *command, struct command_header *header, int64_t deadline)
{
	struct iovec iov = {.iov_base = header, .iov_len = sizeof(*header)};
	union {
		struct cmsghdr header;
		char buffer[CMSG_SPACE(sizeof(command->fds))];
	} control = {0};
	struct msghdr message = {
		.msg_iov = &iov,
		.msg_iovlen = 1,
		.msg_control = control.buffer,
		.msg_controllen = sizeof(control.buffer),
	};

	const ssize_t len = wait_for_client(command->socket, deadline) ? recvmsg(command->socket, &message, 0) : -1;
	const struct cmsghdr *cmsg = len > 0 ? CMSG_FIRSTHDR(&message) : NULL;

	if (!cmsg || cmsg->cmsg_type != SCM_RIGHTS || cmsg->cmsg_len != CMSG_LEN(sizeof(command->fds))) {
		return -1;
	}

	memcpy(command->fds, CMSG_DATA(cmsg), sizeof(command->fds));

	return len == sizeof(*header) && header->size && header->size <= COMMAND_MAX_SIZE ? 0 : -1;
}

/* Returns the arguments in one block of memory, or NULL on failure */
static char *receive_arguments(int s, size_t size, int64_t deadline)
{
	size_t received = 0;

	char *text = malloc(size);
	if (!text) {
		return NULL;
	}

	while (received < size) {
		const ssize_t len = wait_for_client(s, deadline) ? read(s, text + received, size - received) : -1;
		if (len <= 0) {
			free(text);
			return NULL;
		}

		received += len;
	}

	text[size - 1] = '\0';

	return text;
}

static int receive_and_execute(struct command *command)
{
	int argc = 0;
	int ret = -1;
	struct command_header header;

	const int64_t deadline = get_time_ms() + RECEIVE_TIMEOUT_MS;

	char *text = receive_header(command, &header, deadline)
			     ? NULL
			     : receive_arguments(command->socket, header.size, deadline);
	if (!text) {
		return -1;
	}

	for (size_t i = 0; i < header.size; i++) {
		argc += !text[i];
	}

	char **argv = calloc(argc + 1, sizeof(char *));
	if (argv) {
		char *next = text;

		for (int i = 0; i < argc; i++) {
			argv[i] = next;
			next += strlen(next) + 1;
		}

		struct termios terminal;

		pthread_mutex_lock(&mutex);
		command->is_terminal = !tcgetattr(command->fds[STDIN_FILENO], &terminal);
		command->has_signals = command->is_terminal && (terminal.c_lflag & ISIG);
		command->received = true;
		pthread_mutex_unlock(&mutex);
		wake_up();

		ret = execute(command, argc, argv);
	}

	free(argv);
	free(text);

	return ret;
}

/* The mutex must be locked */
static void respond(struct command *command, int32_t result)
{
	if (!command->responded) {
		command->responded = true;

		/* If this fails, the user is gone */

		(void)send(command->socket, &result, sizeof(result), MSG_NOSIGNAL);
	}
}

static void *command_thread(void *arg)
{
	struct command *command = arg;

	/* Until the main thread has stored the ID of this one */

	pthread_mutex_lock(&mutex);
	pthread_mutex_unlock(&mutex);

	int result = receive_and_execute(command);

	pthread_mutex_lock(&mutex);

	/* Some file systems only write to the storage when the file is closed. The main thread still uses the others.
	 */

	for (int i = STDOUT_FILENO; i <= STDERR_FILENO; i++) {
		if (command->fds[i] >= 0) {
			close(command->fds[i]);
			command->fds[i] = -1;
		}
	}

	respond(command, command->interrupted ? COMMAND_RESULT_INTERRUPTED : result);
	command->finished = true;

	pthread_mutex_unlock(&mutex);
	wake_up();

	return NULL;
}

/* The next functions are for the main thread */

static int create_thread(struct command *command)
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

	const int rc = pthread_create(&command->thread, &attr, command_thread, command);

	pthread_sigmask(SIG_SETMASK, &old_signals, NULL);
	pthread_attr_destroy(&attr);

	return rc;
}

static void accept_command(int listener)
{
	const int s = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
	if (s < 0) {
		return;
	}

	pthread_mutex_lock(&mutex);

	struct command *command = NULL;
	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS && !command; i++) {
		command = commands[i].used ? NULL : &commands[i];
	}

	if (command) {
		*command = (struct command){.used = true, .socket = s, .fds = {-1, -1, -1}};

		if (create_thread(command)) {
			command->used = false;
			command = NULL;
		}
	}

	pthread_mutex_unlock(&mutex);

	if (!command) {
		const int32_t result = COMMAND_RESULT_BUSY;

		(void)send(s, &result, sizeof(result), MSG_NOSIGNAL);
		close(s);
	}
}

static void receive_interrupt(struct command *command)
{
	char byte;

	if (read(command->socket, &byte, 1) != 1) {
		forget_user(command);
		return;
	}

	command->interrupted = true;

	if (!command->foreground && !command->reading) {
		respond(command, COMMAND_RESULT_INTERRUPTED);
		forget_user(command);
	}
}

/* If the user does not want to wait anymore. Returns true if this has to be tried again later. */
static bool kill_foreground(struct command *command)
{
	struct ocre_container *container = NULL;

	pthread_mutex_lock(&mutex);

	if (command->interrupted || command->gone) {
		container = command->foreground;
		command->killing = container != NULL;
	}

	pthread_mutex_unlock(&mutex);

	if (!container) {
		return false;
	}

	/* If this fails, it could be about to start */

	const bool again = ocre_container_kill(container, NULL);

	pthread_mutex_lock(&mutex);

	command->killing = false;

	if (!again) {
		command->foreground = NULL;
	}

	pthread_cond_broadcast(&killed);
	pthread_mutex_unlock(&mutex);

	return again;
}

/* Wait until something happens, and take care of it */
static void process(int listener, int timeout_ms)
{
	int count = 2;
	struct pollfd pfds[2 + 2 * CONFIG_OCRE_MAX_COMMANDS] = {
		{.fd = listener, .events = POLLIN},
		{.fd = wake[0], .events = POLLIN},
	};

	pthread_mutex_lock(&mutex);

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		struct command *command = &commands[i];
		const bool active = command->used && command->received && !command->gone && !command->finished;

		command->watched = active && command->is_terminal && !command->reading;

		/* The terminal only tells if the connection to it was lost */

		pfds[count++] = (struct pollfd){.fd = active ? command->socket : -1, .events = POLLIN};
		pfds[count++] = (struct pollfd){.fd = command->watched ? command->fds[STDIN_FILENO] : -1};
	}

	pthread_mutex_unlock(&mutex);

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		if (kill_foreground(&commands[i]) && (timeout_ms < 0 || timeout_ms > RETRY_INTERVAL_MS)) {
			timeout_ms = RETRY_INTERVAL_MS;
		}
	}

	if (poll(pfds, count, timeout_ms) < 0) {
		return;
	}

	if (pfds[1].revents) {
		char bytes[16];

		(void)read(wake[0], bytes, sizeof(bytes));
	}

	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		struct command *command = &commands[i];

		pthread_mutex_lock(&mutex);

		if (pfds[2 + 2 * i].revents) {
			receive_interrupt(command);
		} else if (pfds[2 + 2 * i + 1].revents & (POLLHUP | POLLERR)) {
			forget_user(command);
		}

		const bool finished = command->used && command->finished;

		pthread_mutex_unlock(&mutex);

		if (finished) {
			pthread_join(command->thread, NULL);
			close(command->socket);

			if (command->fds[STDIN_FILENO] >= 0) {
				close(command->fds[STDIN_FILENO]);
			}

			command->used = false;
		}
	}

	if (pfds[0].revents) {
		accept_command(listener);
	}
}

static bool has_commands(void)
{
	for (int i = 0; i < CONFIG_OCRE_MAX_COMMANDS; i++) {
		if (commands[i].used) {
			return true;
		}
	}

	return false;
}

/* The containers can finish their work, and start again the next time. The users of the commands get the results. */
static void stop(void)
{
	ocre_context_stop_containers(context, STOP_TIMEOUT_MS);

	/* These commands have waited for a container, or they still wait for a download. If one of them has started
	 * another container in the meantime, nobody waits for this one.
	 */

	while (has_commands()) {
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

static int listen_commands(void)
{
	struct sockaddr_un address = {.sun_family = AF_UNIX};

	strlcpy(address.sun_path, CONFIG_OCRE_SOCKET_PATH, sizeof(address.sun_path));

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

	memset(commands, 0, sizeof(commands));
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

	const int listener = listen_commands();
	if (listener < 0) {
		return EXIT_FAILURE;
	}

	const int rc = run(listener, workdir);

	close(listener);

	return rc ? EXIT_FAILURE : EXIT_SUCCESS;
}
