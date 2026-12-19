// Copyright 2020 The Dawn & Tint Authors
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

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <future>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <utility>
#include <vector>

#include "dawn/dawn_proc.h"
#include "dawn/native/DawnNative.h"
#include "dawn/wire/WireClient.h"
#include "dawn/wire/WireServer.h"
#include "src/dawn/common/StringViewUtils.h"
#include "src/dawn/tests/StringViewMatchers.h"
#include "src/dawn/tests/unittests/wire/WireFutureTest.h"
#include "src/dawn/tests/unittests/wire/WireTest.h"
#include "src/dawn/utils/TerribleCommandBuffer.h"
#include "src/dawn/wire/server/Server.h"

namespace dawn::wire {
namespace {

using ::testing::_;
using ::testing::EmptySizedString;
using ::testing::IsNull;
using ::testing::NonEmptySizedString;
using ::testing::NotNull;
using ::testing::Return;
using ::testing::SizedString;
using ::testing::WithArg;

using WireCreateComputePipelineAsyncTestBase =
    WireFutureTest<wgpu::CreateComputePipelineAsyncCallback<void>*>;
class WireCreateComputePipelineAsyncTest : public WireCreateComputePipelineAsyncTestBase {
  protected:
    void CreateComputePipelineAsync(wgpu::ComputePipelineDescriptor const* desc) {
        this->mFutureIDs.push_back(device
                                       .CreateComputePipelineAsync(desc,
                                                                   this->GetParam().callbackMode,
                                                                   this->mMockCb.Callback())
                                       .id);
    }

    // Sets up default descriptors to use in the tests.
    void SetUp() override {
        WireCreateComputePipelineAsyncTestBase::SetUp();

        apiPipeline = api.GetNewComputePipeline();

        wgpu::ShaderModuleDescriptor shaderDesc = {};
        mShader = device.CreateShaderModule(&shaderDesc);
        mApiShader = api.GetNewShaderModule();
        EXPECT_CALL(api, DeviceCreateShaderModule(apiDevice, _)).WillOnce(Return(mApiShader));
        FlushClient();

        mDescriptor.compute.module = mShader;
    }

    void TearDown() override {
        // We must lose all references to objects before calling parent TearDown to avoid
        // referencing the proc table after it gets cleared.
        mDescriptor = {};
        mShader = nullptr;

        WireCreateComputePipelineAsyncTestBase::TearDown();
    }

    wgpu::ShaderModule mShader;
    WGPUShaderModule mApiShader = nullptr;
    wgpu::ComputePipelineDescriptor mDescriptor = {};

    // A successfully created pipeline.
    WGPUComputePipeline apiPipeline = nullptr;
};

using WireCreateRenderPipelineAsyncTestBase =
    WireFutureTest<wgpu::CreateRenderPipelineAsyncCallback<void>*>;
class WireCreateRenderPipelineAsyncTest : public WireCreateRenderPipelineAsyncTestBase {
  protected:
    void CreateRenderPipelineAsync(wgpu::RenderPipelineDescriptor const* desc) {
        this->mFutureIDs.push_back(device
                                       .CreateRenderPipelineAsync(desc,
                                                                  this->GetParam().callbackMode,
                                                                  this->mMockCb.Callback())
                                       .id);
    }

    // Sets up default descriptors to use in the tests.
    void SetUp() override {
        WireCreateRenderPipelineAsyncTestBase::SetUp();

        apiPipeline = api.GetNewRenderPipeline();

        wgpu::ShaderModuleDescriptor shaderDesc = {};
        mShader = device.CreateShaderModule(&shaderDesc);
        mApiShader = api.GetNewShaderModule();
        EXPECT_CALL(api, DeviceCreateShaderModule(apiDevice, _)).WillOnce(Return(mApiShader));
        FlushClient();

        mDescriptor.vertex.module = mShader;
        mFragment.module = mShader;
        mDescriptor.fragment = &mFragment;
    }

    void TearDown() override {
        // We must lose all references to objects before calling parent TearDown to avoid
        // referencing the proc table after it gets cleared.
        mDescriptor = {};
        mFragment = {};
        mShader = nullptr;

        WireCreateRenderPipelineAsyncTestBase::TearDown();
    }

    wgpu::ShaderModule mShader;
    WGPUShaderModule mApiShader = nullptr;
    wgpu::FragmentState mFragment = {};
    wgpu::RenderPipelineDescriptor mDescriptor = {};

