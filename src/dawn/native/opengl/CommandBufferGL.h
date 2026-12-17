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

#ifndef SRC_DAWN_NATIVE_OPENGL_COMMANDBUFFERGL_H_
#define SRC_DAWN_NATIVE_OPENGL_COMMANDBUFFERGL_H_

#include "src/dawn/native/CommandBuffer.h"
#include "src/utils/span.h"

namespace dawn::native {
struct BeginRenderPassCmd;
}  // namespace dawn::native

namespace dawn::native::opengl {

class Device;
struct OpenGLFunctions;

class CommandBuffer final : public CommandBufferBase {
  public:
    CommandBuffer(CommandEncoder* encoder, const CommandBufferDescriptor* descriptor);

    MaybeError RecordCommands(const OpenGLFunctions& gl);

  private:
    MaybeError RecordComputePass(const OpenGLFunctions& gl);
    MaybeError RecordRenderPass(BeginRenderPassCmd* renderPass,
                                const OpenGLFunctions& gl,
                                PassIndex renderPassIndex);
};

// Uploads the texels of `copySize` laid out in `data` by `dataLayout` to `destination` with
// glTexSubImage*, reading `data` as client memory: no buffer must be bound to
// GL_PIXEL_UNPACK_BUFFER. Crashes instead of reading out of bounds if `data` is too small.
MaybeError DoTexSubImage(const OpenGLFunctions& gl,
                         const TextureCopy& destination,
                         Span<const std::byte> data,
                         const TexelCopyBufferLayout& dataLayout,
                         const TexelExtent3D& copySize);

// Same as DoTexSubImage but reads the texels from the buffer bound to GL_PIXEL_UNPACK_BUFFER,
// starting `bufferOffset` + `dataLayout.offset` bytes in the buffer.
MaybeError DoTexSubImageFromPixelUnpackBuffer(const OpenGLFunctions& gl,
                                              const TextureCopy& destination,
                                              uint64_t bufferOffset,
                                              const TexelCopyBufferLayout& dataLayout,
                                              const TexelExtent3D& copySize);

// Returns true if `texture` is a bgra8unorm texture stored as GL_RGBA8 with its channels in RGBA
// order (OpenGL ES without BGRA textures), so texel data must be swizzled before being uploaded.
bool NeedsBGRASwizzleForUpload(const TextureBase* texture);

// Swaps the R and B channels of the 4-byte texels of `copySize` laid out in `data` by `dataLayout`.
void SwizzleBGRA8Texels(Span<std::byte> data,
                        const TexelCopyBufferLayout& dataLayout,
                        const Extent3D& copySize);
}  // namespace dawn::native::opengl

#endif  // SRC_DAWN_NATIVE_OPENGL_COMMANDBUFFERGL_H_
