# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

include $(APPDIR)/Make.defs

PRIORITY = SCHED_PRIORITY_DEFAULT
MODULE = y

ifeq ($(CONFIG_OCRE_TEST_COMMANDS),y)
PROGNAME = yes seq head tail request only_signed
STACKSIZE = $(CONFIG_DEFAULT_TASK_STACKSIZE)
MAINSRC = tools/yes.c tools/seq.c tools/head.c tools/tail.c tools/request.c tools/only_signed.c
ifeq ($(CONFIG_NETDB_DNSCLIENT),y)
PROGNAME += name_server
MAINSRC += tools/name_server.c
endif
CFLAGS += ${INCDIR_PREFIX}../../system/ocre/ocre/src/ipc/include
CFLAGS += ${INCDIR_PREFIX}../../system/ocre/ocre/src/platform/include
CFLAGS += ${INCDIR_PREFIX}../../system/ocre/ocre/src/ocre
endif

# build.sh sets OCRE_TEST_SOURCE and OCRE_TEST_CLIENT. The suite is not in Kconfig, because NuttX builds everything again if its
# configuration changes.

ifeq ($(CONFIG_OCRE_TESTS),y)
PROGNAME = ocre_test
STACKSIZE = $(CONFIG_INIT_STACKSIZE)
MAINSRC = main.c
CSRCS = suite.c unity.c http_server.c

OCRE = ../../system/ocre/ocre

VPATH += $(OCRE)/tests/Unity/src $(OCRE)/tests/unit/common

CFLAGS += $(foreach dir,platform/nuttx platform,${INCDIR_PREFIX}$(OCRE)/src/$(dir)/include)
CFLAGS += ${INCDIR_PREFIX}$(OCRE)/tests/Unity/src
CFLAGS += ${INCDIR_PREFIX}../../examples/ocre_firmware
CFLAGS += ${INCDIR_PREFIX}$(OCRE)/tests/system ${INCDIR_PREFIX}$(OCRE)/tests/unit/common

# Do not lose the results of the previous tests if one of them crashes or hangs

CFLAGS += -DUNITY_USE_FLUSH_STDOUT

CFLAGS += -DOCRE_TEST_SOURCE='"$(OCRE_TEST_SOURCE)"'

# The same tests with the client library, and ocred

ifneq ($(OCRE_TEST_CLIENT),)
CFLAGS += -DOCRE_TEST_CLIENT -include ../../system/ocre/generated/client_names.h
CFLAGS += ${INCDIR_PREFIX}$(OCRE)/src/ipc/include
endif

# Only for the suite of the virtual files: the driver of docs/building/application/WritingDrivers.md, which build.sh takes out of the page

ifneq ($(OCRE_TEST_EXAMPLES),)
CSRCS += temperature.c
VPATH += $(OCRE_TEST_EXAMPLES)
CFLAGS += ${INCDIR_PREFIX}$(OCRE_TEST_EXAMPLES)
endif
endif

include $(APPDIR)/Application.mk
