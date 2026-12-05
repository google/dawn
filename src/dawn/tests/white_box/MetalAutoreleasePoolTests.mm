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

class MetalConcurrentCompilationBurstTests : public DawnTest {
  protected:
    void SetUp() override {
        DawnTest::SetUp();
        DAWN_TEST_UNSUPPORTED_IF(UsesWire());
    }
};

// Verify that MetalMaximizeConcurrentCompilationOnBurst keeps concurrent compilation un-latched
// for light/sequential workloads and latches only when >= kConcurrentCompilationBurstThreshold
// async pipelines are in-flight simultaneously.
TEST_P(MetalConcurrentCompilationBurstTests, LatchOnlyOnAsyncPipelineBurst) {
    // Create an Instance with metal_maximize_concurrent_compilation_on_burst
    // (ToggleStage::Instance).
    const char* kBurstToggle = "metal_maximize_concurrent_compilation_on_burst";
    wgpu::DawnTogglesDescriptor instanceTogglesDesc = {};
    instanceTogglesDesc.enabledToggleCount = 1;
    instanceTogglesDesc.enabledToggles = &kBurstToggle;

    wgpu::InstanceDescriptor instanceDesc = {};
    instanceDesc.nextInChain = &instanceTogglesDesc;
    auto instance = std::make_unique<Instance>(&instanceDesc);

    wgpu::Instance apiInstance(instance->Get());
    wgpu::RequestAdapterOptions adapterOpts = {};
    adapterOpts.backendType = wgpu::BackendType::Metal;
    auto adapters = instance->EnumerateAdapters(&adapterOpts);
    ASSERT_FALSE(adapters.empty());

    wgpu::DeviceDescriptor deviceDesc = {};
    wgpu::Device burstDevice = wgpu::Device::Acquire(adapters[0].CreateDevice(&deviceDesc));
    ASSERT_NE(burstDevice, nullptr);

    Device* mtlDevice = ToBackend(FromAPI(burstDevice.Get()));
    EXPECT_TRUE(mtlDevice->IsToggleEnabled(Toggle::MetalMaximizeConcurrentCompilationOnBurst));
    EXPECT_FALSE(mtlDevice->DidMaximizeConcurrentCompilationForTesting());

    // Sequential light usage (below burst threshold) must not latch concurrent compilation.
    for (int i = 0; i < 2; ++i) {
        std::string wgsl = "@compute @workgroup_size(1) fn main() { let x = " + std::to_string(i) +
                           "u; _ = x; }";
        wgpu::ComputePipelineDescriptor desc;
        desc.compute.module = utils::CreateShaderModule(burstDevice, wgsl.c_str());

        bool done = false;
        burstDevice.CreateComputePipelineAsync(
            &desc, wgpu::CallbackMode::AllowProcessEvents,
            [&](wgpu::CreatePipelineAsyncStatus status, wgpu::ComputePipeline pipeline,
                wgpu::StringView) {
                EXPECT_EQ(status, wgpu::CreatePipelineAsyncStatus::Success);
                EXPECT_NE(pipeline, nullptr);
                done = true;
            });
        while (!done) {
            apiInstance.ProcessEvents();
        }
    }
    EXPECT_FALSE(mtlDevice->DidMaximizeConcurrentCompilationForTesting());
    EXPECT_EQ(mtlDevice->GetInFlightAsyncPipelinesForTesting(), 0u);

    // Pre-create shader modules so CreateComputePipelineAsync calls queue back-to-back as a true
    // concurrent burst (>= 4 in-flight async pipelines).
    constexpr uint32_t kBurstCount = 8;
    std::vector<wgpu::ShaderModule> modules(kBurstCount);
    for (uint32_t i = 0; i < kBurstCount; ++i) {
        std::string wgsl =
            "@group(0) @binding(0) var<storage, read_write> out : array<u32>;\n"
            "@compute @workgroup_size(64) fn main(@builtin(global_invocation_id) gid : vec3u) {\n"
            "  var acc : f32 = f32(gid.x + " +
            std::to_string(100u + i) +
            "u);\n"
            "  for (var k = 0u; k < 16u; k = k + 1u) { acc = sin(acc) + cos(acc * 1.1); }\n"
            "  out[gid.x] = bitcast<u32>(acc);\n"
            "}\n";
        modules[i] = utils::CreateShaderModule(burstDevice, wgsl.c_str());
    }

    std::atomic<uint32_t> completed{0};
    std::vector<wgpu::ComputePipeline> pipelines(kBurstCount);
    for (uint32_t i = 0; i < kBurstCount; ++i) {
        wgpu::ComputePipelineDescriptor desc;
        desc.compute.module = modules[i];

        burstDevice.CreateComputePipelineAsync(
            &desc, wgpu::CallbackMode::AllowProcessEvents,
            [&, i](wgpu::CreatePipelineAsyncStatus status, wgpu::ComputePipeline pipeline,
                   wgpu::StringView) {
                EXPECT_EQ(status, wgpu::CreatePipelineAsyncStatus::Success);
                pipelines[i] = std::move(pipeline);
                completed.fetch_add(1, std::memory_order_release);
            });
    }

    while (completed.load(std::memory_order_acquire) < kBurstCount) {
        apiInstance.ProcessEvents();
    }
    EXPECT_TRUE(mtlDevice->DidMaximizeConcurrentCompilationForTesting());
    EXPECT_EQ(mtlDevice->GetInFlightAsyncPipelinesForTesting(), 0u);
#if DAWN_PLATFORM_IS(MACOS)
    if (@available(macOS 13.3, *)) {
        EXPECT_TRUE(mtlDevice->GetMTLDevice().shouldMaximizeConcurrentCompilation);
    }
#endif
}

