/* Copyright (c) 2026 BOSC & ICT, CAS. SPDX-License-Identifier: BSD-3-Clause */
#include "fp_test.h"

#define PositiveExtreme UINT32_C(0x469c4000)
#define NegativeExtreme UINT32_C(0xc69c4000)
#define E4M3OverflowInput UINT32_C(0x410e0000) /* 8.875 */
#define E4M3NearMaxInput UINT32_C(0x410d0000)  /* 8.8125 */
#define TwoPointFive UINT32_C(0x40200000)
#define E5M2OverflowInput UINT32_C(0x41a00000)         /* 20 */
#define Fp16OverflowInput UINT32_C(0x41800000)         /* 16 */
#define Bf16OverflowInput UINT32_C(0x43000000)         /* 128 */
#define E5M2UnderflowInput UINT32_C(0xc1880000)        /* -17 */
#define Fp16UnderflowInput UINT32_C(0xc1c80000)        /* -25 */
#define Bf16UnderflowInput UINT32_C(0xc3060000)        /* -134 */
#define SmallestSubnormalExponent UINT32_C(0xc3150000) /* -149.0 */

struct test_case
{
    const char *name;
    uint32_t source_type;
    uint64_t source;
    uint32_t dest_type;
    uint64_t expected;
    unsigned initial_flags;
    unsigned flags;
};

static const struct test_case cases[] = {
    {"qNaN", Fp32, QuietNaN, Fp32, QuietNaN, 0, 0},
    {"sNaN", Fp32, SignalingNaN, Fp32, QuietNaN, 0, Invalid},
    {"positive infinity", Fp32, PositiveInfinity, Fp32, PositiveInfinity, 0,
     0},
    {"negative infinity", Fp32, NegativeInfinity, Fp32, PositiveZero, 0, 0},
    {"positive zero", Fp32, PositiveZero, Fp32, One, 0, 0},
    {"negative zero", Fp32, NegativeZero, Fp32, One, 0, 0},
    {"overflow RNE", Fp32, PositiveExtreme, Fp32, PositiveInfinity, 0,
     Overflow | Inexact},
    {"overflow RTZ", Fp32, PositiveExtreme, Fp32Rtz, MaxFinite, 0,
     Overflow | Inexact},
    {"overflow RDN", Fp32, PositiveExtreme, Fp32Rdn, MaxFinite, 0,
     Overflow | Inexact},
    {"overflow RUP", Fp32, PositiveExtreme, Fp32Rup, PositiveInfinity, 0,
     Overflow | Inexact},
    {"overflow RMM", Fp32, PositiveExtreme, Fp32Rmm, PositiveInfinity, 0,
     Overflow | Inexact},
    {"overflow RNO with accrued DZ", Fp32, PositiveExtreme, Fp32Rno, MaxFinite,
     DivideByZero, DivideByZero | Overflow | Inexact},
    {"underflow RNE", Fp32, NegativeExtreme, Fp32, PositiveZero, 0,
     Underflow | Inexact},
    {"underflow RTZ", Fp32, NegativeExtreme, Fp32Rtz, PositiveZero, 0,
     Underflow | Inexact},
    {"underflow RDN", Fp32, NegativeExtreme, Fp32Rdn, PositiveZero, 0,
     Underflow | Inexact},
    {"underflow RUP", Fp32, NegativeExtreme, Fp32Rup, SmallestSubnormal, 0,
     Underflow | Inexact},
    {"underflow RMM", Fp32, NegativeExtreme, Fp32Rmm, PositiveZero, 0,
     Underflow | Inexact},
    {"underflow RNO", Fp32, NegativeExtreme, Fp32Rno, SmallestSubnormal, 0,
     Underflow | Inexact},
    {"E4M3 finite overflow RNE", Fp32, E4M3OverflowInput, E4M3, E4M3MaxFinite,
     0, Overflow | Inexact},
    {"E4M3 finite overflow RUP", Fp32, E4M3OverflowInput, E4M3Rup,
     E4M3MaxFinite, 0, Overflow | Inexact},
    {"E4M3 rounds back to maximum", Fp32, E4M3NearMaxInput, E4M3,
     E4M3MaxFinite, 0, Inexact},
    {"E5M2 destination", Fp32, TwoPointFive, E5M2, 0x46, 0, Inexact},
    {"BF16 destination", Fp32, TwoPointFive, Bf16, 0x40b5, 0, Inexact},
    {"FP16 destination", Fp32, TwoPointFive, Fp16, 0x45a8, 0, Inexact},
    {"E5M2 destination overflow", Fp32, E5M2OverflowInput, E5M2, 0x7c, 0,
     Overflow | Inexact},
    {"BF16 destination overflow", Fp32, Bf16OverflowInput, Bf16, 0x7f80, 0,
     Overflow | Inexact},
    {"FP16 destination overflow", Fp32, Fp16OverflowInput, Fp16, 0x7c00, 0,
     Overflow | Inexact},
    {"E5M2 destination underflow", Fp32, E5M2UnderflowInput, E5M2, 0x00, 0,
     Underflow | Inexact},
    {"BF16 destination underflow", Fp32, Bf16UnderflowInput, Bf16, 0x0000, 0,
     Underflow | Inexact},
    {"FP16 destination underflow", Fp32, Fp16UnderflowInput, Fp16, 0x0000, 0,
     Underflow | Inexact},
    {"tiny positive RNE", Fp32, SmallestSubnormal, Fp32, One, 0, Inexact},
    {"tiny positive RUP", Fp32, SmallestSubnormal, Fp32Rup, NextAboveOne, 0,
     Inexact},
    {"tiny positive RNO", Fp32, SmallestSubnormal, Fp32Rno, NextAboveOne, 0,
     Inexact},
    {"tiny negative RDN", Fp32, NegativeSmallestSubnormal, Fp32Rdn,
     NextBelowOne, 0, Inexact},
    {"tiny negative RTZ", Fp32, NegativeSmallestSubnormal, Fp32Rtz,
     NextBelowOne, 0, Inexact},
    {"tiny negative RNO", Fp32, NegativeSmallestSubnormal, Fp32Rno,
     NextBelowOne, 0, Inexact},
    {"noninteger result rounds exactly to FP64", Fp32, UINT32_C(0x3e800822),
     Fp64, UINT64_C(0x3ff30733abf4ce7e), 0, Inexact},
    {"exact subnormal", Fp32, SmallestSubnormalExponent, Fp32,
     SmallestSubnormal, 0, 0},
    {"E4M3 source", E4M3, E4M3One, Fp32, 0x40000000, 0, 0},
    {"E5M2 source", E5M2, 0xbc, Fp32, 0x3f000000, 0, 0},
    {"FP16 source", Fp16, 0x4000, Fp32, 0x40800000, 0, 0},
    {"BF16 source", Bf16, 0xc000, Fp32, 0x3e800000, 0, 0},
    {"FP64 source", Fp64, Fp64One, Fp32, 0x40000000, 0, 0},
    {"FP64 exp2(-1074)", Fp64, UINT64_C(0xc090c80000000000), Fp64, 1, 0, 0},
    {"FP64 exp2(-1075) RNE", Fp64, UINT64_C(0xc090cc0000000000), Fp64, 0, 0,
     Underflow | Inexact},
    {"FP64 exp2(-1075) RUP", Fp64, UINT64_C(0xc090cc0000000000), Fp64Rup, 1, 0,
     Underflow | Inexact},
    {"FP64 exp2(1024)", Fp64, UINT64_C(0x4090000000000000), Fp64,
     UINT64_C(0x7ff0000000000000), 0, Overflow | Inexact},
};

