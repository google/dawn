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

#ifdef UNSAFE_BUFFERS_BUILD
// TODO(crbug.com/40285824): Remove this and convert code to safer constructs.
#pragma allow_unsafe_buffers
#endif

#include <algorithm>
#include <array>
#include <iostream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "absl/strings/str_format.h"
#include "gtest/gtest.h"
#include "partition_alloc/pointers/raw_ptr.h"
#include "src/dawn/common/Math.h"
#include "src/dawn/tests/DawnTest.h"
#include "src/dawn/utils/WGPUHelpers.h"
#include "src/utils/span.h"

namespace dawn {
namespace {

using ::testing::HasSubstr;

constexpr bool Is8Bit(wgpu::SubgroupMatrixComponentType c) {
    return c == wgpu::SubgroupMatrixComponentType::U8 || c == wgpu::SubgroupMatrixComponentType::I8;
}

const char* ComponentTypeToWgslType(wgpu::SubgroupMatrixComponentType c) {
    switch (c) {
        case wgpu::SubgroupMatrixComponentType::F32:
            return "f32";
        case wgpu::SubgroupMatrixComponentType::F16:
            return "f16";
        case wgpu::SubgroupMatrixComponentType::U32:
            return "u32";
        case wgpu::SubgroupMatrixComponentType::I32:
            return "i32";
        case wgpu::SubgroupMatrixComponentType::U8:
            return "u8";
        case wgpu::SubgroupMatrixComponentType::I8:
            return "i8";
        case wgpu::SubgroupMatrixComponentType::Bf16:
            return "bf16";
        case wgpu::SubgroupMatrixComponentType::F8_e4m3:
            return "f8<e4m3>";
        case wgpu::SubgroupMatrixComponentType::F8_e5m2:
            return "f8<e5m2>";
    }
    return "<invalid>";
}

const char* ComponentTypeToScalarShaderType(wgpu::SubgroupMatrixComponentType c) {
    switch (c) {
        case wgpu::SubgroupMatrixComponentType::F32:
        case wgpu::SubgroupMatrixComponentType::Bf16:
        case wgpu::SubgroupMatrixComponentType::F8_e4m3:
        case wgpu::SubgroupMatrixComponentType::F8_e5m2:
            return "f32";
        case wgpu::SubgroupMatrixComponentType::F16:
            return "f16";
        case wgpu::SubgroupMatrixComponentType::U32:
        case wgpu::SubgroupMatrixComponentType::U8:
            return "u32";
        case wgpu::SubgroupMatrixComponentType::I32:
        case wgpu::SubgroupMatrixComponentType::I8:
            return "i32";
    }
    return "<invalid>";
}

uint32_t ComponentTypeToByteSize(wgpu::SubgroupMatrixComponentType c) {
    switch (c) {
        case wgpu::SubgroupMatrixComponentType::F32:
        case wgpu::SubgroupMatrixComponentType::U32:
        case wgpu::SubgroupMatrixComponentType::I32:
            return 4;
        case wgpu::SubgroupMatrixComponentType::F16:
        case wgpu::SubgroupMatrixComponentType::Bf16:
            return 2;
        case wgpu::SubgroupMatrixComponentType::U8:
        case wgpu::SubgroupMatrixComponentType::I8:
        case wgpu::SubgroupMatrixComponentType::F8_e4m3:
        case wgpu::SubgroupMatrixComponentType::F8_e5m2:
            return 1;
    }
    return 0;
}

bool IsFloatComponentType(wgpu::SubgroupMatrixComponentType c) {
    switch (c) {
        case wgpu::SubgroupMatrixComponentType::F32:
        case wgpu::SubgroupMatrixComponentType::F16:
        case wgpu::SubgroupMatrixComponentType::Bf16:
        case wgpu::SubgroupMatrixComponentType::F8_e4m3:
        case wgpu::SubgroupMatrixComponentType::F8_e5m2:
            return true;
        case wgpu::SubgroupMatrixComponentType::U32:
        case wgpu::SubgroupMatrixComponentType::I32:
        case wgpu::SubgroupMatrixComponentType::U8:
        case wgpu::SubgroupMatrixComponentType::I8:
            return false;
    }
    return false;
}

std::ostream& operator<<(std::ostream& o, const wgpu::SubgroupMatrixConfig& config) {
    o << config.M << "x" << config.N << "x" << config.K << " "
      << ComponentTypeToWgslType(config.componentType) << " -> "
      << ComponentTypeToWgslType(config.resultComponentType) << " [" << config.minSubgroupSize
      << ", " << config.maxSubgroupSize << "]";
    return o;
}

std::string ConfigToString(const wgpu::SubgroupMatrixConfig& config) {
    std::ostringstream o;
    o << config;
    return o.str();
}

/// A Matrix object holds the data and layout of a single matrix.
/// Provides helper functions to get and set values in different formats and to fill the matrix with
/// interesting values.
struct Matrix {
    Matrix(uint32_t c, uint32_t r, wgpu::SubgroupMatrixComponentType ct, bool colmajor)
        : cols(c),
          rows(r),
          component_type(ct),
          column_major(colmajor),
          data(new uint8_t[TotalByteSize()]) {}
    Matrix(const Matrix& other)
        : Matrix(other.cols, other.rows, other.component_type, other.column_major) {
        memcpy(data, other.data, TotalByteSize());
    }
    Matrix(uint32_t c,
           uint32_t r,
           wgpu::SubgroupMatrixComponentType ct,
           bool colmajor,
           Span<const std::byte> bytes)
        : Matrix(c, r, ct, colmajor) {
        DAWN_ASSERT(bytes.size() == TotalByteSize());
        memcpy(data, bytes.data(), bytes.size());
    }
    ~Matrix() { delete[] data; }

    Matrix& operator=(const Matrix&) = delete;

    uint32_t TotalByteSize() const { return cols * rows * ComponentTypeToByteSize(component_type); }

    uint32_t ElementIndex(uint32_t c, uint32_t r) const {
        return column_major ? (c * rows + r) : (c + r * cols);
    }

    void Fill(uint32_t value_offset = 0) {
        // Pick values that should not cause precision issues for small matrix multiplies.
        // Rotate through an odd number of values to catch bugs with majorness and strides.
        constexpr auto kNumValues = 9;
        constexpr std::array<float, kNumValues> kFloatValues = {
            -1.0, -0.75, -0.5, -0.25, 0, 0.25, 0.5, 0.75, 1.0,
        };
        constexpr std::array<int32_t, kNumValues> kSIntValues = {
            -43, -32, -21, -10, 0, 10, 21, 32, 43,
        };
        constexpr std::array<uint32_t, kNumValues> kUIntValues = {
            0, 1, 2, 3, 11, 23, 37, 71, 101,
        };
        for (uint32_t r = 0; r < rows; r++) {
            for (uint32_t c = 0; c < cols; c++) {
                uint32_t index = (value_offset + (c + r * cols)) % kNumValues;
                switch (component_type) {
                    case wgpu::SubgroupMatrixComponentType::F16:
                    case wgpu::SubgroupMatrixComponentType::F32:
                    case wgpu::SubgroupMatrixComponentType::Bf16:
                    case wgpu::SubgroupMatrixComponentType::F8_e4m3:
                    case wgpu::SubgroupMatrixComponentType::F8_e5m2:
                        SetFloat(kFloatValues[index], c, r);
                        break;
                    case wgpu::SubgroupMatrixComponentType::I32:
                    case wgpu::SubgroupMatrixComponentType::I8:
                        SetInt(kSIntValues[index], c, r);
                        break;
                    case wgpu::SubgroupMatrixComponentType::U32:
                    case wgpu::SubgroupMatrixComponentType::U8:
                        SetInt(kUIntValues[index], c, r);
                        break;
                }
            }
        }
    }

    void FillWithZero() { memset(data, 0, TotalByteSize()); }

    int64_t GetInt(uint32_t c, uint32_t r) const {
        switch (component_type) {
            case wgpu::SubgroupMatrixComponentType::U32:
                return GetValue<uint32_t>(c, r);
            case wgpu::SubgroupMatrixComponentType::I32:
                return GetValue<int32_t>(c, r);
            case wgpu::SubgroupMatrixComponentType::U8:
                return GetValue<uint8_t>(c, r);
            case wgpu::SubgroupMatrixComponentType::I8:
                return GetValue<int8_t>(c, r);
            case wgpu::SubgroupMatrixComponentType::F32:
            case wgpu::SubgroupMatrixComponentType::F16:
            case wgpu::SubgroupMatrixComponentType::Bf16:
            case wgpu::SubgroupMatrixComponentType::F8_e4m3:
            case wgpu::SubgroupMatrixComponentType::F8_e5m2:
                break;
        }
        abort();
    }

    float GetFloat(uint32_t c, uint32_t r) const {
        switch (component_type) {
            case wgpu::SubgroupMatrixComponentType::F32:
                return GetValue<float>(c, r);
            case wgpu::SubgroupMatrixComponentType::F16:
                return Float16ToFloat32(GetValue<uint16_t>(c, r));
            case wgpu::SubgroupMatrixComponentType::Bf16:
                return BFloat16ToFloat32(GetValue<uint16_t>(c, r));
            case wgpu::SubgroupMatrixComponentType::F8_e4m3:
            case wgpu::SubgroupMatrixComponentType::F8_e5m2:
                // TODO(583490405): implement this.
                break;
            case wgpu::SubgroupMatrixComponentType::U32:
            case wgpu::SubgroupMatrixComponentType::I32:
            case wgpu::SubgroupMatrixComponentType::U8:
            case wgpu::SubgroupMatrixComponentType::I8:
                break;
        }
        abort();
    }

    void SetInt(int64_t value, uint32_t c, uint32_t r) {
        switch (component_type) {
            case wgpu::SubgroupMatrixComponentType::U32:
                SetValue(static_cast<uint32_t>(value), c, r);
                return;
            case wgpu::SubgroupMatrixComponentType::I32:
                SetValue(static_cast<int32_t>(value), c, r);
                return;
            case wgpu::SubgroupMatrixComponentType::U8:
                SetValue(static_cast<uint8_t>(value), c, r);
                return;
            case wgpu::SubgroupMatrixComponentType::I8:
                SetValue(static_cast<int8_t>(value), c, r);
                return;
            case wgpu::SubgroupMatrixComponentType::F32:
            case wgpu::SubgroupMatrixComponentType::F16:
            case wgpu::SubgroupMatrixComponentType::Bf16:
            case wgpu::SubgroupMatrixComponentType::F8_e4m3:
            case wgpu::SubgroupMatrixComponentType::F8_e5m2:
                break;
        }
        abort();
    }

    void SetFloat(float value, uint32_t c, uint32_t r) {
        switch (component_type) {
            case wgpu::SubgroupMatrixComponentType::F32:
                SetValue(value, c, r);
                return;
            case wgpu::SubgroupMatrixComponentType::F16:
                SetValue(Float32ToFloat16(value), c, r);
                return;
            case wgpu::SubgroupMatrixComponentType::Bf16:
                SetValue(Float32ToBFloat16(value), c, r);
                return;
            case wgpu::SubgroupMatrixComponentType::F8_e4m3:
            case wgpu::SubgroupMatrixComponentType::F8_e5m2:
                // TODO(583490405): implement this.
                break;
            case wgpu::SubgroupMatrixComponentType::U32:
            case wgpu::SubgroupMatrixComponentType::I32:
            case wgpu::SubgroupMatrixComponentType::U8:
            case wgpu::SubgroupMatrixComponentType::I8:
                break;
        }
        abort();
    }

    uint32_t GetRawBits(uint32_t c, uint32_t r) const {
        switch (component_type) {
            case wgpu::SubgroupMatrixComponentType::F32:
            case wgpu::SubgroupMatrixComponentType::U32:
            case wgpu::SubgroupMatrixComponentType::I32:
                return GetValue<uint32_t>(c, r);
            case wgpu::SubgroupMatrixComponentType::F16:
            case wgpu::SubgroupMatrixComponentType::Bf16:
                return GetValue<uint16_t>(c, r);
            case wgpu::SubgroupMatrixComponentType::U8:
            case wgpu::SubgroupMatrixComponentType::I8:
            case wgpu::SubgroupMatrixComponentType::F8_e4m3:
            case wgpu::SubgroupMatrixComponentType::F8_e5m2:
                return GetValue<uint8_t>(c, r);
        }
        DAWN_UNREACHABLE();
    }

    std::string FormatValue(uint32_t c, uint32_t r, bool withHex = false) const {
        switch (component_type) {
            case wgpu::SubgroupMatrixComponentType::F32: {
                float val = GetValue<float>(c, r);
                uint32_t bits = GetValue<uint32_t>(c, r);
                return withHex ? absl::StrFormat("%.9g (0x%08X)", val, bits)
                               : absl::StrFormat("%.9g", val);
            }
            case wgpu::SubgroupMatrixComponentType::F16: {
                uint16_t bits = GetValue<uint16_t>(c, r);
                std::string valStr;
                if (IsFloat16NaN(bits)) {
                    valStr = "nan";
                } else if ((bits & 0x7FFFu) == 0x7C00u) {
                    valStr = (bits & 0x8000u) ? "-inf" : "inf";
                } else {
                    valStr = absl::StrFormat("%.9g", Float16ToFloat32(bits));
                }
                return withHex ? absl::StrFormat("%s (0x%04X)", valStr, bits) : valStr;
            }
            case wgpu::SubgroupMatrixComponentType::Bf16: {
                uint16_t bits = GetValue<uint16_t>(c, r);
                float val = BFloat16ToFloat32(bits);
                return withHex ? absl::StrFormat("%.9g (0x%04X)", val, bits)
                               : absl::StrFormat("%.9g", val);
            }
            case wgpu::SubgroupMatrixComponentType::U32: {
                uint32_t val = GetValue<uint32_t>(c, r);
                return withHex ? absl::StrFormat("%u (0x%08X)", val, val)
                               : absl::StrFormat("%u", val);
            }
            case wgpu::SubgroupMatrixComponentType::I32: {
                int32_t val = GetValue<int32_t>(c, r);
                return withHex ? absl::StrFormat("%d (0x%08X)", val, static_cast<uint32_t>(val))
                               : absl::StrFormat("%d", val);
            }
            case wgpu::SubgroupMatrixComponentType::U8: {
                uint8_t val = GetValue<uint8_t>(c, r);
                return withHex ? absl::StrFormat("%u (0x%02X)", val, val)
                               : absl::StrFormat("%u", val);
            }
            case wgpu::SubgroupMatrixComponentType::I8: {
                int8_t val = GetValue<int8_t>(c, r);
                return withHex ? absl::StrFormat("%d (0x%02X)", val, static_cast<uint8_t>(val))
                               : absl::StrFormat("%d", val);
            }
            case wgpu::SubgroupMatrixComponentType::F8_e4m3:
            case wgpu::SubgroupMatrixComponentType::F8_e5m2: {
                uint8_t bits = GetValue<uint8_t>(c, r);
                return absl::StrFormat("0x%02X", bits);
            }
        }
        DAWN_UNREACHABLE();
    }

