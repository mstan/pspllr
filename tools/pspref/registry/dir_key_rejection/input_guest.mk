MODE ?= writer
TARGET = input-registry-dir-$(MODE)
OBJS = input_$(MODE).o invoke.o
CFLAGS = -O2 -G0 -Wall -Wextra -Werror -fno-builtin
ASFLAGS = $(CFLAGS)
LDFLAGS = -Wl,-Map=link-$(MODE).map
LIBS = -lpspreg
PSP_FW_VERSION = 660
PSP_LARGE_MEMORY = 0
PSPSDK := $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak

input_writer.o: input_guest.c
	$(CC) $(CFLAGS) -DCONTRACT_READ_ONLY=0 -c $< -o $@
input_reader.o: input_guest.c
	$(CC) $(CFLAGS) -DCONTRACT_READ_ONLY=1 -c $< -o $@
symbols-$(MODE).txt: $(TARGET).elf
	psp-nm -n $< > $@
