TARGET = input-atrac-refill
OBJS = input_guest.o invoke.o
CFLAGS = -O2 -G0 -Wall -Wextra -Werror -fno-builtin
ASFLAGS = $(CFLAGS)
LDFLAGS = -Wl,-Map=link.map
LIBS = -lpspatrac3 -lpsputility
PSP_FW_VERSION = 660
PSP_LARGE_MEMORY = 0
PSPSDK := $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak

symbols.txt: $(TARGET).elf
	psp-nm -n $< > $@
