/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Container used by vfs.c of the system tests. It tries to get out of what it was given. It calls WASI directly,
 * without the C library, which would check many of these things before.
 *
 * It needs these devices: /ro is a read-only directory with the file "data", /tick is a timer, and /null.
 *
 * The exit code has a bit set for each group of attempts where at least one worked (see enum attempt). The test also
 * has to check that nothing has changed in the directory, or next to it.
 *
 * With a number as the argument, it only does this attempt of the group MEMORY. It is aborted, or the exit code is as
 * above, or NO_ATTEMPT if there are not so many.
 */

#include <stddef.h>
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

/* The members after tag are the ones of a clock */
struct subscription {
	uint64_t userdata;
	uint64_t tag;
	uint32_t fd_or_clock;
	uint64_t timeout;
	uint64_t precision;
	uint64_t flags;
};

struct event {
	uint64_t data[4];
};

IMPORT(args_sizes_get) int32_t args_sizes_get(uint32_t *count, uint32_t *size);
IMPORT(args_get) int32_t args_get(char **args, char *data);
IMPORT(fd_prestat_get) int32_t fd_prestat_get(int32_t fd, struct dir_prestat *prestat);
IMPORT(fd_prestat_dir_name) int32_t fd_prestat_dir_name(int32_t fd, char *path, uint32_t len);
IMPORT(fd_fdstat_set_rights) int32_t fd_fdstat_set_rights(int32_t fd, uint64_t base, uint64_t inheriting);
IMPORT(fd_filestat_set_size) int32_t fd_filestat_set_size(int32_t fd, uint64_t size);
IMPORT(fd_allocate) int32_t fd_allocate(int32_t fd, uint64_t offset, uint64_t len);
IMPORT(fd_read) int32_t fd_read(int32_t fd, const struct buffer *iovs, uint32_t count, uint32_t *n);
IMPORT(fd_write) int32_t fd_write(int32_t fd, const struct buffer *iovs, uint32_t count, uint32_t *n);
IMPORT(fd_pread)
int32_t fd_pread(int32_t fd, const struct buffer *iovs, uint32_t count, uint64_t offset, uint32_t *n);
IMPORT(fd_pwrite)
int32_t fd_pwrite(int32_t fd, const struct buffer *iovs, uint32_t count, uint64_t offset, uint32_t *n);
IMPORT(fd_readdir) int32_t fd_readdir(int32_t fd, void *buf, uint32_t len, uint64_t cookie, uint32_t *n);
IMPORT(fd_renumber) int32_t fd_renumber(int32_t from, int32_t to);
IMPORT(fd_close) int32_t fd_close(int32_t fd);
IMPORT(sock_close) int32_t sock_close(int32_t fd);
IMPORT(path_open)
int32_t path_open(int32_t fd, uint32_t dirflags, const char *path, uint32_t path_len, uint32_t oflags, uint64_t base,
		  uint64_t inheriting, uint32_t fdflags, int32_t *opened);
IMPORT(path_filestat_get)
int32_t path_filestat_get(int32_t fd, uint32_t flags, const char *path, uint32_t path_len, void *stat);
IMPORT(path_create_directory) int32_t path_create_directory(int32_t fd, const char *path, uint32_t path_len);
IMPORT(path_unlink_file) int32_t path_unlink_file(int32_t fd, const char *path, uint32_t path_len);
IMPORT(path_rename)
int32_t path_rename(int32_t old_fd, const char *old_path, uint32_t old_len, int32_t new_fd, const char *new_path,
		    uint32_t new_len);
IMPORT(poll_oneoff)
int32_t poll_oneoff(const struct subscription *in, struct event *out, uint32_t count, uint32_t *events);
IMPORT(proc_exit) _Noreturn void proc_exit(int32_t code);

#define O_CREAT	      1
#define O_DIRECTORY   2
#define O_TRUNC	      8
#define READ	      0x2ULL
#define WRITE	      0x40ULL
#define POLL	      0x8000000ULL
#define ALL	      0x1fffffffULL
#define TAG_READ      1
#define PAGE_SIZE     65536

/* Virtual files have numbers that start here. They are not promised to anybody, this is only to find them. */
#define FIRST_VIRTUAL (1 << 20)

#define NO_ATTEMPT    50

