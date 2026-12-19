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

#include <webgpu/webgpu_cpp.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <new>
#include <unordered_map>
#include <utility>
#include <vector>

#include "dawn/dawn_proc.h"
#include "dawn/native/DawnNative.h"
#include "partition_alloc/pointers/raw_ptr.h"
#include "src/dawn/common/Compiler.h"
#include "src/dawn/common/GPUInfo.h"
#include "src/dawn/common/MutexProtected.h"
#include "src/dawn/common/Sha3.h"
#include "src/dawn/common/StringViewUtils.h"

#if defined(DAWN_ENABLE_BACKEND_VULKAN)
// This must be above VulkanBackend.h otherwise vulkan.h will be included before we can wrap it with
// vulkan_platform.h.
#include "src/dawn/common/vulkan_platform.h"

// After vulkan_platform
#include "dawn/native/VulkanBackend.h"
#endif  // defined(DAWN_ENABLE_BACKEND_VULKAN)

#if defined(DAWN_ENABLE_BACKEND_D3D11)
#include "dawn/native/D3D11Backend.h"
#endif  // defined(DAWN_ENABLE_BACKEND_D3D11)

#if defined(DAWN_ENABLE_BACKEND_D3D12)
#include "dawn/native/D3D12Backend.h"
#endif  // defined(DAWN_ENABLE_BACKEND_D3D12)

#if defined(DAWN_ENABLE_BACKEND_OPENGL)
#include "dawn/native/OpenGLBackend.h"
#endif  // defined(DAWN_ENABLE_BACKEND_OPENGL)

#include <gmock/gmock.h>
#include <gtest/gtest.h>

namespace dawn {
namespace {

using ::testing::Test;

class AdapterEnumerationTests : public Test {
    void SetUp() override { dawnProcSetProcs(&dawn::native::GetProcs()); }
};

// Test only enumerating the fallback adapters
TEST_F(AdapterEnumerationTests, OnlyFallback) {
    native::Instance instance;

    wgpu::RequestAdapterOptions adapterOptions = {};
    adapterOptions.forceFallbackAdapter = true;

    const auto& adapters = instance.EnumerateAdapters(&adapterOptions);
    for (const auto& nativeAdapter : adapters) {
        wgpu::Adapter adapter = wgpu::Adapter(nativeAdapter.Get());
        wgpu::AdapterInfo info;
        adapter.GetInfo(&info);

        EXPECT_TRUE(info.backendType == wgpu::BackendType::Vulkan ||
                    info.backendType == wgpu::BackendType::WebGPU);
        EXPECT_EQ(info.adapterType, wgpu::AdapterType::CPU);
        EXPECT_TRUE(gpu_info::IsGoogleSwiftshader(info.vendorID, info.deviceID));
    }
}

// Test enumerating only Vulkan physical devices
TEST_F(AdapterEnumerationTests, OnlyVulkan) {
    native::Instance instance;

    wgpu::RequestAdapterOptions adapterOptions = {};
    adapterOptions.backendType = wgpu::BackendType::Vulkan;

    const auto& adapters = instance.EnumerateAdapters(&adapterOptions);
    for (const auto& nativeAdapter : adapters) {
        wgpu::Adapter adapter = wgpu::Adapter(nativeAdapter.Get());
        wgpu::AdapterInfo info;
        adapter.GetInfo(&info);

        EXPECT_EQ(info.backendType, wgpu::BackendType::Vulkan);
    }
}

#if defined(DAWN_ENABLE_BACKEND_VULKAN)
// Minimal portable counting allocator for testing VkAllocationCallbacks.
class TestVulkanAllocationCallbacks final : public native::vulkan::VulkanAllocationCallbacks {
  public:
    struct Stats {
        std::atomic<int> allocs{0};
        std::atomic<int> frees{0};
        std::atomic<int> liveCount{0};
    };

