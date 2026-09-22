TARGET := psprecomp_kirk_cmd17_destination
OBJS := main.o semaphore_imports.o exports.o
PYTHON ?= python3
HOST_CC ?= /usr/bin/cc
HOST_PATH ?= /usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
PSP_CONFIG ?= psp-config
PSPDEV := $(shell $(PSP_CONFIG) --pspdev-path)
PSPSDK := $(shell $(PSP_CONFIG) --pspsdk-path)
CC := psp-gcc
FIXUP := psp-fixup-imports
PRXGEN := psp-prxgen
BUILD_EXPORTS := psp-build-exports
PROFILE := ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json
MEMLMD := ../../../../refs/uofw/src/kd/memlmd/memlmd_02.c
KIRK_ROM := ../../../../refs/uofw/src/kirk/kirk-rom.c
VECTOR_TEST := ../../../tests/m0/kirk_ecdsa_test.cpp
SOURCES := main.c semaphore_imports.S exports.exp Makefile \
	generate_build_id.py inspect_kirk_cmd17_destination_probe.py \
	normalize_kirk_cmd17_destination_probe.py test_kirk_cmd17_destination_probe.py \
	test_kirk_cmd17_destination_lifecycle.c README.md $(PROFILE) $(MEMLMD) \
	$(KIRK_ROM) $(VECTOR_TEST)
CPPFLAGS := -I. -I$(PSPDEV)/psp/include -I$(PSPSDK)/include -D_PSP_FW_VERSION=660
CFLAGS := -Os -G0 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -fno-builtin -mabi=eabi
LDFLAGS := -L. -L$(PSPDEV)/psp/lib -L$(PSPSDK)/lib -Wl,-q -T$(PSPSDK)/lib/linkfile.prx -nostartfiles -Wl,-zmax-page-size=128 -mabi=eabi
LIBS := -lpspkernel

.PHONY: all clean inspect test

all: $(TARGET).manifest.json

build_id.h: $(SOURCES)
	$(PYTHON) generate_build_id.py --header $@ --profile $(PROFILE) --memlmd $(MEMLMD) --kirk-rom $(KIRK_ROM) $(SOURCES)

main.o: main.c build_id.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

semaphore_imports.o: semaphore_imports.S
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
	$(PYTHON) generate_build_id.py --manifest $@ --prx $(TARGET).prx --profile $(PROFILE) --memlmd $(MEMLMD) --kirk-rom $(KIRK_ROM) $(SOURCES)

inspect: all
	$(PYTHON) inspect_kirk_cmd17_destination_probe.py --elf $(TARGET).elf --prx $(TARGET).prx --manifest $(TARGET).manifest.json --profile $(PROFILE) --memlmd $(MEMLMD) --kirk-rom $(KIRK_ROM) --objdump $(PSPDEV)/bin/psp-objdump --output static-inspection.json $(SOURCES)

test: all
	$(PYTHON) test_kirk_cmd17_destination_probe.py
	env PATH=$(HOST_PATH) $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I. -DPSPRECOMP_K17_DEST_HOST_TEST=1 -o test_kirk_cmd17_destination_lifecycle test_kirk_cmd17_destination_lifecycle.c
	env PATH=$(HOST_PATH) ./test_kirk_cmd17_destination_lifecycle

clean:
	rm -f $(TARGET).prx $(TARGET).elf $(OBJS) exports.c build_id.h $(TARGET).manifest.json static-inspection.json test_kirk_cmd17_destination_lifecycle
	rm -rf __pycache__
