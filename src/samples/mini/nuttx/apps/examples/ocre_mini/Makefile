# @copyright Copyright (c) contributors to Project Ocre,
# which has been established as Project Ocre a Series of LF Projects, LLC
#
# SPDX-License-Identifier: Apache-2.0

include $(APPDIR)/Make.defs

PROGNAME = ocre_mini
PRIORITY = SCHED_PRIORITY_DEFAULT
STACKSIZE = $(CONFIG_OCRE_MINI_STACKSIZE)
MODULE = $(CONFIG_OCRE_MINI)

# The program is the same one as on the other systems

OCRE = ../../system/ocre/ocre

VPATH += $(OCRE)/src/samples/mini
MAINSRC = main.c
CSRCS = image.c

# The image of the container is a part of the program. OCRE_INPUT_FILE can be another one, as on the other systems.
# Always do this, because the file can change. Only touch the result if it is new. This is not a part of "context", because
# the application of Ocre can download its sources there, and this one comes first.

OCRE_INPUT_FILE ?= $(OCRE)/src/samples/mini/hello-world.wasm

image.c: FORCE
	$(Q) echo "#include <stddef.h>" > $@.new
	$(Q) echo "const unsigned char ocre_mini_sample_image[] = {" >> $@.new
	$(Q) xxd -i < "$(OCRE_INPUT_FILE)" >> $@.new
	$(Q) echo "};" >> $@.new
	$(Q) echo "const size_t ocre_mini_sample_image_len = sizeof(ocre_mini_sample_image);" >> $@.new
	$(Q) if cmp -s $@.new $@; then rm $@.new; else mv $@.new $@; fi

.PHONY: FORCE

distclean::
	$(call DELFILE, image.c)

include $(APPDIR)/Application.mk
