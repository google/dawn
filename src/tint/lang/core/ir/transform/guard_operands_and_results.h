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

#ifndef SRC_TINT_LANG_CORE_IR_TRANSFORM_GUARD_OPERANDS_AND_RESULTS_H_
#define SRC_TINT_LANG_CORE_IR_TRANSFORM_GUARD_OPERANDS_AND_RESULTS_H_

#include "src/tint/lang/core/ir/transform/prepare_immediate_data.h"
#include "src/tint/utils/result.h"

// Forward declarations.
namespace tint::core::ir {
class Module;
}  // namespace tint::core::ir

namespace tint::core::ir::transform {

/// Configuration options for the GuardOperandsAndResults transform.
struct GuardOperandsAndResultsConfig {
    /// Immediate data layout providing `kNonConstantZero`.
    const ImmediateDataLayout& immediate_data_layout;

    /// Guard results of scalar/vector numeric `convert` instructions (f32, f16, i32, u32),
    /// excluding identity conversions and same-bitwidth integer sign conversions (i32 <-> u32).
    bool nontrivial_numeric_convert_results = false;

    /// Guard integer operands of int->float `bitcast` builtins (i32/u32 -> f32/f16).
    bool int_to_float_bitcast_operands = false;

    /// Guard integer results of f16->int `bitcast` builtins (f16 -> i32/u32).
    bool f16_to_int_bitcast_results = false;

    /// Guard results of `pack2x16float`, `unpack2x16*`, `unpack4x8*`, and `quantizeToF16` builtins.
    bool pack_unpack_and_quantize_results = false;

    /// Guard results of `countOneBits` builtins.
    bool count_one_bits_results = false;

    /// Guard the LHS operand of unsigned 32-bit integer divide and modulo instructions.
    bool u32_div_mod_lhs_operands = false;

    /// Guard operands of subgroup matrix builtins.
    bool subgroup_matrix_operands = false;

    /// @returns true if any guard option is enabled.
    bool AnyEnabled() const {
        return nontrivial_numeric_convert_results || int_to_float_bitcast_operands ||
               f16_to_int_bitcast_results || pack_unpack_and_quantize_results ||
               count_one_bits_results || u32_div_mod_lhs_operands || subgroup_matrix_operands;
    }
};

/// GuardOperandsAndResults is a transform that mixes a non-constant zero immediate via bitwise OR
/// into selected instruction operands and results to avoid bugs in driver compiler optimizations.
/// @param ir the module to transform
/// @param config the transform config
/// @returns success or failure
Result<SuccessType> GuardOperandsAndResults(Module& ir,
                                            const GuardOperandsAndResultsConfig& config);

}  // namespace tint::core::ir::transform

#endif  // SRC_TINT_LANG_CORE_IR_TRANSFORM_GUARD_OPERANDS_AND_RESULTS_H_
