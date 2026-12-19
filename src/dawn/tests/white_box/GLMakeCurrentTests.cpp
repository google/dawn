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

#include <memory>
#include <utility>

#include "dawn/native/OpenGLBackend.h"
#include "src/dawn/native/opengl/ContextEGL.h"
#include "src/dawn/native/opengl/DeviceGL.h"
#include "src/dawn/tests/DawnTest.h"

namespace dawn::native::opengl {
namespace {

class GLMakeCurrentTests : public DawnTest {
  protected:
    void SetUp() override {
        DawnTest::SetUp();
        DAWN_TEST_UNSUPPORTED_IF(UsesWire());
        DAWN_TEST_UNSUPPORTED_IF(IsImplicitDeviceSyncEnabled());
    }

    bool BindsContextOnlyDuringUse() const {
        return HasToggleEnabled("gl_make_current_during_use_only");
    }
};

// Test that MakeGLCurrent keeps the GL context current across multiple Dawn commands and releases
// it when the returned RAII object goes out of scope.
TEST_P(GLMakeCurrentTests, BatchCommandsWithinScope) {
    Device* deviceGL = ToBackend(FromAPI(device.Get()));
    const EGLFunctions& egl = deviceGL->GetEGL(/*makeCurrent=*/false);

    EXPECT_FALSE(deviceGL->GetContext()->IsInScopedMakeCurrent());
    EGLContext prevContext = egl.GetCurrentContext();
    if (BindsContextOnlyDuringUse()) {
        EXPECT_EQ(prevContext, EGL_NO_CONTEXT);
    }

    wgpu::Buffer dstBuffer;
    constexpr uint32_t kData = 0x12345678;
    {
        auto scopedGL = native::opengl::MakeGLCurrent(device.Get());
        EXPECT_TRUE(deviceGL->GetContext()->IsInScopedMakeCurrent());
        EGLContext currentContext = egl.GetCurrentContext();
        EXPECT_NE(currentContext, EGL_NO_CONTEXT);

        wgpu::BufferDescriptor srcDesc;
        srcDesc.size = sizeof(kData);
        srcDesc.usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst;
        wgpu::Buffer srcBuffer = device.CreateBuffer(&srcDesc);
        EXPECT_TRUE(deviceGL->GetContext()->IsInScopedMakeCurrent());
        EXPECT_EQ(egl.GetCurrentContext(), currentContext);

        wgpu::BufferDescriptor dstDesc;
        dstDesc.size = sizeof(kData);
        dstDesc.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::CopySrc;
        dstBuffer = device.CreateBuffer(&dstDesc);
        EXPECT_TRUE(deviceGL->GetContext()->IsInScopedMakeCurrent());
        EXPECT_EQ(egl.GetCurrentContext(), currentContext);

        queue.WriteBuffer(srcBuffer, 0, &kData, sizeof(kData));
        EXPECT_TRUE(deviceGL->GetContext()->IsInScopedMakeCurrent());
        EXPECT_EQ(egl.GetCurrentContext(), currentContext);

        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        encoder.CopyBufferToBuffer(srcBuffer, 0, dstBuffer, 0, sizeof(kData));
        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);
        EXPECT_TRUE(deviceGL->GetContext()->IsInScopedMakeCurrent());
        EXPECT_EQ(egl.GetCurrentContext(), currentContext);
    }

    EXPECT_FALSE(deviceGL->GetContext()->IsInScopedMakeCurrent());
    if (BindsContextOnlyDuringUse()) {
        EXPECT_EQ(egl.GetCurrentContext(), prevContext);
    }

    EXPECT_BUFFER_U32_EQ(kData, dstBuffer, 0);
}

// Test that nested MakeGLCurrent scopes keep the GL context current until the outermost scope
// exits.
TEST_P(GLMakeCurrentTests, NestedScopes) {
    Device* deviceGL = ToBackend(FromAPI(device.Get()));
    const EGLFunctions& egl = deviceGL->GetEGL(/*makeCurrent=*/false);

    EGLContext prevContext = egl.GetCurrentContext();
    EXPECT_FALSE(deviceGL->GetContext()->IsInScopedMakeCurrent());

    {
        auto outerScope = native::opengl::MakeGLCurrent(device.Get());
        EXPECT_TRUE(deviceGL->GetContext()->IsInScopedMakeCurrent());
        EGLContext outerContext = egl.GetCurrentContext();
        EXPECT_NE(outerContext, EGL_NO_CONTEXT);

        {
            auto innerScope = native::opengl::MakeGLCurrent(device.Get());
            EXPECT_TRUE(deviceGL->GetContext()->IsInScopedMakeCurrent());
            EXPECT_EQ(egl.GetCurrentContext(), outerContext);
        }

        // Context should still be current after inner scope exits.
        EXPECT_TRUE(deviceGL->GetContext()->IsInScopedMakeCurrent());
        EXPECT_EQ(egl.GetCurrentContext(), outerContext);
    }

    EXPECT_FALSE(deviceGL->GetContext()->IsInScopedMakeCurrent());
    if (BindsContextOnlyDuringUse()) {
        EXPECT_EQ(egl.GetCurrentContext(), prevContext);
    }
}

// Test that std::unique_ptr<ScopedGLMakeCurrent> keeps the context current across moves.
TEST_P(GLMakeCurrentTests, MoveSemantics) {
    Device* deviceGL = ToBackend(FromAPI(device.Get()));
    const EGLFunctions& egl = deviceGL->GetEGL(/*makeCurrent=*/false);

    EGLContext prevContext = egl.GetCurrentContext();

    {
        std::unique_ptr<native::opengl::ScopedGLMakeCurrent> movedAssigned;
        {
            auto scope1 = native::opengl::MakeGLCurrent(device.Get());
            EXPECT_NE(scope1, nullptr);
            EXPECT_TRUE(deviceGL->GetContext()->IsInScopedMakeCurrent());

            auto scope2 = std::move(scope1);
            EXPECT_TRUE(deviceGL->GetContext()->IsInScopedMakeCurrent());

            movedAssigned = std::move(scope2);
            EXPECT_TRUE(deviceGL->GetContext()->IsInScopedMakeCurrent());
        }
        // Context must remain current after moved-from objects are destroyed.
        EXPECT_TRUE(deviceGL->GetContext()->IsInScopedMakeCurrent());
        EXPECT_NE(egl.GetCurrentContext(), EGL_NO_CONTEXT);
    }

    EXPECT_FALSE(deviceGL->GetContext()->IsInScopedMakeCurrent());
    if (BindsContextOnlyDuringUse()) {
        EXPECT_EQ(egl.GetCurrentContext(), prevContext);
    }
}

DAWN_INSTANTIATE_TEST(GLMakeCurrentTests,
                      OpenGLBackend(),
                      OpenGLBackend({"gl_make_current_during_use_only"}),
                      OpenGLESBackend(),
                      OpenGLESBackend({"gl_make_current_during_use_only"}));

}  // anonymous namespace
}  // namespace dawn::native::opengl
