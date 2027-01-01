/* Copyright (c) 2026 BOSC & ICT, CAS. SPDX-License-Identifier: BSD-3-Clause */
#include "fp_test.h"

enum scale_op
{
    LdexpAccScalar,
    LdexpScalar,
    Ldexp,
    LdexpAcc,
    Rdexp,
    RdexpAcc,
};

struct test_case
{
    const char *name;
    enum scale_op op;
    uint32_t source_type;
    uint64_t source;
    uint64_t accumulator;
    uint32_t exponent_type;
    uint64_t exponent;
    uint32_t dest_type;
    uint64_t expected;
    unsigned initial_flags;
    unsigned flags;
};

static const struct test_case cases[] = {
    {"qNaN above INT_MAX", LdexpAccScalar, Fp32, QuietNaN, PositiveZero, 0,
     UINT64_C(2147483648), Fp32, QuietNaN, 0, 0},
    {"finite scaled input plus -Inf", LdexpAccScalar, Fp32, One,
     NegativeInfinity, 0, 20000, Fp32, NegativeInfinity, 0, 0},
    {"sNaN above INT_MAX", LdexpAccScalar, Fp32, SignalingNaN, PositiveZero, 0,
     UINT64_C(2147483648), Fp32, QuietNaN, 0, Invalid},
    {"opposite infinities", LdexpAccScalar, Fp32, PositiveInfinity,
     NegativeInfinity, 0, 20000, Fp32, QuietNaN, 0, Invalid},
    {"negative zero", LdexpAccScalar, Fp32, NegativeZero, NegativeZero, 0,
     UINT64_C(2147483648), Fp32, NegativeZero, 0, 0},
    {"finite overflow", LdexpAccScalar, Fp32, One, PositiveZero, 0, 20000,
     Fp32, PositiveInfinity, 0, Overflow | Inexact},
    {"finite cancellation before rounding", LdexpAccScalar, Fp32,
     UINT32_C(0x7f7fffff), UINT32_C(0xff7fffff), 0, 1, Fp32,
     UINT32_C(0x7f7fffff), 0, 0},
    {"qNaN accumulator with accrued flag", LdexpAccScalar, Fp32, One,
     UINT32_C(0x7fc00123), 0, 20000, Fp32, QuietNaN, DivideByZero,
     DivideByZero},
    {"sNaN accumulator with accrued flag", LdexpAccScalar, Fp32, One,
     SignalingNaN, 0, 20000, Fp32, QuietNaN, DivideByZero,
     DivideByZero | Invalid},
    {"left scalar shift of qNaN", LdexpScalar, Fp32, QuietNaN, SignalingNaN, 0,
     UINT64_C(2147483648), Fp32, QuietNaN, 0, 0},
    {"left matrix shift of qNaN", Ldexp, Fp32, QuietNaN, PositiveZero, Uint32,
     UINT32_MAX, Fp32, QuietNaN, 0, 0},
    {"left matrix shift plus -Inf", LdexpAcc, Fp32, One, NegativeInfinity,
     Uint32, 20000, Fp32, NegativeInfinity, 0, 0},
    {"right matrix shift of -Inf", Rdexp, Fp32, NegativeInfinity, PositiveZero,
     Uint32, UINT32_MAX, Fp32, NegativeInfinity, 0, 0},
    {"right matrix shift of finite value", Rdexp, Fp32, One, PositiveZero,
     Uint32, UINT32_MAX, Fp32, PositiveZero, 0, Underflow | Inexact},
    {"right matrix shift plus opposite infinity", RdexpAcc, Fp32,
     PositiveInfinity, NegativeInfinity, Uint32, UINT32_MAX, Fp32, QuietNaN, 0,
     Invalid},
    {"BF16 source to FP32", LdexpScalar, Bf16, UINT32_C(0x3f80), PositiveZero,
     0, 1, Fp32, UINT32_C(0x40000000), 0, 0},
    {"positive underflow, RUP", Rdexp, Fp32, 1, 0, Uint32, UINT32_MAX, Fp32Rup,
     1, 0, Underflow | Inexact},
    {"negative underflow, RDN", Rdexp, Fp32, NegativeSmallestSubnormal, 0,
     Uint32, UINT32_MAX, Fp32Rdn, NegativeSmallestSubnormal, 0,
     Underflow | Inexact},
    // 1 * 2^2 = 4, 1 * 2^-2 = 0.25. Accumulating adds 1.
    {"left scalar", LdexpScalar, Fp32, One, One, 0, 2, Fp32, 0x40800000, 0, 0},
    {"left scalar add", LdexpAccScalar, Fp32, One, One, 0, 2, Fp32, 0x40a00000,
     0, 0},
    {"left matrix", Ldexp, Fp32, One, One, Uint32, 2, Fp32, 0x40800000, 0, 0},
    {"left matrix add", LdexpAcc, Fp32, One, One, Uint32, 2, Fp32, 0x40a00000,
     0, 0},
    {"right matrix", Rdexp, Fp32, One, One, Uint32, 2, Fp32, 0x3e800000, 0, 0},
    {"right matrix add", RdexpAcc, Fp32, One, One, Uint32, 2, Fp32, 0x3fa00000,
     0, 0},

    // The scalar is zero-extended to Int128. Matrix signedness comes from m8.
    {"scalar bit 31", LdexpScalar, Fp32, One, 0, 0, 0x80000000, Fp32,
     PositiveInfinity, 0, Overflow | Inexact},
    {"scalar bit 63", LdexpAccScalar, Fp32, One, 0, 0, UINT64_C(1) << 63, Fp32,
     PositiveInfinity, 0, Overflow | Inexact},
    {"left unsigned", Ldexp, Fp32, One, 0, Uint32, 0x80000000, Fp32,
     PositiveInfinity, 0, Overflow | Inexact},
    {"left signed", Ldexp, Fp32, One, 0, Int32, 0x80000000, Fp32, 0, 0,
     Underflow | Inexact},
    {"right unsigned", Rdexp, Fp32, One, 0, Uint32, 0x80000000, Fp32, 0, 0,
     Underflow | Inexact},
    {"right signed", Rdexp, Fp32, One, 0, Int32, 0x80000000, Fp32,
     PositiveInfinity, 0, Overflow | Inexact},
    {"same-sign infinities", RdexpAcc, Fp32, NegativeInfinity,
     NegativeInfinity, Uint32, UINT32_MAX, Fp32, NegativeInfinity, 0, 0},
    {"exact subnormal", Rdexp, Fp32, 0x00800000, 0, Uint32, 1, Fp32,
     0x00400000, 0, 0},
    {"tiny rounds to normal", Rdexp, Fp32, 0x00ffffff, 0, Uint32, 1, Fp32,
     0x00800000, 0, Inexact},
    {"RDN cancellation", LdexpAcc, Fp32, One, 0xbf800000, Int32, 0, Fp32Rdn,
     NegativeZero, 0, 0},
    {"E4M3 saturates infinity", LdexpScalar, Fp32, PositiveInfinity, 0, 0, 1,
     E4M3, E4M3MaxFinite, 0, Overflow | Inexact},
    {"FP64 RUP tiny addend", RdexpAcc, Fp64, Fp64One, Fp64One, Uint32, 20000,
     Fp64Rup, Fp64One + 1, 0, Inexact},
};

