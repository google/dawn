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

{% macro arg_to_jni_type(arg) %}
    {%- if arg == None -%}
        void
    {%- elif arg.length and (arg.length != 'constant' or arg.constant_length != 1) -%}
        {%- if arg.type.category in ['callback function', 'function pointer', 'kotlin type', 'object', 'structure'] -%}
            jobjectArray
        {%- elif arg.type.name.get() == 'void' -%}
            jobject
        {%- elif arg.type.category == 'enum' or arg.type.name.get() in ['int', 'int32_t', 'uint32_t'] -%}
            jintArray
        {%- elif arg.type.name.get() == 'float' -%}
            jfloatArray
        {%- elif arg.type.name.get() == 'char' -%}
            jobjectArray
        {%- else -%}
            {{ unreachable_code('Unsupported array type in arg_to_jni_type: ' ~ arg.type.name.get()) }}
        {%- endif -%}
    {%- else -%}
        {{ to_jni_type(arg.type) }}
    {%- endif -%}
{% endmacro %}

{% macro to_jni_type(type) %}
    {%- if type.name.get() == "string view" -%}
        jstring
    {%- elif type.category in ['callback function', 'function pointer', 'kotlin type', 'object', 'structure'] -%}
        jobject
    {%- elif type.category in ['bitmask', 'enum'] -%}
        jint
    {%- else -%}
        {{ jni_primitives[type.name.get()] }}
    {%- endif -%}
{% endmacro %}

