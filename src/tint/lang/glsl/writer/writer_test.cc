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
#include "src/tint/lang/glsl/writer/helper_test.h"
#include "src/tint/utils/internal_limits.h"

namespace tint::glsl::writer {
namespace {

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

TEST_F(GlslWriterTest, StripAllNames) {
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

    auto* func = b.ComputeFunction("main");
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
    options.strip_all_names = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason << output_.glsl;
    EXPECT_EQ(output_.glsl, GlslHeader() + R"(

struct tint_struct {
  int member_0;
  ivec4 member_1;
};

uint v(uint v_1) {
  return v_1;
}
void v_2(uint v_3) {
  tint_struct v_4 = tint_struct(0, ivec4(0));
  uint v_5 = v(v_3);
}
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
void main() {
  v_2(gl_LocalInvocationIndex);
}
)");
}

TEST_F(GlslWriterTest, RenameInvalidIdentifiers) {
    auto* str =
        ty.Struct(mod.symbols.New("MyStruct!"), {
                                                    {mod.symbols.Register("$a"), ty.i32()},
                                                    {mod.symbols.Register("b@"), ty.vec4i()},
                                                });
    auto* foo = b.Function("f%oo", ty.u32());
    auto* param = b.FunctionParam("pa^ram", ty.u32());
    foo->AppendParam(param);
    b.Append(foo->Block(), [&] {  //
        b.Return(foo, param);
    });

    auto* func = b.ComputeFunction("main");
    auto* idx = b.FunctionParam("123", ty.u32());
    idx->SetBuiltin(core::BuiltinValue::kLocalInvocationIndex);
    func->AppendParam(idx);
    b.Append(func->Block(), [&] {  //
        auto* var = b.Var("&str", ty.ptr<function>(str));
        auto* val = b.Load(var);
        mod.SetName(val, "va(l");
        auto* a = b.Access<i32>(val, 0_u);
        mod.SetName(a, ")a");
        b.Let("let=", b.Call<u32>(foo, idx));
        b.Return(func);
    });

    auto result = Generate();
    ASSERT_EQ(result, Success) << result.Failure().reason << output_.glsl;
    EXPECT_EQ(output_.glsl, GlslHeader() + R"(

struct tint_struct {
  int member_0;
  ivec4 member_1;
};

uint v(uint v_1) {
  return v_1;
}
void main_inner(uint v_2) {
  tint_struct v_3 = tint_struct(0, ivec4(0));
  uint v_4 = v(v_2);
}
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
void main() {
  main_inner(gl_LocalInvocationIndex);
}
)");
}

TEST_F(GlslWriterTest, StripAllNames_CombinedTextureSamplerName) {
    BindingPoint texture_bp{1, 2};
    BindingPoint sampler_bp{3, 4};
    auto* tex_ty = ty.sampled_texture(core::type::TextureDimension::k2d, ty.f32());
    auto* texture = b.Var("texture", ty.ptr<handle>(tex_ty));
    auto* sampler = b.Var("sampler", ty.ptr<handle>(ty.sampler()));
    texture->SetBindingPoint(texture_bp.group, texture_bp.binding);
    sampler->SetBindingPoint(sampler_bp.group, sampler_bp.binding);
    mod.root_block->Append(texture);
    mod.root_block->Append(sampler);

    auto* func = b.Function("main", ty.void_(), core::ir::Function::PipelineStage::kFragment);
    b.Append(func->Block(), [&] {  //
        auto* t = b.Load(texture);
        auto* s = b.Load(sampler);
        b.Let("value",
              b.Call<vec4<f32>>(core::BuiltinFn::kTextureSample, t, s, b.Zero<vec2<f32>>()));
        b.Return(func);
    });

    Options options;
    options.strip_all_names = true;
    options.sampler_texture_to_name.insert(
        {CombinedTextureSamplerPair{texture_bp, sampler_bp}, "tint_combined_texture_sampler"});
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason << output_.glsl;
    EXPECT_EQ(output_.glsl, GlslHeader() + R"(precision highp float;
precision highp int;

uniform highp sampler2D tint_combined_texture_sampler;
void main() {
  vec4 v = texture(tint_combined_texture_sampler, vec2(0.0f));
}
)");
}

TEST_F(GlslWriterTest, CanGenerate_TexelBufferUnsupported) {
    auto* buffer_ty = ty.texel_buffer(core::TexelFormat::kRgba8Unorm, core::Access::kRead);
    auto* var = b.Var("buf", ty.ptr<handle>(buffer_ty));
    mod.root_block->Append(var);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        b.Let("x", var);
        b.Return(ep);
    });

    Options options;
    options.entry_point_name = "main";
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr("texel buffers are not supported by the GLSL backend"));
}

TEST_F(GlslWriterTest, CanGenerate_ViewIndexUnsupported) {
    auto* ep = b.Function("main", ty.void_(), core::ir::Function::PipelineStage::kFragment);
    auto* view_index = b.FunctionParam("view_index", ty.u32());
    view_index->SetBuiltin(core::BuiltinValue::kViewIndex);
    ep->AppendParam(view_index);
    b.Append(ep->Block(), [&] { b.Return(ep); });

    auto result = Generate();
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr("view_index is not supported by the GLSL backend"));
}

TEST_F(GlslWriterTest, CanGenerate_AtomicStoreMax_Unsupported) {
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
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr(
                    "64-bit (vec2u) atomic operations are not yet supported by the GLSL backend"));
}

TEST_F(GlslWriterTest, CanGenerate_AtomicStoreMin_Unsupported) {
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
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr(
                    "64-bit (vec2u) atomic operations are not yet supported by the GLSL backend"));
}

