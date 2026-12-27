# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

include $(APPDIR)/Make.defs

# The Ocre Library, for other applications, and the ocred and ocre programs

MODULE = $(CONFIG_SYSTEM_OCRE)

OCRE_VERSION = $(patsubst "%",%,$(strip $(CONFIG_SYSTEM_OCRE_VERSION)))
WAMR_VERSION = $(patsubst "%",%,$(strip $(CONFIG_SYSTEM_OCRE_WAMR_VERSION)))

GITHUB = https://github.com/project-ocre

# WAMR, from the submodule of Ocre.  Its makefile for NuttX expects it in this
# directory, and the options of interpreters/wamr.

WAMR = wamr

CONFIG_INTERPRETERS_WAMR_FAST = y
CONFIG_INTERPRETERS_WAMR_AOT = $(CONFIG_OCRE_WAMR_AOT)
CONFIG_INTERPRETERS_WAMR_AOT_WORD_ALIGN_READ = $(CONFIG_ARCH_HAVE_TEXT_HEAP_WORD_ALIGNED_READ)
CONFIG_INTERPRETERS_WAMR_MEM_DUAL_BUS_MIRROR = $(CONFIG_ARCH_HAVE_TEXT_HEAP_SEPARATE_DATA_ADDRESS)
CONFIG_INTERPRETERS_WAMR_LIBC_WASI = y
CONFIG_INTERPRETERS_WAMR_THREAD_MGR = y
CONFIG_INTERPRETERS_WAMR_LIB_WASI_THREADS = y
CONFIG_INTERPRETERS_WAMR_SHARED_MEMORY = y
CONFIG_INTERPRETERS_WAMR_BULK_MEMORY = y
CONFIG_INTERPRETERS_WAMR_REF_TYPES = y
CONFIG_INTERPRETERS_WAMR_LOG = y
CONFIG_INTERPRETERS_WAMR_DISABLE_HW_BOUND_CHECK = y

-include $(WAMR)/product-mini/platforms/nuttx/wamr.mk

# Options that this makefile does not have.  The images of the WASI SDK need the
# first two.  The others are for the threads that the containers create.

CFLAGS += -DWASM_ENABLE_BULK_MEMORY_OPT=1
CFLAGS += -DWASM_ENABLE_CALL_INDIRECT_OVERLONG=1
CFLAGS += -DAPP_THREAD_STACK_SIZE_DEFAULT=CONFIG_OCRE_CONTAINER_STACK_SIZE
CFLAGS += -DAPP_THREAD_STACK_SIZE_MIN=CONFIG_OCRE_CONTAINER_STACK_SIZE

ifeq ($(CONFIG_OCRE_SHARED_HEAP),y)
CFLAGS += -DWASM_ENABLE_SHARED_HEAP=1
CSRCS += shared_heap_wrapper.c
VPATH += $(WAMR)/core/iwasm/libraries/shared-heap
endif

# Ocre

SRC = ocre/src

