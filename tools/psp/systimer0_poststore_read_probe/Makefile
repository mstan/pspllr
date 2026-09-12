TARGET := psprecomp_systimer0_poststore_read
OBJS := main.o systimer0_poststore_read_sequence.o exports.o
PYTHON ?= python3
PSP_CONFIG ?= psp-config
PSPDEV := $(shell $(PSP_CONFIG) --pspdev-path)
PSPSDK := $(shell $(PSP_CONFIG) --pspsdk-path)
CC := psp-gcc
FIXUP := psp-fixup-imports
PRXGEN := psp-prxgen
BUILD_EXPORTS := psp-build-exports
PROFILE := ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json
SOURCES := main.c systimer0_poststore_read_sequence.S exports.exp Makefile generate_build_id.py inspect_systimer0_poststore_read_probe.py normalize_systimer0_poststore_read_probe.py test_systimer0_poststore_read_probe.py README.md ../llsc_local/inspect_llsc_probe.py ../metadata_handshake/inspect_metadata_handshake.py $(PROFILE)
CPPFLAGS := -I. -I$(PSPDEV)/psp/include -I$(PSPSDK)/include -D_PSP_FW_VERSION=660
CFLAGS := -Os -G0 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -fno-builtin -mabi=eabi
LDFLAGS := -L. -L$(PSPDEV)/psp/lib -L$(PSPSDK)/lib -Wl,-q -T$(PSPSDK)/lib/linkfile.prx -nostartfiles -Wl,-zmax-page-size=128 -mabi=eabi
LIBS := -lpspkernel
.PHONY: all clean inspect test
all: $(TARGET).manifest.json
build_id.h: $(SOURCES)
	$(PYTHON) generate_build_id.py --header $@ --profile $(PROFILE) $(SOURCES)
main.o: main.c build_id.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
systimer0_poststore_read_sequence.o: systimer0_poststore_read_sequence.S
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
$(TARGET).manifest.json: $(TARGET).prx $(SOURCES)
	$(PYTHON) generate_build_id.py --manifest $@ --prx $(TARGET).prx --profile $(PROFILE) $(SOURCES)
inspect: all
	$(PYTHON) inspect_systimer0_poststore_read_probe.py --elf $(TARGET).elf --prx $(TARGET).prx --manifest $(TARGET).manifest.json --profile $(PROFILE) --output static-inspection.json $(SOURCES)
test:
	$(PYTHON) test_systimer0_poststore_read_probe.py
clean:
	rm -f $(TARGET).prx $(TARGET).elf $(OBJS) exports.c build_id.h $(TARGET).manifest.json static-inspection.json
