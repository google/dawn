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

#include "src/tint/lang/spirv/writer/raise/split_large_blocks.h"

#include <algorithm>

#include "src/tint/lang/core/ir/builder.h"
#include "src/tint/lang/core/ir/if.h"
#include "src/tint/lang/core/ir/loop.h"
#include "src/tint/lang/core/ir/module.h"
#include "src/tint/lang/core/ir/switch.h"
#include "src/tint/lang/core/ir/terminator.h"
#include "src/tint/lang/core/ir/user_call.h"
#include "src/tint/lang/core/ir/validator/validate.h"
#include "src/tint/lang/core/type/void.h"
#include "src/tint/utils/containers/hashmap.h"
#include "src/tint/utils/rtti/switch.h"

using namespace tint::core::number_suffixes;  // NOLINT

namespace tint::spirv::writer::raise {
namespace {

/// PIMPL state for the transform.
struct State {
    core::ir::Module& ir;
    const SplitLargeBlocksConfig& config;
    core::ir::Builder b{ir};

    Hashmap<core::ir::Function*, uint32_t, 16> fn_costs{};
    core::ir::Function* current_fn = nullptr;
    core::ir::InstructionResult* zero_u32 = nullptr;
    core::ir::Value* always_false = nullptr;
    core::ir::Value* always_true = nullptr;

    void Process() {
        for (auto* fn : ir.DependencyOrderedFunctions()) {
            ProcessFunction(fn);
        }
    }

    core::ir::InstructionResult* GetZeroU32() {
        if (!zero_u32) {
            b.InsertBefore(current_fn->Block()->Front(), [&] {
                auto* val = config.immediate_data_layout.GetValue(
                    b, core::InternalImmediate::kNonConstantZero);
                zero_u32 = val->As<core::ir::InstructionResult>();
                TINT_IR_ASSERT(ir, zero_u32 != nullptr);
            });
        }
        return zero_u32;
    }

    /// Returns a runtime-false boolean (`non_constant_zero != 0u`) that the driver cannot fold.
    core::ir::Value* GetAlwaysFalse() {
        if (!always_false) {
            auto* zero = GetZeroU32();
            b.InsertAfter(zero->Instruction(), [&] { always_false = b.NotEqual(zero, 0_u); });
        }
        return always_false;
    }

    /// Returns a runtime-true boolean (`non_constant_zero == 0u`) that the driver cannot fold.
    core::ir::Value* GetAlwaysTrue() {
        if (!always_true) {
            auto* zero = GetZeroU32();
            b.InsertAfter(zero->Instruction(), [&] { always_true = b.Equal(zero, 0_u); });
        }
        return always_true;
    }

    /// Inserts an opaque control-flow split immediately before @p before.
    /// Outside loop continuing blocks this emits a flat never-taken early return; inside loop
    /// continuing blocks (where SPIR-V disallows returns) it emits a single-iteration loop whose
    /// exit condition depends on the non-constant zero immediate.
    void InsertSplit(core::ir::Instruction* before, bool in_loop_continuing) {
        if (in_loop_continuing) {
            auto* cond = GetAlwaysTrue();
            b.InsertBefore(before, [&] {
                auto* loop = b.Loop();
                b.Append(loop->Body(), [&] { b.Continue(loop); });
                b.Append(loop->Continuing(), [&] { b.BreakIf(loop, cond); });
            });
            return;
        }

        auto* cond = GetAlwaysFalse();
        b.InsertBefore(before, [&] {
            auto* if_inst = b.If(cond);
            b.Append(if_inst->True(), [&] {
                if (current_fn->ReturnType()->Is<core::type::Void>()) {
                    b.Return(current_fn);
                } else {
                    b.Return(current_fn, b.Zero(current_fn->ReturnType()));
                }
            });
        });
    }

