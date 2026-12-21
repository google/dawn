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

#include "gtest/gtest.h"
#include "src/tint/lang/core/fluent_types.h"
#include "src/tint/lang/core/ir/transform/helper_test.h"
#include "src/tint/lang/core/number.h"

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

namespace tint::glsl::writer::raise {
namespace {

using GlslWriter_HoistIndexedBinaryAndUnaryTest = core::ir::transform::TransformTest;

TEST_F(GlslWriter_HoistIndexedBinaryAndUnaryTest, NoModify_Param) {
    auto* v = b.FunctionParam("v", ty.vec4<u32>());
    auto* idx = b.FunctionParam("idx", ty.u32());
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({v, idx});
    b.Append(func->Block(), [&] { b.Return(func, b.Access(ty.u32(), v, idx)); });

    auto* src = R"(
%foo = func(%v:vec4<u32>, %idx:u32):u32 {
  $B1: {
    %4:u32 = access %v, %idx
    ret %4
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = src;
    Run(HoistIndexedBinaryAndUnary);
    EXPECT_EQ(expect, str());
}

TEST_F(GlslWriter_HoistIndexedBinaryAndUnaryTest, NoModify_AlreadyInLet) {
    auto* a = b.FunctionParam("a", ty.vec4<u32>());
    auto* c = b.FunctionParam("c", ty.vec4<u32>());
    auto* idx = b.FunctionParam("idx", ty.u32());
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({a, c, idx});
    b.Append(func->Block(), [&] {
        auto* sum = b.Let(b.Add(a, c));
        b.Return(func, b.Access(ty.u32(), sum, idx));
    });

    auto* src = R"(
%foo = func(%a:vec4<u32>, %c:vec4<u32>, %idx:u32):u32 {
  $B1: {
    %5:vec4<u32> = add %a, %c
    %6:vec4<u32> = let %5
    %7:u32 = access %6, %idx
    ret %7
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = src;
    Run(HoistIndexedBinaryAndUnary);
    EXPECT_EQ(expect, str());
}

TEST_F(GlslWriter_HoistIndexedBinaryAndUnaryTest, NoModify_ConstructAndCall) {
    auto* helper = b.Function("mk", ty.vec4<u32>());
    b.Append(helper->Block(), [&] { b.Return(helper, b.Zero<vec4<u32>>()); });

    auto* x = b.FunctionParam("x", ty.u32());
    auto* idx = b.FunctionParam("idx", ty.u32());
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({x, idx});
    b.Append(func->Block(), [&] {
        auto* v1 = b.Access(ty.u32(), b.Construct(ty.vec4<u32>(), x), idx);
        auto* v2 = b.Access(ty.u32(), b.Call(helper), idx);
        b.Return(func, b.Add(v1, v2));
    });

    auto* src = R"(
%mk = func():vec4<u32> {
  $B1: {
    ret vec4<u32>(0u)
  }
}
%foo = func(%x:u32, %idx:u32):u32 {
  $B2: {
    %5:vec4<u32> = construct %x
    %6:u32 = access %5, %idx
    %7:vec4<u32> = call %mk
    %8:u32 = access %7, %idx
    %9:u32 = add %6, %8
    ret %9
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = src;
    Run(HoistIndexedBinaryAndUnary);
    EXPECT_EQ(expect, str());
}

TEST_F(GlslWriter_HoistIndexedBinaryAndUnaryTest, NoModify_Vector_ConstantIndex_Binary) {
    auto* a = b.FunctionParam("a", ty.vec4<u32>());
    auto* c = b.FunctionParam("c", ty.vec4<u32>());
    auto* idx = b.FunctionParam("idx", ty.u32());
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({a, c, idx});
    b.Append(func->Block(), [&] {
        auto* sum = b.Add(a, c);
        b.Return(func, b.Access(ty.u32(), sum, 3_u));
    });

    auto* src = R"(
%foo = func(%a:vec4<u32>, %c:vec4<u32>, %idx:u32):u32 {
  $B1: {
    %5:vec4<u32> = add %a, %c
    %6:u32 = access %5, 3u
    ret %6
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = src;
    Run(HoistIndexedBinaryAndUnary);
    EXPECT_EQ(expect, str());
}

TEST_F(GlslWriter_HoistIndexedBinaryAndUnaryTest, NoModify_VarPointerAndConstantVectorIndex) {
    auto* a = b.FunctionParam("a", ty.vec4<u32>());
    auto* c = b.FunctionParam("c", ty.vec4<u32>());
    auto* idx = b.FunctionParam("idx", ty.u32());
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({a, c, idx});
    b.Append(func->Block(), [&] {
        auto* var = b.Var<function>("v", b.Zero<array<u32, 4>>());
        auto* p = b.Access(ty.ptr<function, u32>(), var, idx);
        auto* from_var = b.Load(p);
        auto* from_const_idx = b.Access(ty.u32(), b.Add(a, c), 2_u);
        auto* from_unary_const_idx = b.Access(ty.u32(), b.Complement(a), 1_u);
        b.Return(func, b.Add(b.Add(from_var, from_const_idx), from_unary_const_idx));
    });

    auto* src = R"(
%foo = func(%a:vec4<u32>, %c:vec4<u32>, %idx:u32):u32 {
  $B1: {
    %v:ptr<function, array<u32, 4>, read_write> = var array<u32, 4>(0u)
    %6:ptr<function, u32, read_write> = access %v, %idx
    %7:u32 = load %6
    %8:vec4<u32> = add %a, %c
    %9:u32 = access %8, 2u
    %10:vec4<u32> = complement %a
    %11:u32 = access %10, 1u
    %12:u32 = add %7, %9
    %13:u32 = add %12, %11
    ret %13
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = src;
    Run(HoistIndexedBinaryAndUnary);
    EXPECT_EQ(expect, str());
}

TEST_F(GlslWriter_HoistIndexedBinaryAndUnaryTest, NoModify_BinaryUsedAsIndex) {
    auto* v = b.FunctionParam("v", ty.vec4<u32>());
    auto* idx = b.FunctionParam("idx", ty.u32());
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({v, idx});
    b.Append(func->Block(), [&] {
        auto* mod_idx = b.Modulo(idx, 4_u);
        b.Return(func, b.Access(ty.u32(), v, mod_idx));
    });

    auto* src = R"(
%foo = func(%v:vec4<u32>, %idx:u32):u32 {
  $B1: {
    %4:u32 = mod %idx, 4u
    %5:u32 = access %v, %4
    ret %5
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = src;
    Run(HoistIndexedBinaryAndUnary);
    EXPECT_EQ(expect, str());
}

TEST_F(GlslWriter_HoistIndexedBinaryAndUnaryTest, Vector_DynamicIndex_Binary) {
    auto* a = b.FunctionParam("a", ty.vec4<u32>());
    auto* c = b.FunctionParam("c", ty.vec4<u32>());
    auto* idx = b.FunctionParam("idx", ty.u32());
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({a, c, idx});
    b.Append(func->Block(), [&] {
        auto* sum = b.Add(a, c);
        auto* mod_idx = b.Modulo(idx, 4_u);
        b.Return(func, b.Access(ty.u32(), sum, mod_idx));
    });

    auto* src = R"(
%foo = func(%a:vec4<u32>, %c:vec4<u32>, %idx:u32):u32 {
  $B1: {
    %5:vec4<u32> = add %a, %c
    %6:u32 = mod %idx, 4u
    %7:u32 = access %5, %6
    ret %7
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
%foo = func(%a:vec4<u32>, %c:vec4<u32>, %idx:u32):u32 {
  $B1: {
    %5:vec4<u32> = add %a, %c
    %6:vec4<u32> = let %5
    %7:u32 = mod %idx, 4u
    %8:u32 = access %6, %7
    ret %8
  }
}
)";
    Run(HoistIndexedBinaryAndUnary);
    EXPECT_EQ(expect, str());
}

TEST_F(GlslWriter_HoistIndexedBinaryAndUnaryTest, Vector_DynamicIndex_NestedBinary) {
    auto* a = b.FunctionParam("a", ty.vec4<u32>());
    auto* idx = b.FunctionParam("idx", ty.u32());
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({a, idx});
    b.Append(func->Block(), [&] {
        auto* masked = b.And(b.ShiftRight(a, b.Splat<vec4<u32>>(8_u)), b.Splat<vec4<u32>>(255_u));
        b.Return(func, b.Access(ty.u32(), masked, idx));
    });

    auto* src = R"(
%foo = func(%a:vec4<u32>, %idx:u32):u32 {
  $B1: {
    %4:vec4<u32> = shr %a, vec4<u32>(8u)
    %5:vec4<u32> = and %4, vec4<u32>(255u)
    %6:u32 = access %5, %idx
    ret %6
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
%foo = func(%a:vec4<u32>, %idx:u32):u32 {
  $B1: {
    %4:vec4<u32> = shr %a, vec4<u32>(8u)
    %5:vec4<u32> = and %4, vec4<u32>(255u)
    %6:vec4<u32> = let %5
    %7:u32 = access %6, %idx
    ret %7
  }
}
)";
    Run(HoistIndexedBinaryAndUnary);
    EXPECT_EQ(expect, str());
}

TEST_F(GlslWriter_HoistIndexedBinaryAndUnaryTest, Vector_DynamicIndex_Unary) {
    auto* a = b.FunctionParam("a", ty.vec4<u32>());
    auto* s = b.FunctionParam("s", ty.vec4<i32>());
    auto* idx = b.FunctionParam("idx", ty.u32());
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({a, s, idx});
    b.Append(func->Block(), [&] {
        auto* comp = b.Access(ty.u32(), b.Complement(a), idx);
        auto* neg = b.Convert(ty.u32(), b.Access(ty.i32(), b.Negation(s), idx));
        b.Return(func, b.Add(comp, neg));
    });

    auto* src = R"(
%foo = func(%a:vec4<u32>, %s:vec4<i32>, %idx:u32):u32 {
  $B1: {
    %5:vec4<u32> = complement %a
    %6:u32 = access %5, %idx
    %7:vec4<i32> = negation %s
    %8:i32 = access %7, %idx
    %9:u32 = convert %8
    %10:u32 = add %6, %9
    ret %10
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
%foo = func(%a:vec4<u32>, %s:vec4<i32>, %idx:u32):u32 {
  $B1: {
    %5:vec4<u32> = complement %a
    %6:vec4<u32> = let %5
    %7:u32 = access %6, %idx
    %8:vec4<i32> = negation %s
    %9:vec4<i32> = let %8
    %10:i32 = access %9, %idx
    %11:u32 = convert %10
    %12:u32 = add %7, %11
    ret %12
  }
}
)";
    Run(HoistIndexedBinaryAndUnary);
    EXPECT_EQ(expect, str());
}

TEST_F(GlslWriter_HoistIndexedBinaryAndUnaryTest, Matrix_ConstantAndDynamicIndex) {
    auto* m1 = b.FunctionParam("m1", ty.mat2x2<f32>());
    auto* m2 = b.FunctionParam("m2", ty.mat2x2<f32>());
    auto* idx = b.FunctionParam("idx", ty.u32());
    auto* func = b.Function("foo", ty.f32());
    func->SetParams({m1, m2, idx});
    b.Append(func->Block(), [&] {
        auto* c_add = b.Access(ty.f32(), b.Add(m1, m2), 0_u, 1_u);
        auto* d_mul = b.Access(ty.f32(), b.Multiply(m1, m2), idx, 0_u);
        b.Return(func, b.Add(c_add, d_mul));
    });

    auto* src = R"(
%foo = func(%m1:mat2x2<f32>, %m2:mat2x2<f32>, %idx:u32):f32 {
  $B1: {
    %5:mat2x2<f32> = add %m1, %m2
    %6:f32 = access %5, 0u, 1u
    %7:mat2x2<f32> = mul %m1, %m2
    %8:f32 = access %7, %idx, 0u
    %9:f32 = add %6, %8
    ret %9
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
%foo = func(%m1:mat2x2<f32>, %m2:mat2x2<f32>, %idx:u32):f32 {
  $B1: {
    %5:mat2x2<f32> = add %m1, %m2
    %6:mat2x2<f32> = let %5
    %7:f32 = access %6, 0u, 1u
    %8:mat2x2<f32> = mul %m1, %m2
    %9:mat2x2<f32> = let %8
    %10:f32 = access %9, %idx, 0u
    %11:f32 = add %7, %10
    ret %11
  }
}
)";
    Run(HoistIndexedBinaryAndUnary);
    EXPECT_EQ(expect, str());
}

TEST_F(GlslWriter_HoistIndexedBinaryAndUnaryTest, Matrix_SingleIndex_Constant) {
    auto* m1 = b.FunctionParam("m1", ty.mat2x2<f32>());
    auto* m2 = b.FunctionParam("m2", ty.mat2x2<f32>());
    auto* func = b.Function("foo", ty.vec2<f32>());
    func->SetParams({m1, m2});
    b.Append(func->Block(), [&] { b.Return(func, b.Access(ty.vec2<f32>(), b.Add(m1, m2), 0_u)); });

    auto* src = R"(
%foo = func(%m1:mat2x2<f32>, %m2:mat2x2<f32>):vec2<f32> {
  $B1: {
    %4:mat2x2<f32> = add %m1, %m2
    %5:vec2<f32> = access %4, 0u
    ret %5
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
%foo = func(%m1:mat2x2<f32>, %m2:mat2x2<f32>):vec2<f32> {
  $B1: {
    %4:mat2x2<f32> = add %m1, %m2
    %5:mat2x2<f32> = let %4
    %6:vec2<f32> = access %5, 0u
    ret %6
  }
}
)";
    Run(HoistIndexedBinaryAndUnary);
    EXPECT_EQ(expect, str());
}

TEST_F(GlslWriter_HoistIndexedBinaryAndUnaryTest, MultipleUsesAndNestedControlFlow) {
    auto* a = b.FunctionParam("a", ty.vec4<u32>());
    auto* c = b.FunctionParam("c", ty.vec4<u32>());
    auto* idx = b.FunctionParam("idx", ty.u32());
    auto* cond = b.FunctionParam("cond", ty.bool_());
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({a, c, idx, cond});
    b.Append(func->Block(), [&] {
        auto* sum = b.Add(a, c);
        auto* if_ = b.If(cond);
        b.Append(if_->True(), [&] { b.Return(func, b.Access(ty.u32(), sum, idx)); });
        b.Return(func, b.Access(ty.u32(), sum, b.Add(idx, 1_u)));
    });

    auto* src = R"(
%foo = func(%a:vec4<u32>, %c:vec4<u32>, %idx:u32, %cond:bool):u32 {
  $B1: {
    %6:vec4<u32> = add %a, %c
    if %cond [t: $B2] {  # if_1
      $B2: {  # true
        %7:u32 = access %6, %idx
        ret %7
      }
    }
    %8:u32 = add %idx, 1u
    %9:u32 = access %6, %8
    ret %9
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
%foo = func(%a:vec4<u32>, %c:vec4<u32>, %idx:u32, %cond:bool):u32 {
  $B1: {
    %6:vec4<u32> = add %a, %c
    %7:vec4<u32> = let %6
    if %cond [t: $B2] {  # if_1
      $B2: {  # true
        %8:u32 = access %7, %idx
        ret %8
      }
    }
    %9:u32 = add %idx, 1u
    %10:u32 = access %7, %9
    ret %10
  }
}
)";
    Run(HoistIndexedBinaryAndUnary);
    EXPECT_EQ(expect, str());
}

TEST_F(GlslWriter_HoistIndexedBinaryAndUnaryTest, PreservesName) {
    auto* a = b.FunctionParam("a", ty.vec4<u32>());
    auto* c = b.FunctionParam("c", ty.vec4<u32>());
    auto* idx = b.FunctionParam("idx", ty.u32());
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({a, c, idx});
    b.Append(func->Block(), [&] {
        auto* sum = b.Add(a, c);
        mod.SetName(sum, "sum");
        b.Return(func, b.Access(ty.u32(), sum, idx));
    });

    auto* src = R"(
%foo = func(%a:vec4<u32>, %c:vec4<u32>, %idx:u32):u32 {
  $B1: {
    %sum:vec4<u32> = add %a, %c
    %6:u32 = access %sum, %idx
    ret %6
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
%foo = func(%a:vec4<u32>, %c:vec4<u32>, %idx:u32):u32 {
  $B1: {
    %5:vec4<u32> = add %a, %c
    %sum:vec4<u32> = let %5
    %7:u32 = access %sum, %idx
    ret %7
  }
}
)";
    Run(HoistIndexedBinaryAndUnary);
    EXPECT_EQ(expect, str());
}

}  // namespace
}  // namespace tint::glsl::writer::raise