CSRCS += $(SRC)/common/common.c $(SRC)/common/error.c
CSRCS += $(filter-out %pull.c,$(wildcard $(SRC)/ocre/*.c $(SRC)/ocre/util/*.c))
CSRCS += $(SRC)/ocre/sha256/sha256.c
CSRCS += $(SRC)/runtime/wamr-wasip1/wamr.c

# Most of the platform code for POSIX systems also works on NuttX

CSRCS += $(SRC)/platform/posix/access.c $(SRC)/platform/posix/file_alloc_read.c
CSRCS += $(SRC)/platform/posix/empty_input.c
CSRCS += $(SRC)/platform/posix/lock.c $(SRC)/platform/posix/log.c
CSRCS += $(SRC)/platform/posix/lstat.c $(SRC)/platform/posix/memory.c
CSRCS += $(SRC)/platform/posix/path.c $(SRC)/platform/posix/random.c
CSRCS += $(SRC)/platform/nuttx/stream.c

# This one includes the file of WAMR that it replaces

CSRCS := $(filter-out posix_blocking_op.c,$(CSRCS))
CSRCS += $(SRC)/platform/nuttx/blocking_op.c
CFLAGS += ${INCDIR_PREFIX}$(WAMR)/core/shared/platform/common/posix

ifeq ($(CONFIG_NETUTILS_WEBCLIENT),y)
CSRCS += $(SRC)/ocre/pull.c $(SRC)/ocre/image_pull.c
CSRCS += $(SRC)/platform/nuttx/download.c
endif

ifeq ($(CONFIG_OCRE_DOWNLOAD_HTTPS),y)
CA_FILES = $(subst ",,$(CONFIG_OCRE_HTTPS_CA_FILES))

# Always do this, because the list can change.  Only touch the result if it is new.

generated/ca_certificates.inc: ocre FORCE
	$(Q) mkdir -p generated
	$(Q) python3 $(SRC)/platform/common/ca_certificates.py $@.new $(CA_FILES)
	$(Q) if cmp -s $@.new $@; then rm $@.new; else mv $@.new $@; fi

.PHONY: FORCE
context:: generated/ca_certificates.inc
endif

# Virtual files. They use internal parts of WAMR. Each driver has its own option.

ifeq ($(CONFIG_OCRE_VFS),y)
CSRCS += $(SRC)/vfs/vfs.c $(SRC)/vfs/watch.c
CSRCS-$(CONFIG_OCRE_VFS_NULL) += $(SRC)/vfs/drivers/null.c
# Both drivers are in this file
ifneq ($(CONFIG_OCRE_VFS_TIMER)$(CONFIG_OCRE_VFS_TIMERFD),)
CSRCS += $(SRC)/vfs/drivers/timer.c
endif
CSRCS-$(CONFIG_OCRE_VFS_GPIO) += $(SRC)/vfs/drivers/gpio.c $(SRC)/platform/nuttx/gpio.c
CSRCS-$(CONFIG_OCRE_VFS_MMIO) += $(SRC)/vfs/drivers/mmio.c
CSRCS-$(CONFIG_OCRE_VFS_BIND) += $(SRC)/vfs/drivers/bind.c
CSRCS-$(CONFIG_OCRE_VFS_MESSAGES) += $(SRC)/vfs/drivers/messages.c
CSRCS-$(CONFIG_OCRE_VFS_MESSAGES) += $(SRC)/vfs/drivers/messages_memory.c
# All three drivers are in this file
ifneq ($(CONFIG_OCRE_VFS_TCP_CLIENT)$(CONFIG_OCRE_VFS_TCP_SERVER)$(CONFIG_OCRE_VFS_NET),)
CSRCS += $(SRC)/vfs/drivers/tcp.c $(SRC)/platform/nuttx/socket.c
endif
# Both drivers are in these files
ifneq ($(CONFIG_OCRE_VFS_STREAM)$(CONFIG_OCRE_VFS_PIPE),)
CSRCS += $(SRC)/vfs/drivers/stream.c $(SRC)/vfs/drivers/stream_memory.c
endif
ifneq ($(CONFIG_OCRE_VFS_MESSAGES)$(CONFIG_OCRE_VFS_STREAM)$(CONFIG_OCRE_VFS_PIPE),)
CSRCS += $(SRC)/vfs/drivers/bus.c
endif
CSRCS += $(CSRCS-y)
CSRCS += $(SRC)/runtime/wamr-wasip1/wasi_vfs.c
CFLAGS += ${INCDIR_PREFIX}$(WAMR)/core/iwasm/libraries/libc-wasi
endif

# The programs. The command line is a part of ocred.

ifeq ($(CONFIG_SYSTEM_OCRE_DAEMON),y)
PROGNAME = ocred ocre
PRIORITY = $(CONFIG_SYSTEM_OCRE_DAEMON_PRIORITY) SCHED_PRIORITY_DEFAULT
STACKSIZE = $(CONFIG_SYSTEM_OCRE_DAEMON_STACKSIZE) $(CONFIG_SYSTEM_OCRE_STACKSIZE)
MAINSRC = $(SRC)/programs/nuttx/ocred.c $(SRC)/programs/nuttx/ocre.c

SHELL_SRCS = $(filter-out %/zephyr.c,$(wildcard $(SRC)/shell/*.c $(SRC)/shell/*/*.c))
CSRCS += $(SHELL_SRCS)
CFLAGS += ${INCDIR_PREFIX}$(SRC)/shell/include
$(foreach file,$(SHELL_SRCS),$(eval $(file)_CFLAGS = -include $(SRC)/programs/nuttx/shell.h))
endif

CFLAGS += ${INCDIR_PREFIX}generated
CFLAGS += $(foreach dir,runtime/wamr-wasip1 platform/nuttx platform platform/posix vfs uthash,${INCDIR_PREFIX}$(SRC)/$(dir)/include)

# Download the sources, unless there is a Git repository in the ocre directory.
# Then its submodule is used.

ocre-$(OCRE_VERSION).tar.gz:
	$(Q) echo "Downloading $@"
	$(Q) curl -f -L $(GITHUB)/ocre-runtime/archive/$(OCRE_VERSION).tar.gz -o $@

wamr-$(WAMR_VERSION).tar.gz:
	$(Q) echo "Downloading $@"
	$(Q) curl -f -L $(GITHUB)/wasm-micro-runtime/archive/$(WAMR_VERSION).tar.gz -o $@

ifeq ($(wildcard ocre/.git),)
ocre: ocre-$(OCRE_VERSION).tar.gz wamr-$(WAMR_VERSION).tar.gz
	$(Q) rm -rf ocre
	$(Q) mkdir -p ocre/wasm-micro-runtime
	$(Q) tar xzf $(word 1,$^) -C ocre --strip-components=1
	$(Q) tar xzf $(word 2,$^) -C ocre/wasm-micro-runtime --strip-components=1
	$(Q) touch $@
endif

wamr: ocre
	$(Q) ln -sfn ocre/wasm-micro-runtime wamr

# For ocre_build_configuration

generated/commit_id.h: ocre
	$(Q) mkdir -p generated
	$(Q) echo '#define GIT_COMMIT_ID "$(or $(shell git --git-dir=ocre/.git rev-parse HEAD 2>/dev/null),$(OCRE_VERSION))"' > $@
	$(Q) echo '#define OCRE_BUILD_HOST_INFO "NuttX"' > generated/build_info.h
	$(Q) echo '#define OCRE_BUILD_DATE "$(shell date -u +'%Y-%m-%d %H:%M:%S UTC')"' >> generated/build_info.h

context:: ocre wamr generated/commit_id.h

distclean::
	$(call DELDIR, generated)
	$(call DELFILE, wamr)
	$(call DELFILE, ocre-$(OCRE_VERSION).tar.gz)
	$(call DELFILE, wamr-$(WAMR_VERSION).tar.gz)
ifeq ($(wildcard ocre/.git),)
	$(call DELDIR, ocre)
endif

include $(APPDIR)/Application.mk
