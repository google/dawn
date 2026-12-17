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

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "src/dawn/tests/DawnTest.h"
#include "src/dawn/utils/WGPUHelpers.h"

namespace dawn {
namespace {

class PolyfillBuiltinSimpleTests : public DawnTest {
  public:
    wgpu::Buffer CreateBuffer(const std::vector<uint32_t>& data,
                              wgpu::BufferUsage usage = wgpu::BufferUsage::Storage |
                                                        wgpu::BufferUsage::CopySrc) {
        uint64_t bufferSize = static_cast<uint64_t>(data.size() * sizeof(uint32_t));
        return utils::CreateBufferFromData(device, data.data(), bufferSize, usage);
    }

    wgpu::Buffer CreateBuffer(const std::vector<float>& data,
                              wgpu::BufferUsage usage = wgpu::BufferUsage::Storage |
                                                        wgpu::BufferUsage::CopySrc) {
        uint64_t bufferSize = static_cast<uint64_t>(data.size() * sizeof(float));
        return utils::CreateBufferFromData(device, data.data(), bufferSize, usage);
    }

    wgpu::Buffer CreateBuffer(const uint32_t count,
                              const uint32_t default_val = 0,
                              wgpu::BufferUsage usage = wgpu::BufferUsage::Storage |
                                                        wgpu::BufferUsage::CopySrc) {
        return CreateBuffer(std::vector<uint32_t>(count, default_val), usage);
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

TEST_P(PolyfillBuiltinSimpleTests, ScalarizeClampBuiltinNanComponent) {
    // Some devices (Adreno) do not handle nan's correctly for the clamp function
    // This test will fail on those devices without the builtin polyfill/scalarize
    //  applied. See: crbug.com/407109052
    std::string kShaderCode = R"(
    @group(0) @binding(0) var<storage, read_write> in_out : array<u32, 2>;
    @compute @workgroup_size(1)
    fn main() {
        var zero = f32(in_out[0]);
        var x = vec2(0.0/zero, 1.0);
        var q = clamp(x, vec2(0.0), vec2(1.0));
        in_out[1] = u32(q.y);
    }
    )";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(kShaderCode);
    uint32_t kDefaultVal = 0;
    wgpu::Buffer output = CreateBuffer(2, kDefaultVal);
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
    std::vector<uint32_t> expected = {0, 1};
    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), output, 0, expected.size());
}

TEST_P(PolyfillBuiltinSimpleTests, ScalarizeClampBuiltin) {
    // Basic correctness test for scalariztion of clamp.
    std::string kShaderCode = R"(
    @group(0) @binding(0) var<storage, read_write> in_out : array<u32, 2>;
    @compute @workgroup_size(1)
    fn main() {
        var x = vec2(5.0, -2.0);
        var q = clamp(x, vec2(0.0), vec2(1.0));
        in_out[0] = u32(q.x);
        in_out[1] = u32(q.y);
    }
    )";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(kShaderCode);
    uint32_t kDefaultVal = 0;
    wgpu::Buffer output = CreateBuffer(2, kDefaultVal);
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
    std::vector<uint32_t> expected = {1, 0};
    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), output, 0, expected.size());
}

TEST_P(PolyfillBuiltinSimpleTests, ScalarizeMinMaxBuiltin) {
    // Basic correctness test for scalariztion of min and max.
    std::string kShaderCode = R"(
    @group(0) @binding(0) var<storage, read_write> in_out : array<u32, 2>;
    @compute @workgroup_size(1)
    fn main() {
        var x = vec2(5.0, -2.0);
        var q = min(vec2(3.0), max(x, vec2(2.0)));
        in_out[0] = u32(q.x);
        in_out[1] = u32(q.y);
    }
    )";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(kShaderCode);
    uint32_t kDefaultVal = 0;
    wgpu::Buffer output = CreateBuffer(2, kDefaultVal);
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
    std::vector<uint32_t> expected = {3, 2};
    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), output, 0, expected.size());
}

