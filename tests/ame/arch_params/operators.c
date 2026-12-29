/* Copyright (c) 2026 BOSC & ICT, CAS. SPDX-License-Identifier: BSD-3-Clause */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <gem5/m5ops.h>

#include "arch_params.h"

#if !defined(__riscv)
#error This is a bare-metal ISA test, not a host implementation of the model.
#endif

/* The only executable words in this buffer are a tested 32-bit instruction
 * and ret. fence.i makes each replacement visible to instruction fetch. This
 * permits all encoded selectors, including those rejected by the assembler.
 * No expected result is obtained from the simulator's configuration CSRs. */
static uint32_t instruction[2] __attribute__((aligned(64)));
static volatile uint64_t traps, cause;
static volatile uintptr_t actual_trap_pc;
static uintptr_t expected_trap_pc;
static unsigned failures, assertions;
static int silent;
static FILE *report;
static const struct arch_config *cfg;
static uint8_t input[512] __attribute__((aligned(256)));
static uint8_t output[768] __attribute__((aligned(256)));
static uint8_t expected[512] __attribute__((aligned(256)));

__attribute__((interrupt("machine"), aligned(4))) static void
trap_handler(void)
{
    uintptr_t pc;
    __asm__ volatile("csrr %0, mcause" : "=r"(cause));
    ++traps;
    __asm__ volatile("csrr %0, mepc" : "=r"(pc));
    actual_trap_pc = pc;
    pc += 4;
    __asm__ volatile("csrw mepc, %0" : : "r"(pc));
}

static uint32_t
r3(unsigned funct, unsigned rd, unsigned rs1, unsigned rs2)
{
    return (funct << 25) | (rs2 << 20) | (rs1 << 15) | (rd << 7) | 0x2b;
}

static uint32_t
r2(unsigned sub, unsigned rd, unsigned rs1)
{
    return r3(0x51, rd, rs1, sub);
}

__attribute__((noinline)) static uint64_t
execute(uint32_t word, uint64_t first, uint64_t second)
{
    instruction[0] = word;
    instruction[1] = 0x00008067; /* ret */
    __asm__ volatile("fence.i" : : : "memory");
    uint64_t (*operation)(uint64_t, uint64_t) =
        (uint64_t(*)(uint64_t, uint64_t))(uintptr_t)instruction;
    return operation(first, second);
}

static void
check(const char *name, int condition)
{
    ++assertions;
    if (!condition) {
        ++failures;
        if (!silent) {
            fprintf(stderr, "FAIL %s traps=%llu cause=%llu\n", name,
                    (unsigned long long)traps, (unsigned long long)cause);
        }
    }
}

static void
finish(const char *name, unsigned before)
{
    fprintf(report, "CASE %s %s assertions=%u\n", name,
            before == failures ? "PASS" : "FAIL", assertions);
}

static unsigned
physical_bytes(void)
{
    return cfg->nlen * cfg->nlen * cfg->uds / 8;
}

static uint64_t
status(void)
{
    uint64_t value;
    __asm__ volatile("csrr %0, amestatus" : "=r"(value));
    return value;
}

static void
begin_instruction(void)
{
    __asm__ volatile("csrw amestatus, zero\n\t"
                     "csrw amefflags, %0\n\tcsrw amexsat, %1"
                     :
                     : "r"(UINT64_C(5)), "r"(UINT64_C(1))
                     : "memory");
    traps = 0;
    cause = 0;
    /* Inline CSR tests override the address of the dynamic instruction. */
    expected_trap_pc = (uintptr_t)&instruction[0];
    actual_trap_pc = 0;
}

static void
check_trap_pc(const char *name)
{
    const uintptr_t pc = actual_trap_pc;
    check("mepc", pc == expected_trap_pc);
    if (pc != expected_trap_pc && !silent) {
        fprintf(stderr, "FAIL %s mepc expected=0x%llx actual=0x%llx\n", name,
                (unsigned long long)expected_trap_pc, (unsigned long long)pc);
    }
}

static void
result(const char *name, unsigned illegal, unsigned unsupported)
{
    uint64_t flags, sat;
    __asm__ volatile("csrr %0, amefflags\n\tcsrr %1, amexsat"
                     : "=r"(flags), "=r"(sat));
    check(name, traps == illegal && (!illegal || cause == 2) &&
                    status() == unsupported && flags == 5 && sat == 1);
    if (illegal) {
        check_trap_pc(name);
    }
}

static void
acc_result(const char *name, unsigned selector, unsigned illegal,
           unsigned unsupported)
{
    const unsigned before = failures;
    result(name, illegal, unsupported);
    fprintf(report, "SUBCASE acc-decode selector=%u op=%s expected=%s %s\n",
            selector, name,
            illegal       ? "Illegal"
            : unsupported ? "UN"
                          : "success",
            failures == before ? "PASS" : "FAIL");
}

static uint64_t
dtype(unsigned width)
{
    return UINT64_C(0x40000000) | width;
}

static void
set_m(unsigned index, unsigned width)
{
    execute(r2(3, index, 10), dtype(width), 0);
}