TEST_F(GlslWriterTest, WorkgroupStorageSize_OverflowAfterAlign) {
    auto* var = mod.root_block->Append(b.Var<workgroup, array<u32, 0x3FFFFFFFu>>("a"));
    auto* foo = b.ComputeFunction("main", 64_u, 1_u, 1_u);
    b.Append(foo->Block(), [&] {  //
        b.Load(b.Access<ptr<workgroup, u32>>(var, 0_u));
        b.Return(foo);
    });

    auto result = Generate();
    ASSERT_EQ(result, Success) << result.Failure() << output_.glsl;
    EXPECT_EQ(output_.glsl, GlslHeader() + R"(
shared uint a[1073741823];
void main_inner(uint tint_local_index) {
  {
    uint idx = tint_local_index;
    while(true) {
      uint v = idx;
      if ((v >= 1073741823u)) {
        break;
      }
      a[v] = 0u;
      {
        idx = (idx + 64u);
      }
    }
  }
  barrier();
}
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;
void main() {
  main_inner(gl_LocalInvocationIndex);
}
)");

    EXPECT_EQ(output_.workgroup_info.storage_size, 0x100000000ull);
}

TEST_F(GlslWriterTest, CanGenerate_StructMemberPadding_TooLarge) {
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

TEST_F(GlslWriterTest, U16_Via_BufferView) {
    mod.properties.Add(core::ir::Property::kAllowBufferTypes);
    auto* v = b.Var(ty.ptr(storage, ty.unsized_buffer()));
    v->SetBindingPoint(0, 0);
    mod.root_block->Append(v);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        auto* view1 = b.CallExplicit(ty.ptr(storage, ty.f16()), core::BuiltinFn::kBufferView,
                                     Vector<core::ir::TemplateParameter, 1>{ty.f16()}, v, 0_u);
        b.Load(view1);
        auto* view2 = b.CallExplicit(ty.ptr(storage, ty.u32()), core::BuiltinFn::kBufferView,
                                     Vector<core::ir::TemplateParameter, 1>{ty.u32()}, v, 0_u);
        b.Load(view2);
        b.Return(ep);
    });

    auto result = Generate();
    ASSERT_EQ(result, Success) << result.Failure() << output_.glsl;
    EXPECT_EQ(output_.glsl, GlslHeader() + R"(#extension GL_AMD_gpu_shader_int16: require
#extension GL_AMD_gpu_shader_half_float: require

layout(binding = 0, std430)
buffer tint_symbol_1_ssbo {
  uint16_t inner[];
} v;
uint tint_bitcast_from_16bit(u16vec2 src) {
  return packFloat2x16(uint16BitsToFloat16(src));
}
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
void main() {
  uint v_1 = ((mix(0u, 0u, ((uint(v.inner.length()) * 2u) < 2u)) * 1u) / 2u);
  uint16BitsToFloat16(v.inner[v_1]);
  uint v_2 = ((mix(0u, 0u, ((uint(v.inner.length()) * 2u) < 4u)) * 1u) / 2u);
  tint_bitcast_from_16bit(u16vec2(v.inner[v_2], v.inner[(v_2 + 1u)]));
}
)");
}

TEST_F(GlslWriterTest, ArrayLengthFromImmediate) {
    auto* buffer = b.Var("buffer", ty.ptr<storage, array<u32>>());
    buffer->SetBindingPoint(0, 0);
    mod.root_block->Append(buffer);

    auto* func = b.ComputeFunction("main");
    b.Append(func->Block(), [&] {
        auto* length = b.Call<u32>(core::BuiltinFn::kArrayLength, buffer);
        b.Store(b.Access<ptr<storage, u32>>(buffer, 0_u), length);
        b.Return(func);
    });

    Options options;
    options.disable_robustness = true;
    options.array_length_from_immediate.buffer_sizes_offset = 4;
    options.array_length_from_immediate.bindpoint_to_size_index[{0, 0}] = 1;

    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason << output_.glsl;
    EXPECT_THAT(output_.glsl,
                testing::HasSubstr("layout(location = 0) uniform uint tint_immediates[3]"));
    EXPECT_THAT(output_.glsl, testing::HasSubstr("tint_immediates[2u] / 4u"));
    EXPECT_THAT(output_.glsl, testing::Not(testing::HasSubstr(".length()")));
    EXPECT_THAT(output_.glsl, testing::Not(testing::HasSubstr("tint_storage_buffer_sizes_block")));
}

TEST_F(GlslWriterTest, ArrayLengthFromImmediateWithRemappedBinding) {
    auto* buffer = b.Var("buffer", ty.ptr<storage, array<u32>>());
    buffer->SetBindingPoint(1, 2);
    mod.root_block->Append(buffer);

    auto* func = b.ComputeFunction("main");
    b.Append(func->Block(), [&] {
        auto* length = b.Call<u32>(core::BuiltinFn::kArrayLength, buffer);
        b.Store(b.Access<ptr<storage, u32>>(buffer, 0_u), length);
        b.Return(func);
    });

    Options options;
    options.disable_robustness = true;
    options.bindings.storage[{1, 2}] = {0, 3};
    options.array_length_from_immediate.buffer_sizes_offset = 0;
    options.array_length_from_immediate.bindpoint_to_size_index[{1, 2}] = 0;

    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason << output_.glsl;
    EXPECT_THAT(output_.glsl, testing::HasSubstr("layout(binding = 3, std430)"));
    EXPECT_THAT(output_.glsl, testing::HasSubstr("tint_immediates[0u] / 4u"));
    EXPECT_THAT(output_.glsl, testing::Not(testing::HasSubstr(".length()")));
}

