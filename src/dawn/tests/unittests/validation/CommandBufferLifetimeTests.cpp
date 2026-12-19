// Copyright 2026 The Dawn & Tint Authors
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

// Tests that encoders, command buffers, and render bundles keep alive the objects they use until
// they are destroyed, and release them afterwards. The tests cover representative lifetime
// patterns (copies, passes, bundles, bind groups, queries, no-ops, errors, teardown) using the
// public WebGPU API and GetRefCountForTesting(), rather than checking Dawn internals or trying to
// enumerate every command individually.

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "absl/functional/function_ref.h"
#include "dawn/native/DawnNative.h"
#include "src/dawn/common/Constants.h"
#include "src/dawn/tests/unittests/validation/ValidationTest.h"
#include "src/dawn/utils/ComboRenderBundleEncoderDescriptor.h"
#include "src/dawn/utils/ComboRenderPipelineDescriptor.h"
#include "src/dawn/utils/WGPUHelpers.h"

namespace dawn {
namespace {

using ::testing::Message;

constexpr wgpu::TextureFormat kColorFormat = wgpu::TextureFormat::RGBA8Unorm;
constexpr wgpu::TextureFormat kDepthStencilFormat = wgpu::TextureFormat::Depth24PlusStencil8;
constexpr uint32_t kSize = 4;
// Large enough for the 256-byte aligned offsets of query resolves, and for indirect arguments.
constexpr uint64_t kBufferSize = 256;
// Large enough to hold a kSize x kSize texture with kTextureBytesPerRowAlignment bytes per row.
constexpr uint64_t kCopyBufferSize = uint64_t{kTextureBytesPerRowAlignment} * kSize;

constexpr char kVertexShader[] = R"(
    @vertex fn main() -> @builtin(position) vec4f {
        return vec4f(0.0, 0.0, 0.0, 1.0);
    })";

constexpr char kFragmentShader[] = R"(
    @fragment fn main() -> @location(0) vec4f {
        return vec4f(0.0, 1.0, 0.0, 1.0);
    })";

constexpr char kComputeShader[] = R"(
    @compute @workgroup_size(1) fn main() {})";

// Objects created by a test. Keeps a handle to each so that its reference count can be read
// whatever the encoder or command buffer under test does.
class Tracker {
  public:
    // Tracks `object` and returns it. Don't track objects together with objects that keep them
    // alive (e.g. a render bundle and its pipeline): the Tracker's handle would keep them alive.
    template <typename T>
    T Track(T object, std::string name) {
        mObjects.push_back({object, std::move(name)});
        return object;
    }

    std::vector<uint64_t> RefCounts() const {
        std::vector<uint64_t> counts;
        counts.reserve(mObjects.size());
        for (const Object& o : mObjects) {
            counts.push_back(o.RefCount());
        }
        return counts;
    }

    // Expects every reference count to have dropped from `counts` (the holder held a reference) and
    // returned to `expected` (no leaked references). When `expected` is empty, checks that only
    // this Tracker holds a reference (refcount == 1).
    void ExpectReleasedSince(const std::vector<uint64_t>& counts,
                             std::string_view holder,
                             const std::vector<uint64_t>& expected = {}) const {
        EXPECT_FALSE(mObjects.empty());
        for (size_t i = 0; i < mObjects.size(); ++i) {
            uint64_t current = mObjects[i].RefCount();
            uint64_t expectedCount = expected.empty() ? 1u : expected[i];
            EXPECT_LT(current, counts[i])
                << mObjects[i].name << " was not kept alive by " << holder << ", or not released";
            EXPECT_EQ(current, expectedCount)
                << mObjects[i].name << " still has leaked references after releasing " << holder;
        }
    }

    void ExpectRefCounts(const std::vector<uint64_t>& counts, std::string_view when) const {
        EXPECT_FALSE(mObjects.empty());
        for (size_t i = 0; i < mObjects.size(); ++i) {
            EXPECT_EQ(mObjects[i].RefCount(), counts[i])
                << mObjects[i].name << " is still referenced, or released too many times, " << when;
        }
    }

    // Drops the handles so that the encoder or command buffer holds the last references.
    void Clear() { mObjects.clear(); }

  private:
    using TrackedObject = std::variant<wgpu::BindGroup,
                                       wgpu::Buffer,
                                       wgpu::ComputePipeline,
                                       wgpu::ExternalTexture,
                                       wgpu::QuerySet,
                                       wgpu::RenderBundle,
                                       wgpu::RenderPipeline,
                                       wgpu::ResourceTable,
                                       wgpu::Sampler,
                                       wgpu::Texture,
                                       wgpu::TextureView>;

    struct Object {
        TrackedObject object;
        std::string name;

        uint64_t RefCount() const {
            return std::visit([](const auto& o) { return native::GetRefCountForTesting(o.Get()); },
                              object);
        }
    };

    std::vector<Object> mObjects;
};

class CommandBufferLifetimeTest : public ValidationTest {
  protected:
    using EncodeFunction = absl::FunctionRef<void(wgpu::CommandEncoder&, Tracker&)>;

    void SetUp() override {
        DAWN_SKIP_TEST_IF(UsesWire());
        ValidationTest::SetUp();
    }

    std::vector<wgpu::FeatureName> GetRequiredFeatures() override {
        wgpu::SupportedFeatures supportedFeatures;
        adapter.GetFeatures(&supportedFeatures);
        auto features = WGPU_SPAN(supportedFeatures.feature);
        return {features.begin(), features.end()};
    }

