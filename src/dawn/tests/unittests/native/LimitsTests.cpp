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

#include <unordered_set>
#include <utility>

#include "src/dawn/common/Constants.h"
#include "src/dawn/common/Math.h"
#include "src/dawn/native/Adapter.h"
#include "src/dawn/native/ChainUtils.h"
#include "src/dawn/native/Device.h"
#include "src/dawn/native/Instance.h"
#include "src/dawn/native/Limits.h"
#include "src/dawn/native/PhysicalDevice.h"
#include "src/dawn/native/Toggles.h"
#include "src/dawn/native/null/DeviceNull.h"
#include "src/utils/span.h"

namespace dawn::native {
namespace {

// Test |GetDefaultLimits| returns the default for FeatureLeveL::Core.
TEST(Limits, GetDefaultLimits) {
    CombinedLimits limits = {};
    EXPECT_NE(limits.v1.maxBindGroups, 4u);

    GetDefaultLimits(&limits, wgpu::FeatureLevel::Core);

    EXPECT_EQ(limits.v1.maxBindGroups, 4u);
}

// Test |GetDefaultLimits| returns the default for FeatureLevel::Compatibility.
// Compatibility default limits are lower than Core.
TEST(Limits, GetDefaultLimits_Compat) {
    CombinedLimits limits = {};
    EXPECT_NE(limits.v1.maxColorAttachments, 4u);

    GetDefaultLimits(&limits, wgpu::FeatureLevel::Compatibility);

    EXPECT_EQ(limits.v1.maxColorAttachments, 4u);
}

// Test |ReifyDefaultLimits| populates the default for wgpu::FeatureLevel::Core
// if values are undefined.
TEST(Limits, ReifyDefaultLimits_PopulatesDefault) {
    CombinedLimits limits;
    limits.v1.maxComputeWorkgroupStorageSize = wgpu::kLimitU32Undefined;
    limits.v1.maxStorageBufferBindingSize = wgpu::kLimitU64Undefined;

    CombinedLimits reified = ReifyDefaultLimits(limits, wgpu::FeatureLevel::Core);
    EXPECT_EQ(reified.v1.maxComputeWorkgroupStorageSize, 16384u);
    EXPECT_EQ(reified.v1.maxStorageBufferBindingSize, 134217728ul);
    EXPECT_EQ(reified.compat.maxStorageBuffersInFragmentStage, 8u);
    EXPECT_EQ(reified.compat.maxStorageTexturesInFragmentStage, 4u);
    EXPECT_EQ(reified.compat.maxStorageBuffersInVertexStage, 8u);
    EXPECT_EQ(reified.compat.maxStorageTexturesInVertexStage, 4u);
}

// Test |ReifyDefaultLimits| populates the default for wgpu::FeatureLevel::Compatibility
// if values are undefined. Compatibility default limits are lower than Core.
TEST(Limits, ReifyDefaultLimits_PopulatesDefault_Compat) {
    CombinedLimits limits;
    limits.v1.maxTextureDimension1D = wgpu::kLimitU32Undefined;
    limits.v1.maxStorageBufferBindingSize = wgpu::kLimitU64Undefined;

    CombinedLimits reified = ReifyDefaultLimits(limits, wgpu::FeatureLevel::Compatibility);
    EXPECT_EQ(reified.v1.maxTextureDimension1D, 4096u);
    EXPECT_EQ(reified.v1.maxStorageBufferBindingSize, 134217728ul);
    EXPECT_EQ(reified.compat.maxStorageBuffersInFragmentStage, 4u);
    EXPECT_EQ(reified.compat.maxStorageTexturesInFragmentStage, 4u);
    EXPECT_EQ(reified.compat.maxStorageBuffersInVertexStage, 0u);
    EXPECT_EQ(reified.compat.maxStorageTexturesInVertexStage, 0u);
}

// Test |ReifyDefaultLimits| clamps to the default if
// values are worse than the default.
TEST(Limits, ReifyDefaultLimits_Clamps) {
    CombinedLimits limits;
    limits.v1.maxStorageBuffersPerShaderStage = 4;
    limits.v1.minUniformBufferOffsetAlignment = 512;

    CombinedLimits reified = ReifyDefaultLimits(limits, wgpu::FeatureLevel::Core);
    EXPECT_EQ(reified.v1.maxStorageBuffersPerShaderStage, 8u);
    EXPECT_EQ(reified.v1.minUniformBufferOffsetAlignment, 256u);
}

// Test |ValidateLimits| works to validate limits are not better
// than supported.
TEST(Limits, ValidateLimits) {
    const wgpu::FeatureLevel featureLevel = wgpu::FeatureLevel::Core;
    // Start with the default for supported.
    CombinedLimits defaults;
    GetDefaultLimits(&defaults, featureLevel);

    // Test supported == required is valid.
    {
        CombinedLimits required = defaults;
        EXPECT_TRUE(ValidateLimits(defaults, required).IsSuccess());
    }

    // Test supported == required is valid, when they are not default.
    {
        CombinedLimits supported = defaults;
        CombinedLimits required = defaults;
        supported.v1.maxBindGroups += 1;
        required.v1.maxBindGroups += 1;
        EXPECT_TRUE(ValidateLimits(supported, required).IsSuccess());
    }

    // Test that default-initialized (all undefined) is valid.
    {
        CombinedLimits required = {};
        EXPECT_TRUE(ValidateLimits(defaults, required).IsSuccess());
    }

    // Test that better than supported is invalid for "maximum" limits.
    {
        CombinedLimits required = {};
        required.v1.maxTextureDimension3D = defaults.v1.maxTextureDimension3D + 1;
        MaybeValError err = ValidateLimits(defaults, required);
        EXPECT_TRUE(err.IsError());
        err.AcquireError();
    }

    // Test that worse than supported is valid for "maximum" limits.
    {
        CombinedLimits required = {};
        required.v1.maxComputeWorkgroupSizeX = defaults.v1.maxComputeWorkgroupSizeX - 1;
        EXPECT_TRUE(ValidateLimits(defaults, required).IsSuccess());
    }

    // Test that better than min is invalid for "alignment" limits.
    {
        CombinedLimits required = {};
        required.v1.minUniformBufferOffsetAlignment =
            defaults.v1.minUniformBufferOffsetAlignment / 2;
        MaybeValError err = ValidateLimits(defaults, required);
        EXPECT_TRUE(err.IsError());
        err.AcquireError();
    }

    // Test that worse than min and a power of two is valid for "alignment" limits.
    {
        CombinedLimits required = {};
        required.v1.minStorageBufferOffsetAlignment =
            defaults.v1.minStorageBufferOffsetAlignment * 2;
        EXPECT_TRUE(ValidateLimits(defaults, required).IsSuccess());
    }

    // Test that worse than min and not a power of two is invalid for "alignment" limits.
    {
        CombinedLimits required = {};
        required.v1.minStorageBufferOffsetAlignment =
            defaults.v1.minStorageBufferOffsetAlignment * 3;
        MaybeValError err = ValidateLimits(defaults, required);
        EXPECT_TRUE(err.IsError());
        err.AcquireError();
    }
}

// Basic test of |ValidateAndUnpackLimitsIn|.
TEST(Limits, ValidateAndUnpackLimitsIn) {
    {
        CompatibilityModeLimits requiredCompat{};
        requiredCompat.maxStorageBuffersInFragmentStage = 1234u;

        Limits required{.nextInChain = &requiredCompat};

        CombinedLimits combined{};
        EXPECT_TRUE(ValidateAndUnpackLimitsIn(&required, {}, &combined,
                                              /*allowExperimentalChains=*/true)
                        .IsSuccess());
        EXPECT_EQ(combined.v1.maxStorageBuffersPerShaderStage, wgpu::kLimitU32Undefined);
        EXPECT_EQ(combined.compat.maxStorageBuffersInFragmentStage, 1234u);
    }
    // CompatibilityModeLimits is part of the stable ABI, whereas Dawn-only limits extensions are
    // rejected when allowExperimentalChains is false.
    {
        CompatibilityModeLimits requiredCompat{};
        Limits required{.nextInChain = &requiredCompat};
        CombinedLimits combined{};
        EXPECT_TRUE(ValidateAndUnpackLimitsIn(&required, {}, &combined,
                                              /*allowExperimentalChains=*/false)
                        .IsSuccess());

        DawnTexelCopyBufferRowAlignmentLimits dawnLimits{};
        Limits experimentalRequired{.nextInChain = &dawnLimits};
        MaybeValError err = ValidateAndUnpackLimitsIn(&experimentalRequired, {}, &combined,
                                                      /*allowExperimentalChains=*/false);
        EXPECT_TRUE(err.IsError());
        err.AcquireError();
    }
}

// Basic test of |ValidateAndFillLimits|.
TEST(Limits, ValidateAndFillLimits) {
    CombinedLimits defaults;
    GetDefaultLimits(&defaults, wgpu::FeatureLevel::Core);
    FeaturesSet noFeatures;

    {
        CompatibilityModeLimits outCompat{};
        Limits out{.nextInChain = &outCompat};
        EXPECT_TRUE(
            ValidateAndFillLimits(&out, noFeatures, defaults, /*allowExperimentalChains=*/false)
                .IsSuccess());
        EXPECT_EQ(out.maxBindGroups, defaults.v1.maxBindGroups);
        EXPECT_EQ(outCompat.maxStorageBuffersInFragmentStage,
                  defaults.compat.maxStorageBuffersInFragmentStage);
    }
    {
        DawnTexelCopyBufferRowAlignmentLimits outDawn{};
        Limits out{.nextInChain = &outDawn};
        EXPECT_TRUE(
            ValidateAndFillLimits(&out, noFeatures, defaults, /*allowExperimentalChains=*/true)
                .IsSuccess());

        MaybeValError err =
            ValidateAndFillLimits(&out, noFeatures, defaults, /*allowExperimentalChains=*/false);
        EXPECT_TRUE(err.IsError());
        err.AcquireError();
    }
}

// Test that |ApplyLimitTiers| degrades limits to the next best tier.
TEST(Limits, ApplyLimitTiers) {
    auto SetLimitsStorageBufferBindingSizeTier2 = [](CombinedLimits* limits) {
        // Tier 2 of maxStorageBufferBindingSize is 1GB
        limits->v1.maxStorageBufferBindingSize = 1073741824;
        // Also set the maxBufferSize to be large enough, as ApplyLimitTiers ensures tired
        // maxStorageBufferBindingSize no larger than tiered maxBufferSize.
        limits->v1.maxBufferSize = 2147483648;
    };
    CombinedLimits limitsStorageBufferBindingSizeTier2;
    GetDefaultLimits(&limitsStorageBufferBindingSizeTier2, wgpu::FeatureLevel::Core);
    SetLimitsStorageBufferBindingSizeTier2(&limitsStorageBufferBindingSizeTier2);

    auto SetLimitsStorageBufferBindingSizeTier3 = [](CombinedLimits* limits) {
        // Tier 3 of maxStorageBufferBindingSize is 2GB-4
        limits->v1.maxStorageBufferBindingSize = 2147483644;
        // Also set the maxBufferSize to be large enough, as ApplyLimitTiers ensures tired
        // maxStorageBufferBindingSize no larger than tiered maxBufferSize.
        limits->v1.maxBufferSize = 2147483648;
    };
    CombinedLimits limitsStorageBufferBindingSizeTier3;
    GetDefaultLimits(&limitsStorageBufferBindingSizeTier3, wgpu::FeatureLevel::Core);
    SetLimitsStorageBufferBindingSizeTier3(&limitsStorageBufferBindingSizeTier3);

    auto SetLimitsComputeWorkgroupStorageSizeTier1 = [](CombinedLimits* limits) {
        limits->v1.maxComputeWorkgroupStorageSize = 16384;
    };
    CombinedLimits limitsComputeWorkgroupStorageSizeTier1;
    GetDefaultLimits(&limitsComputeWorkgroupStorageSizeTier1, wgpu::FeatureLevel::Core);
    SetLimitsComputeWorkgroupStorageSizeTier1(&limitsComputeWorkgroupStorageSizeTier1);

    auto SetLimitsComputeWorkgroupStorageSizeTier3 = [](CombinedLimits* limits) {
        limits->v1.maxComputeWorkgroupStorageSize = 65536;
    };
    CombinedLimits limitsComputeWorkgroupStorageSizeTier3;
    GetDefaultLimits(&limitsComputeWorkgroupStorageSizeTier3, wgpu::FeatureLevel::Core);
    SetLimitsComputeWorkgroupStorageSizeTier3(&limitsComputeWorkgroupStorageSizeTier3);

    // Test that applying tiers to limits that are exactly
    // equal to a tier returns the same values.
    {
        CombinedLimits combinedLimits = {};
        combinedLimits = limitsStorageBufferBindingSizeTier2;
        EXPECT_EQ(ApplyLimitTiers(combinedLimits).v1, combinedLimits.v1);

        combinedLimits = limitsStorageBufferBindingSizeTier3;
        EXPECT_EQ(ApplyLimitTiers(combinedLimits).v1, combinedLimits.v1);
    }

    // Test all limits slightly worse than tier 3.
    {
        CombinedLimits combinedLimits = {};
        combinedLimits = limitsStorageBufferBindingSizeTier3;
        combinedLimits.v1.maxStorageBufferBindingSize -= 1;
        EXPECT_EQ(ApplyLimitTiers(combinedLimits).v1, limitsStorageBufferBindingSizeTier2.v1);
    }

    // Test that limits may match one tier exactly and be degraded in another tier.
    // Degrading to one tier does not affect the other tier.
    {
        CombinedLimits combinedLimits = {};
        combinedLimits = limitsComputeWorkgroupStorageSizeTier3;
        // Set tier 3 and change one limit to be insufficent.
        SetLimitsStorageBufferBindingSizeTier3(&combinedLimits);
        combinedLimits.v1.maxStorageBufferBindingSize -= 1;

        CombinedLimits tiered = ApplyLimitTiers(combinedLimits);

        // Check that |tiered| has the limits of memorySize tier 2
        CombinedLimits tieredWithMemorySizeTier2 = tiered;
        SetLimitsStorageBufferBindingSizeTier2(&tieredWithMemorySizeTier2);
        EXPECT_EQ(tiered.v1, tieredWithMemorySizeTier2.v1);

        // Check that |tiered| has the limits of bindingSpace tier 3
        CombinedLimits tieredWithBindingSpaceTier3 = tiered;
        SetLimitsComputeWorkgroupStorageSizeTier3(&tieredWithBindingSpaceTier3);
        EXPECT_EQ(tiered.v1, tieredWithBindingSpaceTier3.v1);
    }

    // Test that limits may be simultaneously degraded in two tiers independently.
    {
        CombinedLimits limits = {};
        GetDefaultLimits(&limits, wgpu::FeatureLevel::Core);
        SetLimitsComputeWorkgroupStorageSizeTier3(&limits);
        SetLimitsStorageBufferBindingSizeTier3(&limits);
        limits.v1.maxComputeWorkgroupStorageSize =
            limitsComputeWorkgroupStorageSizeTier1.v1.maxComputeWorkgroupStorageSize + 1;
        limits.v1.maxStorageBufferBindingSize =
            limitsStorageBufferBindingSizeTier2.v1.maxStorageBufferBindingSize + 1;

        CombinedLimits tiered = ApplyLimitTiers(limits);

        CombinedLimits expected = tiered;
        SetLimitsComputeWorkgroupStorageSizeTier1(&expected);
        SetLimitsStorageBufferBindingSizeTier2(&expected);
        EXPECT_EQ(tiered.v1, expected.v1);
    }
}

// Test that |ApplyLimitTiers| will hold the maxStorageBufferBindingSize no larger than
// maxBufferSize restriction.
TEST(Limits, TieredMaxStorageBufferBindingSizeNoLargerThanMaxBufferSize) {
    // Start with the default for supported.
    CombinedLimits defaults;
    GetDefaultLimits(&defaults, wgpu::FeatureLevel::Core);

    // Test reported maxStorageBufferBindingSize around 128MB, 1GB, 2GB-4 and 4GB-4.
    constexpr uint64_t storageSizeTier1 = 134217728ull;   // 128MB
    constexpr uint64_t storageSizeTier2 = 1073741824ull;  // 1GB
    constexpr uint64_t storageSizeTier3 = 2147483644ull;  // 2GB-4
    constexpr uint64_t storageSizeTier4 = 4294967292ull;  // 4GB-4
    constexpr uint64_t possibleReportedMaxStorageBufferBindingSizes[] = {
        storageSizeTier1,     storageSizeTier1 + 1, storageSizeTier2 - 1, storageSizeTier2,
        storageSizeTier2 + 1, storageSizeTier3 - 1, storageSizeTier3,     storageSizeTier3 + 1,
        storageSizeTier4 - 1, storageSizeTier4,     storageSizeTier4 + 1};
    // Test reported maxBufferSize around 256MB, 1GB, 2GB and 4GB, and a large 256GB.
    constexpr uint64_t bufferSizeTier1 = 0x10000000ull;    // 256MB
    constexpr uint64_t bufferSizeTier2 = 0x40000000ull;    // 1GB
    constexpr uint64_t bufferSizeTier3 = 0x80000000ull;    // 2GB
    constexpr uint64_t bufferSizeTier4 = 0x100000000ull;   // 4GB
    constexpr uint64_t bufferSizeLarge = 0x4000000000ull;  // 256GB
    constexpr uint64_t possibleReportedMaxBufferSizes[] = {
        bufferSizeTier1,     bufferSizeTier1 + 1, bufferSizeTier2 - 1, bufferSizeTier2,
        bufferSizeTier2 + 1, bufferSizeTier3 - 1, bufferSizeTier3,     bufferSizeTier3 + 1,
        bufferSizeTier4 - 1, bufferSizeTier4,     bufferSizeTier4 + 1, bufferSizeLarge};

    // Test that tiered maxStorageBufferBindingSize is no larger than tiered maxBufferSize.
    for (uint64_t reportedMaxStorageBufferBindingSizes :
         possibleReportedMaxStorageBufferBindingSizes) {
        for (uint64_t reportedMaxBufferSizes : possibleReportedMaxBufferSizes) {
            CombinedLimits limits = defaults;
            limits.v1.maxStorageBufferBindingSize = reportedMaxStorageBufferBindingSizes;
            limits.v1.maxBufferSize = reportedMaxBufferSizes;

            CombinedLimits tiered = ApplyLimitTiers(limits);

            EXPECT_LE(tiered.v1.maxStorageBufferBindingSize, tiered.v1.maxBufferSize);
        }
    }
}

// Test that |ApplyLimitTiers| will hold the maxUniformBufferBindingSize no larger than
// maxBufferSize restriction.
TEST(Limits, TieredMaxUniformBufferBindingSizeNoLargerThanMaxBufferSize) {
    // Start with the default for supported.
    CombinedLimits defaults;
    GetDefaultLimits(&defaults, wgpu::FeatureLevel::Core);

    // Test reported maxStorageBufferBindingSize around 64KB, and a large 1GB.
    constexpr uint64_t uniformSizeTier1 = 65536ull;       // 64KB
    constexpr uint64_t uniformSizeLarge = 1073741824ull;  // 1GB
    constexpr uint64_t possibleReportedMaxUniformBufferBindingSizes[] = {
        uniformSizeTier1, uniformSizeTier1 + 1, uniformSizeLarge};
    // Test reported maxBufferSize around 256MB, 1GB, 2GB and 4GB, and a large 256GB.
    constexpr uint64_t bufferSizeTier1 = 0x10000000ull;    // 256MB
    constexpr uint64_t bufferSizeTier2 = 0x40000000ull;    // 1GB
    constexpr uint64_t bufferSizeTier3 = 0x80000000ull;    // 2GB
    constexpr uint64_t bufferSizeTier4 = 0x100000000ull;   // 4GB
    constexpr uint64_t bufferSizeLarge = 0x4000000000ull;  // 256GB
    constexpr uint64_t possibleReportedMaxBufferSizes[] = {
        bufferSizeTier1,     bufferSizeTier1 + 1, bufferSizeTier2 - 1, bufferSizeTier2,
        bufferSizeTier2 + 1, bufferSizeTier3 - 1, bufferSizeTier3,     bufferSizeTier3 + 1,
        bufferSizeTier4 - 1, bufferSizeTier4,     bufferSizeTier4 + 1, bufferSizeLarge};

    // Test that tiered maxUniformBufferBindingSize is no larger than tiered maxBufferSize.
    for (uint64_t reportedMaxUniformBufferBindingSizes :
         possibleReportedMaxUniformBufferBindingSizes) {
        for (uint64_t reportedMaxBufferSizes : possibleReportedMaxBufferSizes) {
            CombinedLimits limits = defaults;
            limits.v1.maxUniformBufferBindingSize = reportedMaxUniformBufferBindingSizes;
            limits.v1.maxBufferSize = reportedMaxBufferSizes;

            CombinedLimits tiered = ApplyLimitTiers(limits);

            EXPECT_LE(tiered.v1.maxUniformBufferBindingSize, tiered.v1.maxBufferSize);
        }
    }
}

// Test |NormalizeLimits| works to enforce restriction of limits.
TEST(Limits, NormalizeLimits) {
    // Start with the default for supported.
    CombinedLimits defaults;
    GetDefaultLimits(&defaults, wgpu::FeatureLevel::Core);

    // Test specific limit values are clamped to internal Dawn constants.
    {
        CombinedLimits limits = defaults;
        limits.v1.maxTextureDimension1D = kMaxTextureDimension1D + 1;
        limits.v1.maxTextureDimension2D = kMaxTextureDimension2D + 1;
        limits.v1.maxVertexBufferArrayStride = kMaxVertexBufferArrayStride + 1;
        limits.v1.maxColorAttachments = uint32_t{kMaxColorAttachments} + 1;
        limits.v1.maxBindGroups = kMaxBindGroups + 1;
        limits.v1.maxBindGroupsPlusVertexBuffers = kMaxBindGroupsPlusVertexBuffers + 1;
        limits.v1.maxVertexAttributes = uint32_t{kMaxVertexAttributes} + 1;
        limits.v1.maxVertexBuffers = uint32_t{kMaxVertexBuffers} + 1;
        limits.v1.maxSampledTexturesPerShaderStage = kMaxSampledTexturesPerShaderStage + 1;
        limits.v1.maxSamplersPerShaderStage = kMaxSamplersPerShaderStage + 1;
        limits.v1.maxStorageBuffersPerShaderStage = kMaxStorageBuffersPerShaderStage + 1;
        limits.v1.maxStorageTexturesPerShaderStage = kMaxStorageTexturesPerShaderStage + 1;
        limits.v1.maxUniformBuffersPerShaderStage = kMaxUniformBuffersPerShaderStage + 1;
        limits.v1.maxImmediateSize = kMaxImmediateDataBytes + 1;

        NormalizeLimits(&limits);

        EXPECT_EQ(limits.v1.maxTextureDimension1D, kMaxTextureDimension1D);
        EXPECT_EQ(limits.v1.maxTextureDimension2D, kMaxTextureDimension2D);
        EXPECT_EQ(limits.v1.maxVertexBufferArrayStride, kMaxVertexBufferArrayStride);
        EXPECT_EQ(limits.v1.maxColorAttachments, uint32_t{kMaxColorAttachments});
        EXPECT_EQ(limits.v1.maxBindGroups, kMaxBindGroups);
        EXPECT_EQ(limits.v1.maxBindGroupsPlusVertexBuffers, kMaxBindGroupsPlusVertexBuffers);
        EXPECT_EQ(limits.v1.maxVertexAttributes, uint32_t{kMaxVertexAttributes});
        EXPECT_EQ(limits.v1.maxVertexBuffers, uint32_t{kMaxVertexBuffers});
        EXPECT_EQ(limits.v1.maxSampledTexturesPerShaderStage, kMaxSampledTexturesPerShaderStage);
        EXPECT_EQ(limits.v1.maxSamplersPerShaderStage, kMaxSamplersPerShaderStage);
        EXPECT_EQ(limits.v1.maxStorageBuffersPerShaderStage, kMaxStorageBuffersPerShaderStage);
        EXPECT_EQ(limits.v1.maxStorageTexturesPerShaderStage, kMaxStorageTexturesPerShaderStage);
        EXPECT_EQ(limits.v1.maxUniformBuffersPerShaderStage, kMaxUniformBuffersPerShaderStage);
        EXPECT_EQ(limits.v1.maxImmediateSize, kMaxImmediateDataBytes);
    }

    // Test maxStorageBufferBindingSize is clamped to maxBufferSize.
    // maxStorageBufferBindingSize is no larger than maxBufferSize
    {
        constexpr uint64_t reportedMaxBufferSize = 2147483648;
        constexpr uint64_t reportedMaxStorageBufferBindingSize = reportedMaxBufferSize;
        CombinedLimits limits = defaults;
        limits.v1.maxStorageBufferBindingSize = reportedMaxStorageBufferBindingSize;
        limits.v1.maxBufferSize = reportedMaxBufferSize;

        NormalizeLimits(&limits);

        EXPECT_EQ(limits.v1.maxBufferSize, reportedMaxBufferSize);
        EXPECT_EQ(limits.v1.maxStorageBufferBindingSize, reportedMaxStorageBufferBindingSize);
    }
    {
        constexpr uint64_t reportedMaxBufferSize = 2147483648;
        constexpr uint64_t reportedMaxStorageBufferBindingSize = reportedMaxBufferSize - 4;
        CombinedLimits limits = defaults;
        limits.v1.maxStorageBufferBindingSize = reportedMaxStorageBufferBindingSize;
        limits.v1.maxBufferSize = reportedMaxBufferSize;

        NormalizeLimits(&limits);

        EXPECT_EQ(limits.v1.maxBufferSize, reportedMaxBufferSize);
        EXPECT_EQ(limits.v1.maxStorageBufferBindingSize, reportedMaxStorageBufferBindingSize);
    }
    // maxStorageBufferBindingSize is not a multiple of 4, expect alignment down to 4
    {
        constexpr uint64_t reportedMaxBufferSize = 2147483648;
        constexpr uint64_t reportedMaxStorageBufferBindingSize = reportedMaxBufferSize - 1;
        CombinedLimits limits = defaults;
        limits.v1.maxStorageBufferBindingSize = reportedMaxStorageBufferBindingSize;
        limits.v1.maxBufferSize = reportedMaxBufferSize;

        NormalizeLimits(&limits);

        EXPECT_EQ(limits.v1.maxBufferSize, reportedMaxBufferSize);
        EXPECT_EQ(limits.v1.maxStorageBufferBindingSize,
                  AlignDown(reportedMaxStorageBufferBindingSize, 4));
    }
    // maxStorageBufferBindingSize is equal to maxBufferSize+1, expect clamping to maxBufferSize
    {
        constexpr uint64_t reportedMaxBufferSize = 2147483648;
        constexpr uint64_t reportedMaxStorageBufferBindingSize = reportedMaxBufferSize + 1;
        CombinedLimits limits = defaults;
        limits.v1.maxStorageBufferBindingSize = reportedMaxStorageBufferBindingSize;
        limits.v1.maxBufferSize = reportedMaxBufferSize;

        NormalizeLimits(&limits);

        EXPECT_EQ(limits.v1.maxBufferSize, reportedMaxBufferSize);
        EXPECT_EQ(limits.v1.maxStorageBufferBindingSize, reportedMaxBufferSize);
    }
    // maxStorageBufferBindingSize is much larger than maxBufferSize, expect clamping to
    // maxBufferSize
    {
        constexpr uint64_t reportedMaxBufferSize = 2147483648;
        constexpr uint64_t reportedMaxStorageBufferBindingSize = 4294967295;
        CombinedLimits limits = defaults;
        limits.v1.maxStorageBufferBindingSize = reportedMaxStorageBufferBindingSize;
        limits.v1.maxBufferSize = reportedMaxBufferSize;

        NormalizeLimits(&limits);

        EXPECT_EQ(limits.v1.maxBufferSize, reportedMaxBufferSize);
        EXPECT_EQ(limits.v1.maxStorageBufferBindingSize, reportedMaxBufferSize);
    }

    // Test maxUniformBufferBindingSize is clamped to maxBufferSize.
    // maxUniformBufferBindingSize is no larger than maxBufferSize
    {
        constexpr uint64_t reportedMaxBufferSize = 2147483648;
        constexpr uint64_t reportedMaxUniformBufferBindingSize = reportedMaxBufferSize - 1;
        CombinedLimits limits = defaults;
        limits.v1.maxUniformBufferBindingSize = reportedMaxUniformBufferBindingSize;
        limits.v1.maxBufferSize = reportedMaxBufferSize;

        NormalizeLimits(&limits);

        EXPECT_EQ(limits.v1.maxBufferSize, reportedMaxBufferSize);
        EXPECT_EQ(limits.v1.maxUniformBufferBindingSize, reportedMaxUniformBufferBindingSize);
    }
    {
        constexpr uint64_t reportedMaxBufferSize = 2147483648;
        constexpr uint64_t reportedMaxUniformBufferBindingSize = reportedMaxBufferSize;
        CombinedLimits limits = defaults;
        limits.v1.maxUniformBufferBindingSize = reportedMaxUniformBufferBindingSize;
        limits.v1.maxBufferSize = reportedMaxBufferSize;

        NormalizeLimits(&limits);

        EXPECT_EQ(limits.v1.maxBufferSize, reportedMaxBufferSize);
        EXPECT_EQ(limits.v1.maxUniformBufferBindingSize, reportedMaxUniformBufferBindingSize);
    }
    // maxUniformBufferBindingSize is larger than maxBufferSize, expect clamping to maxBufferSize
    {
        constexpr uint64_t reportedMaxBufferSize = 2147483648;
        constexpr uint64_t reportedMaxUniformBufferBindingSize = reportedMaxBufferSize + 1;
        CombinedLimits limits = defaults;
        limits.v1.maxUniformBufferBindingSize = reportedMaxUniformBufferBindingSize;
        limits.v1.maxBufferSize = reportedMaxBufferSize;

        NormalizeLimits(&limits);

        EXPECT_EQ(limits.v1.maxBufferSize, reportedMaxBufferSize);
        EXPECT_EQ(limits.v1.maxUniformBufferBindingSize, reportedMaxBufferSize);
    }
    // maxUniformBufferBindingSize is much larger than maxBufferSize, expect clamping to
    // maxBufferSize
    {
        constexpr uint64_t reportedMaxBufferSize = 2147483648;
        constexpr uint64_t reportedMaxUniformBufferBindingSize = 4294967295;
        CombinedLimits limits = defaults;
        limits.v1.maxUniformBufferBindingSize = reportedMaxUniformBufferBindingSize;
        limits.v1.maxBufferSize = reportedMaxBufferSize;

        NormalizeLimits(&limits);

        EXPECT_EQ(limits.v1.maxBufferSize, reportedMaxBufferSize);
        EXPECT_EQ(limits.v1.maxUniformBufferBindingSize, reportedMaxBufferSize);
    }

    // Clamp Maximum limits below kLimitU32Undefined / kLimitU64Undefined so adapters never expose
    // the undefined sentinel values.
    {
        CombinedLimits limits = defaults;
        limits.v1.maxComputeWorkgroupsPerDimension = wgpu::kLimitU32Undefined;
        limits.v1.maxComputeWorkgroupSizeX = wgpu::kLimitU32Undefined;
        limits.v1.maxBufferSize = wgpu::kLimitU64Undefined;
        limits.v1.maxStorageBufferBindingSize = wgpu::kLimitU64Undefined;
        limits.v1.maxUniformBufferBindingSize = wgpu::kLimitU64Undefined;

        NormalizeLimits(&limits);

        EXPECT_EQ(limits.v1.maxComputeWorkgroupsPerDimension, wgpu::kLimitU32Undefined - 1);
        EXPECT_EQ(limits.v1.maxComputeWorkgroupSizeX, wgpu::kLimitU32Undefined - 1);
        EXPECT_EQ(limits.v1.maxBufferSize, wgpu::kLimitU64Undefined - 1);
        EXPECT_EQ(limits.v1.maxStorageBufferBindingSize,
                  AlignDown(wgpu::kLimitU64Undefined - 1, 4));
        EXPECT_EQ(limits.v1.maxUniformBufferBindingSize, wgpu::kLimitU64Undefined - 1);
    }
}

// Test |FixupDeviceLimits| works fix up the limits
TEST(Limits, FixupDeviceLimits) {
    // Test maxXXXInStage is raised to maxXXXPerStage in core
    {
        CombinedLimits limits;
        limits.compat.maxStorageBuffersInFragmentStage = 1;
        limits.compat.maxStorageBuffersInVertexStage = 2;
        limits.v1.maxStorageBuffersPerShaderStage = 3;

        limits.compat.maxStorageTexturesInFragmentStage = 4;
        limits.compat.maxStorageTexturesInVertexStage = 5;
        limits.v1.maxStorageTexturesPerShaderStage = 6;

        EnforceLimitSpecInvariants(&limits, wgpu::FeatureLevel::Core);

        EXPECT_EQ(limits.compat.maxStorageBuffersInFragmentStage, 3u);
        EXPECT_EQ(limits.compat.maxStorageBuffersInVertexStage, 3u);
        EXPECT_EQ(limits.v1.maxStorageBuffersPerShaderStage, 3u);

        EXPECT_EQ(limits.compat.maxStorageTexturesInFragmentStage, 6u);
        EXPECT_EQ(limits.compat.maxStorageTexturesInVertexStage, 6u);
        EXPECT_EQ(limits.v1.maxStorageTexturesPerShaderStage, 6u);
    }

    // Test maxXXXInStage are not raised to maxXXXPerStage in compat
    {
        CombinedLimits limits;
        limits.compat.maxStorageBuffersInFragmentStage = 1;
        limits.compat.maxStorageBuffersInVertexStage = 2;
        limits.v1.maxStorageBuffersPerShaderStage = 3;

        limits.compat.maxStorageTexturesInFragmentStage = 4;
        limits.compat.maxStorageTexturesInVertexStage = 5;
        limits.v1.maxStorageTexturesPerShaderStage = 6;

        EnforceLimitSpecInvariants(&limits, wgpu::FeatureLevel::Compatibility);

        EXPECT_EQ(limits.compat.maxStorageBuffersInFragmentStage, 1u);
        EXPECT_EQ(limits.compat.maxStorageBuffersInVertexStage, 2u);
        EXPECT_EQ(limits.v1.maxStorageBuffersPerShaderStage, 3u);

        EXPECT_EQ(limits.compat.maxStorageTexturesInFragmentStage, 4u);
        EXPECT_EQ(limits.compat.maxStorageTexturesInVertexStage, 5u);
        EXPECT_EQ(limits.v1.maxStorageTexturesPerShaderStage, 6u);
    }

    // Test maxXXXPerStage is raised to maxXXXInStage in core
    {
        CombinedLimits limits;
        limits.compat.maxStorageBuffersInFragmentStage = 3;
        limits.compat.maxStorageBuffersInVertexStage = 2;
        limits.v1.maxStorageBuffersPerShaderStage = 1;

        limits.compat.maxStorageTexturesInFragmentStage = 6;
        limits.compat.maxStorageTexturesInVertexStage = 5;
        limits.v1.maxStorageTexturesPerShaderStage = 4;

        EnforceLimitSpecInvariants(&limits, wgpu::FeatureLevel::Core);

        EXPECT_EQ(limits.compat.maxStorageBuffersInFragmentStage, 3u);
        EXPECT_EQ(limits.compat.maxStorageBuffersInVertexStage, 3u);
        EXPECT_EQ(limits.v1.maxStorageBuffersPerShaderStage, 3u);

        EXPECT_EQ(limits.compat.maxStorageTexturesInFragmentStage, 6u);
        EXPECT_EQ(limits.compat.maxStorageTexturesInVertexStage, 6u);
        EXPECT_EQ(limits.v1.maxStorageTexturesPerShaderStage, 6u);

        limits.compat.maxStorageBuffersInFragmentStage = 2;
        limits.compat.maxStorageBuffersInVertexStage = 3;
        limits.v1.maxStorageBuffersPerShaderStage = 1;

        limits.compat.maxStorageTexturesInFragmentStage = 5;
        limits.compat.maxStorageTexturesInVertexStage = 6;
        limits.v1.maxStorageTexturesPerShaderStage = 4;

        EnforceLimitSpecInvariants(&limits, wgpu::FeatureLevel::Core);

        EXPECT_EQ(limits.compat.maxStorageBuffersInFragmentStage, 3u);
        EXPECT_EQ(limits.compat.maxStorageBuffersInVertexStage, 3u);
        EXPECT_EQ(limits.v1.maxStorageBuffersPerShaderStage, 3u);

        EXPECT_EQ(limits.compat.maxStorageTexturesInFragmentStage, 6u);
        EXPECT_EQ(limits.compat.maxStorageTexturesInVertexStage, 6u);
        EXPECT_EQ(limits.v1.maxStorageTexturesPerShaderStage, 6u);
    }

    // Test maxXXXPerStage is raised to maxXXXInStage compat
    {
        CombinedLimits limits;
        limits.compat.maxStorageBuffersInFragmentStage = 3;
        limits.compat.maxStorageBuffersInVertexStage = 2;
        limits.v1.maxStorageBuffersPerShaderStage = 1;

        limits.compat.maxStorageTexturesInFragmentStage = 6;
        limits.compat.maxStorageTexturesInVertexStage = 5;
        limits.v1.maxStorageTexturesPerShaderStage = 4;

        EnforceLimitSpecInvariants(&limits, wgpu::FeatureLevel::Compatibility);

        EXPECT_EQ(limits.compat.maxStorageBuffersInFragmentStage, 3u);
        EXPECT_EQ(limits.compat.maxStorageBuffersInVertexStage, 2u);
        EXPECT_EQ(limits.v1.maxStorageBuffersPerShaderStage, 3u);

        EXPECT_EQ(limits.compat.maxStorageTexturesInFragmentStage, 6u);
        EXPECT_EQ(limits.compat.maxStorageTexturesInVertexStage, 5u);
        EXPECT_EQ(limits.v1.maxStorageTexturesPerShaderStage, 6u);

        limits.compat.maxStorageBuffersInFragmentStage = 2;
        limits.compat.maxStorageBuffersInVertexStage = 3;
        limits.v1.maxStorageBuffersPerShaderStage = 1;

        limits.compat.maxStorageTexturesInFragmentStage = 5;
        limits.compat.maxStorageTexturesInVertexStage = 6;
        limits.v1.maxStorageTexturesPerShaderStage = 4;

        EnforceLimitSpecInvariants(&limits, wgpu::FeatureLevel::Compatibility);

        EXPECT_EQ(limits.compat.maxStorageBuffersInFragmentStage, 2u);
        EXPECT_EQ(limits.compat.maxStorageBuffersInVertexStage, 3u);
        EXPECT_EQ(limits.v1.maxStorageBuffersPerShaderStage, 3u);

        EXPECT_EQ(limits.compat.maxStorageTexturesInFragmentStage, 5u);
        EXPECT_EQ(limits.compat.maxStorageTexturesInVertexStage, 6u);
        EXPECT_EQ(limits.v1.maxStorageTexturesPerShaderStage, 6u);
    }
}

// A physical device that supports everything the core feature level requires, except that it only
// has room for 14 inter-stage shader variables. This is what the Vulkan backend reports for ImgTec
// GPUs with 64 vertex output components when vulkan_relax_max_inter_stage_shader_variables is
// enabled.
class PhysicalDeviceWithRelaxedInterStageShaderVariables final : public PhysicalDeviceBase {
  public:
    static constexpr uint32_t kMaxInterStageShaderVariables = 14;

