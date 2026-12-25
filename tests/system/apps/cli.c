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
 * cat                 Copy the input to the output, until its end
 * repeat COUNT        Write "line N" this many times
 * write FILE TEXT     Write a line to a new file. The path is absolute.
 * read FILE           Write the content of a file to the output
 * talk FILE TEXT      Write a line and an empty one to a file, and then its answer to the output
 * ls DIR              Write the names in a directory, one in each line
 * open FILE           Open a file for reading, and keep it open for next
 * next FILE COUNT     Read this many times from a file that is open, and write what each read returns to the output
 * send FILE COUNT     Open a file, and write "line N" to it this many times
 * tick                Write "tick N" every 200 ms, forever
 * wait                Wait forever
 * busy                Use the processor forever
 * exit CODE           Exit with this code
 * on-stop ACTION      What the handler for SIGTERM does. "continue": write "stopping" and end tick, wait and cat, so
 * the next commands run. "ignore": nothing. Before this, there is no handler, and the signal ends the program. trap
 * Execute an instruction that is not allowed memory              Write outside of the memory divide              Divide
 * by zero recurse             Call a function without end call                Call a function that does not exist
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

/* The tag that says that this is a clock is 0 */
struct subscription {
	uint64_t userdata;
	uint64_t tag;
	uint32_t clock;
	uint64_t timeout;
	uint64_t precision;
	uint64_t flags;
};

struct event {
	uint64_t data[4];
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
IMPORT(fd_close) int32_t fd_close(int32_t fd);
IMPORT(fd_prestat_get) int32_t fd_prestat_get(int32_t fd, struct dir_prestat *prestat);
IMPORT(fd_prestat_dir_name) int32_t fd_prestat_dir_name(int32_t fd, char *path, uint32_t len);
IMPORT(path_open)
int32_t path_open(int32_t fd, uint32_t dirflags, const char *path, uint32_t path_len, uint32_t oflags, uint64_t base,
		  uint64_t inheriting, uint32_t fdflags, int32_t *opened);
IMPORT(fd_readdir)
int32_t fd_readdir(int32_t fd, void *buf, uint32_t buf_len, uint64_t cookie, uint32_t *used);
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
#define RIGHT_WRITE	0x40ULL
#define RIGHT_READDIR	0x4000ULL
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

static enum {
	STOP_DEFAULT,
	STOP_CONTINUE,
	STOP_IGNORE
} on_stop;
static volatile int stopping;

/* The runtime engine calls this in the C library, which calls the handler. Without one, it aborts. */
__attribute__((export_name("raise"))) int raise(int signal)
{
	if (signal != SIGNAL_TERM || on_stop == STOP_DEFAULT) {
		__builtin_trap();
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

static void cat(int32_t fd)
{
	static char input[256];

	for (;;) {
		uint32_t n = 0;
		const struct buffer buffer = {input, sizeof(input)};

		const int32_t error = fd_read(fd, &buffer, 1, &n);

		if (error == EINTR && !stopping) {
			continue;
		}

		if (error || !n) {
			return;
		}

		write_all(1, input, n);
	}
}

/* Open a file in the directory with the longest name that is the beginning of the path */
static int32_t open_file(const char *path, uint32_t flags, uint64_t rights)
{
	int32_t dir = -1;
	int32_t fd = -1;
	uint32_t best = 0;
	struct dir_prestat prestat;

	for (int32_t i = FIRST_DIR; !fd_prestat_get(i, &prestat); i++) {
		static char name[256];
		uint32_t len = 0;

		if (prestat.name_len >= sizeof(name) || fd_prestat_dir_name(i, name, prestat.name_len)) {
			continue;
		}

		name[prestat.name_len] = '\0';
		while (name[len] && name[len] == path[len]) {
			len++;
		}

		if (!name[len] && len > best) {
			dir = i;
			best = len;
		}
	}

	path += best;
	while (*path == '/') {
		path++;
	}

	if (dir < 0 || path_open(dir, 0, path, length(path), flags, rights, 0, 0, &fd)) {
		proc_exit(104);
	}

	return fd;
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

static void read_next(const char *path, int32_t count)
{
	static char message[2048];
	uint32_t i = 0;

	while (i < kept_count && !equal(kept[i].path, path)) {
		i++;
	}

	if (i == kept_count) {
		proc_exit(106);
	}

	for (; count > 0; count--) {
		uint32_t n = 0;
		const struct buffer buffer = {message, sizeof(message)};

		if (fd_read(kept[i].fd, &buffer, 1, &n)) {
			proc_exit(107);
		}

		write_all(1, message, n);
	}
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
		} else if (equal(strings[i], "cat")) {
			cat(0);
		} else if (equal(strings[i], "repeat")) {
			repeat(1, number(next));
			i++;
		} else if (equal(strings[i], "ls")) {
			const int32_t fd = open_file(next, O_DIRECTORY, RIGHT_READDIR);

			list(fd);
			fd_close(fd);
			i++;
		} else if (equal(strings[i], "open") && kept_count < sizeof(kept) / sizeof(kept[0])) {
			kept[kept_count].path = next;
			kept[kept_count++].fd = open_file(next, 0, RIGHT_READ);
			i++;
		} else if (equal(strings[i], "next") && i + 2 < count) {
			read_next(next, number(strings[i + 2]));
			i += 2;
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
			on_stop = equal(next, "ignore") ? STOP_IGNORE : STOP_CONTINUE;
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
