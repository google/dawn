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

#ifndef SRC_TINT_LANG_HLSL_WRITER_RAISE_VALIDATE_FXC_LIMITS_H_
#define SRC_TINT_LANG_HLSL_WRITER_RAISE_VALIDATE_FXC_LIMITS_H_

#include <cstdint>

#include "src/tint/utils/result.h"

// Forward declarations.
namespace tint::core::ir {
class Module;
}  // namespace tint::core::ir

namespace tint::hlsl::writer::raise {

/// Overhead scalar slots FXC accounts per variable declaration.
constexpr uint64_t kFxcVarScalarOverhead = 2;

/// Maximum shader-wide scalar slot budget for FXC.
/// FXC fails with 0x80070216 at 2^29 (536,870,912) total scalar slots and crashes with
/// 0xC0000005 when wrapping around 2^32. A 1024-slot margin leaves headroom for FXC-internal
/// temporaries and any compiler-synthesized constants.
constexpr uint64_t kMaxFxcShaderScalars = (1ULL << 29) - 1024;

/// Maximum scalar count for a single `private` (`static`) global variable in FXC.
/// FXC fails with 0x80004005 at 16,384 scalars.
constexpr uint64_t kMaxFxcPrivateVarScalars = 16383;

/// Maximum scalar count for a single `static const`, struct, or composite declaration in FXC.
/// FXC fails with 0x80070216 at 65,536 scalars.
constexpr uint64_t kMaxFxcCompositeScalars = 65535;

/// ValidateFxcLimits validates that the module does not exceed FXC's scalar limits, preventing
/// internal compiler errors (0x80070216, 0x80004005) and crashes (0xC0000005).
///
/// Must run after all transforms that clone functions or introduce variables/lets (e.g.
/// `DirectVariableAccess`, `ValueToLet`, `PromoteInitializers`).
///
/// @param ir the module to validate
/// @returns success or failure
Result<SuccessType> ValidateFxcLimits(core::ir::Module& ir);

}  // namespace tint::hlsl::writer::raise

#endif  // SRC_TINT_LANG_HLSL_WRITER_RAISE_VALIDATE_FXC_LIMITS_H_
