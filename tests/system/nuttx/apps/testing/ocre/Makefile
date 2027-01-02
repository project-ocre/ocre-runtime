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

# Only for the unit tests: the ones in the list, and what they need

ifeq ($(OCRE_TEST_SOURCE),unit.c)
UNIT = $(OCRE)/tests/unit

# Lines such as: UNIT_TEST(restart, "ocre/restart.c")
UNIT_TESTS := $(shell sed -n 's/^UNIT_TEST\(_NUTTX\)*(\(.*\), "\(.*\)")$$/\2=\3/p' $(UNIT)/boards.inc)
unit_name = $(word 1,$(subst =, ,$1))
unit_file = $(UNIT)/$(word 2,$(subst =, ,$1))

CSRCS += $(foreach test,$(UNIT_TESTS),$(call unit_file,$(test)))
$(foreach test,$(UNIT_TESTS),$(eval $(call unit_file,$(test))_CFLAGS = -include board_test.h -DBOARD_TEST=$(call unit_name,$(test))))

CSRCS += $(UNIT)/common/fail_alloc.c $(UNIT)/common/files.c $(UNIT)/ocre/oci/oci_fixture.c $(UNIT)/vfs/mounted.c
CSRCS += $(UNIT)/ocre/fake_runtime.c $(UNIT)/ocre/ocre_fixture.c
CSRCS += $(UNIT)/common/worker.c $(UNIT)/common/worker_nuttx.c $(UNIT)/common/board_wrap.c

# The keys that the test oci_firmware_keys has, as with OCRE_TRUST_FILES

$(UNIT)/ocre/oci/firmware_keys.c_CFLAGS += -DOCRE_HAS_FIRMWARE_KEYS ${INCDIR_PREFIX}generated
KEY_FILES = $(UNIT)/ocre/oci/data/trusted.pem $(UNIT)/ocre/oci/data/other.pem

generated/trusted_keys.inc: $(OCRE)/src/ocre/oci/trusted_keys.py $(KEY_FILES)
	$(Q) mkdir -p generated
	$(Q) python3 $< $@ "P-384 P-521" $(KEY_FILES)

# The firmware of the suites has no remote control, so it also does not have these

CSRCS += $(OCRE)/src/ipc/channel.c $(OCRE)/src/ipc/key.c $(OCRE)/src/platform/common/tls_none.c

CFLAGS += $(foreach dir,src/ocre src/ipc/include src/vfs/include src/runtime/wamr-wasip1/include tests/unit/ocre tests/unit/ocre/oci tests/unit/vfs,${INCDIR_PREFIX}$(OCRE)/$(dir))
CFLAGS += -DOCRE_IPC_REQUEST_MAX=4096 -DOCRE_TEST_BOARD_DIRECTORY='"/tmp/unit"'
CFLAGS += -DOCRE_TEST_ROOT='"$(OCRE_TEST_ROOT)"'
endif
endif

include $(APPDIR)/Application.mk

# After the names of the objects are known

ifeq ($(OCRE_TEST_SOURCE),unit.c)
context:: generated/trusted_keys.inc
$(filter $(UNIT)/ocre/oci/firmware_keys.c%,$(COBJS)): generated/trusted_keys.inc
endif

distclean::
	$(call DELDIR, generated)