static void
set_a(unsigned index, unsigned width)
{
    execute(r2(1, index, 10), dtype(width), 0);
}

static void
whole_load(unsigned index, const void *data)
{
    execute(r2(0x16, index, 10), (uintptr_t)data, 0);
}

static void
whole_store(unsigned index, void *data)
{
    execute(r2(0x19, index, 10), (uintptr_t)data, 0);
}

static void
load(unsigned index, const void *data)
{
    execute(r2(0x18, index, 10), (uintptr_t)data, 0);
}

static void
store(unsigned index, void *data)
{
    execute(r2(0x1b, index, 10), (uintptr_t)data, 0);
}

static void
put_bits(uint8_t *data, unsigned offset, unsigned width, uint64_t value)
{
    for (unsigned bit = 0; bit < width; ++bit) {
        const unsigned position = offset + bit;
        const uint8_t mask = (uint8_t)(1U << (position & 7));
        if (bit < 64 && ((value >> bit) & 1)) {
            data[position / 8] |= mask;
        } else {
            data[position / 8] &= (uint8_t)~mask;
        }
    }
}

static uint64_t
get_bits(const uint8_t *data, unsigned offset, unsigned width)
{
    uint64_t value = 0;
    for (unsigned bit = 0; bit < width && bit < 64; ++bit) {
        value |=
            (uint64_t)((data[(offset + bit) / 8] >> ((offset + bit) & 7)) & 1)
            << bit;
    }
    return value;
}

static void
csr_test(void)
{
    const unsigned before = failures;
    uint64_t nlen, uds;
    __asm__ volatile("csrr %0, amenlen\n\tcsrr %1, ameudsz"
                     : "=r"(nlen), "=r"(uds));
    check("CSR values", nlen == cfg->nlen && uds == cfg->uds);
    begin_instruction();
    __asm__ volatile("lla %0, 1f\n\t1: csrw amenlen, zero"
                     : "=r"(expected_trap_pc));
    result("AMENLEN read-only", 1, 0);
    begin_instruction();
    __asm__ volatile("lla %0, 1f\n\t1: csrw ameudsz, zero"
                     : "=r"(expected_trap_pc));
    result("AMEUDSZ read-only", 1, 0);
    __asm__ volatile("csrr %0, amenlen\n\tcsrr %1, ameudsz"
                     : "=r"(nlen), "=r"(uds));
    check("CSR unchanged", nlen == cfg->nlen && uds == cfg->uds);
    finish("csr", before);
}

static void
priority_test(void)
{
    const unsigned before = failures;
    /* Md6 is deliberately uninitialized. An unsupported type must be
     * reported before attempting the unmapped explicit memory access. */
    whole_store(6, expected);
    begin_instruction();
    execute(r2(0x18, 6, 10), 1, 0);
    result("unsupported type before memory", 0, 1);
    whole_store(6, output + 256);
    check("unsupported typed load destination unchanged",
          !memcmp(expected, output + 256, physical_bytes()));
    if (cfg->m_regs == 16) {
        begin_instruction();
        execute(r2(0x18, 16, 10), 1, 0);
        result("encoded index before type/address", 1, 0);
    }
    finish("priority", before);
}

static void
whole_test(void)
{
    const unsigned before = failures, size = physical_bytes();
    const unsigned alignment = (cfg->uds + 7) / 8;
    const unsigned top = cfg->m_regs - 1;
    /* An address with exactly the required alignment must be accepted,
     * including an odd address for a sub-byte datatype-independent load. */
    for (unsigned i = 0; i < size; ++i) {
        expected[i] = (uint8_t)(i * 37 + 19);
    }
    memcpy(input + alignment, expected, size);
    memset(output, 0xa5, sizeof(output));
    begin_instruction();
    whole_load(top, input + alignment);
    whole_store(top, output + alignment);
    result("whole highest M", 0, 0);
    check("whole image", !memcmp(expected, output + alignment, size));
    for (unsigned i = 0; i < alignment; ++i) {
        check("whole prefix sentinel", output[i] == 0xa5);
    }
    for (unsigned i = alignment + size; i < sizeof(output); ++i) {
        check("whole suffix sentinel", output[i] == 0xa5);
    }
    /* Alignment is ceil(UDS/8), even when the datatype is uninitialized. */
    if (alignment > 1) {
        memset(input, 0x6c, sizeof(input));
        begin_instruction();
        whole_load(top, input + 1);
        check("whole load alignment", traps == 1 && cause == 4);
        check_trap_pc("whole load alignment");
        memset(output, 0xa5, sizeof(output));
        begin_instruction();
        whole_store(top, output + alignment);
        result("whole load fault readback", 0, 0);
        check("whole misaligned load unchanged M",
              !memcmp(expected, output + alignment, size));

        memset(output, 0xa5, sizeof(output));
        begin_instruction();
        whole_store(top, output + 1);
        check("whole store alignment", traps == 1 && cause == 6);
        check_trap_pc("whole store alignment");
        for (unsigned i = 0; i < sizeof(output); ++i) {
            check("whole misaligned store unchanged memory",
                  output[i] == 0xa5);
        }
    }
    finish("whole", before);
}