    explicit TestVulkanAllocationCallbacks(Stats* stats) : mStats(stats) {
        ++mStats->liveCount;
        // Forward Vulkan C callbacks to the member methods below.
        mCallbacks.pUserData = this;
        mCallbacks.pfnAllocation = [](void* pUserData, size_t size, size_t alignment,
                                      VkSystemAllocationScope) VKAPI_ATTR -> void* {
            auto* self = static_cast<TestVulkanAllocationCallbacks*>(pUserData);
            return self->Alloc(size, alignment);
        };
        mCallbacks.pfnReallocation = [](void* pUserData, void* pOriginal, size_t size,
                                        size_t alignment, VkSystemAllocationScope)
                                         VKAPI_ATTR -> void* {
            auto* self = static_cast<TestVulkanAllocationCallbacks*>(pUserData);
            return self->Realloc(pOriginal, size, alignment);
        };
        mCallbacks.pfnFree = [](void* pUserData, void* pMemory) VKAPI_ATTR {
            auto* self = static_cast<TestVulkanAllocationCallbacks*>(pUserData);
            self->Free(pMemory);
        };
    }
    ~TestVulkanAllocationCallbacks() override { --mStats->liveCount; }
    const VkAllocationCallbacks* GetCallbacks() const override { return &mCallbacks; }

  private:
    struct AllocInfo {
        size_t size;
        size_t alignment;
    };

    void* Alloc(size_t size, size_t alignment) {
        void* ptr = ::operator new(size, std::align_val_t{alignment});
        mLiveAllocs->emplace(ptr, AllocInfo{size, alignment});
        ++mStats->allocs;
        return ptr;
    }

    void* Realloc(void* pOriginal, size_t size, size_t alignment) {
        if (pOriginal == nullptr) {
            return Alloc(size, alignment);
        }
        if (size == 0) {
            Free(pOriginal);
            return nullptr;
        }
        size_t oldSize = mLiveAllocs->at(pOriginal).size;
        void* newPtr = Alloc(size, alignment);
        // SAFETY: Both pointers have at least `std::min(oldSize, size)` bytes.
        DAWN_UNSAFE_BUFFERS(std::memcpy(newPtr, pOriginal, std::min(oldSize, size)));
        Free(pOriginal);
        return newPtr;
    }

    void Free(void* pMemory) {
        if (pMemory == nullptr) {
            return;
        }
        size_t alignment = mLiveAllocs.Use([&](auto liveAllocs) {
            auto it = liveAllocs->find(pMemory);
            DAWN_ASSERT(it != liveAllocs->end());
            size_t align = it->second.alignment;
            liveAllocs->erase(it);
            return align;
        });
        ++mStats->frees;
        ::operator delete(pMemory, std::align_val_t{alignment});
    }

