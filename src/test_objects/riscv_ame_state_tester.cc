/*
 * Copyright (c) 2026 BOSC & ICT, CAS
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met: redistributions of source code must retain the above copyright
 * notice, this list of conditions and the following disclaimer;
 * redistributions in binary form must reproduce the above copyright
 * notice, this list of conditions and the following disclaimer in the
 * documentation and/or other materials provided with the distribution;
 * neither the name of the copyright holders nor the names of its
 * contributors may be used to endorse or promote products derived from
 * this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "test_objects/riscv_ame_state_tester.hh"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "arch/riscv/isa.hh"
#include "arch/riscv/regs/int.hh"
#include "arch/riscv/regs/matrix.hh"
#include "base/logging.hh"
#include "cpu/base.hh"
#include "cpu/thread_context.hh"
#include "params/RiscvISA.hh"
#include "sim/system.hh"
#include "sim/workload.hh"

namespace gem5
{

namespace
{

using AMEMatrix = RiscvISA::MatRegContainer;

constexpr std::array<RegIndex, 6> AMEStateCSRs = {
    RiscvISA::MISCREG_AMESTATUS, RiscvISA::MISCREG_AMESTYPE,
    RiscvISA::MISCREG_AMEOWN,    RiscvISA::MISCREG_AMEFFLAGS,
    RiscvISA::MISCREG_AMEXSAT,   RiscvISA::MISCREG_MCAUSE};

RiscvISA::ISA *
isaFor(ThreadContext *tc)
{
    auto *isa = dynamic_cast<RiscvISA::ISA *>(tc->getIsaPtr());
    fatal_if(!isa, "AME state tester requires a RISC-V ISA");
    // Switched-out CPUs are not registered with the system. Direct state
    // operations still require their own ThreadContext, just as takeover does.
    isa->setThreadContext(tc);
    return isa;
}

void
checkCapabilities(ThreadContext *tc)
{
    const auto *isa = isaFor(tc);
    fatal_if(tc->readMiscRegNoEffect(RiscvISA::MISCREG_AMENLEN) !=
                     isa->ameNlen() ||
                 tc->readMiscRegNoEffect(RiscvISA::MISCREG_AMEUDSZ) !=
                     isa->ameUds(),
             "AME state tester: capability CSR differs from configuration");
}

void
seedState(ThreadContext *tc, uint8_t salt)
{
    const auto *isa = isaFor(tc);
    const std::array<unsigned, 4> bases = {
        RiscvISA::ZttMatRegBase, RiscvISA::ZttAccRegBase,
        RiscvISA::ZttMatDataRegBase, RiscvISA::ZttAccDataRegBase};
    const std::array<unsigned, 4> counts = {
        isa->ameNumMRegs(), isa->ameNumAccRegs(), isa->ameNumMRegs(),
        isa->ameNumAccRegs()};
    for (unsigned bank = 0; bank < bases.size(); ++bank) {
        for (unsigned index = 0; index < counts[bank]; ++index) {
            AMEMatrix value;
            value.zero();
            if (bank >= 2) {
                // Int32 descriptor; a second pattern remains a valid signed
                // integer descriptor and distinguishes source from target.
                value.as<RegVal>()[0][0] = salt & 1 ? 0x40000020 : 0x40000040;
            } else {
                auto bytes = value.as<uint8_t>();
                for (unsigned byte = 0; byte < value.size(); ++byte) {
                    bytes[byte / RiscvISA::MaxMatRowLenInBytes]
                         [byte % RiscvISA::MaxMatRowLenInBytes] =
                             uint8_t(salt + 17 * bank + 3 * index + byte);
                }
            }
            tc->setReg(RiscvISA::matRegClass[bases[bank] + index], &value);
        }
    }
    tc->setReg(RiscvISA::intRegClass[5], RegVal(0x12340000 | salt));
    tc->setMiscRegNoEffect(RiscvISA::MISCREG_AMESTATUS, salt & 1);
    tc->setMiscRegNoEffect(RiscvISA::MISCREG_AMESTYPE, 0x40000020);
    tc->setMiscRegNoEffect(RiscvISA::MISCREG_AMEOWN, 1);
    tc->setMiscRegNoEffect(RiscvISA::MISCREG_AMEFFLAGS, salt & 0x1f);
    tc->setMiscRegNoEffect(RiscvISA::MISCREG_AMEXSAT, salt & 1);
    tc->setMiscRegNoEffect(RiscvISA::MISCREG_MCAUSE, 37);
    tc->pcState(Addr(0x80000100 + salt * 4));
    checkCapabilities(tc);
}

struct StateSnapshot
{
    std::vector<std::vector<uint8_t>> registerFiles;
    std::vector<RegVal> misc;
    std::unique_ptr<PCStateBase> pc;

    explicit StateSnapshot(ThreadContext *tc) : pc(tc->pcState().clone())
    {
        for (const auto *regClass : tc->getIsaPtr()->regClasses()) {
            if (regClass->type() == MiscRegClass) {
                continue;
            }
            std::vector<uint8_t> bytes(regClass->numRegs() *
                                       regClass->regBytes());
            unsigned offset = 0;
            for (const auto &id : *regClass) {
                tc->getReg(id, bytes.data() + offset);
                offset += regClass->regBytes();
            }
            registerFiles.push_back(std::move(bytes));
        }
        for (unsigned i = 0; i < RiscvISA::NUM_PHYS_MISCREGS; ++i) {
            misc.push_back(tc->readMiscRegNoEffect(i));
        }
    }

    bool
    matches(ThreadContext *tc) const
    {
        StateSnapshot current(tc);
        return registerFiles == current.registerFiles &&
               misc == current.misc && *pc == *current.pc;
    }
};

} // anonymous namespace

RiscvAMEStateTester::RiscvAMEStateTester(const RiscvAMEStateTesterParams &p)
    : SimObject(p),
      sourceCPU(p.source_cpu),
      targetCPU(p.target_cpu),
      scenario(p.scenario)
{}

void
RiscvAMEStateTester::run()
{
    ThreadContext *source = sourceCPU->getContext(0);
    auto *sourceISA = isaFor(source);
    if (scenario.compare(0, 12, "cpp-invalid:") == 0) {
        // Copy generated C++ parameters from a real ISA and bypass Python's
        // parameter validation, so that both validation layers are exercised.
        RiscvISAParams invalid =
            static_cast<const RiscvISAParams &>(sourceISA->params());
        invalid.name = name() + ".invalid_isa";
        const std::string which = scenario.substr(12);
        if (which == "nlen-zero") {
            invalid.ame_nlen = 0;
        } else if (which == "nlen-nonpower") {
            invalid.ame_nlen = 3;
        } else if (which == "nlen-capacity") {
            invalid.ame_nlen = 8;
        } else if (which == "uds-zero") {
            invalid.ame_uds = 0;
        } else if (which == "uds-nonpower") {
            invalid.ame_uds = 3;
        } else if (which == "uds-capacity") {
            invalid.ame_uds = UINT64_C(1) << 63;
        } else if (which == "uds-capacity-boundary") {
            invalid.ame_nlen = 4;
            invalid.ame_uds = 256;
        } else if (which == "byte-alignment") {
            invalid.ame_nlen = 1;
            invalid.ame_uds = 1;
        } else if (which == "m-count") {
            invalid.ame_num_m_regs = 17;
        } else if (which == "acc-count") {
            invalid.ame_num_acc_regs = 3;
        } else {
            fatal("Unknown AME C++ parameter test '%s'", which);
        }
        auto unexpected = std::make_unique<RiscvISA::ISA>(invalid);
        fatal("AME C++ parameter validation accepted '%s'", which);
    }

    seedState(source, 0x35);
    if (scenario == "clear") {
        source->clearArchRegs();
        AMEMatrix zero;
        zero.zero();
        for (const auto &id : RiscvISA::matRegClass) {
            AMEMatrix actual;
            source->getReg(id, &actual);
            fatal_if(actual != zero,
                     "AME clearArchRegs left nonzero matrix register %u",
                     id.index());
        }
        for (const auto csr : AMEStateCSRs) {
            fatal_if(source->readMiscRegNoEffect(csr) != 0,
                     "AME clearArchRegs left CSR %u nonzero", csr);
        }
        checkCapabilities(source);
    } else if (scenario == "reset") {
        const StateSnapshot before(source);
        std::array<RegVal, AMEStateCSRs.size() - 1> ameBefore;
        for (unsigned i = 0; i < ameBefore.size(); ++i) {
            ameBefore[i] = source->readMiscRegNoEffect(AMEStateCSRs[i]);
        }
        sourceISA->resetThread();
        fatal_if(source->pcState().instAddr() !=
                     source->getSystemPtr()->workload->getEntry(),
                 "AME resetThread did not restore the reset PC");
        fatal_if(source->readMiscRegNoEffect(RiscvISA::MISCREG_MCAUSE) != 0,
                 "AME resetThread did not clear MCAUSE");
        const StateSnapshot after(source);
        fatal_if(before.registerFiles != after.registerFiles,
                 "AME resetThread unexpectedly changed register contents");
        for (unsigned i = 0; i < ameBefore.size(); ++i) {
            fatal_if(source->readMiscRegNoEffect(AMEStateCSRs[i]) !=
                         ameBefore[i],
                     "AME resetThread unexpectedly changed CSR %u",
                     AMEStateCSRs[i]);
        }
        checkCapabilities(source);
    } else if (scenario == "copy" || scenario == "copy-mismatch") {
        ThreadContext *target = targetCPU->getContext(0);
        auto *targetISA = isaFor(target);
        seedState(target, 0x52);
        const auto expected = std::make_shared<StateSnapshot>(source);
        if (scenario == "copy-mismatch") {
            const auto sentinel = std::make_shared<StateSnapshot>(target);
            Logger::getFatal().registerExtraLog([sentinel, target]() {
                return sentinel->matches(target) ? "AME_COPY_TARGET_UNCHANGED"
                                                 : "AME_COPY_TARGET_CHANGED";
            });
            targetISA->copyRegsFrom(source);
            fatal("AME copyRegsFrom accepted mismatched configuration");
        }
        targetISA->copyRegsFrom(source);
        fatal_if(!expected->matches(target),
                 "AME copyRegsFrom failed to copy architectural state");
        checkCapabilities(target);
    } else {
        fatal("Unknown AME state test scenario '%s'", scenario);
    }
    inform("AME_STATE_PASS %s", scenario);
}

} // namespace gem5
