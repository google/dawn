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

#include <gtest/gtest.h>

#include "src/dawn/common/GPUInfo.h"

namespace dawn {
namespace {

//  Intel D3D12
const gpu_info::IntelWindowsDriverVersion version1 = {20, 19, 15, 5107};
const gpu_info::IntelWindowsDriverVersion version2 = {21, 20, 16, 5077};
const gpu_info::IntelWindowsDriverVersion version3 = {27, 20, 100, 9946};
const gpu_info::IntelWindowsDriverVersion version4 = {27, 20, 101, 2003};
// Intel Vulkan
const gpu_info::IntelWindowsDriverVersion version5 = {100, 9466};
const gpu_info::IntelWindowsDriverVersion version6 = {101, 3222};
const gpu_info::IntelWindowsDriverVersion version7 = {101, 3790};

TEST(GPUInfo, CompareIntelWindowsDriverVersion) {
    EXPECT_LT(gpu_info::IntelWindowsDriverVersion(version1), version2);
    EXPECT_LT(gpu_info::IntelWindowsDriverVersion(version2), version3);
    EXPECT_LT(gpu_info::IntelWindowsDriverVersion(version3), version4);
    EXPECT_LT(gpu_info::IntelWindowsDriverVersion(version5), version6);
    EXPECT_LT(gpu_info::IntelWindowsDriverVersion(version6), version7);
    // Windows Vulkan driver releases together with D3D12 driver, so they share the same version.
    // Expect Intel D3D12 driver and Vulkan driver to be comparable.
    EXPECT_LT(gpu_info::IntelWindowsDriverVersion(version3), version6);
    EXPECT_LT(gpu_info::IntelWindowsDriverVersion(version4), version7);
}

TEST(GPUInfo, GetGen) {
    // Qualcomm GPUs
    EXPECT_EQ(gpu_info::GetQualcommACPIGen(0x4D4F4351, 0x41333800),
              gpu_info::QualcommACPIGen::Adreno6xx);
    EXPECT_EQ(gpu_info::GetQualcommACPIGen(0x4D4F4351, 0x36334300),
              gpu_info::QualcommACPIGen::Adreno7xx);
    EXPECT_EQ(gpu_info::GetQualcommACPIGen(0x4D4F4351, 0x41333900),
              gpu_info::QualcommACPIGen::Unknown);

    // Intel GPUs
    EXPECT_EQ(gpu_info::GetIntelGen(0x8086, 0x9A00), gpu_info::IntelGen::Xe);
    EXPECT_EQ(gpu_info::GetIntelGen(0x8086, 0x7D00), gpu_info::IntelGen::Xe);
    EXPECT_EQ(gpu_info::GetIntelGen(0x8086, 0x6400), gpu_info::IntelGen::Xe2);
}

TEST(GPUInfo, DriverVersionToString) {
    gpu_info::DriverVersion version = {20, 19, 15, 5107};
    EXPECT_EQ("20.19.15.5107", version.ToString());
}

TEST(GPUInfo, CompareDriverVersion) {
    using gpu_info::DriverVersion;

    auto expectEqual = [](const DriverVersion& a, const DriverVersion& b) {
        EXPECT_EQ(a <=> b, std::strong_ordering::equal);
        EXPECT_EQ(b <=> a, std::strong_ordering::equal);
        EXPECT_TRUE(a == b);
        EXPECT_TRUE(b == a);
        EXPECT_FALSE(a != b);
        EXPECT_FALSE(b != a);
        EXPECT_FALSE(a < b);
        EXPECT_FALSE(b < a);
        EXPECT_FALSE(a > b);
        EXPECT_FALSE(b > a);
        EXPECT_TRUE(a <= b);
        EXPECT_TRUE(b <= a);
        EXPECT_TRUE(a >= b);
        EXPECT_TRUE(b >= a);
    };

    auto expectLess = [](const DriverVersion& a, const DriverVersion& b) {
        EXPECT_EQ(a <=> b, std::strong_ordering::less);
        EXPECT_EQ(b <=> a, std::strong_ordering::greater);
        EXPECT_FALSE(a == b);
        EXPECT_FALSE(b == a);
        EXPECT_TRUE(a != b);
        EXPECT_TRUE(b != a);
        EXPECT_TRUE(a < b);
        EXPECT_FALSE(b < a);
        EXPECT_FALSE(a > b);
        EXPECT_TRUE(b > a);
        EXPECT_TRUE(a <= b);
        EXPECT_FALSE(b <= a);
        EXPECT_FALSE(a >= b);
        EXPECT_TRUE(b >= a);
    };

    // Equal versions with identical lengths.
    expectEqual(DriverVersion(), DriverVersion());
    expectEqual(DriverVersion({25}), DriverVersion({25}));
    expectEqual(DriverVersion({25, 2}), DriverVersion({25, 2}));
    expectEqual(DriverVersion({25, 2, 3}), DriverVersion({25, 2, 3}));
    expectEqual(DriverVersion({25, 2, 3, 4}), DriverVersion({25, 2, 3, 4}));

    // Missing trailing components are treated as 0.
    expectEqual(DriverVersion(), DriverVersion({0}));
    expectEqual(DriverVersion(), DriverVersion({0, 0}));
    expectEqual(DriverVersion(), DriverVersion({0, 0, 0}));
    expectEqual(DriverVersion(), DriverVersion({0, 0, 0, 0}));
    expectEqual(DriverVersion({25}), DriverVersion({25, 0}));
    expectEqual(DriverVersion({25}), DriverVersion({25, 0, 0}));
    expectEqual(DriverVersion({25}), DriverVersion({25, 0, 0, 0}));
    expectEqual(DriverVersion({25, 2}), DriverVersion({25, 2, 0}));
    expectEqual(DriverVersion({25, 2}), DriverVersion({25, 2, 0, 0}));
    expectEqual(DriverVersion({25, 2, 0}), DriverVersion({25, 2, 0, 0}));
    expectEqual(DriverVersion({25, 2, 3}), DriverVersion({25, 2, 3, 0}));

    // Strict ordering with same lengths.
    expectLess(DriverVersion({24, 9, 9, 9}), DriverVersion({25, 0, 0, 0}));
    expectLess(DriverVersion({25, 1, 9, 9}), DriverVersion({25, 2, 0, 0}));
    expectLess(DriverVersion({25, 2, 2, 9}), DriverVersion({25, 2, 3, 0}));
    expectLess(DriverVersion({25, 2, 3, 3}), DriverVersion({25, 2, 3, 4}));

    // Strict ordering with different lengths.
    expectLess(DriverVersion(), DriverVersion({1}));
    expectLess(DriverVersion(), DriverVersion({0, 1}));
    expectLess(DriverVersion(), DriverVersion({0, 0, 0, 1}));
    expectLess(DriverVersion({25}), DriverVersion({25, 1}));
    expectLess(DriverVersion({25}), DriverVersion({25, 0, 1}));
    expectLess(DriverVersion({25}), DriverVersion({25, 0, 0, 1}));
    expectLess(DriverVersion({25, 2}), DriverVersion({25, 2, 1}));
    expectLess(DriverVersion({25, 2}), DriverVersion({25, 2, 0, 1}));
    expectLess(DriverVersion({25, 2, 0}), DriverVersion({25, 2, 0, 1}));
    expectLess(DriverVersion({25, 2, 3}), DriverVersion({25, 2, 3, 1}));
    expectLess(DriverVersion({25, 1, 9}), DriverVersion({25, 2}));
    expectLess(DriverVersion({25, 1, 9}), DriverVersion({25, 2, 0, 0}));
    expectLess(DriverVersion({25, 2, 0, 0}), DriverVersion({25, 2, 1}));
}

}  // anonymous namespace
}  // namespace dawn
