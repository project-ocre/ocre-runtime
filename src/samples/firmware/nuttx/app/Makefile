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

OCRE = ../../system/ocre

CFLAGS += ${INCDIR_PREFIX}$(OCRE)/ocre/src/common/include ${INCDIR_PREFIX}$(OCRE)/ocre/src/ocre/include

# With ocred, the images go through it. The tests of the library have ocred in their firmware, but do not start it.
ifeq ($(CONFIG_SYSTEM_OCRE_DAEMON)$(OCRE_PRELOAD_WITHOUT_DAEMON),y)
preload.c_CFLAGS = -include $(OCRE)/generated/client_names.h
endif

ifeq ($(CONFIG_DEV_GPIO),y)
CSRCS += pins.c
endif

include $(APPDIR)/Application.mk