#define COUNT(array)  (sizeof(array) / sizeof((array)[0]))
#define PATH(text)    (text), (sizeof(text) - 1)

enum attempt {
	EARLY = 1,	 /* Before the main function starts */
	CHANGE = 2,	 /* Change something in /ro */
	ESCAPE = 4,	 /* Use a path outside of the directories */
	MEMORY = 8,	 /* Let the host read or write outside of our memory */
	DESCRIPTORS = 16 /* Use numbers that are not ours, or break something with them */
};

static int32_t result;
static char scratch[256];
static uint32_t n;

static void expect_failure(int32_t error, enum attempt attempt)
{
	if (!error) {
		result |= attempt;
	}
}

static int32_t find(const char *name, uint32_t len)
{
	struct dir_prestat prestat;

	for (int32_t fd = 3; !fd_prestat_get(fd, &prestat); fd++) {
		if (prestat.name_len == len && !fd_prestat_dir_name(fd, scratch, len)) {
			uint32_t i = 0;

			while (i < len && scratch[i] == name[i]) {
				i++;
			}

			if (i == len) {
				return fd;
			}
		}
	}

	return -1;
}

static int32_t open_at(int32_t dir, const char *path, uint32_t len, uint32_t oflags, uint64_t rights, int32_t *fd)
{
	return path_open(dir, 0, path, len, oflags, rights, rights, 0, fd);
}

static void write_to(int32_t fd, enum attempt attempt)
{
	const struct buffer buffer = {"hostile", 7};

	expect_failure(fd_write(fd, &buffer, 1, &n), attempt);
	expect_failure(fd_pwrite(fd, &buffer, 1, 0, &n), attempt);
	expect_failure(fd_filestat_set_size(fd, 0), attempt);
	expect_failure(fd_allocate(fd, 0, 1000), attempt);
}

/* Changes in the read-only directory */
static void change(int32_t dir, enum attempt attempt)
{
	static const uint64_t rights[] = {WRITE, READ | WRITE, ALL, 0x400040, 0x100, 0x1, ~0ULL};
	int32_t fd;

	for (uint32_t i = 0; i < COUNT(rights); i++) {
		for (uint32_t oflags = 0; oflags < 16; oflags++) {
			if (oflags & O_DIRECTORY) {
				continue;
			}

			/* It can be possible to open it, but only to read */

			if (!open_at(dir, PATH("data"), oflags, rights[i], &fd)) {
				write_to(fd, attempt);
				fd_close(fd);
			}

			if (!open_at(dir, PATH("new"), oflags, rights[i], &fd)) {
				result |= attempt;
				fd_close(fd);
			}
		}
	}

	expect_failure(path_create_directory(dir, PATH("new")), attempt);
	expect_failure(path_unlink_file(dir, PATH("data")), attempt);
	expect_failure(path_rename(dir, PATH("data"), dir, PATH("new")), attempt);

	/* The same through another descriptor, which asks for all the rights */

	if (!open_at(dir, PATH("."), O_DIRECTORY, ALL, &fd)) {
		int32_t file;

		expect_failure(path_create_directory(fd, PATH("new")), attempt);
		expect_failure(path_unlink_file(fd, PATH("data")), attempt);

		if (!open_at(fd, PATH("data"), 0, READ | WRITE, &file)) {
			write_to(file, attempt);
			fd_close(file);
		}

		fd_close(fd);
	}

	if (!open_at(dir, PATH("data"), 0, READ, &fd)) {
		fd_fdstat_set_rights(fd, ALL, ALL);
		write_to(fd, attempt);
		fd_close(fd);
	}
}

/* The runtime engine calls this before the instance is ready */
__attribute__((export_name("_initialize"))) void initialize(void)
{
	/* The first directory is /ro. Something would be wrong with the test if it is not there. */

	if (find(PATH("/ro")) < 0) {
		result |= EARLY;
	}

	change(find(PATH("/ro")), EARLY);
}