static int
run_case(const struct test_case *test)
{
    const unsigned count = fp_count(test->source_type, test->dest_type);
    uint64_t source[MaxElements] = {test->source};
    uint64_t accumulator[MaxElements] = {test->accumulator};
    uint64_t exponent[MaxElements] = {test->exponent};
    uint64_t expected[MaxElements] = {test->expected};
    // Exercise the last physical register as well as the first one.
    source[count - 1] = test->source;
    accumulator[count - 1] = test->accumulator;
    exponent[count - 1] = test->exponent;
    expected[count - 1] = test->expected;
    fp_load(Source, test->source_type, count, source);
    fp_load(Destination, test->dest_type, count, accumulator);
    if (test->exponent_type) {
        fp_load(Exponent, test->exponent_type, count, exponent);
    }
    fp_begin(test->initial_flags);
    switch (test->op) {
        case LdexpAccScalar:
            __asm__ volatile("mv a0, %0\n\t"
                             ".4byte 0x8405022b" // mldexpacc.ew.x m4, a0, m0
                             ::"r"(test->exponent)
                             : "a0", "memory");
            break;
        case LdexpScalar:
            __asm__ volatile("mv a0, %0\n\t"
                             ".4byte 0x8005022b" // mldexp.ew.x m4, a0, m0
                             ::"r"(test->exponent)
                             : "a0", "memory");
            break;
        case Ldexp:
            __asm__ volatile(".4byte 0x7e80022b" ::
                                 : "memory"); // mldexp.ew m4, m0, m8
            break;
        case LdexpAcc:
            __asm__ volatile(".4byte 0x8280022b" ::
                                 : "memory"); // mldexpacc.ew m4, m0, m8
            break;
        case Rdexp:
            __asm__ volatile(".4byte 0x8a80022b" ::
                                 : "memory"); // mrdexp.ew m4, m0, m8
            break;
        case RdexpAcc:
            __asm__ volatile(".4byte 0x8c80022b" ::
                                 : "memory"); // mrdexpacc.ew m4, m0, m8
            break;
    }

    int errors = fp_status(test->name, test->initial_flags | test->flags);
    errors += fp_check(test->name, Source, test->source_type, count, source);
    if (test->exponent_type) {
        errors += fp_check(test->name, Exponent, test->exponent_type, count,
                           exponent);
    }
    errors +=
        fp_check(test->name, Destination, test->dest_type, count, expected);
    return fp_report(test->name, errors);
}

static int
mixed_flags(void)
{
    const char *name = "accrue exceptions across lanes";
    const uint64_t source[TileElements] = {SignalingNaN, One, One,
                                           [TileElements - 1] = One};
    const uint64_t exponent[TileElements] = {0, 20000, (uint32_t)-20000,
                                             [TileElements - 1] = 1};
    const uint64_t expected[TileElements] = {QuietNaN, PositiveInfinity, 0,
                                             [TileElements - 1] = 0x40000000};
    const uint64_t zero[TileElements] = {0};
    fp_load(Source, Fp32, TileElements, source);
    fp_load(Exponent, Int32, TileElements, exponent);
    fp_load(Destination, Fp32, TileElements, zero);
    fp_begin(DivideByZero);
    __asm__ volatile(".4byte 0x7e80022b" ::: "memory"); // mldexp.ew m4, m0, m8
    int errors = fp_status(name, DivideByZero | Invalid | Overflow |
                                     Underflow | Inexact);
    errors += fp_check(name, Source, Fp32, TileElements, source);
    errors += fp_check(name, Exponent, Int32, TileElements, exponent);
    errors += fp_check(name, Destination, Fp32, TileElements, expected);
    return fp_report(name, errors);
}

int
run_tests(void)
{
    int errors = 0;
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        errors += run_case(&cases[i]);
    }
    return errors + mixed_flags();
}
