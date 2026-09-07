TARGET := psprecomp_memory_controller_snapshot
OBJS := main.o memory_controller_snapshot_reads.o exports.o
PYTHON ?= python3
PSP_CONFIG ?= psp-config
PSPDEV := $(shell $(PSP_CONFIG) --pspdev-path)
PSPSDK := $(shell $(PSP_CONFIG) --pspsdk-path)
CC := psp-gcc
FIXUP := psp-fixup-imports
PRXGEN := psp-prxgen
BUILD_EXPORTS := psp-build-exports
PROFILE := ../../../docs/hardware-results/PSP-1000-660ME-20260728.profile.json
RESEARCH := ../../../docs/SYSMEM_MEMORY_PROTECTION_RESEARCH.md
MEMORYOP := ../../../../refs/uofw/src/kd/sysmem/memoryop.c
SOURCES := main.c memory_controller_snapshot_reads.S exports.exp Makefile generate_build_id.py inspect_memory_controller_snapshot.py normalize_memory_controller_snapshot.py test_memory_controller_snapshot.py README.md ../llsc_local/inspect_llsc_probe.py ../metadata_handshake/inspect_metadata_handshake.py $(PROFILE) $(RESEARCH) $(MEMORYOP)
CPPFLAGS := -I. -I$(PSPDEV)/psp/include -I$(PSPSDK)/include -D_PSP_FW_VERSION=660
CFLAGS := -Os -G0 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -fno-builtin -mabi=eabi
LDFLAGS := -L. -L$(PSPDEV)/psp/lib -L$(PSPSDK)/lib -Wl,-q -T$(PSPSDK)/lib/linkfile.prx -nostartfiles -Wl,-zmax-page-size=128 -mabi=eabi
LIBS := -lpspkernel
.PHONY: all clean inspect test
all: $(TARGET).manifest.json
build_id.h: $(SOURCES)
	$(PYTHON) generate_build_id.py --header $@ --profile $(PROFILE) --research $(RESEARCH) --memoryop $(MEMORYOP) $(SOURCES)
main.o: main.c build_id.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
memory_controller_snapshot_reads.o: memory_controller_snapshot_reads.S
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
	$(PYTHON) generate_build_id.py --manifest $@ --prx $(TARGET).prx --profile $(PROFILE) --research $(RESEARCH) --memoryop $(MEMORYOP) $(SOURCES)
inspect: all
	$(PYTHON) inspect_memory_controller_snapshot.py --elf $(TARGET).elf --prx $(TARGET).prx --manifest $(TARGET).manifest.json --profile $(PROFILE) --research $(RESEARCH) --memoryop $(MEMORYOP) --output static-inspection.json $(SOURCES)
test:
	$(PYTHON) test_memory_controller_snapshot.py
clean:
	rm -f $(TARGET).prx $(TARGET).elf $(OBJS) exports.c build_id.h $(TARGET).manifest.json static-inspection.json
