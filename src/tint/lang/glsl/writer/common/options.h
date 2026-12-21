// Copyright 2023 The Dawn & Tint Authors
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

#ifndef SRC_TINT_LANG_GLSL_WRITER_COMMON_OPTIONS_H_
#define SRC_TINT_LANG_GLSL_WRITER_COMMON_OPTIONS_H_

#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "src/tint/api/common/binding_point.h"
#include "src/tint/api/common/bindings.h"
#include "src/tint/api/common/substitute_overrides_config.h"
#include "src/tint/lang/glsl/writer/common/version.h"

namespace tint::glsl::writer {

/// A combined texture/sampler pair
// Note, these are the WGSL binding points that are used to create the combined samplers
struct CombinedTextureSamplerPair {
    /// The WGSL texture binding
    BindingPoint texture = {};
    /// The WGSL sampler binding
    BindingPoint sampler = {};

    /// Flag if this is an external textures plane1
    bool is_external_plane1 = false;

    /// Equality operator
    /// @param rhs the CombinedTextureSamplerPair to compare against
    /// @returns true if this CombinedTextureSamplerPair is equal to `rhs`
    inline bool operator==(const CombinedTextureSamplerPair& rhs) const {
        return texture == rhs.texture && sampler == rhs.sampler;
    }

    /// Less then operator
    /// @param rhs the CombinedTextureSamplerPair to compare against
    /// @returns if this is less then rhs
    inline bool operator<(const CombinedTextureSamplerPair& rhs) const {
        if (texture < rhs.texture) {
            return true;
        }
        if (texture == rhs.texture) {
            return sampler < rhs.sampler;
        }
        return false;
    }

    /// Reflect the fields of this class so that it can be used by tint::ForeachField()
    TINT_REFLECT(CombinedTextureSamplerPair, texture, sampler, is_external_plane1);
};

}  // namespace tint::glsl::writer

namespace std {

/// Custom std::hash specialization for tint::glsl::writer::CombinedTextureSamplerPair
template <>
class hash<tint::glsl::writer::CombinedTextureSamplerPair> {
  public:
    /// @param n the combined sampler texture pair
    /// @return the hash value
    inline std::size_t operator()(const tint::glsl::writer::CombinedTextureSamplerPair& n) const {
        return tint::Hash(n.texture, n.sampler);
    }
};

}  // namespace std

namespace tint::glsl::writer {

using CombinedTextureSamplerInfo = std::unordered_map<CombinedTextureSamplerPair, std::string>;

/// Options used to specify a mapping of binding points to indices into a UBO
/// from which to load texture builtin values.
struct TextureBuiltinsFromUniformOptions {
    /// The binding point to use to generate a uniform buffer from which to read texture builtin
    /// values. Note that this is a post-remapping binding.
    BindingPoint ubo_binding = {};

    /// Ordered list of post-remapping bindings in the uniform buffer for polyfilling
    /// `textureNumSamples` and `textureNumLevels`.
    struct EmulatedBuiltin {
        uint32_t offset = 0;
        uint32_t count = 0;
        BindingPoint binding = {};

        TINT_REFLECT(EmulatedBuiltin, offset, count, binding);
    };
    std::vector<EmulatedBuiltin> ubo_contents = {};

    /// Reflect the fields of this class so that it can be used by tint::ForeachField()
    TINT_REFLECT(TextureBuiltinsFromUniformOptions, ubo_binding, ubo_contents);
};

/// Options used to specify a mapping of binding points to indices into immediate data from which to
/// load buffer sizes.
struct ArrayLengthFromImmediateOptions {
    /// The offset in immediate data where buffer sizes start.
    std::optional<uint32_t> buffer_sizes_offset;
    /// The mapping from storage buffer binding points to buffer-size indices.
    std::unordered_map<BindingPoint, uint32_t> bindpoint_to_size_index;