static void
fixed_test(void)
{
    const unsigned before = failures, size = physical_bytes();
    for (unsigned width = 8, op = 0; width <= 64; width *= 2, ++op) {
        const unsigned row_bits = cfg->nlen * cfg->uds;
        const unsigned legal = row_bits >= width;
        const unsigned elements = size * 8 / width;
        const unsigned positions[] = {0,
                                      row_bits / width ? row_bits / width - 1
                                                       : 0,
                                      row_bits / width,
                                      128 / width,
                                      elements ? elements - 1 : 0,
                                      elements + (elements > 1 ? 1 : 0)};
        for (unsigned i = 0; i < size; ++i) {
            input[i] = (uint8_t)(i * 29 + 7);
        }
        whole_load(0, input);
        for (unsigned p = 0; p < sizeof(positions) / sizeof(positions[0]);
             ++p) {
            begin_instruction();
            const uint64_t value = execute(r3(0x5d + op, 10, 0, 11),
                                           UINT64_C(0x1357), positions[p]);
            result("fixed read trap/flags", !legal, 0);
            if (legal) {
                const uint64_t wanted =
                    get_bits(input, (positions[p] % elements) * width, width);
                check("whole load to fixed read", value == wanted);
            } else {
                check("fixed illegal scalar unchanged", value == 0x1357);
            }
        }
        memcpy(expected, input, size);
        for (unsigned p = 0; p < sizeof(positions) / sizeof(positions[0]);
             ++p) {
            const uint64_t value = UINT64_C(0x8fa713f2c8d456ab) + p;
            begin_instruction();
            execute(r3(0x59 + op, 0, 10, 11), value, positions[p]);
            result("fixed write trap/flags", !legal, 0);
            if (legal) {
                put_bits(expected, (positions[p] % elements) * width, width,
                         value);
            }
        }
        memset(output, 0xa5, sizeof(output));
        whole_store(0, output + 256);
        check("fixed write to whole image",
              !memcmp(expected, output + 256, size));
        check("fixed store sentinels",
              output[255] == 0xa5 && output[256 + size] == 0xa5);
    }
    finish("fixed", before);
}

static void
register_test(void)
{
    const unsigned before = failures;
    const unsigned top = cfg->m_regs - 1;
    begin_instruction();
    execute(r2(2, 10, top), 0x1357, 0);
    result("highest Md readable", 0, 0);
    if (cfg->m_regs == 16) {
        const uint32_t bad[] = {
            r2(3, 16, 10),    r2(2, 10, 16),        r2(0x16, 16, 10),
            r2(0x19, 16, 10), r3(0x59, 16, 10, 11), r3(0x5d, 10, 16, 11),
            r3(2, 16, 0, 0),  r3(2, 0, 16, 0),      r3(2, 0, 0, 16)};
        whole_load(0, input);
        for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
            memset(output, 0xa5, sizeof(output));
            begin_instruction();
            execute(bad[i], (uintptr_t)(output + 256), 0);
            result("unimplemented M/Md", 1, 0);
            for (unsigned j = 0; j < sizeof(output); ++j) {
                check("invalid M memory unchanged", output[j] == 0xa5);
            }
            whole_store(0, output + 256);
            check("invalid M target unchanged",
                  !memcmp(input, output + 256, physical_bytes()));
        }
    }
    finish("registers", before);
}

/* Use an independent scratch M for the move readback. Poison both scratch
 * and host output so a no-op move/store cannot return a previous result. */
static void
write_acc_image(unsigned base, unsigned scratch, const uint8_t *image)
{
    begin_instruction();
    load(scratch, image);
    execute(r2(0x1d, base, scratch), 0, 0);
    result("seed ACC image", 0, 0);
}

static void
check_acc_image(const char *name, unsigned base, unsigned scratch,
                const uint8_t *image, unsigned bytes)
{
    memset(input, 0x5a, bytes);
    memset(output, 0xa5, sizeof(output));
    begin_instruction();
    load(scratch, input);
    execute(r2(0x1c, scratch, base), 0, 0);
    store(scratch, output + 256);
    result("ACC image readback", 0, 0);
    check(name, !memcmp(image, output + 256, bytes));
    check("ACC readback sentinels",
          output[255] == 0xa5 && output[256 + bytes] == 0xa5);
}

/* Every branch whose static ACC decode range is expanded is exercised.
 * Check both its status and the actual data, including independent Ad and
 * accumulator contents. On H1/H2 the highest accumulator can only be read
 * as part of a complete packed move; its square is the last in that image.
 */
