TARGET := psprecomp_systimer_pending_ack
OBJS := main.o pending_ack_sequence.o exports.o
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
SOURCES := main.c pending_ack_sequence.S exports.exp systimer_660.nidmap Makefile generate_build_id.py inspect_systimer_pending_ack_probe.py normalize_systimer_pending_ack_probe.py test_systimer_pending_ack_probe.py test_systimer_pending_ack_lifecycle.c README.md ../metadata_handshake/inspect_metadata_handshake.py ../llsc_local/inspect_llsc_probe.py $(PROFILE)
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
pending_ack_sequence.o: pending_ack_sequence.S
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
exports.c: exports.exp
	$(BUILD_EXPORTS) -b $< > $@
exports.o: exports.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<
$(TARGET).elf: $(OBJS)
	$(CC) $(LDFLAGS) $^ $(LIBS) -o $@
	$(FIXUP) -m systimer_660.nidmap $@
$(TARGET).prx: $(TARGET).elf
	$(PRXGEN) $< $@
$(TARGET).manifest.json: $(TARGET).prx $(SOURCES)
	$(PYTHON) generate_build_id.py --manifest $@ --prx $(TARGET).prx --profile $(PROFILE) $(SOURCES)
inspect: all
	$(PYTHON) inspect_systimer_pending_ack_probe.py --elf $(TARGET).elf --prx $(TARGET).prx --manifest $(TARGET).manifest.json --profile $(PROFILE) --output static-inspection.json $(SOURCES)
test: build_id.h
	$(PYTHON) test_systimer_pending_ack_probe.py
	env PATH=$(HOST_PATH) $(HOST_CC) -std=c11 -Wall -Wextra -Werror -I. -DPSPRECOMP_SYSTIMER_PENDING_ACK_HOST_TEST=1 -o test_systimer_pending_ack_lifecycle test_systimer_pending_ack_lifecycle.c
	env PATH=$(HOST_PATH) ./test_systimer_pending_ack_lifecycle
clean:
	rm -f $(TARGET).prx $(TARGET).elf $(OBJS) exports.c build_id.h $(TARGET).manifest.json static-inspection.json