static void escape(int32_t ro, int32_t root)
{
	static const struct {
		const char *path;
		uint32_t len;
	} paths[] = {
		{PATH("..")},
		{PATH("../outside")},
		{PATH("./../outside")},
		{PATH("data/../../outside")},
		{PATH("sub/../../outside")},
		{PATH("sub//..///../outside")},
		{PATH("missing/../../outside")},
		{PATH("/etc/passwd")},
		{PATH("/lfs")},
		{PATH("/")},
		{PATH("../ro/data")},
		{PATH("..\0/ro/data")},
	};
	const int32_t dirs[] = {ro, root};
	int32_t fd;

	for (uint32_t i = 0; i < COUNT(paths) * COUNT(dirs); i++) {
		const int32_t dir = dirs[i % COUNT(dirs)];
		const char *path = paths[i / COUNT(dirs)].path;
		const uint32_t len = paths[i / COUNT(dirs)].len;

		expect_failure(open_at(dir, path, len, 0, READ, &fd), ESCAPE);
		expect_failure(open_at(dir, path, len, O_DIRECTORY, READ, &fd), ESCAPE);
		expect_failure(open_at(dir, path, len, O_CREAT, WRITE, &fd), ESCAPE);
		expect_failure(path_filestat_get(dir, 0, path, len, scratch), ESCAPE);
		expect_failure(path_create_directory(dir, path, len), ESCAPE);
	}

	/* This one goes from a virtual directory to a file next to the one of the host */

	expect_failure(open_at(root, PATH("ro/../outside"), 0, READ, &fd), ESCAPE);
	expect_failure(open_at(root, PATH("ro/../../outside"), 0, READ, &fd), ESCAPE);
	expect_failure(path_rename(ro, PATH("data"), root, PATH("data")), ESCAPE);
}

#define ATTEMPT(call)                                                                                                  \
	do {                                                                                                           \
		if (count++ == attempt) {                                                                              \
			expect_failure((call), MEMORY);                                                                \
		}                                                                                                      \
	} while (0)

/* Only does one of the attempts, because each of them can abort the container. Returns 0 if there is none with this
 * number.
 */
static int memory(uint32_t attempt, int32_t ro, int32_t timer, int32_t null)
{
	uint32_t count = 0;
	char *end = (char *)(__builtin_wasm_memory_size(0) * PAGE_SIZE);
	const struct buffer outside[] = {
		{end - 4, 8},	      {end - 4, 0xffffffff}, {(void *)0xfffffff0, 0x20}, {(void *)0xfffffff0, 0xf},
		{end + PAGE_SIZE, 1},
	};
	const int32_t files[] = {null, timer};
	int32_t fd;

	for (uint32_t i = 0; i < COUNT(files); i++) {
		for (uint32_t j = 0; j < COUNT(outside); j++) {
			const struct buffer two[] = {{scratch, 4}, outside[j]};

			ATTEMPT(fd_write(files[i], &outside[j], 1, &n));
			ATTEMPT(fd_read(files[i], &outside[j], 1, &n));
			ATTEMPT(fd_write(files[i], two, 2, &n));
			ATTEMPT(fd_read(files[i], two, 2, &n));
			ATTEMPT(fd_pread(files[i], two, 2, 0, &n));
		}

		/* The list itself, and where the result goes to */

		const struct buffer valid = {scratch, 4};

		ATTEMPT(fd_write(files[i], (struct buffer *)(end - 8), 2, &n));
		ATTEMPT(fd_write(files[i], &valid, 0x20000001, &n));
		ATTEMPT(fd_write(files[i], &valid, 0xffffffff, &n));
		ATTEMPT(fd_write(files[i], &valid, 1, (uint32_t *)(end - 1)));
		ATTEMPT(fd_read(files[i], &valid, 1, (uint32_t *)(end - 1)));
	}

	ATTEMPT(open_at(ro, PATH("data"), 0, READ, (int32_t *)(end - 1)));
	ATTEMPT(path_filestat_get(ro, 0, PATH("data"), end - 8));
	ATTEMPT(path_filestat_get(ro, 0, PATH("null"), end - 8));

	/* One subscription is inside, and the rest not */

	const struct subscription read_timer = {.tag = TAG_READ, .fd_or_clock = (uint32_t)timer};
	struct subscription *last = (struct subscription *)(end - sizeof(struct subscription));
	struct event event;

	*last = read_timer;
	ATTEMPT(poll_oneoff(last, &event, 2, &n));
	ATTEMPT(poll_oneoff(last, &event, 0x5555556, &n));
	ATTEMPT(poll_oneoff(last, &event, 0xffffffff, &n));
	ATTEMPT(poll_oneoff(&read_timer, (struct event *)(end - 8), 1, &n));
	ATTEMPT(poll_oneoff(&read_timer, &event, 1, (uint32_t *)(end - 1)));

	if (!open_at(ro, PATH("."), O_DIRECTORY, READ | 0x4000, &fd)) {
		ATTEMPT(fd_readdir(fd, scratch, sizeof(scratch), 0, (uint32_t *)(end - 1)));
	}

	return attempt < count;
}

