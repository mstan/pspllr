TARGET := psprecomp_kirk_async_irq
OBJS := main.o kirk_async_irq_sequences.o exports.o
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
SOURCES := main.c kirk_async_irq_layout.h kirk_async_irq_sequences.S exports.exp Makefile \
	generate_build_id.py inspect_kirk_async_irq_probe.py normalize_kirk_async_irq_probe.py \
	test_kirk_async_irq_probe.py test_kirk_async_irq_lifecycle.c README.md \
	../llsc_local/inspect_llsc_probe.py ../llsc_local/generate_build_id.py \
	../metadata_handshake/inspect_metadata_handshake.py \
	$(PROFILE)
CPPFLAGS := -I. -I$(PSPDEV)/psp/include -I$(PSPSDK)/include -D_PSP_FW_VERSION=660
CFLAGS := -Os -G0 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -fno-builtin -mabi=eabi
LDFLAGS := -L. -L$(PSPDEV)/psp/lib -L$(PSPSDK)/lib -Wl,-q -T$(PSPSDK)/lib/linkfile.prx -nostartfiles -Wl,-zmax-page-size=128 -mabi=eabi
LIBS := -lpspkernel

.PHONY: all clean inspect test

all: $(TARGET).manifest.json

build_id.h: $(SOURCES)
	$(PYTHON) generate_build_id.py --header $@ --profile $(PROFILE) $(SOURCES)

main.o: main.c build_id.h kirk_async_irq_layout.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

kirk_async_irq_sequences.o: kirk_async_irq_sequences.S kirk_async_irq_layout.h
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
	$(PYTHON) generate_build_id.py --manifest $@ --prx $(TARGET).prx --elf $(TARGET).elf --profile $(PROFILE) $(SOURCES)

inspect: all
	$(PYTHON) inspect_kirk_async_irq_probe.py --elf $(TARGET).elf --prx $(TARGET).prx --manifest $(TARGET).manifest.json --profile $(PROFILE) --output static-inspection.json $(SOURCES)

test: all
	$(PYTHON) test_kirk_async_irq_probe.py
	env PATH=$(HOST_PATH) $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I. -DPSPRECOMP_KIRK_ASYNC_IRQ_HOST_TEST=1 -o test_kirk_async_irq_lifecycle test_kirk_async_irq_lifecycle.c
	env PATH=$(HOST_PATH) ./test_kirk_async_irq_lifecycle

clean:
	rm -f $(TARGET).prx $(TARGET).elf $(OBJS) exports.c build_id.h $(TARGET).manifest.json static-inspection.json test_kirk_async_irq_lifecycle
	rm -rf __pycache__
