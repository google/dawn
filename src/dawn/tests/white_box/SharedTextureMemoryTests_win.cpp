// Copyright 2023 The Dawn & Tint Authors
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

#include <d3d11.h>
#include <d3d11_4.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <webgpu/webgpu_cpp.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "dawn/native/D3D11Backend.h"
#include "dawn/native/D3DBackend.h"
#include "dawn/native/DawnNative.h"
#include "src/dawn/common/SystemHandle.h"
#include "src/dawn/tests/white_box/SharedTextureMemoryTests.h"
#include "src/dawn/utils/ComboRenderPipelineDescriptor.h"
#include "src/dawn/utils/WGPUHelpers.h"
#include "src/utils/compiler.h"
#include "src/utils/span.h"

namespace dawn {
namespace {
using Microsoft::WRL::ComPtr;
using ::testing::HasSubstr;

enum class Mode {
    DXGISharedHandle,
    D3D11Texture2D,
};

struct BeginState : public SharedTextureMemoryTestBackend::BackendBeginState {
    wgpu::SharedTextureMemoryD3D11BeginState beginState{};
};

class Backend : public SharedTextureMemoryTestBackend {
  public:
    template <Mode kMode>
    static Backend* GetInstance() {
        static Backend b(kMode, /*useKeyedMutex=*/false, /*requiresEndAccessFence=*/true);
        return &b;
    }

    template <Mode kMode>
    static Backend* GetKeyedMutexInstance() {
        static Backend b(kMode, /*useKeyedMutex=*/true, /*requiresEndAccessFence=*/true);
        return &b;
    }

    template <Mode kMode>
    static Backend* GetInstanceWithoutEndAccessFence() {
        static Backend b(kMode, /*useKeyedMutex=*/false,
                         /*requiresEndAccessFence=*/false);
        return &b;
    }

    std::string Name() const override {
        std::ostringstream ss;
        switch (mMode) {
            case Mode::D3D11Texture2D: {
                ss << "D3D11Texture2D";
            } break;
            case Mode::DXGISharedHandle: {
                ss << "DXGISharedHandle";
            } break;
        }
        if (mUseKeyedMutex) {
            ss << " KeyedMutex";
        }

        if (!mRequiresEndAccessFence) {
            ss << " NoEndAccessFence";
        }

        return ss.str();
    }

    bool UseSameDevice() const override {
        return mMode == Mode::D3D11Texture2D || !mRequiresEndAccessFence;
    }
    bool SupportsConcurrentRead() const override { return true; }

    void SetUp(const wgpu::Device& device) override {
        // Without fence support, we can only use keyed mutex.
        DAWN_TEST_UNSUPPORTED_IF(!mUseKeyedMutex && !HasFenceSupport(device));
    }

    std::vector<wgpu::FeatureName> RequiredFeatures(const wgpu::Adapter& adapter) const override {
        std::vector<wgpu::FeatureName> features;

        if (adapter.HasFeature(wgpu::FeatureName::SharedFenceDXGISharedHandle)) {
            features.push_back(wgpu::FeatureName::SharedFenceDXGISharedHandle);
        }

        switch (mMode) {
            case Mode::D3D11Texture2D: {
                features.push_back(wgpu::FeatureName::SharedTextureMemoryD3D11Texture2D);
                break;
            }
            case Mode::DXGISharedHandle: {
                features.push_back(wgpu::FeatureName::SharedTextureMemoryDXGISharedHandle);
                break;
            }
        }

        features.push_back(wgpu::FeatureName::DawnMultiPlanarFormats);

        return features;
    }

    bool HasFenceSupport(const wgpu::Device& device) const {
        auto toggles = dawn::native::GetTogglesUsed(device.Get());
        return std::ranges::find(toggles, std::string_view("d3d11_disable_fence")) == toggles.end();
    }

    bool UseKeyedMutex() const { return mUseKeyedMutex; }
    bool UseSharedHandle() const { return mMode == Mode::DXGISharedHandle; }

    ComPtr<ID3D11Device> MakeD3D11Device(const wgpu::Device& device) {
        switch (mMode) {
            case Mode::D3D11Texture2D: {
                return native::d3d11::GetD3D11Device(device.Get());
            }
            case Mode::DXGISharedHandle: {
                ComPtr<IDXGIAdapter> dxgiAdapter =
                    native::d3d::GetDXGIAdapter(device.GetAdapter().Get());

                ComPtr<ID3D11Device> d3d11Device;
                D3D_FEATURE_LEVEL d3dFeatureLevel;
                ComPtr<ID3D11DeviceContext> d3d11DeviceContext;
                HRESULT hr = ::D3D11CreateDevice(
                    dxgiAdapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0,
                    D3D11_SDK_VERSION, &d3d11Device, &d3dFeatureLevel, &d3d11DeviceContext);
                DAWN_ASSERT(hr == S_OK);

                return d3d11Device;
            }
        }
    }

    std::string LabelName(DXGI_FORMAT format, size_t size) const {
        std::stringstream ss;
        ss << "format 0x" << std::hex << format << " size " << size << "x" << size;
        return ss.str();
    }

    // Create one basic shared texture memory. It should support most operations.
    wgpu::SharedTextureMemory CreateSharedTextureMemory(const wgpu::Device& device,
                                                        int layerCount) override {
        return CreateSharedTextureMemory(device, layerCount, mUseKeyedMutex);
    }

    wgpu::SharedTextureMemory CreateSharedTextureMemory(const wgpu::Device& device,
                                                        int layerCount,
                                                        bool useKeyedMutex) {
        ComPtr<ID3D11Device> d3d11Device = MakeD3D11Device(device);

        // Create a DX11 texture with data then wrap it in a shared handle.
        D3D11_TEXTURE2D_DESC d3dDescriptor;
        d3dDescriptor.Width = 16;
        d3dDescriptor.Height = 16;
        d3dDescriptor.MipLevels = 1;
        d3dDescriptor.ArraySize = layerCount;
        d3dDescriptor.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d3dDescriptor.SampleDesc.Count = 1;
        d3dDescriptor.SampleDesc.Quality = 0;
        d3dDescriptor.Usage = D3D11_USAGE_DEFAULT;
        d3dDescriptor.BindFlags =
            D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_RENDER_TARGET;
        d3dDescriptor.CPUAccessFlags = 0;
        d3dDescriptor.MiscFlags =
            D3D11_RESOURCE_MISC_SHARED_NTHANDLE |
            (useKeyedMutex ? D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX : D3D11_RESOURCE_MISC_SHARED);

        ComPtr<ID3D11Texture2D> d3d11Texture;
        HRESULT hr = d3d11Device->CreateTexture2D(&d3dDescriptor, nullptr, &d3d11Texture);
        DAWN_ASSERT(hr == S_OK);

        return ImportD3D11Texture(device, std::move(d3d11Texture));
    }

    // Creates a 16x16 Y410 texture on the D3D11 device used for `device`'s shared texture memory,
    // or returns nullptr if that D3D11 device can't create one with `bindFlags`.
    ComPtr<ID3D11Texture2D> CreateY410Texture(const wgpu::Device& device, UINT bindFlags) {
        return CreatePackedYuvTexture(device, DXGI_FORMAT_Y410, bindFlags);
    }

    // Same as CreateY410Texture, but for a Y210 texture, which is half as many texels wide as
    // `width` pixels. It is filled with non-zero data if `fillNonZero` is true.
    ComPtr<ID3D11Texture2D> CreateY210Texture(const wgpu::Device& device,
                                              UINT bindFlags,
                                              UINT width = 16,
                                              bool fillNonZero = false) {
        return CreatePackedYuvTexture(device, DXGI_FORMAT_Y210, bindFlags, width, fillNonZero);
    }

    ComPtr<ID3D11Texture2D> CreatePackedYuvTexture(const wgpu::Device& device,
                                                   DXGI_FORMAT format,
                                                   UINT bindFlags,
                                                   UINT width = 16,
                                                   bool fillNonZero = false) {
        ComPtr<ID3D11Device> d3d11Device = MakeD3D11Device(device);

        D3D11_TEXTURE2D_DESC d3dDescriptor;
        d3dDescriptor.Width = width;
        d3dDescriptor.Height = 16;
        d3dDescriptor.MipLevels = 1;
        d3dDescriptor.ArraySize = 1;
        d3dDescriptor.Format = format;
        d3dDescriptor.SampleDesc.Count = 1;
        d3dDescriptor.SampleDesc.Quality = 0;
        d3dDescriptor.Usage = D3D11_USAGE_DEFAULT;
        d3dDescriptor.BindFlags = bindFlags;
        d3dDescriptor.CPUAccessFlags = 0;
        d3dDescriptor.MiscFlags =
            D3D11_RESOURCE_MISC_SHARED_NTHANDLE |
            (mUseKeyedMutex ? D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX : D3D11_RESOURCE_MISC_SHARED);

        // Both Y410 and Y210 take 4 bytes per pixel.
        std::vector<uint8_t> initialData;
        D3D11_SUBRESOURCE_DATA subresourceData = {};
        if (fillNonZero) {
            initialData.assign(size_t{width} * 4 * d3dDescriptor.Height, 0xFF);
            subresourceData.pSysMem = initialData.data();
            subresourceData.SysMemPitch = width * 4;
        }

        ComPtr<ID3D11Texture2D> d3d11Texture;
        if (FAILED(d3d11Device->CreateTexture2D(
                &d3dDescriptor, fillNonZero ? &subresourceData : nullptr, &d3d11Texture))) {
            return nullptr;
        }
        return d3d11Texture;
    }

