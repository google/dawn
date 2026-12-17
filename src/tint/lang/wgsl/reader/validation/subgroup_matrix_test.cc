// Copyright 2025 The Dawn & Tint Authors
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

using ValSubgroupMatrixTest = ValidationTest;

TEST_F(ValSubgroupMatrixTest, BF16_RequiresExtension) {
    EXPECT_ERROR(
        R"(
alias ty = bf16;
)",
        R"(input.wgsl:2:12 error: 'bf16' type used without 'chromium_experimental_subgroup_matrix' extension enabled
alias ty = bf16;
           ^^^^
)");
}

TEST_F(ValSubgroupMatrixTest, BF16_AllowComponentType) {
    EXPECT_SUCCESS(R"(
enable chromium_experimental_subgroup_matrix;
alias ty1 = subgroup_matrix_left<bf16, 8, 8>;
alias ty2 = subgroup_matrix_right<bf16, 8, 8>;
alias ty3 = subgroup_matrix_result<bf16, 8, 8>;
)");
}

TEST_F(ValSubgroupMatrixTest, SubgroupMatrixLoad_ArrayStrideTooSmall) {
    EXPECT_ERROR(
        R"(
enable chromium_experimental_subgroup_matrix;
enable f16;
@group(0) @binding(0) var<storage> in : array<f16>;
fn foo(stride : u32) {
  _ = subgroupMatrixLoad<subgroup_matrix_left<f32, 8, 8>, col_major>(&in, 0, stride);
})",
        R"(input.wgsl:6:7 error: the stride of the array (2 bytes) must be greater than or equal to the matrix element size (4 bytes)
  _ = subgroupMatrixLoad<subgroup_matrix_left<f32, 8, 8>, col_major>(&in, 0, stride);
      ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValSubgroupMatrixTest, SubgroupMatrixStore_ArrayStrideTooSmall) {
    EXPECT_ERROR(
        R"(
enable chromium_experimental_subgroup_matrix;
enable f16;
@group(0) @binding(0) var<storage, read_write> out : array<f16>;
fn foo(stride : u32) {
  let m = subgroup_matrix_left<f32, 8, 8>();
  _ = subgroupMatrixStore<col_major>(&out, 0, m, stride);
})",
        R"(input.wgsl:7:7 error: the stride of the array (2 bytes) must be greater than or equal to the matrix element size (4 bytes)
  _ = subgroupMatrixStore<col_major>(&out, 0, m, stride);
      ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValSubgroupMatrixTest, SubgroupMatrixLoad_TemplateMajorness) {
    EXPECT_SUCCESS(R"(
enable chromium_experimental_subgroup_matrix;
enable f16;

@group(0) @binding(0) var<storage> in : buffer;

var<workgroup> v : array<f16, 128 * 128>;
override o : u32;
var<workgroup> v2 : array<f32, o>;
fn foo(offset : u32, stride : u32) {
  _ = subgroupMatrixLoad<subgroup_matrix_left<f16, 8, 8>, col_major>(&v, offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_right<f16, 8, 8>, row_major>(&v, offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f16, 8, 8>, col_major>(&v, offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f16, 8, 8>, col_major>(&v2, offset, stride);

  _ = subgroupMatrixLoad<subgroup_matrix_left<u8, 8, 8>, col_major>(bufferView<array<f16>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_left<u8, 8, 8>, col_major>(bufferView<array<f32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_left<u8, 8, 8>, col_major>(bufferView<array<u32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_left<u8, 8, 8>, col_major>(bufferView<array<i32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_left<u8, 8, 8>, col_major>(bufferView<array<vec2u>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_left<u8, 8, 8>, col_major>(bufferView<array<vec2u>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_left<u8, 8, 8>, col_major>(bufferView<array<vec3i>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_left<u8, 8, 8>, col_major>(bufferView<array<vec4f>>(&in, 0), offset, stride);

  _ = subgroupMatrixLoad<subgroup_matrix_right<i8, 8, 8>, row_major>(bufferView<array<f16>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_right<i8, 8, 8>, row_major>(bufferView<array<f32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_right<i8, 8, 8>, row_major>(bufferView<array<u32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_right<i8, 8, 8>, row_major>(bufferView<array<i32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_right<i8, 8, 8>, row_major>(bufferView<array<vec2u>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_right<i8, 8, 8>, row_major>(bufferView<array<vec2u>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_right<i8, 8, 8>, row_major>(bufferView<array<vec3i>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_right<i8, 8, 8>, row_major>(bufferView<array<vec4f>>(&in, 0), offset, stride);

  _ = subgroupMatrixLoad<subgroup_matrix_result<f16, 8, 8>, col_major>(bufferView<array<f16>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f16, 8, 8>, col_major>(bufferView<array<f32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f16, 8, 8>, col_major>(bufferView<array<u32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f16, 8, 8>, col_major>(bufferView<array<i32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f16, 8, 8>, col_major>(bufferView<array<vec2u>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f16, 8, 8>, col_major>(bufferView<array<vec2u>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f16, 8, 8>, col_major>(bufferView<array<vec3i>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f16, 8, 8>, col_major>(bufferView<array<vec4f>>(&in, 0), offset, stride);

  _ = subgroupMatrixLoad<subgroup_matrix_left<u32, 8, 8>, row_major>(bufferView<array<f32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_left<u32, 8, 8>, row_major>(bufferView<array<u32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_left<u32, 8, 8>, row_major>(bufferView<array<i32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_left<u32, 8, 8>, row_major>(bufferView<array<vec2u>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_left<u32, 8, 8>, row_major>(bufferView<array<vec2u>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_left<u32, 8, 8>, row_major>(bufferView<array<vec3i>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_left<u32, 8, 8>, row_major>(bufferView<array<vec4f>>(&in, 0), offset, stride);

  _ = subgroupMatrixLoad<subgroup_matrix_right<i32, 8, 8>, col_major>(bufferView<array<f32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_right<i32, 8, 8>, col_major>(bufferView<array<u32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_right<i32, 8, 8>, col_major>(bufferView<array<i32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_right<i32, 8, 8>, col_major>(bufferView<array<vec2u>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_right<i32, 8, 8>, col_major>(bufferView<array<vec2u>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_right<i32, 8, 8>, col_major>(bufferView<array<vec3i>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_right<i32, 8, 8>, col_major>(bufferView<array<vec4f>>(&in, 0), offset, stride);

  _ = subgroupMatrixLoad<subgroup_matrix_result<f32, 8, 8>, row_major>(bufferView<array<f32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f32, 8, 8>, row_major>(bufferView<array<u32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f32, 8, 8>, row_major>(bufferView<array<i32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f32, 8, 8>, row_major>(bufferView<array<vec2u>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f32, 8, 8>, row_major>(bufferView<array<vec2u>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f32, 8, 8>, row_major>(bufferView<array<vec3i>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<f32, 8, 8>, row_major>(bufferView<array<vec4f>>(&in, 0), offset, stride);

  _ = subgroupMatrixLoad<subgroup_matrix_result<bf16, 8, 8>, row_major>(bufferView<array<f32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<bf16, 8, 8>, row_major>(bufferView<array<u32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<bf16, 8, 8>, row_major>(bufferView<array<i32>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<bf16, 8, 8>, row_major>(bufferView<array<vec2u>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<bf16, 8, 8>, row_major>(bufferView<array<vec2u>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<bf16, 8, 8>, row_major>(bufferView<array<vec3i>>(&in, 0), offset, stride);
  _ = subgroupMatrixLoad<subgroup_matrix_result<bf16, 8, 8>, row_major>(bufferView<array<vec4f>>(&in, 0), offset, stride);
})");
}

TEST_F(ValSubgroupMatrixTest, SubgroupMatrixStore_TemplateMajorness) {
    EXPECT_SUCCESS(R"(
enable chromium_experimental_subgroup_matrix;
enable f16;

@group(0) @binding(0) var<storage, read_write> v : array<f32>;
@group(0) @binding(0) var<storage, read_write> out : buffer;
override o : u32;
var<workgroup> v2 : array<f32, o>;
fn foo(offset : u32, stride : u32) {
  subgroupMatrixStore<row_major>(&v, offset, subgroup_matrix_result<f32, 8, 8>(), stride);
  subgroupMatrixStore<col_major>(&v, offset, subgroup_matrix_left<f32, 8, 8>(), stride);
  subgroupMatrixStore<row_major>(&v, offset, subgroup_matrix_right<f32, 8, 8>(), stride);
  subgroupMatrixStore<row_major>(&v2, offset, subgroup_matrix_right<f32, 8, 8>(), stride);

  let m_u8 = subgroup_matrix_left<u8, 8, 8>();
  subgroupMatrixStore<col_major>(bufferView<array<f16>>(&out, 0), offset, m_u8, stride);
  subgroupMatrixStore<col_major>(bufferView<array<f32>>(&out, 0), offset, m_u8, stride);
  subgroupMatrixStore<col_major>(bufferView<array<u32>>(&out, 0), offset, m_u8, stride);
  subgroupMatrixStore<col_major>(bufferView<array<i32>>(&out, 0), offset, m_u8, stride);
  subgroupMatrixStore<col_major>(bufferView<array<vec2u>>(&out, 0), offset, m_u8, stride);
  subgroupMatrixStore<col_major>(bufferView<array<vec2u>>(&out, 0), offset, m_u8, stride);
  subgroupMatrixStore<col_major>(bufferView<array<vec3i>>(&out, 0), offset, m_u8, stride);
  subgroupMatrixStore<col_major>(bufferView<array<vec4f>>(&out, 0), offset, m_u8, stride);

  let m_i8 = subgroup_matrix_right<i8, 8, 8>();
  subgroupMatrixStore<row_major>(bufferView<array<f16>>(&out, 0), offset, m_i8, stride);
  subgroupMatrixStore<row_major>(bufferView<array<f32>>(&out, 0), offset, m_i8, stride);
  subgroupMatrixStore<row_major>(bufferView<array<u32>>(&out, 0), offset, m_i8, stride);
  subgroupMatrixStore<row_major>(bufferView<array<i32>>(&out, 0), offset, m_i8, stride);
  subgroupMatrixStore<row_major>(bufferView<array<vec2u>>(&out, 0), offset, m_i8, stride);
  subgroupMatrixStore<row_major>(bufferView<array<vec2u>>(&out, 0), offset, m_i8, stride);
  subgroupMatrixStore<row_major>(bufferView<array<vec3i>>(&out, 0), offset, m_i8, stride);
  subgroupMatrixStore<row_major>(bufferView<array<vec4f>>(&out, 0), offset, m_i8, stride);

  let m_f16 = subgroup_matrix_result<f16, 8, 8>();
  subgroupMatrixStore< col_major>(bufferView<array<f16>>(&out, 0), offset, m_f16, stride);
  subgroupMatrixStore< col_major>(bufferView<array<f32>>(&out, 0), offset, m_f16, stride);
  subgroupMatrixStore< col_major>(bufferView<array<u32>>(&out, 0), offset, m_f16, stride);
  subgroupMatrixStore< col_major>(bufferView<array<i32>>(&out, 0), offset, m_f16, stride);
  subgroupMatrixStore< col_major>(bufferView<array<vec2u>>(&out, 0), offset, m_f16, stride);
  subgroupMatrixStore< col_major>(bufferView<array<vec2u>>(&out, 0), offset, m_f16, stride);
  subgroupMatrixStore< col_major>(bufferView<array<vec3i>>(&out, 0), offset, m_f16, stride);
  subgroupMatrixStore< col_major>(bufferView<array<vec4f>>(&out, 0), offset, m_f16, stride);

  let m_u32 = subgroup_matrix_left<u32, 8, 8>();
  subgroupMatrixStore< row_major>(bufferView<array<f32>>(&out, 0), offset, m_u32, stride);
  subgroupMatrixStore< row_major>(bufferView<array<u32>>(&out, 0), offset, m_u32, stride);
  subgroupMatrixStore< row_major>(bufferView<array<i32>>(&out, 0), offset, m_u32, stride);
  subgroupMatrixStore< row_major>(bufferView<array<vec2u>>(&out, 0), offset, m_u32, stride);
  subgroupMatrixStore< row_major>(bufferView<array<vec2u>>(&out, 0), offset, m_u32, stride);
  subgroupMatrixStore< row_major>(bufferView<array<vec3i>>(&out, 0), offset, m_u32, stride);
  subgroupMatrixStore< row_major>(bufferView<array<vec4f>>(&out, 0), offset, m_u32, stride);

  let m_i32 = subgroup_matrix_right<i32, 8, 8>();
  subgroupMatrixStore< col_major>(bufferView<array<f32>>(&out, 0), offset, m_i32, stride);
  subgroupMatrixStore< col_major>(bufferView<array<u32>>(&out, 0), offset, m_i32, stride);
  subgroupMatrixStore< col_major>(bufferView<array<i32>>(&out, 0), offset, m_i32, stride);
  subgroupMatrixStore< col_major>(bufferView<array<vec2u>>(&out, 0), offset, m_i32, stride);
  subgroupMatrixStore< col_major>(bufferView<array<vec2u>>(&out, 0), offset, m_i32, stride);
  subgroupMatrixStore< col_major>(bufferView<array<vec3i>>(&out, 0), offset, m_i32, stride);
  subgroupMatrixStore< col_major>(bufferView<array<vec4f>>(&out, 0), offset, m_i32, stride);

  let m_f32 = subgroup_matrix_left<f32, 8, 8>();
  subgroupMatrixStore< row_major>(bufferView<array<f32>>(&out, 0), offset, m_f32, stride);
  subgroupMatrixStore< row_major>(bufferView<array<u32>>(&out, 0), offset, m_f32, stride);
  subgroupMatrixStore< row_major>(bufferView<array<i32>>(&out, 0), offset, m_f32, stride);
  subgroupMatrixStore< row_major>(bufferView<array<vec2u>>(&out, 0), offset, m_f32, stride);
  subgroupMatrixStore< row_major>(bufferView<array<vec2u>>(&out, 0), offset, m_f32, stride);
  subgroupMatrixStore< row_major>(bufferView<array<vec3i>>(&out, 0), offset, m_f32, stride);
  subgroupMatrixStore< row_major>(bufferView<array<vec4f>>(&out, 0), offset, m_f32, stride);

  let m_bf16 = subgroup_matrix_left<bf16, 8, 8>();
  subgroupMatrixStore< row_major>(bufferView<array<f32>>(&out, 0), offset, m_bf16, stride);
  subgroupMatrixStore< row_major>(bufferView<array<u32>>(&out, 0), offset, m_bf16, stride);
  subgroupMatrixStore< row_major>(bufferView<array<i32>>(&out, 0), offset, m_bf16, stride);
  subgroupMatrixStore< row_major>(bufferView<array<vec2u>>(&out, 0), offset, m_bf16, stride);
  subgroupMatrixStore< row_major>(bufferView<array<vec2u>>(&out, 0), offset, m_bf16, stride);
  subgroupMatrixStore< row_major>(bufferView<array<vec3i>>(&out, 0), offset, m_bf16, stride);
  subgroupMatrixStore< row_major>(bufferView<array<vec4f>>(&out, 0), offset, m_bf16, stride);
})");
}

TEST_F(ValSubgroupMatrixTest, SubgroupMatrixLoad_TemplateMajorness_BadType) {
    EXPECT_ERROR(
        R"(
enable chromium_experimental_subgroup_matrix;

var<workgroup> v : array<f32, 128 * 128>;
fn foo(offset : u32, stride : u32) {
  _ = subgroupMatrixLoad<subgroup_matrix_left<f32, 8, 8>, f32>(&v, offset, stride);
})",
        R"(input.wgsl:6:7 error: no matching call to 'subgroupMatrixLoad<subgroup_matrix_left<f32, 8, 8>, f32>(ptr<workgroup, array<f32, 16384>, read_write>, u32, u32)'

8 candidate functions:
 • 'subgroupMatrixLoad<T  ✓ , Majorness  ✗ >(ptr<AS, array<AE[, N]>, AM>  ✓ , offset: O  ✓ , stride: S  ✓ ) -> T' where:
      ✓  'T' is 'subgroup_matrix<K, E, C, R>'
      ✓  'E' is 'f32', 'f16', 'u32', 'i32', 'u8', 'i8' or 'bf16'
      ✓  'AE' is 'f32', 'i32', 'u32' or 'f16'
      ✓  'AS' is 'workgroup' or 'storage'
      ✓  'AM' is 'read' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✓  'S' is 'i32' or 'u32'
 • 'subgroupMatrixLoad<T  ✓ , Majorness  ✗ >(ptr<AS, array<vecN<AE>[, N]>, AM>  ✗ , offset: O  ✓ , stride: S  ✓ ) -> T' where:
      ✓  'T' is 'subgroup_matrix<K, E, C, R>'
      ✓  'E' is 'f32', 'f16', 'u32', 'i32', 'u8', 'i8' or 'bf16'
      ✗  'AE' is 'f32', 'i32', 'u32' or 'f16'
      ✓  'AS' is 'workgroup' or 'storage'
      ✗  'AM' is 'read' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✓  'S' is 'i32' or 'u32'
 • 'subgroupMatrixLoad<T  ✓ >(ptr<AS, array<E, AC>, AM>  ✓ , offset: O  ✓ , col_major: bool  ✗ , stride: S  ✗ ) -> T' where:
      ✓  'T' is 'subgroup_matrix<K, E, C, R>'
      ✓  'E' is 'f32', 'i32', 'u32' or 'f16'
      ✓  'AS' is 'workgroup' or 'storage'
      ✓  'AM' is 'read' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✗  'S' is 'i32' or 'u32'
 • 'subgroupMatrixLoad<T  ✓ >(ptr<storage, array<E>, AM>  ✗ , offset: O  ✓ , col_major: bool  ✗ , stride: S  ✗ ) -> T' where:
      ✓  'T' is 'subgroup_matrix<K, E, C, R>'
      ✓  'E' is 'f32', 'i32', 'u32' or 'f16'
      ✗  'AM' is 'read' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✗  'S' is 'i32' or 'u32'
 • 'subgroupMatrixLoad<T  ✗ >(ptr<storage, array<i32>, AM>  ✗ , offset: O  ✓ , col_major: bool  ✗ , stride: S  ✗ ) -> T' where:
      ✗  'T' is 'subgroup_matrix<K, E, C, R>'
      ✗  'E' is 'i8'
      ✗  'AM' is 'read' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✗  'S' is 'i32' or 'u32'
 • 'subgroupMatrixLoad<T  ✗ >(ptr<storage, array<u32>, AM>  ✗ , offset: O  ✓ , col_major: bool  ✗ , stride: S  ✗ ) -> T' where:
      ✗  'T' is 'subgroup_matrix<K, E, C, R>'
      ✗  'E' is 'u8'
      ✗  'AM' is 'read' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✗  'S' is 'i32' or 'u32'
 • 'subgroupMatrixLoad<T  ✗ >(ptr<AS, array<i32, AC>, AM>  ✗ , offset: O  ✓ , col_major: bool  ✗ , stride: S  ✗ ) -> T' where:
      ✗  'T' is 'subgroup_matrix<K, E, C, R>'
      ✗  'E' is 'i8'
      ✓  'AS' is 'workgroup' or 'storage'
      ✗  'AM' is 'read' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✗  'S' is 'i32' or 'u32'
 • 'subgroupMatrixLoad<T  ✗ >(ptr<AS, array<u32, AC>, AM>  ✗ , offset: O  ✓ , col_major: bool  ✗ , stride: S  ✗ ) -> T' where:
      ✗  'T' is 'subgroup_matrix<K, E, C, R>'
      ✗  'E' is 'u8'
      ✓  'AS' is 'workgroup' or 'storage'
      ✗  'AM' is 'read' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✗  'S' is 'i32' or 'u32'

  _ = subgroupMatrixLoad<subgroup_matrix_left<f32, 8, 8>, f32>(&v, offset, stride);
      ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValSubgroupMatrixTest, SubgroupMatrixStore_TemplateMajorness_BadEnum) {
    EXPECT_ERROR(R"(
enable chromium_experimental_subgroup_matrix;

@group(0) @binding(0) var<storage, read_write> v : array<f32>;
fn foo(offset : u32, stride : u32) {
  subgroupMatrixStore<read_write>(&v, offset, subgroup_matrix_result<f32, 8, 8>(), stride);
})",
                 R"(input.wgsl:6:23 error: Unexpected template kind
  subgroupMatrixStore<read_write>(&v, offset, subgroup_matrix_result<f32, 8, 8>(), stride);
                      ^^^^^^^^^^

input.wgsl:6:3 error: no matching call to 'subgroupMatrixStore<<invalid-type>>(ptr<storage, array<f32>, read_write>, u32, subgroup_matrix_result<f32, 8, 8>, u32)'

8 candidate functions:
 • 'subgroupMatrixStore<Majorness  ✗ >(ptr<AS, array<AE[, N]>, AM>  ✓ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✓ , stride: S  ✓ )' where:
      ✓  'E' is 'f32', 'f16', 'u32', 'i32', 'u8', 'i8' or 'bf16'
      ✓  'AE' is 'f32', 'i32', 'u32' or 'f16'
      ✓  'AS' is 'workgroup' or 'storage'
      ✓  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✓  'S' is 'i32' or 'u32'
 • 'subgroupMatrixStore<Majorness  ✗ >(ptr<AS, array<vecN<AE>[, N]>, AM>  ✗ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✓ , stride: S  ✓ )' where:
      ✓  'E' is 'f32', 'f16', 'u32', 'i32', 'u8', 'i8' or 'bf16'
      ✗  'AE' is 'f32', 'i32', 'u32' or 'f16'
      ✓  'AS' is 'workgroup' or 'storage'
      ✗  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✓  'S' is 'i32' or 'u32'
 • 'subgroupMatrixStore(ptr<storage, array<E>, AM>  ✓ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✓ , col_major: bool  ✗ , stride: S  ✗ )' where:
      ✓  'E' is 'f32', 'i32', 'u32' or 'f16'
      ✓  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✗  'S' is 'i32' or 'u32'
 • 'subgroupMatrixStore(ptr<AS, array<E, AC>, AM>  ✗ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✓ , col_major: bool  ✗ , stride: S  ✗ )' where:
      ✓  'E' is 'f32', 'i32', 'u32' or 'f16'
      ✓  'AS' is 'workgroup' or 'storage'
      ✗  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✗  'S' is 'i32' or 'u32'
 • 'subgroupMatrixStore(ptr<storage, array<i32>, AM>  ✗ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✗ , col_major: bool  ✗ , stride: S  ✗ )' where:
      ✗  'E' is 'i8'
      ✗  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✗  'S' is 'i32' or 'u32'
 • 'subgroupMatrixStore(ptr<storage, array<u32>, AM>  ✗ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✗ , col_major: bool  ✗ , stride: S  ✗ )' where:
      ✗  'E' is 'u8'
      ✗  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✗  'S' is 'i32' or 'u32'
 • 'subgroupMatrixStore(ptr<AS, array<i32, AC>, AM>  ✗ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✗ , col_major: bool  ✗ , stride: S  ✗ )' where:
      ✗  'E' is 'i8'
      ✓  'AS' is 'workgroup' or 'storage'
      ✗  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✗  'S' is 'i32' or 'u32'
 • 'subgroupMatrixStore(ptr<AS, array<u32, AC>, AM>  ✗ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✗ , col_major: bool  ✗ , stride: S  ✗ )' where:
      ✗  'E' is 'u8'
      ✓  'AS' is 'workgroup' or 'storage'
      ✗  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✗  'S' is 'i32' or 'u32'

  subgroupMatrixStore<read_write>(&v, offset, subgroup_matrix_result<f32, 8, 8>(), stride);
  ^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValSubgroupMatrixTest, SubgroupMatrixStore_TemplateMajorness_BadEnum_CloseParams) {
    EXPECT_ERROR(R"(
enable chromium_experimental_subgroup_matrix;

@group(0) @binding(0) var<storage, read_write> v : array<f32>;
fn foo(offset : u32, stride : u32) {
  subgroupMatrixStore<read_write>(&v, offset, subgroup_matrix_result<f32, 8, 8>(), true, stride);
})",
                 R"(input.wgsl:6:23 error: Unexpected template kind
  subgroupMatrixStore<read_write>(&v, offset, subgroup_matrix_result<f32, 8, 8>(), true, stride);
                      ^^^^^^^^^^

input.wgsl:6:3 error: no matching call to 'subgroupMatrixStore<<invalid-type>>(ptr<storage, array<f32>, read_write>, u32, subgroup_matrix_result<f32, 8, 8>, bool, u32)'

8 candidate functions:
 • 'subgroupMatrixStore<Majorness  ✗ >(ptr<AS, array<AE[, N]>, AM>  ✓ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✓ , stride: S  ✗ )' where:
      ✓  'E' is 'f32', 'f16', 'u32', 'i32', 'u8', 'i8' or 'bf16'
      ✓  'AE' is 'f32', 'i32', 'u32' or 'f16'
      ✓  'AS' is 'workgroup' or 'storage'
      ✓  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✗  'S' is 'i32' or 'u32'
 • 'subgroupMatrixStore<Majorness  ✗ >(ptr<AS, array<vecN<AE>[, N]>, AM>  ✗ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✓ , stride: S  ✗ )' where:
      ✓  'E' is 'f32', 'f16', 'u32', 'i32', 'u8', 'i8' or 'bf16'
      ✗  'AE' is 'f32', 'i32', 'u32' or 'f16'
      ✓  'AS' is 'workgroup' or 'storage'
      ✗  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✗  'S' is 'i32' or 'u32'
 • 'subgroupMatrixStore(ptr<storage, array<E>, AM>  ✓ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✓ , col_major: bool  ✓ , stride: S  ✓ )' where:
      ✗  overload expects 0 template arguments, call passed 1 argument
      ✓  'E' is 'f32', 'i32', 'u32' or 'f16'
      ✓  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✓  'S' is 'i32' or 'u32'
 • 'subgroupMatrixStore(ptr<AS, array<E, AC>, AM>  ✗ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✓ , col_major: bool  ✓ , stride: S  ✓ )' where:
      ✓  'E' is 'f32', 'i32', 'u32' or 'f16'
      ✓  'AS' is 'workgroup' or 'storage'
      ✗  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✓  'S' is 'i32' or 'u32'
 • 'subgroupMatrixStore(ptr<storage, array<i32>, AM>  ✗ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✗ , col_major: bool  ✓ , stride: S  ✓ )' where:
      ✗  'E' is 'i8'
      ✗  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✓  'S' is 'i32' or 'u32'
 • 'subgroupMatrixStore(ptr<storage, array<u32>, AM>  ✗ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✗ , col_major: bool  ✓ , stride: S  ✓ )' where:
      ✗  'E' is 'u8'
      ✗  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✓  'S' is 'i32' or 'u32'
 • 'subgroupMatrixStore(ptr<AS, array<i32, AC>, AM>  ✗ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✗ , col_major: bool  ✓ , stride: S  ✓ )' where:
      ✗  'E' is 'i8'
      ✓  'AS' is 'workgroup' or 'storage'
      ✗  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✓  'S' is 'i32' or 'u32'
 • 'subgroupMatrixStore(ptr<AS, array<u32, AC>, AM>  ✗ , offset: O  ✓ , subgroup_matrix<K, E, C, R>  ✗ , col_major: bool  ✓ , stride: S  ✓ )' where:
      ✗  'E' is 'u8'
      ✓  'AS' is 'workgroup' or 'storage'
      ✗  'AM' is 'write' or 'read_write'
      ✓  'O' is 'i32' or 'u32'
      ✓  'S' is 'i32' or 'u32'

  subgroupMatrixStore<read_write>(&v, offset, subgroup_matrix_result<f32, 8, 8>(), true, stride);
  ^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValSubgroupMatrixTest, Load_ColMajor_StrideNegative) {
    EXPECT_ERROR(
        R"(
enable chromium_experimental_subgroup_matrix;
@group(0) @binding(0) var<storage> in : array<u32>;
fn foo() {
  _ = subgroupMatrixLoad<subgroup_matrix_left<u32, 8, 16>, col_major>(&in, 0, -1);
})",
        R"(input.wgsl:5:79 error: the stride argument of subgroupMatrixLoad must be non-negative
  _ = subgroupMatrixLoad<subgroup_matrix_left<u32, 8, 16>, col_major>(&in, 0, -1);
                                                                              ^^
)");
}

TEST_F(ValSubgroupMatrixTest, Load_ColMajor_StrideLessThanMinStride_U32) {
    EXPECT_ERROR(
        R"(
enable chromium_experimental_subgroup_matrix;
@group(0) @binding(0) var<storage> in : array<u32>;
fn foo() {
  _ = subgroupMatrixLoad<subgroup_matrix_left<u32, 8, 16>, col_major>(&in, 0, 15);
})",
        R"(input.wgsl:5:79 error: the stride argument (15, 60 bytes) of subgroupMatrixLoad must be greater than the minimum stride (64 bytes)
  _ = subgroupMatrixLoad<subgroup_matrix_left<u32, 8, 16>, col_major>(&in, 0, 15);
                                                                              ^^
)");
}

TEST_F(ValSubgroupMatrixTest, Store_RowMajor_OffsetNegative) {
    EXPECT_ERROR(
        R"(
enable chromium_experimental_subgroup_matrix;
@group(0) @binding(0) var<storage, read_write> out : array<u32>;
fn foo(m : subgroup_matrix_result<u8, 8, 8>, stride: u32) {
  subgroupMatrixStore<row_major>(&out, -1, m, stride);
})",
        R"(input.wgsl:5:40 error: the offset argument of subgroupMatrixStore must be non-negative
  subgroupMatrixStore<row_major>(&out, -1, m, stride);
                                       ^^
)");
}

TEST_F(ValSubgroupMatrixTest, Store_RowMajor_StrideLessThanMinStride_U8) {
    EXPECT_ERROR(
        R"(
enable chromium_experimental_subgroup_matrix;
@group(0) @binding(0) var<storage, read_write> out : array<u32>;
fn foo(m : subgroup_matrix_result<u8, 8, 8>) {
  subgroupMatrixStore<row_major>(&out, 0, m, 1);
})",
        R"(input.wgsl:5:46 error: the stride argument (1, 4 bytes) of subgroupMatrixStore must be greater than the minimum stride (8 bytes)
  subgroupMatrixStore<row_major>(&out, 0, m, 1);
                                             ^
)");
}

TEST_F(ValSubgroupMatrixTest, Load_ColMajor_PointerTooSmall_F32) {
    EXPECT_ERROR(
        R"(
enable chromium_experimental_subgroup_matrix;
@group(0) @binding(0) var<storage> in : array<f32, 127>;
fn foo(offset: u32, stride: u32) {
  _ = subgroupMatrixLoad<subgroup_matrix_left<f32, 8, 16>, col_major>(&in, offset, stride);
})",
        R"(input.wgsl:5:7 error: the pointer operand of subgroupMatrixLoad is too small (508 bytes) for the matrix access (512 bytes)
  _ = subgroupMatrixLoad<subgroup_matrix_left<f32, 8, 16>, col_major>(&in, offset, stride);
      ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValSubgroupMatrixTest, Load_ColMajor_PointerTooSmall_F32_ConstOffset) {
    EXPECT_ERROR(
        R"(
enable chromium_experimental_subgroup_matrix;
@group(0) @binding(0) var<storage> in : array<f32, 128>;
fn foo(stride: u32) {
  _ = subgroupMatrixLoad<subgroup_matrix_left<f32, 8, 16>, col_major>(&in, 1, stride);
})",
        R"(input.wgsl:5:7 error: the pointer operand of subgroupMatrixLoad is too small (512 bytes) for the matrix access (516 bytes)
  _ = subgroupMatrixLoad<subgroup_matrix_left<f32, 8, 16>, col_major>(&in, 1, stride);
      ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValSubgroupMatrixTest, Store_RowMajor_PointerTooSmall_F16_ConstStride) {
    EXPECT_ERROR(
        R"(
enable f16;
enable chromium_experimental_subgroup_matrix;
@group(0) @binding(0) var<storage, read_write> out : array<f16, 64>;
fn foo(m : subgroup_matrix_right<f16, 8, 8>, offset: u32) {
  subgroupMatrixStore<row_major>(&out, offset, m, 9);
})",
        R"(input.wgsl:6:3 error: the pointer operand of subgroupMatrixStore is too small (128 bytes) for the matrix access (142 bytes)
  subgroupMatrixStore<row_major>(&out, offset, m, 9);
  ^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValSubgroupMatrixTest, Store_RowMajor_PointerTooSmall_U8_ConstOffsetAndStride) {
    EXPECT_ERROR(
        R"(
enable chromium_experimental_subgroup_matrix;
@group(0) @binding(0) var<storage, read_write> out : array<u32, 63>;
fn foo(m : subgroup_matrix_right<u8, 16, 8>) {
  subgroupMatrixStore<row_major>(&out, 5, m, 8);
})",
        R"(input.wgsl:5:3 error: the pointer operand of subgroupMatrixStore is too small (252 bytes) for the matrix access (260 bytes)
  subgroupMatrixStore<row_major>(&out, 5, m, 8);
  ^^^^^^^^^^^^^^^^^^^
)");
}

TEST_F(ValSubgroupMatrixTest, Load_RuntimeArray_Workgroup) {
    EXPECT_SUCCESS(R"(
enable chromium_experimental_subgroup_matrix;
var<workgroup> v : buffer<1024>;
fn foo(offset: u32, stride: u32) {
  let view = bufferView<array<u32>>(&v, 0);
  _ = subgroupMatrixLoad<subgroup_matrix_left<u32, 8, 8>, col_major>(view, offset, stride);
})");
}

TEST_F(ValSubgroupMatrixTest, Store_RuntimeArray_Workgroup) {
    EXPECT_SUCCESS(R"(
enable chromium_experimental_subgroup_matrix;
var<workgroup> v : buffer<1024>;
fn foo(m : subgroup_matrix_left<u32, 8, 8>, offset: u32, stride: u32) {
  let view = bufferArrayView<array<u32>>(&v, 0, 1024);
  subgroupMatrixStore<row_major>(view, offset, m, stride);
})");
}

}  // namespace
}  // namespace tint::wgsl::reader
