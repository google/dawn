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

#include "src/tint/lang/core/ir/transform/helper_test.h"

namespace tint::spirv::writer::raise {
namespace {

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

class SpirvWriter_PolyfillStorageAggregateLoadTest : public core::ir::transform::TransformTest {
  protected:
    const core::type::Struct* MakeStruct() {
        return ty.Struct(mod.symbols.New("S"), {
                                                   {mod.symbols.Register("a"), ty.vec3f()},
                                                   {mod.symbols.Register("b"), ty.f32()},
                                               });
    }
};

TEST_F(SpirvWriter_PolyfillStorageAggregateLoadTest, NoModify_Vector) {
    auto* buffer = b.Var("buffer", ty.ptr<storage, read>(MakeStruct()));
    buffer->SetBindingPoint(0, 0);
    mod.root_block->Append(buffer);
    auto* func = b.Function("foo", ty.vec3f());
    b.Append(func->Block(), [&] {
        b.Return(func, b.Load(b.Access(ty.ptr<storage, vec3<f32>, read>(), buffer, 0_u)));
    });

    auto* src = R"(
S = struct @align(16) {
  a:vec3<f32> @offset(0)
  b:f32 @offset(12)
}

$B1: {  # root
  %buffer:ptr<storage, S, read> = var @binding_point(0, 0)
}

%foo = func():vec3<f32> {
  $B2: {
    %3:ptr<storage, vec3<f32>, read> = access %buffer, 0u
    %4:vec3<f32> = load %3
    ret %4
  }
}
)";
    EXPECT_EQ(src, str());

    Run(PolyfillStorageAggregateLoad);

    EXPECT_EQ(src, str());
}

TEST_F(SpirvWriter_PolyfillStorageAggregateLoadTest, NoModify_FunctionVar) {
    auto* s = MakeStruct();
    auto* func = b.Function("foo", s);
    b.Append(func->Block(), [&] {
        auto* var = b.Var("v", ty.ptr<function>(s));
        b.Return(func, b.Load(var));
    });

    auto* src = R"(
S = struct @align(16) {
  a:vec3<f32> @offset(0)
  b:f32 @offset(12)
}

%foo = func():S {
  $B1: {
    %v:ptr<function, S, read_write> = var
    %3:S = load %v
    ret %3
  }
}
)";
    EXPECT_EQ(src, str());

    Run(PolyfillStorageAggregateLoad);

    EXPECT_EQ(src, str());
}

TEST_F(SpirvWriter_PolyfillStorageAggregateLoadTest, Struct) {
    auto* s = MakeStruct();
    auto* buffer = b.Var("buffer", ty.ptr<storage, read_write>(ty.array(s, 4)));
    buffer->SetBindingPoint(0, 0);
    mod.root_block->Append(buffer);

    auto* p = b.FunctionParam("p", s);
    auto* bar = b.Function("bar", ty.f32());
    bar->SetParams({p});
    b.Append(bar->Block(), [&] { b.Return(bar, b.Access(ty.f32(), p, 1_u)); });

    auto* func = b.Function("foo", ty.f32());
    b.Append(func->Block(), [&] {
        auto* load = b.Load(b.Access(ty.ptr<storage, read_write>(s), buffer, 2_u));
        mod.SetName(load, "s");
        b.Return(func, b.Call(bar, load));
    });

    auto* expect = R"(
S = struct @align(16) {
  a:vec3<f32> @offset(0)
  b:f32 @offset(12)
}

$B1: {  # root
  %buffer:ptr<storage, array<S, 4>, read_write> = var @binding_point(0, 0)
}

%bar = func(%p:S):f32 {
  $B2: {
    %4:f32 = access %p, 1u
    ret %4
  }
}
%foo = func():f32 {
  $B3: {
    %6:ptr<storage, S, read_write> = access %buffer, 2u
    %7:ptr<function, S, read_write> = var
    %8:ptr<storage, vec3<f32>, read_write> = access %6, 0u
    %9:ptr<function, vec3<f32>, read_write> = access %7, 0u
    %10:vec3<f32> = load %8
    store %9, %10
    %11:ptr<storage, f32, read_write> = access %6, 1u
    %12:ptr<function, f32, read_write> = access %7, 1u
    %13:f32 = load %11
    store %12, %13
    %s:S = load %7
    %15:f32 = call %bar, %s
    ret %15
  }
}
)";

    Run(PolyfillStorageAggregateLoad);

    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_PolyfillStorageAggregateLoadTest, NoModify_ArrayWithoutStructs) {
    auto* buffer = b.Var("buffer", ty.ptr<storage, read>(ty.array<vec4<f32>, 4>()));
    buffer->SetBindingPoint(0, 0);
    mod.root_block->Append(buffer);
    auto* func = b.Function("foo", ty.array<vec4<f32>, 4>());
    b.Append(func->Block(), [&] { b.Return(func, b.Load(buffer)); });

    auto* src = R"(
$B1: {  # root
  %buffer:ptr<storage, array<vec4<f32>, 4>, read> = var @binding_point(0, 0)
}

%foo = func():array<vec4<f32>, 4> {
  $B2: {
    %3:array<vec4<f32>, 4> = load %buffer
    ret %3
  }
}
)";
    EXPECT_EQ(src, str());

    Run(PolyfillStorageAggregateLoad);

    EXPECT_EQ(src, str());
}

TEST_F(SpirvWriter_PolyfillStorageAggregateLoadTest, ArrayOfStructs) {
    auto* arr = ty.array(MakeStruct(), 4);
    auto* buffer = b.Var("buffer", ty.ptr<storage, read>(arr));
    buffer->SetBindingPoint(0, 0);
    mod.root_block->Append(buffer);
    auto* func = b.Function("foo", arr);
    b.Append(func->Block(), [&] { b.Return(func, b.Load(buffer)); });

    auto* expect = R"(
S = struct @align(16) {
  a:vec3<f32> @offset(0)
  b:f32 @offset(12)
}

$B1: {  # root
  %buffer:ptr<storage, array<S, 4>, read> = var @binding_point(0, 0)
}

%foo = func():array<S, 4> {
  $B2: {
    %3:ptr<function, array<S, 4>, read_write> = var
    loop [i: $B3, b: $B4, c: $B5] {  # loop_1
      $B3: {  # initializer
        %idx:ptr<function, u32, read_write> = var 0u
        next_iteration  # -> $B4
      }
      $B4: {  # body
        %5:u32 = load %idx
        %6:bool = gte %5, 4u
        if %6 [t: $B6] {  # if_1
          $B6: {  # true
            exit_loop  # loop_1
          }
        }
        %7:ptr<storage, vec3<f32>, read> = access %buffer, %5, 0u
        %8:ptr<function, vec3<f32>, read_write> = access %3, %5, 0u
        %9:vec3<f32> = load %7
        store %8, %9
        %10:ptr<storage, f32, read> = access %buffer, %5, 1u
        %11:ptr<function, f32, read_write> = access %3, %5, 1u
        %12:f32 = load %10
        store %11, %12
        continue  # -> $B5
      }
      $B5: {  # continuing
        %13:u32 = load %idx
        %14:u32 = add %13, 1u
        store %idx, %14
        next_iteration  # -> $B4
      }
    }
    %15:array<S, 4> = load %3
    ret %15
  }
}
)";

    Run(PolyfillStorageAggregateLoad);

    EXPECT_EQ(expect, str());
}

}  // namespace
}  // namespace tint::spirv::writer::raise