TEST_F(GlslWriterTest, InvariantVertexPosition) {
    auto* func = b.Function("main", ty.vec4f(), core::ir::Function::PipelineStage::kVertex);
    func->SetReturnBuiltin(core::BuiltinValue::kPosition);
    func->SetReturnInvariant(true);
    b.Append(func->Block(), [&] { b.Return(func, b.Zero<vec4<f32>>()); });

    auto result = Generate();
    ASSERT_EQ(result, Success) << result.Failure().reason << output_.glsl;
    EXPECT_EQ(output_.glsl, GlslHeader() + R"(
invariant gl_Position;
vec4 main_inner() {
  return vec4(0.0f);
}
void main() {
  vec4 v = main_inner();
  gl_Position = vec4(v.x, -(v.y), ((2.0f * v.z) - v.w), v.w);
  gl_PointSize = 1.0f;
}
)");
}

TEST_F(GlslWriterTest, InvariantVertexPositionDesktop) {
    auto* func = b.Function("main", ty.vec4f(), core::ir::Function::PipelineStage::kVertex);
    func->SetReturnBuiltin(core::BuiltinValue::kPosition);
    func->SetReturnInvariant(true);
    b.Append(func->Block(), [&] { b.Return(func, b.Zero<vec4<f32>>()); });

    Options opts{};
    opts.version = Version(Version::Standard::kDesktop, 4, 6);
    auto result = Generate(opts);
    ASSERT_EQ(result, Success) << result.Failure().reason << output_.glsl;
    EXPECT_EQ(output_.glsl, R"(#version 460

invariant gl_Position;
vec4 main_inner() {
  return vec4(0.0f);
}
void main() {
  vec4 v = main_inner();
  gl_Position = vec4(v.x, -(v.y), ((2.0f * v.z) - v.w), v.w);
  gl_PointSize = 1.0f;
}
)");
}

TEST_F(GlslWriterTest, InvariantFragmentPositionInput) {
    auto* func = b.Function("main", ty.void_(), core::ir::Function::PipelineStage::kFragment);
    auto* pos = b.FunctionParam("pos", ty.vec4f());
    pos->SetBuiltin(core::BuiltinValue::kPosition);
    pos->SetInvariant(true);
    func->SetParams({pos});
    b.Append(func->Block(), [&] {
        b.Let("p", pos);
        b.Return(func);
    });

    auto result = Generate();
    ASSERT_EQ(result, Success) << result.Failure().reason << output_.glsl;
    EXPECT_THAT(output_.glsl, testing::Not(testing::HasSubstr("invariant")));
}

class GlslWriterMemberKeyLengthTest : public GlslWriterTest {
  protected:
    void BuildStructArrayStorage(uint32_t levels, const core::type::Type* leaf) {
        const core::type::Type* cur =
            ty.Struct(mod.symbols.New("S0"), {{mod.symbols.New("v"), leaf}});
        for (uint32_t i = 1; i <= levels; ++i) {
            cur = ty.Struct(mod.symbols.New("S" + std::to_string(i)),
                            {{mod.symbols.New("m"), ty.array(cur, 1_u)}});
        }
        auto* var = b.Var("s", ty.ptr(storage, cur, core::Access::kRead));
        var->SetBindingPoint(0, 0);
        mod.root_block->Append(var);

        auto* ep = b.ComputeFunction("main");
        b.Append(ep->Block(), [&] {
            Vector<core::ir::Value*, 16> indices;
            for (uint32_t i = 0; i < levels; ++i) {
                indices.Push(b.Constant(0_u));
                indices.Push(b.Constant(0_u));
            }
            indices.Push(b.Constant(0_u));
            b.Load(b.Access(ty.ptr(storage, leaf, core::Access::kRead), var, indices));
            b.Return(ep);
        });
    }

    void BuildPureStructStorage(uint32_t levels, const core::type::Type* leaf) {
        const core::type::Type* cur =
            ty.Struct(mod.symbols.New("S0"), {{mod.symbols.New("v"), leaf}});
        for (uint32_t i = 1; i <= levels; ++i) {
            cur =
                ty.Struct(mod.symbols.New("S" + std::to_string(i)), {{mod.symbols.New("m"), cur}});
        }
        auto* var = b.Var("s", ty.ptr(storage, cur, core::Access::kRead));
        var->SetBindingPoint(0, 0);
        mod.root_block->Append(var);

        auto* ep = b.ComputeFunction("main");
        b.Append(ep->Block(), [&] {
            Vector<core::ir::Value*, 16> indices;
            for (uint32_t i = 0; i <= levels; ++i) {
                indices.Push(b.Constant(0_u));
            }
            b.Load(b.Access(ty.ptr(storage, leaf, core::Access::kRead), var, indices));
            b.Return(ep);
        });
    }
};

// Wrapped root (11) + 4 structs (8) + 3 arrays (12) = 31 <= 31.
TEST_F(GlslWriterMemberKeyLengthTest, StructArray_KeyLen31_Pass) {
    BuildStructArrayStorage(3, ty.vec4f());
    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason;
}

// Wrapped root (11) + 5 structs (10) + 4 arrays (16) = 37 > 31.
TEST_F(GlslWriterMemberKeyLengthTest, StructArray_KeyLen37_Fail) {
    BuildStructArrayStorage(4, ty.vec4f());
    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr(
                    "storage buffer type has estimated member key length of 37, maximum is 31"));
}

