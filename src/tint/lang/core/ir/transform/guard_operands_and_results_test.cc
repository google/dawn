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

#include "src/tint/lang/core/ir/transform/guard_operands_and_results.h"

#include "gtest/gtest.h"
#include "src/tint/lang/core/fluent_types.h"
#include "src/tint/lang/core/ir/transform/helper_test.h"
#include "src/tint/lang/core/ir/transform/prepare_immediate_data.h"

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

namespace tint::core::ir::transform {
namespace {

class IR_GuardOperandsAndResultsTest : public TransformTest {
  protected:
    void SetUp() override { mod.properties.Add(core::ir::Property::kAllow16BitFloats); }

    struct Flags {
        bool nontrivial_numeric_convert_results = false;
        bool int_to_float_bitcast_operands = false;
        bool f16_to_int_bitcast_results = false;
        bool pack_unpack_and_quantize_results = false;
        bool count_one_bits_results = false;
        bool u32_div_mod_lhs_operands = false;
    };

    static Flags AllFlags() {
        return {
            .nontrivial_numeric_convert_results = true,
            .int_to_float_bitcast_operands = true,
            .f16_to_int_bitcast_results = true,
            .pack_unpack_and_quantize_results = true,
            .count_one_bits_results = true,
            .u32_div_mod_lhs_operands = true,
        };
    }

