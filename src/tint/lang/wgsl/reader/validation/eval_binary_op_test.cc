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

using ValConstEvalTest = ValidationTest;

////////////////////////////////////////////////
// Short-Circuit Literal
////////////////////////////////////////////////

// NOTE: Cannot demonstrate short-circuiting an invalid literal as const eval of a literal does not
// fail.

TEST_F(ValConstEvalTest, ShortCircuit_And_Error_Literal) {
    // NOTE: This fails parsing rather than resolving, which is why we can't use the ProgramBuilder
    // for this test.
    EXPECT_ERROR(
        R"(
const one = 1;
const result = (one == 0) && (1111111111111111111111111111111i == 0);
)",
        R"(input.wgsl:3:31 error: value cannot be represented as 'i32'
const result = (one == 0) && (1111111111111111111111111111111i == 0);
                              ^
)");
}

TEST_F(ValConstEvalTest, ShortCircuit_Or_Error_Literal) {
    // NOTE: This fails parsing rather than resolving, which is why we can't use the ProgramBuilder
    // for this test.
    EXPECT_ERROR(R"(
const one = 1;
const result = (one == 1) || (1111111111111111111111111111111i == 0);
)",
                 R"(input.wgsl:3:31 error: value cannot be represented as 'i32'
const result = (one == 1) || (1111111111111111111111111111111i == 0);
                              ^
)");
}

////////////////////////////////////////////////
// Short-Circuit Nested
////////////////////////////////////////////////

using ValConstEvalTestShortCircuitSuccess = ValidationTestWithParam<std::tuple<std::string_view>>;
TEST_P(ValConstEvalTestShortCircuitSuccess, Test) {
    const std::string_view expr = std::get<0>(GetParam());

    EXPECT_SUCCESS(R"(
const one = 1;
const result = )" + std::string(expr) +
                   ";");
}
INSTANTIATE_TEST_SUITE_P(,
                         ValConstEvalTestShortCircuitSuccess,
                         testing::ValuesIn(std::vector<std::tuple<std::string_view>>{
                             // AND nested rhs
                             {"(one == 0) && ((one == 0) && ((2/0)==0))"},
                             {"(one == 1) && ((one == 0) && ((2/0)==0))"},
                             {"(one == 0) && ((one == 1) && ((2/0)==0))"},
                             // AND nested lhs
                             {"((one == 0) && ((2/0)==0)) && (one == 0)"},
                             {"((one == 0) && ((2/0)==0)) && (one == 1)"},
                             // OR nested rhs
                             {"(one == 1) || ((one == 1) || ((2/0)==0))"},
                             {"(one == 0) || ((one == 1) || ((2/0)==0))"},
                             {"(one == 1) || ((one == 0) || ((2/0)==0))"},
                             // OR nested lhs
                             {"((one == 1) || ((2/0)==0)) || (one == 1)"},
                             {"((one == 1) || ((2/0)==0)) || (one == 0)"},
                             // AND nested both sides
                             {"((one == 0) && ((2/0)==0)) && ((one == 0) && ((2/0)==0))"},
                             {"((one == 0) && ((2/0)==0)) && ((one == 1) && ((2/0)==0))"},
                             // OR nested both sides
                             {"((one == 1) || ((2/0)==0)) && ((one == 1) || ((2/0)==0))"},
                             // AND chained
                             {"(one == 0) && (one == 0) && ((2 / 0) == 0)"},
                             {"(one == 1) && (one == 0) && ((2 / 0) == 0)"},
                             {"(one == 0) && (one == 1) && ((2 / 0) == 0)"},
                             // OR chained
                             {"(one == 1) || (one == 1) || ((2 / 0) == 0)"},
                             {"(one == 0) || (one == 1) || ((2 / 0) == 0)"},
                             {"(one == 1) || (one == 0) || ((2 / 0) == 0)"},
                         }));

using ValConstEvalTestShortCircuitFailure =
    ValidationTestWithParam<std::tuple<std::string_view, std::string_view>>;
