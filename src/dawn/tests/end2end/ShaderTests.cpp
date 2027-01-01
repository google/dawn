// Copyright 2021 The Dawn & Tint Authors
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

#include <algorithm>
#include <array>
#include <numeric>
#include <sstream>
#include <string>
#include <vector>

#include "src/dawn/tests/DawnTest.h"
#include "src/dawn/utils/ComboRenderPipelineDescriptor.h"
#include "src/dawn/utils/WGPUHelpers.h"
#include "src/utils/compiler.h"

namespace dawn {
namespace {

class ShaderTests : public DawnTest {
  protected:
    void GetRequiredLimits(const dawn::utils::ComboLimits& supported,
                           dawn::utils::ComboLimits& required) override {
        // Just copy all the limits, though all we really care about is
        // maxStorageBuffersInFragmentStage
        // maxStorageTexturesInFragmentStage
        // maxStorageBuffersInVertexStage
        // maxStorageTexturesInVertexStage
        supported.UnlinkedCopyTo(&required);
    }

    std::vector<wgpu::FeatureName> GetRequiredFeatures() override {
        std::vector<wgpu::FeatureName> features;
        if (SupportsFeatures({wgpu::FeatureName::ShaderF16})) {
            features.push_back(wgpu::FeatureName::ShaderF16);
        }
        return features;
    }

  public:
    wgpu::Buffer CreateBuffer(const std::vector<uint32_t>& data,
                              wgpu::BufferUsage usage = wgpu::BufferUsage::Storage |
                                                        wgpu::BufferUsage::CopySrc) {
        uint64_t bufferSize = static_cast<uint64_t>(data.size() * sizeof(uint32_t));
        return utils::CreateBufferFromData(device, data.data(), bufferSize, usage);
    }

    wgpu::Buffer CreateBuffer(const uint32_t count,
                              wgpu::BufferUsage usage = wgpu::BufferUsage::Storage |
                                                        wgpu::BufferUsage::CopySrc) {
        return CreateBuffer(std::vector<uint32_t>(count, 0), usage);
    }

    wgpu::ComputePipeline CreateComputePipeline(
        const std::string& shader,
        const char* entryPoint = nullptr,
        const std::vector<wgpu::ConstantEntry>* constants = nullptr) {
        wgpu::ComputePipelineDescriptor csDesc;
        csDesc.compute.module = utils::CreateShaderModule(device, shader.c_str());
        csDesc.compute.entryPoint = entryPoint;
        if (constants) {
            csDesc.compute.constants = constants->data();
            csDesc.compute.constantCount = constants->size();
        }
        return device.CreateComputePipeline(&csDesc);
    }
};

// Test that log2 is being properly calculated, base on crbug.com/1046622
TEST_P(ShaderTests, ComputeLog2) {
    uint32_t const kSteps = 19;
    std::vector<uint32_t> expected{0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 32};
    wgpu::Buffer buffer = CreateBuffer(kSteps);

    std::string shader = R"(
struct Buf {
    data : array<u32, 19>
}

@group(0) @binding(0) var<storage, read_write> buf : Buf;

@compute @workgroup_size(1) fn main() {
    let factor : f32 = 1.0001;

    buf.data[0] = u32(log2(1.0 * factor));
    buf.data[1] = u32(log2(2.0 * factor));
    buf.data[2] = u32(log2(3.0 * factor));
    buf.data[3] = u32(log2(4.0 * factor));
    buf.data[4] = u32(log2(7.0 * factor));
    buf.data[5] = u32(log2(8.0 * factor));
    buf.data[6] = u32(log2(15.0 * factor));
    buf.data[7] = u32(log2(16.0 * factor));
    buf.data[8] = u32(log2(31.0 * factor));
    buf.data[9] = u32(log2(32.0 * factor));
    buf.data[10] = u32(log2(63.0 * factor));
    buf.data[11] = u32(log2(64.0 * factor));
    buf.data[12] = u32(log2(127.0 * factor));
    buf.data[13] = u32(log2(128.0 * factor));
    buf.data[14] = u32(log2(255.0 * factor));
    buf.data[15] = u32(log2(256.0 * factor));
    buf.data[16] = u32(log2(511.0 * factor));
    buf.data[17] = u32(log2(512.0 * factor));
    buf.data[18] = u32(log2(4294967295.0 * factor));
})";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), buffer, 0, kSteps);
}

TEST_P(ShaderTests, BadWGSL) {
    DAWN_TEST_UNSUPPORTED_IF(HasToggleEnabled("skip_validation"));

    std::string shader = R"(
I am an invalid shader and should never pass validation!
})";
    ASSERT_DEVICE_ERROR(utils::CreateShaderModule(device, shader.c_str()));
}

// Tests that shaders using non-struct function parameters and return values for shader stage I/O
// can compile and link successfully.
TEST_P(ShaderTests, WGSLParamIO) {
    std::string vertexShader = R"(
@vertex
fn main(@builtin(vertex_index) VertexIndex : u32) -> @builtin(position) vec4f {
    var pos = array(
        vec2f(-1.0,  1.0),
        vec2f( 1.0,  1.0),
        vec2f( 0.0, -1.0));
    return vec4f(pos[VertexIndex], 0.0, 1.0);
})";
    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, vertexShader.c_str());

    std::string fragmentShader = R"(
@fragment
fn main(@builtin(position) fragCoord : vec4f) -> @location(0) vec4f {
    return vec4f(fragCoord.xy, 0.0, 1.0);
})";
    wgpu::ShaderModule fsModule = utils::CreateShaderModule(device, fragmentShader.c_str());

    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = vsModule;
    rpDesc.cFragment.module = fsModule;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
}

// Tests that a vertex shader using struct function parameters and return values for shader stage
// I/O can compile and link successfully against a fragement shader using compatible non-struct I/O.
TEST_P(ShaderTests, WGSLMixedStructParamIO) {
    std::string vertexShader = R"(
struct VertexIn {
    @location(0) position : vec3f,
    @location(1) color : vec4f,
}

struct VertexOut {
    @location(0) color : vec4f,
    @builtin(position) position : vec4f,
}

@vertex
fn main(input : VertexIn) -> VertexOut {
    var output : VertexOut;
    output.position = vec4f(input.position, 1.0);
    output.color = input.color;
    return output;
})";
    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, vertexShader.c_str());

    std::string fragmentShader = R"(
@fragment
fn main(@location(0) color : vec4f) -> @location(0) vec4f {
    return color;
})";
    wgpu::ShaderModule fsModule = utils::CreateShaderModule(device, fragmentShader.c_str());

    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = vsModule;
    rpDesc.cFragment.module = fsModule;
    rpDesc.vertex.bufferCount = 1;
    rpDesc.cBuffers[0].attributeCount = 2;
    rpDesc.cBuffers[0].arrayStride = 28;
    rpDesc.cAttributes[0].shaderLocation = 0;
    rpDesc.cAttributes[0].format = wgpu::VertexFormat::Float32x3;
    rpDesc.cAttributes[1].shaderLocation = 1;
    rpDesc.cAttributes[1].format = wgpu::VertexFormat::Float32x4;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
}

// Tests that shaders using struct function parameters and return values for shader stage I/O
// can compile and link successfully.
TEST_P(ShaderTests, WGSLStructIO) {
    std::string vertexShader = R"(
struct VertexIn {
    @location(0) position : vec3f,
    @location(1) color : vec4f,
}

struct VertexOut {
    @location(0) color : vec4f,
    @builtin(position) position : vec4f,
}

@vertex
fn main(input : VertexIn) -> VertexOut {
    var output : VertexOut;
    output.position = vec4f(input.position, 1.0);
    output.color = input.color;
    return output;
})";
    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, vertexShader.c_str());

    std::string fragmentShader = R"(
struct FragmentIn {
    @location(0) color : vec4f,
    @builtin(position) fragCoord : vec4f,
}

@fragment
fn main(input : FragmentIn) -> @location(0) vec4f {
    return input.color * input.fragCoord;
})";
    wgpu::ShaderModule fsModule = utils::CreateShaderModule(device, fragmentShader.c_str());

    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = vsModule;
    rpDesc.cFragment.module = fsModule;
    rpDesc.vertex.bufferCount = 1;
    rpDesc.cBuffers[0].attributeCount = 2;
    rpDesc.cBuffers[0].arrayStride = 28;
    rpDesc.cAttributes[0].shaderLocation = 0;
    rpDesc.cAttributes[0].format = wgpu::VertexFormat::Float32x3;
    rpDesc.cAttributes[1].shaderLocation = 1;
    rpDesc.cAttributes[1].format = wgpu::VertexFormat::Float32x4;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
}

// Tests that shaders I/O structs that us compatible locations but are not sorted by hand can link.
TEST_P(ShaderTests, WGSLUnsortedStructIO) {
    std::string vertexShader = R"(
struct VertexIn {
    @location(0) position : vec3f,
    @location(1) color : vec4f,
}

struct VertexOut {
    @builtin(position) position : vec4f,
    @location(0) color : vec4f,
}

@vertex
fn main(input : VertexIn) -> VertexOut {
    var output : VertexOut;
    output.position = vec4f(input.position, 1.0);
    output.color = input.color;
    return output;
})";
    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, vertexShader.c_str());

    std::string fragmentShader = R"(
struct FragmentIn {
    @location(0) color : vec4f,
    @builtin(position) fragCoord : vec4f,
}

@fragment
fn main(input : FragmentIn) -> @location(0) vec4f {
    return input.color * input.fragCoord;
})";
    wgpu::ShaderModule fsModule = utils::CreateShaderModule(device, fragmentShader.c_str());

    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = vsModule;
    rpDesc.cFragment.module = fsModule;
    rpDesc.vertex.bufferCount = 1;
    rpDesc.cBuffers[0].attributeCount = 2;
    rpDesc.cBuffers[0].arrayStride = 28;
    rpDesc.cAttributes[0].shaderLocation = 0;
    rpDesc.cAttributes[0].format = wgpu::VertexFormat::Float32x3;
    rpDesc.cAttributes[1].shaderLocation = 1;
    rpDesc.cAttributes[1].format = wgpu::VertexFormat::Float32x4;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
}

// Tests that shaders I/O structs can be shared between vertex and fragment shaders.
TEST_P(ShaderTests, WGSLSharedStructIO) {
    std::string shader = R"(
struct VertexIn {
    @location(0) position : vec3f,
    @location(1) color : vec4f,
}

struct VertexOut {
    @location(0) color : vec4f,
    @builtin(position) position : vec4f,
}

@vertex
fn vertexMain(input : VertexIn) -> VertexOut {
    var output : VertexOut;
    output.position = vec4f(input.position, 1.0);
    output.color = input.color;
    return output;
}

@fragment
fn fragmentMain(input : VertexOut) -> @location(0) vec4f {
    return input.color;
})";
    wgpu::ShaderModule shaderModule = utils::CreateShaderModule(device, shader.c_str());

    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = shaderModule;
    rpDesc.cFragment.module = shaderModule;
    rpDesc.vertex.bufferCount = 1;
    rpDesc.cBuffers[0].attributeCount = 2;
    rpDesc.cBuffers[0].arrayStride = 28;
    rpDesc.cAttributes[0].shaderLocation = 0;
    rpDesc.cAttributes[0].format = wgpu::VertexFormat::Float32x3;
    rpDesc.cAttributes[1].shaderLocation = 1;
    rpDesc.cAttributes[1].format = wgpu::VertexFormat::Float32x4;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
}

// Tests that sparse input output locations should work properly.
// This test is not in dawn_unittests/RenderPipelineValidationTests because we want to test the
// compilation of the pipeline in D3D12 backend.
TEST_P(ShaderTests, WGSLInterstageVariablesSparse) {
    std::string shader = R"(
struct ShaderIO {
    @builtin(position) position : vec4f,
    @location(1) attribute1 : vec4f,
    @location(3) attribute3 : vec4f,
}

@vertex
fn vertexMain() -> ShaderIO {
    var output : ShaderIO;
    output.position = vec4f(0.0, 0.0, 0.0, 1.0);
    output.attribute1 = vec4f(0.0, 0.0, 0.0, 1.0);
    output.attribute3 = vec4f(0.0, 0.0, 0.0, 1.0);
    return output;
}

@fragment
fn fragmentMain(input : ShaderIO) -> @location(0) vec4f {
    return input.attribute1;
})";
    wgpu::ShaderModule shaderModule = utils::CreateShaderModule(device, shader.c_str());

    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = shaderModule;
    rpDesc.cFragment.module = shaderModule;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
}

// Tests that interstage built-in inputs and outputs usage mismatch don't mess up with input-output
// locations.
// This test is not in dawn_unittests/RenderPipelineValidationTests because we want to test the
// compilation of the pipeline in D3D12 backend.
TEST_P(ShaderTests, WGSLInterstageVariablesBuiltinsMismatched) {
    std::string shader = R"(
struct VertexOut {
    @builtin(position) position : vec4f,
    @location(1) attribute1 : f32,
    @location(3) attribute3 : vec4f,
}

struct FragmentIn {
    @location(3) attribute3 : vec4f,
    @builtin(front_facing) front_facing : bool,
    @location(1) attribute1 : f32,
    @builtin(position) position : vec4f,
}

@vertex
fn vertexMain() -> VertexOut {
    var output : VertexOut;
    output.position = vec4f(0.0, 0.0, 0.0, 1.0);
    output.attribute1 = 1.0;
    output.attribute3 = vec4f(0.0, 0.0, 0.0, 1.0);
    return output;
}

@fragment
fn fragmentMain(input : FragmentIn) -> @location(0) vec4f {
    _ = input.front_facing;
    _ = input.position.x;
    return input.attribute3;
})";
    wgpu::ShaderModule shaderModule = utils::CreateShaderModule(device, shader.c_str());

    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = shaderModule;
    rpDesc.cFragment.module = shaderModule;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
}

// Tests that interstage inputs could be a prefix subset of the outputs.
// This test is not in dawn_unittests/RenderPipelineValidationTests because we want to test the
// compilation of the pipeline in D3D12 backend.
TEST_P(ShaderTests, WGSLInterstageVariablesPrefixSubset) {
    std::string shader = R"(
struct VertexOut {
    @builtin(position) position : vec4f,
    @location(1) attribute1 : f32,
    @location(3) attribute3 : vec4f,
}

struct FragmentIn {
    @location(1) attribute1 : f32,
    @builtin(position) position : vec4f,
}

@vertex
fn vertexMain() -> VertexOut {
    var output : VertexOut;
    output.position = vec4f(0.0, 0.0, 0.0, 1.0);
    output.attribute1 = 1.0;
    output.attribute3 = vec4f(0.0, 0.0, 0.0, 1.0);
    return output;
}

@fragment
fn fragmentMain(input : FragmentIn) -> @location(0) vec4f {
    _ = input.position.x;
    return vec4f(input.attribute1, 0.0, 0.0, 1.0);
})";
    wgpu::ShaderModule shaderModule = utils::CreateShaderModule(device, shader.c_str());

    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = shaderModule;
    rpDesc.cFragment.module = shaderModule;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
}

// Tests that interstage inputs could be a sparse non-prefix subset of the outputs.
// This test is not in dawn_unittests/RenderPipelineValidationTests because we want to test the
// compilation of the pipeline in D3D12 backend.
TEST_P(ShaderTests, WGSLInterstageVariablesSparseSubset) {
    std::string shader = R"(
struct VertexOut {
    @builtin(position) position : vec4f,
    @location(1) attribute1 : f32,
    @location(3) attribute3 : vec4f,
}

struct FragmentIn {
    @location(3) attribute3 : vec4f,
    @builtin(position) position : vec4f,
}

@vertex
fn vertexMain() -> VertexOut {
    var output : VertexOut;
    output.position = vec4f(0.0, 0.0, 0.0, 1.0);
    output.attribute1 = 1.0;
    output.attribute3 = vec4f(0.0, 0.0, 0.0, 1.0);
    return output;
}

@fragment
fn fragmentMain(input : FragmentIn) -> @location(0) vec4f {
    _ = input.position.x;
    return input.attribute3;
})";
    wgpu::ShaderModule shaderModule = utils::CreateShaderModule(device, shader.c_str());

    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = shaderModule;
    rpDesc.cFragment.module = shaderModule;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
}

// Tests that interstage inputs could be a sparse non-prefix subset of the outputs, and that
// fragment inputs are unused. This test is not in dawn_unittests/RenderPipelineValidationTests
// because we want to test the compilation of the pipeline in D3D12 backend.
TEST_P(ShaderTests, WGSLInterstageVariablesSparseSubsetUnused) {
    std::string shader = R"(
struct VertexOut {
    @builtin(position) position : vec4f,
    @location(1) attribute1 : f32,
    @location(3) attribute3 : vec4f,
}

struct FragmentIn {
    @location(3) attribute3 : vec4f,
    @builtin(position) position : vec4f,
}

@vertex
fn vertexMain() -> VertexOut {
    var output : VertexOut;
    output.position = vec4f(0.0, 0.0, 0.0, 1.0);
    output.attribute1 = 1.0;
    output.attribute3 = vec4f(0.0, 0.0, 0.0, 1.0);
    return output;
}

@fragment
fn fragmentMain(input : FragmentIn) -> @location(0) vec4f {
    return vec4f(0.0, 0.0, 0.0, 1.0);
})";
    wgpu::ShaderModule shaderModule = utils::CreateShaderModule(device, shader.c_str());

    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = shaderModule;
    rpDesc.cFragment.module = shaderModule;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
}

// Tests that interstage inputs could be empty when outputs are not.
// This test is not in dawn_unittests/RenderPipelineValidationTests because we want to test the
// compilation of the pipeline in D3D12 backend.
TEST_P(ShaderTests, WGSLInterstageVariablesEmptySubset) {
    std::string shader = R"(
struct VertexOut {
    @builtin(position) position : vec4f,
    @location(1) attribute1 : f32,
    @location(3) attribute3 : vec4f,
}

@vertex
fn vertexMain() -> VertexOut {
    var output : VertexOut;
    output.position = vec4f(0.0, 0.0, 0.0, 1.0);
    output.attribute1 = 1.0;
    output.attribute3 = vec4f(0.0, 0.0, 0.0, 1.0);
    return output;
}

@fragment
fn fragmentMain() -> @location(0) vec4f {
    return vec4f(0.0, 0.0, 0.0, 1.0);
})";
    wgpu::ShaderModule shaderModule = utils::CreateShaderModule(device, shader.c_str());

    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = shaderModule;
    rpDesc.cFragment.module = shaderModule;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
}

// Regression test for crbug.com/dawn/1733. Even when user defined attribute input is empty,
// Builtin input for the next stage could still cause register mismatch issue on D3D12 HLSL
// compiler. So the TruncateInterstageVariables transform should still be run. This test is not in
// dawn_unittests/RenderPipelineValidationTests because we want to test the compilation of the
// pipeline in D3D12 backend.
TEST_P(ShaderTests, WGSLInterstageVariablesEmptyUserAttributeSubset) {
    std::string shader = R"(
struct VertexOut {
    @builtin(position) position : vec4f,
    @location(1) attribute1 : f32,
    @location(3) attribute3 : vec4f,
}

@vertex
fn vertexMain() -> VertexOut {
    var output : VertexOut;
    output.position = vec4f(0.0, 0.0, 0.0, 1.0);
    output.attribute1 = 1.0;
    output.attribute3 = vec4f(0.0, 0.0, 0.0, 1.0);
    return output;
}

@fragment
fn fragmentMain(@builtin(position) position : vec4<f32>) -> @location(0) vec4f {
    return vec4f(0.0, 0.0, 0.0, 1.0);
})";
    wgpu::ShaderModule shaderModule = utils::CreateShaderModule(device, shader.c_str());

    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = shaderModule;
    rpDesc.cFragment.module = shaderModule;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
}

// This is a regression test for an issue caused by the FirstIndexOffset transfrom being done before
// the BindingRemapper, causing an intermediate AST to be invalid (and fail the overall
// compilation).
TEST_P(ShaderTests, FirstIndexOffsetRegisterConflictInHLSLTransforms) {
    const char* shader = R"(
// Dumped WGSL:

struct Inputs {
  @location(1) attrib1 : u32,
  // The extra register added to handle base_vertex for vertex_index conflicts with [1]
  @builtin(vertex_index) vertexIndex: u32,
}

// [1] a binding point that conflicts with the regitster
struct S1 { data : array<vec4u, 20> }
@group(0) @binding(1) var<uniform> providedData1 : S1;

@vertex fn vsMain(input : Inputs) -> @builtin(position) vec4f {
  _ = providedData1.data[input.vertexIndex][0];
  return vec4f();
}

@fragment fn fsMain() -> @location(0) vec4f {
  return vec4f();
}
    )";
    auto module = utils::CreateShaderModule(device, shader);

    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = module;
    rpDesc.cFragment.module = module;
    rpDesc.vertex.bufferCount = 1;
    rpDesc.cBuffers[0].attributeCount = 1;
    rpDesc.cBuffers[0].arrayStride = 16;
    rpDesc.cAttributes[0].shaderLocation = 1;
    rpDesc.cAttributes[0].format = wgpu::VertexFormat::Uint8x2;
    device.CreateRenderPipeline(&rpDesc);
}

// Test that WGSL built-in variable @sample_index can be used in fragment shaders.
TEST_P(ShaderTests, SampleIndex) {
    // TODO(crbug.com/dawn/673): Work around or enforce via validation that sample variables are not
    // supported on some platforms.
    DAWN_TEST_UNSUPPORTED_IF(HasToggleEnabled("disable_sample_variables"));

    // Compat mode does not support sample_index
    DAWN_TEST_UNSUPPORTED_IF(IsCompatibilityMode());

    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, R"(
@vertex
fn main(@location(0) pos : vec4f) -> @builtin(position) vec4f {
    return pos;
})");

    wgpu::ShaderModule fsModule = utils::CreateShaderModule(device, R"(
@fragment fn main(@builtin(sample_index) sampleIndex : u32)
    -> @location(0) vec4f {
    return vec4f(f32(sampleIndex), 1.0, 0.0, 1.0);
})");

    utils::ComboRenderPipelineDescriptor descriptor;
    descriptor.vertex.module = vsModule;
    descriptor.cFragment.module = fsModule;
    descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    descriptor.vertex.bufferCount = 1;
    descriptor.cBuffers[0].arrayStride = 4 * sizeof(float);
    descriptor.cBuffers[0].attributeCount = 1;
    descriptor.cAttributes[0].format = wgpu::VertexFormat::Float32x4;
    descriptor.cTargets[0].format = wgpu::TextureFormat::RGBA8Unorm;

    device.CreateRenderPipeline(&descriptor);
}

// Test overridable constants without numeric identifiers
TEST_P(ShaderTests, OverridableConstants) {
    uint32_t const kCount = 11;
    std::vector<uint32_t> expected(kCount);
    std::iota(expected.begin(), expected.end(), 0);
    wgpu::Buffer buffer = CreateBuffer(kCount);

    std::string shader = R"(
override c0: bool;              // type: bool
override c1: bool = false;      // default override
override c2: f32;               // type: float32
override c3: f32 = 0.0;         // default override
override c4: f32 = 4.0;         // default
override c5: i32;               // type: int32
override c6: i32 = 0;           // default override
override c7: i32 = 7;           // default
override c8: u32;               // type: uint32
override c9: u32 = 0u;          // default override
override c10: u32 = 10u;        // default

struct Buf {
    data : array<u32, 11>
}

@group(0) @binding(0) var<storage, read_write> buf : Buf;

@compute @workgroup_size(1) fn main() {
    buf.data[0] = u32(c0);
    buf.data[1] = u32(c1);
    buf.data[2] = u32(c2);
    buf.data[3] = u32(c3);
    buf.data[4] = u32(c4);
    buf.data[5] = u32(c5);
    buf.data[6] = u32(c6);
    buf.data[7] = u32(c7);
    buf.data[8] = u32(c8);
    buf.data[9] = u32(c9);
    buf.data[10] = u32(c10);
})";

    std::vector<wgpu::ConstantEntry> constants;
    constants.push_back({nullptr, "c0", 0});
    constants.push_back({nullptr, "c1", 1});
    constants.push_back({nullptr, "c2", 2});
    constants.push_back({nullptr, "c3", 3});
    // c4 is not assigned, testing default value
    constants.push_back({nullptr, "c5", 5});
    constants.push_back({nullptr, "c6", 6});
    // c7 is not assigned, testing default value
    constants.push_back({nullptr, "c8", 8});
    constants.push_back({nullptr, "c9", 9});
    // c10 is not assigned, testing default value

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main", &constants);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), buffer, 0, kCount);
}

// Test one shader shared by two pipelines with different constants overridden
TEST_P(ShaderTests, OverridableConstantsSharedShader) {
    std::vector<uint32_t> expected1{1};
    wgpu::Buffer buffer1 = CreateBuffer(expected1.size());
    std::vector<uint32_t> expected2{2};
    wgpu::Buffer buffer2 = CreateBuffer(expected2.size());

    std::string shader = R"(
override a: u32;

struct Buf {
    data : array<u32, 1>
}

@group(0) @binding(0) var<storage, read_write> buf : Buf;

@compute @workgroup_size(1) fn main() {
    buf.data[0] = a;
})";

    std::vector<wgpu::ConstantEntry> constants1;
    constants1.push_back({nullptr, "a", 1});
    std::vector<wgpu::ConstantEntry> constants2;
    constants2.push_back({nullptr, "a", 2});

    wgpu::ComputePipeline pipeline1 = CreateComputePipeline(shader, "main", &constants1);
    wgpu::ComputePipeline pipeline2 = CreateComputePipeline(shader, "main", &constants2);

    wgpu::BindGroup bindGroup1 =
        utils::MakeBindGroup(device, pipeline1.GetBindGroupLayout(0), {{0, buffer1}});
    wgpu::BindGroup bindGroup2 =
        utils::MakeBindGroup(device, pipeline2.GetBindGroupLayout(0), {{0, buffer2}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline1);
        pass.SetBindGroup(0, bindGroup1);
        pass.DispatchWorkgroups(1);
        pass.SetPipeline(pipeline2);
        pass.SetBindGroup(0, bindGroup2);
        pass.DispatchWorkgroups(1);
        pass.End();

        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_RANGE_EQ(expected1.data(), buffer1, 0, expected1.size());
    EXPECT_BUFFER_U32_RANGE_EQ(expected2.data(), buffer2, 0, expected2.size());
}

