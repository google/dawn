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

#include "src/tint/lang/core/ir/transform/polyfill_bool_vector_dynamic_loads.h"

#include <cstdint>

#include "src/tint/lang/core/fluent_types.h"
#include "src/tint/lang/core/ir/builder.h"
#include "src/tint/lang/core/ir/load_vector_element.h"
#include "src/tint/lang/core/ir/module.h"
#include "src/tint/lang/core/ir/validator/validate.h"
#include "src/tint/lang/core/type/memory_view.h"
#include "src/tint/lang/core/type/vector.h"

namespace tint::core::ir::transform {

namespace {

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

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
        Vector<core::ir::Access*, 8> accesses;
        Vector<core::ir::LoadVectorElement*, 8> vector_loads;
        for (auto* inst : ir.Instructions()) {
            if (auto* access = inst->As<core::ir::Access>(); access && ShouldReplace(access)) {
                accesses.Push(access);
            } else if (auto* load = inst->As<core::ir::LoadVectorElement>();
                       load && ShouldReplace(load)) {
                vector_loads.Push(load);
            }
        }

        for (auto* access : accesses) {
            b.InsertBefore(access, [&] {
                ReplaceWithSelectChain(access->Object(), access->Indices()[0],
                                       access->DetachResult());
            });
            access->Destroy();
        }

        // Load the whole vector, then select the element from the loaded value.
        for (auto* load : vector_loads) {
            b.InsertBefore(load, [&] {
                auto* vec = b.Load(load->From())->Result();
                ReplaceWithSelectChain(vec, load->Index(), load->DetachResult());
            });
            load->Destroy();
        }
    }

    /// @returns true if @p access reads an element of a boolean vector value with a non-constant
    /// index.
    bool ShouldReplace(core::ir::Access* access) {
        auto indices = access->Indices();
        return access->Object()->Type()->IsBoolVector() && indices.size() == 1 &&
               !indices[0]->Is<core::ir::Constant>();
    }

    /// @returns true if @p load reads an element of a boolean vector variable with a non-constant
    /// index.
    bool ShouldReplace(core::ir::LoadVectorElement* load) {
        auto* mv = load->From()->Type()->As<core::type::MemoryView>();
        return mv && mv->StoreType()->IsBoolVector() && !load->Index()->Is<core::ir::Constant>();
    }

    /// Replaces `vec[index]` with a chain of selects over constant-index reads, writing the final
    /// result to @p result.
    /// Out-of-bounds indices return vec[0].
    /// For example, if `vec` is a vec3, `vec[index]` will become:
    ///   index == 2 ? vec[2] : (index == 1 ? vec[1] : vec[0])
    void ReplaceWithSelectChain(core::ir::Value* vec,
                                core::ir::Value* raw_index,
                                core::ir::InstructionResult* result) {
        uint32_t width = vec->Type()->As<core::type::Vector>()->Width();
        auto* index = b.InsertConvertIfNeeded(ty.u32(), raw_index);

        core::ir::Value* chain = b.Access<bool>(vec, 0_u);
        for (uint32_t i = 1; i < width; ++i) {
            auto* elem = b.Access<bool>(vec, u32(i));
            auto* cond = b.Equal(index, u32(i));
            auto* dst = (i + 1 == width) ? result : b.InstructionResult(ty.bool_());
            chain = b.CallReplaceResult(dst, core::BuiltinFn::kSelect, chain, elem, cond);
        }
    }
};

}  // namespace

Result<SuccessType> PolyfillBoolVectorDynamicLoads(core::ir::Module& ir) {
    AssertValid(ir, "before core.PolyfillBoolVectorDynamicLoads");

    State{ir}.Process();

    return Success;
}

}  // namespace tint::core::ir::transform
