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

#include "src/tint/lang/spirv/writer/raise/polyfill_bool_vec_construct.h"

#include <algorithm>
#include <utility>

#include "src/tint/lang/core/ir/builder.h"
#include "src/tint/lang/core/ir/constant.h"
#include "src/tint/lang/core/ir/construct.h"
#include "src/tint/lang/core/ir/module.h"
#include "src/tint/lang/core/ir/validator/validate.h"
#include "src/tint/lang/core/type/vector.h"
#include "src/tint/utils/containers/vector.h"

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
        Vector<core::ir::Construct*, 8> worklist;
        for (auto* inst : ir.Instructions()) {
            if (auto* construct = inst->As<core::ir::Construct>()) {
                if (construct->Result()->Type()->IsBoolVector() && NeedsPolyfill(construct)) {
                    worklist.Push(construct);
                }
            }
        }

        for (auto* construct : worklist) {
            Replace(construct);
        }
    }

    /// @returns true if @p construct has components that are not all the same value, and not all
    /// constants. Splats and constant vectors do not trigger the driver bug.
    bool NeedsPolyfill(core::ir::Construct* construct) {
        auto args = construct->Args();
        if (std::ranges::all_of(
                args, [](core::ir::Value* arg) { return arg->Is<core::ir::Constant>(); })) {
            return false;
        }
        // This is wider than required, since the driver only fails on some combinations of
        // components, but we need allow some false positives to catch all real cases.
        return std::ranges::any_of(args, [&](core::ir::Value* arg) { return arg != args.front(); });
    }

    /// Replaces @p construct with an equivalent integer vector compared against zero.
    void Replace(core::ir::Construct* construct) {
        auto* vec_ty = construct->Result()->Type()->As<core::type::Vector>();
        auto* u32_vec_ty = ty.vec(ty.u32(), vec_ty->Width());

        b.InsertBefore(construct, [&] {
            Vector<core::ir::Value*, 4> args;
            for (auto* arg : construct->Args()) {
                // Arguments may be scalars or smaller vectors.
                args.Push(b.Convert(ty.MatchWidth(ty.u32(), arg->Type()), arg));
            }
            auto* u32_vec = b.Construct(u32_vec_ty, std::move(args));
            b.BinaryReplaceResult(construct->DetachResult(), core::BinaryOp::kNotEqual, u32_vec,
                                  b.Zero(u32_vec_ty));
        });
        construct->Destroy();
    }
};

}  // namespace

Result<SuccessType> PolyfillBoolVecConstruct(core::ir::Module& ir) {
    AssertValid(ir, "before spirv.PolyfillBoolVecConstruct");

    State{ir}.Process();

    return Success;
}

}  // namespace tint::spirv::writer::raise