// Test overridable constants work with workgroup size
TEST_P(ShaderTests, OverridableConstantsWorkgroupSize) {
    std::string shader = R"(
override x: u32;

struct Buf {
    data : array<u32, 1>
}

@group(0) @binding(0) var<storage, read_write> buf : Buf;

@compute @workgroup_size(x) fn main(
    @builtin(local_invocation_id) local_invocation_id : vec3u
) {
    if (local_invocation_id.x >= x - 1) {
        buf.data[0] = local_invocation_id.x + 1;
    }
})";

    const uint32_t workgroup_size_x_1 = 16u;
    const uint32_t workgroup_size_x_2 = 64u;

    std::vector<uint32_t> expected1{workgroup_size_x_1};
    wgpu::Buffer buffer1 = CreateBuffer(expected1.size());
    std::vector<uint32_t> expected2{workgroup_size_x_2};
    wgpu::Buffer buffer2 = CreateBuffer(expected2.size());

    std::vector<wgpu::ConstantEntry> constants1;
    constants1.push_back({nullptr, "x", static_cast<double>(workgroup_size_x_1)});
    std::vector<wgpu::ConstantEntry> constants2;
    constants2.push_back({nullptr, "x", static_cast<double>(workgroup_size_x_2)});

    wgpu::ComputePipeline pipeline1 = CreateComputePipeline(shader, "main", &constants1);
    wgpu::ComputePipeline pipeline2 = CreateComputePipeline(shader, "main", &constants2);

    wgpu::BindGroup bindGroup1 =
        utils::MakeBindGroup(device, pipeline1.GetBindGroupLayout(0), {{0, buffer1}});
    wgpu::BindGroup bindGroup2 =
        utils::MakeBindGroup(device, pipeline2.GetBindGroupLayout(0), {{0, buffer2}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline1);
        pass.SetBindGroup(0, bindGroup1);
        pass.DispatchWorkgroups(1);
        pass.SetPipeline(pipeline2);
        pass.SetBindGroup(0, bindGroup2);
        pass.DispatchWorkgroups(1);
        pass.End();

        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_RANGE_EQ(expected1.data(), buffer1, 0, expected1.size());
    EXPECT_BUFFER_U32_RANGE_EQ(expected2.data(), buffer2, 0, expected2.size());
}

// Test overridable constants with numeric identifiers
TEST_P(ShaderTests, OverridableConstantsNumericIdentifiers) {
    uint32_t const kCount = 4;
    std::vector<uint32_t> expected{1u, 2u, 3u, 0u};
    wgpu::Buffer buffer = CreateBuffer(kCount);

    std::string shader = R"(
@id(1001) override c1: u32;            // some big numeric id
@id(1) override c2: u32 = 0u;          // id == 1 might collide with some generated constant id
@id(1003) override c3: u32 = 3u;       // default
@id(1004) override c4: u32;            // default unspecified

struct Buf {
    data : array<u32, 4>
}

@group(0) @binding(0) var<storage, read_write> buf : Buf;

@compute @workgroup_size(1) fn main() {
    buf.data[0] = c1;
    buf.data[1] = c2;
    buf.data[2] = c3;
    buf.data[3] = c4;
})";

    std::vector<wgpu::ConstantEntry> constants;
    constants.push_back({nullptr, "1001", 1});
    constants.push_back({nullptr, "1", 2});
    // c3 is not assigned, testing default value
    constants.push_back({nullptr, "1004", 0});

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main", &constants);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), buffer, 0, kCount);
}

// Test overridable constants precision
// D3D12 HLSL shader uses defines so we want float number to have enough precision
TEST_P(ShaderTests, OverridableConstantsPrecision) {
    uint32_t const kCount = 2;
    float const kValue1 = 3.14159;
    float const kValue2 = 3.141592653589793238;
    std::vector<float> expected{kValue1, kValue2};
    wgpu::Buffer buffer = CreateBuffer(kCount);

    std::string shader = R"(
@id(1001) override c1: f32;
@id(1002) override c2: f32;

struct Buf {
    data : array<f32, 2>
}

@group(0) @binding(0) var<storage, read_write> buf : Buf;

@compute @workgroup_size(1) fn main() {
    buf.data[0] = c1;
    buf.data[1] = c2;
})";

    std::vector<wgpu::ConstantEntry> constants;
    constants.push_back({nullptr, "1001", kValue1});
    constants.push_back({nullptr, "1002", kValue2});
    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main", &constants);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);

    EXPECT_BUFFER_FLOAT_RANGE_EQ(expected.data(), buffer, 0, kCount);
}

// Test overridable constants for different entry points
TEST_P(ShaderTests, OverridableConstantsMultipleEntryPoints) {
    uint32_t const kCount = 1;
    std::vector<uint32_t> expected1{1u};
    std::vector<uint32_t> expected2{2u};
    std::vector<uint32_t> expected3{3u};

    wgpu::Buffer buffer1 = CreateBuffer(kCount);
    wgpu::Buffer buffer2 = CreateBuffer(kCount);
    wgpu::Buffer buffer3 = CreateBuffer(kCount);

    std::string shader = R"(
@id(1001) override c1: u32;
@id(1002) override c2: u32;
@id(1003) override c3: u32;

struct Buf {
    data : array<u32, 1>
}

@group(0) @binding(0) var<storage, read_write> buf : Buf;

@compute @workgroup_size(1) fn main1() {
    buf.data[0] = c1;
}

@compute @workgroup_size(1) fn main2() {
    buf.data[0] = c2;
}

@compute @workgroup_size(c3) fn main3() {
    buf.data[0] = 3u;
}
)";

    std::vector<wgpu::ConstantEntry> constants1;
    constants1.push_back({nullptr, "1001", 1});
    std::vector<wgpu::ConstantEntry> constants2;
    constants2.push_back({nullptr, "1002", 2});
    std::vector<wgpu::ConstantEntry> constants3;
    constants3.push_back({nullptr, "1003", 1});

    wgpu::ShaderModule shaderModule = utils::CreateShaderModule(device, shader.c_str());

    wgpu::ComputePipelineDescriptor csDesc1;
    csDesc1.compute.module = shaderModule;
    csDesc1.compute.entryPoint = "main1";
    csDesc1.compute.constants = constants1.data();
    csDesc1.compute.constantCount = constants1.size();
    wgpu::ComputePipeline pipeline1 = device.CreateComputePipeline(&csDesc1);

    wgpu::ComputePipelineDescriptor csDesc2;
    csDesc2.compute.module = shaderModule;
    csDesc2.compute.entryPoint = "main2";
    csDesc2.compute.constants = constants2.data();
    csDesc2.compute.constantCount = constants2.size();
    wgpu::ComputePipeline pipeline2 = device.CreateComputePipeline(&csDesc2);

    wgpu::ComputePipelineDescriptor csDesc3;
    csDesc3.compute.module = shaderModule;
    csDesc3.compute.entryPoint = "main3";
    csDesc3.compute.constants = constants3.data();
    csDesc3.compute.constantCount = constants3.size();
    wgpu::ComputePipeline pipeline3 = device.CreateComputePipeline(&csDesc3);

    wgpu::BindGroup bindGroup1 =
        utils::MakeBindGroup(device, pipeline1.GetBindGroupLayout(0), {{0, buffer1}});
    wgpu::BindGroup bindGroup2 =
        utils::MakeBindGroup(device, pipeline2.GetBindGroupLayout(0), {{0, buffer2}});
    wgpu::BindGroup bindGroup3 =
        utils::MakeBindGroup(device, pipeline3.GetBindGroupLayout(0), {{0, buffer3}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline1);
        pass.SetBindGroup(0, bindGroup1);
        pass.DispatchWorkgroups(1);

        pass.SetPipeline(pipeline2);
        pass.SetBindGroup(0, bindGroup2);
        pass.DispatchWorkgroups(1);

        pass.SetPipeline(pipeline3);
        pass.SetBindGroup(0, bindGroup3);
        pass.DispatchWorkgroups(1);

        pass.End();

        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_RANGE_EQ(expected1.data(), buffer1, 0, kCount);
    EXPECT_BUFFER_U32_RANGE_EQ(expected2.data(), buffer2, 0, kCount);
    EXPECT_BUFFER_U32_RANGE_EQ(expected3.data(), buffer3, 0, kCount);
}

// Test overridable constants with render pipeline
// Draw a triangle covering the render target, with vertex position and color values from
// overridable constants
TEST_P(ShaderTests, OverridableConstantsRenderPipeline) {
    // TODO(crbug.com/523211963): Produces incorrect result on Pixel 10.
    DAWN_SUPPRESS_TEST_IF(IsAndroid() && IsImgTec() && IsVulkan());

    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, R"(
@id(1111) override xright: f32;
@id(2222) override ytop: f32;
@vertex
fn main(@builtin(vertex_index) VertexIndex : u32)
     -> @builtin(position) vec4f {
  var pos = array(
      vec2f(-1.0, ytop),
      vec2f(-1.0, -ytop),
      vec2f(xright, 0.0));

  return vec4f(pos[VertexIndex], 0.0, 1.0);
})");

    wgpu::ShaderModule fsModule = utils::CreateShaderModule(device, R"(
@id(1000) override intensity: f32 = 0.0;
@fragment fn main()
    -> @location(0) vec4f {
    return vec4f(intensity, intensity, intensity, 1.0);
})");

    utils::BasicRenderPass renderPass = utils::CreateBasicRenderPass(device, 1, 1);

    utils::ComboRenderPipelineDescriptor descriptor;
    descriptor.vertex.module = vsModule;
    descriptor.cFragment.module = fsModule;
    descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    descriptor.cTargets[0].format = renderPass.colorFormat;

    std::vector<wgpu::ConstantEntry> vertexConstants;
    vertexConstants.push_back({nullptr, "1111", 3.0});  // x right
    vertexConstants.push_back({nullptr, "2222", 3.0});  // y top
    descriptor.vertex.constants = vertexConstants.data();
    descriptor.vertex.constantCount = vertexConstants.size();
    std::vector<wgpu::ConstantEntry> fragmentConstants;
    fragmentConstants.push_back({nullptr, "1000", 1.0});  // color intensity
    descriptor.cFragment.constants = fragmentConstants.data();
    descriptor.cFragment.constantCount = fragmentConstants.size();

    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&descriptor);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass.renderPassInfo);
    pass.SetPipeline(pipeline);
    pass.Draw(3);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_PIXEL_RGBA8_EQ(utils::RGBA8(255, 255, 255, 255), renderPass.color, 0, 0);
}

// This is a regression test for crbug.com/dawn:1363 where the BindingRemapper transform was run
// before the SingleEntryPoint transform, causing one of the other entry points to have conflicting
// bindings.
TEST_P(ShaderTests, ConflictingBindingsDueToTransformOrder) {
    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
        @group(0) @binding(0) var<uniform> b0 : u32;
        @group(0) @binding(1) var<uniform> b1 : u32;

        @vertex fn vertex() -> @builtin(position) vec4f {
            _ = b0;
            return vec4f(0.0);
        }

        @fragment fn fragment() -> @location(0) vec4f {
            _ = b0;
            _ = b1;
            return vec4f(0.0);
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;

    device.CreateRenderPipeline(&desc);
}

// Check that chromium_disable_uniformity_analysis can be used. It is normally disallowed as unsafe
// but DawnTests allow all unsafe APIs by default.
TEST_P(ShaderTests, CheckUsageOf_chromium_disable_uniformity_analysis) {
    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
        enable chromium_disable_uniformity_analysis;

        @compute @workgroup_size(8) fn uniformity_error(
            @builtin(local_invocation_id) local_invocation_id : vec3u
        ) {
            if (local_invocation_id.x == 0u) {
                workgroupBarrier();
            }
        }
    )");
    ASSERT_DEVICE_ERROR(utils::CreateShaderModule(device, R"(
        @compute @workgroup_size(8) fn uniformity_error(
            @builtin(local_invocation_id) local_invocation_id : vec3u
        ) {
            if (local_invocation_id.x == 0u) {
                workgroupBarrier();
            }
        }
    )"));
}

// Test that it is not possible to override the builtins in a way that breaks the robustness
// transform.
TEST_P(ShaderTests, ShaderOverridingRobustnessBuiltins) {
    // Make the test compute pipeline.
    wgpu::ComputePipelineDescriptor cDesc;
    cDesc.compute.module = utils::CreateShaderModule(device, R"(
        // A fake min() function that always returns 0.
        fn min(a : u32, b : u32) -> u32 {
            return 0;
        }

        @group(0) @binding(0) var<storage, read_write> result : u32;
        @compute @workgroup_size(1) fn little_bobby_tables() {
            // Prevent the SingleEntryPoint transform from removing our min().
            let forceUseOfMin = min(0, 1);

            let values = array(1u, 2u);
            let index = 1u;
            // Robustness adds transforms values[index] into values[min(index, 1u)].
            //  - If our min() is called, the this will be values[0] which is 1.
            //  - If the correct min() is called, the this will be values[1] which is 2.
            result = values[index];
        }
    )");
    wgpu::ComputePipeline pipeline = device.CreateComputePipeline(&cDesc);

    // Test 4-byte buffer that will receive the result.
    wgpu::BufferDescriptor bufDesc;
    bufDesc.size = 4;
    bufDesc.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc;
    wgpu::Buffer buf = device.CreateBuffer(&bufDesc);

    wgpu::BindGroup bg = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buf}});

    // Run the compute pipeline.
    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bg);
    pass.DispatchWorkgroups(1);
    pass.End();

    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    // See the comment in the shader for why we expect a 2 here.
    EXPECT_BUFFER_U32_EQ(2, buf, 0);
}

// Test for an MSL miscompile that produces incorrect results for a certain pattern of unsigned
// integer arithmetic instructions whose intermediate results overflow.
// See https://crbug.com/517225032
TEST_P(ShaderTests, MetalMulShiftModOverflowBug) {
    wgpu::ComputePipelineDescriptor cDesc;
    cDesc.compute.module = utils::CreateShaderModule(device, R"(
        @group(0) @binding(0)
        var<storage, read_write> value: u32;

        @compute @workgroup_size(1u)
        fn main() {
            let input = value;
            value = ((input * input) >> 16u) % 3u;
        }
    )");
    wgpu::ComputePipeline pipeline = device.CreateComputePipeline(&cDesc);

    wgpu::BufferDescriptor bufDesc;
    bufDesc.size = 4;
    bufDesc.usage =
        wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst;
    wgpu::Buffer buf = device.CreateBuffer(&bufDesc);

    // Write 0x10004 to the buffer.
    uint32_t inputVal = 0x10004;
    queue.WriteBuffer(buf, 0, &inputVal, sizeof(inputVal));

    wgpu::BindGroup bg = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buf}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bg);
    pass.DispatchWorkgroups(1);
    pass.End();

    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    // We expect output to be 2:
    //   0x10004 * 0x10004 = 0x100080010 = 0x80010 (mod 2^32)
    //   0x80010 >> 16 = 0x8
    //   0x8 % 3 = 2
    EXPECT_BUFFER_U32_EQ(2, buf, 0);
}

// Test for an MSL miscompile that produces incorrect results for a certain pattern of unsigned
// integer arithmetic instructions whose intermediate results overflow.
// See https://crbug.com/517225032
TEST_P(ShaderTests, MetalMulShiftModOverflowBug_Vector) {
    wgpu::ComputePipelineDescriptor cDesc;
    cDesc.compute.module = utils::CreateShaderModule(device, R"(
        @group(0) @binding(0)
        var<storage, read_write> value: vec4u;

        @compute @workgroup_size(1u)
        fn main() {
            let input = value;
            value = ((input * input) >> vec4u(16u)) % 3u;
        }
    )");
    wgpu::ComputePipeline pipeline = device.CreateComputePipeline(&cDesc);

    wgpu::BufferDescriptor bufDesc;
    bufDesc.size = 4 * sizeof(uint32_t);
    bufDesc.usage =
        wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst;
    wgpu::Buffer buf = device.CreateBuffer(&bufDesc);

    // Write 0x10004 to the buffer.
    uint32_t inputValues[] = {0x10004, 0x10004, 0x10004, 0x10004};
    queue.WriteBuffer(buf, 0, inputValues, 4 * sizeof(uint32_t));

    wgpu::BindGroup bg = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buf}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bg);
    pass.DispatchWorkgroups(1);
    pass.End();

    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    // We expect output to be 2:
    //   0x10004 * 0x10004 = 0x100080010 = 0x80010 (mod 2^32)
    //   0x80010 >> 16 = 0x8
    //   0x8 % 3 = 2
    EXPECT_BUFFER_U32_EQ(2, buf, 0);
    EXPECT_BUFFER_U32_EQ(2, buf, 4);
    EXPECT_BUFFER_U32_EQ(2, buf, 8);
    EXPECT_BUFFER_U32_EQ(2, buf, 12);
}

// Regression test for the compiler crash reported in https://crbug.com/520781436
TEST_P(ShaderTests, GenerateInstructionsBP_Crash) {
    // The crash is fixed from Android 17 onwards.
    DAWN_SUPPRESS_TEST_IF(IsImgTec() && IsVulkan() && IsAndroidOlderThan(17));

    wgpu::ComputePipelineDescriptor cDesc;
    cDesc.compute.module = utils::CreateShaderModule(device, R"(
@group(0) @binding(0)
var<storage, read_write> data: i32;

var<private> loop_stop: array<u32, 3>;

fn foo() -> i32 {
    switch (clamp(vec3i(), sign(vec3i(3i & data)), vec3i(3i, 0i, 0i)).x) {
        case 4i: {}
        case 5000i: {}
        default: {
            return data;
        }
    }
    loop {
        if (loop_stop[0u] >= 1u) { break; }
        loop_stop[0u]++;
    }
    loop {
        if (loop_stop[1u] >= 1u) { break; }
        loop_stop[1u]++;
    }
    loop {
        if (loop_stop[2u] >= 1u) { break; }
        loop_stop[2u]++;
    }
    return 0i;
}

@compute @workgroup_size(1u)
fn main() {
    data = abs(vec2(foo(), 1i)).y;
}
    )");
    wgpu::ComputePipeline pipeline = device.CreateComputePipeline(&cDesc);

    wgpu::BufferDescriptor bufDesc;
    bufDesc.size = 4;
    bufDesc.usage =
        wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst;
    wgpu::Buffer buf = device.CreateBuffer(&bufDesc);

    // Write 2i to the buffer.
    uint32_t inputVal = 2;
    queue.WriteBuffer(buf, 0, &inputVal, sizeof(inputVal));

    wgpu::BindGroup bg = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buf}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bg);
    pass.DispatchWorkgroups(1);
    pass.End();

    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_EQ(1, buf, 0);
}

// Test that when fragment input is a subset of the vertex output, the render pipeline should be
// valid.
TEST_P(ShaderTests, FragmentInputIsSubsetOfVertexOutput) {
    // TODO(crbug.com/523211963): Produces incorrect result on Pixel 10.
    DAWN_SUPPRESS_TEST_IF(IsAndroid() && IsImgTec() && IsVulkan());

    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, R"(
struct ShaderIO {
    @location(1) var1: f32,
    @location(3) @interpolate(flat, either) var3: u32,
    @location(5) @interpolate(flat, either) var5: i32,
    @location(7) var7: f32,
    @location(9) @interpolate(flat, either) var9: u32,
    @builtin(position) pos: vec4f,
}

@vertex fn main(@builtin(vertex_index) VertexIndex : u32)
     -> ShaderIO {
  var pos = array(
      vec2f(-1.0, 3.0),
      vec2f(-1.0, -3.0),
      vec2f(3.0, 0.0));

  var shaderIO: ShaderIO;
  shaderIO.var1 = 0.0;
  shaderIO.var3 = 1u;
  shaderIO.var5 = -9;
  shaderIO.var7 = 1.0;
  shaderIO.var9 = 0u;
  shaderIO.pos = vec4f(pos[VertexIndex], 0.0, 1.0);

  return shaderIO;
})");

    wgpu::ShaderModule fsModule = utils::CreateShaderModule(device, R"(
struct ShaderIO {
    @location(3) @interpolate(flat, either) var3: u32,
    @location(7) var7: f32,
}

@fragment fn main(io: ShaderIO)
    -> @location(0) vec4f {
    return vec4f(f32(io.var3), io.var7, 1.0, 1.0);
})");

    utils::BasicRenderPass renderPass = utils::CreateBasicRenderPass(device, 1, 1);

    utils::ComboRenderPipelineDescriptor descriptor;
    descriptor.vertex.module = vsModule;
    descriptor.cFragment.module = fsModule;
    descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    descriptor.cTargets[0].format = renderPass.colorFormat;

    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&descriptor);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass.renderPassInfo);
    pass.SetPipeline(pipeline);
    pass.Draw(3);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_PIXEL_RGBA8_EQ(utils::RGBA8(255, 255, 255, 255), renderPass.color, 0, 0);
}

// Test that when fragment input is a subset of the vertex output and the order of them is
// different, the render pipeline should be valid.
TEST_P(ShaderTests, FragmentInputIsSubsetOfVertexOutputWithDifferentOrder) {
    // TODO(crbug.com/523211963): Produces incorrect result on Pixel 10.
    DAWN_SUPPRESS_TEST_IF(IsAndroid() && IsImgTec() && IsVulkan());

    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, R"(
struct ShaderIO {
    @location(5) @align(16) var5: f32,
    @location(1) var1: f32,
    @location(2) var2: f32,
    @location(3) @align(8) var3: f32,
    @location(4) var4: vec4f,
    @builtin(position) pos: vec4f,
}

@vertex fn main(@builtin(vertex_index) VertexIndex : u32)
     -> ShaderIO {
  var pos = array(
      vec2f(-1.0, 3.0),
      vec2f(-1.0, -3.0),
      vec2f(3.0, 0.0));

  var shaderIO: ShaderIO;
  shaderIO.var1 = 0.0;
  shaderIO.var2 = 0.0;
  shaderIO.var3 = 1.0;
  shaderIO.var4 = vec4f(0.4, 0.4, 0.4, 0.4);
  shaderIO.var5 = 1.0;
  shaderIO.pos = vec4f(pos[VertexIndex], 0.0, 1.0);

  return shaderIO;
})");

    wgpu::ShaderModule fsModule = utils::CreateShaderModule(device, R"(
struct ShaderIO {
    @location(4) var4: vec4f,
    @location(1) var1: f32,
    @location(5) @align(16) var5: f32,
}

@fragment fn main(io: ShaderIO)
    -> @location(0) vec4f {
    return vec4f(io.var1, io.var5, io.var4.x, 1.0);
})");

    utils::BasicRenderPass renderPass = utils::CreateBasicRenderPass(device, 1, 1);

    utils::ComboRenderPipelineDescriptor descriptor;
    descriptor.vertex.module = vsModule;
    descriptor.cFragment.module = fsModule;
    descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    descriptor.cTargets[0].format = renderPass.colorFormat;

    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&descriptor);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass.renderPassInfo);
    pass.SetPipeline(pipeline);
    pass.Draw(3);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_PIXEL_RGBA8_EQ(utils::RGBA8(0, 255, 102, 255), renderPass.color, 0, 0);
}

// Test that when fragment input is a subset of the vertex output and that when the builtin
// interstage variables may mess up with the order, the render pipeline should be valid.
TEST_P(ShaderTests, FragmentInputIsSubsetOfVertexOutputBuiltinOrder) {
    // TODO(crbug.com/523211963): Produces incorrect result on Pixel 10.
    DAWN_SUPPRESS_TEST_IF(IsAndroid() && IsImgTec() && IsVulkan());

    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, R"(
struct ShaderIO {
    @location(1) var1: f32,
    @builtin(position) pos: vec4f,
    @location(8) var8: vec3f,
    @location(7) var7: f32,
}

@vertex fn main(@builtin(vertex_index) VertexIndex : u32)
     -> ShaderIO {
  var pos = array(
      vec2f(-1.0, 3.0),
      vec2f(-1.0, -3.0),
      vec2f(3.0, 0.0));

  var shaderIO: ShaderIO;
  shaderIO.var1 = 0.0;
  shaderIO.var7 = 1.0;
  shaderIO.var8 = vec3f(1.0, 0.4, 0.0);
  shaderIO.pos = vec4f(pos[VertexIndex], 0.0, 1.0);

  return shaderIO;
})");

    wgpu::ShaderModule fsModule = utils::CreateShaderModule(device, R"(
struct ShaderIO {
    @builtin(position) pos: vec4f,
    @location(7) var7: f32,
}

@fragment fn main(io: ShaderIO)
    -> @location(0) vec4f {
    return vec4f(0.0, io.var7, 0.4, 1.0);
})");

    utils::BasicRenderPass renderPass = utils::CreateBasicRenderPass(device, 1, 1);

    utils::ComboRenderPipelineDescriptor descriptor;
    descriptor.vertex.module = vsModule;
    descriptor.cFragment.module = fsModule;
    descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    descriptor.cTargets[0].format = renderPass.colorFormat;

    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&descriptor);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass.renderPassInfo);
    pass.SetPipeline(pipeline);
    pass.Draw(3);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_PIXEL_RGBA8_EQ(utils::RGBA8(0, 255, 102, 255), renderPass.color, 0, 0);
}

// Test that the derivative_uniformity diagnostic filter is handled correctly through the full
// shader compilation flow.
TEST_P(ShaderTests, DerivativeUniformityDiagnosticFilter) {
    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, R"(
struct VertexOut {
  @builtin(position) pos : vec4f,
  @location(0) value : f32,
}

@vertex
fn main(@builtin(vertex_index) VertexIndex : u32) -> VertexOut {
  const pos = array(
      vec2( 1.0, -1.0),
      vec2(-1.0, -1.0),
      vec2( 0.0,  1.0),
  );
  return VertexOut(vec4(pos[VertexIndex], 0.0, 1.0), 0.5);
})");

    wgpu::ShaderModule fsModule = utils::CreateShaderModule(device, R"(
diagnostic(off, derivative_uniformity);

@fragment
fn main(@location(0) value : f32) -> @location(0) vec4f {
  if (value > 0) {
    let intensity = 1.0 - dpdx(1.0);
    return vec4(intensity, intensity, intensity, 1.0);
  }
  return vec4(1.0);
})");

    utils::BasicRenderPass renderPass = utils::CreateBasicRenderPass(device, 1, 1);

    utils::ComboRenderPipelineDescriptor descriptor;
    descriptor.vertex.module = vsModule;
    descriptor.cFragment.module = fsModule;
    descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    descriptor.cTargets[0].format = renderPass.colorFormat;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&descriptor);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass.renderPassInfo);
    pass.SetPipeline(pipeline);
    pass.Draw(3);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_PIXEL_RGBA8_EQ(utils::RGBA8(255, 255, 255, 255), renderPass.color, 0, 0);
}

// Test that identifiers containing double underscores are renamed in the GLSL backend.
TEST_P(ShaderTests, DoubleUnderscore) {
    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, R"(
@vertex
fn main(@builtin(vertex_index) VertexIndex : u32) -> @builtin(position) vec4f {
  const pos = array(
      vec2( 1.0, -1.0),
      vec2(-1.0, -1.0),
      vec2( 0.0,  1.0),
  );
  return vec4(pos[VertexIndex], 0.0, 1.0);
})");

    wgpu::ShaderModule fsModule = utils::CreateShaderModule(device, R"(
diagnostic(off, derivative_uniformity);

@fragment
fn main() -> @location(0) vec4f {
  let re__sult = vec4f(1.0);
  return re__sult;
})");

    utils::BasicRenderPass renderPass = utils::CreateBasicRenderPass(device, 1, 1);

    utils::ComboRenderPipelineDescriptor descriptor;
    descriptor.vertex.module = vsModule;
    descriptor.cFragment.module = fsModule;
    descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    descriptor.cTargets[0].format = renderPass.colorFormat;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&descriptor);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass.renderPassInfo);
    pass.SetPipeline(pipeline);
    pass.Draw(3);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_PIXEL_RGBA8_EQ(utils::RGBA8(255, 255, 255, 255), renderPass.color, 0, 0);
}