static void
acc_decode_test(void)
{
    const unsigned before = failures;
    const unsigned n = cfg->nlen;
    const unsigned bits = cfg->uds < 4 ? 4 : cfg->uds > 128 ? 128 : cfg->uds;
    const unsigned group = bits > cfg->uds ? bits / cfg->uds : 1;
    const unsigned pack = cfg->uds > bits ? cfg->uds / bits : 1;
    const unsigned bytes = (n * n * pack * bits + 7) / 8;
    const unsigned top = cfg->acc_regs - 1;
    /* All manifest configurations permit data readback at this width.
     * Other legal configurations may have too few ACCs for any such move;
     * in that case still check the instruction statuses. */
    const int readable = pack <= cfg->acc_regs;
    const unsigned base = readable ? top + 1 - pack : top;
    const unsigned scratch = 2 * group;
    const unsigned other_bits = bits == 8 ? 16 : 8;
    uint8_t lhs[256] = {0}, rhs[256] = {0};
    uint8_t seed[256] = {0}, wanted[256] = {0}, other[256] = {0};
    for (unsigned sq = 0; sq < pack; ++sq) {
        for (unsigned row = 0; row < n; ++row) {
            for (unsigned col = 0; col < n; ++col) {
                const unsigned offset = ((sq * n + row) * n + col) * bits;
                put_bits(lhs, offset, bits, 1 + (row + 2 * col + sq) % 3);
                put_bits(rhs, offset, bits, 1 + (2 * row + col + sq + 1) % 3);
                put_bits(seed, offset, bits, 1 + sq + (row + col) % 3);
                put_bits(other, offset, bits, 7);
            }
        }
    }
    begin_instruction();
    set_m(0, bits);
    set_m(group, bits);
    set_m(scratch, bits);
    load(0, lhs);
    load(group, rhs);
    if (top) {
        set_a(0, other_bits);
    }
    result("ACC decode source setup", 0, 0);
    const unsigned selectors[] = {top, cfg->acc_regs, 31};
    const unsigned mul_ops[] = {0x4a, 0x4b, 0x4d, 0x4e, 0x4f, 0x50};
    const char *mul_names[] = {"mmulacc.2d",   "mmulaccneg.2d",
                               "mmulatacc.2d", "mmulataccneg.2d",
                               "mmulbtacc.2d", "mmulbtaccneg.2d"};
    for (unsigned s = 0; s < 3; ++s) {
        const unsigned acc = selectors[s], illegal = s != 0;
        begin_instruction();
        execute(r2(1, acc, 10), dtype(illegal ? other_bits : bits), 0);
        acc_result("asettyp", acc, illegal, 0);
        begin_instruction();
        const uint64_t value = execute(r2(0, 10, acc), 0x1357, 0);
        acc_result("agettyp", acc, illegal, 0);
        check("Ad result",
              value == (illegal ? UINT64_C(0x1357) : dtype(bits)));
        if (!illegal) {
            if (top) {
                check("distinct Ad0 unaffected",
                      execute(r2(0, 10, 0), 0, 0) == dtype(other_bits));
                set_a(0, bits);
            }
            for (unsigned i = base; i < top; ++i) {
                set_a(i, bits);
            }
            if (readable) {
                if (base != 0) {
                    write_acc_image(0, scratch, other);
                }
                write_acc_image(base, scratch, seed);
                check_acc_image("highest ACC seed mapping", base, scratch,
                                seed, bytes);
            }
        }
        for (unsigned op = 0; op < 6; ++op) {
            if (!illegal && readable) {
                /* Each op starts from a nonzero tile, independently of the
                 * preceding variant's result. */
                write_acc_image(base, scratch, seed);
                memcpy(wanted, seed, bytes);
                for (unsigned row = 0; row < n; ++row) {
                    for (unsigned col = 0; col < n; ++col) {
                        const unsigned offset =
                            (((pack - 1) * n + row) * n + col) * bits;
                        int sum = (int)get_bits(seed, offset, bits);
                        for (unsigned sq = 0; sq < pack; ++sq) {
                            for (unsigned k = 0; k < n; ++k) {
                                const unsigned l =
                                    op == 2 || op == 3
                                        ? (sq * n + k) * n + row
                                        : (sq * n + row) * n + k;
                                const unsigned r =
                                    op == 4 || op == 5
                                        ? (sq * n + col) * n + k
                                        : (sq * n + k) * n + col;
                                const int product =
                                    (int)get_bits(lhs, l * bits, bits) *
                                    (int)get_bits(rhs, r * bits, bits);
                                sum += op & 1 ? -product : product;
                            }
                        }
                        put_bits(wanted, offset, bits, (uint64_t)sum);
                        if (bits == 128 && sum < 0) {
                            put_bits(wanted, offset + 64, 64, UINT64_MAX);
                        }
                    }
                }
            }
            begin_instruction();
            execute(r3(mul_ops[op], acc, 0, group), 0, 0);
            acc_result(mul_names[op], acc, illegal, 0);
            if (readable) {
                check_acc_image("ACC arithmetic/fault data", base, scratch,
                                wanted, bytes);
            }
        }
        begin_instruction();
        execute(r3(0x53, acc, 0, 0), 0, 0);
        acc_result("mzero.2d.acc", acc, illegal, 0);
        if (!illegal && readable) {
            for (unsigned i = 0; i < n * n; ++i) {
                put_bits(wanted, ((pack - 1) * n * n + i) * bits, bits, 0);
            }
        }
        if (readable) {
            check_acc_image("ACC zero/fault data", base, scratch, wanted,
                            bytes);
        }
        load(scratch, seed);
        begin_instruction();
        execute(r2(0x1d, acc, scratch), 0, 0);
        acc_result("mmov.a.m", acc,
                   illegal || (!illegal && pack > 1 && pack <= cfg->acc_regs),
                   !illegal && pack > cfg->acc_regs);
        if (!illegal && pack == 1) {
            memcpy(wanted, seed, bytes);
        }
        if (readable) {
            check_acc_image("ACC move/fault data", base, scratch, wanted,
                            bytes);
        }

        memset(input, 0x5a, bytes);
        memset(output, 0xa5, sizeof(output));
        load(scratch, input);
        begin_instruction();
        execute(r2(0x1c, scratch, acc), 0, 0);
        acc_result("mmov.m.a", acc,
                   illegal || (!illegal && pack > 1 && pack <= cfg->acc_regs),
                   !illegal && pack > cfg->acc_regs);
        store(scratch, output + 256);
        check("M move/fault data",
              !memcmp(!illegal && pack == 1 ? wanted : input, output + 256,
                      bytes));
        if (readable && base != 0) {
            check_acc_image("ACC0 unchanged by highest/invalid selectors", 0,
                            scratch, other, bytes);
        }
        check("highest Ad unchanged",
              execute(r2(0, 10, top), 0, 0) == dtype(bits));
        if (top) {
            check("Ad0 unchanged", execute(r2(0, 10, 0), 0, 0) == dtype(bits));
        }
    }
    finish("acc-decode", before);
}