    // Creates a separate device with the same features and toggles, used for device.Destroy()
    // checks without destroying the test fixture's device.
    wgpu::Device CreateTempDevice() {
        auto requiredFeatures = GetRequiredFeatures();
        wgpu::DeviceDescriptor descriptor = {};
        descriptor.requiredFeatures = requiredFeatures.data();
        descriptor.requiredFeatureCount = requiredFeatures.size();
        descriptor.SetDeviceLostCallback(
            wgpu::CallbackMode::AllowSpontaneous,
            [](const wgpu::Device&, wgpu::DeviceLostReason reason, wgpu::StringView) {
                EXPECT_EQ(reason, wgpu::DeviceLostReason::Destroyed);
            });
        descriptor.SetUncapturedErrorCallback(
            [](const wgpu::Device&, wgpu::ErrorType, wgpu::StringView message) {
                ADD_FAILURE() << "Unexpected device error: " << std::string_view(message);
            });
        wgpu::Device tempDevice = RequestDeviceSync(descriptor);
        tempDevice.SetLoggingCallback([](wgpu::LoggingType, wgpu::StringView) {});
        return tempDevice;
    }

    // Runs `fn` with `device` temporarily replaced by a fresh device, so `device.Destroy()` checks
    // don't destroy the test fixture's device.
    void WithTempDevice(absl::FunctionRef<void()> fn) {
        wgpu::Device saved = std::exchange(device, CreateTempDevice());
        fn();
        device = std::move(saved);
    }

    wgpu::CommandBuffer Encode(EncodeFunction encode, Tracker& tracker) {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        encode(encoder, tracker);
        return encoder.Finish();
    }

    void Submit(const wgpu::CommandBuffer& commands) { device.GetQueue().Submit(1, &commands); }

    // Checks that the objects created and tracked by `encode` are kept alive, with the encoder or
    // command buffer holding the last references to them:
    //  - by the open encoder, and released when it is dropped;
    //  - by the finished command buffer, and released by Submit() or when dropped;
    //  - when the command buffer is their only owner at Submit() (catches UAF under ASan);
    //  - when the device is destroyed with their only owner an open encoder or a finished command
    //    buffer (regression test for https://crbug.com/chromium/1318792).
    // `encode` must create all the objects it uses on `this->device`, since the device-destroy
    // checks temporarily swap in a fresh device.
    void ExpectKeptAlive(EncodeFunction encode) {
        {
            Tracker tracker;
            std::vector<uint64_t> counts;
            {
                wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
                encode(encoder, tracker);
                counts = tracker.RefCounts();
            }
            tracker.ExpectReleasedSince(counts, "the open encoder");
        }
        for (bool submit : {true, false}) {
            Tracker tracker;
            std::vector<uint64_t> counts;
            {
                wgpu::CommandBuffer commands = Encode(encode, tracker);
                counts = tracker.RefCounts();
                if (submit) {
                    Submit(commands);
                    tracker.ExpectReleasedSince(counts, "the submitted command buffer");
                }
            }
            if (!submit) {
                tracker.ExpectReleasedSince(counts, "the dropped command buffer");
            }
        }
        {
            SCOPED_TRACE("command buffer submitted with the last references");
            Tracker tracker;
            wgpu::CommandBuffer commands = Encode(encode, tracker);
            tracker.Clear();
            Submit(commands);
        }
        // Regression checks for https://crbug.com/chromium/1318792: destroying the device when an
        // open encoder or finished command buffer holds the last references must not double-free or
        // use-after-free.
        {
            SCOPED_TRACE("device destroyed with the last references in an open encoder");
            WithTempDevice([&] {
                Tracker tracker;
                wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
                encode(encoder, tracker);
                tracker.Clear();
                device.Destroy();
                encoder.Finish();
            });
        }
        {
            SCOPED_TRACE("device destroyed with the last references in a command buffer");
            WithTempDevice([&] {
                Tracker tracker;
                wgpu::CommandBuffer commands = Encode(encode, tracker);
                tracker.Clear();
                device.Destroy();
            });
        }
    }

    wgpu::Buffer CreateBuffer(wgpu::BufferUsage usage, uint64_t size = kBufferSize) {
        wgpu::BufferDescriptor descriptor;
        descriptor.size = size;
        descriptor.usage = usage;
        return device.CreateBuffer(&descriptor);
    }

    wgpu::Buffer CreateCopyBuffer() {
        return CreateBuffer(wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst,
                            kCopyBufferSize);
    }

    wgpu::Texture CreateTexture(wgpu::TextureUsage usage,
                                wgpu::TextureFormat format = kColorFormat,
                                uint32_t sampleCount = 1) {
        wgpu::TextureDescriptor descriptor;
        descriptor.size = {kSize, kSize, 1};
        descriptor.format = format;
        descriptor.usage = usage;
        descriptor.sampleCount = sampleCount;
        return device.CreateTexture(&descriptor);
    }

    wgpu::Texture CreateCopyTexture() {
        return CreateTexture(wgpu::TextureUsage::CopySrc | wgpu::TextureUsage::CopyDst);
    }

    wgpu::Texture CreateAttachment(wgpu::TextureFormat format = kColorFormat,
                                   uint32_t sampleCount = 1) {
        return CreateTexture(wgpu::TextureUsage::RenderAttachment, format, sampleCount);
    }

    wgpu::QuerySet CreateQuerySet(wgpu::QueryType type, uint32_t count = 1) {
        wgpu::QuerySetDescriptor descriptor;
        descriptor.type = type;
        descriptor.count = count;
        return device.CreateQuerySet(&descriptor);
    }

    wgpu::QuerySet CreateOcclusionQuerySet() { return CreateQuerySet(wgpu::QueryType::Occlusion); }

    wgpu::RenderPipeline CreateRenderPipeline(bool withDepthStencil = false) {
        utils::ComboRenderPipelineDescriptor descriptor;
        descriptor.vertex.module = utils::CreateShaderModule(device, kVertexShader);
        descriptor.cFragment.module = utils::CreateShaderModule(device, kFragmentShader);
        descriptor.cTargets[0].format = kColorFormat;
        if (withDepthStencil) {
            descriptor.EnableDepthStencil(kDepthStencilFormat);
        }
        return device.CreateRenderPipeline(&descriptor);
    }

    wgpu::ComputePipeline CreateComputePipeline() {
        wgpu::ComputePipelineDescriptor descriptor;
        descriptor.compute.module = utils::CreateShaderModule(device, kComputeShader);
        return device.CreateComputePipeline(&descriptor);
    }

