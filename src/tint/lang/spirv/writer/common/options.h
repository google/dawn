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

#ifndef SRC_TINT_LANG_SPIRV_WRITER_COMMON_OPTIONS_H_
#define SRC_TINT_LANG_SPIRV_WRITER_COMMON_OPTIONS_H_

#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "src/tint/api/common/binding_point.h"
#include "src/tint/api/common/bindings.h"
#include "src/tint/api/common/resource_table_config.h"
#include "src/tint/api/common/substitute_overrides_config.h"
#include "src/tint/utils/reflection/reflection.h"

namespace tint::spirv::writer {

/// Supported SPIR-V binary versions.
/// If a new version is added here, also add it to:
/// * Writer::CanGenerate
/// * Printer::Code
/// Fully usable version will also need additions to:
/// * --spir-version on the command line
/// * Dawn in the Vulkan backend
enum class SpvVersion : uint32_t {
    kSpv13,  // SPIR-V 1.3
    kSpv14,  // SPIR-V 1.4
    kSpv15,  // SPIR-V 1.5, for testing purposes only
};

/// @param out the stream to write to
/// @param version the SpvVersion
/// @returns @p out so calls can be chained
template <typename STREAM>
    requires(traits::IsOStream<STREAM>)
auto& operator<<(STREAM& out, SpvVersion version) {
    switch (version) {
        case SpvVersion::kSpv13:
            out << "1.3";
            break;
        case SpvVersion::kSpv14:
            out << "1.4";
            break;
        case SpvVersion::kSpv15:
            out << "1.5";
            break;
    }
    return out;
}

/// Configuration options used for generating SPIR-V.
struct Options {
    struct RangeOffsets {
        /// The offset of the min_depth immediate data
        uint32_t min = 0;
        /// The offset of the max_depth immediate data
        uint32_t max = 0;

        /// Reflect the fields of this class so that it can be used by tint::ForeachField()
        TINT_REFLECT(RangeOffsets, min, max);
        TINT_REFLECT_HASH_CODE(RangeOffsets);
    };

    /// The set of options which control workarounds for driver issues in the SPIR-V generator.
    struct Workarounds {
        ///////////////////////////////////////////////////////////////////////////////////////////
        // NOTE: When adding a new option here, it should also be added to the FuzzedOptions     //
        // structure in writer_fuzz.cc.                                                          //
        ///////////////////////////////////////////////////////////////////////////////////////////

        /// Set to `true` to generate a polyfill for switch statements using if/else statements.
        bool polyfill_case_switch = false;

        /// Set to `true` to scalarize max min and clamp builtins.
        bool scalarize_max_min_clamp = false;

        /// Set to `true` if handles should be transformed by direct variable access.
        bool dva_transform_handle = false;

        /// Set to `true` to generate polyfill for `pack4x8snorm`, `pack4x8unorm`, `unpack4x8snorm`
        /// and `unpack4x8unorm` builtins
        bool polyfill_pack_unpack_4x8_norm = false;

        /// Set to 'true' to force workaround for 'textureSampleCompare(Level)' for texture arrays
        /// of cube depth.
        bool texture_sample_compare_depth_cube_array = false;

        /// Set to 'true' to force a polyfill for 'textureSampleCompare(Level)' for all 2D
        /// textures (and arrays) using bilinear interpolation.
        bool texture_sample_compare_2d_polyfill = false;

        /// Set to `true` to generate polyfill for `subgroupBroadcast(f16)`
        bool polyfill_subgroup_broadcast_f16 = false;

        /// Set to `true` to always pass matrices to user functions by pointer instead of by value.
        bool pass_matrix_by_pointer = false;

        /// Set to `true` to generate polyfill for f16 saturate.
        bool polyfill_saturate_as_min_max_f16 = false;

        /// Set to `true` to treat the stride operand of cooperative matrix load and store
        /// instructions as matrix elements instead of a source/dest pointee elements.
        bool cooperative_matrix_stride_is_matrix_elements = false;

        /// Set to `true` to collapse redundant subgroup min and max operations
        bool collapse_subgroup_min_max = false;

        /// Set to `true` to replace atomicStore in workgroup memory with atomicExchange.
        bool replace_workgroup_atomic_store_with_exchange = false;

        /// Set to `true` to replace unsigned equality comparisons with zero by relational
        /// comparisons against one.
        bool replace_unsigned_compare_zero = false;

