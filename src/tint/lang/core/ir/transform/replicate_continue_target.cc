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

#include "src/tint/lang/core/ir/transform/replicate_continue_target.h"

#include "src/tint/lang/core/ir/analysis/for_loop_analysis.h"
#include "src/tint/lang/core/ir/block.h"
#include "src/tint/lang/core/ir/break_if.h"
#include "src/tint/lang/core/ir/builder.h"
#include "src/tint/lang/core/ir/clone_context.h"
#include "src/tint/lang/core/ir/continue.h"
#include "src/tint/lang/core/ir/exit_loop.h"
#include "src/tint/lang/core/ir/function.h"
#include "src/tint/lang/core/ir/if.h"
#include "src/tint/lang/core/ir/loop.h"
#include "src/tint/lang/core/ir/module.h"
#include "src/tint/lang/core/ir/multi_in_block.h"
#include "src/tint/lang/core/ir/next_iteration.h"
#include "src/tint/lang/core/ir/traverse.h"
#include "src/tint/lang/core/ir/validator/validate.h"
#include "src/tint/utils/containers/reverse.h"
#include "src/tint/utils/containers/vector.h"
#include "src/tint/utils/ice/ice.h"
#include "src/tint/utils/rtti/switch.h"

namespace tint::core::ir::transform {
namespace {

/// PIMPL state for the ReplicateContinueTarget transform.
struct State {
    /// The IR module.
    core::ir::Module& ir;

    /// The transform configuration.
    const ReplicateContinueTargetConfig& config;

    /// The IR builder.
    core::ir::Builder b{ir};

    /// Processes all functions in bottom-up loop order so inner loops (including loops nested
    /// inside an outer loop's continuing block) are transformed before any enclosing loop
    /// replicates its continuing block.
    void Process() {
        for (auto func : ir.functions) {
            Vector<core::ir::Loop*, 8> loops;
            core::ir::Traverse(func->Block(), [&](core::ir::Loop* loop) { loops.Push(loop); });
            for (auto* loop : Reverse(loops)) {
                ProcessLoop(loop);
            }
        }
    }

    /// Replicates @p loop's continuing block inline before each `continue` targeting @p loop.
    ///
    /// Note: Replicating the continue target is potentially exponential in the nesting depth of
    /// loops (`(M + 1)^K` for `K` nested continuing loops with `M` conditional continues plus
    /// fallthrough). Doing this in a Tint IR transform ensures downstream passes (like
    /// `RenameConflicts` and `ValidateFxcLimits`) see the exact replicated declarations.
    void ProcessLoop(core::ir::Loop* loop) {
        auto* continue_block = loop->Continuing();
        if (continue_block->IsEmpty()) {
            return;
        }

        // `RemoveTerminatorArgs` must run before this pass.
        TINT_IR_ASSERT(ir, continue_block->Params().IsEmpty());
        TINT_IR_ASSERT(ir, loop->Body()->Params().IsEmpty());
        TINT_IR_ASSERT(ir, loop->Results().IsEmpty());

        // Preserve natural look for-loops.
        if (config.preserve_for_loop_update) {
            core::ir::analysis::ForLoopAnalysis analysis(*loop);
            if (analysis.GetIfCondition() != nullptr &&
                analysis.GetContinuingUpdateStore() != nullptr) {
                return;
            }
        }

        Vector<core::ir::Continue*, 4> continues;
        for (auto* branch : continue_block->InboundSiblingBranches()) {
            auto* cont = branch->As<core::ir::Continue>();
            TINT_IR_ASSERT(ir, cont != nullptr);
            continues.Push(cont);
        }

        for (auto* cont : continues) {
            CloneContinuingBefore(loop, cont);
        }

        continue_block->Destroy();
    }

    /// Clones @p loop's continuing block instructions and lowers its terminator before @p cont.
    void CloneContinuingBefore(core::ir::Loop* loop, core::ir::Continue* cont) {
        auto* continue_block = loop->Continuing();
        auto* term = continue_block->Terminator();
        TINT_IR_ASSERT(ir, term != nullptr);
        TINT_IR_ASSERT(ir, cont->Args().empty());

        core::ir::CloneContext ctx{ir};
        for (auto* inst : *continue_block) {
            if (inst == term) {
                break;
            }
            auto* cloned = inst->Clone(ctx);
            auto results_in = inst->Results();
            auto results_out = cloned->Results();
            TINT_IR_ASSERT(ir, results_in.Length() == results_out.Length());
            for (size_t i = 0; i < results_in.Length(); ++i) {
                if (auto name = ir.NameOf(results_in[i]); name && !ir.NameOf(results_out[i])) {
                    ir.SetName(results_out[i], name.Name());
                }
                ctx.Replace(results_in[i], results_out[i]);
            }
            cloned->InsertBefore(cont);
        }

        tint::Switch(
            term,
            [&](core::ir::BreakIf* break_if) {
                TINT_IR_ASSERT(ir, break_if->NextIterValues().empty());
                TINT_IR_ASSERT(ir, break_if->ExitValues().empty());
                auto* cond = ctx.Remap(break_if->Condition());
                b.InsertBefore(cont, [&] {
                    auto* if_ = b.If(cond);
                    b.Append(if_->True(), [&] { b.ExitLoop(loop); });
                });
            },
            [&](core::ir::NextIteration* next_iter) {
                // `next_iteration` branches from the continuing block back to the loop body;
                // the `continue` instruction after the cloned block already performs that jump.
                TINT_IR_ASSERT(ir, next_iter->Args().empty());
            },
            TINT_ICE_ON_NO_MATCH);
    }
};

}  // namespace

Result<SuccessType> ReplicateContinueTarget(core::ir::Module& module,
                                            const ReplicateContinueTargetConfig& config) {
    core::ir::AssertValid(module, "before core.ReplicateContinueTarget");

    State{module, config}.Process();

    return Success;
}

}  // namespace tint::core::ir::transform