    raw_ptr<Stats> mStats;
    VkAllocationCallbacks mCallbacks = {};
    // C++ has no portable aligned realloc and aligned operator delete requires the original
    // alignment, so track each live allocation's size and alignment. Since this is just a test this
    // map is simpler than having an allocation header, but in practice that would be much faster
    // (or passing directly to an allocator that already handles these things).
    MutexProtected<std::unordered_map<void*, AllocInfo>> mLiveAllocs;
};

// Verifies instance callbacks are used and outlive vkDestroyInstance().
TEST_F(AdapterEnumerationTests, VulkanAllocationCallbacks) {
    TestVulkanAllocationCallbacks::Stats stats;
    bool foundAdapters = false;
    {
        native::vulkan::VulkanInstanceDescriptor vulkanDesc;
        // OK to capture by reference here because we're going to drop the instance immediately.
        vulkanDesc.createAllocationCallbacks = [&]() {
            return std::make_unique<TestVulkanAllocationCallbacks>(&stats);
        };

        wgpu::InstanceDescriptor instanceDesc = {};
        instanceDesc.nextInChain = &vulkanDesc;
        native::Instance instance(&instanceDesc);

        wgpu::RequestAdapterOptions adapterOptions = {};
        adapterOptions.backendType = wgpu::BackendType::Vulkan;
        foundAdapters = !instance.EnumerateAdapters(&adapterOptions).empty();
        if (foundAdapters) {
            // Multiple VulkanInstances may be tried during adapter enumeration (e.g. system ICD
            // failing before SwiftShader succeeds), so check that at least one is still live.
            EXPECT_GT(stats.liveCount.load(), 0);
        }
    }

    if (foundAdapters) {
        EXPECT_GT(stats.allocs.load(), 0);
        EXPECT_GT(stats.frees.load(), 0);
    }
    EXPECT_EQ(stats.liveCount.load(), 0);
}
#endif  // defined(DAWN_ENABLE_BACKEND_VULKAN)

// Test enumerating only D3D11 physical devices
TEST_F(AdapterEnumerationTests, OnlyD3D11) {
    native::Instance instance;

    wgpu::RequestAdapterOptions adapterOptions = {};
    adapterOptions.backendType = wgpu::BackendType::D3D11;

    const auto& adapters = instance.EnumerateAdapters(&adapterOptions);
    for (const auto& nativeAdapter : adapters) {
        wgpu::Adapter adapter = wgpu::Adapter(nativeAdapter.Get());
        wgpu::AdapterInfo info;
        adapter.GetInfo(&info);

        EXPECT_EQ(info.backendType, wgpu::BackendType::D3D11);
    }
}

#if defined(DAWN_ENABLE_BACKEND_D3D11)
// Test enumerating a D3D11 physical device from a prexisting DXGI adapter
TEST_F(AdapterEnumerationTests, MatchingDXGIAdapterD3D11) {
    using Microsoft::WRL::ComPtr;

    ComPtr<IDXGIFactory4> dxgiFactory;
    HRESULT hr = ::CreateDXGIFactory2(0, IID_PPV_ARGS(&dxgiFactory));
    ASSERT_EQ(hr, S_OK);

    for (uint32_t adapterIndex = 0;; ++adapterIndex) {
        ComPtr<IDXGIAdapter1> dxgiAdapter = nullptr;
        if (dxgiFactory->EnumAdapters1(adapterIndex, &dxgiAdapter) == DXGI_ERROR_NOT_FOUND) {
            break;  // No more adapters to enumerate.
        }

        native::Instance instance;

        DXGI_ADAPTER_DESC adapterDesc;
        dxgiAdapter->GetDesc(&adapterDesc);

        native::d3d::RequestAdapterOptionsLUID luidOptions = {};
        luidOptions.adapterLUID = adapterDesc.AdapterLuid;

        wgpu::RequestAdapterOptions adapterOptions = {};
        adapterOptions.backendType = wgpu::BackendType::D3D11;
        adapterOptions.nextInChain = &luidOptions;

        const auto& nativeAdapters = instance.EnumerateAdapters(&adapterOptions);
        if (nativeAdapters.empty()) {
            // Initialize of the backend may fail.
            continue;
        }
        ASSERT_EQ(nativeAdapters.size(), 1u);

        wgpu::Adapter adapter = wgpu::Adapter(nativeAdapters[0].Get());
        wgpu::AdapterInfo info;
        adapter.GetInfo(&info);
        EXPECT_EQ(info.backendType, wgpu::BackendType::D3D11);

        // Test that enumeration again yields the same adapter device.
        const auto& nativeAdaptersAgain = instance.EnumerateAdapters(&adapterOptions);
        ASSERT_EQ(nativeAdaptersAgain.size(), 1u);

        wgpu::Adapter adapterAgain = wgpu::Adapter(nativeAdaptersAgain[0].Get());
        wgpu::AdapterInfo infoAgain;
        adapterAgain.GetInfo(&infoAgain);

        EXPECT_EQ(info.vendor, infoAgain.vendor);
        EXPECT_EQ(info.architecture, infoAgain.architecture);
        EXPECT_EQ(info.device, infoAgain.device);
        EXPECT_EQ(info.description, infoAgain.description);
        EXPECT_EQ(info.backendType, infoAgain.backendType);
        EXPECT_EQ(info.adapterType, infoAgain.adapterType);
        EXPECT_EQ(info.vendorID, infoAgain.vendorID);
        EXPECT_EQ(info.deviceID, infoAgain.deviceID);
    }
}
#endif  // defined(DAWN_ENABLE_BACKEND_D3D11)

// Test enumerating only D3D12 physical devices
TEST_F(AdapterEnumerationTests, OnlyD3D12) {
    native::Instance instance;

    wgpu::RequestAdapterOptions adapterOptions;
    adapterOptions.backendType = wgpu::BackendType::D3D12;

    const auto& adapters = instance.EnumerateAdapters(&adapterOptions);
    for (const auto& nativeAdapter : adapters) {
        wgpu::Adapter adapter = wgpu::Adapter(nativeAdapter.Get());
        wgpu::AdapterInfo info;
        adapter.GetInfo(&info);

        EXPECT_EQ(info.backendType, wgpu::BackendType::D3D12);
    }
}

#if defined(DAWN_ENABLE_BACKEND_D3D12)
// Test enumerating a D3D12 physical device from a prexisting DXGI adapter
TEST_F(AdapterEnumerationTests, MatchingDXGIAdapterD3D12) {
    using Microsoft::WRL::ComPtr;

    ComPtr<IDXGIFactory4> dxgiFactory;
    HRESULT hr = ::CreateDXGIFactory2(0, IID_PPV_ARGS(&dxgiFactory));
    ASSERT_EQ(hr, S_OK);

    for (uint32_t adapterIndex = 0;; ++adapterIndex) {
        ComPtr<IDXGIAdapter1> dxgiAdapter = nullptr;
        if (dxgiFactory->EnumAdapters1(adapterIndex, &dxgiAdapter) == DXGI_ERROR_NOT_FOUND) {
            break;  // No more adapters to enumerate.
        }

        native::Instance instance;

        DXGI_ADAPTER_DESC adapterDesc;
        dxgiAdapter->GetDesc(&adapterDesc);

        native::d3d::RequestAdapterOptionsLUID luidOptions = {};
        luidOptions.adapterLUID = adapterDesc.AdapterLuid;

        wgpu::RequestAdapterOptions adapterOptions = {};
        adapterOptions.backendType = wgpu::BackendType::D3D12;
        adapterOptions.nextInChain = &luidOptions;

        const auto& nativeAdapters = instance.EnumerateAdapters(&adapterOptions);
        if (nativeAdapters.empty()) {
            // Initialize of the backend may fail.
            continue;
        }
        ASSERT_EQ(nativeAdapters.size(), 1u);

        wgpu::Adapter adapter = wgpu::Adapter(nativeAdapters[0].Get());
        wgpu::AdapterInfo info;
        adapter.GetInfo(&info);
        EXPECT_EQ(info.backendType, wgpu::BackendType::D3D12);

        // Test that enumeration again yields the same adapter device.
        const auto& nativeAdaptersAgain = instance.EnumerateAdapters(&adapterOptions);
        ASSERT_EQ(nativeAdaptersAgain.size(), 1u);

        wgpu::Adapter adaptersAgain = wgpu::Adapter(nativeAdaptersAgain[0].Get());
        wgpu::AdapterInfo infoAgain;
        adaptersAgain.GetInfo(&infoAgain);

        EXPECT_EQ(info.vendor, infoAgain.vendor);
        EXPECT_EQ(info.architecture, infoAgain.architecture);
        EXPECT_EQ(info.device, infoAgain.device);
        EXPECT_EQ(info.description, infoAgain.description);
        EXPECT_EQ(info.backendType, infoAgain.backendType);
        EXPECT_EQ(info.adapterType, infoAgain.adapterType);
        EXPECT_EQ(info.vendorID, infoAgain.vendorID);
        EXPECT_EQ(info.deviceID, infoAgain.deviceID);
    }
}
#endif  // defined(DAWN_ENABLE_BACKEND_D3D12)

// Test enumerating only Metal physical devices
TEST_F(AdapterEnumerationTests, OnlyMetal) {
    native::Instance instance;

    wgpu::RequestAdapterOptions adapterOptions = {};
    adapterOptions.backendType = wgpu::BackendType::Metal;

    const auto& adapters = instance.EnumerateAdapters(&adapterOptions);
    for (const auto& nativeAdapter : adapters) {
        wgpu::Adapter adapter = wgpu::Adapter(nativeAdapter.Get());
        wgpu::AdapterInfo info;
        adapter.GetInfo(&info);

        EXPECT_EQ(info.backendType, wgpu::BackendType::Metal);
    }
}

// Test enumerating the Metal backend, then the Vulkan backend
// does not duplicate physical devices.
TEST_F(AdapterEnumerationTests, OneBackendThenTheOther) {
    wgpu::RequestAdapterOptions adapterOptions = {};
    adapterOptions.backendType = wgpu::BackendType::Metal;

    native::Instance instance;

    // Enumerate metal adapters. We should only see metal adapters.
    uint32_t metalAdapterCount = 0;
    {
        const auto& adapters = instance.EnumerateAdapters(&adapterOptions);
        metalAdapterCount = adapters.size();
        for (const auto& nativeAdapter : adapters) {
            wgpu::Adapter adapter = wgpu::Adapter(nativeAdapter.Get());
            wgpu::AdapterInfo info;
            adapter.GetInfo(&info);

            ASSERT_EQ(info.backendType, wgpu::BackendType::Metal);
        }
    }
    // Enumerate vulkan adapters. We should only see vulkan adapters.
    {
        adapterOptions.backendType = wgpu::BackendType::Vulkan;

        const auto& adapters = instance.EnumerateAdapters(&adapterOptions);
        for (const auto& nativeAdapter : adapters) {
            wgpu::Adapter adapter = wgpu::Adapter(nativeAdapter.Get());
            wgpu::AdapterInfo info;
            adapter.GetInfo(&info);

            ASSERT_EQ(info.backendType, wgpu::BackendType::Vulkan);
        }
    }

    // Enumerate metal adapters. We should see the same number of metal adapters.
    {
        adapterOptions.backendType = wgpu::BackendType::Metal;

        const auto& adapters = instance.EnumerateAdapters(&adapterOptions);
        uint32_t metalAdapterCount2 = adapters.size();
        for (const auto& nativeAdapter : adapters) {
            wgpu::Adapter adapter = wgpu::Adapter(nativeAdapter.Get());
            wgpu::AdapterInfo info;
            adapter.GetInfo(&info);

            ASSERT_EQ(info.backendType, wgpu::BackendType::Metal);
        }
        EXPECT_EQ(metalAdapterCount, metalAdapterCount2);
    }
}

#if defined(DAWN_ENABLE_BACKEND_VULKAN)
// Test enumerating a Vulkan physical devices matching specific device/driver UUIDs
TEST_F(AdapterEnumerationTests, MatchingVulkanUUIDs) {
    native::Instance instance;

    wgpu::RequestAdapterOptions testAdapterOptions;
    testAdapterOptions.backendType = wgpu::BackendType::Vulkan;
    const auto& testAdapters = instance.EnumerateAdapters(&testAdapterOptions);

    for (const auto& testAdapter : testAdapters) {
        native::vulkan::RequestAdapterOptionsVulkanUUIDs uuidOptions;

        wgpu::RequestAdapterOptions adapterOptions = {};
        adapterOptions.backendType = wgpu::BackendType::Vulkan;
        adapterOptions.nextInChain = &uuidOptions;

        // Check requesting the UUIDs for a specific Vulkan physical device.
        {
            // Fill UUID options with UUIDs from the current adapter.
            {
                wgpu::AdapterInfo info;
                native::vulkan::AdapterPropertiesVulkanUUIDs uuidProperties;
                info.nextInChain = &uuidProperties;
                EXPECT_EQ(wgpu::Adapter(testAdapter.Get()).GetInfo(&info), wgpu::Status::Success);

                ByteSpanFromRef(uuidOptions.driverUUID)
                    .CopyFrom(ByteSpanFromRef(uuidProperties.driverUUID));
                ByteSpanFromRef(uuidOptions.deviceUUID)
                    .CopyFrom(ByteSpanFromRef(uuidProperties.deviceUUID));
            }

            // A single adapter should be returned that should be a device with the exact same
            // UUIDs.
            std::vector<native::Adapter> adapters = instance.EnumerateAdapters(&adapterOptions);
            ASSERT_EQ(adapters.size(), 1u);

            // UUID of the returned adapter should be the same as requested.
            {
                wgpu::AdapterInfo info;
                native::vulkan::AdapterPropertiesVulkanUUIDs uuidProperties;
                info.nextInChain = &uuidProperties;
                EXPECT_EQ(wgpu::Adapter(adapters[0].Get()).GetInfo(&info), wgpu::Status::Success);

                EXPECT_TRUE(std::ranges::equal(uuidOptions.driverUUID, uuidProperties.driverUUID));
                EXPECT_TRUE(std::ranges::equal(uuidOptions.deviceUUID, uuidProperties.deviceUUID));
            }
        }
    }

    // Check requesting a non-existent UUID (choose a "random" non-existent set of UUIDs by hashing
    // some value).
    {
        uint32_t seed = 0x12345678;
        Sha3_256::Output randomData = Sha3_256::Hash(ByteSpanFromRef(seed));
        static_assert(sizeof(randomData) == 2 * VK_UUID_SIZE);

        native::vulkan::RequestAdapterOptionsVulkanUUIDs uuidOptions;
        ByteSpanFromRef(uuidOptions.driverUUID)
            .CopyFrom(ByteSpanFromRef(randomData).first(VK_UUID_SIZE));
        ByteSpanFromRef(uuidOptions.deviceUUID)
            .CopyFrom(ByteSpanFromRef(randomData).subspan(VK_UUID_SIZE));

        wgpu::RequestAdapterOptions adapterOptions = {};
        adapterOptions.backendType = wgpu::BackendType::Vulkan;
        adapterOptions.nextInChain = &uuidOptions;

        std::vector<native::Adapter> adapters = instance.EnumerateAdapters(&adapterOptions);
        ASSERT_TRUE(adapters.empty());
    }
}
#endif  // defined(DAWN_ENABLE_BACKEND_VULKAN)

#if defined(DAWN_ENABLE_BACKEND_WEBGPU)
using ::testing::Contains;
using ::testing::HasSubstr;
using ::testing::StrEq;

// Test enumerating the WebGPU backend with the RequestAdapterWebGPUBackendOptions.
TEST_F(AdapterEnumerationTests, WebGPUBackend) {
    native::Instance instance;

    wgpu::RequestAdapterOptions adapterOptions = {};

    wgpu::RequestAdapterWebGPUBackendOptions webgpuBackendOptions = {};
    adapterOptions.nextInChain = &webgpuBackendOptions;

    // Test selecting without specifying the implementation backend type.
    {
        adapterOptions.backendType = wgpu::BackendType::Undefined;
        const auto& adapters = instance.EnumerateAdapters(&adapterOptions);
        EXPECT_TRUE(adapters.size() > 0);
        for (const auto& nativeAdapter : adapters) {
            wgpu::Adapter adapter = wgpu::Adapter(nativeAdapter.Get());
            wgpu::AdapterInfo info;
            adapter.GetInfo(&info);

            EXPECT_EQ(info.backendType, wgpu::BackendType::WebGPU);
        }
    }

    // Test selecting a specific implementation backend type.
    {
        adapterOptions.backendType = wgpu::BackendType::Vulkan;
        const auto& adapters = instance.EnumerateAdapters(&adapterOptions);
        for (const auto& nativeAdapter : adapters) {
            wgpu::Adapter adapter = wgpu::Adapter(nativeAdapter.Get());
            wgpu::AdapterInfo info;
            adapter.GetInfo(&info);

            EXPECT_EQ(info.backendType, wgpu::BackendType::WebGPU);
            EXPECT_THAT(std::string_view(info.device), HasSubstr("Vulkan"));
        }
    }

    // Test selecting a force fallback adapter.
    {
        adapterOptions.backendType = wgpu::BackendType::Undefined;
        adapterOptions.forceFallbackAdapter = true;
        const auto& adapters = instance.EnumerateAdapters(&adapterOptions);
        for (const auto& nativeAdapter : adapters) {
            wgpu::Adapter adapter = wgpu::Adapter(nativeAdapter.Get());
            wgpu::AdapterInfo info;
            adapter.GetInfo(&info);

            EXPECT_EQ(info.backendType, wgpu::BackendType::WebGPU);
            EXPECT_THAT(std::string_view(info.device), HasSubstr("SwiftShader"));
        }
    }

    // Test selecting WebGPUBackend on WebGPUBackend gives nothing.
    {
        adapterOptions.backendType = wgpu::BackendType::WebGPU;
        const auto& adapters = instance.EnumerateAdapters(&adapterOptions);
        EXPECT_TRUE(adapters.empty());
    }

    // Test selecting WebGPUBackend without RequestAdapterWebGPUBackendOptions gives nothing.
    {
        adapterOptions.backendType = wgpu::BackendType::WebGPU;
        adapterOptions.nextInChain = nullptr;
        const auto& adapters = instance.EnumerateAdapters(&adapterOptions);
        EXPECT_TRUE(adapters.empty());
    }
}

// The WebGPU backend must forward the inner adapter's host-mapped pointer alignment.
TEST_F(AdapterEnumerationTests, WebGPUBackendHostMappedPointerLimits) {
    // Allow the Null adapter to expose HostMappedPointer.
    native::Instance instance;
    constexpr const char* enabledToggles[] = {"allow_unsafe_apis"};
    wgpu::DawnTogglesDescriptor toggles;
    toggles.enabledToggleCount = 1;
    toggles.enabledToggles = enabledToggles;
    wgpu::RequestAdapterOptions options;
    options.nextInChain = &toggles;
    options.backendType = wgpu::BackendType::Null;
    auto innerAdapters = instance.EnumerateAdapters(&options);
    if (innerAdapters.empty()) {
        GTEST_SKIP() << "Null backend is unavailable";
    }
    ASSERT_EQ(innerAdapters.size(), 1u);

    // Query the Null adapter's alignment as the reference value.
    wgpu::Adapter innerAdapter(innerAdapters[0].Get());
    wgpu::DawnHostMappedPointerLimits innerHost;
    wgpu::Limits innerLimits;
    innerLimits.nextInChain = &innerHost;
    ASSERT_EQ(innerAdapter.GetLimits(&innerLimits), wgpu::Status::Success);
    ASSERT_EQ(innerHost.hostMappedPointerAlignment, 4096u);

    // The WebGPU adapter must report the same alignment.
    wgpu::RequestAdapterWebGPUBackendOptions webgpuOptions;
    webgpuOptions.nextInChain = &toggles;
    options.nextInChain = &webgpuOptions;
    auto adapters = instance.EnumerateAdapters(&options);
    ASSERT_EQ(adapters.size(), 1u);
    wgpu::Adapter adapter(adapters[0].Get());
    ASSERT_TRUE(adapter.HasFeature(wgpu::FeatureName::HostMappedPointer));
    wgpu::DawnHostMappedPointerLimits host;
    wgpu::Limits limits;
    limits.nextInChain = &host;
    ASSERT_EQ(adapter.GetLimits(&limits), wgpu::Status::Success);
    EXPECT_EQ(host.hostMappedPointerAlignment, innerHost.hostMappedPointerAlignment);
}

// Test enumerating the WebGPU backend with the RequestAdapterWebGPUBackendOptions and
// DawnTogglesDescriptor. Also check the toggle state.
// As for now we only keep DawnTogglesDescriptor and drop all other chained extensions when passing
// the adapter options to the inner layer. Testing to make sure DawnTogglesDescriptor is correctly
// kept without other extensions.
TEST_F(AdapterEnumerationTests, WebGPUBackendToggles) {
    native::Instance instance;

    constexpr const char* kAllowUnsafeAPIToggle = "allow_unsafe_apis";
    constexpr const char* toggles[] = {kAllowUnsafeAPIToggle};
    wgpu::DawnTogglesDescriptor togglesDesc = {};
    togglesDesc.enabledToggleCount = 1;
    togglesDesc.enabledToggles = toggles;

    wgpu::RequestAdapterWebGPUBackendOptions webgpuBackendOptions = {};
    wgpu::RequestAdapterOptions adapterOptions = {};

    auto Validate = [&](const wgpu::RequestAdapterOptions* options) {
        const auto& adapters = instance.EnumerateAdapters(options);
        for (const auto& nativeAdapter : adapters) {
            wgpu::Adapter adapter = wgpu::Adapter(nativeAdapter.Get());
            wgpu::AdapterInfo info;
            adapter.GetInfo(&info);

            EXPECT_EQ(info.backendType, wgpu::BackendType::WebGPU);

            // Validate toggles state.
            auto togglesUsed = native::GetTogglesUsed(adapter);
            EXPECT_THAT(togglesUsed, Contains(StrEq(kAllowUnsafeAPIToggle)));
        }
    };

    // Test adapterOptions -> RequestAdapterWebGPUBackendOptions -> DawnTogglesDescriptor
    // RequestAdapterWebGPUBackendOptions should be removed.
    {
        adapterOptions.nextInChain = &webgpuBackendOptions;
        webgpuBackendOptions.nextInChain = &togglesDesc;
        togglesDesc.nextInChain = nullptr;
        Validate(&adapterOptions);
    }

    // Test adapterOptions -> DawnTogglesDescriptor -> RequestAdapterWebGPUBackendOptions
    // RequestAdapterWebGPUBackendOptions should be removed and DawnTogglesDescriptor.nextInChain
    // should be set to nullptr internally.
    {
        adapterOptions.nextInChain = &togglesDesc;
        togglesDesc.nextInChain = &webgpuBackendOptions;
        webgpuBackendOptions.nextInChain = nullptr;
        Validate(&adapterOptions);
    }
}
#endif  // defined(DAWN_ENABLE_BACKEND_WEBGPU)

}  // anonymous namespace
}  // namespace dawn
