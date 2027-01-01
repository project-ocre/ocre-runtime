/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/* Program for the tests of the command line. It does what its arguments say, one after the other:
 *
 * out TEXT, err TEXT  Write a line to the standard output or error
 * args                Write all the arguments, one in each line
 * env                 Write all the environment variables, one in each line
 * writable            Wait until it is possible to write to the output, and write "writable"
 * cat                 Copy the input to the output, until its end
 * line                The same, but only once. From a terminal, this is one line.
 * repeat COUNT        Write "line N" this many times
 * write FILE TEXT     Write a line to a new file. The path is absolute.
 * read FILE           Write the content of a file to the output
 * delete FILE         Delete a file
 * talk FILE TEXT      Write a line and an empty one to a file, and then its answer to the output
 * fill FILE COUNT     Write to a file until this fails, and then write "error N" to the output. After each COUNT
 *                     blocks of 2 KB, save the file.
 * ls DIR              Write the names in a directory, one in each line
 * mkdir FD NAME       Create a directory in the one with this number, and write "ok" or "error N" to the output
 * open FILE           Open a file for reading, and keep it open for next
 * next FILE COUNT     Read this many times from a file that is open, and write what each read returns to the output
 * size FILE           Read once from a file that is open, and write how many bytes this returns
 * send FILE COUNT     Open a file, and write "line N" to it this many times
 * connect FILE        Open a file for reading and writing, and keep it open for next and the ones below
 * accept FILE NAME    Accept a client of a file that is open, and keep it open with this name
 * watch NAME MS       Wait until it is possible to read from a file that is open, but not longer than this. Write
 *                     "readable" or "nothing" to the output.
 * put NAME TEXT       Write a line to a file that is open
 * pump NAME COUNT     Write "line N" to a file that is open this many times
 * finish NAME         Write what is left in a file that is open to the output, and "end" at its end, or "error N"
 * shut NAME           End writing to a connection that is open. It can still be read.
 * close NAME          Close a file that is open
 * serve FILE COUNT    Accept this many clients of a file that is open. Then, beginning with the last one, send back
 *                     what each one sends first
 * await FILE          Open a file, write "ready" to the output, and read once from the file
 * tick                Write "tick N" every 200 ms, forever
 * wait                Wait forever
 * busy                Use the processor forever
 * exit CODE           Exit with this code
 * on-stop ACTION      What the handler for SIGTERM does. "continue": write "stopping" and end tick, wait and cat, so
 *                     the next commands run. "ignore": nothing. "memory": write outside of the memory. Before this,
 *                     there is no handler, and the signal ends the program.
 * trap                Execute an instruction that is not allowed
 * memory              Write outside of the memory
 * divide              Divide by zero
 * recurse             Call a function without end
 * call                Call a function that does not exist
 */

#include <stdint.h>

#define IMPORT(name) __attribute__((import_module("wasi_snapshot_preview1"), import_name(#name)))

struct buffer {
	const void *buf;
	uint32_t len;
};

struct dir_prestat {
	uint32_t tag;
	uint32_t name_len;
};

/* The tag 0 is for a clock. With TAG_READ and TAG_WRITE, the descriptor of a file is where the clock would be. */
struct subscription {
	uint64_t userdata;
	uint64_t tag;
	uint32_t clock;
	uint64_t timeout;
	uint64_t precision;
	uint64_t flags;
};

struct event {
	uint64_t userdata;
	uint16_t error;
	uint8_t type;
	uint64_t file[2];
};

struct dirent {
	uint64_t next;
	uint64_t inode;
	uint32_t name_len;
	uint32_t type;
};