    wgpu::SharedTextureMemory ImportD3D11Texture(const wgpu::Device& device,
                                                 ComPtr<ID3D11Texture2D> d3d11Texture) {
        switch (mMode) {
            case Mode::D3D11Texture2D: {
                native::d3d11::SharedTextureMemoryD3D11Texture2DDescriptor texture2DDesc;
                texture2DDesc.texture = std::move(d3d11Texture);

                wgpu::SharedTextureMemoryDescriptor desc;
                desc.nextInChain = &texture2DDesc;

                return device.ImportSharedTextureMemory(&desc);
            }
            case Mode::DXGISharedHandle: {
                ComPtr<IDXGIResource1> dxgiResource;
                HRESULT hr = d3d11Texture.As(&dxgiResource);
                DAWN_ASSERT(hr == S_OK);

                SystemHandle sharedHandle;
                hr = dxgiResource->CreateSharedHandle(
                    nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, nullptr,
                    sharedHandle.GetMut());
                DAWN_ASSERT(hr == S_OK);

                wgpu::SharedTextureMemoryDXGISharedHandleDescriptor sharedHandleDesc;
                sharedHandleDesc.handle = sharedHandle.Get();

                D3D11_TEXTURE2D_DESC d3dDescriptor;
                d3d11Texture->GetDesc(&d3dDescriptor);
                std::string label = LabelName(d3dDescriptor.Format, d3dDescriptor.Width);
                wgpu::SharedTextureMemoryDescriptor desc;
                desc.nextInChain = &sharedHandleDesc;
                desc.label = label.c_str();

                auto memory = device.ImportSharedTextureMemory(&desc);

                return memory;
            }
        }
    }

    std::vector<std::vector<wgpu::SharedTextureMemory>> CreatePerDeviceSharedTextureMemories(
        const std::vector<wgpu::Device>& devices,
        int layerCount) override {
        std::vector<std::vector<wgpu::SharedTextureMemory>> memories;

        ComPtr<ID3D11Device> d3d11Device = MakeD3D11Device(devices[0]);

        bool supportsNV12Sharing = false;
        D3D11_FEATURE_DATA_D3D11_OPTIONS5 featureOptions5{};
        if (d3d11Device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS5, &featureOptions5,
                                             sizeof(featureOptions5)) == S_OK) {
            if (featureOptions5.SharedResourceTier >= D3D11_SHARED_RESOURCE_TIER_2) {
                UINT formatSupport;
                if (d3d11Device->CheckFormatSupport(DXGI_FORMAT_NV12, &formatSupport) == S_OK &&
                    (formatSupport & D3D11_FORMAT_SUPPORT_TEXTURE2D) != 0) {
                    supportsNV12Sharing = true;
                }
            }
        }

        struct D3DFormat {
            DXGI_FORMAT format;
            wgpu::FeatureName requiredFeature = wgpu::FeatureName(0u);
        };
        std::vector<D3DFormat> formats = {{
            {DXGI_FORMAT_R16G16B16A16_FLOAT},
            {DXGI_FORMAT_R16G16_FLOAT},
            {DXGI_FORMAT_R16_FLOAT},
            {DXGI_FORMAT_R8G8B8A8_UNORM},
            {DXGI_FORMAT_B8G8R8A8_UNORM},
            {DXGI_FORMAT_R10G10B10A2_UNORM},
            {DXGI_FORMAT_R16G16_UNORM, wgpu::FeatureName::Unorm16TextureFormats},
            {DXGI_FORMAT_R16_UNORM, wgpu::FeatureName::Unorm16TextureFormats},
            {DXGI_FORMAT_R8G8_UNORM},
            {DXGI_FORMAT_R8_UNORM},
        }};

        if (supportsNV12Sharing) {
            formats.push_back({DXGI_FORMAT_NV12});
        }

        for (auto f : formats) {
            for (uint32_t size : {4, 64}) {
                // Create a DX11 texture with data then wrap it in a shared handle.
                D3D11_TEXTURE2D_DESC d3dDescriptor;
                d3dDescriptor.Width = size;
                d3dDescriptor.Height = size;
                d3dDescriptor.MipLevels = 1;
                d3dDescriptor.ArraySize = layerCount;
                d3dDescriptor.Format = f.format;
                d3dDescriptor.SampleDesc.Count = 1;
                d3dDescriptor.SampleDesc.Quality = 0;
                d3dDescriptor.Usage = D3D11_USAGE_DEFAULT;
                d3dDescriptor.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS |
                                          D3D11_BIND_RENDER_TARGET;
                d3dDescriptor.CPUAccessFlags = 0;
                d3dDescriptor.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE |
                                          (mUseKeyedMutex ? D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX
                                                          : D3D11_RESOURCE_MISC_SHARED);

                ComPtr<ID3D11Texture2D> d3d11Texture;
                HRESULT hr = d3d11Device->CreateTexture2D(&d3dDescriptor, nullptr, &d3d11Texture);

                std::vector<wgpu::SharedTextureMemory> perDeviceMemories;
                switch (mMode) {
                    case Mode::D3D11Texture2D: {
                        native::d3d11::SharedTextureMemoryD3D11Texture2DDescriptor texture2DDesc;
                        texture2DDesc.texture = d3d11Texture;

                        wgpu::SharedTextureMemoryDescriptor desc;
                        desc.nextInChain = &texture2DDesc;

                        for (auto& device : devices) {
                            if (f.requiredFeature != wgpu::FeatureName(0u) &&
                                !device.HasFeature(f.requiredFeature)) {
                                continue;
                            }

                            perDeviceMemories.push_back(device.ImportSharedTextureMemory(&desc));
                        }
                        break;
                    }
                    case Mode::DXGISharedHandle: {
                        ComPtr<IDXGIResource1> dxgiResource;
                        hr = d3d11Texture.As(&dxgiResource);
                        DAWN_ASSERT(hr == S_OK);

                        SystemHandle sharedHandle;
                        hr = dxgiResource->CreateSharedHandle(
                            nullptr, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                            nullptr, sharedHandle.GetMut());
                        DAWN_ASSERT(hr == S_OK);

                        wgpu::SharedTextureMemoryDXGISharedHandleDescriptor sharedHandleDesc;
                        sharedHandleDesc.handle = sharedHandle.Get();
                        sharedHandleDesc.useKeyedMutex = mUseKeyedMutex;

                        std::string label = LabelName(f.format, size);

                        wgpu::SharedTextureMemoryDescriptor desc;
                        desc.nextInChain = &sharedHandleDesc;
                        desc.label = label.c_str();

                        for (auto& device : devices) {
                            if (f.requiredFeature != wgpu::FeatureName(0u) &&
                                !device.HasFeature(f.requiredFeature)) {
                                continue;
                            }

                            perDeviceMemories.push_back(device.ImportSharedTextureMemory(&desc));
                        }

                        break;
                    }
                }
                if (!perDeviceMemories.empty()) {
                    memories.push_back(std::move(perDeviceMemories));
                }
            }
        }
        return memories;
    }

    std::unique_ptr<BackendBeginState> ChainInitialBeginState(
        wgpu::SharedTextureMemoryBeginAccessDescriptor* beginDesc) override {
        auto state = std::make_unique<BeginState>();
        state->beginState.requiresEndAccessFence = mRequiresEndAccessFence;
        beginDesc->nextInChain = &state->beginState;
        return state;
    }

    std::unique_ptr<BackendBeginState> ChainBeginState(
        wgpu::SharedTextureMemoryBeginAccessDescriptor* beginDesc,
        const wgpu::SharedTextureMemoryEndAccessState& endState) override {
        return ChainInitialBeginState(beginDesc);
    }

  private:
    Backend(Mode mode, bool useKeyedMutex, bool requiresEndAccessFence)
        : mMode(mode),
          mUseKeyedMutex(useKeyedMutex),
          mRequiresEndAccessFence(requiresEndAccessFence) {}

    const Mode mMode;
    const bool mUseKeyedMutex;
    const bool mRequiresEndAccessFence;
};

// Test that it is an error to import a shared fence without enabling the feature.
TEST_P(SharedTextureMemoryNoFeatureTests, SharedFenceImportWithoutFeature) {
    DAWN_TEST_UNSUPPORTED_IF(IsD3D12());

    auto backend = static_cast<Backend*>(GetParam().mBackend);
    DAWN_TEST_UNSUPPORTED_IF(!backend->HasFenceSupport(device));

    ComPtr<ID3D11Device> d3d11Device = backend->MakeD3D11Device(device);

    ComPtr<ID3D11Device5> d3d11Device5;
    HRESULT hr = d3d11Device.As(&d3d11Device5);

    ComPtr<ID3D11Fence> d3d11Fence;
    hr = d3d11Device5->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&d3d11Fence));
    ASSERT_EQ(hr, S_OK);

    SystemHandle fenceSharedHandle;
    hr = d3d11Fence->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, fenceSharedHandle.GetMut());
    ASSERT_EQ(hr, S_OK);

    wgpu::SharedFenceDXGISharedHandleDescriptor sharedHandleDesc;
    sharedHandleDesc.handle = fenceSharedHandle.Get();

    wgpu::SharedFenceDescriptor fenceDesc;
    fenceDesc.nextInChain = &sharedHandleDesc;

    ASSERT_DEVICE_ERROR_MSG(wgpu::SharedFence fence = device.ImportSharedFence(&fenceDesc),
                            HasSubstr("is not enabled"));
}