    // A successfully created pipeline.
    WGPURenderPipeline apiPipeline = nullptr;
};

DAWN_INSTANTIATE_WIRE_FUTURE_TEST_P(WireCreateComputePipelineAsyncTest);
DAWN_INSTANTIATE_WIRE_FUTURE_TEST_P(WireCreateRenderPipelineAsyncTest);

// Test when creating a compute pipeline with CreateComputePipelineAsync() successfully.
TEST_P(WireCreateComputePipelineAsyncTest, CreateSuccess) {
    CreateComputePipelineAsync(&mDescriptor);

    EXPECT_CALL(api, OnDeviceCreateComputePipelineAsync(apiDevice, _, _, _))
        .WillOnce(WithArg<3>([&](WGPUFuture future) {
            api.CallDeviceCreateComputePipelineAsyncCallback(
                apiDevice, WGPUCreatePipelineAsyncStatus_Success, apiPipeline,
                kEmptyOutputStringView, future);
        }));

    FlushClient();
    FlushFutures();
    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb,
                    Call(wgpu::CreatePipelineAsyncStatus::Success, NotNull(), SizedString("")))
            .Times(1);

        FlushCallbacks();
    });
}

// Test when creating a render pipeline with CreateRenderPipelineAsync() successfully.
TEST_P(WireCreateRenderPipelineAsyncTest, CreateSuccess) {
    CreateRenderPipelineAsync(&mDescriptor);

    EXPECT_CALL(api, OnDeviceCreateRenderPipelineAsync(apiDevice, _, _, _))
        .WillOnce(WithArg<3>([&](WGPUFuture future) {
            api.CallDeviceCreateRenderPipelineAsyncCallback(
                apiDevice, WGPUCreatePipelineAsyncStatus_Success, apiPipeline,
                kEmptyOutputStringView, future);
        }));

    FlushClient();
    FlushFutures();
    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb,
                    Call(wgpu::CreatePipelineAsyncStatus::Success, NotNull(), EmptySizedString()))
            .Times(1);

        FlushCallbacks();
    });
}

// Test when creating a compute pipeline with CreateComputePipelineAsync() results in an error.
TEST_P(WireCreateComputePipelineAsyncTest, CreateError) {
    CreateComputePipelineAsync(&mDescriptor);

    EXPECT_CALL(api, OnDeviceCreateComputePipelineAsync(apiDevice, _, _, _))
        .WillOnce(WithArg<3>([&](WGPUFuture future) {
            api.CallDeviceCreateComputePipelineAsyncCallback(
                apiDevice, WGPUCreatePipelineAsyncStatus_ValidationError, nullptr,
                ToOutputStringView("Some error message"), future);
        }));

    FlushClient();
    FlushFutures();
    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb, Call(wgpu::CreatePipelineAsyncStatus::ValidationError, IsNull(),
                                 SizedString("Some error message")))
            .Times(1);

        FlushCallbacks();
    });
}

// Test when creating a render pipeline with CreateRenderPipelineAsync() results in an error.
TEST_P(WireCreateRenderPipelineAsyncTest, CreateError) {
    CreateRenderPipelineAsync(&mDescriptor);

    EXPECT_CALL(api, OnDeviceCreateRenderPipelineAsync(apiDevice, _, _, _))
        .WillOnce(WithArg<3>([&](WGPUFuture future) {
            api.CallDeviceCreateRenderPipelineAsyncCallback(
                apiDevice, WGPUCreatePipelineAsyncStatus_ValidationError, nullptr,
                ToOutputStringView("Some error message"), future);
        }));

    FlushClient();
    FlushFutures();
    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb, Call(wgpu::CreatePipelineAsyncStatus::ValidationError, IsNull(),
                                 SizedString("Some error message")))
            .Times(1);

        FlushCallbacks();
    });
}

// Test that registering a callback then wire disconnect calls the callback with
// CallbackCancelled.
TEST_P(WireCreateComputePipelineAsyncTest, CreateThenDisconnect) {
    CreateComputePipelineAsync(&mDescriptor);

    EXPECT_CALL(api, OnDeviceCreateComputePipelineAsync(apiDevice, _, _, _))
        .WillOnce(WithArg<3>([&](WGPUFuture future) {
            api.CallDeviceCreateComputePipelineAsyncCallback(
                apiDevice, WGPUCreatePipelineAsyncStatus_Success, apiPipeline,
                kEmptyOutputStringView, future);
        }));

    FlushClient();
    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb, Call(wgpu::CreatePipelineAsyncStatus::CallbackCancelled, IsNull(),
                                 NonEmptySizedString()))
            .Times(1);

        GetWireClient()->Disconnect();
    });
}

