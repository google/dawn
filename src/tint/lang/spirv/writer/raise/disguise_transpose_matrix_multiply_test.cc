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

#include "src/tint/lang/core/ir/transform/helper_test.h"
#include "src/tint/lang/core/type/matrix.h"

namespace tint::spirv::writer::raise {
namespace {

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

class SpirvWriter_DisguiseTransposeMatrixMultiplyTest : public core::ir::transform::TransformTest {
  protected:
    void SetUp() override { mod.properties.Add(core::ir::Property::kAllow16BitFloats); }
};

TEST_F(SpirvWriter_DisguiseTransposeMatrixMultiplyTest, NoModify_SquareTimesSquare) {
    auto* lhs = b.FunctionParam("lhs", ty.mat3x3<f32>());
    auto* rhs = b.FunctionParam("rhs", ty.mat3x3<f32>());
    auto* func = b.Function("foo", ty.mat3x3<f32>());
    func->SetParams({lhs, rhs});

    b.Append(func->Block(), [&] {
        auto* result = b.Multiply(lhs, rhs);
        b.Return(func, result);
    });

    auto* expect = R"(
%foo = func(%lhs:mat3x3<f32>, %rhs:mat3x3<f32>):mat3x3<f32> {
  $B1: {
    %4:mat3x3<f32> = mul %lhs, %rhs
    ret %4
  }
}
)";

    Run(DisguiseTransposeMatrixMultiply);

    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_DisguiseTransposeMatrixMultiplyTest, NoModify_MatrixTimesVector) {
    auto* lhs = b.FunctionParam("lhs", ty.mat4x3<f32>());
    auto* rhs = b.FunctionParam("rhs", ty.vec4<f32>());
    auto* func = b.Function("foo", ty.vec3<f32>());
    func->SetParams({lhs, rhs});

    b.Append(func->Block(), [&] {
        auto* result = b.Multiply(lhs, rhs);
        b.Return(func, result);
    });

    auto* expect = R"(
%foo = func(%lhs:mat4x3<f32>, %rhs:vec4<f32>):vec3<f32> {
  $B1: {
    %4:vec3<f32> = mul %lhs, %rhs
    ret %4
  }
}
)";