TEST_P(PolyfillBuiltinSimpleTests, AbsWithBranch) {
    // Some backend compilers assume that return value of 'abs' is always positive. This is
    // not true for one specific value of i32 (0x8000'0000).
    // Operations on the value returned can prove that the compiler is assuming this value is
    // positive. See crbug.com/426999765
    std::string kShaderCode = R"(
    struct Data { values: array<i32> };
    @group(0) @binding(0) var<storage, read> input_data: Data;
    @group(0) @binding(1) var<storage, read_write> output_data: Data;

    @compute @workgroup_size(4)
    fn main(@builtin(global_invocation_id) global_id: vec3<u32>) {
        var result = input_data.values[global_id.x];
        // Translates to SAbs ext instruction (spriv)
        result = abs(result);
        // Will translate to SMax ext instruction (spriv) and reproduce the bug.
        // result = max(result, 3488);
        // Another way to test the compiler is to use a conditional.
        // The compiler incorrectly assumes 'result' is positive.
        if(result < 0){
            // This branch will (correctly) be taken iff original value was min i32.
            result = 1543;
        }
        // try 2
        output_data.values[global_id.x]  = result;
    }
    )";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(kShaderCode);
    uint32_t kDefaultVal = 0;
    std::vector<uint32_t> init_input = {
        static_cast<uint32_t>(std::numeric_limits<int32_t>::lowest()),
        static_cast<uint32_t>(-15),
        17,
        123,
    };

    wgpu::Buffer input = CreateBuffer(init_input);
    wgpu::Buffer output = CreateBuffer(4, kDefaultVal);
    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, input}, {1, output}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(64);
        pass.End();
        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);
    std::vector<uint32_t> expected = {1543, 15, 17, 123};

    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), output, 0, expected.size());
}

TEST_P(PolyfillBuiltinSimpleTests, CaseSwitchToIf) {
    // TODO(crbug.com/459848839): Fails on Win/Snapdragon X Elite.
    DAWN_SUPPRESS_TEST_IF(IsWindows() && IsQualcomm() && IsD3D11());
    DAWN_SUPPRESS_TEST_IF(IsWindows() && IsQualcomm() && IsD3D12() && !IsDXC());

    std::string kShaderCode = R"(
    struct Data { values: array<i32> };
    @group(0) @binding(0) var<storage, read> input_data: Data;
    @group(0) @binding(1) var<storage, read_write> output_data: Data;

    @compute @workgroup_size(4)
    fn main(@builtin(global_invocation_id) global_id: vec3<u32>) {
        var input_ = input_data.values[global_id.x];
        var ret = 0i;
        switch( input_ ) {
            case 1: {
                ret = 3;
            }
            case 2:{
                ret = 7;
            }
            case -2147483648:{
                ret = 71;
            }
            case 123, 87:{
                ret = 11;
            }
            case -1:{
                ret = 33;
            }
            default {
                ret = 82;
            }
        }
        output_data.values[global_id.x]  = ret;
    }
    )";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(kShaderCode);
    uint32_t kDefaultVal = 0;
    std::vector<uint32_t> init_input = {
        static_cast<uint32_t>(std::numeric_limits<int32_t>::lowest()),
        static_cast<uint32_t>(-15),
        17,
        123,
    };

    wgpu::Buffer input = CreateBuffer(init_input);
    wgpu::Buffer output = CreateBuffer(4, kDefaultVal);
    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, input}, {1, output}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(64);
        pass.End();
        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);
    std::vector<uint32_t> expected = {71, 82, 82, 11};

    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), output, 0, expected.size());
}

