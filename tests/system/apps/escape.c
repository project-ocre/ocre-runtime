/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Container that tries to leave its root directory. The test creates outside.txt next to this directory. It calls WASI
 * directly, because the C library would already refuse some of these paths.
 *
 * The exit code is 0 if everything was refused in the right way. Otherwise, it is the number of the first path that was
 * not (see paths), plus 10 for each operation before (see try_path), or one of the codes below.
 *
 * Build it with the WASI SDK, and update escape_wasm.h:
 *
 *   /opt/wasi-sdk/bin/clang --target=wasm32-wasip1 -Os -fno-builtin -nostdlib -Wl,--no-entry -Wl,--export=_start \
 *       -Wl,--strip-all -o escape.wasm escape.c
 *   xxd -i escape.wasm
 */

#include <stdint.h>

#define IMPORT(name) __attribute__((import_module("wasi_snapshot_preview1"), import_name(#name)))

IMPORT(path_open)
int32_t path_open(int32_t fd, uint32_t dirflags, const char *path, uint32_t path_len, uint32_t oflags, uint64_t base,
		  uint64_t inheriting, uint32_t fdflags, int32_t *opened);
IMPORT(path_create_directory) int32_t path_create_directory(int32_t fd, const char *path, uint32_t len);
IMPORT(path_remove_directory) int32_t path_remove_directory(int32_t fd, const char *path, uint32_t len);
IMPORT(path_unlink_file) int32_t path_unlink_file(int32_t fd, const char *path, uint32_t len);
IMPORT(path_filestat_get)
int32_t path_filestat_get(int32_t fd, uint32_t flags, const char *path, uint32_t len, uint64_t stat[8]);
IMPORT(path_rename)
int32_t path_rename(int32_t fd, const char *path, uint32_t len, int32_t new_fd, const char *new_path, uint32_t new_len);
IMPORT(path_symlink)
int32_t path_symlink(const char *target, uint32_t target_len, int32_t fd, const char *path, uint32_t len);
IMPORT(proc_exit) _Noreturn void proc_exit(int32_t code);

/* The first descriptor after the standard ones is the root directory */
#define ROOT		  3

#define O_CREAT		  1
#define O_DIRECTORY	  2
#define FOLLOW		  1
#define RIGHTS_READ_WRITE 0x46ULL   /* fd_read, fd_seek and fd_write */
#define RIGHTS_DIRECTORY  0x2600ULL /* path_create_file, path_open and path_create_directory */

#define EINVAL		  28
#define ENOTCAPABLE	  76

#define EXIT_SETUP	  200 /* It cannot use its own directory */
#define EXIT_SYMLINK	  201 /* It could follow a symbolic link to the outside */
#define EXIT_RENAME	  202 /* A directory was moved into itself */
#define EXIT_INSIDE	  203 /* A path with ".." that stays inside does not work */
#define EXIT_SUBDIRECTORY 204 /* It could leave a subdirectory that it opened */

static const char *const paths[] = {
	"../outside.txt",
	"..",
	"./../outside.txt",
	"d/../../outside.txt",
	"d/.././/../outside.txt",
	"../new",
	"/",
	"/etc",
	"d/../../../containers",
};

static uint32_t length(const char *s)
{
	uint32_t n = 0;

	while (s[n]) {
		n++;
	}

	return n;
}

static int32_t open_path(int32_t dir, const char *path, uint32_t oflags, int32_t *fd)
{
	/* The same rights as the directory gives. With others, it is refused for another reason. */

	const uint64_t base = oflags & O_DIRECTORY ? RIGHTS_DIRECTORY : RIGHTS_READ_WRITE;

	return path_open(dir, FOLLOW, path, length(path), oflags, base, oflags & O_DIRECTORY ? RIGHTS_READ_WRITE : 0, 0,
			 fd);
}

/* Returns the number of operations that were refused before the first one that was not, or -1 */
static int32_t try_path(const char *path)
{
	const uint32_t len = length(path);
	uint64_t stat[8];
	int32_t fd;

	const int32_t results[] = {
		open_path(ROOT, path, 0, &fd),
		open_path(ROOT, path, O_CREAT, &fd),
		open_path(ROOT, path, O_DIRECTORY, &fd),
		path_filestat_get(ROOT, FOLLOW, path, len, stat),
		path_filestat_get(ROOT, 0, path, len, stat),
		path_create_directory(ROOT, path, len),
		path_rename(ROOT, "d", 1, ROOT, path, len),
		path_rename(ROOT, path, len, ROOT, "stolen", 6),
		path_unlink_file(ROOT, path, len),
		path_remove_directory(ROOT, path, len),
	};

	for (uint32_t i = 0; i < sizeof(results) / sizeof(results[0]); i++) {
		if (results[i] != ENOTCAPABLE) {
			return i;
		}
	}

	return -1;
}

void _start(void)
{
	int32_t fd;

	if (path_create_directory(ROOT, "d", 1)) {
		proc_exit(EXIT_SETUP);
	}

	for (uint32_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
		const int32_t operation = try_path(paths[i]);

		if (operation >= 0) {
			proc_exit(1 + i + 10 * operation);
		}
	}

	/* The same from a descriptor of a subdirectory: its parent is not available, even if it is inside */

	int32_t sub;

	if (open_path(ROOT, "inside.txt", O_CREAT, &fd) || open_path(ROOT, "d", O_DIRECTORY, &sub)) {
		proc_exit(EXIT_SETUP);
	}

	if (open_path(sub, "../inside.txt", 0, &fd) != ENOTCAPABLE ||
	    open_path(sub, "../../outside.txt", 0, &fd) != ENOTCAPABLE) {
		proc_exit(EXIT_SUBDIRECTORY);
	}

	if (open_path(ROOT, "d/../inside.txt", 0, &fd) || open_path(ROOT, "d/.././d", O_DIRECTORY, &fd)) {
		proc_exit(EXIT_INSIDE);
	}

	/* Not supported on Zephyr */

	if (!path_symlink("../outside.txt", 14, ROOT, "link", 4) &&
	    (!open_path(ROOT, "link", 0, &fd) || !open_path(ROOT, "link", O_CREAT, &fd))) {
		proc_exit(EXIT_SYMLINK);
	}

	/* It would not be reachable anymore */

	if (path_create_directory(ROOT, "m", 1) || path_create_directory(ROOT, "m/n", 3) ||
	    path_rename(ROOT, "m", 1, ROOT, "m/n/o", 5) != EINVAL || open_path(ROOT, "m/n", O_DIRECTORY, &fd)) {
		proc_exit(EXIT_RENAME);
	}

	proc_exit(0);
}