static void
typed_test(void)
{
    const unsigned before = failures;
    const unsigned bits = cfg->uds < 8 || cfg->uds == 2048 ? 4 : 8;
    const unsigned group = bits > cfg->uds ? bits / cfg->uds : 1;
    const unsigned pack = cfg->uds > bits ? cfg->uds / bits : 1;
    const unsigned elements = cfg->nlen * cfg->nlen * pack;
    const unsigned bytes = (elements * bits + 7) / 8;
    memset(input, 0, sizeof(input));
    for (unsigned i = 0; i < elements; ++i) {
        put_bits(input, i * bits, bits, (i + 1) & ((1U << bits) - 1));
    }
    begin_instruction();
    set_m(0, bits);
    set_m(group, bits);
    set_m(2 * group, bits);
    load(0, input);
    load(group, input);
    execute(r3(2, 2 * group, 0, group), 0, 0);
    memset(output, 0xa5, sizeof(output));
    store(2 * group, output + 256);
    result("typed transfer and elementwise", 0, 0);
    memset(expected, 0, sizeof(expected));
    for (unsigned i = 0; i < elements; ++i) {
        put_bits(expected, i * bits, bits,
                 2 * get_bits(input, i * bits, bits));
    }
    check("all packed/grouped elements",
          !memcmp(expected, output + 256, bytes));
    check("typed sentinels",
          output[255] == 0xa5 && output[256 + bytes] == 0xa5);
    /* Interoperability column-major conversion must transpose each square. */
    execute(r2(0x17, 0, 10), (uintptr_t)input, 0);
    store(0, output + 256);
    memset(expected, 0, sizeof(expected));
    for (unsigned sq = 0; sq < pack; ++sq) {
        for (unsigned row = 0; row < cfg->nlen; ++row) {
            for (unsigned col = 0; col < cfg->nlen; ++col) {
                put_bits(
                    expected,
                    ((sq * cfg->nlen + row) * cfg->nlen + col) * bits, bits,
                    get_bits(input,
                             ((sq * cfg->nlen + col) * cfg->nlen + row) * bits,
                             bits));
            }
        }
    }
    check("column-major mapping", !memcmp(expected, output + 256, bytes));
    finish("typed", before);
}

