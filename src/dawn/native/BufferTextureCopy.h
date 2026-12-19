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

#ifndef SRC_DAWN_NATIVE_BUFFERTEXTURECOPY_H_
#define SRC_DAWN_NATIVE_BUFFERTEXTURECOPY_H_

#include <cstdint>

#include "src/dawn/common/StackAllocated.h"
#include "src/dawn/native/BlockInfo.h"
#include "src/dawn/native/Forward.h"

namespace dawn::native {

// Non-owning stack-allocated descriptors for buffer/texture copy operations outside of recorded
// command streams. Recorded commands use BufferCopyCmd / TextureCopyCmd in Commands.h.
struct BufferCopy : public StackAllocated {
    BufferBase* buffer = nullptr;
    uint64_t offset = 0;
    BlockCount blocksPerRow = BlockCount(0u);
    BlockCount rowsPerImage = BlockCount(0u);
};

struct TextureCopy : public StackAllocated {
    TextureBase* texture = nullptr;
    uint32_t mipLevel = 0;
    TexelOrigin3D origin;  // Texels / array layer
    Aspect aspect = Aspect::None;
};

// Returns the TexelBlockInfo for t's texture and aspect.
const TexelBlockInfo& GetBlockInfo(const TextureCopy& t);

}  // namespace dawn::native

#endif  // SRC_DAWN_NATIVE_BUFFERTEXTURECOPY_H_