{% macro jni_signature(member, unwrap_objects=False) %}
    {%- if member.type.name.get() == 'string view' -%}
        Ljava/lang/String;
    {%- elif member.type.name.get() == 'void' -%}
        Ljava/nio/ByteBuffer;
    {%- elif not member.name and member.type.name.get() in ['void *', 'void const *'] -%}
        Ljava/nio/ByteBuffer;
    {%- elif member.length and (member.length != 'constant' or member.constant_length != 1) -%}
        [{{ jni_signature_single_value(member.type) }}
    {%- elif unwrap_objects and member.type.category == 'object' -%}
        J
    {%- elif unwrap_objects and member.type.category == 'callback function' -%}
        L{{ kotlin_package.replace('.', '/') }}/GPURequestCallback;
    {%- else -%}
        {{ jni_signature_single_value(member.type) }}
    {%- endif %}
{% endmacro %}

{% macro jni_signature_single_value(type) %}
    {%- if type.category in ['callback function', 'function pointer', 'kotlin type', 'object', 'structure'] -%}
        L{{ jni_name(type, type.category) }};
    {%- elif type.category in ['bitmask', 'enum'] -%}
        {{ jni_signatures['int32_t'] }}
    {%- elif type.category == 'native' -%}
        {%- if type.name.get() == 'char' -%}
            Ljava/lang/String;
        {%- else -%}
            {{ jni_signatures[type.name.get()] }}
        {%- endif -%}
    {%- else -%}
        {{ unreachable_code('Unsupported type: ' + type.name.get()) }}
    {%- endif -%}
{% endmacro %}

{% macro convert_to_kotlin(input, output, size, member) %}
    {% if size %}
        {% if member.type.name.get() in ['void const *', 'void *'] %}
            jobject {{ output }} = toByteBuffer(env, {{ input }}, {{ size }});
        {% elif member.type.category in ['object', 'structure'] %}
            //* Native container converted to a Kotlin container.
            jobjectArray {{ output }} = env->NewObjectArray(
                    {{ size }}, classes->{{ member.type.name.camelCase() }}, 0);
            if ({{ output }} != nullptr) {
                for (int idx = 0; idx != {{ size }}; idx++) {
                    {{ convert_to_kotlin(input + '[idx]', 'element', None, {'type': member.type}) | indent(8) }}
                    if (env->ExceptionCheck()) {
                        env->DeleteLocalRef(element);
                        break;
                    }
                    env->SetObjectArrayElement({{ output }}, idx, element);
                    env->DeleteLocalRef(element);
                    if (env->ExceptionCheck()) {
                        break;
                    }
                }
            }
        {% elif member.type.category == 'enum' or member.type.name.get() in ['int', 'int32_t', 'uint32_t'] %}
            jintArray {{ output }} = env->NewIntArray({{ size }});
            if ({{ output }} != nullptr) {
                env->SetIntArrayRegion({{ output }}, 0, {{ size }}, reinterpret_cast<const jint *>({{ input }}));
            }
        {% elif member.type.name.get() == 'float' %}
            jfloatArray {{ output }} = env->NewFloatArray({{ size }});
            if ({{ output }} != nullptr) {
                env->SetFloatArrayRegion({{ output }}, 0, {{ size }}, reinterpret_cast<const jfloat *>({{ input }}));
            }
        {% elif member.type.name.get() == 'char' and member.annotation == 'const*const*' %}
            jobjectArray {{ output }} = env->NewObjectArray({{ size }}, classes->stringClass, nullptr);
            if ({{ output }} != nullptr) {
                for (int idx = 0; idx != {{ size }}; idx++) {
                    jstring element = {{ input }}[idx] ? env->NewStringUTF({{ input }}[idx]) : nullptr;
                    if (env->ExceptionCheck()) {
                        break;
                    }
                    env->SetObjectArrayElement({{ output }}, idx, element);
                    env->DeleteLocalRef(element);
                    if (env->ExceptionCheck()) {
                        break;
                    }
                }
            }
        {% else %}
            {{ unreachable_code('Unsupported array type in convert_to_kotlin: ' ~ member.type.name.get()) }}
        {% endif %}
    {% elif member.type.category == 'object' %}
        jobject {{ output }} = env->NewObject(
                classes->{{ member.type.name.camelCase() }},
                classes->{{ member.type.name.camelCase() }}Ctor,
                reinterpret_cast<jlong>({{ input }}));
    {% elif member.type.category == 'structure' %}
        jobject {{ output }} = ToKotlin(env, {{ '&' if member.annotation not in ['*', 'const*'] }}{{ input }});
    {% elif member.type.category in ['bitmask', 'enum', 'native'] %}
        //* We use Kotlin value classes for bitmask and enum, and they get inlined as lone values.
        {{ to_jni_type(member.type) }} {{ output }} = static_cast<{{ to_jni_type(member.type) }}>({{ input }});
    {% elif member.type.category != 'kotlin type' %}
        {{ unreachable_code('Unsupported type: ' + member.type.name.get()) }}
    {% endif %}
{% endmacro %}

//* The predicate macros below render 'true' or nothing, so that templates can use them directly
//* as a condition.

//* Whether `member` is converted as an array: a container or a fixed-size array longer than 1.
{%- macro member_is_array(member) -%}
    {{- 'true' if member.length and (member.length != 'constant' or member.constant_length != 1) else '' -}}
{%- endmacro %}

//* Whether the Kotlin -> native conversion of `member` leaves a JNI local reference that the
//* caller must delete. A single `string view` (jstring) is not one of them: JNIContext keeps it
//* in mStringsToRelease until ~JNIContext() calls ReleaseStringUTFChars.
{%- macro member_needs_k2n_local_release(member) -%}
    {%- if member_is_array(member) -%}
        true
    {%- elif member.type.name.get() != 'string view' and member.type.category in ['callback function', 'function pointer', 'kotlin type', 'object', 'structure'] -%}
        true
    {%- endif -%}
{%- endmacro %}

//* Whether convert_to_kotlin() declares a JNI local reference for `member` that ToKotlin must
//* delete: arrays and object or structure members. `kotlin type` and inlined `chained_struct`
//* members pass nullptr without declaring a local.
{%- macro member_needs_n2k_local_release(member) -%}
    {%- if member.chained_struct is not defined and member.type.category != 'kotlin type' and (member_is_array(member) or member.type.category in ['object', 'structure']) -%}
        true
    {%- endif -%}
{%- endmacro %}

//* Whether JNIClasses keeps a global jclass for `entity`. A structure only needs one when a
//* native -> Kotlin conversion constructs it.
{%- macro needs_global_clz(entity) -%}
    {{- 'true' if entity.category != 'structure' or entity.needs_n2k else '' -}}
{%- endmacro %}

//* Whether the JNIClasses constructor needs a local jclass for the structure `entity`, to look
//* up its getter method IDs or the field IDs of its "extra_jni_fields" addin (dawn_kotlin.json).
{%- macro needs_local_clz(entity) -%}
    {%- if entity.category == 'structure' and not entity.needs_n2k -%}
        {%- if entity.needs_k2n and ((kotlin_record_members(entity.members) | list) or chain_children[entity.name.get()]) -%}
            true
        {%- elif entity.extra_jni_fields | default([]) -%}
            true
        {%- endif -%}
    {%- endif -%}
{%- endmacro %}
