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

#ifndef SRC_DAWN_NATIVE_METAL_BINDGROUPTRACKERMTL_H_
#define SRC_DAWN_NATIVE_METAL_BINDGROUPTRACKERMTL_H_

#include <array>
#include <bit>
#include <utility>

#include "src/dawn/common/MatchVariant.h"
#include "src/dawn/native/BindGroupTracker.h"
#include "src/dawn/native/IntegerTypes.h"
#include "src/dawn/native/metal/BindGroupMTL.h"
#include "src/dawn/native/metal/BufferMTL.h"
#include "src/dawn/native/metal/PipelineLayoutMTL.h"
#include "src/dawn/native/metal/ResourceTableMTL.h"
#include "src/dawn/native/metal/SamplerMTL.h"
#include "src/dawn/native/metal/StorageBufferLengthTrackerMTL.h"
#include "src/dawn/native/metal/TextureMTL.h"

namespace dawn::native::metal {

// Keeps track of the dirty bind groups so they can be lazily applied when we know the
// pipeline state.
// Bind groups may be inherited because bind groups are packed in the buffer /
// texture tables in contiguous order.
class BindGroupTracker : public BindGroupTrackerBase<true> {
  public:
    BindGroupTracker(StorageBufferLengthTracker* lengthTracker, bool useArgumentBuffers)
        : BindGroupTrackerBase(),
          mLengthTracker(lengthTracker),
          mUseArgumentBuffers(useArgumentBuffers) {}

    template <typename Encoder, typename Immediates>
    void Apply(Encoder encoder, Immediates* immediates) {
        BeforeApply();

        if (mResourceTable != mLastAppliedResourceTable) {
            ApplyResourceTable(encoder);
            mLastAppliedResourceTable = mResourceTable;
        }

        PipelineLayout* pipelineLayout = ToBackend(mPipeline->GetLayout());
        PerStage<PendingStageBuffers> pendingBuffers = {};
        for (BindGroupIndex index : mDirtyBindGroupsObjectChangedOrIsDynamic) {
            const auto dynamicOffsets = GetDynamicOffsets(index);
            if (mUseArgumentBuffers) {
                immediates->SetDynamicOffsets(pipelineLayout->GetDynamicOffsetStartIndex(index),
                                              dynamicOffsets);
            }
            // With argument buffers, we don't need to rebind to apply a dynamic offset.
            if (!mUseArgumentBuffers || mDirtyBindGroups[index]) {
                ApplyBindGroup(encoder, index, ToBackend(mBindGroups[index]), dynamicOffsets,
                               pipelineLayout, &pendingBuffers);
            }
        }
        if (!mUseArgumentBuffers) {
            FlushPendingBuffers(encoder, pendingBuffers);
        }

        AfterApply();
    }

    void SetResourceTable(ResourceTable* resourceTable) { mResourceTable = resourceTable; }

  private:
    static constexpr uint32_t kMaxMetalBufferSlots = 31;

    struct PendingStageBuffers {
        std::array<id<MTLBuffer>, kMaxMetalBufferSlots> buffers = {};
        std::array<NSUInteger, kMaxMetalBufferSlots> offsets = {};
        uint32_t bufferChangedMask = 0;
        uint32_t offsetOnlyMask = 0;
    };

    void RecordBufferBinding(PendingStageBuffers* stagePending,
                             SingleShaderStage stage,
                             uint32_t slot,
                             id<MTLBuffer> buffer,
                             NSUInteger offset) {
        DAWN_ASSERT(slot < kMaxMetalBufferSlots);
        if (mBoundBuffers[stage][slot] == buffer) {
            if (mBoundBufferOffsets[stage][slot] == offset) {
                return;
            }
            mBoundBufferOffsets[stage][slot] = offset;
            stagePending->offsets[slot] = offset;
            if ((stagePending->bufferChangedMask & (1u << slot)) == 0) {
                stagePending->offsetOnlyMask |= (1u << slot);
            }
        } else {
            mBoundBuffers[stage][slot] = buffer;
            mBoundBufferOffsets[stage][slot] = offset;
            stagePending->buffers[slot] = buffer;
            stagePending->offsets[slot] = offset;
            stagePending->bufferChangedMask |= (1u << slot);
            stagePending->offsetOnlyMask &= ~(1u << slot);
        }
    }