// Allowed when the workaround is disabled.
TEST_F(GlslWriterMemberKeyLengthTest, StructArray_KeyLen37_Disabled_Pass) {
    BuildStructArrayStorage(4, ty.vec4f());
    Options options;
    options.workarounds.limit_member_key_length = false;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason;
}

// Wrapped root (11) + 10 pure structs (20) = 31 <= 31.
TEST_F(GlslWriterMemberKeyLengthTest, PureStructs_KeyLen31_Pass) {
    BuildPureStructStorage(9, ty.f32());
    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason;
}

// Wrapped root (11) + 11 pure structs (22) = 33 > 31.
TEST_F(GlslWriterMemberKeyLengthTest, PureStructs_KeyLen33_Fail) {
    BuildPureStructStorage(10, ty.f32());
    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr(
                    "storage buffer type has estimated member key length of 33, maximum is 31"));
}

// Two-digit member index pushes a depth-7 struct/array chain over 31 bytes:
// Wrapped root (11) + ".10" (3) + 3 arrays (12) + 3 single-digit members (6) = 32 > 31.
TEST_F(GlslWriterMemberKeyLengthTest, WideStruct_KeyLen32_Fail) {
    const core::type::Type* cur =
        ty.Struct(mod.symbols.New("S0"), {{mod.symbols.New("v"), ty.f32()}});
    for (uint32_t i = 1; i <= 2; ++i) {
        cur = ty.Struct(mod.symbols.New("S" + std::to_string(i)),
                        {{mod.symbols.New("m"), ty.array(cur, 1_u)}});
    }
    Vector<core::type::Manager::StructMemberDesc, 11> members;
    for (uint32_t i = 0; i < 10; ++i) {
        members.Push({mod.symbols.New("p" + std::to_string(i)), ty.f32()});
    }
    members.Push({mod.symbols.New("m"), ty.array(cur, 1_u)});
    auto* top = ty.Struct(mod.symbols.New("S3"), std::move(members));

    auto* var = b.Var("s", ty.ptr(storage, top, core::Access::kRead));
    var->SetBindingPoint(0, 0);
    mod.root_block->Append(var);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        b.Load(b.Access(ty.ptr(storage, ty.f32(), core::Access::kRead), var, 10_u, 0_u, 0_u, 0_u,
                        0_u, 0_u, 0_u));
        b.Return(ep);
    });

    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr(
                    "storage buffer type has estimated member key length of 32, maximum is 31"));
}

// Explicit padding before a member increases its upper-bound GLSL struct member index:
// Offset 640 leaves a 636-byte gap (at most 318 2-byte padding members), placing `m` at upper-bound
// index 319 (".319" = 4 bytes): 11 + 4 + 12 + 6 = 33 > 31.
TEST_F(GlslWriterMemberKeyLengthTest, StructPadding_IncreasesMemberIndex_Fail) {
    const core::type::Type* cur =
        ty.Struct(mod.symbols.New("S0"), {{mod.symbols.New("v"), ty.f32()}});
    for (uint32_t i = 1; i <= 2; ++i) {
        cur = ty.Struct(mod.symbols.New("S" + std::to_string(i)),
                        {{mod.symbols.New("m"), ty.array(cur, 1_u)}});
    }
    auto* arr_ty = ty.array(cur, 1_u);
    auto* top = ty.Get<core::type::Struct>(
        mod.symbols.New("S3"),
        tint::Vector{
            ty.Get<core::type::StructMember>(mod.symbols.New("p0"), ty.f32(), 0u, 0u, 4u, 4u,
                                             core::IOAttributes{}),
            ty.Get<core::type::StructMember>(mod.symbols.New("m"), arr_ty, 1u, 640u, 4u, 4u,
                                             core::IOAttributes{}),
        },
        644u);

    auto* var = b.Var("s", ty.ptr(storage, top, core::Access::kRead));
    var->SetBindingPoint(0, 0);
    mod.root_block->Append(var);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        b.Load(b.Access(ty.ptr(storage, ty.f32(), core::Access::kRead), var, 1_u, 0_u, 0_u, 0_u,
                        0_u, 0_u, 0_u));
        b.Return(ep);
    });

    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr(
                    "storage buffer type has estimated member key length of 33, maximum is 31"));
}

// Wrapped root (11) + 9 pure structs (18) + mat4x4f (4) = 33 > 31.
TEST_F(GlslWriterMemberKeyLengthTest, MatrixLeaf_KeyLen33_Fail) {
    BuildPureStructStorage(8, ty.mat4x4<f32>());
    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr(
                    "storage buffer type has estimated member key length of 33, maximum is 31"));
}

// Runtime-sized array at top level is wrapped by BlockDecoratedStructs:
// Wrapped root (11) + runtime array (4) + S3 suffix (20) = 35 > 31.
TEST_F(GlslWriterMemberKeyLengthTest, RuntimeSizedArray_KeyLen35_Fail) {
    const core::type::Type* cur =
        ty.Struct(mod.symbols.New("S0"), {{mod.symbols.New("v"), ty.vec4f()}});
    for (uint32_t i = 1; i <= 3; ++i) {
        cur = ty.Struct(mod.symbols.New("S" + std::to_string(i)),
                        {{mod.symbols.New("m"), ty.array(cur, 1_u)}});
    }
    auto* var = b.Var("s", ty.ptr(storage, ty.runtime_array(cur), core::Access::kRead));
    var->SetBindingPoint(0, 0);
    mod.root_block->Append(var);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        b.Load(b.Access(ty.ptr(storage, ty.vec4f(), core::Access::kRead), var, 0_u, 0_u, 0_u, 0_u,
                        0_u, 0_u, 0_u, 0_u));
        b.Return(ep);
    });

    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason,
                testing::HasSubstr(
                    "storage buffer type has estimated member key length of 35, maximum is 31"));
}

