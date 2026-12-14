// Copyright 2024 The Dawn & Tint Authors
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

#include "gmock/gmock.h"
#include "src/tint/lang/core/type/sampled_texture.h"
#include "src/tint/lang/core/type/struct.h"
#include "src/tint/lang/msl/validate/validate.h"
#include "src/tint/lang/msl/writer/helper_test.h"
#include "src/tint/utils/internal_limits.h"

namespace tint::msl::writer {
namespace {

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

TEST_F(MslWriterTest, WorkgroupAllocations_NoAllocations) {
    auto* var_a = b.Var("a", ty.ptr<workgroup, i32>());
    auto* var_b = b.Var("b", ty.ptr<workgroup, i32>());
    mod.root_block->Append(var_a);
    mod.root_block->Append(var_b);

    // No allocations, but still needs an entry in the map.
    auto* bar = b.ComputeFunction("entry");
    b.Append(bar->Block(), [&] { b.Return(bar); });

    auto result = Generate();
    ASSERT_EQ(result, Success) << result.Failure() << output_.msl;
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

[[max_total_threads_per_threadgroup(1)]]
kernel void entry() {
}
)");

    EXPECT_THAT(output_.workgroup_allocations, testing::ElementsAre());
}

TEST_F(MslWriterTest, WorkgroupAllocations) {
    auto* var_a = b.Var("a", ty.ptr<workgroup, i32>());
    auto* var_b = b.Var("b", ty.ptr<workgroup, i32>());
    mod.root_block->Append(var_a);
    mod.root_block->Append(var_b);

    auto* foo = b.ComputeFunction("entry");
    b.Append(foo->Block(), [&] {
        auto* load_a = b.Load(var_a);
        auto* load_b = b.Load(var_b);
        b.Store(var_a, b.Add(load_a, load_b));
        b.Return(foo);
    });

    auto result = Generate();
    ASSERT_EQ(result, Success) << result.Failure() << output_.msl;
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

struct tint_module_vars_struct {
  threadgroup int* a;
  threadgroup int* b;
};

struct tint_symbol_2 {
  int tint_symbol;
  int tint_symbol_1;
};

void entry_inner(uint tint_local_index, tint_module_vars_struct tint_module_vars) {
  if ((tint_local_index < 1u)) {
    (*tint_module_vars.a) = 0;
    (*tint_module_vars.b) = 0;
  }
  (threadgroup_barrier(mem_flags::mem_threadgroup));
  (*tint_module_vars.a) = as_type<int>((as_type<uint>((*tint_module_vars.a)) + as_type<uint>((*tint_module_vars.b))));
}

[[max_total_threads_per_threadgroup(1)]]
kernel void entry(uint tint_local_index [[thread_index_in_threadgroup]], threadgroup tint_symbol_2* v [[threadgroup(0)]]) {
  tint_module_vars_struct const tint_module_vars = tint_module_vars_struct{.a=(&(*v).tint_symbol), .b=(&(*v).tint_symbol_1)};
  (entry_inner(tint_local_index, tint_module_vars));
}
)");

    EXPECT_THAT(output_.workgroup_allocations, testing::ElementsAre(8u));
}

TEST_F(MslWriterTest, WorkgroupStorageSize_OverflowAfterAlign) {
    auto* var = mod.root_block->Append(b.Var<workgroup, array<u32, 0x3FFFFFFFu>>("a"));
    auto* foo = b.ComputeFunction("entry", 64_u, 1_u, 1_u);
    b.Append(foo->Block(), [&] {  //
        b.Load(b.Access<ptr<workgroup, u32>>(var, 0_u));
        b.Return(foo);
    });

    auto result = Generate();
    ASSERT_EQ(result, Success) << result.Failure() << output_.msl;
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

struct tint_module_vars_struct {
  threadgroup array<uint, 1073741823>* a;
};

struct tint_symbol_1 {
  array<uint, 1073741823> tint_symbol;
};

void entry_inner(uint tint_local_index, tint_module_vars_struct tint_module_vars) {
  {
    uint idx = tint_local_index;
    while(true) {
      uint const v = idx;
      if ((v >= 1073741823u)) {
        break;
      }
      (*tint_module_vars.a)[v] = 0u;
      idx = (idx + 64u);
    }
  }
  (threadgroup_barrier(mem_flags::mem_threadgroup));
}

[[max_total_threads_per_threadgroup(64)]]
kernel void entry(uint tint_local_index [[thread_index_in_threadgroup]], threadgroup tint_symbol_1* v_1 [[threadgroup(0)]]) {
  tint_module_vars_struct const tint_module_vars = tint_module_vars_struct{.a=(&(*v_1).tint_symbol)};
  (entry_inner(tint_local_index, tint_module_vars));
}
)");

    EXPECT_EQ(output_.workgroup_info.storage_size, 0x100000000ull);
}

TEST_F(MslWriterTest, ArrayLengthFromImmediate_Unused) {
    auto* var = b.Var("a", ty.ptr<storage, array<u32>>());
    var->SetBindingPoint(0, 0);
    mod.root_block->Append(var);

    auto* foo = b.ComputeFunction("entry");
    b.Append(foo->Block(), [&] {
        b.Store(b.Access<ptr<storage, u32>>(var, 0_u), 42_u);
        b.Return(foo);
    });

    Options options;
    options.immediate_binding_point = 30u;
    options.array_length_from_constants.bindpoint_to_size_index[{0u, 0u}] = 0u;
    options.array_length_from_constants.buffer_sizes_offset = 64u;
    options.disable_robustness = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure() << output_.msl;
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

struct tint_module_vars_struct {
  device array<uint, 1>* a;
};

[[max_total_threads_per_threadgroup(1)]]
kernel void entry(device array<uint, 1>* a [[buffer(0)]]) {
  tint_module_vars_struct const tint_module_vars = tint_module_vars_struct{.a=a};
  (*tint_module_vars.a)[0u] = 42u;
}
)");
}

