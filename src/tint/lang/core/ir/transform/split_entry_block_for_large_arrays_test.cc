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

#include "src/tint/lang/core/ir/transform/split_entry_block_for_large_arrays.h"

#include "src/tint/lang/core/ir/transform/helper_test.h"

namespace tint::core::ir::transform {
namespace {

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

class IR_SplitEntryBlockForLargeArraysTest : public TransformTest {
  protected:
    const core::type::Array* LargeArray() { return ty.array<f32, 64>(); }

    void RunTransform() {
        PrepareImmediateDataConfig imm_cfg;
        ASSERT_EQ(
            imm_cfg.AddInternalImmediateData(InternalImmediate::kNonConstantZero, 0,
                                             mod.symbols.New("tint_non_constant_zero"), ty.u32()),
            Success);
        auto layout = PrepareImmediateData(mod, imm_cfg);
        ASSERT_EQ(layout, Success);
        Run(SplitEntryBlockForLargeArrays, SplitEntryBlockForLargeArraysConfig{layout.Get()});
    }
};

TEST_F(IR_SplitEntryBlockForLargeArraysTest, LargeFunctionArray) {
    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        auto* v = b.Var("v", ty.ptr(function, LargeArray()));
        v->SetInitializer(b.Splat(LargeArray(), 1_f));
        b.Return(ep);
    });

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  tint_non_constant_zero:u32 @offset(0)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B2: {
    %3:ptr<immediate, u32, read> = access %tint_immediate_data, 0u
    %4:u32 = load %3
    %5:bool = neq %4, 0u
    if %5 [t: $B3] {  # if_1
      $B3: {  # true
        ret
      }
    }
    %v:ptr<function, array<f32, 64>, read_write> = var array<f32, 64>(1.0f)
    ret
  }
}
)";
    RunTransform();
    EXPECT_EQ(expect, str());
}

TEST_F(IR_SplitEntryBlockForLargeArraysTest, LargePrivateArray) {
    auto* p = b.Var("p", ty.ptr(private_, LargeArray()));
    p->SetInitializer(b.Splat(LargeArray(), 1_f));
    mod.root_block->Append(p);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        b.Load(p);
        b.Return(ep);
    });

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  tint_non_constant_zero:u32 @offset(0)
}

$B1: {  # root
  %p:ptr<private, array<f32, 64>, read_write> = var array<f32, 64>(1.0f)
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B2: {
    %4:ptr<immediate, u32, read> = access %tint_immediate_data, 0u
    %5:u32 = load %4
    %6:bool = neq %5, 0u
    if %6 [t: $B3] {  # if_1
      $B3: {  # true
        ret
      }
    }
    %7:array<f32, 64> = load %p
    ret
  }
}
)";
    RunTransform();
    EXPECT_EQ(expect, str());
}

TEST_F(IR_SplitEntryBlockForLargeArraysTest, StructWithLargeArrayInHelper) {
    auto* str_ty = ty.Struct(mod.symbols.New("S"), {
                                                       {mod.symbols.New("a"), LargeArray()},
                                                       {mod.symbols.New("tag"), ty.f32()},
                                                   });
    auto* helper = b.Function("helper", ty.void_());
    b.Append(helper->Block(), [&] {
        b.Var("s", ty.ptr(function, str_ty));
        b.Return(helper);
    });

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        b.Call(helper);
        b.Return(ep);
    });

    auto* expect = R"(
S = struct @align(4) {
  a:array<f32, 64> @offset(0)
  tag:f32 @offset(256)
}

tint_immediate_data_struct = struct @align(4), @block {
  tint_non_constant_zero:u32 @offset(0)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%helper = func():void {
  $B2: {
    %s:ptr<function, S, read_write> = var
    ret
  }
}
%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B3: {
    %5:ptr<immediate, u32, read> = access %tint_immediate_data, 0u
    %6:u32 = load %5
    %7:bool = neq %6, 0u
    if %7 [t: $B4] {  # if_1
      $B4: {  # true
        ret
      }
    }
    %8:void = call %helper
    ret
  }
}
)";
    RunTransform();
    EXPECT_EQ(expect, str());
}

TEST_F(IR_SplitEntryBlockForLargeArraysTest, SmallArray_NoChange) {
    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        b.Var("v", ty.ptr(function, ty.array<f32, 63>()));
        b.Return(ep);
    });

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  tint_non_constant_zero:u32 @offset(0)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B2: {
    %v:ptr<function, array<f32, 63>, read_write> = var
    ret
  }
}
)";
    RunTransform();
    EXPECT_EQ(expect, str());
}

TEST_F(IR_SplitEntryBlockForLargeArraysTest, StorageArray_NoChange) {
    auto* s = b.Var("s", ty.ptr(storage, LargeArray()));
    s->SetBindingPoint(0, 0);
    mod.root_block->Append(s);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        b.Store(s, b.Splat(LargeArray(), 1_f));
        b.Return(ep);
    });

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  tint_non_constant_zero:u32 @offset(0)
}

$B1: {  # root
  %s:ptr<storage, array<f32, 64>, read_write> = var @binding_point(0, 0)
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B2: {
    store %s, array<f32, 64>(1.0f)
    ret
  }
}
)";
    RunTransform();
    EXPECT_EQ(expect, str());
}

TEST_F(IR_SplitEntryBlockForLargeArraysTest, NonVoidEntryPoint) {
    auto* ep = b.Function("main", ty.vec4f(), Function::PipelineStage::kFragment);
    ep->SetReturnLocation(0);
    b.Append(ep->Block(), [&] {
        b.Var("v", ty.ptr(function, LargeArray()));
        b.Return(ep, b.Splat<vec4f>(1_f));
    });

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  tint_non_constant_zero:u32 @offset(0)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%main = @fragment func():vec4<f32> [@location(0)] {
  $B2: {
    %3:ptr<immediate, u32, read> = access %tint_immediate_data, 0u
    %4:u32 = load %3
    %5:bool = neq %4, 0u
    if %5 [t: $B3] {  # if_1
      $B3: {  # true
        ret vec4<f32>(0.0f)
      }
    }
    %v:ptr<function, array<f32, 64>, read_write> = var
    ret vec4<f32>(1.0f)
  }
}
)";
    RunTransform();
    EXPECT_EQ(expect, str());
}

}  // namespace
}  // namespace tint::core::ir::transform
