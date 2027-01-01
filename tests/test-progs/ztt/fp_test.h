/* Copyright (c) 2026 BOSC & ICT, CAS. SPDX-License-Identifier: BSD-3-Clause */
#ifndef ZTT_FP_TEST_H
#define ZTT_FP_TEST_H

#include <stdint.h>
#include <stdio.h>

enum
{
    TileElements = 16,
    MaxElements = 64,
    Uint32 = 0x00000020,
    Int32 = 0x40000020,
    Fp64Rup = 0x2cf00140,
    Fp32 = 0x20300120,
    Fp32Rtz = 0x20700120,
    Fp32Rdn = 0x20b00120,
    Fp32Rup = 0x20f00120,
    Fp32Rmm = 0x21300120,
    Fp32Rno = 0x21700120,
    Fp64 = 0x2c300140,
    E4M3 = 0x10100108,
    E4M3Rup = 0x10d00108,
    E5M2 = 0x14300108,
    Fp16 = 0x14300110,
    Bf16 = 0x20300110,
    E4M3One = 0x38,
    E4M3MaxFinite = 0x7e,
    E5M2One = 0x3c,
    Fp16One = 0x3c00,
    Bf16One = 0x3f80,
    Inexact = 0x01,
    Underflow = 0x02,
    Overflow = 0x04,
    DivideByZero = 0x08,
    Invalid = 0x10,
};

#define PositiveZero UINT32_C(0x00000000)
#define NegativeZero UINT32_C(0x80000000)
#define SmallestSubnormal UINT32_C(0x00000001)
#define NegativeSmallestSubnormal UINT32_C(0x80000001)
#define One UINT32_C(0x3f800000)
#define NextAboveOne UINT32_C(0x3f800001)
#define NextBelowOne UINT32_C(0x3f7fffff)
#define MaxFinite UINT32_C(0x7f7fffff)
#define PositiveInfinity UINT32_C(0x7f800000)
#define NegativeInfinity UINT32_C(0xff800000)
#define Fp64One UINT64_C(0x3ff0000000000000)
#define QuietNaN UINT32_C(0x7fc00000)
#define SignalingNaN UINT32_C(0x7f800001)

// Physical register groups for the N=4, UDS=32 profile.
enum
{
    Source = 0,
    Destination = 4,
    Exponent = 8
};

unsigned fp_count(uint32_t source_type, uint32_t dest_type);
void fp_load(unsigned base, uint32_t type, unsigned count,
             const uint64_t *data);
int fp_check(const char *name, unsigned base, uint32_t type, unsigned count,
             const uint64_t *expected);
void fp_begin(unsigned initial_flags);
int fp_status(const char *name, unsigned flags);
int fp_report(const char *name, int errors);
int run_tests(void);

#endif