// Test that registering a callback then wire disconnect calls the callback with
// CallbackCancelled.
TEST_P(WireCreateRenderPipelineAsyncTest, CreateThenDisconnect) {
    CreateRenderPipelineAsync(&mDescriptor);

    EXPECT_CALL(api, OnDeviceCreateRenderPipelineAsync(apiDevice, _, _, _))
        .WillOnce(WithArg<3>([&](WGPUFuture future) {
            api.CallDeviceCreateRenderPipelineAsyncCallback(
                apiDevice, WGPUCreatePipelineAsyncStatus_Success, apiPipeline,
                kEmptyOutputStringView, future);
        }));

    FlushClient();
    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb, Call(wgpu::CreatePipelineAsyncStatus::CallbackCancelled, IsNull(),
                                 NonEmptySizedString()))
            .Times(1);

        GetWireClient()->Disconnect();
    });
}

// Test that registering a callback after wire disconnect calls the callback with
// CallbackCancelled.
TEST_P(WireCreateComputePipelineAsyncTest, CreateAfterDisconnect) {
    GetWireClient()->Disconnect();

    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb, Call(wgpu::CreatePipelineAsyncStatus::CallbackCancelled, IsNull(),
                                 NonEmptySizedString()))
            .Times(1);

        CreateComputePipelineAsync(&mDescriptor);
    });
}

// Test that registering a callback after wire disconnect calls the callback with
// CallbackCancelled.
TEST_P(WireCreateRenderPipelineAsyncTest, CreateAfterDisconnect) {
    GetWireClient()->Disconnect();

    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb, Call(wgpu::CreatePipelineAsyncStatus::CallbackCancelled, IsNull(),
                                 NonEmptySizedString()))
            .Times(1);

        CreateRenderPipelineAsync(&mDescriptor);
    });
}

TEST_P(WireCreateComputePipelineAsyncTest, CreateInvalidThenDestroyDevice) {
    DAWN_SKIP_TEST_IF(IsSpontaneous());

    CreateComputePipelineAsync(&mDescriptor);

    EXPECT_CALL(api, OnDeviceCreateComputePipelineAsync(apiDevice, _, _, _))
        .WillOnce(WithArg<3>([&](WGPUFuture future) {
            api.CallDeviceCreateComputePipelineAsyncCallback(
                apiDevice, WGPUCreatePipelineAsyncStatus_ValidationError, nullptr,
                ToOutputStringView("Some error message"), future);
        }));

    FlushClient();

    EXPECT_CALL(api, DeviceDestroy(apiDevice)).WillOnce([&] {
        api.CallDeviceLostCallback(apiDevice, WGPUDeviceLostReason_Destroyed,
                                   ToOutputStringView("Device destroyed"));
    });

    device.Destroy();
    FlushClient();

    FlushFutures();
    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb,
                    Call(wgpu::CreatePipelineAsyncStatus::Success, NotNull(), SizedString("")))
            .Times(1);

        FlushCallbacks();
    });
}

TEST_P(WireCreateRenderPipelineAsyncTest, CreateInvalidThenDestroyDevice) {
    DAWN_SKIP_TEST_IF(IsSpontaneous());

    CreateRenderPipelineAsync(&mDescriptor);

    EXPECT_CALL(api, OnDeviceCreateRenderPipelineAsync(apiDevice, _, _, _))
        .WillOnce(WithArg<3>([&](WGPUFuture future) {
            api.CallDeviceCreateRenderPipelineAsyncCallback(
                apiDevice, WGPUCreatePipelineAsyncStatus_ValidationError, nullptr,
                ToOutputStringView("Some error message"), future);
        }));

    FlushClient();

    EXPECT_CALL(api, DeviceDestroy(apiDevice)).WillOnce([&] {
        api.CallDeviceLostCallback(apiDevice, WGPUDeviceLostReason_Destroyed,
                                   ToOutputStringView("Device destroyed"));
    });

    device.Destroy();
    FlushClient();

    FlushFutures();
    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb,
                    Call(wgpu::CreatePipelineAsyncStatus::Success, NotNull(), SizedString("")))
            .Times(1);

        FlushCallbacks();
    });
}