IMPORT(args_sizes_get) int32_t args_sizes_get(uint32_t *count, uint32_t *size);
IMPORT(args_get) int32_t args_get(char **args, char *data);
IMPORT(environ_sizes_get) int32_t environ_sizes_get(uint32_t *count, uint32_t *size);
IMPORT(environ_get) int32_t environ_get(char **env, char *data);
IMPORT(fd_read) int32_t fd_read(int32_t fd, const struct buffer *iovs, uint32_t count, uint32_t *n);
IMPORT(fd_write) int32_t fd_write(int32_t fd, const struct buffer *iovs, uint32_t count, uint32_t *n);
IMPORT(fd_sync) int32_t fd_sync(int32_t fd);
IMPORT(fd_close) int32_t fd_close(int32_t fd);
IMPORT(fd_prestat_get) int32_t fd_prestat_get(int32_t fd, struct dir_prestat *prestat);
IMPORT(fd_prestat_dir_name) int32_t fd_prestat_dir_name(int32_t fd, char *path, uint32_t len);
IMPORT(path_open)
int32_t path_open(int32_t fd, uint32_t dirflags, const char *path, uint32_t path_len, uint32_t oflags, uint64_t base,
		  uint64_t inheriting, uint32_t fdflags, int32_t *opened);
IMPORT(path_create_directory) int32_t path_create_directory(int32_t fd, const char *path, uint32_t path_len);
IMPORT(path_unlink_file) int32_t path_unlink_file(int32_t fd, const char *path, uint32_t path_len);
IMPORT(fd_readdir)
int32_t fd_readdir(int32_t fd, void *buf, uint32_t buf_len, uint64_t cookie, uint32_t *used);
IMPORT(sock_accept) int32_t sock_accept(int32_t fd, uint32_t flags, int32_t *client);
IMPORT(sock_shutdown) int32_t sock_shutdown(int32_t fd, uint32_t how);
IMPORT(poll_oneoff)
int32_t poll_oneoff(const struct subscription *in, struct event *out, uint32_t count, uint32_t *events);
IMPORT(proc_exit) _Noreturn void proc_exit(int32_t code);

#define CLOCK_MONOTONIC 1
#define EINTR		27
#define FIRST_DIR	3
#define O_CREAT		1
#define O_DIRECTORY	2
#define O_TRUNC		8
#define RIGHT_READ	0x2ULL
#define RIGHT_SYNC	0x10ULL
#define RIGHT_WRITE	0x40ULL
#define RIGHT_READDIR	0x4000ULL
#define SHUT_WR		2
#define TAG_READ	1
#define TAG_WRITE	2
#define MS_NS		1000000ULL
#define MAX_STRINGS	32

#define SIGNAL_TERM	15

static char *strings[MAX_STRINGS];
static char data[2048];

static void write_all(int32_t fd, const char *text, uint32_t len)
{
	while (len) {
		uint32_t n = 0;
		const struct buffer buffer = {text, len};

		if (fd_write(fd, &buffer, 1, &n)) {
			proc_exit(100);
		}

		text += n;
		len -= n;
	}
}

static uint32_t length(const char *text)
{
	uint32_t len = 0;

	while (text[len]) {
		len++;
	}

	return len;
}

/* In a single write, so that nothing else can be in the middle */
static void write_line(int32_t fd, const char *text)
{
	static char line[1025];
	uint32_t len = length(text);

	for (uint32_t i = 0; i < len && i < sizeof(line) - 1; i++) {
		line[i] = text[i];
	}

	len = len < sizeof(line) - 1 ? len : sizeof(line) - 1;
	line[len] = '\n';
	write_all(fd, line, len + 1);
}

static int equal(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}

	return *a == *b;
}

static void wait(uint64_t ms)
{
	const struct subscription subscription = {.clock = CLOCK_MONOTONIC, .timeout = ms * MS_NS};
	struct event event;
	uint32_t events;

	poll_oneoff(&subscription, &event, 1, &events);
}

static void wait_until_writable(int32_t fd)
{
	const struct subscription subscription = {.tag = TAG_WRITE, .clock = (uint32_t)fd};
	struct event event = {.error = 1};
	uint32_t events = 0;

	if (poll_oneoff(&subscription, &event, 1, &events) || events != 1 || event.error || event.type != TAG_WRITE) {
		proc_exit(110);
	}

	write_line(fd, "writable");
}

