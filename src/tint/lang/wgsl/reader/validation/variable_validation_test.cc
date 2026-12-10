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

using ValVariableValidationTest = ValidationTest;

TEST_F(ValVariableValidationTest, GlobalVariable_Immediate_Array) {
    EXPECT_ERROR(R"(var<immediate> v : array<u32, 4>;)",
                 R"(input.wgsl:1:20 error: arrays cannot be used in the <immediate> address space
var<immediate> v : array<u32, 4>;
                   ^^^^^^^^^^^^^

input.wgsl:1:1 note: while instantiating 'var' v
var<immediate> v : array<u32, 4>;
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValVariableValidationTest, GlobalVariable_Immediate_ArrayInStruct) {
    EXPECT_ERROR(R"(
struct S {
  a : u32,
  b : array<u32, 4>,
}
var<immediate> v : S;
)",
                 R"(input.wgsl:4:7 error: arrays cannot be used in the <immediate> address space
  b : array<u32, 4>,
      ^^^^^^^^^^^^^

input.wgsl:4:3 note: while analyzing structure member S.b
  b : array<u32, 4>,
  ^

input.wgsl:6:1 note: while instantiating 'var' v
var<immediate> v : S;
^^^^^^^^^^^^^^^^^^^^
)");
}

// TODO(459529440): Enable once ProgramToIr calls IR validator at end
TEST_F(ValVariableValidationTest, DISABLED_FunctionScopeVar_ExcessiveElements) {
    EXPECT_ERROR(
        R"(
fn main() {
  var v : array<bool, 65535>;
}
)",
        R"(input.wgsl:3:3 error: type has excessive number of elements (>32767) for an initializer
  var v : array<bool, 65535>;
  ^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

// TODO(459529440): Enable once ProgramToIr calls IR validator at end
TEST_F(ValVariableValidationTest, DISABLED_PrivateScopeVar_ExcessiveElements) {
    EXPECT_ERROR(
        R"(
var<private> v : array<bool, 65535>;
)",
        R"(input.wgsl:2:1 error: type has excessive number of elements (>32767) for an initializer
var<private> v : array<bool, 65535>;
^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

// TODO(459529440): ValVariableValidationTestEnable once ProgramToIr calls IR validator at end
TEST_F(ValVariableValidationTest, DISABLED_NestedArray_ExcessiveElements) {
    EXPECT_ERROR(
        R"(
fn main() {
  var v : array<array<bool, 256>, 256>;
}
)",
        R"(input.wgsl:3:3 error: type has excessive number of elements (>32767) for an initializer
  var v : array<array<bool, 256>, 256>;
  ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

// TODO(459529440): Enable once ProgramToIr calls IR validator at end
TEST_F(ValVariableValidationTest, DISABLED_StructInArray_ExcessiveElements) {
    EXPECT_ERROR(
        R"(
struct S {
  a : u32,
  b : u32,
  c : u32,
  d : u32,
}
fn main() {
  var v : array<S, 10000>;
}
)",
        R"(input.wgsl:9:3 error: type has excessive number of elements (>32767) for an initializer
  var v : array<S, 10000>;
  ^^^^^^^^^^^^^^^^^^^^^^^
)");
}

// TODO(459529440): Enable once ProgramToIr calls IR validator at end
TEST_F(ValVariableValidationTest, DISABLED_StructWithMultipleArrays_ExcessiveElements) {
    EXPECT_ERROR(
        R"(
struct S {
  a : array<bool, 20000>,
  b : array<bool, 20000>,
}
fn main() {
  var v : S;
}
)",
        R"(input.wgsl:7:3 error: type has excessive number of elements (>32767) for an initializer
  var v : S;
  ^^^^^^^^^
)");
}

TEST_F(ValVariableValidationTest, WorkgroupScopeVar_ExcessiveElements_Success) {
    EXPECT_SUCCESS(R"(
var<workgroup> v : array<bool, 65535>;
)");
}

// TODO(459529440): Enable once ProgramToIr calls IR validator at end
TEST_F(ValVariableValidationTest, DISABLED_Let_ExcessiveElements) {
    EXPECT_ERROR(
        R"(
fn main() {
  let v : array<bool, 65535> = array<bool, 65535>();
}
)",
        R"(input.wgsl:3:32 error: array constructor has excessive number of elements (>32767)
  let v : array<bool, 65535> = array<bool, 65535>();
                               ^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValVariableValidationTest, PhonyAssignment_ExcessiveElements) {
    EXPECT_ERROR(
        R"(
@group(0) @binding(0) var<storage> v : array<i32, 1000000>;
fn main() {
  _ = v;
}
)",
        R"(input.wgsl:4:7 error: array count (1000000) must be less than 65536
  _ = v;
      ^
)");
}

TEST_F(ValVariableValidationTest, ReturnType_ExcessiveElements) {
    EXPECT_ERROR(
        R"(
@group(0) @binding(0) var<storage> v : array<i32, 1000000>;
fn foo() -> array<i32, 1000000> {
  return v;
}
)",
        R"(input.wgsl:3:13 error: array count (1000000) must be less than 65536
fn foo() -> array<i32, 1000000> {
            ^^^^^^^^^^^^^^^^^^^

input.wgsl:3:13 note: while instantiating return type for foo
fn foo() -> array<i32, 1000000> {
            ^^^^^^^^^^^^^^^^^^^
)");
}

}  // namespace
}  // namespace tint::wgsl::reader
