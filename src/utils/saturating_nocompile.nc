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

#include <cstdint>
#include <tuple>

#include "src/utils/saturating.h"

namespace dawn {

// Tests that Saturating rejects signed, bool, and narrow (< unsigned int) types.
void TestSaturatingUnsupportedTypes() {
    std::ignore = Saturating<int32_t>{0};   // expected-error {{constraints not satisfied for class template 'Saturating'}}
    std::ignore = Saturating<bool>{false};  // expected-error {{constraints not satisfied for class template 'Saturating'}}
    std::ignore = Saturating<uint8_t>{0};   // expected-error {{constraints not satisfied for class template 'Saturating'}}
    std::ignore = Saturating<uint16_t>{0};  // expected-error {{constraints not satisfied for class template 'Saturating'}}
}

// Tests that exiting dawn::Saturating<T> requires an explicit conversion (while entering is
// implicit).
void TestSaturatingExplicitExitConversion() {
    Saturating<uint32_t> ok = 1u;                 // Control case (implicit entry).
    std::ignore = uint32_t{ok};                   // Control case (explicit exit).
    [[maybe_unused]] uint32_t badOut = ok;        // expected-error {{no viable conversion from 'Saturating<uint32_t>'}}
    [[maybe_unused]] uint32_t badExpr = ok + 1u;  // expected-error {{no viable conversion from 'Saturating<unsigned int>' to 'uint32_t'}}
}

// Tests that CTAD is disallowed so the arithmetic width is always explicit.
void TestSaturatingNoCTAD() {
    std::ignore = Saturating{1u};  // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'Saturating'}}
    std::ignore = Saturating(1u);  // expected-error {{no viable constructor or deduction guide for deduction of template arguments of 'Saturating'}}
}

}  // namespace dawn