// Test that if the server is deleted before the callback, it forces the
// callback to complete.
TEST(WireCreatePipelineAsyncTestNullBackend, ServerDeletedBeforeCallback) {
    // This test sets up its own wire facilities, because unlike the other
    // tests which use mocks, this test needs the null backend and the
    // threadpool which automatically pushes async pipeline compilation
    // to completion. With mocks, we need to explicitly trigger callbacks,
    // but this test depends on triggering the async compilation from
    // *within* the wire server destructor.
    auto c2sBuf = std::make_unique<dawn::utils::TerribleCommandBuffer>();
    auto s2cBuf = std::make_unique<dawn::utils::TerribleCommandBuffer>();

    dawn::wire::WireServerDescriptor serverDesc = {};
    serverDesc.procs = &dawn::native::GetProcs();
    serverDesc.serializer = s2cBuf.get();

    auto wireServer = std::make_unique<dawn::wire::WireServer>(serverDesc);
    c2sBuf->SetHandler(wireServer.get());

    dawn::wire::WireClientDescriptor clientDesc = {};
    clientDesc.serializer = c2sBuf.get();

    auto wireClient = std::make_unique<dawn::wire::WireClient>(clientDesc);
    s2cBuf->SetHandler(wireClient.get());

    dawnProcSetProcs(&dawn::wire::client::GetProcs());

    auto reserved = wireClient->ReserveInstance();
    wgpu::Instance instance = wgpu::Instance::Acquire(reserved.instance);
    wireServer->InjectInstance(dawn::native::GetProcs().createInstance(nullptr), reserved.handle);

    wgpu::RequestAdapterOptions adapterOptions = {};
    adapterOptions.backendType = wgpu::BackendType::Null;

    wgpu::Adapter adapter;
    instance.RequestAdapter(&adapterOptions, wgpu::CallbackMode::AllowSpontaneous,
                            [&adapter](wgpu::RequestAdapterStatus, wgpu::Adapter result,
                                       wgpu::StringView) { adapter = std::move(result); });
    ASSERT_TRUE(c2sBuf->Flush());
    ASSERT_TRUE(s2cBuf->Flush());

    wgpu::DeviceDescriptor deviceDesc = {};
    wgpu::Device device;
    adapter.RequestDevice(&deviceDesc, wgpu::CallbackMode::AllowSpontaneous,
                          [&device](wgpu::RequestDeviceStatus, wgpu::Device result,
                                    wgpu::StringView) { device = std::move(result); });
    ASSERT_TRUE(c2sBuf->Flush());
    ASSERT_TRUE(s2cBuf->Flush());

    wgpu::ShaderSourceWGSL wgslDesc = {};
    wgslDesc.code.data = "@compute @workgroup_size(64) fn main() {}";

    wgpu::ShaderModuleDescriptor smDesc = {};
    smDesc.nextInChain = &wgslDesc;

    wgpu::ShaderModule sm = device.CreateShaderModule(&smDesc);

    wgpu::ComputePipelineDescriptor computeDesc = {};
    computeDesc.compute.module = sm;

    wgpu::ComputePipeline pipeline;
    device.CreateComputePipelineAsync(
        &computeDesc, wgpu::CallbackMode::AllowSpontaneous,
        [&pipeline](wgpu::CreatePipelineAsyncStatus, wgpu::ComputePipeline result,
                    wgpu::StringView) { pipeline = std::move(result); });
    ASSERT_TRUE(c2sBuf->Flush());

    // Delete the server. It should force async work to complete.
    c2sBuf->SetHandler(nullptr);
    wireServer.reset();

    ASSERT_TRUE(s2cBuf->Flush());
    ASSERT_NE(pipeline, nullptr);

    pipeline = nullptr;
    sm = nullptr;
    device = nullptr;
    adapter = nullptr;
    instance = nullptr;

    s2cBuf->SetHandler(nullptr);
}

