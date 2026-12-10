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

#include "src/tint/lang/wgsl/reader/validation/helper_test.h"

namespace tint::wgsl::reader {
namespace {

using ValBufferTest = ValidationTest;

TEST_F(ValBufferTest, FunctionParameter_OverrideMatchesUnsized) {
    EXPECT_SUCCESS(
        R"(
override o : u32;
var<workgroup> b : buffer<o>;
fn foo(p : ptr<workgroup, buffer>) {
}
fn bar() {
  foo(&b);
}
)");
}

TEST_F(ValBufferTest, FunctionParameter_OverrideDoesNotMatchSized) {
    EXPECT_ERROR(
        R"(
override o : u32;
var<workgroup> b : buffer<o>;
fn foo(p : ptr<workgroup, buffer<64>>) {
}
fn bar() {
  foo(&b);
}
)",
        R"(
input.wgsl:7:7 error: type mismatch for argument 1 in call to 'foo', expected 'ptr<workgroup, buffer<64>, read_write>', got 'ptr<workgroup, buffer<o>, read_write>'
  foo(&b);
      ^^
)");
}

using ValBufferViewTest = ValidationTest;

TEST_F(ValBufferViewTest, Offset_Overflow) {
    EXPECT_ERROR(
        R"(
@group(0) @binding(0) var<storage, read_write> v : buffer<24>;
fn foo() {
  _ = bufferView<vec4u>(&v, 4294967280u);
}
)",
        R"(
input.wgsl:4:29 error: the offset argument of bufferView plus the minimum size of the return type must not overflow a 32-bit unsigned integer
  _ = bufferView<vec4u>(&v, 4294967280u);
                            ^^^^^^^^^^^
)");
}

TEST_F(ValBufferViewTest, Variable_TooSmall_ThroughFunction) {
    EXPECT_ERROR(
        R"(
@group(0) @binding(0) var<storage, read_write> v : buffer<64>;
fn foo(p : ptr<storage, buffer, read_write>) {
  _ = bufferView<u32>(p, 64);
}
fn bar() {
  foo(&v);
}
)",
        R"(
input.wgsl:2:23 error: buffer size (64 bytes) is smaller than the minimum view size (68 bytes)
@group(0) @binding(0) var<storage, read_write> v : buffer<64>;
                      ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

input.wgsl:4:7 note: due to call here
  _ = bufferView<u32>(p, 64);
      ^^^^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValBufferViewTest, Parameter_TooSmall_ThroughFunction) {
    EXPECT_ERROR(
        R"(
fn foo(p : ptr<storage, buffer, read_write>) {
  _ = bufferView<u32>(p, 64);
}
fn bar(p : ptr<storage, buffer<64>, read_write>) {
  foo(p);
}
)",
        R"(
input.wgsl:5:8 error: buffer size (64 bytes) is smaller than the minimum view size (68 bytes)
fn bar(p : ptr<storage, buffer<64>, read_write>) {
       ^

input.wgsl:3:7 note: due to call here
  _ = bufferView<u32>(p, 64);
      ^^^^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValBufferViewTest, MinSizeViolation) {
    EXPECT_ERROR(
        R"(
struct S {
  a : vec4u,
  b : array<vec2u>,
}
fn foo(p : ptr<storage, buffer<20>>, offset : u32) {
  _ = bufferView<S>(p, offset);
}
)",
        R"(
input.wgsl:7:24 error: the offset argument of bufferView plus the minimum size of the return type must be less than or equal to the buffer size
  _ = bufferView<S>(p, offset);
                       ^^^^^^
)");
}

TEST_F(ValBufferViewTest, MinSizeViolation_ConstOffset) {
    EXPECT_ERROR(
        R"(
struct S {
  a : vec4u,
  b : array<vec2u>,
}
fn foo(p : ptr<storage, buffer<32>>) {
  _ = bufferView<S>(p, 16);
}
)",
        R"(
input.wgsl:7:24 error: the offset argument of bufferView plus the minimum size of the return type must be less than or equal to the buffer size
  _ = bufferView<S>(p, 16);
                       ^^
)");
}

