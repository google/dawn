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

#include "src/dawn/native/vulkan/CommandRecordingContextVk.h"

#include "src/dawn/native/vulkan/DeviceVk.h"
#include "src/dawn/native/vulkan/FencedDeleter.h"
#include "vulkan/vulkan_core.h"

namespace dawn::native::vulkan {

CommandRecordingContext::~CommandRecordingContext() {
    DAWN_ASSERT(commandBuffer == VK_NULL_HANDLE);
    DAWN_ASSERT(commandPool == VK_NULL_HANDLE);
    DAWN_ASSERT(commandBufferList.empty());
    DAWN_ASSERT(commandPoolList.empty());
    DAWN_ASSERT(waitSemaphores.empty());
    DAWN_ASSERT(signalSemaphores.empty());
    DAWN_ASSERT(tempBuffers.empty());
    DAWN_ASSERT(specialSyncTextures.empty());
    DAWN_ASSERT(mappableBuffersForEagerTransition.empty());
    DAWN_ASSERT(!needsSubmit);
    DAWN_ASSERT(!used);
    DAWN_ASSERT(!hasRecordedRenderPass);
}

void CommandRecordingContext::CheckBufferNeedsEagerTransition(Buffer* buffer,
                                                              wgpu::BufferUsage usage) {
    if (!(usage & kMappableBufferUsages) && (buffer->GetInternalUsage() & kMappableBufferUsages)) {
        mappableBuffersForEagerTransition.insert(buffer);
    }
}

void CommandRecordingContext::EmitBufferBarrierIfNecessary(Device* device,
                                                           const BufferBarrier& barrier) {
    if (barrier.IsEmpty()) {
        return;
    }

    VkMemoryBarrier vkBarrier;
    vkBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    vkBarrier.pNext = nullptr;
    vkBarrier.srcAccessMask = barrier.srcAccessMask;
    vkBarrier.dstAccessMask = barrier.dstAccessMask;

    device->fn.CmdPipelineBarrier(commandBuffer, barrier.srcStages, barrier.dstStages, 0, 1,
                                  &vkBarrier, 0, nullptr, 0, nullptr);
}

std::vector<CommandPoolAndBuffer> CommandRecordingContext::AcquireCommands() {
    DAWN_ASSERT(commandPoolList.size() == commandBufferList.size());
    std::vector<CommandPoolAndBuffer> commands;
    commands.reserve(commandBufferList.size());
    for (size_t i = 0; i < commandBufferList.size(); ++i) {
        commands.push_back({commandPoolList[i], commandBufferList[i]});
    }
    commandPoolList.clear();
    commandBufferList.clear();
    commandPool = VK_NULL_HANDLE;
    commandBuffer = VK_NULL_HANDLE;
    return commands;
}

void CommandRecordingContext::ResetWaitSemaphores(Device* device) {
    for (VkSemaphore semaphore : waitSemaphores) {
        device->GetFencedDeleter()->DeleteWhenUnused(semaphore);
    }
    waitSemaphores.clear();
}

void CommandRecordingContext::Reset(Device* device) {
    DAWN_ASSERT(commandBuffer == VK_NULL_HANDLE);
    DAWN_ASSERT(commandPool == VK_NULL_HANDLE);
    DAWN_ASSERT(commandBufferList.empty());
    DAWN_ASSERT(commandPoolList.empty());

    ResetWaitSemaphores(device);
    signalSemaphores.clear();

    tempBuffers.clear();
    specialSyncTextures.clear();
    mappableBuffersForEagerTransition.clear();

    needsSubmit = false;
    used = false;
    hasRecordedRenderPass = false;
}

}  // namespace dawn::native::vulkan