    const uint32_t cols;
    const uint32_t rows;
    const wgpu::SubgroupMatrixComponentType component_type;
    const bool column_major;
    // TODO(crbug.com/485825675): Investigate why this pointer is dangling.
    const raw_ptr<uint8_t, DanglingUntriaged | AllowPtrArithmetic> data = nullptr;

  private:
    template <typename T>
    T GetValue(uint32_t c, uint32_t r) const {
        T value;
        memcpy(&value, data + ElementIndex(c, r) * sizeof(T), sizeof(T));
        return value;
    }

    template <typename T>
    void SetValue(T value, uint32_t c, uint32_t r) {
        memcpy(data + ElementIndex(c, r) * sizeof(T), &value, sizeof(T));
    }
};

class ExpectMatrixEq : public detail::Expectation {
  public:
    explicit ExpectMatrixEq(const Matrix& expected) : mExpected(expected) {}

    testing::AssertionResult Check(Span<const std::byte> data) override {
        DAWN_ASSERT(data.size() == mExpected.TotalByteSize());
        if (memcmp(data.data(), mExpected.data, mExpected.TotalByteSize()) == 0) {
            return testing::AssertionSuccess();
        }

        Matrix actual(mExpected.cols, mExpected.rows, mExpected.component_type,
                      mExpected.column_major, data);

        bool foundFirst = false;
        uint32_t firstRow = 0;
        uint32_t firstCol = 0;
        uint32_t mismatchCount = 0;
        for (uint32_t r = 0; r < mExpected.rows; ++r) {
            for (uint32_t c = 0; c < mExpected.cols; ++c) {
                if (mExpected.GetRawBits(c, r) != actual.GetRawBits(c, r)) {
                    if (!foundFirst) {
                        foundFirst = true;
                        firstRow = r;
                        firstCol = c;
                    }
                    ++mismatchCount;
                }
            }
        }
        DAWN_ASSERT(foundFirst);

        const uint32_t totalElements = mExpected.cols * mExpected.rows;
        testing::AssertionResult result =
            testing::AssertionFailure()
            << "Expected matrix[r=" << firstRow << ", c=" << firstCol << "] (index "
            << mExpected.ElementIndex(firstCol, firstRow) << ", "
            << (mExpected.column_major ? "col-major" : "row-major") << ", " << mExpected.rows
            << " rows x " << mExpected.cols << " cols, "
            << ComponentTypeToWgslType(mExpected.component_type) << ") to be "
            << mExpected.FormatValue(firstCol, firstRow, /*withHex=*/true) << ", actual "
            << actual.FormatValue(firstCol, firstRow, /*withHex=*/true) << " (" << mismatchCount
            << "/" << totalElements << " elements mismatched)\n";

        if (totalElements <= 1024) {
            std::vector<std::string> expectedStrs;
            std::vector<std::string> actualStrs;
            expectedStrs.reserve(totalElements);
            actualStrs.reserve(totalElements);
            size_t maxWidth = 0;
            for (uint32_t r = 0; r < mExpected.rows; ++r) {
                for (uint32_t c = 0; c < mExpected.cols; ++c) {
                    expectedStrs.push_back(mExpected.FormatValue(c, r));
                    actualStrs.push_back(actual.FormatValue(c, r));
                    maxWidth = std::max(maxWidth, expectedStrs.back().size());
                    maxWidth = std::max(maxWidth, actualStrs.back().size());
                }
            }

            auto printMatrix = [&](const std::vector<std::string>& strs) {
                for (uint32_t r = 0; r < mExpected.rows; ++r) {
                    result << absl::StrFormat("row %2u:", r);
                    for (uint32_t c = 0; c < mExpected.cols; ++c) {
                        const std::string& s = strs[r * mExpected.cols + c];
                        result << " " << std::string(maxWidth - s.size(), ' ') << s;
                    }
                    result << "\n";
                }
            };

            result << "Expected:\n";
            printMatrix(expectedStrs);
            result << "Actual:\n";
            printMatrix(actualStrs);
        }

        return result;
    }

  private:
    Matrix mExpected;
};

#define EXPECT_MATRIX_EQ(expected, buffer, offset) \
    EXPECT_BUFFER(buffer, offset, (expected).TotalByteSize(), new ExpectMatrixEq(expected))

template <typename T>
void GenerateReferenceMatrixMultiplyInner(Matrix& expected,
                                          const Matrix& lhs,
                                          const Matrix& rhs,
                                          const Matrix& acc,
                                          uint32_t kBlockSize) {
    constexpr uint32_t kMaxBlockSize = 64;

    // Loop over blocks of the result.
    for (uint32_t r_blk = 0; r_blk < expected.rows; r_blk += kMaxBlockSize) {
        for (uint32_t c_blk = 0; c_blk < expected.cols; c_blk += kMaxBlockSize) {
            const uint32_t r_blk_size = std::min(kMaxBlockSize, expected.rows - r_blk);
            const uint32_t c_blk_size = std::min(kMaxBlockSize, expected.cols - c_blk);

            // Initialize block with accumulator values.
            T ref[kMaxBlockSize][kMaxBlockSize];
            for (uint32_t r = 0; r < r_blk_size; r++) {
                for (uint32_t c = 0; c < c_blk_size; c++) {
                    if constexpr (std::is_same_v<T, float>) {
                        ref[r][c] = acc.GetFloat(c_blk + c, r_blk + r);
                    } else {
                        ref[r][c] = acc.GetInt(c_blk + c, r_blk + r);
                    }
                }
            }

            // Inner loop within the block.
            for (uint32_t k_blk = 0; k_blk < lhs.cols; k_blk += kBlockSize) {
                T block_result[kMaxBlockSize][kMaxBlockSize] = {};
                for (uint32_t k = k_blk; k < k_blk + kBlockSize; k++) {
                    // Load a row of the RHS matrix.
                    T rhs_row[kMaxBlockSize];
                    for (uint32_t c = 0; c < c_blk_size; c++) {
                        if constexpr (std::is_same_v<T, float>) {
                            rhs_row[c] = rhs.GetFloat(c_blk + c, k);
                        } else {
                            rhs_row[c] = rhs.GetInt(c_blk + c, k);
                        }
                    }

                    // Loop over LHS columns and multiply each of them by the RHS row.
                    for (uint32_t r = 0; r < r_blk_size; r++) {
                        T a;
                        if constexpr (std::is_same_v<T, float>) {
                            a = lhs.GetFloat(k, r_blk + r);
                        } else {
                            a = lhs.GetInt(k, r_blk + r);
                        }

                        for (uint32_t c = 0; c < c_blk_size; c++) {
                            block_result[r][c] += a * rhs_row[c];
                        }
                    }
                }

                for (uint32_t r = 0; r < r_blk_size; r++) {
                    for (uint32_t c = 0; c < c_blk_size; c++) {
                        ref[r][c] += block_result[r][c];
                        if constexpr (std::is_same_v<T, float>) {
                            if (expected.component_type == wgpu::SubgroupMatrixComponentType::F16) {
                                ref[r][c] = Float16ToFloat32(Float32ToFloat16(ref[r][c]));
                            } else if (expected.component_type ==
                                       wgpu::SubgroupMatrixComponentType::Bf16) {
                                ref[r][c] = BFloat16ToFloat32(Float32ToBFloat16(ref[r][c]));
                            }
                        }
                    }
                }
            }

            // Write block to final result.
            for (uint32_t r = 0; r < r_blk_size; r++) {
                for (uint32_t c = 0; c < c_blk_size; c++) {
                    if constexpr (std::is_same_v<T, float>) {
                        expected.SetFloat(ref[r][c], c_blk + c, r_blk + r);
                    } else {
                        expected.SetInt(ref[r][c], c_blk + c, r_blk + r);
                    }
                }
            }
        }
    }
}

void GenerateReferenceMatrixMultiply(Matrix& expected,
                                     const Matrix& lhs,
                                     const Matrix& rhs,
                                     const Matrix& acc,
                                     uint32_t kBlockSize) {
    const bool is_float = IsFloatComponentType(expected.component_type);
    if (is_float) {
        GenerateReferenceMatrixMultiplyInner<float>(expected, lhs, rhs, acc, kBlockSize);
    } else {
        GenerateReferenceMatrixMultiplyInner<int64_t>(expected, lhs, rhs, acc, kBlockSize);
    }
}

template <typename Params = AdapterTestParam>
class SubgroupMatrixTestBase : public DawnTestWithParams<Params> {
  protected:
    // Creates a compute pipeline from WGSL source while capturing shader module errors and using
    // CreateComputePipelineAsync so that backend OOM/unrecoverable pipeline compilation errors
    // (such as VK_ERROR_OUT_OF_DEVICE_MEMORY on large shaders) surface as InternalError rather than
    // losing the device. Emits a non-fatal test failure if creation fails (unless
    // `allowInternalError` is true and the pipeline fails with InternalError), and returns nullptr
    // on any error so callers can skip execution and buffer comparison for this configuration.
    wgpu::ComputePipeline CreateComputePipelineWithErrorCheck(
        const std::string& shaderSource,
        const wgpu::SubgroupMatrixConfig& config,
        wgpu::PipelineLayout layout = nullptr,
        bool allowInternalError = false) {
        this->device.PushErrorScope(wgpu::ErrorFilter::Validation);
        this->device.PushErrorScope(wgpu::ErrorFilter::OutOfMemory);
        this->device.PushErrorScope(wgpu::ErrorFilter::Internal);

        wgpu::ShaderModule module = utils::CreateShaderModule(this->device, shaderSource);

        struct ScopeResult {
            wgpu::PopErrorScopeStatus status = wgpu::PopErrorScopeStatus::Success;
            wgpu::ErrorType type = wgpu::ErrorType::NoError;
            std::string message;
        };
        std::array<ScopeResult, 3> results;
        std::array<wgpu::Future, 3> futures;
        for (size_t i = 0; i < 3; ++i) {
            futures[i] = this->device.PopErrorScope(
                wgpu::CallbackMode::WaitAnyOnly,
                [&result = results[i]](wgpu::PopErrorScopeStatus status, wgpu::ErrorType type,
                                       wgpu::StringView msg) {
                    result.status = status;
                    result.type = type;
                    result.message = std::string(std::string_view(msg));
                });
        }

        this->WaitForAllOperations();

        bool shaderFailed = false;
        for (size_t i = 0; i < 3; ++i) {
            wgpu::WaitStatus waitStatus = this->instance.WaitAny(futures[i], UINT64_MAX);
            if (waitStatus != wgpu::WaitStatus::Success) {
                shaderFailed = true;
                ADD_FAILURE() << "Waiting for PopErrorScope failed (" << ConfigToString(config)
                              << ")";
                continue;
            }
            if (results[i].status != wgpu::PopErrorScopeStatus::Success) {
                shaderFailed = true;
                ADD_FAILURE() << "PopErrorScope failed (" << ConfigToString(config)
                              << "): " << results[i].message;
                continue;
            }
            if (results[i].type != wgpu::ErrorType::NoError) {
                shaderFailed = true;
                EXPECT_EQ(results[i].type, wgpu::ErrorType::NoError)
                    << "creating shader module failed (" << ConfigToString(config)
                    << "): " << results[i].message;
            }
        }
        if (shaderFailed) {
            return nullptr;
        }

        wgpu::ComputePipelineDescriptor csDesc;
        csDesc.layout = std::move(layout);
        csDesc.compute.module = std::move(module);

        wgpu::CreatePipelineAsyncStatus asyncStatus = wgpu::CreatePipelineAsyncStatus::Success;
        wgpu::ComputePipeline pipeline;
        std::string asyncMessage;
        bool done = false;

        wgpu::Future pipelineFuture = this->device.CreateComputePipelineAsync(
            &csDesc,
            this->UsesWire() ? wgpu::CallbackMode::AllowProcessEvents
                             : wgpu::CallbackMode::WaitAnyOnly,
            [&](wgpu::CreatePipelineAsyncStatus status, wgpu::ComputePipeline createdPipeline,
                wgpu::StringView msg) {
                asyncStatus = status;
                pipeline = std::move(createdPipeline);
                asyncMessage = std::string(std::string_view(msg));
                done = true;
            });

        if (!this->UsesWire()) {
            wgpu::WaitStatus waitStatus = this->instance.WaitAny(pipelineFuture, UINT64_MAX);
            if (waitStatus != wgpu::WaitStatus::Success) {
                ADD_FAILURE() << "Waiting for CreateComputePipelineAsync failed ("
                              << ConfigToString(config) << ")";
                return nullptr;
            }
        } else {
            while (!done) {
                this->WaitForAllOperations();
                if (!done) {
                    this->WaitABit();
                }
            }
        }

        if (asyncStatus != wgpu::CreatePipelineAsyncStatus::Success) {
            if (allowInternalError &&
                asyncStatus == wgpu::CreatePipelineAsyncStatus::InternalError) {
                std::cerr << "creating pipeline failed (" << ConfigToString(config)
                          << "): " << asyncMessage << "\n";
            } else {
                EXPECT_EQ(asyncStatus, wgpu::CreatePipelineAsyncStatus::Success)
                    << "creating pipeline failed (" << ConfigToString(config)
                    << "): " << asyncMessage;
            }
            return nullptr;
        }

        return pipeline;
    }
};

class SubgroupMatrixTest : public SubgroupMatrixTestBase<> {
  protected:
    std::vector<wgpu::FeatureName> GetRequiredFeatures() override {
        std::vector<wgpu::FeatureName> features;
        if (SupportsFeatures({wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix})) {
            features.push_back(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix);
        }
        if (SupportsFeatures({wgpu::FeatureName::ShaderF16})) {
            features.push_back(wgpu::FeatureName::ShaderF16);
        }
        if (SupportsFeatures({wgpu::FeatureName::SubgroupSizeControl})) {
            features.push_back(wgpu::FeatureName::SubgroupSizeControl);
        }
        return features;
    }
};

// Test that it is only valid to request the AdapterPropertiesSubgroupMatrixConfigs structure if the
// feature is available.
TEST_P(SubgroupMatrixTest, QueryConfigsOnlyValidWithFeature) {
    auto expected = adapter.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix)
                        ? wgpu::Status::Success
                        : wgpu::Status::Error;
    {
        wgpu::AdapterInfo info;
        wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
        info.nextInChain = &subgroupMatrixConfigs;

        EXPECT_EQ(adapter.GetInfo(&info), expected);
    }
    {
        wgpu::AdapterInfo adapterInfo;
        wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
        adapterInfo.nextInChain = &subgroupMatrixConfigs;

        EXPECT_EQ(device.GetAdapterInfo(&adapterInfo), expected);
    }
}

// Test that if the feature is enabled, querying returns non-zero configs
TEST_P(SubgroupMatrixTest, QueryConfigsMustReturnNonZeroConfigs) {
    DAWN_TEST_UNSUPPORTED_IF(
        !adapter.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix));