TEST_P(ValConstEvalTestShortCircuitFailure, Test) {
    const std::string_view expr = std::get<0>(GetParam());
    const std::string_view err = std::get<1>(GetParam());

    EXPECT_ERROR(
        R"(
const one = 1;
const result = )" +
            std::string(expr) + ";",
        err);
}
INSTANTIATE_TEST_SUITE_P(
    ,
    ValConstEvalTestShortCircuitFailure,
    testing::ValuesIn(std::vector<std::tuple<std::string_view, std::string_view>>{
        // AND nested rhs
        {"(one == 1) && ((one == 1) && ((2/0)==0))",
         R"(input.wgsl:3:47 error: integer division by zero is invalid
const result = (one == 1) && ((one == 1) && ((2/0)==0));
                                              ^^^
)"},
        // AND nested lhs
        {"((one == 1) && ((2/0)==0)) && (one == 0)",
         R"(input.wgsl:3:33 error: integer division by zero is invalid
const result = ((one == 1) && ((2/0)==0)) && (one == 0);
                                ^^^
)"},
        {"((one == 1) && ((2/0)==0)) && (one == 1)",
         R"(
input.wgsl:3:33 error: integer division by zero is invalid
const result = ((one == 1) && ((2/0)==0)) && (one == 1);
                                ^^^
)"},
        // OR nested rhs
        {"(one == 0) || ((one == 0) || ((2/0)==0))",
         R"(
input.wgsl:3:47 error: integer division by zero is invalid
const result = (one == 0) || ((one == 0) || ((2/0)==0));
                                              ^^^
)"},
        // OR nested lhs
        {"((one == 0) || ((2/0)==0)) || (one == 1)",
         R"(
input.wgsl:3:33 error: integer division by zero is invalid
const result = ((one == 0) || ((2/0)==0)) || (one == 1);
                                ^^^
)"},
        {"((one == 0) || ((2/0)==0)) || (one == 0)",
         R"(
input.wgsl:3:33 error: integer division by zero is invalid
const result = ((one == 0) || ((2/0)==0)) || (one == 0);
                                ^^^
)"},
        // AND nested both sides
        {"((one == 1) && ((2/0)==0)) && ((one == 0) && ((2/0)==0))",
         R"(
input.wgsl:3:33 error: integer division by zero is invalid
const result = ((one == 1) && ((2/0)==0)) && ((one == 0) && ((2/0)==0));
                                ^^^
)"},
        {"((one == 1) && ((2/0)==0)) && ((one == 1) && ((2/0)==0))",
         R"(
input.wgsl:3:33 error: integer division by zero is invalid
const result = ((one == 1) && ((2/0)==0)) && ((one == 1) && ((2/0)==0));
                                ^^^
)"},
        {"((one == 0) || ((2/0)==0)) && ((one == 1) || ((2/0)==0))",
         R"(
input.wgsl:3:33 error: integer division by zero is invalid
const result = ((one == 0) || ((2/0)==0)) && ((one == 1) || ((2/0)==0));
                                ^^^
)"},
        {"((one == 0) || ((2/0)==0)) && ((one == 0) || ((2/0)==0))",
         R"(
input.wgsl:3:33 error: integer division by zero is invalid
const result = ((one == 0) || ((2/0)==0)) && ((one == 0) || ((2/0)==0));
                                ^^^
)"},
        // AND chained
        {"(one == 1) && (one == 1) && ((2 / 0) == 0)",
         R"(
input.wgsl:3:46 error: integer division by zero is invalid
const result = (one == 1) && (one == 1) && ((2 / 0) == 0);
                                             ^^^^^
)"},
        // OR chained
        {"(one == 0) || (one == 0) || ((2 / 0) == 0)",
         R"(
input.wgsl:3:46 error: integer division by zero is invalid
const result = (one == 0) || (one == 0) || ((2 / 0) == 0);
                                             ^^^^^
)"},
    }));

}  // namespace
}  // namespace tint::wgsl::reader
