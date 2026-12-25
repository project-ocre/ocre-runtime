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

#include <uthash/utlist.h>

#include <ocre/ocre.h>
#include <ocre/platform/config.h>
#include <ocre/platform/stream.h>
#include <ocre/shell/shell.h>

#include "command.h"

#define LISTEN_BACKLOG	  4
#define RETRY_INTERVAL_MS 50

/* How long the containers can take to end when ocred stops. Then they are killed. */
#define STOP_TIMEOUT_MS	  10000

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

	struct getopt_s options;
	bool reading; /* The command looks for Ctrl-C by itself */

	struct ocre_container *foreground; /* The container that it waits for. Ctrl-C kills it. */
	bool killing;			   /* The main thread uses it now, so it must stay valid */
};

/* The input of a container that is not detached. While it runs, it is the one of the command that has started it. The
 * container always uses the same file descriptor.
 */
struct input {
	char *id;
	int fd;
	bool used;     /* A command waits for the container, and only it can change or close the file descriptor */
	bool checking; /* Only the thread that has set this can remove it */
	struct input *next;
	struct input *next_checked;
};

/* These keep their values after the program ends, so they are initialized each time that it starts */
static struct command commands[CONFIG_OCRE_MAX_COMMANDS];
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t killed = PTHREAD_COND_INITIALIZER;
static struct input *inputs;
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

/* The command of the calling thread */
static struct command *get_command(void)
{
	const pthread_t self = pthread_self();
	struct command *command = commands;

	pthread_mutex_lock(&mutex);

	while (!command->used || !pthread_equal(command->thread, self)) {
		command++;
	}

	pthread_mutex_unlock(&mutex);

	return command;
}

/* From now on, the container reads this instead */
static void set_input(int input_fd, int fd)
{
	const int null_fd = fd < 0 ? open("/dev/null", O_RDONLY | O_CLOEXEC) : -1;

	if (dup2(fd < 0 ? null_fd : fd, input_fd) < 0) {
		fprintf(stderr, "Failed to set the input of a container: %s\n", strerror(errno));
	}

	if (null_fd >= 0) {
		close(null_fd);
	}
}

/* Close the inputs of the containers that were removed */
static void clean_inputs(void)
{
	struct input *checked = NULL;
	struct input *removed = NULL;
	struct input *input, *tmp;

	pthread_mutex_lock(&mutex);

	LL_FOREACH(inputs, input)
	{
		if (!input->checking) {
			input->checking = true;
			LL_PREPEND2(checked, input, next_checked);
		}
	}

	pthread_mutex_unlock(&mutex);

	LL_FOREACH_SAFE2(checked, input, tmp, next_checked)
	{
		if (!ocre_context_get_container_by_id(context, input->id)) {
			LL_DELETE2(checked, input, next_checked);
			LL_PREPEND2(removed, input, next_checked);
		}
	}

	pthread_mutex_lock(&mutex);

	LL_FOREACH2(checked, input, next_checked)
	{
		input->checking = false;
	}

	LL_FOREACH_SAFE2(removed, input, tmp, next_checked)
	{
		if (input->used) {
			/* The next time */

			input->checking = false;
			continue;
		}

		LL_DELETE(inputs, input);
		close(input->fd);
		free(input->id);
		free(input);
	}

	pthread_mutex_unlock(&mutex);
}

/* Returns NULL if another command waits for the container. It has to keep the input. */
static struct input *use_input(const char *id)
{
	struct input *input;

	pthread_mutex_lock(&mutex);

	LL_FOREACH(inputs, input)
	{
		if (!strcmp(input->id, id)) {
			/* This is the newest one. An older container with the same ID could still have one too. */

			break;
		}
	}

	if (input && input->used) {
		input = NULL;
	}

	if (input) {
		input->used = true;
	}

	pthread_mutex_unlock(&mutex);

	return input;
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

	pthread_mutex_lock(&mutex);

	*shared = command->options;

	const int option =
		long_options ? getopt_long(argc, argv, options, long_options, index) : getopt(argc, argv, options);

	if (option == '?' && shared->go_optind > 0 && !strncmp(argv[shared->go_optind - 1], "--", 2)) {
		/* As in the other C libraries, there is no character for the long options */

		shared->go_optopt = 0;
	}

	command->options = *shared;

