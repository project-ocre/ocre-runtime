# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

include $(APPDIR)/Make.defs

# build.sh sets OCRE_TEST_SOURCE, and creates images.c. The suite is not in Kconfig, because NuttX builds everything
# again if its configuration changes.

# The others are for the end-to-end tests

PROGNAME = ocre_test yes seq head tail
PRIORITY = SCHED_PRIORITY_DEFAULT
STACKSIZE = $(CONFIG_INIT_STACKSIZE) $(CONFIG_DEFAULT_TASK_STACKSIZE)
MODULE = $(CONFIG_OCRE_TESTS)

OCRE = ../../system/ocre/ocre

MAINSRC = main.c tools/yes.c tools/seq.c tools/head.c tools/tail.c
CSRCS = suite.c images.c unity.c http_server.c

VPATH += $(OCRE)/tests/Unity/src $(OCRE)/tests/unit/common

CFLAGS += $(foreach dir,platform/nuttx platform,${INCDIR_PREFIX}$(OCRE)/src/$(dir)/include)
CFLAGS += ${INCDIR_PREFIX}$(OCRE)/tests/Unity/src
CFLAGS += ${INCDIR_PREFIX}$(OCRE)/tests/system ${INCDIR_PREFIX}$(OCRE)/tests/unit/common

# Do not lose the results of the previous tests if one of them crashes or hangs

CFLAGS += -DUNITY_USE_FLUSH_STDOUT

CFLAGS += -DOCRE_TEST_SOURCE='"$(OCRE_TEST_SOURCE)"'

include $(APPDIR)/Application.mk
