# Copyright (c) 2026 BOSC & ICT, CAS
# SPDX-License-Identifier: BSD-3-Clause

"""Real CPU lifecycle driver for the AME architecture-parameter tests."""

import sys
from pathlib import Path

import m5
from m5.objects import (
    PMAChecker,
    RiscvAMEStateTester,
    Root,
)
from m5.objects.BaseMinorCPU import makeMinorDefaultFUPool
from m5.objects.RiscvCPU import RiscvMinorCPU

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ame_config import (
    build_system,
    create_parser,
)


def configure_target(system, args):
    system.next_cpu = RiscvMinorCPU(
        clk_domain=system.cpu_clk_domain,
        cpu_id=0,
        switched_out=True,
        executeFuncUnits=makeMinorDefaultFUPool(
            matrix_op_lat=args.matrix_op_lat,
            vector_op_lat=args.vector_op_lat,
        ),
    )
    # Switched-out CPUs receive the active controller during takeover.
    # An independently created controller has no registered ThreadContext
    # and MinorCPU's initial pipeline tick would dereference that null pointer.
    system.next_cpu.createThreads()
    values = {
        "ame_nlen": args.ame_nlen,
        "ame_uds": args.ame_uds,
        "ame_num_m_regs": args.ame_num_m_regs,
        "ame_num_acc_regs": args.ame_num_acc_regs,
    }
    if args.change:
        if args.change == "nlen":
            candidates = (1, 2, 4)
            values["ame_nlen"] = next(
                n
                for n in candidates
                if n != args.ame_nlen
                and n * n * args.ame_uds % 8 == 0
                and n * n * max(args.ame_uds, 128) <= 2048
            )
        elif args.change == "uds":
            minimum = {1: 8, 2: 2, 4: 1}[args.ame_nlen]
            values["ame_uds"] = (
                minimum if args.ame_uds != minimum else minimum * 2
            )
        elif args.change == "m":
            values["ame_num_m_regs"] = 16 if args.ame_num_m_regs == 32 else 32
        elif args.change == "acc":
            values["ame_num_acc_regs"] = (
                8 if args.ame_num_acc_regs == 16 else 16
            )
    for isa in system.next_cpu.isa:
        for name, value in values.items():
            setattr(isa, name, value)
    system.next_cpu.mmu.pma_checker = PMAChecker(
        uncacheable=[
            *system.platform._on_chip_ranges(),
            *system.platform._off_chip_ranges(),
        ]
    )
    return system.next_cpu


def main():
    parser = create_parser()
    parser.add_argument(
        "--mode",
        required=True,
        choices=(
            "clear",
            "reset",
            "copy",
            "copy-mismatch",
            "cpp-invalid",
            "checkpoint-create",
            "restore",
            "restore-switch",
            "switch",
        ),
    )
    parser.add_argument("--checkpoint-dir", type=Path)
    parser.add_argument("--change", choices=("nlen", "uds", "m", "acc"))
    parser.add_argument("--cpp-case")
    args = parser.parse_args()
    if args.mode in ("checkpoint-create", "restore", "restore-switch"):
        if args.checkpoint_dir is None:
            parser.error("checkpoint modes require --checkpoint-dir")
    if args.mode == "copy-mismatch" and not args.change:
        parser.error("copy-mismatch requires --change")
    if args.mode == "cpp-invalid" and not args.cpp_case:
        parser.error("cpp-invalid requires --cpp-case")
    if args.change and args.mode not in ("copy-mismatch", "switch"):
        parser.error("--change is only used for mismatched copies or switches")

    system, _command = build_system(args)
    if args.mode in ("switch", "restore-switch"):
        # MMU takeover transfers walker ports even for a bare-metal guest.
        # The test configuration normally leaves these unused ports open.
        system.cpu.mmu.connectWalkerPorts(
            system.membus.cpu_side_ports, system.membus.cpu_side_ports
        )
    target = system.cpu
    if args.mode in ("copy", "copy-mismatch", "switch", "restore-switch"):
        target = configure_target(system, args)
    if args.mode in ("clear", "reset", "copy", "copy-mismatch", "cpp-invalid"):
        scenario = (
            "cpp-invalid:" + args.cpp_case
            if args.mode == "cpp-invalid"
            else args.mode
        )
        system.ame_state_tester = RiscvAMEStateTester(
            source_cpu=system.cpu,
            target_cpu=target,
            scenario=scenario,
        )
    root = Root(full_system=True, system=system)
    m5.instantiate(
        str(args.checkpoint_dir)
        if args.mode in ("restore", "restore-switch")
        else None
    )
    if args.mode in ("clear", "reset", "copy", "copy-mismatch", "cpp-invalid"):
        system.ame_state_tester.run()
        return 0

    switched = False
    while True:
        event = m5.simulate()
        cause = event.getCause()
        if cause == "checkpoint":
            if args.mode != "checkpoint-create":
                raise RuntimeError(f"unexpected checkpoint in {args.mode}")
            m5.checkpoint(str(args.checkpoint_dir))
            print("AME_CHECKPOINT_CREATED", flush=True)
            return 0
        if cause == "switchcpu":
            if args.mode not in ("switch", "restore-switch") or switched:
                raise RuntimeError(f"unexpected CPU switch in {args.mode}")
            m5.switchCpus(system, [(system.cpu, system.next_cpu)])
            switched = True
            continue
        if args.mode in ("switch", "restore-switch"):
            if not switched or cause != "m5_exit instruction encountered":
                raise RuntimeError(f"CPU switch guest failed: {cause}")
            if event.getCode() != 0:
                raise RuntimeError("CPU switch guest returned failure")
            print("SWITCHED AME_SWITCH_PASS", flush=True)
            return 0
        print(f"gem5 lifecycle exit: {cause} at tick {m5.curTick()}")
        if args.mode == "checkpoint-create":
            raise RuntimeError("guest exited before the checkpoint event")
        return event.getCode()


if __name__ in ("__main__", "__m5_main__"):
    sys.exit(main())
