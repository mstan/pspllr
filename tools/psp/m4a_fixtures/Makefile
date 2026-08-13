PSP_CONFIG ?= psp-config
PSPDEV := $(shell $(PSP_CONFIG) --pspdev-path)
PSPSDK := $(shell $(PSP_CONFIG) --pspsdk-path)
CC := psp-gcc
PRXGEN := psp-prxgen
BUILD_EXPORTS := psp-build-exports
PYTHON ?= python3

OUT := out
COMMON_CPPFLAGS := -I$(PSPDEV)/psp/include -I$(PSPSDK)/include -D_PSP_FW_VERSION=660
COMMON_CFLAGS := -Os -G0 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -fno-builtin
COMMON_LDFLAGS := -L$(PSPDEV)/psp/lib -L$(PSPSDK)/lib -Wl,-q -T$(PSPSDK)/lib/linkfile.prx -nostartfiles -nostdlib -Wl,-zmax-page-size=128
NO_IMPORT_LIBS := -lpspmodinfo

FIXTURES := lifecycle framebuffer_blit
ELFS := $(addprefix $(OUT)/,$(addsuffix .elf,$(FIXTURES)))
PRXS := $(addprefix $(OUT)/,$(addsuffix .prx,$(FIXTURES)))
MANIFEST := $(OUT)/fixtures.manifest.json

.PHONY: all clean verify
all: $(PRXS)

$(OUT):
	mkdir -p $@

$(OUT)/exports.o: exports.exp | $(OUT)
	$(BUILD_EXPORTS) -b $< > $(OUT)/exports.c
	$(CC) $(COMMON_CPPFLAGS) $(COMMON_CFLAGS) -c -o $@ $(OUT)/exports.c

$(OUT)/%.o: %.c | $(OUT)
	$(CC) $(COMMON_CPPFLAGS) $(COMMON_CFLAGS) -c -o $@ $<

$(OUT)/%.elf: $(OUT)/%.o $(OUT)/exports.o
	$(CC) $(COMMON_LDFLAGS) $^ $(NO_IMPORT_LIBS) -o $@

$(OUT)/%.prx: $(OUT)/%.elf
	$(PRXGEN) $< $@

$(MANIFEST): $(ELFS) $(PRXS) verify_fixtures.py toolchain.lock.json
	$(PYTHON) verify_fixtures.py --fixture-dir . --artifact-dir $(OUT) \
		--toolchain-lock toolchain.lock.json --write-manifest $@

verify: $(MANIFEST)
	$(PYTHON) verify_fixtures.py --fixture-dir . --artifact-dir $(OUT) \
		--toolchain-lock toolchain.lock.json --manifest $(MANIFEST)

clean:
	rm -rf $(OUT)
