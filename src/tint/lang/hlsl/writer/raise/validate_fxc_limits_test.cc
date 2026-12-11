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

#include "src/tint/lang/hlsl/writer/raise/validate_fxc_limits.h"

#include <string>
#include <utility>

#include "gmock/gmock.h"
#include "gtest/gtest.h"
#include "src/tint/lang/core/ir/transform/helper_test.h"
#include "src/tint/lang/core/type/atomic.h"
#include "src/tint/lang/core/type/depth_texture.h"
#include "src/tint/lang/core/type/sampler.h"
#include "src/tint/lang/hlsl/writer/common/options.h"
#include "src/tint/lang/hlsl/writer/raise/raise.h"

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

namespace tint::hlsl::writer::raise {
namespace {

using HlslWriterValidateFxcLimitsTest = core::ir::transform::TransformTest;

TEST_F(HlslWriterValidateFxcLimitsTest, UnderLimitPass) {
    auto* struct_type = ty.Struct(mod.symbols.New("TestStruct"),
                                  {
                                      {mod.symbols.New("scalar_field"), ty.i32()},
                                      {mod.symbols.New("vec_field"), ty.vec4f()},
                                      {mod.symbols.New("mat_field"), ty.mat4x4<f32>()},
                                      {mod.symbols.New("arr_field"), ty.array<u32, 16>()},
                                  });

    b.Append(mod.root_block, [&] {
        auto* private_var = b.Var<private_, array<i32, 128>>("private_arr");
        private_var->SetInitializer(b.Zero<array<i32, 128>>());
        b.Var<workgroup, array<atomic<u32>, 64>>("workgroup_arr");
        auto* uniform_var = b.Var<uniform, array<vec4<u32>, 32>>("uniform_arr");
        uniform_var->SetBindingPoint(0, 0);
        auto* storage_var = b.Var<storage, array<i32>, read_write>("storage_arr");
        storage_var->SetBindingPoint(0, 1);
        auto* tex_var = b.Var(
            "tex",
            ty.ptr<handle>(ty.Get<core::type::DepthTexture>(core::type::TextureDimension::k2d)));
        tex_var->SetBindingPoint(0, 2);
        auto* sampler_var = b.Var("sampler", ty.ptr<handle>(ty.sampler()));
        sampler_var->SetBindingPoint(0, 3);
    });

    auto* helper = b.Function("helper", struct_type);
    auto* val_param = b.FunctionParam("val_param", ty.vec4f());
    auto* ptr_param = b.FunctionParam("ptr_param", ty.ptr<function, array<i32, 32>>());
    helper->SetParams({val_param, ptr_param});
    b.Append(helper->Block(), [&] {
        auto* local_arr = b.Var<function, array<i32, 64>>("local_arr");
        auto* ptr_let = b.Let("ptr_let", local_arr);
        auto* val_let = b.Let("val_let", b.Load(ptr_let));
        (void)val_let;
        b.Return(helper, b.Zero(struct_type));
    });

    auto* main_fn = b.ComputeFunction("main");
    b.Append(main_fn->Block(), [&] {
        auto* local_arr = b.Var<function, array<i32, 32>>("local_arr");
        b.Call(helper, b.Zero<vec4<f32>>(), local_arr);
        b.Return(main_fn);
    });

    Run(ValidateFxcLimits);
}

TEST_F(HlslWriterValidateFxcLimitsTest, OverLimitLocalsSingleFunction) {
    // 65,536 * (8,192 + 2) = 537,001,984 > kMaxFxcShaderScalars (536,869,888).
    auto* array_type = ty.array<i32, 8192>();
    auto* entry_point = b.ComputeFunction("main");
    b.Append(entry_point->Block(), [&] {
        for (uint32_t i = 0; i < 65536; ++i) {
            b.Var("local_var", ty.ptr<function>(array_type));
        }
        b.Return(entry_point);
    });

    mod.enable_validation_asserts = true;
    auto result = RunWithFailure(ValidateFxcLimits);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason, testing::HasSubstr("FXC shader-wide scalar limit"));
}

TEST_F(HlslWriterValidateFxcLimitsTest, OverLimitMultipleFunctions) {
    // 130 functions * 512 vars * (8,192 + 2) = 545,390,592 > kMaxFxcShaderScalars.
    auto* array_type = ty.array<i32, 8192>();
    for (uint32_t func_idx = 0; func_idx < 130; ++func_idx) {
        auto* helper = b.Function("helper_" + std::to_string(func_idx), ty.void_());
        b.Append(helper->Block(), [&] {
            for (uint32_t i = 0; i < 512; ++i) {
                b.Var("local_var", ty.ptr<function>(array_type));
            }
            b.Return(helper);
        });
    }

    auto* main_fn = b.ComputeFunction("main");
    b.Append(main_fn->Block(), [&] { b.Return(main_fn); });

    mod.enable_validation_asserts = true;
    auto result = RunWithFailure(ValidateFxcLimits);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason, testing::HasSubstr("FXC shader-wide scalar limit"));
}