// Test that a shared handle can be imported, and then exported.
TEST_P(SharedTextureMemoryTests, SharedFenceSuccessfulImportExport) {
    DAWN_TEST_UNSUPPORTED_IF(IsD3D12());

    auto backend = static_cast<Backend*>(GetParam().mBackend);
    DAWN_TEST_UNSUPPORTED_IF(!backend->HasFenceSupport(device));

    ComPtr<ID3D11Device> d3d11Device = backend->MakeD3D11Device(device);

    ComPtr<ID3D11Device5> d3d11Device5;
    HRESULT hr = d3d11Device.As(&d3d11Device5);

    ComPtr<ID3D11Fence> d3d11Fence;
    hr = d3d11Device5->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&d3d11Fence));
    ASSERT_EQ(hr, S_OK);

    SystemHandle fenceSharedHandle;
    hr = d3d11Fence->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, fenceSharedHandle.GetMut());
    ASSERT_EQ(hr, S_OK);

    wgpu::SharedFenceDXGISharedHandleDescriptor sharedHandleDesc;
    sharedHandleDesc.handle = fenceSharedHandle.Get();

    wgpu::SharedFenceDescriptor fenceDesc;
    fenceDesc.nextInChain = &sharedHandleDesc;

    wgpu::SharedFence fence = device.ImportSharedFence(&fenceDesc);

    wgpu::SharedFenceDXGISharedHandleExportInfo sharedHandleInfo;
    wgpu::SharedFenceExportInfo exportInfo;
    exportInfo.nextInChain = &sharedHandleInfo;
    fence.ExportInfo(&exportInfo);

    // The exported handle should be the same as the imported one.
    EXPECT_EQ(exportInfo.type, wgpu::SharedFenceType::DXGISharedHandle);

    // Now, test that the fence handle is indeed the same one by making a new fence
    // with it. Changes it the first fence should be reflected in the second fence.

    // Open the exported handle.
    ComPtr<ID3D11Fence> d3d11Fence2;
    hr = d3d11Device5->OpenSharedFence(sharedHandleInfo.handle, IID_PPV_ARGS(&d3d11Fence2));
    ASSERT_EQ(hr, S_OK);

    // Check the fences point to the same object.
    uint64_t fenceValue = d3d11Fence->GetCompletedValue();
    EXPECT_EQ(fenceValue, d3d11Fence2->GetCompletedValue());

    ComPtr<ID3D11DeviceContext> d3d11DeviceContext;
    d3d11Device->GetImmediateContext(&d3d11DeviceContext);

    ComPtr<ID3D11DeviceContext4> d3d11DeviceContext4;
    hr = d3d11DeviceContext.As(&d3d11DeviceContext4);
    ASSERT_EQ(hr, S_OK);

    hr = d3d11DeviceContext4->Signal(d3d11Fence.Get(), fenceValue + 1);
    ASSERT_EQ(hr, S_OK);

    SystemHandle ev = SystemHandle::Acquire(::CreateEvent(nullptr,  // default security attributes
                                                          TRUE,     // manual-reset event
                                                          FALSE,    // initial state is nonsignaled
                                                          TEXT("FenceComplete")  // object name
                                                          ));
    ASSERT_TRUE(ev.IsValid());

    // Wait for the fence.
    d3d11Fence->SetEventOnCompletion(fenceValue + 1, ev.Get());
    ::WaitForSingleObject(ev.Get(), INFINITE);

    // Both fences should see the completed value.
    EXPECT_EQ(fenceValue + 1, d3d11Fence->GetCompletedValue());
    EXPECT_EQ(fenceValue + 1, d3d11Fence2->GetCompletedValue());
}

// Test that it is an error to import a shared fence with a null DXGISharedHandle
TEST_P(SharedTextureMemoryTests, SharedFenceImportDXGISharedHandleMissing) {
    auto backend = static_cast<Backend*>(GetParam().mBackend);
    DAWN_TEST_UNSUPPORTED_IF(!backend->HasFenceSupport(device));

    wgpu::SharedFenceDXGISharedHandleDescriptor sharedHandleDesc;
    sharedHandleDesc.handle = nullptr;

    wgpu::SharedFenceDescriptor fenceDesc;
    fenceDesc.nextInChain = &sharedHandleDesc;

    ASSERT_DEVICE_ERROR_MSG(wgpu::SharedFence fence = device.ImportSharedFence(&fenceDesc),
                            HasSubstr("missing"));
}

// Test exporting info from a shared fence with no chained struct.
// It should be valid and the fence type is exported.
TEST_P(SharedTextureMemoryTests, SharedFenceExportInfoNoChainedStruct) {
    DAWN_TEST_UNSUPPORTED_IF(IsD3D12());

    auto backend = static_cast<Backend*>(GetParam().mBackend);
    DAWN_TEST_UNSUPPORTED_IF(!backend->HasFenceSupport(device));

    ComPtr<ID3D11Device> d3d11Device = backend->MakeD3D11Device(device);

    ComPtr<ID3D11Device5> d3d11Device5;
    HRESULT hr = d3d11Device.As(&d3d11Device5);

    ComPtr<ID3D11Fence> d3d11Fence;
    hr = d3d11Device5->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&d3d11Fence));
    ASSERT_EQ(hr, S_OK);

    SystemHandle fenceSharedHandle;
    hr = d3d11Fence->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, fenceSharedHandle.GetMut());
    ASSERT_EQ(hr, S_OK);

    wgpu::SharedFenceDXGISharedHandleDescriptor sharedHandleDesc;
    sharedHandleDesc.handle = fenceSharedHandle.Get();

    wgpu::SharedFenceDescriptor fenceDesc;
    fenceDesc.nextInChain = &sharedHandleDesc;

    wgpu::SharedFence fence = device.ImportSharedFence(&fenceDesc);

    // Test no chained struct.
    wgpu::SharedFenceExportInfo exportInfo;
    exportInfo.nextInChain = nullptr;

    fence.ExportInfo(&exportInfo);
    EXPECT_EQ(exportInfo.type, wgpu::SharedFenceType::DXGISharedHandle);
}

// Test exporting info from a shared fence with an invalid chained struct.
// It should not be valid, but the fence type should still be exported.
TEST_P(SharedTextureMemoryTests, SharedFenceExportInfoInvalidChainedStruct) {
    DAWN_TEST_UNSUPPORTED_IF(IsD3D12());

    auto backend = static_cast<Backend*>(GetParam().mBackend);
    DAWN_TEST_UNSUPPORTED_IF(!backend->HasFenceSupport(device));

    ComPtr<ID3D11Device> d3d11Device = backend->MakeD3D11Device(device);

    ComPtr<ID3D11Device5> d3d11Device5;
    HRESULT hr = d3d11Device.As(&d3d11Device5);

    ComPtr<ID3D11Fence> d3d11Fence;
    hr = d3d11Device5->CreateFence(0, D3D11_FENCE_FLAG_SHARED, IID_PPV_ARGS(&d3d11Fence));
    ASSERT_EQ(hr, S_OK);

    SystemHandle fenceSharedHandle;
    hr = d3d11Fence->CreateSharedHandle(nullptr, GENERIC_ALL, nullptr, fenceSharedHandle.GetMut());
    ASSERT_EQ(hr, S_OK);

    wgpu::SharedFenceDXGISharedHandleDescriptor sharedHandleDesc;
    sharedHandleDesc.handle = fenceSharedHandle.Get();

    wgpu::SharedFenceDescriptor fenceDesc;
    fenceDesc.nextInChain = &sharedHandleDesc;

    wgpu::SharedFence fence = device.ImportSharedFence(&fenceDesc);

    // Test an invalid chained struct.
    wgpu::ChainedStructOut otherStruct;
    wgpu::SharedFenceExportInfo exportInfo;
    exportInfo.nextInChain = &otherStruct;

    ASSERT_DEVICE_ERROR(fence.ExportInfo(&exportInfo));
}

using SharedTextureMemoryWithFenceDisabledTests = SharedTextureMemoryTests;

// Test that when fences are disabled, if a shared handle is not created with a keyed mutex, it's an
// error.
TEST_P(SharedTextureMemoryWithFenceDisabledTests, ErrorSharedHandleWithoutKeyedMutex) {
    auto backend = static_cast<Backend*>(GetParam().mBackend);
    DAWN_TEST_UNSUPPORTED_IF(backend->HasFenceSupport(device));
    DAWN_TEST_UNSUPPORTED_IF(!backend->UseSharedHandle());

    wgpu::SharedTextureMemory memory;

    ASSERT_DEVICE_ERROR(memory = backend->CreateSharedTextureMemory(device, GetParam().mLayerCount,
                                                                    /*useKeyedMutex=*/false));
}

constexpr UINT kY410BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;

// Packs 10-bit U, Y, V and 2-bit A into a Y410 word, which has the bit layout of R10G10B10A2.
constexpr uint32_t PackY410(uint32_t u, uint32_t y, uint32_t v, uint32_t a) {
    return (u & 0x3FF) | ((y & 0x3FF) << 10) | ((v & 0x3FF) << 20) | ((a & 0x3) << 30);
}