    wgpu::BindGroupLayout CreateBindGroupLayout(wgpu::ShaderStage stage) {
        return utils::MakeBindGroupLayout(device, {{0, stage, wgpu::BufferBindingType::Uniform}});
    }

    wgpu::BindGroup CreateBindGroup(wgpu::ShaderStage stage, const wgpu::Buffer& uniformBuffer) {
        return utils::MakeBindGroup(device, CreateBindGroupLayout(stage), {{0, uniformBuffer}});
    }

    wgpu::BindGroup CreateBindGroup(wgpu::ShaderStage stage) {
        return CreateBindGroup(stage, CreateBuffer(wgpu::BufferUsage::Uniform));
    }

    // A compute pipeline whose layout matches CreateBindGroup() at index 0, so that the bind group
    // is used by each dispatch (and not only referenced by the pass).
    wgpu::ComputePipeline CreateComputePipelineUsingBindGroup() {
        wgpu::ComputePipelineDescriptor descriptor;
        descriptor.layout =
            utils::MakePipelineLayout(device, {CreateBindGroupLayout(wgpu::ShaderStage::Compute)});
        descriptor.compute.module = utils::CreateShaderModule(device, kComputeShader);
        return device.CreateComputePipeline(&descriptor);
    }

    // Uses a non-default descriptor: the default one returns the device's placeholder sampler,
    // which lives as long as the device, so its lifetime wouldn't depend on the command buffer.
    wgpu::Sampler CreateSampler() {
        wgpu::SamplerDescriptor descriptor;
        descriptor.minFilter = wgpu::FilterMode::Linear;
        return device.CreateSampler(&descriptor);
    }

    // Begins a render pass on a new color attachment.
    wgpu::RenderPassEncoder BeginRenderPass(wgpu::CommandEncoder& encoder) {
        utils::ComboRenderPassDescriptor descriptor({CreateAttachment().CreateView()});
        return encoder.BeginRenderPass(&descriptor);
    }

    wgpu::RenderBundleEncoder CreateRenderBundleEncoder() {
        utils::ComboRenderBundleEncoderDescriptor descriptor;
        descriptor.colorFormatCount = 1;
        descriptor.cColorFormats[0] = kColorFormat;
        return device.CreateRenderBundleEncoder(&descriptor);
    }
};

// Copies, clears, and writes are checked both non-empty and empty (empty copies may take an
// early-out path and record no command, while still adding their resources to usages).
TEST_F(CommandBufferLifetimeTest, CopiesAndClears) {
    const std::array<uint32_t, 4> data = {1, 2, 3, 4};
    for (bool empty : {false, true}) {
        SCOPED_TRACE(empty ? "empty" : "non-empty");
        const uint64_t bufferCopySize = empty ? 0 : 4;
        const uint64_t clearWriteSize = empty ? 0 : sizeof(data);
        const wgpu::Extent3D textureCopySize =
            empty ? wgpu::Extent3D{0, 0, 0} : wgpu::Extent3D{kSize, kSize, 1};
        ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
            encoder.CopyBufferToBuffer(t.Track(CreateCopyBuffer(), "B2B source"), 0,
                                       t.Track(CreateCopyBuffer(), "B2B destination"), 0,
                                       bufferCopySize);

            wgpu::TexelCopyBufferInfo b2tSource = utils::CreateTexelCopyBufferInfo(
                t.Track(CreateCopyBuffer(), "B2T buffer"), 0, kTextureBytesPerRowAlignment);
            wgpu::TexelCopyTextureInfo b2tDest =
                utils::CreateTexelCopyTextureInfo(t.Track(CreateCopyTexture(), "B2T texture"));
            encoder.CopyBufferToTexture(&b2tSource, &b2tDest, &textureCopySize);

            wgpu::TexelCopyTextureInfo t2bSource =
                utils::CreateTexelCopyTextureInfo(t.Track(CreateCopyTexture(), "T2B texture"));
            wgpu::TexelCopyBufferInfo t2bDest = utils::CreateTexelCopyBufferInfo(
                t.Track(CreateCopyBuffer(), "T2B buffer"), 0, kTextureBytesPerRowAlignment);
            encoder.CopyTextureToBuffer(&t2bSource, &t2bDest, &textureCopySize);

            wgpu::TexelCopyTextureInfo t2tSource =
                utils::CreateTexelCopyTextureInfo(t.Track(CreateCopyTexture(), "T2T source"));
            wgpu::TexelCopyTextureInfo t2tDest =
                utils::CreateTexelCopyTextureInfo(t.Track(CreateCopyTexture(), "T2T destination"));
            encoder.CopyTextureToTexture(&t2tSource, &t2tDest, &textureCopySize);

            encoder.ClearBuffer(t.Track(CreateCopyBuffer(), "cleared buffer"), 0, clearWriteSize);

            const uint8_t* bytes = empty ? nullptr : reinterpret_cast<const uint8_t*>(data.data());
            encoder.WriteBuffer(t.Track(CreateCopyBuffer(), "written buffer"), 0, bytes,
                                clearWriteSize);
        });
    }
}

