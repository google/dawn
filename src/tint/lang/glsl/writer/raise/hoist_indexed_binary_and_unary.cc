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

#include "src/tint/lang/glsl/writer/raise/hoist_indexed_binary_and_unary.h"

#include "src/tint/lang/core/ir/access.h"
#include "src/tint/lang/core/ir/builder.h"
#include "src/tint/lang/core/ir/constant.h"
#include "src/tint/lang/core/ir/core_binary.h"
#include "src/tint/lang/core/ir/core_unary.h"
#include "src/tint/lang/core/ir/instruction_result.h"
#include "src/tint/lang/core/ir/let.h"
#include "src/tint/lang/core/ir/module.h"
#include "src/tint/lang/core/ir/traverse.h"
#include "src/tint/lang/core/ir/validator/validate.h"
#include "src/tint/lang/core/type/vector.h"
#include "src/tint/utils/containers/vector.h"

namespace tint::glsl::writer::raise {
namespace {

/// State for the transform.
struct State {
    /// The IR module.
    core::ir::Module& ir;

    /// The IR builder.
    core::ir::Builder b{ir};

    /// Process the module.
    void Process() {
        Vector<core::ir::Access*, 16> worklist;
        for (auto* func : ir.functions) {
            core::ir::Traverse(func->Block(),
                               [&](core::ir::Access* access) { worklist.Push(access); });
        }

        for (auto* access : worklist) {
            auto* obj_res = access->Object()->As<core::ir::InstructionResult>();
            if (!obj_res) {
                continue;
            }
            auto* obj_inst = obj_res->Instruction();
            if (!obj_inst || !obj_inst->IsAnyOf<core::ir::CoreBinary, core::ir::CoreUnary>()) {
                continue;
            }

            // Constant-indexed vector accesses are emitted as `.x`/`.y`/`.z`/`.w` component
            // swizzles rather than `[...]` subscripts, which are not affected by the driver bug.
            if (obj_res->Type()->Is<core::type::Vector>() &&
                access->Indices()[0]->Is<core::ir::Constant>()) {
                continue;
            }

            PutInLet(obj_res);
        }
    }

    /// Places @p value into a new `let` instruction immediately after its defining instruction.
    void PutInLet(core::ir::InstructionResult* value) {
        auto* let = b.Let(value->Type());
        value->ReplaceAllUsesWith(let->Result());
        let->SetValue(value);
        let->InsertAfter(value->Instruction());
        if (auto name = ir.NameOf(value); name.IsValid()) {
            ir.SetName(let->Result(), name);
            ir.ClearName(value);
        }
    }
};

}  // namespace

Result<SuccessType> HoistIndexedBinaryAndUnary(core::ir::Module& ir) {
    core::ir::AssertValid(ir, "before glsl.HoistIndexedBinaryAndUnary");

    State{ir}.Process();

    return Success;
}

}  // namespace tint::glsl::writer::raise
