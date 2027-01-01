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

#include "src/dawn/native/metal/ShaderModuleMTL.h"

#include <tint/tint.h>

#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>

#include "dawn/platform/DawnPlatform.h"
#include "src/dawn/common/MatchVariant.h"
#include "src/dawn/common/Range.h"
#include "src/dawn/native/Adapter.h"
#include "src/dawn/native/BindGroupLayout.h"
#include "src/dawn/native/CacheRequest.h"
#include "src/dawn/native/ResourceTableDefaultResources.h"
#include "src/dawn/native/Serializable.h"
#include "src/dawn/native/TintUtils.h"
#include "src/dawn/native/metal/BindGroupLayoutMTL.h"
#include "src/dawn/native/metal/DeviceMTL.h"
#include "src/dawn/native/metal/ImmediatesLayoutMTL.h"
#include "src/dawn/native/metal/PipelineLayoutMTL.h"
#include "src/dawn/native/metal/RenderPipelineMTL.h"
#include "src/dawn/native/metal/UtilsMetal.h"
#include "src/dawn/native/stream/BlobSource.h"
#include "src/dawn/native/stream/ByteVectorSink.h"
#include "src/dawn/native/utils/NativeHelpers.h"
#include "src/dawn/platform/metrics/HistogramMacros.h"
#include "src/dawn/platform/tracing/TraceEvent.h"

namespace dawn::native::metal {
namespace {

using OptionalVertexPullingTransformConfig = std::optional<tint::VertexPullingConfig>;

#define MSL_COMPILATION_REQUEST_MEMBERS(X)                                           \
    X(SingleShaderStage, stage)                                                      \
    X(ShaderModuleBase::ShaderModuleHash, shaderModuleHash)                          \
    X(UnsafeUnserializedValue<ShaderModuleBase::ScopedUseTintProgram>, inputProgram) \
    X(LimitsForCompilationRequest, limits)                                           \
    X(UnsafeUnserializedValue<LimitsForCompilationRequest>, adapterSupportedLimits)  \
    X(uint32_t, minSubgroupSize)                                                     \
    X(uint32_t, maxSubgroupSize)                                                     \
    X(bool, usesSubgroupMatrix)                                                      \
    X(bool, useStrictMath)                                                           \
    X(bool, disableSymbolRenaming)                                                   \
    X(tint::msl::writer::Options, tintOptions)                                       \
    X(UnsafeUnserializedValue<dawn::platform::Platform*>, platform)

DAWN_MAKE_CACHE_REQUEST(MslCompilationRequest, MSL_COMPILATION_REQUEST_MEMBERS);
#undef MSL_COMPILATION_REQUEST_MEMBERS

using WorkgroupAllocations = std::vector<uint32_t>;

#define MSL_COMPILATION_MEMBERS(X)                \
    X(std::string, msl)                           \
    X(std::string, remappedEntryPointName)        \
    X(bool, hasInvariantAttribute)                \
    X(WorkgroupAllocations, workgroupAllocations) \
    X(Extent3D, localWorkgroupSize)

// clang-format off
DAWN_SERIALIZABLE(struct, MslCompilation, MSL_COMPILATION_MEMBERS) {
    static ResultOrError<MslCompilation> FromValidatedBlob(Blob blob) {
        MslCompilation result;
        DAWN_TRY_ASSIGN(result, FromBlob(std::move(blob)));
        DAWN_INVALID_IF(result.msl.empty() || result.remappedEntryPointName.empty(),
                        "Cached MslCompilation result has no MSL");
        return result;
    }
};
// clang-format on
#undef MSL_COMPILATION_MEMBERS

}  // namespace
}  // namespace dawn::native::metal