    template <typename SetOffsetFn, typename SetBuffersFn>
    static void FlushStageBuffers(const PendingStageBuffers& stagePending,
                                  SetOffsetFn&& setOffset,
                                  SetBuffersFn&& setBuffers) {
        uint32_t offsetMask = stagePending.offsetOnlyMask;
        while (offsetMask != 0) {
            uint32_t slot = static_cast<uint32_t>(std::countr_zero(offsetMask));
            setOffset(stagePending.offsets[slot], slot);
            offsetMask &= ~(1u << slot);
        }

        uint32_t bufferMask = stagePending.bufferChangedMask;
        while (bufferMask != 0) {
            uint32_t start = static_cast<uint32_t>(std::countr_zero(bufferMask));
            uint32_t count = static_cast<uint32_t>(std::countr_one(bufferMask >> start));
            setBuffers(&stagePending.buffers[start], &stagePending.offsets[start], start, count);
            uint32_t clearMask = (count >= 32) ? ~0u : (((1u << count) - 1u) << start);
            bufferMask &= ~clearMask;
        }
    }

    static void FlushPendingBuffers(id<MTLRenderCommandEncoder> render,
                                    const PerStage<PendingStageBuffers>& pending) {
        FlushStageBuffers(
            pending[SingleShaderStage::Vertex],
            [render](NSUInteger offset, uint32_t slot) {
                [render setVertexBufferOffset:offset atIndex:slot];
            },
            [render](const id<MTLBuffer>* buffers, const NSUInteger* offsets, uint32_t start,
                     uint32_t count) {
                [render setVertexBuffers:buffers
                                 offsets:offsets
                               withRange:NSMakeRange(start, count)];
            });
        FlushStageBuffers(
            pending[SingleShaderStage::Fragment],
            [render](NSUInteger offset, uint32_t slot) {
                [render setFragmentBufferOffset:offset atIndex:slot];
            },
            [render](const id<MTLBuffer>* buffers, const NSUInteger* offsets, uint32_t start,
                     uint32_t count) {
                [render setFragmentBuffers:buffers
                                   offsets:offsets
                                 withRange:NSMakeRange(start, count)];
            });
    }

    static void FlushPendingBuffers(id<MTLComputeCommandEncoder> compute,
                                    const PerStage<PendingStageBuffers>& pending) {
        FlushStageBuffers(
            pending[SingleShaderStage::Compute],
            [compute](NSUInteger offset, uint32_t slot) {
                [compute setBufferOffset:offset atIndex:slot];
            },
            [compute](const id<MTLBuffer>* buffers, const NSUInteger* offsets, uint32_t start,
                      uint32_t count) {
                [compute setBuffers:buffers offsets:offsets withRange:NSMakeRange(start, count)];
            });
    }