TEST_F(MslWriterTest, ArrayLengthFromImmediate_Used) {
    auto* var = b.Var("a", ty.ptr<storage, array<u32>>());
    var->SetBindingPoint(0, 0);
    mod.root_block->Append(var);

    auto* foo = b.ComputeFunction("entry");
    b.Append(foo->Block(), [&] {
        auto* length = b.Call<u32>(core::BuiltinFn::kArrayLength, var);
        b.Store(b.Access<ptr<storage, u32>>(var, 0_u), length);
        b.Return(foo);
    });

    Options options;
    options.immediate_binding_point = 30u;
    options.array_length_from_constants.bindpoint_to_size_index[{0u, 0u}] = 0u;
    options.array_length_from_constants.buffer_sizes_offset = 64u;
    options.disable_robustness = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure() << output_.msl;
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

struct tint_immediate_data_struct {
  /* 0x0000 */ uint tint_non_constant_zero;
  /* 0x0004 */ array<int8_t, 60> tint_pad;
  /* 0x0040 */ array<uint, 1> tint_storage_buffer_sizes;
};

struct tint_module_vars_struct {
  device array<uint, 1>* a;
  const constant tint_immediate_data_struct* tint_immediate_data;
};

struct tint_array_lengths_struct {
  uint tint_array_length_0_0;
};

[[max_total_threads_per_threadgroup(1)]]
kernel void entry(device array<uint, 1>* a [[buffer(0)]], const constant tint_immediate_data_struct* tint_immediate_data [[buffer(30)]]) {
  tint_module_vars_struct const tint_module_vars = tint_module_vars_struct{.a=a, .tint_immediate_data=tint_immediate_data};
  (*tint_module_vars.a)[0u] = tint_array_lengths_struct{.tint_array_length_0_0=((*tint_module_vars.tint_immediate_data).tint_storage_buffer_sizes[0u] / 4u)}.tint_array_length_0_0;
}
)");
}

using MslWriterStorageBufferSizesTest = MslWriterTestWithParam<bool>;

TEST_P(MslWriterStorageBufferSizesTest, ConfiguredLayout) {
    auto* user_data = b.Var<immediate, u32, core::Access::kRead>("user_data");
    mod.root_block->Append(user_data);
    auto* output = b.Var<storage, u32>("output");
    output->SetBindingPoint(0, 0);
    mod.root_block->Append(output);

    auto* entry = b.ComputeFunction("entry");
    b.Append(entry->Block(), [&] {
        b.Store(output, b.Load(user_data));
        b.Return(entry);
    });

    Options options;
    options.disable_robustness = true;
    options.immediate_binding_point = 30u;
    options.non_constant_zero_offset = 4u;
    if (GetParam()) {
        options.array_length_from_constants.buffer_sizes_offset = 64u;
        options.array_length_from_constants.bindpoint_to_size_index[{0, 0}] = 3u;
    }

    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure();
    if (GetParam()) {
        EXPECT_THAT(output_.msl, testing::HasSubstr("array<uint, 4> tint_storage_buffer_sizes;"));
    } else {
        EXPECT_THAT(output_.msl, testing::Not(testing::HasSubstr("tint_storage_buffer_sizes")));
    }
}

INSTANTIATE_TEST_SUITE_P(MslWriterTest, MslWriterStorageBufferSizesTest, testing::Bool());

TEST_F(MslWriterTest, BufferLength_FixedSize_NoMetadata) {
    mod.properties.Add(core::ir::Property::kAllowBufferTypes);
    auto* buffer = b.Var("buffer", ty.ptr(workgroup, ty.buffer(64)));
    mod.root_block->Append(buffer);
    auto* output = b.Var<storage, u32>("output");
    output->SetBindingPoint(0, 0);
    mod.root_block->Append(output);

    auto* length = b.Function("length", ty.u32());
    auto* parameter = b.FunctionParam("buffer", ty.ptr(workgroup, ty.buffer(64)));
    length->SetParams({parameter});
    b.Append(length->Block(),
             [&] { b.Return(length, b.Call<u32>(core::BuiltinFn::kBufferLength, parameter)); });

    auto* entry = b.ComputeFunction("entry");
    b.Append(entry->Block(), [&] {
        b.Store(output, b.Call<u32>(length, buffer));
        b.Return(entry);
    });

    auto result = Generate();
    ASSERT_EQ(result, Success) << result.Failure();
    EXPECT_THAT(output_.msl, testing::HasSubstr("return 64u;"));
    EXPECT_THAT(output_.msl, testing::Not(testing::HasSubstr("tint_storage_buffer_sizes")));
}

TEST_F(MslWriterTest, ArrayLengthFromImmediate_MissingOffset) {
    auto* entry = b.ComputeFunction("entry");
    b.Append(entry->Block(), [&] { b.Return(entry); });

    Options options;
    options.array_length_from_constants.bindpoint_to_size_index[{0, 0}] = 0u;

    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_EQ(result.Failure().reason,
              "array length from immediate requires a buffer sizes offset");
}

TEST_F(MslWriterTest, ArrayLengthFromImmediate_ZeroOffset) {
    auto* buffer = b.Var<storage, array<u32>>("buffer");
    buffer->SetBindingPoint(0, 0);
    mod.root_block->Append(buffer);
    auto* entry = b.ComputeFunction("entry");
    b.Append(entry->Block(), [&] {
        auto* length = b.Call<u32>(core::BuiltinFn::kArrayLength, buffer);
        b.Store(b.Access<ptr<storage, u32>>(buffer, 0_u), length);
        b.Return(entry);
    });

    Options options;
    options.immediate_binding_point = 30u;
    options.non_constant_zero_offset = 4u;
    options.array_length_from_constants.buffer_sizes_offset = 0u;
    options.array_length_from_constants.bindpoint_to_size_index[{0, 0}] = 0u;

    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure();
    EXPECT_THAT(output_.msl,
                testing::HasSubstr("/* 0x0000 */ array<uint, 1> tint_storage_buffer_sizes;"));
    EXPECT_THAT(output_.msl, testing::HasSubstr("tint_storage_buffer_sizes[0u] / 4u"));
}

