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

#include "src/tint/lang/hlsl/writer/raise/replicate_continue_target.h"

#include "gtest/gtest.h"
#include "src/tint/lang/core/ir/transform/helper_test.h"
#include "src/tint/lang/hlsl/builtin_fn.h"
#include "src/tint/lang/hlsl/ir/builtin_call.h"
#include "src/tint/lang/hlsl/ir/member_builtin_call.h"
#include "src/tint/lang/hlsl/type/byte_address_buffer.h"

using namespace tint::core::fluent_types;     // NOLINT
using namespace tint::core::number_suffixes;  // NOLINT

namespace tint::hlsl::writer::raise {
namespace {

using HlslWriterReplicateContinueTargetTest = core::ir::transform::TransformTest;

// 1. Empty continuing block (no-op).
TEST_F(HlslWriterReplicateContinueTargetTest, EmptyContinuing_NoOp) {
    auto* func = b.Function("foo", ty.void_());
    b.Append(func->Block(), [&] {
        auto* loop = b.Loop();
        b.Append(loop->Body(), [&] { b.ExitLoop(loop); });
        b.Return(func);
    });

    auto* src = R"(
%foo = func():void {
  $B1: {
    loop [b: $B2] {  # loop_1
      $B2: {  # body
        exit_loop  # loop_1
      }
    }
    ret
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = src;

    ReplicateContinueTargetConfig cfg{};
    Run(ReplicateContinueTarget, cfg);

    EXPECT_EQ(expect, str());
}

// 2. Continuing block with 0 inbound continues is left untouched.
TEST_F(HlslWriterReplicateContinueTargetTest, DeadContinuing_NoOp) {
    auto* func = b.Function("foo", ty.void_());
    b.Append(func->Block(), [&] {
        auto* i = b.Var("i", 0_i);
        auto* loop = b.Loop();
        b.Append(loop->Body(), [&] { b.ExitLoop(loop); });
        b.Append(loop->Continuing(), [&] {
            auto* load = b.Load(i);
            auto* inc = b.Add(load, 1_i);
            b.Store(i, inc);
            b.NextIteration(loop);
        });
        b.Return(func);
    });

    auto* src = R"(
%foo = func():void {
  $B1: {
    %i:ptr<function, i32, read_write> = var 0i
    loop [b: $B2, c: $B3] {  # loop_1
      $B2: {  # body
        exit_loop  # loop_1
      }
      $B3: {  # continuing
        %3:i32 = load %i
        %4:i32 = add %3, 1i
        store %i, %4
        next_iteration  # -> $B2
      }
    }
    ret
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = src;

    ReplicateContinueTargetConfig cfg{};
    Run(ReplicateContinueTarget, cfg);

    EXPECT_EQ(expect, str());
}

// 3. Single continue targeting a loop is left untouched.
TEST_F(HlslWriterReplicateContinueTargetTest, SingleContinue_NoOp) {
    auto* func = b.Function("foo", ty.void_());
    auto* cond = b.FunctionParam("cond", ty.bool_());
    func->SetParams({cond});
    b.Append(func->Block(), [&] {
        auto* i = b.Var("i", 0_i);
        auto* loop = b.Loop();
        b.Append(loop->Body(), [&] {
            auto* if_ = b.If(cond);
            b.Append(if_->True(), [&] { b.ExitLoop(loop); });
            b.Continue(loop);
        });
        b.Append(loop->Continuing(), [&] {
            auto* load = b.Load(i);
            auto* inc = b.Add(load, 1_i);
            b.Store(i, inc);
            b.NextIteration(loop);
        });
        b.Return(func);
    });

    auto* src = R"(
%foo = func(%cond:bool):void {
  $B1: {
    %i:ptr<function, i32, read_write> = var 0i
    loop [b: $B2, c: $B3] {  # loop_1
      $B2: {  # body
        if %cond [t: $B4] {  # if_1
          $B4: {  # true
            exit_loop  # loop_1
          }
        }
        continue  # -> $B3
      }
      $B3: {  # continuing
        %4:i32 = load %i
        %5:i32 = add %4, 1i
        store %i, %5
        next_iteration  # -> $B2
      }
    }
    ret
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = src;

    ReplicateContinueTargetConfig cfg{};
    Run(ReplicateContinueTarget, cfg);

    EXPECT_EQ(expect, str());
}

// 4. Multiple conditional continues (inside if branches) + fallthrough continue.
TEST_F(HlslWriterReplicateContinueTargetTest, MultipleContinues_ReplicatedAtEverySite) {
    auto* func = b.Function("foo", ty.void_());
    auto* c1 = b.FunctionParam("c1", ty.bool_());
    auto* c2 = b.FunctionParam("c2", ty.bool_());
    func->SetParams({c1, c2});
    b.Append(func->Block(), [&] {
        auto* i = b.Var("i", 0_i);
        auto* loop = b.Loop();
        b.Append(loop->Body(), [&] {
            auto* if1 = b.If(c1);
            b.Append(if1->True(), [&] { b.Continue(loop); });
            auto* if2 = b.If(c2);
            b.Append(if2->True(), [&] { b.Continue(loop); });
            b.Append(if2->False(), [&] { b.ExitLoop(loop); });
            b.Continue(loop);
        });
        b.Append(loop->Continuing(), [&] {
            auto* load = b.Load(i);
            auto* inc = b.Add(load, 1_i);
            b.Store(i, inc);
            b.NextIteration(loop);
        });
        b.Return(func);
    });

    auto* expect = R"(
%foo = func(%c1:bool, %c2:bool):void {
  $B1: {
    %i:ptr<function, i32, read_write> = var 0i
    loop [b: $B2] {  # loop_1
      $B2: {  # body
        if %c1 [t: $B3] {  # if_1
          $B3: {  # true
            %5:i32 = load %i
            %6:i32 = add %5, 1i
            store %i, %6
            continue  # -> $B4
          }
        }
        if %c2 [t: $B5, f: $B6] {  # if_2
          $B5: {  # true
            %7:i32 = load %i
            %8:i32 = add %7, 1i
            store %i, %8
            continue  # -> $B4
          }
          $B6: {  # false
            exit_loop  # loop_1
          }
        }
        %9:i32 = load %i
        %10:i32 = add %9, 1i
        store %i, %10
        continue  # -> $B4
      }
    }
    ret
  }
}
)";

    ReplicateContinueTargetConfig cfg{};
    Run(ReplicateContinueTarget, cfg);

    EXPECT_EQ(expect, str());
}

// 5. break_if in continuing block lowered to `if (cond) { exit_loop }` + `continue`
//    (both at loop body end and inside an if branch).
TEST_F(HlslWriterReplicateContinueTargetTest, BreakIf_LoweredToIfExitLoop) {
    auto* func = b.Function("foo", ty.void_());
    auto* c = b.FunctionParam("c", ty.bool_());
    func->SetParams({c});
    b.Append(func->Block(), [&] {
        auto* i = b.Var("i", 0_i);
        auto* loop = b.Loop();
        b.Append(loop->Body(), [&] {
            auto* if_ = b.If(c);
            b.Append(if_->True(), [&] { b.Continue(loop); });
            b.Continue(loop);
        });
        b.Append(loop->Continuing(), [&] {
            auto* load = b.Load(i);
            auto* inc = b.Add(load, 1_i);
            b.Store(i, inc);
            auto* done = b.GreaterThanEqual(inc, 10_i);
            b.BreakIf(loop, done);
        });
        b.Return(func);
    });

    auto* expect = R"(
%foo = func(%c:bool):void {
  $B1: {
    %i:ptr<function, i32, read_write> = var 0i
    loop [b: $B2] {  # loop_1
      $B2: {  # body
        if %c [t: $B3] {  # if_1
          $B3: {  # true
            %4:i32 = load %i
            %5:i32 = add %4, 1i
            store %i, %5
            %6:bool = gte %5, 10i
            if %6 [t: $B4] {  # if_2
              $B4: {  # true
                exit_loop  # loop_1
              }
            }
            continue  # -> $B5
          }
        }
        %7:i32 = load %i
        %8:i32 = add %7, 1i
        store %i, %8
        %9:bool = gte %8, 10i
        if %9 [t: $B6] {  # if_3
          $B6: {  # true
            exit_loop  # loop_1
          }
        }
        continue  # -> $B5
      }
    }
    ret
  }
}
)";

    ReplicateContinueTargetConfig cfg{};
    Run(ReplicateContinueTarget, cfg);

    EXPECT_EQ(expect, str());
}

// 6. Nested continuing loops (loop inside outer loop's Continuing() block) — verifies bottom-up
//    replication and multiplicative cloning.
TEST_F(HlslWriterReplicateContinueTargetTest, NestedLoopInContinuing_BottomUpMultiplicative) {
    auto* func = b.Function("foo", ty.void_());
    auto* c1 = b.FunctionParam("c1", ty.bool_());
    auto* c2 = b.FunctionParam("c2", ty.bool_());
    func->SetParams({c1, c2});
    b.Append(func->Block(), [&] {
        auto* outer = b.Loop();
        b.Append(outer->Body(), [&] {
            auto* if1 = b.If(c1);
            b.Append(if1->True(), [&] { b.Continue(outer); });
            b.Continue(outer);
        });
        b.Append(outer->Continuing(), [&] {
            auto* inner = b.Loop();
            b.Append(inner->Body(), [&] {
                auto* if2 = b.If(c2);
                b.Append(if2->True(), [&] { b.Continue(inner); });
                b.Continue(inner);
            });
            b.Append(inner->Continuing(), [&] {
                b.Var("inner_var", 1_i);
                b.BreakIf(inner, true);
            });
            b.BreakIf(outer, true);
        });
        b.Return(func);
    });

    auto* expect = R"(
%foo = func(%c1:bool, %c2:bool):void {
  $B1: {
    loop [b: $B2] {  # loop_1
      $B2: {  # body
        if %c1 [t: $B3] {  # if_1
          $B3: {  # true
            loop [b: $B4] {  # loop_2
              $B4: {  # body
                if %c2 [t: $B5] {  # if_2
                  $B5: {  # true
                    %inner_var:ptr<function, i32, read_write> = var 1i
                    if true [t: $B6] {  # if_3
                      $B6: {  # true
                        exit_loop  # loop_2
                      }
                    }
                    continue  # -> $B7
                  }
                }
                %inner_var_1:ptr<function, i32, read_write> = var 1i  # %inner_var_1: 'inner_var'
                if true [t: $B8] {  # if_4
                  $B8: {  # true
                    exit_loop  # loop_2
                  }
                }
                continue  # -> $B7
              }
            }
            if true [t: $B9] {  # if_5
              $B9: {  # true
                exit_loop  # loop_1
              }
            }
            continue  # -> $B10
          }
        }
        loop [b: $B11] {  # loop_3
          $B11: {  # body
            if %c2 [t: $B12] {  # if_6
              $B12: {  # true
                %inner_var_2:ptr<function, i32, read_write> = var 1i  # %inner_var_2: 'inner_var'
                if true [t: $B13] {  # if_7
                  $B13: {  # true
                    exit_loop  # loop_3
                  }
                }
                continue  # -> $B14
              }
            }
            %inner_var_3:ptr<function, i32, read_write> = var 1i  # %inner_var_3: 'inner_var'
            if true [t: $B15] {  # if_8
              $B15: {  # true
                exit_loop  # loop_3
              }
            }
            continue  # -> $B14
          }
        }
        if true [t: $B16] {  # if_9
          $B16: {  # true
            exit_loop  # loop_1
          }
        }
        continue  # -> $B10
      }
    }
    ret
  }
}
)";

    ReplicateContinueTargetConfig cfg{};
    Run(ReplicateContinueTarget, cfg);

    EXPECT_EQ(expect, str());
}

// 7. Continuing block referencing values defined in loop->Body(), func->Block(), and
//    FunctionParams (including var initializers, hlsl::ir::BuiltinCall, and
//    hlsl::ir::MemberBuiltinCall).
TEST_F(HlslWriterReplicateContinueTargetTest, ContinuingReferencesExternalValuesAndHlslBuiltins) {
    mod.properties.Add(core::ir::Property::kAllowNonCoreTypes);

    auto* buf_ty = ty.Get<hlsl::type::ByteAddressBuffer>(core::Access::kRead);
    auto* buf_var = b.Var("buf", buf_ty);
    buf_var->SetBindingPoint(0, 0);
    mod.root_block->Append(buf_var);

    auto* func = b.Function("foo", ty.void_());
    auto* p = b.FunctionParam("p", ty.f32());
    auto* cond = b.FunctionParam("cond", ty.bool_());
    func->SetParams({p, cond});
    b.Append(func->Block(), [&] {
        auto* fn_val = b.Let("fn_val", 4_u);
        auto* loop = b.Loop();
        core::ir::Let* body_val = nullptr;
        b.Append(loop->Body(), [&] {
            body_val = b.Let("body_val", 2_f);
            auto* if_ = b.If(cond);
            b.Append(if_->True(), [&] { b.Continue(loop); });
            b.Continue(loop);
        });
        b.Append(loop->Continuing(), [&] {
            auto* x = b.Var("x", ty.ptr<function, f32>());
            x->SetInitializer(body_val->Result());
            auto* y = b.Var("y", ty.ptr<function, f32>());
            y->SetInitializer(p);
            auto* packed = b.Call<hlsl::ir::BuiltinCall>(ty.u32(), BuiltinFn::kF32Tof16, p);
            auto* loaded = b.MemberCall<hlsl::ir::MemberBuiltinCall>(ty.u32(), BuiltinFn::kLoad,
                                                                     buf_var, fn_val->Result());
            auto* sum = b.Add(packed, loaded);
            auto* done = b.Equal(sum, 0_u);
            b.BreakIf(loop, done);
        });
        b.Return(func);
    });

    auto* expect = R"(
$B1: {  # root
  %buf:hlsl.byte_address_buffer<read> = var @binding_point(0, 0)
}

%foo = func(%p:f32, %cond:bool):void {
  $B2: {
    %fn_val:u32 = let 4u
    loop [b: $B3] {  # loop_1
      $B3: {  # body
        %body_val:f32 = let 2.0f
        if %cond [t: $B4] {  # if_1
          $B4: {  # true
            %x:ptr<function, f32, read_write> = var %body_val
            %y:ptr<function, f32, read_write> = var %p
            %9:u32 = hlsl.f32tof16 %p
            %10:u32 = %buf.Load %fn_val
            %11:u32 = add %9, %10
            %12:bool = eq %11, 0u
            if %12 [t: $B5] {  # if_2
              $B5: {  # true
                exit_loop  # loop_1
              }
            }
            continue  # -> $B6
          }
        }
        %x_1:ptr<function, f32, read_write> = var %body_val  # %x_1: 'x'
        %y_1:ptr<function, f32, read_write> = var %p  # %y_1: 'y'
        %15:u32 = hlsl.f32tof16 %p
        %16:u32 = %buf.Load %fn_val
        %17:u32 = add %15, %16
        %18:bool = eq %17, 0u
        if %18 [t: $B7] {  # if_3
          $B7: {  # true
            exit_loop  # loop_1
          }
        }
        continue  # -> $B6
      }
    }
    ret
  }
}
)";

    ReplicateContinueTargetConfig cfg{};
    Run(ReplicateContinueTarget, cfg);

    EXPECT_EQ(expect, str());
}

// 8a. preserve_for_loop_update = true: simple for-loop with multiple continues (ForLoopAnalysis
//     matches if_cond + continuing_update_store) is skipped (continuing block preserved).
TEST_F(HlslWriterReplicateContinueTargetTest, PreserveForLoopUpdate_SimpleForLoopSkipped) {
    auto* func = b.Function("foo", ty.void_());
    auto* skip = b.FunctionParam("skip", ty.bool_());
    func->SetParams({skip});
    b.Append(func->Block(), [&] {
        auto* loop = b.Loop();
        core::ir::Var* i = nullptr;
        b.Append(loop->Initializer(), [&] {
            i = b.Var("i", 0_i);
            b.NextIteration(loop);
        });
        b.Append(loop->Body(), [&] {
            auto* cond = b.LessThan(b.Load(i), 10_i);
            auto* if_ = b.If(cond);
            b.Append(if_->True(), [&] { b.ExitIf(if_); });
            b.Append(if_->False(), [&] { b.ExitLoop(loop); });
            auto* skip_if = b.If(skip);
            b.Append(skip_if->True(), [&] { b.Continue(loop); });
            b.Continue(loop);
        });
        b.Append(loop->Continuing(), [&] {
            auto* next = b.Add(b.Load(i), 1_i);
            b.Store(i, next);
            b.NextIteration(loop);
        });
        b.Return(func);
    });

    auto* src = R"(
%foo = func(%skip:bool):void {
  $B1: {
    loop [i: $B2, b: $B3, c: $B4] {  # loop_1
      $B2: {  # initializer
        %i:ptr<function, i32, read_write> = var 0i
        next_iteration  # -> $B3
      }
      $B3: {  # body
        %4:i32 = load %i
        %5:bool = lt %4, 10i
        if %5 [t: $B5, f: $B6] {  # if_1
          $B5: {  # true
            exit_if  # if_1
          }
          $B6: {  # false
            exit_loop  # loop_1
          }
        }
        if %skip [t: $B7] {  # if_2
          $B7: {  # true
            continue  # -> $B4
          }
        }
        continue  # -> $B4
      }
      $B4: {  # continuing
        %6:i32 = load %i
        %7:i32 = add %6, 1i
        store %i, %7
        next_iteration  # -> $B3
      }
    }
    ret
  }
}
)";
    EXPECT_EQ(src, str());

    auto* expect = src;

    ReplicateContinueTargetConfig cfg{};
    cfg.preserve_for_loop_update = true;
    Run(ReplicateContinueTarget, cfg);

    EXPECT_EQ(expect, str());
}

// 8b. preserve_for_loop_update = true: loop with if_cond only (no simple update store, e.g.,
//     while loop with var in continuing) and multiple continues IS replicated.
TEST_F(HlslWriterReplicateContinueTargetTest, PreserveForLoopUpdate_ComplexContinuingReplicated) {
    auto* func = b.Function("foo", ty.void_());
    auto* skip = b.FunctionParam("skip", ty.bool_());
    func->SetParams({skip});
    b.Append(func->Block(), [&] {
        auto* loop = b.Loop();
        core::ir::Var* i = nullptr;
        b.Append(loop->Initializer(), [&] {
            i = b.Var("i", 0_i);
            b.NextIteration(loop);
        });
        b.Append(loop->Body(), [&] {
            auto* cond = b.LessThan(b.Load(i), 10_i);
            auto* if_ = b.If(cond);
            b.Append(if_->True(), [&] { b.ExitIf(if_); });
            b.Append(if_->False(), [&] { b.ExitLoop(loop); });
            auto* skip_if = b.If(skip);
            b.Append(skip_if->True(), [&] { b.Continue(loop); });
            b.Continue(loop);
        });
        b.Append(loop->Continuing(), [&] {
            auto* tmp = b.Var("tmp", 1_i);
            auto* i_val = b.Load(i);
            auto* tmp_val = b.Load(tmp);
            auto* next = b.Add(i_val, tmp_val);
            b.Store(i, next);
            b.NextIteration(loop);
        });
        b.Return(func);
    });

    auto* expect = R"(
%foo = func(%skip:bool):void {
  $B1: {
    loop [i: $B2, b: $B3] {  # loop_1
      $B2: {  # initializer
        %i:ptr<function, i32, read_write> = var 0i
        next_iteration  # -> $B3
      }
      $B3: {  # body
        %4:i32 = load %i
        %5:bool = lt %4, 10i
        if %5 [t: $B4, f: $B5] {  # if_1
          $B4: {  # true
            exit_if  # if_1
          }
          $B5: {  # false
            exit_loop  # loop_1
          }
        }
        if %skip [t: $B6] {  # if_2
          $B6: {  # true
            %tmp:ptr<function, i32, read_write> = var 1i
            %7:i32 = load %i
            %8:i32 = load %tmp
            %9:i32 = add %7, %8
            store %i, %9
            continue  # -> $B7
          }
        }
        %tmp_1:ptr<function, i32, read_write> = var 1i  # %tmp_1: 'tmp'
        %11:i32 = load %i
        %12:i32 = load %tmp_1
        %13:i32 = add %11, %12
        store %i, %13
        continue  # -> $B7
      }
    }
    ret
  }
}
)";

    ReplicateContinueTargetConfig cfg{};
    cfg.preserve_for_loop_update = true;
    Run(ReplicateContinueTarget, cfg);

    EXPECT_EQ(expect, str());
}

// 9. preserve_for_loop_update = false: simple for-loop with multiple continues IS replicated
//    (DXC behavior).
TEST_F(HlslWriterReplicateContinueTargetTest, DoNotPreserveForLoopUpdate_SimpleForLoopReplicated) {
    auto* func = b.Function("foo", ty.void_());
    auto* skip = b.FunctionParam("skip", ty.bool_());
    func->SetParams({skip});
    b.Append(func->Block(), [&] {
        auto* loop = b.Loop();
        core::ir::Var* i = nullptr;
        b.Append(loop->Initializer(), [&] {
            i = b.Var("i", 0_i);
            b.NextIteration(loop);
        });
        b.Append(loop->Body(), [&] {
            auto* cond = b.LessThan(b.Load(i), 10_i);
            auto* if_ = b.If(cond);
            b.Append(if_->True(), [&] { b.ExitIf(if_); });
            b.Append(if_->False(), [&] { b.ExitLoop(loop); });
            auto* skip_if = b.If(skip);
            b.Append(skip_if->True(), [&] { b.Continue(loop); });
            b.Continue(loop);
        });
        b.Append(loop->Continuing(), [&] {
            auto* next = b.Add(b.Load(i), 1_i);
            b.Store(i, next);
            b.NextIteration(loop);
        });
        b.Return(func);
    });

    auto* expect = R"(
%foo = func(%skip:bool):void {
  $B1: {
    loop [i: $B2, b: $B3] {  # loop_1
      $B2: {  # initializer
        %i:ptr<function, i32, read_write> = var 0i
        next_iteration  # -> $B3
      }
      $B3: {  # body
        %4:i32 = load %i
        %5:bool = lt %4, 10i
        if %5 [t: $B4, f: $B5] {  # if_1
          $B4: {  # true
            exit_if  # if_1
          }
          $B5: {  # false
            exit_loop  # loop_1
          }
        }
        if %skip [t: $B6] {  # if_2
          $B6: {  # true
            %6:i32 = load %i
            %7:i32 = add %6, 1i
            store %i, %7
            continue  # -> $B7
          }
        }
        %8:i32 = load %i
        %9:i32 = add %8, 1i
        store %i, %9
        continue  # -> $B7
      }
    }
    ret
  }
}
)";

    ReplicateContinueTargetConfig cfg{};
    cfg.preserve_for_loop_update = false;
    Run(ReplicateContinueTarget, cfg);

    EXPECT_EQ(expect, str());
}

}  // namespace
}  // namespace tint::hlsl::writer::raise