	pthread_mutex_unlock(&mutex);

	return option;
}

int ocred_getopt(int argc, char *const argv[], const char *options)
{
	return ocred_getopt_long(argc, argv, options, NULL, NULL);
}

struct ocre_container *ocred_context_create_container(struct ocre_context *ctx, const char *image, const char *runtime,
						      const char *id, bool detached, bool auto_remove,
						      const struct ocre_container_args *arguments, int stdin_fd,
						      int stdout_fd, int stderr_fd)
{
	/* An older container with the same ID can still have one */

	clean_inputs();

	if (detached) {
		return ocre_context_create_container(ctx, image, runtime, id, detached, auto_remove, arguments,
						     stdin_fd, stdout_fd, stderr_fd);
	}

	struct ocre_container *container = NULL;
	struct input *input = calloc(1, sizeof(struct input));
	const int fd = open("/dev/null", O_RDONLY | O_CLOEXEC);

	if (input && fd >= 0) {
		container = ocre_context_create_container(ctx, image, runtime, id, detached, auto_remove, arguments, fd,
							  stdout_fd, stderr_fd);
	}

	if (container && !(input->id = strdup(ocre_container_get_id(container)))) {
		ocre_context_remove_container(ctx, container);
		container = NULL;
	}

	if (!container) {
		free(input);

		if (fd >= 0) {
			close(fd);
		}

		return NULL;
	}

	input->fd = fd;

	pthread_mutex_lock(&mutex);
	LL_PREPEND(inputs, input);
	pthread_mutex_unlock(&mutex);

	return container;
}

int ocred_container_start(struct ocre_container *container)
{
	struct command *command = get_command();

	if (ocre_container_is_detached(container)) {
		return ocre_container_start(container);
	}

	/* The shell holds the container until the command ends */

	struct input *input = use_input(ocre_container_get_id(container));

	if (input) {
		set_input(input->fd, command->fds[STDIN_FILENO]);
	}

	pthread_mutex_lock(&mutex);
	command->foreground = container;
	pthread_mutex_unlock(&mutex);

	const int rc = ocre_container_start(container);

	pthread_mutex_lock(&mutex);

	command->foreground = NULL;

	while (command->killing) {
		pthread_cond_wait(&killed, &mutex);
	}

	pthread_mutex_unlock(&mutex);

	if (input) {
		/* The user has to get it back, also if the container is still there */

		set_input(input->fd, -1);

		pthread_mutex_lock(&mutex);
		input->used = false;
		pthread_mutex_unlock(&mutex);
	}

	return rc;
}

