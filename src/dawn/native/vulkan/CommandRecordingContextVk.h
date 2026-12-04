// Copyright 2019 The Dawn & Tint Authors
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
#ifndef SRC_DAWN_NATIVE_VULKAN_COMMANDRECORDINGCONTEXT_H_
#define SRC_DAWN_NATIVE_VULKAN_COMMANDRECORDINGCONTEXT_H_

#include <vector>

#include "absl/container/flat_hash_set.h"
#include "src/dawn/common/vulkan_platform.h"
#include "src/dawn/native/vulkan/BufferVk.h"
#include "src/dawn/native/vulkan/VulkanFunctions.h"
#include "src/utils/non_movable.h"

namespace dawn::native::vulkan {

class ImportedTextureBase;

// Wrapping class that currently associates a command buffer to its corresponding pool.
// TODO(dawn:1601) Revisit this structure since it is where the 1:1 mapping is implied.
struct CommandPoolAndBuffer {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
};

// Used to track operations that are handled after recording.
// Currently only tracks semaphores, but may be used to do barrier coalescing in the future.
// Non-movable so callers cannot drop tracked Vulkan handles via assignment instead of Reset().
struct CommandRecordingContext : NonMovable {
    CommandRecordingContext();
    ~CommandRecordingContext();

    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    std::vector<VkSemaphore> waitSemaphores = {};
    std::vector<VkSemaphore> signalSemaphores = {};

    // The internal buffers used in the workaround of texture-to-texture copies with compressed
    // formats.
    std::vector<Ref<Buffer>> tempBuffers;

    // Textures can have special synchronization requirements that need to be handled during submit.
    // They are tracked here to avoid walking all the textures during submission. Keep a Ref since
    // some operations record into the pending context without a CommandBuffer keeping the texture
    // alive, i.e. Queue::WriteTexture. Special synchronization can be:
    //
    //  - Eager transition to a new usage after the submit.
    //  - Acquiring extra semaphores or fences.
    //  - Exporting extra semaphore or fences.
    //  - and more!
    absl::flat_hash_set<Ref<ImportedTextureBase>> specialSyncTextures;

    // Mappable buffers which will be eagerly transitioned to usage MapRead or MapWrite after
    // VkSubmit.
    absl::flat_hash_set<Ref<Buffer>> mappableBuffersForEagerTransition;

    // For Device state tracking only.
    bool needsSubmit = false;
    bool used = false;

    // In some cases command buffer will need to be split to accommodate driver bug workarounds.
    // See the VulkanSplitCommandBufferOnDepthStencilComputeSampleAfterRenderPass toggle as an
    // example. This tracks the list of all command pool/buffer pairs used for this recording
    // context, with `commandBuffer` always matching the last element's command buffer.
    std::vector<CommandPoolAndBuffer> commandPoolAndBufferList;

    // Need to track if a render pass has already been recorded for the
    // VulkanSplitCommandBufferOnComputePassAfterRenderPass workaround.
    bool hasRecordedRenderPass = false;

    // If `buffer` is mappable and the requested `usage` is not a map usage, this ensures the buffer
    // is transitioned back to map usage(s) at the end of the submit.
    void CheckBufferNeedsEagerTransition(Buffer* buffer, wgpu::BufferUsage usage);

    void EmitBufferBarrierIfNecessary(Device* device, const BufferBarrier& barrier);

    // Acquires ownership of all tracked command pool/buffer pairs and clears the recording
    // context's command pool/buffer fields.
    std::vector<CommandPoolAndBuffer> AcquireCommands();

    // Enqueues any tracked wait semaphores for deletion via FencedDeleter and clears them.
    void ResetWaitSemaphores(Device* device);

    // Resets all remaining recording context state: enqueues any remaining wait semaphores for
    // deletion via FencedDeleter and clears all fields back to their initial state. Callers must
    // acquire any tracked command pools/buffers via AcquireCommands() beforehand.
    void Reset(Device* device);
};

}  // namespace dawn::native::vulkan

#endif  // SRC_DAWN_NATIVE_VULKAN_COMMANDRECORDINGCONTEXT_H_