static uint64_t
one(uint32_t type)
{
    switch (type & ~(7u << 22)) {
        case E4M3:
            return E4M3One;
        case E5M2:
            return E5M2One;
        case Fp16:
            return Fp16One;
        case Bf16:
            return Bf16One;
        case Fp32:
            return One;
        case Fp64:
            return Fp64One;
        default:
            __builtin_trap();
    }
}

static int
run_case(const struct test_case *test)
{
    const unsigned count = fp_count(test->source_type, test->dest_type);
    uint64_t source[MaxElements] = {test->source};
    uint64_t expected[MaxElements] = {test->expected};
    const uint64_t zero[MaxElements] = {0};
    for (unsigned i = 1; i < count; ++i) {
        expected[i] = one(test->dest_type);
    }
    // exp2(1) = 2 exactly, including the last lane of packed operands.
    source[count - 1] = one(test->source_type);
    expected[count - 1] =
        one(test->dest_type) +
        (UINT64_C(1) << ((test->dest_type & 255) -
                         ((test->dest_type >> 26) & 31) - 1));
    fp_load(Source, test->source_type, count, source);
    fp_load(Destination, test->dest_type, count, zero);
    fp_begin(test->initial_flags);
    __asm__ volatile(".4byte 0xa2f0022b" ::: "memory"); // mexp2.ew m4, m0
    int errors = fp_status(test->name, test->initial_flags | test->flags);
    errors += fp_check(test->name, Source, test->source_type, count, source);
    errors +=
        fp_check(test->name, Destination, test->dest_type, count, expected);
    return fp_report(test->name, errors);
}

// The FP32 source spans m0..m3. The E4M3 result replaces only m2,
// so its original FP32 data must be read before any result is written.
static int
overlapping_source(void)
{
    const char *name = "FP32 to E4M3 with overlapping m2";
    const uint64_t source[MaxElements] = {[0] = One, [63] = One};
    // Bytes of FP32 1.0 at the beginning of m2 (source lane 32).
    const uint64_t alias[MaxElements] = {[2] = 0x80, [3] = 0x3f};
    uint64_t expected[MaxElements];
    for (unsigned i = 0; i < MaxElements; ++i) {
        expected[i] = (i == 0 || i == 32 || i == 63) ? 0x40 : E4M3One;
    }
    fp_load(Source, Fp32, MaxElements, source);
    fp_load(2, E4M3, MaxElements, alias);
    fp_begin(0);
    __asm__ volatile(".4byte 0xa2f0012b" ::: "memory"); // mexp2.ew m2, m0
    int errors = fp_status(name, 0);
    errors += fp_check(name, Source, Fp32, 32, source);
    errors += fp_check(name, 2, E4M3, MaxElements, expected);
    errors += fp_check(name, 3, Fp32, 16, source + 48);
    return fp_report(name, errors);
}

int
run_tests(void)
{
    int errors = 0;
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        errors += run_case(&cases[i]);
    }
    return errors + overlapping_source();
}