static void wait_until_readable(int32_t fd, uint64_t ms)
{
	const struct subscription subscriptions[] = {
		{.tag = TAG_READ, .clock = (uint32_t)fd},
		{.clock = CLOCK_MONOTONIC, .timeout = ms * MS_NS},
	};
	struct event events[2] = {{.error = 1}};
	uint32_t count = 0;

	if (poll_oneoff(subscriptions, events, 2, &count) || !count || events[0].error) {
		proc_exit(112);
	}

	write_line(1, events[0].type == TAG_READ ? "readable" : "nothing");
}

static enum {
	STOP_DEFAULT,
	STOP_CONTINUE,
	STOP_IGNORE,
	STOP_MEMORY
} on_stop;
static volatile int stopping;

/* The runtime engine calls this in the C library, which calls the handler. Without one, it aborts. */
__attribute__((export_name("raise"))) int raise(int signal)
{
	if (signal != SIGNAL_TERM || on_stop == STOP_DEFAULT) {
		__builtin_trap();
	}

	if (on_stop == STOP_MEMORY) {
		*(volatile uint32_t *)(0xfffffff0 - stopping) = 1;
	}

	if (on_stop == STOP_CONTINUE) {
		/* The memory of the interrupted code can also be different when it continues */

		__builtin_wasm_memory_grow(0, 1);
		write_line(1, "stopping");
		stopping = 1;
	}

	return 0;
}

static void tick(void)
{
	for (uint32_t n = 1; !stopping; n++) {
		char text[] = "tick 000";

		text[5] = (char)('0' + n / 100 % 10);
		text[6] = (char)('0' + n / 10 % 10);
		text[7] = (char)('0' + n % 10);
		write_line(1, text);
		wait(200);
	}
}

/* Copy what one read returns to the output. Returns 0 at the end. */
static uint32_t copy(int32_t fd)
{
	int32_t error;
	uint32_t n = 0;
	static char input[256];
	const struct buffer buffer = {input, sizeof(input)};

	do {
		error = fd_read(fd, &buffer, 1, &n);
	} while (error == EINTR && !stopping);

	if (error) {
		return 0;
	}

	write_all(1, input, n);

	return n;
}

static void cat(int32_t fd)
{
	while (copy(fd)) {
	}
}

/* Find the directory with the longest name that is the beginning of the path. The path is then the rest. */
static int32_t find_directory(const char **path)
{
	int32_t dir = -1;
	uint32_t best = 0;
	struct dir_prestat prestat;

	for (int32_t i = FIRST_DIR; !fd_prestat_get(i, &prestat); i++) {
		static char name[256];
		uint32_t len = 0;

		if (prestat.name_len >= sizeof(name) || fd_prestat_dir_name(i, name, prestat.name_len)) {
			continue;
		}

		name[prestat.name_len] = '\0';
		while (name[len] && name[len] == (*path)[len]) {
			len++;
		}

		if (!name[len] && len > best) {
			dir = i;
			best = len;
		}
	}

	*path += best;
	while (**path == '/') {
		(*path)++;
	}

	return dir;
}

static int32_t open_file(const char *path, uint32_t flags, uint64_t rights)
{
	int32_t fd = -1;
	const int32_t dir = find_directory(&path);

	if (dir < 0 || path_open(dir, 0, path, length(path), flags, rights, 0, 0, &fd)) {
		proc_exit(104);
	}

	return fd;
}

/* The numbers of the errors are the ones of WASI */
static void write_error(int32_t error)
{
	char text[] = "error 00";

	text[6] = (char)('0' + error / 10 % 10);
	text[7] = (char)('0' + error % 10);
	write_line(1, text);
}

/* When there is no space left, littlefs forgets what was not saved */
static void fill(int32_t fd, uint32_t count)
{
	const struct buffer buffer = {data, sizeof(data)};
	int32_t error = 0;
	uint32_t n;

	while (!error) {
		for (uint32_t i = 0; i < count && !error; i++) {
			error = fd_write(fd, &buffer, 1, &n);
		}

		error = error ? error : fd_sync(fd);
	}

	write_error(error);
}

