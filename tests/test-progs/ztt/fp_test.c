/* Copyright (c) 2026 BOSC & ICT, CAS. SPDX-License-Identifier: BSD-3-Clause */
#include "fp_test.h"

static int
check(const char *name, const char *field, unsigned index,
      unsigned long actual, unsigned long expected)
{
    if (actual == expected) {
        return 0;
    }

    fprintf(stderr, "FAIL %s %s[%u] expected=0x%lx actual=0x%lx\n", name,
            field, index, expected, actual);
    return 1;
}

int
main(void)
{
    unsigned long length, unit_size, owner;
    __asm__ volatile("csrr %[length], 0xcc0\n\t"
                     "csrr %[unit_size], 0xcc1\n\t"
                     "csrr %[owner], 0xcc3"
                     : [length] "=r"(length), [unit_size] "=r"(unit_size),
                       [owner] "=r"(owner));
    if (length != 4 || unit_size != 32 || (owner & 1)) {
        fprintf(stderr,
                "FAIL unexpected AME profile N=%lu UDS=%lu owner=%lu\n",
                length, unit_size, owner);
        return 2;
    }

    unsigned long acquired;
    __asm__ volatile(".4byte 0xa49002ab\n\t" // ame.acquire t0, zero
                     "mv %0, t0"
                     : "=r"(acquired)::"t0", "memory");
    if (!(acquired & 1)) {
        fprintf(stderr, "FAIL could not acquire AME\n");
        return 2;
    }

    int errors = run_tests();
    __asm__ volatile(".4byte 0xa4a0002b" ::: "memory"); // ame.release
    return errors ? 1 : 0;
}

// Each physical register holds eight 64-bit words. Use fixed-width moves
// regardless of element type so narrow and wide cases share the same checks.
// Matrix register numbers are immediate fields in these instructions.
#define FOR_REGISTERS(OP)                                                     \
    OP(0) OP(1) OP(2) OP(3) OP(4) OP(5) OP(6) OP(7) OP(8) OP(9) OP(10) OP(11)

static void
set_type(unsigned reg, uint32_t type)
{
#define SET(N)                                                                \
    case N:                                                                   \
        __asm__ volatile("mv t1, %0\n\t.4byte 0xa233002b + (" #N              \
                         " << 7)" ::"r"(type)                                 \
                         : "t1", "memory");                                   \
        return;
    switch (reg) {
        FOR_REGISTERS(SET)
        default:
            __builtin_trap();
    }
#undef SET
}

static uint64_t
get_type(unsigned reg)
{
    uint64_t type;
#define GET(N)                                                                \
    case N:                                                                   \
        __asm__ volatile(".4byte 0xa220032b + (" #N " << 15)\n\tmv %0, t1"    \
                         : "=r"(type)::"t1", "memory");                       \
        return type;
    switch (reg) {
        FOR_REGISTERS(GET)
        default:
            __builtin_trap();
    }
#undef GET
}

static void
write_word(unsigned reg, unsigned index, uint64_t value)
{
#define WRITE(N)                                                              \
    case N:                                                                   \
        __asm__ volatile("mv t0, %0\n\tmv t1, %1\n\t"                         \
                         ".4byte 0xb853002b + (" #N " << 7)" ::"r"(index),    \
                         "r"(value)                                           \
                         : "t0", "t1", "memory");                             \
        return;
    switch (reg) {
        FOR_REGISTERS(WRITE)
        default:
            __builtin_trap();
    }
#undef WRITE
}

static uint64_t
read_word(unsigned reg, unsigned index)
{
    uint64_t value;
#define READ(N)                                                               \
    case N:                                                                   \
        __asm__ volatile("mv t0, %1\n\t.4byte 0xc050032b + (" #N              \
                         " << 15)\n\t"                                        \
                         "mv %0, t1"                                          \
                         : "=r"(value)                                        \
                         : "r"(index)                                         \
                         : "t0", "t1", "memory");                             \
        return value;
    switch (reg) {
        FOR_REGISTERS(READ)
        default:
            __builtin_trap();
    }
#undef READ
}

unsigned
fp_count(uint32_t source_type, uint32_t dest_type)
{
    unsigned width = source_type & 255;
    if ((dest_type & 255) < width) {
        width = dest_type & 255;
    }
    return width < 32 ? TileElements * 32 / width : TileElements;
}

void
fp_load(unsigned base, uint32_t type, unsigned count, const uint64_t *data)
{
    const unsigned bits = type & 255;
    const unsigned per_word = 64 / bits;
    const unsigned words = count / per_word;
    if (words > 32) {
        __builtin_trap();
    }
    for (unsigned reg = 0; reg < words / 8; reg += bits == 64 ? 2 : 1) {
        set_type(base + reg, type);
    }
    // msettyp clears each group, including the second register of FP64.
    for (unsigned i = 0; i < words; ++i) {
        uint64_t word = 0;
        for (unsigned j = 0; j < per_word; ++j) {
            word |= data[i * per_word + j] << (j * bits);
        }
        if (word) {
            write_word(base + i / 8, i % 8, word);
        }
    }
}

int
fp_check(const char *name, unsigned base, uint32_t type, unsigned count,
         const uint64_t *expected)
{
    const unsigned bits = type & 255;
    const unsigned per_word = 64 / bits;
    const unsigned words = count / per_word;
    const uint64_t mask = UINT64_MAX >> (64 - bits);
    int errors = 0;
    for (unsigned reg = 0; reg < words / 8; reg += bits == 64 ? 2 : 1) {
        errors +=
            check(name, "type of m", base + reg, get_type(base + reg), type);
    }
    for (unsigned i = 0; i < words; ++i) {
        const uint64_t word = read_word(base + i / 8, i % 8);
        for (unsigned j = 0; j < per_word; ++j) {
            const unsigned index = i * per_word + j;
            const uint64_t actual = (word >> (j * bits)) & mask;
            if (actual != expected[index]) {
                fprintf(stderr,
                        "FAIL %s m%u lane %u expected=0x%lx actual=0x%lx\n",
                        name, base + i / 8, index,
                        (unsigned long)expected[index], (unsigned long)actual);
                ++errors;
            }
        }
    }
    return errors;
}

void
fp_begin(unsigned initial_flags)
{
    __asm__ volatile(
        "csrw 0xcc4, %0\n\tcsrw 0xcc5, zero\n\tcsrwi fflags, 8" ::"r"(
            initial_flags)
        : "memory");
}

int
fp_status(const char *name, unsigned expected)
{
    unsigned long flags, status, saturation, fflags;
    __asm__ volatile("csrr %0, 0xcc4\n\tcsrr %1, 0x800\n\t"
                     "csrr %2, 0xcc5\n\tcsrr %3, fflags"
                     : "=r"(flags), "=r"(status), "=r"(saturation),
                       "=r"(fflags)::"memory");
    int errors = check(name, "amefflags", 0, flags, expected);
    errors += check(name, "amestatus", 0, status, 0);
    errors += check(name, "amexsat", 0, saturation, 0);
    errors += check(name, "fflags", 0, fflags, 8);
    return errors;
}

int
fp_report(const char *name, int errors)
{
    if (!errors) {
        fprintf(stderr, "PASS %s\n", name);
    }
    return errors;
}
