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

#include "src/dawn/native/opengl/ComputePipelineGL.h"

#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "src/dawn/native/TintUtils.h"
#include "src/dawn/native/opengl/DeviceGL.h"
#include "src/dawn/native/opengl/ImmediatesLayoutGL.h"
#include "src/dawn/native/opengl/UtilsGL.h"
#include "tint/tint.h"

namespace dawn::native::opengl {

// static
Ref<ComputePipeline> ComputePipeline::CreateUninitialized(
    Device* device,
    const UnpackedPtr<ComputePipelineDescriptor>& descriptor) {
    return AcquireRef(new ComputePipeline(device, descriptor));
}

ComputePipeline::~ComputePipeline() = default;

void ComputePipeline::DestroyImpl(DestroyReason reason) {
    ComputePipelineBase::DestroyImpl(reason);
    IgnoreErrors(
        ToBackend(GetDevice())
            ->EnqueueDestroyGL(this, &ComputePipeline::GetProgramHandle, reason,
                               [](const OpenGLFunctions& gl, GLuint program) -> MaybeError {
                                   DAWN_GL_TRY_IGNORE_ERRORS(gl, DeleteProgram(program));
                                   return {};
                               }));
}

ResultOrUnknownError<Extent3D> ComputePipeline::InitializeImpl() {
    if (GetDevice()->IsToggleEnabled(Toggle::GuardControlFlowConditions) ||
        GetDevice()->IsToggleEnabled(Toggle::SplitEntryBlockForLargeArrays) ||
        GetDevice()->IsToggleEnabled(Toggle::GuardConversionsAndBitcasts) ||
        GetDevice()->IsToggleEnabled(Toggle::GuardU32DivMod)) {
        mImmediateMask |= GetImmediateBlockBits(offsetof(ComputeImmediates, nonConstantZero),
                                                sizeof(NonConstantZero));
    }

    auto layout = ToBackend(GetLayout());
    Extent3D workgroupSize;
    std::set<CombinedSampler> combinedSamplers;
    std::unordered_map<SingleShaderStage, std::string> shaders;
    DAWN_TRY(InitializeShaders(
        ToBackend(GetDevice())->GetGL(false), layout, GetAllStages(), mImmediateMask,
        /* bgraSwizzleAttributes */ {}, &workgroupSize, &combinedSamplers, &shaders));

    DAWN_TRY(ToBackend(GetDevice())
                 ->EnqueueGL([self = Ref<ComputePipeline>(this), combinedSamplers,
                              shaders](const OpenGLFunctions& gl) -> MaybeError {
                     return self->InitializeBase(gl, ToBackend(self->GetLayout()),
                                                 self->GetAllStages(), self->mImmediateMask,
                                                 combinedSamplers, shaders);
                 }));

    return workgroupSize;
}

MaybeError ComputePipeline::ApplyNow(const OpenGLFunctions& gl) {
    DAWN_TRY(PipelineGL::ApplyNow(gl, ToBackend(GetLayout())));
    return {};
}

GLuint ComputePipeline::GetProgramHandle() const {
    return mProgram;
}

}  // namespace dawn::native::opengl