    // Query the supported subgroup matrix configurations.
    wgpu::AdapterInfo info;
    wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
    info.nextInChain = &subgroupMatrixConfigs;
    ASSERT_EQ(adapter.GetInfo(&info), wgpu::Status::Success);

    ASSERT_NE(subgroupMatrixConfigs.configCount, 0u);
}

// Test that if the feature is enabled, queried configs have valid fields.
TEST_P(SubgroupMatrixTest, QueryConfigsValid) {
    DAWN_TEST_UNSUPPORTED_IF(
        !adapter.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix));

    // Query the supported subgroup matrix configurations.
    wgpu::AdapterInfo info;
    wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
    info.nextInChain = &subgroupMatrixConfigs;
    ASSERT_EQ(adapter.GetInfo(&info), wgpu::Status::Success);

    ASSERT_NE(subgroupMatrixConfigs.configCount, 0u);
    for (size_t i = 0; i < subgroupMatrixConfigs.configCount; ++i) {
        const auto& config = subgroupMatrixConfigs.configs[i];
        std::ostringstream configTrace;
        configTrace << config;
        SCOPED_TRACE(configTrace.str());
        EXPECT_GT(config.M, 0u);
        EXPECT_GT(config.N, 0u);
        EXPECT_GT(config.K, 0u);
        EXPECT_GE(config.minSubgroupSize, 4u);
        EXPECT_LE(config.maxSubgroupSize, 128u);
        EXPECT_TRUE(IsPowerOfTwo(config.minSubgroupSize));
        EXPECT_TRUE(IsPowerOfTwo(config.maxSubgroupSize));
        EXPECT_LE(config.minSubgroupSize, config.maxSubgroupSize);
        EXPECT_GE(config.minSubgroupSize, info.subgroupMinSize);
        EXPECT_LE(config.maxSubgroupSize, info.subgroupMaxSize);

        // Configs with identical shape and component types must have non-overlapping,
        // non-adjacent subgroup size ranges (consecutive powers of two must be merged).
        for (size_t j = 0; j < i; ++j) {
            const auto& other = subgroupMatrixConfigs.configs[j];
            if (config.componentType == other.componentType &&
                config.resultComponentType == other.resultComponentType && config.M == other.M &&
                config.N == other.N && config.K == other.K) {
                EXPECT_GT(config.minSubgroupSize, other.maxSubgroupSize * 2);
            }
        }
    }
}

// Test that advertised subgroup matrix configurations succeed and configurations with an
// unadvertised M dimension fail.
TEST_P(SubgroupMatrixTest, AdvertisedConfigsValidated) {
    DAWN_TEST_UNSUPPORTED_IF(
        !adapter.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix));

    // TODO(crbug.com/492539239): Access violation during test teardown.
    DAWN_TEST_UNSUPPORTED_IF(IsWindows() && IsVulkan() && IsAMD());

    wgpu::AdapterInfo info;
    wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
    info.nextInChain = &subgroupMatrixConfigs;
    ASSERT_EQ(adapter.GetInfo(&info), wgpu::Status::Success);
    ASSERT_NE(subgroupMatrixConfigs.configCount, 0u);

    uint32_t unsupportedM = 1;
    while (std::any_of(
        subgroupMatrixConfigs.configs,
        subgroupMatrixConfigs.configs + subgroupMatrixConfigs.configCount,
        [&](const wgpu::SubgroupMatrixConfig& config) { return config.M == unsupportedM; })) {
        ++unsupportedM;
    }

    std::vector<wgpu::SubgroupMatrixConfig> supportedConfigs(
        subgroupMatrixConfigs.configs,
        subgroupMatrixConfigs.configs + subgroupMatrixConfigs.configCount);
    std::vector<wgpu::SubgroupMatrixConfig> unsupportedConfigs = supportedConfigs;
    for (auto& config : unsupportedConfigs) {
        config.M = unsupportedM;
    }

    auto testConfigs = [&](const std::vector<wgpu::SubgroupMatrixConfig>& configs, bool supported) {
        for (const auto& config : configs) {
            std::ostringstream configTrace;
            configTrace << config << " supported=" << supported;
            SCOPED_TRACE(configTrace.str());

            std::ostringstream shader;
            shader << "enable chromium_experimental_subgroup_matrix;\n";
            shader << "enable subgroups;\n";
            if (config.componentType == wgpu::SubgroupMatrixComponentType::F16 ||
                config.resultComponentType == wgpu::SubgroupMatrixComponentType::F16) {
                shader << "enable f16;\n";
            }
            shader << "alias InputType = " << ComponentTypeToWgslType(config.componentType)
                   << ";\n";
            shader << "alias ResultType = " << ComponentTypeToWgslType(config.resultComponentType)
                   << ";\n";
            shader << "const M = " << config.M << ";\n";
            shader << "const N = " << config.N << ";\n";
            shader << "const K = " << config.K << ";\n";
            shader << "const SubgroupMaxSize = " << info.subgroupMaxSize << ";\n";
            shader << R"(
@compute @workgroup_size(SubgroupMaxSize)
fn main() {
    let lhs = subgroup_matrix_left<InputType, K, M>();
    let rhs = subgroup_matrix_right<InputType, N, K>();
    _ = subgroupMatrixMultiply<ResultType>(lhs, rhs);
})";

            if (supported) {
                CreateComputePipelineWithErrorCheck(shader.str(), config);
            } else {
                wgpu::ComputePipelineDescriptor csDesc;
                csDesc.compute.module = utils::CreateShaderModule(device, shader.str());
                ASSERT_DEVICE_ERROR_MSG(device.CreateComputePipeline(&csDesc),
                                        HasSubstr("not supported by the device"));
            }
        }
    };

    testConfigs(supportedConfigs, true);
    testConfigs(unsupportedConfigs, false);
}

// Test that Dawn validates the X-dimension of the workgroup size when subgroup matrices are used,
// such that it must be a multiple of the maximum subgroup size.
// The valid edge cases (where it is exactly the same as the maximum subgroup size) are tested in
// the arithmetic tests below.
TEST_P(SubgroupMatrixTest, WorkgroupSizeXMustBeMultipleOfMaxSubgroupSize) {
    DAWN_TEST_UNSUPPORTED_IF(
        !adapter.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix));

    // Query the supported subgroup matrix configurations.
    wgpu::AdapterInfo info;
    wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
    info.nextInChain = &subgroupMatrixConfigs;
    ASSERT_EQ(adapter.GetInfo(&info), wgpu::Status::Success);

    // Test each supported config.
    for (size_t i = 0; i < subgroupMatrixConfigs.configCount; i++) {
        auto& config = subgroupMatrixConfigs.configs[i];

        std::ostringstream shader;
        shader << "enable chromium_experimental_subgroup_matrix;\n";
        if (config.resultComponentType == wgpu::SubgroupMatrixComponentType::F16) {
            shader << "enable f16;\n";
        }
        shader << "alias ResultComponentType = "
               << ComponentTypeToWgslType(config.resultComponentType) << ";\n";
        shader << "\n";
        shader << "const M = " << config.M << ";\n";
        shader << "const N = " << config.N << ";\n";
        shader << "const SubgroupMaxSize = " << info.subgroupMaxSize << ";\n";
        shader << R"(
@compute @workgroup_size(SubgroupMaxSize / 2, 2)
fn main() {
    _ = subgroup_matrix_result<ResultComponentType, N, M>();
})";

        wgpu::ComputePipelineDescriptor csDesc;
        csDesc.compute.module = utils::CreateShaderModule(device, shader.str());

        std::stringstream err;
        err << "The x-dimension of workgroup_size (" << (info.subgroupMaxSize / 2)
            << ") must be a multiple of the device maxSubgroupSize";
        ASSERT_DEVICE_ERROR_MSG(device.CreateComputePipeline(&csDesc), HasSubstr(err.str()));
    }
}

DAWN_INSTANTIATE_TEST(SubgroupMatrixTest, D3D12Backend(), MetalBackend(), VulkanBackend());

class SubgroupMatrixSubgroupSizeControlTest : public SubgroupMatrixTest {};

// Test that an explicit subgroup size, rather than the device maximum subgroup size, is used to
// validate the workgroup size of an entry point that uses subgroup matrices.
TEST_P(SubgroupMatrixSubgroupSizeControlTest, WorkgroupSizeUsesExplicitSubgroupSize) {
    DAWN_TEST_UNSUPPORTED_IF(
        !device.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix) ||
        !device.HasFeature(wgpu::FeatureName::SubgroupSizeControl));

    // TODO(crbug.com/492539239): Access violation during test teardown.
    DAWN_SUPPRESS_TEST_IF(IsWindows11() && IsAMD() && IsVulkan());

    wgpu::AdapterInfo info;
    wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
    info.nextInChain = &subgroupMatrixConfigs;
    ASSERT_EQ(device.GetAdapterInfo(&info), wgpu::Status::Success);

    // A size smaller than the maximum is needed to distinguish explicit-subgroup-size validation
    // from the default maximum-subgroup-size validation.
    DAWN_TEST_UNSUPPORTED_IF(info.subgroupMinSize == info.subgroupMaxSize);

    bool testedConfig = false;
    for (size_t i = 0; i < subgroupMatrixConfigs.configCount; i++) {
        const auto& config = subgroupMatrixConfigs.configs[i];
        for (uint32_t subgroupSize = config.minSubgroupSize;
             subgroupSize <= config.maxSubgroupSize && subgroupSize < info.subgroupMaxSize;
             subgroupSize *= 2) {
            std::ostringstream configTrace;
            configTrace << config << " (subgroupSize=" << subgroupSize << ")";
            SCOPED_TRACE(configTrace.str());
            testedConfig = true;

            std::ostringstream shader;
            shader << "enable subgroups;\n";
            shader << "enable subgroup_size_control;\n";
            shader << "enable chromium_experimental_subgroup_matrix;\n";
            if (config.resultComponentType == wgpu::SubgroupMatrixComponentType::F16) {
                shader << "enable f16;\n";
            }
            shader << "alias ResultComponentType = "
                   << ComponentTypeToWgslType(config.resultComponentType) << ";\n";
            shader << "const M = " << config.M << ";\n";
            shader << "const N = " << config.N << ";\n";
            shader << "const SubgroupSize = " << subgroupSize << ";\n";
            shader << R"(
@compute @workgroup_size(SubgroupSize) @subgroup_size(SubgroupSize)
fn main() {
    _ = subgroup_matrix_result<ResultComponentType, N, M>();
})";

            CreateComputePipelineWithErrorCheck(shader.str(), config);
        }
    }
    DAWN_TEST_UNSUPPORTED_IF(!testedConfig);
}

DAWN_INSTANTIATE_TEST(SubgroupMatrixSubgroupSizeControlTest,
                      D3D12Backend(),
                      MetalBackend(),
                      VulkanBackend());

enum MatrixOp {
    MatrixMultiply,
    MatrixMultiplyAccumulate,
    MatrixScalarAdd,
    MatrixScalarSubtract,
    MatrixScalarMultiply,
};
using ColumnMajor = bool;
DAWN_TEST_PARAM_STRUCT(MatrixMatrixArithmeticParams, MatrixOp, ColumnMajor);

class SubgroupMatrixArithmeticTest : public SubgroupMatrixTestBase<MatrixMatrixArithmeticParams> {
  protected:
    std::vector<wgpu::FeatureName> GetRequiredFeatures() override {
        std::vector<wgpu::FeatureName> features;
        if (SupportsFeatures({wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix})) {
            features.push_back(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix);
        }
        if (SupportsFeatures({wgpu::FeatureName::ShaderF16})) {
            features.push_back(wgpu::FeatureName::ShaderF16);
        }
        if (SupportsFeatures({wgpu::FeatureName::Subgroups})) {
            features.push_back(wgpu::FeatureName::Subgroups);
        }
        return features;
    }
};

