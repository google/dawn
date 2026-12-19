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

#include "src/tint/lang/core/ir/transform/wrap_large_array_variables.h"

#include <utility>

#include "src/tint/lang/core/ir/access.h"
#include "src/tint/lang/core/ir/builder.h"
#include "src/tint/lang/core/ir/constant.h"
#include "src/tint/lang/core/ir/let.h"
#include "src/tint/lang/core/ir/load.h"
#include "src/tint/lang/core/ir/load_vector_element.h"
#include "src/tint/lang/core/ir/module.h"
#include "src/tint/lang/core/ir/traverse.h"
#include "src/tint/lang/core/ir/undef.h"
#include "src/tint/lang/core/ir/validator/validate.h"
#include "src/tint/lang/core/ir/var.h"
#include "src/tint/lang/core/type/array.h"
#include "src/tint/lang/core/type/matrix.h"
#include "src/tint/lang/core/type/pointer.h"
#include "src/tint/lang/core/type/struct.h"
#include "src/tint/utils/containers/hashmap.h"
#include "src/tint/utils/containers/vector.h"

using namespace tint::core::number_suffixes;  // NOLINT

namespace tint::core::ir::transform {

namespace {

/// Smaller arrays are not affected by the driver bug.
constexpr uint64_t kMaxUnwrappedArrayBytes = 128;

/// @returns true if @p ptr is only ever read from.
bool IsReadOnly(const Value* ptr) {
    for (const auto& use : ptr->UsagesUnsorted()) {
        auto* inst = use->instruction;
        if (inst->IsAnyOf<Load, LoadVectorElement>()) {
            continue;
        }
        if (auto* access = inst->As<Access>()) {
            if (use->operand_index == Access::kObjectOperandOffset &&
                IsReadOnly(access->Result())) {
                continue;
            }
        }
        if (auto* let = inst->As<Let>()) {
            if (IsReadOnly(let->Result())) {
                continue;
            }
        }
        return false;
    }
    return true;
}

/// @returns true if @p type is or contains a matrix.
bool ContainsMatrix(const core::type::Type* type) {
    if (type->Is<core::type::Matrix>()) {
        return true;
    }
    if (auto* arr = type->As<core::type::Array>()) {
        return ContainsMatrix(arr->ElemType());
    }
    if (auto* str = type->As<core::type::Struct>()) {
        for (auto* member : str->Members()) {
            if (ContainsMatrix(member->Type())) {
                return true;
            }
        }
    }
    return false;
}

/// @returns true if @p var is a large function- or private-scope array affected by the driver bug.
bool ShouldWrap(const Var* var) {
    auto* ptr = var->Result()->Type()->As<core::type::Pointer>();
    if (!ptr) {
        return false;
    }
    auto space = ptr->AddressSpace();
    if (space != AddressSpace::kFunction && space != AddressSpace::kPrivate) {
        return false;
    }
    auto* arr = ptr->StoreType()->As<core::type::Array>();
    if (!arr || !arr->ConstantCount()) {
        return false;
    }
    if (arr->Size() <= kMaxUnwrappedArrayBytes) {
        return false;
    }
    // Arrays of structs and matrices are not affected by the driver bug, and wrapping matrix
    // arrays in a struct triggers a separate Adreno layout miscompile for 3-row matrices.
    if (arr->ElemType()->Is<core::type::Struct>() || ContainsMatrix(arr->ElemType())) {
        return false;
    }
    // Leave read-only constant arrays unwrapped so the driver can keep them in constant memory.
    if (var->Initializer() && var->Initializer()->Is<Constant>() && IsReadOnly(var->Result())) {
        return false;
    }
    return true;
}

void Run(Module& ir) {
    Vector<Var*, 8> vars_to_wrap;
    for (auto* inst : *ir.root_block) {
        if (auto* var = inst->As<Var>(); var && ShouldWrap(var)) {
            vars_to_wrap.Push(var);
        }
    }
    for (auto* fn : ir.functions) {
        Traverse(fn->Block(), [&](Instruction* inst) {
            if (auto* var = inst->As<Var>(); var && ShouldWrap(var)) {
                vars_to_wrap.Push(var);
            }
        });
    }

    if (vars_to_wrap.IsEmpty()) {
        return;
    }

    Builder b{ir};
    core::type::Manager& ty{ir.Types()};
    Hashmap<const core::type::Array*, const core::type::Struct*, 4> wrapper_structs;

    for (auto* var : vars_to_wrap) {
        auto* ptr = var->Result()->Type()->As<core::type::Pointer>();
        auto* arr = ptr->StoreType()->As<core::type::Array>();

        auto* wrapper_struct = wrapper_structs.GetOrAdd(arr, [&] {
            auto struct_name = ir.symbols.New("tint_array_wrapper");
            auto member_name = ir.symbols.Register("inner");
            return ty.Struct(struct_name, {{member_name, arr}});
        });

        auto* new_var = b.Var(ty.ptr(ptr->AddressSpace(), wrapper_struct, ptr->Access()));
        if (auto name = ir.NameOf(var)) {
            ir.SetName(new_var, name);
        }
        var->ReplaceWith(new_var);

        if (auto* init = var->Initializer()) {
            if (init->Is<Undef>()) {
                new_var->SetInitializer(b.Undef(wrapper_struct));
            } else if (auto* c = init->As<Constant>()) {
                new_var->SetInitializer(b.Composite(wrapper_struct, Vector{c->Value()}));
            } else {
                // Initialize the array with a separate store rather than constructing the wrapper
                // from it, as Qualcomm drivers also mishandle nested aggregate constructors.
                new_var->SetInitializer(b.Undef(wrapper_struct));
                b.InsertAfter(new_var, [&] {
                    auto* access = b.Access(ptr, new_var, 0_u);
                    b.Store(access, init);
                });
            }
        }

        var->Result()->ForEachUseSorted([&](Usage use) {
            if (auto* access = use.instruction->As<Access>();
                access && use.operand_index == Access::kObjectOperandOffset) {
                Vector<Value*, 4> operands;
                operands.Push(new_var->Result());
                operands.Push(b.Constant(0_u));
                for (auto* idx : access->Indices()) {
                    operands.Push(idx);
                }
                access->SetOperands(std::move(operands));
                return;
            }
            Value* access = nullptr;
            b.InsertBefore(use.instruction, [&] { access = b.Access(ptr, new_var, 0_u); });
            use.instruction->SetOperand(use.operand_index, access);
        });

        var->Destroy();
    }
}

}  // namespace

Result<SuccessType> WrapLargeArrayVariables(Module& ir) {
    AssertValid(ir, "before core.WrapLargeArrayVariables");

    Run(ir);

    return Success;
}

}  // namespace tint::core::ir::transform