static void
strided_test(void)
{
    const unsigned before = failures;
    const unsigned bits =
        cfg->uds < 8 || (cfg->nlen == 1 && cfg->uds == 8) ? 4 : 8;
    const unsigned pack = cfg->uds > bits ? cfg->uds / bits : 1;
    const unsigned bytes = (cfg->nlen * cfg->nlen * pack * bits + 7) / 8;
    const unsigned row_bytes = (pack * cfg->nlen * bits + 7) / 8;
    const unsigned col_bytes = (cfg->nlen * bits + 7) / 8;
    const unsigned stride = row_bytes + 3;
    memset(input, 0, sizeof(input));
    memset(expected, 0, sizeof(expected));
    for (unsigned row = 0; row < cfg->nlen; ++row) {
        for (unsigned sq = 0; sq < pack; ++sq) {
            for (unsigned col = 0; col < cfg->nlen; ++col) {
                const unsigned value = (3 * row + 5 * col + sq + 1) & 7;
                put_bits(input,
                         row * stride * 8 + (sq * cfg->nlen + col) * bits,
                         bits, value);
                put_bits(expected,
                         ((sq * cfg->nlen + row) * cfg->nlen + col) * bits,
                         bits, value);
            }
        }
    }
    begin_instruction();
    set_m(0, bits);
    execute(r3(0x54, 0, 10, 11), (uintptr_t)input, stride);
    memset(output, 0xa5, sizeof(output));
    store(0, output + 256);
    result("strided load", 0, 0);
    check("strided row elements", !memcmp(expected, output + 256, bytes));
    memset(output, 0xa5, sizeof(output));
    begin_instruction();
    execute(r3(0x56, 0, 10, 11), (uintptr_t)output, stride);
    result("strided row store", 0, 0);
    for (unsigned row = 0; row < cfg->nlen; ++row) {
        check("strided row store bytes",
              !memcmp(input + row * stride, output + row * stride, row_bytes));
        check("strided row gap", output[row * stride + row_bytes] == 0xa5);
    }
    /* TST has P*N separately byte-rounded segments. Use a compact stride
     * of ceil(N*E/8)+1 and verify padding is zero, not leaked adjacent bits.
     */
    const unsigned tst_stride = col_bytes + 1;
    memset(output, 0xa5, sizeof(output));
    begin_instruction();
    execute(r3(0x57, 0, 10, 11), (uintptr_t)output, tst_stride);
    result("transposed strided store", 0, 0);
    for (unsigned sq = 0; sq < pack; ++sq) {
        for (unsigned col = 0; col < cfg->nlen; ++col) {
            uint8_t segment[32] = {0};
            for (unsigned row = 0; row < cfg->nlen; ++row) {
                put_bits(segment, row * bits, bits,
                         (3 * row + 5 * col + sq + 1) & 7);
            }
            const unsigned offset = (sq * cfg->nlen + col) * tst_stride;
            check("strided column segment",
                  !memcmp(segment, output + offset, col_bytes));
            check("strided gap sentinel", output[offset + col_bytes] == 0xa5);
        }
    }
    /* Independently populate column segments with new asymmetric data. A
     * missing load must not pass just because M already contains the golden
     * result from the preceding row load. */
    memset(input, 0xa5, sizeof(input));
    memset(expected, 0x5a, bytes);
    begin_instruction();
    load(0, expected);
    result("poison transposed load destination", 0, 0);
    memset(expected, 0, sizeof(expected));
    for (unsigned sq = 0; sq < pack; ++sq) {
        for (unsigned col = 0; col < cfg->nlen; ++col) {
            const unsigned offset = (sq * cfg->nlen + col) * tst_stride;
            for (unsigned row = 0; row < cfg->nlen; ++row) {
                const unsigned value = (5 * row + 3 * col + sq + 2) & 7;
                put_bits(input, offset * 8 + row * bits, bits, value);
                put_bits(expected,
                         ((sq * cfg->nlen + row) * cfg->nlen + col) * bits,
                         bits, value);
            }
        }
    }
    memset(output, 0xa5, sizeof(output));
    begin_instruction();
    execute(r3(0x55, 0, 10, 11), (uintptr_t)input, tst_stride);
    store(0, output + 256);
    result("transposed strided load", 0, 0);
    check("strided column load elements",
          !memcmp(expected, output + 256, bytes));
    finish("strided", before);
}

static void
packed_acc_test(void)
{
    const unsigned n = cfg->nlen, square_bytes = n * n;
    const unsigned bytes = 2 * square_bytes;
    uint8_t image[32] = {0}, changed[32] = {0};
    for (unsigned i = 0; i < bytes; ++i) {
        image[i] = (uint8_t)(i + 1);
        changed[i] = i < square_bytes ? image[i] : 0;
    }
    begin_instruction();
    set_m(0, 8);
    set_a(0, 8);
    set_a(1, 8);
    result("packed ACC setup", 0, 0);
    write_acc_image(0, 0, image);
    check_acc_image("two packed ACC squares", 0, 0, image, bytes);
    begin_instruction();
    execute(r3(0x53, 1, 0, 0), 0, 0);
    result("zero second packed ACC", 0, 0);
    check_acc_image("packed square order and identity", 0, 0, changed, bytes);
    write_acc_image(0, 0, image);

    /* A complete pack starting at ACC1 would exceed the two implemented
     * accumulators. Neither direction may partially write its destination. */
    memset(changed, 0x31, bytes);
    begin_instruction();
    load(0, changed);
    execute(r2(0x1d, 1, 0), 0, 0);
    result("packed move ACC overflow", 1, 0);
    check_acc_image("packed ACC overflow preserves both squares", 0, 0, image,
                    bytes);
    memset(output, 0xa5, sizeof(output));
    begin_instruction();
    load(0, changed);
    execute(r2(0x1c, 0, 1), 0, 0);
    result("packed move M overflow", 1, 0);
    begin_instruction();
    store(0, output + 256);
    result("packed M overflow readback", 0, 0);
    check("packed M overflow preserves destination",
          !memcmp(changed, output + 256, bytes));
}