static void delete_file(const char *path)
{
	const int32_t dir = find_directory(&path);

	if (dir < 0 || path_unlink_file(dir, path, length(path))) {
		proc_exit(104);
	}
}

static void create_directory(int32_t fd, const char *name)
{
	const int32_t error = path_create_directory(fd, name, length(name));

	if (error) {
		write_error(error);
	} else {
		write_line(1, "ok");
	}
}

static void list(int32_t fd)
{
	static char entries[2048];
	uint32_t used = 0;

	/* All of them have to fit */

	if (fd_readdir(fd, entries, sizeof(entries), 0, &used) || used == sizeof(entries)) {
		proc_exit(105);
	}

	for (uint32_t i = 0; i + sizeof(struct dirent) <= used;) {
		struct dirent entry;
		char *name = entries + i + sizeof(entry);

		__builtin_memcpy(&entry, entries + i, sizeof(entry));
		i += sizeof(entry) + entry.name_len;

		/* End the name here, but only for now, because the next entry follows */

		const char first = name[entry.name_len];

		name[entry.name_len] = '\0';
		if (!equal(name, ".") && !equal(name, "..")) {
			write_line(1, name);
		}
		name[entry.name_len] = first;
	}
}

/* The files that open keeps */
static struct {
	const char *path;
	int32_t fd;
} kept[8];
static uint32_t kept_count;

static void keep(const char *path, int32_t fd)
{
	if (kept_count == sizeof(kept) / sizeof(kept[0])) {
		proc_exit(106);
	}

	kept[kept_count].path = path;
	kept[kept_count++].fd = fd;
}

static uint32_t find_kept(const char *path)
{
	uint32_t i = 0;

	while (i < kept_count && !equal(kept[i].path, path)) {
		i++;
	}

	if (i == kept_count) {
		proc_exit(106);
	}

	return i;
}

static void accept_client(const char *path, const char *name)
{
	int32_t client;

	if (sock_accept(kept[find_kept(path)].fd, 0, &client)) {
		proc_exit(108);
	}

	keep(name, client);
}

/* After an error, there can still be an end. The numbers of the errors are the ones of WASI. */

static void finish(const char *name)
{
	static char message[2048];
	const int32_t fd = kept[find_kept(name)].fd;
	char text[] = "error 00";

	for (int errors = 0; errors < 3;) {
		uint32_t n = 0;
		const struct buffer buffer = {message, sizeof(message)};
		const int32_t error = fd_read(fd, &buffer, 1, &n);

		if (error) {
			text[6] = (char)('0' + error / 10 % 10);
			text[7] = (char)('0' + error % 10);
			write_line(1, text);
			errors++;
		} else if (n) {
			write_all(1, message, n);
		} else {
			write_line(1, "end");
			return;
		}
	}
}

static void serve(const char *path, int32_t count)
{
	static char message[2048];
	int32_t clients[8];

	for (int32_t i = 0; i < count && i < 8; i++) {
		if (sock_accept(kept[find_kept(path)].fd, 0, &clients[i])) {
			proc_exit(108);
		}
	}

	while (count-- > 0) {
		uint32_t n = 0;
		const struct buffer buffer = {message, sizeof(message)};

		if (fd_read(clients[count], &buffer, 1, &n)) {
			proc_exit(107);
		}

		write_all(clients[count], message, n);
		fd_close(clients[count]);
	}
}

static void await(const char *path)
{
	static char message[2048];
	const struct buffer buffer = {message, sizeof(message)};
	const int32_t fd = open_file(path, 0, RIGHT_READ);
	uint32_t n = 0;

	write_line(1, "ready");

	if (fd_read(fd, &buffer, 1, &n)) {
		proc_exit(107);
	}

	fd_close(fd);
}