TEST_P(PolyfillBuiltinSimpleTests, CaseSwitchToIfComplex) {
    // TODO(crbug.com/459848839): Fails on Win/Snapdragon X Elite.
    DAWN_SUPPRESS_TEST_IF(IsWindows() && IsQualcomm() && IsD3D11());
    DAWN_SUPPRESS_TEST_IF(IsWindows() && IsQualcomm() && IsD3D12() && !IsDXC());

    std::string kShaderCode = R"(
    @group(0) @binding(0) var<storage, read> input_data: array<i32>;
    @group(0) @binding(1) var<storage, read_write> output_data: array<i32>;

    @compute @workgroup_size(4)
    fn main(@builtin(global_invocation_id) global_id: vec3<u32>) {
        var input_ = input_data[global_id.x];
        var ret = 0i;
        switch( input_ ) {
            case 1: {
                ret = 3;
            }
            case -2:{
                switch(input_){
                    case 1: {
                        ret = 3;
                    }
                    case -2:{
                        ret = 4;
                    }
                    default{
                        ret = 99;
                    }
                }
                break;
                ret = 7;
            }
            case -2147483648:{
                if(input_ == 17){
                    ret = 71;
                    break;
                }
                ret = 13;
            }
            case 3, 5:{
                if(input_ == 3){
                    break;
                }
                ret = 11;
            }
            default {
                ret = 82;
            }
        }
        output_data[global_id.x]  = ret;
    }
    )";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(kShaderCode);
    uint32_t kDefaultVal = 0;
    std::vector<uint32_t> init_input = {
        static_cast<uint32_t>(std::numeric_limits<int32_t>::lowest()),
        static_cast<uint32_t>(-2),
        3,
        5,
    };
    std::vector<uint32_t> expected = {13, 4, 0, 11};
    wgpu::Buffer input = CreateBuffer(init_input);
    wgpu::Buffer output = CreateBuffer(4, kDefaultVal);
    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0), {{0, input}, {1, output}});

    wgpu::CommandBuffer commands;
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(pipeline);
        pass.SetBindGroup(0, bindGroup);
        pass.DispatchWorkgroups(64);
        pass.End();
        commands = encoder.Finish();
    }

    queue.Submit(1, &commands);

    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), output, 0, expected.size());
}

// Regression test for crbug.com/520781435: PowerVR's shader compiler can crash in
// ConvertSwitchToArrayLookup when compiling a switch with a large unsigned case range (even after
// CaseSwitchToIfElse if the driver reconstructs a switch from the lowered if-else chain).
TEST_P(PolyfillBuiltinSimpleTests, CaseSwitchToIfLargeUnsignedRange) {
    std::string kShaderCode = R"(
    @group(0) @binding(0) var<uniform> u : u32;
    @group(0) @binding(1) var<storage, read_write> output : u32;

    var<workgroup> wg : bool;

    fn foo(arg : vec2<bool>) -> vec2<bool> {
        switch u {
            case 0u: {}
            case 2147483647u: { return vec2<bool>(); }
            default: { _ = wg; }
        }
        return !arg.xy;
    }

    @compute @workgroup_size(1u)
    fn main() {
        _ = foo(vec2<bool>());

        var loop_stop = 0u;
        while !foo(vec2<bool>(true, wg)).x {
            if loop_stop >= 1u { break; }
            loop_stop++;
        }
        output = loop_stop;
    }
    )";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(kShaderCode);
    wgpu::Buffer uniformBuffer = CreateBuffer(4, 0u, wgpu::BufferUsage::Uniform);
    wgpu::Buffer output = CreateBuffer(1, 0u);
    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, uniformBuffer}, {1, output}});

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
    EXPECT_BUFFER_U32_EQ(1u, output, 0);
}

// Variant of CaseSwitchToIfLargeUnsignedRange using an explicit if-else chain, which some drivers
// fold back into a switch (crbug.com/520781435).
TEST_P(PolyfillBuiltinSimpleTests, CaseSwitchToIfLargeUnsignedRangeIfElse) {
    std::string kShaderCode = R"(
    @group(0) @binding(0) var<uniform> u : u32;
    @group(0) @binding(1) var<storage, read_write> output : u32;

    var<workgroup> wg : bool;

    fn foo(arg : vec2<bool>) -> vec2<bool> {
        if (u == 0u) {
        } else if (u == 2147483647u) {
            return vec2<bool>();
        } else {
            _ = wg;
        }
        return !arg.xy;
    }

    @compute @workgroup_size(1u)
    fn main() {
        _ = foo(vec2<bool>());

        var loop_stop = 0u;
        while !foo(vec2<bool>(true, wg)).x {
            if loop_stop >= 1u { break; }
            loop_stop++;
        }
        output = loop_stop;
    }
    )";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(kShaderCode);
    wgpu::Buffer uniformBuffer = CreateBuffer(4, 0u, wgpu::BufferUsage::Uniform);
    wgpu::Buffer output = CreateBuffer(1, 0u);
    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, uniformBuffer}, {1, output}});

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
    EXPECT_BUFFER_U32_EQ(1u, output, 0);
}

