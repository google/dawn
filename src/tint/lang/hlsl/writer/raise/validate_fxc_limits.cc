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

#include "src/tint/lang/hlsl/writer/raise/validate_fxc_limits.h"

#include <cstdint>
#include <string>
#include <string_view>

#include "src/tint/lang/core/enums.h"
#include "src/tint/lang/core/ir/block.h"
#include "src/tint/lang/core/ir/control_instruction.h"
#include "src/tint/lang/core/ir/function.h"
#include "src/tint/lang/core/ir/let.h"
#include "src/tint/lang/core/ir/module.h"
#include "src/tint/lang/core/ir/validator/validate.h"
#include "src/tint/lang/core/ir/var.h"
#include "src/tint/lang/core/type/array.h"
#include "src/tint/lang/core/type/atomic.h"
#include "src/tint/lang/core/type/matrix.h"
#include "src/tint/lang/core/type/pointer.h"
#include "src/tint/lang/core/type/scalar.h"
#include "src/tint/lang/core/type/struct.h"
#include "src/tint/lang/core/type/vector.h"
#include "src/tint/lang/core/type/void.h"
#include "src/tint/utils/containers/hashmap.h"
#include "src/tint/utils/rtti/switch.h"
#include "src/utils/saturating.h"

namespace tint::hlsl::writer::raise {
namespace {

constexpr std::string_view kCompositeError = "FXC composite scalar limit exceeded";

struct State {
    /// The IR module.
    core::ir::Module& ir;

    /// Memoized scalar counts per type.
    Hashmap<const core::type::Type*, dawn::Saturating<uint64_t>, 16> scalar_counts_{};

    /// Running shader-wide FXC scalar slot count (including per-declaration overhead).
    dawn::Saturating<uint64_t> total_scalar_slots_ = 0;

    /// Validates the module against FXC scalar limits.
    Result<SuccessType> Validate() {
        TINT_CHECK_RESULT(ValidateRootBlock());

        for (auto func : ir.functions) {
            TINT_CHECK_RESULT(ValidateFunction(func));
        }

        return Success;
    }

    /// Computes the number of scalar components in @p type using overflow-safe arithmetic.
    /// Returns 0 for non-scalar resource types (void, textures, samplers, buffers, etc.).
    dawn::Saturating<uint64_t> CountScalars(const core::type::Type* type) {
        if (!type) {
            return 0;
        }
        return scalar_counts_.GetOrAdd(type, [&]() -> dawn::Saturating<uint64_t> {
            return tint::Switch(
                type,                                                                        //
                [&](const core::type::Scalar*) -> dawn::Saturating<uint64_t> { return 1; },  //
                [&](const core::type::Atomic*) -> dawn::Saturating<uint64_t> { return 1; },  //
                [&](const core::type::Vector* vec) -> dawn::Saturating<uint64_t> {
                    return vec->Width();
                },
                [&](const core::type::Matrix* mat) -> dawn::Saturating<uint64_t> {
                    return dawn::Saturating<uint64_t>(mat->Columns()) * mat->Rows();
                },
                [&](const core::type::Array* arr) -> dawn::Saturating<uint64_t> {
                    auto elem_count = arr->ConstantCount();
                    if (!elem_count.has_value()) {
                        return 0;
                    }
                    return dawn::Saturating<uint64_t>(*elem_count) * CountScalars(arr->ElemType());
                },
                [&](const core::type::Struct* str) -> dawn::Saturating<uint64_t> {
                    dawn::Saturating<uint64_t> sum = 0;
                    for (auto* member : str->Members()) {
                        sum += CountScalars(member->Type());
                    }
                    return sum;
                },
                [&](Default) -> dawn::Saturating<uint64_t> { return 0; });
        });
    }

    /// Accounts for a single FXC scalar-bearing declaration and checks the shader-wide limit.
    Result<SuccessType> AccountForDeclarationScalars(dawn::Saturating<uint64_t> num_scalars) {
        if (num_scalars == 0) {
            return Success;
        }

        total_scalar_slots_ += num_scalars + kFxcVarScalarOverhead;
        if (total_scalar_slots_ > kMaxFxcShaderScalars) {
            return Failure("FXC shader-wide scalar limit exceeded (" +
                           std::to_string(static_cast<uint64_t>(total_scalar_slots_)) + " > " +
                           std::to_string(kMaxFxcShaderScalars) + ")");
        }
        return Success;
    }

    /// Validates a single declaration's type against @p max_scalars and the shader-wide budget.
    Result<SuccessType> ValidateDeclaration(const core::type::Type* type,
                                            uint64_t max_scalars,
                                            std::string_view limit_name) {
        dawn::Saturating<uint64_t> num_scalars = CountScalars(type);
        if (num_scalars > max_scalars) {
            return Failure(std::string(limit_name) + " (" +
                           std::to_string(static_cast<uint64_t>(num_scalars)) + " > " +
                           std::to_string(max_scalars) + ")");
        }
        return AccountForDeclarationScalars(num_scalars);
    }

