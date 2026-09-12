TARGET := psprecomp_cp0_status_im2_transition
OBJS := main.o status_im2_sequence.o exports.o
PYTHON ?= python3
PSP_CONFIG ?= psp-config
PSPDEV := $(shell $(PSP_CONFIG) --pspdev-path)
PSPSDK := $(shell $(PSP_CONFIG) --pspsdk-path)
CC := psp-gcc
FIXUP := psp-fixup-imports
PRXGEN := psp-prxgen
BUILD_EXPORTS := psp-build-exports
PROFILE := ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json
SOURCES := main.c status_im2_sequence.S exports.exp Makefile generate_build_id.py normalize_cp0_status_im2_transition_probe.py test_cp0_status_im2_transition_probe.py README.md $(PROFILE)
CPPFLAGS := -I. -I$(PSPDEV)/psp/include -I$(PSPSDK)/include -D_PSP_FW_VERSION=660
CFLAGS := -Os -G0 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -fno-builtin -mabi=eabi
LDFLAGS := -L. -L$(PSPDEV)/psp/lib -L$(PSPSDK)/lib -Wl,-q -T$(PSPSDK)/lib/linkfile.prx -nostartfiles -Wl,-zmax-page-size=128 -mabi=eabi
LIBS := -lpspkernel
.PHONY: all clean test
all: $(TARGET).manifest.json
build_id.h: $(SOURCES)
	$(PYTHON) generate_build_id.py --header $@ --profile $(PROFILE) $(SOURCES)
main.o: main.c build_id.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
status_im2_sequence.o: status_im2_sequence.S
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
test:
	$(PYTHON) test_cp0_status_im2_transition_probe.py
clean:
	rm -f $(TARGET).prx $(TARGET).elf $(OBJS) exports.c build_id.h $(TARGET).manifest.json
