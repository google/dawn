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

#include <string>
#include <vector>

#include "src/dawn/tests/DawnTest.h"

namespace dawn {
namespace {

class TextureAllocationTests : public DawnTest {
  protected:
    wgpu::TextureDescriptor MakeDescriptor() {
        wgpu::TextureDescriptor descriptor;
        descriptor.size = {512, 512, 1};
        descriptor.format = wgpu::TextureFormat::RGBA8Unorm;
        descriptor.usage = wgpu::TextureUsage::TextureBinding;
        return descriptor;
    }

    void CheckTextureCreation(
        const wgpu::TextureDescriptor& descriptor,
        wgpu::ErrorType expectedError = wgpu::ErrorType::NoError,
        const char* expectedMessage = "Texture allocation exceeds the 1 MiB limit for testing.") {
        device.PushErrorScope(wgpu::ErrorFilter::OutOfMemory);
        wgpu::Texture texture = device.CreateTexture(&descriptor);
        bool done = false;
        device.PopErrorScope(
            wgpu::CallbackMode::AllowProcessEvents,
            [&](wgpu::PopErrorScopeStatus status, wgpu::ErrorType error, wgpu::StringView message) {
                EXPECT_EQ(status, wgpu::PopErrorScopeStatus::Success);
                EXPECT_EQ(error, expectedError);
                if (expectedError == wgpu::ErrorType::OutOfMemory) {
                    EXPECT_THAT(std::string(message), testing::HasSubstr(expectedMessage));
                }
                done = true;
            });
        while (!done) {
            WaitABit();
        }
    }
};

// Only the base mip counts: a full mip chain with a 1 MiB base level succeeds.
TEST_P(TextureAllocationTests, BaseLevelSizeLimit) {
    auto descriptor = MakeDescriptor();
    descriptor.mipLevelCount = 10;
    CheckTextureCreation(descriptor);
    descriptor.size.width++;
    CheckTextureCreation(descriptor, wgpu::ErrorType::OutOfMemory);
}

// Use the maximum texel block memory cost, including depth/stencil padding.
TEST_P(TextureAllocationTests, DepthStencilMemoryCost) {
    auto descriptor = MakeDescriptor();
    descriptor.usage = wgpu::TextureUsage::RenderAttachment;

    // Interleaved depth/stencil can cost 8 bytes per texel, not 4 + 1.
    descriptor.format = wgpu::TextureFormat::Depth24PlusStencil8;
    descriptor.size = {512, 256, 1};
    CheckTextureCreation(descriptor);
    descriptor.size.width++;
    CheckTextureCreation(descriptor, wgpu::ErrorType::OutOfMemory);

    // Stencil-only storage can cost 4 bytes per texel, not 1.
    descriptor.format = wgpu::TextureFormat::Stencil8;
    descriptor.size = {512, 512, 1};
    CheckTextureCreation(descriptor);
    descriptor.size.width++;
    CheckTextureCreation(descriptor, wgpu::ErrorType::OutOfMemory);
}

DAWN_INSTANTIATE_TEST(
    TextureAllocationTests,
    D3D11Backend({"limit_max_texture_bytes_to_1mb"}),
    D3D12Backend({"limit_max_texture_bytes_to_1mb"}),
    MetalBackend({"limit_max_texture_bytes_to_1mb"}),
    OpenGLBackend({"limit_max_texture_bytes_to_1mb"}, {"limit_texture_pot_footprint_to_4gb"}),
    OpenGLESBackend({"limit_max_texture_bytes_to_1mb"}, {"limit_texture_pot_footprint_to_4gb"}),
    OpenGLESBackend({"limit_max_texture_bytes_to_1mb", "gl_defer"},
                    {"limit_texture_pot_footprint_to_4gb"}),
    VulkanBackend({"limit_max_texture_bytes_to_1mb"}, {"limit_texture_pot_footprint_to_4gb"}));

class TextureAllocationWithoutLimitTests : public TextureAllocationTests {};

TEST_P(TextureAllocationWithoutLimitTests, LimitIsDisabledByDefault) {
    auto descriptor = MakeDescriptor();
    descriptor.size.width++;
    CheckTextureCreation(descriptor);
}

DAWN_INSTANTIATE_TEST(TextureAllocationWithoutLimitTests,
                      D3D11Backend(),
                      D3D12Backend(),
                      MetalBackend(),
                      OpenGLBackend(),
                      OpenGLESBackend(),
                      VulkanBackend());

class TexturePotFootprintTests : public TextureAllocationTests {
  protected:
    std::vector<wgpu::FeatureName> GetRequiredFeatures() override {
        std::vector<wgpu::FeatureName> features;
        if (SupportsFeatures({wgpu::FeatureName::TextureCompressionASTC})) {
            features.push_back(wgpu::FeatureName::TextureCompressionASTC);
        }
        if (SupportsFeatures({wgpu::FeatureName::TextureCompressionASTCSliced3D})) {
            features.push_back(wgpu::FeatureName::TextureCompressionASTCSliced3D);
        }
        return features;
    }