        /// Set to `true` to polyfill dynamic component loads on boolean vectors with constant
        /// element extractions and a branchless scalar select chain.
        bool polyfill_bool_vec_dynamic_load = false;

        /// Set to `true` to polyfill dynamic component stores on boolean vectors with a branchless
        /// select-based whole vector write operation.
        bool polyfill_bool_vec_dynamic_store = false;

        /// Set to `true` to store each element of the clip_distances output separately.
        /// Works around a shader linking bug in Qualcomm's proprietary Adreno 7xx driver.
        bool scalarize_clip_distances = false;

        /// Set to `true` to wrap sample-rate fragment shader entry points in a sample_index
        /// branch. Works around a sample-rate splitting bug in Imagination/PowerVR drivers.
        bool guard_sample_rate_fragment_shaders = false;

        /// Set to `true` to wrap fragment shader entry points in a position branch when the shader
        /// uses subgroup operations. Works around a shader compiler crash in Qualcomm's
        /// proprietary Adreno driver.
        bool guard_subgroup_fragment_shaders = false;

        /// Set to `true` to build nested structs and arrays in a local variable one member at a
        /// time instead of emitting `OpCompositeConstruct`.
        /// Works around a shader compiler bug in Qualcomm's proprietary Adreno driver.
        bool polyfill_nested_aggregate_construct = false;

        /// Set to `true` to load structs, and arrays that contain structs, from storage buffers by
        /// copying them member by member to a function-scope variable.
        /// Works around a shader compiler bug in Qualcomm's proprietary Adreno 8xx driver.
        bool polyfill_storage_aggregate_load = false;

        /// Set to `true` to guard dynamic control-flow conditions (`If`, `BreakIf`, `Switch`)
        /// with a non-constant zero immediate. Works around shader compiler bugs in Mali, PowerVR,
        /// and Qualcomm drivers.
        bool guard_control_flow_conditions = false;

        /// Set to `true` to polyfill `pow(x, y)` with `exp2(y * log2(x))`.
        /// Works around a shader compiler bug in Qualcomm's proprietary Adreno driver.
        bool polyfill_pow = false;

        /// Set to `true` to always fork non-block structures containing matrices into separate
        /// explicitly laid out types for host-shareable address spaces.
        /// Works around a shader compiler bug in Imagination/PowerVR drivers.
        bool fork_explicit_layout_matrix_structs = false;

        /// Set to `true` to disguise matrix multiplications with a transposed matrix operand.
        /// Works around a shader compiler bug in Mesa Vulkan drivers.
        bool disguise_transpose_matrix_multiply = false;

        /// Set to `true` to split large basic blocks with a never-taken branch driven by a
        /// non-constant zero immediate. Works around a shader compiler bug in Qualcomm's
        /// proprietary Adreno driver.
        bool split_large_blocks = false;

        /// Set to `true` to build boolean vectors with mixed components from an integer vector.
        /// Works around a shader compiler bug in Qualcomm's proprietary Adreno driver.
        bool polyfill_bool_vec_construct = false;

        /// Set to `true` to insert a never-taken early return at the start of entry points when
        /// the module declares a large function- or private-scope array. Works around a shader
        /// compiler bug in Qualcomm's proprietary Adreno driver.
        bool split_entry_block_for_large_arrays = false;

        /// Set to `true` to mix a non-constant zero immediate into type conversions,
        /// pack/unpack/quantize builtins, and int->float / f16->int bitcasts. Works around Mali
        /// fold_combiners and transform_bitwise_cast bugs.
        bool guard_conversions_and_bitcasts = false;

        /// Set to `true` to mix a non-constant zero immediate into the LHS of unsigned 32-bit
        /// integer divide and modulo instructions. Works around a shader compiler bug in
        /// Imagination/PowerVR drivers.
        bool guard_u32_div_mod = false;

        /// Set to `true` to mix a non-constant zero immediate into subgroup matrix operands. Works
        /// around bugs in Adreno drivers.
        bool guard_subgroup_matrix_operands = false;

        /// Set to `true` to wrap large function- and private-scope array variables in a struct.
        /// Works around a shader compiler bug in Qualcomm's proprietary Adreno driver.
        bool wrap_large_array_variables = false;