TEST_F(HlslWriterValidateFxcLimitsTest, OverLimitParamsAndReturns) {
    // Each helper has 128 value params + 128 inout pointer params + 1 return = 257 declarations
    // of array<i32, 8192> => 257 * 8,194 = 2,105,858 slots per function.
    // 256 functions => 539,099,648 > kMaxFxcShaderScalars.
    auto* array_type = ty.array<i32, 8192>();
    auto* ptr_array_type = ty.ptr<function>(array_type);
    for (uint32_t func_idx = 0; func_idx < 256; ++func_idx) {
        auto* helper = b.Function("helper_" + std::to_string(func_idx), array_type);
        Vector<core::ir::FunctionParam*, 256> params;
        for (uint32_t i = 0; i < 128; ++i) {
            params.Push(b.FunctionParam("value_param_" + std::to_string(i), array_type));
        }
        for (uint32_t i = 0; i < 128; ++i) {
            params.Push(b.FunctionParam("inout_param_" + std::to_string(i), ptr_array_type));
        }
        auto* first_param = params[0];
        helper->SetParams(std::move(params));
        b.Append(helper->Block(), [&] { b.Return(helper, first_param); });
    }

    auto* main_fn = b.ComputeFunction("main");
    b.Append(main_fn->Block(), [&] { b.Return(main_fn); });

    mod.enable_validation_asserts = true;
    auto result = RunWithFailure(ValidateFxcLimits);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason, testing::HasSubstr("FXC shader-wide scalar limit"));
}

TEST_F(HlslWriterValidateFxcLimitsTest, OverLimitMixedStorageClassesAndNestedBlocks) {
    mod.properties.Add(core::ir::Property::kAllowModuleScopeLets);

    auto* array_type = ty.array<i32, 8192>();
    // 65,510 locals in nested blocks = 65,510 * 8,194 = 536,788,940 slots (under limit by 80,948).
    // Adding globals across private + workgroup + uniform + static const pushes over 536,869,888:
    //   4 * private (4 * 8,194 = 32,776)
    //   2 * workgroup (2 * 8,194 = 16,388)
    //   2 * uniform (2 * 8,194 = 16,388)
    //   2 * static const let (2 * 8,194 = 16,388)
    //   Total globals = 81,940 => combined = 536,870,880 > 536,869,888.
    b.Append(mod.root_block, [&] {
        for (uint32_t i = 0; i < 4; ++i) {
            b.Var("private_var_" + std::to_string(i), ty.ptr<private_>(array_type));
        }
        for (uint32_t i = 0; i < 2; ++i) {
            b.Var("workgroup_var_" + std::to_string(i), ty.ptr<workgroup>(array_type));
        }
        for (uint32_t i = 0; i < 2; ++i) {
            auto* uniform_var =
                b.Var("uniform_var_" + std::to_string(i), ty.ptr<uniform>(array_type));
            uniform_var->SetBindingPoint(0, i);
        }
        for (uint32_t i = 0; i < 2; ++i) {
            b.Let("static_const_" + std::to_string(i), b.Zero(array_type));
        }
    });

    auto* main_fn = b.ComputeFunction("main");
    b.Append(main_fn->Block(), [&] {
        auto* if_stmt = b.If(true);
        b.Append(if_stmt->True(), [&] {
            for (uint32_t i = 0; i < 65510; ++i) {
                b.Var("local_var", ty.ptr<function>(array_type));
            }
            b.ExitIf(if_stmt);
        });
        b.Return(main_fn);
    });

    mod.enable_validation_asserts = true;
    auto result = RunWithFailure(ValidateFxcLimits);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason, testing::HasSubstr("FXC shader-wide scalar limit"));
}

