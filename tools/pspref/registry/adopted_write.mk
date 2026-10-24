# SPDX-License-Identifier: MIT
TARGET = adopted-registry
OBJS = adopted_write_guest.o adopted_write_invoke.o
CFLAGS = -O2 -G0 -Wall -Wextra -Werror -fno-builtin
LDFLAGS = -save-temps=obj -Wl,-Map=link.map
LIBS = -lpspreg
ASFLAGS = $(CFLAGS)
PSP_FW_VERSION = 660
PSP_LARGE_MEMORY = 0
PSPSDK := $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