    explicit PhysicalDeviceWithRelaxedInterStageShaderVariables(InstanceBase* instance)
        : PhysicalDeviceBase(instance, wgpu::BackendType::Null) {}

    bool SupportsExternalImages() const override { return false; }

    bool SupportsFeatureLevel(wgpu::FeatureLevel featureLevel) const override { return true; }

    void SetupBackendAdapterToggles(dawn::platform::Platform* platform,
                                    TogglesState* adapterToggles) const override {}

    void SetupBackendDeviceToggles(dawn::platform::Platform* platform,
                                   const FeaturesSet& requiredFeatures,
                                   TogglesState* deviceToggles) const override {}

    void PopulateBackendProperties(UnpackedPtr<AdapterInfo>& info,
                                   const TogglesState& adapterToggles) const override {}

    ResultOrError<PhysicalDeviceSurfaceCapabilities> GetSurfaceCapabilities(
        const Surface* surface) const override {
        return PhysicalDeviceSurfaceCapabilities{};
    }

  private:
    ResultOrError<Ref<DeviceBase>> CreateDeviceImpl(
        AdapterBase* adapter,
        const UnpackedPtr<DeviceDescriptor>& descriptor,
        const TogglesState& deviceToggles,
        Ref<DeviceBase::DeviceLostEvent>&& lostEvent) override {
        return null::Device::Create(adapter, descriptor, deviceToggles, std::move(lostEvent));
    }