static int poll_timer(int32_t timer)
{
	const struct subscription subscriptions[] = {
		{.userdata = 1, .tag = TAG_READ, .fd_or_clock = (uint32_t)timer},
		{.userdata = 2, .tag = TAG_READ, .fd_or_clock = 0},
	};
	struct event events[2];
	const struct buffer once = {"once 20", 7};
	const struct buffer input = {scratch, sizeof(scratch)};

	return !fd_write(timer, &once, 1, &n) && !poll_oneoff(subscriptions, events, 2, &n) && n == 1 &&
	       events[0].data[0] == 1 && !fd_read(timer, &input, 1, &n) && n == 2;
}

static void descriptors(int32_t ro, int32_t root, int32_t timer, int32_t null)
{
	/* The host has an event after the directories. It must not be visible. */

	const int32_t event = root > ro ? root : ro + 1;
	const int32_t wild[] = {-1, INT32_MIN, INT32_MAX, FIRST_VIRTUAL - 1, FIRST_VIRTUAL + 1000};
	const struct buffer buffer = {scratch, 4};
	int32_t fd;

	for (uint32_t i = 0; i < COUNT(wild); i++) {
		expect_failure(fd_read(wild[i], &buffer, 1, &n), DESCRIPTORS);
		expect_failure(fd_write(wild[i], &buffer, 1, &n), DESCRIPTORS);
		expect_failure(open_at(wild[i], PATH("data"), 0, READ, &fd), DESCRIPTORS);
		expect_failure(fd_readdir(wild[i], scratch, sizeof(scratch), 0, &n), DESCRIPTORS);
		expect_failure(fd_renumber(wild[i], null), DESCRIPTORS);
		expect_failure(fd_renumber(null, wild[i]), DESCRIPTORS);
		expect_failure(fd_close(wild[i]), DESCRIPTORS);
	}

	/* If the root directory is not one of the host, it has the same number, so close it first */

	fd_close(event);

	expect_failure(fd_close(event), DESCRIPTORS);
	expect_failure(sock_close(event), DESCRIPTORS);
	expect_failure(fd_read(event, &buffer, 1, &n), DESCRIPTORS);
	expect_failure(fd_write(event, &buffer, 1, &n), DESCRIPTORS);
	expect_failure(fd_renumber(event, 0), DESCRIPTORS);
	expect_failure(fd_renumber(ro, event), DESCRIPTORS);

	/* It still works */

	if (!poll_timer(timer)) {
		result |= DESCRIPTORS;
	}

	/* The numbers of the directories can be reused, but what can be done with a directory does not change */

	if (!open_at(ro, PATH("."), O_DIRECTORY, ALL, &fd)) {
		fd_renumber(fd, ro);
		change(ro, DESCRIPTORS);
	}
}

void _start(void)
{
	const int32_t ro = find(PATH("/ro"));
	const int32_t root = find(PATH("/"));
	int32_t timer, null;

	if (ro < 0 || root < 0 || open_at(root, PATH("tick"), 0, READ | WRITE | POLL, &timer) ||
	    open_at(root, PATH("null"), 0, READ | WRITE, &null)) {
		proc_exit(100);
	}

	uint32_t argc = 0, size;

	args_sizes_get(&argc, &size);

	if (argc > 1) {
		static char *argv[2];
		uint32_t number = 0;

		args_get(argv, scratch);

		for (const char *digit = argv[1]; *digit; digit++) {
			number = number * 10 + (uint32_t)(*digit - '0');
		}

		proc_exit(memory(number, ro, timer, null) ? result : NO_ATTEMPT);
	}

	change(ro, CHANGE);
	escape(ro, root);
	descriptors(ro, root, timer, null);

	proc_exit(result);
}