// Test dynamic indexing into a boolean vector. This is a minimal reproducer for a suspected driver
// bug on Intel Mac (crbug.com/540789158).
TEST_P(PolyfillBuiltinSimpleTests, BoolVectorDynamicIndexStore) {
    // Initial v is <true, true, true>.
    std::string shader = R"(
        struct Input {
            index : i32,
            value : u32,
        }

        @group(0) @binding(0) var<storage, read> input : Input;
        @group(0) @binding(1) var<storage, read_write> output : array<u32, 3>;

        @compute @workgroup_size(1) fn main() {
            var v = vec3<bool>(true, true, true);
            v[input.index] = (input.value == 0u);

            // Store result to output buffer as uints.
            output[0] = select(0u, 1u, v.x);
            output[1] = select(0u, 1u, v.y);
            output[2] = select(0u, 1u, v.z);
        }
    )";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader.c_str(), "main");

    // Write false (indicated by non-zero value) to index 2, so v should be <true, true, false>.
    std::vector<uint32_t> inputData = {2, 1u};
    wgpu::Buffer inputBuffer = CreateBuffer(inputData, wgpu::BufferUsage::Storage);

    wgpu::Buffer outputBuffer = CreateBuffer(3);

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, inputBuffer}, {1, outputBuffer}});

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

    // Expected final v is <true, true, false> which is stored as <1, 1, 0>.
    std::vector<uint32_t> expected = {1u, 1u, 0u};
    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), outputBuffer, 0, 3);
}

// Regression test for crbug.com/587337006.
TEST_P(PolyfillBuiltinSimpleTests, BoolVectorDynamicIndexLoad) {
    std::string shader = R"(
        @group(0) @binding(0) var<storage, read> input : array<u32, 3>;
        @group(0) @binding(1) var<storage, read_write> output : array<u32, 4>;

        @compute @workgroup_size(3) fn main(@builtin(local_invocation_index) lane : u32) {
            let i = firstTrailingBit(-65537);
            let v = vec3(input[0] == 0u);
            let splatIndexed = !(vec3(all(v))[i]);

            let runtimeIndexed = vec3<bool>(true, false, true)[input[lane]];

            output[lane] = select(0u, 1u, runtimeIndexed);
            if (lane == 0u) {
                output[3] = select(0u, 1u, splatIndexed);
            }
        }
    )";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader.c_str(), "main");

    // input[lane] selects lane 2, 1, 0 of <true, false, true>. input[0] != 0 so v is all false.
    std::vector<uint32_t> inputData = {2u, 1u, 0u};
    wgpu::Buffer inputBuffer = CreateBuffer(inputData, wgpu::BufferUsage::Storage);
    wgpu::Buffer outputBuffer = CreateBuffer(4);

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, inputBuffer}, {1, outputBuffer}});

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

    std::vector<uint32_t> expected = {1u, 0u, 1u, 1u};
    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), outputBuffer, 0, 4);
}