// Test that matrices can be passed by value, which can cause issues on Qualcomm devices.
// See crbug.com/tint/2045#c5
TEST_P(ShaderTests, PassMatrixByValue) {
    std::vector<float> inputs{0.1, 0.2, 0.3, 0.0, 0.4, 0.5, 0.6, 0.0, 0.7, 0.8, 0.9, 0.0};
    std::vector<float> expected{1.1, 1.2, 1.3, 0.0, 1.4, 1.5, 1.6, 0.0, 1.7, 1.8, 1.9, 0.0};
    uint64_t bufferSize = static_cast<uint64_t>(inputs.size() * sizeof(float));
    wgpu::Buffer buffer = utils::CreateBufferFromData(
        device, inputs.data(), bufferSize, wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc);

    std::string shader = R"(
@group(0) @binding(0)
var<storage, read_write> buffer : mat3x3f;

fn foo(rhs : mat3x3f) {
  buffer = buffer + rhs;
}

@compute @workgroup_size(1)
fn main() {
  let rhs = mat3x3f(1, 1, 1, 1, 1, 1, 1, 1, 1);
  foo(rhs);
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);

    EXPECT_BUFFER_FLOAT_RANGE_EQ(expected.data(), buffer, 0, expected.size());
}

// Test that matrices in structs can be passed by value, which can cause issues on Qualcomm devices.
// See crbug.com/tint/2045#c5
TEST_P(ShaderTests, PassMatrixInStructByValue) {
    std::vector<float> inputs{0.1, 0.2, 0.3, 0.0, 0.4, 0.5, 0.6, 0.0, 0.7, 0.8, 0.9, 0.0};
    std::vector<float> expected{1.1, 1.2, 1.3, 0.0, 1.4, 1.5, 1.6, 0.0, 1.7, 1.8, 1.9, 0.0};
    uint64_t bufferSize = static_cast<uint64_t>(inputs.size() * sizeof(float));
    wgpu::Buffer buffer = utils::CreateBufferFromData(
        device, inputs.data(), bufferSize, wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc);

    std::string shader = R"(
struct S {
    m : mat3x3f,
}

@group(0) @binding(0)
var<storage, read_write> buffer : S;

fn foo(rhs : S) {
  buffer = S(buffer.m + rhs.m);
}

@compute @workgroup_size(1)
fn main() {
  let rhs = S(mat3x3(1, 1, 1, 1, 1, 1, 1, 1, 1));
  foo(rhs);
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);

    EXPECT_BUFFER_FLOAT_RANGE_EQ(expected.data(), buffer, 0, expected.size());
}

// Test that robustness works correctly on uniform buffers that contain mat4x3 types, which can
// cause issues on Qualcomm devices. See crbug.com/tint/2074.
TEST_P(ShaderTests, Robustness_Uniform_Mat4x3) {
    // Note: Using non-zero values would make the test more robust, but this involves small changes
    // to the shader which stop the miscompile in the original bug from happening.
    std::vector<float> inputs{0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0,
                              0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    std::vector<uint32_t> constantData{0};
    std::vector<uint32_t> outputs{0xDEADBEEFu};
    uint64_t bufferSize = static_cast<uint64_t>(inputs.size() * sizeof(float));
    wgpu::Buffer buffer =
        utils::CreateBufferFromData(device, inputs.data(), bufferSize, wgpu::BufferUsage::Uniform);
    wgpu::Buffer constants =
        utils::CreateBufferFromData(device, constantData.data(), 4, wgpu::BufferUsage::Uniform);
    wgpu::Buffer output = utils::CreateBufferFromData(
        device, outputs.data(), 4, wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc);

    // Note: This shader was lifted from WebGPU CTS, and triggers a miscompile for the second case.
    // The miscompile disappears when too much of the unrelated code is deleted or changed, so the
    // shader is left in it's original form.
    std::string shader = R"(
    struct Constants {
      zero: u32
    };
    @group(0) @binding(2) var<uniform> constants: Constants;

    struct Result {
      value: u32
    };
    @group(0) @binding(1) var<storage, read_write> result: Result;

    struct TestData {
      data: mat4x3<f32>,
    };
    @group(0) @binding(0) var<uniform> s: TestData;

    fn runTest() -> u32 {
      {
        let index = (0u);
        if (any(s.data[index] != vec3<f32>())) { return 0x1001u; }
      }
      {
        let index = (4u - 1u);
        if (any(s.data[index] != vec3<f32>())) { return 0x1002u; }
      }
      {
        let index = (4u);
        if (any(s.data[index] != vec3<f32>())) { return 0x1003u; }
      }
      {
        let index = (1000000u);
        if (any(s.data[index] != vec3<f32>())) { return 0x1004u; }
      }
      {
        let index = (4294967295u);
        if (any(s.data[index] != vec3<f32>())) { return 0x1005u; }
      }
      {
        let index = (2147483647u);
        if (any(s.data[index] != vec3<f32>())) { return 0x1006u; }
      }
      {
        let index = (0u) + 0u;
        if (any(s.data[index] != vec3<f32>())) { return 0x1007u; }
      }
      {
        let index = (4u - 1u) + 0u;
        if (any(s.data[index] != vec3<f32>())) { return 0x1008u; }
      }
      {
        let index = (4u) + 0u;
        if (any(s.data[index] != vec3<f32>())) { return 0x1009u; }
      }
      {
        let index = (1000000u) + 0u;
        if (any(s.data[index] != vec3<f32>())) { return 0x100au; }
      }
      {
        let index = (4294967295u) + 0u;
        if (any(s.data[index] != vec3<f32>())) { return 0x100bu; }
      }
      {
        let index = (2147483647u) + 0u;
        if (any(s.data[index] != vec3<f32>())) { return 0x100cu; }
      }
      {
        let index = (0u) + u32(constants.zero);
        if (any(s.data[index] != vec3<f32>())) { return 0x100du; }
      }
      {
        let index = (4u - 1u) + u32(constants.zero);
        if (any(s.data[index] != vec3<f32>())) { return 0x100eu; }
      }
      {
        let index = (4u) + u32(constants.zero);
        if (any(s.data[index] != vec3<f32>())) { return 0x100fu; }
      }
      {
        let index = (1000000u) + u32(constants.zero);
        if (any(s.data[index] != vec3<f32>())) { return 0x1010u; }
      }
      {
        let index = (4294967295u) + u32(constants.zero);
        if (any(s.data[index] != vec3<f32>())) { return 0x1011u; }
      }
      {
        let index = (2147483647u) + u32(constants.zero);
        if (any(s.data[index] != vec3<f32>())) { return 0x1012u; }
      }
      {
        let index = (0);
        if (any(s.data[index] != vec3<f32>())) { return 0x1013u; }
      }
      {
        let index = (4 - 1);
        if (any(s.data[index] != vec3<f32>())) { return 0x1014u; }
      }
      {
        let index = (-1);
        if (any(s.data[index] != vec3<f32>())) { return 0x1015u; }
      }
      {
        let index = (4);
        if (any(s.data[index] != vec3<f32>())) { return 0x1016u; }
      }
      {
        let index = (-1000000);
        if (any(s.data[index] != vec3<f32>())) { return 0x1017u; }
      }
      {
        let index = (1000000);
        if (any(s.data[index] != vec3<f32>())) { return 0x1018u; }
      }
      {
        let index = (-2147483648);
        if (any(s.data[index] != vec3<f32>())) { return 0x1019u; }
      }
      {
        let index = (2147483647);
        if (any(s.data[index] != vec3<f32>())) { return 0x101au; }
      }
      {
        let index = (0) + 0;
        if (any(s.data[index] != vec3<f32>())) { return 0x101bu; }
      }
      {
        let index = (4 - 1) + 0;
        if (any(s.data[index] != vec3<f32>())) { return 0x101cu; }
      }
      {
        let index = (-1) + 0;
        if (any(s.data[index] != vec3<f32>())) { return 0x101du; }
      }
      {
        let index = (4) + 0;
        if (any(s.data[index] != vec3<f32>())) { return 0x101eu; }
      }
      {
        let index = (-1000000) + 0;
        if (any(s.data[index] != vec3<f32>())) { return 0x101fu; }
      }
      {
        let index = (1000000) + 0;
        if (any(s.data[index] != vec3<f32>())) { return 0x1020u; }
      }
      {
        let index = (-2147483648) + 0;
        if (any(s.data[index] != vec3<f32>())) { return 0x1021u; }
      }
      {
        let index = (2147483647) + 0;
        if (any(s.data[index] != vec3<f32>())) { return 0x1022u; }
      }
      {
        let index = (0) + i32(constants.zero);
        if (any(s.data[index] != vec3<f32>())) { return 0x1023u; }
      }
      {
        let index = (4 - 1) + i32(constants.zero);
        if (any(s.data[index] != vec3<f32>())) { return 0x1024u; }
      }
      {
        let index = (-1) + i32(constants.zero);
        if (any(s.data[index] != vec3<f32>())) { return 0x1025u; }
      }
      {
        let index = (4) + i32(constants.zero);
        if (any(s.data[index] != vec3<f32>())) { return 0x1026u; }
      }
      {
        let index = (-1000000) + i32(constants.zero);
        if (any(s.data[index] != vec3<f32>())) { return 0x1027u; }
      }
      {
        let index = (1000000) + i32(constants.zero);
        if (any(s.data[index] != vec3<f32>())) { return 0x1028u; }
      }
      {
        let index = (-2147483648) + i32(constants.zero);
        if (any(s.data[index] != vec3<f32>())) { return 0x1029u; }
      }
      {
        let index = (2147483647) + i32(constants.zero);
        if (any(s.data[index] != vec3<f32>())) { return 0x102au; }
      }
      return 0u;
    }

    @compute @workgroup_size(1)
    fn main() {
      result.value = runTest();
    }
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, buffer}, {1, output}, {2, constants}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);

    outputs[0] = 0u;
    EXPECT_BUFFER_U32_RANGE_EQ(outputs.data(), output, 0, outputs.size());
}

// SSBOs declared with the same name in multiple shader stages must contain the same members in
// GLSL. If not renamed properly, names of binding at (2, 2) in the vertex stage and (0, 3) in the
// fragment stage can possibly collide.
TEST_P(ShaderTests, StorageAcrossStages) {
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersInFragmentStage < 4);
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersInVertexStage < 3);

    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
        @group(2) @binding(2) var<storage> u0_2: f32;
        @group(1) @binding(1) var<storage> u0_1: f32;
        @group(0) @binding(0) var<storage> u0_0: f32;

        @group(0) @binding(3) var<storage> u1_3: f32;
        @group(2) @binding(2) var<storage> u1_2: f32;
        @group(1) @binding(1) var<storage> u1_1: f32;
        @group(0) @binding(0) var<storage> u1_0: f32;

        @vertex fn vertex() -> @builtin(position) vec4f {
          _ = u0_0;
          _ = u0_1;
          _ = u0_2;
          return vec4f(0);
        }

        @fragment fn fragment() -> @location(0) vec4f {
          _ = u1_0;
          _ = u1_1;
          _ = u1_2;
          _ = u1_3;
          return vec4f(0);
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;

    device.CreateRenderPipeline(&desc);
}

// SSBOs declared with the same name in multiple shader stages must contain the same members in
// GLSL. If not renamed properly, names of binding at (2, 2) in the vertex stage and (0, 3) in the
// fragment stage can possibly collide.
TEST_P(ShaderTests, StorageAcrossStagesStruct) {
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersInFragmentStage < 2);
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersInVertexStage < 1);

    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
        struct block {
            inner: f32
        }
        @group(2) @binding(2) var<storage> u0_2: block;

        @group(0) @binding(3) var<storage> u1_3: f32;
        @group(2) @binding(2) var<storage> u1_2: f32;

        @vertex fn vertex() -> @builtin(position) vec4f {
          _ = u0_2.inner;
          return vec4f(0);
        }

        @fragment fn fragment() -> @location(0) vec4f {
          _ = u1_2;
          _ = u1_3;
          return vec4f(0);
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;

    device.CreateRenderPipeline(&desc);
}

// SSBOs declared with the same name in multiple shader stages must contain the same members in
// GLSL. If not renamed properly, names of binding at (2, 2) in the vertex stage and (0, 3) in the
// fragment stage can possibly collide.
TEST_P(ShaderTests, StorageAcrossStagesSeparateModules) {
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersInFragmentStage < 4);
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersInVertexStage < 3);

    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, R"(
        @group(2) @binding(2) var<storage> u0_2: f32;
        @group(1) @binding(1) var<storage> u0_1: f32;
        @group(0) @binding(0) var<storage> u0_0: f32;

        @vertex fn vertex() -> @builtin(position) vec4f {
          _ = u0_0;
          _ = u0_1;
          _ = u0_2;
          return vec4f(0);
        }
    )");
    wgpu::ShaderModule fsModule = utils::CreateShaderModule(device, R"(
        @group(0) @binding(3) var<storage> u1_3: f32;
        @group(2) @binding(2) var<storage> u1_2: f32;
        @group(1) @binding(1) var<storage> u1_1: f32;
        @group(0) @binding(0) var<storage> u1_0: f32;

        @fragment fn fragment() -> @location(0) vec4f {
          _ = u1_0;
          _ = u1_1;
          _ = u1_2;
          _ = u1_3;
          return vec4f(0);
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = vsModule;
    desc.cFragment.module = fsModule;

    device.CreateRenderPipeline(&desc);
}

// Deliberately mismatch an SSBO block name at differrent stages.
TEST_P(ShaderTests, StorageAcrossStagesSeparateModuleMismatch) {
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersInFragmentStage < 1);
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersInVertexStage < 2);

    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
        @group(0) @binding(0) var<storage> tint_symbol_ubo_0: f32;
        @group(0) @binding(1) var<storage> tint_symbol_ubo_1: u32;

        @vertex fn vertex() -> @builtin(position) vec4f {
          _ = tint_symbol_ubo_0;
          _ = tint_symbol_ubo_1;
            return vec4f(tint_symbol_ubo_0) + vec4f(f32(tint_symbol_ubo_1));
        }

        @fragment fn fragment() -> @location(0) vec4f {
          _ = tint_symbol_ubo_1;
            return vec4f(f32(tint_symbol_ubo_1));
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;

    device.CreateRenderPipeline(&desc);
}

// Having different block contents at the same binding point used in different stages is allowed.
TEST_P(ShaderTests, StorageAcrossStagesSameBindingPointCollide) {
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersInFragmentStage < 1);
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersInVertexStage < 1);

    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
        struct X { x : vec4f }
        struct Y { y : vec4i }

        @group(0) @binding(0) var<storage> v : X;
        @group(0) @binding(0) var<storage> f : Y;

        @vertex fn vertex() -> @builtin(position) vec4f {
            _ = v;
            return vec4f();
        }

        @fragment fn fragment() -> @location(0) vec4f {
            _ = f;
            return vec4f();
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;

    device.CreateRenderPipeline(&desc);
}

// Having different block contents at the same binding point used in different stages is allowed,
// with or without struct wrapper.
TEST_P(ShaderTests, StorageAcrossStagesSameBindingPointCollideMixedStructDef) {
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersInFragmentStage < 1);
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersInVertexStage < 1);

    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
        struct X { x : vec4f }

        @group(0) @binding(0) var<storage> v : X;
        @group(0) @binding(0) var<storage> f : vec3u;

        @vertex fn vertex() -> @builtin(position) vec4f {
            _ = v;
            return vec4f();
        }

        @fragment fn fragment() -> @location(0) vec4f {
            _ = f;
            return vec4f();
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;

    device.CreateRenderPipeline(&desc);
}

// UBOs declared with the same name in multiple shader stages must contain the same members in GLSL.
// If not renamed properly, names of binding at (2, 2) in the vertex stage and (0, 3) in the
// fragment stage can possibly collide.
TEST_P(ShaderTests, UniformAcrossStages) {
    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
        @group(2) @binding(2) var<uniform> u0_2: f32;

        @group(0) @binding(3) var<uniform> u1_3: f32;
        @group(2) @binding(2) var<uniform> u1_2: f32;

        @vertex fn vertex() -> @builtin(position) vec4f {
          _ = u0_2;
          return vec4f(0);
        }

        @fragment fn fragment() -> @location(0) vec4f {
          _ = u1_2;
          _ = u1_3;
          return vec4f(0);
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;

    device.CreateRenderPipeline(&desc);
}

// UBOs declared with the same name in multiple shader stages must contain the same members in GLSL.
// If not renamed properly, names of binding at (2, 2) in the vertex stage and (0, 3) in the
// fragment stage can possibly collide.
TEST_P(ShaderTests, UniformAcrossStagesStruct) {
    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
        struct block {
            inner: f32
        }
        @group(2) @binding(2) var<uniform> u0_2: block;

        @group(0) @binding(3) var<uniform> u1_3: f32;
        @group(2) @binding(2) var<uniform> u1_2: f32;

        @vertex fn vertex() -> @builtin(position) vec4f {
          _ = u0_2.inner;
          return vec4f(0);
        }

        @fragment fn fragment() -> @location(0) vec4f {
          _ = u1_2;
          _ = u1_3;
          return vec4f(0);
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;

    device.CreateRenderPipeline(&desc);
}

// UBOs declared with the same name in multiple shader stages must contain the same members in GLSL.
// If not renamed properly, names of binding at (2, 2) in the vertex stage and (0, 3) in the
// fragment stage can possibly collide.
TEST_P(ShaderTests, UniformAcrossStagesSeparateModule) {
    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, R"(
        @group(2) @binding(2) var<uniform> u0_2: f32;

        @vertex fn vertex() -> @builtin(position) vec4f {
          _ = u0_2;
          return vec4f(0);
        }
    )");
    wgpu::ShaderModule fsModule = utils::CreateShaderModule(device, R"(
        @group(0) @binding(3) var<uniform> u1_3: f32;
        @group(2) @binding(2) var<uniform> u1_2: f32;

        @fragment fn fragment() -> @location(0) vec4f {
          _ = u1_2;
          _ = u1_3;
          return vec4f(0);
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = vsModule;
    desc.cFragment.module = fsModule;

    device.CreateRenderPipeline(&desc);
}

// Deliberately mismatch a UBO block name at differrent stages.
TEST_P(ShaderTests, UniformAcrossStagesSeparateModuleMismatch) {
    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
        @group(0) @binding(0) var<uniform> tint_symbol_ubo_0: f32;
        @group(0) @binding(1) var<uniform> tint_symbol_ubo_1: u32;

        @vertex fn vertex() -> @builtin(position) vec4f {
          _ = tint_symbol_ubo_0;
          _ = tint_symbol_ubo_1;
          return vec4f(tint_symbol_ubo_0) + vec4f(f32(tint_symbol_ubo_1));
        }

        @fragment fn fragment() -> @location(0) vec4f {
          _ = tint_symbol_ubo_1;
          return vec4f(f32(tint_symbol_ubo_1));
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;

    device.CreateRenderPipeline(&desc);
}

// Test that padding is correctly applied to a UBO used in both vert and
// frag stages. Insert an additional UBO in the frag stage before the reused UBO.
TEST_P(ShaderTests, UniformAcrossStagesSeparateModuleMismatchWithCustomSize) {
    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
        struct A {
          f : f32,
        };
        struct B {
          u : u32,
        }
        @group(0) @binding(0) var<uniform> tint_symbol_ubo_0: A;
        @group(0) @binding(1) var<uniform> tint_symbol_ubo_1: B;

        @vertex fn vertex() -> @builtin(position) vec4f {
          _ = tint_symbol_ubo_0;
          _ = tint_symbol_ubo_1;
          return vec4f(tint_symbol_ubo_0.f) + vec4f(f32(tint_symbol_ubo_1.u));
        }

        @fragment fn fragment() -> @location(0) vec4f {
          _ = tint_symbol_ubo_1;
          return vec4f(f32(tint_symbol_ubo_1.u));
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;

    device.CreateRenderPipeline(&desc);
}

// Test that accessing instance_index in the vert shader and assigning to frag_depth in the frag
// shader works.
TEST_P(ShaderTests, FragDepthAndInstanceIndex) {
    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
        @group(0) @binding(0) var<uniform> a : f32;

        @fragment fn fragment() -> @builtin(frag_depth) f32 {
          return a;
        }

        @vertex fn vertex(@builtin(instance_index) instance : u32) -> @builtin(position) vec4f {
          return vec4f(f32(instance));
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;
    desc.cFragment.targetCount = 0;
    wgpu::DepthStencilState* dsState = desc.EnableDepthStencil();
    dsState->depthWriteEnabled = wgpu::OptionalBool::True;
    dsState->depthCompare = wgpu::CompareFunction::Always;

    device.CreateRenderPipeline(&desc);
}

// Having different block contents at the same binding point used in different stages is allowed.
TEST_P(ShaderTests, UniformAcrossStagesSameBindingPointCollide) {
    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
        struct X { x : vec4f }
        struct Y { y : vec4i }

        @group(0) @binding(0) var<uniform> v : X;
        @group(0) @binding(0) var<uniform> f : Y;

        @vertex fn vertex() -> @builtin(position) vec4f {
            _ = v;
            return vec4f();
        }

        @fragment fn fragment() -> @location(0) vec4f {
            _ = f;
            return vec4f();
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;

    device.CreateRenderPipeline(&desc);
}

// Having different block contents at the same binding point used in different stages is allowed,
// with or without struct wrapper.
TEST_P(ShaderTests, UniformAcrossStagesSameBindingPointCollideMixedStructDef) {
    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
        struct X { x : vec4f }

        @group(0) @binding(0) var<uniform> v : X;
        @group(0) @binding(0) var<uniform> f : vec3u;

        @vertex fn vertex() -> @builtin(position) vec4f {
            _ = v;
            return vec4f();
        }

        @fragment fn fragment() -> @location(0) vec4f {
            _ = f;
            return vec4f();
        }
    )");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;

    device.CreateRenderPipeline(&desc);
}

// Test that the `w` component of fragment builtin position behaves correctly.
TEST_P(ShaderTests, FragmentPositionW) {
    // TODO(crbug.com/dawn/2295): diagnose this failure on Pixel 4 OpenGLES
    DAWN_SUPPRESS_TEST_IF(IsOpenGLES() && IsAndroid() && IsQualcomm());

    wgpu::ShaderModule vsModule = utils::CreateShaderModule(device, R"(
@vertex fn main(@builtin(vertex_index) vertex_index : u32) -> @builtin(position) vec4f {
  let pos = array(
    vec4f(-1.0, -1.0, 0.0, 2.0),
    vec4f(-0.5,  0.0, 0.0, 2.0),
    vec4f( 0.0, -1.0, 0.0, 2.0),

    vec4f( 0.0, -1.0, 0.0, 4.0),
    vec4f( 0.5,  0.0, 0.0, 4.0),
    vec4f( 1.0, -1.0, 0.0, 4.0),

    vec4f(-0.5,  0.0, 0.0, 8.0),
    vec4f( 0.0,  1.0, 0.0, 8.0),
    vec4f( 0.5,  0.0, 0.0, 8.0),
  )[vertex_index];

  return vec4(pos.xy * pos.w, 0.0, pos.w);
})");

    wgpu::ShaderModule fsModule = utils::CreateShaderModule(device, R"(
@fragment fn main(@builtin(position) position : vec4f) -> @location(0) vec4f {
    return vec4f(position.w, 0.0, 1.0, 1.0);
})");

    utils::BasicRenderPass renderPass = utils::CreateBasicRenderPass(device, 64, 64);

    utils::ComboRenderPipelineDescriptor descriptor;
    descriptor.vertex.module = vsModule;
    descriptor.cFragment.module = fsModule;
    descriptor.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
    descriptor.cTargets[0].format = renderPass.colorFormat;

    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&descriptor);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass.renderPassInfo);
    pass.SetPipeline(pipeline);
    pass.Draw(9);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_PIXEL_RGBA8_BETWEEN(utils::RGBA8(126, 0, 255, 255), utils::RGBA8(129, 0, 255, 255),
                               renderPass.color, 16, 48);
    EXPECT_PIXEL_RGBA8_BETWEEN(utils::RGBA8(62, 0, 255, 255), utils::RGBA8(65, 0, 255, 255),
                               renderPass.color, 48, 48);
    EXPECT_PIXEL_RGBA8_BETWEEN(utils::RGBA8(30, 0, 255, 255), utils::RGBA8(33, 0, 255, 255),
                               renderPass.color, 32, 16);
}

// Regression test for crbug.com/dawn/2340. GLSL requires the main enty point to be named "main".
// We need to make sure when the entry point is "main" or other GLSL reserved keyword,
// the renaming is always properly handled for the GL backend no matter what
// "disable_symbol_renaming" is.
TEST_P(ShaderTests, EntryPointShaderKeywordsComputePipeline) {
    {
        // Entry point is "main".
        std::string shader = R"(
@compute @workgroup_size(1) fn main() {
    _ = 1;
})";

        wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");
    }
    {
        // Entry point is a GLSL reserved keyword other than "main".
        std::string shader = R"(
@compute @workgroup_size(1) fn mat2() {
    _ = 1;
})";

        wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "mat2");
    }
    {
        // Entry point is not a GLSL reserved keyword.
        std::string shader = R"(
@compute @workgroup_size(1) fn foo1234() {
    _ = 1;
})";

        wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "foo1234");
    }
}

// Regression test for crbug.com/dawn/2340. GLSL requires the main enty point to be named "main".
// We need to make sure when the entry point is "main" or other GLSL reserved keyword,
// the renaming is always properly handled for the GL backend no matter what
// "disable_symbol_renaming" is.
TEST_P(ShaderTests, EntryPointShaderKeywordsRenderPipeline) {
    std::string shader = R"(
// Entry point is "main".
@vertex
fn main() -> @builtin(position) vec4f {
    return vec4f(0.0, 0.0, 0.0, 1.0);
}
// Entry point is a GLSL reserved keyword other than "main".
@fragment
fn mat2() -> @location(0) vec4f {
    return vec4f(0.0, 0.0, 0.0, 1.0);
}
// Entry point is not a GLSL reserved keyword.
@fragment
fn foo1234() -> @location(0) vec4f {
    return vec4f(1.0, 1.0, 1.0, 1.0);
}
)";
    wgpu::ShaderModule shaderModule = utils::CreateShaderModule(device, shader.c_str());
    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = shaderModule;
    rpDesc.cFragment.module = shaderModule;
    {
        rpDesc.cFragment.entryPoint = "mat2";
        wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
    }
    {
        rpDesc.cFragment.entryPoint = "foo1234";
        wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
    }
}

TEST_P(ShaderTests, PrivateVarInitWithStruct) {
    wgpu::ComputePipeline pipeline = CreateComputePipeline(R"(
@binding(0) @group(0) var<storage, read_write> output : i32;

struct S {
  i : i32,
}

var<private> P = S(42);

@compute @workgroup_size(1)
fn main() {
  output = P.i;
}
)");

    wgpu::Buffer output = CreateBuffer(1);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, output}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_EQ(42, output, 0);
}

