/* Copyright (c) 2026 BOSC & ICT, CAS. SPDX-License-Identifier: BSD-3-Clause */
#ifndef ZTT_ARCH_PARAMS_H
#define ZTT_ARCH_PARAMS_H
#include <stdint.h>

static inline int
arch_strcmp(const char *lhs, const char *rhs)
{
    while (*lhs && *lhs == *rhs) {
        ++lhs;
        ++rhs;
    }
    return (unsigned char)*lhs - (unsigned char)*rhs;
}
struct arch_config
{
    unsigned nlen, uds, m_regs, acc_regs;
};
int arch_run(const char *report, const struct arch_config *config,
             const char *mode);
#endif
