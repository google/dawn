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
#include <span>
#include <vector>

#include "dawn/wire/WireClient.h"
#include "gmock/gmock.h"
#include "src/dawn/common/StringViewUtils.h"
#include "src/dawn/tests/StringViewMatchers.h"
#include "src/dawn/tests/unittests/wire/WireFutureTest.h"
#include "src/dawn/tests/unittests/wire/WireTest.h"
#include "src/utils/compiler.h"

namespace dawn::wire {
namespace {

using ::testing::_;
using ::testing::EmptySizedString;
using ::testing::NonEmptySizedString;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::Sequence;
using ::testing::SizedString;
using ::testing::WithArg;

class WireWriteBufferTests : public WireTest {};

// Tests that commands are serialized properly when they are too large and need to be chunked.
TEST_F(WireWriteBufferTests, WriteBufferChunkedCommands) {
    WGPUBuffer apiBuffer = api.GetNewBuffer();

    // In order to create a command larger than the the maximum that is allowed to be serialized at
    // a time for a single command to force command chunking, use a value larger than the maximum
    // allocation size.
    static size_t kLargeAllocationSize = GetC2SMaxAllocationSize() + 16u;

    wgpu::BufferDescriptor desc = {};
    desc.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
    desc.size = kLargeAllocationSize;
    wgpu::Buffer buffer = device.CreateBuffer(&desc);
    EXPECT_CALL(api, DeviceCreateBuffer(apiDevice, _))
        .WillOnce(Return(apiBuffer))
        .RetiresOnSaturation();
    FlushClient();

    std::vector<uint8_t> expected(kLargeAllocationSize, 0b10101010);
    queue.WriteBuffer(buffer, 0, expected.data(), expected.size());

    EXPECT_CALL(api,
                QueueWriteBuffer(apiQueue, apiBuffer, 0, MatchesLambda([&](void const* actual) {
                                     // SAFETY: The write size is expected.size().
                                     auto actualData = DAWN_UNSAFE_BUFFERS(std::span(
                                         static_cast<const uint8_t*>(actual), expected.size()));
                                     return std::ranges::equal(expected, actualData);
                                 }),
                                 expected.size()))
        .Times(1);
    FlushClient();
}

using WireQueueTestBase = WireFutureTest<wgpu::QueueWorkDoneCallback<void>*>;
class WireQueueTests : public WireQueueTestBase {
  protected:
    void OnSubmittedWorkDone() {
        this->mFutureIDs.push_back(
            queue.OnSubmittedWorkDone(this->GetParam().callbackMode, this->mMockCb.Callback()).id);
    }
};

DAWN_INSTANTIATE_WIRE_FUTURE_TEST_P(WireQueueTests);

// Pending requests on the same object can be completed independently, in any order.
TEST_P(WireQueueTests, OnSubmittedWorkDoneOutOfOrder) {
    OnSubmittedWorkDone();
    OnSubmittedWorkDone();

    WGPUFuture firstFuture = {};
    WGPUFuture secondFuture = {};
    EXPECT_CALL(api, OnQueueOnSubmittedWorkDone(apiQueue, _, _))
        .WillOnce(SaveArg<2>(&firstFuture))
        .WillOnce(SaveArg<2>(&secondFuture));
    FlushClient();
    ASSERT_NE(firstFuture.id, secondFuture.id);

    // Only the second callback should run, even though the first request is still pending.
    api.CallQueueOnSubmittedWorkDoneCallback(apiQueue, WGPUQueueWorkDoneStatus_Error,
                                             ToOutputStringView("Second request"), secondFuture);
    FlushFutures();
    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb, Call(wgpu::QueueWorkDoneStatus::Error, SizedString("Second request")))
            .Times(1);

        FlushCallbacks();
    });

    // Completing the second request must leave the first callback available.
    api.CallQueueOnSubmittedWorkDoneCallback(apiQueue, WGPUQueueWorkDoneStatus_Success,
                                             ToOutputStringView("First request"), firstFuture);
    FlushFutures();
    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb, Call(wgpu::QueueWorkDoneStatus::Success, SizedString("First request")))
            .Times(1);

        FlushCallbacks();
    });
}

// Test that a successful OnSubmittedWorkDone call is forwarded to the client.
TEST_P(WireQueueTests, OnSubmittedWorkDoneSuccess) {
    OnSubmittedWorkDone();

    EXPECT_CALL(api, OnQueueOnSubmittedWorkDone(apiQueue, _, _))
        .WillOnce(WithArg<2>([&](WGPUFuture future) {
            api.CallQueueOnSubmittedWorkDoneCallback(apiQueue, WGPUQueueWorkDoneStatus_Success,
                                                     kEmptyOutputStringView, future);
        }));
    FlushClient();
    FlushFutures();

    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb, Call(wgpu::QueueWorkDoneStatus::Success, EmptySizedString())).Times(1);

        FlushCallbacks();
    });
}