// Verify that a second Instance with metal_maximize_concurrent_compilation_on_burst off (or
// explicitly disabled) does not reset an already-enabled YES opt-in on the shared MTLDevice.
TEST_P(MetalConcurrentCompilationBurstTests, SecondInstanceWithoutTogglePreservesSharedOptIn) {
    const char* kBurstToggle = "metal_maximize_concurrent_compilation_on_burst";

    // Instance 1 enables the burst toggle and latches shouldMaximizeConcurrentCompilation = YES.
    wgpu::DawnTogglesDescriptor enabledTogglesDesc = {};
    enabledTogglesDesc.enabledToggleCount = 1;
    enabledTogglesDesc.enabledToggles = &kBurstToggle;
    wgpu::InstanceDescriptor instanceDesc1 = {};
    instanceDesc1.nextInChain = &enabledTogglesDesc;
    auto instance1 = std::make_unique<Instance>(&instanceDesc1);
    wgpu::Instance apiInstance1(instance1->Get());

    wgpu::RequestAdapterOptions adapterOpts = {};
    adapterOpts.backendType = wgpu::BackendType::Metal;
    auto adapters1 = instance1->EnumerateAdapters(&adapterOpts);
    ASSERT_FALSE(adapters1.empty());

    wgpu::DeviceDescriptor deviceDesc = {};
    wgpu::Device burstDevice = wgpu::Device::Acquire(adapters1[0].CreateDevice(&deviceDesc));
    ASSERT_NE(burstDevice, nullptr);
    Device* mtlDevice1 = ToBackend(FromAPI(burstDevice.Get()));

    constexpr uint32_t kBurstCount = 8;
    std::vector<wgpu::ShaderModule> modules(kBurstCount);
    for (uint32_t i = 0; i < kBurstCount; ++i) {
        std::string wgsl = "@compute @workgroup_size(1) fn main() { let v = " +
                           std::to_string(200u + i) + "u; _ = v; }";
        modules[i] = utils::CreateShaderModule(burstDevice, wgsl.c_str());
    }

    std::atomic<uint32_t> completed1{0};
    std::vector<wgpu::ComputePipeline> pipelines1(kBurstCount);
    for (uint32_t i = 0; i < kBurstCount; ++i) {
        wgpu::ComputePipelineDescriptor desc;
        desc.compute.module = modules[i];
        burstDevice.CreateComputePipelineAsync(
            &desc, wgpu::CallbackMode::AllowProcessEvents,
            [&, i](wgpu::CreatePipelineAsyncStatus status, wgpu::ComputePipeline pipeline,
                   wgpu::StringView) {
                EXPECT_EQ(status, wgpu::CreatePipelineAsyncStatus::Success);
                pipelines1[i] = std::move(pipeline);
                completed1.fetch_add(1, std::memory_order_release);
            });
    }
    while (completed1.load(std::memory_order_acquire) < kBurstCount) {
        apiInstance1.ProcessEvents();
    }
    EXPECT_TRUE(mtlDevice1->DidMaximizeConcurrentCompilationForTesting());
#if DAWN_PLATFORM_IS(MACOS)
    if (@available(macOS 13.3, *)) {
        EXPECT_TRUE(mtlDevice1->GetMTLDevice().shouldMaximizeConcurrentCompilation);
    }
#endif

    // Instance 2 has the toggle explicitly disabled (and a third instance with defaults off).
    wgpu::DawnTogglesDescriptor disabledTogglesDesc = {};
    disabledTogglesDesc.disabledToggleCount = 1;
    disabledTogglesDesc.disabledToggles = &kBurstToggle;
    wgpu::InstanceDescriptor instanceDesc2 = {};
    instanceDesc2.nextInChain = &disabledTogglesDesc;
    auto instance2 = std::make_unique<Instance>(&instanceDesc2);
    wgpu::Instance apiInstance2(instance2->Get());

    auto adapters2 = instance2->EnumerateAdapters(&adapterOpts);
    ASSERT_FALSE(adapters2.empty());
    wgpu::Device nonBurstDevice = wgpu::Device::Acquire(adapters2[0].CreateDevice(&deviceDesc));
    ASSERT_NE(nonBurstDevice, nullptr);
    Device* mtlDevice2 = ToBackend(FromAPI(nonBurstDevice.Get()));
    EXPECT_FALSE(mtlDevice2->IsToggleEnabled(Toggle::MetalMaximizeConcurrentCompilationOnBurst));
    EXPECT_EQ(mtlDevice1->GetMTLDevice(), mtlDevice2->GetMTLDevice());

    std::atomic<uint32_t> completed2{0};
    std::vector<wgpu::ComputePipeline> pipelines2(kBurstCount);
    wgpu::ShaderModule mod2 = utils::CreateShaderModule(
        nonBurstDevice, "@compute @workgroup_size(1) fn main() { _ = 42u; }");
    for (uint32_t i = 0; i < kBurstCount; ++i) {
        wgpu::ComputePipelineDescriptor desc;
        desc.compute.module = mod2;
        nonBurstDevice.CreateComputePipelineAsync(
            &desc, wgpu::CallbackMode::AllowProcessEvents,
            [&, i](wgpu::CreatePipelineAsyncStatus status, wgpu::ComputePipeline pipeline,
                   wgpu::StringView) {
                EXPECT_EQ(status, wgpu::CreatePipelineAsyncStatus::Success);
                pipelines2[i] = std::move(pipeline);
                completed2.fetch_add(1, std::memory_order_release);
            });
    }
    while (completed2.load(std::memory_order_acquire) < kBurstCount) {
        apiInstance2.ProcessEvents();
    }
    EXPECT_FALSE(mtlDevice2->DidMaximizeConcurrentCompilationForTesting());
    EXPECT_EQ(mtlDevice2->GetInFlightAsyncPipelinesForTesting(), 0u);
#if DAWN_PLATFORM_IS(MACOS)
    if (@available(macOS 13.3, *)) {
        EXPECT_TRUE(mtlDevice2->GetMTLDevice().shouldMaximizeConcurrentCompilation);
    }
#endif

    // Drop Instance 1 & 2 devices and verify shared MTLDevice opt-in was never reset to NO.
    NSPRef<id<MTLDevice>> sharedMtlDevice(mtlDevice2->GetMTLDevice());
    pipelines1.clear();
    pipelines2.clear();
    modules.clear();
    mod2 = nullptr;
    burstDevice = nullptr;
    nonBurstDevice = nullptr;
    instance1.reset();
    instance2.reset();
#if DAWN_PLATFORM_IS(MACOS)
    if (@available(macOS 13.3, *)) {
        EXPECT_TRUE((*sharedMtlDevice).shouldMaximizeConcurrentCompilation);
    }
#else
    (void)sharedMtlDevice;
#endif
}

DAWN_INSTANTIATE_TEST(MetalConcurrentCompilationBurstTests, MetalBackend());

}  // anonymous namespace
}  // namespace dawn::native
