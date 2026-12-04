// Copyright 2025 The Dawn & Tint Authors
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
{% from 'art/api_jni_types.cpp' import needs_global_clz with context %}

#ifndef WEBGPU_JNI_JNICLASSES_H_
#define WEBGPU_JNI_JNICLASSES_H_

#include <jni.h>
#include <webgpu/webgpu.h>

namespace dawn::kotlin_api {

class ScopedJVMAttachment {
  public:
    explicit ScopedJVMAttachment(JavaVM* jvm);
    ~ScopedJVMAttachment();

    ScopedJVMAttachment(const ScopedJVMAttachment&) = delete;
    ScopedJVMAttachment& operator=(const ScopedJVMAttachment&) = delete;

    JNIEnv* GetEnv() const { return mEnv; }
    bool NeedsDetach() const { return mNeedsDetach; }

  private:
    JavaVM* mJvm = nullptr;
    JNIEnv* mEnv = nullptr;
    bool mNeedsDetach = false;
};

// Manages pending JNI exceptions and temporary local references across a single native->Kotlin
// callback invocation. On an already-attached thread (`needsDetach == false`), if an earlier
// callback in the same Dawn call (for example, inside wgpuInstanceProcessEvents or
// wgpuDeviceDestroy) left a pending exception on `env`, this temporarily clears it so the current
// callback can run cleanly without being dropped or triggering CheckJNI errors, then restores it
// on exit (attaching any newly thrown exception via Throwable.addSuppressed). On a newly attached
// native worker thread (`needsDetach == true`), any exception thrown during the callback is
// forwarded to the thread's UncaughtExceptionHandler (falling back to
// Thread.getDefaultUncaughtExceptionHandler() when the thread uses its ThreadGroup or returns no
// handler), calling std::abort() if no handler is configured or if the handler itself throws so
// execution does not return into Dawn's native worker loop.
class ScopedCallbackException {
  public:
    ScopedCallbackException(JNIEnv* env, bool needsDetach, jint localFrameCapacity = 16);
    ~ScopedCallbackException();

    ScopedCallbackException(const ScopedCallbackException&) = delete;
    ScopedCallbackException& operator=(const ScopedCallbackException&) = delete;

    bool HasLocalFrame() const { return mHasLocalFrame; }

  private:
    JNIEnv* mEnv = nullptr;
    bool mNeedsDetach = false;
    bool mHasLocalFrame = false;
    jthrowable mSavedException = nullptr;
};

class JNIClasses {
    public:
         static JNIClasses* getInstance(JNIEnv* env);
        {% for entity in has_kotlin_classes %}
            {% if needs_global_clz(entity) %}
                jclass {{ entity.name.camelCase() }};
            {% endif %}
            {% if entity.category == 'callback function' %}
                jclass {{ entity.name.camelCase() }}Runnable;
                jmethodID {{ entity.name.camelCase() }}RunnableCtor;
            {% elif entity.category == 'object' %}
                jfieldID {{ entity.name.camelCase() }}Handle;
                jmethodID {{ entity.name.camelCase() }}Ctor;
            {% elif entity.category == 'structure' %}
                {% if entity.needs_n2k %}
                    jmethodID {{ entity.name.camelCase() }}Ctor;
                {% endif %}
                {% if entity.needs_k2n %}
                    {% for member in kotlin_record_members(entity.members) %}
                        jmethodID {{ entity.name.camelCase() }}Get{{ member.name.CamelCase() }};
                    {% endfor %}
                    {% for child in chain_children[entity.name.get()] %}
                        jmethodID {{ entity.name.camelCase() }}Get{{ child.name.CamelCase() }};
                    {% endfor %}
                {% endif %}
            {% endif %}
        {% endfor %}
        jclass gpuCallbackRunnable;
        jmethodID gpuCallbackRunnableCtor;
        jclass gpuCallbackErrorTypeRunnable;
        jmethodID gpuCallbackErrorTypeRunnableCtor;
        jclass gpuCallbackVoidRunnable;
        jmethodID gpuCallbackVoidRunnableCtor;
        jclass dawnException;
        jclass webGpuException;
        jmethodID webGpuExceptionCtor;
        jclass stringClass;
        jclass gpuHardwareBufferExternalTexture;
        jmethodID gpuHardwareBufferExternalTextureCtor;
        jclass gpuHardwareBufferTexture;
        jmethodID gpuHardwareBufferTextureCtor;
        jclass javaIllegalArgumentException;
        jclass javaIllegalStateException;
        jclass javaUnsupportedOperationException;
        jclass javaThread;
        jmethodID executorExecute;
        jmethodID objectToString;
        jmethodID throwableAddSuppressed;
        jmethodID threadCurrentThread;
        jmethodID threadGetUncaughtExceptionHandler;
        jmethodID threadGetThreadGroup;
        jmethodID threadGetDefaultUncaughtExceptionHandler;
        jmethodID uncaughtExceptionHandlerUncaughtException;
        jmethodID pfdGetFd;
        // Special handling for GPUImportedHardwareBuffer, to prevent lookup on every frame.
        {% for entity in has_kotlin_classes if entity.category == 'structure' %}
            {% for field in entity.extra_jni_fields | default([]) %}
                jfieldID {{ field.name }};
            {% endfor %}
        {% endfor %}
    private:
        JNIClasses(JNIEnv *env);
};

}  // namespace dawn::kotlin_api

#endif  // WEBGPU_JNI_JNICLASSES_H_