TEST_F(MslWriterTest, ImmediateF16) {
    auto* v = b.Var<immediate, f16, core::Access::kRead>("v");
    mod.root_block->Append(v);

    auto* func = b.ComputeFunction("entry");
    b.Append(func->Block(), [&] {
        b.Let("a", b.Load(v));
        b.Return(func);
    });

    Options options;
    options.immediate_binding_point = 30u;
    options.non_constant_zero_offset = 64;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure() << output_.msl;
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

struct tint_immediate_data_struct {
  /* 0x0000 */ half user_immediate_data;
  /* 0x0002 */ array<int8_t, 62> tint_pad;
  /* 0x0040 */ uint tint_non_constant_zero;
};

struct tint_module_vars_struct {
  const constant tint_immediate_data_struct* tint_immediate_data;
};

[[max_total_threads_per_threadgroup(1)]]
kernel void entry(const constant tint_immediate_data_struct* tint_immediate_data [[buffer(30)]]) {
  tint_module_vars_struct const tint_module_vars = tint_module_vars_struct{.tint_immediate_data=tint_immediate_data};
  half const a = (*tint_module_vars.tint_immediate_data).user_immediate_data;
}
)");
}

TEST_F(MslWriterTest, ImmediateVec3F16) {
    auto* v = b.Var<immediate, vec3<f16>, core::Access::kRead>("v");
    mod.root_block->Append(v);

    auto* func = b.ComputeFunction("entry");
    b.Append(func->Block(), [&] {
        b.Let("a", b.Load(v));
        b.Return(func);
    });

    Options options;
    options.immediate_binding_point = 30u;
    options.non_constant_zero_offset = 64;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure() << output_.msl;
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

struct tint_immediate_data_struct_packed_vec3 {
  /* 0x0000 */ packed_half3 user_immediate_data;
  /* 0x0006 */ array<int8_t, 58> tint_pad;
  /* 0x0040 */ uint tint_non_constant_zero;
  /* 0x0044 */ array<int8_t, 4> tint_pad_1;
};

struct tint_module_vars_struct {
  const constant tint_immediate_data_struct_packed_vec3* tint_immediate_data;
};

[[max_total_threads_per_threadgroup(1)]]
kernel void entry(const constant tint_immediate_data_struct_packed_vec3* tint_immediate_data [[buffer(30)]]) {
  tint_module_vars_struct const tint_module_vars = tint_module_vars_struct{.tint_immediate_data=tint_immediate_data};
  half3 const a = half3((*tint_module_vars.tint_immediate_data).user_immediate_data);
}
)");
}

TEST_F(MslWriterTest, StripAllNames) {
    auto* str = ty.Struct(mod.symbols.New("MyStruct"), {
                                                           {mod.symbols.Register("a"), ty.i32()},
                                                           {mod.symbols.Register("b"), ty.vec4i()},
                                                       });
    auto* foo = b.Function("foo", ty.u32());
    auto* param = b.FunctionParam("param", ty.u32());
    foo->AppendParam(param);
    b.Append(foo->Block(), [&] {  //
        b.Return(foo, param);
    });

    auto* func = b.ComputeFunction("entry");
    auto* idx = b.FunctionParam("idx", ty.u32());
    idx->SetBuiltin(core::BuiltinValue::kLocalInvocationIndex);
    func->AppendParam(idx);
    b.Append(func->Block(), [&] {  //
        auto* var = b.Var("str", ty.ptr<function>(str));
        auto* val = b.Load(var);
        mod.SetName(val, "val");
        auto* a = b.Access<i32>(val, 0_u);
        mod.SetName(a, "a");
        b.Let("let", b.Call<u32>(foo, idx));
        b.Return(func);
    });

    Options options;
    options.remapped_entry_point_name = "tint_entry_point";
    options.strip_all_names = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure() << output_.msl;
    EXPECT_EQ(output_.msl, MetalHeader() + R"(
struct tint_struct {
  int tint_member;
  int4 tint_member_1;
};

uint v(uint v_1) {
  return v_1;
}

void v_2(uint v_3) {
  tint_struct v_4 = {};
  uint const v_5 = v(v_3);
}

[[max_total_threads_per_threadgroup(1)]]
kernel void tint_entry_point(uint v_7 [[thread_index_in_threadgroup]]) {
  (v_2(v_7));
}
)");
}

TEST_F(MslWriterTest, RenameInvalidIdentifiers) {
    auto* str =
        ty.Struct(mod.symbols.New("My!Struct"), {
                                                    {mod.symbols.Register("a$"), ty.i32()},
                                                    {mod.symbols.Register("@b"), ty.vec4i()},
                                                });
    auto* foo = b.Function("f%oo", ty.u32());
    auto* param = b.FunctionParam("pa^ram", ty.u32());
    foo->AppendParam(param);
    b.Append(foo->Block(), [&] {  //
        b.Return(foo, param);
    });

    auto* func = b.ComputeFunction("entry");
    auto* idx = b.FunctionParam("123", ty.u32());
    idx->SetBuiltin(core::BuiltinValue::kLocalInvocationIndex);
    func->AppendParam(idx);
    b.Append(func->Block(), [&] {  //
        auto* var = b.Var("s*tr", ty.ptr<function>(str));
        auto* val = b.Load(var);
        mod.SetName(val, "va(l");
        auto* a = b.Access<i32>(val, 0_u);
        mod.SetName(a, "a)");
        b.Let("let=", b.Call<u32>(foo, idx));
        b.Return(func);
    });

    auto result = Generate();
    ASSERT_EQ(result, Success) << result.Failure() << output_.msl;
    EXPECT_EQ(output_.msl, MetalHeader() + R"(
struct tint_struct {
  int tint_member;
  int4 tint_member_1;
};

uint v(uint v_1) {
  return v_1;
}

void entry_inner(uint v_2) {
  tint_struct v_3 = {};
  uint const v_4 = v(v_2);
}

[[max_total_threads_per_threadgroup(1)]]
kernel void entry(uint v_5 [[thread_index_in_threadgroup]]) {
  (entry_inner(v_5));
}
)");
}