TEST_F(CommandBufferLifetimeTest, Queries) {
    for (uint32_t queryCount : {1u, 0u}) {
        SCOPED_TRACE(Message() << "resolve query count " << queryCount);
        ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
            encoder.ResolveQuerySet(
                t.Track(CreateOcclusionQuerySet(), "query set"), 0, queryCount,
                t.Track(CreateBuffer(wgpu::BufferUsage::QueryResolve), "destination"), 0);
        });
    }

    SCOPED_TRACE("timestamp writes on encoder and passes");
    ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
        encoder.WriteTimestamp(
            t.Track(CreateQuerySet(wgpu::QueryType::Timestamp), "encoder timestamp query set"), 0);

        wgpu::PassTimestampWrites renderTimestampWrites;
        renderTimestampWrites.querySet = t.Track(CreateQuerySet(wgpu::QueryType::Timestamp, 2),
                                                 "render pass timestamp writes query set");
        renderTimestampWrites.beginningOfPassWriteIndex = 0;
        renderTimestampWrites.endOfPassWriteIndex = 1;
        utils::ComboRenderPassDescriptor renderPassDescriptor({CreateAttachment().CreateView()});
        renderPassDescriptor.timestampWrites = &renderTimestampWrites;
        wgpu::RenderPassEncoder renderPass = encoder.BeginRenderPass(&renderPassDescriptor);
        renderPass.WriteTimestamp(
            t.Track(CreateQuerySet(wgpu::QueryType::Timestamp), "render pass timestamp query set"),
            0);
        renderPass.End();

        wgpu::PassTimestampWrites computeTimestampWrites;
        computeTimestampWrites.querySet = t.Track(CreateQuerySet(wgpu::QueryType::Timestamp, 2),
                                                  "compute pass timestamp writes query set");
        computeTimestampWrites.beginningOfPassWriteIndex = 0;
        computeTimestampWrites.endOfPassWriteIndex = 1;
        wgpu::ComputePassDescriptor computePassDescriptor;
        computePassDescriptor.timestampWrites = &computeTimestampWrites;
        wgpu::ComputePassEncoder computePass = encoder.BeginComputePass(&computePassDescriptor);
        computePass.WriteTimestamp(
            t.Track(CreateQuerySet(wgpu::QueryType::Timestamp), "compute pass timestamp query set"),
            0);
        computePass.End();
    });
}

// Covers render pass attachments (including resolve targets and load/discard no-ops), pipelines,
// bind groups, vertex/index/indirect/multi-draw buffers, occlusion queries, and zero-sized draws.
TEST_F(CommandBufferLifetimeTest, RenderPass) {
    {
        SCOPED_TRACE("render pass commands");
        ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
            utils::ComboRenderPassDescriptor descriptor(
                {t.Track(CreateAttachment().CreateView(), "color attachment")},
                t.Track(CreateAttachment(kDepthStencilFormat).CreateView(),
                        "depth-stencil attachment"));
            descriptor.occlusionQuerySet =
                t.Track(CreateOcclusionQuerySet(), "occlusion query set");
            wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
            pass.BeginOcclusionQuery(0);
            pass.SetPipeline(t.Track(CreateRenderPipeline(/*withDepthStencil=*/true), "pipeline"));
            pass.SetBindGroup(0,
                              t.Track(CreateBindGroup(wgpu::ShaderStage::Fragment), "bind group"));
            pass.SetVertexBuffer(0,
                                 t.Track(CreateBuffer(wgpu::BufferUsage::Vertex), "vertex buffer"));
            pass.SetIndexBuffer(t.Track(CreateBuffer(wgpu::BufferUsage::Index), "index buffer"),
                                wgpu::IndexFormat::Uint32);
            pass.DrawIndexed(3);
            pass.DrawIndirect(t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "indirect buffer"),
                              0);
            pass.DrawIndexedIndirect(
                t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "indexed indirect buffer"), 0);

            wgpu::Buffer multiIndirect =
                t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "multi-draw indirect buffer");
            wgpu::Buffer multiIndexedIndirect = t.Track(CreateBuffer(wgpu::BufferUsage::Indirect),
                                                        "multi-draw indexed indirect buffer");
            pass.MultiDrawIndirect(
                multiIndirect, 0, 1,
                t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "draw count buffer"), 0);
            pass.MultiDrawIndexedIndirect(
                multiIndexedIndirect, 0, 1,
                t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "indexed draw count buffer"), 0);
            // The draw count buffer is optional.
            pass.MultiDrawIndirect(multiIndirect, 0, 1, nullptr, 0);
            pass.MultiDrawIndexedIndirect(multiIndexedIndirect, 0, 1, nullptr, 0);

            pass.EndOcclusionQuery();
            pass.End();
        });
    }

    {
        SCOPED_TRACE("multisampled attachments and resolve target");
        ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
            utils::ComboRenderPassDescriptor descriptor(
                {t.Track(CreateAttachment(kColorFormat, 4).CreateView(),
                         "multisampled color attachment")},
                t.Track(CreateAttachment(kDepthStencilFormat, 4).CreateView(),
                        "multisampled depth-stencil attachment"));
            descriptor.cColorAttachments[0].resolveTarget =
                t.Track(CreateAttachment().CreateView(), "resolve target");
            encoder.BeginRenderPass(&descriptor).End();
        });
    }

    {
        SCOPED_TRACE("no-op render pass and zero-sized draws");
        ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
            utils::ComboRenderPassDescriptor descriptor(
                {t.Track(CreateAttachment().CreateView(), "color attachment")},
                t.Track(CreateAttachment(kDepthStencilFormat).CreateView(),
                        "depth-stencil attachment"));
            descriptor.cColorAttachments[0].loadOp = wgpu::LoadOp::Load;
            descriptor.cColorAttachments[0].storeOp = wgpu::StoreOp::Discard;
            descriptor.cDepthStencilAttachmentInfo.depthLoadOp = wgpu::LoadOp::Load;
            descriptor.cDepthStencilAttachmentInfo.depthStoreOp = wgpu::StoreOp::Discard;
            descriptor.cDepthStencilAttachmentInfo.stencilLoadOp = wgpu::LoadOp::Load;
            descriptor.cDepthStencilAttachmentInfo.stencilStoreOp = wgpu::StoreOp::Discard;
            wgpu::RenderPassEncoder pass = encoder.BeginRenderPass(&descriptor);
            pass.SetPipeline(CreateRenderPipeline(/*withDepthStencil=*/true));
            pass.SetVertexBuffer(0,
                                 t.Track(CreateBuffer(wgpu::BufferUsage::Vertex), "vertex buffer"));
            pass.Draw(0);
            pass.Draw(3, 0);
            pass.SetIndexBuffer(t.Track(CreateBuffer(wgpu::BufferUsage::Index), "index buffer"),
                                wgpu::IndexFormat::Uint32);
            pass.DrawIndexed(0);
            pass.DrawIndexed(3, 0);
            pass.MultiDrawIndirect(
                t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "zero-count multi-draw buffer"),
                0, 0,
                t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "zero-count draw count buffer"),
                0);
            pass.End();
        });
    }
}