        TINT_REFLECT(Workarounds,
                     polyfill_case_switch,
                     scalarize_max_min_clamp,
                     dva_transform_handle,
                     polyfill_pack_unpack_4x8_norm,
                     texture_sample_compare_depth_cube_array,
                     texture_sample_compare_2d_polyfill,
                     polyfill_subgroup_broadcast_f16,
                     pass_matrix_by_pointer,
                     polyfill_saturate_as_min_max_f16,
                     cooperative_matrix_stride_is_matrix_elements,
                     collapse_subgroup_min_max,
                     replace_workgroup_atomic_store_with_exchange,
                     replace_unsigned_compare_zero,
                     polyfill_bool_vec_dynamic_load,
                     polyfill_bool_vec_dynamic_store,
                     scalarize_clip_distances,
                     guard_sample_rate_fragment_shaders,
                     guard_subgroup_fragment_shaders,
                     polyfill_nested_aggregate_construct,
                     polyfill_storage_aggregate_load,
                     polyfill_pow,
                     fork_explicit_layout_matrix_structs,
                     guard_control_flow_conditions,
                     disguise_transpose_matrix_multiply,
                     split_large_blocks,
                     polyfill_bool_vec_construct,
                     split_entry_block_for_large_arrays,
                     guard_conversions_and_bitcasts,
                     guard_u32_div_mod,
                     guard_subgroup_matrix_operands,
                     wrap_large_array_variables);
    };

    /// Any options which are controlled by the presence/absence of a vulkan extension.
    struct Extensions {
        ///////////////////////////////////////////////////////////////////////////////////////////
        // NOTE: When adding a new option here, it should also be added to the FuzzedOptions     //
        // structure in writer_fuzz.cc.                                                          //
        ///////////////////////////////////////////////////////////////////////////////////////////

        /// Set to `true` to allow for the usage of the demote to helper extension.
        bool use_demote_to_helper_invocation = false;

        /// Set to `true` to use the StorageInputOutput16 capability for shader IO that uses f16
        /// types.
        bool use_storage_input_output_16 = true;

        /// Set to `true` to initialize workgroup memory with OpConstantNull when
        /// VK_KHR_zero_initialize_workgroup_memory is enabled.
        bool use_zero_initialize_workgroup_memory = false;

        /// Set to `true` if the Vulkan Memory Model should be used
        bool use_vulkan_memory_model = false;

        /// Set to `true` to skip robustness transform on textures.
        bool disable_image_robustness = false;

        /// Set to `true` to disable index clamping on the runtime-sized storage arrays in
        /// robustness transform.
        bool disable_storage_runtime_sized_array_index_clamping = false;

        /// Set to `true` to disable index clamping on the runtime-sized uniform arrays in
        /// robustness transform.
        bool disable_uniform_runtime_sized_array_index_clamping = false;

        /// Set to `true` to disable bounds checks on subgroup matrix load/store in the storage
        /// address space. Set by
        /// VkCooperativeMatrixFeaturesKHR::cooperativeMatrixRobustBufferAccess.
        bool disable_storage_subgroup_matrix_clamping = false;

        /// Set to `true` to generate polyfill for `dot4I8Packed` and `dot4U8Packed` builtins
        bool dot_4x8_packed = false;

        /// Set to `true` to add `MaximallyReconvergesKHR` to entry points.
        /// Takes precedence over `use_subgroup_uniform_control_flow`.
        bool use_maximal_reconvergence = false;

        /// Set to `true` to add `SubgroupUniformControlFlowKHR` to compute and fragment entry
        /// points.
        bool use_subgroup_uniform_control_flow = false;

        /// Set to `true` to preserve Inf/Nan for f32 using SPV_KHR_float_controls2.
        bool use_float_controls2_32bit = false;

        /// Set to `true` to preserve Inf/Nan for f16 using SPV_KHR_float_controls2.
        bool use_float_controls2_16bit = false;

        /// Set to `true` to preserve Inf/Nan for f32 using SPV_KHR_float_controls.
        bool use_float_controls_32bit = false;

        /// Set to `true` to preserve Inf/Nan for f16 using SPV_KHR_float_controls.
        bool use_float_controls_16bit = false;