class SubgroupMatrix_MatrixMatrixArithmeticTest : public SubgroupMatrixArithmeticTest {
  public:
    wgpu::ComputePipeline GetComputePipelineFromSubgroupMatrixConfig(
        const wgpu::SubgroupMatrixConfig& config,
        MatrixOp op,
        uint32_t subgroupMaxSize,
        bool columnMajor) {
        // Generate a shader that performs a matrix multiplication that matches the config.
        std::ostringstream shader;
        shader << "enable chromium_experimental_subgroup_matrix;\n";
        shader << "enable subgroups;\n";
        if (config.componentType == wgpu::SubgroupMatrixComponentType::F16 ||
            config.resultComponentType == wgpu::SubgroupMatrixComponentType::F16) {
            shader << "enable f16;\n";
        }
        shader << "\n";
        shader << "alias ComponentType = " << ComponentTypeToWgslType(config.componentType)
               << ";\n";
        shader << "alias InputArrayType = " << ComponentTypeToScalarShaderType(config.componentType)
               << ";\n";
        shader << "alias ResultComponentType = "
               << ComponentTypeToWgslType(config.resultComponentType) << ";\n";
        shader << "alias ResultArrayType = "
               << ComponentTypeToScalarShaderType(config.resultComponentType) << ";\n";
        shader << "\n";
        shader << "alias LeftType = subgroup_matrix_left<ComponentType, K, M>;\n";
        shader << "alias RightType = subgroup_matrix_right<ComponentType, N, K>;\n";
        shader << "alias ResultType = subgroup_matrix_result<ResultComponentType, N, M>;\n";
        shader << "const M = " << config.M << ";\n";
        shader << "const N = " << config.N << ";\n";
        shader << "const K = " << config.K << ";\n";

        shader << "const kInputArraySize = (K*M + N*K)";
        if (config.componentType == wgpu::SubgroupMatrixComponentType::U8 ||
            config.componentType == wgpu::SubgroupMatrixComponentType::I8) {
            shader << "/4";
        } else if (config.componentType == wgpu::SubgroupMatrixComponentType::Bf16) {
            shader << "/2";
        }
        shader << ";\n";

        shader << "const kResultArraySize = (M*N)";
        if (config.resultComponentType == wgpu::SubgroupMatrixComponentType::U8 ||
            config.resultComponentType == wgpu::SubgroupMatrixComponentType::I8) {
            shader << "/4";
        } else if (config.resultComponentType == wgpu::SubgroupMatrixComponentType::Bf16) {
            shader << "/2";
        }
        shader << ";\n";

        shader << "const kLoadOffset = K * M";
        if (config.componentType == wgpu::SubgroupMatrixComponentType::U8 ||
            config.componentType == wgpu::SubgroupMatrixComponentType::I8) {
            shader << "/4";
        } else if (config.componentType == wgpu::SubgroupMatrixComponentType::Bf16) {
            shader << "/2";
        }
        shader << ";\n";
        shader << "const kLeftStride = " << (columnMajor ? "M" : "K");
        if (config.componentType == wgpu::SubgroupMatrixComponentType::U8 ||
            config.componentType == wgpu::SubgroupMatrixComponentType::I8) {
            shader << "/4";
        } else if (config.componentType == wgpu::SubgroupMatrixComponentType::Bf16) {
            shader << "/2";
        }
        shader << ";\n";
        shader << "const kRightStride = " << (columnMajor ? "K" : "N");
        if (config.componentType == wgpu::SubgroupMatrixComponentType::U8 ||
            config.componentType == wgpu::SubgroupMatrixComponentType::I8) {
            shader << "/4";
        } else if (config.componentType == wgpu::SubgroupMatrixComponentType::Bf16) {
            shader << "/2";
        }
        shader << ";\n";
        shader << "const kResultStride = " << (columnMajor ? "M" : "N");
        if (config.resultComponentType == wgpu::SubgroupMatrixComponentType::U8 ||
            config.resultComponentType == wgpu::SubgroupMatrixComponentType::I8) {
            shader << "/4";
        } else if (config.resultComponentType == wgpu::SubgroupMatrixComponentType::Bf16) {
            shader << "/2";
        }
        shader << ";\n";
        shader << "const SubgroupMaxSize = " << subgroupMaxSize << ";\n";
        shader << R"(
@group(0) @binding(0) var<storage, read>       inputs : array<InputArrayType, kInputArraySize>;
@group(0) @binding(1) var<storage, read_write> output : array<ResultArrayType, kResultArraySize>;

@compute @workgroup_size(SubgroupMaxSize)
fn main(@builtin(subgroup_id) sgid: u32) {
if sgid != 0 {
  return;
}
)";
        std::string major = columnMajor ? "col_major" : "row_major";
        std::string loadLHS =
            "let lhs = subgroupMatrixLoad<LeftType, " + major + ">(&inputs, 0, kLeftStride);";
        std::string loadRHS = "let rhs = subgroupMatrixLoad<RightType, " + major +
                              ">(&inputs, kLoadOffset, kRightStride);";
        std::string loadAcc = "var result = subgroupMatrixLoad<ResultType, " + major +
                              ">(&output, 0, kResultStride);";
        std::string storeResult =
            "subgroupMatrixStore<" + major + ">(&output, 0, result, kResultStride);";

        shader << loadLHS << "\n" << loadRHS << "\n";

        if (op == MatrixMultiply) {
            shader << "let result = subgroupMatrixMultiply<ResultComponentType>(lhs, rhs);"
                   << "\n";
        } else if (op == MatrixMultiplyAccumulate) {
            shader << loadAcc << "\n"
                   << "result = subgroupMatrixMultiplyAccumulate(lhs, rhs, result);" << "\n";
        }

        shader << storeResult << "\n}";

        return CreateComputePipelineWithErrorCheck(shader.str(), config);
    }

    void TestSubgroupMatrixConfig(const wgpu::SubgroupMatrixConfig& config,
                                  MatrixOp op,
                                  uint32_t subgroupMaxSize,
                                  bool columnMajor,
                                  bool checkF32Precision = false) {
        uint32_t resultComponentByteSize = ComponentTypeToByteSize(config.resultComponentType);

        // Generate a compute pipeline that performs a matrix multiplication that matches the
        // config.
        wgpu::ComputePipeline pipeline =
            GetComputePipelineFromSubgroupMatrixConfig(config, op, subgroupMaxSize, columnMajor);
        if (!pipeline) {
            return;
        }

        // Create the input matrices and fill them with values.
        Matrix inputLHS(config.K, config.M, config.componentType, columnMajor);
        Matrix inputRHS(config.N, config.K, config.componentType, columnMajor);
        Matrix acc(config.N, config.M, config.resultComponentType, columnMajor);
        // Offset the values for each matrix so that they are all different.
        inputLHS.Fill(0);
        inputRHS.Fill(1);
        if (op == MatrixMultiplyAccumulate) {
            acc.Fill(3);
        } else {
            // If we are not accumulating then treat it as if the accumulator is zero.
            acc.FillWithZero();
        }

        if (checkF32Precision) {
            // These f16 inputs produce a result that cannot be represented in f16. The
            // accumulator also contains bits that would be lost if converted to f16.
            // Use one nonzero product per result so the f32 sum is exact for any K and
            // does not depend on the implementation's reduction order.
            for (uint32_t r = 0; r < config.M; r++) {
                for (uint32_t c = 0; c < config.K; c++) {
                    inputLHS.SetFloat(c == 0 ? 1.0f + 0x1p-10f : 0.0f, c, r);
                }
            }
            for (uint32_t r = 0; r < config.K; r++) {
                for (uint32_t c = 0; c < config.N; c++) {
                    inputRHS.SetFloat(r == 0 ? 1.0f + 0x1p-10f : 0.0f, c, r);
                }
            }
            if (op == MatrixMultiplyAccumulate) {
                for (uint32_t r = 0; r < config.M; r++) {
                    for (uint32_t c = 0; c < config.N; c++) {
                        acc.SetFloat(1.0f + 0x1p-20f, c, r);
                    }
                }
            }
        }

        // Create the input buffer and copy the input matrices to it.
        wgpu::BufferDescriptor inputDescriptor{
            .usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::Storage,
            .size = inputLHS.TotalByteSize() + inputRHS.TotalByteSize(),
            .mappedAtCreation = true,
        };
        wgpu::Buffer inputs = device.CreateBuffer(&inputDescriptor);
        memcpy(inputs.GetMappedRange(), inputLHS.data, inputLHS.TotalByteSize());
        memcpy(static_cast<uint8_t*>(inputs.GetMappedRange()) + inputLHS.TotalByteSize(),
               inputRHS.data, inputRHS.TotalByteSize());
        inputs.Unmap();

        // Create the output buffer and copy the accumulator to it.
        wgpu::BufferDescriptor outputDescriptor{
            .usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::Storage,
            .size = static_cast<uint64_t>(config.M) * config.N * resultComponentByteSize,
            .mappedAtCreation = true,
        };
        wgpu::Buffer output = device.CreateBuffer(&outputDescriptor);
        memcpy(output.GetMappedRange(), acc.data, acc.TotalByteSize());
        output.Unmap();

        wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                         {{0, inputs}, {1, output}});
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);

        // Verify the result against a reference implementation.
        Matrix expected(config.N, config.M, config.resultComponentType, columnMajor);
        GenerateReferenceMatrixMultiply(expected, inputLHS, inputRHS, acc, config.K);
        EXPECT_MATRIX_EQ(expected, output, 0) << config;
    }
};

TEST_P(SubgroupMatrix_MatrixMatrixArithmeticTest, MatrixMultiply) {
    DAWN_TEST_UNSUPPORTED_IF(
        !adapter.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix));
    // TODO(crbug.com/492539239): Access violation during test teardown.
    DAWN_SUPPRESS_TEST_IF(IsWindows11() && IsAMD() && IsVulkan());

    MatrixOp op = GetParam().mMatrixOp;
    bool columnMajor = GetParam().mColumnMajor;

    // TODO(457429347): cooperative tensors don't support column major yet.
    DAWN_SUPPRESS_TEST_IF(IsApple() && HasToggleEnabled("metal_enable_tensors") && columnMajor);

    // Query the supported subgroup matrix configurations.
    wgpu::AdapterInfo info;
    wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
    info.nextInChain = &subgroupMatrixConfigs;
    ASSERT_EQ(adapter.GetInfo(&info), wgpu::Status::Success);

    // Test each supported config.
    for (size_t i = 0; i < subgroupMatrixConfigs.configCount; i++) {
        auto& config = subgroupMatrixConfigs.configs[i];

        TestSubgroupMatrixConfig(config, op, info.subgroupMaxSize, columnMajor);
    }
}

// Check that mixed precision retains f32 result and accumulator precision, instead of
// performing an f16 operation followed by a conversion to f32.
TEST_P(SubgroupMatrix_MatrixMatrixArithmeticTest, MixedPrecisionPreservesF32Precision) {
    DAWN_TEST_UNSUPPORTED_IF(
        !adapter.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix));
    DAWN_SUPPRESS_TEST_IF(IsWindows11() && IsAMD() && IsVulkan());

    wgpu::AdapterInfo info;
    wgpu::AdapterPropertiesSubgroupMatrixConfigs configs;
    info.nextInChain = &configs;
    ASSERT_EQ(adapter.GetInfo(&info), wgpu::Status::Success);

    bool tested = false;
    for (const auto& config :
         dawn::Span<const wgpu::SubgroupMatrixConfig>(configs.configs, configs.configCount)) {
        if (config.componentType == wgpu::SubgroupMatrixComponentType::F16 &&
            config.resultComponentType == wgpu::SubgroupMatrixComponentType::F32) {
            TestSubgroupMatrixConfig(config, GetParam().mMatrixOp, info.subgroupMaxSize,
                                     GetParam().mColumnMajor, true);
            tested = true;
        }
    }
    DAWN_TEST_UNSUPPORTED_IF(!tested);
}

DAWN_INSTANTIATE_TEST_P(SubgroupMatrix_MatrixMatrixArithmeticTest,
                        {
                            D3D12Backend(),
                            MetalBackend(),
                            VulkanBackend(),
                        },
                        {
                            // MatrixOp
                            MatrixOp::MatrixMultiply,
                            MatrixOp::MatrixMultiplyAccumulate,
                        },
                        {
                            // In column-major or not
                            true,
                            false,
                        });

class SubgroupMatrix_MatrixScalarArithmeticTest : public SubgroupMatrixArithmeticTest {
  public:
    wgpu::ComputePipeline GetComputePipelineFromSubgroupMatrixConfig(
        const wgpu::SubgroupMatrixConfig& config,
        MatrixOp op,
        uint32_t subgroupMaxSize,
        bool columnMajor) {
        // Generate a shader that performs a matrix scalar operation that matches the config.
        std::ostringstream shader;
        shader << "enable chromium_experimental_subgroup_matrix;\n";
        shader << "enable subgroups;\n";
        if (config.componentType == wgpu::SubgroupMatrixComponentType::F16 ||
            config.resultComponentType == wgpu::SubgroupMatrixComponentType::F16) {
            shader << "enable f16;\n";
        }
        shader << "\n";
        shader << "alias ComponentType = " << ComponentTypeToWgslType(config.componentType)
               << ";\n";
        shader << "alias ScalarShaderType = "
               << ComponentTypeToScalarShaderType(config.componentType) << ";\n";
        shader << "\n";
        shader << "const M = " << config.M << ";\n";
        shader << "const K = " << config.K << ";\n";
        shader << "alias LeftType = subgroup_matrix_left<ComponentType, K, M>;\n";

        shader << "const kMatrixDataSize = (K * M)";
        if (config.componentType == wgpu::SubgroupMatrixComponentType::U8 ||
            config.componentType == wgpu::SubgroupMatrixComponentType::I8) {
            shader << "/4";
        } else if (config.componentType == wgpu::SubgroupMatrixComponentType::Bf16) {
            shader << "/2";
        }
        shader << ";\n";

        shader << "const kStride = " << (columnMajor ? "M" : "K");
        if (config.componentType == wgpu::SubgroupMatrixComponentType::U8 ||
            config.componentType == wgpu::SubgroupMatrixComponentType::I8) {
            shader << "/4";
        } else if (config.componentType == wgpu::SubgroupMatrixComponentType::Bf16) {
            shader << "/2";
        }
        shader << ";\n";

        shader << "const SubgroupMaxSize = " << subgroupMaxSize << ";\n";
        shader << R"(
@group(0) @binding(0) var<storage, read>       inputs : array<ScalarShaderType, kMatrixDataSize>;
@group(0) @binding(1) var<storage, read_write> output : array<ScalarShaderType, kMatrixDataSize>;

@compute @workgroup_size(SubgroupMaxSize)
fn main(@builtin(subgroup_id) sgid: u32) {
if sgid != 0 {
  return;
}
)";

        const std::string major = columnMajor ? "col_major" : "row_major";
        std::string loadLHS =
            "let lhs = subgroupMatrixLoad<LeftType, " + major + ">(&inputs, 0, kStride);";
        std::string storeResult =
            "subgroupMatrixStore<" + major + ">(&output, 0, result, kStride);";

        shader << loadLHS << "\n";

        if (op == MatrixScalarAdd) {
            shader << "let result = subgroupMatrixScalarAdd(lhs, 5);\n";
        } else if (op == MatrixScalarSubtract) {
            shader << "let result = subgroupMatrixScalarSubtract(lhs, 5);\n";
        } else if (op == MatrixScalarMultiply) {
            shader << "let result = subgroupMatrixScalarMultiply(lhs, 5);\n";
        }

        shader << storeResult << "\n}";

        return CreateComputePipelineWithErrorCheck(shader.str(), config);
    }

