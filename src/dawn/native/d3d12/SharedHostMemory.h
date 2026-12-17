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

#ifndef SRC_DAWN_NATIVE_D3D12_SHAREDHOSTMEMORY_H_
#define SRC_DAWN_NATIVE_D3D12_SHAREDHOSTMEMORY_H_

#include <cstddef>
#include <memory>

#include "partition_alloc/pointers/raw_ptr.h"
#include "src/dawn/common/RefCounted.h"
#include "src/dawn/native/d3d12/HeapD3D12.h"
#include "src/dawn/native/d3d12/d3d12_platform.h"
#include "src/dawn/native/dawn_platform.h"
#include "src/utils/span.h"

namespace dawn::native::d3d12 {

class Device;

// Keeps a host-pointer SharedBufferMemory's D3D12 resource, heap, and CPU memory alive until
// both the SharedBufferMemory and all Buffers created from it have been destroyed.
class SharedHostMemory final : public RefCounted {
  public:
    SharedHostMemory(Device* device,
                     ComPtr<ID3D12Resource> resource,
                     std::unique_ptr<Heap> heap,
                     WGPUDisposeCallbackInfo dispose,
                     Span<std::byte> data);

    ID3D12Resource* GetD3DResource() const;
    Span<std::byte> GetData() const;

  private:
    ~SharedHostMemory() override;

    raw_ptr<Device> mDevice;
    ComPtr<ID3D12Resource> mResource;
    std::unique_ptr<Heap> mHeap;
    WGPUDisposeCallbackInfo mDispose;
    Span<std::byte> mData;
};

}  // namespace dawn::native::d3d12

#endif  // SRC_DAWN_NATIVE_D3D12_SHAREDHOSTMEMORY_H_