// Render bundles keep their objects alive, and command buffers keep alive the bundles they execute.
TEST_F(CommandBufferLifetimeTest, RenderBundle) {
    {
        SCOPED_TRACE("bundle contents");
        ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
            wgpu::RenderBundleEncoder bundleEncoder = CreateRenderBundleEncoder();
            bundleEncoder.SetPipeline(t.Track(CreateRenderPipeline(), "pipeline"));
            bundleEncoder.SetBindGroup(
                0, t.Track(CreateBindGroup(wgpu::ShaderStage::Fragment), "bind group"));
            bundleEncoder.SetVertexBuffer(
                0, t.Track(CreateBuffer(wgpu::BufferUsage::Vertex), "vertex buffer"));
            bundleEncoder.DrawIndirect(
                t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "indirect buffer"), 0);
            bundleEncoder.SetIndexBuffer(
                t.Track(CreateBuffer(wgpu::BufferUsage::Index), "index buffer"),
                wgpu::IndexFormat::Uint32);
            bundleEncoder.DrawIndexedIndirect(
                t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "indexed indirect buffer"), 0);
            wgpu::RenderBundle bundle = bundleEncoder.Finish();

            wgpu::RenderPassEncoder pass = BeginRenderPass(encoder);
            pass.ExecuteBundles(1, &bundle);
            pass.End();
        });
    }

    // Track the bundle itself separately from its contents: holding a handle to the bundle in the
    // same Tracker as its pipeline/buffers would keep those contents alive and mask a missing ref.
    {
        SCOPED_TRACE("render bundle itself");
        ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
            wgpu::RenderBundleEncoder bundleEncoder = CreateRenderBundleEncoder();
            bundleEncoder.SetPipeline(CreateRenderPipeline());
            bundleEncoder.Draw(3);
            wgpu::RenderBundle bundle = t.Track(bundleEncoder.Finish(), "render bundle");

            wgpu::RenderPassEncoder pass = BeginRenderPass(encoder);
            pass.ExecuteBundles(1, &bundle);
            pass.End();
        });
    }

    {
        SCOPED_TRACE("no-op and empty render bundles");
        ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
            wgpu::RenderBundleEncoder bundleEncoder = CreateRenderBundleEncoder();
            bundleEncoder.SetPipeline(CreateRenderPipeline());
            bundleEncoder.SetVertexBuffer(0, t.Track(CreateBuffer(wgpu::BufferUsage::Vertex),
                                                     "vertex buffer of the no-op render bundle"));
            bundleEncoder.Draw(0);
            const std::array<wgpu::RenderBundle, 2> bundles = {
                bundleEncoder.Finish(),
                t.Track(CreateRenderBundleEncoder().Finish(), "empty render bundle")};

            wgpu::RenderPassEncoder pass = BeginRenderPass(encoder);
            pass.ExecuteBundles(bundles.size(), bundles.data());
            pass.End();
        });
    }
}

TEST_F(CommandBufferLifetimeTest, ComputePass) {
    {
        SCOPED_TRACE("dispatch and indirect dispatch");
        ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
            wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
            pass.SetPipeline(t.Track(CreateComputePipelineUsingBindGroup(), "pipeline"));
            pass.SetBindGroup(0,
                              t.Track(CreateBindGroup(wgpu::ShaderStage::Compute), "bind group"));
            pass.DispatchWorkgroups(1);
            pass.DispatchWorkgroupsIndirect(
                t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "indirect buffer"), 0);
            pass.End();
        });
    }

    {
        SCOPED_TRACE("zero-sized dispatches");
        ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
            wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
            pass.SetPipeline(CreateComputePipelineUsingBindGroup());
            pass.SetBindGroup(0, CreateBindGroup(wgpu::ShaderStage::Compute,
                                                 t.Track(CreateBuffer(wgpu::BufferUsage::Uniform),
                                                         "uniform buffer of the bind group")));
            pass.DispatchWorkgroups(0);
            pass.DispatchWorkgroups(1, 0, 1);
            pass.DispatchWorkgroups(1, 1, 0);
            pass.End();
        });
    }
}

// Resources bound in bind groups (buffers, texture views, samplers, external textures) are kept
// alive through the bind groups in both render and compute passes.
TEST_F(CommandBufferLifetimeTest, BindGroupResources) {
    ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
        wgpu::Buffer buffer = t.Track(CreateBuffer(wgpu::BufferUsage::Storage), "storage buffer");
        wgpu::TextureView sampledView = t.Track(
            CreateTexture(wgpu::TextureUsage::TextureBinding).CreateView(), "sampled texture view");
        wgpu::TextureView storageView = t.Track(
            CreateTexture(wgpu::TextureUsage::StorageBinding).CreateView(), "storage texture view");
        wgpu::Sampler sampler = t.Track(CreateSampler(), "sampler");
        wgpu::ExternalTexture externalTexture =
            t.Track(utils::MakePassthroughExternalTexture(
                        device, CreateTexture(wgpu::TextureUsage::TextureBinding)),
                    "external texture");
        auto createBindGroup = [&](wgpu::ShaderStage stage) {
            wgpu::BindGroupLayout layout = utils::MakeBindGroupLayout(
                device, {{0, stage, wgpu::BufferBindingType::ReadOnlyStorage},
                         {1, stage, wgpu::TextureSampleType::Float},
                         {2, stage, wgpu::StorageTextureAccess::WriteOnly, kColorFormat},
                         {3, stage, wgpu::SamplerBindingType::Filtering},
                         {4, stage, &utils::kExternalTextureBindingLayout}});
            return utils::MakeBindGroup(device, layout,
                                        {{0, buffer},
                                         {1, sampledView},
                                         {2, storageView},
                                         {3, sampler},
                                         {4, externalTexture}});
        };
        {
            wgpu::RenderPassEncoder pass = BeginRenderPass(encoder);
            pass.SetPipeline(CreateRenderPipeline());
            pass.SetBindGroup(0, createBindGroup(wgpu::ShaderStage::Fragment));
            pass.Draw(3);
            pass.End();
        }
        {
            wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
            pass.SetPipeline(CreateComputePipeline());
            pass.SetBindGroup(0, createBindGroup(wgpu::ShaderStage::Compute));
            pass.DispatchWorkgroups(1);
            pass.End();
        }
    });
}