    /// Validates module-scope declarations.
    Result<SuccessType> ValidateRootBlock() {
        for (auto* inst : *ir.root_block) {
            TINT_CHECK_RESULT(tint::Switch(
                inst,
                [&](const core::ir::Var* var) -> Result<SuccessType> {
                    auto* ptr_type = var->Result()->Type()->As<core::type::Pointer>();
                    if (!ptr_type) {
                        // Non-pointer globals (e.g. ByteAddressBuffer) do not occupy FXC scalar
                        // slots.
                        return Success;
                    }

                    switch (ptr_type->AddressSpace()) {
                        case core::AddressSpace::kPrivate:
                            return ValidateDeclaration(
                                ptr_type->StoreType(), kMaxFxcPrivateVarScalars,
                                "FXC private variable scalar limit exceeded");
                        case core::AddressSpace::kWorkgroup:
                        case core::AddressSpace::kUniform:
                            return AccountForDeclarationScalars(
                                CountScalars(ptr_type->StoreType()));
                        case core::AddressSpace::kStorage:
                        case core::AddressSpace::kHandle:
                        default:
                            // Storage buffers and resource handles do not occupy FXC scalar slots.
                            return Success;
                    }
                },
                [&](const core::ir::Let* let) -> Result<SuccessType> {
                    TINT_IR_ASSERT(
                        ir, ir.properties.Contains(core::ir::Property::kAllowModuleScopeLets));
                    auto* value_type = let->Result()->Type();
                    if (!value_type || value_type->Is<core::type::Pointer>()) {
                        return Success;
                    }
                    return ValidateDeclaration(value_type, kMaxFxcCompositeScalars,
                                               "FXC static const scalar limit exceeded");
                },
                [&](Default) -> Result<SuccessType> { return Success; }));
        }
        return Success;
    }

    /// Validates a function's return type, parameters, and body declarations.
    Result<SuccessType> ValidateFunction(const core::ir::Function* func) {
        if (auto* return_type = func->ReturnType();
            return_type && !return_type->Is<core::type::Void>()) {
            TINT_CHECK_RESULT(
                ValidateDeclaration(return_type, kMaxFxcCompositeScalars, kCompositeError));
        }

        for (auto* param : func->Params()) {
            const core::type::Type* param_type = param->Type();
            if (auto* ptr_type = param_type->As<core::type::Pointer>()) {
                if (ptr_type->AddressSpace() == core::AddressSpace::kStorage ||
                    ptr_type->AddressSpace() == core::AddressSpace::kHandle) {
                    continue;
                }
                param_type = ptr_type->StoreType();
            }
            TINT_CHECK_RESULT(
                ValidateDeclaration(param_type, kMaxFxcCompositeScalars, kCompositeError));
        }

        return ValidateBlock(func->Block());
    }

    /// Recursively validates all `var` and `let` declarations in @p block and nested blocks.
    /// This pass runs on lowered Tint IR right before `hlsl::writer::Printer`: `ValueToLet` has
    /// already materialized multi-use and non-inlinable expressions into `let` instructions, and
    /// all other expression instructions (`add`, `load`, `access`, `construct`, etc.) are inlined
    /// by the printer rather than emitting HLSL variables.
    Result<SuccessType> ValidateBlock(const core::ir::Block* block) {
        TINT_IR_ASSERT(ir, block);

        for (auto* inst : *block) {
            TINT_CHECK_RESULT(tint::Switch(
                inst,
                [&](const core::ir::Var* var) -> Result<SuccessType> {
                    auto* ptr_type = var->Result()->Type()->As<core::type::Pointer>();
                    if (!ptr_type) {
                        return Success;
                    }
                    return ValidateDeclaration(ptr_type->StoreType(), kMaxFxcCompositeScalars,
                                               kCompositeError);
                },
                [&](const core::ir::Let* let) -> Result<SuccessType> {
                    auto* value_type = let->Result()->Type();
                    if (!value_type || value_type->Is<core::type::Pointer>()) {
                        return Success;
                    }
                    return ValidateDeclaration(value_type, kMaxFxcCompositeScalars,
                                               kCompositeError);
                },
                [&](const core::ir::ControlInstruction* control) -> Result<SuccessType> {
                    Result<SuccessType> result = Success;
                    control->ForeachBlock([&](const core::ir::Block* sub_block) {
                        if (result == Success) {
                            result = ValidateBlock(sub_block);
                        }
                    });
                    return result;
                },
                [&](Default) -> Result<SuccessType> { return Success; }));
        }
        return Success;
    }
};

}  // namespace

Result<SuccessType> ValidateFxcLimits(core::ir::Module& ir) {
    core::ir::AssertValid(ir, "before hlsl.ValidateFxcLimits");

    return State{ir}.Validate();
}

}  // namespace tint::hlsl::writer::raise