namespace dawn::native::metal {

// static
ResultOrError<Ref<ShaderModule>> ShaderModule::Create(
    Device* device,
    const UnpackedPtr<ShaderModuleDescriptor>& descriptor,
    const std::vector<tint::wgsl::Extension>& internalExtensions) {
    Ref<ShaderModule> shader = AcquireRef(new ShaderModule(device, descriptor, internalExtensions));
    shader->Initialize();
    return shader;
}

ShaderModule::ShaderModule(Device* device,
                           const UnpackedPtr<ShaderModuleDescriptor>& descriptor,
                           std::vector<tint::wgsl::Extension> internalExtensions)
    : ShaderModuleBase(device, descriptor, std::move(internalExtensions)) {}

ShaderModule::~ShaderModule() = default;

namespace {

tint::msl::writer::ArrayLengthOptions GenerateArrayLengthOptions(const PipelineLayout* layout,
                                                                 SingleShaderStage stage) {
    tint::msl::writer::ArrayLengthOptions arrayLength;

    // Use the ShaderIndex as the indices for the buffer size lookups in the array length uniform
    // transform. This is used to compute the size of variable length arrays in storage buffers.
    for (BindGroupIndex group : layout->GetBindGroupLayoutsMask()) {
        const BindGroupLayout* bgl = ToBackend(layout->GetBindGroupLayout(group));

        for (BindingIndex index : bgl->GetBufferIndices()) {
            const auto& bindingInfo = bgl->GetBindingInfo(index);
            if (!(bindingInfo.visibility & StageBit(stage))) {
                continue;
            }

            const auto& bufferInfo = std::get<BufferBindingInfo>(bindingInfo.bindingLayout);
            switch (bufferInfo.type) {
                case kInternalStorageBufferBinding:
                case wgpu::BufferBindingType::Storage:
                case wgpu::BufferBindingType::ReadOnlyStorage:
                case kInternalReadOnlyStorageBufferBinding:
                    arrayLength.bindpoint_to_size_index.emplace(
                        tint::BindingPoint{uint32_t{group}, uint32_t{bindingInfo.binding}},
                        layout->GetBindingIndexInfo(stage)[group][index]);
                    break;

                case wgpu::BufferBindingType::Uniform:
                    break;
                case wgpu::BufferBindingType::BindingNotUsed:
                case wgpu::BufferBindingType::Undefined:
                    DAWN_UNREACHABLE();
                    break;
            }
        }
    }
    return arrayLength;
}

std::unordered_map<uint32_t, tint::msl::writer::ArgumentBufferInfo> GenerateArgumentBufferInfo(
    const PipelineLayout* layout,
    bool useArgumentBuffers) {
    if (!useArgumentBuffers) {
        return {};
    }

    std::unordered_map<uint32_t, tint::msl::writer::ArgumentBufferInfo> info = {};

    for (BindGroupIndex group : layout->GetBindGroupLayoutsMask()) {
        const BindGroupLayout* bgl = ToBackend(layout->GetBindGroupLayout(group));

        tint::msl::writer::ArgumentBufferInfo argumentBufferInfo{
            .id = uint32_t{BindGroupIndexToArgumentBufferIndex(group)},
        };
        bgl->FillTintArgumentBufferInfo(layout->GetDynamicOffsetStartIndex(group),
                                        argumentBufferInfo);

        info.insert({static_cast<uint32_t>(group), argumentBufferInfo});
    }

    return info;
}

ResultOrUnknownError<CacheResult<MslCompilation>> TranslateToMSL(
    DeviceBase* device,
    const ProgrammableStage& programmableStage,
    SingleShaderStage stage,
    const PipelineLayout* layout,
    uint32_t sampleMask,
    const RenderPipeline* renderPipeline,
    bool useStrictMath,
    const ImmediateMask& pipelineImmediateMask) {
    bool useArgumentBuffers = device->IsToggleEnabled(Toggle::MetalUseArgumentBuffers);

    auto ToMSLBindPoint = [&](BindGroupIndex group, BindingIndex index) -> tint::BindingPoint {
        if (useArgumentBuffers) {
            return tint::BindingPoint{
                .group = uint32_t{group},
                .binding = ToMTLArgumentBufferIndex(index),
            };
        }
        return tint::BindingPoint{
            .group = 0,
            .binding = uint32_t{layout->GetBindingIndexInfo(stage)[group][index]},
        };
    };

    tint::Bindings bindings = GenerateBindingRemapping(layout, stage, ToMSLBindPoint);
    tint::msl::writer::ArrayLengthOptions arrayLengthFromConstants =
        GenerateArrayLengthOptions(layout, stage);

    std::unordered_map<uint32_t, tint::msl::writer::ArgumentBufferInfo> argumentBufferInfo =
        GenerateArgumentBufferInfo(layout, useArgumentBuffers);

    OptionalVertexPullingTransformConfig vertexPullingTransformConfig;
    if (stage == SingleShaderStage::Vertex &&
        device->IsToggleEnabled(Toggle::MetalEnableVertexPulling)) {
        vertexPullingTransformConfig =
            BuildVertexPullingTransformConfig(*renderPipeline, kPullingBufferBindGroupID);

        for (VertexBufferSlot slot : renderPipeline->GetVertexBuffersUsed()) {
            arrayLengthFromConstants.bindpoint_to_size_index.emplace(
                tint::BindingPoint{kPullingBufferBindGroupID,
                                   uint32_t{VertexBufferSlotToMetalBufferIndex(slot)}},
                uint32_t{VertexBufferSlotToLengthArrayIndex(slot)});
        }
    }

    if (!arrayLengthFromConstants.bindpoint_to_size_index.empty()) {
        arrayLengthFromConstants.buffer_sizes_offset =
            GetImmediateBufferSizesByteOffset(pipelineImmediateMask);
    }

    // Type should match src/tint/lang/msl/writer/common/options.h
    std::unordered_map<uint32_t, uint32_t> pixelLocalAttachments;
    if (stage == SingleShaderStage::Fragment && layout->HasPixelLocalStorage()) {
        const AttachmentState* attachmentState = renderPipeline->GetAttachmentState();
        const std::vector<wgpu::TextureFormat>& storageAttachmentSlots =
            attachmentState->GetStorageAttachmentSlots();
        std::vector<ColorAttachmentIndex> storageAttachmentPacking =
            attachmentState->ComputeStorageAttachmentPackingInColorAttachments();

        for (uint32_t i = 0; i < storageAttachmentSlots.size(); i++) {
            pixelLocalAttachments[i] = uint8_t{storageAttachmentPacking[i]};
        }
    }

    std::optional<tint::ResourceTableConfig> resourceTableConfig = std::nullopt;
    if (layout->UsesResourceTable()) {
        auto bindingTypeOrder = ResourceTableDefaultResources::GetOrder();
        resourceTableConfig = tint::ResourceTableConfig{
            .resource_table_binding{kPlaceholderBindGroupID, uint32_t{kResourceTableBindingSlot}},
            .storage_buffer_binding{kPlaceholderBindGroupID, uint32_t{kResourceTableStorageSlot}},
            .default_binding_type_order = {bindingTypeOrder.begin(), bindingTypeOrder.end()},
            .binding_to_resource_type = GenerateBindingToResourceType(layout, ToMSLBindPoint),
        };
    }

    MslCompilationRequest req = {};
    req.stage = stage;
    req.shaderModuleHash = programmableStage.module->GetHash();
    req.inputProgram = UnsafeUnserializedValue(programmableStage.module->UseTintProgram());
    req.disableSymbolRenaming = device->IsToggleEnabled(Toggle::DisableSymbolRenaming);
    req.usesSubgroupMatrix = programmableStage.metadata->usesSubgroupMatrix;
    req.platform = UnsafeUnserializedValue(device->GetPlatform());
    req.useStrictMath = useStrictMath;

    req.tintOptions.substitute_overrides_config = {
        .map = BuildSubstituteOverridesTransformConfig(programmableStage),
    };
    req.tintOptions.strip_all_names = !req.disableSymbolRenaming;
    req.tintOptions.entry_point_name = programmableStage.entryPoint;
    req.tintOptions.remapped_entry_point_name = device->GetIsolatedEntryPointName();
    req.tintOptions.disable_robustness = !device->IsRobustnessEnabled();
    req.tintOptions.disable_workgroup_init = device->IsToggleEnabled(Toggle::DisableWorkgroupInit);
    req.tintOptions.disable_polyfill_integer_div_mod =
        device->IsToggleEnabled(Toggle::DisablePolyfillsOnIntegerDivisonAndModulo);
    req.tintOptions.disable_integer_range_analysis =
        !device->IsToggleEnabled(Toggle::EnableIntegerRangeAnalysisInRobustness);

    req.tintOptions.fixed_sample_mask = sampleMask;
    req.tintOptions.emit_vertex_point_size =
        stage == SingleShaderStage::Vertex &&
        renderPipeline->GetPrimitiveTopology() == wgpu::PrimitiveTopology::PointList;
    req.tintOptions.immediate_binding_point = uint32_t{kImmediateBlockBufferSlot};
    req.tintOptions.array_length_from_constants = std::move(arrayLengthFromConstants);
    req.tintOptions.pixel_local_attachments = std::move(pixelLocalAttachments);
    req.tintOptions.bindings = std::move(bindings);
    req.tintOptions.resource_table = std::move(resourceTableConfig);
    req.tintOptions.vertex_pulling_config = std::move(vertexPullingTransformConfig);

    // Set internal immediate offsets
    if (stage == SingleShaderStage::Fragment &&
        HasImmediates(&RenderImmediates::clampFragDepth, pipelineImmediateMask)) {
        uint32_t offsetStartBytes = GetImmediateByteOffsetInPipeline(
            &RenderImmediates::clampFragDepth, pipelineImmediateMask);
        req.tintOptions.depth_range_offsets = {offsetStartBytes,
                                               offsetStartBytes + kImmediateElementByteSize};
    }
    if (stage == SingleShaderStage::Compute) {
        req.tintOptions.non_constant_zero_offset = GetImmediateByteOffsetInPipeline(
            &ComputeImmediates::nonConstantZero, pipelineImmediateMask);
        if (useArgumentBuffers) {
            req.tintOptions.argument_buffers_dynamic_offsets_immediate_data_offset =
                GetImmediateByteOffsetInPipelineIfAny(&ComputeImmediates::dynamicOffsets,
                                                      pipelineImmediateMask);
        }
    } else {
        req.tintOptions.non_constant_zero_offset = GetImmediateByteOffsetInPipeline(
            &RenderImmediates::nonConstantZero, pipelineImmediateMask);
        if (useArgumentBuffers) {
            req.tintOptions.argument_buffers_dynamic_offsets_immediate_data_offset =
                GetImmediateByteOffsetInPipelineIfAny(&RenderImmediates::dynamicOffsets,
                                                      pipelineImmediateMask);
        }
    }

    req.tintOptions.use_argument_buffers = useArgumentBuffers;
    req.tintOptions.group_to_argument_buffer_info = std::move(argumentBufferInfo);

    req.tintOptions.workarounds.scalarize_max_min_clamp =
        device->IsToggleEnabled(Toggle::ScalarizeMaxMinClamp);
    req.tintOptions.workarounds.disable_module_constant_f16 =
        device->IsToggleEnabled(Toggle::MetalDisableModuleConstantF16);
    req.tintOptions.workarounds.polyfill_subgroup_broadcast_f16 =
        device->IsToggleEnabled(Toggle::EnableSubgroupsIntelGen9);
    req.tintOptions.workarounds.polyfill_clamp_float =
        device->IsToggleEnabled(Toggle::MetalPolyfillClampFloat);
    req.tintOptions.workarounds.polyfill_unpack_2x16_snorm =
        device->IsToggleEnabled(Toggle::MetalPolyfillUnpack2x16snorm);
    req.tintOptions.workarounds.polyfill_unpack_2x16_unorm =
        device->IsToggleEnabled(Toggle::MetalPolyfillUnpack2x16unorm);
    req.tintOptions.workarounds.polyfill_tanh_f16 =
        device->IsToggleEnabled(Toggle::MetalPolyfillTanhF16);
    req.tintOptions.workarounds.replace_workgroup_bool_with_u32 =
        device->IsToggleEnabled(Toggle::MetalReplaceWorkgroupBoolWithU32);
    req.tintOptions.workarounds.collapse_subgroup_min_max =
        device->IsToggleEnabled(Toggle::CollapseSubgroupMinMax);
    req.tintOptions.workarounds.guard_u32_div_mod = device->IsToggleEnabled(Toggle::GuardU32DivMod);
    req.tintOptions.workarounds.polyfill_bool_vec_dynamic_load =
        device->IsToggleEnabled(Toggle::PolyfillBoolVecDynamicLoad);
    req.tintOptions.workarounds.polyfill_bool_vec_dynamic_store =
        device->IsToggleEnabled(Toggle::PolyfillBoolVecDynamicStore);
    req.tintOptions.workarounds.polyfill_extract_bits =
        device->IsToggleEnabled(Toggle::MetalPolyfillExtractBits);

    req.tintOptions.extensions.disable_demote_to_helper =
        device->IsToggleEnabled(Toggle::DisableDemoteToHelper);
    req.tintOptions.extensions.enable_tensors = device->IsToggleEnabled(Toggle::MetalEnableTensors);

    req.limits = LimitsForCompilationRequest::Create(device->GetLimits().v1);
    req.adapterSupportedLimits = UnsafeUnserializedValue(
        LimitsForCompilationRequest::Create(device->GetAdapter()->GetLimits().v1));
    req.minSubgroupSize = device->GetAdapter()->GetPhysicalDevice()->GetSubgroupMinSize();
    req.maxSubgroupSize = device->GetAdapter()->GetPhysicalDevice()->GetSubgroupMaxSize();

    CacheResult<MslCompilation> mslCompilation;
    DAWN_TRY_LOAD_OR_RUN(
        mslCompilation, device, std::move(req), MslCompilation::FromValidatedBlob,
        [](MslCompilationRequest r) -> ResultOrUnknownError<MslCompilation> {
            TRACE_EVENT(DAWN_TRACE_CATEGORY(), "tint::msl::writer::Generate");
            // Requires Tint Program here right before actual using.
            auto shaderModule = r.inputProgram.UnsafeGetValue();
            auto inputProgram = shaderModule->GetTintProgram();
            auto device = shaderModule->GetDevice();
            const tint::Program* tintInputProgram = &(inputProgram->program);
            // Convert the AST program to an IR module.
            tint::Result<tint::core::ir::Module> ir;
            {
                SCOPED_DAWN_HISTOGRAM_TIMER_MICROS(r.platform.UnsafeGetValue(),
                                                   "ShaderModuleProgramToIR");
                tint::wgsl::reader::IROptions irOptions{
                    .ice_callback = device->GetTintInternalCompilerErrorCallback(),
                    .dump_ir_when_validating = device->IsToggleEnabled(Toggle::DumpTintIR),
                    .enable_validation_asserts =
                        device->IsToggleEnabled(Toggle::EnableTintIRValidationAsserts),
                };
                ir = tint::wgsl::reader::ProgramToLoweredIR(*tintInputProgram, irOptions);
                DAWN_INVALID_IF(ir != tint::Success,
                                "An error occurred while generating Tint IR\n%s",
                                ir.Failure().reason);
            }

            // Generate MSL.
            tint::Result<tint::msl::writer::Output> result;
            {
                SCOPED_DAWN_HISTOGRAM_TIMER_MICROS(r.platform.UnsafeGetValue(),
                                                   "ShaderModuleGenerateMSL");
                result = tint::msl::writer::Generate(ir.Get(), r.tintOptions);
                DAWN_INVALID_IF(result != tint::Success,
                                "An error occurred while generating MSL:\n%s",
                                result.Failure().reason);
            }

            // Workgroup validation has to come after `Generate` because it may require
            // overrides to have been substituted.
            Extent3D localSize{0, 0, 0};
            if (r.stage == SingleShaderStage::Compute) {
                // Validate workgroup size and workgroup storage size.
                DAWN_TRY_ASSIGN(localSize,
                                ValidateComputeStageWorkgroupSize(
                                    result->workgroup_info, r.usesSubgroupMatrix, r.maxSubgroupSize,
                                    r.limits, r.adapterSupportedLimits.UnsafeGetValue()));

                if (!result->workgroup_allocations.empty()) {
                    DAWN_ASSERT(result->workgroup_allocations.size() == 1);

                    uint32_t maxComputeWorkgroupStorageSize =
                        r.limits.maxComputeWorkgroupStorageSize;
                    uint64_t size = result->workgroup_allocations.front();
                    DAWN_PIPELINE_UNCATEGORIZED_IF(
                        size > maxComputeWorkgroupStorageSize,
                        "The total combined workgroup storage (%u bytes) size with all workgroup "
                        "variables combined into a single structure is larger than the maximum "
                        "allowed (%u bytes).%s",
                        size, maxComputeWorkgroupStorageSize,
                        DAWN_INCREASE_LIMIT_MESSAGE(r.adapterSupportedLimits.UnsafeGetValue(),
                                                    maxComputeWorkgroupStorageSize, size));
                }

                if (result->workgroup_info.subgroup_size.has_value()) {
                    uint32_t explicitSubgroupSize = result->workgroup_info.subgroup_size.value();
                    DAWN_INVALID_IF(
                        explicitSubgroupSize < r.minSubgroupSize ||
                            explicitSubgroupSize > r.maxSubgroupSize,
                        "The subgroup_size attribute (%u) is not in the allowed range ([%u, %u]).",
                        explicitSubgroupSize, r.minSubgroupSize, r.maxSubgroupSize);
                }
            }

            auto msl = std::move(result->msl);
            // Metal supports math_mode as both compiler option and as a pragma. We add the
            // math_mode here as a string conditional on OSx version as the compiler option only
            // exists for MacOS after 15. See the Metal 4 spec for more information.
            // Note: this math_mode takes precedence over global flags provide to the compiler
            // (including the deprecated fastMathEnabled compiler option).
            std::string math_mode_heading;
            // TODO(590907748): Fix AMD issues to disable fast math via the compiler option.
            // TODO(590925143): Fix Intel issues to disable fast math via the compiler option.
            // We can remove this pragma completely when all vendors are using the compiler option.
            if (@available(macOS 15.0, iOS 18.0, *)) {
                if (!gpu_info::IsApple(device->GetPhysicalDevice()->GetVendorId())) {
                    math_mode_heading = "\n#pragma METAL fp math_mode(";
                    math_mode_heading += r.useStrictMath ? "safe" : "relaxed";
                    math_mode_heading += +")\n";
                }
            }
            // Metal uses Clang to compile the shader as C++14. Disable everything in the -Wall
            // category. -Wunused-variable in particular comes up a lot in generated code, and
            // some (old?) Metal drivers accidentally treat it as a MTLLibraryErrorCompileError
            // instead of a warning.
            msl = R"(#ifdef __clang__
#pragma clang diagnostic ignored "-Wall"
#endif
)" + math_mode_heading +
                  msl;

            return MslCompilation{{
                std::move(msl),
                r.tintOptions.remapped_entry_point_name,
                result->has_invariant_attribute,
                std::move(result->workgroup_allocations),
                localSize,
            }};
        },
        "Metal.CompileShaderToMSL");