// SetResourceUsage() records no work that uses the objects, but adds them to the usages read by
// Submit().
TEST_F(CommandBufferLifetimeTest, SetResourceUsage) {
    auto createResourceTable = [&] {
        wgpu::ResourceTableDescriptor descriptor;
        descriptor.size = 1;
        return device.CreateResourceTable(&descriptor);
    };
    ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
        wgpu::UsageBindingResource encoderResource = {
            .texture = t.Track(CreateTexture(wgpu::TextureUsage::TextureBinding),
                               "command encoder texture")};
        encoder.SetResourceUsage(t.Track(createResourceTable(), "command encoder resource table"),
                                 &encoderResource, wgpu::ResourceTableUsage::ReadOnly);
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        wgpu::UsageBindingResource passResource = {
            .texture =
                t.Track(CreateTexture(wgpu::TextureUsage::TextureBinding), "compute pass texture")};
        pass.SetResourceUsage(t.Track(createResourceTable(), "compute pass resource table"),
                              &passResource, wgpu::ResourceTableUsage::ReadOnly);
        pass.End();
    });
}

// State set in passes that is never drawn/dispatched, overwritten before use, or unset with null
// must still be kept alive because its resources are in the pass usages.
TEST_F(CommandBufferLifetimeTest, UnusedOverwrittenAndUnsetState) {
    {
        SCOPED_TRACE("state without draw or dispatch");
        ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
            {
                wgpu::RenderPassEncoder pass = BeginRenderPass(encoder);
                pass.SetVertexBuffer(
                    0, t.Track(CreateBuffer(wgpu::BufferUsage::Vertex), "vertex buffer"));
                pass.SetIndexBuffer(t.Track(CreateBuffer(wgpu::BufferUsage::Index), "index buffer"),
                                    wgpu::IndexFormat::Uint32);
                pass.SetBindGroup(
                    0, CreateBindGroup(wgpu::ShaderStage::Fragment,
                                       t.Track(CreateBuffer(wgpu::BufferUsage::Uniform),
                                               "uniform buffer of the render bind group")));
                pass.End();
            }
            {
                wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
                pass.SetBindGroup(
                    0, CreateBindGroup(wgpu::ShaderStage::Compute,
                                       t.Track(CreateBuffer(wgpu::BufferUsage::Uniform),
                                               "uniform buffer of the compute bind group")));
                pass.End();
            }
        });
    }

    {
        SCOPED_TRACE("overwritten state");
        ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
            {
                wgpu::RenderPassEncoder pass = BeginRenderPass(encoder);
                pass.SetPipeline(CreateRenderPipeline());
                pass.SetVertexBuffer(
                    0, t.Track(CreateBuffer(wgpu::BufferUsage::Vertex), "vertex buffer"));
                pass.SetVertexBuffer(0, CreateBuffer(wgpu::BufferUsage::Vertex));
                pass.SetIndexBuffer(t.Track(CreateBuffer(wgpu::BufferUsage::Index), "index buffer"),
                                    wgpu::IndexFormat::Uint32);
                pass.SetIndexBuffer(CreateBuffer(wgpu::BufferUsage::Index),
                                    wgpu::IndexFormat::Uint32);
                pass.SetBindGroup(
                    0, CreateBindGroup(wgpu::ShaderStage::Fragment,
                                       t.Track(CreateBuffer(wgpu::BufferUsage::Uniform),
                                               "uniform buffer of the render bind group")));
                pass.SetBindGroup(0, CreateBindGroup(wgpu::ShaderStage::Fragment));
                pass.DrawIndexed(3);
                pass.End();
            }
            {
                wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
                pass.SetPipeline(CreateComputePipelineUsingBindGroup());
                pass.SetBindGroup(
                    0, CreateBindGroup(wgpu::ShaderStage::Compute,
                                       t.Track(CreateBuffer(wgpu::BufferUsage::Uniform),
                                               "uniform buffer of the compute bind group")));
                pass.SetBindGroup(0, CreateBindGroup(wgpu::ShaderStage::Compute));
                pass.DispatchWorkgroups(1);
                pass.End();
            }
        });
    }

    {
        SCOPED_TRACE("unset state");
        ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
            {
                wgpu::RenderPassEncoder pass = BeginRenderPass(encoder);
                pass.SetPipeline(CreateRenderPipeline());
                pass.SetVertexBuffer(
                    0, t.Track(CreateBuffer(wgpu::BufferUsage::Vertex), "vertex buffer"));
                pass.SetVertexBuffer(0, nullptr);
                pass.SetBindGroup(
                    0, CreateBindGroup(wgpu::ShaderStage::Fragment,
                                       t.Track(CreateBuffer(wgpu::BufferUsage::Uniform),
                                               "uniform buffer of the render bind group")));
                pass.SetBindGroup(0, nullptr);
                pass.Draw(3);
                pass.End();
            }
            {
                wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
                pass.SetPipeline(CreateComputePipeline());
                pass.SetBindGroup(
                    0, CreateBindGroup(wgpu::ShaderStage::Compute,
                                       t.Track(CreateBuffer(wgpu::BufferUsage::Uniform),
                                               "uniform buffer of the compute bind group")));
                pass.SetBindGroup(0, nullptr);
                pass.DispatchWorkgroups(1);
                pass.End();
            }
        });
    }
}