// Returns the 32-bit word at (`x`, `y`) of a single-level Y410 `texture`, read through D3D11.
uint32_t ReadY410Word(ID3D11Device* d3d11Device, ID3D11Texture2D* texture, UINT x, UINT y) {
    D3D11_TEXTURE2D_DESC stagingDesc;
    texture->GetDesc(&stagingDesc);
    stagingDesc.BindFlags = 0;
    stagingDesc.MiscFlags = 0;
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> stagingTexture;
    if (FAILED(d3d11Device->CreateTexture2D(&stagingDesc, nullptr, &stagingTexture))) {
        ADD_FAILURE() << "Failed to create the Y410 staging texture.";
        return 0;
    }

    ComPtr<ID3D11DeviceContext> context;
    d3d11Device->GetImmediateContext(&context);
    context->CopyResource(stagingTexture.Get(), texture);

    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(context->Map(stagingTexture.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        ADD_FAILURE() << "Failed to map the Y410 staging texture.";
        return 0;
    }
    // SAFETY: The mapped texture has Height rows of Width 32-bit texels each, starting RowPitch
    // bytes apart, and RowPitch is a multiple of the texel size.
    Span<const uint32_t> texels = DAWN_UNSAFE_BUFFERS(Span<const uint32_t>(
        static_cast<const uint32_t*>(mapped.pData),
        (stagingDesc.Height - 1) * mapped.RowPitch / sizeof(uint32_t) + stagingDesc.Width));
    uint32_t word = texels[y * mapped.RowPitch / sizeof(uint32_t) + x];
    context->Unmap(stagingTexture.Get(), 0);
    return word;
}

// Test that importing a Y410 texture is an error without the SharedTextureMemoryDXGIY410 feature.
TEST_P(SharedTextureMemoryTests, Y410ImportWithoutFeature) {
    DAWN_TEST_UNSUPPORTED_IF(!IsD3D11());

    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY410Texture(device, kY410BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);

    ASSERT_DEVICE_ERROR_MSG(backend->ImportD3D11Texture(device, std::move(d3d11Texture)),
                            HasSubstr("is not enabled"));
}

class SharedTextureMemoryY410Tests : public SharedTextureMemoryTests {
  protected:
    std::vector<wgpu::FeatureName> GetRequiredFeatures() override {
        std::vector<wgpu::FeatureName> features = SharedTextureMemoryTests::GetRequiredFeatures();
        if (SupportsFeatures({wgpu::FeatureName::SharedTextureMemoryDXGIY410})) {
            features.push_back(wgpu::FeatureName::SharedTextureMemoryDXGIY410);
        }
        return features;
    }

    void SetUp() override {
        SharedTextureMemoryTests::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        DAWN_TEST_UNSUPPORTED_IF(
            !device.HasFeature(wgpu::FeatureName::SharedTextureMemoryDXGIY410));
    }
};

// Test that a Y410 texture is imported as RGB10A2Unorm without the copy usages.
TEST_P(SharedTextureMemoryY410Tests, Properties) {
    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY410Texture(device, kY410BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
    wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);

    wgpu::SharedTextureMemoryProperties properties;
    memory.GetProperties(&properties);
    EXPECT_EQ(properties.format, wgpu::TextureFormat::RGB10A2Unorm);
    EXPECT_EQ(properties.usage,
              wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::RenderAttachment);
}

// Test that textures created from Y410 memory can't have the copy usages, since D3D11 can't copy
// between Y410 and R10G10B10A2_UNORM resources.
TEST_P(SharedTextureMemoryY410Tests, CopyUsagesAreInvalid) {
    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY410Texture(device, kY410BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
    wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);

    wgpu::TextureDescriptor textureDesc;
    textureDesc.format = wgpu::TextureFormat::RGB10A2Unorm;
    textureDesc.size = {16, 16};
    for (wgpu::TextureUsage copyUsage :
         {wgpu::TextureUsage::CopySrc, wgpu::TextureUsage::CopyDst}) {
        textureDesc.usage = wgpu::TextureUsage::TextureBinding | copyUsage;
        ASSERT_DEVICE_ERROR(memory.CreateTexture(&textureDesc));
    }
}

// Test that rendering to a Y410 texture writes R, G, B and A to its U, Y, V and A bits, and that
// sampling it reads them back.
TEST_P(SharedTextureMemoryY410Tests, RenderThenSample) {
    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY410Texture(device, kY410BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
    wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);
    wgpu::Texture texture = memory.CreateTexture();

    wgpu::SharedTextureMemoryBeginAccessDescriptor beginDesc = {};
    beginDesc.initialized = false;
    auto backendBeginState = backend->ChainInitialBeginState(&beginDesc);
    memory.BeginAccess(texture, &beginDesc);

    wgpu::CommandBuffer clearCommandBuffer = MakeFourColorsClearCommandBuffer(device, texture);
    auto [checkCommandBuffer, colorTarget] = MakeCheckBySamplingCommandBuffer(device, texture);
    wgpu::CommandBuffer commandBuffers[] = {clearCommandBuffer, checkCommandBuffer};
    device.GetQueue().Submit(2, commandBuffers);

    wgpu::SharedTextureMemoryEndAccessState endState = {};
    auto backendEndState = backend->ChainEndState(&endState);
    memory.EndAccess(texture, &endState);

    CheckFourColors(device, wgpu::TextureFormat::RGB10A2Unorm, colorTarget);

    // Read the Y410 words directly when the texture is on Dawn's D3D11 device and has no keyed
    // mutex. The top-left quadrant is green and the top-right one is blue, both with alpha 0.501.
    if (!backend->UseSharedHandle() && !backend->UseKeyedMutex()) {
        ComPtr<ID3D11Device> d3d11Device = backend->MakeD3D11Device(device);
        EXPECT_EQ(ReadY410Word(d3d11Device.Get(), d3d11Texture.Get(), 4, 4),
                  PackY410(0, 1023, 0, 2));
        EXPECT_EQ(ReadY410Word(d3d11Device.Get(), d3d11Texture.Get(), 12, 4),
                  PackY410(0, 0, 1023, 2));
    }
}

// Test that an uninitialized Y410 texture that can only be sampled is cleared to zero.
TEST_P(SharedTextureMemoryY410Tests, UninitializedSampleOnlyTextureIsZero) {
    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture =
        backend->CreateY410Texture(device, D3D11_BIND_SHADER_RESOURCE);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
    wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);
    wgpu::Texture texture = memory.CreateTexture();

    wgpu::SharedTextureMemoryBeginAccessDescriptor beginDesc = {};
    beginDesc.initialized = false;
    auto backendBeginState = backend->ChainInitialBeginState(&beginDesc);
    memory.BeginAccess(texture, &beginDesc);

    auto [commandBuffer, colorTarget] = MakeCheckBySamplingCommandBuffer(device, texture);
    device.GetQueue().Submit(1, &commandBuffer);

    wgpu::SharedTextureMemoryEndAccessState endState = {};
    auto backendEndState = backend->ChainEndState(&endState);
    memory.EndAccess(texture, &endState);

    std::vector<utils::RGBA8> expected(16 * 16, utils::RGBA8::kZero);
    EXPECT_TEXTURE_EQ(device, expected.data(), colorTarget, {0, 0}, {16, 16});
}

// Test that a Y410 texture can't be a resolve target, since D3D11 can't resolve into it.
TEST_P(SharedTextureMemoryY410Tests, ResolveTargetIsInvalid) {
    DAWN_TEST_UNSUPPORTED_IF(HasToggleEnabled("skip_validation"));

    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY410Texture(device, kY410BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
    wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);
    wgpu::Texture texture = memory.CreateTexture();

    wgpu::TextureDescriptor msaaDesc;
    msaaDesc.format = wgpu::TextureFormat::RGB10A2Unorm;
    msaaDesc.size = {16, 16};
    msaaDesc.sampleCount = 4;
    msaaDesc.usage = wgpu::TextureUsage::RenderAttachment;
    wgpu::Texture msaaTexture = device.CreateTexture(&msaaDesc);

    utils::ComboRenderPassDescriptor passDesc({msaaTexture.CreateView()});
    passDesc.cColorAttachments[0].resolveTarget = texture.CreateView();

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&passDesc);
    pass.End();
    ASSERT_DEVICE_ERROR_MSG(encoder.Finish(), HasSubstr("is backed by memory"));
}

constexpr UINT kY210BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;

// Returns the four 16-bit components (Y0, U, Y1, V) of the texel at (`x`, `y`) of a single-level
// Y210 `texture`, read through D3D11. A texel holds two pixels.
std::array<uint16_t, 4> ReadY210Texel(ID3D11Device* d3d11Device,
                                      ID3D11Texture2D* texture,
                                      UINT x,
                                      UINT y) {
    D3D11_TEXTURE2D_DESC stagingDesc;
    texture->GetDesc(&stagingDesc);
    stagingDesc.BindFlags = 0;
    stagingDesc.MiscFlags = 0;
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> stagingTexture;
    if (FAILED(d3d11Device->CreateTexture2D(&stagingDesc, nullptr, &stagingTexture))) {
        ADD_FAILURE() << "Failed to create the Y210 staging texture.";
        return {};
    }

    ComPtr<ID3D11DeviceContext> context;
    d3d11Device->GetImmediateContext(&context);
    context->CopyResource(stagingTexture.Get(), texture);

    D3D11_MAPPED_SUBRESOURCE mapped;
    if (FAILED(context->Map(stagingTexture.Get(), 0, D3D11_MAP_READ, 0, &mapped))) {
        ADD_FAILURE() << "Failed to map the Y210 staging texture.";
        return {};
    }
    constexpr size_t kComponentsPerTexel = 4;
    const size_t rowComponents = mapped.RowPitch / sizeof(uint16_t);
    // SAFETY: The mapped texture has Height rows, starting RowPitch bytes apart, each holding
    // Width / 2 texels of four 16-bit components, and RowPitch is a multiple of the texel size.
    Span<const uint16_t> components = DAWN_UNSAFE_BUFFERS(Span<const uint16_t>(
        static_cast<const uint16_t*>(mapped.pData),
        (stagingDesc.Height - 1) * rowComponents + stagingDesc.Width / 2 * kComponentsPerTexel));
    std::array<uint16_t, 4> texel;
    for (size_t i = 0; i < kComponentsPerTexel; ++i) {
        texel[i] = components[y * rowComponents + x * kComponentsPerTexel + i];
    }
    context->Unmap(stagingTexture.Get(), 0);
    return texel;
}

// Test that importing a Y210 texture is an error without the SharedTextureMemoryDXGIY210 feature.
TEST_P(SharedTextureMemoryTests, Y210ImportWithoutFeature) {
    DAWN_TEST_UNSUPPORTED_IF(!IsD3D11());

    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY210Texture(device, kY210BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);

    ASSERT_DEVICE_ERROR_MSG(backend->ImportD3D11Texture(device, std::move(d3d11Texture)),
                            HasSubstr("is not enabled"));
}

class SharedTextureMemoryY210Tests : public SharedTextureMemoryTests {
  protected:
    std::vector<wgpu::FeatureName> GetRequiredFeatures() override {
        std::vector<wgpu::FeatureName> features = SharedTextureMemoryTests::GetRequiredFeatures();
        for (wgpu::FeatureName feature : {wgpu::FeatureName::SharedTextureMemoryDXGIY210,
                                          wgpu::FeatureName::Unorm16TextureFormats,
                                          wgpu::FeatureName::DawnAllowUndefinedLoadStoreOp}) {
            if (SupportsFeatures({feature})) {
                features.push_back(feature);
            }
        }
        return features;
    }

    void SetUp() override {
        SharedTextureMemoryTests::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        DAWN_TEST_UNSUPPORTED_IF(
            !device.HasFeature(wgpu::FeatureName::SharedTextureMemoryDXGIY210) ||
            !device.HasFeature(wgpu::FeatureName::Unorm16TextureFormats));
    }