TEST_P(ShaderTests, UnrestrictedPointerParameters) {
    // TODO(crbug.com/dawn/2350): Investigate, fix.
    DAWN_TEST_UNSUPPORTED_IF(IsD3D11());

    wgpu::ComputePipeline pipeline = CreateComputePipeline(R"(
@binding(0) @group(0) var<uniform> input : array<vec4i, 4>;
@binding(1) @group(0) var<storage, read_write> output : array<vec4i, 4>;

fn sum(f : ptr<function, i32>,
       w : ptr<workgroup, atomic<i32>>,
       p : ptr<private, i32>,
       u : ptr<uniform, vec4i>) -> vec4i {

  return vec4(*f + atomicLoad(w) + *p) + *u;
}

struct S {
  i : i32,
}

var<private> P0 = S(0);
var<private> P1 = S(10);
var<private> P2 = 20;
var<private> P3 = 30;

struct T {
  i : atomic<i32>,
}

var<workgroup> W0 : T;
var<workgroup> W1 : atomic<i32>;
var<workgroup> W2 : T;
var<workgroup> W3 : atomic<i32>;

@compute @workgroup_size(1)
fn main() {
  atomicStore(&W0.i, 0);
  atomicStore(&W1,   100);
  atomicStore(&W2.i, 200);
  atomicStore(&W3,   300);

  var F = array(0, 1000, 2000, 3000);

  output[0] = sum(&F[2], &W3,   &P1.i, &input[0]); // vec4(2310) + vec4(1, 2, 3, 4)
  output[1] = sum(&F[1], &W2.i, &P0.i, &input[1]); // vec4(1200) + vec4(4, 3, 2, 1)
  output[2] = sum(&F[3], &W0.i, &P3,   &input[2]); // vec4(3030) + vec4(2, 4, 1, 3)
  output[3] = sum(&F[2], &W1,   &P2,   &input[3]); // vec4(2120) + vec4(4, 1, 2, 3)
}
)");

    wgpu::Buffer input = CreateBuffer(
        std::vector<uint32_t>{
            1, 2, 3, 4,  // [0]
            4, 3, 2, 1,  // [1]
            2, 4, 1, 3,  // [2]
            4, 1, 2, 3,  // [3]
        },
        wgpu::BufferUsage::Uniform);

    std::vector<uint32_t> expected{
        2311, 2312, 2313, 2314,  // [0]
        1204, 1203, 1202, 1201,  // [1]
        3032, 3034, 3031, 3033,  // [2]
        2124, 2121, 2122, 2123,  // [3]
    };

    wgpu::Buffer output = CreateBuffer(expected.size());

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, input}, {1, output}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), output, 0, expected.size());
}

// A regression test for chromium:341282611. Test that Vulkan shader module cache should take the
// primitive type into account because for `PointList` we should generate `PointSize` in the SPIRV
// of the vertex shader.
TEST_P(ShaderTests, SameShaderModuleToRenderPointAndNonPoint) {
    std::string shader = R"(
@vertex
fn vs_main() -> @builtin(position) vec4f {
    return vec4f(0.0, 0.0, 0.0, 1.0);
}
@fragment
fn fs_main() -> @location(0) vec4f {
    return vec4f(0.0, 0.0, 0.0, 1.0);
}
)";
    wgpu::PipelineLayoutDescriptor layoutDesc = {};
    layoutDesc.bindGroupLayoutCount = 0;
    wgpu::PipelineLayout layout = device.CreatePipelineLayout(&layoutDesc);

    wgpu::ShaderModule shaderModule = utils::CreateShaderModule(device, shader.c_str());
    utils::ComboRenderPipelineDescriptor rpDesc;
    rpDesc.vertex.module = shaderModule;
    rpDesc.vertex.entryPoint = "vs_main";
    rpDesc.layout = layout;
    rpDesc.cFragment.module = shaderModule;
    rpDesc.cFragment.entryPoint = "fs_main";

    utils::BasicRenderPass renderPass = utils::CreateBasicRenderPass(device, 64, 64);
    rpDesc.cTargets[0].format = renderPass.colorFormat;

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass.renderPassInfo);
    {
        rpDesc.primitive.topology = wgpu::PrimitiveTopology::TriangleList;
        wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
        pass.SetPipeline(pipeline);
        pass.Draw(3);
    }
    {
        rpDesc.primitive.topology = wgpu::PrimitiveTopology::PointList;
        wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&rpDesc);
        pass.SetPipeline(pipeline);
        pass.Draw(1);
    }
    pass.End();
    wgpu::CommandBuffer commandBuffer = encoder.Finish();
    queue.Submit(1, &commandBuffer);
}

// Regression test for crbug.com/dawn/380433758.
TEST_P(ShaderTests, DuplicateTexture) {
    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
fn sample(t: texture_2d<f32>, s: sampler) -> vec4f {
  return textureSampleLevel(t, s, vec2f(0), 0);
}

fn useCombos0() -> vec4f {
  return sample(tex0_0, smp0_0);
}

fn useCombos1() -> vec4f {
  return sample(tex1_15, smp0_0);
}

@group(0) @binding(0) var tex0_0: texture_2d<f32>;
@group(0) @binding(1) var tex1_15: texture_2d<f32>;
@group(0) @binding(2) var smp0_0: sampler;

@vertex fn vs() -> @builtin(position) vec4f {
  return useCombos0();
}

@fragment fn fs() -> @location(0) vec4f {
  return vec4f(useCombos1());
}
)");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;

    device.CreateRenderPipeline(&desc);
}

// Regression test for crbug.com/dawn/388870480.
TEST_P(ShaderTests, CollisionHandle) {
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageTexturesInVertexStage < 2);
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageTexturesInFragmentStage < 1);

    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
@group(0) @binding(1) var u0_1: texture_storage_2d<r32float, read>;
@group(0) @binding(0) var u0_0: texture_storage_2d<r32float, read>;

@group(0) @binding(0) var u1_0: texture_storage_2d<r32float, read>;

@vertex fn vs() -> @builtin(position) vec4f {
    _ = textureLoad(u0_0, vec2u(0));
    _ = textureLoad(u0_1, vec2u(0));
    return vec4f(0);
}

@fragment fn fs() -> @location(0) vec4f {
    _ = textureLoad(u1_0, vec2u(0));
    return vec4f(0);
}
)");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = module;
    desc.cFragment.module = module;

    device.CreateRenderPipeline(&desc);
}

// Regression test for crbug.com/dawn/388870480.
// Trigger potential collision when disable_symbol_renaming is on
TEST_P(ShaderTests, CollisionHandle_DifferentModules) {
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageTexturesInVertexStage < 2);
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageTexturesInFragmentStage < 1);

    wgpu::ShaderModule vmodule = utils::CreateShaderModule(device, R"(
@group(0) @binding(1) var v1: texture_storage_2d<r32float, read>;
@group(0) @binding(0) var v0: texture_storage_2d<r32float, read>;

@vertex fn vs() -> @builtin(position) vec4f {
    _ = textureLoad(v0, vec2u(0));
    _ = textureLoad(v1, vec2u(0));
    return vec4f(0);
}
)");

    wgpu::ShaderModule fmodule = utils::CreateShaderModule(device, R"(
@group(0) @binding(1) var v1: texture_storage_2d<r32float, read>;

@fragment fn fs() -> @location(0) vec4f {
    _ = textureLoad(v1, vec2u(0));
    return vec4f(0);
}
)");

    utils::ComboRenderPipelineDescriptor desc;
    desc.vertex.module = vmodule;
    desc.cFragment.module = fmodule;

    device.CreateRenderPipeline(&desc);
}

// Regression test for crbug.com/dawn/388870480.
// length on SSBO on PowerVR device has compile error on ES31 backend.
// Need to workaround using the ReplaceArrayAndBufferLength transform.
// We do not have hardware on test suite to trigger the failure though.
TEST_P(ShaderTests, SSBOLength) {
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersPerShaderStage < 1);

    wgpu::ComputePipeline pipeline = CreateComputePipeline(R"(
@group(0) @binding(0) var tex: texture_multisampled_2d<f32>;
@group(0) @binding(1) var<storage, read_write> out: array<u32>;

override kSize: u32 = 4u;
override kSampleCount: u32 = 1u;

@compute @workgroup_size(8, 8)
fn main(@builtin(global_invocation_id) xyz: vec3u) {
    let xy = xyz.xy;

    // Reconstruct the mask from which samples were written
    var mask = 0u;
    for (var sampleIndex = 0u; sampleIndex < kSampleCount; sampleIndex += 1) {
        let color = textureLoad(tex, xy, sampleIndex);
        let maskBit = u32(color.r > 0.5); // color is either black or white
        mask |= maskBit << sampleIndex;
    }

    out[xy.y * kSize + xy.x] = mask;
}
)");
}

TEST_P(ShaderTests, ForLoopReconstructionFXC) {
    // This test is a minimal reproduction for a varying control flow compiler error in FXC. The
    // test should make use of the 'ForLoopAnalysis' in the hlsl printer. See crbug.com/429187478
    wgpu::ComputePipeline pipeline = CreateComputePipeline(R"(
struct Scalars {
  f0 : vec4<f32>,
  i1 : vec4<i32>,
  i2 : vec4<i32>,
  i3 : vec4<i32>,
};
@group(0) @binding(3) var<uniform> U: Scalars;
@group(0) @binding(1) var dst_image2d : texture_storage_2d<rgba32uint, write>;
@group(0) @binding(2) var src_image2d : texture_2d<f32>;
var<workgroup> outputs : array<array<vec4<u32>, 32>, 8>;
@compute @workgroup_size(32, 1, 8)

fn main(@builtin(local_invocation_id) lid : vec3<u32>) {
  let init = i32(lid.z);
  for (var S = init; S < U.i3.x; S += 8i) {
  }

  for (var s_group = 0i; s_group < U.i3.z; s_group += 8i) {
    outputs[lid.z][lid.x] = vec4<u32>(textureLoad(src_image2d, vec2u(u32(U.i3.x)), 0));
    workgroupBarrier();
    var result = outputs[lid.z][lid.x];;
    textureStore(dst_image2d, vec2u(u32(U.i3.x)), result);
  }
}
)");
}

// Test coverage for a uniform buffer indexing bug on Qualcomm devices.
// See crbug.com/452350626.
TEST_P(ShaderTests, LargeUBOVectorIndexing) {
    wgpu::ShaderModule csModule = utils::CreateShaderModule(device, R"(
struct Input {
  vector_index: u32,
  component_index: u32,
  // The buffer declared in the shader has to be large to trigger the bug.
  data: array<vec4u, 500>,
}
@group(0) @binding(0) var<uniform>              input: Input;
@group(0) @binding(1) var<storage, read_write> output: u32;

@compute @workgroup_size(1)
fn csMain() {
  // The indexes have to be non-constant to trigger the bug.
  output = input.data[input.vector_index][input.component_index];
}
)");

    wgpu::ComputePipelineDescriptor pipelineDescriptor;
    pipelineDescriptor.compute.module = csModule;
    wgpu::ComputePipeline pipeline = device.CreateComputePipeline(&pipelineDescriptor);

    std::vector<uint32_t> bufferData(4096);
    bufferData[0] = 0;  // vector_index
    bufferData[1] = 1;  // component_index
    // Data starts here. data[0][1] should produce `42`.
    bufferData[4] = 100;
    bufferData[5] = 42;
    bufferData[6] = 102;
    bufferData[7] = 103;

    wgpu::Buffer inputBuffer =
        utils::CreateBufferFromData(device, bufferData.data(), bufferData.size() * sizeof(uint32_t),
                                    wgpu::BufferUsage::Uniform);
    wgpu::Buffer outputBuffer = CreateBuffer(sizeof(uint32_t));

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {
                                                         {0, inputBuffer},
                                                         {1, outputBuffer},
                                                     });

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetBindGroup(0, bindGroup);
    pass.SetPipeline(pipeline);
    pass.DispatchWorkgroups(1);
    pass.End();

    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_EQ(42u, outputBuffer, 0);
}

TEST_P(ShaderTests, CopyStructCompute) {
    // Qualcom devices appear to have an issue with these type of offset access loads and stores.
    // This was not reproduced on any device on the farm.
    // See crbug.com/422939265

    // Fails for Compat on HLSL deep in Angle.
    // See crbug.com/452661482
    DAWN_TEST_UNSUPPORTED_IF(IsCompatibilityMode() && IsWindows());

    std::string shader = R"(
        struct Item {
          vec: vec3u,
          num: u32,
        }

        @group(0) @binding(0) var<storage, read> sourceBuffer: Item;
        @group(0) @binding(1) var<storage, read_write> targetBuffer: Item;

        @compute @workgroup_size(1) fn main() {
          var item = sourceBuffer;
          targetBuffer = item;
        }
    )";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    std::vector<uint32_t> inputData = {1, 3, 5, 7};

    wgpu::Buffer inputBuffer = utils::CreateBufferFromData(
        device, inputData.data(), inputData.size() * sizeof(uint32_t), wgpu::BufferUsage::Storage);
    wgpu::Buffer outputBuffer = CreateBuffer(sizeof(uint32_t));

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, inputBuffer}, {1, outputBuffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();

    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_RANGE_EQ(inputData.data(), outputBuffer, 0, inputData.size());
}

// Test coverage for a uniform buffer indexing bug with FXC.
// See crbug.com/454366353.
TEST_P(ShaderTests, UBOIndexFXC) {
    wgpu::ShaderModule csModule = utils::CreateShaderModule(device, R"(
@group(0) @binding(0) var<uniform> inputs : array<vec2u, 4>;
@group(0) @binding(1) var<storage, read_write> outputs : array<u32, 4>;

@compute @workgroup_size(1)
fn main() {
  for (var i = 0; i < 2; i++) {
    // Get the second component of each vec2.
    outputs[i] = inputs[i].y;
  }
}
)");

    wgpu::ComputePipelineDescriptor pipelineDescriptor;
    pipelineDescriptor.compute.module = csModule;
    wgpu::ComputePipeline pipeline = device.CreateComputePipeline(&pipelineDescriptor);

    // The shader will extract the value at each odd-numbered index.
    std::vector<uint32_t> bufferData(256, 0u);
    bufferData[0] = 1u;
    bufferData[1] = 2u;
    bufferData[2] = 3u;
    bufferData[3] = 4u;
    wgpu::Buffer inputBuffer =
        utils::CreateBufferFromData(device, bufferData.data(), bufferData.size() * sizeof(uint32_t),
                                    wgpu::BufferUsage::Uniform);
    wgpu::Buffer outputBuffer = CreateBuffer(22 * sizeof(uint32_t));

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {
                                                         {0, inputBuffer},
                                                         {1, outputBuffer},
                                                     });

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetBindGroup(0, bindGroup);
    pass.SetPipeline(pipeline);
    pass.DispatchWorkgroups(1);
    pass.End();

    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    // The values are the odd-numbered indices of the input buffer.
    EXPECT_BUFFER_U32_EQ(2u, outputBuffer, 0);
    EXPECT_BUFFER_U32_EQ(4u, outputBuffer, 4);
}

// Repro case for https://crbug.com/458062283. Vertex shader would produce NaN positions in some
// buggy Intel drivers.
TEST_P(ShaderTests, SkiaGraphiteVertexShaderBugOnIntelGen9) {
    DAWN_TEST_UNSUPPORTED_IF(IsCompatibilityMode());
    // TODO(591897436): Crashes on Xclipse GPUs with Vulkan.
    DAWN_SUPPRESS_TEST_IF(IsSamsung() && IsVulkan());
    // TODO(crbug.com/363031535): GPU timeout on Mac AMD with argument buffers.
    DAWN_SUPPRESS_TEST_IF(IsMetal() && IsAMD() && HasToggleEnabled("metal_use_argument_buffers"));

    // This test uses a shader derived from Skia's analytic rrect rendering.
    // It is complex and uses a large number of vertex attributes.
    // The vertex shader calculates the position and other data needed for the rounded rectangle.
    // It takes many attributes (position, normal, radii, etc.) and outputs interpolated values for
    // the fragment shader.
    const char* vsModule = R"(
diagnostic(off, derivative_uniformity);
diagnostic(off, chromium.unreachable_code);

struct VSIn {
    @location(0) @interpolate(flat, either) cornerID: u32,
    @location(1) R_position: vec2<f32>,
    @location(2) normal: vec2<f32>,
    @location(3) normalScale: f32,
    @location(4) centerWeight: f32,
    @location(5) xRadiiOrFlags: vec4<f32>,
    @location(6) radiiOrQuadXs: vec4<f32>,
    @location(7) ltrbOrQuadYs: vec4<f32>,
    @location(8) R_center: vec4<f32>,
    @location(9) depth: f32,
    @location(10) @interpolate(flat, either) ssboIndex: u32,
    @location(11) mat0: vec3<f32>,
    @location(12) mat1: vec3<f32>,
    @location(13) mat2: vec3<f32>,
};

struct VSOut {
    @builtin(position) sk_Position: vec4<f32>,
    @location(0) @interpolate(linear) SolidColor_0_Var: vec4<f32>,
    @location(1) jacobian: vec4<f32>,
    @location(2) edgeDistances: vec4<f32>,
    @location(3) xRadii: vec4<f32>,
    @location(4) yRadii: vec4<f32>,
    @location(5) strokeParams: vec2<f32>,
    @location(6) perPixelControl: vec2<f32>,
};

/* unsupported */ var<private> sk_PointSize: f32;

struct CombinedUniforms {
    combinedUniformData: array<CombinedUniformData>,
};

@group(0) @binding(1) var<storage, read> _storage0 : CombinedUniforms;

struct IntrinsicUniforms {
    @size(16) viewport: vec4<f32>,
    dstReadBounds: vec4<f32>,
};

@group(0) @binding(0) var<uniform> _immediate1 : IntrinsicUniforms;

fn mat3_inverse(m: mat3x3<f32>) -> mat3x3<f32> {
    let a00 = m[0].x; let a01 = m[0].y; let a02 = m[0].z;
    let a10 = m[1].x; let a11 = m[1].y; let a12 = m[1].z;
    let a20 = m[2].x; let a21 = m[2].y; let a22 = m[2].z;
    let b01 =  a22*a11 - a12*a21;
    let b11 = -a22*a10 + a12*a20;
    let b21 =  a21*a10 - a11*a20;
    let det = a00*b01 + a01*b11 + a02*b21;
    return mat3x3<f32>(b01, (-a22*a01 + a02*a21), ( a12*a01 - a02*a11),
                      b11, ( a22*a00 - a02*a20), (-a12*a00 + a02*a10),
                      b21, (-a21*a00 + a01*a20), ( a11*a00 - a01*a10)) * (1/det);
}

fn perp_f2f2(a: vec2<f32>) -> vec2<f32> {
    {
        return vec2<f32>(-a.y, a.x);
    }
}

fn analytic_rrect_vertex_fn_f4If2f2fff4f4f4f4ff33f4f4f4f4f2f2f2(a: u32, b: vec2<f32>, c: vec2<f32>, d: f32, e: f32, f: vec4<f32>, g: vec4<f32>, h: vec4<f32>, i: vec4<f32>, j: f32, k: mat3x3<f32>, l: ptr<function, vec4<f32>>, m: ptr<function, vec4<f32>>, n: ptr<function, vec4<f32>>, o: ptr<function, vec4<f32>>, p: ptr<function, vec2<f32>>, q: ptr<function, vec2<f32>>, r: ptr<function, vec2<f32>>) -> vec4<f32> {
    {
        var w: f32 = 1.0;
        let x: u32 = (a + 1u) % 4u;
        let y: bool = i.z <= 0.0;
        var z: bool = false;
        var A: vec4<f32>;
        var B: vec4<f32>;
        var C: vec4<f32> = vec4<f32>(1.0);
        var D: bool = false;

        if f.x < -1.0 {
            {
                D = f.y > 0.0;
                A = select(h.xzzx, h.xxzz, vec4<bool>(D));
                B = h.yyww;
                if f.y < 0.0 {
                    {
                        (*n) = -f - 2.0;
                        (*o) = g;
                        (*p) = vec2<f32>(0.0, 1.0);
                    }
                } else {
                    {
                        (*n) = g;
                        (*o) = (*n);
                        (*p) = f.zw;
                        var _skTemp2: f32;
                        if (*p).y < 0.0 {
                            _skTemp2 = 0.414213568;
                        } else {
                            let _skTemp3 = sign((*p).y);
                            _skTemp2 = _skTemp3;
                        }
                        w = _skTemp2;
                    }
                }
            }
        } else {
            let _skTemp4 = any((f > vec4<f32>(0.0)));
            if _skTemp4 {
                {
                    A = h.xzzx;
                    B = h.yyww;
                    (*n) = f;
                    (*o) = g;
                    (*p) = vec2<f32>(0.0, -1.0);
                }
            } else {
                {
                    A = g;
                    B = h;
                    C = -f;
                    (*n) = vec4<f32>(0.0);
                    (*o) = vec4<f32>(0.0);
                    (*p) = vec2<f32>(0.0, 1.0);
                    z = true;
                }
            }
        }

        var E: vec2<f32> = vec2<f32>((*n)[a], (*o)[a]);
        if (a % 2u) != 0u {
            E = E.yx;
        }

        var F: vec2<f32> = vec2<f32>(1.0);
        let _skTemp5 = all((E > vec2<f32>(0.0)));
        if _skTemp5 {
            {
                w = 0.414213568;
                F = E.yx;
            }
        }

        var G: vec4<f32> = A - A.wxyz;
        var H: vec4<f32> = B - B.wxyz;
        let _skTemp6 = abs(G);
        let _skTemp7 = abs(H);
        let _skTemp8 = max(_skTemp7, vec4<f32>(1.0));
        let _skTemp9 = max(_skTemp6, _skTemp8);
        let I: vec4<f32> = 1.0 / _skTemp9;
        G = G * I;
        H = H * I;
        var J: vec4<f32> = G * G + H * H;
        let _skTemp10 = sign(J);
        let K: vec4<f32> = _skTemp10;
        var L: vec4<f32> = vec4<f32>(0.0);
        var M: vec2<f32> = vec2<f32>((*p).x);

        let _skTemp11 = any(K == vec4<f32>(0.0));
        if _skTemp11 {
            let _skTemp12 = all(K == vec4<f32>(0.0));
            if _skTemp12 {
                {
                    G = vec4<f32>(0.0, 1.0, 0.0, -1.0);
                    H = vec4<f32>(-1.0, 0.0, 1.0, 0.0);
                    J = vec4<f32>(1.0);
                }
            } else {
                {
                    let N: bool = (((K.x + K.y) + K.z) + K.w) > 2.5;
                    let O: vec4<f32> = select(H.yzwx, G.yzwx, vec4<bool>(N));
                    let P: vec4<f32> = select(-G.yzwx, H.yzwx, vec4<bool>(N));
                    let _skTemp13 = mix(O, G, K);
                    G = _skTemp13;
                    let _skTemp14 = mix(P, H, K);
                    H = _skTemp14;
                    let _skTemp15 = mix(J.yzwx, J, K);
                    J = _skTemp15;
                    let _skTemp16 = mix(C.yzwx, C, K);
                    C = _skTemp16;
                    if (!N) && (w == 0.0) {
                        {
                            M = M * vec2<f32>(K[a], K[x]);
                            L = (K - 1.0) * (*p).x;
                            (*p).y = 1.0;
                            w = 1.0;
                        }
                    }
                }
            }
        }

        let _skTemp17 = inverseSqrt(J);
        let N: vec4<f32> = _skTemp17;
        G = G * N;
        H = H * N;
        let O: vec2<f32> = -vec2<f32>(G[x], H[x]);
        let P: vec2<f32> = vec2<f32>(G[a], H[a]);
        var Q: vec2<f32>;
        var R: bool = false;

        if d < 0.0 {
            if (i.w < 0.0) || ((e * i.z) != 0.0) {
                R = true;
            } else {
                {
                    let S: f32 = i.w;
                    let T: vec2<f32> = E + (select(M, -M, vec2<bool>(y)));
                    let _skTemp18 = any((T <= vec2<f32>(S)));
                    if (w == 1.0) || _skTemp18 {
                        Q = T - S;
                    } else {
                        Q = T * b - S * c;
                    }
                }
            }
        } else {
            Q = (E + M) * (b + w * b.yx);
        }

        if R {
            Q = i.xy;
        } else {
            {
                Q = Q - E;
                Q = (vec2<f32>(A[a], B[a]) + O * Q.x) + P * Q.y;
            }
        }

        (*m) = (H * (A - Q.x) - G * (B - Q.y)) + L;
        let _skTemp19 = mat3_inverse(k);
        let S: mat3x3<f32> = _skTemp19;
        var T: vec3<f32> = k * vec3<f32>(Q, 1.0);
        (*l) = vec4<f32>(S[0].xy - S[0].z * Q, S[1].xy - S[1].z * Q);

        if z {
            {
                let U: vec4<f32> = -H * (S[0].x - S[0].z * A) + G * (S[0].y - S[0].z * B);
                let V: vec4<f32> = -H * (S[1].x - S[1].z * A) + G * (S[1].y - S[1].z * B);
                let _skTemp20 = inverseSqrt(U * U + V * V);
                (*m) = (*m) * _skTemp20;
                let _skTemp21 = abs(T.z);
                (*m) = (*m) + (1.0 - C) * _skTemp21;
                let _skTemp22 = abs(G * G.yzwx + H * H.yzwx);
                let _skTemp23 = dot(_skTemp22, vec4<f32>(1.0));
                let W: bool = all(C == vec4<f32>(1.0)) && (_skTemp23 < 0.00024);

                if W {
                    {
                        let X: vec2<f32> = (*m).xy + (*m).zw;
                        let _skTemp24 = min(X.x, X.y);
                        let _skTemp25 = abs(T.z);
                        let _skTemp26 = min(_skTemp24, _skTemp25);
                        (*q).y = 1.0 + _skTemp26;
                    }
                } else {
                    let _skTemp27 = abs(T.z);
                    (*q).y = 1.0 + _skTemp27;
                }
            }
        }

        if (d > 0.0) && (T.z > 0.0) {
            {
                let U: mat2x2<f32> = mat2x2<f32>((*l)[0], (*l)[1], (*l)[2], (*l)[3]);
                let V: vec2<f32> = vec2<f32>(C[a], C[x]) * c;
                let _skTemp28 = perp_f2f2(-P);
                var W: vec2<f32> = ((F.x * V.x) * _skTemp28) * U;
                let _skTemp29 = perp_f2f2(O);
                var X: vec2<f32> = ((F.y * V.y) * _skTemp29) * U;
                let _skTemp30 = all(V != vec2<f32>(0.0));
                let Y: bool = _skTemp30;

                if (w == 1.0) && Y {
                    {
                        let _skTemp31 = normalize(W);
                        W = _skTemp31;
                        let _skTemp32 = normalize(X);
                        X = _skTemp32;
                        let _skTemp33 = dot(W, X);
                        if _skTemp33 < -0.8 {
                            {
                                let _skTemp34 = determinant(mat2x2<f32>(W[0], W[1], X[0], X[1]));
                                let _skTemp35 = sign(_skTemp34);
                                let Z: f32 = _skTemp35;
                                let _skTemp36 = perp_f2f2(W);
                                W = Z * _skTemp36;
                                let _skTemp37 = perp_f2f2(X);
                                X = -Z * _skTemp37;
                            }
                        }
                    }
                }

                let _skTemp38 = normalize(W + X);
                T = vec3<f32>((T.xy + T.z * _skTemp38), T.z);
                if z {
                    (*m) = (*m) - T.z;
                } else {
                    (*q).y = -T.z;
                }
            }
        } else {
            if !z {
                (*q).y = 0.0;
            }
        }

        var _skTemp39: f32;
        if e != 0.0 {
            _skTemp39 = 1.0;
        } else {
            _skTemp39 = select(0.0, -1.0, y);
        }
        (*q).x = f32(_skTemp39);

        if D {
            let _skTemp40 = (mat2x2<f32>(H.x, -H.y, -G.x, G.y) * mat2x2<f32>((*l)[0], (*l)[1], (*l)[2], (*l)[3]));
            (*l) = vec4<f32>(_skTemp40[0], _skTemp40[1]);
        }

        (*r) = Q;
        return vec4<f32>(T.xy, T.z * j, T.z);
    }
}

struct CombinedUniformData {
    color_0: vec4<f32>,
};

fn _skslMain(_stageIn: VSIn, _stageOut: ptr<function, VSOut>) {
    {
        var stepLocalCoords: vec2<f32> = vec2<f32>(0.0);
        let uniformSsboIndex: u32 = _stageIn.ssboIndex;
        var _skTemp41: vec4<f32>;
        var _skTemp42: vec4<f32>;
        var _skTemp43: vec4<f32>;
        var _skTemp44: vec4<f32>;
        var _skTemp45: vec2<f32>;
        var _skTemp46: vec2<f32>;
        var _skTemp47: vec2<f32>;

        let _skTemp48 = analytic_rrect_vertex_fn_f4If2f2fff4f4f4f4ff33f4f4f4f4f2f2f2(
            _stageIn.cornerID,
            _stageIn.R_position,
            _stageIn.normal,
            _stageIn.normalScale,
            _stageIn.centerWeight,
            _stageIn.xRadiiOrFlags,
            _stageIn.radiiOrQuadXs,
            _stageIn.ltrbOrQuadYs,
            _stageIn.R_center,
            _stageIn.depth,
            mat3x3<f32>(_stageIn.mat0[0], _stageIn.mat0[1], _stageIn.mat0[2],
                       _stageIn.mat1[0], _stageIn.mat1[1], _stageIn.mat1[2],
                       _stageIn.mat2[0], _stageIn.mat2[1], _stageIn.mat2[2]),
            &_skTemp41,
            &_skTemp42,
            &_skTemp43,
            &_skTemp44,
            &_skTemp45,
            &_skTemp46,
            &_skTemp47
        );

        (*_stageOut).jacobian = _skTemp41;
        (*_stageOut).edgeDistances = _skTemp42;
        (*_stageOut).xRadii = _skTemp43;
        (*_stageOut).yRadii = _skTemp44;
        (*_stageOut).strokeParams = _skTemp45;
        (*_stageOut).perPixelControl = _skTemp46;
        stepLocalCoords = _skTemp47;

        let devPosition: vec4<f32> = _skTemp48;
        let _skTemp49 = sign(_immediate1.viewport.zw);
        (*_stageOut).sk_Position = vec4<f32>(_immediate1.viewport.zw * devPosition.xy - _skTemp49 * devPosition.ww, devPosition.zw);
        (*_stageOut).SolidColor_0_Var = vec4<f32>(_storage0.combinedUniformData[uniformSsboIndex].color_0);
    }
}

@vertex fn main(_stageIn: VSIn) -> VSOut {
    var _stageOut: VSOut;
    _skslMain(_stageIn, &_stageOut);
    return _stageOut;
}
    )";

    // The fragment shader receives interpolated data from the vertex shader.
    // It writes the position (sk_Position) and other data to a storage buffer (outputBuffer).
    // An atomic counter is used to determine the index in the storage buffer.
    const char* fsModule = R"(