TEST_F(HlslWriterValidateFxcLimitsTest, PerVarPrivateAtLimitPasses) {
    // 16,383 scalars is at the FXC private variable limit (<= 16,383).
    // Use RunWithFailure since 16,383 i32s exceeds Core IR Validator's 32 KiB limit.
    b.Append(mod.root_block, [&] { b.Var<private_, array<i32, 16383>>("private_arr"); });

    auto* main_fn = b.ComputeFunction("main");
    b.Append(main_fn->Block(), [&] { b.Return(main_fn); });

    auto result = RunWithFailure(ValidateFxcLimits);
    EXPECT_EQ(result, Success);
}

TEST_F(HlslWriterValidateFxcLimitsTest, PerVarPrivateOverLimitFails) {
    // 16,384 scalars exceeds kMaxFxcPrivateVarScalars (16,383).
    b.Append(mod.root_block, [&] { b.Var<private_, array<i32, 16384>>("private_arr"); });

    auto* main_fn = b.ComputeFunction("main");
    b.Append(main_fn->Block(), [&] { b.Return(main_fn); });

    auto result = RunWithFailure(ValidateFxcLimits);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason, testing::HasSubstr("FXC private variable scalar limit"));
}

TEST_F(HlslWriterValidateFxcLimitsTest, PerVarStaticConstAtLimitPasses) {
    mod.properties.Add(core::ir::Property::kAllowModuleScopeLets);

    // 65,535 scalars is at the FXC static const / composite limit (<= 65,535).
    b.Append(mod.root_block, [&] { b.Let("static_const_arr", b.Zero<array<i32, 65535>>()); });

    auto* main_fn = b.ComputeFunction("main");
    b.Append(main_fn->Block(), [&] { b.Return(main_fn); });

    auto result = RunWithFailure(ValidateFxcLimits);
    EXPECT_EQ(result, Success);
}

TEST_F(HlslWriterValidateFxcLimitsTest, PerVarStaticConstOverLimitFails) {
    mod.properties.Add(core::ir::Property::kAllowModuleScopeLets);

    // 65,536 scalars exceeds kMaxFxcCompositeScalars (65,535).
    b.Append(mod.root_block, [&] { b.Let("static_const_arr", b.Zero<array<i32, 65536>>()); });

    auto* main_fn = b.ComputeFunction("main");
    b.Append(main_fn->Block(), [&] { b.Return(main_fn); });

    auto result = RunWithFailure(ValidateFxcLimits);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason, testing::HasSubstr("FXC static const scalar limit"));
}

TEST_F(HlslWriterValidateFxcLimitsTest, PerVarLocalCompositeOverLimitFails) {
    auto* struct_type = ty.Struct(mod.symbols.New("BigStruct"),
                                  {
                                      {mod.symbols.New("first_half"), ty.array<i32, 32768>()},
                                      {mod.symbols.New("second_half"), ty.array<i32, 32768>()},
                                  });

    auto* main_fn = b.ComputeFunction("main");
    b.Append(main_fn->Block(), [&] {
        b.Var("big_local", ty.ptr<function>(struct_type));
        b.Return(main_fn);
    });

    auto result = RunWithFailure(ValidateFxcLimits);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason, testing::HasSubstr("FXC composite scalar limit"));
}

TEST_F(HlslWriterValidateFxcLimitsTest, RaiseGatedOnFxcOnly) {
    // Build a minimal valid compute shader that exceeds FXC's shader-wide scalar limit
    // (65,536 local vars of array<i32, 8192>).
    auto build_module = [](core::ir::Module& module) {
        core::ir::Builder builder{module};
        auto& types = module.Types();
        auto* array_type = types.array<i32, 8192>();
        auto* main_fn = builder.ComputeFunction("main");
        builder.Append(main_fn->Block(), [&] {
            for (uint32_t i = 0; i < 65536; ++i) {
                builder.Var("local_var", types.ptr<function>(array_type));
            }
            builder.Return(main_fn);
        });
    };

    // FXC must fail cleanly in Raise.
    {
        core::ir::Module fxc_module;
        build_module(fxc_module);
        Options fxc_options;
        fxc_options.entry_point_name = "main";
        fxc_options.compiler = Options::Compiler::kFXC;
        auto result = Raise(fxc_module, fxc_options);
        ASSERT_NE(result, Success);
        EXPECT_THAT(result.Failure().reason, testing::HasSubstr("FXC shader-wide scalar limit"));
    }

    // DXC (kDXC_2021) must not be affected.
    {
        core::ir::Module dxc_module;
        build_module(dxc_module);
        Options dxc_options;
        dxc_options.entry_point_name = "main";
        dxc_options.compiler = Options::Compiler::kDXC_2021;
        auto result = Raise(dxc_module, dxc_options);
        EXPECT_EQ(result, Success);
    }
}