    // Draws a red quad over the left half of a Y210 texture and then a green quad over all of it in
    // a render pass with a depth stencil attachment, and checks the result. The second quad is
    // rejected where the first one is by the depth test, or is only drawn there by the stencil
    // test if `testStencil` is true. The depth stencil attachment is cleared and its store op is
    // undefined instead of discard if `undefinedStoreOps` is true, which is what Graphite sends.
    // That needs DawnAllowUndefinedLoadStoreOp.
    void DrawWithDepthStencilAttachment(wgpu::TextureFormat format,
                                        bool testStencil,
                                        bool undefinedStoreOps = false);

    // Draws a green quad over all of a Y210 texture in a render pass with a depth stencil
    // attachment of which the load and store ops are undefined, followed by a pass that draws a
    // blue quad into a plain texture with the same depth stencil texture and loads it. The
    // backend replaces the attachment of the first pass, so the second pass must find the depth
    // stencil texture as it was, which is zero, and not as if it had been written.
    void DrawWithUndefinedOps(wgpu::TextureFormat format);

    // Begins a render pass with a Y210 texture and a depth stencil attachment that `mutate`
    // changes, and expects that finishing the encoder fails with an error that has `message`.
    void ExpectDepthStencilAttachmentError(
        const wgpu::Texture& texture,
        wgpu::TextureFormat format,
        const std::function<void(wgpu::RenderPassDepthStencilAttachment*)>& mutate,
        const char* message);

    // Imports a Y210 texture that can only be sampled, is `d3d11Width` pixels wide and is filled
    // with non-zero data, and checks that lazily clearing it zeroes all of it.
    void ExpectUninitializedSampleOnlyTextureIsZero(UINT d3d11Width) {
        auto backend = static_cast<Backend*>(GetParam().mBackend);
        // TODO(crbug.com/537818862): Crashes on Intel UHD 770 when run with D3D11.
        DAWN_SUPPRESS_TEST_IF(IsWindows() && IsD3D11() && IsIntel() && backend->UseSharedHandle());

        ComPtr<ID3D11Texture2D> d3d11Texture =
            backend->CreateY210Texture(device, D3D11_BIND_SHADER_RESOURCE, d3d11Width,
                                       /*fillNonZero=*/true);
        DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
        wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);
        wgpu::Texture texture = memory.CreateTexture();
        ASSERT_EQ(texture.GetWidth(), d3d11Width / 2);

        wgpu::SharedTextureMemoryBeginAccessDescriptor beginDesc = {};
        beginDesc.initialized = false;
        auto backendBeginState = backend->ChainInitialBeginState(&beginDesc);
        memory.BeginAccess(texture, &beginDesc);

        auto [commandBuffer, colorTarget] = MakeCheckBySamplingCommandBuffer(device, texture);
        device.GetQueue().Submit(1, &commandBuffer);

        wgpu::SharedTextureMemoryEndAccessState endState = {};
        auto backendEndState = backend->ChainEndState(&endState);
        memory.EndAccess(texture, &endState);

        std::vector<utils::RGBA8> expected(texture.GetWidth() * texture.GetHeight(),
                                           utils::RGBA8::kZero);
        EXPECT_TEXTURE_EQ(device, expected.data(), colorTarget, {0, 0},
                          {texture.GetWidth(), texture.GetHeight()});
    }
};

// Test that a Y210 texture is imported as RGBA16Unorm at half its width, without the copy usages.
TEST_P(SharedTextureMemoryY210Tests, Properties) {
    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY210Texture(device, kY210BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
    wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);

    wgpu::SharedTextureMemoryProperties properties;
    memory.GetProperties(&properties);
    EXPECT_EQ(properties.format, wgpu::TextureFormat::RGBA16Unorm);
    EXPECT_EQ(properties.size.width, 8u);
    EXPECT_EQ(properties.size.height, 16u);
    EXPECT_EQ(properties.usage,
              wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::RenderAttachment);
}

// Test that textures created from Y210 memory can't have the copy usages, since D3D11 can't copy
// between Y210 and R16G16B16A16_UNORM resources.
TEST_P(SharedTextureMemoryY210Tests, CopyUsagesAreInvalid) {
    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY210Texture(device, kY210BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
    wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);

    wgpu::TextureDescriptor textureDesc;
    textureDesc.format = wgpu::TextureFormat::RGBA16Unorm;
    textureDesc.size = {8, 16};
    for (wgpu::TextureUsage copyUsage :
         {wgpu::TextureUsage::CopySrc, wgpu::TextureUsage::CopyDst}) {
        textureDesc.usage = wgpu::TextureUsage::TextureBinding | copyUsage;
        ASSERT_DEVICE_ERROR(memory.CreateTexture(&textureDesc));
    }
}

// Test that rendering to a Y210 texture writes R, G, B and A to the Y0, U, Y1 and V components of
// its texels, and that sampling it reads them back.
TEST_P(SharedTextureMemoryY210Tests, RenderThenSample) {
    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY210Texture(device, kY210BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
    wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);
    wgpu::Texture texture = memory.CreateTexture();
    EXPECT_EQ(texture.GetWidth(), 8u);
    EXPECT_EQ(texture.GetHeight(), 16u);

    wgpu::SharedTextureMemoryBeginAccessDescriptor beginDesc = {};
    beginDesc.initialized = false;
    auto backendBeginState = backend->ChainInitialBeginState(&beginDesc);
    memory.BeginAccess(texture, &beginDesc);

    wgpu::CommandBuffer clearCommandBuffer = MakeFourColorsClearCommandBuffer(device, texture);
    auto [checkCommandBuffer, colorTarget] = MakeCheckBySamplingCommandBuffer(device, texture);
    wgpu::CommandBuffer commandBuffers[] = {clearCommandBuffer, checkCommandBuffer};
    device.GetQueue().Submit(2, commandBuffers);

    wgpu::SharedTextureMemoryEndAccessState endState = {};
    auto backendEndState = backend->ChainEndState(&endState);
    memory.EndAccess(texture, &endState);

    CheckFourColors(device, wgpu::TextureFormat::RGBA16Unorm, colorTarget);

    // Read the Y210 texels directly when the texture is on Dawn's D3D11 device and has no keyed
    // mutex. The top-left quadrant is green and the top-right one is blue, both with alpha 0.5.
    if (!backend->UseSharedHandle() && !backend->UseKeyedMutex()) {
        ComPtr<ID3D11Device> d3d11Device = backend->MakeD3D11Device(device);
        auto green = ReadY210Texel(d3d11Device.Get(), d3d11Texture.Get(), 2, 4);
        EXPECT_EQ(green[0], 0u);
        EXPECT_EQ(green[1], 0xFFFFu);
        EXPECT_EQ(green[2], 0u);
        EXPECT_NEAR(green[3], 0x8000, 0x100);
        auto blue = ReadY210Texel(d3d11Device.Get(), d3d11Texture.Get(), 6, 4);
        EXPECT_EQ(blue[0], 0u);
        EXPECT_EQ(blue[1], 0u);
        EXPECT_EQ(blue[2], 0xFFFFu);
        EXPECT_NEAR(blue[3], 0x8000, 0x100);
    }
}

// Test that a Y210 texture can't be a resolve target, since D3D11 can't resolve into it.
TEST_P(SharedTextureMemoryY210Tests, ResolveTargetIsInvalid) {
    DAWN_TEST_UNSUPPORTED_IF(HasToggleEnabled("skip_validation"));

    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY210Texture(device, kY210BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
    wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);
    wgpu::Texture texture = memory.CreateTexture();

    wgpu::TextureDescriptor msaaDesc;
    msaaDesc.format = wgpu::TextureFormat::RGBA16Unorm;
    msaaDesc.size = {8, 16};
    msaaDesc.sampleCount = 4;
    msaaDesc.usage = wgpu::TextureUsage::RenderAttachment;
    wgpu::Texture msaaTexture = device.CreateTexture(&msaaDesc);

    utils::ComboRenderPassDescriptor passDesc({msaaTexture.CreateView()});
    passDesc.cColorAttachments[0].resolveTarget = texture.CreateView();

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&passDesc);
    pass.End();
    ASSERT_DEVICE_ERROR_MSG(encoder.Finish(), HasSubstr("is backed by memory"));
}

