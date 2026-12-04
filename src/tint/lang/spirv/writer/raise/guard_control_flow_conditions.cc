// Copyright 2026 The Dawn & Tint Authors
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
// 1. Redistributions of source code must retain the above copyright notice, this
//    list of conditions and the following disclaimer.
//
// 2. Redistributions in binary form must reproduce the above copyright notice,
//    this list of conditions and the following disclaimer in the documentation
//    and/or other materials provided with the distribution.
//
// 3. Neither the name of the copyright holder nor the names of its
//    contributors may be used to endorse or promote products derived from
//    this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
// DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
// FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
// SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
// CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
// OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include "src/tint/lang/spirv/writer/raise/guard_control_flow_conditions.h"

#include "src/tint/lang/core/ir/break_if.h"
#include "src/tint/lang/core/ir/builder.h"
#include "src/tint/lang/core/ir/constant.h"
#include "src/tint/lang/core/ir/if.h"
#include "src/tint/lang/core/ir/module.h"
#include "src/tint/lang/core/ir/switch.h"
#include "src/tint/lang/core/ir/traverse.h"
#include "src/tint/lang/core/ir/undef.h"
#include "src/tint/lang/core/ir/validator/validate.h"
#include "src/tint/lang/core/type/i32.h"
#include "src/tint/lang/core/type/u32.h"
#include "src/tint/utils/containers/vector.h"
#include "src/tint/utils/rtti/switch.h"

using namespace tint::core::number_suffixes;  // NOLINT

namespace tint::spirv::writer::raise {
namespace {

/// PIMPL state for the transform.
struct State {
    /// The IR module.
    core::ir::Module& ir;

    /// The transform config.
    const GuardControlFlowConditionsConfig& config;

    /// The IR builder.
    core::ir::Builder b{ir};

    /// The type manager.
    core::type::Manager& ty{ir.Types()};

    /// Process the module.
    void Process() {
        for (auto& fn : ir.functions) {
            ProcessFunction(fn);
        }
    }

    /// Process a single function.
    /// @param fn the function to process
    void ProcessFunction(core::ir::Function* fn) {
        Vector<core::ir::Instruction*, 16> worklist;
        core::ir::Traverse(fn->Block(), [&](core::ir::Instruction* inst) {
            if (inst->IsAnyOf<core::ir::If, core::ir::BreakIf, core::ir::Switch>()) {
                worklist.Push(inst);
            }
        });
        if (worklist.IsEmpty()) {
            return;
        }

        // Extract the non-constant zero from the immediate block at the top of the function.
        core::ir::InstructionResult* zero_u32 = nullptr;
        auto get_zero_u32 = [&]() {
            if (!zero_u32) {
                b.InsertBefore(fn->Block()->Front(), [&] {
                    auto* val = config.immediate_data_layout.GetValue(
                        b, core::InternalImmediate::kNonConstantZero);
                    zero_u32 = val->As<core::ir::InstructionResult>();
                    TINT_IR_ASSERT(ir, zero_u32 != nullptr);
                });
            }
            return zero_u32;
        };

        for (auto* inst : worklist) {
            tint::Switch(
                inst,
                [&](core::ir::If* if_inst) {
                    auto* cond = if_inst->Condition();
                    if (cond->IsAnyOf<core::ir::Constant, core::ir::Undef>()) {
                        return;
                    }
                    b.InsertBefore(if_inst, [&] {
                        auto* z_bool = b.NotEqual(get_zero_u32(), 0_u);
                        if_inst->SetOperand(core::ir::If::kConditionOperandOffset,
                                            b.NotEqual(cond, z_bool));
                    });
                },
                [&](core::ir::BreakIf* break_if) {
                    auto* cond = break_if->Condition();
                    if (cond->IsAnyOf<core::ir::Constant, core::ir::Undef>()) {
                        return;
                    }
                    b.InsertBefore(break_if, [&] {
                        auto* z_bool = b.NotEqual(get_zero_u32(), 0_u);
                        break_if->SetOperand(core::ir::BreakIf::kConditionOperandOffset,
                                             b.NotEqual(cond, z_bool));
                    });
                },
                [&](core::ir::Switch* swtch) {
                    auto* cond = swtch->Condition();
                    if (cond->IsAnyOf<core::ir::Constant, core::ir::Undef>()) {
                        return;
                    }
                    b.InsertBefore(swtch, [&] {
                        auto* zero = b.InsertBitcastIfNeeded(cond->Type(), get_zero_u32());
                        swtch->SetOperand(core::ir::Switch::kConditionOperandOffset,
                                          b.Xor(cond, zero));
                    });
                },
                TINT_ICE_ON_NO_MATCH);
        }
    }
};

}  // namespace

Result<SuccessType> GuardControlFlowConditions(core::ir::Module& ir,
                                               const GuardControlFlowConditionsConfig& config) {
    AssertValid(ir, "before spirv.GuardControlFlowConditions");

    if (!config.immediate_data_layout.HasImmediate(core::InternalImmediate::kNonConstantZero)) {
        return Failure("GuardControlFlowConditions requires kNonConstantZero immediate data");
    }

    State{ir, config}.Process();

    return Success;
}

}  // namespace tint::spirv::writer::raise
