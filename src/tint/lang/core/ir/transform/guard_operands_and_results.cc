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

#include "src/tint/lang/core/ir/transform/guard_operands_and_results.h"

#include <utility>

#include "src/tint/lang/core/fluent_types.h"
#include "src/tint/lang/core/ir/builder.h"
#include "src/tint/lang/core/ir/convert.h"
#include "src/tint/lang/core/ir/core_binary.h"
#include "src/tint/lang/core/ir/core_builtin_call.h"
#include "src/tint/lang/core/ir/module.h"
#include "src/tint/lang/core/ir/traverse.h"
#include "src/tint/lang/core/ir/validator/validate.h"
#include "src/tint/lang/core/ir/value.h"
#include "src/tint/lang/core/type/f16.h"
#include "src/tint/lang/core/type/f32.h"
#include "src/tint/lang/core/type/i32.h"
#include "src/tint/lang/core/type/u16.h"
#include "src/tint/lang/core/type/u32.h"
#include "src/tint/lang/core/type/vector.h"
#include "src/tint/utils/containers/hashmap.h"
#include "src/tint/utils/containers/vector.h"
#include "src/tint/utils/ice/ice.h"

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

namespace tint::core::ir::transform {
namespace {

/// PIMPL state for the transform.
struct State {
    /// The IR module.
    core::ir::Module& ir;

    /// The transform config.
    const GuardOperandsAndResultsConfig& config;

    /// The IR builder.
    core::ir::Builder b{ir};

    /// The type manager.
    core::type::Manager& ty{ir.Types()};

    using ZeroCache = Hashmap<const core::type::Type*, core::ir::InstructionResult*, 8>;

    /// Process the module.
    void Process() {
        for (auto& fn : ir.functions) {
            ProcessFunction(fn);
        }
    }

    /// Process a single function.
    /// @param fn the function to process
    void ProcessFunction(core::ir::Function* fn) {
        // Find all of the operands and results that need guarding.
        Vector<core::ir::Usage, 16> operands_to_guard;
        Vector<core::ir::Instruction*, 16> results_to_guard;
        core::ir::Traverse(fn->Block(), [&](core::ir::Instruction* inst) {
            CollectGuards(inst, operands_to_guard, results_to_guard);
        });
        if (operands_to_guard.IsEmpty() && results_to_guard.IsEmpty()) {
            return;
        }

        // Add guards to operands and results that we found above.
        ZeroCache zero_cache;
        for (auto usage : operands_to_guard) {
            auto* inst = usage.instruction;
            auto* operand = inst->Operand(usage.operand_index);
            b.InsertBefore(inst, [&] {
                inst->SetOperand(usage.operand_index, GuardValue(fn, zero_cache, operand));
            });
        }
        for (auto* inst : results_to_guard) {
            auto* result = inst->DetachResult();
            auto* orig_result = b.InstructionResult(result->Type());
            inst->SetResult(orig_result);
            b.InsertAfter(inst, [&] {  //
                GuardValue(fn, zero_cache, orig_result, result);
            });
        }
    }

    /// Collect operands and results of @p inst that should be guarded with a non-constant zero.
    void CollectGuards(core::ir::Instruction* inst,
                       Vector<core::ir::Usage, 16>& operands_to_guard,
                       Vector<core::ir::Instruction*, 16>& results_to_guard) {
        tint::Switch(
            inst,
            [&](core::ir::Convert* convert) {
                if (!config.nontrivial_numeric_convert_results) {
                    return;
                }
                auto* res_ty = convert->Result()->Type();
                auto* arg_ty = convert->Args()[core::ir::Convert::kValueOperandOffset]->Type();
                // Skip identity conversions, non-scalar/vector conversions, and same-bitwidth
                // integer conversions (i32 <-> u32).
                bool same_width_int =
                    res_ty->IsIntegerScalarOrVector() && arg_ty->IsIntegerScalarOrVector() &&
                    res_ty->DeepestElement()->Size() == arg_ty->DeepestElement()->Size();
                if (res_ty != arg_ty && res_ty->IsAnyOf<core::type::Scalar, core::type::Vector>() &&
                    !same_width_int &&
                    res_ty->DeepestElement()
                        ->IsAnyOf<core::type::F32, core::type::F16, core::type::I32,
                                  core::type::U32>()) {
                    results_to_guard.Push(convert);
                }
            },
            [&](core::ir::CoreBinary* binary) {
                if (!config.u32_div_mod_lhs_operands) {
                    return;
                }
                if ((binary->Op() == core::BinaryOp::kDivide ||
                     binary->Op() == core::BinaryOp::kModulo) &&
                    binary->LHS()->Type()->DeepestElement()->Is<core::type::U32>()) {
                    operands_to_guard.Push({binary, core::ir::CoreBinary::kLhsOperandOffset});
                }
            },
            [&](core::ir::Construct* construct) {
                if (config.subgroup_matrix_operands &&
                    construct->Result()->Type()->Is<core::type::SubgroupMatrix>() &&
                    construct->Args().size() == 1) {
                    operands_to_guard.Push({construct, 0});
                }
            },
            [&](core::ir::CoreBuiltinCall* builtin) {
                switch (builtin->Func()) {
                    case core::BuiltinFn::kBitcast: {
                        auto* res_ty = builtin->Result()->Type();
                        auto* arg_ty = builtin->Args()[0]->Type();
                        // Guard the integer input of int->float bitcasts.
                        if (config.int_to_float_bitcast_operands &&
                            arg_ty->DeepestElement()->IsAnyOf<core::type::I32, core::type::U32>() &&
                            res_ty->DeepestElement()->IsAnyOf<core::type::F32, core::type::F16>()) {
                            operands_to_guard.Push(
                                {builtin, core::ir::CoreBuiltinCall::kArgsOperandOffset + 0});
                        }
                        // Guard the integer result of f16->int bitcasts.
                        if (config.f16_to_int_bitcast_results &&
                            arg_ty->DeepestElement()->Is<core::type::F16>() &&
                            res_ty->DeepestElement()->IsAnyOf<core::type::I32, core::type::U32>()) {
                            results_to_guard.Push(builtin);
                        }
                        break;
                    }
                    case core::BuiltinFn::kPack2X16Float:
                    case core::BuiltinFn::kUnpack2X16Float:
                    case core::BuiltinFn::kUnpack2X16Snorm:
                    case core::BuiltinFn::kUnpack2X16Unorm:
                    case core::BuiltinFn::kUnpack4X8Snorm:
                    case core::BuiltinFn::kUnpack4X8Unorm:
                    case core::BuiltinFn::kQuantizeToF16:
                        if (config.pack_unpack_and_quantize_results) {
                            results_to_guard.Push(builtin);
                        }
                        break;
                    case core::BuiltinFn::kCountOneBits:
                        if (config.count_one_bits_results) {
                            results_to_guard.Push(builtin);
                        }
                        break;
                    case core::BuiltinFn::kSubgroupMatrixScalarAdd:
                    case core::BuiltinFn::kSubgroupMatrixScalarSubtract:
                    case core::BuiltinFn::kSubgroupMatrixScalarMultiply:
                    case core::BuiltinFn::kSubgroupMatrixLoad:
                    case core::BuiltinFn::kSubgroupMatrixStore:
                        if (config.subgroup_matrix_operands) {
                            operands_to_guard.Push(
                                {builtin, core::ir::CoreBuiltinCall::kArgsOperandOffset + 1});
                        }
                        break;
                    default:
                        break;
                }
            });
    }