    void GenerateReferenceResult(Matrix& expected, const Matrix& lhs, MatrixOp op) {
        const bool is_float = IsFloatComponentType(expected.component_type);
        for (uint32_t r = 0; r < expected.rows; r++) {
            for (uint32_t c = 0; c < expected.cols; c++) {
                if (is_float) {
                    auto lval = lhs.GetFloat(c, r);
                    float ref = lval;

                    if (op == MatrixOp::MatrixScalarAdd) {
                        ref += 5.f;
                    } else if (op == MatrixOp::MatrixScalarSubtract) {
                        ref -= 5.f;
                    } else if (op == MatrixOp::MatrixScalarMultiply) {
                        ref *= 5.f;
                    }

                    expected.SetFloat(ref, c, r);
                } else {
                    int64_t ref = lhs.GetInt(c, r);

                    if (op == MatrixOp::MatrixScalarAdd) {
                        ref += 5;
                    } else if (op == MatrixOp::MatrixScalarSubtract) {
                        ref -= 5;
                    } else if (op == MatrixOp::MatrixScalarMultiply) {
                        ref *= 5;
                    }

                    expected.SetInt(ref, c, r);
                }
            }
        }
    }

    void TestSubgroupMatrixConfig(const wgpu::SubgroupMatrixConfig& config,
                                  MatrixOp op,
                                  uint32_t subgroupMaxSize,
                                  bool columnMajor) {
        // TODO(crbug.com/512455646): Fix shader to support 8-bit component type
        if (Is8Bit(config.componentType)) {
            std::cout << "Skipping componentType: " << ComponentTypeToWgslType(config.componentType)
                      << "\n";
            return;
        }

        uint32_t componentByteSize = ComponentTypeToByteSize(config.componentType);

        // Generate a compute pipeline that performs a matrix scalar operation that matches the
        // config.
        wgpu::ComputePipeline pipeline =
            GetComputePipelineFromSubgroupMatrixConfig(config, op, subgroupMaxSize, columnMajor);
        if (!pipeline) {
            return;
        }

        // Create the input matrices and fill them with values.
        Matrix inputLHS(config.K, config.M, config.componentType, columnMajor);
        inputLHS.Fill();

        // Create the input buffer and copy the input matrices to it.
        wgpu::BufferDescriptor inputDescriptor{
            .usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::Storage,
            .size = std::max(inputLHS.TotalByteSize(), 512u),
            .mappedAtCreation = true,
        };
        wgpu::Buffer inputs = device.CreateBuffer(&inputDescriptor);
        memcpy(inputs.GetMappedRange(), inputLHS.data, inputLHS.TotalByteSize());
        inputs.Unmap();

        // Create the output buffer
        wgpu::BufferDescriptor outputDescriptor{
            .usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::Storage,
            .size = static_cast<uint64_t>(config.K) * config.M * componentByteSize,
            .mappedAtCreation = false,
        };
        wgpu::Buffer output = device.CreateBuffer(&outputDescriptor);

        wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                         {{0, inputs}, {1, output}});
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);

        // Verify the result against a reference implementation.
        Matrix expected(config.K, config.M, config.componentType, columnMajor);
        GenerateReferenceResult(expected, inputLHS, op);
        EXPECT_MATRIX_EQ(expected, output, 0) << config;
    }
};

TEST_P(SubgroupMatrix_MatrixScalarArithmeticTest, MatrixScalar) {
    DAWN_TEST_UNSUPPORTED_IF(
        !adapter.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix));

    // TODO(457429347): cooperative tensors don't support scalar operations yet.
    DAWN_SUPPRESS_TEST_IF(IsApple() && HasToggleEnabled("metal_enable_tensors"));

    MatrixOp op = GetParam().mMatrixOp;
    bool columnMajor = GetParam().mColumnMajor;

    // TODO(457429347): cooperative tensors don't support column major yet.
    DAWN_SUPPRESS_TEST_IF(IsApple() && HasToggleEnabled("metal_enable_tensors") && columnMajor);

    // Query the supported subgroup matrix configurations.
    wgpu::AdapterInfo info;
    wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
    info.nextInChain = &subgroupMatrixConfigs;
    ASSERT_EQ(adapter.GetInfo(&info), wgpu::Status::Success);

    // Test each supported config.
    for (size_t i = 0; i < subgroupMatrixConfigs.configCount; i++) {
        auto& config = subgroupMatrixConfigs.configs[i];

        TestSubgroupMatrixConfig(config, op, info.subgroupMaxSize, columnMajor);
    }
}

DAWN_INSTANTIATE_TEST_P(SubgroupMatrix_MatrixScalarArithmeticTest,
                        {
                            D3D12Backend(),
                            MetalBackend(),
                            VulkanBackend(),
                        },
                        {
                            // MatrixOp
                            MatrixOp::MatrixScalarAdd,
                            MatrixOp::MatrixScalarSubtract,
                            MatrixOp::MatrixScalarMultiply,
                        },
                        {
                            // In column-major or not
                            true,
                            false,
                        });

using InputColumnMajor = bool;
using ConstOffset = bool;
using ArrayBytes = uint32_t;
DAWN_TEST_PARAM_STRUCT(MatrixStoreParams, InputColumnMajor, ArrayBytes, ConstOffset);
class SubgroupMatrix_MatrixStoreTest : public SubgroupMatrixTestBase<MatrixStoreParams> {
  protected:
    std::vector<wgpu::FeatureName> GetRequiredFeatures() override {
        std::vector<wgpu::FeatureName> features;
        if (SupportsFeatures({wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix})) {
            features.push_back(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix);
        }
        if (SupportsFeatures({wgpu::FeatureName::ShaderF16})) {
            features.push_back(wgpu::FeatureName::ShaderF16);
        }
        return features;
    }

    static bool NeedsF16(const wgpu::SubgroupMatrixConfig& config, uint32_t array_bytes) {
        return config.componentType == wgpu::SubgroupMatrixComponentType::F16 ||
               config.resultComponentType == wgpu::SubgroupMatrixComponentType::F16 ||
               array_bytes == 2 || array_bytes == 4;
    }

    wgpu::ComputePipeline GetComputePipelineFromSubgroupMatrixConfig(
        const wgpu::SubgroupMatrixConfig& config,
        uint32_t subgroupMaxSize,
        bool inputColumnMajor,
        bool constOffset,
        uint32_t array_bytes,
        uint32_t offsetMultiple) {
        uint32_t mat_ele_bytes = ComponentTypeToByteSize(config.componentType);
        uint32_t factor =
            std::max(array_bytes, mat_ele_bytes) / std::min(array_bytes, mat_ele_bytes);
        std::string factor_operator = array_bytes < mat_ele_bytes ? "*" : "/";
        std::string array_type;
        switch (array_bytes) {
            case 2:
                array_type = "f16";
                break;
            case 4:
                array_type = "vec2h";
                break;
            case 8:
                array_type = "vec2u";
                break;
            case 16:
                array_type = "vec4u";
                break;
        }

        // Generate a shader that stores a subgroup matrix into a storage buffer.
        std::ostringstream shader;
        shader << "enable chromium_experimental_subgroup_matrix;\n";
        if (NeedsF16(config, array_bytes)) {
            shader << "enable f16;\n";
        }
        shader << "\n";
        shader << "alias ComponentType = " << ComponentTypeToWgslType(config.componentType)
               << ";\n";
        shader << "alias ArrayType = " << array_type << ";\n\n";
        shader << "alias InputType = subgroup_matrix_left<ComponentType, K, M>;\n";
        shader << "const K = " << config.K << ";\n";
        shader << "const M = " << config.M << ";\n";

        if (constOffset) {
            shader << "const kStoreOffset = K * M * " << offsetMultiple;
            // Offset in terms of ArrayType
            shader << " " << factor_operator << " " << factor;
            shader << ";\n";
        } else {
            shader << "var<immediate> kStoreOffset : u32;\n";
        }

        shader << "const stride = " << (inputColumnMajor ? "M" : "K");
        // Offset in terms of ArrayType
        shader << " " << factor_operator << " " << factor;
        shader << ";\n";

        shader << "const kInputArraySize = K * M";
        shader << " " << factor_operator << " " << factor << ";\n";

        shader << "const SubgroupMaxSize = " << subgroupMaxSize << ";\n";
        shader << R"(
@group(0) @binding(0) var<storage, read>       input : array<ArrayType>;
@group(0) @binding(1) var<storage, read_write> output : array<ArrayType>;

@compute @workgroup_size(SubgroupMaxSize)
fn main() {
)";

        if (inputColumnMajor) {
            shader << "let input_matrix = subgroupMatrixLoad<InputType, col_major>(&input, 0, "
                      "stride);\n";
            shader << "subgroupMatrixStore<col_major>(&output, kStoreOffset, input_matrix, "
                      "stride);\n";
        } else {
            shader << "let input_matrix = subgroupMatrixLoad<InputType, row_major>(&input,  0, "
                      "stride);\n";
            shader << "subgroupMatrixStore<row_major>(&output, kStoreOffset, input_matrix, "
                      "stride);\n";
        }

        shader << "\n}";

        return CreateComputePipelineWithErrorCheck(shader.str(), config);
    }

    void TestSubgroupMatrixConfig(const wgpu::SubgroupMatrixConfig& config,
                                  uint32_t subgroupMaxSize,
                                  bool inputColumnMajor,
                                  bool constOffset,
                                  uint32_t array_bytes) {
        SCOPED_TRACE("array_bytes = " + std::to_string(array_bytes));

        // Create the input matrix and fill it with values.
        Matrix inputMatrix(config.K, config.M, config.componentType, inputColumnMajor);
        inputMatrix.Fill(0);

        // Create the input buffer and copy the input matrix to it.
        wgpu::BufferDescriptor inputDescriptor{
            .usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::Storage,
            .size = inputMatrix.TotalByteSize(),
            .mappedAtCreation = true,
        };
        wgpu::Buffer inputBuffer = device.CreateBuffer(&inputDescriptor);
        memcpy(inputBuffer.GetMappedRange(), inputMatrix.data, inputMatrix.TotalByteSize());
        inputBuffer.Unmap();

        const uint32_t numOffsets = 3;
        uint64_t storeOffset = inputMatrix.TotalByteSize();

        // Create the output buffer.
        wgpu::BufferDescriptor outputDescriptor{
            .usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst |
                     wgpu::BufferUsage::Storage,
            .size = inputMatrix.TotalByteSize() * numOffsets,
        };
        wgpu::Buffer output = device.CreateBuffer(&outputDescriptor);

        // Create pipelines and bind groups.
        std::vector<wgpu::ComputePipeline> pipelines(numOffsets);
        std::vector<wgpu::BindGroup> bindGroups(numOffsets);
        for (uint32_t i = 0; i < numOffsets; i++) {
            // In the tests we use a compute pipeline to store a subgroup matrix into a storage
            // buffer and check if the data in the buffer matches the expectation.
            pipelines[i] = GetComputePipelineFromSubgroupMatrixConfig(
                config, subgroupMaxSize, inputColumnMajor, constOffset, array_bytes, i);
            if (!pipelines[i]) {
                continue;
            }
            bindGroups[i] = utils::MakeBindGroup(device, pipelines[i].GetBindGroupLayout(0),
                                                 {{0, inputBuffer}, {1, output}});
        }

        std::vector<uint8_t> zeroes(inputMatrix.TotalByteSize() * numOffsets,
                                    static_cast<uint8_t>(0));
        for (uint32_t i = 0; i < numOffsets; i++) {
            const uint32_t offset = storeOffset * i;

            if (!pipelines[i]) {
                continue;
            }

            wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
            wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
            pass.SetPipeline(pipelines[i]);
            if (!constOffset) {
                uint32_t shaderOffset = offset;
                shaderOffset /= array_bytes;
                pass.SetImmediates(0, &shaderOffset, 4);
            }
            pass.SetBindGroup(0, bindGroups[i]);
            pass.DispatchWorkgroups(1);
            pass.End();

            wgpu::CommandBuffer commands = encoder.Finish();
            queue.WriteBuffer(output, 0, zeroes.data(), zeroes.size());
            queue.Submit(1, &commands);

            // Verify the result in the output buffer.
            if (i > 0) {
                std::vector<uint8_t> zeroBuffer(offset, static_cast<uint8_t>(0));
                EXPECT_BUFFER_U8_RANGE_EQ(zeroBuffer.data(), output, 0, zeroBuffer.size())
                    << "pre-offset zeroes\n"
                    << config << "\n"
                    << "\noffset_bytes = " << offset;
            }
            EXPECT_MATRIX_EQ(inputMatrix, output, offset)
                << config << "\narray_bytes = " << array_bytes;
            if (i < numOffsets - 1) {
                std::vector<uint8_t> zeroBuffer((numOffsets - i - 1) * storeOffset,
                                                static_cast<uint8_t>(0));
                EXPECT_BUFFER_U8_RANGE_EQ(zeroBuffer.data(), output, (i + 1) * storeOffset,
                                          zeroBuffer.size())
                    << "post-offset zeroes\n"
                    << config << "\n"
                    << "\noffset_bytes = " << offset;
            }
        }
    }
};

