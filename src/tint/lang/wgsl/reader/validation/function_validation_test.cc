// Copyright 2021 The Dawn & Tint Authors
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

#include "src/tint/lang/wgsl/reader/validation/helper_test.h"

namespace tint::wgsl::reader {
namespace {

using ValFunctionValidationTest = ValidationTest;

TEST_F(ValFunctionValidationTest, Parameter_PointerImmediate_Array) {
    EXPECT_ERROR(R"(
fn foo(p : ptr<immediate, array<f32, 2>>) { }
)",
                 R"(input.wgsl:2:27 error: arrays cannot be used in the <immediate> address space
fn foo(p : ptr<immediate, array<f32, 2>>) { }
                          ^^^^^^^^^^^^^

input.wgsl:2:12 note: while instantiating ptr<immediate, array<f32, 2>, read>
fn foo(p : ptr<immediate, array<f32, 2>>) { }
           ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValFunctionValidationTest, Parameter_PointerImmediate_ArrayInStruct) {
    EXPECT_ERROR(R"(
struct S {
  a : array<f32, 2>,
}
fn foo(p : ptr<immediate, S>) { }
)",
                 R"(input.wgsl:3:7 error: arrays cannot be used in the <immediate> address space
  a : array<f32, 2>,
      ^^^^^^^^^^^^^

input.wgsl:3:3 note: while analyzing structure member S.a
  a : array<f32, 2>,
  ^

input.wgsl:5:12 note: while instantiating ptr<immediate, S, read>
fn foo(p : ptr<immediate, S>) { }
           ^^^^^^^^^^^^^^^^^
)");
}

}  // namespace
}  // namespace tint::wgsl::reader
