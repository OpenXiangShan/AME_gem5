# Ztt floating-point ISA tests

Run these commands from the repository root after building
`build/RISCV/gem5.opt` and the AME toolchain with `scripts/build_toolchain.sh`.

```sh
make -C tests/test-progs/ztt test-fp
make -C tests/test-progs/ztt test-scaling
make -C tests/test-progs/ztt test-exp2
```

The first target runs both suites. Use `make -k` to run both even if one
fails. Each suite has its own guest ELF, 60-second timeout, `run.log` and
`m5out/` under `build/{scaling,exp2}/` in this directory. Override `BUILD_DIR`,
`GEM5` or `CLANG_ROOT` to use other locations. For a GNU cross compiler, use
`TARGET_CC=riscv64-linux-gnu-gcc TARGET_CC_FLAGS=-no-pie`.

The guests use the bare-metal startup code in `example/common` and run on
MinorCPU with RV64, N=4 and UDS=32. Instruction words allow an RV64GC
assembler to build the tests. Each suite defines its own cases and expected
bits. The shared code in `fp_test.c` acquires and releases AME, moves packed
register data, and checks descriptors, all lanes, and exception state.

- `scaling.c` covers the six scalar and matrix scaling forms, signed and
  unsigned exponents, special values, rounding, and accumulation.
- `exp2.c` covers six source and destination formats, rounding modes,
  range exceptions, and a separate source/destination overlap case.

Ordinary cases use disjoint register groups starting at m0 for the source,
m4 for the destination and m8 for matrix exponents. Each group can hold up
to four physical registers. Place meaningful data in later registers when
adding mixed-width tests. The overlap case checks that m2 is read as part
of the source before its contents are replaced.
