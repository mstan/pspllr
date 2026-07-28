TARGET := psprecomp_div_edge
OBJS := main.o div_sequences.o exports.o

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
PROFILE := ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json
BASE_INSPECTOR := ../metadata_handshake/inspect_metadata_handshake.py
ELF_UTILITIES := ../llsc_local/inspect_llsc_probe.py
ELF_BUILD_ID := ../llsc_local/generate_build_id.py
SOURCE_INPUTS := main.c div_sequences.S exports.exp Makefile \
	generate_build_id.py inspect_div_probe.py normalize_div_probe.py \
	aggregate_div_runs.py \
	README.md $(PROFILE) $(BASE_INSPECTOR) $(ELF_UTILITIES) \
	$(ELF_BUILD_ID)

CPPFLAGS := -I. -I$(PSPDEV)/psp/include -I$(PSPSDK)/include \
	-D_PSP_FW_VERSION=660
CFLAGS := -Os -G0 -Wall -Wextra -Werror -ffunction-sections \
	-fdata-sections -fno-builtin -mabi=eabi
LDFLAGS := -L. -L$(PSPDEV)/psp/lib -L$(PSPSDK)/lib -Wl,-q \
	-T$(PSPSDK)/lib/linkfile.prx -nostartfiles -Wl,-zmax-page-size=128 \
	-mabi=eabi
LIBS := -lpspuser

.PHONY: all clean
all: $(MANIFEST)

$(BUILD_ID_HEADER): $(SOURCE_INPUTS)
	$(PYTHON) generate_build_id.py --header $@ --profile $(PROFILE) \
		$(SOURCE_INPUTS)

main.o: main.c $(BUILD_ID_HEADER)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

div_sequences.o: div_sequences.S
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
		--profile $(PROFILE) $(SOURCE_INPUTS)

clean:
	rm -f $(TARGET).prx $(TARGET).elf $(OBJS) exports.c \
		$(BUILD_ID_HEADER) $(MANIFEST)