    MaybeError InitializeImpl() override { return {}; }

    void InitializeSupportedFeaturesImpl() override {}

    MaybeError InitializeSupportedLimitsImpl(CombinedLimits* limits) override {
        GetDefaultLimitsForSupportedFeatureLevel(limits);
        limits->v1.maxInterStageShaderVariables = kMaxInterStageShaderVariables;
        return {};
    }

    FeatureValidationResult ValidateFeatureSupportedWithTogglesImpl(
        wgpu::FeatureName feature,
        const TogglesState& toggles) const override {
        return FeatureValidationResult();
    }
};

class RelaxedMaxInterStageShaderVariablesTests : public testing::Test {
  protected:
    static constexpr uint32_t kRelaxedLimit =
        PhysicalDeviceWithRelaxedInterStageShaderVariables::kMaxInterStageShaderVariables;

    void SetUp() override {
        static constexpr const char* kToggle = "vulkan_relax_max_inter_stage_shader_variables";
        static constexpr auto kMultipleDevicesPerAdapter =
            wgpu::InstanceFeatureName::MultipleDevicesPerAdapter;

        DawnTogglesDescriptor togglesDesc;
        togglesDesc.enabledToggles = SpanFromRef(kToggle);
        InstanceDescriptor instanceDesc = {};
        instanceDesc.nextInChain = &togglesDesc;
        instanceDesc.requiredFeatures = SpanFromRef(kMultipleDevicesPerAdapter);
        mInstance = AcquireRef(APICreateInstance(&instanceDesc));
        ASSERT_TRUE(mInstance->GetTogglesState().IsEnabled(
            Toggle::VulkanRelaxMaxInterStageShaderVariables));

        mPhysicalDevice =
            AcquireRef(new PhysicalDeviceWithRelaxedInterStageShaderVariables(mInstance.Get()));
        ASSERT_TRUE(mPhysicalDevice->Initialize().IsSuccess());
    }

