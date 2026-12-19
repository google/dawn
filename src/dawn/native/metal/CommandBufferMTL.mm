// Copyright 2017 The Dawn & Tint Authors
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

#include "src/dawn/native/metal/CommandBufferMTL.h"

#include <tint/tint.h>

#include "absl/container/flat_hash_map.h"
#include "partition_alloc/pointers/raw_ptr.h"
#include "src/dawn/common/Range.h"
#include "src/dawn/native/CommandEncoder.h"
#include "src/dawn/native/Commands.h"
#include "src/dawn/native/DynamicUploader.h"
#include "src/dawn/native/ExternalTexture.h"
#include "src/dawn/native/PassResourceUsage.h"
#include "src/dawn/native/Queue.h"
#include "src/dawn/native/RenderBundle.h"
#include "src/dawn/native/metal/BindGroupLayoutMTL.h"
#include "src/dawn/native/metal/BindGroupMTL.h"
#include "src/dawn/native/metal/BindGroupTrackerMTL.h"
#include "src/dawn/native/metal/BufferMTL.h"
#include "src/dawn/native/metal/ComputePipelineMTL.h"
#include "src/dawn/native/metal/DeviceMTL.h"
#include "src/dawn/native/metal/ImmediatesLayoutMTL.h"
#include "src/dawn/native/metal/ImmediatesTrackerMTL.h"
#include "src/dawn/native/metal/PipelineLayoutMTL.h"
#include "src/dawn/native/metal/QuerySetMTL.h"
#include "src/dawn/native/metal/RenderPipelineMTL.h"
#include "src/dawn/native/metal/ResourceTableMTL.h"
#include "src/dawn/native/metal/SamplerMTL.h"
#include "src/dawn/native/metal/StorageBufferLengthTrackerMTL.h"
#include "src/dawn/native/metal/TextureMTL.h"
#include "src/dawn/native/metal/UtilsMetal.h"
#include "src/utils/assert.h"
#include "src/utils/compiler.h"

namespace dawn::native::metal {

namespace {

MTLIndexType MTLIndexFormat(wgpu::IndexFormat format) {
    switch (format) {
        case wgpu::IndexFormat::Uint16:
            return MTLIndexTypeUInt16;
        case wgpu::IndexFormat::Uint32:
            return MTLIndexTypeUInt32;
        case wgpu::IndexFormat::Undefined:
            DAWN_UNREACHABLE();
    }
}

NSRef<NSString> NextNSString(CommandIterator* iter, size_t length) {
    std::string_view s = NextNullTerminatedString(iter, length);
    return AcquireNSRef([[NSString alloc] initWithBytes:s.data()
                                                 length:s.length()
                                               encoding:NSUTF8StringEncoding]);
}

template <typename PassDescriptor>
class SampleBufferAttachment {
  public:
    void SetSampleBuffer(PassDescriptor* descriptor, id<MTLCounterSampleBuffer> sampleBuffer);

    void SetStartSampleIndex(PassDescriptor* descriptor, NSUInteger sampleIndex);
    void SetEndSampleIndex(PassDescriptor* descriptor, NSUInteger sampleIndex);