    // Handles a call to SetBindGroup, directing the commands to the correct encoder.
    // There is a single function that takes both encoders to factor code. Other approaches
    // like templates wouldn't work because the name of methods are different between the
    // two encoder types.
    void ApplyBindGroupImpl(
        id<MTLRenderCommandEncoder> render,
        id<MTLComputeCommandEncoder> compute,
        BindGroupIndex index,
        BindGroup* group,
        ityp::span<DynamicOffsetsIndex, const BufferDynamicOffset> dynamicOffsets,
        PipelineLayout* pipelineLayout,
        PerStage<PendingStageBuffers>* pendingBuffers) {
        const auto bindingIndices = mUseArgumentBuffers
                                        ? group->GetLayout()->GetBufferIndices()
                                        : Range(group->GetLayout()->GetBindingCount());
        for (BindingIndex bindingIndex : bindingIndices) {
            const BindingInfo& bindingInfo = group->GetLayout()->GetBindingInfo(bindingIndex);

            bool hasVertStage =
                bindingInfo.visibility & wgpu::ShaderStage::Vertex && render != nullptr;
            bool hasFragStage =
                bindingInfo.visibility & wgpu::ShaderStage::Fragment && render != nullptr;
            bool hasComputeStage =
                bindingInfo.visibility & wgpu::ShaderStage::Compute && compute != nullptr;

            uint32_t vertIndex = 0;
            uint32_t fragIndex = 0;
            uint32_t computeIndex = 0;

            if (hasVertStage) {
                vertIndex = pipelineLayout->GetBindingIndexInfo(
                    SingleShaderStage::Vertex)[index][bindingIndex];
            }
            if (hasFragStage) {
                fragIndex = pipelineLayout->GetBindingIndexInfo(
                    SingleShaderStage::Fragment)[index][bindingIndex];
            }
            if (hasComputeStage) {
                computeIndex = pipelineLayout->GetBindingIndexInfo(
                    SingleShaderStage::Compute)[index][bindingIndex];
            }

            auto HandleTextureBinding = [&]() {
                DAWN_ASSERT(!mUseArgumentBuffers);
                auto textureView = ToBackend(group->GetBindingAsTextureView(bindingIndex));
                id<MTLTexture> texture = textureView->GetMTLTexture();
                if (hasVertStage &&
                    mBoundTextures[SingleShaderStage::Vertex][vertIndex] != texture) {
                    mBoundTextures[SingleShaderStage::Vertex][vertIndex] = texture;
                    [render setVertexTexture:texture atIndex:vertIndex];
                }
                if (hasFragStage &&
                    mBoundTextures[SingleShaderStage::Fragment][fragIndex] != texture) {
                    mBoundTextures[SingleShaderStage::Fragment][fragIndex] = texture;
                    [render setFragmentTexture:texture atIndex:fragIndex];
                }
                if (hasComputeStage &&
                    mBoundTextures[SingleShaderStage::Compute][computeIndex] != texture) {
                    mBoundTextures[SingleShaderStage::Compute][computeIndex] = texture;
                    [compute setTexture:texture atIndex:computeIndex];
                }
            };

            MatchVariant(
                bindingInfo.bindingLayout,
                [&](const BufferBindingInfo& layout) {
                    const BufferBinding& binding = group->GetBindingAsBufferBinding(bindingIndex);
                    ToBackend(binding.buffer)->TrackUsage();

                    if (hasVertStage) {
                        mLengthTracker
                            ->data[SingleShaderStage::Vertex][PerStageBufferIndex{vertIndex}] =
                            checked_cast<BufferBindingSize32>(binding.size);
                        mLengthTracker->dirtyStages |= wgpu::ShaderStage::Vertex;
                    }
                    if (hasFragStage) {
                        mLengthTracker
                            ->data[SingleShaderStage::Fragment][PerStageBufferIndex{fragIndex}] =
                            checked_cast<BufferBindingSize32>(binding.size);
                        mLengthTracker->dirtyStages |= wgpu::ShaderStage::Fragment;
                    }
                    if (hasComputeStage) {
                        mLengthTracker
                            ->data[SingleShaderStage::Compute][PerStageBufferIndex{computeIndex}] =
                            checked_cast<BufferBindingSize32>(binding.size);
                        mLengthTracker->dirtyStages |= wgpu::ShaderStage::Compute;
                    }

                    const id<MTLBuffer> buffer = ToBackend(binding.buffer)->GetMTLBuffer();
                    if (!mUseArgumentBuffers) {
                        NSUInteger offset = binding.offset;
                        if (layout.hasDynamicOffset) {
                            offset += uint32_t{
                                dynamicOffsets[BindingIndexToDynamicOffsetsIndex(bindingIndex)]};
                        }

                        if (hasVertStage) {
                            RecordBufferBinding(&(*pendingBuffers)[SingleShaderStage::Vertex],
                                                SingleShaderStage::Vertex, vertIndex, buffer,
                                                offset);
                        }
                        if (hasFragStage) {
                            RecordBufferBinding(&(*pendingBuffers)[SingleShaderStage::Fragment],
                                                SingleShaderStage::Fragment, fragIndex, buffer,
                                                offset);
                        }
                        if (hasComputeStage) {
                            RecordBufferBinding(&(*pendingBuffers)[SingleShaderStage::Compute],
                                                SingleShaderStage::Compute, computeIndex, buffer,
                                                offset);
                        }
                    }
                },
                [&](const SamplerBindingInfo&) {
                    DAWN_ASSERT(!mUseArgumentBuffers);
                    auto sampler = ToBackend(group->GetBindingAsSampler(bindingIndex));
                    id<MTLSamplerState> samplerState = sampler->GetMTLSamplerState();
                    if (hasVertStage &&
                        mBoundSamplers[SingleShaderStage::Vertex][vertIndex] != samplerState) {
                        mBoundSamplers[SingleShaderStage::Vertex][vertIndex] = samplerState;
                        [render setVertexSamplerState:samplerState atIndex:uint32_t{vertIndex}];
                    }
                    if (hasFragStage &&
                        mBoundSamplers[SingleShaderStage::Fragment][fragIndex] != samplerState) {
                        mBoundSamplers[SingleShaderStage::Fragment][fragIndex] = samplerState;
                        [render setFragmentSamplerState:samplerState atIndex:uint32_t{fragIndex}];
                    }
                    if (hasComputeStage &&
                        mBoundSamplers[SingleShaderStage::Compute][computeIndex] != samplerState) {
                        mBoundSamplers[SingleShaderStage::Compute][computeIndex] = samplerState;
                        [compute setSamplerState:samplerState atIndex:uint32_t{computeIndex}];
                    }
                },
                [&](const StaticSamplerBindingInfo&) {
                    // Static samplers are handled in the frontend.
                    // TODO(crbug.com/dawn/2482): Implement static samplers in the
                    // Metal backend.
                    DAWN_UNREACHABLE();
                },
                [&](const TextureBindingInfo&) { HandleTextureBinding(); },
                [&](const StorageTextureBindingInfo& info) { HandleTextureBinding(); },
                [&](const TexelBufferBindingInfo&) {
                    // Metal does not support texel buffers.
                    // TODO(crbug/382544164): Prototype texel buffer feature
                    DAWN_UNREACHABLE();
                },
                [](const InputAttachmentBindingInfo&) { DAWN_UNREACHABLE(); },
                [](const ExternalTextureBindingInfo&) { DAWN_UNREACHABLE(); });
        }

        if (mUseArgumentBuffers) {
            MetalBufferIndex argumentBufferIdx = BindGroupIndexToArgumentBufferIndex(index);

            if (render) {
                group->UseTextureViews(render);
                [render setVertexBuffer:*(group->GetArgumentBuffer())
                                 offset:0
                                atIndex:uint32_t{argumentBufferIdx}];

                [render setFragmentBuffer:*(group->GetArgumentBuffer())
                                   offset:0
                                  atIndex:uint32_t{argumentBufferIdx}];
            } else {
                DAWN_ASSERT(compute != nullptr);

                group->UseTextureViews(compute);
                [compute setBuffer:*(group->GetArgumentBuffer())
                            offset:0
                           atIndex:uint32_t{argumentBufferIdx}];
            }
        }
    }