TEST_F(HlslWriterValidateFxcLimitsTest, CountsScalarsNotBytes64Bit) {
    // FXC's limit is on scalar component count (2^29 slots), not byte size (e.g. double is 8B
    // but still costs 1 scalar slot). Use 8-byte u64 scalars:
    // 65,519 * (8,192 + 2) = 536,862,686 <= kMaxFxcShaderScalars (536,869,888),
    // even though byte size is ~4.29 GiB (> 2^31 bytes).
    auto* array_type = ty.array(ty.u64(), 8192);
    auto* main_fn = b.ComputeFunction("main");
    b.Append(main_fn->Block(), [&] {
        for (uint32_t i = 0; i < 65519; ++i) {
            b.Var("local_var", ty.ptr<function>(array_type));
        }
        b.Return(main_fn);
    });

    auto result = RunWithFailure(ValidateFxcLimits);
    EXPECT_EQ(result, Success);
}

TEST_F(HlslWriterValidateFxcLimitsTest, CountsScalarsNotBytes16Bit) {
    // 2-byte f16 scalars still cost 1 scalar slot each (matching FXC's min16* behavior):
    // 65,536 * (8,192 + 2) = 537,001,984 > kMaxFxcShaderScalars (536,869,888),
    // even though byte size is only 1 GiB (< 2^31 bytes).
    auto* array_type = ty.array<f16, 8192>();
    auto* main_fn = b.ComputeFunction("main");
    b.Append(main_fn->Block(), [&] {
        for (uint32_t i = 0; i < 65536; ++i) {
            b.Var("local_var", ty.ptr<function>(array_type));
        }
        b.Return(main_fn);
    });

    auto result = RunWithFailure(ValidateFxcLimits);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason, testing::HasSubstr("FXC shader-wide scalar limit"));
}

TEST_F(HlslWriterValidateFxcLimitsTest, NestedContinuingLoopsExceedLimitInRaise) {
    // Regression test for b/595599823: nested loops with multiple continues replicate the
    // innermost continuing block exponentially. Before replication, the module has only 256 local
    // vars (~2.1M scalars, well under FXC's limit). With 4 nested continuing loops each having 3
    // conditional continues + 1 fallthrough continue (4^4 = 256x replication), the replicated IR
    // contains 256 * 256 = 65,536 local vars of array<i32, 8192> (537,001,984 > 536,869,888
    // scalars), which ValidateFxcLimits must reject after ReplicateContinueTarget runs.
    auto* array_type = ty.array<i32, 8192>();
    auto* main_fn = b.ComputeFunction("main");
    auto* flag = b.Var<private_, bool>("flag");
    mod.root_block->Append(flag);

    b.Append(main_fn->Block(), [&] {
        core::ir::Block* current_block = main_fn->Block();
        for (uint32_t depth = 0; depth < 4; ++depth) {
            core::ir::Loop* loop = nullptr;
            b.Append(current_block, [&] {
                loop = b.Loop();
                b.Append(loop->Body(), [&] {
                    for (uint32_t c = 0; c < 3; ++c) {
                        auto* if_ = b.If(b.Load(flag));
                        b.Append(if_->True(), [&] { b.Continue(loop); });
                    }
                    b.Continue(loop);
                });
            });
            if (depth == 0) {
                b.Append(current_block, [&] { b.Return(main_fn); });
            } else {
                // Close the outer continuing block after the nested loop.
                auto* outer_loop = current_block->Parent()->As<core::ir::Loop>();
                b.Append(current_block, [&] { b.NextIteration(outer_loop); });
            }
            current_block = loop->Continuing();
        }

        // Innermost continuing block: 256 local array vars + next_iteration.
        auto* innermost_loop = current_block->Parent()->As<core::ir::Loop>();
        b.Append(current_block, [&] {
            for (uint32_t i = 0; i < 256; ++i) {
                b.Var("local_var", ty.ptr<function>(array_type));
            }
            b.NextIteration(innermost_loop);
        });
    });

    Options fxc_options;
    fxc_options.entry_point_name = "main";
    fxc_options.compiler = Options::Compiler::kFXC;
    fxc_options.disable_robustness = true;
    auto result = Raise(mod, fxc_options);
    ASSERT_NE(result, Success);
    EXPECT_THAT(result.Failure().reason, testing::HasSubstr("FXC shader-wide scalar limit"));
}

}  // namespace
}  // namespace tint::hlsl::writer::raise