// Runtime-sized struct at top level is not wrapped by BlockDecoratedStructs (root = 9):
// Unwrapped root (9) + Root.m (2) + 10 pure structs (20) = 31 <= 31.
TEST_F(GlslWriterMemberKeyLengthTest, RuntimeSizedStruct_Unwrapped_KeyLen31_Pass) {
    const core::type::Type* cur =
        ty.Struct(mod.symbols.New("S0"), {{mod.symbols.New("v"), ty.f32()}});
    for (uint32_t i = 1; i <= 9; ++i) {
        cur = ty.Struct(mod.symbols.New("S" + std::to_string(i)), {{mod.symbols.New("m"), cur}});
    }
    auto* root = ty.Struct(mod.symbols.New("Root"),
                           {
                               {mod.symbols.New("m"), cur},
                               {mod.symbols.New("tail"), ty.runtime_array(ty.f32())},
                           });
    auto* var = b.Var("s", ty.ptr(storage, root, core::Access::kRead));
    var->SetBindingPoint(0, 0);
    mod.root_block->Append(var);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        Vector<core::ir::Value*, 16> indices;
        for (uint32_t i = 0; i <= 10; ++i) {
            indices.Push(b.Constant(0_u));
        }
        b.Load(b.Access(ty.ptr(storage, ty.f32(), core::Access::kRead), var, indices));
        b.Return(ep);
    });

    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason;
}

// Non-storage, non-workgroup address spaces are not affected.
TEST_F(GlslWriterMemberKeyLengthTest, NonStorageOrWorkgroupUnaffected) {
    const core::type::Type* cur =
        ty.Struct(mod.symbols.New("S0"), {{mod.symbols.New("v"), ty.vec4f()}});
    for (uint32_t i = 1; i <= 10; ++i) {
        cur = ty.Struct(mod.symbols.New("S" + std::to_string(i)),
                        {{mod.symbols.New("m"), ty.array(cur, 1_u)}});
    }
    auto* priv_var = b.Var("p", ty.ptr(private_, cur, core::Access::kReadWrite));
    auto* uni_var = b.Var("u", ty.ptr(uniform, cur, core::Access::kRead));
    uni_var->SetBindingPoint(0, 0);
    mod.root_block->Append(priv_var);
    mod.root_block->Append(uni_var);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        Vector<core::ir::Value*, 24> indices;
        for (uint32_t i = 0; i < 10; ++i) {
            indices.Push(b.Constant(0_u));
            indices.Push(b.Constant(0_u));
        }
        indices.Push(b.Constant(0_u));
        auto* u_val =
            b.Load(b.Access(ty.ptr(uniform, ty.vec4f(), core::Access::kRead), uni_var, indices));
        b.Store(b.Access(ty.ptr(private_, ty.vec4f(), core::Access::kReadWrite), priv_var, indices),
                u_val);
        b.Return(ep);
    });

    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason;
}

// Workgroup variable root (9) + 4 structs (8) + 3 arrays (12) = 29 <= 31.
TEST_F(GlslWriterMemberKeyLengthTest, WorkgroupStructArray_KeyLen29_Pass) {
    const core::type::Type* cur =
        ty.Struct(mod.symbols.New("S0"), {{mod.symbols.New("v"), ty.vec4u()}});
    for (uint32_t i = 1; i <= 3; ++i) {
        cur = ty.Struct(mod.symbols.New("S" + std::to_string(i)),
                        {{mod.symbols.New("m"), ty.array(cur, 1_u)}});
    }
    auto* wg_var = b.Var("w", ty.ptr(workgroup, cur, core::Access::kReadWrite));
    mod.root_block->Append(wg_var);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        Vector<core::ir::Value*, 16> indices;
        for (uint32_t i = 0; i < 3; ++i) {
            indices.Push(b.Constant(0_u));
            indices.Push(b.Constant(0_u));
        }
        indices.Push(b.Constant(0_u));
        b.Store(b.Access(ty.ptr(workgroup, ty.vec4u(), core::Access::kReadWrite), wg_var, indices),
                b.Zero(ty.vec4u()));
        b.Return(ep);
    });

    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason;
}

// Workgroup variable root (9) + 5 structs (10) + 4 arrays (16) = 35 > 31.
TEST_F(GlslWriterMemberKeyLengthTest, WorkgroupStructArray_KeyLen35_Fail) {
    const core::type::Type* cur =
        ty.Struct(mod.symbols.New("S0"), {{mod.symbols.New("v"), ty.vec4u()}});
    for (uint32_t i = 1; i <= 4; ++i) {
        cur = ty.Struct(mod.symbols.New("S" + std::to_string(i)),
                        {{mod.symbols.New("m"), ty.array(cur, 1_u)}});
    }
    auto* wg_var = b.Var("w", ty.ptr(workgroup, cur, core::Access::kReadWrite));
    mod.root_block->Append(wg_var);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        Vector<core::ir::Value*, 16> indices;
        for (uint32_t i = 0; i < 4; ++i) {
            indices.Push(b.Constant(0_u));
            indices.Push(b.Constant(0_u));
        }
        indices.Push(b.Constant(0_u));
        b.Store(b.Access(ty.ptr(workgroup, ty.vec4u(), core::Access::kReadWrite), wg_var, indices),
                b.Zero(ty.vec4u()));
        b.Return(ep);
    });

    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(
        result.Failure().reason,
        testing::HasSubstr(
            "workgroup variable type has estimated member key length of 35, maximum is 31"));
}

