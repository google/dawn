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

#include "src/dawn/native/metal/BindGroupLayoutMTL.h"

#include <vector>

#include "src/dawn/common/MatchVariant.h"
#include "src/dawn/native/Device.h"
#include "src/dawn/native/IntegerTypes.h"
#include "src/dawn/native/TintUtils.h"
#include "src/dawn/native/metal/BindGroupMTL.h"
#include "src/dawn/native/metal/DeviceMTL.h"
#include "src/dawn/native/metal/UtilsMetal.h"
#include "tint/tint.h"

namespace dawn::native::metal {

// static
Ref<BindGroupLayout> BindGroupLayout::Create(
    DeviceBase* device,
    const UnpackedPtr<BindGroupLayoutDescriptor>& descriptor) {
    return AcquireRef(new BindGroupLayout(device, descriptor));
}

BindGroupLayout::BindGroupLayout(DeviceBase* device,
                                 const UnpackedPtr<BindGroupLayoutDescriptor>& descriptor)
    : BindGroupLayoutInternalBase(device, descriptor),
      mBindGroupAllocator(MakeFrontendBindGroupAllocator<BindGroup>(4096)) {
    if (!device->IsToggleEnabled(Toggle::MetalUseArgumentBuffers)) {
        return;
    }

    // Pool to free MTLArgumentDescriptor and NSArray.
    @autoreleasepool {
        std::vector<MTLArgumentDescriptor*> descriptors;
        for (BindingIndex bindingIndex : Range(GetBindingCount())) {
            auto& bindingInfo = GetBindingInfo(bindingIndex);
            if (bindingInfo.indexInArray != BindingIndex{0u}) {
                // Skip binding_array elements after the first one.
                continue;
            }

            MTLArgumentDescriptor* desc = [MTLArgumentDescriptor argumentDescriptor];
            desc.index = ToMTLArgumentBufferIndex(bindingIndex);
            desc.arrayLength = uint32_t{bindingInfo.arraySize};
            // This appears to be the access mode for a slot of memory in the argbuf itself.
            // We never modify the argbuf from the GPU, so it's ReadOnly.
            desc.access = MTLBindingAccessReadOnly;

            // TODO(crbug.com/363031535): Handle more then uniform/storage.  (e.g. samplers,
            // textures, etc.)
            MatchVariant(
                bindingInfo.bindingLayout,
                [&](const BufferBindingInfo& layout) { desc.dataType = MTLDataTypePointer; },
                [&](const SamplerBindingInfo&) { desc.dataType = MTLDataTypeSampler; },
                [&](const StaticSamplerBindingInfo&) {
                    // Static samplers are handled in the frontend.
                    // TODO(crbug.com/dawn/2482): Implement static samplers in the
                    // Metal backend.
                    DAWN_UNREACHABLE();
                },
                [&](const TextureBindingInfo& layout) {
                    desc.dataType = MTLDataTypeTexture;
                    desc.textureType =
                        MetalTextureViewType(layout.viewDimension, layout.multisampled);
                },
                [&](const StorageTextureBindingInfo& layout) {
                    desc.dataType = MTLDataTypeTexture;
                    desc.textureType = MetalTextureViewType(layout.viewDimension, false);
                },
                [&](const TexelBufferBindingInfo&) { DAWN_UNREACHABLE(); },
                [&](const InputAttachmentBindingInfo&) { DAWN_UNREACHABLE(); },
                [&](const ExternalTextureBindingInfo&) { DAWN_UNREACHABLE(); });

            descriptors.push_back(desc);
        }

        if (!descriptors.empty()) {
            NSArray* ary = [NSArray arrayWithObjects:descriptors.data() count:descriptors.size()];
            mArgumentEncoder->Acquire(
                [ToBackend(device)->GetMTLDevice() newArgumentEncoderWithArguments:ary]);
        }
    }
}

BindGroupLayout::~BindGroupLayout() = default;

Ref<BindGroup> BindGroupLayout::AllocateBindGroup(
    Device* device,
    const UnpackedPtr<BindGroupDescriptor>& descriptor) {
    return AcquireRef(mBindGroupAllocator->Allocate(device, descriptor));
}

void BindGroupLayout::DeallocateBindGroup(BindGroup* bindGroup) {
    mBindGroupAllocator->Deallocate(bindGroup);
}

void BindGroupLayout::ReduceMemoryUsage() {
    mBindGroupAllocator->DeleteEmptySlabs();
}

MutexProtected<NSPRef<id<MTLArgumentEncoder>>>& BindGroupLayout::GetArgumentEncoder() {
    return mArgumentEncoder;
}

void BindGroupLayout::FillTintArgumentBufferInfo(
    DynamicOffsetsIndex firstDynamicOffsetsIndex,
    tint::msl::writer::ArgumentBufferInfo& info) const {
    for (const BindingIndex bindingIndex : Range(GetBindingCount())) {
        const BindingInfo& bindingInfo = GetBindingInfo(bindingIndex);
        if (bindingInfo.indexInArray > BindingIndex{0u}) {
            // Skip binding_array elements after the first one.
            continue;
        }

        if (const auto* binding = std::get_if<BufferBindingInfo>(&bindingInfo.bindingLayout)) {
            if (binding->hasDynamicOffset) {
                // BindGroupLayoutInternalBase packs dynamic buffers at the front of BindingIndex
                // sorted by ascending @binding number, matching SetBindGroup's dynamicOffsets
                // array order.
                DynamicOffsetsIndex offsetIndex =
                    firstDynamicOffsetsIndex + BindingIndexToDynamicOffsetsIndex(bindingIndex);
                info.binding_info_to_offset_index.insert(
                    {uint32_t{bindingIndex}, uint32_t{offsetIndex}});
            }
        }
        info.struct_members.push_back({
            .id = uint32_t{bindingIndex},
            .array_size = uint32_t{bindingInfo.arraySize},
            .placeholder_type = dawn::native::BindingLayoutToResourceType(GetDevice(), bindingInfo),
        });
    }
}

}  // namespace dawn::native::metal