// Test that an error OnSubmittedWorkDone call is forwarded as an error to the client.
TEST_P(WireQueueTests, OnSubmittedWorkDoneError) {
    OnSubmittedWorkDone();

    EXPECT_CALL(api, OnQueueOnSubmittedWorkDone(apiQueue, _, _))
        .WillOnce(WithArg<2>([&](WGPUFuture future) {
            api.CallQueueOnSubmittedWorkDoneCallback(apiQueue, WGPUQueueWorkDoneStatus_Error,
                                                     ToOutputStringView("Some message"), future);
        }));
    FlushClient();
    FlushFutures();

    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb, Call(wgpu::QueueWorkDoneStatus::Error, SizedString("Some message")))
            .Times(1);

        FlushCallbacks();
    });
}

// Test registering an OnSubmittedWorkDone then disconnecting the wire after the server responded to
// the client will call the callback with instance dropped.
TEST_P(WireQueueTests, OnSubmittedWorkDoneBeforeDisconnectAfterReply) {
    // On Async and Spontaneous mode, it is not possible to simulate this because on the server
    // reponse, the callback would also be fired.
    DAWN_SKIP_TEST_IF(IsSpontaneous());

    OnSubmittedWorkDone();

    EXPECT_CALL(api, OnQueueOnSubmittedWorkDone(apiQueue, _, _))
        .WillOnce(WithArg<2>([&](WGPUFuture future) {
            api.CallQueueOnSubmittedWorkDoneCallback(apiQueue, WGPUQueueWorkDoneStatus_Error,
                                                     ToOutputStringView("Some message"), future);
        }));
    FlushClient();
    FlushFutures();

    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb,
                    Call(wgpu::QueueWorkDoneStatus::CallbackCancelled, NonEmptySizedString()))
            .Times(1);

        GetWireClient()->Disconnect();
    });
}

// Test registering an OnSubmittedWorkDone then disconnecting the wire before the server responded
// to the client (i.e. before the event was ever ready) will call the callback with instance
// dropped.
TEST_P(WireQueueTests, OnSubmittedWorkDoneBeforeDisconnectBeforeReply) {
    OnSubmittedWorkDone();

    EXPECT_CALL(api, OnQueueOnSubmittedWorkDone(apiQueue, _, _))
        .WillOnce(WithArg<2>([&](WGPUFuture future) {
            api.CallQueueOnSubmittedWorkDoneCallback(apiQueue, WGPUQueueWorkDoneStatus_Error,
                                                     ToOutputStringView("Some message"), future);
        }));
    FlushClient();

    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb,
                    Call(wgpu::QueueWorkDoneStatus::CallbackCancelled, NonEmptySizedString()))
            .Times(1);

        GetWireClient()->Disconnect();
    });
}

// Test registering an OnSubmittedWorkDone after disconnecting the wire calls the callback with
// success.
TEST_P(WireQueueTests, OnSubmittedWorkDoneAfterDisconnect) {
    GetWireClient()->Disconnect();

    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb,
                    Call(wgpu::QueueWorkDoneStatus::CallbackCancelled, NonEmptySizedString()))
            .Times(1);

        OnSubmittedWorkDone();
    });
}

// Test that requests inside user callbacks before disconnect are called
TEST_P(WireQueueTests, OnSubmittedWorkDoneInsideCallbackBeforeDisconnect) {
    static constexpr size_t kNumRequests = 10;
    OnSubmittedWorkDone();

    EXPECT_CALL(api, OnQueueOnSubmittedWorkDone(apiQueue, _, _))
        .WillOnce(WithArg<2>([&](WGPUFuture future) {
            api.CallQueueOnSubmittedWorkDoneCallback(apiQueue, WGPUQueueWorkDoneStatus_Error,
                                                     ToOutputStringView("Some message"), future);
        }));
    FlushClient();

    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb,
                    Call(wgpu::QueueWorkDoneStatus::CallbackCancelled, NonEmptySizedString()))
            .Times(kNumRequests + 1)
            .WillOnce([&]() {
                for (size_t i = 0; i < kNumRequests; i++) {
                    OnSubmittedWorkDone();
                }
            })
            .WillRepeatedly(Return());

        GetWireClient()->Disconnect();
    });
}

