// Copyright 2024 The Dawn & Tint Authors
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

#include "JNIContext.h"

#if defined(__ANDROID__)
#include <android/native_window.h>
#include <android/native_window_jni.h>
#endif

#include <algorithm>

#include "JNIClasses.h"
#include "src/utils/assert.h"
#include "structures.h"

namespace dawn::kotlin_api {

JNIContext::JNIContext(JNIEnv* env) : env(env) {}

JavaVM* JNIContext::GetJavaVM(JNIEnv* env) {
    static JavaVM* sJvm = [env]() {
        JavaVM* vm = nullptr;
        jint result = env->GetJavaVM(&vm);
        DAWN_CHECK(result == JNI_OK && vm != nullptr);
        return vm;
    }();
    return sJvm;
}

JNIContext::~JNIContext() {
    for (auto [s, utf] : mStringsToRelease) {
        env->ReleaseStringUTFChars(s, utf);
    }
#if defined(__ANDROID__)
    for (void* window : mNativeWindowsToRelease) {
        ANativeWindow_release(static_cast<ANativeWindow*>(window));
    }
#endif
}

void JNIContext::ReleasePendingCallbacks() {
    for (auto& callback : pendingCallbacks) {
        callback.release();
    }
    pendingCallbacks.clear();
}

const char* JNIContext::GetStringUTFChars(jstring s) {
    const char* utf = env->GetStringUTFChars(s, nullptr);
    if (utf != nullptr) {
        mStringsToRelease.emplace_back(s, utf);
    }
    return utf;
}

void* JNIContext::AcquireNativeWindow(jobject surface) {
#if defined(__ANDROID__)
    if (!surface) {
        return nullptr;
    }
    ANativeWindow* window = ANativeWindow_fromSurface(env, surface);
    if (window != nullptr) {
        mNativeWindowsToRelease.push_back(window);
    }
    return window;
#else
    (void)surface;
    return nullptr;
#endif
}

void* JNIContext::AllocateRaw(size_t size, size_t alignment) {
    if (mBumpBlocks.empty()) {
        void* ptr = mInlineBuffer + mInlineOffset;
        size_t space = kInlineBufferSize - mInlineOffset;
        if (std::align(alignment, size, ptr, space)) {
            mInlineOffset = kInlineBufferSize - space + size;
            return ptr;
        }
    }
    if (!mBumpBlocks.empty()) {
        BumpBlock& block = mBumpBlocks.back();
        void* ptr = block.data.get() + block.offset;
        size_t space = block.size - block.offset;
        if (std::align(alignment, size, ptr, space)) {
            // std::align decreases `space` by the padding used.
            block.offset = block.size - space + size;
            return ptr;
        }
    }

    if (size > std::numeric_limits<size_t>::max() - (alignment - 1)) {
        ThrowIllegalArgumentException("Allocation size overflow");
        return nullptr;
    }

    size_t allocSize = std::max(size + alignment - 1, kDefaultBumpBlockSize);
    mBumpBlocks.push_back({std::unique_ptr<std::byte[]>(new std::byte[allocSize]), allocSize, 0});

    BumpBlock& block = mBumpBlocks.back();
    void* ptr = block.data.get();
    size_t space = block.size;
    std::align(alignment, size, ptr, space);  // Guaranteed to succeed
    block.offset = block.size - space + size;
    return ptr;
}

void JNIContext::ThrowIllegalArgumentException(const char* message) {
    env->ThrowNew(JNIClasses::getInstance(env)->javaIllegalArgumentException, message);
}

}  // namespace dawn::kotlin_api
