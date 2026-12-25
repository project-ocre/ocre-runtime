/**
 * @copyright Copyright (c) contributors to Project Ocre,
 * which has been established as Project Ocre a Series of LF Projects, LLC
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OCRE_NUTTX_SHELL_H
#define OCRE_NUTTX_SHELL_H

/*
 * The compiler includes this before everything else in the files of the shell (-include), because ocred runs several
 * commands at the same time, each one in its own thread.
 */

#include <getopt.h>
#include <unistd.h>

#include <nuttx/tls.h>

#include <ocre/ocre.h>

/* The variables of getopt() belong to the program, so here each command gets its own ones */

int ocred_getopt(int argc, char *const argv[], const char *options);
int ocred_getopt_long(int argc, char *const argv[], const char *options, const struct option *long_options, int *index);
struct getopt_s *ocred_getopt_variables(void);

#undef optarg
#undef optind
#undef optopt

#define getopt	    ocred_getopt
#define getopt_long ocred_getopt_long
#define optarg	    (ocred_getopt_variables()->go_optarg)
#define optind	    (ocred_getopt_variables()->go_optind)
#define optopt	    (ocred_getopt_variables()->go_optopt)

/* A container that is not detached reads the input of the command that starts it, which is not known when it is created
 */

struct ocre_container *ocred_context_create_container(struct ocre_context *ctx, const char *image, const char *runtime,
						      const char *id, bool detached, bool auto_remove,
						      const struct ocre_container_args *arguments, int stdin_fd,
						      int stdout_fd, int stderr_fd);

#define ocre_context_create_container ocred_context_create_container

/* These take as long as the container runs, and need the terminal of the user */

int ocred_container_start(struct ocre_container *container);
int ocred_container_attach(struct ocre_container *container, int stdin_fd, int stdout_fd, int stderr_fd,
			   const char *detach_keys);

#define ocre_container_start  ocred_container_start
#define ocre_container_attach ocred_container_attach

#endif /* OCRE_NUTTX_SHELL_H */
