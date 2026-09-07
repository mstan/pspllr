TARGET := psprecomp_kirk_memory_protection
OBJS := main.o semaphore_imports.o exports.o
PYTHON ?= python3
PSP_CONFIG ?= psp-config
PSPDEV := $(shell $(PSP_CONFIG) --pspdev-path)
PSPSDK := $(shell $(PSP_CONFIG) --pspsdk-path)
CC := psp-gcc
FIXUP := psp-fixup-imports
PRXGEN := psp-prxgen
BUILD_EXPORTS := psp-build-exports
PROFILE := ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json
MEMORYOP := ../../../../refs/uofw/src/kd/sysmem/memoryop.c
MEMLMD := ../../../../refs/uofw/src/kd/memlmd/memlmd.c
KIRK_ROM := ../../../../refs/uofw/src/kirk/kirk-rom.c
SOURCES := main.c semaphore_imports.S exports.exp Makefile generate_build_id.py inspect_kirk_memory_protection_probe.py normalize_kirk_memory_protection_probe.py test_kirk_memory_protection_probe.py README.md ../llsc_local/inspect_llsc_probe.py ../llsc_local/generate_build_id.py ../metadata_handshake/inspect_metadata_handshake.py $(PROFILE) $(MEMORYOP) $(MEMLMD) $(KIRK_ROM)
CPPFLAGS := -I. -I$(PSPDEV)/psp/include -I$(PSPSDK)/include -D_PSP_FW_VERSION=660
CFLAGS := -Os -G0 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -fno-builtin -mabi=eabi
LDFLAGS := -L. -L$(PSPDEV)/psp/lib -L$(PSPSDK)/lib -Wl,-q -T$(PSPSDK)/lib/linkfile.prx -nostartfiles -Wl,-zmax-page-size=128 -mabi=eabi
LIBS := -lpspkernel
.PHONY: all clean inspect test
all: $(TARGET).manifest.json
build_id.h: $(SOURCES)
	$(PYTHON) generate_build_id.py --header $@ --profile $(PROFILE) --memoryop $(MEMORYOP) --memlmd $(MEMLMD) --kirk-rom $(KIRK_ROM) $(SOURCES)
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
	$(PYTHON) generate_build_id.py --manifest $@ --prx $(TARGET).prx --profile $(PROFILE) --memoryop $(MEMORYOP) --memlmd $(MEMLMD) --kirk-rom $(KIRK_ROM) $(SOURCES)
inspect: all
	$(PYTHON) inspect_kirk_memory_protection_probe.py --elf $(TARGET).elf --prx $(TARGET).prx --manifest $(TARGET).manifest.json --profile $(PROFILE) --memoryop $(MEMORYOP) --memlmd $(MEMLMD) --kirk-rom $(KIRK_ROM) --output static-inspection.json $(SOURCES)
test:
	$(PYTHON) test_kirk_memory_protection_probe.py
clean:
	rm -f $(TARGET).prx $(TARGET).elf $(OBJS) exports.c build_id.h $(TARGET).manifest.json static-inspection.json