    template <typename... Args>
    void ApplyBindGroup(id<MTLRenderCommandEncoder> encoder, Args&&... args) {
        ApplyBindGroupImpl(encoder, nullptr, std::forward<Args&&>(args)...);
    }

    template <typename... Args>
    void ApplyBindGroup(id<MTLComputeCommandEncoder> encoder, Args&&... args) {
        ApplyBindGroupImpl(nullptr, encoder, std::forward<Args&&>(args)...);
    }

    void ApplyResourceTableImpl(id<MTLRenderCommandEncoder> render,
                                id<MTLComputeCommandEncoder> compute) {
        Buffer* metadataBuffer = ToBackend(mResourceTable->GetMetadataBuffer());
        auto scopedUseMetadataBuffer = metadataBuffer->UseInternal();
        metadataBuffer->TrackUsage();

        id<MTLBuffer> mtlMetadataBuffer = metadataBuffer->GetMTLBuffer();
        id<MTLBuffer> mtlArgBuffer = mResourceTable->GetArgBuffer();

        if (render != nullptr) {
            [render setVertexBuffer:mtlArgBuffer
                             offset:0
                            atIndex:uint32_t{kResourceTableBindingSlot}];
            [render setFragmentBuffer:mtlArgBuffer
                               offset:0
                              atIndex:uint32_t{kResourceTableBindingSlot}];

            [render setVertexBuffer:mtlMetadataBuffer
                             offset:0
                            atIndex:uint32_t{kResourceTableStorageSlot}];
            [render setFragmentBuffer:mtlMetadataBuffer
                               offset:0
                              atIndex:uint32_t{kResourceTableStorageSlot}];
        } else if (compute != nullptr) {
            [compute setBuffer:mtlArgBuffer offset:0 atIndex:uint32_t{kResourceTableBindingSlot}];
            [compute setBuffer:mtlMetadataBuffer
                        offset:0
                       atIndex:uint32_t{kResourceTableStorageSlot}];
        } else {
            DAWN_UNREACHABLE();
        }
    }

    void ApplyResourceTable(id<MTLRenderCommandEncoder> encoder) {
        ApplyResourceTableImpl(encoder, nullptr);
    }

    void ApplyResourceTable(id<MTLComputeCommandEncoder> encoder) {
        ApplyResourceTableImpl(nullptr, encoder);
    }

    raw_ptr<StorageBufferLengthTracker> mLengthTracker;

    // Keep track of current buffer, texture and sampler bindings to minimize state changes even
    // when bind groups are dirtied. If an entry is set here, it will be kept alive by the command
    // buffer's resource usage tracking until recording finishes.
    PerStage<std::array<id<MTLBuffer>, kMaxMetalBufferSlots>> mBoundBuffers = {};
    PerStage<std::array<NSUInteger, kMaxMetalBufferSlots>> mBoundBufferOffsets = {};
    PerStage<absl::flat_hash_map<uint32_t, id<MTLTexture>>> mBoundTextures;
    PerStage<absl::flat_hash_map<uint32_t, id<MTLSamplerState>>> mBoundSamplers;

    bool mUseArgumentBuffers = false;

    raw_ptr<ResourceTable> mResourceTable = nullptr;
    raw_ptr<ResourceTable> mLastAppliedResourceTable = nullptr;
};

}  // namespace dawn::native::metal

#endif  // SRC_DAWN_NATIVE_METAL_BINDGROUPTRACKERMTL_H_
