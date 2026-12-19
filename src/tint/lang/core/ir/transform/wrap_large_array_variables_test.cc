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

#include "src/tint/lang/core/ir/transform/wrap_large_array_variables.h"

#include "src/tint/lang/core/ir/transform/helper_test.h"

namespace tint::core::ir::transform {
namespace {

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

class IR_WrapLargeArrayVariablesTest : public TransformTest {};

TEST_F(IR_WrapLargeArrayVariablesTest, SmallArray_Unchanged) {
    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        auto* v = b.Var("v", ty.ptr<function, array<vec4<f32>, 8>>());
        b.Load(v);
        b.Return(ep);
    });

    auto* expect = R"(
%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B1: {
    %v:ptr<function, array<vec4<f32>, 8>, read_write> = var
    %3:array<vec4<f32>, 8> = load %v
    ret
  }
}
)";

    Run(WrapLargeArrayVariables);
    EXPECT_EQ(expect, str());
}

TEST_F(IR_WrapLargeArrayVariablesTest, ArrayOfStructs_Unchanged) {
    auto* s = ty.Struct(mod.symbols.New("S"), {{mod.symbols.New("x"), ty.vec4f()}});
    auto* arr_ty = ty.array(s, 16);
    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        auto* v = b.Var("v", ty.ptr(function, arr_ty));
        b.Load(v);
        b.Return(ep);
    });

    auto* expect = R"(
S = struct @align(16) {
  x:vec4<f32> @offset(0)
}

%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B1: {
    %v:ptr<function, array<S, 16>, read_write> = var
    %3:array<S, 16> = load %v
    ret
  }
}
)";

    Run(WrapLargeArrayVariables);
    EXPECT_EQ(expect, str());
}

TEST_F(IR_WrapLargeArrayVariablesTest, ArrayOfMatrices_Unchanged) {
    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        auto* v = b.Var("v", ty.ptr<function, array<mat3x3<f32>, 3>>());
        b.Load(v);
        b.Return(ep);
    });

    auto* expect = R"(
%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B1: {
    %v:ptr<function, array<mat3x3<f32>, 3>, read_write> = var
    %3:array<mat3x3<f32>, 3> = load %v
    ret
  }
}
)";

    Run(WrapLargeArrayVariables);
    EXPECT_EQ(expect, str());
}

TEST_F(IR_WrapLargeArrayVariablesTest, NestedArrayOfStructsWithMatrix_Unchanged) {
    auto* s = ty.Struct(mod.symbols.New("S"), {{mod.symbols.New("m"), ty.mat2x2<f32>()}});
    auto* arr_ty = ty.array(ty.array(s, 4), 4);
    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        auto* v = b.Var("v", ty.ptr(function, arr_ty));
        b.Load(v);
        b.Return(ep);
    });

    auto* expect = R"(
S = struct @align(8) {
  m:mat2x2<f32> @offset(0)
}

%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B1: {
    %v:ptr<function, array<array<S, 4>, 4>, read_write> = var
    %3:array<array<S, 4>, 4> = load %v
    ret
  }
}
)";

    Run(WrapLargeArrayVariables);
    EXPECT_EQ(expect, str());
}

TEST_F(IR_WrapLargeArrayVariablesTest, WorkgroupAndStorageArrays_Unchanged) {
    auto* arr_ty = ty.array<vec4<f32>, 64>();
    Var* wg = nullptr;
    Var* sb = nullptr;
    b.Append(mod.root_block, [&] {
        wg = b.Var("wg", ty.ptr(workgroup, arr_ty));
        sb = b.Var("sb", ty.ptr(storage, arr_ty, read));
        sb->SetBindingPoint(0, 0);
    });

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        b.Store(wg, b.Load(sb));
        b.Return(ep);
    });

    auto* expect = R"(
$B1: {  # root
  %wg:ptr<workgroup, array<vec4<f32>, 64>, read_write> = var
  %sb:ptr<storage, array<vec4<f32>, 64>, read> = var @binding_point(0, 0)
}

%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B2: {
    %4:array<vec4<f32>, 64> = load %sb
    store %wg, %4
    ret
  }
}
)";

    Run(WrapLargeArrayVariables);
    EXPECT_EQ(expect, str());
}

TEST_F(IR_WrapLargeArrayVariablesTest, FunctionArray) {
    auto* arr_ty = ty.array<f32, 33>();
    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        auto* a = b.Var("a", ty.ptr(function, arr_ty));
        auto* c = b.Var("c", ty.ptr(function, arr_ty));
        b.Store(b.Access<ptr<function, f32>>(a, 5_u), 1_f);
        b.Store(c, b.Load(a));
        b.Return(ep);
    });

    auto* expect = R"(
tint_array_wrapper = struct @align(4) {
  inner:array<f32, 33> @offset(0)
}

%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B1: {
    %a:ptr<function, tint_array_wrapper, read_write> = var
    %c:ptr<function, tint_array_wrapper, read_write> = var
    %4:ptr<function, f32, read_write> = access %a, 0u, 5u
    store %4, 1.0f
    %5:ptr<function, array<f32, 33>, read_write> = access %a, 0u
    %6:array<f32, 33> = load %5
    %7:ptr<function, array<f32, 33>, read_write> = access %c, 0u
    store %7, %6
    ret
  }
}
)";

    Run(WrapLargeArrayVariables);
    EXPECT_EQ(expect, str());
}