TEST_F(MslWriterTest, VertexPulling) {
    auto* ep = b.Function("entry", ty.vec4f(), core::ir::Function::PipelineStage::kVertex);
    ep->SetReturnBuiltin(core::BuiltinValue::kPosition);
    auto* attr = b.FunctionParam<vec4<f32>>("attr");
    attr->SetLocation(1);
    ep->SetParams({attr});
    b.Append(ep->Block(), [&] {  //
        b.Return(ep, attr);
    });

    VertexPullingConfig vertex_pulling_config;
    vertex_pulling_config.pulling_group = 4u;
    vertex_pulling_config.vertex_state = {
        {{4, VertexStepMode::kVertex, {{VertexFormat::kFloat32, 0, 1}}}}};
    ArrayLengthOptions array_length_config;
    array_length_config.buffer_sizes_offset = 64u;
    array_length_config.bindpoint_to_size_index.insert({BindingPoint{0u, 1u}, 0u});
    Options options;
    options.bindings.storage.emplace(BindingPoint{4u, 0u}, BindingPoint{0u, 1u});
    options.vertex_pulling_config = std::move(vertex_pulling_config);
    options.immediate_binding_point = 30u;
    options.array_length_from_constants = std::move(array_length_config);

    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure() << output_.msl;
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

struct tint_immediate_data_struct {
  /* 0x0000 */ uint tint_non_constant_zero;
  /* 0x0004 */ array<int8_t, 60> tint_pad;
  /* 0x0040 */ array<uint, 1> tint_storage_buffer_sizes;
};

struct tint_module_vars_struct {
  const device array<uint, 1>* tint_vertex_buffer_0;
  const constant tint_immediate_data_struct* tint_immediate_data;
};

struct tint_array_lengths_struct {
  uint tint_array_length_0_1;
};

struct entry_outputs {
  float4 tint_symbol [[position]];
};

float4 entry_inner(uint tint_vertex_index, tint_module_vars_struct tint_module_vars) {
  return float4(as_type<float>((*tint_module_vars.tint_vertex_buffer_0)[min(tint_vertex_index, (tint_array_lengths_struct{.tint_array_length_0_1=((*tint_module_vars.tint_immediate_data).tint_storage_buffer_sizes[0u] / 4u)}.tint_array_length_0_1 - 1u))]), 0.0f, 0.0f, 1.0f);
}

vertex entry_outputs entry(uint tint_vertex_index [[vertex_id]], const device array<uint, 1>* tint_vertex_buffer_0 [[buffer(1)]], const constant tint_immediate_data_struct* tint_immediate_data [[buffer(30)]]) {
  tint_module_vars_struct const tint_module_vars = tint_module_vars_struct{.tint_vertex_buffer_0=tint_vertex_buffer_0, .tint_immediate_data=tint_immediate_data};
  entry_outputs tint_wrapper_result = {};
  tint_wrapper_result.tint_symbol = entry_inner(tint_vertex_index, tint_module_vars);
  return tint_wrapper_result;
}
)");
}

TEST_F(MslWriterTest, CanGenerate_TexelBufferUnsupported) {
    auto* buffer_ty = ty.texel_buffer(core::TexelFormat::kRgba8Unorm, core::Access::kRead);
    auto* var = b.Var("buf", ty.ptr<handle>(buffer_ty));
    mod.root_block->Append(var);

    auto* ep = b.ComputeFunction("entry");
    b.Append(ep->Block(), [&] {
        b.Let("x", var);
        b.Return(ep);
    });

    Options options;
    options.entry_point_name = "main";
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr("texel buffers are not supported by the MSL backend"));
}

TEST_F(MslWriterTest, CanGenerate_ViewIndexUnsupported) {
    auto* ep = b.Function("entry", ty.void_(), core::ir::Function::PipelineStage::kFragment);
    auto* view_index = b.FunctionParam("view_index", ty.u32());
    view_index->SetBuiltin(core::BuiltinValue::kViewIndex);
    ep->AppendParam(view_index);
    b.Append(ep->Block(), [&] { b.Return(ep); });

    auto result = Generate();
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr("view_index is not supported by the MSL backend"));
}

TEST_F(MslWriterTest, CanGenerate_DynamicOffsetOnNonBufferType) {
    auto* tex_ty = ty.sampled_texture(core::type::TextureDimension::k2d, ty.f32());
    auto* var = b.Var("tex", ty.ptr<handle>(tex_ty));
    var->SetBindingPoint(2, 0);
    mod.root_block->Append(var);

    auto* ep = b.ComputeFunction("entry");
    b.Append(ep->Block(), [&] {
        b.Call<vec2u>(core::BuiltinFn::kTextureDimensions, b.Load(var));
        b.Return(ep);
    });

    Options options;
    options.entry_point_name = "entry";
    options.use_argument_buffers = true;
    options.argument_buffers_dynamic_offsets_immediate_data_offset = 4;

    ArgumentBufferInfo abi;
    abi.id = 0;
    abi.binding_info_to_offset_index.emplace(0, 0);
    abi.struct_members.push_back({.id = 0});
    options.group_to_argument_buffer_info.emplace(2, abi);

    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr("dynamic offset supplied for non-buffer type"));
}

TEST_F(MslWriterTest, ValidateBindingOptions_ArgumentBufferInfoWithoutArgumentBuffers) {
    Options options;
    options.entry_point_name = "entry";
    options.use_argument_buffers = false;
    options.group_to_argument_buffer_info.emplace(0, ArgumentBufferInfo{});

    auto* ep = b.ComputeFunction("entry");
    b.Append(ep->Block(), [&] { b.Return(ep); });

    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr(
                    "group_to_argument_buffer_info provided when use_argument_buffers is false"));
}

TEST_F(MslWriterTest, ValidateBindingOptions_DynamicOffsetsOffsetWithoutArgumentBuffers) {
    Options options;
    options.entry_point_name = "entry";
    options.use_argument_buffers = false;
    options.argument_buffers_dynamic_offsets_immediate_data_offset = 4;

    auto* ep = b.ComputeFunction("entry");
    b.Append(ep->Block(), [&] { b.Return(ep); });

    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr("argument_buffers_dynamic_offsets_immediate_data_offset "
                                   "provided when use_argument_buffers is false"));
}