    Run(DisguiseTransposeMatrixMultiply);

    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_DisguiseTransposeMatrixMultiplyTest, NoModify_VectorTimesMatrix) {
    auto* lhs = b.FunctionParam("lhs", ty.vec3<f32>());
    auto* rhs = b.FunctionParam("rhs", ty.mat4x3<f32>());
    auto* func = b.Function("foo", ty.vec4<f32>());
    func->SetParams({lhs, rhs});

    b.Append(func->Block(), [&] {
        auto* result = b.Multiply(lhs, rhs);
        b.Return(func, result);
    });

    auto* expect = R"(
%foo = func(%lhs:vec3<f32>, %rhs:mat4x3<f32>):vec4<f32> {
  $B1: {
    %4:vec4<f32> = mul %lhs, %rhs
    ret %4
  }
}
)";

    Run(DisguiseTransposeMatrixMultiply);

    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_DisguiseTransposeMatrixMultiplyTest, NoModify_MatrixAddNonSquare) {
    auto* lhs = b.FunctionParam("lhs", ty.mat2x3<f32>());
    auto* rhs = b.FunctionParam("rhs", ty.mat2x3<f32>());
    auto* func = b.Function("foo", ty.mat2x3<f32>());
    func->SetParams({lhs, rhs});

    b.Append(func->Block(), [&] {
        auto* result = b.Add(lhs, rhs);
        b.Return(func, result);
    });

    auto* expect = R"(
%foo = func(%lhs:mat2x3<f32>, %rhs:mat2x3<f32>):mat2x3<f32> {
  $B1: {
    %4:mat2x3<f32> = add %lhs, %rhs
    ret %4
  }
}
)";

    Run(DisguiseTransposeMatrixMultiply);

    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_DisguiseTransposeMatrixMultiplyTest, LhsSquare_RhsNonSquare) {
    auto* lhs = b.FunctionParam("lhs", ty.mat2x2<f32>());
    auto* rhs = b.FunctionParam("rhs", ty.mat3x2<f32>());
    auto* func = b.Function("foo", ty.mat3x2<f32>());
    func->SetParams({lhs, rhs});

    b.Append(func->Block(), [&] {
        auto* result = b.Multiply(lhs, rhs);
        b.Return(func, result);
    });

    auto* src = R"(
%foo = func(%lhs:mat2x2<f32>, %rhs:mat3x2<f32>):mat3x2<f32> {
  $B1: {
    %4:mat3x2<f32> = mul %lhs, %rhs
    ret %4
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
%foo = func(%lhs:mat2x2<f32>, %rhs:mat3x2<f32>):mat3x2<f32> {
  $B1: {
    %4:vec2<f32> = access %lhs, 0u
    %5:vec2<f32> = access %lhs, 1u
    %6:mat2x2<f32> = construct %4, %5
    %7:mat3x2<f32> = mul %6, %rhs
    ret %7
  }
}
)";

    Run(DisguiseTransposeMatrixMultiply);

    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_DisguiseTransposeMatrixMultiplyTest, LhsNonSquare_RhsSquare) {
    auto* lhs = b.FunctionParam("lhs", ty.mat3x2<f32>());
    auto* rhs = b.FunctionParam("rhs", ty.mat3x3<f32>());
    auto* func = b.Function("foo", ty.mat3x2<f32>());
    func->SetParams({lhs, rhs});

    b.Append(func->Block(), [&] {
        auto* result = b.Multiply(lhs, rhs);
        b.Return(func, result);
    });

    auto* expect = R"(
%foo = func(%lhs:mat3x2<f32>, %rhs:mat3x3<f32>):mat3x2<f32> {
  $B1: {
    %4:vec2<f32> = access %lhs, 0u
    %5:vec2<f32> = access %lhs, 1u
    %6:vec2<f32> = access %lhs, 2u
    %7:mat3x2<f32> = construct %4, %5, %6
    %8:mat3x2<f32> = mul %7, %rhs
    ret %8
  }
}
)";

    Run(DisguiseTransposeMatrixMultiply);

    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_DisguiseTransposeMatrixMultiplyTest, BothNonSquare_F16) {
    auto* lhs = b.FunctionParam("lhs", ty.mat4x3<f16>());
    auto* rhs = b.FunctionParam("rhs", ty.mat3x4<f16>());
    auto* func = b.Function("foo", ty.mat3x3<f16>());
    func->SetParams({lhs, rhs});

    b.Append(func->Block(), [&] {
        auto* result = b.Multiply(lhs, rhs);
        b.Return(func, result);
    });

    auto* expect = R"(
%foo = func(%lhs:mat4x3<f16>, %rhs:mat3x4<f16>):mat3x3<f16> {
  $B1: {
    %4:vec3<f16> = access %lhs, 0u
    %5:vec3<f16> = access %lhs, 1u
    %6:vec3<f16> = access %lhs, 2u
    %7:vec3<f16> = access %lhs, 3u
    %8:mat4x3<f16> = construct %4, %5, %6, %7
    %9:mat3x3<f16> = mul %8, %rhs
    ret %9
  }
}
)";

    Run(DisguiseTransposeMatrixMultiply);

    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_DisguiseTransposeMatrixMultiplyTest, TransposeOperands) {
    auto* a = b.FunctionParam("a", ty.mat2x3<f32>());
    auto* b_mat = b.FunctionParam("b_mat", ty.mat2x2<f32>());
    auto* func = b.Function("foo", ty.mat3x2<f32>());
    func->SetParams({a, b_mat});

    b.Append(func->Block(), [&] {
        auto* tb = b.Call(ty.mat2x2<f32>(), core::BuiltinFn::kTranspose, b_mat);
        auto* ta = b.Call(ty.mat3x2<f32>(), core::BuiltinFn::kTranspose, a);
        auto* result = b.Multiply(tb, ta);
        b.Return(func, result);
    });

    auto* expect = R"(
%foo = func(%a:mat2x3<f32>, %b_mat:mat2x2<f32>):mat3x2<f32> {
  $B1: {
    %4:mat2x2<f32> = transpose %b_mat
    %5:mat3x2<f32> = transpose %a
    %6:vec2<f32> = access %4, 0u
    %7:vec2<f32> = access %4, 1u
    %8:mat2x2<f32> = construct %6, %7
    %9:mat3x2<f32> = mul %8, %5
    ret %9
  }
}
)";

    Run(DisguiseTransposeMatrixMultiply);

    EXPECT_EQ(expect, str());
}

}  // namespace
}  // namespace tint::spirv::writer::raise
