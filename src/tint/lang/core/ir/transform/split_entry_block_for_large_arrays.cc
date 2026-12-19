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

#include "src/tint/lang/core/ir/transform/split_entry_block_for_large_arrays.h"

#include "src/tint/lang/core/ir/builder.h"
#include "src/tint/lang/core/ir/if.h"
#include "src/tint/lang/core/ir/module.h"
#include "src/tint/lang/core/ir/traverse.h"
#include "src/tint/lang/core/ir/validator/validate.h"
#include "src/tint/lang/core/type/array.h"
#include "src/tint/lang/core/type/pointer.h"
#include "src/tint/lang/core/type/struct.h"
#include "src/tint/lang/core/type/void.h"

using namespace tint::core::number_suffixes;  // NOLINT

namespace tint::core::ir::transform {

namespace {

/// Smaller arrays have not been observed to trigger the bug.
constexpr uint64_t kMinArrayBytes = 256;

/// @returns true if @p type is, or is a structure containing, a large fixed-size array
bool HasLargeArray(const core::type::Type* type) {
    if (auto* arr = type->As<core::type::Array>()) {
        return arr->ConstantCount() && arr->Size() >= kMinArrayBytes;
    }
    if (auto* str = type->As<core::type::Struct>()) {
        for (auto* member : str->Members()) {
            if (HasLargeArray(member->Type())) {
                return true;
            }
        }
    }
    return false;
}

/// @returns true if @p inst is a `function` or `private` variable containing a large array
bool IsLargeLocalVar(const Instruction* inst) {
    auto* var = inst->As<Var>();
    if (!var) {
        return false;
    }
    auto* ptr = var->Result()->Type()->As<core::type::Pointer>();
    auto space = ptr->AddressSpace();
    return (space == AddressSpace::kFunction || space == AddressSpace::kPrivate) &&
           HasLargeArray(ptr->StoreType());
}

/// @returns true if the module declares any large `function` or `private` array
bool HasLargeLocalArray(Module& ir) {
    for (auto* inst : *ir.root_block) {
        if (IsLargeLocalVar(inst)) {
            return true;
        }
    }
    bool found = false;
    for (auto* fn : ir.functions) {
        Traverse(fn->Block(), [&](Instruction* inst) {
            if (IsLargeLocalVar(inst)) {
                found = true;
            }
        });
        if (found) {
            return true;
        }
    }
    return false;
}

}  // namespace

Result<SuccessType> SplitEntryBlockForLargeArrays(
    Module& ir,
    const SplitEntryBlockForLargeArraysConfig& config) {
    AssertValid(ir, "before core.SplitEntryBlockForLargeArrays");

    if (!config.immediate_data_layout.HasImmediate(InternalImmediate::kNonConstantZero)) {
        return Failure("SplitEntryBlockForLargeArrays requires kNonConstantZero immediate data");
    }

    if (!HasLargeLocalArray(ir)) {
        return Success;
    }

    Builder b{ir};
    for (auto* fn : ir.functions) {
        if (!fn->IsEntryPoint()) {
            continue;
        }
        b.InsertBefore(fn->Block()->Front(), [&] {
            auto* zero =
                config.immediate_data_layout.GetValue(b, InternalImmediate::kNonConstantZero);
            auto* if_inst = b.If(b.NotEqual(zero, 0_u));
            b.Append(if_inst->True(), [&] {
                if (fn->ReturnType()->Is<core::type::Void>()) {
                    b.Return(fn);
                } else {
                    b.Return(fn, b.Zero(fn->ReturnType()));
                }
            });
        });
    }

    return Success;
}

}  // namespace tint::core::ir::transform