// Regression test verifying that spontaneous async pipeline completion callbacks release
// ServerBase::mMutex after FillReservation and before SerializeCommand / GetCommandSpace.
TEST(WireCreatePipelineAsyncTestNullBackend, SpontaneousCallbacksUnlockServerMutexBeforeSerialize) {
    class CoordinatingSerializer final : public dawn::wire::CommandSerializer {
      public:
        void SetHandler(dawn::wire::CommandHandler* handler) {
            std::lock_guard<std::mutex> lock(mHandlerMutex);
            mHandler = handler;
        }

        void ArmSyncCheck(std::shared_ptr<dawn::wire::WireServer> server) {
            std::lock_guard<std::mutex> lock(mMutex);
            mServer = std::move(server);
            mAcquiredDuringSerialize = false;
        }

        bool SyncCheckSucceeded() {
            std::lock_guard<std::mutex> lock(mMutex);
            if (!mProbe.valid()) {
                return false;
            }
            // Join outside the wire callback, including if the lock was unavailable until return.
            mProbe.get();
            return mAcquiredDuringSerialize;
        }

        size_t GetMaximumAllocationSize() const override { return 65536; }

        std::optional<std::span<volatile std::byte>> GetCommandSpace(size_t size) override {
            {
                std::lock_guard<std::mutex> lock(mMutex);
                if (mServer) {
                    mProbe = std::async(std::launch::async, [server = std::move(mServer)] {
                        auto guard = server->GetImplForTesting()->GetGuard();
                    });
                    mAcquiredDuringSerialize =
                        mProbe.wait_for(std::chrono::seconds(2)) == std::future_status::ready;
                }
            }

            std::lock_guard<std::mutex> lock(mBufMutex);
            if (mOffset + size > mBuffer.size()) {
                return std::nullopt;
            }
            std::span<volatile std::byte> space(&mBuffer[mOffset], size);
            mOffset += size;
            return space;
        }

        bool Flush() override {
            std::vector<std::byte> pending;
            {
                std::lock_guard<std::mutex> lock(mBufMutex);
                if (mOffset > mFlushedOffset) {
                    const auto bytes =
                        std::span(mBuffer).subspan(mFlushedOffset, mOffset - mFlushedOffset);
                    pending.assign(bytes.begin(), bytes.end());
                    mFlushedOffset = mOffset;
                }
            }
            std::lock_guard<std::mutex> flushLock(mHandlerMutex);
            if (!pending.empty() && mHandler != nullptr) {
                return mHandler->HandleCommands(pending);
            }
            return true;
        }

      private:
        dawn::wire::CommandHandler* mHandler = nullptr;
        std::mutex mMutex;
        std::shared_ptr<dawn::wire::WireServer> mServer;
        std::future<void> mProbe;
        bool mAcquiredDuringSerialize = false;

        std::mutex mBufMutex;
        std::mutex mHandlerMutex;
        size_t mOffset = 0;
        size_t mFlushedOffset = 0;
        std::array<std::byte, 1 << 20> mBuffer{};
    };

    auto c2sBuf = std::make_unique<dawn::utils::TerribleCommandBuffer>();
    auto s2cBuf = std::make_unique<CoordinatingSerializer>();

    dawn::wire::WireServerDescriptor serverDesc = {};
    serverDesc.procs = &dawn::native::GetProcs();
    serverDesc.serializer = s2cBuf.get();
    serverDesc.useSpontaneousCallbacks = true;

    auto wireServer = std::make_shared<dawn::wire::WireServer>(serverDesc);
    c2sBuf->SetHandler(wireServer.get());

    dawn::wire::WireClientDescriptor clientDesc = {};
    clientDesc.serializer = c2sBuf.get();

    auto wireClient = std::make_unique<dawn::wire::WireClient>(clientDesc);
    s2cBuf->SetHandler(wireClient.get());

    dawnProcSetProcs(&dawn::wire::client::GetProcs());

    auto reserved = wireClient->ReserveInstance();
    wgpu::Instance instance = wgpu::Instance::Acquire(reserved.instance);
    dawn::native::Instance nativeInstance;
    ASSERT_TRUE(wireServer->InjectInstance(nativeInstance.Get(), reserved.handle));

    wgpu::RequestAdapterOptions adapterOptions = {};
    adapterOptions.backendType = wgpu::BackendType::Null;

    wgpu::Adapter adapter;
    instance.RequestAdapter(&adapterOptions, wgpu::CallbackMode::AllowSpontaneous,
                            [&adapter](wgpu::RequestAdapterStatus, wgpu::Adapter result,
                                       wgpu::StringView) { adapter = std::move(result); });
    ASSERT_TRUE(c2sBuf->Flush());
    ASSERT_TRUE(s2cBuf->Flush());

    wgpu::DeviceDescriptor deviceDesc = {};
    wgpu::Device device;
    adapter.RequestDevice(&deviceDesc, wgpu::CallbackMode::AllowSpontaneous,
                          [&device](wgpu::RequestDeviceStatus, wgpu::Device result,
                                    wgpu::StringView) { device = std::move(result); });
    ASSERT_TRUE(c2sBuf->Flush());
    ASSERT_TRUE(s2cBuf->Flush());

    wgpu::ShaderSourceWGSL wgslDesc = {};
    wgslDesc.code.data =
        "@compute @workgroup_size(64) fn cs() {}\n"
        "@vertex fn vs() -> @builtin(position) vec4f { return vec4f(0.0); }\n"
        "@fragment fn fs() -> @location(0) vec4f { return vec4f(1.0); }\n";
    wgpu::ShaderModuleDescriptor smDesc = {};
    smDesc.nextInChain = &wgslDesc;
    wgpu::ShaderModule sm = device.CreateShaderModule(&smDesc);

    ASSERT_TRUE(c2sBuf->Flush());
    ASSERT_TRUE(s2cBuf->Flush());

    wgpu::ComputePipelineDescriptor computeDesc = {};
    computeDesc.compute.module = sm;
    computeDesc.compute.entryPoint = "cs";

    wgpu::RenderPipelineDescriptor renderDesc = {};
    renderDesc.vertex.module = sm;
    renderDesc.vertex.entryPoint = "vs";
    wgpu::ColorTargetState colorTarget = {};
    colorTarget.format = wgpu::TextureFormat::RGBA8Unorm;
    wgpu::FragmentState fragState = {};
    fragState.module = sm;
    fragState.entryPoint = "fs";
    fragState.targetCount = 1;
    fragState.targets = &colorTarget;
    renderDesc.fragment = &fragState;

    // 1. Verify OnCreateComputePipelineAsyncCallback releases ServerBase::mMutex before Serialize.
    s2cBuf->ArmSyncCheck(wireServer);
    std::atomic<uint32_t> completed{0};
    std::vector<wgpu::ComputePipeline> computePipelines(17);
    device.CreateComputePipelineAsync(
        &computeDesc, wgpu::CallbackMode::AllowSpontaneous,
        [&](wgpu::CreatePipelineAsyncStatus status, wgpu::ComputePipeline result,
            wgpu::StringView) {
            EXPECT_EQ(status, wgpu::CreatePipelineAsyncStatus::Success);
            computePipelines[0] = std::move(result);
            completed.fetch_add(1, std::memory_order_release);
        });
    ASSERT_TRUE(c2sBuf->Flush());
    EXPECT_TRUE(s2cBuf->SyncCheckSucceeded());

    // 2. Verify OnCreateRenderPipelineAsyncCallback releases ServerBase::mMutex before Serialize.
    s2cBuf->ArmSyncCheck(wireServer);
    std::vector<wgpu::RenderPipeline> renderPipelines(17);
    device.CreateRenderPipelineAsync(
        &renderDesc, wgpu::CallbackMode::AllowSpontaneous,
        [&](wgpu::CreatePipelineAsyncStatus status, wgpu::RenderPipeline result,
            wgpu::StringView) {
            EXPECT_EQ(status, wgpu::CreatePipelineAsyncStatus::Success);
            renderPipelines[0] = std::move(result);
            completed.fetch_add(1, std::memory_order_release);
        });
    ASSERT_TRUE(c2sBuf->Flush());
    EXPECT_TRUE(s2cBuf->SyncCheckSucceeded());

    // 3. Verify OnDevicePopErrorScope releases ServerBase::mMutex before Serialize.
    s2cBuf->ArmSyncCheck(wireServer);
    bool poppedErrorScope = false;
    device.PushErrorScope(wgpu::ErrorFilter::Validation);
    device.PopErrorScope(
        wgpu::CallbackMode::AllowSpontaneous,
        [&](wgpu::PopErrorScopeStatus status, wgpu::ErrorType type, wgpu::StringView) {
            EXPECT_EQ(status, wgpu::PopErrorScopeStatus::Success);
            EXPECT_EQ(type, wgpu::ErrorType::NoError);
            poppedErrorScope = true;
        });
    ASSERT_TRUE(c2sBuf->Flush());
    EXPECT_TRUE(s2cBuf->SyncCheckSucceeded());
    EXPECT_TRUE(poppedErrorScope);

    // 4. Burst of 16 compute + 16 render async pipelines concurrently.
    for (uint32_t i = 0; i < 16; ++i) {
        device.CreateComputePipelineAsync(
            &computeDesc, wgpu::CallbackMode::AllowSpontaneous,
            [&, i](wgpu::CreatePipelineAsyncStatus status, wgpu::ComputePipeline result,
                   wgpu::StringView) {
                EXPECT_EQ(status, wgpu::CreatePipelineAsyncStatus::Success);
                computePipelines[1 + i] = std::move(result);
                completed.fetch_add(1, std::memory_order_release);
            });
        device.CreateRenderPipelineAsync(
            &renderDesc, wgpu::CallbackMode::AllowSpontaneous,
            [&, i](wgpu::CreatePipelineAsyncStatus status, wgpu::RenderPipeline result,
                   wgpu::StringView) {
                EXPECT_EQ(status, wgpu::CreatePipelineAsyncStatus::Success);
                renderPipelines[1 + i] = std::move(result);
                completed.fetch_add(1, std::memory_order_release);
            });
    }
    ASSERT_TRUE(c2sBuf->Flush());

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (completed.load(std::memory_order_acquire) < 34 &&
           std::chrono::steady_clock::now() < deadline) {
        std::this_thread::yield();
    }
    EXPECT_EQ(completed.load(std::memory_order_acquire), 34u);

    computePipelines.clear();
    renderPipelines.clear();
    sm = nullptr;
    device = nullptr;
    adapter = nullptr;
    instance = nullptr;
    c2sBuf->SetHandler(nullptr);
    wireServer.reset();
    s2cBuf->SetHandler(nullptr);
}