struct FSIn {
    @builtin(position) sk_Position: vec4<f32>,
    @location(0) @interpolate(linear) color : vec4<f32>,
    @location(1) jacobian: vec4<f32>,
    @location(2) edgeDistances: vec4<f32>,
    @location(3) xRadii: vec4<f32>,
    @location(4) yRadii: vec4<f32>,
    @location(5) strokeParams: vec2<f32>,
    @location(6) perPixelControl: vec2<f32>,
};

struct OutputData {
    sk_Position: vec4<f32>,
    color: vec4<f32>,
    jacobian: vec4<f32>,
    edgeDistances: vec4<f32>,
    xRadii: vec4<f32>,
    yRadii: vec4<f32>,
    strokeParams: vec2<f32>,
    perPixelControl: vec2<f32>,
};

@group(0) @binding(2) var<storage, read_write> outputBuffer : array<OutputData>;
@group(0) @binding(3) var<storage, read_write> atomicCounter : atomic<u32>;

@fragment
fn main(in : FSIn) -> @location(0) vec4f {
    let index = atomicAdd(&atomicCounter, 1u);
    outputBuffer[index].sk_Position = in.sk_Position;
    outputBuffer[index].color = in.color;
    outputBuffer[index].jacobian = in.jacobian;
    outputBuffer[index].edgeDistances = in.edgeDistances;
    outputBuffer[index].xRadii = in.xRadii;
    outputBuffer[index].yRadii = in.yRadii;
    outputBuffer[index].strokeParams = in.strokeParams;
    outputBuffer[index].perPixelControl = in.perPixelControl;
    return in.color;
}
    )";

    utils::ComboRenderPipelineDescriptor pipelineDescriptor;
    pipelineDescriptor.vertex.module = utils::CreateShaderModule(device, vsModule);
    pipelineDescriptor.cFragment.module = utils::CreateShaderModule(device, fsModule);
    pipelineDescriptor.cTargets[0].format = wgpu::TextureFormat::RGBA8Unorm;
    pipelineDescriptor.primitive.topology = wgpu::PrimitiveTopology::PointList;

    struct Vertex {
        uint32_t cornerID;
        float R_position[2];
        float normal[2];
        float normalScale;
        float centerWeight;
        float xRadiiOrFlags[4];
        float radiiOrQuadXs[4];
        float ltrbOrQuadYs[4];
        float R_center[4];
        float depth;
        uint32_t ssboIndex;
        float mat0[3];
        float mat1[3];
        float mat2[3];
    };
    static_assert(sizeof(Vertex) == 136);

    std::vector<Vertex> vertexData = {
        {/*cornerID*/ 0,
         /*R_position*/ {1.00f, 0.00f},
         /*normal*/ {0.70711f, 0.70711f},
         /*normalScale*/ 0.00f,
         /*centerWeight*/ 0.00f,
         /*xRadiiOrFlags*/ {-2.00f, 1.00f, 0.50f, 0.00f},
         /*radiiOrQuadXs*/ {0.00f, 0.00f, 0.00f, 0.00f},
         /*ltrbOrQuadYs*/ {22.00f, 24.00f, 35.00f, 24.00f},
         /*R_center*/ {28.50f, 24.00f, 1.00f, -1.00f},
         /*depth*/ 0.99939f,
         /*ssboIndex*/ 36,
         /*mat0*/ {1.00f, 0.00f, 0.00f},
         /*mat1*/ {0.00f, 1.00f, 0.00f},
         /*mat2*/ {2388.75f, 0.00f, 1.00f}},
        {/*cornerID*/ 0,
         /*R_position*/ {1.00f, 0.00f},
         /*normal*/ {0.70711f, 0.70711f},
         /*normalScale*/ 1.00f,
         /*centerWeight*/ 0.00f,
         /*xRadiiOrFlags*/ {-2.00f, 1.00f, 0.50f, 0.00f},
         /*radiiOrQuadXs*/ {0.00f, 0.00f, 0.00f, 0.00f},
         /*ltrbOrQuadYs*/ {22.00f, 24.00f, 35.00f, 24.00f},
         /*R_center*/ {28.50f, 24.00f, 1.00f, -1.00f},
         /*depth*/ 0.99939f,
         /*ssboIndex*/ 36,
         /*mat0*/ {1.00f, 0.00f, 0.00f},
         /*mat1*/ {0.00f, 1.00f, 0.00f},
         /*mat2*/ {2388.75f, 0.00f, 1.00f}},
        {/*cornerID*/ 0,
         /*R_position*/ {0.00f, 1.00f},
         /*normal*/ {0.70711f, 0.70711f},
         /*normalScale*/ 0.00f,
         /*centerWeight*/ 0.00f,
         /*xRadiiOrFlags*/ {-2.00f, 1.00f, 0.50f, 0.00f},
         /*radiiOrQuadXs*/ {0.00f, 0.00f, 0.00f, 0.00f},
         /*ltrbOrQuadYs*/ {22.00f, 24.00f, 35.00f, 24.00f},
         /*R_center*/ {28.50f, 24.00f, 1.00f, -1.00f},
         /*depth*/ 0.99939f,
         /*ssboIndex*/ 36,
         /*mat0*/ {1.00f, 0.00f, 0.00f},
         /*mat1*/ {0.00f, 1.00f, 0.00f},
         /*mat2*/ {2388.75f, 0.00f, 1.00f}},
    };

    wgpu::Buffer vertexBuffer = utils::CreateBufferFromData(
        device, vertexData.data(), sizeof(Vertex) * vertexData.size(), wgpu::BufferUsage::Vertex);

    pipelineDescriptor.vertex.bufferCount = 1;
    pipelineDescriptor.cBuffers[0].arrayStride = sizeof(Vertex);
    pipelineDescriptor.cBuffers[0].attributeCount = 14;

    pipelineDescriptor.cAttributes[0].format = wgpu::VertexFormat::Uint32;
    pipelineDescriptor.cAttributes[0].offset = 0;
    pipelineDescriptor.cAttributes[0].shaderLocation = 0;

    pipelineDescriptor.cAttributes[1].format = wgpu::VertexFormat::Float32x2;
    pipelineDescriptor.cAttributes[1].offset = 4;
    pipelineDescriptor.cAttributes[1].shaderLocation = 1;

    pipelineDescriptor.cAttributes[2].format = wgpu::VertexFormat::Float32x2;
    pipelineDescriptor.cAttributes[2].offset = 12;
    pipelineDescriptor.cAttributes[2].shaderLocation = 2;

    pipelineDescriptor.cAttributes[3].format = wgpu::VertexFormat::Float32;
    pipelineDescriptor.cAttributes[3].offset = 20;
    pipelineDescriptor.cAttributes[3].shaderLocation = 3;

    pipelineDescriptor.cAttributes[4].format = wgpu::VertexFormat::Float32;
    pipelineDescriptor.cAttributes[4].offset = 24;
    pipelineDescriptor.cAttributes[4].shaderLocation = 4;

    pipelineDescriptor.cAttributes[5].format = wgpu::VertexFormat::Float32x4;
    pipelineDescriptor.cAttributes[5].offset = 28;
    pipelineDescriptor.cAttributes[5].shaderLocation = 5;

    pipelineDescriptor.cAttributes[6].format = wgpu::VertexFormat::Float32x4;
    pipelineDescriptor.cAttributes[6].offset = 44;
    pipelineDescriptor.cAttributes[6].shaderLocation = 6;

    pipelineDescriptor.cAttributes[7].format = wgpu::VertexFormat::Float32x4;
    pipelineDescriptor.cAttributes[7].offset = 60;
    pipelineDescriptor.cAttributes[7].shaderLocation = 7;

    pipelineDescriptor.cAttributes[8].format = wgpu::VertexFormat::Float32x4;
    pipelineDescriptor.cAttributes[8].offset = 76;
    pipelineDescriptor.cAttributes[8].shaderLocation = 8;

    pipelineDescriptor.cAttributes[9].format = wgpu::VertexFormat::Float32;
    pipelineDescriptor.cAttributes[9].offset = 92;
    pipelineDescriptor.cAttributes[9].shaderLocation = 9;

    pipelineDescriptor.cAttributes[10].format = wgpu::VertexFormat::Uint32;
    pipelineDescriptor.cAttributes[10].offset = 96;
    pipelineDescriptor.cAttributes[10].shaderLocation = 10;

    pipelineDescriptor.cAttributes[11].format = wgpu::VertexFormat::Float32x3;
    pipelineDescriptor.cAttributes[11].offset = 100;
    pipelineDescriptor.cAttributes[11].shaderLocation = 11;

    pipelineDescriptor.cAttributes[12].format = wgpu::VertexFormat::Float32x3;
    pipelineDescriptor.cAttributes[12].offset = 112;
    pipelineDescriptor.cAttributes[12].shaderLocation = 12;

    pipelineDescriptor.cAttributes[13].format = wgpu::VertexFormat::Float32x3;
    pipelineDescriptor.cAttributes[13].offset = 124;
    pipelineDescriptor.cAttributes[13].shaderLocation = 13;

    // intrinsic uniforms
    struct IntrinsicUniforms {
        float viewport[4];
        float dstReadBounds[4];
    };
    IntrinsicUniforms intrinsics = {{0, 0, 0.00078125f, -0.00568182f}, {0.0f, 0.0f, 0.0f, 0.0f}};
    wgpu::Buffer uniformBuffer = utils::CreateBufferFromData(
        device, &intrinsics, sizeof(intrinsics), wgpu::BufferUsage::Uniform);

    // Input SSBO contains colors
    constexpr size_t kSSBOSize = 40;
    std::vector<std::array<float, 4>> ssboData(kSSBOSize, {0.0f, 0.0f, 0.0f, 0.0f});
    ssboData[36] = {0.0f, 1.0f, 0.0f, 1.0f};  // Green

    wgpu::Buffer storageBuffer = utils::CreateBufferFromData(
        device, ssboData.data(), sizeof(float) * 4 * kSSBOSize, wgpu::BufferUsage::Storage);

    // Output SSBO
    struct OutputData {
        std::array<float, 4> sk_Position;
        std::array<float, 4> color;
        std::array<float, 4> jacobian;
        std::array<float, 4> edgeDistances;
        std::array<float, 4> xRadii;
        std::array<float, 4> yRadii;
        std::array<float, 2> strokeParams;
        std::array<float, 2> perPixelControl;
    };
    wgpu::BufferDescriptor outputBufferDesc;
    outputBufferDesc.size = 3 * sizeof(OutputData);
    outputBufferDesc.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc;
    wgpu::Buffer outputBuffer = device.CreateBuffer(&outputBufferDesc);

    // Atomic counter
    uint32_t atomicValue = 0;
    wgpu::Buffer atomicCounterBuffer = utils::CreateBufferFromData(
        device, &atomicValue, sizeof(uint32_t),
        wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst);

    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&pipelineDescriptor);

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(
        device, pipeline.GetBindGroupLayout(0),
        {{0, uniformBuffer}, {1, storageBuffer}, {2, outputBuffer}, {3, atomicCounterBuffer}});

    // Draw 3 points
    utils::BasicRenderPass renderPass = utils::CreateBasicRenderPass(device, 1, 1);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass.renderPassInfo);
    pass.SetPipeline(pipeline);
    pass.SetVertexBuffer(0, vertexBuffer);
    pass.SetBindGroup(0, bindGroup);
    pass.Draw(3);
    pass.End();

    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_PIXEL_RGBA8_EQ(utils::RGBA8::kGreen, renderPass.color, 0, 0);
    EXPECT_BUFFER_U32_EQ(3, atomicCounterBuffer, 0);

    // Verify the output SSBO
    wgpu::BufferDescriptor readbackBufferDesc;
    readbackBufferDesc.size = 3 * sizeof(OutputData);
    readbackBufferDesc.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst;
    wgpu::Buffer readbackBuffer = device.CreateBuffer(&readbackBufferDesc);

    wgpu::CommandEncoder encoder2 = device.CreateCommandEncoder();
    encoder2.CopyBufferToBuffer(outputBuffer, 0, readbackBuffer, 0, 3 * sizeof(OutputData));
    wgpu::CommandBuffer commands2 = encoder2.Finish();
    queue.Submit(1, &commands2);

    bool done = false;
    readbackBuffer.MapAsync(wgpu::MapMode::Read, 0, 3 * sizeof(OutputData),
                            wgpu::CallbackMode::AllowProcessEvents,
                            [&done](wgpu::MapAsyncStatus status, wgpu::StringView) {
                                EXPECT_EQ(status, wgpu::MapAsyncStatus::Success);
                                done = true;
                            });

    while (!done) {
        WaitABit();
    }

    const OutputData* data =
        reinterpret_cast<const OutputData*>(readbackBuffer.GetConstMappedRange());
    for (int i = 0; i < 3; ++i) {
        DAWN_UNSAFE_TODO(EXPECT_GT(data[i].sk_Position[0], 0.0f));
        DAWN_UNSAFE_TODO(EXPECT_LT(data[i].sk_Position[0], 1.0f));
        DAWN_UNSAFE_TODO(EXPECT_GT(data[i].sk_Position[1], 0.0f));
        DAWN_UNSAFE_TODO(EXPECT_LT(data[i].sk_Position[1], 1.0f));
    }
    readbackBuffer.Unmap();
}

// Regression test for a bug on Xclipse GPUs that affects certain combinations of bitwise operations
// and select builtins.
// https://crbug.com/542268656
TEST_P(ShaderTests, XclipseBitwiseAndSelectBuiltinBug) {
    wgpu::ComputePipelineDescriptor pDesc;
    pDesc.compute.module = utils::CreateShaderModule(device, R"(
@group(0) @binding(0) var<storage> inputs: array<u32>;
@group(0) @binding(1) var<storage, read_write> outputs: array<u32>;

@compute @workgroup_size(16)
fn main(@builtin(global_invocation_id) global_invocation_id: vec3u) {
    let in_index = global_invocation_id.x;
    if (in_index >= 3) {
        return;
    }

    let value = (inputs[in_index] >> 24u) & 0xff;
    let edge = value & 0xfu;

    let out_index = select(
      select(0u, 1u, edge == 0u),
      2u,
      edge == 8u
    );

    outputs[out_index] = in_index;
}
)");
    wgpu::ComputePipeline pipeline = device.CreateComputePipeline(&pDesc);

    std::vector<uint32_t> inputValues = {
        0u << 24u,  // edge=0 -> out_index=1 -> writes 0 at outputs[1]
        3u << 24u,  // edge=3 -> out_index=0 -> writes 1 at outputs[0]
        8u << 24u,  // edge=8 -> out_index=2 -> writes 2 at outputs[2]
    };
    wgpu::Buffer inputBuffer = utils::CreateBufferFromData(device, inputValues.data(),
                                                           inputValues.size() * sizeof(uint32_t),
                                                           wgpu::BufferUsage::Storage);

    wgpu::Buffer outputBuffer = CreateBuffer(inputValues.size());

    wgpu::BindGroup bg = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                              {{0, inputBuffer}, {1, outputBuffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetBindGroup(0, bg);
    pass.SetPipeline(pipeline);
    pass.DispatchWorkgroups(1);
    pass.End();

    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_EQ(1u, outputBuffer, 0);
    EXPECT_BUFFER_U32_EQ(0u, outputBuffer, 4);
    EXPECT_BUFFER_U32_EQ(2u, outputBuffer, 8);
}

// Test that creating and executing a compute pipeline with nested constant aggregates
// (arrays of structs of arrays/matrices) with runtime-indexed reads succeeds without crashing.
// See https://crbug.com/569195060
TEST_P(ShaderTests, NestedConstantAggregates) {
    wgpu::ComputePipeline pipeline = CreateComputePipeline(R"(
struct Inner { v : array<vec4f, 4>, m : mat4x4f }
struct Outer { a : array<Inner, 3>, b : array<array<f32, 4>, 4> }

var<private> p0: Outer;
var<private> p = Outer(
    array<Inner, 3>(
        Inner(array<vec4f, 4>(vec4f(1.0), vec4f(2.0), vec4f(3.0), vec4f(4.0)),
            mat4x4f(vec4f(1.0, 0.0, 0.0, 0.0), vec4f(0.0, 1.0, 0.0, 0.0),
                    vec4f(0.0, 0.0, 1.0, 0.0), vec4f(0.0, 0.0, 0.0, 1.0))),
        Inner(array<vec4f, 4>(vec4f(5.0), vec4f(6.0), vec4f(7.0), vec4f(8.0)),
            mat4x4f(vec4f(2.0), vec4f(2.0), vec4f(2.0), vec4f(2.0))),
        Inner(array<vec4f, 4>(vec4f(9.0), vec4f(10.0), vec4f(11.0), vec4f(12.0)),
            mat4x4f(vec4f(3.0), vec4f(3.0), vec4f(3.0), vec4f(3.0)))),
    array<array<f32, 4>, 4>(
        array<f32, 4>(0.5, 1.5, 2.5, 3.5),
        array<f32, 4>(4.5, 5.5, 6.5, 7.5),
        array<f32, 4>(8.5, 9.5, 10.5, 11.5),
        array<f32, 4>(12.5, 13.5, 14.5, 15.5)));

fn foo() -> Outer {
  if (true) {
    return p;
  } else {
    return p0;
  }
}

@group(0) @binding(0) var<storage, read_write> o : array<f32, 16>;
@compute @workgroup_size(1)
fn main(@builtin(global_invocation_id) gid : vec3u) {
  var f0: Outer;
  var f = Outer(
    array<Inner, 3>(
      Inner(array<vec4f, 4>(vec4f(1.0), vec4f(2.0), vec4f(3.0), vec4f(4.0)),
            mat4x4f(vec4f(1.0, 0.0, 0.0, 0.0), vec4f(0.0, 1.0, 0.0, 0.0),
                    vec4f(0.0, 0.0, 1.0, 0.0), vec4f(0.0, 0.0, 0.0, 1.0))),
      Inner(array<vec4f, 4>(vec4f(5.0), vec4f(6.0), vec4f(7.0), vec4f(8.0)),
            mat4x4f(vec4f(2.0), vec4f(2.0), vec4f(2.0), vec4f(2.0))),
      Inner(array<vec4f, 4>(vec4f(9.0), vec4f(10.0), vec4f(11.0), vec4f(12.0)),
            mat4x4f(vec4f(3.0), vec4f(3.0), vec4f(3.0), vec4f(3.0)))),
    array<array<f32, 4>, 4>(
      array<f32, 4>(0.5, 1.5, 2.5, 3.5),
      array<f32, 4>(4.5, 5.5, 6.5, 7.5),
      array<f32, 4>(8.5, 9.5, 10.5, 11.5),
      array<f32, 4>(12.5, 13.5, 14.5, 15.5)));

  let i = gid.x % 3u;
  let j = gid.y % 4u;

  o[0] = f0.a[i].v[j].x + f0.a[i].m[j].y + f0.b[i][j];
  o[1] = f.a[i].v[j].x + f.a[i].m[j].y + f.b[i][j];
  o[2] = p0.a[i].v[j].x + p0.a[i].m[j].y + p0.b[i][j];
  o[3] = p.a[i].v[j].x + p.a[i].m[j].y + p.b[i][j];
  o[4] = foo().a[i].v[j].x + foo().a[i].m[j].y + foo().b[i][j];
}
)");

    wgpu::Buffer buffer = CreateBuffer(16);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);
    WaitForAllOperations();
}

// Regression test for crbug.com/581340668 where a function-local array with 32768 elements
// combined with 32768 scalar stores caused a 16-bit store counter in the Arm Mali shader compiler
// to overflow.
TEST_P(ShaderTests, ExcessiveArraySizeWithScalarStores) {
    DAWN_TEST_UNSUPPORTED_IF(HasToggleEnabled("skip_validation"));
    DAWN_TEST_UNSUPPORTED_IF(!device.HasFeature(wgpu::FeatureName::ShaderF16));

    std::string shader;
    shader.reserve(1024 * 1024);
    shader += R"(
enable f16;

@group(0) @binding(0) var<storage, read_write> s : array<u32>;

@compute @workgroup_size(1)
fn main(@builtin(global_invocation_id) gid : vec3u) {
    var local_data : array<f16, 32768>;
)";

    // 16,384 descending odd indices (32767 down to 1):
    for (int i = 32767; i >= 1; i -= 2) {
        shader += "    local_data[" + std::to_string(i) + "] = 1.0h;\n";
    }

    // 16,384 descending even indices (32766 down to 0):
    for (int i = 32766; i >= 0; i -= 2) {
        shader += "    local_data[" + std::to_string(i) + "] = 1.0h;\n";
    }

    shader += R"(
    let idx = gid.x % 32768u;
    s[0] = u32(local_data[idx]);
}
)";

    ASSERT_DEVICE_ERROR(CreateComputePipeline(shader, "main"));
}

// Regression test for crbug.com/589728740 where splitting a multisampled fragment shader with
// @builtin(sample_index) into pixel-rate and sample-rate programs leaves a cross-program call that
// causes a use-of-uninitialized-value in the PowerVR shader compiler's liveness analysis.
TEST_P(ShaderTests, SampleRateSplitLiveness) {
    // Compat mode does not support sample_index.
    DAWN_TEST_UNSUPPORTED_IF(IsCompatibilityMode());

    std::string big;
    for (uint32_t j = 0; j < 4; ++j) {
        big += "  for (var i = 0; i < ub.n; i++) { acc = sin(acc + k + " + std::to_string(j) +
               ".0) + cos(acc * 2.0); if (acc > k) { acc *= 0.5; } }\n";
    }

    std::string ifs;
    for (uint32_t i = 0; i < 50; ++i) {
        ifs += "  if (acc > " + std::to_string(i) + ".0) { acc += 1.0; }\n";
    }

    std::string dots;
    for (uint32_t i = 0; i < 7; ++i) {
        dots += "  acc = dot(vec4f(acc, v, K, 1.0), vec4f(v, K, acc, 2.0));\n";
    }

    std::string shader = R"(
struct U { n: i32 }
@group(0) @binding(0) var<uniform> ub: U;

fn G(k: f32, v: f32) -> f32 { var acc = v;
)" + big + R"(  return acc; }

fn H(k: f32, v: f32) -> f32 { var acc = v;
)" + ifs + R"(  return acc; }

fn F(k: f32, v: f32) -> f32 { var acc = v;
)" + big + R"(  acc += G(k * 3.0, acc);
  return acc; }

fn C(K: f32, v: f32) -> vec2f {
  var acc = v; var x: f32;
  if (v > 0.5) { for (var i = 0; i < ub.n; i++) { acc += sin(acc); } x = 1.0; } else { acc += cos(v * 2.0); x = 2.0; }
)" + dots + R"(  return vec2f(x, acc);
}

struct VO { @builtin(position) pos: vec4f, @location(0) @interpolate(flat) fl: f32 }
@vertex fn vs(@builtin(vertex_index) vi: u32) -> VO {
  let p = vec2f(f32((vi << 1u) & 2u), f32(vi & 2u));
  return VO(vec4f(p * 2.0 - 1.0, 0.0, 1.0), f32(vi));
}

@fragment fn fs(@location(0) @interpolate(flat) fl: f32, @builtin(sample_index) sid: u32) -> @location(0) vec4f {
  var a = 0.0; var b = 0.0;
  let r1 = C(fl, fl + 0.25);
  let r2 = C(fl * 2.0, fl + 0.75);
  a += r1.y + r2.y + r2.x;
  let p = fl + a; let h1 = H(fl, p); let h2 = H(p, fl); let f = F(fl, p); a += f + h1 + h2;
  if (r1.x > 3.0) { a += F(a, fl + a); }
  b += G(a, a + f32(sid));
  b += G(b, a + 1.0 + f32(sid));
  return vec4f(a, b, 0.0, 1.0);
}
)";

    wgpu::ShaderModule module = utils::CreateShaderModule(device, shader.c_str());

    utils::ComboRenderPipelineDescriptor descriptor;
    descriptor.vertex.module = module;
    descriptor.vertex.entryPoint = "vs";
    descriptor.cFragment.module = module;
    descriptor.cFragment.entryPoint = "fs";
    descriptor.cTargets[0].format = wgpu::TextureFormat::RGBA8Unorm;
    descriptor.multisample.count = 4;

    device.CreateRenderPipeline(&descriptor);
    WaitForAllOperations();
}

