# SPDX-License-Identifier: MIT
TARGET = adopted-sysmem
OBJS = adopted_sysmem_guest.o adopted_sysmem_invoke.o
CFLAGS = -O2 -G0 -Wall -Wextra -Werror -fno-builtin
LDFLAGS = -save-temps=obj -Wl,-Map=link.map
ASFLAGS = $(CFLAGS)
PSP_FW_VERSION = 660
PSP_LARGE_MEMORY = 0
PSPSDK := $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
