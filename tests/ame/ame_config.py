#
# Copyright (c) 2026 BOSC & ICT, CAS
# All rights reserved.
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions are
# met: redistributions of source code must retain the above copyright
# notice, this list of conditions and the following disclaimer;
# redistributions in binary form must reproduce the above copyright
# notice, this list of conditions and the following disclaimer in the
# documentation and/or other materials provided with the distribution;
# neither the name of the copyright holders nor the names of its
# contributors may be used to endorse or promote products derived from
# this software without specific prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
# "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
# LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
# A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
# OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
# SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
# LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
# DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
# THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
# (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
# OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
#

"""MinorCPU full-system configuration for AME architecture tests.

The bare-metal guest writes its report through RISC-V semihosting.
"""

import argparse
import shlex
import sys

import m5
from m5.objects import (
    AddrRange,
    BadAddr,
    Bridge,
    DDR3_1600_8x8,
    HiFive,
    IOXBar,
    MemCtrl,
    PMAChecker,
    RiscvBareMetal,
    RiscvRTC,
    RiscvSemihosting,
    RiscvSystem,
    Root,
    SrcClockDomain,
    SystemXBar,
    VoltageDomain,
)
from m5.objects.BaseMinorCPU import makeMinorDefaultFUPool
from m5.objects.RiscvCPU import RiscvMinorCPU


def create_parser():
    parser = argparse.ArgumentParser()
    parser.add_argument(
        "--cmd",
        required=True,
        help="bare-metal ELF and arguments",
    )
    parser.add_argument("--cpu", choices=("minor",), default="minor")
    parser.add_argument("--mem-size", default="128MiB")
    parser.add_argument(
        "--matrix-op-lat",
        type=int,
        default=16,
        help="Ztt MatrixUnit operation and issue latency in cycles",
    )
    parser.add_argument(
        "--vector-op-lat",
        type=int,
        default=6,
        help="non-memory RVV VectorUnit operation latency in cycles",
    )
    for name, default in (
        ("ame-nlen", 4),
        ("ame-uds", 32),
        ("ame-num-m-regs", 32),
        ("ame-num-acc-regs", 4),
    ):
        parser.add_argument(
            f"--{name}",
            type=int,
            help=f"Override the ISA default ({default})",
        )
    return parser


def build_system(args):
    if args.matrix_op_lat < 1 or args.vector_op_lat < 1:
        raise ValueError("Matrix and Vector latencies must be positive")
    command = shlex.split(args.cmd)
    if not command:
        raise ValueError("--cmd must contain a bare-metal ELF")

    memory_start = 0x7FFFF000
    reset_vector_size = 0x1000

    system = RiscvSystem()
    system.mem_mode = "timing"
    system.mem_ranges = [
        AddrRange(
            start=memory_start,
            size=args.mem_size,
        )
    ]
    system.workload = RiscvBareMetal(
        bootloader=command[0],
        semihosting=RiscvSemihosting(
            cmd_line=" ".join(command),
            files_root_dir="/",
        ),
    )

    system.iobus = IOXBar()
    system.membus = SystemXBar()
    system.membus.badaddr_responder = BadAddr(warn_access="warn")
    system.membus.default = system.membus.badaddr_responder.pio
    system.system_port = system.membus.cpu_side_ports

    system.platform = HiFive()
    system.platform.rtc = RiscvRTC(frequency="100MHz")
    system.platform.clint.int_pin = system.platform.rtc.int_pin
    system.platform.pci_host.internal_connect()
    system.platform.pci_host.connect_upper_bus(system.iobus, True)
    system.platform.attachOnChipIO(system.membus)
    system.platform.attachOffChipIO(system.iobus)
    system.platform.attachPlic()
    system.platform.setNumCores(1)

    system.bridge = Bridge(delay="50ns")
    system.bridge.mem_side_port = system.iobus.cpu_side_ports
    system.bridge.cpu_side_port = system.membus.mem_side_ports
    system.bridge.ranges = system.platform._off_chip_ranges()

    system.iobridge = Bridge(delay="50ns", ranges=system.mem_ranges)
    system.iobridge.cpu_side_port = system.iobus.mem_side_ports
    system.iobridge.mem_side_port = system.membus.cpu_side_ports

    system.cache_line_size = 64
    system.voltage_domain = VoltageDomain(voltage="1V")
    system.clk_domain = SrcClockDomain(
        clock="1GHz", voltage_domain=system.voltage_domain
    )
    system.cpu_clk_domain = SrcClockDomain(
        clock="1GHz", voltage_domain=VoltageDomain()
    )

    system.cpu = RiscvMinorCPU(
        clk_domain=system.cpu_clk_domain,
        cpu_id=0,
        executeFuncUnits=makeMinorDefaultFUPool(
            matrix_op_lat=args.matrix_op_lat,
            vector_op_lat=args.vector_op_lat,
        ),
    )
    system.cpu.icache_port = system.membus.cpu_side_ports
    system.cpu.dcache_port = system.membus.cpu_side_ports
    system.cpu.createInterruptController()
    system.cpu.createThreads()
    for name in ("ame_nlen", "ame_uds", "ame_num_m_regs", "ame_num_acc_regs"):
        value = getattr(args, name)
        if value is None:
            # Leave the SimObject's default untouched. Retain the effective
            # value for configurations that construct a matching standby CPU.
            setattr(args, name, int(getattr(system.cpu.isa[0], name)))
        else:
            for isa in system.cpu.isa:
                setattr(isa, name, value)

    system.cpu.mmu.pma_checker = PMAChecker(
        uncacheable=[
            *system.platform._on_chip_ranges(),
            *system.platform._off_chip_ranges(),
        ]
    )

    system.mem_ctrl = MemCtrl()
    system.mem_ctrl.dram = DDR3_1600_8x8(range=system.mem_ranges[0])
    system.mem_ctrl.port = system.membus.mem_side_ports

    return system, command


def run(args):
    system, _ = build_system(args)
    root = Root(full_system=True, system=system)
    m5.instantiate()
    exit_event = m5.simulate()
    print(f"gem5 exit: {exit_event.getCause()} at tick {m5.curTick()}")
    return exit_event.getCode()


if __name__ == "__m5_main__" or __name__ == "__main__":
    sys.exit(run(create_parser().parse_args()))
