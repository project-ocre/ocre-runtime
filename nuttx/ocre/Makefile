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
CSRCS += $(filter-out %/pull.c %/image_download.c %/image_pull.c,$(wildcard $(SRC)/ocre/*.c $(SRC)/ocre/util/*.c))
CSRCS += $(SRC)/ocre/sha256/sha256.c
CSRCS += $(SRC)/runtime/wamr-wasip1/wamr.c

# Images

CSRCS += $(filter-out %/keys.c %/signature.c,$(wildcard $(SRC)/ocre/oci/*.c))
CSRCS += $(SRC)/platform/common/sha256.c $(SRC)/ocre/registry/settings.c
CFLAGS += ${INCDIR_PREFIX}$(SRC)/core_json/include

ifeq ($(CONFIG_OCRE_IMAGE_GZIP),y)
CFLAGS += $(foreach dir,ocre/oci/miniz miniz/include,${INCDIR_PREFIX}$(SRC)/$(dir))
CSRCS += $(SRC)/miniz/miniz_tinfl.c
endif

# Most of the platform code for POSIX systems also works on NuttX

CSRCS += $(SRC)/platform/posix/access.c $(SRC)/platform/posix/file_alloc_read.c
CSRCS += $(SRC)/platform/posix/clock.c $(SRC)/platform/posix/empty_input.c
CSRCS += $(SRC)/platform/posix/lock.c $(SRC)/platform/posix/log.c
CSRCS += $(SRC)/platform/posix/lstat.c $(SRC)/platform/posix/memory.c
CSRCS += $(SRC)/platform/posix/pipe.c
CSRCS += $(SRC)/platform/posix/path.c $(SRC)/platform/posix/random.c $(SRC)/platform/posix/rename_new.c
CSRCS += $(SRC)/platform/posix/reserve_space.c
CSRCS += $(SRC)/platform/nuttx/free_space.c $(SRC)/platform/nuttx/stream.c

# These include the file of WAMR that they replace

CSRCS := $(filter-out posix_blocking_op.c posix_thread.c,$(CSRCS))
CSRCS += $(SRC)/platform/nuttx/blocking_op.c $(SRC)/platform/nuttx/thread.c
CFLAGS += ${INCDIR_PREFIX}$(WAMR)/core/shared/platform/common/posix

ifeq ($(CONFIG_NETUTILS_WEBCLIENT),y)
CSRCS += $(SRC)/ocre/pull.c $(SRC)/ocre/image_download.c $(SRC)/ocre/image_pull.c
CSRCS += $(SRC)/ocre/registry/client.c $(SRC)/ocre/registry/login.c
CSRCS += $(SRC)/platform/nuttx/download.c
endif

ifeq ($(CONFIG_OCRE_DOWNLOAD_HTTPS),y)
CA_FILES = $(subst ",,$(CONFIG_OCRE_HTTPS_CA_FILES))

# Always do this, because the list can change.  Only touch the result if it is new.

generated/ca_certificates.inc: ocre FORCE
	$(Q) mkdir -p generated
	$(Q) python3 $(SRC)/platform/common/ca_certificates.py $@.new $(CA_FILES)
	$(Q) if cmp -s $@.new $@; then rm $@.new; else mv $@.new $@; fi

context:: generated/ca_certificates.inc
endif

# The types of keys that can sign the images

SIGNATURE_TYPES-$(CONFIG_OCRE_SIGNATURE_P384) += P-384
SIGNATURE_TYPES-$(CONFIG_OCRE_SIGNATURE_P521) += P-521

ifneq ($(SIGNATURE_TYPES-y),)
CSRCS += $(SRC)/ocre/oci/keys.c $(SRC)/ocre/oci/signature.c $(SRC)/platform/nuttx/ecdsa.c
endif

# The public keys that sign the images, in the same way as the certificates

TRUST_FILES = $(subst ",,$(CONFIG_OCRE_TRUST_FILES))
CFLAGS += ${DEFINE_PREFIX}OCRE_HAS_FIRMWARE_KEYS

generated/trusted_keys.inc: ocre FORCE
	$(Q) mkdir -p generated
	$(Q) python3 $(SRC)/ocre/oci/trusted_keys.py $@.new "$(SIGNATURE_TYPES-y)" $(TRUST_FILES)
	$(Q) if cmp -s $@.new $@; then rm $@.new; else mv $@.new $@; fi

context:: generated/trusted_keys.inc

.PHONY: FORCE

# Virtual files. They use internal parts of WAMR. Each driver has its own option.

ifeq ($(CONFIG_OCRE_VFS),y)
CSRCS += $(SRC)/vfs/vfs.c $(SRC)/vfs/watch.c $(SRC)/vfs/drivers/image.c
CSRCS-$(CONFIG_OCRE_VFS_NULL) += $(SRC)/vfs/drivers/null.c
CSRCS-$(CONFIG_OCRE_VFS_RANDOM) += $(SRC)/vfs/drivers/random.c $(SRC)/platform/nuttx/random_try.c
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
CSRCS += $(SRC)/vfs/drivers/net.c $(SRC)/platform/nuttx/keep_alive.c
CSRCS += $(SRC)/platform/posix/bind_to_interface.c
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

# The daemon, and the client library for the ocre command and other applications.
# Both have the functions of ocre/ocre.h, and all the programs of NuttX are linked
# together.  So for the client, ocre_container_start() is
# ocre_client_container_start().  An application that uses it needs this too:
#
#   CFLAGS += -include $(APPDIR)/system/ocre/generated/client_names.h

ifeq ($(CONFIG_SYSTEM_OCRE_DAEMON),y)
API_HEADERS = $(foreach name,library context container,$(SRC)/ocre/include/ocre/$(name).h)

generated/client_names.h: ocre $(wildcard $(API_HEADERS))
	$(Q) mkdir -p generated
	$(Q) sed -n 's/^[a-z].*[ *]ocre_\([a-z_]*\)(.*/#define ocre_\1 ocre_client_\1/p' $(API_HEADERS) > $@

context:: generated/client_names.h

PROGNAME = ocred
PRIORITY = $(CONFIG_SYSTEM_OCRE_DAEMON_PRIORITY)
STACKSIZE = $(CONFIG_SYSTEM_OCRE_DAEMON_STACKSIZE)
MAINSRC = $(SRC)/programs/nuttx/ocred.c

CSRCS += $(SRC)/ipc/protocol.c $(SRC)/ipc/transport.c $(SRC)/programs/common/execute.c
CSRCS += $(SRC)/ipc/address.c $(SRC)/ipc/remote_none.c
CSRCS += $(SRC)/programs/monolithic/server.c
CSRCS += $(SRC)/platform/posix/local.c $(SRC)/platform/posix/terminal.c
CSRCS += $(SRC)/platform/nuttx/local_server.c $(SRC)/platform/nuttx/peer.c

# The remote control

ifeq ($(CONFIG_OCRE_REMOTE),y)
CSRCS += $(foreach name,channel key tcp,$(SRC)/ipc/$(name).c)
CSRCS += $(SRC)/programs/common/bridge.c $(SRC)/programs/monolithic/remote.c
CFLAGS += -DOCRE_IPC_STREAM_WINDOW=2048 -DOCRE_IPC_STREAM_CHUNK=1024

ifeq ($(CONFIG_OCRE_REMOTE_WITHOUT_KEY),y)
CSRCS += $(SRC)/platform/common/tls_none.c
else
CSRCS += $(SRC)/platform/common/tls_mbedtls.c
endif

# The virtual files for the network have it too
ifeq ($(filter %/keep_alive.c,$(CSRCS)),)
CSRCS += $(SRC)/platform/nuttx/keep_alive.c
endif
endif

CLIENT_SRCS = $(foreach name,client socket,$(SRC)/programs/daemon/client/$(name).c)

ifeq ($(CONFIG_SYSTEM_OCRE_CLI),y)
PROGNAME += ocre
PRIORITY += SCHED_PRIORITY_DEFAULT
STACKSIZE += $(CONFIG_SYSTEM_OCRE_STACKSIZE)
MAINSRC += $(SRC)/programs/nuttx/ocre.c

# Its stack is in this heap too.  ocred, the first one, uses the system heap.
ifeq ($(CONFIG_MM_TASK_HEAP),y)
HEAPSIZE = 0 $(shell echo $$(($(CONFIG_SYSTEM_OCRE_STACKSIZE) + $(CONFIG_SYSTEM_OCRE_HEAPSIZE))))
endif

CLIENT_SRCS += $(wildcard $(SRC)/shell/*.c $(SRC)/shell/*/*.c)
$(SRC)/programs/nuttx/ocre.c_CFLAGS = -include generated/client_names.h
endif

CSRCS += $(CLIENT_SRCS)
$(foreach file,$(CLIENT_SRCS),$(eval $(file)_CFLAGS = -include generated/client_names.h))

CFLAGS += ${INCDIR_PREFIX}$(SRC)/shell/include ${INCDIR_PREFIX}$(SRC)/ipc/include
CFLAGS += -DOCRE_IPC_DEFAULT_SOCKET_PATH=CONFIG_OCRE_SOCKET_PATH -DOCRE_IPC_REQUEST_MAX=4096
endif

CFLAGS += ${INCDIR_PREFIX}generated
CFLAGS += $(foreach dir,runtime/wamr-wasip1 platform/nuttx platform platform/posix vfs uthash,${INCDIR_PREFIX}$(SRC)/$(dir)/include)

# Download the sources, unless there is a Git repository in the ocre directory.
# Then its submodule is used.  Everything gets its name when it is complete, so
# the next build does not use a part of it.

ocre-$(OCRE_VERSION).tar.gz:
	$(Q) echo "Downloading $@"
	$(Q) curl -f -L $(GITHUB)/ocre-runtime/archive/$(OCRE_VERSION).tar.gz -o $@.new
	$(Q) mv $@.new $@

wamr-$(WAMR_VERSION).tar.gz:
	$(Q) echo "Downloading $@"
	$(Q) curl -f -L $(GITHUB)/wasm-micro-runtime/archive/$(WAMR_VERSION).tar.gz -o $@.new
	$(Q) mv $@.new $@

ifeq ($(wildcard ocre/.git),)
ocre: ocre-$(OCRE_VERSION).tar.gz wamr-$(WAMR_VERSION).tar.gz
	$(Q) rm -rf ocre ocre.new
	$(Q) mkdir -p ocre.new/wasm-micro-runtime
	$(Q) tar xzf $(word 1,$^) -C ocre.new --strip-components=1
	$(Q) tar xzf $(word 2,$^) -C ocre.new/wasm-micro-runtime --strip-components=1
	$(Q) touch ocre.new
	$(Q) mv ocre.new $@
endif

wamr: ocre
	$(Q) ln -sfn ocre/wasm-micro-runtime wamr

# For ocre_build_configuration.  Always do this, but only touch the results if
# there is a new commit.

generated/commit_id.h: ocre FORCE
	$(Q) mkdir -p generated
	$(Q) echo '#define GIT_COMMIT_ID "$(or $(shell git --git-dir=ocre/.git rev-parse HEAD 2>/dev/null),$(OCRE_VERSION))"' > $@.new
	$(Q) if cmp -s $@.new $@; then rm $@.new; else \
		echo '#define OCRE_BUILD_HOST_INFO "NuttX"' > generated/build_info.h; \
		echo '#define OCRE_BUILD_DATE "$(shell date -u +'%Y-%m-%d %H:%M:%S UTC')"' >> generated/build_info.h; \
		mv $@.new $@; fi

context:: ocre wamr generated/commit_id.h

distclean::
	$(call DELDIR, generated)
	$(call DELFILE, wamr)
	$(call DELFILE, ocre-$(OCRE_VERSION).tar.gz)
	$(call DELFILE, wamr-$(WAMR_VERSION).tar.gz)
	$(call DELFILE, ocre-$(OCRE_VERSION).tar.gz.new)
	$(call DELFILE, wamr-$(WAMR_VERSION).tar.gz.new)
	$(call DELDIR, ocre.new)
ifeq ($(wildcard ocre/.git),)
	$(call DELDIR, ocre)
endif

include $(APPDIR)/Application.mk

# NuttX does not know what the sources in other directories include, because their names in Make.dep are without the
# directory. So say it here. Otherwise, the firmware keeps old keys and certificates if only the content of a file is new.

$(COBJS) $(MAINCOBJ): $(shell find -L ocre/src -name '*.h' 2>/dev/null)
$(filter $(SRC)/ocre/oci/keys.c%,$(COBJS)): generated/trusted_keys.inc
$(filter $(SRC)/common/common.c%,$(COBJS)): generated/commit_id.h

ifeq ($(CONFIG_OCRE_DOWNLOAD_HTTPS),y)
$(filter $(SRC)/platform/nuttx/download.c%,$(COBJS)): generated/ca_certificates.inc
endif

# "make" only does the context the first time, but the API can change

ifeq ($(CONFIG_SYSTEM_OCRE_DAEMON),y)
$(COBJS) $(MAINCOBJ): generated/client_names.h
endif
