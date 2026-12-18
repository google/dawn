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

#include <atomic>
#include <vector>

#include "partition_alloc/pointers/raw_ptr.h"
#include "src/dawn/native/Device.h"
#include "src/dawn/native/metal/DeviceMTL.h"
#include "src/dawn/native/metal/Forward.h"
#include "src/dawn/native/metal/QueueMTL.h"
#include "src/dawn/tests/DawnTest.h"
#include "src/dawn/utils/ComboRenderPipelineDescriptor.h"
#include "src/dawn/utils/WGPUHelpers.h"

namespace dawn::native {
namespace {

using namespace metal;

class MetalAutoreleasePoolTests : public DawnTest {
  private:
    void SetUp() override {
        DawnTest::SetUp();
        DAWN_TEST_UNSUPPORTED_IF(UsesWire());

        mMtlQueue = ToBackend(FromAPI(device.Get())->GetQueue());
    }

  protected:
    raw_ptr<Queue> mMtlQueue = nullptr;
};

// Test that the MTLCommandBuffer owned by the pending command context can
// outlive an autoreleasepool block.
TEST_P(MetalAutoreleasePoolTests, CommandBufferOutlivesAutorelease) {
    @autoreleasepool {
        // Get the recording context which will allocate a MTLCommandBuffer.
        // It will get autoreleased at the end of this block.
        mMtlQueue->GetPendingCommandContext();
    }

    // Submitting the command buffer should succeed.
    ASSERT_TRUE(mMtlQueue->SubmitPendingCommandBuffer().IsSuccess());
}

// Test that the MTLBlitCommandEncoder owned by the pending command context
// can outlive an autoreleasepool block.
TEST_P(MetalAutoreleasePoolTests, EncoderOutlivesAutorelease) {
    @autoreleasepool {
        // Get the recording context which will allocate a MTLCommandBuffer.
        // Begin a blit encoder.
        // Both will get autoreleased at the end of this block.
        mMtlQueue->GetPendingCommandContext()->EnsureBlit();
    }

    // Submitting the command buffer should succeed.
    mMtlQueue->GetPendingCommandContext()->EndBlit();
    ASSERT_TRUE(mMtlQueue->SubmitPendingCommandBuffer().IsSuccess());
}

DAWN_INSTANTIATE_TEST(MetalAutoreleasePoolTests, MetalBackend());

class MetalMtlLibraryCacheTests : public DawnTest {
  protected:
    void SetUp() override {
        DawnTest::SetUp();
        DAWN_TEST_UNSUPPORTED_IF(UsesWire());
    }
};

// Verify that Device::LookupMtlLibrary/StoreMtlLibrary reuses compiled MTLLibraries across
// pipelines sharing identical MSL + MTLCompileOptions, while preserving pixel correctness.
TEST_P(MetalMtlLibraryCacheTests, ReuseLibraryAcrossPipelinesAndRenderPixels) {
    Device* mtlDevice = ToBackend(FromAPI(device.Get()));
    const uint64_t initialHits = mtlDevice->GetMtlLibraryCacheHitsForTesting();
    const uint64_t initialMisses = mtlDevice->GetMtlLibraryCacheMissesForTesting();

    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, R"(
        @vertex fn vsMain(@builtin(vertex_index) idx : u32) -> @builtin(position) vec4f {
            var pos = array<vec2f, 3>(vec2f(-1.0, 3.0), vec2f(-1.0, -1.0), vec2f(3.0, -1.0));
            return vec4f(pos[idx], 0.0, 1.0);
        }
    )");
    wgpu::ShaderModule fsRed = utils::CreateShaderModule(device, R"(
        @fragment fn fsMain() -> @location(0) vec4f { return vec4f(1.0, 0.0, 0.0, 1.0); }
    )");
    wgpu::ShaderModule fsGreen = utils::CreateShaderModule(device, R"(
        @fragment fn fsMain() -> @location(0) vec4f { return vec4f(0.0, 1.0, 0.0, 1.0); }
    )");

    utils::BasicRenderPass renderPass = utils::CreateBasicRenderPass(device, 4, 4);

    auto makePipeline = [&](wgpu::ShaderModule fs, bool enableBlend) {
        utils::ComboRenderPipelineDescriptor desc;
        desc.vertex.module = vsModule;
        desc.cFragment.module = fs;
        desc.cTargets[0].format = renderPass.colorFormat;
        wgpu::BlendState blend = {};
        if (enableBlend) {
            blend.color.operation = wgpu::BlendOperation::Add;
            blend.color.srcFactor = wgpu::BlendFactor::One;
            blend.color.dstFactor = wgpu::BlendFactor::Zero;
            blend.alpha.operation = wgpu::BlendOperation::Add;
            blend.alpha.srcFactor = wgpu::BlendFactor::One;
            blend.alpha.dstFactor = wgpu::BlendFactor::Zero;
            desc.cTargets[0].blend = &blend;
        }
        return device.CreateRenderPipeline(&desc);
    };

    // Pipeline 1: cold miss for both V and F.
    wgpu::RenderPipeline p1 = makePipeline(fsRed, false);
    EXPECT_EQ(mtlDevice->GetMtlLibraryCacheHitsForTesting(), initialHits);
    EXPECT_EQ(mtlDevice->GetMtlLibraryCacheMissesForTesting(), initialMisses + 2);

