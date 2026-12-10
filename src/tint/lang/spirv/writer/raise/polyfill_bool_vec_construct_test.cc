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

#include "src/tint/lang/core/ir/transform/helper_test.h"

namespace tint::spirv::writer::raise {
namespace {

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

using SpirvWriter_PolyfillBoolVecConstructTest = core::ir::transform::TransformTest;

TEST_F(SpirvWriter_PolyfillBoolVecConstructTest, NoModify_NonBoolVector) {
    auto* a = b.FunctionParam("a", ty.u32());
    auto* c = b.FunctionParam("c", ty.u32());
    auto* func = b.Function("foo", ty.vec2u());
    func->SetParams({a, c});

    b.Append(func->Block(), [&] {
        auto* result = b.Construct(ty.vec2u(), a, c);
        b.Return(func, result);
    });

    auto* src = R"(
%foo = func(%a:u32, %c:u32):vec2<u32> {
  $B1: {
    %4:vec2<u32> = construct %a, %c
    ret %4
  }
}
)";
    EXPECT_EQ(src, str());

    Run(PolyfillBoolVecConstruct);

    EXPECT_EQ(src, str());
}

TEST_F(SpirvWriter_PolyfillBoolVecConstructTest, NoModify_Splat) {
    auto* a = b.FunctionParam("a", ty.bool_());
    auto* func = b.Function("foo", ty.vec3<bool>());
    func->SetParams({a});

    b.Append(func->Block(), [&] {
        auto* result = b.Construct(ty.vec3<bool>(), a, a, a);
        b.Return(func, result);
    });

    auto* src = R"(
%foo = func(%a:bool):vec3<bool> {
  $B1: {
    %3:vec3<bool> = construct %a, %a, %a
    ret %3
  }
}
)";
    EXPECT_EQ(src, str());

    Run(PolyfillBoolVecConstruct);

    EXPECT_EQ(src, str());
}

TEST_F(SpirvWriter_PolyfillBoolVecConstructTest, NoModify_Constants) {
    auto* func = b.Function("foo", ty.vec2<bool>());

    b.Append(func->Block(), [&] {
        // Create the construct directly, since the builder would fold it to a constant.
        auto* result = b.Append(mod.CreateInstruction<core::ir::Construct>(
            b.InstructionResult(ty.vec2<bool>()),
            Vector<core::ir::Value*, 2>{b.Constant(true), b.Constant(false)}));
        b.Return(func, result);
    });

    auto* src = R"(
%foo = func():vec2<bool> {
  $B1: {
    %2:vec2<bool> = construct true, false
    ret %2
  }
}
)";
    EXPECT_EQ(src, str());

    Run(PolyfillBoolVecConstruct);

    EXPECT_EQ(src, str());
}

TEST_F(SpirvWriter_PolyfillBoolVecConstructTest, ScalarAndConstant) {
    auto* a = b.FunctionParam("a", ty.bool_());
    auto* func = b.Function("foo", ty.vec2<bool>());
    func->SetParams({a});

    b.Append(func->Block(), [&] {
        auto* result = b.Construct(ty.vec2<bool>(), a, true);
        b.Return(func, result);
    });

    auto* src = R"(
%foo = func(%a:bool):vec2<bool> {
  $B1: {
    %3:vec2<bool> = construct %a, true
    ret %3
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
%foo = func(%a:bool):vec2<bool> {
  $B1: {
    %3:u32 = convert %a
    %4:vec2<u32> = construct %3, 1u
    %5:vec2<bool> = neq %4, vec2<u32>(0u)
    ret %5
  }
}
)";

    Run(PolyfillBoolVecConstruct);

    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_PolyfillBoolVecConstructTest, VectorAndScalar) {
    auto* v = b.FunctionParam("v", ty.vec2<bool>());
    auto* c = b.FunctionParam("c", ty.bool_());
    auto* func = b.Function("foo", ty.vec3<bool>());
    func->SetParams({v, c});

    b.Append(func->Block(), [&] {
        auto* result = b.Construct(ty.vec3<bool>(), v, c);
        b.Return(func, result);
    });

    auto* src = R"(
%foo = func(%v:vec2<bool>, %c:bool):vec3<bool> {
  $B1: {
    %4:vec3<bool> = construct %v, %c
    ret %4
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
%foo = func(%v:vec2<bool>, %c:bool):vec3<bool> {
  $B1: {
    %4:vec2<u32> = convert %v
    %5:u32 = convert %c
    %6:vec3<u32> = construct %4, %5
    %7:vec3<bool> = neq %6, vec3<u32>(0u)
    ret %7
  }
}
)";

    Run(PolyfillBoolVecConstruct);

    EXPECT_EQ(expect, str());
}

}  // namespace
}  // namespace tint::spirv::writer::raise
