# SPDX-License-Identifier: MIT
TARGET = adopted-model
OBJS = adopted_model_guest.o adopted_lwmutex_invoke.o
CFLAGS = -O2 -G0 -Wall -Wextra -Werror -fno-builtin
ASFLAGS = $(CFLAGS)
LDFLAGS = -save-temps=obj -Wl,-Map=link.map
LIBS = -lpspsysmem_kernel_660
PSP_FW_VERSION = 660
PSP_LARGE_MEMORY = 0
PSPSDK := $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