// Regression test for crbug.com/590811404.
TEST_P(ShaderTests, NestedStructConstructInSwitch) {
    std::string shader = R"(
struct S {
    a : u32,
    b : u32,
    c : u32,
}
struct T {
    x : S,
    y : S,
    z : S,
}
struct In {
    @builtin(global_invocation_id) gid : vec3<u32>,
}

@compute @workgroup_size(1)
fn main(inp : In) {
    var s : S;
    let v = s;
    let k = i32(f32(v.a));
    switch k {
        case 2144158127: {
            let t = S(v.a, v.a, v.a);
            let u = T(t, t, t);
        }
        default: {}
    }
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);
}

// Regression test for crbug.com/588864303 where a deeply nested struct in a storage buffer
// triggers a crash in the PowerVR GLSL compiler when deserializing the intermediate shader on
// first draw.
TEST_P(ShaderTests, DeeplyNestedStorageStruct) {
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersInFragmentStage < 1);

    constexpr uint32_t kDepth = 5;

    std::string shader = "struct S0 { v: vec4f }\n";
    std::string access = "s";
    for (uint32_t i = 1; i <= kDepth; ++i) {
        shader +=
            "struct S" + std::to_string(i) + " { m: array<S" + std::to_string(i - 1) + ", 1> }\n";
        access += ".m[0]";
    }
    access += ".v";

    shader += "@group(0) @binding(0) var<storage, read> s: S" + std::to_string(kDepth) + ";\n";
    shader += R"(
@vertex fn vs() -> @builtin(position) vec4f {
    return vec4f(0.0, 0.0, 0.0, 1.0);
}
@fragment fn fs() -> @location(0) vec4f {
    return )" +
              access +
              R"(;
}
)";

    wgpu::ShaderModule module = utils::CreateShaderModule(device, shader.c_str());

    utils::BasicRenderPass renderPass = utils::CreateBasicRenderPass(device, 1, 1);

    utils::ComboRenderPipelineDescriptor descriptor;
    descriptor.vertex.module = module;
    descriptor.vertex.entryPoint = "vs";
    descriptor.cFragment.module = module;
    descriptor.cFragment.entryPoint = "fs";
    descriptor.cTargets[0].format = renderPass.colorFormat;
    descriptor.primitive.topology = wgpu::PrimitiveTopology::PointList;

    if (HasToggleEnabled("gl_limit_member_key_length")) {
        ASSERT_DEVICE_ERROR(device.CreateRenderPipeline(&descriptor));
        return;
    }

    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&descriptor);

    std::vector<float> color = {1.0f, 0.0f, 0.0f, 1.0f};
    wgpu::Buffer buffer = utils::CreateBufferFromData(
        device, color.data(), color.size() * sizeof(float), wgpu::BufferUsage::Storage);
    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass.renderPassInfo);
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.Draw(1);
    pass.End();

    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_PIXEL_RGBA8_EQ(utils::RGBA8::kRed, renderPass.color, 0, 0);
}

// Regression test for crbug.com/588864303 where a wide nested struct in a storage buffer pushes
// the PowerVR GLSL compiler's serialized member key past its 32-byte truncation limit (while
// staying well below the 96-byte stack overflow threshold exercised by DeeplyNestedStorageStruct),
// triggering a heap out-of-bounds read/type confusion in DeserializeModuleFromGLSLIntermediate.
TEST_P(ShaderTests, NestedWideStorageStruct) {
    DAWN_TEST_UNSUPPORTED_IF(GetSupportedLimits().maxStorageBuffersInFragmentStage < 1);

    // Composite nesting depth is 7 (f32=0, S0=1, array=2, S1=3, array=4, S2=5, array=6, S3=7).
    // PowerVR's key for S1.m is 30 bytes ("bXXXXXXXX.0.10.X.0.10.X.0.2000"), and its array element
    // entry S1.m.X.0 is 34 bytes ("...2000.X.0").
    auto makePadFields = [](uint32_t count) {
        std::string fields;
        for (uint32_t i = 0; i < count; ++i) {
            fields += "p" + std::to_string(i) + ": f32, ";
        }
        return fields;
    };

    constexpr uint32_t kS0Pad = 700;
    constexpr uint32_t kS1Pad = 2000;
    constexpr uint32_t kS2Pad = 10;
    constexpr uint32_t kS3Pad = 10;

    std::string shader = "struct S0 { " + makePadFields(kS0Pad) + "v: f32 }\n";
    shader += "struct S1 { " + makePadFields(kS1Pad) + "m: array<S0, 1> }\n";
    shader += "struct S2 { " + makePadFields(kS2Pad) + "m: array<S1, 1> }\n";
    shader += "struct S3 { " + makePadFields(kS3Pad) + "m: array<S2, 1> }\n";
    shader += R"(
@group(0) @binding(0) var<storage, read> s: S3;
@vertex fn vs() -> @builtin(position) vec4f {
    return vec4f(0.0, 0.0, 0.0, 1.0);
}
@fragment fn fs() -> @location(0) vec4f {
    return vec4f(s.m[0].m[0].m[0].v, 0.0, 0.0, 1.0);
}
)";

    wgpu::ShaderModule module = utils::CreateShaderModule(device, shader.c_str());

    utils::BasicRenderPass renderPass = utils::CreateBasicRenderPass(device, 1, 1);

    utils::ComboRenderPipelineDescriptor descriptor;
    descriptor.vertex.module = module;
    descriptor.vertex.entryPoint = "vs";
    descriptor.cFragment.module = module;
    descriptor.cFragment.entryPoint = "fs";
    descriptor.cTargets[0].format = renderPass.colorFormat;
    descriptor.primitive.topology = wgpu::PrimitiveTopology::PointList;

    if (HasToggleEnabled("gl_limit_member_key_length")) {
        ASSERT_DEVICE_ERROR(device.CreateRenderPipeline(&descriptor));
        return;
    }

    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&descriptor);

    constexpr size_t kNumFloats = kS0Pad + 1 + kS1Pad + kS2Pad + kS3Pad;
    std::vector<float> data(kNumFloats, 0.0f);
    data[kNumFloats - 1] = 1.0f;
    wgpu::Buffer buffer = utils::CreateBufferFromData(
        device, data.data(), data.size() * sizeof(float), wgpu::BufferUsage::Storage);
    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass.renderPassInfo);
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.Draw(1);
    pass.End();

    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_PIXEL_RGBA8_EQ(utils::RGBA8::kRed, renderPass.color, 0, 0);
}

// Regression test for crbug.com/595583409 where a deeply nested struct in a workgroup variable
// triggers a crash in the PowerVR GLSL compiler during deferred optimization recompilation.
TEST_P(ShaderTests, DeeplyNestedWorkgroupStruct) {
    constexpr uint32_t kWorkgroupDepth = 10;
    constexpr uint32_t kFunctionDepth = 8;

    std::string baseShader = "struct S0 { v: vec4u }\n";
    std::string wChain;
    std::string fChain;
    std::string sliceChain;
    for (uint32_t i = 1; i <= kWorkgroupDepth; ++i) {
        baseShader +=
            "struct S" + std::to_string(i) + " { m: array<S" + std::to_string(i - 1) + ", 1> }\n";
        wChain += ".m[0]";
        if (i <= kFunctionDepth) {
            fChain += ".m[0]";
        }
        if (i <= kWorkgroupDepth - kFunctionDepth) {
            sliceChain += ".m[0]";
        }
    }

    baseShader += "var<workgroup> w: S" + std::to_string(kWorkgroupDepth) + ";\n";
    baseShader += "@group(0) @binding(0) var<storage, read_write> outBuf: array<u32, 4>;\n";

    auto makeShader = [&](uint32_t value) {
        return baseShader + R"(
@compute @workgroup_size(1)
fn cs(@builtin(local_invocation_index) lid: u32) {
    var f: S)" +
               std::to_string(kFunctionDepth) + ";\n" + "    if (lid == 0u) {\n" + "        w" +
               wChain + ".v = vec4u(" + std::to_string(value) + "u + lid, 22u, 33u, 44u);\n" +
               "    }\n" + "    workgroupBarrier();\n" + "    f = w" + sliceChain + ";\n" +
               "    outBuf[0] = f" + fChain + ".v.x;\n}\n";
    };

    if (HasToggleEnabled("gl_limit_member_key_length")) {
        wgpu::ComputePipelineDescriptor csDesc;
        csDesc.compute.module = utils::CreateShaderModule(device, makeShader(11u).c_str());
        csDesc.compute.entryPoint = "cs";
        ASSERT_DEVICE_ERROR(device.CreateComputePipeline(&csDesc));
        return;
    }

    wgpu::BufferDescriptor bufDesc;
    bufDesc.size = 16;
    bufDesc.usage = wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc;
    wgpu::Buffer outBuf = device.CreateBuffer(&bufDesc);

    // Compile and dispatch multiple distinct compute pipelines so PowerVR's asynchronous
    // ProgramOptimisationRecompilationTask runs before the test exits.
    for (uint32_t iter = 0; iter < 6; ++iter) {
        wgpu::ComputePipeline pipeline = CreateComputePipeline(makeShader(11u + iter), "cs");

        wgpu::BindGroup bindGroup =
            utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, outBuf}});

        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(1);
        pass.End();

        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);

        EXPECT_BUFFER_U32_EQ(11u + iter, outBuf, 0);
    }
}

// Regression test for crbug.com/591582668: verify a constant store to a struct array member
// inside an unreachable branch does not hit a driver bug on AMD Mesa.
// To repro on AMD Linux (with range analysis enabled), run with:
//   RADV_DEBUG=nocache LD_PRELOAD=libc_malloc_debug.so.0 GLIBC_TUNABLES=glibc.malloc.check=3
TEST_P(ShaderTests, ConstantStoreToStructArrayInUnreachableBranch) {
    // FXC fails with E_FAIL when compiling the large local struct array copy inside the loop.
    DAWN_SUPPRESS_TEST_IF(IsD3D11() || (IsD3D12() && !IsDXC()));

    const char* shader = R"(
struct S {
    a : vec3f,
    v : array<vec4f, 64>,
    b : f32,
}
struct U {
    k : u32,
}
@group(0) @binding(0) var<uniform> u : U;
@group(0) @binding(1) var<storage, read_write> o : vec4f;

@compute @workgroup_size(1)
fn main() {
    for (var i = 0u; i < 64u; i++) {
        if (i == 64u) {
            var s : S;
            s.v[i] = bitcast<vec4f>(vec4u(0x41414141u));
            o = s.v[u.k];
        }
    }
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    wgpu::Buffer uniformBuffer = CreateBuffer(1, wgpu::BufferUsage::Uniform);
    const std::array<float, 4> expected = {1.0f, 2.0f, 3.0f, 4.0f};
    wgpu::Buffer outputBuffer =
        utils::CreateBufferFromData(device, expected.data(), sizeof(expected),
                                    wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc);

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, uniformBuffer}, {1, outputBuffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_BUFFER_FLOAT_RANGE_EQ(expected.data(), outputBuffer, 0, expected.size());
}

// Regression test for crbug.com/592333142.
TEST_P(ShaderTests, PowZeroStepConstantFolding) {
    std::string shader = R"(
@compute @workgroup_size(1)
fn main() {
    let zero = 0i;
    let p = pow(f32(zero), f32(zero));
    let q = pow(f32(zero), 2.0);
    let m = step(p, q);
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);
}
// Regression test for crbug.com/591192563 where a private struct variable initialized with a
// composite containing a zero-initialized mat3x3f triggers a type confusion crash in the PowerVR
// SPIR-V compiler when the struct type is also used in a storage buffer.
TEST_P(ShaderTests, PrivateStructWithNullMatrixInitializer) {
    std::string shader = R"(
struct In {
    a : f32,
    m : mat3x3f,
    v : vec3f,
}

@group(0) @binding(0) var<storage, read_write> si : array<In>;
var<private> P : In = In(1.0, mat3x3f(), vec3f(42.0));

@compute @workgroup_size(1)
fn main(@builtin(workgroup_id) g : vec3u) {
    si[g.x] = P;
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    std::vector<float> initialData(20, -1.0f);
    wgpu::Buffer buffer =
        utils::CreateBufferFromData(device, initialData.data(), initialData.size() * sizeof(float),
                                    wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<float> expectedZero = {0.0f, 0.0f, 0.0f};
    std::vector<float> expectedV = {42.0f, 42.0f, 42.0f};
    EXPECT_BUFFER_FLOAT_EQ(1.0f, buffer, 0);
    EXPECT_BUFFER_FLOAT_RANGE_EQ(expectedZero.data(), buffer, 16, 3);
    EXPECT_BUFFER_FLOAT_RANGE_EQ(expectedZero.data(), buffer, 32, 3);
    EXPECT_BUFFER_FLOAT_RANGE_EQ(expectedZero.data(), buffer, 48, 3);
    EXPECT_BUFFER_FLOAT_RANGE_EQ(expectedV.data(), buffer, 64, 3);
}

// Regression test for crbug.com/589368929 where late vector-element constant propagation on Mali
// produces a boolean PHI with two false inputs, causing CodeGenPrepare to delete the PHI and then
// dereference it when advancing its instruction iterator.
TEST_P(ShaderTests, F16VectorCompareZeroBoolPhi) {
    DAWN_TEST_UNSUPPORTED_IF(!device.HasFeature(wgpu::FeatureName::ShaderF16));

    std::string shader = R"(
enable f16;

struct Inputs {
    choose: u32,
    gate_a: u32,
    gate_b: u32,
    pad: u32,
    a: vec2<f32>,
    b: vec2<f32>,
}

struct Outputs {
    arithmetic_a: vec2<f16>,
    arithmetic_b: vec2<f16>,
    mask_a: vec2<u32>,
    mask_b: vec2<u32>,
    result: u32,
}

@group(0) @binding(0) var<storage, read> inputs: Inputs;
@group(0) @binding(1) var<storage, read_write> outputs: Outputs;

@compute @workgroup_size(1)
fn main(@builtin(global_invocation_id) id: vec3<u32>) {
    var carried: bool;
    if (inputs.choose != 0u) {
        let v = vec2<f16>(1.5h, f16(inputs.a.x + f32(id.x))) +
                vec2<f16>(-1.5h, f16(inputs.a.y + f32(id.y)));
        let c = v < vec2<f16>(0.0h, 2.0h);
        outputs.arithmetic_a = v;
        outputs.mask_a = select(vec2<u32>(0u), vec2<u32>(1u), c);
        if (inputs.gate_a + id.x < 10u) {
            return;
        }
        carried = c.x;
    } else {
        let v = vec2<f16>(2.5h, f16(inputs.b.x + f32(id.y))) -
                vec2<f16>(2.5h, f16(inputs.b.y + f32(id.z)));
        let c = v > vec2<f16>(0.0h, 3.0h);
        outputs.arithmetic_b = v;
        outputs.mask_b = select(vec2<u32>(0u), vec2<u32>(1u), c);
        if (inputs.gate_b + id.z < 20u) {
            return;
        }
        carried = c.x;
    }
    if (carried) {
        outputs.result = 65521u;
    }
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    struct Inputs {
        uint32_t choose;
        uint32_t gate_a;
        uint32_t gate_b;
        uint32_t pad;
        float a[2];
        float b[2];
    };
    static_assert(sizeof(Inputs) == 32);

    Inputs inputs = {1u, 10u, 0u, 0u, {0.5f, 0.5f}, {0.0f, 0.0f}};
    wgpu::Buffer inputBuffer =
        utils::CreateBufferFromData(device, &inputs, sizeof(inputs), wgpu::BufferUsage::Storage);
    wgpu::Buffer outputBuffer = CreateBuffer(8);

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, inputBuffer}, {1, outputBuffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<uint32_t> expected = {0u, 1u, 0u, 0u, 0u};
    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), outputBuffer, 2 * sizeof(uint32_t),
                               expected.size());
}

// Regression test for crbug.com/589368929: negated early return on a zero boolean PHI.
TEST_P(ShaderTests, F16VectorCompareZeroBoolPhi_NegatedEarlyReturn) {
    DAWN_TEST_UNSUPPORTED_IF(!device.HasFeature(wgpu::FeatureName::ShaderF16));

    std::string shader = R"(
enable f16;

struct Inputs {
    choose: u32,
    gate_a: u32,
    gate_b: u32,
    pad: u32,
    a: vec2<f32>,
    b: vec2<f32>,
}

struct Outputs {
    arithmetic_a: vec2<f16>,
    arithmetic_b: vec2<f16>,
    mask_a: vec2<u32>,
    mask_b: vec2<u32>,
    result: u32,
}

@group(0) @binding(0) var<storage, read> inputs: Inputs;
@group(0) @binding(1) var<storage, read_write> outputs: Outputs;

@compute @workgroup_size(1)
fn main(@builtin(global_invocation_id) id: vec3<u32>) {
    var carried: bool;
    if (inputs.choose != 0u) {
        let v = vec2<f16>(1.5h, f16(inputs.a.x + f32(id.x))) +
                vec2<f16>(-1.5h, f16(inputs.a.y + f32(id.y)));
        let c = v < vec2<f16>(0.0h, 2.0h);
        outputs.arithmetic_a = v;
        outputs.mask_a = select(vec2<u32>(0u), vec2<u32>(1u), c);
        if (inputs.gate_a + id.x < 10u) {
            return;
        }
        carried = c.x;
    } else {
        let v = vec2<f16>(2.5h, f16(inputs.b.x + f32(id.y))) -
                vec2<f16>(2.5h, f16(inputs.b.y + f32(id.z)));
        let c = v > vec2<f16>(0.0h, 3.0h);
        outputs.arithmetic_b = v;
        outputs.mask_b = select(vec2<u32>(0u), vec2<u32>(1u), c);
        if (inputs.gate_b + id.z < 20u) {
            return;
        }
        carried = c.x;
    }
    if (!carried) {
        return;
    }
    outputs.result = 65521u;
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    struct Inputs {
        uint32_t choose;
        uint32_t gate_a;
        uint32_t gate_b;
        uint32_t pad;
        float a[2];
        float b[2];
    };
    static_assert(sizeof(Inputs) == 32);

    Inputs inputs = {1u, 10u, 0u, 0u, {0.5f, 0.5f}, {0.0f, 0.0f}};
    wgpu::Buffer inputBuffer =
        utils::CreateBufferFromData(device, &inputs, sizeof(inputs), wgpu::BufferUsage::Storage);
    wgpu::Buffer outputBuffer = CreateBuffer(8);

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, inputBuffer}, {1, outputBuffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<uint32_t> expected = {0u, 1u, 0u, 0u, 0u};
    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), outputBuffer, 2 * sizeof(uint32_t),
                               expected.size());
}

// Regression test for crbug.com/589368929: zero u32 PHI feeding an `if`.
TEST_P(ShaderTests, F16VectorCompareZeroU32Phi) {
    DAWN_TEST_UNSUPPORTED_IF(!device.HasFeature(wgpu::FeatureName::ShaderF16));

    std::string shader = R"(
enable f16;

struct Inputs {
    choose: u32,
    gate_a: u32,
    gate_b: u32,
    pad: u32,
    a: vec2<f32>,
    b: vec2<f32>,
}

struct Outputs {
    arithmetic_a: vec2<f16>,
    arithmetic_b: vec2<f16>,
    mask_a: vec2<u32>,
    mask_b: vec2<u32>,
    result: u32,
}

@group(0) @binding(0) var<storage, read> inputs: Inputs;
@group(0) @binding(1) var<storage, read_write> outputs: Outputs;

@compute @workgroup_size(1)
fn main(@builtin(global_invocation_id) id: vec3<u32>) {
    var carried: u32;
    if (inputs.choose != 0u) {
        let v = vec2<f16>(1.5h, f16(inputs.a.x + f32(id.x))) +
                vec2<f16>(-1.5h, f16(inputs.a.y + f32(id.y)));
        let c = v < vec2<f16>(0.0h, 2.0h);
        outputs.arithmetic_a = v;
        outputs.mask_a = select(vec2<u32>(0u), vec2<u32>(1u), c);
        if (inputs.gate_a + id.x < 10u) {
            return;
        }
        carried = u32(c.x);
    } else {
        let v = vec2<f16>(2.5h, f16(inputs.b.x + f32(id.y))) -
                vec2<f16>(2.5h, f16(inputs.b.y + f32(id.z)));
        let c = v > vec2<f16>(0.0h, 3.0h);
        outputs.arithmetic_b = v;
        outputs.mask_b = select(vec2<u32>(0u), vec2<u32>(1u), c);
        if (inputs.gate_b + id.z < 20u) {
            return;
        }
        carried = u32(c.x);
    }
    if (carried != 0u) {
        outputs.result = 65521u;
    }
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    struct Inputs {
        uint32_t choose;
        uint32_t gate_a;
        uint32_t gate_b;
        uint32_t pad;
        float a[2];
        float b[2];
    };
    static_assert(sizeof(Inputs) == 32);

    Inputs inputs = {1u, 10u, 0u, 0u, {0.5f, 0.5f}, {0.0f, 0.0f}};
    wgpu::Buffer inputBuffer =
        utils::CreateBufferFromData(device, &inputs, sizeof(inputs), wgpu::BufferUsage::Storage);
    wgpu::Buffer outputBuffer = CreateBuffer(8);

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, inputBuffer}, {1, outputBuffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<uint32_t> expected = {0u, 1u, 0u, 0u, 0u};
    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), outputBuffer, 2 * sizeof(uint32_t),
                               expected.size());
}

// Regression test for crbug.com/589368929: zero u32 PHI feeding a `switch`.
TEST_P(ShaderTests, F16VectorCompareZeroU32Phi_Switch) {
    DAWN_TEST_UNSUPPORTED_IF(!device.HasFeature(wgpu::FeatureName::ShaderF16));

    std::string shader = R"(
enable f16;

struct Inputs {
    choose: u32,
    gate_a: u32,
    gate_b: u32,
    pad: u32,
    a: vec2<f32>,
    b: vec2<f32>,
}

struct Outputs {
    arithmetic_a: vec2<f16>,
    arithmetic_b: vec2<f16>,
    mask_a: vec2<u32>,
    mask_b: vec2<u32>,
    result: u32,
}

@group(0) @binding(0) var<storage, read> inputs: Inputs;
@group(0) @binding(1) var<storage, read_write> outputs: Outputs;

@compute @workgroup_size(1)
fn main(@builtin(global_invocation_id) id: vec3<u32>) {
    var carried: u32;
    if (inputs.choose != 0u) {
        let v = vec2<f16>(1.5h, f16(inputs.a.x + f32(id.x))) +
                vec2<f16>(-1.5h, f16(inputs.a.y + f32(id.y)));
        let c = v < vec2<f16>(0.0h, 2.0h);
        outputs.arithmetic_a = v;
        outputs.mask_a = select(vec2<u32>(0u), vec2<u32>(1u), c);
        if (inputs.gate_a + id.x < 10u) {
            return;
        }
        carried = u32(c.x);
    } else {
        let v = vec2<f16>(2.5h, f16(inputs.b.x + f32(id.y))) -
                vec2<f16>(2.5h, f16(inputs.b.y + f32(id.z)));
        let c = v > vec2<f16>(0.0h, 3.0h);
        outputs.arithmetic_b = v;
        outputs.mask_b = select(vec2<u32>(0u), vec2<u32>(1u), c);
        if (inputs.gate_b + id.z < 20u) {
            return;
        }
        carried = u32(c.x);
    }
    switch (carried) {
        case 0u: {}
        default: {
            outputs.result = 65521u;
        }
    }
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    struct Inputs {
        uint32_t choose;
        uint32_t gate_a;
        uint32_t gate_b;
        uint32_t pad;
        float a[2];
        float b[2];
    };
    static_assert(sizeof(Inputs) == 32);

    Inputs inputs = {1u, 10u, 0u, 0u, {0.5f, 0.5f}, {0.0f, 0.0f}};
    wgpu::Buffer inputBuffer =
        utils::CreateBufferFromData(device, &inputs, sizeof(inputs), wgpu::BufferUsage::Storage);
    wgpu::Buffer outputBuffer = CreateBuffer(8);

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, inputBuffer}, {1, outputBuffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<uint32_t> expected = {0u, 1u, 0u, 0u, 0u};
    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), outputBuffer, 2 * sizeof(uint32_t),
                               expected.size());
}

// Regression test for crbug.com/593056791: large straight-line basic block with repeated stores.
TEST_P(ShaderTests, LargeStraightLineRepeatedStores) {
    std::ostringstream wgsl;
    wgsl << R"(
@group(0) @binding(0) var<storage, read_write> out : array<f32, 1024>;
@group(0) @binding(1) var<storage, read> fb : array<vec4f, 1024>;

@compute @workgroup_size(1)
fn main(@builtin(global_invocation_id) g : vec3u) {
    let k = g.x & 255u;
    var lx = 0.0;
)";
    for (uint32_t i = 0; i < 700; ++i) {
        wgsl << "    { let a = fb[k + " << i << "u]; "
             << "let t0 = a * a + vec4f(4.0, 4.0, 9.0, 1.0); "
             << "let t1 = sqrt(abs(t0)) * 0.5; "
             << "let s = t1.x + t1.y * t1.z - t1.w; "
             << "out[k + " << i << "u] = s; lx = s; }\n";
    }
    wgsl << "    out[700u] = lx;\n}\n";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(wgsl.str(), "main");

    std::vector<float> zeroInput(size_t{1024} * 4, 0.0f);
    wgpu::Buffer inputBuffer = utils::CreateBufferFromData(
        device, zeroInput.data(), zeroInput.size() * sizeof(float), wgpu::BufferUsage::Storage);
    wgpu::Buffer outputBuffer = CreateBuffer(1024);

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, outputBuffer}, {1, inputBuffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    const float expected = 2.0f;
    EXPECT_BUFFER_FLOAT_RANGE_TOLERANCE_EQ(&expected, outputBuffer, uint64_t{700} * sizeof(float),
                                           1, 1e-4f);
}

