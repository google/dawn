//* Copyright 2024 The Dawn & Tint Authors
//*
//* Redistribution and use in source and binary forms, with or without
//* modification, are permitted provided that the following conditions are met:
//*
//* 1. Redistributions of source code must retain the above copyright notice, this
//*    list of conditions and the following disclaimer.
//*
//* 2. Redistributions in binary form must reproduce the above copyright notice,
//*    this list of conditions and the following disclaimer in the documentation
//*    and/or other materials provided with the distribution.
//*
//* 3. Neither the name of the copyright holder nor the names of its
//*    contributors may be used to endorse or promote products derived from
//*    this software without specific prior written permission.
//*
//* THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
//* AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
//* IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
//* DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
//* FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
//* DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
//* SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
//* CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
//* OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
//* OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
{% from 'art/api_jni_types.cpp' import arg_to_jni_type, convert_to_kotlin, jni_signature, member_needs_k2n_local_release, member_needs_n2k_local_release with context %}
{% from 'art/kotlin_record_conversion.cpp' import define_kotlin_record_structure, define_kotlin_to_struct_conversion with context %}
#include "structures.h"

#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

#include <jni.h>
#include <webgpu/webgpu.h>

#if defined(__ANDROID__) || defined(__linux__)
#include <sys/prctl.h>
#endif

#include "src/utils/assert.h"
#include "src/utils/log.h"
#include "JNIClasses.h"
#include "JNIContext.h"

// Converts Kotlin objects representing Dawn structures into native structures that can be passed
// into the native Dawn API.

namespace dawn::kotlin_api {

static std::mutex gDeviceCallbacksMutex;
static std::unordered_map<WGPUDevice, std::vector<std::shared_ptr<UserData>>> gDeviceCallbacks;

ScopedJVMAttachment::ScopedJVMAttachment(JavaVM* jvm) : mJvm(jvm) {
    if (!mJvm) {
        return;
    }
    jint getEnvResult = mJvm->GetEnv(reinterpret_cast<void**>(&mEnv), JNI_VERSION_1_6);
    if (getEnvResult == JNI_OK) {
        return;
    }
    if (getEnvResult != JNI_EDETACHED) {
        mEnv = nullptr;
        return;
    }

    // Attach under the kernel thread name (for example "DawnWorker" on Dawn's async worker pool)
    // so the JVM does not overwrite it with a generic "Thread-N" name.
    char threadName[16] = "DawnCallback";
#if defined(__ANDROID__) || defined(__linux__)
    char kernelName[16] = {};
    if (prctl(PR_GET_NAME, kernelName, 0, 0, 0) == 0 && kernelName[0] != '\0') {
        std::memcpy(threadName, kernelName, sizeof(threadName));
        threadName[sizeof(threadName) - 1] = '\0';
    }
#endif
    JavaVMAttachArgs attachArgs = {JNI_VERSION_1_6, threadName, nullptr};
#ifdef _JAVASOFT_JNI_H_
    jint attachResult = mJvm->AttachCurrentThread(reinterpret_cast<void**>(&mEnv), &attachArgs);
#else
    jint attachResult = mJvm->AttachCurrentThread(&mEnv, &attachArgs);
#endif
    if (attachResult == JNI_OK) {
        mNeedsDetach = true;
    } else {
        mEnv = nullptr;
    }
}

ScopedJVMAttachment::~ScopedJVMAttachment() {
    if (mNeedsDetach) {
        if (mEnv && mEnv->ExceptionCheck()) {
            mEnv->ExceptionDescribe();
            mEnv->ExceptionClear();
        }
        mJvm->DetachCurrentThread();
    }
}

UserData::~UserData() {
    ScopedJVMAttachment attachment(jvm);
    if (JNIEnv* env = attachment.GetEnv()) {
        if (callback) env->DeleteGlobalRef(callback);
        if (executor) env->DeleteGlobalRef(executor);
    }
    recurringCallbacks.clear();
}

void RegisterDeviceCallbacks(WGPUDevice device, const std::vector<std::shared_ptr<UserData>>& callbacks) {
    if (callbacks.empty()) return;
    std::lock_guard<std::mutex> lock(gDeviceCallbacksMutex);
    auto& list = gDeviceCallbacks[device];
    list.insert(list.end(), callbacks.begin(), callbacks.end());
}

void FreeDeviceCallbacks(WGPUDevice device) {
    std::vector<std::shared_ptr<UserData>> callbacksToFree;
    {
        std::lock_guard<std::mutex> lock(gDeviceCallbacksMutex);
        auto it = gDeviceCallbacks.find(device);
        if (it != gDeviceCallbacks.end()) {
            callbacksToFree = std::move(it->second);
            gDeviceCallbacks.erase(it);
        }
    }
    if (!callbacksToFree.empty()) {
        ScopedJVMAttachment attachment(
            callbacksToFree.front() ? callbacksToFree.front()->jvm : nullptr);
        callbacksToFree.clear();
    }
}

// Helper functions to call the correct JNIEnv::Call*Method depending on what return type we expect.
void CallGetter(JNIEnv* env, jmethodID getter, jobject obj, jboolean* result) {
    *result = env->CallBooleanMethod(obj, getter);
}
void CallGetter(JNIEnv* env, jmethodID getter, jobject obj, jbyte* result) {
    *result = env->CallByteMethod(obj, getter);
}
void CallGetter(JNIEnv* env, jmethodID getter, jobject obj, jchar* result) {
    *result = env->CallCharMethod(obj, getter);
}
void CallGetter(JNIEnv* env, jmethodID getter, jobject obj, jshort* result) {
    *result = env->CallShortMethod(obj, getter);
}
void CallGetter(JNIEnv* env, jmethodID getter, jobject obj, jint* result) {
    *result = env->CallIntMethod(obj, getter);
}
void CallGetter(JNIEnv* env, jmethodID getter, jobject obj, jlong* result) {
    *result = env->CallLongMethod(obj, getter);
}
void CallGetter(JNIEnv* env, jmethodID getter, jobject obj, jfloat* result) {
    *result = env->CallFloatMethod(obj, getter);
}
void CallGetter(JNIEnv* env, jmethodID getter, jobject obj, jdouble* result) {
    *result = env->CallDoubleMethod(obj, getter);
}
template <typename T>
void CallGetter(JNIEnv* env, jmethodID getter, jobject obj, T** result) {
    *result = reinterpret_cast<T*>(env->CallObjectMethod(obj, getter));
}

// Special-case [Nullable]StringView
void ToNative(JNIContext* c, JNIEnv* env, jstring obj, WGPUStringView* s) {
    if (obj == nullptr) {
        *s = {nullptr, WGPU_STRLEN};
        return;
    }
    const char* chars = c->GetStringUTFChars(obj);
    if (!chars || env->ExceptionCheck()) {
        *s = {nullptr, WGPU_STRLEN};
        return;
    }
    *s = {chars, static_cast<size_t>(env->GetStringUTFLength(obj))};
}

jobject ToKotlin(JNIEnv* env, const WGPUStringView* s) {
    if (s->length == WGPU_STRLEN) {
        if (s->data == nullptr) {
            return nullptr;
        }
        return env->NewStringUTF(s->data);
    }
    std::string nullTerminated(s->data, s->length);
    return env->NewStringUTF(nullTerminated.c_str());
}

{%- for structure in by_category['structure'] if include_structure(structure) %}
    {% if structure.needs_n2k %}

