/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_SHELL_COMMAND_H
#define OCRE_SHELL_COMMAND_H

#include <stdbool.h>
#include <string.h>
#include <unistd.h>

#include <ocre/ocre.h>
#include <ocre/shell/shell.h>

struct option;

/**
 * @file
 * @brief What the commands of the command line have in common
 *
 * OCRE_SHELL_FAILED and the next ones are what the user gets as the exit status of a command that failed. The numbers
 * are the ones of other container engines. Check docs/using/cli/ocre.md.
 */

#define OCRE_SHELL_FAILED      1   /**< The command has failed */
#define OCRE_SHELL_NOT_STARTED 125 /**< 'run' and 'start': this is not the exit code of the container */
#define OCRE_SHELL_CANCELLED   130 /**< The same as for a program that Ctrl-C ends */

/** What all the commands need */
struct ocre_shell_session {
	struct ocre_context *context;
	const struct ocre_shell_io *io; /**< The terminal of the user */
	const char *name;		/**< Of the program */
	struct ocre_container **held;	/**< The container that the command uses. Released after the command. */
	int *output_error; /**< Why a part of the output is missing, as in errno. 0 if everything was written. */
};

/** A command, or a group of commands */
struct ocre_command {
	const char *name; /**< What the user types */

	/**
	 * Returns zero on success, a negative number on failure, or the exit status for the user if it is another one
	 * than OCRE_SHELL_FAILED. Its first argument is its own name.
	 */
	int (*func)(const struct ocre_shell_session *session, int argc, char **argv);
};

/**
 * @brief The group 'ocre container'
 *
 * This is for all the groups: the first argument is ignored, and the second one is the name of the command. They return
 * what the command returned. Check struct ocre_command.
 */
int ocre_shell_cmd_container(const struct ocre_shell_session *session, int argc, char **argv);

/** The group 'ocre image'. Check ocre_shell_cmd_container(). */
int ocre_shell_cmd_image(const struct ocre_shell_session *session, int argc, char **argv);

/** The command 'ocre image pull'. The commands of 'image' that are not here are in image.c. */
int ocre_shell_cmd_image_pull(const struct ocre_shell_session *session, int argc, char **argv);

/** The command 'ocre image load' */
int ocre_shell_cmd_image_load(const struct ocre_shell_session *session, int argc, char **argv);

/** The command 'ocre image save' */
int ocre_shell_cmd_image_save(const struct ocre_shell_session *session, int argc, char **argv);

/** The command 'ocre login' */
int ocre_shell_cmd_login(const struct ocre_shell_session *session, int argc, char **argv);

/** The command 'ocre logout' */
int ocre_shell_cmd_logout(const struct ocre_shell_session *session, int argc, char **argv);

/**
 * @brief Download the image for a new container, if this is necessary
 *
 * @param policy "missing", "always" or "never". A name without a registry is only downloaded if the
 * server has a default one.
 * @param name The name of the image
 *
 * @return 0 if the container can be created now, negative on failure, after telling the user
 */
int ocre_shell_pull_for_container(const struct ocre_shell_session *session, const char *policy, const char *name);

/** The group 'ocre volume'. Check ocre_shell_cmd_container(). */
int ocre_shell_cmd_volume(const struct ocre_shell_session *session, int argc, char **argv);

/** The command 'ocre container attach'. The commands of 'container' that are not here are in container.c. */
int ocre_shell_cmd_container_attach(const struct ocre_shell_session *session, int argc, char **argv);

/** The commands 'ocre container create' and 'ocre container run'. The first argument tells which one it is. */
int ocre_shell_cmd_container_create_run(const struct ocre_shell_session *session, int argc, char **argv);

/** The command 'ocre container kill' */
int ocre_shell_cmd_container_kill(const struct ocre_shell_session *session, int argc, char **argv);

/** The command 'ocre container logs' */
int ocre_shell_cmd_container_logs(const struct ocre_shell_session *session, int argc, char **argv);

/** The command 'ocre container ps' */
int ocre_shell_cmd_container_ps(const struct ocre_shell_session *session, int argc, char **argv);

/** The command 'ocre container stop' */
int ocre_shell_cmd_container_stop(const struct ocre_shell_session *session, int argc, char **argv);

/**
 * @brief Find a container
 *
 * It can be removed at any time, by itself or by another shell, but the pointer is valid until the end of the command,
 * or until the next call.
 *
 * @return The container, or NULL if there is no such container, after telling the user
 */