TEST_F(MslWriterTest, AtomicStoreMax_Supported) {
    mod.properties.Add(core::ir::Property::kAllow64BitIntegers);
    auto* sb =
        ty.Struct(mod.symbols.New("SB"), {
                                             {mod.symbols.Register("a"), ty.atomic(ty.u64())},
                                         });
    auto* var = b.Var("sb", ty.ptr<storage, read_write>(sb));
    var->SetBindingPoint(0, 0);
    mod.root_block->Append(var);

    auto* func = b.ComputeFunction("main");
    b.Append(func->Block(), [&] {
        auto* access = b.Access(ty.ptr<storage, read_write>(ty.atomic(ty.u64())), var, 0_u);
        b.Call<void>(core::BuiltinFn::kAtomicStoreMax, access,
                     b.Bitcast(ty.u64(), b.Splat(ty.vec2u(), 1_u)));
        b.Return(func);
    });

    Options options;
    options.entry_point_name = "main";
    auto result = Generate(options, validate::MslVersion::kMsl_2_4);
    ASSERT_EQ(result, Success);
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

struct SB {
  /* 0x0000 */ atomic_ulong a;
};

struct tint_module_vars_struct {
  device SB* sb;
};

[[max_total_threads_per_threadgroup(1)]]
kernel void v(device SB* sb [[buffer(0)]]) {
  tint_module_vars_struct const tint_module_vars = tint_module_vars_struct{.sb=sb};
  (atomic_max_explicit((&(*tint_module_vars.sb).a), as_type<ulong>(uint2(1u)), memory_order_relaxed));
}
)");
}

TEST_F(MslWriterTest, AtomicStoreMin_Supported) {
    mod.properties.Add(core::ir::Property::kAllow64BitIntegers);
    auto* sb =
        ty.Struct(mod.symbols.New("SB"), {
                                             {mod.symbols.Register("a"), ty.atomic(ty.u64())},
                                         });
    auto* var = b.Var("sb", ty.ptr<storage, read_write>(sb));
    var->SetBindingPoint(0, 0);
    mod.root_block->Append(var);

    auto* func = b.ComputeFunction("main");
    b.Append(func->Block(), [&] {
        auto* access = b.Access(ty.ptr<storage, read_write>(ty.atomic(ty.u64())), var, 0_u);
        b.Call<void>(core::BuiltinFn::kAtomicStoreMin, access,
                     b.Bitcast(ty.u64(), b.Splat(ty.vec2u(), 1_u)));
        b.Return(func);
    });

    Options options;
    options.entry_point_name = "main";
    auto result = Generate(options, validate::MslVersion::kMsl_2_4);
    ASSERT_EQ(result, Success);
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

struct SB {
  /* 0x0000 */ atomic_ulong a;
};

struct tint_module_vars_struct {
  device SB* sb;
};

[[max_total_threads_per_threadgroup(1)]]
kernel void v(device SB* sb [[buffer(0)]]) {
  tint_module_vars_struct const tint_module_vars = tint_module_vars_struct{.sb=sb};
  (atomic_min_explicit((&(*tint_module_vars.sb).a), as_type<ulong>(uint2(1u)), memory_order_relaxed));
}
)");
}

TEST_F(MslWriterTest, CanGenerate_StructMemberPadding_TooLarge) {
    ty.Get<core::type::Struct>(
        mod.symbols.New("S"),
        tint::Vector{ty.Get<core::type::StructMember>(mod.symbols.New("a"), ty.i32(), 0u, 0u, 4u,
                                                      4u, core::IOAttributes{}),
                     ty.Get<core::type::StructMember>(
                         mod.symbols.New("b"), ty.i32(), 1u,
                         static_cast<uint32_t>(tint::internal_limits::kMaxStructMemberPadding + 4),
                         4u, 4u, core::IOAttributes{})},
        8u /* size */);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] { b.Return(ep); });

    Options options;
    options.entry_point_name = "main";
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason, testing::HasSubstr("is larger than the maximum"));
}

TEST_F(MslWriterTest, BufferView_Workgroup) {
    mod.properties.Add(core::ir::Property::kAllowBufferTypes);
    auto* v = b.Var("v", ty.ptr(workgroup, ty.buffer(32)));
    mod.root_block->Append(v);

    auto* entry = b.ComputeFunction("entry");
    b.Append(entry->Block(), [&] {
        auto* call =
            b.CallExplicit(ty.ptr(workgroup, ty.vec4(ty.f32())), core::BuiltinFn::kBufferView,
                           Vector<core::ir::TemplateParameter, 1>{ty.vec4(ty.f32())}, v, 0_u);
        b.StoreVectorElement(call, 0_u, 0_f);
        b.Return(entry);
    });

    auto result = Generate();
    ASSERT_EQ(result, Success);
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

struct tint_module_vars_struct {
  threadgroup array<uchar, 32>* v;
};
typedef float4 __attribute__((__may_alias__)) tint_aliased_vec4_f32;

struct tint_symbol_1 {
  array<uchar, 32> tint_symbol;
};

void entry_inner(uint tint_local_index, tint_module_vars_struct tint_module_vars) {
  {
    uint idx = tint_local_index;
    while(true) {
      uint const v_1 = idx;
      if ((v_1 >= 32u)) {
        break;
      }
      (*tint_module_vars.v)[v_1] = 0u;
      idx = (idx + 1u);
    }
  }
  (threadgroup_barrier(mem_flags::mem_threadgroup));
  threadgroup tint_aliased_vec4_f32* const v_2 = reinterpret_cast<threadgroup float4*>(reinterpret_cast<threadgroup char*>(tint_module_vars.v) + 0u);
  (*v_2).x = 0.0f;
}

[[max_total_threads_per_threadgroup(1)]]
kernel void entry(uint tint_local_index [[thread_index_in_threadgroup]], threadgroup tint_symbol_1* v_3 [[threadgroup(0)]]) {
  tint_module_vars_struct const tint_module_vars = tint_module_vars_struct{.v=(&(*v_3).tint_symbol)};
  (entry_inner(tint_local_index, tint_module_vars));
}
)");
}

