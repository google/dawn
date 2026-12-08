/*
 * Copyright 2025 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

{% from 'art/api_kotlin_types.kt' import kotlin_annotation, kotlin_declaration, kotlin_definition, kotlin_is_nullable, check_if_doc_present, generate_kdoc, generate_simple_kdoc, add_kdoc_disclaimer, kotlin_member_optin, kotlin_class_optin, item_requires_optin with context %}
{% from 'art/api_kotlin_async_helpers.kt' import async_wrapper, analyze_callback with context %}
{{ add_kdoc_disclaimer() }}
package {{ kotlin_package }}

import dalvik.annotation.optimization.FastNative
import java.nio.ByteBuffer
{% for method in obj.methods if include_method(method) %}
    {% set _ret = kotlin_return(method) %}
    {% if _ret and _ret.type.name.get() in ['void const *', 'void *'] %}
        import java.nio.ByteOrder
        {% break %}
    {% endif %}
{% endfor %}
import java.util.concurrent.Executor
import kotlin.coroutines.resume
import kotlin.coroutines.resumeWithException
import kotlinx.coroutines.suspendCancellableCoroutine


//* Generating KDocs
{% set all_objects_info = kdocs.objects%}
{% set object_info = all_objects_info.get(obj.name.get()) %}
{% set doc_str = object_info.doc if object_info else "" %}
{% if doc_str | trim %}
    {{ generate_simple_kdoc(doc_str) }}
{% endif %}
{% set experimental = kotlin_class_optin(obj) -%}
{% if experimental %}
    //* Requires opt-in if this entire WebGPU object class itself is experimental.
    {{ experimental }}
{% endif %}
public class {{ kotlin_name(obj) }} private constructor(public val handle: Long): AutoCloseable {
    {% set all_method_info = object_info.methods if object_info else {} %}
    {% for method in obj.methods if include_method(method) %}
        {% set _kotlin_return = kotlin_return(method) %}
        //* Generating KDocs
        {% set method_info = all_method_info.get(method.name.snake_case()) %}
        {% set main_doc = method_info.doc if method_info else "" %}
        {% set return_doc = method_info.returns_doc if method_info else "" %}
        {% set arg_docs_map = method_info.args if method_info else {} %}
        {% set throws_docs_map = method_info.throws if method_info else {} %}
        {% set method_args = kotlin_record_members(method.arguments) | list %}
        {% if check_if_doc_present(main_doc, return_doc, arg_docs_map, method_args) == 'True' %}
        {{ generate_kdoc(main_doc, return_doc, arg_docs_map, method_args, "\n     * ", indent_prefix = "    ", throws_docs_map = throws_docs_map) }}

        {%- endif %}
        {% set experimental = kotlin_member_optin(method, parent=obj) -%}
        {% if experimental %}
            //* Requires opt-in if the method, its return type, or any of its arguments require experimental opt-in.
            {{ experimental }}
        {% endif %}
        @JvmName("{{ method.name.camelCase() }}")
        {% for arg in kotlin_record_members(method.arguments) %}
            {% if kotlin_default(arg) is not none %}
                @JvmOverloads
            {% break %}{% endif %}
        {% endfor %}
        {% if method.returns and method.returns.type.name.canonical_case() == 'status' %}
            @Throws({{"WebGpuException::class"}})
        {% endif %}
        {{ kotlin_annotation(_kotlin_return) if _kotlin_return else '' }} public fun {{ method.name.camelCase() }}(
        //* TODO(b/341923892): rework async methods to use futures.
        {%- for arg in kotlin_record_members(method.arguments) %}
            {%- if arg.type.category == 'callback function' -%}
                {% set ns = namespace() %}
                {{ analyze_callback(arg, ns) }}
                {% set generic_T = kotlin_declaration(ns.payload_arg, true) if ns.payload_arg else 'Unit' %}
                {{ as_varName(arg.name) }}: GPURequestCallback<{{kotlin_annotation(ns.payload_arg)}} {{ generic_T }}>,{{ ' ' }}
            {%- else -%}
                {{- kotlin_annotation(arg) }} {{ as_varName(arg.name) }}: {{ kotlin_definition(arg) }},{{ ' ' }}
            {%- endif -%}
        {%- endfor -%}): {{ kotlin_declaration(_kotlin_return) if _kotlin_return else 'Unit' }} =
            //* Unwrap object handles here so the native side receives plain jlong values.
            //* Object lifetime is strictly close()-driven (no Cleaner or finalizer), so passing
            //* raw jlong handles cannot race with GC collection.
            {{ obj.name.camelCase() }}Native{{ method.name.CamelCase() }}(this.handle
            {%- for arg in kotlin_record_members(method.arguments) -%}
                {{- ', ' -}}
                {%- if arg.type.category == 'callback function' -%}
                    {{- as_varName(arg.name) -}}
                {%- else -%}
                    {{- as_varName(arg.name) }}{{- ('?.handle ?: 0L' if kotlin_is_nullable(arg) else '.handle') if (arg.type.category == 'object' and not arg.length) else '' -}}
                {%- endif -%}
            {%- endfor -%}){{ '.order(ByteOrder.LITTLE_ENDIAN)' if (_kotlin_return and _kotlin_return.type.name.get() in ['void const *', 'void *']) else '' }}

        {% if method.name.chunks[0] == 'get' and not method.arguments %}
            //* For the Kotlin getter, strip word 'get' from name and convert the remainder to
            //* camelCase() (lower case first word). E.g. "get foo bar" translated to fooBar.
            {% set name = method.name.chunks[1] + method.name.chunks[2:] | map('title') | join %}
            {% if experimental %}
                {{ experimental }}
            {% endif %}
            @get:JvmName("{{ name }}")
            public val {{ name }}: {{ kotlin_declaration(_kotlin_return) if _kotlin_return else 'Unit' }} get() = {{ method.name.camelCase() }}()

        {% endif %}

        //* Every method that is identified as using callbacks is given a helper method that wraps the
        //* call with a suspend function.
        {%- for arg in kotlin_record_members(method.arguments) %}
            {% if arg.type.category == 'callback function' %}
                {{- async_wrapper(obj, method, arg) -}}
                {{ continue }}
            {% endif %}
        {%- endfor -%}

    {% endfor %}
    /**
     * Decrements the reference count of the object and frees resources when the count reaches zero.
     *
     * This is the standard way to manage object lifetimes and should be used in `use` blocks.
     * After calling this, the object is no longer usable.
     */
    override fun close(): Unit = {{ obj.name.camelCase() }}NativeClose(this.handle)

    //* By default, the equals() function implements referential equality.
    //* see: https://kotlinlang.org/docs/equality.html#structural-equality
    //* A structural comparison of the wrapper object is equivalent to a referential comparison of
    //* the wrapped object.
    override fun equals(other: Any?): Boolean =
        other is {{ kotlin_name(obj) }} && other.handle == handle
    override fun hashCode(): Int = handle.hashCode()
}