static void
span_test(void)
{
    const unsigned before = failures;
    /* A wide descriptor remains supported even if its complete group cannot
     * fit. This is an instruction fault, not a configuration rejection. */
    const unsigned wide_bits = cfg->uds < 4     ? 4
                               : cfg->uds <= 64 ? cfg->uds * 2
                                                : 0;
    if (wide_bits) {
        const unsigned group = wide_bits / cfg->uds;
        begin_instruction();
        set_m(cfg->m_regs - group, wide_bits);
        result("last complete M group", 0, 0);
        begin_instruction();
        set_m(cfg->m_regs - 1, wide_bits);
        result("M group alignment/range", 1, 0);
    }
    /* One Int4-packed M needs UDS/4 accumulators. */
    if (cfg->uds > 4) {
        const unsigned pack = cfg->uds / 4;
        set_m(0, 4);
        set_a(0, 4);
        whole_load(0, input);
        begin_instruction();
        execute(r2(0x1d, 0, 0), 0, 0);
        result("ACC pack capacity", 0, pack > cfg->acc_regs);
        if (pack <= cfg->acc_regs && pack > 1) {
            const unsigned base = cfg->acc_regs - pack + 1;
            set_a(base, 4);
            begin_instruction();
            execute(r2(0x1d, base, 0), 0, 0);
            result("derived ACC span", 1, 0);
        }
    }
    if (cfg->uds == 16 && cfg->acc_regs == 2) {
        packed_acc_test();
    }
    if (cfg->uds == 16 && cfg->m_regs == 16) {
        const unsigned n = cfg->nlen, count = n * n;
        memset(input, 1, physical_bytes());
        set_m(14, 8);
        set_m(15, 8);
        load(14, input);
        load(15, input);
        memset(input, 0x11, physical_bytes());
        set_m(0, 4);
        load(0, input);
        set_a(0, 32);
        set_m(8, 32);
        execute(r3(0x53, 0, 0, 0), 0, 0);
        begin_instruction();
        execute(r3(0x4a, 0, 14, 0), 0, 0);
        result("mixed last complete implicit M span", 0, 0);
        execute(r2(0x1c, 8, 0), 0, 0);
        store(8, output + 256);
        for (unsigned i = 0; i < count; ++i) {
            check("mixed shape result",
                  get_bits(output + 256, i * 32, 32) == 4 * n);
        }
        memcpy(expected, output + 256, count * 4);
        begin_instruction();
        execute(r3(0x4a, 0, 15, 0), 0, 0);
        result("mixed derived M span exceeds effective file", 1, 0);
        execute(r2(0x1c, 8, 0), 0, 0);
        store(8, output + 256);
        check("mixed fault ACC unchanged",
              !memcmp(expected, output + 256, count * 4));
    }
    if (cfg->uds == 16 && cfg->m_regs == 16) {
        const unsigned tile_bytes = cfg->nlen * cfg->nlen * 4;
        memset(input, 1, physical_bytes());
        set_m(0, 8);
        load(0, input);
        set_m(12, 32);
        set_m(14, 32);
        begin_instruction();
        execute(r2(0x0d, 12, 0), 0, 0);
        result("conversion last complete implicit span", 0, 0);
        store(12, output + 256);
        store(14, output + 256 + tile_bytes);
        for (unsigned i = 0; i < 2 * cfg->nlen * cfg->nlen; ++i) {
            check("conversion all logical squares",
                  get_bits(output + 256, i * 32, 32) == 1);
        }
        memcpy(expected, output + 256 + tile_bytes, tile_bytes);
        begin_instruction();
        execute(r2(0x0d, 14, 0), 0, 0);
        result("conversion derived M span", 1, 0);
        store(14, output + 256);
        check("conversion fault target unchanged",
              !memcmp(expected, output + 256, tile_bytes));
    }
    finish("spans", before);
}

static void
gemm_test(void)
{
    const unsigned before = failures;
    const unsigned bits = 32 / cfg->uds > cfg->m_regs     ? 4
                          : cfg->uds / 32 > cfg->acc_regs ? 128
                                                          : 32;
    const unsigned group = bits > cfg->uds ? bits / cfg->uds : 1;
    const unsigned rhs = 2 * group > cfg->m_regs ? 0 : group;
    const unsigned pack = cfg->uds > bits ? cfg->uds / bits : 1;
    const unsigned elements = cfg->nlen * cfg->nlen * pack;
    memset(input, 0, sizeof(input));
    for (unsigned i = 0; i < elements; ++i) {
        put_bits(input, i * bits, bits, 1);
    }
    begin_instruction();
    set_m(0, bits);
    set_m(rhs, bits);
    set_a(0, bits);
    load(0, input);
    load(rhs, input);
    execute(r3(0x53, 0, 0, 0), 0, 0);
    execute(r3(0x4a, 0, 0, rhs), 0, 0);
    result("GEMM parameter geometry", 0, 0);
    if (pack <= cfg->acc_regs) {
        /* M<-ACC packs several complete accumulator squares. Initialize the
         * remaining squares independently so only square zero is nonzero. */
        for (unsigned acc = 1; acc < pack; ++acc) {
            set_a(acc, bits);
            execute(r3(0x53, acc, 0, 0), 0, 0);
        }
        execute(r2(0x1c, 0, 0), 0, 0);
        memset(output, 0, sizeof(output));
        store(0, output + 256);
        for (unsigned i = 0; i < elements; ++i) {
            check("GEMM all output elements",
                  get_bits(output + 256, i * bits, bits) ==
                      (i < cfg->nlen * cfg->nlen ? cfg->nlen * pack : 0));
            if (bits == 128) {
                check("GEMM Int128 upper half",
                      get_bits(output + 256, i * bits + 64, 64) == 0);
            }
        }
    }
    finish("gemm", before);
}

