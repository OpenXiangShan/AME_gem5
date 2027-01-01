SHELL := /bin/bash
.SHELLFLAGS := -eu -o pipefail -c
.DELETE_ON_ERROR:

ROOT := $(abspath ../../..)
COMMON := $(ROOT)/example/common
BUILD_DIR ?= $(CURDIR)/build
CLANG_ROOT ?= $(ROOT)/toolchain/install
TARGET_CC ?= $(CLANG_ROOT)/bin/clang
TARGET_CC_FLAGS ?= --target=riscv64-unknown-elf -fuse-ld=lld
GEM5 ?= $(ROOT)/build/RISCV/gem5.opt

SUITES := scaling exp2
TESTS := $(addprefix test-,$(SUITES))
SOURCES := $(COMMON)/crt0.S $(COMMON)/runtime.c fp_test.c

.PHONY: all test-fp $(TESTS)
all: $(SUITES:%=$(BUILD_DIR)/%/guest.elf)

test-fp: $(TESTS)

$(TESTS): test-%: $(BUILD_DIR)/%/guest.elf
	timeout 60s "$(GEM5)" -d "$(<D)/m5out" \
		"$(ROOT)/example/ame_config.py" --cpu minor --mem-size 128MiB \
		--cmd '"$(abspath $<)"' 2>&1 | tee "$(<D)/run.log"

$(BUILD_DIR)/%/guest.elf: %.c fp_test.h $(SOURCES) $(COMMON)/link.ld $(wildcard $(COMMON)/include/*.h) Makefile
	@mkdir -p "$(@D)"
	"$(TARGET_CC)" $(TARGET_CC_FLAGS) -march=rv64gc -mabi=lp64d \
		-O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin -mcmodel=medany \
		-ffunction-sections -fdata-sections -I"$(COMMON)/include" $(SOURCES) "$<" \
		-nostdlib -static -Wl,-T,"$(COMMON)/link.ld" -Wl,--gc-sections -o "$@"