// Test releasing the default queue, then its device. Both should be released when the device is
// released since the device holds a reference to the queue. Regression test for crbug.com/1332926.
TEST_F(WireQueueTests, DefaultQueueThenDeviceReleased) {
    // Note: The test fixture gets the default queue.

    // Release the queue which is the last external client reference.
    // The device still holds a reference.
    queue = nullptr;
    FlushClient();

    // Release the device which holds an internal reference to the queue.
    // Now, the queue and device should be released on the server.
    device = nullptr;

    EXPECT_CALL(api, QueueRelease(apiQueue));
    EXPECT_CALL(api, DeviceRelease(apiDevice));
    FlushClient();
}

// Test the device, then its default queue. The default queue should be released when its external
// reference is dropped since releasing the device drops the internal reference. Regression test
// for crbug.com/1332926.
TEST_F(WireQueueTests, DeviceThenDefaultQueueReleased) {
    // Note: The test fixture gets the default queue.

    // Release the device which holds an internal reference to the queue.
    // Now, the should be released on the server, but not the queue since
    // the default queue still has one external reference.
    device = nullptr;

    EXPECT_CALL(api, DeviceRelease(apiDevice));
    FlushClient();

    // Release the external queue reference. The queue should be released.
    queue = nullptr;
    EXPECT_CALL(api, QueueRelease(apiQueue));
    FlushClient();
}

// Test that QueueSubmit does an implicit call to OnSubmittedWorkDone for its own tracking, and that
// the call is received before any user call to OnSubmittedWorkDone.
TEST_P(WireQueueTests, QueueSubmitDoesOnSubmittedWorkDone) {
    Sequence s;

    uint32_t callbackIndex = 0;

    queue.Submit(0, nullptr);
    EXPECT_CALL(api, QueueSubmit(apiQueue, _, _)).InSequence(s);
    // The OnSubmittedWorkDone from the QueueSubmit will be answered with Success.
    EXPECT_CALL(api, OnQueueOnSubmittedWorkDone(apiQueue, _, _))
        .InSequence(s)
        .WillOnce(WithArg<2>([&](WGPUFuture future) {
            api.CallQueueOnSubmittedWorkDoneCallback(apiQueue, WGPUQueueWorkDoneStatus_Success,
                                                     kEmptyOutputStringView, future);
            ASSERT_EQ(0u, callbackIndex);
            callbackIndex++;
        }));

    // The user one will be answered with an error
    OnSubmittedWorkDone();
    EXPECT_CALL(api, OnQueueOnSubmittedWorkDone(apiQueue, _, _))
        .InSequence(s)
        .WillOnce(WithArg<2>([&](WGPUFuture future) {
            api.CallQueueOnSubmittedWorkDoneCallback(apiQueue, WGPUQueueWorkDoneStatus_Error,
                                                     ToOutputStringView("Some message"), future);
            ASSERT_EQ(1u, callbackIndex);
        }));

    FlushClient();
    FlushFutures();

    // Check that the user callback indeed got an error, so the second callback went to the user
    // OnSubmittedWorkDone, and the first one went to the implicit OnSubmittedWorkDone in
    // QueueSubmit.
    ExpectWireCallbacksWhen([&](auto& mockCb) {
        EXPECT_CALL(mockCb, Call(wgpu::QueueWorkDoneStatus::Error, SizedString("Some message")))
            .Times(1);

        FlushCallbacks();
    });
}

// Test that the implicit OnSubmittedWorkDone from QueueSubmit releases its reference to the queue
// even when it completes with a non-success status. Otherwise the queue would be leaked and never
// released on the server.
TEST_F(WireQueueTests, QueueSubmitWorkDoneErrorDoesNotLeakQueue) {
    queue.Submit(0, nullptr);
    EXPECT_CALL(api, QueueSubmit(apiQueue, _, _));
    EXPECT_CALL(api, OnQueueOnSubmittedWorkDone(apiQueue, _, _))
        .WillOnce(WithArg<2>([&](WGPUFuture future) {
            api.CallQueueOnSubmittedWorkDoneCallback(apiQueue, WGPUQueueWorkDoneStatus_Error,
                                                     ToOutputStringView("Some message"), future);
        }));
    FlushClient();

    // The implicit callback uses AllowSpontaneous, so it is called when the server is flushed.
    FlushServer();

    // Drop all external references. The queue should be released.
    queue = nullptr;
    device = nullptr;

    EXPECT_CALL(api, QueueRelease(apiQueue));
    EXPECT_CALL(api, DeviceRelease(apiDevice));
    FlushClient();
}

// Only one default queue is supported now so we cannot test ~Queue triggering ClearAllCallbacks
// since it is always destructed after the test TearDown, and we cannot create a new queue obj
// with wgpuDeviceGetQueue

}  // anonymous namespace
}  // namespace dawn::wire