    TINT_REFLECT(ArrayLengthFromImmediateOptions, buffer_sizes_offset, bindpoint_to_size_index);
};

/// Configuration options used for generating GLSL.
struct Options {
    /// Constructor
    Options();
    /// Destructor
    ~Options();
    /// Copy constructor
    Options(const Options&);

    /// The set of options which control workarounds for driver issues.
    struct Workarounds {
        ///////////////////////////////////////////////////////////////////////////////////////////
        // NOTE: When adding a new option here, it should also be added to the FuzzedOptions     //
        // structure in writer_fuzz.cc (if fuzzing is desired).                                  //
        ///////////////////////////////////////////////////////////////////////////////////////////

        /// Set to `true` to hoist constant array initializers inside structures.
        bool hoist_constant_array_initializers = false;

        /// Set to `true` to always use the polyfill version of `pack4x8snorm`, `pack4x8unorm`,
        /// `unpack4x8snorm` and `unpack4x8unorm` (crbug.com/379551588).
        bool polyfill_pack_unpack_4x8_norm = false;

        /// Set to `true` to polyfill dynamic component loads on boolean vectors with constant
        /// element extractions and a branchless scalar select chain.
        bool polyfill_bool_vec_dynamic_load = false;

        /// Set to `true` to reject storage buffers and workgroup variables whose estimated
        /// serialized member key length exceeds 31 bytes to work around buffer truncation and stack
        /// buffer overflow bugs in the PowerVR GLSL compiler (crbug.com/588864303).
        bool limit_member_key_length = false;

        /// Set to `true` to polyfill `pow(x, y)` with `exp2(y * log2(x))`.
        /// Works around a shader compiler bug in Qualcomm's proprietary Adreno driver.
        bool polyfill_pow = false;

        /// Set to `true` to guard dynamic control-flow conditions (`If`, `BreakIf`, `Switch`)
        /// with a non-constant zero immediate. Works around shader compiler bugs in Mali, PowerVR,
        /// and Qualcomm drivers.
        bool guard_control_flow_conditions = false;

        /// Set to `true` to insert a never-taken early return at the start of entry points when
        /// the module declares a large function- or private-scope array. Works around a shader
        /// compiler bug in Qualcomm's proprietary Adreno driver.
        bool split_entry_block_for_large_arrays = false;

        /// Set to `true` to guard conversions, pack/unpack/quantize/bitCount builtins, and
        /// int->float / f16->int bitcasts with a non-constant zero immediate to work around
        /// Mali `fold_combiners` and `transform_bitwise_cast` bugs.
        bool guard_conversions_and_bitcasts = false;

        /// Set to `true` to mix a non-constant zero immediate into the LHS of unsigned 32-bit
        /// integer divide and modulo instructions. Works around a shader compiler bug in
        /// Imagination/PowerVR drivers.
        bool guard_u32_div_mod = false;

        /// Set to `true` to wrap large function- and private-scope array variables in a struct.
        /// Works around a shader compiler bug in Qualcomm's proprietary Adreno driver.
        bool wrap_large_array_variables = false;

        /// Set to `true` to hoist binary and unary object operands of `access` instructions into
        /// `let` bindings when emitted as `[...]` subscripts (non-constant vector indices and all
        /// matrix/array indices). Works around a shader compiler bug in Imagination/PowerVR
        /// drivers (crbug.com/574545177).
        bool hoist_indexed_binary_and_unary = false;

        /// Reflect the fields of this class so that it can be used by tint::ForeachField()
        TINT_REFLECT(Workarounds,
                     hoist_constant_array_initializers,
                     polyfill_pack_unpack_4x8_norm,
                     polyfill_bool_vec_dynamic_load,
                     limit_member_key_length,
                     polyfill_pow,
                     guard_control_flow_conditions,
                     split_entry_block_for_large_arrays,
                     guard_conversions_and_bitcasts,
                     guard_u32_div_mod,
                     wrap_large_array_variables,
                     hoist_indexed_binary_and_unary);
        TINT_REFLECT_HASH_CODE(Workarounds);

        bool operator==(const Workarounds&) const = default;
    };