    if (device->IsToggleEnabled(Toggle::DumpShaders)) {
        std::ostringstream dumpedMsg;
        dumpedMsg << "/* Dumped generated MSL */\n" << mslCompilation->msl;
        device->EmitLog(wgpu::LoggingType::Info, dumpedMsg.str().c_str());
    }

    return mslCompilation;
}

struct PreparedMslStage {
    CacheResult<MslCompilation> mslCompilation;
    Device::MtlLibraryCacheKey cacheKey;
    NSRef<MTLCompileOptions> compileOptions;
    NSPRef<id<MTLLibrary>> library;
    std::string entryPointName;
    bool fromCache = false;
};

struct AsyncLibraryCompileState {
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    NSPRef<id<MTLLibrary>> library;
    bool hasError = false;
    NSInteger errorCode = 0;
    std::string errorDescription;
};

NSRef<MTLCompileOptions> BuildMtlCompileOptions(DeviceBase* device,
                                                bool hasInvariantAttribute,
                                                bool strictMath,
                                                Device::MtlLibraryCacheKey* outKey) {
    NSRef<MTLCompileOptions> compileOptions = AcquireNSRef([[MTLCompileOptions alloc] init]);
    bool preserveInvariance = false;
    if (hasInvariantAttribute) {
        (*compileOptions).preserveInvariance = true;
        preserveInvariance = true;
    }

    bool enableLogging = false;
    // TODO(433534277): Warn if the pipeline uses print but it is not available or enabled.
#if __MAC_OS_X_VERSION_MAX_ALLOWED >= 150000
    if (device->IsToggleEnabled(Toggle::EnableShaderPrint)) {
        if (@available(macOS 15.0, iOS 18.0, *)) {
            (*compileOptions).enableLogging = true;
            (*compileOptions).languageVersion = MTLLanguageVersion3_2;
            enableLogging = true;
        }
    }
#endif

    bool fastMathEnabled = true;
    // If possible we will use relaxed math as a pragma in the source rather than this fast math
    // global compiler option. See crbug.com/425650181
    if (@available(macOS 15.0, iOS 18.0, *)) {
        // Default to relaxed math unless strict math is requested.
        // Using fast math can cause security issues due to assumptions about Inf/NaN.
        // TODO(590907748): Fix issues for AMD that prevented disabling fast math.
        // TODO(590925143): Fix issues for Intel that prevented disabling fast math.
        if (gpu_info::IsApple(device->GetPhysicalDevice()->GetVendorId())) {
            if (strictMath) {
                (*compileOptions).mathMode = MTLMathModeSafe;
            } else {
                (*compileOptions).mathMode = MTLMathModeRelaxed;
            }
        }
    } else {
// Always disable fast math on older OS versions since there is no way to enable relaxed math.
// Silence the warning that fastMathEnabled is deprecated since we cannot remove it until the
// minimum support macOS version is macOS 15.0.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        // TODO(590907748): Fix issues for AMD that prevented disabling fast math.
        // TODO(590925143): Fix issues for Intel that prevented disabling fast math.
        if (gpu_info::IsApple(device->GetPhysicalDevice()->GetVendorId())) {
            (*compileOptions).fastMathEnabled = false;
        } else {
            (*compileOptions).fastMathEnabled = !strictMath;
        }
        fastMathEnabled = (*compileOptions).fastMathEnabled;
#pragma clang diagnostic pop
    }

    outKey->languageVersion = static_cast<uint64_t>((*compileOptions).languageVersion);
    outKey->preserveInvariance = preserveInvariance;
    outKey->enableLogging = enableLogging;
    outKey->fastMathEnabled = fastMathEnabled;
    outKey->strictMath = strictMath;
    return compileOptions;
}

MaybeUnknownError PrepareMslStage(ShaderModule* module,
                                  SingleShaderStage stage,
                                  const ProgrammableStage& programmableStage,
                                  const PipelineLayout* layout,
                                  const ImmediateMask& pipelineImmediateMask,
                                  uint32_t sampleMask,
                                  const RenderPipeline* renderPipeline,
                                  PreparedMslStage* out) {
    if (stage == SingleShaderStage::Vertex) {
        DAWN_ASSERT(renderPipeline != nullptr);
    }

    out->entryPointName = programmableStage.entryPoint;
    const bool strictMath = module->GetStrictMath().value_or(false);

    DAWN_TRY_ASSIGN(
        out->mslCompilation,
        TranslateToMSL(module->GetDevice(), programmableStage, stage, layout, sampleMask,
                       renderPipeline, strictMath, pipelineImmediateMask));

    Device* device = ToBackend(module->GetDevice());
    out->cacheKey.mslSource = out->mslCompilation->msl;
    out->cacheKey.isolationKey = std::string(device->GetIsolatedEntryPointName());
    out->compileOptions = BuildMtlCompileOptions(
        device, out->mslCompilation->hasInvariantAttribute, strictMath, &out->cacheKey);

    out->library = device->LookupMtlLibrary(out->cacheKey);
    if (out->library != nullptr) {
        out->fromCache = true;
        device->RecordMtlLibraryCacheHitForTesting();
    } else {
        device->RecordMtlLibraryCacheMissForTesting();
    }
    return {};
}

MaybeUnknownError FinalizeMslFunction(ShaderModule* module,
                                      PreparedMslStage* prepared,
                                      ShaderModule::MetalFunctionData* out) {
    DAWN_ASSERT(prepared->library != nil);

    out->workgroupAllocations = std::move(prepared->mslCompilation->workgroupAllocations);
    out->localWorkgroupSize =
        MTLSizeMake(prepared->mslCompilation->localWorkgroupSize.width,
                    prepared->mslCompilation->localWorkgroupSize.height,
                    prepared->mslCompilation->localWorkgroupSize.depthOrArrayLayers);

    NSRef<NSString> name = AcquireNSRef([[NSString alloc]
        initWithUTF8String:prepared->mslCompilation->remappedEntryPointName.c_str()]);

    {
        TRACE_EVENT(DAWN_TRACE_CATEGORY(), "MTLLibrary::newFunctionWithName");
        out->function = AcquireNSPRef([*prepared->library newFunctionWithName:name.Get()]);
        // TODO(372181030): Remove this unnecessary check when we understand why the MTLFunction
        // might be nil here.
        if (out->function == nil) {
            std::string availableFunctions;
            for (NSString* fn : [*prepared->library functionNames]) {
                availableFunctions += "\n - \"";
                availableFunctions += [fn UTF8String];
            }
            return DAWN_PIPELINE_UNCATEGORIZED_ERROR(
                "ShaderModuleMTL: failed to get the MTLFunction \'%s\' from produced MSL "
                "shader below:\n\n%s\n\nAvailable functions are:%s",
                prepared->mslCompilation->remappedEntryPointName, prepared->mslCompilation->msl,
                availableFunctions);
        }
    }

    std::ostringstream labelStream;
    labelStream << module->GetLabel() << "::" << prepared->entryPointName;
    SetDebugName(module->GetDevice(), out->function.Get(), "Dawn_ShaderModule", labelStream.str());
    module->GetDevice()->GetBlobCache()->EnsureStored(prepared->mslCompilation);

    // For emitting MSL in error message if render pipeline creation fails.
    out->msl = std::move(prepared->mslCompilation->msl);

    return {};
}

MaybeUnknownError CompileMtlLibrarySync(Device* device, PreparedMslStage* prepared) {
    if (prepared->library != nullptr) {
        return {};
    }

    @autoreleasepool {
        NSRef<NSString> mslSource = AcquireNSRef(
            [[NSString alloc] initWithUTF8String:prepared->mslCompilation->msl.c_str()]);
        auto mtlDevice = device->GetMTLDevice();
        NSError* error = nullptr;

        platform::metrics::DawnHistogramTimer timer(device->GetPlatform());
        {
            TRACE_EVENT(DAWN_TRACE_CATEGORY(), "MTLDevice::newLibraryWithSource");
            prepared->library =
                AcquireNSPRef([mtlDevice newLibraryWithSource:mslSource.Get()
                                                      options:prepared->compileOptions.Get()
                                                        error:&error]);
        }

        if (error != nullptr) {
            DAWN_PIPELINE_UNCATEGORIZED_IF(
                error.code != MTLLibraryErrorCompileWarning,
                "ShaderModuleMTL: Unable to create library object: %s from "
                "produced MSL shader below:\n\n%s",
                [error.localizedDescription UTF8String], prepared->mslCompilation->msl);
        }
        DAWN_ASSERT(prepared->library != nil);
        timer.RecordMicroseconds("Metal.newLibraryWithSource.CacheMiss");
        device->StoreMtlLibrary(std::move(prepared->cacheKey), prepared->library);
    }
    return {};
}

}  // namespace