static void close_kept(const char *name)
{
	const uint32_t i = find_kept(name);

	fd_close(kept[i].fd);
	kept[i] = kept[--kept_count];
}

static void read_next(const char *path, int32_t count)
{
	static char message[2048];
	const uint32_t i = find_kept(path);

	for (; count > 0; count--) {
		uint32_t n = 0;
		const struct buffer buffer = {message, sizeof(message)};

		if (fd_read(kept[i].fd, &buffer, 1, &n)) {
			proc_exit(107);
		}

		write_all(1, message, n);
	}
}

static void read_size(const char *path)
{
	static char message[2048];
	const struct buffer buffer = {message, sizeof(message)};
	char text[] = "0000";
	uint32_t n = 0;

	if (fd_read(kept[find_kept(path)].fd, &buffer, 1, &n)) {
		proc_exit(107);
	}

	for (int i = 3; i >= 0; i--) {
		text[i] = (char)('0' + n % 10);
		n /= 10;
	}

	write_line(1, text);
}

static void repeat(int32_t fd, int32_t count)
{
	for (int32_t n = 1; n <= count; n++) {
		char text[] = "line 000000";
		int32_t rest = n;

		for (int i = 10; i >= 5; i--) {
			text[i] = (char)('0' + rest % 10);
			rest /= 10;
		}

		write_line(fd, text);
	}
}

static void env(void)
{
	static char *variables[MAX_STRINGS];
	static char values[2048];
	uint32_t count, size;

	if (environ_sizes_get(&count, &size) || count > MAX_STRINGS || size > sizeof(values) ||
	    environ_get(variables, values)) {
		proc_exit(101);
	}

	for (uint32_t i = 0; i < count; i++) {
		write_line(1, variables[i]);
	}
}

/* The compiler must not know what happens here */
static volatile uint32_t zero;

static __attribute__((noinline)) uint32_t recurse(uint32_t n)
{
	volatile uint32_t data[64];

	data[n % 64] = n;

	return zero ? 0 : recurse(n + 1) + data[(n + 1) % 64];
}

static int32_t number(const char *text)
{
	int32_t n = 0;

	while (*text) {
		n = n * 10 + *text++ - '0';
	}

	return n;
}

