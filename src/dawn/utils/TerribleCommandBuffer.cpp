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

#include "src/dawn/utils/TerribleCommandBuffer.h"

#include "dawn/wire/WireClient.h"
#include "dawn/wire/WireServer.h"
#include "src/dawn/common/MatchVariant.h"
#include "src/utils/assert.h"
#include "src/utils/compiler.h"

namespace dawn::utils {

// SAFETY: mBackingBuffer will be suballocated into serialized cmds, which will be initialized.
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
TerribleCommandBuffer::TerribleCommandBuffer() : mBuffer(mBackingBuffer) {}

// SAFETY: mBackingBuffer will be suballocated into serialized cmds, which will be initialized.
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
TerribleCommandBuffer::TerribleCommandBuffer(dawn::wire::WireServer* server)
    : mBuffer(mBackingBuffer) {
    SetHandler(server);
}

// SAFETY: mBackingBuffer will be suballocated into serialized cmds, which will be initialized.
// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
TerribleCommandBuffer::TerribleCommandBuffer(dawn::wire::WireClient* client)
    : mBuffer(mBackingBuffer) {
    SetHandler(client);
}

void TerribleCommandBuffer::SetHandler(std::nullptr_t) {
    mHandler = std::monostate{};
}

void TerribleCommandBuffer::SetHandler(dawn::wire::WireServer* server) {
    if (server == nullptr) {
        mHandler = std::monostate{};
    } else {
        mHandler = server;
    }
}

void TerribleCommandBuffer::SetHandler(dawn::wire::WireClient* client) {
    if (client == nullptr) {
        mHandler = std::monostate{};
    } else {
        mHandler = client;
    }
}

size_t TerribleCommandBuffer::GetMaximumAllocationSize() const {
    return mBackingBuffer.size();
}

std::optional<std::span<volatile std::byte>> TerribleCommandBuffer::GetCommandSpace(size_t size) {
    if (size > mBackingBuffer.size()) {
        return std::nullopt;
    }

    if (mBuffer.size() - size < mOffset) {
        if (!Flush()) {
            return std::nullopt;
        }
        return GetCommandSpace(size);
    }

    std::span<volatile std::byte> result = mBuffer.subspan(mOffset, size);
    mOffset += size;
    return result;
}

bool TerribleCommandBuffer::Flush() {
    Span<std::byte> flushRange = mBuffer.subspan(mLastFlushedOffset, mOffset - mLastFlushedOffset);
    mLastFlushedOffset = mOffset;

    bool success = MatchVariant(
        mHandler,
        [&](dawn::wire::WireClient* client) {
            // Queue the serialized bytes first and then drain them via HandleCommands({}) so tests
            // using TerribleCommandBuffer exercise WireClient's queued command path by default.
            // Because QueueCommands() copies the bytes out of mBuffer, reset the offsets before
            // handling commands so any re-entrant writes from callbacks can reuse the full buffer.
            if (!flushRange.empty()) {
                client->QueueCommands(flushRange);
            }
            if (mLastFlushedOffset == mOffset) {
                mOffset = 0;
                mLastFlushedOffset = 0;
            }
            return client->HandleCommands({});
        },
        [&](dawn::wire::WireServer* server) { return server->HandleCommands(flushRange); },
        [](std::monostate) -> bool { DAWN_UNREACHABLE(); });

    // After a flush, we can only reset |mOffset| to 0 if both offsets are equal. Otherwise, there
    // are unflushed commands, likely queued as a part of the last flush, so defer resetting
    // |mOffset| until those have been processed as well.
    if (mLastFlushedOffset == mOffset) {
        mOffset = 0;
        mLastFlushedOffset = 0;
    }
    return success;
}

bool TerribleCommandBuffer::Empty() {
    return mOffset == 0;
}

size_t TerribleCommandBuffer::GetOffsetForTesting() const {
    return mOffset;
}

void TerribleCommandBuffer::SetOffsetForTesting(size_t offset) {
    mOffset = offset;
}

Span<const std::byte> TerribleCommandBuffer::GetContentSubrange(size_t startOffset,
                                                                size_t endOffset) {
    DAWN_ASSERT(endOffset >= startOffset);
    return mBuffer.subspan(startOffset, endOffset - startOffset);
}

}  // namespace dawn::utils