// Test that drawing to a Y210 texture works together with a depth stencil attachment. D3D11 only
// binds a depth stencil view with a render target view of the same size, and drops the draws
// otherwise. The render target view of the RGBA16 alias of Y210 has the width of the Y210
// resource, which is twice the width of the texture, so the backend binds a depth stencil texture
// of that width. The depth and stencil tests inside the pass check that it is used, and that it
// covers the width of the texture one to one.
void SharedTextureMemoryY210Tests::DrawWithDepthStencilAttachment(wgpu::TextureFormat format,
                                                                  bool testStencil,
                                                                  bool undefinedStoreOps) {
    DAWN_TEST_UNSUPPORTED_IF(undefinedStoreOps &&
                             !device.HasFeature(wgpu::FeatureName::DawnAllowUndefinedLoadStoreOp));
    constexpr uint32_t kStencilReference = 1;
    const bool hasStencil = format == wgpu::TextureFormat::Depth24PlusStencil8;

    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY210Texture(device, kY210BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
    wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);
    wgpu::Texture texture = memory.CreateTexture();
    const uint32_t width = texture.GetWidth();
    const uint32_t height = texture.GetHeight();

    wgpu::SharedTextureMemoryBeginAccessDescriptor beginDesc = {};
    beginDesc.initialized = false;
    auto backendBeginState = backend->ChainInitialBeginState(&beginDesc);
    memory.BeginAccess(texture, &beginDesc);

    // The first quad is in front of the second one.
    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
      fn quad(index : u32, left : f32, right : f32, depth : f32) -> vec4f {
          let pos = array(vec2(left, -1.0), vec2(right, -1.0), vec2(left, 1.0),
                          vec2(left, 1.0), vec2(right, -1.0), vec2(right, 1.0));
          return vec4f(pos[index], depth, 1.0);
      }

      @vertex fn vert_left(@builtin(vertex_index) index : u32) -> @builtin(position) vec4f {
          return quad(index, -1.0, 0.0, 0.25);
      }

      @vertex fn vert_all(@builtin(vertex_index) index : u32) -> @builtin(position) vec4f {
          return quad(index, -1.0, 1.0, 0.75);
      }

      @fragment fn frag_red() -> @location(0) vec4f {
        return vec4f(1.0, 0.0, 0.0, 1.0);
      }

      @fragment fn frag_green() -> @location(0) vec4f {
        return vec4f(0.0, 1.0, 0.0, 1.0);
      }
    )");

    auto makePipeline = [&](const char* vertexEntryPoint, const char* fragmentEntryPoint,
                            bool first) {
        utils::ComboRenderPipelineDescriptor pipelineDesc;
        pipelineDesc.vertex.module = module;
        pipelineDesc.vertex.entryPoint = vertexEntryPoint;
        pipelineDesc.cFragment.module = module;
        pipelineDesc.cFragment.entryPoint = fragmentEntryPoint;
        pipelineDesc.cTargets[0].format = wgpu::TextureFormat::RGBA16Unorm;
        wgpu::DepthStencilState* depthStencil = pipelineDesc.EnableDepthStencil(format);
        if (!testStencil) {
            depthStencil->depthWriteEnabled = wgpu::OptionalBool::True;
            depthStencil->depthCompare = wgpu::CompareFunction::Less;
        } else if (first) {
            // The first quad sets the stencil where it is drawn.
            for (wgpu::StencilFaceState* face :
                 {&depthStencil->stencilFront, &depthStencil->stencilBack}) {
                face->compare = wgpu::CompareFunction::Always;
                face->passOp = wgpu::StencilOperation::Replace;
            }
        } else {
            // The second quad is only drawn where the stencil was set.
            for (wgpu::StencilFaceState* face :
                 {&depthStencil->stencilFront, &depthStencil->stencilBack}) {
                face->compare = wgpu::CompareFunction::Equal;
            }
        }
        return device.CreateRenderPipeline(&pipelineDesc);
    };
    wgpu::RenderPipeline firstPipeline = makePipeline("vert_left", "frag_red", true);
    wgpu::RenderPipeline secondPipeline = makePipeline("vert_all", "frag_green", false);

    wgpu::TextureDescriptor depthDesc;
    depthDesc.format = format;
    depthDesc.size = {width, height};
    depthDesc.usage = wgpu::TextureUsage::RenderAttachment;
    wgpu::Texture depthTexture = device.CreateTexture(&depthDesc);

    utils::ComboRenderPassDescriptor passDesc({texture.CreateView()}, depthTexture.CreateView());
    passDesc.cDepthStencilAttachmentInfo.depthLoadOp = wgpu::LoadOp::Clear;
    passDesc.cDepthStencilAttachmentInfo.depthStoreOp = wgpu::StoreOp::Discard;
    passDesc.cDepthStencilAttachmentInfo.depthClearValue = 1.0f;
    if (hasStencil) {
        passDesc.cDepthStencilAttachmentInfo.stencilLoadOp = wgpu::LoadOp::Clear;
        passDesc.cDepthStencilAttachmentInfo.stencilStoreOp = wgpu::StoreOp::Discard;
        passDesc.cDepthStencilAttachmentInfo.stencilClearValue = 0;
    }
    if (undefinedStoreOps) {
        // The contents are not kept even if the store op resolves to an op that keeps them, as the
        // backend replaces the attachment.
        passDesc.cDepthStencilAttachmentInfo.depthStoreOp = wgpu::StoreOp::Undefined;
        if (hasStencil) {
            passDesc.cDepthStencilAttachmentInfo.stencilStoreOp = wgpu::StoreOp::Undefined;
        }
    }
    passDesc.UnsetDepthStencilLoadStoreOpsForFormat(format);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&passDesc);
    pass.SetStencilReference(kStencilReference);
    pass.SetPipeline(firstPipeline);
    pass.Draw(6);
    pass.SetPipeline(secondPipeline);
    pass.Draw(6);
    pass.End();
    wgpu::CommandBuffer drawCommandBuffer = encoder.Finish();

    auto [checkCommandBuffer, colorTarget] = MakeCheckBySamplingCommandBuffer(device, texture);
    wgpu::CommandBuffer commandBuffers[] = {drawCommandBuffer, checkCommandBuffer};
    device.GetQueue().Submit(2, commandBuffers);

    wgpu::SharedTextureMemoryEndAccessState endState = {};
    auto backendEndState = backend->ChainEndState(&endState);
    memory.EndAccess(texture, &endState);

    // With the depth test, the second quad is behind the first one, so the left half is red and
    // the right half green. With the stencil test, the second quad is only drawn where the first
    // one was, so the left half is green and the right half is the clear color.
    const utils::RGBA8 left =
        testStencil ? utils::RGBA8(0, 255, 0, 255) : utils::RGBA8(255, 0, 0, 255);
    const utils::RGBA8 right = testStencil ? utils::RGBA8::kZero : utils::RGBA8(0, 255, 0, 255);
    for (uint32_t y : {uint32_t{0}, height / 2, height - 1}) {
        for (uint32_t x : {uint32_t{0}, width / 2 - 1}) {
            EXPECT_PIXEL_RGBA8_EQ(left, colorTarget, x, y);
        }
        for (uint32_t x : {width / 2, width - 1}) {
            EXPECT_PIXEL_RGBA8_EQ(right, colorTarget, x, y);
        }
    }
}

TEST_P(SharedTextureMemoryY210Tests, DrawWithDepthTest) {
    DrawWithDepthStencilAttachment(wgpu::TextureFormat::Depth32Float, /*testStencil=*/false);
}

TEST_P(SharedTextureMemoryY210Tests, DrawWithDepthTestAndStencilAspect) {
    DrawWithDepthStencilAttachment(wgpu::TextureFormat::Depth24PlusStencil8,
                                   /*testStencil=*/false);
}

TEST_P(SharedTextureMemoryY210Tests, DrawWithStencilTest) {
    DrawWithDepthStencilAttachment(wgpu::TextureFormat::Depth24PlusStencil8,
                                   /*testStencil=*/true);
}

// Same as above, with an undefined store op, as sent by Graphite on a device with
// DawnAllowUndefinedLoadStoreOp.
TEST_P(SharedTextureMemoryY210Tests, DrawWithDepthTestAndUndefinedStoreOp) {
    DrawWithDepthStencilAttachment(wgpu::TextureFormat::Depth32Float, /*testStencil=*/false,
                                   /*undefinedStoreOps=*/true);
}

TEST_P(SharedTextureMemoryY210Tests, DrawWithStencilTestAndUndefinedStoreOp) {
    DrawWithDepthStencilAttachment(wgpu::TextureFormat::Depth24PlusStencil8,
                                   /*testStencil=*/true, /*undefinedStoreOps=*/true);
}

void SharedTextureMemoryY210Tests::DrawWithUndefinedOps(wgpu::TextureFormat format) {
    DAWN_TEST_UNSUPPORTED_IF(!device.HasFeature(wgpu::FeatureName::DawnAllowUndefinedLoadStoreOp));
    const bool hasStencil = format == wgpu::TextureFormat::Depth24PlusStencil8;

    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY210Texture(device, kY210BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
    wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);
    wgpu::Texture texture = memory.CreateTexture();
    const uint32_t width = texture.GetWidth();
    const uint32_t height = texture.GetHeight();

    wgpu::SharedTextureMemoryBeginAccessDescriptor beginDesc = {};
    beginDesc.initialized = false;
    auto backendBeginState = backend->ChainInitialBeginState(&beginDesc);
    memory.BeginAccess(texture, &beginDesc);

    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
      @vertex fn vert(@builtin(vertex_index) index : u32) -> @builtin(position) vec4f {
          let pos = array(vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(-1.0, 1.0),
                          vec2(-1.0, 1.0), vec2(1.0, -1.0), vec2(1.0, 1.0));
          return vec4f(pos[index], 0.0, 1.0);
      }

      @fragment fn frag_green() -> @location(0) vec4f {
        return vec4f(0.0, 1.0, 0.0, 1.0);
      }

      @fragment fn frag_blue() -> @location(0) vec4f {
        return vec4f(0.0, 0.0, 1.0, 1.0);
      }
    )");
    auto makePipeline = [&](const char* fragmentEntryPoint, wgpu::TextureFormat colorFormat,
                            wgpu::CompareFunction depthCompare) {
        utils::ComboRenderPipelineDescriptor pipelineDesc;
        pipelineDesc.vertex.module = module;
        pipelineDesc.cFragment.module = module;
        pipelineDesc.cFragment.entryPoint = fragmentEntryPoint;
        pipelineDesc.cTargets[0].format = colorFormat;
        wgpu::DepthStencilState* depthStencil = pipelineDesc.EnableDepthStencil(format);
        depthStencil->depthWriteEnabled = wgpu::OptionalBool::False;
        depthStencil->depthCompare = depthCompare;
        return device.CreateRenderPipeline(&pipelineDesc);
    };
    // The depth stencil attachment is not read in the first pass, so the quad is always drawn.
    wgpu::RenderPipeline aliasedPipeline =
        makePipeline("frag_green", wgpu::TextureFormat::RGBA16Unorm, wgpu::CompareFunction::Always);
    // The second pass draws where the depth is 0, which is the case if the depth stencil texture
    // is cleared before it is loaded.
    wgpu::RenderPipeline plainPipeline =
        makePipeline("frag_blue", wgpu::TextureFormat::RGBA8Unorm, wgpu::CompareFunction::Equal);

    wgpu::TextureDescriptor depthDesc;
    depthDesc.format = format;
    depthDesc.size = {width, height};
    depthDesc.usage = wgpu::TextureUsage::RenderAttachment;
    wgpu::Texture depthTexture = device.CreateTexture(&depthDesc);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();

    // The first pass has a Y210 color attachment, so that the backend replaces the depth stencil
    // attachment, and undefined ops on it. Nothing is written to the depth stencil texture.
    {
        utils::ComboRenderPassDescriptor passDesc({texture.CreateView()},
                                                  depthTexture.CreateView());
        passDesc.cDepthStencilAttachmentInfo.depthLoadOp = wgpu::LoadOp::Undefined;
        passDesc.cDepthStencilAttachmentInfo.depthStoreOp = wgpu::StoreOp::Undefined;
        if (hasStencil) {
            passDesc.cDepthStencilAttachmentInfo.stencilLoadOp = wgpu::LoadOp::Undefined;
            passDesc.cDepthStencilAttachmentInfo.stencilStoreOp = wgpu::StoreOp::Undefined;
        }
        passDesc.UnsetDepthStencilLoadStoreOpsForFormat(format);
        wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&passDesc);
        pass.SetPipeline(aliasedPipeline);
        pass.Draw(6);
        pass.End();
    }

    // The second pass loads the depth stencil texture. It must not hold what is in the memory of
    // the texture if that is not zero, as the first pass didn't write to it, so it must not be
    // tracked as initialized.
    wgpu::TextureDescriptor plainDesc;
    plainDesc.format = wgpu::TextureFormat::RGBA8Unorm;
    plainDesc.size = {width, height};
    plainDesc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopySrc;
    wgpu::Texture plainTexture = device.CreateTexture(&plainDesc);
    {
        utils::ComboRenderPassDescriptor passDesc({plainTexture.CreateView()},
                                                  depthTexture.CreateView());
        passDesc.cDepthStencilAttachmentInfo.depthLoadOp = wgpu::LoadOp::Load;
        passDesc.cDepthStencilAttachmentInfo.depthStoreOp = wgpu::StoreOp::Store;
        if (hasStencil) {
            passDesc.cDepthStencilAttachmentInfo.stencilLoadOp = wgpu::LoadOp::Load;
            passDesc.cDepthStencilAttachmentInfo.stencilStoreOp = wgpu::StoreOp::Store;
        }
        passDesc.UnsetDepthStencilLoadStoreOpsForFormat(format);
        wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&passDesc);
        pass.SetPipeline(plainPipeline);
        pass.Draw(6);
        pass.End();
    }
    wgpu::CommandBuffer drawCommandBuffer = encoder.Finish();

    auto [checkCommandBuffer, colorTarget] = MakeCheckBySamplingCommandBuffer(device, texture);
    wgpu::CommandBuffer commandBuffers[] = {drawCommandBuffer, checkCommandBuffer};
    device.GetQueue().Submit(2, commandBuffers);

    wgpu::SharedTextureMemoryEndAccessState endState = {};
    auto backendEndState = backend->ChainEndState(&endState);
    memory.EndAccess(texture, &endState);

    for (uint32_t y : {uint32_t{0}, height / 2, height - 1}) {
        for (uint32_t x : {uint32_t{0}, width / 2, width - 1}) {
            EXPECT_PIXEL_RGBA8_EQ(utils::RGBA8(0, 255, 0, 255), colorTarget, x, y);
            EXPECT_PIXEL_RGBA8_EQ(utils::RGBA8(0, 0, 255, 255), plainTexture, x, y);
        }
    }
}