TEST_P(SubgroupMatrix_MatrixStoreTest, MatrixStoreWithOffset) {
    DAWN_TEST_UNSUPPORTED_IF(
        !adapter.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix));

    // TODO(457429347): cooperative tensors don't support column major yet.
    DAWN_SUPPRESS_TEST_IF(IsApple() && HasToggleEnabled("metal_enable_tensors") &&
                          GetParam().mInputColumnMajor);

    // TODO(b/542145066): IMG has a problem with mismatched components.
    DAWN_SUPPRESS_TEST_IF(IsImgTec() && GetParam().mArrayBytes != 2);

    // Query the supported subgroup matrix configurations.
    wgpu::AdapterInfo info;
    wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
    info.nextInChain = &subgroupMatrixConfigs;
    ASSERT_EQ(adapter.GetInfo(&info), wgpu::Status::Success);

    // Test each supported config.
    for (size_t i = 0; i < subgroupMatrixConfigs.configCount; i++) {
        auto& config = subgroupMatrixConfigs.configs[i];

        if (GetParam().mArrayBytes < ComponentTypeToByteSize(config.componentType)) {
            continue;
        }

        uint32_t stride = GetParam().mInputColumnMajor ? config.M : config.K;
        uint32_t stride_bytes = stride * ComponentTypeToByteSize(config.componentType);
        if (GetParam().mArrayBytes <= stride_bytes) {
            if (NeedsF16(config, GetParam().mArrayBytes) &&
                !adapter.HasFeature(wgpu::FeatureName::ShaderF16)) {
                continue;
            }
            TestSubgroupMatrixConfig(config, info.subgroupMaxSize, GetParam().mInputColumnMajor,
                                     GetParam().mConstOffset, GetParam().mArrayBytes);
        }
    }
}

DAWN_INSTANTIATE_TEST_P(SubgroupMatrix_MatrixStoreTest,
                        {
                            D3D12Backend(),
                            MetalBackend(),
                            VulkanBackend(),
                        },
                        {
                            // Input matrix is in column-major or not
                            true,
                            false,
                        },
                        {
                            // Array element sizes
                            2u,
                            4u,
                            8u,
                            16u,
                        },
                        {
                            // Use constant for offset or not
                            true,
                            false,
                        });

// Tests that out-of-bounds subgroupMatrixLoad/subgroupMatrixStore accesses do not affect buffer
// data that lies outside of the range that is bound to the shader.
using DynamicOffset = bool;
DAWN_TEST_PARAM_STRUCT(MatrixOutOfBoundsParams, InputColumnMajor, DynamicOffset);
class SubgroupMatrix_OutOfBoundsTest : public SubgroupMatrixTestBase<MatrixOutOfBoundsParams> {
  protected:
    static constexpr uint8_t kCanaryByte = 0xCD;

    std::vector<wgpu::FeatureName> GetRequiredFeatures() override {
        std::vector<wgpu::FeatureName> features;
        if (SupportsFeatures({wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix})) {
            features.push_back(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix);
        }
        if (SupportsFeatures({wgpu::FeatureName::ShaderF16})) {
            features.push_back(wgpu::FeatureName::ShaderF16);
        }
        return features;
    }

    static bool NeedsF16(const wgpu::SubgroupMatrixConfig& config) {
        return config.componentType == wgpu::SubgroupMatrixComponentType::F16;
    }

    // Builds a shader that performs a fully in-bounds load from `input`, and an out-of-bounds
    // store into `output`.
    std::string GetStoreOutOfBoundsShader(const wgpu::SubgroupMatrixConfig& config,
                                          uint32_t subgroupMaxSize,
                                          bool inputColumnMajor) {
        const char* major = inputColumnMajor ? "col_major" : "row_major";
        std::ostringstream shader;
        shader << "enable chromium_experimental_subgroup_matrix;\n";
        if (NeedsF16(config)) {
            shader << "enable f16;\n";
        }

        std::string div = "";
        if (config.componentType == wgpu::SubgroupMatrixComponentType::I8 ||
            config.componentType == wgpu::SubgroupMatrixComponentType::U8) {
            div = " / 4";
        } else if (config.componentType == wgpu::SubgroupMatrixComponentType::Bf16) {
            div = " / 2";
        }

        shader << "\nalias ComponentType = " << ComponentTypeToWgslType(config.componentType)
               << ";\n";
        shader << "alias ArrayType = " << ComponentTypeToScalarShaderType(config.componentType)
               << ";\n";
        shader << "alias InputType = subgroup_matrix_left<ComponentType, K, M>;\n";
        shader << "const K = " << config.K << ";\n";
        shader << "const M = " << config.M << ";\n";
        shader << "const ArraySize = K * M" << div << ";\n";
        shader << "const naturalStride = " << (inputColumnMajor ? config.M : config.K) << div
               << ";\n";
        // A stride well beyond the natural minimum makes the store's accessed range extend past
        // the bound sub-range of `output`, forcing a dynamic out-of-bounds access.
        shader << "const oobStride = naturalStride * 2;\n";
        shader << "const SubgroupMaxSize = " << subgroupMaxSize << ";\n";
        shader << R"(
@group(0) @binding(0) var<storage, read>       input : array<ArrayType, ArraySize>;
@group(0) @binding(1) var<storage, read_write> output : array<ArrayType>;

@compute @workgroup_size(SubgroupMaxSize)
fn main() {
)";
        shader << "  let mat = subgroupMatrixLoad<InputType, " << major
               << ">(&input, 0, naturalStride);\n";
        shader << "  subgroupMatrixStore<" << major << ">(&output, 0, mat, oobStride);\n";
        shader << "}";
        return shader.str();
    }

    // Builds a shader that performs an out-of-bounds load from `input`.
    std::string GetLoadOutOfBoundsShader(const wgpu::SubgroupMatrixConfig& config,
                                         uint32_t subgroupMaxSize,
                                         bool inputColumnMajor) {
        const char* major = inputColumnMajor ? "col_major" : "row_major";
        std::ostringstream shader;
        shader << "enable chromium_experimental_subgroup_matrix;\n";
        if (NeedsF16(config)) {
            shader << "enable f16;\n";
        }

        std::string div = "";
        if (config.componentType == wgpu::SubgroupMatrixComponentType::I8 ||
            config.componentType == wgpu::SubgroupMatrixComponentType::U8) {
            div = " / 4";
        } else if (config.componentType == wgpu::SubgroupMatrixComponentType::Bf16) {
            div = " / 2";
        }

        shader << "\nalias ComponentType = " << ComponentTypeToWgslType(config.componentType)
               << ";\n";
        shader << "alias ArrayType = " << ComponentTypeToScalarShaderType(config.componentType)
               << ";\n";
        shader << "alias InputType = subgroup_matrix_left<ComponentType, K, M>;\n";
        shader << "const K = " << config.K << ";\n";
        shader << "const M = " << config.M << ";\n";
        shader << "const naturalStride = " << (inputColumnMajor ? config.M : config.K) << div
               << ";\n";
        // A stride well beyond the natural minimum makes the load's accessed range extend past
        // the bound sub-range of `input`, forcing a dynamic out-of-bounds access.
        shader << "const oobStride = naturalStride * 2;\n";
        shader << "const kStoreOffset = K * M" << div << ";\n";
        shader << "const SubgroupMaxSize = " << subgroupMaxSize << ";\n";
        shader << R"(
@group(0) @binding(0) var<storage, read>       input : array<ArrayType>;
@group(0) @binding(1) var<storage, read_write> output : array<ArrayType, kStoreOffset * 2>;

@compute @workgroup_size(SubgroupMaxSize)
fn main() {
)";
        shader << "  let mat = subgroupMatrixLoad<InputType, " << major
               << ">(&input, 0, oobStride);\n";
        shader << "  subgroupMatrixStore<" << major
               << ">(&output, kStoreOffset, mat, naturalStride);\n";
        shader << "}";
        return shader.str();
    }

    wgpu::ComputePipeline MakePipeline(const std::string& source,
                                       wgpu::BindGroupLayout bgl,
                                       const wgpu::SubgroupMatrixConfig& config) {
        return CreateComputePipelineWithErrorCheck(source, config,
                                                   utils::MakeBasicPipelineLayout(device, &bgl));
    }

    wgpu::BindGroupLayout MakeBindGroupLayout(bool inputIsDynamic, bool outputIsDynamic) {
        return utils::MakeBindGroupLayout(
            device,
            {{0, wgpu::ShaderStage::Compute, wgpu::BufferBindingType::ReadOnlyStorage,
              inputIsDynamic},
             {1, wgpu::ShaderStage::Compute, wgpu::BufferBindingType::Storage, outputIsDynamic}});
    }

    uint32_t GetDynamicOffset(bool useDynamicOffset) {
        return useDynamicOffset ? GetSupportedLimits().minStorageBufferOffsetAlignment : 0u;
    }

    void TestStoreOutOfBounds(const wgpu::SubgroupMatrixConfig& config,
                              uint32_t subgroupMaxSize,
                              bool inputColumnMajor,
                              bool useDynamicOffset) {
        wgpu::BindGroupLayout bgl = MakeBindGroupLayout(false, useDynamicOffset);
        wgpu::ComputePipeline pipeline = MakePipeline(
            GetStoreOutOfBoundsShader(config, subgroupMaxSize, inputColumnMajor), bgl, config);
        if (!pipeline) {
            return;
        }

        Matrix inputMatrix(config.K, config.M, config.componentType, inputColumnMajor);
        inputMatrix.Fill(0);
        wgpu::Buffer inputBuffer =
            utils::CreateBufferFromData(device, inputMatrix.data, inputMatrix.TotalByteSize(),
                                        wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::Storage);

        uint64_t minBindingSize = inputMatrix.TotalByteSize();
        uint32_t dynamicOffset = GetDynamicOffset(useDynamicOffset);
        uint64_t physicalOutputSize = dynamicOffset + minBindingSize * 2;
        std::vector<uint8_t> canary(physicalOutputSize, kCanaryByte);
        wgpu::Buffer output =
            utils::CreateBufferFromData(device, canary.data(), physicalOutputSize,
                                        wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::Storage);

        wgpu::BindGroup bindGroup =
            utils::MakeBindGroup(device, bgl, {{0, inputBuffer}, {1, output, 0, minBindingSize}});
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup, useDynamicOffset ? 1 : 0, &dynamicOffset);
        pass.DispatchWorkgroups(1);
        pass.End();
        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);

        // Only `output[dynamicOffset, dynamicOffset + minBindingSize)` is bound to the shader;
        // everything outside of that is not accessible and must retain its canary value,
        // regardless of how the out-of-bounds store is handled.
        if (dynamicOffset > 0) {
            std::vector<uint8_t> expectedHead(dynamicOffset, kCanaryByte);
            EXPECT_BUFFER_U8_RANGE_EQ(expectedHead.data(), output, 0, dynamicOffset) << config;
        }
        uint64_t tailOffset = dynamicOffset + minBindingSize;
        std::vector<uint8_t> expectedCanary(physicalOutputSize - tailOffset, kCanaryByte);
        EXPECT_BUFFER_U8_RANGE_EQ(expectedCanary.data(), output, static_cast<uint32_t>(tailOffset),
                                  static_cast<uint32_t>(expectedCanary.size()))
            << config;
    }

    void TestLoadOutOfBounds(const wgpu::SubgroupMatrixConfig& config,
                             uint32_t subgroupMaxSize,
                             bool inputColumnMajor,
                             bool useDynamicOffset) {
        wgpu::BindGroupLayout bgl = MakeBindGroupLayout(useDynamicOffset, false);
        wgpu::ComputePipeline pipeline = MakePipeline(
            GetLoadOutOfBoundsShader(config, subgroupMaxSize, inputColumnMajor), bgl, config);
        if (!pipeline) {
            return;
        }

        Matrix inputMatrix(config.K, config.M, config.componentType, inputColumnMajor);
        inputMatrix.Fill(0);
        uint64_t inputBindingSize = inputMatrix.TotalByteSize();
        uint32_t dynamicOffset = GetDynamicOffset(useDynamicOffset);
        // Pad the input buffer past the bound range so that an unclamped load reads memory that is
        // still inside the buffer but outside of the binding.
        std::vector<uint8_t> inputData(dynamicOffset + inputBindingSize * 2, kCanaryByte);
        dawn::Span<uint8_t>(inputData)
            .subspan(dynamicOffset, inputBindingSize)
            .CopyFrom(dawn::Span<uint8_t>(inputMatrix.data.get(), inputBindingSize));
        wgpu::Buffer inputBuffer =
            utils::CreateBufferFromData(device, inputData.data(), inputData.size(),
                                        wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::Storage);

        uint64_t storeOffset = inputMatrix.TotalByteSize();
        uint64_t outputSize = storeOffset * 2;
        std::vector<uint8_t> canary(outputSize, kCanaryByte);
        wgpu::Buffer output =
            utils::CreateBufferFromData(device, canary.data(), outputSize,
                                        wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::Storage);

        wgpu::BindGroup bindGroup =
            utils::MakeBindGroup(device, bgl, {{0, inputBuffer, 0, inputBindingSize}, {1, output}});
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup, useDynamicOffset ? 1 : 0, &dynamicOffset);
        pass.DispatchWorkgroups(1);
        pass.End();
        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);

        // The shader only ever writes into `output[storeOffset, storeOffset + storeOffset)`. The
        // first half of `output` is never targeted by the shader, so the out-of-bounds load must
        // not have any effect on it, no matter what values it ends up loading.
        std::vector<uint8_t> expectedCanary(storeOffset, kCanaryByte);
        EXPECT_BUFFER_U8_RANGE_EQ(expectedCanary.data(), output, 0,
                                  static_cast<uint32_t>(storeOffset))
            << config;
    }
};

TEST_P(SubgroupMatrix_OutOfBoundsTest, StoreOutOfBoundsDoesNotAffectDataOutsideRange) {
    DAWN_TEST_UNSUPPORTED_IF(
        !adapter.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix));

    // TODO(457429347): cooperative tensors don't support column major yet.
    DAWN_SUPPRESS_TEST_IF(IsApple() && HasToggleEnabled("metal_enable_tensors") &&
                          GetParam().mInputColumnMajor);

    wgpu::AdapterInfo info;
    wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
    info.nextInChain = &subgroupMatrixConfigs;
    ASSERT_EQ(adapter.GetInfo(&info), wgpu::Status::Success);

    for (const auto& config : dawn::Span<const wgpu::SubgroupMatrixConfig>(
             subgroupMatrixConfigs.configs, subgroupMatrixConfigs.configCount)) {
        // Only test f16 right now as i8 and u8 have not been well supported on D3D12 backends yet.
        if (Is8Bit(config.componentType)) {
            continue;
        }
        if (NeedsF16(config) && !adapter.HasFeature(wgpu::FeatureName::ShaderF16)) {
            continue;
        }
        TestStoreOutOfBounds(config, info.subgroupMaxSize, GetParam().mInputColumnMajor,
                             GetParam().mDynamicOffset);
    }
}