TEST_F(ValBufferViewTest, MinSizeViolation_Indirect_SmallAndLarge) {
    EXPECT_ERROR(
        R"(
@group(0) @binding(0) var<storage, read_write> b : buffer<256>;
fn indirect(p : ptr<storage, buffer, read_write>) {
  let small = bufferView<u32>(p, 0u);
  let large = bufferView<array<u32, 128>>(p, 0u);
}
@compute @workgroup_size(1)
fn main() {
  indirect(&b);
}
)",
        R"(
input.wgsl:2:23 error: buffer size (256 bytes) is smaller than the minimum view size (512 bytes)
@group(0) @binding(0) var<storage, read_write> b : buffer<256>;
                      ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

input.wgsl:4:15 note: due to call here
  let small = bufferView<u32>(p, 0u);
              ^^^^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValBufferViewTest, MinSizeViolation_Indirect_LargeAndSmall) {
    EXPECT_ERROR(
        R"(
@group(0) @binding(0) var<storage, read_write> b : buffer<256>;
fn indirect(p : ptr<storage, buffer, read_write>) {
  let large = bufferView<array<u32, 128>>(p, 0u);
  let small = bufferView<u32>(p, 0u);
}
@compute @workgroup_size(1)
fn main() {
  indirect(&b);
}
)",
        R"(
input.wgsl:2:23 error: buffer size (256 bytes) is smaller than the minimum view size (512 bytes)
@group(0) @binding(0) var<storage, read_write> b : buffer<256>;
                      ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

input.wgsl:4:15 note: due to call here
  let large = bufferView<array<u32, 128>>(p, 0u);
              ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

using ValBufferArrayViewTest = ValidationTest;

TEST_F(ValBufferArrayViewTest, OffsetAndSize_TooSmall_Vec3) {
    EXPECT_ERROR(
        R"(
struct S {
  a : vec2<u32>,
  b : array<vec3u>,
}
@group(0) @binding(0) var<storage, read_write> v : buffer<24>;
fn foo() {
  _ = bufferArrayView<S>(&v, 16, 32);
}
)",
        R"(
input.wgsl:8:7 error: the buffer (24 bytes) must be large enough to include one element of the runtime-sized array (32 bytes) with the given offset (16 bytes) and size (32 bytes)
  _ = bufferArrayView<S>(&v, 16, 32);
      ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValBufferArrayViewTest, OffsetAndSize_Overflow) {
    EXPECT_ERROR(
        R"(
struct S {
  a : vec2<u32>,
  b : array<vec3u>,
}
@group(0) @binding(0) var<storage, read_write> v : buffer<24>;
fn foo() {
  _ = bufferArrayView<S>(&v, 2147483648u, 2147483648u);
}
)",
        R"(
input.wgsl:8:7 error: the offset and size arguments of bufferArrayView plus the minimum return type size must not overflow a 32-bit unsigned integer
  _ = bufferArrayView<S>(&v, 2147483648u, 2147483648u);
      ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValBufferArrayViewTest, Size_StrideDivisble) {
    EXPECT_ERROR(
        R"(
@group(0) @binding(0) var<storage, read_write> v : buffer;
fn foo() {
  _ = bufferArrayView<array<u32>>(&v, 0, 5);
}
)",
        R"(
input.wgsl:4:42 error: the size argument (5 bytes) of bufferArrayView minus the return type offset (0 bytes) must be evenly divisible by the stride of the runtime-sized array (4 bytes)
  _ = bufferArrayView<array<u32>>(&v, 0, 5);
                                         ^
)");
}

TEST_F(ValBufferArrayViewTest, Size_StrideDivisbleWithReturnOffset) {
    EXPECT_ERROR(
        R"(
struct S {
  a : vec2<u32>,
  b : array<u32>,
}
@group(0) @binding(0) var<storage, read_write> v : buffer;
fn foo() {
  _ = bufferArrayView<S>(&v, 0, 13);
}
)",
        R"(
input.wgsl:8:33 error: the size argument (13 bytes) of bufferArrayView minus the return type offset (8 bytes) must be evenly divisible by the stride of the runtime-sized array (4 bytes)
  _ = bufferArrayView<S>(&v, 0, 13);
                                ^^
)");
}

TEST_F(ValBufferArrayViewTest, Variable_TooSmall_ThroughFunction) {
    EXPECT_ERROR(
        R"(
@group(0) @binding(0) var<storage, read_write> v : buffer<64>;
fn foo(p : ptr<storage, buffer, read_write>) {
  _ = bufferArrayView<array<u32>>(p, 64, 4);
}
fn bar() {
  foo(&v);
}
)",
        R"(
input.wgsl:2:23 error: buffer size (64 bytes) is smaller than the minimum view size (68 bytes)
@group(0) @binding(0) var<storage, read_write> v : buffer<64>;
                      ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^

input.wgsl:4:7 note: due to call here
  _ = bufferArrayView<array<u32>>(p, 64, 4);
      ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValBufferArrayViewTest, Parameter_TooSmall_ThroughFunction) {
    EXPECT_ERROR(
        R"(
struct S {
  a : vec2u,
  b : array<u32>,
}
fn foo(p : ptr<storage, buffer, read_write>) {
  _ = bufferArrayView<S>(p, 56, 12);
}
fn bar(p : ptr<storage, buffer<64>, read_write>) {
  foo(p);
}
)",
        R"(
input.wgsl:9:8 error: buffer size (64 bytes) is smaller than the minimum view size (68 bytes)
fn bar(p : ptr<storage, buffer<64>, read_write>) {
       ^

input.wgsl:7:7 note: due to call here
  _ = bufferArrayView<S>(p, 56, 12);
      ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

}  // namespace
}  // namespace tint::wgsl::reader
