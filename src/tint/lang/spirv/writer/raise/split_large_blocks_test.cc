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

#include "src/tint/lang/spirv/writer/raise/split_large_blocks.h"

#include "gtest/gtest.h"
#include "src/tint/lang/core/fluent_types.h"
#include "src/tint/lang/core/ir/transform/helper_test.h"
#include "src/tint/lang/core/ir/transform/prepare_immediate_data.h"

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

namespace tint::spirv::writer::raise {
namespace {

class SpirvWriter_SplitLargeBlocksTest : public core::ir::transform::TransformTest {
  protected:
    void RunTransform(uint32_t max_instructions_per_block) {
        core::ir::transform::PrepareImmediateDataConfig immediate_data_config;
        ASSERT_EQ(immediate_data_config.AddInternalImmediateData(
                      core::InternalImmediate::kNonConstantZero, 0,
                      mod.symbols.New("tint_non_constant_zero"), ty.u32()),
                  Success);
        auto immediate_data = PrepareImmediateData(mod, immediate_data_config);
        ASSERT_EQ(immediate_data, Success);

        SplitLargeBlocksConfig config{
            .immediate_data_layout = immediate_data.Get(),
            .max_instructions_per_block = max_instructions_per_block,
        };
        Run(SplitLargeBlocks, config);
    }
};

TEST_F(SpirvWriter_SplitLargeBlocksTest, SmallBlockUnchanged) {
    auto* p = b.FunctionParam("p", ty.u32());
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({p});
    b.Append(func->Block(), [&] {
        auto* a = b.Add(p, 1_u);
        auto* c = b.Add(a, 2_u);
        b.Return(func, c);
    });

    RunTransform(/*max_instructions_per_block=*/2);

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  tint_non_constant_zero:u32 @offset(0)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%p:u32):u32 {
  $B2: {
    %4:u32 = add %p, 1u
    %5:u32 = add %4, 2u
    ret %5
  }
}
)";
    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_SplitLargeBlocksTest, StraightLineBlockSplit) {
    auto* var = b.Var("out", ty.ptr<private_, u32>());
    mod.root_block->Append(var);

    auto* p = b.FunctionParam("p", ty.u32());
    auto* func = b.Function("foo", ty.void_());
    func->SetParams({p});
    b.Append(func->Block(), [&] {
        auto* v1 = b.Add(p, 1_u);
        auto* v2 = b.Add(v1, 2_u);
        auto* v3 = b.Add(v2, 3_u);
        auto* v4 = b.Add(v3, 4_u);
        b.Store(var, v4);
        b.Return(func);
    });

    RunTransform(/*max_instructions_per_block=*/2);

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  tint_non_constant_zero:u32 @offset(0)
}

$B1: {  # root
  %out:ptr<private, u32, read_write> = var
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%p:u32):void {
  $B2: {
    %5:ptr<immediate, u32, read> = access %tint_immediate_data, 0u
    %6:u32 = load %5
    %7:bool = neq %6, 0u
    %8:u32 = add %p, 1u
    %9:u32 = add %8, 2u
    if %7 [t: $B3] {  # if_1
      $B3: {  # true
        ret
      }
    }
    %10:u32 = add %9, 3u
    %11:u32 = add %10, 4u
    if %7 [t: $B4] {  # if_2
      $B4: {  # true
        ret
      }
    }
    store %out, %11
    ret
  }
}
)";
    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_SplitLargeBlocksTest, NonVoidFunctionReturnsZero) {
    auto* p = b.FunctionParam("p", ty.u32());
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({p});
    b.Append(func->Block(), [&] {
        auto* v1 = b.Add(p, 1_u);
        auto* v2 = b.Add(v1, 2_u);
        auto* v3 = b.Add(v2, 3_u);
        b.Return(func, v3);
    });

    RunTransform(/*max_instructions_per_block=*/2);

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  tint_non_constant_zero:u32 @offset(0)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%p:u32):u32 {
  $B2: {
    %4:ptr<immediate, u32, read> = access %tint_immediate_data, 0u
    %5:u32 = load %4
    %6:bool = neq %5, 0u
    %7:u32 = add %p, 1u
    %8:u32 = add %7, 2u
    if %6 [t: $B3] {  # if_1
      $B3: {  # true
        ret 0u
      }
    }
    %9:u32 = add %8, 3u
    ret %9
  }
}
)";
    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_SplitLargeBlocksTest, InlinedCalleeCostSplitsCaller) {
    auto* p = b.FunctionParam("p", ty.u32());
    auto* helper = b.Function("helper", ty.u32());
    helper->SetParams({p});
    b.Append(helper->Block(), [&] {
        auto* v1 = b.Add(p, 1_u);
        auto* v2 = b.Add(v1, 2_u);
        b.Return(helper, v2);
    });

    auto* x = b.FunctionParam("x", ty.u32());
    auto* main_fn = b.Function("main", ty.u32());
    main_fn->SetParams({x});
    b.Append(main_fn->Block(), [&] {
        auto* r1 = b.Call(helper, x);
        auto* r2 = b.Call(helper, r1);
        b.Return(main_fn, r2);
    });

    RunTransform(/*max_instructions_per_block=*/3);

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  tint_non_constant_zero:u32 @offset(0)
}

