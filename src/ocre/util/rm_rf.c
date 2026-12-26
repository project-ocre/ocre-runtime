/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <errno.h>

#include <ocre/platform/lstat.h>

/* Stack node for directory traversal */

struct dir_stack_node {
	char *path;
	DIR *dir;
	int is_removal_phase;
	int skip; /* Entries at the beginning that stay, because they could not be removed */
	struct dir_stack_node *next;
};

/* Stack operations */

static struct dir_stack_node *push_dir(struct dir_stack_node *stack, const char *path, int is_removal_phase)
{
	struct dir_stack_node *node = malloc(sizeof(struct dir_stack_node));
	if (!node) {
		return NULL;
	}

	node->path = strdup(path);
	if (!node->path) {
		free(node);
		return NULL;
	}

	node->dir = NULL;
	node->is_removal_phase = is_removal_phase;
	node->skip = 0;
	node->next = stack;

	return node;
}

static bool is_dot(const char *name)
{
	return !strcmp(name, ".") || !strcmp(name, "..");
}

/* Only one directory is open at a time, because some systems have few of them for the whole device, and a tree can be
 * deeper than that. So a directory is closed while its subdirectories are removed, and opened again after. What is left
 * then are the entries that could not be removed, and after them the ones that were not read yet.
 */
static int open_dir(struct dir_stack_node *node)
{
	node->dir = opendir(node->path);
	if (!node->dir) {
		return -1;
	}

	for (int i = 0; i < node->skip;) {
		const struct dirent *entry = readdir(node->dir);
		if (!entry) {
			break;
		}

		i += !is_dot(entry->d_name);
	}

	return 0;
}

static void close_dir(struct dir_stack_node *node)
{
	if (node->dir) {
		closedir(node->dir);
		node->dir = NULL;
	}
}

/* Leave a directory. failed tells its parent that it is still there. */
static struct dir_stack_node *leave_dir(struct dir_stack_node *stack, bool failed)
{
	struct dir_stack_node *next = stack->next;

	close_dir(stack);
	free(stack->path);
	free(stack);

	if (next && failed) {
		next->skip++;
	}

	return next;
}

/* Build full path by concatenating directory and filename */

static char *build_path(const char *dir, const char *name)
{
	size_t dir_len = strlen(dir);
	size_t name_len = strlen(name);
	size_t total_len = dir_len + name_len + 2; /* +1 for '/', +1 for '\0' */

	char *path = malloc(total_len);
	if (!path) {
		return NULL;
	}

	snprintf(path, total_len, "%s/%s", dir, name);
	return path;
}

/* Remove directory recursively using stack-based traversal (no function recursion) */

int ocre_util_rm_rf(const char *path)
{
	if (!path) {
		errno = EINVAL;
		return -1;
	}

	struct stat st;
	if (ocre_platform_lstat(path, &st) == -1) {
		return -1; /* errno already set by stat */
	}

	/* If it's a regular file, just remove it */

	if (!S_ISDIR(st.st_mode)) {
		return unlink(path);
	}

	/* Stack for directory traversal */

	struct dir_stack_node *stack = NULL;
	int result = 0;

	/* Push initial directory onto stack */

	stack = push_dir(stack, path, 0);
	if (!stack) {
		errno = ENOMEM;
		return -1;
	}

	/* Process stack until empty */

	while (stack) {
		struct dir_stack_node *current = stack;

		if (current->is_removal_phase) {
			/* This directory has been processed, now remove it. NuttX refuses this while it is open. */

			close_dir(current);

			const bool failed = rmdir(current->path) == -1;
			if (failed) {
				result = -1;

				/* Continue processing to clean up stack */
			}
			stack = leave_dir(stack, failed);
			continue;
		}

		/* The first time, or after one of its subdirectories */

		if (!current->dir && open_dir(current)) {
			result = -1;
			stack = leave_dir(stack, true);
			continue;
		}

		/* Read next directory entry */

		const struct dirent *entry = readdir(current->dir);
		if (!entry) {
			/* No more entries, mark for removal and continue */
			current->is_removal_phase = 1;
			continue;
		}

		/* Skip . and .. entries */

		if (is_dot(entry->d_name)) {
			continue;
		}

		/* Build full path for this entry */

		char *entry_path = build_path(current->path, entry->d_name);
		if (!entry_path) {
			result = -1;
			errno = ENOMEM;
			break;
		}

		/* Get entry information */

		if (ocre_platform_lstat(entry_path, &st) == -1) {
			result = -1;
			current->skip++;
			free(entry_path);
			continue;
		}

		if (S_ISDIR(st.st_mode)) {
			/* It's a directory - push it onto stack for processing */

			struct dir_stack_node *new_node = push_dir(stack, entry_path, 0);
			if (!new_node) {
				result = -1;
				errno = ENOMEM;
				free(entry_path);
				break;
			}

			close_dir(current);
			stack = new_node;
		} else {
			/* It's a file - remove it directly */

			if (unlink(entry_path) == -1) {
				result = -1;
				current->skip++;

				/* Continue processing other entries */
			}
		}

		free(entry_path);
	}

	/* Clean up remaining stack in case of error */

	while (stack) {
		stack = leave_dir(stack, false);
	}

	return result;
}