TEST_P(SharedTextureMemoryY210Tests, DrawWithDepthAndUndefinedOps) {
    DrawWithUndefinedOps(wgpu::TextureFormat::Depth32Float);
}

TEST_P(SharedTextureMemoryY210Tests, DrawWithDepthStencilAndUndefinedOps) {
    DrawWithUndefinedOps(wgpu::TextureFormat::Depth24PlusStencil8);
}

void SharedTextureMemoryY210Tests::ExpectDepthStencilAttachmentError(
    const wgpu::Texture& texture,
    wgpu::TextureFormat format,
    const std::function<void(wgpu::RenderPassDepthStencilAttachment*)>& mutate,
    const char* message) {
    wgpu::TextureDescriptor depthDesc;
    depthDesc.format = format;
    depthDesc.size = {texture.GetWidth(), texture.GetHeight()};
    depthDesc.usage = wgpu::TextureUsage::RenderAttachment;
    wgpu::Texture depthTexture = device.CreateTexture(&depthDesc);

    utils::ComboRenderPassDescriptor passDesc({texture.CreateView()}, depthTexture.CreateView());
    passDesc.cDepthStencilAttachmentInfo.depthLoadOp = wgpu::LoadOp::Clear;
    passDesc.cDepthStencilAttachmentInfo.depthStoreOp = wgpu::StoreOp::Discard;
    passDesc.cDepthStencilAttachmentInfo.depthClearValue = 1.0f;
    passDesc.cDepthStencilAttachmentInfo.stencilLoadOp = wgpu::LoadOp::Clear;
    passDesc.cDepthStencilAttachmentInfo.stencilStoreOp = wgpu::StoreOp::Discard;
    passDesc.UnsetDepthStencilLoadStoreOpsForFormat(format);
    mutate(&passDesc.cDepthStencilAttachmentInfo);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&passDesc);
    pass.End();
    ASSERT_DEVICE_ERROR_MSG(encoder.Finish(), HasSubstr(message));
}

// Test that the depth stencil attachment of a pass with a Y210 color attachment must be cleared
// and discarded, as the backend replaces it with an attachment as wide as the Y210 resource.
TEST_P(SharedTextureMemoryY210Tests, DepthStencilAttachmentMustBeClearedAndDiscarded) {
    DAWN_TEST_UNSUPPORTED_IF(HasToggleEnabled("skip_validation"));

    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY210Texture(device, kY210BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
    wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);
    wgpu::Texture texture = memory.CreateTexture();

    constexpr const char* kMessage = "must be cleared and discarded";
    for (wgpu::TextureFormat format :
         {wgpu::TextureFormat::Depth32Float, wgpu::TextureFormat::Depth24PlusStencil8}) {
        ExpectDepthStencilAttachmentError(
            texture, format, [](auto* attachment) { attachment->depthLoadOp = wgpu::LoadOp::Load; },
            kMessage);
        ExpectDepthStencilAttachmentError(
            texture, format,
            [](auto* attachment) { attachment->depthStoreOp = wgpu::StoreOp::Store; }, kMessage);
        ExpectDepthStencilAttachmentError(
            texture, format,
            [](auto* attachment) {
                attachment->depthReadOnly = true;
                attachment->depthLoadOp = wgpu::LoadOp::Undefined;
                attachment->depthStoreOp = wgpu::StoreOp::Undefined;
            },
            kMessage);
    }

    const wgpu::TextureFormat format = wgpu::TextureFormat::Depth24PlusStencil8;
    ExpectDepthStencilAttachmentError(
        texture, format, [](auto* attachment) { attachment->stencilLoadOp = wgpu::LoadOp::Load; },
        kMessage);
    ExpectDepthStencilAttachmentError(
        texture, format,
        [](auto* attachment) { attachment->stencilStoreOp = wgpu::StoreOp::Store; }, kMessage);
    ExpectDepthStencilAttachmentError(
        texture, format,
        [](auto* attachment) {
            attachment->stencilReadOnly = true;
            attachment->stencilLoadOp = wgpu::LoadOp::Undefined;
            attachment->stencilStoreOp = wgpu::StoreOp::Undefined;
        },
        kMessage);
}

// Test that a depth stencil attachment that isn't cleared and discarded is valid when no color
// attachment is backed by memory wider than the attachment.
TEST_P(SharedTextureMemoryY210Tests, DepthStencilAttachmentWithoutAliasedColorAttachment) {
    DAWN_TEST_UNSUPPORTED_IF(HasToggleEnabled("skip_validation"));

    wgpu::TextureDescriptor colorDesc;
    colorDesc.format = wgpu::TextureFormat::RGBA16Unorm;
    colorDesc.size = {8, 16};
    colorDesc.usage = wgpu::TextureUsage::RenderAttachment;
    wgpu::Texture colorTexture = device.CreateTexture(&colorDesc);

    wgpu::TextureDescriptor depthDesc;
    depthDesc.format = wgpu::TextureFormat::Depth32Float;
    depthDesc.size = {8, 16};
    depthDesc.usage = wgpu::TextureUsage::RenderAttachment;
    wgpu::Texture depthTexture = device.CreateTexture(&depthDesc);

    utils::ComboRenderPassDescriptor passDesc({colorTexture.CreateView()},
                                              depthTexture.CreateView());
    passDesc.UnsetDepthStencilLoadStoreOpsForFormat(depthDesc.format);
    passDesc.cDepthStencilAttachmentInfo.depthLoadOp = wgpu::LoadOp::Load;
    passDesc.cDepthStencilAttachmentInfo.depthStoreOp = wgpu::StoreOp::Store;

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&passDesc);
    pass.End();
    encoder.Finish();
}

// Test that all color attachments of a pass must be backed by memory of the same width, as the
// backend binds render target views of the width of the resource.
TEST_P(SharedTextureMemoryY210Tests, ColorAttachmentsMustHaveTheSameBackingWidth) {
    DAWN_TEST_UNSUPPORTED_IF(HasToggleEnabled("skip_validation"));

    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY210Texture(device, kY210BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
    wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);
    wgpu::Texture texture = memory.CreateTexture();

    // A texture of the same size, backed by memory of the same width.
    wgpu::TextureDescriptor desc;
    desc.format = wgpu::TextureFormat::RGBA16Unorm;
    desc.size = {texture.GetWidth(), texture.GetHeight()};
    desc.usage = wgpu::TextureUsage::RenderAttachment;
    wgpu::Texture plainTexture = device.CreateTexture(&desc);

    utils::ComboRenderPassDescriptor passDesc({texture.CreateView(), plainTexture.CreateView()});
    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&passDesc);
    pass.End();
    ASSERT_DEVICE_ERROR_MSG(encoder.Finish(), HasSubstr("backing memory width"));
}

// Same as DrawWithDepthTest, with the toggle that fills textures with non-zero values when they
// are created. Creating the depth stencil texture that replaces the attachment while the commands
// are being recorded must not wait for the pending commands that are being recorded.
class SharedTextureMemoryY210NonzeroClearTests : public SharedTextureMemoryY210Tests {};