    // Pipeline 2: shares vsModule -> 1 V hit, 1 F miss.
    wgpu::RenderPipeline p2 = makePipeline(fsGreen, false);
    EXPECT_EQ(mtlDevice->GetMtlLibraryCacheHitsForTesting(), initialHits + 1);
    EXPECT_EQ(mtlDevice->GetMtlLibraryCacheMissesForTesting(), initialMisses + 3);

    // Pipeline 3: shares both vsModule and fsGreen (different blend state) -> 2 hits, 0 misses.
    wgpu::RenderPipeline p3 = makePipeline(fsGreen, true);
    EXPECT_EQ(mtlDevice->GetMtlLibraryCacheHitsForTesting(), initialHits + 3);
    EXPECT_EQ(mtlDevice->GetMtlLibraryCacheMissesForTesting(), initialMisses + 3);

    auto drawAndCheck = [&](wgpu::RenderPipeline pipeline, utils::RGBA8 expected) {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass.renderPassInfo);
        pass.SetPipeline(pipeline);
        pass.Draw(3);
        pass.End();
        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);
        EXPECT_PIXEL_RGBA8_EQ(expected, renderPass.color, 1, 1);
    };

    drawAndCheck(p1, utils::RGBA8::kRed);
    drawAndCheck(p2, utils::RGBA8::kGreen);
    drawAndCheck(p3, utils::RGBA8::kGreen);
}

// Verify parallel vertex + fragment compilation via CreateRenderPipelineAsync, cache thread safety,
// and preserveInvariance cache-key separation.
TEST_P(MetalMtlLibraryCacheTests, ParallelAsyncRenderPipelinesAndInvarianceKey) {
    Device* mtlDevice = ToBackend(FromAPI(device.Get()));
    const uint64_t initialMisses = mtlDevice->GetMtlLibraryCacheMissesForTesting();

    wgpu::ShaderModule vsNormal = utils::CreateShaderModule(device, R"(
        @vertex fn vsMain(@builtin(vertex_index) idx : u32) -> @builtin(position) vec4f {
            var pos = array<vec2f, 3>(vec2f(-1.0, 3.0), vec2f(-1.0, -1.0), vec2f(3.0, -1.0));
            return vec4f(pos[idx], 0.0, 1.0);
        }
    )");
    wgpu::ShaderModule vsInvariant = utils::CreateShaderModule(device, R"(
        @vertex fn vsMain(@builtin(vertex_index) idx : u32) -> @builtin(position) @invariant vec4f {
            var pos = array<vec2f, 3>(vec2f(-1.0, 3.0), vec2f(-1.0, -1.0), vec2f(3.0, -1.0));
            return vec4f(pos[idx], 0.0, 1.0);
        }
    )");
    wgpu::ShaderModule fsBlue = utils::CreateShaderModule(device, R"(
        @fragment fn fsMain() -> @location(0) vec4f { return vec4f(0.0, 0.0, 1.0, 1.0); }
    )");

    utils::BasicRenderPass renderPass = utils::CreateBasicRenderPass(device, 4, 4);

    constexpr uint32_t kCount = 6;
    std::atomic<uint32_t> completed{0};
    std::vector<wgpu::RenderPipeline> pipelines(kCount);
    for (uint32_t i = 0; i < kCount; ++i) {
        utils::ComboRenderPipelineDescriptor desc;
        desc.vertex.module = (i % 2 == 0) ? vsNormal : vsInvariant;
        desc.cFragment.module = fsBlue;
        desc.cTargets[0].format = renderPass.colorFormat;
        if (i >= 2) {
            desc.cTargets[0].writeMask = wgpu::ColorWriteMask::All;
        }
        device.CreateRenderPipelineAsync(
            &desc, wgpu::CallbackMode::AllowProcessEvents,
            [&, i](wgpu::CreatePipelineAsyncStatus status, wgpu::RenderPipeline pipeline,
                   wgpu::StringView) {
                EXPECT_EQ(status, wgpu::CreatePipelineAsyncStatus::Success);
                pipelines[i] = std::move(pipeline);
                completed.fetch_add(1, std::memory_order_release);
            });
    }

    while (completed.load(std::memory_order_acquire) < kCount) {
        WaitABit();
    }

    // vsNormal, vsInvariant, and fsBlue must have compiled cleanly (at least 3 distinct misses,
    // and shared stages across the 6 pipelines hit the cache).
    EXPECT_GE(mtlDevice->GetMtlLibraryCacheMissesForTesting(), initialMisses + 3);
    EXPECT_GT(mtlDevice->GetMtlLibraryCacheHitsForTesting(), 0u);

    for (uint32_t i = 0; i < kCount; ++i) {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass.renderPassInfo);
        pass.SetPipeline(pipelines[i]);
        pass.Draw(3);
        pass.End();
        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);
        EXPECT_PIXEL_RGBA8_EQ(utils::RGBA8::kBlue, renderPass.color, 1, 1);
    }
}

DAWN_INSTANTIATE_TEST(MetalMtlLibraryCacheTests, MetalBackend());

}  // anonymous namespace
}  // namespace dawn::native