$B1: {  # root
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%helper = func(%p:u32):u32 {
  $B2: {
    %4:u32 = add %p, 1u
    %5:u32 = add %4, 2u
    ret %5
  }
}
%main = func(%x:u32):u32 {
  $B3: {
    %8:ptr<immediate, u32, read> = access %tint_immediate_data, 0u
    %9:u32 = load %8
    %10:bool = neq %9, 0u
    %11:u32 = call %helper, %x
    if %10 [t: $B4] {  # if_1
      $B4: {  # true
        ret 0u
      }
    }
    %12:u32 = call %helper, %11
    ret %12
  }
}
)";
    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_SplitLargeBlocksTest, FoldableUserIfDoesNotResetCount) {
    auto* var = b.Var("out", ty.ptr<private_, u32>());
    mod.root_block->Append(var);

    auto* p = b.FunctionParam("p", ty.u32());
    auto* func = b.Function("foo", ty.void_());
    func->SetParams({p});
    b.Append(func->Block(), [&] {
        auto* if1 = b.If(true);
        b.Append(if1->True(), [&] {
            b.Store(var, b.Add(p, 1_u));
            b.ExitIf(if1);
        });
        auto* if2 = b.If(true);
        b.Append(if2->True(), [&] {
            b.Store(var, b.Add(p, 2_u));
            b.ExitIf(if2);
        });
        b.Return(func);
    });

    RunTransform(/*max_instructions_per_block=*/3);

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  tint_non_constant_zero:u32 @offset(0)
}

$B1: {  # root
  %out:ptr<private, u32, read_write> = var
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%p:u32):void {
  $B2: {
    %5:ptr<immediate, u32, read> = access %tint_immediate_data, 0u
    %6:u32 = load %5
    %7:bool = neq %6, 0u
    if true [t: $B3] {  # if_1
      $B3: {  # true
        %8:u32 = add %p, 1u
        store %out, %8
        exit_if  # if_1
      }
    }
    if %7 [t: $B4] {  # if_2
      $B4: {  # true
        ret
      }
    }
    if true [t: $B5] {  # if_3
      $B5: {  # true
        %9:u32 = add %p, 2u
        store %out, %9
        exit_if  # if_3
      }
    }
    ret
  }
}
)";
    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_SplitLargeBlocksTest, LoopContinuingUsesLoopSplit) {
    auto* var = b.Var("out", ty.ptr<private_, u32>());
    mod.root_block->Append(var);

    auto* p = b.FunctionParam("p", ty.u32());
    auto* func = b.Function("foo", ty.void_());
    func->SetParams({p});
    b.Append(func->Block(), [&] {
        auto* loop = b.Loop();
        b.Append(loop->Body(), [&] { b.Continue(loop); });
        b.Append(loop->Continuing(), [&] {
            auto* v1 = b.Add(p, 1_u);
            auto* v2 = b.Add(v1, 2_u);
            b.Store(var, v2);
            b.BreakIf(loop, true);
        });
        b.Return(func);
    });

    RunTransform(/*max_instructions_per_block=*/2);

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  tint_non_constant_zero:u32 @offset(0)
}

$B1: {  # root
  %out:ptr<private, u32, read_write> = var
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%p:u32):void {
  $B2: {
    %5:ptr<immediate, u32, read> = access %tint_immediate_data, 0u
    %6:u32 = load %5
    %7:bool = eq %6, 0u
    loop [b: $B3, c: $B4] {  # loop_1
      $B3: {  # body
        continue  # -> $B4
      }
      $B4: {  # continuing
        %8:u32 = add %p, 1u
        loop [b: $B5, c: $B6] {  # loop_2
          $B5: {  # body
            continue  # -> $B6
          }
          $B6: {  # continuing
            break_if %7  # -> [t: exit_loop loop_2, f: $B5]
          }
        }
        %9:u32 = add %8, 2u
        store %out, %9
        break_if true  # -> [t: exit_loop loop_1, f: $B3]
      }
    }
    ret
  }
}
)";
    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_SplitLargeBlocksTest, LoopContinuingCountFlowsIntoPostLoop) {
    auto* var = b.Var("out", ty.ptr<private_, u32>());
    mod.root_block->Append(var);

    auto* p = b.FunctionParam("p", ty.u32());
    auto* func = b.Function("foo", ty.void_());
    func->SetParams({p});
    b.Append(func->Block(), [&] {
        auto* loop = b.Loop();
        b.Append(loop->Body(), [&] { b.Continue(loop); });
        b.Append(loop->Continuing(), [&] {
            auto* v1 = b.Add(p, 1_u);
            b.Store(var, v1);
            b.BreakIf(loop, true);
        });
        b.Store(var, 0_u);
        b.Return(func);
    });

    RunTransform(/*max_instructions_per_block=*/3);

    auto* expect = R"(
tint_immediate_data_struct = struct @align(4), @block {
  tint_non_constant_zero:u32 @offset(0)
}

$B1: {  # root
  %out:ptr<private, u32, read_write> = var
  %tint_immediate_data:ptr<immediate, tint_immediate_data_struct, read> = var
}

%foo = func(%p:u32):void {
  $B2: {
    %5:ptr<immediate, u32, read> = access %tint_immediate_data, 0u
    %6:u32 = load %5
    %7:bool = neq %6, 0u
    loop [b: $B3, c: $B4] {  # loop_1
      $B3: {  # body
        continue  # -> $B4
      }
      $B4: {  # continuing
        %8:u32 = add %p, 1u
        store %out, %8
        break_if true  # -> [t: exit_loop loop_1, f: $B3]
      }
    }
    if %7 [t: $B5] {  # if_1
      $B5: {  # true
        ret
      }
    }
    store %out, 0u
    ret
  }
}
)";
    EXPECT_EQ(expect, str());
}

}  // namespace
}  // namespace tint::spirv::writer::raise