// Reset the wire server while its backend callback holds the last reference during serialization.
TEST(WireCreatePipelineAsyncTestNullBackend, ConcurrentServerResetDuringCallbackSerialize) {
    class BlockingSerializer final : public dawn::wire::CommandSerializer {
      public:
        void SetHandler(dawn::wire::CommandHandler* handler) {
            std::lock_guard<std::mutex> lock(mHandlerMutex);
            mHandler = handler;
        }

        void ArmGate() {
            std::lock_guard<std::mutex> lock(mGateMutex);
            mArmed = true;
            mEntered = false;
            mRelease = false;
        }

        bool WaitForEntry() {
            std::unique_lock<std::mutex> lock(mGateMutex);
            return mGateCv.wait_for(lock, std::chrono::seconds(2), [&] { return mEntered; });
        }

        void ReleaseGate() {
            {
                std::lock_guard<std::mutex> lock(mGateMutex);
                mRelease = true;
            }
            mGateCv.notify_all();
        }

        size_t GetMaximumAllocationSize() const override { return 65536; }

        std::optional<std::span<volatile std::byte>> GetCommandSpace(size_t size) override {
            bool shouldBlock = false;
            {
                std::lock_guard<std::mutex> lock(mGateMutex);
                if (mArmed) {
                    mArmed = false;
                    mEntered = true;
                    shouldBlock = true;
                }
            }
            if (shouldBlock) {
                mGateCv.notify_all();
                std::unique_lock<std::mutex> lock(mGateMutex);
                mGateCv.wait(lock, [&] { return mRelease; });
            }

            std::lock_guard<std::mutex> lock(mBufMutex);
            if (mOffset + size > mBuffer.size()) {
                return std::nullopt;
            }
            std::span<volatile std::byte> space(&mBuffer[mOffset], size);
            mOffset += size;
            return space;
        }

        bool Flush() override {
            std::vector<std::byte> pending;
            {
                std::lock_guard<std::mutex> lock(mBufMutex);
                if (mOffset > mFlushedOffset) {
                    const auto bytes =
                        std::span(mBuffer).subspan(mFlushedOffset, mOffset - mFlushedOffset);
                    pending.assign(bytes.begin(), bytes.end());
                    mFlushedOffset = mOffset;
                }
            }
            std::lock_guard<std::mutex> handlerLock(mHandlerMutex);
            if (!pending.empty() && mHandler != nullptr) {
                return mHandler->HandleCommands(pending);
            }
            return true;
        }

      private:
        std::mutex mGateMutex;
        std::condition_variable mGateCv;
        bool mArmed = false;
        bool mEntered = false;
        bool mRelease = false;

        std::mutex mHandlerMutex;
        dawn::wire::CommandHandler* mHandler = nullptr;

        std::mutex mBufMutex;
        size_t mOffset = 0;
        size_t mFlushedOffset = 0;
        std::array<std::byte, 1 << 20> mBuffer{};
    };

    auto c2sBuf = std::make_unique<dawn::utils::TerribleCommandBuffer>();
    auto s2cBuf = std::make_unique<BlockingSerializer>();

    // Capture the backend callback so the test can dispatch it after HandleCommands returns.
    static thread_local WGPUCreateComputePipelineAsyncCallbackInfo pending;
    DawnProcTable procs = dawn::native::GetProcs();
    procs.deviceCreateComputePipelineAsync =
        [](WGPUDevice, const WGPUComputePipelineDescriptor*,
           WGPUCreateComputePipelineAsyncCallbackInfo info) {
            pending = info;
            return WGPUFuture{};
        };
    dawn::wire::WireServerDescriptor serverDesc = {};
    serverDesc.procs = &procs;
    serverDesc.serializer = s2cBuf.get();
    serverDesc.useSpontaneousCallbacks = true;

    auto wireServer = std::make_unique<dawn::wire::WireServer>(serverDesc);
    c2sBuf->SetHandler(wireServer.get());

    dawn::wire::WireClientDescriptor clientDesc = {};
    clientDesc.serializer = c2sBuf.get();
    auto wireClient = std::make_unique<dawn::wire::WireClient>(clientDesc);
    s2cBuf->SetHandler(wireClient.get());

    dawnProcSetProcs(&dawn::wire::client::GetProcs());

    auto reserved = wireClient->ReserveInstance();
    wgpu::Instance instance = wgpu::Instance::Acquire(reserved.instance);
    dawn::native::Instance nativeInstance;
    ASSERT_TRUE(wireServer->InjectInstance(nativeInstance.Get(), reserved.handle));

    wgpu::RequestAdapterOptions adapterOptions = {};
    adapterOptions.backendType = wgpu::BackendType::Null;
    wgpu::Adapter adapter;
    instance.RequestAdapter(&adapterOptions, wgpu::CallbackMode::AllowSpontaneous,
                            [&adapter](wgpu::RequestAdapterStatus, wgpu::Adapter result,
                                       wgpu::StringView) { adapter = std::move(result); });
    ASSERT_TRUE(c2sBuf->Flush());
    ASSERT_TRUE(s2cBuf->Flush());

    wgpu::DeviceDescriptor deviceDesc = {};
    wgpu::Device device;
    adapter.RequestDevice(&deviceDesc, wgpu::CallbackMode::AllowSpontaneous,
                          [&device](wgpu::RequestDeviceStatus, wgpu::Device result,
                                    wgpu::StringView) { device = std::move(result); });
    ASSERT_TRUE(c2sBuf->Flush());
    ASSERT_TRUE(s2cBuf->Flush());

    wgpu::ShaderSourceWGSL wgslDesc = {};
    wgslDesc.code.data = "@compute @workgroup_size(1) fn cs() {}";
    wgpu::ShaderModuleDescriptor smDesc = {};
    smDesc.nextInChain = &wgslDesc;
    wgpu::ShaderModule sm = device.CreateShaderModule(&smDesc);
    ASSERT_TRUE(c2sBuf->Flush());
    ASSERT_TRUE(s2cBuf->Flush());

    wgpu::ComputePipelineDescriptor computeDesc = {};
    computeDesc.compute.module = sm;
    computeDesc.compute.entryPoint = "cs";

    device.CreateComputePipelineAsync(
        &computeDesc, wgpu::CallbackMode::AllowSpontaneous,
        [](wgpu::CreatePipelineAsyncStatus, wgpu::ComputePipeline, wgpu::StringView) {});

    ASSERT_TRUE(c2sBuf->Flush());
    const auto info = std::exchange(pending, {});
    ASSERT_NE(info.callback, nullptr);
    s2cBuf->ArmGate();
    std::thread callbackThread([info] {
        info.callback(WGPUCreatePipelineAsyncStatus_ValidationError, nullptr,
                      ToOutputStringView("Test error"), info.userdata1, info.userdata2);
    });
    bool entered = s2cBuf->WaitForEntry();
    if (entered) {
        s2cBuf->SetHandler(nullptr);
        c2sBuf->SetHandler(nullptr);
        wireServer.reset();
    }
    s2cBuf->ReleaseGate();
    callbackThread.join();
    ASSERT_TRUE(entered);

    sm = nullptr;
    device = nullptr;
    adapter = nullptr;
    instance = nullptr;
}

}  // anonymous namespace
}  // namespace dawn::wire