        //* Native -> Kotlin converter.
        //* TODO(b/354411474): Filter the structures for which to add a ToKotlin conversion.
        jobject ToKotlin(JNIEnv *env, const {{ as_cType(structure.name) }}* input) {
            if (!input) {
                return nullptr;
            }
            JNIClasses* classes = JNIClasses::getInstance(env);
            //* Make a new Kotlin object to receive a copy of the structure.
            jclass clz = classes->{{ structure.name.camelCase() }};
            jmethodID ctor = classes->{{ structure.name.camelCase() }}Ctor;
            //* Each field converted using the individual value converter.
            {% set local_refs = [] %}
            {% for member in kotlin_record_members(structure.members) %}
                {% if member.chained_struct is not defined %}
                    {{ convert_to_kotlin('input->' + member.name.camelCase(), member.name.camelCase(),
                                         'input->' + member.length.name.camelCase() if member.length and member.length != 'constant' else (member.constant_length | string if member.length == 'constant' and member.constant_length != 1 else None),
                                         member) | indent(4) -}}
                    {% if member_needs_n2k_local_release(member) %}
                        {% do local_refs.append(member.name.camelCase()) %}
                        if (env->ExceptionCheck()) {
                            {% for ref in local_refs %}
                                env->DeleteLocalRef({{ ref }});
                            {% endfor %}
                            return nullptr;
                        }
                    {% endif %}
                {% endif %}
            {% endfor %}
            //* Allow conversion of every child structure.
            {%- for structure in chain_children[structure.name.get()] %}
                jobject {{ structure.name.camelCase() }} = nullptr;
            {% endfor %}
            //* Walk the chain to find and convert (recursively) all child structures.
            {%- if chain_children[structure.name.get()] %}
                for (const WGPUChainedStruct* child = input->nextInChain;
                        child != nullptr; child = child->next) {
                    switch (child->sType) {
                        {% for child_struct in chain_children[structure.name.get()] %}
                            case WGPUSType_{{ child_struct.name.CamelCase() }}:
                                {{ child_struct.name.camelCase() }} = ToKotlin(env,
                                        reinterpret_cast<const {{ as_cType(child_struct.name) }}*>(child));
                                if (env->ExceptionCheck()) {
                                    {% for ref in local_refs %}
                                        env->DeleteLocalRef({{ ref }});
                                    {% endfor %}
                                    {% for prev_child in chain_children[structure.name.get()] %}
                                        env->DeleteLocalRef({{ prev_child.name.camelCase() }});
                                    {% endfor %}
                                    return nullptr;
                                }
                                break;
                        {% endfor %}
                            default:
                                DAWN_UNREACHABLE();
                    }
                }
            {% endif %}

            //* Now all the fields are converted, invoke the constructor.
            jobject converted = env->NewObject(
                clz,
                ctor
            {%- for member in kotlin_record_members(structure.members) %},
                {%- if member.type.category == 'kotlin type' -%}
                    nullptr  {#- We can't make these. TODO(b/451995459): Don't even create the converter. #}
                {%- elif member.chained_struct is defined -%}
                    {{ arg_to_jni_type(member) }}{}  {#- We can't make these. TODO(b/451995459): Don't even create the converter. #}
                {%- else -%}
                    {{ member.name.camelCase() }}
                {%- endif -%}
            {%- endfor -%}
            {%- for structure in chain_children[structure.name.get()] -%},
                    {{ structure.name.camelCase() -}}
            {%- endfor -%}
            );
            {% for member in kotlin_record_members(structure.members) %}
                {% if member_needs_n2k_local_release(member) %}
                    env->DeleteLocalRef({{ member.name.camelCase() }});
                {% endif %}
            {% endfor %}
            {% for structure in chain_children[structure.name.get()] %}
                env->DeleteLocalRef({{ structure.name.camelCase() }});
            {% endfor %}
            return converted;
        }
    {% endif %}
    {% if structure.needs_k2n %}

        {% set _kotlin_members = kotlin_record_members(structure.members) | rejectattr('kotlin_only') | list %}
        {% set _chained_members = [] %}
        {% for member in kotlin_record_members(structure.members) %}
            {% if member.chained_struct is defined %}
                {% do _chained_members.append(member) %}
            {% endif %}
        {% endfor %}
        {% set Struct = as_cType(structure.name) %}
        {% if _kotlin_members %}
            {% set KotlinRecord = "KotlinRecord" + structure.name.CamelCase() %}
            {{ define_kotlin_record_structure(KotlinRecord, structure.members)}}

            {{ define_kotlin_to_struct_conversion("ConvertInternal", KotlinRecord, Struct, structure.members, is_structure_converter=True)}}
        {% endif %}
        void ToNative(JNIContext* c, JNIEnv* env, jobject obj, {{ as_cType(structure.name) }}* converted) {
            {% if _kotlin_members or chain_children[structure.name.get()] or _chained_members %}
                JNIClasses* classes = JNIClasses::getInstance(env);
            {% endif %}

            {% if _kotlin_members %}
                //* Use getters to fill in the Kotlin record that will get converted to our struct.
                {{KotlinRecord}} kotlinRecord = {};
                {% set _non_string_refs = [] %}
                {% set _string_refs = [] %}
                {% for member in _kotlin_members %}
                    {% if member.type.name.get() == 'string view' %}
                        {% do _string_refs.append(member) %}
                    {% elif member_needs_k2n_local_release(member) %}
                        {% do _non_string_refs.append(member) %}
                    {% endif %}
                {% endfor %}
                {% if _non_string_refs or _string_refs %}
                    //* `string view` (jstring) local references are released on getter failure,
                    //* but once ConvertInternal starts they stay alive for ~JNIContext() to
                    //* release their pinned UTF buffers.
                    {% if _string_refs %}
                        bool deleteStringRefs = true;
                    {% endif %}
                    struct LocalRefCleanup {
                        JNIEnv* env;
                        {{KotlinRecord}}& record;
                        {% if _string_refs %}
                            bool& deleteStrings;
                        {% endif %}
                        ~LocalRefCleanup() {
                            {% for member in _non_string_refs %}
                                env->DeleteLocalRef(record.{{as_varName(member.name)}});
                            {% endfor %}
                            {% if _string_refs %}
                                if (deleteStrings) {
                                    {% for member in _string_refs %}
                                        env->DeleteLocalRef(record.{{as_varName(member.name)}});
                                    {% endfor %}
                                }
                            {% endif %}
                        }
                    } localRefCleanup{env, kotlinRecord{{ ', deleteStringRefs' if _string_refs }}};
                {% endif %}
                {% for member in _kotlin_members %}
                    CallGetter(env, classes->{{ structure.name.camelCase() }}Get{{ member.name.CamelCase() }}, obj, &kotlinRecord.{{as_varName(member.name)}});
                    if (env->ExceptionCheck()) {
                        return;
                    }
                {% endfor %}

                {% if _string_refs %}
                    deleteStringRefs = false;
                {% endif %}
                //* Fill all struct members from the Kotlin record.
                ConvertInternal(c, env, kotlinRecord, converted);
                {% if chain_children[structure.name.get()] or _chained_members %}
                    //* The chain getters below are JNI calls, which must not run with a pending
                    //* exception.
                    if (env->ExceptionCheck()) {
                        return;
                    }
                {% endif %}
            {% else %}
                *converted = {};
            {% endif %}
            //* Set up the chain type and links for child objects.
            {% if structure.chained %}
                converted->chain = {.sType = WGPUSType_{{ structure.name.CamelCase() }}};
            {% endif %}
            {% for member in _chained_members %}
                {% if member.type.name.get() == 'android.view.Surface' and member.chained_member.type.name.get() == 'void *' %}
                    {
                        jobject surface = env->CallObjectMethod(obj, classes->{{ structure.name.camelCase() }}Get{{ member.name.CamelCase() }});
                        if (env->ExceptionCheck()) {
                            return;
                        }
                        if (surface) {
                            void* window = c->AcquireNativeWindow(surface);
                            env->DeleteLocalRef(surface);
                            if (env->ExceptionCheck()) {
                                return;
                            }
                            if (!window) {
                                env->ThrowNew(classes->javaIllegalArgumentException,
                                              "Surface must be valid and not released.");
                                return;
                            }
                            auto* out = c->Alloc<{{ as_cType(member.chained_struct.name) }}>();
                            if (!out) {
                                return;
                            }
                            out->chain = {.next = converted->nextInChain,
                                          .sType = WGPUSType_{{ member.chained_struct.name.CamelCase() }}};
                            out->{{ as_varName(member.chained_member.name) }} = window;
                            converted->nextInChain = &out->chain;
                        }
                    }
                {% elif not member.optional and not member.length and member.type.category == 'native' and member.chained_member.type.category == 'native' and member.type.name.get() in jni_primitives and member.type.name.get() not in ['void', 'void *', 'void const *'] and member.chained_member.type.name.get() not in ['void', 'void *', 'void const *'] %}
                    {
                        {{ arg_to_jni_type(member) }} val = {};
                        CallGetter(env, classes->{{ structure.name.camelCase() }}Get{{ member.name.CamelCase() }}, obj, &val);
                        if (env->ExceptionCheck()) {
                            return;
                        }
                        auto* out = c->Alloc<{{ as_cType(member.chained_struct.name) }}>();
                        if (!out) {
                            return;
                        }
                        out->chain = {.next = converted->nextInChain,
                                      .sType = WGPUSType_{{ member.chained_struct.name.CamelCase() }}};
                        out->{{ as_varName(member.chained_member.name) }} =
                            static_cast<{{ as_cType(member.chained_member.type.name) }}>(val);
                        converted->nextInChain = &out->chain;
                    }
                {% else %}
                    {{ unreachable_code('Unsupported chained member type: ' + member.type.name.get()) }}
                {% endif %}
            {% endfor %}
            {% for child in chain_children[structure.name.get()] %}
                {
                    jobject child = env->CallObjectMethod(obj, classes->{{ structure.name.camelCase() }}Get{{ child.name.CamelCase() }});
                    if (env->ExceptionCheck()) {
                        return;
                    }
                    if (child) {
                        auto out = c->Alloc<{{ as_cType(child.name) }}>();
                        if (!out) {
                            env->DeleteLocalRef(child);
                            return;
                        }
                        ToNative(c, env, child, out);
                        env->DeleteLocalRef(child);
                        if (env->ExceptionCheck()) {
                            return;
                        }
                        out->chain.next = converted->nextInChain;
                        converted->nextInChain = &out->chain;
                    }
                }
            {% endfor %}
        }
    {% endif %}
{% endfor %}

}  // namespace dawn::kotlin_api