TEST_F(IR_WrapLargeArrayVariablesTest, FunctionArray_UndefInit) {
    auto* arr_ty = ty.array<f32, 33>();
    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        auto* v = b.Var("v", ty.ptr(function, arr_ty));
        v->SetInitializer(b.Undef(arr_ty));
        b.Load(v);
        b.Return(ep);
    });

    auto* expect = R"(
tint_array_wrapper = struct @align(4) {
  inner:array<f32, 33> @offset(0)
}

%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B1: {
    %v:ptr<function, tint_array_wrapper, read_write> = var undef
    %3:ptr<function, array<f32, 33>, read_write> = access %v, 0u
    %4:array<f32, 33> = load %3
    ret
  }
}
)";

    Run(WrapLargeArrayVariables);
    EXPECT_EQ(expect, str());
}

TEST_F(IR_WrapLargeArrayVariablesTest, FunctionArray_RuntimeInit) {
    auto* arr_ty = ty.array<vec4<f32>, 9>();
    auto* helper = b.Function("helper", ty.f32());
    auto* param = b.FunctionParam("a", arr_ty);
    helper->SetParams({param});
    b.Append(helper->Block(), [&] {
        auto* v = b.Var("v", ty.ptr(function, arr_ty));
        v->SetInitializer(param);
        auto* elem = b.Access<ptr<function, vec4<f32>>>(v, 0_u);
        b.Return(helper, b.LoadVectorElement(elem, 0_u));
    });

    auto* expect = R"(
tint_array_wrapper = struct @align(16) {
  inner:array<vec4<f32>, 9> @offset(0)
}

%helper = func(%a:array<vec4<f32>, 9>):f32 {
  $B1: {
    %v:ptr<function, tint_array_wrapper, read_write> = var undef
    %4:ptr<function, array<vec4<f32>, 9>, read_write> = access %v, 0u
    store %4, %a
    %5:ptr<function, vec4<f32>, read_write> = access %v, 0u, 0u
    %6:f32 = load_vector_element %5, 0u
    ret %6
  }
}
)";

    Run(WrapLargeArrayVariables);
    EXPECT_EQ(expect, str());
}

TEST_F(IR_WrapLargeArrayVariablesTest, PrivateArray) {
    auto* arr_ty = ty.array<f32, 64>();
    Var* p = nullptr;
    b.Append(mod.root_block, [&] {
        p = b.Var("p", ty.ptr(private_, arr_ty));
        p->SetInitializer(b.Zero(arr_ty));
    });

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        auto* elem = b.Access<ptr<private_, f32>>(p, 1_u);
        b.Store(elem, 2_f);
        b.Load(p);
        b.Return(ep);
    });

    auto* expect = R"(
tint_array_wrapper = struct @align(4) {
  inner:array<f32, 64> @offset(0)
}

$B1: {  # root
  %p:ptr<private, tint_array_wrapper, read_write> = var tint_array_wrapper(array<f32, 64>(0.0f))
}

%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B2: {
    %3:ptr<private, f32, read_write> = access %p, 0u, 1u
    store %3, 2.0f
    %4:ptr<private, array<f32, 64>, read_write> = access %p, 0u
    %5:array<f32, 64> = load %4
    ret
  }
}
)";

    Run(WrapLargeArrayVariables);
    EXPECT_EQ(expect, str());
}

TEST_F(IR_WrapLargeArrayVariablesTest, ArrayInNestedBlock) {
    auto* arr_ty = ty.array<f32, 64>();
    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        auto* if_inst = b.If(true);
        b.Append(if_inst->True(), [&] {
            auto* v = b.Var("v", ty.ptr(function, arr_ty));
            auto* elem = b.Access<ptr<function, f32>>(v, 0_u);
            b.Store(elem, 3_f);
            b.ExitIf(if_inst);
        });
        b.Return(ep);
    });

    auto* expect = R"(
tint_array_wrapper = struct @align(4) {
  inner:array<f32, 64> @offset(0)
}

%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B1: {
    if true [t: $B2] {  # if_1
      $B2: {  # true
        %v:ptr<function, tint_array_wrapper, read_write> = var
        %3:ptr<function, f32, read_write> = access %v, 0u, 0u
        store %3, 3.0f
        exit_if  # if_1
      }
    }
    ret
  }
}
)";

    Run(WrapLargeArrayVariables);
    EXPECT_EQ(expect, str());
}

TEST_F(IR_WrapLargeArrayVariablesTest, ReadOnlyConstantArray_Unchanged) {
    auto* arr_ty = ty.array<f32, 64>();
    Var* p = nullptr;
    b.Append(mod.root_block, [&] {
        p = b.Var("p", ty.ptr(private_, arr_ty));
        p->SetInitializer(b.Zero(arr_ty));
    });

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        auto* elem = b.Access<ptr<private_, f32>>(p, 1_u);
        b.Load(elem);
        b.Return(ep);
    });

    auto* expect = R"(
$B1: {  # root
  %p:ptr<private, array<f32, 64>, read_write> = var array<f32, 64>(0.0f)
}

%main = @compute @workgroup_size(1u, 1u, 1u) func():void {
  $B2: {
    %3:ptr<private, f32, read_write> = access %p, 1u
    %4:f32 = load %3
    ret
  }
}
)";

    Run(WrapLargeArrayVariables);
    EXPECT_EQ(expect, str());
}

}  // namespace
}  // namespace tint::core::ir::transform