void _start(void)
{
	uint32_t count, size;

	if (args_sizes_get(&count, &size) || count > MAX_STRINGS || size > sizeof(data) || args_get(strings, data)) {
		proc_exit(102);
	}

	for (uint32_t i = 1; i < count; i++) {
		const char *next = i + 1 < count ? strings[i + 1] : "";

		if (equal(strings[i], "out")) {
			write_line(1, next);
			i++;
		} else if (equal(strings[i], "err")) {
			write_line(2, next);
			i++;
		} else if (equal(strings[i], "exit")) {
			proc_exit(number(next));
		} else if (equal(strings[i], "args")) {
			for (uint32_t j = 1; j < count; j++) {
				write_line(1, strings[j]);
			}
			return;
		} else if (equal(strings[i], "env")) {
			env();
		} else if (equal(strings[i], "writable")) {
			wait_until_writable(1);
		} else if (equal(strings[i], "cat")) {
			cat(0);
		} else if (equal(strings[i], "line")) {
			copy(0);
		} else if (equal(strings[i], "repeat")) {
			repeat(1, number(next));
			i++;
		} else if (equal(strings[i], "ls")) {
			const int32_t fd = open_file(next, O_DIRECTORY, RIGHT_READDIR);

			list(fd);
			fd_close(fd);
			i++;
		} else if (equal(strings[i], "mkdir") && i + 2 < count) {
			create_directory(number(next), strings[i + 2]);
			i += 2;
		} else if (equal(strings[i], "delete")) {
			delete_file(next);
			i++;
		} else if (equal(strings[i], "open")) {
			keep(next, open_file(next, 0, RIGHT_READ));
			i++;
		} else if (equal(strings[i], "connect")) {
			keep(next, open_file(next, 0, RIGHT_READ | RIGHT_WRITE));
			i++;
		} else if (equal(strings[i], "accept") && i + 2 < count) {
			accept_client(next, strings[i + 2]);
			i += 2;
		} else if (equal(strings[i], "watch") && i + 2 < count) {
			wait_until_readable(kept[find_kept(next)].fd, number(strings[i + 2]));
			i += 2;
		} else if (equal(strings[i], "put") && i + 2 < count) {
			write_line(kept[find_kept(next)].fd, strings[i + 2]);
			i += 2;
		} else if (equal(strings[i], "pump") && i + 2 < count) {
			repeat(kept[find_kept(next)].fd, number(strings[i + 2]));
			i += 2;
		} else if (equal(strings[i], "finish")) {
			finish(next);
			i++;
		} else if (equal(strings[i], "serve") && i + 2 < count) {
			serve(next, number(strings[i + 2]));
			i += 2;
		} else if (equal(strings[i], "await")) {
			await(next);
			i++;
		} else if (equal(strings[i], "shut")) {
			if (sock_shutdown(kept[find_kept(next)].fd, SHUT_WR)) {
				proc_exit(109);
			}
			i++;
		} else if (equal(strings[i], "close")) {
			close_kept(next);
			i++;
		} else if (equal(strings[i], "next") && i + 2 < count) {
			read_next(next, number(strings[i + 2]));
			i += 2;
		} else if (equal(strings[i], "size")) {
			read_size(next);
			i++;
		} else if (equal(strings[i], "send") && i + 2 < count) {
			const int32_t fd = open_file(next, 0, RIGHT_WRITE);

			repeat(fd, number(strings[i + 2]));
			fd_close(fd);
			i += 2;
		} else if (equal(strings[i], "write") && i + 2 < count) {
			const int32_t fd = open_file(next, O_CREAT | O_TRUNC, RIGHT_WRITE);

			write_line(fd, strings[i + 2]);
			fd_close(fd);
			i += 2;
		} else if (equal(strings[i], "fill") && i + 2 < count) {
			const uint32_t blocks = number(strings[i + 2]);

			/* Without any, the file never becomes too large */

			if (!blocks) {
				proc_exit(111);
			}

			const int32_t fd = open_file(next, O_CREAT | O_TRUNC, RIGHT_WRITE | RIGHT_SYNC);

			fill(fd, blocks);
			fd_close(fd);
			i += 2;
		} else if (equal(strings[i], "read")) {
			const int32_t fd = open_file(next, 0, RIGHT_READ);

			cat(fd);
			fd_close(fd);
			i++;
		} else if (equal(strings[i], "talk") && i + 2 < count) {
			const int32_t fd = open_file(next, 0, RIGHT_READ | RIGHT_WRITE);

			write_line(fd, strings[i + 2]);
			write_line(fd, "");
			cat(fd);
			fd_close(fd);
			i += 2;
		} else if (equal(strings[i], "tick")) {
			tick();
		} else if (equal(strings[i], "wait")) {
			while (!stopping) {
				wait(3600000);
			}
		} else if (equal(strings[i], "busy")) {
			for (;;) {
				zero = 0;
			}
		} else if (equal(strings[i], "on-stop")) {
			on_stop = equal(next, "ignore")	  ? STOP_IGNORE
				  : equal(next, "memory") ? STOP_MEMORY
							  : STOP_CONTINUE;
			i++;
		} else if (equal(strings[i], "trap")) {
			__builtin_trap();
		} else if (equal(strings[i], "memory")) {
			*(volatile uint32_t *)(0xfffffff0 - zero) = 1;
		} else if (equal(strings[i], "divide")) {
			proc_exit((int32_t)(1000 / zero));
		} else if (equal(strings[i], "recurse")) {
			proc_exit((int32_t)recurse(zero));
		} else if (equal(strings[i], "call")) {
			void (*volatile function)(void) = (void (*)(void))zero;

			function();
		} else {
			proc_exit(103);
		}
	}
}
