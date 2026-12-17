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

#include "src/tint/lang/spirv/writer/raise/disguise_transpose_matrix_multiply.h"

#include <utility>

#include "src/tint/lang/core/fluent_types.h"
#include "src/tint/lang/core/ir/builder.h"
#include "src/tint/lang/core/ir/core_binary.h"
#include "src/tint/lang/core/ir/module.h"
#include "src/tint/lang/core/ir/validator/validate.h"
#include "src/tint/lang/core/type/matrix.h"
#include "src/tint/utils/containers/vector.h"

using namespace tint::core::fluent_types;  // NOLINT

namespace tint::spirv::writer::raise {

namespace {

/// PIMPL state for the transform.
struct State {
    /// The IR module.
    core::ir::Module& ir;

    /// The IR builder.
    core::ir::Builder b{ir};

    /// Process the module.
    void Process() {
        Vector<core::ir::CoreBinary*, 8> worklist;
        for (auto* inst : ir.Instructions()) {
            auto* binary_op = inst->As<core::ir::CoreBinary>();
            if (binary_op && ShouldRewrite(binary_op)) {
                worklist.Push(binary_op);
            }
        }

        for (auto* binary_op : worklist) {
            Rewrite(binary_op);
        }
    }

    /// @returns true if @p binary_op is a matrix-by-matrix multiply where at least one matrix
    /// operand is non-square.
    bool ShouldRewrite(core::ir::CoreBinary* binary_op) {
        if (binary_op->Op() != core::BinaryOp::kMultiply) {
            return false;
        }

        auto* lhs_mat = binary_op->LHS()->Type()->As<core::type::Matrix>();
        auto* rhs_mat = binary_op->RHS()->Type()->As<core::type::Matrix>();
        if (!lhs_mat || !rhs_mat) {
            return false;
        }

        const bool lhs_is_square = lhs_mat->Columns() == lhs_mat->Rows();
        const bool rhs_is_square = rhs_mat->Columns() == rhs_mat->Rows();
        return !lhs_is_square || !rhs_is_square;
    }

    /// Reconstructs the first matrix operand of @p binary_op from its column vectors.
    void Rewrite(core::ir::CoreBinary* binary_op) {
        auto* lhs = binary_op->LHS();
        auto* lhs_mat = lhs->Type()->As<core::type::Matrix>();

        b.InsertBefore(binary_op, [&] {
            Vector<core::ir::Value*, 4> cols;
            for (uint32_t col = 0; col < lhs_mat->Columns(); col++) {
                cols.Push(b.Access(lhs_mat->ColumnType(), lhs, u32(col)));
            }
            auto* reconstructed = b.Construct(lhs_mat, std::move(cols));
            binary_op->SetOperand(core::ir::Binary::kLhsOperandOffset, reconstructed);
        });
    }
};

}  // namespace

Result<SuccessType> DisguiseTransposeMatrixMultiply(core::ir::Module& ir) {
    AssertValid(ir, "before spirv.DisguiseTransposeMatrixMultiply");

    State{ir}.Process();

    return Success;
}

}  // namespace tint::spirv::writer::raise
