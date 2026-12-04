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

#include "src/tint/lang/spirv/writer/raise/guard_control_flow_conditions.h"

#include "gtest/gtest.h"
#include "src/tint/lang/core/fluent_types.h"
#include "src/tint/lang/core/ir/transform/helper_test.h"
#include "src/tint/lang/core/ir/transform/prepare_immediate_data.h"

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

namespace tint::spirv::writer::raise {
namespace {

class SpirvWriter_GuardControlFlowConditionsTest : public core::ir::transform::TransformTest {
  protected:
    void RunTransform() {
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

        GuardControlFlowConditionsConfig config{
            .immediate_data_layout = immediate_data.Get(),
        };
        Run(GuardControlFlowConditions, config);
    }
};

TEST_F(SpirvWriter_GuardControlFlowConditionsTest, NoControlFlow) {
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

TEST_F(SpirvWriter_GuardControlFlowConditionsTest, ConstantConditionNotGuarded) {
    auto* func = b.Function("foo", ty.void_());
    b.Append(func->Block(), [&] {
        auto* i = b.If(true);
        b.Append(i->True(), [&] { b.ExitIf(i); });
        auto* s = b.Switch(1_u);
        auto* def = b.DefaultCase(s);
        b.Append(def, [&] { b.ExitSwitch(s); });
        b.Return(func);
    });

    auto* src = R"(
%foo = func():void {
  $B1: {
    if true [t: $B2] {  # if_1
      $B2: {  # true
        exit_if  # if_1
      }
    }
    switch 1u [c: (default, $B3)] {  # switch_1
      $B3: {  # case
        exit_switch  # switch_1
      }
    }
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
    if true [t: $B3] {  # if_1
      $B3: {  # true
        exit_if  # if_1
      }
    }
    switch 1u [c: (default, $B4)] {  # switch_1
      $B4: {  # case
        exit_switch  # switch_1
      }
    }
    ret
  }
}
)";

    RunTransform();

    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_GuardControlFlowConditionsTest, DynamicIf_FirstInstruction) {
    auto* cond = b.FunctionParam<bool>("cond");
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({cond});
    b.Append(func->Block(), [&] {
        auto* i = b.If(cond);
        b.Append(i->True(), [&] { b.Return(func, 1_u); });
        b.Return(func, 0_u);
    });

    auto* src = R"(
%foo = func(%cond:bool):u32 {
  $B1: {
    if %cond [t: $B2] {  # if_1
      $B2: {  # true
        ret 1u
      }
    }
    ret 0u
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

%foo = func(%cond:bool):u32 {
  $B2: {
    %4:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %5:u32 = load %4
    %6:bool = neq %5, 0u
    %7:bool = neq %cond, %6
    if %7 [t: $B3] {  # if_1
      $B3: {  # true
        ret 1u
      }
    }
    ret 0u
  }
}
)";

    RunTransform();

    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_GuardControlFlowConditionsTest, MultipleIfsShareEntryLoad) {
    auto* c1 = b.FunctionParam<bool>("c1");
    auto* c2 = b.FunctionParam<bool>("c2");
    auto* func = b.Function("foo", ty.u32());
    func->SetParams({c1, c2});
    b.Append(func->Block(), [&] {
        auto* i1 = b.If(c1);
        b.Append(i1->True(), [&] {
            auto* i2 = b.If(c2);
            b.Append(i2->True(), [&] { b.Return(func, 1_u); });
            b.ExitIf(i1);
        });
        b.Return(func, 0_u);
    });

    auto* src = R"(
%foo = func(%c1:bool, %c2:bool):u32 {
  $B1: {
    if %c1 [t: $B2] {  # if_1
      $B2: {  # true
        if %c2 [t: $B3] {  # if_2
          $B3: {  # true
            ret 1u
          }
        }
        exit_if  # if_1
      }
    }
    ret 0u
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

%foo = func(%c1:bool, %c2:bool):u32 {
  $B2: {
    %5:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %6:u32 = load %5
    %7:bool = neq %6, 0u
    %8:bool = neq %c1, %7
    if %8 [t: $B3] {  # if_1
      $B3: {  # true
        %9:bool = neq %6, 0u
        %10:bool = neq %c2, %9
        if %10 [t: $B4] {  # if_2
          $B4: {  # true
            ret 1u
          }
        }
        exit_if  # if_1
      }
    }
    ret 0u
  }
}
)";

    RunTransform();

    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_GuardControlFlowConditionsTest, DynamicBreakIf) {
    auto* cond = b.FunctionParam<bool>("cond");
    auto* func = b.Function("foo", ty.void_());
    func->SetParams({cond});
    b.Append(func->Block(), [&] {
        auto* loop = b.Loop();
        b.Append(loop->Body(), [&] {
            b.Continue(loop);
            b.Append(loop->Continuing(), [&] { b.BreakIf(loop, cond); });
        });
        b.Return(func);
    });

    auto* src = R"(
%foo = func(%cond:bool):void {
  $B1: {
    loop [b: $B2, c: $B3] {  # loop_1
      $B2: {  # body
        continue  # -> $B3
      }
      $B3: {  # continuing
        break_if %cond  # -> [t: exit_loop loop_1, f: $B2]
      }
    }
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

%foo = func(%cond:bool):void {
  $B2: {
    %4:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %5:u32 = load %4
    loop [b: $B3, c: $B4] {  # loop_1
      $B3: {  # body
        continue  # -> $B4
      }
      $B4: {  # continuing
        %6:bool = neq %5, 0u
        %7:bool = neq %cond, %6
        break_if %7  # -> [t: exit_loop loop_1, f: $B3]
      }
    }
    ret
  }
}
)";

    RunTransform();

    EXPECT_EQ(expect, str());
}

TEST_F(SpirvWriter_GuardControlFlowConditionsTest, DynamicSwitchU32AndI32) {
    auto* u_sel = b.FunctionParam<u32>("u_sel");
    auto* i_sel = b.FunctionParam<i32>("i_sel");
    auto* func = b.Function("foo", ty.void_());
    func->SetParams({u_sel, i_sel});
    b.Append(func->Block(), [&] {
        auto* s1 = b.Switch(u_sel);
        auto* d1 = b.DefaultCase(s1);
        b.Append(d1, [&] { b.ExitSwitch(s1); });

        auto* s2 = b.Switch(i_sel);
        auto* d2 = b.DefaultCase(s2);
        b.Append(d2, [&] { b.ExitSwitch(s2); });

        b.Return(func);
    });

    auto* src = R"(
%foo = func(%u_sel:u32, %i_sel:i32):void {
  $B1: {
    switch %u_sel [c: (default, $B2)] {  # switch_1
      $B2: {  # case
        exit_switch  # switch_1
      }
    }
    switch %i_sel [c: (default, $B3)] {  # switch_2
      $B3: {  # case
        exit_switch  # switch_2
      }
    }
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

%foo = func(%u_sel:u32, %i_sel:i32):void {
  $B2: {
    %5:ptr<immediate, u32, read> = access %tint_immediate_data, 1u
    %6:u32 = load %5
    %7:u32 = xor %u_sel, %6
    switch %7 [c: (default, $B3)] {  # switch_1
      $B3: {  # case
        exit_switch  # switch_1
      }
    }
    %8:i32 = bitcast<i32> %6
    %9:i32 = xor %i_sel, %8
    switch %9 [c: (default, $B4)] {  # switch_2
      $B4: {  # case
        exit_switch  # switch_2
      }
    }
    ret
  }
}
)";

    RunTransform();

    EXPECT_EQ(expect, str());
}

}  // namespace
}  // namespace tint::spirv::writer::raise