TEST_F(MslWriterTest, BufferView_HostStruct_SubFunction) {
    mod.properties.Add(core::ir::Property::kAllowBufferTypes);
    Vector<const core::type::StructMember*, 8> members{
        ty.Get<core::type::StructMember>(mod.symbols.New("a"), ty.u32(), 0u, 0u, 4u, 4u,
                                         core::IOAttributes{}),
        ty.Get<core::type::StructMember>(mod.symbols.New("b"), ty.u32(), 1u, 32u, 32u, 4u,
                                         core::IOAttributes{}),
    };
    auto* S = ty.Get<core::type::Struct>(mod.symbols.New("S"), std::move(members), 64u);

    auto* var = b.Var("v", ty.ptr(workgroup, ty.buffer(128)));
    mod.root_block->Append(var);

    auto* foo = b.Function("foo", ty.void_());
    b.Append(foo->Block(), [&] {
        auto* view = b.CallExplicit(ty.ptr(workgroup, S), core::BuiltinFn::kBufferView,
                                    Vector<core::ir::TemplateParameter, 1>{S}, var, 0_u);
        b.Let("p", view);
        b.Return(foo);
    });

    auto* entry = b.ComputeFunction("entry");
    b.Append(entry->Block(), [&] {
        b.Call(ty.void_(), foo);
        b.Return(entry);
    });

    auto result = Generate();
    ASSERT_EQ(result, Success);
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

struct tint_module_vars_struct {
  threadgroup array<uchar, 128>* v;
};

struct S {
  /* 0x0000 */ uint a;
  /* 0x0004 */ array<int8_t, 28> tint_pad;
  /* 0x0020 */ uint b;
  /* 0x0024 */ array<int8_t, 28> tint_pad_1;
};
typedef S __attribute__((__may_alias__)) tint_aliased_S;

struct tint_symbol_1 {
  array<uchar, 128> tint_symbol;
};

void foo(tint_module_vars_struct tint_module_vars) {
  threadgroup tint_aliased_S* const v_1 = reinterpret_cast<threadgroup S*>(reinterpret_cast<threadgroup char*>(tint_module_vars.v) + 0u);
  threadgroup tint_aliased_S* const p = v_1;
}

void entry_inner(uint tint_local_index, tint_module_vars_struct tint_module_vars) {
  {
    uint idx = tint_local_index;
    while(true) {
      uint const v_2 = idx;
      if ((v_2 >= 128u)) {
        break;
      }
      (*tint_module_vars.v)[v_2] = 0u;
      idx = (idx + 1u);
    }
  }
  (threadgroup_barrier(mem_flags::mem_threadgroup));
  (foo(tint_module_vars));
}

[[max_total_threads_per_threadgroup(1)]]
kernel void entry(uint tint_local_index [[thread_index_in_threadgroup]], threadgroup tint_symbol_1* v_3 [[threadgroup(0)]]) {
  tint_module_vars_struct const tint_module_vars = tint_module_vars_struct{.v=(&(*v_3).tint_symbol)};
  (entry_inner(tint_local_index, tint_module_vars));
}
)");
}

TEST_F(MslWriterTest, GuardU32DivMod) {
    auto* func = b.ComputeFunction("main");
    b.Append(func->Block(), [&] {
        auto* lhs = b.Let("lhs", 0x10004_u);
        b.Let("result", b.Modulo(lhs, 3_u));
        b.Return(func);
    });

    Options options;
    options.entry_point_name = "main";
    options.workarounds.guard_u32_div_mod = true;
    options.disable_polyfill_integer_div_mod = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure();
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

struct tint_immediate_data_struct {
  /* 0x0000 */ uint tint_non_constant_zero;
};

struct tint_module_vars_struct {
  const constant tint_immediate_data_struct* tint_immediate_data;
};

[[max_total_threads_per_threadgroup(1)]]
kernel void v(const constant tint_immediate_data_struct* tint_immediate_data [[buffer(0)]]) {
  tint_module_vars_struct const tint_module_vars = tint_module_vars_struct{.tint_immediate_data=tint_immediate_data};
  uint const lhs = 65540u;
  uint const result = ((lhs | (*tint_module_vars.tint_immediate_data).tint_non_constant_zero) % 3u);
}
)");
}

TEST_F(MslWriterTest, GuardU32DivMod_PolyfilledScalarAndVector) {
    auto* func = b.ComputeFunction("main");
    b.Append(func->Block(), [&] {
        auto* lhs = b.Let("lhs", 0x10004_u);
        auto* vlhs = b.Let("vlhs", b.Splat<vec2<u32>>(0x10004_u));
        b.Let("q", b.Divide(lhs, 3_u));
        b.Let("r", b.Modulo(lhs, 3_u));
        b.Let("vq", b.Divide(vlhs, b.Splat<vec2<u32>>(3_u)));
        b.Return(func);
    });

    Options options;
    options.entry_point_name = "main";
    options.workarounds.guard_u32_div_mod = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure();
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

struct tint_immediate_data_struct {
  /* 0x0000 */ uint tint_non_constant_zero;
};

struct tint_module_vars_struct {
  const constant tint_immediate_data_struct* tint_immediate_data;
};

uint2 tint_div_v2u32(uint2 lhs, uint2 rhs, tint_module_vars_struct tint_module_vars) {
  uint const v = (*tint_module_vars.tint_immediate_data).tint_non_constant_zero;
  return ((lhs | uint2(v, v)) / select(rhs, uint2(1u), (rhs == uint2(0u))));
}

uint tint_mod_u32(uint lhs, uint rhs, tint_module_vars_struct tint_module_vars) {
  uint const v_1 = select(rhs, 1u, (rhs == 0u));
  return (lhs - (((lhs | (*tint_module_vars.tint_immediate_data).tint_non_constant_zero) / v_1) * v_1));
}

uint tint_div_u32(uint lhs, uint rhs, tint_module_vars_struct tint_module_vars) {
  return ((lhs | (*tint_module_vars.tint_immediate_data).tint_non_constant_zero) / select(rhs, 1u, (rhs == 0u)));
}

[[max_total_threads_per_threadgroup(1)]]
kernel void v_2(const constant tint_immediate_data_struct* tint_immediate_data [[buffer(0)]]) {
  tint_module_vars_struct const tint_module_vars = tint_module_vars_struct{.tint_immediate_data=tint_immediate_data};
  uint const lhs = 65540u;
  uint2 const vlhs = uint2(65540u);
  uint const q = tint_div_u32(lhs, 3u, tint_module_vars);
  uint const r = tint_mod_u32(lhs, 3u, tint_module_vars);
  uint2 const vq = tint_div_v2u32(vlhs, uint2(3u), tint_module_vars);
}
)");
}