    // Creates the adapter like InstanceBase::CreateAdapter() does, inheriting the instance toggles.
    Ref<AdapterBase> CreateAdapter(wgpu::FeatureLevel featureLevel) {
        TogglesState adapterToggles(ToggleStage::Adapter);
        adapterToggles.InheritFrom(mInstance->GetTogglesState());
        return AcquireRef(new AdapterBase(mInstance.Get(), mPhysicalDevice, featureLevel,
                                          adapterToggles, wgpu::PowerPreference::Undefined));
    }

    Ref<InstanceBase> mInstance;
    Ref<PhysicalDeviceBase> mPhysicalDevice;
};

// Test that a device created without required limits doesn't get the default
// maxInterStageShaderVariables, which is more than what the adapter supports.
TEST_F(RelaxedMaxInterStageShaderVariablesTests, DefaultLimits) {
    for (wgpu::FeatureLevel featureLevel :
         {wgpu::FeatureLevel::Core, wgpu::FeatureLevel::Compatibility}) {
        Ref<AdapterBase> adapter = CreateAdapter(featureLevel);
        EXPECT_EQ(adapter->GetLimits().v1.maxInterStageShaderVariables, kRelaxedLimit);

        DeviceDescriptor descriptor = {};
        Ref<DeviceBase> device = AcquireRef(adapter->APICreateDevice(&descriptor));
        ASSERT_NE(device, nullptr);
        EXPECT_EQ(device->GetLimits().v1.maxInterStageShaderVariables, kRelaxedLimit);
    }
}

// Test that a device created with the limits of its adapter doesn't get the default
// maxInterStageShaderVariables, which is more than what the adapter supports.
TEST_F(RelaxedMaxInterStageShaderVariablesTests, AdapterLimitsRequired) {
    for (wgpu::FeatureLevel featureLevel :
         {wgpu::FeatureLevel::Core, wgpu::FeatureLevel::Compatibility}) {
        Ref<AdapterBase> adapter = CreateAdapter(featureLevel);

        Limits requiredLimits;
        ASSERT_EQ(adapter->APIGetLimits(&requiredLimits), wgpu::Status::Success);
        ASSERT_EQ(requiredLimits.maxInterStageShaderVariables, kRelaxedLimit);

        DeviceDescriptor descriptor = {};
        descriptor.requiredLimits = &requiredLimits;
        Ref<DeviceBase> device = AcquireRef(adapter->APICreateDevice(&descriptor));
        ASSERT_NE(device, nullptr);
        EXPECT_EQ(device->GetLimits().v1.maxInterStageShaderVariables, kRelaxedLimit);
    }
}

// Test that requiring the default maxInterStageShaderVariables fails, as the adapter doesn't
// support it.
TEST_F(RelaxedMaxInterStageShaderVariablesTests, DefaultLimitRequired) {
    for (wgpu::FeatureLevel featureLevel :
         {wgpu::FeatureLevel::Core, wgpu::FeatureLevel::Compatibility}) {
        Ref<AdapterBase> adapter = CreateAdapter(featureLevel);

        CombinedLimits defaultLimits;
        GetDefaultLimits(&defaultLimits, featureLevel);
        ASSERT_GT(defaultLimits.v1.maxInterStageShaderVariables, kRelaxedLimit);

        Limits requiredLimits;
        requiredLimits.maxInterStageShaderVariables = defaultLimits.v1.maxInterStageShaderVariables;

        DeviceDescriptor descriptor = {};
        descriptor.requiredLimits = &requiredLimits;
        Ref<DeviceBase> device = AcquireRef(adapter->APICreateDevice(&descriptor));
        EXPECT_EQ(device, nullptr);
    }
}

}  // anonymous namespace
}  // namespace dawn::native