    void RunTransform(Flags flags = AllFlags()) {
        constexpr uint32_t kNonConstantZeroOffset = 8;
        core::ir::transform::PrepareImmediateDataConfig immediate_data_config;
        ASSERT_EQ(immediate_data_config.AddInternalImmediateData(
                      core::InternalImmediate::kFragDepthMin, 0, mod.symbols.New("a"), ty.f32()),
                  Success);
        ASSERT_EQ(immediate_data_config.AddInternalImmediateData(
                      core::InternalImmediate::kNonConstantZero, kNonConstantZeroOffset,
                      mod.symbols.New("tint_non_constant_zero"), ty.u32()),
                  Success);
        ASSERT_EQ(immediate_data_config.AddInternalImmediateData(
                      core::InternalImmediate::kFragDepthMax, 16, mod.symbols.New("b"), ty.f32()),
                  Success);
        auto immediate_data = PrepareImmediateData(mod, immediate_data_config);
        ASSERT_EQ(immediate_data, Success);

        GuardOperandsAndResultsConfig config{
            .immediate_data_layout = immediate_data.Get(),
            .nontrivial_numeric_convert_results = flags.nontrivial_numeric_convert_results,
            .int_to_float_bitcast_operands = flags.int_to_float_bitcast_operands,
            .f16_to_int_bitcast_results = flags.f16_to_int_bitcast_results,
            .pack_unpack_and_quantize_results = flags.pack_unpack_and_quantize_results,
            .count_one_bits_results = flags.count_one_bits_results,
            .u32_div_mod_lhs_operands = flags.u32_div_mod_lhs_operands,
        };
        Run(GuardOperandsAndResults, config);
    }
};

TEST_F(IR_GuardOperandsAndResultsTest, NoConversions) {
    auto* func = b.Function("foo", ty.void_());
    b.Append(func->Block(), [&] { b.Return(func); });

    auto* src = R"(
%foo = func():void {
  $B1: {
    ret
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func():void {
  $B2: {
    ret
  }
}
)";

    RunTransform();

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, SkippedConversions) {
    auto* x = b.FunctionParam<i32>("x");
    auto* y = b.FunctionParam<u32>("y");
    auto* f = b.FunctionParam<f32>("f");
    auto* func = b.Function("foo", ty.bool_());
    func->SetParams({x, y, f});
    b.Append(func->Block(), [&] {
        auto* u = b.Convert<u32>(x);
        auto* i = b.Convert<i32>(y);
        auto* b1 = b.Convert<bool>(u);
        auto* b2 = b.Convert<bool>(i);
        auto* b3 = b.Convert<bool>(f);
        b.Return(func, b.Or(b.Or(b1, b2), b3));
    });

    auto* src = R"(
%foo = func(%x:i32, %y:u32, %f:f32):bool {
  $B1: {
    %5:u32 = convert %x
    %6:i32 = convert %y
    %7:bool = convert %5
    %8:bool = convert %6
    %9:bool = convert %f
    %10:bool = or %7, %8
    %11:bool = or %10, %9
    ret %11
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%x:i32, %y:u32, %f:f32):bool {
  $B2: {
    %6:u32 = convert %x
    %7:i32 = convert %y
    %8:bool = convert %6
    %9:bool = convert %7
    %10:bool = convert %f
    %11:bool = or %8, %9
    %12:bool = or %11, %10
    ret %12
  }
}
)";

    RunTransform();

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, F16ToF32_ScalarAndVector) {
    auto* s = b.FunctionParam<f16>("s");
    auto* v = b.FunctionParam<vec2<f16>>("v");
    auto* func = b.Function("foo", ty.vec2f());
    func->SetParams({s, v});
    b.Append(func->Block(), [&] {
        auto* cs = b.Convert<f32>(s);
        auto* cv = b.Convert<vec2<f32>>(v);
        b.Return(func, b.Add(cv, b.Construct<vec2<f32>>(cs, cs)));
    });

    auto* src = R"(
%foo = func(%s:f16, %v:vec2<f16>):vec2<f32> {
  $B1: {
    %4:f32 = convert %s
    %5:vec2<f32> = convert %v
    %6:vec2<f32> = construct %4, %4
    %7:vec2<f32> = add %5, %6
    ret %7
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%s:f16, %v:vec2<f16>):vec2<f32> {
  $B2: {
    %5:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %6:u32 = load %5
    %7:vec2<u32> = construct %6, %6
    %8:f32 = convert %s
    %9:u32 = bitcast<u32> %8
    %10:u32 = or %9, %6
    %11:f32 = bitcast<f32> %10
    %12:vec2<f32> = convert %v
    %13:vec2<u32> = bitcast<vec2<u32>> %12
    %14:vec2<u32> = or %13, %7
    %15:vec2<f32> = bitcast<vec2<f32>> %14
    %16:vec2<f32> = construct %11, %11
    %17:vec2<f32> = add %15, %16
    ret %17
  }
}
)";

    RunTransform({.nontrivial_numeric_convert_results = true});

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, I32AndU32ToF32_AndBack) {
    auto* vi = b.FunctionParam<vec3<i32>>("vi");
    auto* vu = b.FunctionParam<vec3<u32>>("vu");
    auto* func = b.Function("foo", ty.vec3u());
    func->SetParams({vi, vu});
    b.Append(func->Block(), [&] {
        auto* f1 = b.Convert<vec3<f32>>(vi);
        auto* f2 = b.Convert<vec3<f32>>(vu);
        auto* ri = b.Convert<vec3<i32>>(f1);
        auto* ru = b.Convert<vec3<u32>>(f2);
        b.Return(func, b.Add(b.Convert<vec3<u32>>(ri), ru));
    });

    auto* src = R"(
%foo = func(%vi:vec3<i32>, %vu:vec3<u32>):vec3<u32> {
  $B1: {
    %4:vec3<f32> = convert %vi
    %5:vec3<f32> = convert %vu
    %6:vec3<i32> = convert %4
    %7:vec3<u32> = convert %5
    %8:vec3<u32> = convert %6
    %9:vec3<u32> = add %8, %7
    ret %9
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%vi:vec3<i32>, %vu:vec3<u32>):vec3<u32> {
  $B2: {
    %5:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %6:u32 = load %5
    %7:i32 = bitcast<i32> %6
    %8:vec3<i32> = construct %7, %7, %7
    %9:vec3<u32> = construct %6, %6, %6
    %10:vec3<f32> = convert %vi
    %11:vec3<u32> = bitcast<vec3<u32>> %10
    %12:vec3<u32> = or %11, %9
    %13:vec3<f32> = bitcast<vec3<f32>> %12
    %14:vec3<f32> = convert %vu
    %15:vec3<u32> = bitcast<vec3<u32>> %14
    %16:vec3<u32> = or %15, %9
    %17:vec3<f32> = bitcast<vec3<f32>> %16
    %18:vec3<i32> = convert %13
    %19:vec3<i32> = or %18, %8
    %20:vec3<u32> = convert %17
    %21:vec3<u32> = or %20, %9
    %22:vec3<u32> = convert %19
    %23:vec3<u32> = add %22, %21
    ret %23
  }
}
)";

    RunTransform({.nontrivial_numeric_convert_results = true});

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, F32ToF16_AllWidths) {
    auto* f1 = b.FunctionParam<f32>("f1");
    auto* f2 = b.FunctionParam<vec2<f32>>("f2");
    auto* f3 = b.FunctionParam<vec3<f32>>("f3");
    auto* f4 = b.FunctionParam<vec4<f32>>("f4");
    auto* func = b.Function("foo", ty.vec4h());
    func->SetParams({f1, f2, f3, f4});
    b.Append(func->Block(), [&] {
        auto* h1 = b.Convert<f16>(f1);
        auto* h2 = b.Convert<vec2<f16>>(f2);
        auto* h3 = b.Convert<vec3<f16>>(f3);
        auto* h4 = b.Convert<vec4<f16>>(f4);
        auto* c = b.Construct<vec4<f16>>(h3, h1);
        auto* c2 = b.Construct<vec4<f16>>(h2, h2);
        b.Return(func, b.Add(b.Add(c, c2), h4));
    });

    auto* src = R"(
%foo = func(%f1:f32, %f2:vec2<f32>, %f3:vec3<f32>, %f4:vec4<f32>):vec4<f16> {
  $B1: {
    %6:f16 = convert %f1
    %7:vec2<f16> = convert %f2
    %8:vec3<f16> = convert %f3
    %9:vec4<f16> = convert %f4
    %10:vec4<f16> = construct %8, %6
    %11:vec4<f16> = construct %7, %7
    %12:vec4<f16> = add %10, %11
    %13:vec4<f16> = add %12, %9
    ret %13
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%f1:f32, %f2:vec2<f32>, %f3:vec3<f32>, %f4:vec4<f32>):vec4<f16> {
  $B2: {
    %7:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %8:u32 = load %7
    %9:u16 = convert %8
    %10:vec4<u16> = construct %9, %9, %9, %9
    %11:vec3<u16> = construct %9, %9, %9
    %12:vec2<u16> = construct %9, %9
    %13:f16 = convert %f1
    %14:u16 = bitcast<u16> %13
    %15:u16 = or %14, %9
    %16:f16 = bitcast<f16> %15
    %17:vec2<f16> = convert %f2
    %18:vec2<u16> = bitcast<vec2<u16>> %17
    %19:vec2<u16> = or %18, %12
    %20:vec2<f16> = bitcast<vec2<f16>> %19
    %21:vec3<f16> = convert %f3
    %22:vec3<u16> = bitcast<vec3<u16>> %21
    %23:vec3<u16> = or %22, %11
    %24:vec3<f16> = bitcast<vec3<f16>> %23
    %25:vec4<f16> = convert %f4
    %26:vec4<u16> = bitcast<vec4<u16>> %25
    %27:vec4<u16> = or %26, %10
    %28:vec4<f16> = bitcast<vec4<f16>> %27
    %29:vec4<f16> = construct %24, %16
    %30:vec4<f16> = construct %20, %20
    %31:vec4<f16> = add %29, %30
    %32:vec4<f16> = add %31, %28
    ret %32
  }
}
)";

    RunTransform({.nontrivial_numeric_convert_results = true});

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, BoolToNumeric) {
    auto* bv = b.FunctionParam<vec2<bool>>("bv");
    auto* func = b.Function("foo", ty.vec2f());
    func->SetParams({bv});
    b.Append(func->Block(), [&] {
        auto* fv = b.Convert<vec2<f32>>(bv);
        b.Return(func, fv);
    });

    auto* src = R"(
%foo = func(%bv:vec2<bool>):vec2<f32> {
  $B1: {
    %3:vec2<f32> = convert %bv
    ret %3
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%bv:vec2<bool>):vec2<f32> {
  $B2: {
    %4:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %5:u32 = load %4
    %6:vec2<u32> = construct %5, %5
    %7:vec2<f32> = convert %bv
    %8:vec2<u32> = bitcast<vec2<u32>> %7
    %9:vec2<u32> = or %8, %6
    %10:vec2<f32> = bitcast<vec2<f32>> %9
    ret %10
  }
}
)";

    RunTransform({.nontrivial_numeric_convert_results = true});

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, UnpackAndQuantizeBuiltins) {
    auto* u = b.FunctionParam<u32>("u");
    auto* f = b.FunctionParam<f32>("f");
    auto* func = b.Function("foo", ty.vec2f());
    func->SetParams({u, f});
    b.Append(func->Block(), [&] {
        auto* uh = b.Call<vec2<f32>>(core::BuiltinFn::kUnpack2X16Float, u);
        auto* q = b.Call<f32>(core::BuiltinFn::kQuantizeToF16, f);
        b.Return(func, b.Add(uh, b.Construct<vec2<f32>>(q, q)));
    });

    auto* src = R"(
%foo = func(%u:u32, %f:f32):vec2<f32> {
  $B1: {
    %4:vec2<f32> = unpack2x16float %u
    %5:f32 = quantizeToF16 %f
    %6:vec2<f32> = construct %5, %5
    %7:vec2<f32> = add %4, %6
    ret %7
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%u:u32, %f:f32):vec2<f32> {
  $B2: {
    %5:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %6:u32 = load %5
    %7:vec2<u32> = construct %6, %6
    %8:vec2<f32> = unpack2x16float %u
    %9:vec2<u32> = bitcast<vec2<u32>> %8
    %10:vec2<u32> = or %9, %7
    %11:vec2<f32> = bitcast<vec2<f32>> %10
    %12:f32 = quantizeToF16 %f
    %13:u32 = bitcast<u32> %12
    %14:u32 = or %13, %6
    %15:f32 = bitcast<f32> %14
    %16:vec2<f32> = construct %15, %15
    %17:vec2<f32> = add %11, %16
    ret %17
  }
}
)";

    RunTransform({.pack_unpack_and_quantize_results = true});

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, NestedInControlFlow) {
    auto* cond = b.FunctionParam<bool>("cond");
    auto* v = b.FunctionParam<vec2<f16>>("v");
    auto* func = b.Function("foo", ty.vec2f());
    func->SetParams({cond, v});
    b.Append(func->Block(), [&] {
        auto* i = b.If(cond);
        b.Append(i->True(), [&] { b.Return(func, b.Convert<vec2<f32>>(v)); });
        b.Return(func, b.Zero<vec2<f32>>());
    });

    auto* src = R"(
%foo = func(%cond:bool, %v:vec2<f16>):vec2<f32> {
  $B1: {
    if %cond [t: $B2] {  # if_1
      $B2: {  # true
        %4:vec2<f32> = convert %v
        ret %4
      }
    }
    ret vec2<f32>(0.0f)
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%cond:bool, %v:vec2<f16>):vec2<f32> {
  $B2: {
    %5:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %6:u32 = load %5
    %7:vec2<u32> = construct %6, %6
    if %cond [t: $B3] {  # if_1
      $B3: {  # true
        %8:vec2<f32> = convert %v
        %9:vec2<u32> = bitcast<vec2<u32>> %8
        %10:vec2<u32> = or %9, %7
        %11:vec2<f32> = bitcast<vec2<f32>> %10
        ret %11
      }
    }
    ret vec2<f32>(0.0f)
  }
}
)";

    RunTransform({.nontrivial_numeric_convert_results = true});

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, Bitcast_IntToFloat_GuardsInput) {
    auto* u = b.FunctionParam<u32>("u");
    auto* i = b.FunctionParam<i32>("i");
    auto* v2u = b.FunctionParam<vec2<u32>>("v2u");
    auto* func = b.Function("foo", ty.vec2f());
    func->SetParams({u, i, v2u});
    b.Append(func->Block(), [&] {
        auto* f_u = b.Bitcast<f32>(u);
        auto* f_i = b.Bitcast<f32>(i);
        auto* v2f = b.Bitcast<vec2<f32>>(v2u);
        auto* v2h = b.Bitcast<vec2<f16>>(u);
        b.Let("unused", v2h);
        b.Return(func, b.Add(v2f, b.Construct<vec2<f32>>(f_u, f_i)));
    });

    auto* src = R"(
%foo = func(%u:u32, %i:i32, %v2u:vec2<u32>):vec2<f32> {
  $B1: {
    %5:f32 = bitcast<f32> %u
    %6:f32 = bitcast<f32> %i
    %7:vec2<f32> = bitcast<vec2<f32>> %v2u
    %8:vec2<f16> = bitcast<vec2<f16>> %u
    %unused:vec2<f16> = let %8
    %10:vec2<f32> = construct %5, %6
    %11:vec2<f32> = add %7, %10
    ret %11
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%u:u32, %i:i32, %v2u:vec2<u32>):vec2<f32> {
  $B2: {
    %6:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %7:u32 = load %6
    %8:vec2<u32> = construct %7, %7
    %9:i32 = bitcast<i32> %7
    %10:u32 = or %u, %7
    %11:f32 = bitcast<f32> %10
    %12:i32 = or %i, %9
    %13:f32 = bitcast<f32> %12
    %14:vec2<u32> = or %v2u, %8
    %15:vec2<f32> = bitcast<vec2<f32>> %14
    %16:u32 = or %u, %7
    %17:vec2<f16> = bitcast<vec2<f16>> %16
    %unused:vec2<f16> = let %17
    %19:vec2<f32> = construct %11, %13
    %20:vec2<f32> = add %15, %19
    ret %20
  }
}
)";

    RunTransform({.int_to_float_bitcast_operands = true});

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, Bitcast_F16ToInt_GuardsResult) {
    auto* h2 = b.FunctionParam<vec2<f16>>("h2");
    auto* h4 = b.FunctionParam<vec4<f16>>("h4");
    auto* func = b.Function("foo", ty.vec2u());
    func->SetParams({h2, h4});
    b.Append(func->Block(), [&] {
        auto* u = b.Bitcast<u32>(h2);
        auto* i = b.Bitcast<i32>(h2);
        auto* v2u = b.Bitcast<vec2<u32>>(h4);
        b.Let("unused", i);
        b.Return(func, b.Add(v2u, b.Construct<vec2<u32>>(u, u)));
    });

    auto* src = R"(
%foo = func(%h2:vec2<f16>, %h4:vec4<f16>):vec2<u32> {
  $B1: {
    %4:u32 = bitcast<u32> %h2
    %5:i32 = bitcast<i32> %h2
    %6:vec2<u32> = bitcast<vec2<u32>> %h4
    %unused:i32 = let %5
    %8:vec2<u32> = construct %4, %4
    %9:vec2<u32> = add %6, %8
    ret %9
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%h2:vec2<f16>, %h4:vec4<f16>):vec2<u32> {
  $B2: {
    %5:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %6:u32 = load %5
    %7:vec2<u32> = construct %6, %6
    %8:i32 = bitcast<i32> %6
    %9:u32 = bitcast<u32> %h2
    %10:u32 = or %9, %6
    %11:i32 = bitcast<i32> %h2
    %12:i32 = or %11, %8
    %13:vec2<u32> = bitcast<vec2<u32>> %h4
    %14:vec2<u32> = or %13, %7
    %unused:i32 = let %12
    %16:vec2<u32> = construct %10, %10
    %17:vec2<u32> = add %14, %16
    ret %17
  }
}
)";

    RunTransform({.f16_to_int_bitcast_results = true});

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, Bitcast_F16AndMaskToF32) {
    auto* h4 = b.FunctionParam<vec4<f16>>("h4");
    auto* func = b.Function("foo", ty.vec2f());
    func->SetParams({h4});
    b.Append(func->Block(), [&] {
        auto* bits = b.Bitcast<vec2<u32>>(h4);
        auto* masked = b.And(bits, b.Splat<vec2<u32>>(0x7fffffff_u));
        b.Return(func, b.Bitcast<vec2<f32>>(masked));
    });

    auto* src = R"(
%foo = func(%h4:vec4<f16>):vec2<f32> {
  $B1: {
    %3:vec2<u32> = bitcast<vec2<u32>> %h4
    %4:vec2<u32> = and %3, vec2<u32>(2147483647u)
    %5:vec2<f32> = bitcast<vec2<f32>> %4
    ret %5
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%h4:vec4<f16>):vec2<f32> {
  $B2: {
    %4:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %5:u32 = load %4
    %6:vec2<u32> = construct %5, %5
    %7:vec2<u32> = bitcast<vec2<u32>> %h4
    %8:vec2<u32> = or %7, %6
    %9:vec2<u32> = and %8, vec2<u32>(2147483647u)
    %10:vec2<u32> = or %9, %6
    %11:vec2<f32> = bitcast<vec2<f32>> %10
    ret %11
  }
}
)";

    RunTransform({
        .int_to_float_bitcast_operands = true,
        .f16_to_int_bitcast_results = true,
    });

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, Pack2x16Float_GuardsResult) {
    auto* v = b.FunctionParam<vec2<f32>>("v");
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({v});
    b.Append(func->Block(), [&] {
        auto* p = b.Call<u32>(core::BuiltinFn::kPack2X16Float, v);
        b.Return(func, p);
    });

    auto* src = R"(
%foo = func(%v:vec2<f32>):u32 {
  $B1: {
    %3:u32 = pack2x16float %v
    ret %3
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%v:vec2<f32>):u32 {
  $B2: {
    %4:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %5:u32 = load %4
    %6:u32 = pack2x16float %v
    %7:u32 = or %6, %5
    ret %7
  }
}
)";

    RunTransform({.pack_unpack_and_quantize_results = true});

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, SkippedBitcasts) {
    auto* f = b.FunctionParam<f32>("f");
    auto* u = b.FunctionParam<u32>("u");
    auto* i = b.FunctionParam<i32>("i");
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({f, u, i});
    b.Append(func->Block(), [&] {
        auto* u_from_f = b.Bitcast<u32>(f);
        auto* i_from_u = b.Bitcast<i32>(u);
        auto* u_from_i = b.Bitcast<u32>(i);
        b.Let("unused", i_from_u);
        b.Return(func, b.Add(u_from_f, u_from_i));
    });

    auto* src = R"(
%foo = func(%f:f32, %u:u32, %i:i32):u32 {
  $B1: {
    %5:u32 = bitcast<u32> %f
    %6:i32 = bitcast<i32> %u
    %7:u32 = bitcast<u32> %i
    %unused:i32 = let %6
    %9:u32 = add %5, %7
    ret %9
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%f:f32, %u:u32, %i:i32):u32 {
  $B2: {
    %6:u32 = bitcast<u32> %f
    %7:i32 = bitcast<i32> %u
    %8:u32 = bitcast<u32> %i
    %unused:i32 = let %7
    %10:u32 = add %6, %8
    ret %10
  }
}
)";

    RunTransform();

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, CountOneBits_GuardsResult) {
    auto* func = b.Function("foo", ty.void_());
    auto* i = b.FunctionParam("i", ty.i32());
    auto* u = b.FunctionParam("u", ty.vec2u());
    func->SetParams({i, u});
    b.Append(func->Block(), [&] {
        auto* ci = b.Call<i32>(core::BuiltinFn::kCountOneBits, i);
        auto* cu = b.Call<vec2<u32>>(core::BuiltinFn::kCountOneBits, u);
        b.Let("ri", ci);
        b.Let("ru", cu);
        b.Return(func);
    });

    auto* src = R"(
%foo = func(%i:i32, %u:vec2<u32>):void {
  $B1: {
    %4:i32 = countOneBits %i
    %5:vec2<u32> = countOneBits %u
    %ri:i32 = let %4
    %ru:vec2<u32> = let %5
    ret
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%i:i32, %u:vec2<u32>):void {
  $B2: {
    %5:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %6:u32 = load %5
    %7:vec2<u32> = construct %6, %6
    %8:i32 = bitcast<i32> %6
    %9:i32 = countOneBits %i
    %10:i32 = or %9, %8
    %11:vec2<u32> = countOneBits %u
    %12:vec2<u32> = or %11, %7
    %ri:i32 = let %10
    %ru:vec2<u32> = let %12
    ret
  }
}
)";

    RunTransform({.count_one_bits_results = true});

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, UnsignedDivMod_ScalarAndVector) {
    auto* x = b.FunctionParam<u32>("x");
    auto* y = b.FunctionParam<u32>("y");
    auto* vx = b.FunctionParam<vec3<u32>>("vx");
    auto* vy = b.FunctionParam<vec3<u32>>("vy");
    auto* func = b.Function("foo", ty.void_());
    func->SetParams({x, y, vx, vy});
    b.Append(func->Block(), [&] {
        b.Let("sd", b.Divide(x, y));
        b.Let("sm", b.Modulo(x, y));
        b.Let("vd", b.Divide(vx, vy));
        b.Let("vm", b.Modulo(vx, vy));
        b.Return(func);
    });

    auto* src = R"(
%foo = func(%x:u32, %y:u32, %vx:vec3<u32>, %vy:vec3<u32>):void {
  $B1: {
    %6:u32 = div %x, %y
    %sd:u32 = let %6
    %8:u32 = mod %x, %y
    %sm:u32 = let %8
    %10:vec3<u32> = div %vx, %vy
    %vd:vec3<u32> = let %10
    %12:vec3<u32> = mod %vx, %vy
    %vm:vec3<u32> = let %12
    ret
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%x:u32, %y:u32, %vx:vec3<u32>, %vy:vec3<u32>):void {
  $B2: {
    %7:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %8:u32 = load %7
    %9:vec3<u32> = construct %8, %8, %8
    %10:u32 = or %x, %8
    %11:u32 = div %10, %y
    %sd:u32 = let %11
    %13:u32 = or %x, %8
    %14:u32 = mod %13, %y
    %sm:u32 = let %14
    %16:vec3<u32> = or %vx, %9
    %17:vec3<u32> = div %16, %vy
    %vd:vec3<u32> = let %17
    %19:vec3<u32> = or %vx, %9
    %20:vec3<u32> = mod %19, %vy
    %vm:vec3<u32> = let %20
    ret
  }
}
)";

    RunTransform({.u32_div_mod_lhs_operands = true});

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, UnsignedDivMod_SkipsSignedFloatAndOtherOps) {
    auto* i1 = b.FunctionParam<i32>("i1");
    auto* i2 = b.FunctionParam<i32>("i2");
    auto* f1 = b.FunctionParam<f32>("f1");
    auto* f2 = b.FunctionParam<f32>("f2");
    auto* u1 = b.FunctionParam<u32>("u1");
    auto* u2 = b.FunctionParam<u32>("u2");
    auto* func = b.Function("foo", ty.void_());
    func->SetParams({i1, i2, f1, f2, u1, u2});
    b.Append(func->Block(), [&] {
        b.Let("id", b.Divide(i1, i2));
        b.Let("im", b.Modulo(i1, i2));
        b.Let("fd", b.Divide(f1, f2));
        b.Let("fm", b.Modulo(f1, f2));
        b.Let("ua", b.Add(u1, u2));
        b.Let("um", b.Multiply(u1, u2));
        b.Return(func);
    });

    auto* src = R"(
%foo = func(%i1:i32, %i2:i32, %f1:f32, %f2:f32, %u1:u32, %u2:u32):void {
  $B1: {
    %8:i32 = div %i1, %i2
    %id:i32 = let %8
    %10:i32 = mod %i1, %i2
    %im:i32 = let %10
    %12:f32 = div %f1, %f2
    %fd:f32 = let %12
    %14:f32 = mod %f1, %f2
    %fm:f32 = let %14
    %16:u32 = add %u1, %u2
    %ua:u32 = let %16
    %18:u32 = mul %u1, %u2
    %um:u32 = let %18
    ret
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  a:f32 @offset(0)
  tint_non_constant_zero:u32 @offset(8)
  b:f32 @offset(16)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%i1:i32, %i2:i32, %f1:f32, %f2:f32, %u1:u32, %u2:u32):void {
  $B2: {
    %9:i32 = div %i1, %i2
    %id:i32 = let %9
    %11:i32 = mod %i1, %i2
    %im:i32 = let %11
    %13:f32 = div %f1, %f2
    %fd:f32 = let %13
    %15:f32 = mod %f1, %f2
    %fm:f32 = let %15
    %17:u32 = add %u1, %u2
    %ua:u32 = let %17
    %19:u32 = mul %u1, %u2
    %um:u32 = let %19
    ret
  }
}
)";

    RunTransform({.u32_div_mod_lhs_operands = true});

    EXPECT_EQ(expect, str());
}

TEST_F(IR_GuardOperandsAndResultsTest, MissingNonConstantZeroFails) {
    auto* func = b.Function("foo", ty.void_());
    b.Append(func->Block(), [&] { b.Return(func); });

    auto* src = R"(
%foo = func():void {
  $B1: {
    ret
  }
}
)";
    EXPECT_EQ(src, str());

    core::ir::transform::ImmediateDataLayout empty_layout;
    GuardOperandsAndResultsConfig config{
        .immediate_data_layout = empty_layout,
        .nontrivial_numeric_convert_results = true,
    };
    auto res = GuardOperandsAndResults(mod, config);
    ASSERT_NE(res, Success);
    EXPECT_EQ(res.Failure().reason,
              "GuardOperandsAndResults requires kNonConstantZero immediate data");
}

TEST_F(IR_GuardOperandsAndResultsTest, NoOptionsEnabled) {
    auto* f = b.FunctionParam<vec2<f32>>("f");
    auto* u = b.FunctionParam<u32>("u");
    auto* h2 = b.FunctionParam<vec2<f16>>("h2");
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({f, u, h2});
    b.Append(func->Block(), [&] {
        auto* h = b.Convert<vec2<f16>>(f);
        auto* bf = b.Bitcast<f32>(u);
        auto* bu = b.Bitcast<u32>(h2);
        auto* packed = b.Call<u32>(core::BuiltinFn::kPack2X16Float, f);
        auto* bits = b.Call<u32>(core::BuiltinFn::kCountOneBits, u);
        b.Let("unused_h", h);
        b.Let("unused_bf", bf);
        b.Return(func, b.Add(b.Add(bu, packed), bits));
    });

    auto* src = R"(
%foo = func(%f:vec2<f32>, %u:u32, %h2:vec2<f16>):u32 {
  $B1: {
    %5:vec2<f16> = convert %f
    %6:f32 = bitcast<f32> %u
    %7:u32 = bitcast<u32> %h2
    %8:u32 = pack2x16float %f
    %9:u32 = countOneBits %u
    %unused_h:vec2<f16> = let %5
    %unused_bf:f32 = let %6
    %12:u32 = add %7, %8
    %13:u32 = add %12, %9
    ret %13
  }
}
)";
    EXPECT_EQ(src, str());

    core::ir::transform::ImmediateDataLayout empty_layout;
    GuardOperandsAndResultsConfig config{
        .immediate_data_layout = empty_layout,
    };
    Run(GuardOperandsAndResults, config);

    EXPECT_EQ(src, str());
}

}  // namespace
}  // namespace tint::core::ir::transform