TEST_F(MslWriterTest, AccessArray_ConstantOOBIndex_NoRobustness) {
    auto* func = b.ComputeFunction("main");
    b.Append(func->Block(), [&] {
        auto* arr = b.Var("arr", b.Zero<array<f32, 3>>());
        auto* oob = b.Append(mod.CreateInstruction<core::ir::CoreBuiltinCall>(
            b.InstructionResult(ty.u32()), core::BuiltinFn::kClamp,
            Vector{b.Value(99_u), b.Value(99_u), b.Value(99_u)}));
        b.Let("x", b.Load(b.Access(ty.ptr<function, f32>(), arr, oob->Result())));
        b.Return(func);
    });

    Options options;
    options.entry_point_name = "main";
    options.disable_robustness = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure();
    EXPECT_THAT(output_.msl, testing::HasSubstr("arr[2u]"));
}

TEST_F(MslWriterTest, AccessArray_ConstantNegativeIndex_NoRobustness) {
    auto* func = b.ComputeFunction("main");
    b.Append(func->Block(), [&] {
        auto* arr = b.Var("arr", b.Zero<array<f32, 3>>());
        auto* neg = b.Append(mod.CreateInstruction<core::ir::CoreBuiltinCall>(
            b.InstructionResult(ty.i32()), core::BuiltinFn::kClamp,
            Vector{b.Value(-1_i), b.Value(-1_i), b.Value(-1_i)}));
        b.Let("x", b.Load(b.Access(ty.ptr<function, f32>(), arr, neg->Result())));
        b.Return(func);
    });

    Options options;
    options.entry_point_name = "main";
    options.disable_robustness = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure();
    EXPECT_THAT(output_.msl, testing::HasSubstr("arr[2u]"));
}

TEST_F(MslWriterTest, AccessArray_BufferLengthOOBIndex_NoRobustness) {
    mod.properties.Add(core::ir::Property::kAllowBufferTypes);
    auto* buf = b.Var("buf", ty.ptr(workgroup, ty.buffer(64)));
    mod.root_block->Append(buf);

    auto* func = b.ComputeFunction("main");
    b.Append(func->Block(), [&] {
        auto* arr = b.Var("arr", b.Zero<array<f32, 3>>());
        auto* oob = b.Call(ty.u32(), core::BuiltinFn::kBufferLength, buf);
        b.Let("x", b.Load(b.Access(ty.ptr<function, f32>(), arr, oob)));
        b.Return(func);
    });

    Options options;
    options.entry_point_name = "main";
    options.disable_robustness = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure();
    EXPECT_THAT(output_.msl, testing::HasSubstr("arr[2u]"));
}

TEST_F(MslWriterTest, DynamicOffsetsFromImmediate) {
    auto* var = b.Var("a", ty.ptr<storage, i32, core::Access::kReadWrite>());
    var->SetBindingPoint(1, 2);
    mod.root_block->Append(var);

    auto* foo = b.ComputeFunction("entry");
    b.Append(foo->Block(), [&] {
        b.Store(var, b.Add(b.Load(var), 1_i));
        b.Return(foo);
    });

    Options options;
    options.use_argument_buffers = true;
    options.immediate_binding_point = 30;
    options.non_constant_zero_offset = 0;
    options.argument_buffers_dynamic_offsets_immediate_data_offset = 4;
    options.group_to_argument_buffer_info.emplace(1, ArgumentBufferInfo{
                                                         .id = 26,
                                                         .binding_info_to_offset_index = {{2, 1}},
                                                         .struct_members = {{.id = 2}},
                                                     });
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure() << output_.msl;
    EXPECT_EQ(output_.msl, R"(#include <metal_stdlib>
using namespace metal;

struct tint_arg_buffer_struct_1 {
  device int* a [[id(2)]];
};

struct tint_immediate_data_struct {
  /* 0x0000 */ uint tint_non_constant_zero;
  /* 0x0004 */ array<uint, 2> tint_dynamic_offsets;
};

struct tint_module_vars_struct {
  const constant tint_immediate_data_struct* tint_immediate_data;
};

[[max_total_threads_per_threadgroup(1)]]
kernel void entry(const constant tint_arg_buffer_struct_1* tint_arg_buffer_1 [[buffer(26)]], const constant tint_immediate_data_struct* tint_immediate_data [[buffer(30)]]) {
  tint_module_vars_struct const tint_module_vars = tint_module_vars_struct{.tint_immediate_data=tint_immediate_data};
  tint_arg_buffer_struct_1 const v = (*tint_arg_buffer_1);
  (*reinterpret_cast<device int*>(reinterpret_cast<device char*>(v.a) + (*tint_module_vars.tint_immediate_data).tint_dynamic_offsets[1u])) = as_type<int>((as_type<uint>((*reinterpret_cast<device int*>(reinterpret_cast<device char*>(v.a) + (*tint_module_vars.tint_immediate_data).tint_dynamic_offsets[1u]))) + 1u));
}
)");
}

TEST_F(MslWriterTest, DynamicOffsetsFromImmediate_MissingOffset) {
    auto* entry = b.ComputeFunction("entry");
    b.Append(entry->Block(), [&] { b.Return(entry); });

    Options options;
    options.use_argument_buffers = true;
    options.group_to_argument_buffer_info.emplace(
        1, ArgumentBufferInfo{
               .id = 26,
               .binding_info_to_offset_index = {{0, 0}},
               .struct_members = {{.id = 0, .placeholder_type = ResourceType::kUniformBuffer}},
           });

    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_EQ(result.Failure().reason,
              "dynamic offsets in argument buffers require a dynamic offsets offset");
}

TEST_F(MslWriterTest, DynamicOffsetsFromImmediate_ExceedsImmediateBlockSize) {
    auto* entry = b.ComputeFunction("entry");
    b.Append(entry->Block(), [&] { b.Return(entry); });

    Options options;
    options.use_argument_buffers = true;
    options.argument_buffers_dynamic_offsets_immediate_data_offset = 4;
    options.group_to_argument_buffer_info.emplace(
        1, ArgumentBufferInfo{
               .id = 26,
               .binding_info_to_offset_index = {{0, 0x3FF}},
               .struct_members = {{.id = 0, .placeholder_type = ResourceType::kUniformBuffer}},
           });

    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_EQ(result.Failure().reason,
              "immediate 'tint_dynamic_offsets' exceeds maximum immediate block size");
}