TEST_P(SubgroupMatrix_OutOfBoundsTest, LoadOutOfBoundsDoesNotAffectDataOutsideRange) {
    DAWN_TEST_UNSUPPORTED_IF(
        !adapter.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix));

    // TODO(457429347): cooperative tensors don't support column major yet.
    DAWN_SUPPRESS_TEST_IF(IsApple() && HasToggleEnabled("metal_enable_tensors") &&
                          GetParam().mInputColumnMajor);

    wgpu::AdapterInfo info;
    wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
    info.nextInChain = &subgroupMatrixConfigs;
    ASSERT_EQ(adapter.GetInfo(&info), wgpu::Status::Success);

    for (const auto& config : dawn::Span<const wgpu::SubgroupMatrixConfig>(
             subgroupMatrixConfigs.configs, subgroupMatrixConfigs.configCount)) {
        // Only test f16 right now as i8 and u8 have not been well supported on D3D12 backends yet.
        if (Is8Bit(config.componentType)) {
            continue;
        }
        if (NeedsF16(config) && !adapter.HasFeature(wgpu::FeatureName::ShaderF16)) {
            continue;
        }
        TestLoadOutOfBounds(config, info.subgroupMaxSize, GetParam().mInputColumnMajor,
                            GetParam().mDynamicOffset);
    }
}

DAWN_INSTANTIATE_TEST_P(SubgroupMatrix_OutOfBoundsTest,
                        {
                            D3D12Backend(),
                            MetalBackend(),
                            VulkanBackend(),
                        },
                        {
                            // Input matrix is in column-major or not
                            true,
                            false,
                        },
                        {
                            // The buffer accessed out of bounds uses a dynamic offset or not
                            true,
                            false,
                        });

using WithArgument = bool;
DAWN_TEST_PARAM_STRUCT(MatrixConstructorParams, WithArgument);
class SubgroupMatrix_MatrixConstructorTest
    : public SubgroupMatrixTestBase<MatrixConstructorParams> {
  protected:
    std::vector<wgpu::FeatureName> GetRequiredFeatures() override {
        std::vector<wgpu::FeatureName> features;
        if (SupportsFeatures({wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix})) {
            features.push_back(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix);
        }
        if (SupportsFeatures({wgpu::FeatureName::ShaderF16})) {
            features.push_back(wgpu::FeatureName::ShaderF16);
        }
        return features;
    }

    wgpu::ComputePipeline GetComputePipelineFromSubgroupMatrixConfig(
        const wgpu::SubgroupMatrixConfig& config,
        uint32_t subgroupMaxSize,
        bool withArgument) {
        // Generate a shader that constructs a subgroup matrix and stores it into a storage buffer.
        std::ostringstream shader;
        shader << "enable chromium_experimental_subgroup_matrix;\n";
        if (config.componentType == wgpu::SubgroupMatrixComponentType::F16 ||
            config.resultComponentType == wgpu::SubgroupMatrixComponentType::F16) {
            shader << "enable f16;\n";
        }
        shader << "\n";
        shader << "alias ComponentType = " << ComponentTypeToWgslType(config.componentType)
               << ";\n";
        shader << "alias ArrayType = " << ComponentTypeToScalarShaderType(config.componentType)
               << ";\n\n";
        shader << "const K = " << config.K << ";\n";
        shader << "const M = " << config.M << ";\n";

        shader << "const kOutputArraySize = (K * M)";
        if (config.componentType == wgpu::SubgroupMatrixComponentType::U8 ||
            config.componentType == wgpu::SubgroupMatrixComponentType::I8) {
            shader << "/4";
        } else if (config.componentType == wgpu::SubgroupMatrixComponentType::Bf16) {
            shader << "/2";
        }
        shader << ";\n";

        shader << "const kStride = K";
        if (config.componentType == wgpu::SubgroupMatrixComponentType::U8 ||
            config.componentType == wgpu::SubgroupMatrixComponentType::I8) {
            shader << "/4";
        } else if (config.componentType == wgpu::SubgroupMatrixComponentType::Bf16) {
            shader << "/2";
        }
        shader << ";\n";

        shader << "const SubgroupMaxSize = " << subgroupMaxSize << ";\n";
        shader << R"(
@group(0) @binding(1) var<storage, read_write> output : array<ArrayType, kOutputArraySize>;

@compute @workgroup_size(SubgroupMaxSize)
fn main() {
)";

        std::string loadInput;
        std::string storeResult;
        loadInput = "let input_matrix = subgroup_matrix_left<ComponentType, K, M>(";
        if (withArgument) {
            loadInput += '5';
        }
        loadInput += ");";
        storeResult = "subgroupMatrixStore<row_major>(&output, 0, input_matrix, kStride);";

        shader << loadInput << "\n" << storeResult << "\n\n}";

        return CreateComputePipelineWithErrorCheck(shader.str(), config);
    }

    void TestSubgroupMatrixConfig(const wgpu::SubgroupMatrixConfig& config,
                                  uint32_t subgroupMaxSize,
                                  bool withArgument) {
        // In the tests we use a compute pipeline to construct a subgroup matrix and store it into a
        // storage buffer and check if the data in the buffer matches the expectation.
        wgpu::ComputePipeline pipeline =
            GetComputePipelineFromSubgroupMatrixConfig(config, subgroupMaxSize, withArgument);
        if (!pipeline) {
            return;
        }

        Matrix inputMatrix(config.K, config.M, config.componentType, false);

        // Create the output buffer.
        wgpu::BufferDescriptor outputDescriptor{
            .usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::Storage,
            .size = inputMatrix.TotalByteSize(),
        };
        wgpu::Buffer output = device.CreateBuffer(&outputDescriptor);
        wgpu::BindGroup bindGroup =
            utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{1, output}});
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);

        // Verify the result in the output buffer.
        Matrix expected(config.K, config.M, config.componentType, false);
        GenerateReferenceResult(expected, withArgument);
        EXPECT_MATRIX_EQ(expected, output, 0) << config;
    }

    void GenerateReferenceResult(Matrix& expected, bool withArgument) {
        const bool is_float = IsFloatComponentType(expected.component_type);
        for (uint32_t r = 0; r < expected.rows; r++) {
            for (uint32_t c = 0; c < expected.cols; c++) {
                if (is_float) {
                    float ref = 0.f;
                    if (withArgument) {
                        ref += 5.f;
                    }

                    expected.SetFloat(ref, c, r);
                } else {
                    int64_t ref = 0;
                    if (withArgument) {
                        ref = 5;
                    }
                    expected.SetInt(ref, c, r);
                }
            }
        }
    }
};

TEST_P(SubgroupMatrix_MatrixConstructorTest, MatrixConstruct) {
    DAWN_TEST_UNSUPPORTED_IF(
        !adapter.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix));

    // TODO(crbug.com/492539239): Access violation during test teardown.
    DAWN_SUPPRESS_TEST_IF(IsWindows11() && IsAMD() && IsVulkan());

    // Query the supported subgroup matrix configurations.
    wgpu::AdapterInfo info;
    wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
    info.nextInChain = &subgroupMatrixConfigs;
    ASSERT_EQ(adapter.GetInfo(&info), wgpu::Status::Success);

    // Test each supported config.
    for (size_t i = 0; i < subgroupMatrixConfigs.configCount; i++) {
        auto& config = subgroupMatrixConfigs.configs[i];

        TestSubgroupMatrixConfig(config, info.subgroupMaxSize, GetParam().mWithArgument);
    }
}

DAWN_INSTANTIATE_TEST_P(SubgroupMatrix_MatrixConstructorTest,
                        {
                            D3D12Backend(),
                            MetalBackend(),
                            VulkanBackend(),
                        },
                        {
                            // Pass an argument to the constructor
                            true,
                            false,
                        });

using TileDim = uint32_t;
using WorkgroupSize = uint32_t;
DAWN_TEST_PARAM_STRUCT(TiledMatrixMultiplyParams, TileDim, WorkgroupSize);
class SubgroupMatrix_TiledMatrixMultiplyTest
    : public SubgroupMatrixTestBase<TiledMatrixMultiplyParams> {
  protected:
    using DawnTestBase::SupportsFeatures;

    std::vector<wgpu::FeatureName> GetRequiredFeatures() override {
        std::vector<wgpu::FeatureName> features;
        if (SupportsFeatures({wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix})) {
            features.push_back(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix);
        }
        if (SupportsFeatures({wgpu::FeatureName::ShaderF16})) {
            features.push_back(wgpu::FeatureName::ShaderF16);
        }
        if (SupportsFeatures({wgpu::FeatureName::Subgroups})) {
            features.push_back(wgpu::FeatureName::Subgroups);
        }
        return features;
    }

    void GetRequiredLimits(const dawn::utils::ComboLimits& supported,
                           dawn::utils::ComboLimits& required) override {
        required.maxComputeWorkgroupSizeX = supported.maxComputeWorkgroupSizeX;
        required.maxComputeWorkgroupSizeY = supported.maxComputeWorkgroupSizeY;
        required.maxComputeWorkgroupSizeZ = supported.maxComputeWorkgroupSizeZ;
        required.maxComputeInvocationsPerWorkgroup = supported.maxComputeInvocationsPerWorkgroup;
    }
};