// Regression test for crbug.com/594316115 where a switch with an unreachable default and duplicate
// case bodies triggers an out-of-bounds read/write in the PowerVR USC compiler during
// PreExecPredSwitchConversionBP.
TEST_P(ShaderTests, SwitchUnreachableDefaultDuplicateCases) {
    std::string shader = R"(
@group(0) @binding(0) var<storage, read_write> sb : array<u32, 16>;

@compute @workgroup_size(1)
fn main() {
    var acc = 0u;
    switch (sb[0] & 1u) { case 0u: { acc += sb[8]; } case 1u: { acc += 2u; } default: { acc += 1u; } }
    switch (sb[1] & 1u) { case 0u: { acc += sb[9]; } case 1u: { acc += 2u; } default: { acc += 1u; } }
    switch (sb[2] & 1u) { case 0u: { acc += sb[10]; } case 1u: { acc += 2u; } default: { acc += 1u; } }
    switch (sb[3] & 1u) { case 0u: { acc += sb[11]; } case 1u: { acc += 2u; } default: { acc += 1u; } }
    switch (sb[4] & 1u) { case 0u: { acc += sb[12]; } case 1u: { acc += 2u; } default: { acc += 1u; } }
    switch (sb[5] & 1u) { case 0u: { acc += sb[13]; } case 1u: { acc += 2u; } default: { acc += 1u; } }
    var q = 0u;
    switch (sb[0] & 3u) {
        case 0u: { q = 4u; }
        case 1u, 2u: { q = sb[15]; }
        case 3u: { q = 2u; }
        default: { q = 1u; }
    }
    sb[0] = acc + q;
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    std::vector<uint32_t> initialData = {3, 1, 0, 1, 0, 1, 0, 0, 10, 20, 30, 40, 50, 60, 0, 70};
    wgpu::Buffer buffer = CreateBuffer(initialData);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_EQ(90u, buffer, 0);
}

// Regression test for crbug.com/594317280.
TEST_P(ShaderTests, BoolVecConstructWithMixedComponents) {
    wgpu::ShaderModule module = utils::CreateShaderModule(device, R"(
@vertex
fn vs() -> @builtin(position) vec4f {
    return vec4f(0.0, 0.0, 0.0, 1.0);
}

@fragment
fn fs(@builtin(position) pos: vec4f) -> @location(0) vec4f {
    let c = pos.w != 0.0;
    let b = select(vec2<bool>(pos.x != 0.0), vec2<bool>(pos.y != 0.0, true), c);
    return vec4f(f32(b.x), f32(b.y), 0.0, 1.0);
}
)");

    utils::BasicRenderPass renderPass = utils::CreateBasicRenderPass(device, 1, 1);

    utils::ComboRenderPipelineDescriptor descriptor;
    descriptor.vertex.module = module;
    descriptor.cFragment.module = module;
    descriptor.cTargets[0].format = renderPass.colorFormat;
    descriptor.primitive.topology = wgpu::PrimitiveTopology::PointList;
    wgpu::RenderPipeline pipeline = device.CreateRenderPipeline(&descriptor);

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass.renderPassInfo);
    pass.SetPipeline(pipeline);
    pass.Draw(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_PIXEL_RGBA8_EQ(utils::RGBA8::kYellow, renderPass.color, 0, 0);
}

// Regression test for crbug.com/593271721.
TEST_P(ShaderTests, ConstArrayLocalCopyModifyInLoop) {
    // Metal shader compiler encounters an internal error on Mac AMD.
    DAWN_SUPPRESS_TEST_IF(IsMetal() && IsAMD());

    std::ostringstream ss;
    ss << "@group(0) @binding(0) var<storage, read_write> out : array<f32>;\n";
    ss << "const CS = array<vec4f, 64>(";
    for (uint32_t i = 0; i < 64; ++i) {
        if (i > 0) {
            ss << ", ";
        }
        ss << "vec4f(" << i << ".0, 1.0, 2.0, " << i << ".0 * 0.5)";
    }
    ss << ");\n";
    ss << R"(
fn pick(a : array<vec4f, 64>, k : u32) -> f32 {
  return a[(k + 1u) % 64u].w + a[k % 64u].w;
}
@compute @workgroup_size(64) fn main(@builtin(local_invocation_index) li : u32) {
  var acc = 0.0;
  var t = CS;
  acc += pick(t, li);
  for (var j = 0u; j < 4u; j++) { t[(j * 5u + li) % 64u] = t[(j + li) % 64u]; }
  acc += t[63u].w;
  out[li] = acc;
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(ss.str(), "main");

    constexpr uint32_t kWorkgroupSize = 64;
    wgpu::Buffer outputBuffer = CreateBuffer(kWorkgroupSize);
    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, outputBuffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<float> expected(kWorkgroupSize);
    for (uint32_t li = 0; li < kWorkgroupSize; ++li) {
        std::array<float, 64> t{};
        for (uint32_t i = 0; i < 64; ++i) {
            t[i] = static_cast<float>(i) * 0.5f;
        }
        float acc = t[(li + 1u) % 64u] + t[li % 64u];
        for (uint32_t j = 0; j < 4; ++j) {
            t[(j * 5u + li) % 64u] = t[(j + li) % 64u];
        }
        acc += t[63u];
        expected[li] = acc;
    }
    EXPECT_BUFFER_FLOAT_RANGE_EQ(expected.data(), outputBuffer, 0, expected.size());
}

// Regression test for crbug.com/583537642 which is caused by a bug in DXC. See DXC issue:
// https://github.com/microsoft/DirectXShaderCompiler/issues/9199
TEST_P(ShaderTests, StorageBufferAccessInNestedLoops) {
    std::string shader = R"(
@group(0) @binding(0) var<storage, read_write> buf : array<f32>;
@compute @workgroup_size(1)
fn main() {
  var acc = 0.0;
  for (var i = 0u; i < 2u; i++) {
    for (var j = 0u; j < 2u; j++) {
      if (buf[j] < 0.0) {
        break;
      }
      acc = buf[j];
    }
    if (buf[i] > 5.0) {
      break;
    }
  }
  buf[0] = acc;
}
)";
    // TODO(583537642): expect success on DXC once the bug is fixed.
    if (IsD3D12() && IsDXC()) {
        ASSERT_DEVICE_ERROR_MSG(CreateComputePipeline(shader, "main"),
                                testing::HasSubstr("DXC compile failed with error: E_FAIL"));
    } else {
        CreateComputePipeline(shader, "main");
    }
}

// Regression test for crbug.com/600081564: pipeline creation fails on Adreno 8xx when a struct that
// contains a struct is loaded from a storage buffer and passed to a function.
TEST_P(ShaderTests, StorageStructPassedByValueNested) {
    wgpu::ComputePipeline pipeline = CreateComputePipeline(R"(
struct Petal {
  middle: f32,
  halfWidth: f32,
  halfLength: f32,
  soft: f32,
  tip: f32,
}

struct Drawing {
  color: vec3f,
  kind: f32,
  center: vec2f,
  pointing: vec2f,
  size: f32,
  count: f32,
  extra: f32,
  petal: Petal,
}

@group(0) @binding(0) var<storage, read> drawings: array<Drawing>;
@group(0) @binding(1) var<storage, read_write> result: array<f32>;

fn smoothMin(a: f32, b: f32, k: f32) -> f32 {
  let h = saturate(0.5 + 0.5 * (a - b) / max(k, 1e-4));
  return mix(a, b, h) - k * h * (1.0 - h);
}

fn smoothMax(a: f32, b: f32, k: f32) -> f32 {
  return -smoothMin(-a, -b, k);
}

fn nextCopy(p: vec2f, count: f32) -> vec2f {
  let c = cos(6.283185307179586 / count);
  let s = sin(6.283185307179586 / count);
  return vec2f(c * p.x - s * p.y, s * p.x + c * p.y);
}

fn lens(p: vec2f, middle: f32, halfWidth: f32, halfLength: f32, soft: f32) -> f32 {
  let radius = 0.5 * (halfLength * halfLength / halfWidth + halfWidth);
  let off = vec2f(radius - halfWidth, 0.0);
  let q = p - vec2f(0.0, middle);
  return smoothMax(length(q + off), length(q - off), soft) - radius;
}

fn petalAt(p: vec2f, petal: Petal) -> f32 {
  let body = lens(p, petal.middle, petal.halfWidth, petal.halfLength, petal.soft);
  if (petal.tip == 0.0) {
    return body;
  }
  let tip = lens(p, petal.middle, 0.6 * petal.halfWidth, petal.halfLength + petal.tip, 0.0);
  return smoothMin(body, tip, 0.5 * petal.halfWidth);
}

fn shape(d: Drawing, p: vec2f) -> f32 {
  switch u32(d.kind) {
    case 1u: {
      return petalAt(p, d.petal);
    }
    case 2u: {
      return max(petalAt(p, d.petal), petalAt(nextCopy(p, d.count), d.petal));
    }
    default: {
      return length(p) - 1.0;
    }
  }
}

@compute @workgroup_size(1)
fn main() {
  for (var i = 0u; i < arrayLength(&drawings); i++) {
    let d = drawings[i];
    result[i] = shape(d, d.center);
  }
}
)",
                                                           "main");

    // color, kind, center, pointing, size, count, extra, then the petal:
    // middle, halfWidth, halfLength, soft, tip.
    const std::vector<float> drawings = {
        0, 0, 0, 1, 0, 0.5, 0, -1, 1, 8, 0, 0.5, 0.24, 0.42, 0, 0,     // petal, no tip
        0, 0, 0, 1, 0, 0.5, 0, -1, 1, 8, 0, 0.5, 0.24, 0.42, 0, 0.08,  // petal, with a tip
        0, 0, 0, 2, 0, 0.5, 0, -1, 1, 8, 0, 0.5, 0.24, 0.42, 0, 0.08,  // overlap
        0, 0, 0, 0, 3, 4,   0, -1, 1, 8, 0, 0.5, 0.24, 0.42, 0, 0,     // disc
    };
    wgpu::Buffer input = utils::CreateBufferFromData(
        device, drawings.data(), drawings.size() * sizeof(float), wgpu::BufferUsage::Storage);
    wgpu::Buffer output = CreateBuffer(4);
    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, input}, {1, output}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    const std::array<float, 4> expected = {-0.24f, -0.2412f, 0.128964f, 4.0f};
    EXPECT_BUFFER_FLOAT_RANGE_TOLERANCE_EQ(expected.data(), output, 0, expected.size(), 1e-3f);
}

// Regression test for crbug.com/600081564: Adreno 8xx ignores the layout of structs and arrays that
// are loaded from a storage buffer and passed to a function, and reads the wrong members.
TEST_P(ShaderTests, StorageStructPassedByValueLayout) {
    wgpu::ComputePipeline pipeline = CreateComputePipeline(R"(
struct Packed {
  a: vec3f,
  b: f32,
  c: vec2f,
  d: f32,
  e: f32,
}

struct Padded {
  @size(16) a: f32,
  b: f32,
  @align(16) c: f32,
}

struct Input {
  packed: Packed,
  padded: Padded,
  elements: array<Packed, 2>,
}

@group(0) @binding(0) var<storage, read> input: Input;
@group(0) @binding(1) var<storage, read_write> result: array<vec4f, 3>;

fn readPacked(p: Packed) -> vec4f {
  return vec4f(p.b, p.c.x, p.d, p.e);
}

fn readPadded(p: Padded) -> vec4f {
  return vec4f(p.a, p.b, p.c, 0);
}

fn readElements(e: array<Packed, 2>) -> vec4f {
  return vec4f(e[0].b, e[0].e, e[1].a.x, e[1].b);
}

@compute @workgroup_size(1)
fn main() {
  result[0] = readPacked(input.packed);
  result[1] = readPadded(input.padded);
  result[2] = readElements(input.elements);
}
)",
                                                           "main");

    // Each float is its own index.
    std::vector<float> data(36);
    std::iota(data.begin(), data.end(), 0.0f);
    wgpu::Buffer input = utils::CreateBufferFromData(
        device, data.data(), data.size() * sizeof(float), wgpu::BufferUsage::Storage);
    wgpu::Buffer output = CreateBuffer(12);
    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, input}, {1, output}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    const std::array<float, 12> expected = {3, 4, 6, 7, 8, 12, 16, 0, 23, 27, 28, 31};
    EXPECT_BUFFER_FLOAT_RANGE_EQ(expected.data(), output, 0, expected.size());
}

// Regression test for crbug.com/595106524: dead loop with nested switches in a large shader.
TEST_P(ShaderTests, DeadLoopNestedSwitchLargeShader) {
    std::ostringstream wgsl;
    wgsl << R"(
@group(0) @binding(0) var<storage, read_write> o : array<i32, 16>;
var<private> pa : array<i32, 16>;

fn pad(v: i32) -> i32 {
    var p = v;
)";
    for (int k = 0; k < 1100; ++k) {
        wgsl << "    if (p > " << (k + 7) << ") { p = p + " << (k + 3) << "; }\n";
    }
    wgsl << R"(    return p;
}

@compute @workgroup_size(1)
fn main(@builtin(global_invocation_id) g: vec3u) {
    o[5] = pad(o[6]);
    let a = o[2];
    let b = o[3];
    let c = o[4];
    var acc: i32 = 0;
    var t: i32 = 0;
    var s: i32 = a;
    for (var i: i32 = 0; i < 2; i++) {
        switch (b) {
            case 10: {
                let p = (a + i) > 15;
                if (p) {
                    t += 3;
                }
                switch (b) {
                    case 10: { acc += 2; }
                    case 12: { t = 16; }
                    case 5: { t = 9; }
                    default: {
                        if (p) {
                            acc += t;
                        }
                    }
                }
            }
            case 3: { t = 2; }
            case 7: { t = 5; }
            default: { t = 1; }
        }
    }
    pa[c & 15] = a;
    var u: i32 = 0;
    if (c > 5) {
        u = pa[b & 15];
    }
    s += pa[b & 15] ^ u;
    for (var j: i32 = 0; j < 4; j++) {
        s = s * 3 + o[j + 8];
    }
    o[1] = s;
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(wgsl.str(), "main");

    std::vector<uint32_t> initialData(16, 0u);
    initialData[2] = 1u;  // a = 1
    initialData[8] = 2u;
    wgpu::Buffer buffer = CreateBuffer(initialData);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_EQ(216u, buffer, sizeof(uint32_t));
}

