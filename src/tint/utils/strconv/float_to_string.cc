// Copyright 2020 The Dawn & Tint Authors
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

#include "src/tint/utils/strconv/float_to_string.h"

#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <iomanip>
#include <limits>
#include <memory>
#include <string_view>

#include "src/tint/utils/ice/ice.h"
#include "src/tint/utils/memory/bitcast.h"
#include "src/tint/utils/strconv/parse_num.h"
#include "src/tint/utils/text/string_stream.h"
#include "src/utils/compiler.h"

// Apple's libc++ makes the floating-point std::to_chars() unavailable when targeting OS versions
// before macOS 13.3 and iOS 16.3, even behind a runtime availability check.
#if defined(_LIBCPP_AVAILABILITY_HAS_NO_TO_CHARS_FLOATING_POINT) || \
    (defined(_LIBCPP_AVAILABILITY_HAS_TO_CHARS_FLOATING_POINT) &&   \
     !_LIBCPP_AVAILABILITY_HAS_TO_CHARS_FLOATING_POINT)
#define TINT_HAS_FLOAT_TO_CHARS 0
#else
#define TINT_HAS_FLOAT_TO_CHARS 1
#endif

namespace tint::strconv {

namespace {

template <typename T>
struct Traits;

template <>
struct Traits<float> {
    using uint_t = uint32_t;
    static constexpr int kExponentBias = 127;
    static constexpr uint_t kExponentMask = 0x7f800000;
    static constexpr uint_t kMantissaMask = 0x007fffff;
    static constexpr uint_t kSignMask = 0x80000000;
    static constexpr int kMantissaBits = 23;
};

template <>
struct Traits<double> {
    using uint_t = uint64_t;
    static constexpr int kExponentBias = 1023;
    static constexpr uint_t kExponentMask = 0x7ff0000000000000;
    static constexpr uint_t kMantissaMask = 0x000fffffffffffff;
    static constexpr uint_t kSignMask = 0x8000000000000000;
    static constexpr int kMantissaBits = 52;
};

#if TINT_HAS_FLOAT_TO_CHARS

/// The number of decimals that StringStream prints in fixed-point.
constexpr int kFixedPointDecimals = 20;

/// 2 to the power of kFixedPointDecimals.
constexpr double kFixedPointScale = static_cast<double>(uint64_t{1} << kFixedPointDecimals);

/// StringStream only prints in fixed-point if the text is shorter than this.
constexpr size_t kFixedPointLengthLimit = 45;

/// The most characters that a finite double needs in fixed-point: a sign, 309 integer digits, the
/// decimal point and the decimals.
constexpr int kMaxFixedPointChars =
    1 + (std::numeric_limits<double>::max_exponent10 + 1) + 1 + kFixedPointDecimals;

/// The size of the buffer that a value is printed into.
constexpr int kBufferSize = 400;
static_assert(kBufferSize >= kMaxFixedPointChars);

/// @returns true if @p str, which is @p value printed in fixed-point with kFixedPointDecimals
/// decimals, parses back as @p value
template <typename F>
bool ParsesBackAs(std::string_view str, F value) {
    // Parsing is slow, so first check whether the value has at most kFixedPointDecimals fractional
    // bits. If it does, the decimals are exact and parse back as the value. Scaling by
    // kFixedPointScale is exact, and a value that overflows to infinity is an integer.
    const double scaled = static_cast<double>(value) * kFixedPointScale;
    if (std::equal_to<double>()(scaled, std::trunc(scaled))) {
        return true;
    }
    // Parse as a double, as StringStream does.
    auto parsed = ParseDouble(str);
    return parsed == Success && std::equal_to<F>()(static_cast<F>(parsed.Get()), value);
}

/// Appends the finite value @p value to @p out, with the same text that StringStream prints for it,
/// but without using iostreams.
/// StringStream prints the value in fixed-point with kFixedPointDecimals decimals and trailing
/// zeros removed, if that parses back as the value and is shorter than kFixedPointLengthLimit
/// characters. Otherwise it prints the value with max_digits10 significant digits, in printf's %g
/// style. std::to_chars() with a precision produces the same text as printf.
template <typename F>
void AppendFinite(std::string& out, F value) {
    // StringStream prints a float as a double.
    const auto d = static_cast<double>(value);

    std::array<char, kBufferSize> buf{};

    // Print the value in fixed-point, and use that if it parses back as the value and is not too
    // long.
    auto fixed = std::to_chars(buf.data(), std::to_address(buf.end()), d, std::chars_format::fixed,
                               kFixedPointDecimals);
    std::string_view str(buf.begin(), buf.end());
    str = str.substr(0, static_cast<size_t>(fixed.ptr - buf.data()));
    if (ParsesBackAs(str, value)) {
        // Remove trailing zeros, but keep at least one digit after the decimal point.
        while (str.size() >= 2 && str.back() == '0' && str[str.size() - 2] != '.') {
            str.remove_suffix(1);
        }
        // The lowest float needs 42 characters in fixed-point. Doubles can need over 300, so the
        // limit stops those from cluttering the output.
        if (str.size() < kFixedPointLengthLimit) {
            out += str;
            return;
        }
    }

    // Otherwise, print the value with enough significant digits to parse back as the value.
    auto general = std::to_chars(buf.data(), std::to_address(buf.end()), d,
                                 std::chars_format::general, std::numeric_limits<F>::max_digits10);
    out.append(buf.data(), static_cast<size_t>(general.ptr - buf.data()));
}

#endif  // TINT_HAS_FLOAT_TO_CHARS

template <typename F>
std::string ToString(F f) {
#if TINT_HAS_FLOAT_TO_CHARS
    if (std::isfinite(f)) {
        std::string out;
        AppendFinite(out, f);
        return out;
    }
#endif
    StringStream s;
    s << f;
    return s.str();
}

template <typename F>
std::string ToBitPreservingString(F f) {
    using T = Traits<F>;
    using uint_t = typename T::uint_t;

#if TINT_HAS_FLOAT_TO_CHARS
    // Zero and normal values: the sign, then the magnitude as ToString() prints it.
    const int fp_class = std::fpclassify(f);
    if (fp_class == FP_ZERO || fp_class == FP_NORMAL) {
        std::string out;
        auto bits = tint::Bitcast<uint_t>(f);
        if (bits & T::kSignMask) {
            out += '-';
            bits &= ~T::kSignMask;
        }
        AppendFinite(out, tint::Bitcast<F>(bits));
        return out;
    }
#endif

    // For the NaN case, avoid handling the number as a floating point value.
    // Some machines will modify the top bit in the mantissa of a NaN.

    std::stringstream ss;

    typename T::uint_t float_bits = 0u;
    static_assert(sizeof(float_bits) == sizeof(f));
    float_bits = tint::Bitcast<typename T::uint_t>(f);

    // Handle the sign.
    if (float_bits & T::kSignMask) {
        // If `f` is -0.0 print -0.0.
        ss << '-';
        // Strip sign bit.
        float_bits = float_bits & (~T::kSignMask);
    }

    switch (std::fpclassify(f)) {
        case FP_ZERO:
        case FP_NORMAL:
            f = tint::Bitcast<F>(float_bits);
            ss << ToString(f);
            break;

        default: {
            // Infinity, NaN, and Subnormal
            // TODO(dneto): It's unclear how Infinity and NaN should be handled.
            // See https://github.com/gpuweb/gpuweb/issues/1769

            // std::hexfloat prints 'nan' and 'inf' instead of an explicit representation like we
            // want. Split it out manually.
            int mantissa_nibbles = (T::kMantissaBits + 3) / 4;

            const int biased_exponent =
                static_cast<int>((float_bits & T::kExponentMask) >> T::kMantissaBits);
            int exponent = biased_exponent - T::kExponentBias;
            uint_t mantissa = float_bits & T::kMantissaMask;

            ss << "0x";

            if (exponent == T::kExponentBias + 1) {
                if (mantissa == 0) {
                    //  Infinity case.
                    ss << "1p+" << exponent;
                } else {
                    // NaN case.
                    // Emit the mantissa bits as if they are left-justified after the binary point.
                    // This is what SPIRV-Tools hex float emitter does, and it's a justifiable
                    // choice independent of the bit width of the mantissa.
                    mantissa <<= (4 - (T::kMantissaBits % 4));
                    // Remove trailing zeroes, for tidiness.
                    while (0 == (0xf & mantissa)) {
                        mantissa >>= 4;
                        mantissa_nibbles--;
                    }
                    ss << "1." << std::hex << std::setfill('0') << std::setw(mantissa_nibbles)
                       << mantissa << "p+" << std::dec << exponent;
                }
            } else {
                // Subnormal, and not zero.
                TINT_ASSERT(mantissa != 0);
                const auto kTopBit = static_cast<uint_t>(1u) << T::kMantissaBits;

                // Shift left until we get 1.x
                while (0 == (kTopBit & mantissa)) {
                    mantissa <<= 1;
                    exponent--;
                }
                // Emit the leading 1, and remove it from the mantissa.
                ss << "1";
                mantissa = mantissa ^ kTopBit;
                exponent++;

                // Left-justify mantissa to whole nibble.
                mantissa <<= (4 - (T::kMantissaBits % 4));

                // Emit the fractional part.
                if (mantissa) {
                    // Remove trailing zeroes, for tidiness
                    while (0 == (0xf & mantissa)) {
                        mantissa >>= 4;
                        mantissa_nibbles--;
                    }
                    ss << "." << std::hex << std::setfill('0') << std::setw(mantissa_nibbles)
                       << mantissa;
                }
                // Emit the exponent
                ss << "p" << std::showpos << std::dec << exponent;
            }
        }
    }
    return ss.str();
}

}  // namespace

std::string FloatToString(float f) {
    return ToString(f);
}

std::string FloatToBitPreservingString(float f) {
    return ToBitPreservingString(f);
}

std::string DoubleToBitPreservingString(double f) {
    return ToBitPreservingString(f);
}

}  // namespace tint::strconv
