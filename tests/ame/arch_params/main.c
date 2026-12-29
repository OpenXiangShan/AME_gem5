/* Copyright (c) 2026 BOSC & ICT, CAS. SPDX-License-Identifier: BSD-3-Clause */
#include <stdio.h>
#include <string.h>

#include "arch_params.h"

static unsigned
number(const char *text)
{
    unsigned value = 0;
    if (!*text) {
        return 0;
    }
    for (; *text; ++text) {
        if (*text < '0' || *text > '9') {
            return 0;
        }
        value = value * 10 + (unsigned)(*text - '0');
    }
    return value;
}

int
main(int argc, char **argv)
{
    if (argc != 7) {
        fprintf(stderr, "usage: %s REPORT NLEN UDS M ACC MODE\n", argv[0]);
        return 2;
    }
    const struct arch_config config = {number(argv[2]), number(argv[3]),
                                       number(argv[4]), number(argv[5])};
    if (!config.nlen || !config.uds || !config.m_regs || !config.acc_regs ||
        (arch_strcmp(argv[6], "behavior") &&
         arch_strcmp(argv[6], "checkpoint") &&
         arch_strcmp(argv[6], "checkpoint-switch") &&
         arch_strcmp(argv[6], "switch"))) {
        return 2;
    }
    return arch_run(argv[1], &config, argv[6]);
}