//* No @FastNative: the last Release can destroy the object, fire callbacks and block.
@JvmName("nativeClose")
internal external fun {{ obj.name.camelCase() }}NativeClose(handle: Long)
{% for method in obj.methods if include_method(method) %}
    {% set _kotlin_return = kotlin_return(method) %}

    {% set experimental = kotlin_member_optin(method) -%}
    {% if experimental %}
        {{ experimental }}
    {% endif %}
    @FastNative
    @JvmName("native{{ method.name.CamelCase() }}")
    {% if method.returns and method.returns.type.name.canonical_case() == 'status' %}
        @Throws({{"WebGpuException::class"}})
    {% endif %}
    internal external fun {{ obj.name.camelCase() }}Native{{ method.name.CamelCase() }}(
        handle: Long
        {%- for arg in kotlin_record_members(method.arguments) -%}
            {{- ', ' -}}
            {%- if arg.type.category == 'callback function' -%}
                {% set ns = namespace() %}
                {{ analyze_callback(arg, ns) }}
                {% set generic_T = kotlin_declaration(ns.payload_arg, true) if ns.payload_arg else 'Unit' %}
                {{ as_varName(arg.name) }}: GPURequestCallback<{{kotlin_annotation(ns.payload_arg)}} {{ generic_T }}>
            {%- elif arg.type.category == 'object' and not arg.length -%}
                {{- as_varName(arg.name) }}: Long
            {%- else -%}
                {{- as_varName(arg.name) }}: {{ kotlin_declaration(arg) }}
            {%- endif -%}
        {%- endfor -%}
    ): {{ kotlin_declaration(_kotlin_return) if _kotlin_return else 'Unit' }}
{% endfor %}