// Regression test for crbug.com/592786300 where Mali's fold_combiners optimization selects a
// converted f16 vector constant without checking its conversion, copying raw f16 bits at f32
// lane width instead of converting to f32.
TEST_P(ShaderTests, VectorCombineConvertedF16Constant) {
    DAWN_TEST_UNSUPPORTED_IF(!device.HasFeature(wgpu::FeatureName::ShaderF16));

    std::string shader = R"(
enable f16;

struct B {
    h : vec4<f16>,
    u : vec4<u32>,
    r : vec4<f32>,
}

@group(0) @binding(0) var<storage, read_write> b : B;

@compute @workgroup_size(1)
fn main() {
    var v : vec4<f16> = vec4<f16>(1.0h, 2.0h, 3.0h, 4.0h);
    v.x = b.h.x;
    let e = vec2<f32>(v.xy);
    let m = select(vec4<f32>(10.0, 11.0, 12.0, 13.0), vec4<f32>(20.0, 21.0, 22.0, 23.0),
                   b.u > vec4<u32>(5u));
    b.r = vec4<f32>(e, m.z, 77.0);
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    struct BufferData {
        uint16_t h[4];
        uint16_t pad[4];
        uint32_t u[4];
        float r[4];
    };
    static_assert(sizeof(BufferData) == 48);
    static_assert(offsetof(BufferData, u) == 16);
    static_assert(offsetof(BufferData, r) == 32);

    BufferData init = {};
    init.h[0] = 0x3E00;  // 1.5h
    init.u[0] = 9u;
    init.u[1] = 9u;
    init.u[2] = 9u;
    init.u[3] = 9u;

    wgpu::Buffer buffer = utils::CreateBufferFromData(
        device, &init, sizeof(init), wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<float> expected = {1.5f, 2.0f, 22.0f, 77.0f};
    EXPECT_BUFFER_FLOAT_RANGE_EQ(expected.data(), buffer, offsetof(BufferData, r), expected.size());
}

// Regression test for crbug.com/592786300: converted i32 vector constant in Mali's
// fold_combiners optimization drops the i32-to-f32 conversion.
TEST_P(ShaderTests, VectorCombineConvertedI32Constant) {
    std::string shader = R"(
struct B {
    i : vec4<i32>,
    u : vec4<u32>,
    r : vec4<f32>,
}

@group(0) @binding(0) var<storage, read_write> b : B;

@compute @workgroup_size(1)
fn main() {
    var v : vec4<i32> = vec4<i32>(1, 2, 3, 4);
    v.x = b.i.x;
    let e = vec2<f32>(v.xz);
    let m = select(vec4<f32>(10.0, 11.0, 12.0, 13.0), vec4<f32>(20.0, 21.0, 22.0, 23.0),
                   b.u > vec4<u32>(5u));
    b.r = vec4<f32>(e, m.z, 77.0);
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    struct BufferData {
        int32_t i[4];
        uint32_t u[4];
        float r[4];
    };
    static_assert(sizeof(BufferData) == 48);
    static_assert(offsetof(BufferData, u) == 16);
    static_assert(offsetof(BufferData, r) == 32);

    BufferData init = {};
    init.i[0] = 7;
    init.u[0] = 9u;
    init.u[1] = 9u;
    init.u[2] = 9u;
    init.u[3] = 9u;

    wgpu::Buffer buffer = utils::CreateBufferFromData(
        device, &init, sizeof(init), wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<float> expected = {7.0f, 3.0f, 22.0f, 77.0f};
    EXPECT_BUFFER_FLOAT_RANGE_EQ(expected.data(), buffer, offsetof(BufferData, r), expected.size());
}

// Regression test for crbug.com/592786300: in GLES, bitCount() has fixed lowp precision (16-bit
// lanes in Mali's GLSL frontend). Constructing a vector inline from bitCount() and untyped literals
// stays 16-bit, so combining its swizzled lanes into a highp vec4 introduces an implicit widening
// conversion that hits Mali's fold_combiners OOB read.
TEST_P(ShaderTests, VectorCombineConvertedCountOneBits) {
    std::string shader = R"(
struct B {
    i : vec4<i32>,
    u : vec4<u32>,
    r_xy : vec4<i32>,
    r_xz : vec4<i32>,
    r_xw : vec4<i32>,
}

@group(0) @binding(0) var<storage, read_write> b : B;

@compute @workgroup_size(1)
fn main() {
    let m = select(vec4<i32>(10, 11, 12, 13), vec4<i32>(20, 21, 22, 23),
                   b.u > vec4<u32>(5u));
    b.r_xy = vec4<i32>(vec4<i32>(countOneBits(b.i.x), 2, 3, 4).xy, m.z, 77);
    b.r_xz = vec4<i32>(vec4<i32>(countOneBits(b.i.x), 2, 3, 4).xz, m.z, 77);
    b.r_xw = vec4<i32>(vec4<i32>(countOneBits(b.i.x), 2, 3, 4).xw, m.z, 77);
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    struct BufferData {
        int32_t i[4];
        uint32_t u[4];
        int32_t r_xy[4];
        int32_t r_xz[4];
        int32_t r_xw[4];
    };
    static_assert(sizeof(BufferData) == 80);
    static_assert(offsetof(BufferData, u) == 16);
    static_assert(offsetof(BufferData, r_xy) == 32);
    static_assert(offsetof(BufferData, r_xz) == 48);
    static_assert(offsetof(BufferData, r_xw) == 64);

    BufferData init = {};
    init.i[0] = 7;  // countOneBits(7) == 3
    init.u[0] = 9u;
    init.u[1] = 9u;
    init.u[2] = 9u;
    init.u[3] = 9u;

    wgpu::Buffer buffer = utils::CreateBufferFromData(
        device, &init, sizeof(init), wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<int32_t> expectedXY = {3, 2, 22, 77};
    std::vector<int32_t> expectedXZ = {3, 3, 22, 77};
    std::vector<int32_t> expectedXW = {3, 4, 22, 77};
    EXPECT_BUFFER_U32_RANGE_EQ(reinterpret_cast<const uint32_t*>(expectedXY.data()), buffer,
                               offsetof(BufferData, r_xy), expectedXY.size());
    EXPECT_BUFFER_U32_RANGE_EQ(reinterpret_cast<const uint32_t*>(expectedXZ.data()), buffer,
                               offsetof(BufferData, r_xz), expectedXZ.size());
    EXPECT_BUFFER_U32_RANGE_EQ(reinterpret_cast<const uint32_t*>(expectedXW.data()), buffer,
                               offsetof(BufferData, r_xw), expectedXW.size());
}

// Regression test for crbug.com/592786300: lanes z and w of a converted vec4<f16> constant read
// past the 8-byte constant data in Mali's fold_combiners optimization.
TEST_P(ShaderTests, VectorCombineConvertedF16Constant_OutOfBounds) {
    DAWN_TEST_UNSUPPORTED_IF(!device.HasFeature(wgpu::FeatureName::ShaderF16));

    constexpr uint32_t kGroups = 11;
    constexpr uint32_t kBase = 17;

    std::string shader = R"(
enable f16;
struct B {
    h : vec4<f16>,
    u : vec4<u32>,
    r : array<vec4<f32>, 11>,
    s : array<vec4<f32>, 11>,
    n : f32,
}
@group(0) @binding(0) var<storage, read_write> b : B;
@compute @workgroup_size(1) fn main() {
    b.n = b.n * 1.5 + 1.25;
    b.n = b.n + 1.125;
    b.n = b.n + 2.125;
    b.h = b.h + vec4<f16>(1.0h, 1.0h, 2.0h, 3.0h);
    b.h = b.h + vec4<f16>(2.0h, 1.0h, 2.0h, 3.0h);
    b.u = b.u + vec4<u32>(1u, 1u, 2u, 3u);
    b.u = b.u + vec4<u32>(2u, 1u, 2u, 3u);
    b.u = b.u + vec4<u32>(3u, 1u, 2u, 3u);
    b.n = b.n * b.n;
    b.n = b.n * b.n;
    b.n = b.n * b.n;
    let m = select(vec4<f32>(10.0, 11.0, 12.0, 13.0), vec4<f32>(20.0, 21.0, 22.0, 23.0),
                   b.u > vec4<u32>(5u));
)";

    for (uint32_t g = 0; g < kGroups; ++g) {
        std::string gs = std::to_string(g);
        for (uint32_t k = 0; k < 2; ++k) {
            std::string jname = "j" + gs + "_" + std::to_string(k);
            shader += "    var " + jname + " : vec4<f16> = vec4<f16>(" + std::to_string(k + 1) +
                      ".0h, " + std::to_string(g + 1) + ".0h, 5.0h, 6.0h);\n";
            shader += "    b.h = b.h + (" + jname + " + " + jname + ");\n";
        }
        uint32_t cBase = kBase + 4 * g;
        shader += "    var k" + gs + " : vec4<f16> = vec4<f16>(" + std::to_string(cBase + 1) +
                  ".0h, " + std::to_string(cBase + 2) + ".0h, " + std::to_string(cBase + 3) +
                  ".0h, " + std::to_string(cBase + 4) + ".0h);\n";
        shader += "    var v" + gs + " : vec4<f16> = k" + gs + " + k" + gs + ";\n";
        shader += "    v" + gs + ".x = b.h.x;\n";
        shader += "    b.r[" + gs + "] = vec4<f32>(vec2<f32>(v" + gs + ".xz), m.z, 77.0);\n";
        shader += "    b.s[" + gs + "] = vec4<f32>(vec2<f32>(v" + gs + ".xw), m.w, 78.0);\n";
    }
    shader += R"(    b.n = 100000.0;
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    struct BufferData {
        uint16_t h[4];
        uint16_t pad[4];
        uint32_t u[4];
        float r[kGroups][4];
        float s[kGroups][4];
        float n;
        uint32_t tailPad[3];
    };
    static_assert(sizeof(BufferData) == 48 + 32 * kGroups);
    static_assert(offsetof(BufferData, u) == 16);
    static_assert(offsetof(BufferData, r) == 32);
    static_assert(offsetof(BufferData, s) == 32 + 16 * kGroups);

    BufferData init = {};
    init.h[0] = 0x3E00;  // 1.5h
    init.u[0] = 9u;
    init.u[1] = 9u;
    init.u[2] = 9u;
    init.u[3] = 9u;

    wgpu::Buffer buffer = utils::CreateBufferFromData(
        device, &init, sizeof(init), wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<float> expectedR;
    std::vector<float> expectedS;
    expectedR.reserve(kGroups * 4);
    expectedS.reserve(kGroups * 4);
    for (uint32_t g = 0; g < kGroups; ++g) {
        float hx = 4.5f + 6.0f * static_cast<float>(g + 1);
        uint32_t cBase = kBase + 4 * g;
        expectedR.push_back(hx);
        expectedR.push_back(static_cast<float>(2 * (cBase + 3)));
        expectedR.push_back(22.0f);
        expectedR.push_back(77.0f);

        expectedS.push_back(hx);
        expectedS.push_back(static_cast<float>(2 * (cBase + 4)));
        expectedS.push_back(23.0f);
        expectedS.push_back(78.0f);
    }

    EXPECT_BUFFER_FLOAT_RANGE_EQ(expectedR.data(), buffer, offsetof(BufferData, r),
                                 expectedR.size());
    EXPECT_BUFFER_FLOAT_RANGE_EQ(expectedS.data(), buffer, offsetof(BufferData, s),
                                 expectedS.size());
}

// Regression test for crbug.com/592786300: unpack2x16float(bitcast<u32>(v.x*)) creates an FPEXT
// over a vec4<f16> constant without a explicit convert instruction (canceling bitcasts in Mali).
TEST_P(ShaderTests, VectorCombineConvertedF16Constant_Unpack2x16Float) {
    DAWN_TEST_UNSUPPORTED_IF(!device.HasFeature(wgpu::FeatureName::ShaderF16));

    std::string shader = R"(
enable f16;

struct B {
    h : vec4<f16>,
    u : vec4<u32>,
    r : vec4<f32>,
    s : vec4<f32>,
    t : vec4<f32>,
}

@group(0) @binding(0) var<storage, read_write> b : B;

@compute @workgroup_size(1)
fn main() {
    var k : vec4<f16> = vec4<f16>(1.0h, 2.0h, 3.0h, 4.0h);
    var v : vec4<f16> = k + k;
    v.x = b.h.x;
    let m = select(vec4<f32>(10.0, 11.0, 12.0, 13.0), vec4<f32>(20.0, 21.0, 22.0, 23.0),
                   b.u > vec4<u32>(5u));
    b.r = vec4<f32>(unpack2x16float(bitcast<u32>(v.xy)), m.z, 77.0);
    b.s = vec4<f32>(unpack2x16float(bitcast<u32>(v.xz)), m.z, 78.0);
    b.t = vec4<f32>(unpack2x16float(bitcast<u32>(v.xw)), m.w, 79.0);
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    struct BufferData {
        uint16_t h[4];
        uint16_t pad[4];
        uint32_t u[4];
        float r[4];
        float s[4];
        float t[4];
    };
    static_assert(sizeof(BufferData) == 80);
    static_assert(offsetof(BufferData, u) == 16);
    static_assert(offsetof(BufferData, r) == 32);
    static_assert(offsetof(BufferData, s) == 48);
    static_assert(offsetof(BufferData, t) == 64);

    BufferData init = {};
    init.h[0] = 0x3E00;  // 1.5h
    init.u[0] = 9u;
    init.u[1] = 9u;
    init.u[2] = 9u;
    init.u[3] = 9u;

    wgpu::Buffer buffer = utils::CreateBufferFromData(
        device, &init, sizeof(init), wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<float> expectedR = {1.5f, 4.0f, 22.0f, 77.0f};
    std::vector<float> expectedS = {1.5f, 6.0f, 22.0f, 78.0f};
    std::vector<float> expectedT = {1.5f, 8.0f, 23.0f, 79.0f};
    EXPECT_BUFFER_FLOAT_RANGE_EQ(expectedR.data(), buffer, offsetof(BufferData, r),
                                 expectedR.size());
    EXPECT_BUFFER_FLOAT_RANGE_EQ(expectedS.data(), buffer, offsetof(BufferData, s),
                                 expectedS.size());
    EXPECT_BUFFER_FLOAT_RANGE_EQ(expectedT.data(), buffer, offsetof(BufferData, t),
                                 expectedT.size());
}

// Regression test for crbug.com/592782546 where Mali's transform_bitwise_cast builds an ill-typed
// vec2<f32> FABS node over a vec4<f16> splat, causing cmpbep_constant_fold_SWIZZLE to read 32-bit
// lanes from an 8-byte f16 constant (in-bounds for x/y, out-of-bounds for z/w).
TEST_P(ShaderTests, BitcastMaskToFabs_F16_NoLoop) {
    DAWN_TEST_UNSUPPORTED_IF(!device.HasFeature(wgpu::FeatureName::ShaderF16));

    // TODO(crbug.com/594448821): Fails on Mac AMD Metal.
    DAWN_SUPPRESS_TEST_IF(IsMetal() && IsAMD());

    std::string shader = R"(
enable f16;

struct B {
    h : vec4<f16>,
    q : vec2<f32>,
    r : vec2<f32>,
    s : vec2<f32>,
    t : vec2<f32>,
}

@group(0) @binding(0) var<storage, read_write> b : B;

@compute @workgroup_size(1)
fn main() {
    var arr : array<vec4<f16>, 2>;
    arr[0] = vec4<f16>(5.0h, 6.0h, 7.0h, 8.0h);
    arr[1] = vec4<f16>(1.0h, 2.0h, 3.0h, 4.0h);
    var a : u32 = 1u;
    let idx = select(1u, 0u, a == 1u);
    let x = arr[idx] + arr[idx];
    b.q = bitcast<vec2<f32>>(bitcast<vec2<u32>>(x.xxxx) & vec2<u32>(0x7fffffffu));
    b.r = bitcast<vec2<f32>>(bitcast<vec2<u32>>(x.yyyy) & vec2<u32>(0x7fffffffu));
    b.s = bitcast<vec2<f32>>(bitcast<vec2<u32>>(x.zzzz) & vec2<u32>(0x7fffffffu));
    b.t = bitcast<vec2<f32>>(bitcast<vec2<u32>>(x.wwww) & vec2<u32>(0x7fffffffu));
    arr[0] = b.h;
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    struct BufferData {
        uint16_t h[4];
        uint32_t q[2];
        uint32_t r[2];
        uint32_t s[2];
        uint32_t t[2];
    };
    static_assert(sizeof(BufferData) == 40);
    static_assert(offsetof(BufferData, q) == 8);
    static_assert(offsetof(BufferData, r) == 16);
    static_assert(offsetof(BufferData, s) == 24);
    static_assert(offsetof(BufferData, t) == 32);

    BufferData init = {};
    init.h[0] = init.h[1] = init.h[2] = init.h[3] = 0xBC00;  // -1.0h

    wgpu::Buffer buffer = utils::CreateBufferFromData(
        device, &init, sizeof(init), wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    // x = (10.0h, 12.0h, 14.0h, 16.0h) -> 0x4900, 0x4A00, 0x4B00, 0x4C00
    std::vector<uint32_t> expectedQ = {0x49004900u, 0x49004900u};
    std::vector<uint32_t> expectedR = {0x4A004A00u, 0x4A004A00u};
    std::vector<uint32_t> expectedS = {0x4B004B00u, 0x4B004B00u};
    std::vector<uint32_t> expectedT = {0x4C004C00u, 0x4C004C00u};
    EXPECT_BUFFER_U32_RANGE_EQ(expectedQ.data(), buffer, offsetof(BufferData, q), expectedQ.size());
    EXPECT_BUFFER_U32_RANGE_EQ(expectedR.data(), buffer, offsetof(BufferData, r), expectedR.size());
    EXPECT_BUFFER_U32_RANGE_EQ(expectedS.data(), buffer, offsetof(BufferData, s), expectedS.size());
    EXPECT_BUFFER_U32_RANGE_EQ(expectedT.data(), buffer, offsetof(BufferData, t), expectedT.size());
}

// Regression test for crbug.com/592782546: pack2x16float/unpack2x16float lower to 16-bit float
// bitcasts inside Mali's SPIR-V frontend and reach the same transform_bitwise_cast out-of-bounds
// read (tested in both looped and loop-free select-indexed forms).
TEST_P(ShaderTests, BitcastMaskToFabs_PackUnpack2x16Float) {
    // TODO(crbug.com/594449452): Fails on Imagination (PowerVR) Vulkan and OpenGLES.
    DAWN_SUPPRESS_TEST_IF(IsImgTec());

    std::string shader = R"(
struct B {
    k : vec2<u32>,
    q : array<vec2<f32>, 2>,
    r : array<vec2<f32>, 2>,
    s : array<vec2<f32>, 2>,
    q_noloop : vec2<f32>,
    r_noloop : vec2<f32>,
    s_noloop : vec2<f32>,
}

@group(0) @binding(0) var<storage, read_write> b : B;

@compute @workgroup_size(1)
fn main() {
    var arr : array<vec2<u32>, 2>;
    arr[0] = vec2<u32>(0x20001e00u, 0x22002100u);
    arr[1] = vec2<u32>(0x23002280u, 0x24002380u);
    for (var i = 0u; i < 2u; i++) {
        let u = arr[i] + arr[i];
        let hy = unpack2x16float(u.y);
        let hx = unpack2x16float(u.x);
        let p3 = pack2x16float(hy.yy);
        let p2 = pack2x16float(hy.xx);
        let p0 = pack2x16float(hx.xx);
        b.q[i] = bitcast<vec2<f32>>(vec2<u32>(p3, p3).xx & vec2<u32>(0x7fffffffu));
        b.r[i] = bitcast<vec2<f32>>(vec2<u32>(p2, p2).xx & vec2<u32>(0x7fffffffu));
        b.s[i] = bitcast<vec2<f32>>(vec2<u32>(p0, p0).xx & vec2<u32>(0x7fffffffu));
    }
    var a : u32 = 1u;
    let idx = select(1u, 0u, a == 1u);
    let u0 = arr[idx] + arr[idx];
    let hy0 = unpack2x16float(u0.y);
    let hx0 = unpack2x16float(u0.x);
    let p3_0 = pack2x16float(hy0.yy);
    let p2_0 = pack2x16float(hy0.xx);
    let p0_0 = pack2x16float(hx0.xx);
    b.q_noloop = bitcast<vec2<f32>>(vec2<u32>(p3_0, p3_0).xx & vec2<u32>(0x7fffffffu));
    b.r_noloop = bitcast<vec2<f32>>(vec2<u32>(p2_0, p2_0).xx & vec2<u32>(0x7fffffffu));
    b.s_noloop = bitcast<vec2<f32>>(vec2<u32>(p0_0, p0_0).xx & vec2<u32>(0x7fffffffu));
    arr[0] = b.k;
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    struct BufferData {
        uint32_t k[2];
        uint32_t q[4];
        uint32_t r[4];
        uint32_t s[4];
        uint32_t q_noloop[2];
        uint32_t r_noloop[2];
        uint32_t s_noloop[2];
    };
    static_assert(sizeof(BufferData) == 80);
    static_assert(offsetof(BufferData, q) == 8);
    static_assert(offsetof(BufferData, r) == 24);
    static_assert(offsetof(BufferData, s) == 40);
    static_assert(offsetof(BufferData, q_noloop) == 56);
    static_assert(offsetof(BufferData, r_noloop) == 64);
    static_assert(offsetof(BufferData, s_noloop) == 72);

    BufferData init = {};
    init.k[0] = 0x12345678u;
    init.k[1] = 0x87654321u;

    wgpu::Buffer buffer = utils::CreateBufferFromData(
        device, &init, sizeof(init), wgpu::BufferUsage::Storage | wgpu::BufferUsage::CopySrc);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<uint32_t> expectedQ = {0x44004400u, 0x44004400u, 0x48004800u, 0x48004800u};
    std::vector<uint32_t> expectedR = {0x42004200u, 0x42004200u, 0x47004700u, 0x47004700u};
    std::vector<uint32_t> expectedS = {0x3C003C00u, 0x3C003C00u, 0x45004500u, 0x45004500u};
    EXPECT_BUFFER_U32_RANGE_EQ(expectedQ.data(), buffer, offsetof(BufferData, q), expectedQ.size());
    EXPECT_BUFFER_U32_RANGE_EQ(expectedR.data(), buffer, offsetof(BufferData, r), expectedR.size());
    EXPECT_BUFFER_U32_RANGE_EQ(expectedS.data(), buffer, offsetof(BufferData, s), expectedS.size());
    EXPECT_BUFFER_U32_RANGE_EQ(expectedQ.data(), buffer, offsetof(BufferData, q_noloop), 2);
    EXPECT_BUFFER_U32_RANGE_EQ(expectedR.data(), buffer, offsetof(BufferData, r_noloop), 2);
    EXPECT_BUFFER_U32_RANGE_EQ(expectedS.data(), buffer, offsetof(BufferData, s_noloop), 2);
}

// Regression test for crbug.com/593169617: chained f16 bitcasts and vec4 constructors cause
// Mali's shader compiler to build vector types wider than 16 lanes and read past a 16-entry
// stack table in cmpbep_combine_swizzles.
TEST_P(ShaderTests, BitcastF16SwizzleChain) {
    DAWN_TEST_UNSUPPORTED_IF(!device.HasFeature(wgpu::FeatureName::ShaderF16));

    std::string shader = R"(
enable f16;
struct Buf {
    v : vec4<f32>,
    q1 : vec4<f32>,
    q2 : vec4<f32>,
    q3 : vec4<f32>,
    q4 : vec4<f32>,
    s : f32,
    tag : f32,
}
@group(0) @binding(0) var<storage, read_write> b : Buf;

@compute @workgroup_size(1)
fn main() {
    let x = b.v;
    let f1 = f32(bitcast<vec4<f16>>(x.zw).y);
    let r1 = vec4<f32>(f1, f1, f1, f1);
    let f2 = f32(bitcast<vec2<f16>>(r1.x).y);
    let r2 = vec4<f32>(f2, f2, f2, f2);
    let f3 = f32(bitcast<vec2<f16>>(r2.x).y);
    let r3 = vec4<f32>(f3, f3, f3, f3);
    let f4 = f32(bitcast<vec2<f16>>(r3.x).y);
    b.q2 = r2;
    b.s = f4;
    b.tag = 123456.0;
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    std::vector<uint32_t> data(24, 0xC0E00000u);
    data[0] = 0x49004880u;
    data[1] = 0x4A004980u;
    data[2] = 0x5FFF4A80u;
    data[3] = 0x4B804B00u;
    data[22] = 0u;
    data[23] = 0u;
    wgpu::Buffer buffer = CreateBuffer(data);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<uint32_t> expectedQ2 = {0x407FE000u, 0x407FE000u, 0x407FE000u, 0x407FE000u};
    EXPECT_BUFFER_U32_RANGE_EQ(expectedQ2.data(), buffer, 8 * sizeof(uint32_t), expectedQ2.size());
    std::vector<uint32_t> expectedSTag = {0x4001E000u, 0x47F12000u};
    EXPECT_BUFFER_U32_RANGE_EQ(expectedSTag.data(), buffer, 20 * sizeof(uint32_t),
                               expectedSTag.size());
}

// Regression test for crbug.com/593169617 (core pack2x16float / unpack2x16float variant, no
// shader-f16 required).
TEST_P(ShaderTests, PackUnpack2x16FloatSwizzleChain) {
    std::string shader = R"(
struct Buf {
    v : vec4<f32>,
    q1 : vec4<f32>,
    q2 : vec4<f32>,
    q3 : vec4<f32>,
    q4 : vec4<f32>,
    s : f32,
    tag : f32,
}
@group(0) @binding(0) var<storage, read_write> b : Buf;

@compute @workgroup_size(1)
fn main() {
    let x = b.v;
    let ua1 = bitcast<u32>(x.z);
    let ha1 = unpack2x16float(ua1);
    let pk1 = pack2x16float(ha1.yx);
    let f1 = unpack2x16float(pk1).x;
    let r1 = vec4<f32>(f1, f1, f1, f1);

    let ua2 = bitcast<u32>(r1.x);
    let ha2 = unpack2x16float(ua2);
    let pk2 = pack2x16float(ha2.yx);
    let f2 = unpack2x16float(pk2).x;
    let r2 = vec4<f32>(f2, f2, f2, f2);

    let ua3 = bitcast<u32>(r2.x);
    let ha3 = unpack2x16float(ua3);
    let pk3 = pack2x16float(ha3.yx);
    let f3 = unpack2x16float(pk3).x;
    let r3 = vec4<f32>(f3, f3, f3, f3);

    let ua4 = bitcast<u32>(r3.x);
    let ha4 = unpack2x16float(ua4);
    let pk4 = pack2x16float(ha4.yx);
    let f4 = unpack2x16float(pk4).x;

    b.q2 = r2;
    b.s = f4;
    b.tag = 123456.0;
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    std::vector<uint32_t> data(24, 0xC0E00000u);
    data[0] = 0x49004880u;
    data[1] = 0x4A004980u;
    data[2] = 0x5FFF4A80u;
    data[3] = 0x4B804B00u;
    data[22] = 0u;
    data[23] = 0u;
    wgpu::Buffer buffer = CreateBuffer(data);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<uint32_t> expectedQ2 = {0x407FE000u, 0x407FE000u, 0x407FE000u, 0x407FE000u};
    EXPECT_BUFFER_U32_RANGE_EQ(expectedQ2.data(), buffer, 8 * sizeof(uint32_t), expectedQ2.size());
    std::vector<uint32_t> expectedSTag = {0x4001E000u, 0x47F12000u};
    EXPECT_BUFFER_U32_RANGE_EQ(expectedSTag.data(), buffer, 20 * sizeof(uint32_t),
                               expectedSTag.size());
}

// Regression test for crbug.com/593169617 (core unpack2x16unorm variant, no shader-f16 required).
TEST_P(ShaderTests, Unpack2x16UnormSwizzleChain) {
    // TODO(crbug.com/597763440): Fails on Samsung Xclipse Vulkan.
    DAWN_SUPPRESS_TEST_IF(IsSamsung() && IsVulkan());

    std::string shader = R"(
struct Buf {
    v : vec4<f32>,
    q1 : vec4<f32>,
    q2 : vec4<f32>,
    q3 : vec4<f32>,
    q4 : vec4<f32>,
    s : f32,
    tag : f32,
}
@group(0) @binding(0) var<storage, read_write> b : Buf;

@compute @workgroup_size(1)
fn main() {
    let x = b.v;
    let dead = (bitcast<u32>(b.tag) & 0u) != 0u;
    var acc = vec4<f32>(0.0, 0.0, 0.0, 0.0);

    let t1 = unpack2x16unorm(bitcast<u32>(x.z)) * vec2<f32>(65535.0, 65535.0);
    let c1 = vec4<f32>(t1.y, t1.x, t1.y, t1.x);
    let f1 = c1.x;
    var ha1 = f1;
    var hb1 = f1;
    if (dead) { ha1 = 2.0; hb1 = 3.0; }
    var r1 = vec4<f32>(ha1, hb1, ha1, hb1);
    if (dead) { r1 = x; }
    let v1 = r1;
    acc = acc + v1;

    let t2 = unpack2x16unorm(bitcast<u32>(v1.x)) * vec2<f32>(65535.0, 65535.0);
    let c2 = vec4<f32>(t2.y, t2.x, t2.y, t2.x);
    let f2 = c2.x;
    var ha2 = f2;
    var hb2 = f2;
    if (dead) { ha2 = 2.0; hb2 = 3.0; }
    var r2 = vec4<f32>(ha2, hb2, ha2, hb2);
    if (dead) { r2 = x; }
    let v2 = r2;
    acc = acc + v2;

    let t3 = unpack2x16unorm(bitcast<u32>(v2.x)) * vec2<f32>(65535.0, 65535.0);
    let c3 = vec4<f32>(t3.y, t3.x, t3.y, t3.x);
    let f3 = c3.x;
    var ha3 = f3;
    var hb3 = f3;
    if (dead) { ha3 = 2.0; hb3 = 3.0; }
    var r3 = vec4<f32>(ha3, hb3, ha3, hb3);
    if (dead) { r3 = x; }
    let v3 = r3;
    acc = acc + v3;

    let t4 = unpack2x16unorm(bitcast<u32>(v3.x)) * vec2<f32>(65535.0, 65535.0);
    let c4 = vec4<f32>(t4.y, t4.x, t4.y, t4.x);
    let f4 = c4.x;
    var ha4 = f4;
    var hb4 = f4;
    if (dead) { ha4 = 2.0; hb4 = 3.0; }
    var r4 = vec4<f32>(ha4, hb4, ha4, hb4);
    if (dead) { r4 = x; }
    let v4 = r4;
    acc = acc + v4;

    let t5 = unpack2x16unorm(bitcast<u32>(v4.x)) * vec2<f32>(65535.0, 65535.0);
    let c5 = vec4<f32>(t5.y, t5.x, t5.y, t5.x);
    let f5 = c5.x;
    var ha5 = f5;
    var hb5 = f5;
    if (dead) { ha5 = 2.0; hb5 = 3.0; }
    var r5 = vec4<f32>(ha5, hb5, ha5, hb5);
    if (dead) { r5 = x; }
    let v5 = r5;
    acc = acc + v5;

    let t6 = unpack2x16unorm(bitcast<u32>(v5.x)) * vec2<f32>(65535.0, 65535.0);
    let c6 = vec4<f32>(t6.y, t6.x, t6.y, t6.x);
    let f6 = c6.x;
    var ha6 = f6;
    var hb6 = f6;
    if (dead) { ha6 = 2.0; hb6 = 3.0; }
    var r6 = vec4<f32>(ha6, hb6, ha6, hb6);
    if (dead) { r6 = x; }
    let v6 = r6;
    acc = acc + v6;

    b.q2 = acc;
    b.s = f6;
    b.tag = 123456.0;
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    std::vector<uint32_t> data(24, 0xC0E00000u);
    data[0] = 0x49004880u;
    data[1] = 0x4A004980u;
    data[2] = 0x5FFF4A80u;
    data[3] = 0x4B804B00u;
    data[22] = 0u;
    data[23] = 0u;
    wgpu::Buffer buffer = CreateBuffer(data);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<float> expectedQ2 = {114930.0f, 114930.0f, 114930.0f, 114930.0f};
    EXPECT_BUFFER_FLOAT_RANGE_TOLERANCE_EQ(expectedQ2.data(), buffer, 8 * sizeof(uint32_t),
                                           expectedQ2.size(), 1.0f);
    std::vector<float> expectedSTag = {18061.0f, 123456.0f};
    EXPECT_BUFFER_FLOAT_RANGE_TOLERANCE_EQ(expectedSTag.data(), buffer, 20 * sizeof(uint32_t),
                                           expectedSTag.size(), 1.0f);
}

// Regression test for crbug.com/595259345 where a miscompiled unsigned integer division of a
// 0/1 operand by a large constant on PowerVR D-Series GPUs causes out-of-bounds workgroup memory
// reads and writes when Tint's integer range analysis omits bounds clamping.
TEST_P(ShaderTests, LargeConstantU32DivisionWorkgroupArrayBounds) {
    std::string shader = R"(
@group(0) @binding(0) var<storage, read_write> out : array<u32, 32>;
var<workgroup> a : array<u32, 16>;
var<workgroup> b : array<u32, 16>;

@compute @workgroup_size(4, 1, 2)
fn main(@builtin(local_invocation_index) lidx : u32, @builtin(local_invocation_id) lid : vec3u) {
    let t = (lid.z * 4294967286u) / 4294967287u;
    a[lidx] = 0xA0A00000u + lidx;
    b[lidx] = 0xB0B00000u + lidx;
    workgroupBarrier();
    out[lidx] = a[lidx + 16u * t];
    workgroupBarrier();
    if (lid.z == 0u) {
        a[lidx + 16u * t] = 0xC0DE0000u + lidx;
    }
    workgroupBarrier();
    out[8u + lidx] = b[lidx];
    out[16u + lidx] = t;
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");
    wgpu::Buffer outputBuffer = CreateBuffer(32);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, outputBuffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<uint32_t> expected(24, 0u);
    for (uint32_t i = 0; i < 8; ++i) {
        expected[i] = 0xA0A00000u + i;
        expected[8 + i] = 0xB0B00000u + i;
        expected[16 + i] = 0u;
    }
    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), outputBuffer, 0, expected.size());
}

// Variant of LargeConstantU32DivisionWorkgroupArrayBounds (crbug.com/595259345) using `lidx % 2u`
// as the 0/1 operand, which also reproduces the miscompilation and OOB workgroup access on
// PowerVR OpenGLES (where `gl_LocalInvocationID.z` is not statically bounded by the GLSL compiler).
TEST_P(ShaderTests, LargeConstantU32DivisionMod2WorkgroupArrayBounds) {
    std::string shader = R"(
@group(0) @binding(0) var<storage, read_write> out : array<u32, 32>;
var<workgroup> a : array<u32, 16>;
var<workgroup> b : array<u32, 16>;

@compute @workgroup_size(4, 1, 2)
fn main(@builtin(local_invocation_index) lidx : u32) {
    let t = ((lidx % 2u) * 4294967286u) / 4294967287u;
    a[lidx] = 0xA0A00000u + lidx;
    b[lidx] = 0xB0B00000u + lidx;
    workgroupBarrier();
    out[lidx] = a[lidx + 16u * t];
    workgroupBarrier();
    if ((lidx % 2u) == 0u) {
        a[lidx + 16u * t] = 0xC0DE0000u + lidx;
    }
    workgroupBarrier();
    out[8u + lidx] = b[lidx];
    out[16u + lidx] = t;
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");
    wgpu::Buffer outputBuffer = CreateBuffer(32);

    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, outputBuffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<uint32_t> expected(24, 0u);
    for (uint32_t i = 0; i < 8; ++i) {
        expected[i] = 0xA0A00000u + i;
        expected[8 + i] = 0xB0B00000u + i;
        expected[16 + i] = 0u;
    }
    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), outputBuffer, 0, expected.size());
}

// Regression test for crbug.com/595619212: copying a large local array to another local array and
// back.
TEST_P(ShaderTests, LargeLocalArrayCopy) {
    std::string shader = R"(
@group(0) @binding(0) var<storage, read_write> out : array<u32>;

@compute @workgroup_size(64)
fn main(@builtin(local_invocation_index) li : u32) {
  var a : array<u32, 64>;
  a[li] = li + 1;
  var b = a;
  a = b;
  out[li] = a[li] + b[(li + 1) % 64];
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    constexpr uint32_t kWorkgroupSize = 64;
    wgpu::Buffer buffer = CreateBuffer(kWorkgroupSize);
    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, buffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    // Each invocation only writes its own element, so `b[(li + 1) % 64]` is zero.
    std::vector<uint32_t> expected(kWorkgroupSize);
    for (uint32_t i = 0; i < kWorkgroupSize; ++i) {
        expected[i] = i + 1;
    }
    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), buffer, 0, kWorkgroupSize);
}

// Regression test for crbug.com/598593819: PowerVR GLES miscompile
// when indexing binary and unary vector/matrix expressions.
TEST_P(ShaderTests, IndexedBinaryAndUnaryExpressions) {
    // TODO(crbug.com/598657840): Adreno miscompiles or crashes when dynamically indexing a uniform
    // uvec4/ivec4 with a divergent invocation index.
    DAWN_SUPPRESS_TEST_IF(IsAndroid() && IsQualcomm());

    std::string shader = R"(
struct Input {
    a : vec4u,
    b : vec4u,
    s : vec4i,
    word : u32,
    pad0 : u32,
    pad1 : u32,
    pad2 : u32,
    m1 : mat2x2f,
    m2 : mat2x2f,
}

@group(0) @binding(0) var<storage, read> input : Input;
@group(0) @binding(1) var<storage, read_write> out : array<u32>;

@compute @workgroup_size(4)
fn main(@builtin(local_invocation_index) li : u32) {
    let a = input.a;
    let b = input.b;
    let s = input.s;
    let word = input.word;
    let m1 = input.m1;
    let m2 = input.m2;
    let base = li * 7u;
    out[base + 0u] = (a + b)[li];
    out[base + 1u] = (~a)[li];
    out[base + 2u] = bitcast<u32>((-s)[li]);
    out[base + 3u] = unpack4xU8(word)[li % 4u];
    out[base + 4u] = u32((m1 + m2)[0].y);
    out[base + 5u] = u32((m1 * m2)[li & 1u].x);
    out[base + 6u] = (a + b)[2];
}
)";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");

    struct Input {
        std::array<uint32_t, 4> a;
        std::array<uint32_t, 4> b;
        std::array<int32_t, 4> s;
        uint32_t word;
        std::array<uint32_t, 3> pad;
        std::array<float, 4> m1;
        std::array<float, 4> m2;
    };
    Input input = {
        {{10u, 20u, 30u, 40u}},
        {{1u, 2u, 3u, 4u}},
        {{5, -7, 9, -11}},
        0x44332211u,
        {{0u, 0u, 0u}},
        {{1.0f, 2.0f, 3.0f, 4.0f}},
        {{10.0f, 20.0f, 30.0f, 40.0f}},
    };
    wgpu::Buffer inputBuffer =
        utils::CreateBufferFromData(device, &input, sizeof(input), wgpu::BufferUsage::Storage);

    // Initialize output with a non-zero sentinel to catch dropped stores.
    std::vector<uint32_t> sentinel(4 * 7, 0xDEADBEEFu);
    wgpu::Buffer outputBuffer = CreateBuffer(sentinel);
    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, inputBuffer}, {1, outputBuffer}});

    wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
    wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
    pass.SetPipeline(pipeline);
    pass.SetBindGroup(0, bindGroup);
    pass.DispatchWorkgroups(1);
    pass.End();
    wgpu::CommandBuffer commands = encoder.Finish();
    queue.Submit(1, &commands);

    std::vector<uint32_t> expected;
    const std::array<uint32_t, 4> expectedBytes = {0x11u, 0x22u, 0x33u, 0x44u};
    const std::array<uint32_t, 2> expectedMulX = {70u, 150u};
    for (uint32_t i = 0; i < 4; ++i) {
        expected.push_back(input.a[i] + input.b[i]);
        expected.push_back(~input.a[i]);
        expected.push_back(static_cast<uint32_t>(-input.s[i]));
        expected.push_back(expectedBytes[i]);
        expected.push_back(22u);
        expected.push_back(expectedMulX[i & 1u]);
        expected.push_back(33u);
    }
    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), outputBuffer, 0, expected.size());
}

DAWN_INSTANTIATE_TEST(ShaderTests,
                      D3D11Backend(),
                      D3D12Backend(),
                      D3D12Backend({}, {"use_dxc"}),
                      MetalBackend(),
                      OpenGLBackend(),
                      OpenGLESBackend(),
                      OpenGLBackend({"disable_symbol_renaming"}),
                      OpenGLESBackend({"disable_symbol_renaming"}),
                      OpenGLESBackend({"gl_use_array_length_from_immediate"}),
                      VulkanBackend(),
                      WebGPUBackend());

}  // anonymous namespace
}  // namespace dawn