  private:
    // Initialized to the maximum value, in order to start from 0 after the first increment.
    NSUInteger attachmentIndex = NSUIntegerMax;
    // TODO(dawn:1473): The maximum of sampleBufferAttachments depends on the length of MTLDevice's
    // counterSets, but Metal does not match the allowed maximum of sampleBufferAttachments with the
    // length of counterSets on AGX family. Hardcode as a constant and check this whenever Metal
    // could get the matched value.
    static constexpr NSUInteger kMaxSampleBufferAttachments = 4;
};

template <typename PassDescriptor>
void SampleBufferAttachment<PassDescriptor>::SetSampleBuffer(
    PassDescriptor* descriptor,
    id<MTLCounterSampleBuffer> sampleBuffer) {
    attachmentIndex++;
    DAWN_ASSERT(attachmentIndex < kMaxSampleBufferAttachments);
    descriptor.sampleBufferAttachments[attachmentIndex].sampleBuffer = sampleBuffer;
}

// Must be called after SetSampleBuffer
template <>
void SampleBufferAttachment<MTLRenderPassDescriptor>::SetStartSampleIndex(
    MTLRenderPassDescriptor* descriptor,
    NSUInteger sampleIndex) {
    DAWN_ASSERT(attachmentIndex < kMaxSampleBufferAttachments);
    descriptor.sampleBufferAttachments[attachmentIndex].startOfVertexSampleIndex = sampleIndex;
}

// Must be called after SetSampleBuffer
template <>
void SampleBufferAttachment<MTLRenderPassDescriptor>::SetEndSampleIndex(
    MTLRenderPassDescriptor* descriptor,
    NSUInteger sampleIndex) {
    DAWN_ASSERT(attachmentIndex < kMaxSampleBufferAttachments);
    descriptor.sampleBufferAttachments[attachmentIndex].endOfFragmentSampleIndex = sampleIndex;
}

// Must be called after SetSampleBuffer
template <>
void SampleBufferAttachment<MTLComputePassDescriptor>::SetStartSampleIndex(
    MTLComputePassDescriptor* descriptor,
    NSUInteger sampleIndex) {
    DAWN_ASSERT(attachmentIndex < kMaxSampleBufferAttachments);
    descriptor.sampleBufferAttachments[attachmentIndex].startOfEncoderSampleIndex = sampleIndex;
}

// Must be called after SetSampleBuffer
template <>
void SampleBufferAttachment<MTLComputePassDescriptor>::SetEndSampleIndex(
    MTLComputePassDescriptor* descriptor,
    NSUInteger sampleIndex) {
    // TODO(dawn:1473): Use MTLComputePassSampleBuffers or query method instead of the magic number
    // 4 when Metal could get the maximum of sampleBufferAttachments on compute pass
    DAWN_ASSERT(attachmentIndex < kMaxSampleBufferAttachments);
    descriptor.sampleBufferAttachments[attachmentIndex].endOfEncoderSampleIndex = sampleIndex;
}

template <typename PassDescriptor, typename BeginPass>
void SetSampleBufferAttachments(PassDescriptor* descriptor, BeginPass* cmd) {
    QuerySetBase* querySet = cmd->timestampWrites.querySet.Get();
    if (querySet == nullptr) {
        return;
    }
    QuerySet* querySetMTL = ToBackend(querySet);
    SampleBufferAttachment<PassDescriptor> sampleBufferAttachment;
    sampleBufferAttachment.SetSampleBuffer(descriptor, querySetMTL->GetCounterSampleBuffer());

    QueryIndex beginningOfPassWriteIndex = cmd->timestampWrites.beginningOfPassWriteIndex;
    sampleBufferAttachment.SetStartSampleIndex(
        descriptor, beginningOfPassWriteIndex != kQuerySetIndexUndefinedTyped
                        ? NSUInteger{querySetMTL->GetSampleIndex(beginningOfPassWriteIndex)}
                        : MTLCounterDontSample);

    QueryIndex endOfPassWriteIndex = cmd->timestampWrites.endOfPassWriteIndex;
    sampleBufferAttachment.SetEndSampleIndex(
        descriptor, endOfPassWriteIndex != kQuerySetIndexUndefinedTyped
                        ? NSUInteger{querySetMTL->GetSampleIndex(endOfPassWriteIndex)}
                        : MTLCounterDontSample);
}

NSRef<MTLComputePassDescriptor> CreateMTLComputePassDescriptor(BeginComputePassCmd* computePass) {
    // Note that this creates a descriptor that's autoreleased so we don't use AcquireNSRef
    NSRef<MTLComputePassDescriptor> descriptorRef =
        [MTLComputePassDescriptor computePassDescriptor];
    MTLComputePassDescriptor* descriptor = descriptorRef.Get();
    // MTLDispatchTypeSerial is the same dispatch type as the deafult MTLComputeCommandEncoder.
    // MTLDispatchTypeConcurrent requires memory barriers to ensure multiple commands synchronize
    // access to the same resources, which we may support it later. See crbug.com/425987598
    descriptor.dispatchType = MTLDispatchTypeSerial;

    SetSampleBufferAttachments(descriptor, computePass);

    return descriptorRef;
}

NSRef<MTLRenderPassDescriptor> CreateMTLRenderPassDescriptor(
    const Device* device,
    BeginRenderPassCmd* renderPass,
    bool useCounterSamplingAtStageBoundary) {
    // Note that this creates a descriptor that's autoreleased so we don't use AcquireNSRef
    NSRef<MTLRenderPassDescriptor> descriptorRef = [MTLRenderPassDescriptor renderPassDescriptor];
    MTLRenderPassDescriptor* descriptor = descriptorRef.Get();

    for (auto attachment : renderPass->attachmentState->GetColorAttachmentsMask()) {
        uint8_t i = static_cast<uint8_t>(attachment);
        auto& attachmentInfo = renderPass->colorAttachments[attachment];

        switch (attachmentInfo.loadOp) {
            case wgpu::LoadOp::Clear:
                descriptor.colorAttachments[i].loadAction = MTLLoadActionClear;
                descriptor.colorAttachments[i].clearColor =
                    MTLClearColorMake(attachmentInfo.clearColor.r, attachmentInfo.clearColor.g,
                                      attachmentInfo.clearColor.b, attachmentInfo.clearColor.a);
                break;

            case wgpu::LoadOp::Load:
                descriptor.colorAttachments[i].loadAction = MTLLoadActionLoad;
                break;

            case wgpu::LoadOp::ExpandResolveTexture:
                // The loading of resolve texture -> MSAA attachment is inserted at the beginning of
                // the render pass. We don't care about the intial value of the MSAA attachment.
                descriptor.colorAttachments[i].loadAction = MTLLoadActionDontCare;
                break;

            case wgpu::LoadOp::Undefined:
                DAWN_UNREACHABLE();
                break;
        }

        auto colorAttachment = ToBackend(attachmentInfo.view)->GetAttachmentInfo();
        descriptor.colorAttachments[i].texture = colorAttachment.texture.Get();
        descriptor.colorAttachments[i].level = colorAttachment.baseMipLevel;
        descriptor.colorAttachments[i].slice = colorAttachment.baseArrayLayer;
        // We'd validated that depthSlice must be undefined and set to 0 for 2d texture views.
        descriptor.colorAttachments[i].depthPlane = attachmentInfo.depthSlice;

        bool hasResolveTarget = attachmentInfo.resolveTarget != nullptr;
        if (hasResolveTarget) {
            auto resolveAttachment = ToBackend(attachmentInfo.resolveTarget)->GetAttachmentInfo();
            descriptor.colorAttachments[i].resolveTexture = resolveAttachment.texture.Get();
            descriptor.colorAttachments[i].resolveLevel = resolveAttachment.baseMipLevel;
            descriptor.colorAttachments[i].resolveSlice = resolveAttachment.baseArrayLayer;

            switch (attachmentInfo.storeOp) {
                case wgpu::StoreOp::Store:
                    descriptor.colorAttachments[i].storeAction =
                        MTLStoreActionStoreAndMultisampleResolve;
                    break;
                case wgpu::StoreOp::Discard:
                    descriptor.colorAttachments[i].storeAction = MTLStoreActionMultisampleResolve;
                    break;
                case wgpu::StoreOp::Undefined:
                    DAWN_UNREACHABLE();
                    break;
            }
        } else {
            switch (attachmentInfo.storeOp) {
                case wgpu::StoreOp::Store:
                    descriptor.colorAttachments[i].storeAction = MTLStoreActionStore;
                    break;
                case wgpu::StoreOp::Discard:
                    descriptor.colorAttachments[i].storeAction = MTLStoreActionDontCare;
                    break;
                case wgpu::StoreOp::Undefined:
                    DAWN_UNREACHABLE();
                    break;
            }
        }
    }

    if (renderPass->attachmentState->HasDepthStencilAttachment()) {
        auto& attachmentInfo = renderPass->depthStencilAttachment;

        auto depthStencilAttachment = ToBackend(attachmentInfo.view)->GetAttachmentInfo();
        const Format& format = attachmentInfo.view->GetFormat();

        if (format.HasDepth()) {
            descriptor.depthAttachment.texture = depthStencilAttachment.texture.Get();
            descriptor.depthAttachment.level = depthStencilAttachment.baseMipLevel;
            descriptor.depthAttachment.slice = depthStencilAttachment.baseArrayLayer;

            switch (attachmentInfo.depthStoreOp) {
                case wgpu::StoreOp::Store:
                    descriptor.depthAttachment.storeAction = MTLStoreActionStore;
                    break;

                case wgpu::StoreOp::Discard:
                    descriptor.depthAttachment.storeAction = MTLStoreActionDontCare;
                    break;

                case wgpu::StoreOp::Undefined:
                    DAWN_UNREACHABLE();
                    break;
            }

            switch (attachmentInfo.depthLoadOp) {
                case wgpu::LoadOp::Clear:
                    descriptor.depthAttachment.loadAction = MTLLoadActionClear;
                    descriptor.depthAttachment.clearDepth = double{attachmentInfo.clearDepth};
                    break;

                case wgpu::LoadOp::Load:
                    descriptor.depthAttachment.loadAction = MTLLoadActionLoad;
                    break;

                case wgpu::LoadOp::ExpandResolveTexture:
                case wgpu::LoadOp::Undefined:
                    DAWN_UNREACHABLE();
                    break;
            }
        }

        if (format.HasStencil()) {
            descriptor.stencilAttachment.texture = depthStencilAttachment.texture.Get();
            descriptor.stencilAttachment.level = depthStencilAttachment.baseMipLevel;
            descriptor.stencilAttachment.slice = depthStencilAttachment.baseArrayLayer;

            switch (attachmentInfo.stencilStoreOp) {
                case wgpu::StoreOp::Store:
                    descriptor.stencilAttachment.storeAction = MTLStoreActionStore;
                    break;

                case wgpu::StoreOp::Discard:
                    descriptor.stencilAttachment.storeAction = MTLStoreActionDontCare;
                    break;

                case wgpu::StoreOp::Undefined:
                    DAWN_UNREACHABLE();
                    break;
            }

            switch (attachmentInfo.stencilLoadOp) {
                case wgpu::LoadOp::Clear:
                    descriptor.stencilAttachment.loadAction = MTLLoadActionClear;
                    descriptor.stencilAttachment.clearStencil = attachmentInfo.clearStencil;
                    break;

                case wgpu::LoadOp::Load:
                    descriptor.stencilAttachment.loadAction = MTLLoadActionLoad;
                    break;

                case wgpu::LoadOp::ExpandResolveTexture:
                case wgpu::LoadOp::Undefined:
                    DAWN_UNREACHABLE();
                    break;
            }
        }
    }

    if (renderPass->occlusionQuerySet.Get() != nullptr) {
        descriptor.visibilityResultBuffer =
            ToBackend(renderPass->occlusionQuerySet.Get())->GetVisibilityBuffer();
    }

    if (useCounterSamplingAtStageBoundary) {
        SetSampleBufferAttachments(descriptor, renderPass);
    }

    if (renderPass->attachmentState->HasPixelLocalStorage()) {
        const std::vector<wgpu::TextureFormat>& storageAttachmentSlots =
            renderPass->attachmentState->GetStorageAttachmentSlots();
        std::vector<ColorAttachmentIndex> storageAttachmentPacking =
            renderPass->attachmentState->ComputeStorageAttachmentPackingInColorAttachments();

        for (size_t attachment = 0; attachment < storageAttachmentSlots.size(); attachment++) {
            uint8_t i = static_cast<uint8_t>(storageAttachmentPacking[attachment]);
            MTLRenderPassColorAttachmentDescriptor* mtlAttachment = descriptor.colorAttachments[i];

            // For implicit pixel local storage slots use transient memoryless textures.
            if (storageAttachmentSlots[attachment] == wgpu::TextureFormat::Undefined) {
                NSRef<MTLTextureDescriptor> texDescRef = AcquireNSRef([MTLTextureDescriptor new]);
                MTLTextureDescriptor* texDesc = texDescRef.Get();
                texDesc.textureType = MTLTextureType2D;
                texDesc.width = renderPass->width;
                texDesc.height = renderPass->height;
                texDesc.usage = MTLTextureUsageRenderTarget;
                texDesc.storageMode = MTLStorageModeMemoryless;

                texDesc.pixelFormat =
                    MetalPixelFormat(device, RenderPipelineBase::kImplicitPLSSlotFormat);

                NSPRef<id<MTLTexture>> implicitAttachment =
                    AcquireNSPRef([device->GetMTLDevice() newTextureWithDescriptor:texDesc]);

                mtlAttachment.loadAction = MTLLoadActionClear;
                mtlAttachment.clearColor = MTLClearColorMake(0, 0, 0, 0);
                mtlAttachment.storeAction = MTLStoreActionDontCare;
                mtlAttachment.texture = *implicitAttachment;
                continue;
            }

            auto& attachmentInfo = renderPass->storageAttachments[attachment];

            switch (attachmentInfo.loadOp) {
                case wgpu::LoadOp::Clear:
                    mtlAttachment.loadAction = MTLLoadActionClear;
                    mtlAttachment.clearColor =
                        MTLClearColorMake(attachmentInfo.clearColor.r, attachmentInfo.clearColor.g,
                                          attachmentInfo.clearColor.b, attachmentInfo.clearColor.a);
                    break;

                case wgpu::LoadOp::Load:
                    mtlAttachment.loadAction = MTLLoadActionLoad;
                    break;

                case wgpu::LoadOp::ExpandResolveTexture:
                    // The loading of resolve texture -> MSAA attachment is inserted at the
                    // beginning of the render pass. We don't care about the intial value of the
                    // MSAA attachment.
                    mtlAttachment.loadAction = MTLLoadActionDontCare;
                    break;

                case wgpu::LoadOp::Undefined:
                    DAWN_UNREACHABLE();
                    break;
            }

            switch (attachmentInfo.storeOp) {
                case wgpu::StoreOp::Store:
                    mtlAttachment.storeAction = MTLStoreActionStore;
                    break;
                case wgpu::StoreOp::Discard:
                    mtlAttachment.storeAction = MTLStoreActionDontCare;
                    break;
                case wgpu::StoreOp::Undefined:
                    DAWN_UNREACHABLE();
                    break;
            }

            auto storageAttachment = ToBackend(attachmentInfo.storage)->GetAttachmentInfo();
            mtlAttachment.texture = storageAttachment.texture.Get();
            mtlAttachment.level = storageAttachment.baseMipLevel;
            mtlAttachment.slice = storageAttachment.baseArrayLayer;
        }
    }

    return descriptorRef;
}

void EncodeEmptyBlitEncoderForWriteTimestamp(Device* device,
                                             CommandRecordingContext* commandContext,
                                             WriteTimestampCmd* cmd) {
    commandContext->EndBlit();

    auto scopedDescriptor = AcquireNSRef([[MTLBlitPassDescriptor alloc] init]);
    MTLBlitPassDescriptor* descriptor = scopedDescriptor.Get();
    if (cmd->querySet.Get() != nullptr) {
        QuerySet* querySet = ToBackend(cmd->querySet.Get());
        descriptor.sampleBufferAttachments[0].sampleBuffer = querySet->GetCounterSampleBuffer();
        // A macOS 26 Apple GPU driver bug causes kIOGPUCommandBufferCallbackErrorOutOfMemory
        // when doing a blit pass with no timestamps followed by a blit pass with only an end
        // timestamp (crbug.com/448394568). Use a start timestamp here to avoid that.
        descriptor.sampleBufferAttachments[0].startOfEncoderSampleIndex =
            NSUInteger(querySet->GetSampleIndex(cmd->queryIndex));
        descriptor.sampleBufferAttachments[0].endOfEncoderSampleIndex = MTLCounterDontSample;

        id<MTLBlitCommandEncoder> blit = commandContext->BeginBlit(descriptor);
        if (device->IsToggleEnabled(Toggle::MetalUseMockBlitEncoderForWriteTimestamp)) {
            [blit fillBuffer:device->GetMockBlitMtlBuffer() range:NSMakeRange(0, 1) value:0];
        }
        commandContext->EndBlit();
    }
}

}  // anonymous namespace

void RecordCopyBufferToTexture(CommandRecordingContext* commandContext,
                               id<MTLBuffer> mtlBuffer,
                               uint64_t bufferSize,
                               uint64_t offset,
                               BlockCount blocksPerRow,
                               BlockCount rowsPerImage,
                               Texture* texture,
                               uint32_t mipLevel,
                               const BlockOrigin3D& origin,
                               Aspect aspect,
                               const BlockExtent3D& copySize) {
    TextureBufferCopySplit splitCopies =
        ComputeTextureBufferCopySplit(texture, mipLevel, origin, copySize, bufferSize, offset,
                                      blocksPerRow, rowsPerImage, aspect);

    MTLBlitOption blitOption = texture->ComputeMTLBlitOption(aspect);

    for (const auto& copyInfo : splitCopies) {
        uint64_t bufferOffset = copyInfo.bufferOffset;
        switch (texture->GetDimension()) {
            case wgpu::TextureDimension::Undefined:
                DAWN_UNREACHABLE();
            case wgpu::TextureDimension::e1D: {
                [commandContext->EnsureBlit() copyFromBuffer:mtlBuffer
                                                sourceOffset:bufferOffset
                                           sourceBytesPerRow:copyInfo.bytesPerRow
                                         sourceBytesPerImage:copyInfo.bytesPerImage
                                                  sourceSize:ToMTLSize(copyInfo.copyExtent)
                                                   toTexture:texture->GetMTLTexture(aspect)
                                            destinationSlice:0
                                            destinationLevel:mipLevel
                                           destinationOrigin:ToMTLOrigin(copyInfo.textureOrigin)
                                                     options:blitOption];
                break;
            }
            case wgpu::TextureDimension::e2D: {
                const MTLOrigin textureOrigin = ToMTLOrigin(
                    {copyInfo.textureOrigin.x, copyInfo.textureOrigin.y, TexelCount(0u)});
                const MTLSize copyExtent = ToMTLSize(
                    {copyInfo.copyExtent.width, copyInfo.copyExtent.height, TexelCount(1u)});

                for (TexelCount z = copyInfo.textureOrigin.z;
                     z < copyInfo.textureOrigin.z + copyInfo.copyExtent.depthOrArrayLayers; ++z) {
                    [commandContext->EnsureBlit() copyFromBuffer:mtlBuffer
                                                    sourceOffset:bufferOffset
                                               sourceBytesPerRow:copyInfo.bytesPerRow
                                             sourceBytesPerImage:copyInfo.bytesPerImage
                                                      sourceSize:copyExtent
                                                       toTexture:texture->GetMTLTexture(aspect)
                                                destinationSlice:dchecked_cast<uint32_t>(z)
                                                destinationLevel:mipLevel
                                               destinationOrigin:textureOrigin
                                                         options:blitOption];
                    bufferOffset += copyInfo.bytesPerImage;
                }
                break;
            }
            case wgpu::TextureDimension::e3D: {
                [commandContext->EnsureBlit() copyFromBuffer:mtlBuffer
                                                sourceOffset:bufferOffset
                                           sourceBytesPerRow:copyInfo.bytesPerRow
                                         sourceBytesPerImage:copyInfo.bytesPerImage
                                                  sourceSize:ToMTLSize(copyInfo.copyExtent)
                                                   toTexture:texture->GetMTLTexture(aspect)
                                            destinationSlice:0
                                            destinationLevel:mipLevel
                                           destinationOrigin:ToMTLOrigin(copyInfo.textureOrigin)
                                                     options:blitOption];
                break;
            }
        }
    }
}

// static
Ref<CommandBuffer> CommandBuffer::Create(CommandEncoder* encoder,
                                         const CommandBufferDescriptor* descriptor) {
    return AcquireRef(new CommandBuffer(encoder, descriptor));
}

CommandBuffer::CommandBuffer(CommandEncoder* enc, const CommandBufferDescriptor* desc)
    : CommandBufferBase(enc, desc) {}

CommandBuffer::~CommandBuffer() = default;

MaybeError CommandBuffer::LazyClearSyncScope(const SyncScopeResourceUsage& scope,
                                             CommandRecordingContext* commandContext) {
    for (size_t i = 0; i < scope.textures.size(); ++i) {
        Texture* texture = ToBackend(scope.textures[i]);

        // Clear subresources that are not attachments. Attachments will be cleared in
        // RecordBeginRenderPass by setting the loadop to clear when the texture subresource
        // has not been initialized before the render pass.
        DAWN_TRY(scope.textureSyncInfos[i].Iterate(
            [&](const SubresourceRange& range, const TextureSyncInfo& syncInfo) -> MaybeError {
                if (syncInfo.usage & ~(wgpu::TextureUsage::RenderAttachment |
                                       wgpu::TextureUsage::StorageAttachment)) {
                    DAWN_TRY(texture->EnsureSubresourceContentInitialized(commandContext, range));
                }
                return {};
            }));
    }
    for (BufferBase* bufferBase : scope.buffers) {
        ToBackend(bufferBase)->EnsureDataInitialized(commandContext);
    }
    return {};
}

MaybeError CommandBuffer::RecordCommands(CommandRecordingContext* commandContext) {
    PassIndex nextComputePassNumber{0u};
    PassIndex nextRenderPassNumber{0u};

    Command type;
    while (mCommands.NextCommandId(&type)) {
        switch (type) {
            case Command::BeginComputePass: {
                BeginComputePassCmd* cmd = mCommands.NextCommand<BeginComputePassCmd>();
                std::string_view label = NextNullTerminatedString(&mCommands, cmd->labelLength);
                DAWN_TRY(
                    RecordBeginComputePass(commandContext, cmd, label, &nextComputePassNumber));
                break;
            }
            case Command::BeginRenderPass: {
                BeginRenderPassCmd* cmd = mCommands.NextCommand<BeginRenderPassCmd>();
                std::string_view label = NextNullTerminatedString(&mCommands, cmd->labelLength);
                DAWN_TRY(RecordBeginRenderPass(commandContext, cmd, label, &nextRenderPassNumber));
                break;
            }
            case Command::CopyBufferToBuffer: {
                RecordCopyBufferToBuffer(commandContext,
                                         mCommands.NextCommand<CopyBufferToBufferCmd>());
                break;
            }
            case Command::CopyBufferToTexture: {
                DAWN_TRY(RecordCopyBufferToTexture(
                    commandContext, mCommands.NextCommand<CopyBufferToTextureCmd>()));
                break;
            }
            case Command::CopyTextureToBuffer: {
                DAWN_TRY(RecordCopyTextureToBuffer(
                    commandContext, mCommands.NextCommand<CopyTextureToBufferCmd>()));
                break;
            }
            case Command::CopyTextureToTexture: {
                DAWN_TRY(RecordCopyTextureToTexture(
                    commandContext, mCommands.NextCommand<CopyTextureToTextureCmd>()));
                break;
            }
            case Command::ClearBuffer: {
                RecordClearBuffer(commandContext, mCommands.NextCommand<ClearBufferCmd>());
                break;
            }
            case Command::ResolveQuerySet: {
                DAWN_TRY(RecordResolveQuerySet(commandContext,
                                               mCommands.NextCommand<ResolveQuerySetCmd>()));
                break;
            }
            case Command::WriteTimestamp: {
                RecordWriteTimestamp(commandContext, mCommands.NextCommand<WriteTimestampCmd>());
                break;
            }
            case Command::InsertDebugMarker: {
                // MTLCommandBuffer does not implement InsertDebugMarker
                SkipCommand(&mCommands, type);
                break;
            }
            case Command::PopDebugGroup: {
                mCommands.NextCommand<PopDebugGroupCmd>();
                [commandContext->GetCommands() popDebugGroup];
                break;
            }
            case Command::PushDebugGroup: {
                PushDebugGroupCmd* cmd = mCommands.NextCommand<PushDebugGroupCmd>();
                NSRef<NSString> label = NextNSString(&mCommands, cmd->length);
                [commandContext->GetCommands() pushDebugGroup:label.Get()];
                break;
            }
            case Command::WriteBuffer: {
                DAWN_TRY(
                    RecordWriteBuffer(commandContext, mCommands.NextCommand<WriteBufferCmd>()));
                break;
            }
            case Command::SetResourceUsage: {
                SetResourceUsageCmd* cmd = mCommands.NextCommand<SetResourceUsageCmd>();
                UsageBindingResource resource{
                    .buffer = cmd->buffer.Get(),
                    .texture = cmd->texture.Get(),
                };
                cmd->table->SetResourceUsage(&resource, cmd->usage);
                break;
            }
            default: {
                DAWN_UNREACHABLE();
            }
        }
    }

    commandContext->EndBlit();

    return {};
}

MaybeError CommandBuffer::RecordBeginComputePass(CommandRecordingContext* commandContext,
                                                 BeginComputePassCmd* cmd,
                                                 std::string_view passLabel,
                                                 PassIndex* nextComputePassNumber) {
    const ComputePassResourceUsage& resourceUsage =
        GetResourceUsages().computePasses[*nextComputePassNumber];
    for (TextureBase* texture : resourceUsage.referencedTextures) {
        ToBackend(texture)->SynchronizeTextureBeforeUse(commandContext);
    }

    for (const SyncScopeResourceUsage& scope : resourceUsage.dispatchUsages) {
        DAWN_TRY(LazyClearSyncScope(scope, commandContext));
    }
    // A macOS 26 Apple GPU driver bug causes kIOGPUCommandBufferCallbackErrorOutOfMemory
    // when doing a compute pass with no timestamps followed by a compute pass with only an end
    // timestamp (crbug.com/448394568). Insert an empty blit encoder here so that can't happen.
    if (ToBackend(GetDevice())->UseCounterSamplingAtStageBoundary() &&
        cmd->timestampWrites.querySet.Get() != nullptr &&
        cmd->timestampWrites.beginningOfPassWriteIndex == kQuerySetIndexUndefinedTyped &&
        cmd->timestampWrites.endOfPassWriteIndex != kQuerySetIndexUndefinedTyped) {
        commandContext->EnsureBlit();
    }
    commandContext->EndBlit();

    DAWN_TRY(RecordComputePass(commandContext, cmd, passLabel, resourceUsage));

    (*nextComputePassNumber)++;
    return {};
}

MaybeError CommandBuffer::RecordComputePass(CommandRecordingContext* commandContext,
                                            BeginComputePassCmd* computePassCmd,
                                            std::string_view passLabel,
                                            const ComputePassResourceUsage& resourceUsage) {
    uint64_t currentDispatch = 0;
    ComputePipeline* lastPipeline = nullptr;
    StorageBufferLengthTracker storageBufferLengths{GetDevice()};
    BindGroupTracker bindGroups(&storageBufferLengths,
                                GetDevice()->IsToggleEnabled(Toggle::MetalUseArgumentBuffers));

    id<MTLComputeCommandEncoder> encoder;

    // When counter sampling is supported at stage boundary, begin a configurable compute pass
    // encoder which is supported since macOS 11.0+ and iOS 14.0+ and set timestamp writes to
    // compute pass descriptor, otherwise begin a default compute pass encoder, and simulate
    // timestamp writes using sampleCountersInBuffer API at the beginning and end of compute
    // pass.
    if (ToBackend(GetDevice())->UseCounterSamplingAtStageBoundary()) {
        NSRef<MTLComputePassDescriptor> descriptor = CreateMTLComputePassDescriptor(computePassCmd);
        encoder = commandContext->BeginCompute(descriptor.Get());

    } else {
        encoder = commandContext->BeginCompute();

        if (computePassCmd->timestampWrites.beginningOfPassWriteIndex !=
            kQuerySetIndexUndefinedTyped) {
            DAWN_ASSERT(ToBackend(GetDevice())->UseCounterSamplingAtCommandBoundary());

            QuerySet* querySet = ToBackend(computePassCmd->timestampWrites.querySet.Get());
            [encoder sampleCountersInBuffer:querySet->GetCounterSampleBuffer()
                              atSampleIndex:NSUInteger(querySet->GetSampleIndex(
                                                computePassCmd->timestampWrites
                                                    .beginningOfPassWriteIndex))
                                withBarrier:YES];
        }
    }
    SetDebugName(GetDevice(), encoder, "Dawn_ComputePassEncoder", passLabel);

    Command type;
    ImmediateTracker<ComputeImmediatesTracker, id<MTLComputeCommandEncoder>> immediates = {};
    while (mCommands.NextCommandId(&type)) {
        switch (type) {
            case Command::EndComputePass: {
                mCommands.NextCommand<EndComputePassCmd>();

                // Simulate timestamp write at the end of render pass if it does not support
                // counter sampling at stage boundary.
                if (ToBackend(GetDevice())->UseCounterSamplingAtCommandBoundary() &&
                    computePassCmd->timestampWrites.endOfPassWriteIndex !=
                        kQuerySetIndexUndefinedTyped) {
                    DAWN_ASSERT(!ToBackend(GetDevice())->UseCounterSamplingAtStageBoundary());

                    QuerySet* querySet = ToBackend(computePassCmd->timestampWrites.querySet.Get());
                    [encoder sampleCountersInBuffer:querySet->GetCounterSampleBuffer()
                                      atSampleIndex:NSUInteger(querySet->GetSampleIndex(
                                                        computePassCmd->timestampWrites
                                                            .endOfPassWriteIndex))
                                        withBarrier:YES];
                }
                UpdateQueryAvailability(computePassCmd->timestampWrites);

                commandContext->EndCompute();
                return {};
            }

            case Command::Dispatch: {
                DispatchCmd* dispatch = mCommands.NextCommand<DispatchCmd>();

                const SyncScopeResourceUsage& scope =
                    resourceUsage.dispatchUsages[currentDispatch++];

                // Skip noop dispatches, it can causes issues on some systems.
                if (dispatch->x == 0 || dispatch->y == 0 || dispatch->z == 0) {
                    break;
                }

                bindGroups.Apply(encoder, &immediates);
                immediates.Apply(encoder, &storageBufferLengths);
                MetalComputePassMakeResourcesResident(GetDevice(), encoder, scope);

                [encoder dispatchThreadgroups:MTLSizeMake(dispatch->x, dispatch->y, dispatch->z)
                        threadsPerThreadgroup:lastPipeline->GetLocalWorkGroupSize()];
                break;
            }

            case Command::DispatchIndirect: {
                DispatchIndirectCmd* dispatch = mCommands.NextCommand<DispatchIndirectCmd>();

                const SyncScopeResourceUsage& scope =
                    resourceUsage.dispatchUsages[currentDispatch++];

                bindGroups.Apply(encoder, &immediates);
                immediates.Apply(encoder, &storageBufferLengths);
                MetalComputePassMakeResourcesResident(GetDevice(), encoder, scope);

                Buffer* buffer = ToBackend(dispatch->indirectBuffer.Get());
                buffer->TrackUsage();
                id<MTLBuffer> indirectBuffer = buffer->GetMTLBuffer();
                [encoder
                    dispatchThreadgroupsWithIndirectBuffer:indirectBuffer
                                      indirectBufferOffset:dispatch->indirectOffset
                                     threadsPerThreadgroup:lastPipeline->GetLocalWorkGroupSize()];
                break;
            }

            case Command::SetComputePipeline: {
                SetComputePipelineCmd* cmd = mCommands.NextCommand<SetComputePipelineCmd>();
                lastPipeline = ToBackend(cmd->pipeline);

                bindGroups.OnSetPipeline(lastPipeline);
                immediates.OnSetPipeline(lastPipeline);
                storageBufferLengths.OnSetPipeline(lastPipeline);

                lastPipeline->Encode(encoder);
                break;
            }

            case Command::SetBindGroup: {
                SetBindGroupCmd* cmd = mCommands.NextCommand<SetBindGroupCmd>();
                ityp::span<DynamicOffsetsIndex, const BufferDynamicOffset> dynamicOffsets;
                if (cmd->dynamicOffsetCount != DynamicOffsetsIndex{0u}) {
                    dynamicOffsets =
                        mCommands.NextData<BufferDynamicOffset>(cmd->dynamicOffsetCount);
                }

                bindGroups.OnSetBindGroup(cmd->index, ToBackend(cmd->group.Get()), dynamicOffsets);
                break;
            }

            case Command::SetImmediates: {
                SetImmediatesCmd* cmd = mCommands.NextCommand<SetImmediatesCmd>();
                DAWN_ASSERT(cmd->size > 0);
                Span<const std::byte> data = mCommands.NextData<std::byte>(cmd->size);
                immediates.SetImmediates(cmd->offset, data);
                break;
            }

            case Command::InsertDebugMarker: {
                InsertDebugMarkerCmd* cmd = mCommands.NextCommand<InsertDebugMarkerCmd>();
                NSRef<NSString> label = NextNSString(&mCommands, cmd->length);
                [encoder insertDebugSignpost:label.Get()];
                break;
            }

            case Command::PopDebugGroup: {
                mCommands.NextCommand<PopDebugGroupCmd>();

                [encoder popDebugGroup];
                break;
            }

            case Command::PushDebugGroup: {
                PushDebugGroupCmd* cmd = mCommands.NextCommand<PushDebugGroupCmd>();
                NSRef<NSString> label = NextNSString(&mCommands, cmd->length);
                [encoder pushDebugGroup:label.Get()];
                break;
            }

            case Command::WriteTimestamp: {
                WriteTimestampCmd* cmd = mCommands.NextCommand<WriteTimestampCmd>();
                QuerySet* querySet = ToBackend(cmd->querySet.Get());

                [encoder
                    sampleCountersInBuffer:querySet->GetCounterSampleBuffer()
                             atSampleIndex:NSUInteger(querySet->GetSampleIndex(cmd->queryIndex))
                               withBarrier:YES];

                UpdateQueryAvailability(cmd);
                break;
            }

            case Command::SetResourceTable: {
                return DAWN_UNRECOVERABLE_ERROR(
                    "ResourceTable currently not supported in Compute passes on Metal.");
            }

            case Command::SetResourceUsage: {
                SetResourceUsageCmd* cmd = mCommands.NextCommand<SetResourceUsageCmd>();
                UsageBindingResource resource{
                    .buffer = cmd->buffer.Get(),
                    .texture = cmd->texture.Get(),
                };
                cmd->table->SetResourceUsage(&resource, cmd->usage);
                break;
            }

            default: {
                DAWN_UNREACHABLE();
                break;
            }
        }
    }

    // EndComputePass should have been called
    DAWN_UNREACHABLE();
}

MaybeError CommandBuffer::RecordBeginRenderPass(CommandRecordingContext* commandContext,
                                                BeginRenderPassCmd* cmd,
                                                std::string_view passLabel,
                                                PassIndex* nextRenderPassNumber) {
    const RenderPassResourceUsage& resourceUsage =
        GetResourceUsages().renderPasses[*nextRenderPassNumber];
    for (TextureBase* texture : resourceUsage.textures) {
        ToBackend(texture)->SynchronizeTextureBeforeUse(commandContext);
    }
    for (ExternalTextureBase* externalTexture : resourceUsage.externalTextures) {
        for (auto& view : externalTexture->GetTextureViews()) {
            if (view.Get()) {
                Texture* texture = ToBackend(view->GetTexture());
                texture->SynchronizeTextureBeforeUse(commandContext);
            }
        }
    }
    DAWN_TRY(LazyClearSyncScope(resourceUsage, commandContext));

    // Apply the resource table usages
    if (auto table = resourceUsage.resourceTable) {
        auto writables = GatherWritableTextures(resourceUsage);
        DAWN_TRY(ToBackend(table)->ApplyPendingUpdates(commandContext, writables));
    }

    commandContext->EndBlit();

    // Before beginning, we encode a compute pass that converts multi draws into an ICB
    // if they exist.
    auto& indirectMetadata = GetIndirectDrawMetadata();
    const IndirectDrawMetadata& metadata = indirectMetadata[*nextRenderPassNumber];
    const auto& multiDraws = metadata.GetIndirectMultiDraws();

    std::vector<MultiDrawExecutionData> multiDrawExecutions;

    if (!multiDraws.empty()) {
        id<MTLComputeCommandEncoder> computeEnc = commandContext->BeginCompute();

        DAWN_TRY_ASSIGN(multiDrawExecutions,
                        PrepareMultiDraws(GetDevice(), computeEnc, multiDraws));

        commandContext->EndCompute();
    }

    Device* device = ToBackend(GetDevice());
    DAWN_TRY(LazyClearRenderPassAttachments(
        device, cmd, [&](TextureBase* texture, const SubresourceRange& range) {
            return ToBackend(texture)->EnsureSubresourceContentInitialized(commandContext, range);
        }));

    if (cmd->attachmentState->HasDepthStencilAttachment() &&
        ToBackend(cmd->depthStencilAttachment.view->GetTexture())->ShouldKeepInitialized()) {
        // Ensure that depth and stencil never become uninitialized again if
        // the attachment must stay initialized.
        // For Toggle MetalKeepMultisubresourceDepthStencilTexturesInitialized.
        cmd->depthStencilAttachment.depthStoreOp = wgpu::StoreOp::Store;
        cmd->depthStencilAttachment.stencilStoreOp = wgpu::StoreOp::Store;
    }
    NSRef<MTLRenderPassDescriptor> descriptor =
        CreateMTLRenderPassDescriptor(device, cmd, device->UseCounterSamplingAtStageBoundary());

    EmptyOcclusionQueries emptyOcclusionQueries;
    DAWN_TRY(EncodeMetalRenderPass(
        device, commandContext, &resourceUsage, descriptor.Get(), cmd->width, cmd->height,
        [&](id<MTLRenderCommandEncoder> encoder, BeginRenderPassCmd* cmd) -> MaybeError {
            return this->RecordRenderPass(
                encoder, cmd, passLabel,
                device->IsToggleEnabled(Toggle::MetalFillEmptyOcclusionQueriesWithZero)
                    ? &emptyOcclusionQueries
                    : nullptr,
                multiDrawExecutions, *nextRenderPassNumber);
        },
        cmd));
    for (const auto& [querySet, queryIndex] : emptyOcclusionQueries) {
        [commandContext->EnsureBlit()
            fillBuffer:querySet->GetVisibilityBuffer()
                 range:NSMakeRange(ToQueryStorageSize(queryIndex), kSingleQueryStorageSize)
                 value:0u];
    }
    (*nextRenderPassNumber)++;
    return {};
}

MaybeError CommandBuffer::RecordRenderPass(
    id<MTLRenderCommandEncoder> encoder,
    BeginRenderPassCmd* renderPassCmd,
    std::string_view passLabel,
    EmptyOcclusionQueries* emptyOcclusionQueries,
    const std::vector<MultiDrawExecutionData>& multiDrawExecutions,
    PassIndex renderPassIndex) {
    bool enableVertexPulling = GetDevice()->IsToggleEnabled(Toggle::MetalEnableVertexPulling);
    RenderPipeline* lastPipeline = nullptr;
    id<MTLBuffer> indexBuffer = nullptr;
    size_t indexBufferBaseOffset = 0;
    MTLIndexType indexBufferType;
    uint64_t indexFormatSize = 0;
    uint32_t multiDrawIndex = 0;

    bool didDrawInCurrentOcclusionQuery = false;

    const IndirectDrawMetadata& metadata = GetIndirectDrawMetadata()[renderPassIndex];
    IndirectDrawIndex indirectDrawIndex{0u};

    StorageBufferLengthTracker storageBufferLengths{GetDevice()};
    BindGroupTracker bindGroups(&storageBufferLengths,
                                GetDevice()->IsToggleEnabled(Toggle::MetalUseArgumentBuffers));
    std::array<id<MTLBuffer>, kMaxVertexBuffers> boundVertexBuffers = {};
    std::array<NSUInteger, kMaxVertexBuffers> boundVertexBufferOffsets = {};

    // Simulate timestamp write at the beginning of render pass by
    // sampleCountersInBuffer if it does not support counter sampling at stage boundary.
    if (ToBackend(GetDevice())->UseCounterSamplingAtCommandBoundary() &&
        renderPassCmd->timestampWrites.beginningOfPassWriteIndex != kQuerySetIndexUndefinedTyped) {
        DAWN_ASSERT(!ToBackend(GetDevice())->UseCounterSamplingAtStageBoundary());

        QuerySet* querySet = ToBackend(renderPassCmd->timestampWrites.querySet.Get());
        [encoder
            sampleCountersInBuffer:querySet->GetCounterSampleBuffer()
                     atSampleIndex:NSUInteger(querySet->GetSampleIndex(
                                       renderPassCmd->timestampWrites.beginningOfPassWriteIndex))
                       withBarrier:YES];
    }

    SetDebugName(GetDevice(), encoder, "Dawn_RenderPassEncoder", passLabel);

    ImmediateTracker<RenderImmediatesTracker, id<MTLRenderCommandEncoder>> immediates = {};

    // Apply default frag depth
    immediates.SetClampFragDepth(0.0, 1.0);

    auto EncodeRenderBundleCommand = [&](CommandIterator* iter, Command type) {
        switch (type) {
            case Command::Draw: {
                DrawCmd* draw = iter->NextCommand<DrawCmd>();

                bindGroups.Apply(encoder, &immediates);
                immediates.Apply(encoder, &storageBufferLengths);

                // The instance count must be non-zero, otherwise no-op
                if (draw->instanceCount != 0) {
                    // MTLFeatureSet_iOS_GPUFamily3_v1 does not support baseInstance
                    if (draw->firstInstance == 0) {
                        [encoder drawPrimitives:lastPipeline->GetMTLPrimitiveTopology()
                                    vertexStart:draw->firstVertex
                                    vertexCount:draw->vertexCount
                                  instanceCount:draw->instanceCount];
                        didDrawInCurrentOcclusionQuery = true;
                    } else {
                        [encoder drawPrimitives:lastPipeline->GetMTLPrimitiveTopology()
                                    vertexStart:draw->firstVertex
                                    vertexCount:draw->vertexCount
                                  instanceCount:draw->instanceCount
                                   baseInstance:draw->firstInstance];
                        didDrawInCurrentOcclusionQuery = true;
                    }
                }
                break;
            }

            case Command::DrawIndexed: {
                DrawIndexedCmd* draw = iter->NextCommand<DrawIndexedCmd>();

                bindGroups.Apply(encoder, &immediates);
                immediates.Apply(encoder, &storageBufferLengths);

                // The index and instance count must be non-zero, otherwise no-op
                if (draw->indexCount != 0 && draw->instanceCount != 0) {
                    // MTLFeatureSet_iOS_GPUFamily3_v1 does not support baseInstance and
                    // baseVertex.
                    if (draw->baseVertex == 0 && draw->firstInstance == 0) {
                        [encoder drawIndexedPrimitives:lastPipeline->GetMTLPrimitiveTopology()
                                            indexCount:draw->indexCount
                                             indexType:indexBufferType
                                           indexBuffer:indexBuffer
                                     indexBufferOffset:indexBufferBaseOffset +
                                                       draw->firstIndex * indexFormatSize
                                         instanceCount:draw->instanceCount];
                        didDrawInCurrentOcclusionQuery = true;
                    } else {
                        [encoder drawIndexedPrimitives:lastPipeline->GetMTLPrimitiveTopology()
                                            indexCount:draw->indexCount
                                             indexType:indexBufferType
                                           indexBuffer:indexBuffer
                                     indexBufferOffset:indexBufferBaseOffset +
                                                       draw->firstIndex * indexFormatSize
                                         instanceCount:draw->instanceCount
                                            baseVertex:draw->baseVertex
                                          baseInstance:draw->firstInstance];
                        didDrawInCurrentOcclusionQuery = true;
                    }
                }
                break;
            }

            case Command::DrawIndirect: {
                DrawIndirectCmd* draw = iter->NextCommand<DrawIndirectCmd>();

                bindGroups.Apply(encoder, &immediates);
                immediates.Apply(encoder, &storageBufferLengths);

                IndirectDrawMetadata::ValidatedIndirectDraw validatedDraw =
                    metadata.GetValidatedIndirectDraw(draw, indirectDrawIndex++);

                Buffer* buffer = ToBackend(validatedDraw.indirectBuffer.Get());
                DAWN_ASSERT(buffer != nullptr);
                buffer->TrackUsage();

                id<MTLBuffer> indirectBuffer = buffer->GetMTLBuffer();
                [encoder drawPrimitives:lastPipeline->GetMTLPrimitiveTopology()
                          indirectBuffer:indirectBuffer
                    indirectBufferOffset:validatedDraw.indirectOffset];
                didDrawInCurrentOcclusionQuery = true;
                break;
            }

            case Command::DrawIndexedIndirect: {
                DrawIndexedIndirectCmd* draw = iter->NextCommand<DrawIndexedIndirectCmd>();

                bindGroups.Apply(encoder, &immediates);
                immediates.Apply(encoder, &storageBufferLengths);

                IndirectDrawMetadata::ValidatedIndirectDraw validatedDraw =
                    metadata.GetValidatedIndirectDraw(draw, indirectDrawIndex++);

                Buffer* buffer = ToBackend(validatedDraw.indirectBuffer.Get());
                DAWN_ASSERT(buffer != nullptr);
                buffer->TrackUsage();

                id<MTLBuffer> indirectBuffer = buffer->GetMTLBuffer();
                [encoder drawIndexedPrimitives:lastPipeline->GetMTLPrimitiveTopology()
                                     indexType:indexBufferType
                                   indexBuffer:indexBuffer
                             indexBufferOffset:indexBufferBaseOffset
                                indirectBuffer:indirectBuffer
                          indirectBufferOffset:validatedDraw.indirectOffset];
                didDrawInCurrentOcclusionQuery = true;
                break;
            }

            case Command::MultiDrawIndirect: {
                iter->NextCommand<MultiDrawIndirectCmd>();

                bindGroups.Apply(encoder, &immediates);
                immediates.Apply(encoder, &storageBufferLengths);

                ExecuteMultiDraw(multiDrawExecutions[multiDrawIndex], encoder);
                multiDrawIndex++;
                break;
            }
            case Command::MultiDrawIndexedIndirect: {
                iter->NextCommand<MultiDrawIndexedIndirectCmd>();

                bindGroups.Apply(encoder, &immediates);
                immediates.Apply(encoder, &storageBufferLengths);

                ExecuteMultiDraw(multiDrawExecutions[multiDrawIndex], encoder);
                multiDrawIndex++;
                break;
            }

            case Command::InsertDebugMarker: {
                InsertDebugMarkerCmd* cmd = iter->NextCommand<InsertDebugMarkerCmd>();
                NSRef<NSString> label = NextNSString(iter, cmd->length);
                [encoder insertDebugSignpost:label.Get()];
                break;
            }

            case Command::PopDebugGroup: {
                iter->NextCommand<PopDebugGroupCmd>();

                [encoder popDebugGroup];
                break;
            }

            case Command::PushDebugGroup: {
                PushDebugGroupCmd* cmd = iter->NextCommand<PushDebugGroupCmd>();
                NSRef<NSString> label = NextNSString(iter, cmd->length);
                [encoder pushDebugGroup:label.Get()];
                break;
            }

            case Command::SetRenderPipeline: {
                SetRenderPipelineCmd* cmd = iter->NextCommand<SetRenderPipelineCmd>();
                RenderPipeline* newPipeline = ToBackend(cmd->pipeline);
                if (newPipeline == lastPipeline) {
                    break;
                }

                bindGroups.OnSetPipeline(newPipeline);
                immediates.OnSetPipeline(newPipeline);
                storageBufferLengths.OnSetPipeline(newPipeline);

                [encoder setDepthStencilState:newPipeline->GetMTLDepthStencilState()];
                [encoder setFrontFacingWinding:newPipeline->GetMTLFrontFace()];
                [encoder setCullMode:newPipeline->GetMTLCullMode()];
                [encoder setDepthBias:static_cast<float>(newPipeline->GetDepthBias())
                           slopeScale:newPipeline->GetDepthBiasSlopeScale()
                                clamp:newPipeline->GetDepthBiasClamp()];

                // When using and unclipped depth we need to clamp to the viewport, otherwise
                // Metal writes the raw value to the depth buffer, which doesn't match other
                // APIs.
                MTLDepthClipMode clipMode =
                    newPipeline->HasUnclippedDepth() ? MTLDepthClipModeClamp : MTLDepthClipModeClip;
                [encoder setDepthClipMode:clipMode];

                newPipeline->Encode(encoder);

                lastPipeline = newPipeline;
                break;
            }

            case Command::SetBindGroup: {
                SetBindGroupCmd* cmd = iter->NextCommand<SetBindGroupCmd>();
                ityp::span<DynamicOffsetsIndex, const BufferDynamicOffset> dynamicOffsets;
                if (cmd->dynamicOffsetCount != DynamicOffsetsIndex{0u}) {
                    dynamicOffsets = iter->NextData<BufferDynamicOffset>(cmd->dynamicOffsetCount);
                }

                bindGroups.OnSetBindGroup(cmd->index, ToBackend(cmd->group.Get()), dynamicOffsets);
                break;
            }

            case Command::SetImmediates: {
                SetImmediatesCmd* cmd = iter->NextCommand<SetImmediatesCmd>();
                DAWN_ASSERT(cmd->size > 0);
                Span<const std::byte> data = iter->NextData<std::byte>(cmd->size);
                immediates.SetImmediates(cmd->offset, data);
                break;
            }

            case Command::SetIndexBuffer: {
                SetIndexBufferCmd* cmd = iter->NextCommand<SetIndexBufferCmd>();
                auto b = ToBackend(cmd->buffer.Get());
                b->TrackUsage();
                indexBuffer = b->GetMTLBuffer();
                indexBufferBaseOffset = cmd->offset;
                indexBufferType = MTLIndexFormat(cmd->format);
                indexFormatSize = IndexFormatSize(cmd->format);
                break;
            }

            case Command::SetVertexBuffer: {
                SetVertexBufferCmd* cmd = iter->NextCommand<SetVertexBufferCmd>();
                auto buffer = ToBackend(cmd->buffer.Get());
                buffer->TrackUsage();
                id<MTLBuffer> mtlBuffer = buffer->GetMTLBuffer();
                NSUInteger offset = dchecked_cast<NSUInteger>(cmd->offset);
                uint32_t slot = static_cast<uint32_t>(cmd->slot);
                DAWN_ASSERT(slot < kMaxVertexBuffers);

                if (boundVertexBuffers[slot] == mtlBuffer &&
                    boundVertexBufferOffsets[slot] == offset) {
                    break;
                }

                if (enableVertexPulling) {
                    // The binding size for a vertex buffer must always be at least 4 so we can do
                    // clamping.
                    uint64_t bindingSize = std::max(4ull, cmd->buffer->GetSize() - cmd->offset);
                    // (BufferMTL reserves an extra 4 bytes for us in case we're at the very end of
                    // the buffer.)
                    DAWN_ASSERT(cmd->offset + bindingSize <= cmd->buffer->GetAllocatedSize());

                    // Insert lengths for vertex buffers bound as storage buffers
                    storageBufferLengths.data[SingleShaderStage::Vertex]
                                             [VertexBufferSlotToLengthArrayIndex(cmd->slot)] =
                        checked_cast<BufferBindingSize32>(bindingSize);
                    storageBufferLengths.dirtyStages |= wgpu::ShaderStage::Vertex;
                }

                NSUInteger mtlIndex = uint32_t{VertexBufferSlotToMetalBufferIndex(cmd->slot)};
                if (boundVertexBuffers[slot] == mtlBuffer) {
                    [encoder setVertexBufferOffset:offset atIndex:mtlIndex];
                } else {
                    [encoder setVertexBuffers:&mtlBuffer
                                      offsets:&offset
                                    withRange:NSMakeRange(mtlIndex, 1)];
                    boundVertexBuffers[slot] = mtlBuffer;
                }
                boundVertexBufferOffsets[slot] = offset;
                break;
            }

            case Command::SetResourceTable: {
                SetResourceTableCmd* cmd = iter->NextCommand<SetResourceTableCmd>();
                bindGroups.SetResourceTable(ToBackend(cmd->table.Get()));
                break;
            }

            default:
                DAWN_UNREACHABLE();
                break;
        }
    };

    Command type;
    while (mCommands.NextCommandId(&type)) {
        switch (type) {
            case Command::EndRenderPass: {
                mCommands.NextCommand<EndRenderPassCmd>();

                // Simulate timestamp write at the end of render pass if it does not support
                // counter sampling at stage boundary.
                if (ToBackend(GetDevice())->UseCounterSamplingAtCommandBoundary() &&
                    renderPassCmd->timestampWrites.endOfPassWriteIndex !=
                        kQuerySetIndexUndefinedTyped) {
                    DAWN_ASSERT(!ToBackend(GetDevice())->UseCounterSamplingAtStageBoundary());

                    QuerySet* querySet = ToBackend(renderPassCmd->timestampWrites.querySet.Get());
                    [encoder sampleCountersInBuffer:querySet->GetCounterSampleBuffer()
                                      atSampleIndex:NSUInteger(querySet->GetSampleIndex(
                                                        renderPassCmd->timestampWrites
                                                            .endOfPassWriteIndex))
                                        withBarrier:YES];
                }

                UpdateQueryAvailability(renderPassCmd->timestampWrites);
                return {};
            }

            case Command::SetStencilReference: {
                SetStencilReferenceCmd* cmd = mCommands.NextCommand<SetStencilReferenceCmd>();
                [encoder setStencilReferenceValue:cmd->reference];
                break;
            }

            case Command::SetViewport: {
                SetViewportCmd* cmd = mCommands.NextCommand<SetViewportCmd>();
                MTLViewport viewport;
                viewport.originX = double{cmd->x};
                viewport.originY = double{cmd->y};
                viewport.width = double{cmd->width};
                viewport.height = double{cmd->height};
                viewport.znear = double{cmd->minDepth};
                viewport.zfar = double{cmd->maxDepth};

                // Try applying the immediate data that contain min/maxDepth immediately. This can
                // be deferred if no pipeline is currently bound.
                immediates.SetClampFragDepth(cmd->minDepth, cmd->maxDepth);

                [encoder setViewport:viewport];
                break;
            }

            case Command::SetScissorRect: {
                SetScissorRectCmd* cmd = mCommands.NextCommand<SetScissorRectCmd>();
                MTLScissorRect rect;
                rect.x = cmd->x;
                rect.y = cmd->y;
                rect.width = cmd->width;
                rect.height = cmd->height;

                [encoder setScissorRect:rect];
                break;
            }

            case Command::SetBlendConstant: {
                SetBlendConstantCmd* cmd = mCommands.NextCommand<SetBlendConstantCmd>();
                [encoder setBlendColorRed:static_cast<float>(cmd->color.r)
                                    green:static_cast<float>(cmd->color.g)
                                     blue:static_cast<float>(cmd->color.b)
                                    alpha:static_cast<float>(cmd->color.a)];
                break;
            }

            case Command::ExecuteBundles: {
                ExecuteBundlesCmd* cmd = mCommands.NextCommand<ExecuteBundlesCmd>();
                auto bundles = mCommands.NextData<RefedByCmd<RenderBundleBase>>(cmd->count);

                for (const auto& bundle : bundles) {
                    CommandIterator* iter = bundle->GetCommands();
                    iter->Reset();
                    while (iter->NextCommandId(&type)) {
                        EncodeRenderBundleCommand(iter, type);
                    }
                }
                break;
            }

            case Command::BeginOcclusionQuery: {
                BeginOcclusionQueryCmd* cmd = mCommands.NextCommand<BeginOcclusionQueryCmd>();

                [encoder setVisibilityResultMode:MTLVisibilityResultModeBoolean
                                          offset:ToQueryStorageSize(cmd->queryIndex)];
                didDrawInCurrentOcclusionQuery = false;
                break;
            }

            case Command::EndOcclusionQuery: {
                EndOcclusionQueryCmd* cmd = mCommands.NextCommand<EndOcclusionQueryCmd>();

                [encoder setVisibilityResultMode:MTLVisibilityResultModeDisabled
                                          offset:ToQueryStorageSize(cmd->queryIndex)];
                if (emptyOcclusionQueries) {
                    // Empty occlusion queries aren't filled to zero on Apple GPUs.
                    // Keep track of them so we can clear them if necessary.
                    auto key = std::make_pair(ToBackend(renderPassCmd->occlusionQuerySet.Get()),
                                              cmd->queryIndex);
                    if (!didDrawInCurrentOcclusionQuery) {
                        emptyOcclusionQueries->insert(std::move(key));
                    } else {
                        auto it = emptyOcclusionQueries->find(std::move(key));
                        if (it != emptyOcclusionQueries->end()) {
                            emptyOcclusionQueries->erase(it);
                        }
                    }
                }

                UpdateQueryAvailability(cmd);
                break;
            }

            case Command::WriteTimestamp: {
                WriteTimestampCmd* cmd = mCommands.NextCommand<WriteTimestampCmd>();
                QuerySet* querySet = ToBackend(cmd->querySet.Get());

                [encoder
                    sampleCountersInBuffer:querySet->GetCounterSampleBuffer()
                             atSampleIndex:NSUInteger(querySet->GetSampleIndex(cmd->queryIndex))
                               withBarrier:YES];

                UpdateQueryAvailability(cmd);
                break;
            }

            default: {
                EncodeRenderBundleCommand(&mCommands, type);
                break;
            }
        }
    }

    // EndRenderPass should have been called
    DAWN_UNREACHABLE();
}

void CommandBuffer::RecordCopyBufferToBuffer(CommandRecordingContext* commandContext,
                                             CopyBufferToBufferCmd* cmd) {
    if (cmd->size == 0) {
        // Skip no-op copies.
        return;
    }

    auto srcBuffer = ToBackend(cmd->source);
    srcBuffer->EnsureDataInitialized(commandContext);
    srcBuffer->TrackUsage();
    auto dstBuffer = ToBackend(cmd->destination);
    dstBuffer->EnsureDataInitializedAsDestination(commandContext, cmd->destinationOffset,
                                                  cmd->size);
    dstBuffer->TrackUsage();

    [commandContext->EnsureBlit() copyFromBuffer:ToBackend(cmd->source)->GetMTLBuffer()
                                    sourceOffset:cmd->sourceOffset
                                        toBuffer:ToBackend(cmd->destination)->GetMTLBuffer()
                               destinationOffset:cmd->destinationOffset
                                            size:cmd->size];
}

MaybeError CommandBuffer::RecordCopyBufferToTexture(CommandRecordingContext* commandContext,
                                                    CopyBufferToTextureCmd* cmd) {
    if (cmd->copySize.IsEmpty()) {
        // Skip no-op copies.
        return {};
    }

    BufferCopy src = cmd->source.ToSpec();
    TextureCopy dst = cmd->destination.ToSpec();
    auto& copySize = cmd->copySize;
    Buffer* buffer = ToBackend(src.buffer);
    Texture* texture = ToBackend(dst.texture);
    const TypedTexelBlockInfo& blockInfo = GetBlockInfo(dst);

    buffer->EnsureDataInitialized(commandContext);
    DAWN_TRY(
        EnsureDestinationTextureInitialized(commandContext, texture, dst, copySize.ToExtent3D()));

    buffer->TrackUsage();
    texture->SynchronizeTextureBeforeUse(commandContext);
    metal::RecordCopyBufferToTexture(commandContext, buffer->GetMTLBuffer(), buffer->GetSize(),
                                     src.offset, src.blocksPerRow, src.rowsPerImage, texture,
                                     dst.mipLevel, blockInfo.ToBlock(dst.origin), dst.aspect,
                                     blockInfo.ToBlock(copySize));
    return {};
}

MaybeError CommandBuffer::RecordCopyTextureToBuffer(CommandRecordingContext* commandContext,
                                                    CopyTextureToBufferCmd* cmd) {
    if (cmd->copySize.IsEmpty()) {
        // Skip no-op copies.
        return {};
    }

    TextureCopy src = cmd->source.ToSpec();
    BufferCopy dst = cmd->destination.ToSpec();
    auto& copySize = cmd->copySize;
    Texture* texture = ToBackend(src.texture);
    Buffer* buffer = ToBackend(dst.buffer);
    const TypedTexelBlockInfo& blockInfo = GetBlockInfo(src);

    buffer->EnsureDataInitializedAsDestination(commandContext, cmd);

    texture->SynchronizeTextureBeforeUse(commandContext);
    DAWN_TRY(texture->EnsureSubresourceContentInitialized(
        commandContext, GetSubresourcesAffectedByCopy(src, copySize)));
    buffer->TrackUsage();

    TextureBufferCopySplit splitCopies = ComputeTextureBufferCopySplit(
        texture, src.mipLevel, blockInfo.ToBlock(src.origin), blockInfo.ToBlock(copySize),
        buffer->GetSize(), dst.offset, dst.blocksPerRow, dst.rowsPerImage, src.aspect);

    for (const auto& copyInfo : splitCopies) {
        MTLBlitOption blitOption = texture->ComputeMTLBlitOption(src.aspect);
        uint64_t bufferOffset = copyInfo.bufferOffset;

        switch (texture->GetDimension()) {
            case wgpu::TextureDimension::Undefined:
                DAWN_UNREACHABLE();
            case wgpu::TextureDimension::e1D: {
                [commandContext->EnsureBlit() copyFromTexture:texture->GetMTLTexture(src.aspect)
                                                  sourceSlice:0
                                                  sourceLevel:src.mipLevel
                                                 sourceOrigin:ToMTLOrigin(copyInfo.textureOrigin)
                                                   sourceSize:ToMTLSize(copyInfo.copyExtent.width)
                                                     toBuffer:buffer->GetMTLBuffer()
                                            destinationOffset:bufferOffset
                                       destinationBytesPerRow:copyInfo.bytesPerRow
                                     destinationBytesPerImage:copyInfo.bytesPerImage
                                                      options:blitOption];
                break;
            }

            case wgpu::TextureDimension::e2D: {
                const MTLOrigin textureOrigin = ToMTLOrigin(
                    {copyInfo.textureOrigin.x, copyInfo.textureOrigin.y, TexelCount(0u)});
                const MTLSize copyExtent = ToMTLSize(
                    {copyInfo.copyExtent.width, copyInfo.copyExtent.height, TexelCount(1u)});

                for (TexelCount z = copyInfo.textureOrigin.z;
                     z < copyInfo.textureOrigin.z + copyInfo.copyExtent.depthOrArrayLayers; ++z) {
                    [commandContext->EnsureBlit() copyFromTexture:texture->GetMTLTexture(src.aspect)
                                                      sourceSlice:dchecked_cast<uint32_t>(z)
                                                      sourceLevel:src.mipLevel
                                                     sourceOrigin:textureOrigin
                                                       sourceSize:copyExtent
                                                         toBuffer:buffer->GetMTLBuffer()
                                                destinationOffset:bufferOffset
                                           destinationBytesPerRow:copyInfo.bytesPerRow
                                         destinationBytesPerImage:copyInfo.bytesPerImage
                                                          options:blitOption];
                    bufferOffset += copyInfo.bytesPerImage;
                }
                break;
            }
            case wgpu::TextureDimension::e3D: {
                [commandContext->EnsureBlit() copyFromTexture:texture->GetMTLTexture(src.aspect)
                                                  sourceSlice:0
                                                  sourceLevel:src.mipLevel
                                                 sourceOrigin:ToMTLOrigin(copyInfo.textureOrigin)
                                                   sourceSize:ToMTLSize(copyInfo.copyExtent)
                                                     toBuffer:buffer->GetMTLBuffer()
                                            destinationOffset:bufferOffset
                                       destinationBytesPerRow:copyInfo.bytesPerRow
                                     destinationBytesPerImage:copyInfo.bytesPerImage
                                                      options:blitOption];
                break;
            }
        }
    }
    return {};
}

MaybeError CommandBuffer::RecordCopyTextureToTexture(CommandRecordingContext* commandContext,
                                                     CopyTextureToTextureCmd* cmd) {
    if (cmd->copySize.IsEmpty()) {
        // Skip no-op copies.
        return {};
    }

    TextureCopy src = cmd->source.ToSpec();
    TextureCopy dst = cmd->destination.ToSpec();
    Texture* srcTexture = ToBackend(src.texture);
    Texture* dstTexture = ToBackend(dst.texture);

    srcTexture->SynchronizeTextureBeforeUse(commandContext);
    dstTexture->SynchronizeTextureBeforeUse(commandContext);
    DAWN_TRY(srcTexture->EnsureSubresourceContentInitialized(
        commandContext, GetSubresourcesAffectedByCopy(src, cmd->copySize)));
    DAWN_TRY(EnsureDestinationTextureInitialized(commandContext, dstTexture, dst,
                                                 cmd->copySize.ToExtent3D()));

    const MTLSize sizeOneSlice = MTLSizeMake(dchecked_cast<uint32_t>(cmd->copySize.width),
                                             dchecked_cast<uint32_t>(cmd->copySize.height), 1);

    uint32_t sourceLayer = 0;
    uint32_t sourceOriginZ = 0;

    uint32_t destinationLayer = 0;
    uint32_t destinationOriginZ = 0;

    uint32_t* sourceZPtr;
    if (srcTexture->GetDimension() == wgpu::TextureDimension::e2D) {
        sourceZPtr = &sourceLayer;
    } else {
        sourceZPtr = &sourceOriginZ;
    }

    uint32_t* destinationZPtr;
    if (dstTexture->GetDimension() == wgpu::TextureDimension::e2D) {
        destinationZPtr = &destinationLayer;
    } else {
        destinationZPtr = &destinationOriginZ;
    }

    // TODO(crbug.com/dawn/782): Do a single T2T copy if both are 1D or 3D.
    for (TexelCount z{0u}; z < cmd->copySize.depthOrArrayLayers; ++z) {
        *sourceZPtr = dchecked_cast<uint32_t>(cmd->source.origin.z + z);
        *destinationZPtr = dchecked_cast<uint32_t>(cmd->destination.origin.z + z);

        // Hold the ref until out of scope
        NSPRef<id<MTLTexture>> dstTextureView =
            dstTexture->CreateFormatView(srcTexture->GetFormat().format);

        [commandContext->EnsureBlit()
              copyFromTexture:srcTexture->GetMTLTexture(cmd->source.aspect)
                  sourceSlice:sourceLayer
                  sourceLevel:cmd->source.mipLevel
                 sourceOrigin:MTLOriginMake(dchecked_cast<uint32_t>(cmd->source.origin.x),
                                            dchecked_cast<uint32_t>(cmd->source.origin.y),
                                            sourceOriginZ)
                   sourceSize:sizeOneSlice
                    toTexture:dstTextureView.Get()
             destinationSlice:destinationLayer
             destinationLevel:cmd->destination.mipLevel
            destinationOrigin:MTLOriginMake(dchecked_cast<uint32_t>(cmd->destination.origin.x),
                                            dchecked_cast<uint32_t>(cmd->destination.origin.y),
                                            destinationOriginZ)];
    }
    return {};
}

void CommandBuffer::RecordClearBuffer(CommandRecordingContext* commandContext,
                                      ClearBufferCmd* cmd) {
    if (cmd->size == 0) {
        // Skip no-op copies.
        return;
    }

    Buffer* dstBuffer = ToBackend(cmd->buffer.Get());

    bool clearedToZero =
        dstBuffer->EnsureDataInitializedAsDestination(commandContext, cmd->offset, cmd->size);

    if (!clearedToZero) {
        dstBuffer->TrackUsage();
        [commandContext->EnsureBlit() fillBuffer:dstBuffer->GetMTLBuffer()
                                           range:NSMakeRange(cmd->offset, cmd->size)
                                           value:0u];
    }
}

MaybeError CommandBuffer::RecordResolveQuerySet(CommandRecordingContext* commandContext,
                                                ResolveQuerySetCmd* cmd) {
    if (cmd->queryCount == QueryIndex{0u}) {
        return {};
    }

    QuerySet* querySet = ToBackend(cmd->querySet.Get());
    Buffer* destination = ToBackend(cmd->destination.Get());

    destination->EnsureDataInitializedAsDestination(commandContext, cmd->destinationOffset,
                                                    ToQueryStorageSize(cmd->queryCount));

    if (querySet->GetQueryType() == wgpu::QueryType::Occlusion) {
        destination->TrackUsage();
        [commandContext->EnsureBlit()
               copyFromBuffer:querySet->GetVisibilityBuffer()
                 sourceOffset:NSUInteger(ToQueryStorageSize(cmd->firstQuery))
                     toBuffer:destination->GetMTLBuffer()
            destinationOffset:NSUInteger(cmd->destinationOffset)
                         size:NSUInteger(ToQueryStorageSize(cmd->queryCount))];
    } else {
        destination->TrackUsage();
        if (GetDevice()->IsToggleEnabled(Toggle::MetalSerializeTimestampGenerationAndResolution)) {
            DAWN_TRY(commandContext->EncodeSharedEventWorkaround());
        }
        [commandContext->EnsureBlit()
              resolveCounters:querySet->GetCounterSampleBuffer()
                      inRange:NSMakeRange(querySet->GetSampleIndex(cmd->firstQuery),
                                          uint32_t{cmd->queryCount})
            destinationBuffer:destination->GetMTLBuffer()
            destinationOffset:NSUInteger(cmd->destinationOffset)];
    }
    return {};
}

void CommandBuffer::RecordWriteTimestamp(CommandRecordingContext* commandContext,
                                         WriteTimestampCmd* cmd) {
    if (ToBackend(GetDevice())->UseCounterSamplingAtStageBoundary()) {
        // Simulate writeTimestamp cmd between blit commands on the devices which
        // supports counter sampling at stage boundary.
        EncodeEmptyBlitEncoderForWriteTimestamp(ToBackend(GetDevice()), commandContext, cmd);

    } else {
        DAWN_ASSERT(ToBackend(GetDevice())->UseCounterSamplingAtCommandBoundary());
        QuerySet* querySet = ToBackend(cmd->querySet.Get());
        [commandContext->EnsureBlit()
            sampleCountersInBuffer:querySet->GetCounterSampleBuffer()
                     atSampleIndex:NSUInteger(querySet->GetSampleIndex(cmd->queryIndex))
                       withBarrier:YES];
    }

    UpdateQueryAvailability(cmd);
}

MaybeError CommandBuffer::RecordWriteBuffer(CommandRecordingContext* commandContext,
                                            WriteBufferCmd* cmd) {
    const uint64_t offset = cmd->offset;
    Span<const std::byte> data = mCommands.NextData<std::byte>(cmd->size);

    if (data.empty()) {
        return {};
    }

    Buffer* dstBuffer = ToBackend(cmd->buffer.Get());
    Device* device = ToBackend(GetDevice());

    DAWN_TRY(device->GetDynamicUploader()->WithUploadReservation(
        data.size(), kCopyBufferToBufferOffsetAlignment,
        [&](UploadReservation& reservation) -> MaybeError {
            reservation.GetMappedData().CopyFrom(data);

            StagingBuffer staging;
            DAWN_TRY_ASSIGN(staging, reservation.FinishWrite());

            dstBuffer->EnsureDataInitializedAsDestination(commandContext, offset, data.size());

            dstBuffer->TrackUsage();
            [commandContext->EnsureBlit() copyFromBuffer:ToBackend(staging.buffer)->GetMTLBuffer()
                                            sourceOffset:staging.offsetInBuffer
                                                toBuffer:dstBuffer->GetMTLBuffer()
                                       destinationOffset:offset
                                                    size:data.size()];
            return {};
        }));
    return {};
}

}  // namespace dawn::native::metal
