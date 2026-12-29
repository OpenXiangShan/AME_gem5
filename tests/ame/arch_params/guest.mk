# Reuse the examples' toolchain selection, startup, linker script and runtime.
CASE_BINARY := test_arch_params
CASE_DESCRIPTION := AME architectural parameters and exception boundaries
REQUIRED_MNEMONICS := fence.i
# The shared rules normally derive EXAMPLE_ROOT from the caller's directory.
override EXAMPLE_ROOT := $(abspath ../../../example)
include $(EXAMPLE_ROOT)/common/case_rules.mk

# m5ops are emitted as raw RISC-V instructions by the upstream source.
TARGET_CFLAGS += -I$(AMEGEM5_ROOT)/include
RUNTIME_SOURCES += $(AMEGEM5_ROOT)/util/m5/src/abi/riscv/m5op.S

.PHONY: guest
guest: $(TARGET_BINARY)

$(TARGET_BINARY): $(CASE_DIR)/arch_params.h \
    $(AMEGEM5_ROOT)/util/m5/src/abi/riscv/m5op.S \
    $(AMEGEM5_ROOT)/include/gem5/m5ops.h \
    $(AMEGEM5_ROOT)/include/gem5/asm/generic/m5ops.h