static void
lifecycle_state(const char *mode)
{
    const unsigned size = physical_bytes();
    const unsigned m = cfg->m_regs - 1, acc = cfg->acc_regs - 1;
    /* S and D lifecycle configs use a supported unit descriptor. */
    const unsigned bits = cfg->uds;
    const int checkpoint = !arch_strcmp(mode, "checkpoint") ||
                           !arch_strcmp(mode, "checkpoint-switch");
    const int switch_cpu = !arch_strcmp(mode, "switch") ||
                           !arch_strcmp(mode, "checkpoint-switch");
    for (unsigned i = 0; i < size; ++i) {
        input[i] = (uint8_t)(i * 13 + 0x31);
        expected[i] = (uint8_t)(i * 17 + 0x79);
    }
    begin_instruction();
    set_m(m, bits);
    set_m(0, bits);
    set_a(acc, bits);
    whole_load(m, input);
    whole_load(0, expected);
    execute(r2(0x1d, acc, 0), 0, 0);
    memset(output, 0x5a, sizeof(output));
    whole_load(0, output + 256);
    result("lifecycle seed distinct M/ACC contents", 0, 0);
    __asm__ volatile("csrw amefflags, %0\n\tcsrw amexsat, %1\n\t"
                     "csrw amestype, %2"
                     :
                     : "r"(UINT64_C(9)), "r"(UINT64_C(1)), "r"(dtype(32))
                     : "memory");
    if (checkpoint) {
        m5_checkpoint(0, 0);
    }
    if (switch_cpu) {
        /* RISC-V semihosting currently retains the original CPU's proxy.
         * Exercise the real takeover without any host I/O after switching. */
        silent = 1;
        m5_switch_cpu();
    }
    uint64_t nlen, uds, flags, sat, scalar_type;
    __asm__ volatile("csrr %0, amenlen\n\tcsrr %1, ameudsz\n\t"
                     "csrr %2, amefflags\n\tcsrr %3, amexsat\n\t"
                     "csrr %4, amestype"
                     : "=r"(nlen), "=r"(uds), "=r"(flags), "=r"(sat),
                       "=r"(scalar_type));
    check("lifecycle capability and context CSRs",
          nlen == cfg->nlen && uds == cfg->uds && flags == 9 && sat == 1 &&
              scalar_type == dtype(32));
    check("lifecycle highest Md", execute(r2(2, 10, m), 0, 0) == dtype(bits));
    check("lifecycle highest Ad",
          execute(r2(0, 10, acc), 0, 0) == dtype(bits));
    memset(output, 0xa5, sizeof(output));
    begin_instruction();
    whole_store(m, output + 256);
    result("lifecycle highest M readback", 0, 0);
    check("lifecycle highest M contents", !memcmp(input, output + 256, size));
    memset(output, 0xa5, sizeof(output));
    begin_instruction();
    execute(r2(0x1c, 0, acc), 0, 0);
    whole_store(0, output + 256);
    result("lifecycle highest ACC readback", 0, 0);
    check("lifecycle highest ACC contents",
          !memcmp(expected, output + 256, size));
    if (switch_cpu) {
        if (failures) {
            m5_fail(0, failures);
        } else {
            m5_exit(0);
        }
        for (;;) {
            __asm__ volatile("wfi");
        }
    }
    fprintf(stderr, "RESTORED\n");
}

int
arch_run(const char *path, const struct arch_config *config, const char *mode)
{
    cfg = config;
    uintptr_t saved_mtvec;
    __asm__ volatile("csrr %0, mtvec\n\tcsrw mtvec, %1"
                     : "=&r"(saved_mtvec)
                     : "r"((uintptr_t)trap_handler));
    __asm__ volatile("li t0, 0x3c\n\tame.acquire t1, t0"
                     :
                     :
                     : "t0", "t1", "memory");
    if (arch_strcmp(mode, "behavior")) {
        lifecycle_state(mode);
        /* Open the host report only after the checkpoint/switch marker. No
         * semihosting file descriptor needs to survive a checkpoint. */
        report = fopen(path, "w");
        if (!report) {
            return 2;
        }
        finish("lifecycle", 0);
    } else {
        report = fopen(path, "w");
        if (!report) {
            return 2;
        }
        csr_test();
        priority_test();
        whole_test();
        fixed_test();
        register_test();
        acc_decode_test();
        typed_test();
        strided_test();
        span_test();
        gemm_test();
    }
    __asm__ volatile("csrw mtvec, %0" : : "r"(saved_mtvec) : "memory");
    fprintf(report, "RESULT assertions=%u failures=%u\n", assertions,
            failures);
    if (fclose(report)) {
        return 2;
    }
    return failures ? 1 : 0;
}