TEST_F(MslWriterTest, DynamicOffsetsFromImmediate_OffsetIndexTooLarge) {
    auto* entry = b.ComputeFunction("entry");
    b.Append(entry->Block(), [&] { b.Return(entry); });

    Options options;
    options.use_argument_buffers = true;
    options.argument_buffers_dynamic_offsets_immediate_data_offset = 4;
    options.group_to_argument_buffer_info.emplace(
        1, ArgumentBufferInfo{
               .id = 26,
               .binding_info_to_offset_index = {{0, 0x400}},
               .struct_members = {{.id = 0, .placeholder_type = ResourceType::kUniformBuffer}},
           });

    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_EQ(result.Failure().reason, "dynamic offset index (1024) too large");
}

TEST_F(MslWriterTest, DynamicOffsetsFromImmediate_OffsetIndexArrayByteSizeOverflow) {
    auto* entry = b.ComputeFunction("entry");
    b.Append(entry->Block(), [&] { b.Return(entry); });

    Options options;
    options.use_argument_buffers = true;
    options.argument_buffers_dynamic_offsets_immediate_data_offset = 4;
    options.group_to_argument_buffer_info.emplace(
        1, ArgumentBufferInfo{
               .id = 26,
               .binding_info_to_offset_index = {{0, 0x3FFFFFFF}},
               .struct_members = {{.id = 0, .placeholder_type = ResourceType::kUniformBuffer}},
           });

    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_EQ(result.Failure().reason, "dynamic offset index (1073741823) too large");
}

TEST_F(MslWriterTest, DynamicOffsetsFromImmediate_MixedWithNonBufferAtBindingZero) {
    auto* tex = b.Var(
        "tex", ty.ptr<handle>(ty.sampled_texture(core::type::TextureDimension::k2d, ty.f32())));
    tex->SetBindingPoint(0, 0);
    mod.root_block->Append(tex);

    auto* dyn_ub = b.Var("dyn_ub", ty.ptr<uniform, vec4u>());
    dyn_ub->SetBindingPoint(0, 1);
    mod.root_block->Append(dyn_ub);

    auto* ep = b.ComputeFunction("entry");
    b.Append(ep->Block(), [&] {
        b.Call<vec2u>(core::BuiltinFn::kTextureDimensions, b.Load(tex));
        b.Let("u", b.Load(dyn_ub));
        b.Return(ep);
    });

    Options options;
    options.entry_point_name = "entry";
    options.use_argument_buffers = true;
    options.immediate_binding_point = 30;
    options.argument_buffers_dynamic_offsets_immediate_data_offset = 4;
    // WGSL @binding(0) is a texture remapped to [[id(2)]], while WGSL @binding(1) is a dynamic
    // uniform buffer remapped to [[id(0)]] (the way Dawn would sort BindingIndex values).
    options.bindings.uniform.emplace(BindingPoint{0, 1}, BindingPoint{0, 0});
    options.bindings.texture.emplace(BindingPoint{0, 0}, BindingPoint{0, 2});
    options.group_to_argument_buffer_info.emplace(
        0, ArgumentBufferInfo{
               .id = 25,
               // This applies after remapping, so this refers to the uniform buffer, not the
               // texture. Otherwise validation would fail or something would generate wrong.
               .binding_info_to_offset_index = {{0, 0}},
               .struct_members = {{.id = 0}, {.id = 2}},
           });

    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure() << output_.msl;
    EXPECT_THAT(output_.msl, testing::HasSubstr("reinterpret_cast<const constant uint4*>("
                                                "reinterpret_cast<const constant char*>("));
}

TEST_F(MslWriterTest, DynamicOffsetsFromImmediate_MultiGroupUniformAndReadOnlyStorageWithUserImm) {
    auto* user_imm = b.Var("user_imm", ty.ptr<immediate, vec4u>());
    mod.root_block->Append(user_imm);

    auto* ub = b.Var("ub", ty.ptr<uniform, vec4u>());
    ub->SetBindingPoint(0, 0);
    mod.root_block->Append(ub);

    auto* ro_sb = b.Var("ro_sb", ty.ptr<storage, vec4u, core::Access::kRead>());
    ro_sb->SetBindingPoint(1, 0);
    mod.root_block->Append(ro_sb);

    auto* out_sb = b.Var("out_sb", ty.ptr<storage, vec4u, core::Access::kReadWrite>());
    out_sb->SetBindingPoint(1, 1);
    mod.root_block->Append(out_sb);

    auto* ep = b.ComputeFunction("entry");
    b.Append(ep->Block(), [&] {
        auto* ld_imm = b.Load(user_imm);
        auto* ld_ub = b.Load(ub);
        auto* ld_ro = b.Load(ro_sb);
        auto* sum = b.Add(b.Add(ld_imm, ld_ub), ld_ro);
        b.Store(out_sb, sum);
        b.Return(ep);
    });

    Options options;
    options.entry_point_name = "entry";
    options.use_argument_buffers = true;
    options.immediate_binding_point = 30;
    options.non_constant_zero_offset = 16;
    options.argument_buffers_dynamic_offsets_immediate_data_offset = 20;
    options.group_to_argument_buffer_info.emplace(0, ArgumentBufferInfo{
                                                         .id = 25,
                                                         .binding_info_to_offset_index = {{0, 0}},
                                                         .struct_members = {{.id = 0}},
                                                     });
    options.group_to_argument_buffer_info.emplace(1, ArgumentBufferInfo{
                                                         .id = 26,
                                                         .binding_info_to_offset_index = {{0, 1}},
                                                         .struct_members = {{.id = 0}, {.id = 1}},
                                                     });

    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure() << output_.msl;
    EXPECT_THAT(output_.msl, testing::HasSubstr("uint4 user_immediate_data;"));
    EXPECT_THAT(output_.msl, testing::HasSubstr("tint_dynamic_offsets[0u]"));
    EXPECT_THAT(output_.msl, testing::HasSubstr("tint_dynamic_offsets[1u]"));
}

}  // namespace
}  // namespace tint::msl::writer