struct ocre_container *ocre_shell_find_container(const struct ocre_shell_session *session, const char *id);

/** @brief Connect a container to the terminal of the user, for the next time that it starts without '-d' */
static inline void ocre_shell_use_terminal(const struct ocre_shell_session *session, struct ocre_container *container)
{
	ocre_container_set_foreground(container, session->io->out, session->io->err);

	/* On the other systems, it is the input of this program, and the container has it anyway */

	if (session->io->in != STDIN_FILENO && !ocre_container_set_input(container, session->io->in)) {
		/* While a command waits, the shell of Zephyr looks for Ctrl-C, and the other keys are lost. This tells
		 * it that they are for a container, which can still need some time to start. After this, Ocre also
		 * looks for Ctrl-C there.
		 */

		char nothing;
		const ssize_t len = read(session->io->in, &nothing, 0);

		(void)len;
	}
}

/**
 * @brief Check a name that the user has typed
 *
 * @param kind What it is, for the message, such as "image ID"
 * @param name The name
 *
 * @return False if it is not valid, after telling the user
 */
bool ocre_shell_check_name(const struct ocre_shell_session *session, const char *kind, const char *name);

/**
 * @brief Write the result of a command
 *
 * Do not use printf(): the program can run commands for several terminals, and printf() always writes to its own one.
 */
void ocre_shell_print(const struct ocre_shell_session *session, const char *format, ...)
	__attribute__((format(printf, 2, 3)));

/** Write a message for the user, such as an error. Check ocre_shell_print(). */
void ocre_shell_message(const struct ocre_shell_session *session, const char *format, ...)
	__attribute__((format(printf, 2, 3)));

/** Write a warning for the user. This is for the functions of the library that give warnings. session is a struct
 * ocre_shell_session. */
void ocre_shell_print_warning(void *session, const char *text);

/** What a command knows about its options. Another command in another shell cannot change it. */
struct ocre_shell_options {
	int index;	   /**< Of the next argument, as optind. Begin with 1. */
	const char *value; /**< Of the last option, as optarg */
	int unknown;	   /**< The last option that is not valid, as optopt */
};

/**
 * @brief Get the next option of a command, as getopt() and getopt_long()
 *
 * @param letters The short options. They have to begin with "+:" for ocre_shell_invalid_option().
 * @param long_options As for getopt_long(). NULL if there are none.
 */
int ocre_shell_next_option(struct ocre_shell_options *options, int argc, char **argv, const char *letters,
			   const struct option *long_options);

/**
 * @brief Tell the user which option is wrong
 *
 * @param options What ocre_shell_next_option() has set
 * @param opt What it has returned: ':' if a value is missing, and '?' if there is no such option
 * @param long_options The same as for ocre_shell_next_option()
 */
void ocre_shell_invalid_option(const struct ocre_shell_session *session, const struct ocre_shell_options *options,
			       int opt, char *const *argv, const struct option *long_options);

/**
 * @brief Tell the user why a command has failed, and clear the error
 *
 * @param action What the command does, such as "pause container"
 * @param error What the function of the library has set
 *
 * @return What a command returns on failure
 */
static inline int ocre_shell_fail(const struct ocre_shell_session *session, const char *action,
				  struct ocre_error *error)
{
	ocre_shell_message(session, "Failed to %s: %s\n", action, error->text);
	ocre_error_clear(error);

	return -1;
}

/**
 * @brief If the first argument of a command is `--porcelain`, remove it
 *
 * @return True if it was there. Then the command prints its list for a program: only the entries, with one tab between
 * the fields. The format is in docs/using/cli/ocre.md, and scripts depend on it: new fields can only be added at the
 * end of a line.
 */
static inline bool ocre_shell_take_porcelain(int *argc, char ***argv)
{
	if (*argc < 2 || strcmp((*argv)[1], "--porcelain") != 0) {
		return false;
	}

	(*argc)--;
	(*argv)++;

	return true;
}

/**
 * @brief Get the exit code of a container as the user sees it
 *
 * Same as the POSIX shell and other container engines: 128 + signal if it was terminated.
 *
 * @param exit_status In the format of ocre_container_wait()
 */
static inline int ocre_shell_exit_code(int exit_status)
{
	return OCRE_WIFSIGNALED(exit_status) ? 128 + OCRE_WTERMSIG(exit_status) : OCRE_WEXITSTATUS(exit_status);
}

#endif /* OCRE_SHELL_COMMAND_H */
