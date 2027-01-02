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
CFLAGS += ${INCDIR_PREFIX}../../system/ocre/ocre/src/platform/nuttx/include
CFLAGS += ${INCDIR_PREFIX}../../system/ocre/ocre/src/ocre
endif

# build.sh sets OCRE_TEST_SOURCE, OCRE_TEST_CLIENT and OCRE_TEST_ROOT. The suite is not in Kconfig, because NuttX builds everything again if its
# configuration changes.

ifeq ($(CONFIG_OCRE_TESTS),y)
PROGNAME = ocre_test
STACKSIZE = $(CONFIG_INIT_STACKSIZE)
MAINSRC = main.c
CSRCS = suite.c unity.c http_server.c

OCRE = ../../system/ocre/ocre

VPATH += $(OCRE)/tests/Unity/src $(OCRE)/tests/unit/common

CFLAGS += $(foreach dir,platform/nuttx platform platform/posix,${INCDIR_PREFIX}$(OCRE)/src/$(dir)/include)
CFLAGS += ${INCDIR_PREFIX}$(OCRE)/tests/Unity/src
CFLAGS += ${INCDIR_PREFIX}../../examples/ocre_firmware
CFLAGS += ${INCDIR_PREFIX}$(OCRE)/tests/system ${INCDIR_PREFIX}$(OCRE)/tests/unit/common

# Do not lose the results of the previous tests if one of them crashes or hangs

CFLAGS += -DUNITY_USE_FLUSH_STDOUT -DUNITY_SUPPORT_64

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

# Only for the unit tests. boards.py makes unit_tests.mk from the list of the tests. Without an exception there, a test runs
# here too. Each test is one object, where only its main(), setUp(), tearDown() and the functions that it replaces are
# visible, with the name of the test. So it can have files of the library again, with other options, and the other tests and
# the library do not see them.

ifeq ($(OCRE_TEST_SOURCE),unit.c)
UNIT = $(OCRE)/tests/unit

ifneq ($(shell python3 $(UNIT)/boards.py generate nuttx generated; echo $$?),0)
$(error There is a mistake in the unit tests. The messages above say where)
endif

UNIT_CFLAGS = -include board_test.h -MMD -MP -MF $@.d
include generated/unit_tests.mk

CSRCS += $(UNIT_HELPERS)
EXTOBJS = $(UNIT_OBJS)

# The keys that the test oci_firmware_keys has, as with OCRE_TRUST_FILES

KEY_FILES = $(UNIT)/ocre/oci/data/trusted.pem $(UNIT)/ocre/oci/data/other.pem

generated/keys/trusted_keys.inc: $(OCRE)/src/ocre/oci/trusted_keys.py $(KEY_FILES)
	$(Q) mkdir -p $(@D)
	$(Q) python3 $< $@ "P-384 P-521" $(KEY_FILES)

$(filter unit/oci_firmware_keys/%,$(UNIT_PARTS)): generated/keys/trusted_keys.inc
$(filter unit/oci_firmware_keys/%,$(UNIT_PARTS)): CFLAGS += ${INCDIR_PREFIX}generated/keys

CFLAGS += ${INCDIR_PREFIX}generated $(foreach dir,$(UNIT_INCLUDES),${INCDIR_PREFIX}$(dir))
# The same sizes as in the firmware: check system/ocre/Makefile
CFLAGS += -DOCRE_IPC_REQUEST_MAX=4096 -DOCRE_IPC_STREAM_WINDOW=2048 -DOCRE_IPC_STREAM_CHUNK=1024
CFLAGS += -DOCRE_TEST_BOARD_DIRECTORY='"/tmp/unit"'
CFLAGS += -DOCRE_TEST_ROOT='"$(OCRE_TEST_ROOT)"'
endif
endif

include $(APPDIR)/Application.mk

ifeq ($(OCRE_TEST_SOURCE),unit.c)
# NuttX does not find out what the files in other directories include

$(COBJS) $(MAINCOBJ): generated/unit_tests.h $(wildcard $(UNIT)/*/*.h)

clean::
	$(call DELDIR, unit)
endif

distclean::
	$(call DELDIR, generated)