// Reusing the same objects across copies, passes, and a render bundle in one command buffer.
TEST_F(CommandBufferLifetimeTest, SameObjectReused) {
    ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
        wgpu::Buffer buffer =
            t.Track(CreateBuffer(wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst |
                                 wgpu::BufferUsage::Vertex | wgpu::BufferUsage::Indirect),
                    "buffer");
        wgpu::RenderPipeline renderPipeline = t.Track(CreateRenderPipeline(), "render pipeline");
        wgpu::Buffer other = CreateCopyBuffer();

        wgpu::RenderBundleEncoder bundleEncoder = CreateRenderBundleEncoder();
        bundleEncoder.SetPipeline(renderPipeline);
        bundleEncoder.SetVertexBuffer(0, buffer);
        bundleEncoder.Draw(3);
        wgpu::RenderBundle bundle = bundleEncoder.Finish();

        encoder.CopyBufferToBuffer(other, 0, buffer, 0, 16);
        for (uint32_t i = 0; i < 2; ++i) {
            wgpu::RenderPassEncoder pass = BeginRenderPass(encoder);
            pass.ExecuteBundles(1, &bundle);
            pass.SetPipeline(renderPipeline);
            pass.SetVertexBuffer(0, buffer);
            pass.Draw(3);
            pass.DrawIndirect(buffer, 0);
            pass.End();
        }
        wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
        pass.SetPipeline(CreateComputePipeline());
        pass.DispatchWorkgroupsIndirect(buffer, 0);
        pass.End();
        encoder.CopyBufferToBuffer(buffer, 0, other, 0, 16);
    });
}

// Two encoders using the same objects in an interleaved way each keep them alive.
TEST_F(CommandBufferLifetimeTest, InterleavedEncoders) {
    // Checks each command buffer alone by submitting the other one first.
    for (bool firstSubmittedFirst : {true, false}) {
        SCOPED_TRACE(firstSubmittedFirst ? "first one submitted first"
                                         : "second one submitted first");
        Tracker tracker;
        wgpu::Buffer buffer = tracker.Track(CreateCopyBuffer(), "buffer");
        wgpu::Buffer other = tracker.Track(CreateCopyBuffer(), "other buffer");
        const std::vector<uint64_t> base = tracker.RefCounts();
        wgpu::CommandEncoder encoder1 = device.CreateCommandEncoder();
        wgpu::CommandEncoder encoder2 = device.CreateCommandEncoder();
        encoder1.CopyBufferToBuffer(buffer, 0, other, 0, 4);
        encoder2.CopyBufferToBuffer(buffer, 0, other, 0, 4);
        encoder1.CopyBufferToBuffer(buffer, 4, other, 4, 4);
        encoder2.ClearBuffer(buffer, 0, 4);
        encoder1.ClearBuffer(other, 0, 4);
        wgpu::CommandBuffer commands1 = encoder1.Finish();
        wgpu::CommandBuffer commands2 = encoder2.Finish();
        encoder1 = nullptr;
        encoder2 = nullptr;
        if (!firstSubmittedFirst) {
            std::swap(commands1, commands2);
        }

        Submit(commands1);
        const std::vector<uint64_t> counts = tracker.RefCounts();
        Submit(commands2);
        tracker.ExpectReleasedSince(counts, "the command buffer submitted last", base);
    }
}

// The same render bundle executed by two command buffers stays alive until both are destroyed.
TEST_F(CommandBufferLifetimeTest, RenderBundleInTwoCommandBuffers) {
    auto encodeBundle = [&](const wgpu::RenderBundle& bundle) {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        wgpu::RenderPassEncoder pass = BeginRenderPass(encoder);
        pass.ExecuteBundles(1, &bundle);
        pass.End();
        return encoder.Finish();
    };

    for (bool trackBundle : {false, true}) {
        SCOPED_TRACE(trackBundle ? "tracking bundle" : "tracking bundle contents");
        Tracker tracker;
        wgpu::RenderBundle bundle;
        {
            wgpu::RenderBundleEncoder bundleEncoder = CreateRenderBundleEncoder();
            wgpu::RenderPipeline pipeline = CreateRenderPipeline();
            if (!trackBundle) {
                tracker.Track(pipeline, "bundle's pipeline");
            }
            bundleEncoder.SetPipeline(pipeline);
            bundleEncoder.Draw(3);
            bundle = bundleEncoder.Finish();
            if (trackBundle) {
                tracker.Track(bundle, "render bundle");
            }
        }
        wgpu::CommandBuffer commands1 = encodeBundle(bundle);
        wgpu::CommandBuffer commands2 = encodeBundle(bundle);
        bundle = nullptr;

        Submit(commands1);
        const std::vector<uint64_t> counts = tracker.RefCounts();
        Submit(commands2);
        tracker.ExpectReleasedSince(counts, "the second command buffer");
    }
}

// Encoders dropped with a pass still open, and render bundle encoders dropped without Finish(),
// release their objects.
TEST_F(CommandBufferLifetimeTest, EncoderDroppedWithoutFinish) {
    {
        SCOPED_TRACE("encoder with an open pass");
        Tracker tracker;
        wgpu::Buffer buffer = tracker.Track(CreateCopyBuffer(), "buffer");
        wgpu::RenderPipeline pipeline = tracker.Track(CreateRenderPipeline(), "pipeline");
        const std::vector<uint64_t> base = tracker.RefCounts();
        std::vector<uint64_t> counts;
        {
            wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
            encoder.CopyBufferToBuffer(buffer, 0, CreateCopyBuffer(), 0, 4);
            wgpu::RenderPassEncoder pass = BeginRenderPass(encoder);
            pass.SetPipeline(pipeline);
            counts = tracker.RefCounts();
        }
        tracker.ExpectReleasedSince(counts, "the encoder", base);
    }
    {
        SCOPED_TRACE("render bundle encoder");
        Tracker tracker;
        wgpu::Buffer vertexBuffer =
            tracker.Track(CreateBuffer(wgpu::BufferUsage::Vertex), "vertex buffer");
        wgpu::RenderPipeline pipeline = tracker.Track(CreateRenderPipeline(), "pipeline");
        const std::vector<uint64_t> base = tracker.RefCounts();
        std::vector<uint64_t> counts;
        {
            wgpu::RenderBundleEncoder bundleEncoder = CreateRenderBundleEncoder();
            bundleEncoder.SetPipeline(pipeline);
            bundleEncoder.SetVertexBuffer(0, vertexBuffer);
            bundleEncoder.Draw(3);
            counts = tracker.RefCounts();
        }
        tracker.ExpectReleasedSince(counts, "the render bundle encoder", base);
    }
    // Regression checks for https://crbug.com/chromium/1318792: destroying the device while an
    // un-ended pass holds the last references to pipelines or bind groups must not double-free.
    {
        SCOPED_TRACE("device destroyed with open render pass");
        WithTempDevice([&] {
            wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
            wgpu::RenderPassEncoder pass = BeginRenderPass(encoder);
            pass.SetPipeline(CreateRenderPipeline());
            pass.SetBindGroup(0, CreateBindGroup(wgpu::ShaderStage::Fragment));
            device.Destroy();
        });
    }
    {
        SCOPED_TRACE("device destroyed with open compute pass");
        WithTempDevice([&] {
            wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
            wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
            pass.SetPipeline(CreateComputePipeline());
            wgpu::BindGroupLayout layout = utils::MakeBindGroupLayout(
                device, {{0, wgpu::ShaderStage::Compute, wgpu::SamplerBindingType::Filtering}});
            pass.SetBindGroup(0, utils::MakeBindGroup(device, layout, {{0, CreateSampler()}}));
            device.Destroy();
        });
    }
}

