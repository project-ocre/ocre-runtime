# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

include $(APPDIR)/Make.defs

PROGNAME = ocre_demo
PRIORITY = SCHED_PRIORITY_DEFAULT
STACKSIZE = $(CONFIG_OCRE_DEMO_STACKSIZE)
MODULE = $(CONFIG_OCRE_DEMO)

# The program is the same one as on the other systems

VPATH += ../../system/ocre/ocre/src/samples/demo
MAINSRC = main.c

include $(APPDIR)/Application.mk
