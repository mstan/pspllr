# Build this user-mode probe into a caller-selected directory outside this
# source package. See README.md for the non-C WSL build environment.

_makefile := $(abspath $(lastword $(MAKEFILE_LIST)))
SOURCE_DIR ?= $(patsubst %/,%,$(dir $(_makefile)))
BUILD_DIR ?=
ifeq ($(strip $(BUILD_DIR)),)
$(error Set BUILD_DIR to a fresh absolute output directory outside SOURCE_DIR)
endif
ifeq ($(filter /%,$(BUILD_DIR)),)
$(error BUILD_DIR must be an absolute path)
endif

SOURCE_DIR := $(shell realpath -e -- "$(SOURCE_DIR)")
BUILD_DIR := $(shell realpath -m -- "$(BUILD_DIR)")
ifeq ($(strip $(SOURCE_DIR)),)
$(error SOURCE_DIR must name an existing directory)
endif
ifeq ($(SOURCE_DIR),$(BUILD_DIR))
$(error BUILD_DIR must be outside SOURCE_DIR)
endif
ifneq ($(filter $(SOURCE_DIR)/%,$(BUILD_DIR)),)
$(error BUILD_DIR must be outside SOURCE_DIR)
endif

PSPDEV ?= /usr/local/pspdev
PSP_CONFIG := $(PSPDEV)/bin/psp-config
PSPSDK := $(shell "$(PSP_CONFIG)" --pspsdk-path 2>/dev/null)
CC := $(PSPDEV)/bin/psp-gcc
AS := $(PSPDEV)/bin/psp-gcc
BUILD_EXPORTS := $(PSPDEV)/bin/psp-build-exports
FIXUP_IMPORTS := $(PSPDEV)/bin/psp-fixup-imports
PRXGEN := $(PSPDEV)/bin/psp-prxgen

TARGET := callback_lifetime_probe
OBJS := $(BUILD_DIR)/callback_probe.o $(BUILD_DIR)/callback_entry.o $(BUILD_DIR)/exports.o
CPPFLAGS := -I$(PSPSDK)/include -D_PSP_FW_VERSION=660
CFLAGS := -Os -G0 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -fno-builtin -mabi=eabi
ASFLAGS := -G0 -Wall -Wextra -Werror -mabi=eabi
LDFLAGS := -L$(PSPDEV)/psp/lib -L$(PSPSDK)/lib -Wl,-q -T$(PSPSDK)/lib/linkfile.prx -nostartfiles -Wl,-zmax-page-size=128 -mabi=eabi
LIBS := -lpspuser

.PHONY: all check-tools
all: $(BUILD_DIR)/$(TARGET).prx

check-tools:
	@test -x "$(PSP_CONFIG)" || { echo "missing PSP tool: $(PSP_CONFIG)" >&2; exit 1; }
	@test -x "$(CC)" || { echo "missing PSP compiler: $(CC)" >&2; exit 1; }
	@test -x "$(BUILD_EXPORTS)" || { echo "missing PSP export generator: $(BUILD_EXPORTS)" >&2; exit 1; }
	@test -x "$(FIXUP_IMPORTS)" || { echo "missing PSP import fixer: $(FIXUP_IMPORTS)" >&2; exit 1; }
	@test -x "$(PRXGEN)" || { echo "missing PSP PRX generator: $(PRXGEN)" >&2; exit 1; }
	@test -f "$(PSPSDK)/lib/linkfile.prx" || { echo "missing PSPSDK PRX linker script" >&2; exit 1; }

$(BUILD_DIR):
	mkdir -p "$@"

$(BUILD_DIR)/exports.c: $(SOURCE_DIR)/exports.exp | $(BUILD_DIR) check-tools
	"$(BUILD_EXPORTS)" -b "$<" > "$@"

$(BUILD_DIR)/callback_probe.o: $(SOURCE_DIR)/callback_probe.c | $(BUILD_DIR) check-tools
	"$(CC)" $(CPPFLAGS) $(CFLAGS) -c -o "$@" "$<"

$(BUILD_DIR)/callback_entry.o: $(SOURCE_DIR)/callback_entry.S | $(BUILD_DIR) check-tools
	"$(AS)" $(CPPFLAGS) $(ASFLAGS) -c -o "$@" "$<"

$(BUILD_DIR)/exports.o: $(BUILD_DIR)/exports.c | check-tools
	"$(CC)" $(CPPFLAGS) $(CFLAGS) -c -o "$@" "$<"

$(BUILD_DIR)/$(TARGET).elf: $(OBJS) | check-tools
	"$(CC)" $(LDFLAGS) $(OBJS) $(LIBS) -o "$@"
	"$(FIXUP_IMPORTS)" "$@"

$(BUILD_DIR)/$(TARGET).prx: $(BUILD_DIR)/$(TARGET).elf | check-tools
	"$(PRXGEN)" "$<" "$@"