int ocred_container_attach(struct ocre_container *container, int stdin_fd, int stdout_fd, int stderr_fd,
			   const char *detach_keys)
{
	struct termios terminal, raw;
	const struct command *command = get_command();
	const int fd = command->fds[STDIN_FILENO];

	if (!command->is_terminal) {
		/* There are no keys then */

		return ocre_container_attach(container, stdin_fd, stdout_fd, stderr_fd, "");
	}

	/* The library needs each key immediately, and writes what the user should see. But Ctrl-C is still a signal. */

	tcgetattr(fd, &terminal);
	raw = terminal;
	raw.c_lflag &= ~(ICANON | ECHO);
	tcsetattr(fd, TCSANOW, &raw);

	const int rc = ocre_container_attach(container, stdin_fd, stdout_fd, stderr_fd, detach_keys);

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

/* The shell expects Ctrl-C from a file */
static ssize_t read_interrupt(void *arg, void *data, size_t size)
{
	ssize_t len = 0;
	struct command *command = arg;

	pthread_mutex_lock(&mutex);

	if (!command->reading) {
		/* By default, only one thread can use poll() with a connection, so the main thread has to stop first */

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

	/* This must not wait, but the terminal also belongs to other programs, so do not change its flags */

	if (poll(&pfd, 1, 0) <= 0) {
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
	const struct ocre_platform_stream input = {.read = read_input, .write = ignore_output, .arg = command};
	const struct ocre_platform_stream interrupt = {
		.read = !command->is_terminal || command->has_signals ? read_interrupt : read_input,
		.write = ignore_output,
		.arg = command,
	};

	struct ocre_shell_io io = {
		.in = ocre_platform_open_stream(&input),
		.interrupt = ocre_platform_open_stream(&interrupt),
		.terminal = command->is_terminal,
		.out = command->fds[STDOUT_FILENO],
		.err = command->fds[STDERR_FILENO],
		.mode = "daemon",
	};

	if (io.in < 0 || io.interrupt < 0) {
		dprintf(io.err, "Failed to open the input: %s\n", strerror(errno));
	} else {
		ret = ocre_shell(context, &io, argc, argv);
	}

	if (io.in >= 0) {
		close(io.in);
	}

	if (io.interrupt >= 0) {
		close(io.interrupt);
	}

	return ret;
}

static int receive_header(struct command *command, struct command_header *header)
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

	const ssize_t len = recvmsg(command->socket, &message, 0);
	const struct cmsghdr *cmsg = len > 0 ? CMSG_FIRSTHDR(&message) : NULL;

	if (!cmsg || cmsg->cmsg_type != SCM_RIGHTS || cmsg->cmsg_len != CMSG_LEN(sizeof(command->fds))) {
		return -1;
	}

	memcpy(command->fds, CMSG_DATA(cmsg), sizeof(command->fds));

	return len == sizeof(*header) && header->size && header->size <= COMMAND_MAX_SIZE ? 0 : -1;
}

/* Returns the arguments in one block of memory, or NULL on failure */
static char *receive_arguments(int s, size_t size)
{
	size_t received = 0;

	char *text = malloc(size);
	if (!text) {
		return NULL;
	}

	while (received < size) {
		const ssize_t len = read(s, text + received, size - received);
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

	char *text = receive_header(command, &header) ? NULL : receive_arguments(command->socket, header.size);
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

	const bool again = ocre_container_kill(container);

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

		/* The terminal only tells if the connection to it was lost */

		pfds[count++] = (struct pollfd){.fd = active ? command->socket : -1, .events = POLLIN};
		pfds[count++] = (struct pollfd){
			.fd = active && command->is_terminal && !command->reading ? command->fds[STDIN_FILENO] : -1,
		};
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

/* Returns true if one of them is still running */
static bool end_containers(int (*end)(struct ocre_container *container))
{
	bool running = false;
	const int size = ocre_context_get_container_count(context);

	struct ocre_container **containers = calloc(size + 1, sizeof(struct ocre_container *));
	if (!containers) {
		return true;
	}

	const int count = ocre_context_get_containers(context, containers, size);

	for (int i = 0; i < count; i++) {
		if (ocre_context_hold_container(context, containers[i])) {
			/* It has removed itself in the meantime */

			continue;
		}

		const ocre_container_status_t status = ocre_container_get_status(containers[i]);
		const bool active = status == OCRE_CONTAINER_STATUS_RUNNING || status == OCRE_CONTAINER_STATUS_PAUSED;

		running = running || active;

		/* One that is stopped can be about to start again, if it has a restart policy. Otherwise, this fails,
		 * which is fine.
		 */

		if (end && (active || status == OCRE_CONTAINER_STATUS_STOPPED)) {
			end(containers[i]);
		}

		ocre_container_release(containers[i]);
	}

	free(containers);

	return running;
}

/* The containers can finish their work. The users of the commands get the results. */
static void stop(void)
{
	const int64_t deadline = get_time_ms() + STOP_TIMEOUT_MS;
	bool running = end_containers(ocre_container_stop);

	/* The commands that take long are waiting for a container, or for a download */

	while (running || has_commands()) {
		process(-1, RETRY_INTERVAL_MS);
		running = end_containers(get_time_ms() < deadline ? NULL : ocre_container_kill);
	}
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
	inputs = NULL;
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

	context = ocre_create_context(workdir);
	if (!context) {
		goto finish;
	}

	fprintf(stderr, "Ocre daemon started, listening on '%s'\n", CONFIG_OCRE_SOCKET_PATH);

	while (!stopping) {
		process(listener, -1);
	}

	fprintf(stderr, "Ocre daemon stopping\n");

	stop();

	/* The containers are only in the memory, so this also removes their files */

	ret = ocre_destroy_context(context);

	/* The end of the program closes the files */

	struct input *input, *tmp;

	LL_FOREACH_SAFE(inputs, input, tmp)
	{
		LL_DELETE(inputs, input);
		free(input->id);
		free(input);
	}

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