// Workgroup variable allowed when the workaround is disabled.
TEST_F(GlslWriterMemberKeyLengthTest, WorkgroupStructArray_KeyLen35_Disabled_Pass) {
    const core::type::Type* cur =
        ty.Struct(mod.symbols.New("S0"), {{mod.symbols.New("v"), ty.vec4u()}});
    for (uint32_t i = 1; i <= 4; ++i) {
        cur = ty.Struct(mod.symbols.New("S" + std::to_string(i)),
                        {{mod.symbols.New("m"), ty.array(cur, 1_u)}});
    }
    auto* wg_var = b.Var("w", ty.ptr(workgroup, cur, core::Access::kReadWrite));
    mod.root_block->Append(wg_var);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        Vector<core::ir::Value*, 16> indices;
        for (uint32_t i = 0; i < 4; ++i) {
            indices.Push(b.Constant(0_u));
            indices.Push(b.Constant(0_u));
        }
        indices.Push(b.Constant(0_u));
        b.Store(b.Access(ty.ptr(workgroup, ty.vec4u(), core::Access::kReadWrite), wg_var, indices),
                b.Zero(ty.vec4u()));
        b.Return(ep);
    });

    Options options;
    options.workarounds.limit_member_key_length = false;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason;
}

// Workgroup variable root (9) + 11 pure structs (22) = 31 <= 31.
TEST_F(GlslWriterMemberKeyLengthTest, WorkgroupPureStructs_KeyLen31_Pass) {
    const core::type::Type* cur =
        ty.Struct(mod.symbols.New("S0"), {{mod.symbols.New("v"), ty.u32()}});
    for (uint32_t i = 1; i <= 10; ++i) {
        cur = ty.Struct(mod.symbols.New("S" + std::to_string(i)), {{mod.symbols.New("m"), cur}});
    }
    auto* wg_var = b.Var("w", ty.ptr(workgroup, cur, core::Access::kReadWrite));
    mod.root_block->Append(wg_var);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        Vector<core::ir::Value*, 16> indices;
        for (uint32_t i = 0; i <= 10; ++i) {
            indices.Push(b.Constant(0_u));
        }
        b.Store(b.Access(ty.ptr(workgroup, ty.u32(), core::Access::kReadWrite), wg_var, indices),
                b.Constant(0_u));
        b.Return(ep);
    });

    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason;
}

// Workgroup variable root (9) + 12 pure structs (24) = 33 > 31.
TEST_F(GlslWriterMemberKeyLengthTest, WorkgroupPureStructs_KeyLen33_Fail) {
    const core::type::Type* cur =
        ty.Struct(mod.symbols.New("S0"), {{mod.symbols.New("v"), ty.u32()}});
    for (uint32_t i = 1; i <= 11; ++i) {
        cur = ty.Struct(mod.symbols.New("S" + std::to_string(i)), {{mod.symbols.New("m"), cur}});
    }
    auto* wg_var = b.Var("w", ty.ptr(workgroup, cur, core::Access::kReadWrite));
    mod.root_block->Append(wg_var);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        Vector<core::ir::Value*, 16> indices;
        for (uint32_t i = 0; i <= 11; ++i) {
            indices.Push(b.Constant(0_u));
        }
        b.Store(b.Access(ty.ptr(workgroup, ty.u32(), core::Access::kReadWrite), wg_var, indices),
                b.Constant(0_u));
        b.Return(ep);
    });

    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(
        result.Failure().reason,
        testing::HasSubstr(
            "workgroup variable type has estimated member key length of 33, maximum is 31"));
}

// Workgroup variable containing an atomic leaf: root (9) + 5 structs (10) + 4 arrays (16) = 35.
TEST_F(GlslWriterMemberKeyLengthTest, WorkgroupAtomicStructArray_KeyLen35_Fail) {
    const core::type::Type* cur =
        ty.Struct(mod.symbols.New("S0"), {{mod.symbols.New("v"), ty.atomic<u32>()}});
    for (uint32_t i = 1; i <= 4; ++i) {
        cur = ty.Struct(mod.symbols.New("S" + std::to_string(i)),
                        {{mod.symbols.New("m"), ty.array(cur, 1_u)}});
    }
    auto* wg_var = b.Var("w", ty.ptr(workgroup, cur, core::Access::kReadWrite));
    mod.root_block->Append(wg_var);

    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] {
        Vector<core::ir::Value*, 16> indices;
        for (uint32_t i = 0; i < 4; ++i) {
            indices.Push(b.Constant(0_u));
            indices.Push(b.Constant(0_u));
        }
        indices.Push(b.Constant(0_u));
        auto* atomic_ptr = b.Access(ty.ptr(workgroup, ty.atomic<u32>(), core::Access::kReadWrite),
                                    wg_var, indices);
        b.Call(ty.void_(), core::BuiltinFn::kAtomicStore, atomic_ptr, b.Constant(1_u));
        b.Return(ep);
    });

    Options options;
    options.workarounds.limit_member_key_length = true;
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(
        result.Failure().reason,
        testing::HasSubstr(
            "workgroup variable type has estimated member key length of 35, maximum is 31"));
}