// Test dynamically indexed reads of boolean vectors through memory views (function, private, and
// workgroup variables). Some drivers return wrong values when the variable is initialized from
// literals (crbug.com/588514168).
TEST_P(PolyfillBuiltinSimpleTests, BoolVectorDynamicIndexLoadMemoryView) {
    std::string shader = R"(
        struct S {
            v : vec3<bool>,
        }

        var<private> privVec : vec3<bool>;
        var<workgroup> wgVec : vec3<bool>;

        @group(0) @binding(0) var<storage, read> input : array<u32, 3>;
        @group(0) @binding(1) var<storage, read_write> output : array<u32, 15>;

        @compute @workgroup_size(3) fn main(@builtin(local_invocation_index) lane : u32) {
            let idx = input[lane];
            let runtimeVec = vec3<bool>(input[0] == 2u, input[1] == 0u, input[2] == 0u);

            var funcConstVec = vec3<bool>(true, false, true);
            var funcRuntimeVec = runtimeVec;
            privVec = runtimeVec;
            if (lane == 0u) {
                wgVec = runtimeVec;
            }
            workgroupBarrier();

            var structVar = S(runtimeVec);

            output[0u + lane] = select(0u, 1u, funcConstVec[idx]);
            output[3u + lane] = select(0u, 1u, funcRuntimeVec[idx]);
            output[6u + lane] = select(0u, 1u, privVec[idx]);
            output[9u + lane] = select(0u, 1u, wgVec[idx]);
            output[12u + lane] = select(0u, 1u, structVar.v[idx]);
        }
    )";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader.c_str(), "main");

    // input[lane] selects lane 2, 1, 0 of <true, false, true>.
    std::vector<uint32_t> inputData = {2u, 1u, 0u};
    wgpu::Buffer inputBuffer = CreateBuffer(inputData, wgpu::BufferUsage::Storage);
    wgpu::Buffer outputBuffer = CreateBuffer(15);

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, inputBuffer}, {1, outputBuffer}});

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

    std::vector<uint32_t> expected = {
        1u, 0u, 1u,  // funcConstVec
        1u, 0u, 1u,  // funcRuntimeVec
        1u, 0u, 1u,  // privVec
        1u, 0u, 1u,  // wgVec
        1u, 0u, 1u,  // structVar.v
    };
    EXPECT_BUFFER_U32_RANGE_EQ(expected.data(), outputBuffer, 0, expected.size());
}

// Regression test for crbug.com/590462414.
TEST_P(PolyfillBuiltinSimpleTests, TextureSampleCompareLevelDepthCubeArrayCompute) {
    DAWN_TEST_UNSUPPORTED_IF(IsCompatibilityMode());

    // TODO(crbug.com/590821495): Test fails on SwiftShader.
    DAWN_SUPPRESS_TEST_IF(IsSwiftshader());

    wgpu::TextureDescriptor depthDesc;
    depthDesc.format = wgpu::TextureFormat::Depth32Float;
    depthDesc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
    depthDesc.size = {4, 4, 12};
    wgpu::Texture depthTexture = device.CreateTexture(&depthDesc);

    // Clear cube layer 0 (array layers 0..5) to 0.25 and cube layer 1 (array layers 6..11) to 0.75.
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        for (uint32_t layer = 0; layer < 12; ++layer) {
            wgpu::TextureViewDescriptor viewDesc;
            viewDesc.dimension = wgpu::TextureViewDimension::e2D;
            viewDesc.baseArrayLayer = layer;
            viewDesc.arrayLayerCount = 1;

            utils::ComboRenderPassDescriptor renderPass({}, depthTexture.CreateView(&viewDesc));
            renderPass.UnsetDepthStencilLoadStoreOpsForFormat(wgpu::TextureFormat::Depth32Float);
            renderPass.cDepthStencilAttachmentInfo.depthClearValue = layer < 6 ? 0.25f : 0.75f;
            wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&renderPass);
            pass.End();
        }
        wgpu::CommandBuffer commands = encoder.Finish();
        queue.Submit(1, &commands);
    }

    wgpu::TextureViewDescriptor cubeArrayViewDesc;
    cubeArrayViewDesc.dimension = wgpu::TextureViewDimension::CubeArray;
    cubeArrayViewDesc.baseArrayLayer = 0;
    cubeArrayViewDesc.arrayLayerCount = 12;
    wgpu::TextureView cubeArrayView = depthTexture.CreateView(&cubeArrayViewDesc);

    wgpu::SamplerDescriptor samplerDesc;
    samplerDesc.minFilter = wgpu::FilterMode::Linear;
    samplerDesc.magFilter = wgpu::FilterMode::Linear;
    samplerDesc.compare = wgpu::CompareFunction::Less;
    wgpu::Sampler sampler = device.CreateSampler(&samplerDesc);

    std::string shader = R"(
        @group(0) @binding(0) var<storage, read_write> output : array<f32, 2>;
        @group(0) @binding(1) var tex : texture_depth_cube_array;
        @group(0) @binding(2) var samp : sampler_comparison;

        fn sample_with_loop(layer : u32) -> f32 {
            let sampled = textureSampleCompareLevel(tex, samp, vec3f(1.0), layer, 0.5);
            var branch_value = 3.25;
            var i = 0u;
            let iterations = min(u32(abs(sampled)), 5u);
            loop {
                if (i >= iterations) { break; }
                branch_value += f32(i) + 1.0;
                i += 1u;
            }
            return sampled + branch_value;
        }

        @compute @workgroup_size(1) fn main() {
            output[0] = sample_with_loop(0u);
            output[1] = sample_with_loop(1u);
        }
    )";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader, "main");
    wgpu::Buffer outputBuffer = CreateBuffer(std::vector<float>{0.0f, 0.0f});
    wgpu::BindGroup bindGroup =
        utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                             {{0, outputBuffer}, {1, cubeArrayView}, {2, sampler}});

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

    // Layer 0 (0.5 < 0.25 -> 0.0): 0.0 + 3.25 = 3.25.
    // Layer 1 (0.5 < 0.75 -> 1.0): 1.0 + (3.25 + 1.0) = 5.25.
    std::vector<float> expected = {3.25f, 5.25f};
    EXPECT_BUFFER_FLOAT_RANGE_EQ(expected.data(), outputBuffer, 0, expected.size());
}