TEST_P(SharedTextureMemoryY210NonzeroClearTests, DrawWithDepthTest) {
    DrawWithDepthStencilAttachment(wgpu::TextureFormat::Depth32Float, /*testStencil=*/false);
}

TEST_P(SharedTextureMemoryY210NonzeroClearTests, DrawWithDepthAndUndefinedOps) {
    DrawWithUndefinedOps(wgpu::TextureFormat::Depth32Float);
}

TEST_P(SharedTextureMemoryY210NonzeroClearTests, DrawWithDepthStencilAndUndefinedOps) {
    DrawWithUndefinedOps(wgpu::TextureFormat::Depth24PlusStencil8);
}

// Test that lazily clearing an uninitialized Y210 texture that can only be sampled zeroes all of
// it. The D3D11 texture is 16 pixels wide, a multiple of 4, so that the half of the texture that
// a box in the units of the half width texture would miss is covered.
TEST_P(SharedTextureMemoryY210Tests, UninitializedSampleOnlyTextureIsZero) {
    ExpectUninitializedSampleOnlyTextureIsZero(16);
}

// Same as above, with a D3D11 texture 10 pixels wide, for which a box in the units of the half
// width texture is not even valid for D3D11.
TEST_P(SharedTextureMemoryY210Tests, UninitializedSampleOnlyTextureIsZeroWithWidth10) {
    ExpectUninitializedSampleOnlyTextureIsZero(10);
}

// Tests with TextureFormatsTier1, which enables RGBA16Unorm, but without Unorm16TextureFormats.
class SharedTextureMemoryY210Tier1Tests : public SharedTextureMemoryTests {
  protected:
    std::vector<wgpu::FeatureName> GetRequiredFeatures() override {
        std::vector<wgpu::FeatureName> features = SharedTextureMemoryTests::GetRequiredFeatures();
        if (SupportsFeatures({wgpu::FeatureName::SharedTextureMemoryDXGIY210})) {
            features.push_back(wgpu::FeatureName::SharedTextureMemoryDXGIY210);
        }
        return features;
    }

    void SetUp() override {
        SharedTextureMemoryTests::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        DAWN_TEST_UNSUPPORTED_IF(
            !device.HasFeature(wgpu::FeatureName::SharedTextureMemoryDXGIY210) ||
            !device.HasFeature(wgpu::FeatureName::TextureFormatsTier1));
        ASSERT_FALSE(device.HasFeature(wgpu::FeatureName::Unorm16TextureFormats));
    }
};

// Test that a Y210 texture can be imported when RGBA16Unorm is enabled by TextureFormatsTier1.
TEST_P(SharedTextureMemoryY210Tier1Tests, Import) {
    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY210Texture(device, kY210BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);
    wgpu::SharedTextureMemory memory = backend->ImportD3D11Texture(device, d3d11Texture);

    wgpu::SharedTextureMemoryProperties properties;
    memory.GetProperties(&properties);
    EXPECT_EQ(properties.format, wgpu::TextureFormat::RGBA16Unorm);
}

// Tests without any feature that enables RGBA16Unorm.
class SharedTextureMemoryY210WithoutRGBA16UnormTests : public SharedTextureMemoryTests {
  protected:
    std::vector<wgpu::FeatureName> GetRequiredFeatures() override {
        // Don't take the optional features of the base class, since TextureFormatsTier1 enables
        // RGBA16Unorm.
        auto features = GetParam().mBackend->RequiredFeatures(GetAdapter().Get());
        if (!SupportsFeatures(features) ||
            !SupportsFeatures({wgpu::FeatureName::SharedTextureMemoryDXGIY210})) {
            return {};
        }
        features.push_back(wgpu::FeatureName::SharedTextureMemoryDXGIY210);
        return features;
    }

    void SetUp() override {
        SharedTextureMemoryTests::SetUp();
        if (IsSkipped() || HasFatalFailure()) {
            return;
        }
        DAWN_TEST_UNSUPPORTED_IF(
            !device.HasFeature(wgpu::FeatureName::SharedTextureMemoryDXGIY210));
        ASSERT_FALSE(device.HasFeature(wgpu::FeatureName::Unorm16TextureFormats));
        ASSERT_FALSE(device.HasFeature(wgpu::FeatureName::TextureFormatsTier1));
    }
};

// Test that importing a Y210 texture is an error when RGBA16Unorm is not enabled.
TEST_P(SharedTextureMemoryY210WithoutRGBA16UnormTests, ImportIsError) {
    auto backend = static_cast<Backend*>(GetParam().mBackend);
    ComPtr<ID3D11Texture2D> d3d11Texture = backend->CreateY210Texture(device, kY210BindFlags);
    DAWN_TEST_UNSUPPORTED_IF(!d3d11Texture);

    ASSERT_DEVICE_ERROR_MSG(backend->ImportD3D11Texture(device, std::move(d3d11Texture)),
                            HasSubstr("Unsupported texture format"));
}

DAWN_INSTANTIATE_PREFIXED_TEST_P(D3D,
                                 SharedTextureMemoryNoFeatureTests,
                                 {D3D11Backend(), D3D11Backend({"d3d11_disable_fence"}),
                                  D3D12Backend()},
                                 {Backend::GetInstance<Mode::DXGISharedHandle>(),
                                  Backend::GetKeyedMutexInstance<Mode::DXGISharedHandle>()},
                                 {1});

DAWN_INSTANTIATE_PREFIXED_TEST_P(D3D,
                                 SharedTextureMemoryTests,
                                 {D3D11Backend(), D3D11Backend({"d3d11_delay_flush_to_gpu"}),
                                  D3D11Backend({"d3d11_disable_fence"}), D3D12Backend()},
                                 {Backend::GetInstance<Mode::DXGISharedHandle>(),
                                  Backend::GetKeyedMutexInstance<Mode::DXGISharedHandle>()},
                                 {1});

DAWN_INSTANTIATE_PREFIXED_TEST_P(
    D3D11,
    SharedTextureMemoryNoFeatureTests,
    {D3D11Backend(), D3D11Backend({"d3d11_disable_fence"})},
    {Backend::GetInstance<Mode::D3D11Texture2D>(),
     Backend::GetKeyedMutexInstance<Mode::D3D11Texture2D>(),
     Backend::GetInstanceWithoutEndAccessFence<Mode::D3D11Texture2D>()},
    {1, 2});

DAWN_INSTANTIATE_PREFIXED_TEST_P(
    D3D11,
    SharedTextureMemoryTests,
    {D3D11Backend(), D3D11Backend({"d3d11_delay_flush_to_gpu"}),
     D3D11Backend({"d3d11_disable_fence"})},
    {Backend::GetInstance<Mode::D3D11Texture2D>(),
     Backend::GetKeyedMutexInstance<Mode::D3D11Texture2D>(),
     Backend::GetInstanceWithoutEndAccessFence<Mode::D3D11Texture2D>()},
    {1, 2});

DAWN_INSTANTIATE_PREFIXED_TEST_P(D3D11,
                                 SharedTextureMemoryWithFenceDisabledTests,
                                 {D3D11Backend({"d3d11_disable_fence"}),
                                  D3D11Backend({"d3d11_disable_fence",
                                                "d3d11_delay_flush_to_gpu"})},
                                 {Backend::GetKeyedMutexInstance<Mode::DXGISharedHandle>()},
                                 {1});

DAWN_INSTANTIATE_PREFIXED_TEST_P(D3D11,
                                 SharedTextureMemoryY410Tests,
                                 {D3D11Backend(), D3D11Backend({"d3d11_disable_fence"})},
                                 {Backend::GetInstance<Mode::D3D11Texture2D>(),
                                  Backend::GetKeyedMutexInstance<Mode::D3D11Texture2D>(),
                                  Backend::GetInstance<Mode::DXGISharedHandle>(),
                                  Backend::GetKeyedMutexInstance<Mode::DXGISharedHandle>()},
                                 {1});

DAWN_INSTANTIATE_PREFIXED_TEST_P(D3D11,
                                 SharedTextureMemoryY210Tests,
                                 {D3D11Backend(), D3D11Backend({"d3d11_disable_fence"})},
                                 {Backend::GetInstance<Mode::D3D11Texture2D>(),
                                  Backend::GetKeyedMutexInstance<Mode::D3D11Texture2D>(),
                                  Backend::GetInstance<Mode::DXGISharedHandle>(),
                                  Backend::GetKeyedMutexInstance<Mode::DXGISharedHandle>()},
                                 {1});

DAWN_INSTANTIATE_PREFIXED_TEST_P(
    D3D11,
    SharedTextureMemoryY210NonzeroClearTests,
    {D3D11Backend({"nonzero_clear_resources_on_creation_for_testing"})},
    {Backend::GetInstance<Mode::D3D11Texture2D>()},
    {1});

DAWN_INSTANTIATE_PREFIXED_TEST_P(D3D11,
                                 SharedTextureMemoryY210Tier1Tests,
                                 {D3D11Backend()},
                                 {Backend::GetInstance<Mode::D3D11Texture2D>(),
                                  Backend::GetInstance<Mode::DXGISharedHandle>()},
                                 {1});

DAWN_INSTANTIATE_PREFIXED_TEST_P(D3D11,
                                 SharedTextureMemoryY210WithoutRGBA16UnormTests,
                                 {D3D11Backend()},
                                 {Backend::GetInstance<Mode::D3D11Texture2D>(),
                                  Backend::GetInstance<Mode::DXGISharedHandle>()},
                                 {1});

GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(SharedTextureMemoryWithFenceDisabledTests);
GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(SharedTextureMemoryY410Tests);
GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(SharedTextureMemoryY210Tests);
GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(SharedTextureMemoryY210NonzeroClearTests);
GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(SharedTextureMemoryY210Tier1Tests);
GTEST_ALLOW_UNINSTANTIATED_PARAMETERIZED_TEST(SharedTextureMemoryY210WithoutRGBA16UnormTests);

}  // anonymous namespace
}  // namespace dawn
