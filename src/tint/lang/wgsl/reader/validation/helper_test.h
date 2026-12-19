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

#ifndef SRC_TINT_LANG_WGSL_READER_VALIDATION_HELPER_TEST_H_
#define SRC_TINT_LANG_WGSL_READER_VALIDATION_HELPER_TEST_H_

#include <string_view>

#include "gtest/gtest.h"
#include "src/tint/lang/wgsl/allowed_features.h"

#define EXPECT_ERROR(in, err)         \
    SCOPED_TRACE("called from here"); \
    ExpectError((in), (err))

#define EXPECT_SUCCESS(in)            \
    SCOPED_TRACE("called from here"); \
    ExpectSuccess((in))

namespace tint::wgsl::reader {

/// Helper class for testing
class TestHelper {
  public:
    /// Constructor
    TestHelper();

    /// Destructor
    ~TestHelper();

    /// Run `wgsl` through the whole WGSL frontend, and check that it fails with `error`.
    void ExpectError(std::string_view wgsl,
                     std::string_view error,
                     wgsl::AllowedFeatures allowed_features = wgsl::AllowedFeatures::Everything());

    /// Run `wgsl` through the whole WGSL frontend, and check that does not produce an error.
    void ExpectSuccess(std::string_view wgsl);
};

class ValidationTest : public TestHelper, public testing::Test {};

template <typename T>
class ValidationTestWithParam : public TestHelper, public testing::TestWithParam<T> {};

}  // namespace tint::wgsl::reader

#endif  // SRC_TINT_LANG_WGSL_READER_VALIDATION_HELPER_TEST_H_
