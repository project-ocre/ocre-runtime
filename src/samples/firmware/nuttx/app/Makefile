# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

include $(APPDIR)/Make.defs

# build.sh creates images.c

PROGNAME = ocre_firmware
PRIORITY = SCHED_PRIORITY_DEFAULT
STACKSIZE = $(CONFIG_INIT_STACKSIZE)
MODULE = $(CONFIG_OCRE_FIRMWARE)

MAINSRC = main.c
CSRCS = preload.c images.c

ifeq ($(CONFIG_DEV_GPIO),y)
CSRCS += pins.c
endif

CFLAGS += ${INCDIR_PREFIX}../../system/ocre/ocre/src/programs/nuttx

include $(APPDIR)/Application.mk