    /// Lazily extract and cache a non-constant zero of type @p type at the top of @p fn so it
    /// dominates every guarded instruction.
    core::ir::InstructionResult* GetZero(core::ir::Function* fn,
                                         ZeroCache& cache,
                                         const core::type::Type* type) {
        return cache.GetOrAdd(type, [&] {
            core::ir::Value* val = nullptr;
            if (type->Is<core::type::U32>()) {
                b.InsertBefore(fn->Block()->Front(), [&] {
                    val = config.immediate_data_layout.GetValue(
                        b, core::InternalImmediate::kNonConstantZero);
                });
            } else if (type->Is<core::type::I32>()) {
                auto* zu = GetZero(fn, cache, ty.u32());
                b.InsertAfter(zu->Instruction(), [&] {  //
                    val = b.Bitcast(ty.i32(), zu);
                });
            } else if (type->Is<core::type::U16>()) {
                // Backends that support f16 also support u16.
                ir.properties.Add(core::ir::Property::kAllow16BitIntegers);
                auto* zu = GetZero(fn, cache, ty.u32());
                b.InsertAfter(zu->Instruction(), [&] {  //
                    val = b.Convert(ty.u16(), zu);
                });
            } else if (auto* vec = type->As<core::type::Vector>()) {
                auto* scalar = GetZero(fn, cache, vec->Type());
                b.InsertAfter(scalar->Instruction(), [&] {
                    Vector<core::ir::Value*, 4> elems;
                    elems.Resize(vec->Width(), scalar);
                    val = b.Construct(vec, std::move(elems));
                });
            } else {
                TINT_IR_UNREACHABLE(ir) << "unexpected zero type: " << type->FriendlyName();
            }
            return val->As<core::ir::InstructionResult>();
        });
    }

    /// Guard @p value by bitwise-ORing it with a non-constant zero of matching type, bitcasting
    /// through an integer type for floating-point values. If @p dst is non-null, it is used as the
    /// result of the final guard instruction.
    core::ir::Value* GuardValue(core::ir::Function* fn,
                                ZeroCache& cache,
                                core::ir::Value* value,
                                core::ir::InstructionResult* dst = nullptr) {
        auto* type = value->Type();
        auto* elem_ty = type->DeepestElement();
        if (elem_ty->IsAnyOf<core::type::U32, core::type::I32>()) {
            auto* zero = GetZero(fn, cache, type);
            return dst ? b.OrReplaceResult(dst, value, zero) : b.Or(value, zero);
        }
        if (elem_ty->IsAnyOf<core::type::F32, core::type::F16>()) {
            // Bitcast floating point types to integer types of the same bitwidth, OR with a
            // non-constant zero, and cast back to float.
            const core::type::Type* int_elem_ty =
                elem_ty->Is<core::type::F32>() ? static_cast<const core::type::Type*>(ty.u32())
                                               : static_cast<const core::type::Type*>(ty.u16());
            auto* int_ty = ty.MatchWidth(int_elem_ty, type);
            auto* zero = GetZero(fn, cache, int_ty);
            auto* bits = b.Bitcast(int_ty, value);
            auto* ored = b.Or(bits, zero);
            return dst ? b.BitcastReplaceResult(dst, ored) : b.Bitcast(type, ored);
        }
        TINT_IR_UNREACHABLE(ir) << "unexpected guarded type: " << type->FriendlyName();
    }
};

}  // namespace

Result<SuccessType> GuardOperandsAndResults(Module& ir,
                                            const GuardOperandsAndResultsConfig& config) {
    AssertValid(ir, "before core.GuardOperandsAndResults");

    if (!config.AnyEnabled()) {
        return Success;
    }

    if (!config.immediate_data_layout.HasImmediate(core::InternalImmediate::kNonConstantZero)) {
        return Failure("GuardOperandsAndResults requires kNonConstantZero immediate data");
    }

    State{ir, config}.Process();

    return Success;
}

}  // namespace tint::core::ir::transform
