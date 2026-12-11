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

#ifndef SRC_TINT_LANG_CORE_IR_TRANSFORM_SPLIT_ENTRY_BLOCK_FOR_LARGE_ARRAYS_H_
#define SRC_TINT_LANG_CORE_IR_TRANSFORM_SPLIT_ENTRY_BLOCK_FOR_LARGE_ARRAYS_H_

#include "src/tint/lang/core/ir/transform/prepare_immediate_data.h"
#include "src/tint/utils/result.h"

// Forward declarations.
namespace tint::core::ir {
class Module;
}  // namespace tint::core::ir

namespace tint::core::ir::transform {

/// Configuration for the SplitEntryBlockForLargeArrays transform.
struct SplitEntryBlockForLargeArraysConfig {
    /// Immediate data layout providing `kNonConstantZero`.
    const ImmediateDataLayout& immediate_data_layout;
};

/// SplitEntryBlockForLargeArrays inserts a never-taken early return at the start of each entry
/// point when the module declares a large function- or private-scope array. This moves array
/// initialization and stores out of the entry basic block to work around a Qualcomm Adreno shader
/// compiler crash and miscompile (crbug.com/593271721).
/// @param ir the module to transform
/// @param config the transform config
/// @returns success or failure
Result<SuccessType> SplitEntryBlockForLargeArrays(
    Module& ir,
    const SplitEntryBlockForLargeArraysConfig& config);

}  // namespace tint::core::ir::transform

#endif  // SRC_TINT_LANG_CORE_IR_TRANSFORM_SPLIT_ENTRY_BLOCK_FOR_LARGE_ARRAYS_H_