// Regression test for crbug.com/592333142.
TEST_P(PolyfillBuiltinSimpleTests, Pow) {
    std::string shader = R"(
        @group(0) @binding(0) var<storage, read> input : array<vec4f, 2>;
        @group(0) @binding(1) var<storage, read_write> output : vec4f;

        @compute @workgroup_size(1) fn main() {
            output = pow(input[0], input[1]);
        }
    )";

    wgpu::ComputePipeline pipeline = CreateComputePipeline(shader.c_str(), "main");

    // x = (2, 3, 4, 0), y = (3, 2, -1, 2)
    std::vector<float> inputData = {2.0f, 3.0f, 4.0f, 0.0f, 3.0f, 2.0f, -1.0f, 2.0f};
    wgpu::Buffer inputBuffer = CreateBuffer(inputData, wgpu::BufferUsage::Storage);
    wgpu::Buffer outputBuffer = CreateBuffer(4);

    wgpu::BindGroup bindGroup = utils::MakeBindGroup(device, pipeline.GetBindGroupLayout(0),
                                                     {{0, inputBuffer}, {1, outputBuffer}});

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

    // pow() of a zero base is indeterminate unless polyfilled.
    std::vector<float> expected = {8.0f, 9.0f, 0.25f, 0.0f};
    uint32_t count = HasToggleEnabled("polyfill_pow") ? 4 : 3;
    EXPECT_BUFFER_FLOAT_RANGE_TOLERANCE_EQ(expected.data(), outputBuffer, 0, count, 1e-3f);
}

DAWN_INSTANTIATE_TEST(PolyfillBuiltinSimpleTests,
                      D3D12Backend(),
                      D3D11Backend(),
                      MetalBackend(),
                      VulkanBackend(),
                      WebGPUBackend(),
                      D3D12Backend({"scalarize_max_min_clamp"}),
                      D3D12Backend({"polyfill_bool_vec_dynamic_load"}),
                      MetalBackend({"scalarize_max_min_clamp"}),
                      MetalBackend({"polyfill_bool_vec_dynamic_load"}),
                      MetalBackend({"polyfill_bool_vec_dynamic_store"}),
                      VulkanBackend({"scalarize_max_min_clamp"}),
                      VulkanBackend({"polyfill_bool_vec_dynamic_load"}),
                      VulkanBackend({"polyfill_bool_vec_dynamic_store"}),
                      VulkanBackend({"polyfill_pow"}),
                      VulkanBackend({"vulkan_polyfill_switch_with_if"}),
                      VulkanBackend({"vulkan_sample_compare_depth_cube_array_workaround"}),
                      D3D11Backend({"scalarize_max_min_clamp"}),
                      D3D11Backend({"polyfill_bool_vec_dynamic_load"}),
                      OpenGLESBackend(),
                      OpenGLESBackend({"polyfill_bool_vec_dynamic_load"}),
                      OpenGLESBackend({"polyfill_pow"}));

}  // anonymous namespace
}  // namespace dawn