    void CheckPotFootprintExceedsLimit(const wgpu::TextureDescriptor& descriptor) {
        CheckTextureCreation(descriptor,
                             HasToggleEnabled("limit_texture_pot_footprint_to_4gb")
                                 ? wgpu::ErrorType::OutOfMemory
                                 : wgpu::ErrorType::NoError,
                             "Texture power-of-two footprint may exceed limit");
    }
};

// Regression test for crbug.com/497202432, crbug.com/567735302, and crbug.com/584290690:
// 3D texture POT rounding, including non-POT ASTC block dimensions.
TEST_P(TexturePotFootprintTests, PowerOfTwoRounding3D) {
    auto descriptor = MakeDescriptor();
    descriptor.dimension = wgpu::TextureDimension::e3D;
    descriptor.size = {64, 64, 64};
    CheckTextureCreation(descriptor);

    // Below 1 MiB logically, but 2 MiB after PoT rounding: only the workaround should reject it.
    descriptor.size = {33, 65, 33};
    CheckPotFootprintExceedsLimit(descriptor);

    // Non-power-of-two ASTC block dimensions (6x6) in 3D: 33x33x32 blocks is ~544 KiB logically
    // (< 1 MiB), but rounds to 64x64x32 blocks = 2 MiB after block-space PoT rounding.
    if (device.HasFeature(wgpu::FeatureName::TextureCompressionASTCSliced3D)) {
        descriptor = MakeDescriptor();
        descriptor.dimension = wgpu::TextureDimension::e3D;
        descriptor.format = wgpu::TextureFormat::ASTC6x6Unorm;
        descriptor.size = {6 * 32, 6 * 32, 32};
        CheckTextureCreation(descriptor);
        descriptor.size = {6 * 33, 6 * 33, 32};
        CheckPotFootprintExceedsLimit(descriptor);
    }
}

// Regression test for crbug.com/576672152 and crbug.com/587464242:
// 1D, 2D, 2D array, and ASTC POT footprint rounding.
TEST_P(TexturePotFootprintTests, PowerOfTwoRounding1D2DAndArray) {
    auto descriptor = MakeDescriptor();
    descriptor.dimension = wgpu::TextureDimension::e2D;

    // 64 * 128 * 32 * 4 = 1 MiB after PoT rounding of width and height.
    descriptor.size = {33, 65, 32};
    CheckTextureCreation(descriptor);

    // 283,140 bytes logically (< 1 MiB), 64 * 128 * 33 * 4 = 1,081,344 bytes after PoT rounding.
    descriptor.size = {33, 65, 33};
    CheckPotFootprintExceedsLimit(descriptor);

    // Non-power-of-two ASTC block dimensions (12x12): 65x65 blocks rounds to 128x128 blocks
    // (1 MiB at 4 layers, 1.25 MiB at 5 layers while staying ~330 KiB logically).
    if (device.HasFeature(wgpu::FeatureName::TextureCompressionASTC)) {
        descriptor = MakeDescriptor();
        descriptor.format = wgpu::TextureFormat::ASTC12x12Unorm;
        descriptor.size = {12 * 65, 12 * 65, 4};
        CheckTextureCreation(descriptor);
        descriptor.size = {12 * 65, 12 * 65, 5};
        CheckPotFootprintExceedsLimit(descriptor);
    }

    // 1D texture within the PoT footprint limit succeeds.
    descriptor = MakeDescriptor();
    descriptor.dimension = wgpu::TextureDimension::e1D;
    descriptor.size = {1024, 1, 1};
    CheckTextureCreation(descriptor);
}

// Regression test for crbug.com/577605424 and crbug.com/587464242:
// multisampled depth/stencil POT footprint.
TEST_P(TexturePotFootprintTests, MultisampledDepthStencil) {
    auto descriptor = MakeDescriptor();
    descriptor.dimension = wgpu::TextureDimension::e2D;
    descriptor.format = wgpu::TextureFormat::Depth24PlusStencil8;
    descriptor.usage = wgpu::TextureUsage::RenderAttachment;
    descriptor.sampleCount = 4;

    // 65x129 rounds to 128x256: 128 * 256 * 4 * 8 = 1 MiB.
    descriptor.size = {65, 129, 1};
    CheckTextureCreation(descriptor);

    // 129 * 129 * 4 * 8 = 532,512 bytes logically (< 1 MiB), 256 * 256 * 4 * 8 = 2 MiB after PoT.
    descriptor.size = {129, 129, 1};
    CheckPotFootprintExceedsLimit(descriptor);

    // Depth16Unorm is estimated at 4 bytes/texel: 129x257x4 is ~265 KiB logically (< 1 MiB),
    // 256 * 256 * 4 * 4 = 1 MiB at 129x256, and 256 * 512 * 4 * 4 = 2 MiB at 129x257.
    descriptor.format = wgpu::TextureFormat::Depth16Unorm;
    descriptor.size = {129, 256, 1};
    CheckTextureCreation(descriptor);

    descriptor.size = {129, 257, 1};
    CheckPotFootprintExceedsLimit(descriptor);

    // Stencil8 can expand to 8 bytes/texel (e.g. Vulkan D32S8 fallback): 257x257 rounds to
    // 512x512 = 2 MiB at 8 bytes/texel while staying ~264 KiB logically.
    descriptor.sampleCount = 1;
    descriptor.format = wgpu::TextureFormat::Stencil8;
    descriptor.size = {256, 512, 1};
    CheckTextureCreation(descriptor);

    descriptor.size = {257, 257, 1};
    CheckPotFootprintExceedsLimit(descriptor);

    // Narrow 2D array slices are padded up to 64x64 blocks: 256x1x64 D24S8 is 128 KiB logically,
    // 256 * 64 * 64 * 8 = 8 MiB after tile padding.
    descriptor.format = wgpu::TextureFormat::Depth24PlusStencil8;
    descriptor.size = {256, 1, 64};
    CheckPotFootprintExceedsLimit(descriptor);
}

// Regression test for crbug.com/587464242 and crbug.com/577918421:
// full POT mip chain footprint when mipLevelCount > 1.
TEST_P(TexturePotFootprintTests, MipChainFootprint) {
    auto descriptor = MakeDescriptor();
    descriptor.dimension = wgpu::TextureDimension::e2D;

    // Full mip chain with 256x256 base (432 KiB with 64x64 per-mip tile alignment) succeeds.
    descriptor.size = {256, 256, 1};
    descriptor.mipLevelCount = 9;
    CheckTextureCreation(descriptor);

    // 256x128x6 RGBA8Unorm is 768 KiB at mip 0 and 960 KiB for 2 mips, but exceeds 1 MiB once
    // expanded to the full POT mip chain.
    descriptor.size = {256, 128, 6};
    descriptor.mipLevelCount = 1;
    CheckTextureCreation(descriptor);

    descriptor.mipLevelCount = 2;
    CheckPotFootprintExceedsLimit(descriptor);

    // NPOT 257x257 rounds to 512x512 at mip 0 (1 MiB) and exceeds 1 MiB with mipLevelCount > 1.
    descriptor.size = {257, 257, 1};
    descriptor.mipLevelCount = 1;
    CheckTextureCreation(descriptor);

    descriptor.mipLevelCount = 2;
    CheckPotFootprintExceedsLimit(descriptor);

    // 3D 64x64x64 base is 1 MiB with 1 mip level, and exceeds 1 MiB with mipLevelCount > 1.
    descriptor.dimension = wgpu::TextureDimension::e3D;
    descriptor.size = {64, 64, 64};
    descriptor.mipLevelCount = 1;
    CheckTextureCreation(descriptor);

    descriptor.mipLevelCount = 2;
    CheckPotFootprintExceedsLimit(descriptor);
}

DAWN_INSTANTIATE_TEST(
    TexturePotFootprintTests,
    OpenGLBackend({"limit_max_texture_bytes_to_1mb", "limit_texture_pot_footprint_to_4gb"}),
    OpenGLESBackend({"limit_max_texture_bytes_to_1mb", "limit_texture_pot_footprint_to_4gb"}),
    OpenGLESBackend({"limit_max_texture_bytes_to_1mb", "limit_texture_pot_footprint_to_4gb",
                     "gl_defer"}),
    VulkanBackend({"limit_max_texture_bytes_to_1mb", "limit_texture_pot_footprint_to_4gb"}),
    OpenGLBackend({"limit_max_texture_bytes_to_1mb"}, {"limit_texture_pot_footprint_to_4gb"}),
    OpenGLESBackend({"limit_max_texture_bytes_to_1mb"}, {"limit_texture_pot_footprint_to_4gb"}),
    VulkanBackend({"limit_max_texture_bytes_to_1mb"}, {"limit_texture_pot_footprint_to_4gb"}));

class TexturePotFootprint4GBTests : public TextureAllocationTests {
  protected:
    void GetRequiredLimits(const dawn::utils::ComboLimits& supported,
                           dawn::utils::ComboLimits& required) override {
        required.maxTextureDimension2D = supported.maxTextureDimension2D;
    }
};

TEST_P(TexturePotFootprint4GBTests, RejectsNear4GiB) {
    constexpr const char* kExpectedError =
        "Texture power-of-two footprint may exceed limit (3758096384 bytes).";

    // Normal NPOT 2D array texture (> 1 MiB, well below 3.5 GiB) succeeds.
    auto smallDesc = MakeDescriptor();
    smallDesc.size = {513, 513, 2};
    CheckTextureCreation(smallDesc);

    // Regression test for crbug.com/576672152: 2049x2049x16 RGBA32Float (within Compatibility
    // Mode limits) rounds to 4 GiB.
    wgpu::TextureDescriptor boundaryDesc;
    boundaryDesc.dimension = wgpu::TextureDimension::e2D;
    boundaryDesc.size = {2049, 2049, 16};
    boundaryDesc.format = wgpu::TextureFormat::RGBA32Float;
    boundaryDesc.usage = wgpu::TextureUsage::TextureBinding;
    CheckTextureCreation(boundaryDesc, wgpu::ErrorType::OutOfMemory, kExpectedError);

    // Regression test for crbug.com/497202432: 513x513x513 RGBA8Unorm 3D rounds to 4 GiB.
    wgpu::TextureDescriptor npot3DDesc;
    npot3DDesc.dimension = wgpu::TextureDimension::e3D;
    npot3DDesc.size = {513, 513, 513};
    npot3DDesc.format = wgpu::TextureFormat::RGBA8Unorm;
    npot3DDesc.usage = wgpu::TextureUsage::TextureBinding;
    CheckTextureCreation(npot3DDesc, wgpu::ErrorType::OutOfMemory, kExpectedError);

    // Regression test for crbug.com/577918421: 4096x2048x100 RGBA8Unorm with 2 mip levels
    // exceeds 4 GiB once expanded to a full power-of-two mip chain.
    wgpu::TextureDescriptor multiMipDesc;
    multiMipDesc.dimension = wgpu::TextureDimension::e2D;
    multiMipDesc.size = {4096, 2048, 100};
    multiMipDesc.mipLevelCount = 2;
    multiMipDesc.format = wgpu::TextureFormat::RGBA8Unorm;
    multiMipDesc.usage = wgpu::TextureUsage::TextureBinding;
    CheckTextureCreation(multiMipDesc, wgpu::ErrorType::OutOfMemory, kExpectedError);

    wgpu::Limits deviceLimits;
    ASSERT_EQ(device.GetLimits(&deviceLimits), wgpu::Status::Success);

    if (deviceLimits.maxTextureDimension2D >= 16384) {
        // Regression test for crbug.com/577605424: 16383x16384 MSAA 4x D24S8 rounds to 8 GiB.
        wgpu::TextureDescriptor msaaDepthStencilDesc;
        msaaDepthStencilDesc.dimension = wgpu::TextureDimension::e2D;
        msaaDepthStencilDesc.size = {16383, 16384, 1};
        msaaDepthStencilDesc.format = wgpu::TextureFormat::Depth24PlusStencil8;
        msaaDepthStencilDesc.sampleCount = 4;
        msaaDepthStencilDesc.usage = wgpu::TextureUsage::RenderAttachment;
        CheckTextureCreation(msaaDepthStencilDesc, wgpu::ErrorType::OutOfMemory, kExpectedError);
    }
}

DAWN_INSTANTIATE_TEST(TexturePotFootprint4GBTests,
                      OpenGLBackend({"limit_texture_pot_footprint_to_4gb"}),
                      OpenGLESBackend({"limit_texture_pot_footprint_to_4gb"}),
                      OpenGLESBackend({"limit_texture_pot_footprint_to_4gb", "gl_defer"}),
                      VulkanBackend({"limit_texture_pot_footprint_to_4gb"}));

}  // anonymous namespace
}  // namespace dawn