        TINT_REFLECT(Extensions,
                     use_demote_to_helper_invocation,
                     use_storage_input_output_16,
                     use_zero_initialize_workgroup_memory,
                     use_vulkan_memory_model,
                     disable_image_robustness,
                     disable_storage_runtime_sized_array_index_clamping,
                     disable_uniform_runtime_sized_array_index_clamping,
                     disable_storage_subgroup_matrix_clamping,
                     dot_4x8_packed,
                     use_maximal_reconvergence,
                     use_subgroup_uniform_control_flow,
                     use_float_controls2_32bit,
                     use_float_controls2_16bit,
                     use_float_controls_32bit,
                     use_float_controls_16bit);
    };

    ///////////////////////////////////////////////////////////////////////////////////////////
    // NOTE: When adding a new option here, it should also be added to the FuzzedOptions     //
    // structure in writer_fuzz.cc (if fuzzing is desired).                                  //
    ///////////////////////////////////////////////////////////////////////////////////////////

    /// The entry point name to generate
    std::string entry_point_name;

    /// An optional remapped name to use when emitting the entry point.
    std::string remapped_entry_point_name{};

    /// The bindings
    Bindings bindings{};

    // BindingPoints for textures that are paired with static samplers in the
    // BGL. These BindingPoints are the only ones that are allowed to map to
    // duplicate spir-v bindings, since they must map to the spir-v bindings of
    // the samplers with which they are paired.
    std::unordered_set<BindingPoint> statically_paired_texture_binding_points{};

    /// Mapping of colour indices to the binding point the var should be bound too
    std::unordered_map<uint32_t, BindingPoint> colour_index_to_binding_point{};

    /// Set to `true` to strip all user-declared identifiers from the module.
    bool strip_all_names = false;

    /// Set to `true` to disable software robustness that prevents out-of-bounds accesses.
    bool disable_robustness = false;

    /// Set to `true` to disable workgroup memory zero initialization
    bool disable_workgroup_init = false;

    /// Set to `true` to disable the polyfills on integer division and modulo.
    bool disable_polyfill_integer_div_mod = false;

    /// Set to `true` to enable integer range analysis in robustness transform.
    bool disable_integer_range_analysis = false;

    /// Set to `true` to generate a PointSize builtin and have it set to 1.0
    /// from all vertex shaders in the module.
    bool emit_vertex_point_size = true;

    /// If the optional is set, then we apply the builtin 'position' pixel center emulation with a
    /// location provided by the optional.
    std::optional<uint32_t> polyfill_pixel_center = std::nullopt;

    /// Set to `true` if framebuffer fetch should be multisampled
    bool multisampled_framebuffer_fetch = false;

    /// Any workarounds to enable/disable.
    Workarounds workarounds{};

    /// Any used extensions
    Extensions extensions{};

    /// Offsets of the minDepth and maxDepth push constants.
    std::optional<RangeOffsets> depth_range_offsets = std::nullopt;

    /// Offset of the non-constant zero immediate data.
    std::optional<uint32_t> non_constant_zero_offset = std::nullopt;

    /// SPIR-V binary version.
    SpvVersion spirv_version = SpvVersion::kSpv13;

    /// Resource table information
    std::optional<ResourceTableConfig> resource_table = std::nullopt;

    // Configuration for substitute overrides
    SubstituteOverridesConfig substitute_overrides_config{};

    /// Minimum size in bytes of all immediate data in the pipeline, both internal and
    /// user-defined. Used to size the decomposed immediate array.
    uint32_t minimum_immediate_size = 0;

    /// Reflect the fields of this class so that it can be used by tint::ForeachField()
    TINT_REFLECT(Options,
                 entry_point_name,
                 remapped_entry_point_name,
                 bindings,
                 statically_paired_texture_binding_points,
                 colour_index_to_binding_point,
                 strip_all_names,
                 disable_robustness,
                 disable_workgroup_init,
                 disable_polyfill_integer_div_mod,
                 disable_integer_range_analysis,
                 emit_vertex_point_size,
                 polyfill_pixel_center,
                 multisampled_framebuffer_fetch,
                 workarounds,
                 extensions,
                 depth_range_offsets,
                 non_constant_zero_offset,
                 spirv_version,
                 resource_table,
                 substitute_overrides_config,
                 minimum_immediate_size);
};

}  // namespace tint::spirv::writer

namespace tint {

/// Reflect enum information for SPIR-V version.
TINT_REFLECT_ENUM_RANGE(spirv::writer::SpvVersion, kSpv13, kSpv14);

}  // namespace tint

#endif  // SRC_TINT_LANG_SPIRV_WRITER_COMMON_OPTIONS_H_