    void ProcessFunction(core::ir::Function* fn) {
        current_fn = fn;
        zero_u32 = nullptr;
        always_false = nullptr;
        always_true = nullptr;
        uint32_t end_count = ProcessBlock(fn->Block(), 0, /*in_loop_continuing=*/false);
        // If this function was split, conservatively report the block limit so callers split
        // around the call rather than merging preceding instructions into the callee's entry.
        uint32_t cost = zero_u32 ? config.max_instructions_per_block : end_count;
        // Charge at least 1 for the call itself so repeated calls to an empty function accumulate.
        fn_costs.Add(fn, std::max(1u, cost));
    }

    /// Walks @p block, inserting splits whenever straight-line instruction count (including
    /// inlined callees and foldable user control flow) would exceed
    /// `config.max_instructions_per_block`.
    /// @param block the block to process
    /// @param start_count straight-line instruction count flowing into @p block
    /// @param in_loop_continuing true when inside a loop continuing block
    /// @returns the cumulative straight-line instruction count at the end of @p block (including
    /// @p start_count unless a split reset it)
    uint32_t ProcessBlock(core::ir::Block* block, uint32_t start_count, bool in_loop_continuing) {
        uint32_t count = start_count;

        auto split_before = [&](core::ir::Instruction* inst) {
            InsertSplit(inst, in_loop_continuing);
            count = 0;
        };

        for (auto* inst = block->Front(); inst != nullptr;) {
            auto* next = inst->next;
            if (inst->Is<core::ir::Terminator>()) {
                break;
            }

            tint::Switch(
                inst,
                [&](core::ir::UserCall* call) {
                    uint32_t callee_cost = fn_costs.GetOr(call->Target(), 1u);
                    if (count > 0 && count + callee_cost > config.max_instructions_per_block) {
                        split_before(inst);
                    }
                    count += callee_cost;
                },
                [&](core::ir::If* if_inst) {
                    if (count >= config.max_instructions_per_block) {
                        split_before(inst);
                    }
                    count += 1;
                    // Carry count into both branches since the driver may fold user control flow;
                    // ProcessBlock returns the updated cumulative count rather than a delta.
                    uint32_t t = ProcessBlock(if_inst->True(), count, in_loop_continuing);
                    uint32_t f = ProcessBlock(if_inst->False(), count, in_loop_continuing);
                    count = std::max(t, f);
                },
                [&](core::ir::Switch* sw) {
                    if (count >= config.max_instructions_per_block) {
                        split_before(inst);
                    }
                    count += 1;
                    uint32_t max_case = 0;
                    for (auto& c : sw->Cases()) {
                        max_case =
                            std::max(max_case, ProcessBlock(c.block, count, in_loop_continuing));
                    }
                    count = max_case;
                },
                [&](core::ir::Loop* loop) {
                    if (count >= config.max_instructions_per_block) {
                        split_before(inst);
                    }
                    count += 1;
                    uint32_t init = ProcessBlock(loop->Initializer(), count, in_loop_continuing);
                    uint32_t body = ProcessBlock(loop->Body(), init, in_loop_continuing);
                    uint32_t cont =
                        ProcessBlock(loop->Continuing(), body, /*in_loop_continuing=*/true);
                    count = std::max({init, body, cont});
                },
                [&](Default) {
                    if (count >= config.max_instructions_per_block) {
                        split_before(inst);
                    }
                    count += 1;
                });

            inst = next;
        }

        return count;
    }
};

}  // namespace

Result<SuccessType> SplitLargeBlocks(core::ir::Module& ir, const SplitLargeBlocksConfig& config) {
    AssertValid(ir, "before spirv.SplitLargeBlocks");

    if (config.max_instructions_per_block == 0) {
        return Failure("SplitLargeBlocks requires max_instructions_per_block > 0");
    }
    if (!config.immediate_data_layout.HasImmediate(core::InternalImmediate::kNonConstantZero)) {
        return Failure("SplitLargeBlocks requires kNonConstantZero immediate data");
    }

    State{ir, config}.Process();

    return Success;
}

}  // namespace tint::spirv::writer::raise