TEST_F(GlslWriterTest, GuardControlFlowConditions_IfBreakIfSwitch) {
    auto* user_imm = b.Var("user_imm", ty.ptr<immediate, u32, read>());
    mod.root_block->Append(user_imm);

    auto* helper = b.Function("helper", ty.u32());
    auto* cond = b.FunctionParam<bool>("cond");
    auto* sel_u = b.FunctionParam<u32>("sel_u");
    auto* sel_i = b.FunctionParam<i32>("sel_i");
    helper->SetParams({cond, sel_u, sel_i});
    b.Append(helper->Block(), [&] {
        auto* i = b.If(cond);
        b.Append(i->True(), [&] { b.Return(helper, b.Load(user_imm)); });

        auto* s_u = b.Switch(sel_u);
        auto* def_u = b.DefaultCase(s_u);
        b.Append(def_u, [&] { b.ExitSwitch(s_u); });

        auto* s_i = b.Switch(sel_i);
        auto* def_i = b.DefaultCase(s_i);
        b.Append(def_i, [&] { b.ExitSwitch(s_i); });

        auto* loop = b.Loop();
        b.Append(loop->Body(), [&] {
            b.Continue(loop);
            b.Append(loop->Continuing(), [&] { b.BreakIf(loop, cond); });
        });

        b.Return(helper, 0_u);
    });

    auto* ep = b.ComputeFunction("main", 1_u, 1_u, 1_u);
    b.Append(ep->Block(), [&] {
        b.Let("res", b.Call(helper, true, 1_u, 2_i));
        b.Return(ep);
    });

    Options options;
    options.workarounds.guard_control_flow_conditions = true;
    options.non_constant_zero_offset = 4u;
    options.minimum_immediate_size = 8u;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason;
    EXPECT_THAT(output_.glsl, testing::HasSubstr("uniform uint tint_immediates[2];"));
    EXPECT_THAT(output_.glsl, testing::HasSubstr("(cond != (v != 0u))"));
    EXPECT_THAT(output_.glsl, testing::HasSubstr("switch((sel_u ^ v))"));
    EXPECT_THAT(output_.glsl, testing::HasSubstr("switch((sel_i ^ int(v)))"));
}

TEST_F(GlslWriterTest, GuardControlFlowConditions_DoesNotGuardDecomposeAccessLoop) {
    auto* arr_ty = ty.array<vec4<u32>, 4>();
    auto* u = b.Var("u", ty.ptr<uniform>(arr_ty));
    u->SetBindingPoint(0, 0);
    mod.root_block->Append(u);

    auto* s = b.Var("s", ty.ptr<storage, read_write>(arr_ty));
    s->SetBindingPoint(0, 1);
    mod.root_block->Append(s);

    auto* ep = b.ComputeFunction("main", 1_u, 1_u, 1_u);
    b.Append(ep->Block(), [&] {
        b.Store(s, b.Load(u));
        b.Return(ep);
    });

    Options options;
    options.workarounds.guard_control_flow_conditions = true;
    options.non_constant_zero_offset = 0u;
    options.minimum_immediate_size = 4u;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason;
    EXPECT_EQ(output_.glsl.find("!= ("), std::string::npos) << output_.glsl;
}

TEST_F(GlslWriterTest, GuardControlFlowConditions_MissingOffsetFails) {
    auto* ep = b.ComputeFunction("main", 1_u, 1_u, 1_u);
    b.Append(ep->Block(), [&] { b.Return(ep); });

    Options options;
    options.workarounds.guard_control_flow_conditions = true;
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_EQ(result.Failure().reason,
              "guard_control_flow_conditions requires non_constant_zero_offset");
}

TEST_F(GlslWriterTest, SplitEntryBlockForLargeArrays_MissingOffsetFails) {
    auto* ep = b.ComputeFunction("main");
    b.Append(ep->Block(), [&] { b.Return(ep); });

    Options options;
    options.workarounds.split_entry_block_for_large_arrays = true;
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_EQ(result.Failure().reason,
              "split_entry_block_for_large_arrays requires non_constant_zero_offset");
}

TEST_F(GlslWriterTest, GuardConversionsAndBitcasts_ConvertPackUnpackBitcastAndBitCount) {
    auto* buf_ty = ty.Struct(mod.symbols.New("Buf"), {
                                                         {mod.symbols.Register("u"), ty.u32()},
                                                         {mod.symbols.Register("i"), ty.vec2i()},
                                                         {mod.symbols.Register("f"), ty.vec2f()},
                                                         {mod.symbols.Register("c"), ty.u32()},
                                                     });
    auto* buf = b.Var("buf", ty.ptr<storage, read_write>(buf_ty));
    buf->SetBindingPoint(0, 0);
    mod.root_block->Append(buf);

    auto* func = b.ComputeFunction("main");
    b.Append(func->Block(), [&] {
        auto* u = b.Load(b.Access<ptr<storage, u32, read_write>>(buf, 0_u));
        auto* i = b.Load(b.Access<ptr<storage, vec2<i32>, read_write>>(buf, 1_u));
        auto* unpacked = b.Call<vec2<f32>>(core::BuiltinFn::kUnpack2X16Float, u);
        auto* packed = b.Call<u32>(core::BuiltinFn::kPack2X16Float, unpacked);
        auto* masked =
            b.And(b.Construct<vec2<u32>>(packed, packed), b.Splat<vec2<u32>>(0x7fffffff_u));
        auto* bitcasted = b.Bitcast<vec2<f32>>(masked);
        auto* converted = b.Convert<vec2<f32>>(i);
        auto* bits = b.Call<u32>(core::BuiltinFn::kCountOneBits, u);
        b.Store(b.Access<ptr<storage, vec2<f32>, read_write>>(buf, 2_u),
                b.Add(bitcasted, converted));
        b.Store(b.Access<ptr<storage, u32, read_write>>(buf, 3_u), bits);
        b.Return(func);
    });

    Options options;
    options.workarounds.guard_conversions_and_bitcasts = true;
    options.non_constant_zero_offset = 0;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason;
    EXPECT_EQ(output_.glsl, GlslHeader() + R"(

struct Buf {
  uint u;
  uint tint_pad_0;
  ivec2 i;
  vec2 f;
  uint c;
  uint tint_pad_1;
};

layout(binding = 0, std430)
buffer buf_block_1_ssbo {
  Buf inner;
} v;
layout(location = 0) uniform uint tint_immediates[1];
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
void main() {
  uint v_1 = tint_immediates[0u];
  uvec2 v_2 = uvec2(v_1, v_1);
  uint v_3 = v.inner.u;
  ivec2 v_4 = v.inner.i;
  uint v_5 = (packHalf2x16(uintBitsToFloat((floatBitsToUint(unpackHalf2x16(v_3)) | v_2))) | v_1);
  vec2 v_6 = uintBitsToFloat(((uvec2(v_5, v_5) & uvec2(2147483647u)) | v_2));
  vec2 v_7 = uintBitsToFloat((floatBitsToUint(vec2(v_4)) | v_2));
  uint v_8 = (uint(bitCount(v_3)) | v_1);
  v.inner.f = (v_6 + v_7);
  v.inner.c = v_8;
}
)");
}