    ///////////////////////////////////////////////////////////////////////////////////////////
    // NOTE: When adding a new option here, it should also be added to the FuzzedOptions     //
    // structure in writer_fuzz.cc (if fuzzing is desired).                                  //
    ///////////////////////////////////////////////////////////////////////////////////////////

    struct RangeOffsets {
        /// The offset of the min_depth immediate data
        uint32_t min = 0;
        /// The offset of the max_depth immediate data
        uint32_t max = 0;

        /// Reflect the fields of this class so that it can be used by tint::ForeachField()
        TINT_REFLECT(RangeOffsets, min, max);
        TINT_REFLECT_HASH_CODE(RangeOffsets);
    };

    /// Set to `true` to strip all user-declared identifiers from the module.
    bool strip_all_names = false;

    /// Set to `true` to disable software robustness that prevents out-of-bounds accesses.
    bool disable_robustness = false;

    /// Set to `true` to enable integer range analysis in robustness transform.
    bool disable_integer_range_analysis = false;

    /// Set to `true` to disable workgroup memory zero initialization
    bool disable_workgroup_init = false;

    /// Set to `true` to disable the polyfills on integer division and modulo.
    bool disable_polyfill_integer_div_mod = false;

    /// Set to `true` if the driver supports the GL_EXT_conservative_depth extension.
    bool has_gl_ext_conservative_depth = false;

    /// The entry point name to emit
    std::string entry_point_name;

    /// The GLSL version to emit
    Version version;

    /// Minimum size in bytes of all immediate data in the pipeline, both internal and user-defined.
    uint32_t minimum_immediate_size = 0;

    /// Offset of the firstVertex immediate data.
    std::optional<uint32_t> first_vertex_offset;

    /// Offset of the firstInstance immediate data.
    std::optional<uint32_t> first_instance_offset;

    /// Offsets of the minDepth and maxDepth immediate data.
    std::optional<RangeOffsets> depth_range_offsets;

    /// Offset of the non-constant zero immediate data.
    std::optional<uint32_t> non_constant_zero_offset;

    /// Vertex inputs to perform BGRA swizzle on.
    std::unordered_set<uint32_t> bgra_swizzle_locations;

    /// Options used to map WGSL textureNumLevels/textureNumSamples builtins to internal uniform
    /// buffer values. If not specified, emits corresponding GLSL builtins
    /// textureQueryLevels/textureSamples directly.
    TextureBuiltinsFromUniformOptions texture_builtins_from_uniform = {};

    /// Options used to load buffer sizes from immediate data.
    ArrayLengthFromImmediateOptions array_length_from_immediate = {};

    /// A map of SamplerTexturePair to combined sampler names for the
    /// CombineSamplers transform
    CombinedTextureSamplerInfo sampler_texture_to_name;

    /// The binding point to use for placeholder samplers.
    BindingPoint placeholder_sampler_bind_point;

    /// The bindings
    Bindings bindings{};

    /// Override substitutions
    SubstituteOverridesConfig substitute_overrides_config{};

    /// Any workarounds to enable/disable.
    Workarounds workarounds{};

    /// Reflect the fields of this class so that it can be used by tint::ForeachField()
    TINT_REFLECT(Options,
                 strip_all_names,
                 disable_robustness,
                 disable_integer_range_analysis,
                 disable_workgroup_init,
                 disable_polyfill_integer_div_mod,
                 has_gl_ext_conservative_depth,
                 entry_point_name,
                 version,
                 minimum_immediate_size,
                 first_vertex_offset,
                 first_instance_offset,
                 depth_range_offsets,
                 non_constant_zero_offset,
                 bgra_swizzle_locations,
                 texture_builtins_from_uniform,
                 array_length_from_immediate,
                 sampler_texture_to_name,
                 placeholder_sampler_bind_point,
                 bindings,
                 substitute_overrides_config,
                 workarounds);
};

}  // namespace tint::glsl::writer

#endif  // SRC_TINT_LANG_GLSL_WRITER_COMMON_OPTIONS_H_
