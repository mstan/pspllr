TARGET := psprecomp_metadata_handshake
OBJS := main.o kubridge.o exports.o

PYTHON ?= python3
PSP_CONFIG ?= psp-config
PSPDEV := $(shell $(PSP_CONFIG) --pspdev-path)
PSPSDK := $(shell $(PSP_CONFIG) --pspsdk-path)
CC := psp-gcc
FIXUP := psp-fixup-imports
PRXGEN := psp-prxgen
BUILD_EXPORTS := psp-build-exports

BUILD_ID_HEADER := build_id.h
MANIFEST := $(TARGET).manifest.json
SOURCE_INPUTS := main.c kubridge.S exports.exp Makefile generate_build_id.py

CPPFLAGS := -I. -I$(PSPDEV)/psp/include -I$(PSPSDK)/include \
	-D_PSP_FW_VERSION=660
CFLAGS := -Os -G0 -Wall -Wextra -Werror -ffunction-sections \
	-fdata-sections -fno-builtin
LDFLAGS := -L. -L$(PSPDEV)/psp/lib -L$(PSPSDK)/lib -Wl,-q \
	-T$(PSPSDK)/lib/linkfile.prx -nostartfiles -Wl,-zmax-page-size=128
LIBS := -lpspuser

.PHONY: all clean
all: $(MANIFEST)

$(BUILD_ID_HEADER): $(SOURCE_INPUTS)
	$(PYTHON) generate_build_id.py --header $@ $(SOURCE_INPUTS)

main.o: main.c $(BUILD_ID_HEADER)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

kubridge.o: kubridge.S
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

exports.c: exports.exp
	$(BUILD_EXPORTS) -b $< > $@

exports.o: exports.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(TARGET).elf: $(OBJS)
	$(CC) $(LDFLAGS) $^ $(LIBS) -o $@
	$(FIXUP) $@

$(TARGET).prx: $(TARGET).elf
	$(PRXGEN) $< $@

$(MANIFEST): $(TARGET).prx $(SOURCE_INPUTS)
	$(PYTHON) generate_build_id.py --manifest $@ --prx $(TARGET).prx \
		$(SOURCE_INPUTS)

clean:
	rm -f $(TARGET).prx $(TARGET).elf $(OBJS) exports.c \
		$(BUILD_ID_HEADER) $(MANIFEST)