// Encoders, command buffers, and render bundle encoders with encoding errors release their objects.
TEST_F(CommandBufferLifetimeTest, EncodingError) {
    Tracker tracker;
    wgpu::Buffer buffer = tracker.Track(CreateCopyBuffer(), "buffer");
    wgpu::Buffer other = tracker.Track(CreateCopyBuffer(), "other buffer");
    wgpu::Buffer vertexBuffer =
        tracker.Track(CreateBuffer(wgpu::BufferUsage::Vertex), "vertex buffer");
    wgpu::RenderPipeline pipeline = tracker.Track(CreateRenderPipeline(), "pipeline");
    const std::vector<uint64_t> base = tracker.RefCounts();
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        encoder.CopyBufferToBuffer(buffer, 0, other, 0, 4);
        // Invalid: the size isn't a multiple of 4.
        encoder.CopyBufferToBuffer(buffer, 0, other, 0, 3);
        wgpu::CommandBuffer commands;
        ASSERT_DEVICE_ERROR(commands = encoder.Finish());
        encoder = nullptr;
        EXPECT_TRUE(native::CheckIsErrorForTesting(commands.Get()));
        ASSERT_DEVICE_ERROR(Submit(commands));
    }
    tracker.ExpectRefCounts(base, "after an encoding error");
    {
        wgpu::CommandEncoder encoder = device.CreateCommandEncoder();
        encoder.CopyBufferToBuffer(buffer, 0, other, 0, 4);
        wgpu::RenderPassEncoder pass = BeginRenderPass(encoder);
        pass.SetPipeline(pipeline);
        pass.Draw(3);
        // Invalid: Finish() is called while the pass is still open.
        wgpu::CommandBuffer commands;
        ASSERT_DEVICE_ERROR(commands = encoder.Finish());
        EXPECT_TRUE(native::CheckIsErrorForTesting(commands.Get()));
    }
    tracker.ExpectRefCounts(base, "after Finish() with an open pass");
    {
        wgpu::RenderBundleEncoder bundleEncoder = CreateRenderBundleEncoder();
        bundleEncoder.SetPipeline(pipeline);
        bundleEncoder.SetVertexBuffer(0, vertexBuffer);
        bundleEncoder.Draw(3);
        // Invalid: the debug group isn't popped before Finish().
        bundleEncoder.PushDebugGroup("unbalanced");
        wgpu::RenderBundle bundle;
        ASSERT_DEVICE_ERROR(bundle = bundleEncoder.Finish());
        EXPECT_TRUE(native::CheckIsErrorForTesting(bundle.Get()));
    }
    tracker.ExpectRefCounts(base, "after a render bundle encoding error");
}

// Without validation, indirect commands use the application's indirect buffers directly instead of
// validated copies, so only the commands reference them.
class CommandBufferLifetimeSkipValidationTest : public CommandBufferLifetimeTest {
  protected:
    std::vector<const char*> GetEnabledToggles() override { return {"skip_validation"}; }
};

TEST_F(CommandBufferLifetimeSkipValidationTest, IndirectCommands) {
    ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
        {
            wgpu::RenderPassEncoder pass = BeginRenderPass(encoder);
            pass.SetPipeline(CreateRenderPipeline());
            pass.DrawIndirect(
                t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "draw indirect buffer"), 0);
            pass.SetIndexBuffer(CreateBuffer(wgpu::BufferUsage::Index), wgpu::IndexFormat::Uint32);
            pass.DrawIndexedIndirect(
                t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "indexed draw indirect buffer"),
                0);
            pass.End();
        }
        {
            wgpu::ComputePassEncoder pass = encoder.BeginComputePass();
            pass.SetPipeline(CreateComputePipeline());
            pass.DispatchWorkgroupsIndirect(
                t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "dispatch indirect buffer"), 0);
            pass.End();
        }
    });

    SCOPED_TRACE("indirect draws in a render bundle");
    ExpectKeptAlive([&](wgpu::CommandEncoder& encoder, Tracker& t) {
        wgpu::RenderBundleEncoder bundleEncoder = CreateRenderBundleEncoder();
        bundleEncoder.SetPipeline(CreateRenderPipeline());
        bundleEncoder.DrawIndirect(
            t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "draw indirect buffer"), 0);
        bundleEncoder.SetIndexBuffer(CreateBuffer(wgpu::BufferUsage::Index),
                                     wgpu::IndexFormat::Uint32);
        bundleEncoder.DrawIndexedIndirect(
            t.Track(CreateBuffer(wgpu::BufferUsage::Indirect), "indexed draw indirect buffer"), 0);
        wgpu::RenderBundle bundle = bundleEncoder.Finish();

        wgpu::RenderPassEncoder pass = BeginRenderPass(encoder);
        pass.ExecuteBundles(1, &bundle);
        pass.End();
    });
}

}  // anonymous namespace
}  // namespace dawn
