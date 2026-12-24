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

#include "src/tint/lang/spirv/writer/raise/polyfill_storage_aggregate_load.h"

#include "src/tint/lang/core/ir/builder.h"
#include "src/tint/lang/core/ir/load.h"
#include "src/tint/lang/core/ir/module.h"
#include "src/tint/lang/core/ir/validator/validate.h"
#include "src/tint/lang/core/type/array.h"
#include "src/tint/lang/core/type/pointer.h"
#include "src/tint/lang/core/type/struct.h"
#include "src/tint/utils/containers/vector.h"

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

namespace tint::spirv::writer::raise {

namespace {

/// PIMPL state for the transform.
struct State {
    /// The IR module.
    core::ir::Module& ir;

    /// The IR builder.
    core::ir::Builder b{ir};

    /// The type manager.
    core::type::Manager& ty{ir.Types()};

    /// Process the module.
    void Process() {
        Vector<core::ir::Load*, 8> worklist;
        for (auto* inst : ir.Instructions()) {
            if (auto* load = inst->As<core::ir::Load>()) {
                if (ShouldReplace(load)) {
                    worklist.Push(load);
                }
            }
        }

        for (auto* load : worklist) {
            Replace(load);
        }
    }

    /// @returns true if @p load loads a struct, or an array that contains structs, from a storage
    /// buffer.
    bool ShouldReplace(core::ir::Load* load) {
        auto* ptr = load->From()->Type()->As<core::type::Pointer>();
        if (!ptr || ptr->AddressSpace() != core::AddressSpace::kStorage) {
            return false;
        }
        if (auto* arr = ptr->StoreType()->As<core::type::Array>()) {
            return ContainsStruct(arr);
        }
        return ptr->StoreType()->Is<core::type::Struct>();
    }

    /// Replace @p load with a copy to a function-scope var, and a load of that var.
    void Replace(core::ir::Load* load) {
        b.InsertBefore(load, [&] {
            auto* type = load->Result()->Type();
            auto* var = b.Var(ty.ptr<function>(type));
            Vector<core::ir::Value*, 4> indices;
            Copy(var->Result(), load->From(), indices, type);
            b.LoadWithResult(load->DetachResult(), var);
        });
        load->Destroy();
    }

    /// Copy the value of type @p type found at @p indices from @p src to @p dst, without loading
    /// any struct as a whole.
    void Copy(core::ir::Value* dst,
              core::ir::Value* src,
              Vector<core::ir::Value*, 4>& indices,
              const core::type::Type* type) {
        if (auto* str = type->As<core::type::Struct>()) {
            for (auto* member : str->Members()) {
                indices.Push(b.Constant(u32(member->Index())));
                Copy(dst, src, indices, member->Type());
                indices.Pop();
            }
            return;
        }

        // The driver only gets the layout of structs wrong, so other arrays are copied whole.
        if (auto* arr = type->As<core::type::Array>(); arr && ContainsStruct(arr)) {
            auto count = arr->ConstantCount();
            TINT_IR_ASSERT(ir, count);
            b.LoopRange(0_u, u32(*count), 1_u, [&](core::ir::Value* idx) {
                indices.Push(idx);
                Copy(dst, src, indices, arr->ElemType());
                indices.Pop();
            });
            return;
        }

        auto pointer_to = [&](core::ir::Value* object) -> core::ir::Value* {
            if (indices.IsEmpty()) {
                return object;
            }
            auto* ptr = object->Type()->As<core::type::Pointer>();
            return b.Access(ty.ptr(ptr->AddressSpace(), type, ptr->Access()), object, indices);
        };
        auto* from = pointer_to(src);
        b.Store(pointer_to(dst), b.Load(from));
    }

    /// @returns true if the elements of @p arr are structs, at any depth of nested arrays.
    bool ContainsStruct(const core::type::Array* arr) {
        auto* elem = arr->ElemType();
        if (auto* nested = elem->As<core::type::Array>()) {
            return ContainsStruct(nested);
        }
        return elem->Is<core::type::Struct>();
    }
};

}  // namespace

Result<SuccessType> PolyfillStorageAggregateLoad(core::ir::Module& ir) {
    AssertValid(ir, "before spirv.PolyfillStorageAggregateLoad");

    State{ir}.Process();

    return Success;
}

}  // namespace tint::spirv::writer::raise
