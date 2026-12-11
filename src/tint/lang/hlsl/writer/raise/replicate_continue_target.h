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

#ifndef SRC_TINT_LANG_HLSL_WRITER_RAISE_REPLICATE_CONTINUE_TARGET_H_
#define SRC_TINT_LANG_HLSL_WRITER_RAISE_REPLICATE_CONTINUE_TARGET_H_

#include "src/tint/utils/reflection/reflection.h"
#include "src/tint/utils/result.h"

// Forward declarations.
namespace tint::core::ir {
class Module;
}  // namespace tint::core::ir

namespace tint::hlsl::writer::raise {

/// Configuration for ReplicateContinueTarget transform.
struct ReplicateContinueTargetConfig {
    /// If true, skip replicating continuing blocks for loops that `ForLoopAnalysis`
    /// recognizes as having a simple `for`-loop update store (required for FXC uniformity).
    bool preserve_for_loop_update = false;

    /// Reflection for this class.
    TINT_REFLECT(ReplicateContinueTargetConfig, preserve_for_loop_update);
};

/// ReplicateContinueTarget clones a loop's continuing block inline before every `continue`
/// targeting that loop when the loop has multiple `continue` statements, lowers `break_if`
/// terminators into `if (cond) { exit_loop }`, and clears the loop's continuing block. Loops with
/// zero or one inbound `continue` are left untouched to minimize generated-code churn.
///
/// Note: Replicating the continue target at each `continue` site is potentially exponential in the
/// nesting depth of loops (`(M + 1)^K` for `K` nested continuing loops with `M` conditional
/// continues plus fallthrough). Performing this replication in an IR raise pass rather than only in
/// the HLSL printer ensures downstream passes (such as `RenameConflicts` and `ValidateFxcLimits`)
/// observe the exact replicated declarations.
///
/// Supports `continuing` block parameters by substituting each `continue`'s arguments. Assumes
/// `loop->Body()->Params()` is empty (e.g. `RemoveTerminatorArgs` has already run).
///
/// @param module the module to transform
/// @param config the transform configuration
/// @returns success or failure
Result<SuccessType> ReplicateContinueTarget(core::ir::Module& module,
                                            const ReplicateContinueTargetConfig& config);

}  // namespace tint::hlsl::writer::raise

#endif  // SRC_TINT_LANG_HLSL_WRITER_RAISE_REPLICATE_CONTINUE_TARGET_H_