MaybeUnknownError ShaderModule::CreateFunction(SingleShaderStage stage,
                                               const ProgrammableStage& programmableStage,
                                               const PipelineLayout* layout,
                                               const ImmediateMask& pipelineImmediateMask,
                                               ShaderModule::MetalFunctionData* out,
                                               uint32_t sampleMask,
                                               const RenderPipeline* renderPipeline) {
    TRACE_EVENT(DAWN_TRACE_CATEGORY(), "metal::ShaderModule::CreateFunction", "label",
                utils::GetLabelForTrace(GetLabel()));

    DAWN_ASSERT(!IsError());
    DAWN_ASSERT(out);

    PreparedMslStage prepared;
    DAWN_TRY(PrepareMslStage(this, stage, programmableStage, layout, pipelineImmediateMask,
                             sampleMask, renderPipeline, &prepared));
    DAWN_TRY(CompileMtlLibrarySync(ToBackend(GetDevice()), &prepared));
    return FinalizeMslFunction(this, &prepared, out);
}

// static
MaybeUnknownError ShaderModule::CreateRenderFunctions(const ProgrammableStage& vertexStage,
                                                      const ProgrammableStage& fragmentStage,
                                                      const PipelineLayout* layout,
                                                      const ImmediateMask& pipelineImmediateMask,
                                                      uint32_t sampleMask,
                                                      const RenderPipeline* renderPipeline,
                                                      MetalFunctionData* outVertex,
                                                      MetalFunctionData* outFragment) {
    ShaderModule* vertexModule = ToBackend(vertexStage.module.Get());
    ShaderModule* fragmentModule = ToBackend(fragmentStage.module.Get());
    DAWN_ASSERT(!vertexModule->IsError());
    DAWN_ASSERT(!fragmentModule->IsError());
    Device* device = ToBackend(vertexModule->GetDevice());

    PreparedMslStage preparedVertex;
    DAWN_TRY_CONTEXT(PrepareMslStage(vertexModule, SingleShaderStage::Vertex, vertexStage, layout,
                                     pipelineImmediateMask, 0xFFFFFFFF, renderPipeline,
                                     &preparedVertex),
                     " getting vertex MTLFunction for %s", renderPipeline);

    std::shared_ptr<AsyncLibraryCompileState> vertexState;
    std::optional<platform::metrics::DawnHistogramTimer> vertexTimer;
    if (preparedVertex.library == nullptr) {
        vertexState = std::make_shared<AsyncLibraryCompileState>();
        vertexTimer.emplace(device->GetPlatform());
        @autoreleasepool {
            NSRef<NSString> vertexMsl = AcquireNSRef(
                [[NSString alloc] initWithUTF8String:preparedVertex.mslCompilation->msl.c_str()]);
            [device->GetMTLDevice()
                newLibraryWithSource:vertexMsl.Get()
                             options:preparedVertex.compileOptions.Get()
                   completionHandler:^(id<MTLLibrary> lib, NSError* error) {
                       std::lock_guard<std::mutex> lock(vertexState->mutex);
                       if (error != nullptr && error.code != MTLLibraryErrorCompileWarning) {
                           vertexState->hasError = true;
                           vertexState->errorCode = error.code;
                           vertexState->errorDescription =
                               error.localizedDescription
                                   ? std::string([error.localizedDescription UTF8String])
                                   : std::string("unknown Metal error");
                       } else {
                           vertexState->library = lib;
                       }
                       vertexState->done = true;
                       vertexState->cv.notify_one();
                   }];
        }
    }

    PreparedMslStage preparedFragment;
    MaybeUnknownError fragmentResult =
        PrepareMslStage(fragmentModule, SingleShaderStage::Fragment, fragmentStage, layout,
                        pipelineImmediateMask, sampleMask, renderPipeline, &preparedFragment);
    if (fragmentResult.IsSuccess()) {
        fragmentResult = CompileMtlLibrarySync(device, &preparedFragment);
    }

    // Always join the in-flight vertex newLibraryWithSource completion handler before returning,
    // even if fragment compilation failed.
    if (vertexState != nullptr) {
        std::unique_lock<std::mutex> lock(vertexState->mutex);
        vertexState->cv.wait(lock, [&] { return vertexState->done; });
        if (fragmentResult.IsError()) {
            DAWN_TRY_CONTEXT(std::move(fragmentResult), " getting fragment MTLFunction for %s",
                             renderPipeline);
        }
        if (vertexState->hasError) {
            return DAWN_PIPELINE_UNCATEGORIZED_ERROR(
                "ShaderModuleMTL: Unable to create library object: %s from "
                "produced MSL shader below:\n\n%s",
                vertexState->errorDescription, preparedVertex.mslCompilation->msl);
        }
        DAWN_PIPELINE_UNCATEGORIZED_IF(
            vertexState->library == nil,
            "ShaderModuleMTL: Unable to create vertex library object from "
            "produced MSL shader below:\n\n%s",
            preparedVertex.mslCompilation->msl);
        vertexTimer->RecordMicroseconds("Metal.newLibraryWithSource.CacheMiss");
        preparedVertex.library = std::move(vertexState->library);
        device->StoreMtlLibrary(std::move(preparedVertex.cacheKey), preparedVertex.library);
    } else {
        DAWN_TRY_CONTEXT(std::move(fragmentResult), " getting fragment MTLFunction for %s",
                         renderPipeline);
    }

    DAWN_TRY_CONTEXT(FinalizeMslFunction(vertexModule, &preparedVertex, outVertex),
                     " getting vertex MTLFunction for %s", renderPipeline);
    DAWN_TRY_CONTEXT(FinalizeMslFunction(fragmentModule, &preparedFragment, outFragment),
                     " getting fragment MTLFunction for %s", renderPipeline);
    return {};
}
}  // namespace dawn::native::metal
