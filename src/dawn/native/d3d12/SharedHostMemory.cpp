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

#include "src/dawn/native/d3d12/SharedHostMemory.h"

#include <utility>

#include "src/dawn/native/Queue.h"
#include "src/dawn/native/d3d12/DeviceD3D12.h"
#include "src/utils/assert.h"

namespace dawn::native::d3d12 {

SharedHostMemory::SharedHostMemory(Device* device,
                                   ComPtr<ID3D12Resource> resource,
                                   std::unique_ptr<Heap> heap,
                                   WGPUDisposeCallbackInfo dispose,
                                   Span<std::byte> data)
    : mDevice(device),
      mResource(std::move(resource)),
      mHeap(std::move(heap)),
      mDispose(dispose),
      mData(data) {}

SharedHostMemory::~SharedHostMemory() {
    DAWN_ASSERT(mDevice->GetState() != DeviceBase::State::Destroyed);

    // TODO(386255678): Now using `TrackEvent()` will greatly increase the peak memory compared with
    // `TrackTaskAfterEventualFlush()`. Use TrackEvent again once the peak memory usage issue is
    // fixed.
    class DisposeTask : public TrackTaskCallback {
      public:
        DisposeTask(ComPtr<ID3D12Resource> resource,
                    std::unique_ptr<Heap> heap,
                    WGPUDisposeCallbackInfo dispose)
            : TrackTaskCallback(nullptr),
              resource(std::move(resource)),
              heap(std::move(heap)),
              mCallback(dispose.callback),
              mUserdata1(dispose.userdata1),
              mUserdata2(dispose.userdata2) {}
        ~DisposeTask() override = default;

        void FinishImpl() override {
            resource = nullptr;
            heap = nullptr;
            if (mCallback) {
                mCallback(WGPUCallbackStatus_Success, mUserdata1.ExtractAsDangling(),
                          mUserdata2.ExtractAsDangling());
            }
        }

        void HandleDeviceLossImpl() override { FinishImpl(); }
        void HandleShutDownImpl() override { FinishImpl(); }

        ComPtr<ID3D12Resource> resource;
        std::unique_ptr<Heap> heap;
        WGPUDisposeCallback mCallback = nullptr;
        raw_ptr<void> mUserdata1 = nullptr;
        raw_ptr<void> mUserdata2 = nullptr;
    };

    auto disposeTask =
        std::make_unique<DisposeTask>(std::move(mResource), std::move(mHeap), mDispose);
    mDevice->GetQueue()->TrackTaskAfterEventualFlush(std::move(disposeTask));
}

ID3D12Resource* SharedHostMemory::GetD3DResource() const {
    return mResource.Get();
}

Span<std::byte> SharedHostMemory::GetData() const {
    return mData;
}

}  // namespace dawn::native::d3d12