// This is a slightly more interesting test of subgroup matrix types.
// It is also used to cover an issue with the MSL compiler described in crbug.com/443794633.
TEST_P(SubgroupMatrix_TiledMatrixMultiplyTest, MatrixMultiply) {
    // We will test a single workgroup that processes a matrix with size (N*kTileDim, M*kTileDim).
    const uint32_t kTileDim = GetParam().mTileDim;
    const uint32_t kWorkgroupSize = GetParam().mWorkgroupSize;

    DAWN_TEST_UNSUPPORTED_IF(
        !adapter.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix));

    // TODO(crbug.com/492539239): Access violation during test teardown.
    DAWN_SUPPRESS_TEST_IF(IsWindows11() && IsAMD() && IsVulkan());

    // TODO(525518027): On AMD Radeon RX 9060 XT, Windows Vulkan, getting invalid results for tile
    // dim 32
    DAWN_SUPPRESS_TEST_IF(IsAMD() && IsVulkan() && IsWindows() && kTileDim == 32);
    // TODO(525518027): On AMD Radeon RX 9060 XT, Windows D3D12, hanging during
    // CreateComputePipeline for tile dim 32
    DAWN_SUPPRESS_TEST_IF(IsAMD() && IsD3D12() && IsWindows() && kTileDim == 32);

    // TODO(crbug.com/477645284): Fails on Mac with Metal Shader Validation.
    DAWN_SUPPRESS_TEST_IF(IsMetal() && IsFullBackendValidationEnabled() && kTileDim >= 16);

    // Tests all pass, but runtime is too large.
    DAWN_SUPPRESS_TEST_IF(IsAndroid() && IsARM() && kTileDim >= 16);

    // Query the supported subgroup matrix configurations.
    wgpu::AdapterInfo info;
    wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
    info.nextInChain = &subgroupMatrixConfigs;
    ASSERT_EQ(adapter.GetInfo(&info), wgpu::Status::Success);

    const auto& supportedLimits = GetSupportedLimits();
    DAWN_TEST_UNSUPPORTED_IF(kWorkgroupSize > supportedLimits.maxComputeWorkgroupSizeX);
    DAWN_TEST_UNSUPPORTED_IF(kWorkgroupSize > supportedLimits.maxComputeInvocationsPerWorkgroup);
    DAWN_TEST_UNSUPPORTED_IF(kWorkgroupSize < info.subgroupMaxSize);
    // Pipeline creation may fail (gracefully) for some large tile and workgroup sizes.
    // The test will not fail in these cases, but we should make sure that the smallest cases always
    // pass so that we know the test isn't completely broken.
    const bool mustPass = kTileDim <= 2 && kWorkgroupSize == info.subgroupMaxSize;

    // Test each supported config.
    for (size_t i = 0; i < subgroupMatrixConfigs.configCount; i++) {
        auto& config = subgroupMatrixConfigs.configs[i];
        uint32_t resultComponentByteSize = ComponentTypeToByteSize(config.resultComponentType);

        std::stringstream configInfo;
        configInfo << "Testing " << config;
        SCOPED_TRACE(configInfo.str());

        const uint32_t matrix_cols = config.N * kTileDim;
        const uint32_t matrix_rows = config.M * kTileDim;
        const uint32_t matrix_k = config.K * kTileDim;

        const bool comp_8bit = config.componentType == wgpu::SubgroupMatrixComponentType::U8 ||
                               config.componentType == wgpu::SubgroupMatrixComponentType::I8;
        const bool res_8bit = config.resultComponentType == wgpu::SubgroupMatrixComponentType::U8 ||
                              config.resultComponentType == wgpu::SubgroupMatrixComponentType::I8;
        const bool comp_bf16 = config.componentType == wgpu::SubgroupMatrixComponentType::Bf16;
        const bool res_bf16 = config.resultComponentType == wgpu::SubgroupMatrixComponentType::Bf16;

        // Generate a shader that performs a matrix multiplication that matches the config.
        std::ostringstream shader;
        shader << "enable chromium_experimental_subgroup_matrix;\n";
        shader << "enable subgroups;\n";
        if (config.componentType == wgpu::SubgroupMatrixComponentType::F16 ||
            config.resultComponentType == wgpu::SubgroupMatrixComponentType::F16) {
            shader << "enable f16;\n";
        }
        shader << "\n";
        shader << "alias ComponentType = " << ComponentTypeToWgslType(config.componentType)
               << ";\n";
        shader << "alias ResultComponentType = "
               << ComponentTypeToWgslType(config.resultComponentType) << ";\n";
        shader << "\n";
        shader << "alias InputArrayType = " << ComponentTypeToScalarShaderType(config.componentType)
               << ";\n";
        shader << "alias ResultArrayType = "
               << ComponentTypeToScalarShaderType(config.resultComponentType) << ";\n";
        shader << "alias LeftType = subgroup_matrix_left<ComponentType, K, M>;";
        shader << "alias RightType = subgroup_matrix_right<ComponentType, N, K>;";
        shader << "alias ResultType = subgroup_matrix_result<ResultComponentType, N, M>;";
        shader << "const M = " << config.M << ";\n";
        shader << "const N = " << config.N << ";\n";
        shader << "const K = " << config.K << ";\n";
        shader << "const kTileDim = " << kTileDim << ";\n";
        shader << "const kMatrixCols = " << matrix_cols << ";\n";
        shader << "const kMatrixRows = " << matrix_rows << ";\n";
        shader << "const kMatrixK = " << matrix_k << ";\n";
        shader << "const kWorkgroupSize = " << kWorkgroupSize << ";\n";

        shader << "const kInputArraySize = (kMatrixK*kMatrixRows + kMatrixCols*kMatrixK)";
        if (comp_8bit) {
            shader << "/4";
        } else if (comp_bf16) {
            shader << "/2";
        }
        shader << ";\n";

        shader << "const kResultArraySize = (kMatrixCols*kMatrixRows)";
        if (res_8bit) {
            shader << "/4";
        } else if (res_bf16) {
            shader << "/2";
        }
        shader << ";\n";

        std::string comp_div = "";
        if (comp_8bit) {
            comp_div = "/4";
        } else if (comp_bf16) {
            comp_div = "/2";
        }

        std::string res_div = "";
        if (res_8bit) {
            res_div = "/4";
        } else if (res_bf16) {
            res_div = "/2";
        }

        shader << R"(
@group(0) @binding(0) var<storage, read>       inputs : array<InputArrayType, kInputArraySize>;
@group(0) @binding(1) var<storage, read_write> output : array<ResultArrayType, kResultArraySize>;

@compute @workgroup_size(kWorkgroupSize)
fn main(@builtin(subgroup_id) sgid: u32,
        @builtin(num_subgroups) num_subgroups: u32) {
  // The LHS matrix is (kMatrixK * kMatrixRows) elements.
  // The RHS matrix is (kMatrixCols * kMatrixK) elements.
  // The LHS and RHS matrices are stored in the same buffer.
  // The RHS matrix starts after the LHS matrix.
  const kRhsBase = kMatrixK * kMatrixRows;

  // The workgroup will process a grid of (kTileDim * kTileDim) subgroup matrices.
  // Each subgroup will process one or more rows of this grid.
  // For example, if the kTileDim = 4 and there are two subgroups, the distribution will be:
  //            ----------- ----------- ----------- -----------
  // sgid=0 -> | tile(0,0) | tile(1,0) | tile(2,0) | tile(3,0) |
  //            ----------- ----------- ----------- -----------
  // sgid=1 -> | tile(0,1) | tile(1,1) | tile(2,1) | tile(3,1) |
  //            ----------- ----------- ----------- -----------
  // sgid=0 -> | tile(0,2) | tile(1,2) | tile(2,2) | tile(3,2) |
  //            ----------- ----------- ----------- -----------
  // sgid=1 -> | tile(0,3) | tile(1,3) | tile(2,3) | tile(3,3) |
  //            ----------- ----------- ----------- -----------
  //
  // Note: This is not a performant algorithm, but gives us a simple approach to test subgroup
  // matrices with multiple subgroups and was sufficient to trigger crbug.com/443794633.

  // Accumulate results for each tile of the output matrix.
  var acc: array<array<ResultType, kTileDim>, kTileDim>;

  for (var k = 0u; k < kMatrixK; k+=K) {
    for (var r = sgid; r < kTileDim; r += num_subgroups) {
      for (var c = 0u; c < kTileDim; c++) {
        let lhs_offset = (k + r*M*kMatrixK))" +
                      comp_div + R"(;
        let lhs_stride = kMatrixK)" +
                      comp_div + R"(;
        let lhs = subgroupMatrixLoad<LeftType, row_major>(&inputs,  lhs_offset, lhs_stride);
        let rhs_offset = (c*N + k*kMatrixCols + kRhsBase))" +
                      comp_div + R"(;
        let rhs_stride = kMatrixCols)" +
                      comp_div + R"(;
        let rhs = subgroupMatrixLoad<RightType, row_major>(&inputs, rhs_offset, rhs_stride);
        acc[r][c] = subgroupMatrixMultiplyAccumulate(lhs, rhs, acc[r][c]);
      }
    }
  }

  // Store the results to the output buffer.
  for (var r = sgid; r < kTileDim; r += num_subgroups) {
    for (var c = 0u; c < kTileDim; c++) {
      let res_offset = (c*N + r*M*kMatrixCols))" +
                      res_div + R"(;
      let res_stride = kMatrixCols)" +
                      res_div + R"(;
      subgroupMatrixStore<row_major>(&output, res_offset, acc[r][c], res_stride);
    }
  }
})";

        // Wrap pipeline creation in error scopes since it may spuriously fail with an internal
        // error for reasons beyond our control (e.g. exceeding function stack space in the MSL
        // compiler). Allow a spurious internal failure unless this is one of the small cases that
        // must always pass.
        wgpu::ComputePipeline pipeline = CreateComputePipelineWithErrorCheck(
            shader.str(), config, /*layout=*/nullptr, /*allowInternalError=*/!mustPass);
        if (!pipeline) {
            continue;
        }

        // Create the input matrices and fill them with values.
        Matrix inputLHS(matrix_k, matrix_rows, config.componentType, false);
        Matrix inputRHS(matrix_cols, matrix_k, config.componentType, false);
        Matrix acc(matrix_cols, matrix_rows, config.resultComponentType, false);
        // Offset the values for each matrix so that they are all different.
        inputLHS.Fill(0);
        inputRHS.Fill(1);
        acc.FillWithZero();

        // Create the input buffer and copy the input matrices to it.
        wgpu::BufferDescriptor inputDescriptor{
            .usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::Storage,
            .size = inputLHS.TotalByteSize() + inputRHS.TotalByteSize(),
            .mappedAtCreation = true,
        };
        wgpu::Buffer inputs = device.CreateBuffer(&inputDescriptor);
        memcpy(inputs.GetMappedRange(), inputLHS.data, inputLHS.TotalByteSize());
        memcpy(static_cast<uint8_t*>(inputs.GetMappedRange()) + inputLHS.TotalByteSize(),
               inputRHS.data, inputRHS.TotalByteSize());
        inputs.Unmap();

        // Create the output buffer.
        wgpu::BufferDescriptor outputDescriptor{
            .usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::Storage,
            .size = static_cast<uint64_t>(matrix_cols) * matrix_rows * resultComponentByteSize,
        };
        wgpu::Buffer output = device.CreateBuffer(&outputDescriptor);

        wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                         {{0, inputs}, {1, output}});
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);

        // Verify the result against a reference implementation.
        Matrix expected(matrix_cols, matrix_rows, config.resultComponentType, false);
        GenerateReferenceMatrixMultiply(expected, inputLHS, inputRHS, acc, config.K);
        EXPECT_MATRIX_EQ(expected, output, 0) << config;
    }
}

DAWN_INSTANTIATE_TEST_P(SubgroupMatrix_TiledMatrixMultiplyTest,
                        {
                            D3D12Backend(),
                            MetalBackend(),
                            VulkanBackend({"use_vulkan_memory_model"}),
                        },
                        {
                            // TileDim
                            1u,
                            2u,
                            4u,
                            8u,
                            16u,
                            32u,
                        },
                        {
                            // WorkgroupSize
                            128u,
                            256u,
                            512u,
                            1024u,
                        });

// Test loading from workgroup address space and storing to storage address space.
// The spec states that subgroupMatrixLoad/Store can operate on both workgroup and storage.
DAWN_TEST_PARAM_STRUCT(WorkgroupLoadStoreParams, InputColumnMajor);
class SubgroupMatrix_WorkgroupLoadStoreTest
    : public SubgroupMatrixTestBase<WorkgroupLoadStoreParams> {
  protected:
    std::vector<wgpu::FeatureName> GetRequiredFeatures() override {
        std::vector<wgpu::FeatureName> features;
        if (SupportsFeatures({wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix})) {
            features.push_back(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix);
        }
        if (SupportsFeatures({wgpu::FeatureName::ShaderF16})) {
            features.push_back(wgpu::FeatureName::ShaderF16);
        }
        return features;
    }

    wgpu::ComputePipeline GetComputePipelineFromSubgroupMatrixConfig(
        const wgpu::SubgroupMatrixConfig& config,
        uint32_t subgroupMaxSize,
        bool columnMajor) {
        std::ostringstream shader;
        shader << "enable chromium_experimental_subgroup_matrix;\n";
        if (config.componentType == wgpu::SubgroupMatrixComponentType::F16 ||
            config.resultComponentType == wgpu::SubgroupMatrixComponentType::F16) {
            shader << "enable f16;\n";
        }
        shader << "\n";
        shader << "alias ComponentType = " << ComponentTypeToWgslType(config.componentType)
               << ";\n";
        shader << "alias ArrayType = " << ComponentTypeToScalarShaderType(config.componentType)
               << ";\n\n";
        shader << "alias InputType = subgroup_matrix_left<ComponentType, K, M>;\n";
        shader << "const K = " << config.K << ";\n";
        shader << "const M = " << config.M << ";\n";

        shader << "const kArraySize = K * M";
        if (Is8Bit(config.componentType)) {
            shader << " / 4";
        } else if (config.componentType == wgpu::SubgroupMatrixComponentType::Bf16) {
            shader << " / 2";
        }
        shader << ";\n";

        shader << "const SubgroupMaxSize = " << subgroupMaxSize << ";\n";

        shader << "const kStride = " << (columnMajor ? "M" : "K");
        if (Is8Bit(config.componentType)) {
            shader << " / 4";
        } else if (config.componentType == wgpu::SubgroupMatrixComponentType::Bf16) {
            shader << " / 2";
        }
        shader << ";\n";

        shader << R"(
@group(0) @binding(0) var<storage, read>       input : array<ArrayType, kArraySize>;
@group(0) @binding(1) var<storage, read_write> output : array<ArrayType, kArraySize>;

var<workgroup> wg_data : array<ArrayType, kArraySize>;

@compute @workgroup_size(SubgroupMaxSize)
fn main(@builtin(local_invocation_index) lid: u32) {
  // Copy data from storage to workgroup memory.
  for (var i = lid; i < kArraySize; i += SubgroupMaxSize) {
    wg_data[i] = input[i];
  }
  workgroupBarrier();

  // Load the matrix from workgroup memory.
)";

        if (columnMajor) {
            shader << "  let mat = subgroupMatrixLoad<InputType, col_major>(&wg_data, 0, "
                      "kStride);\n";
            shader << "  // Store to storage buffer.\n";
            shader << "  subgroupMatrixStore<col_major>(&output, 0, mat, kStride);\n";
        } else {
            shader << "  let mat = subgroupMatrixLoad<InputType, row_major>(&wg_data, 0, "
                      "kStride);\n";
            shader << "  // Store to storage buffer.\n";
            shader << "  subgroupMatrixStore<row_major>(&output, 0, mat, kStride);\n";
        }

        shader << "}\n";

        return CreateComputePipelineWithErrorCheck(shader.str(), config);
    }

    void TestSubgroupMatrixConfig(const wgpu::SubgroupMatrixConfig& config,
                                  uint32_t subgroupMaxSize,
                                  bool columnMajor) {
        wgpu::ComputePipeline pipeline =
            GetComputePipelineFromSubgroupMatrixConfig(config, subgroupMaxSize, columnMajor);
        if (!pipeline) {
            return;
        }

        Matrix inputMatrix(config.K, config.M, config.componentType, columnMajor);
        inputMatrix.Fill(0);

        // Create the input buffer.
        wgpu::BufferDescriptor inputDescriptor{
            .usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::Storage,
            .size = inputMatrix.TotalByteSize(),
            .mappedAtCreation = true,
        };
        wgpu::Buffer inputBuffer = device.CreateBuffer(&inputDescriptor);
        memcpy(inputBuffer.GetMappedRange(), inputMatrix.data, inputMatrix.TotalByteSize());
        inputBuffer.Unmap();

        // Create the output buffer.
        wgpu::BufferDescriptor outputDescriptor{
            .usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::Storage,
            .size = inputMatrix.TotalByteSize(),
        };
        wgpu::Buffer output = device.CreateBuffer(&outputDescriptor);

        wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                         {{0, inputBuffer}, {1, output}});
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);

        // Verify: data loaded from workgroup and stored to storage should match the original input.
        EXPECT_MATRIX_EQ(inputMatrix, output, 0) << config;
    }
};

// Test loading from workgroup address space and storing to storage.
TEST_P(SubgroupMatrix_WorkgroupLoadStoreTest, WorkgroupLoadStore) {
    DAWN_TEST_UNSUPPORTED_IF(
        !adapter.HasFeature(wgpu::FeatureName::ChromiumExperimentalSubgroupMatrix));

    // TODO(457429347): cooperative tensors don't support column major yet.
    DAWN_SUPPRESS_TEST_IF(IsApple() && HasToggleEnabled("metal_enable_tensors") &&
                          GetParam().mInputColumnMajor);

    bool columnMajor = GetParam().mInputColumnMajor;

    // Query the supported subgroup matrix configurations.
    wgpu::AdapterInfo info;
    wgpu::AdapterPropertiesSubgroupMatrixConfigs subgroupMatrixConfigs;
    info.nextInChain = &subgroupMatrixConfigs;
    ASSERT_EQ(adapter.GetInfo(&info), wgpu::Status::Success);

    for (size_t i = 0; i < subgroupMatrixConfigs.configCount; i++) {
        auto& config = subgroupMatrixConfigs.configs[i];

        TestSubgroupMatrixConfig(config, info.subgroupMaxSize, columnMajor);
    }
}

DAWN_INSTANTIATE_TEST_P(SubgroupMatrix_WorkgroupLoadStoreTest,
                        {
                            D3D12Backend(),
                            MetalBackend(),
                            VulkanBackend(),
                        },
                        {
                            // Column-major or row-major
                            true,
                            false,
                        });

}  // anonymous namespace
}  // namespace dawn