TEST_F(GlslWriterTest, GuardConversionsAndBitcasts_F16) {
    auto* buf_ty = ty.Struct(mod.symbols.New("Buf"), {
                                                         {mod.symbols.Register("f"), ty.vec3f()},
                                                         {mod.symbols.Register("h"), ty.vec3h()},
                                                     });
    auto* buf = b.Var("buf", ty.ptr<storage, read_write>(buf_ty));
    buf->SetBindingPoint(0, 0);
    mod.root_block->Append(buf);

    auto* func = b.ComputeFunction("main");
    b.Append(func->Block(), [&] {
        auto* f = b.Load(b.Access<ptr<storage, vec3<f32>, read_write>>(buf, 0_u));
        auto* h = b.Convert<vec3<f16>>(f);
        b.Store(b.Access<ptr<storage, vec3<f16>, read_write>>(buf, 1_u), h);
        b.Return(func);
    });

    Options options;
    options.workarounds.guard_conversions_and_bitcasts = true;
    options.non_constant_zero_offset = 0;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason;
    EXPECT_EQ(output_.glsl, GlslHeader() + R"(#extension GL_AMD_gpu_shader_half_float: require
#extension GL_AMD_gpu_shader_int16: require


struct Buf {
  vec3 f;
  uint tint_pad_0;
  f16vec3 h;
  float16_t tint_pad_1;
  uint tint_pad_2;
  uint tint_pad_3;
};

layout(binding = 0, std430)
buffer buf_block_1_ssbo {
  Buf inner;
} v;
layout(location = 0) uniform uint tint_immediates[1];
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
void main() {
  uint16_t v_1 = uint16_t(tint_immediates[0u]);
  u16vec3 v_2 = u16vec3(v_1, v_1, v_1);
  v.inner.h = uint16BitsToFloat16((float16BitsToUint16(f16vec3(v.inner.f)) | v_2));
}
)");
}

TEST_F(GlslWriterTest, GuardConversionsAndBitcasts_MissingOffsetFails) {
    auto* func = b.ComputeFunction("main");
    b.Append(func->Block(), [&] { b.Return(func); });

    Options options;
    options.workarounds.guard_conversions_and_bitcasts = true;
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_EQ(result.Failure().reason,
              "guard_conversions_and_bitcasts requires non_constant_zero_offset");
}

TEST_F(GlslWriterTest, GuardU32DivMod) {
    auto* buf = b.Var("buf", ty.ptr<storage, read_write>(ty.u32()));
    buf->SetBindingPoint(0, 0);
    mod.root_block->Append(buf);

    auto* func = b.ComputeFunction("main");
    b.Append(func->Block(), [&] {
        auto* x = b.Load(buf);
        auto* q = b.Divide(x, 3_u);
        auto* r = b.Modulo(x, 5_u);
        b.Store(buf, b.Add(q, r));
        b.Return(func);
    });

    Options options;
    options.workarounds.guard_u32_div_mod = true;
    options.non_constant_zero_offset = 0;
    auto result = Generate(options);
    ASSERT_EQ(result, Success) << result.Failure().reason;
    EXPECT_EQ(output_.glsl, GlslHeader() + R"(
layout(binding = 0, std430)
buffer buf_block_1_ssbo {
  uint inner;
} v;
layout(location = 0) uniform uint tint_immediates[1];
uint tint_mod_u32(uint lhs, uint rhs) {
  uint v_1 = mix(rhs, 1u, (rhs == 0u));
  return (lhs - (((lhs | tint_immediates[0u]) / v_1) * v_1));
}
uint tint_div_u32(uint lhs, uint rhs) {
  return ((lhs | tint_immediates[0u]) / mix(rhs, 1u, (rhs == 0u)));
}
layout(local_size_x = 1, local_size_y = 1, local_size_z = 1) in;
void main() {
  uint v_2 = v.inner;
  uint v_3 = tint_div_u32(v_2, 3u);
  v.inner = (v_3 + tint_mod_u32(v_2, 5u));
}
)");
}

TEST_F(GlslWriterTest, GuardU32DivMod_MissingOffsetFails) {
    auto* func = b.ComputeFunction("main");
    b.Append(func->Block(), [&] { b.Return(func); });

    Options options;
    options.workarounds.guard_u32_div_mod = true;
    auto result = Generate(options);
    ASSERT_NE(result, Success);
    EXPECT_EQ(result.Failure().reason, "guard_u32_div_mod requires non_constant_zero_offset");
}

}  // namespace
}  // namespace tint::glsl::writer
