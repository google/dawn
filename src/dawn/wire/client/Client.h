// Copyright 2019 The Dawn & Tint Authors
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

#ifndef SRC_DAWN_WIRE_CLIENT_CLIENT_H_
#define SRC_DAWN_WIRE_CLIENT_CLIENT_H_

#include <webgpu/webgpu.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "dawn/wire/Wire.h"
#include "dawn/wire/WireClient.h"
#include "dawn/wire/WireCmd_autogen.h"
#include "dawn/wire/client/ClientBase_autogen.h"
#include "partition_alloc/pointers/raw_ptr.h"
#include "src/dawn/common/FutureUtils.h"
#include "src/dawn/common/LinkedList.h"
#include "src/dawn/common/MutexProtected.h"
#include "src/dawn/wire/ChunkedCommandSerializer.h"
#include "src/dawn/wire/WireDeserializeAllocator.h"
#include "src/dawn/wire/WireResult.h"
#include "src/dawn/wire/client/EventManager.h"
#include "src/dawn/wire/client/ObjectStore.h"
#include "src/utils/non_copyable.h"

namespace dawn::wire::client {

class Device;
class MemoryTransferService;
class EventManager;

// Extension point for commands that require post-serialization cleanup or arguments (e.g.
// releasing a MemoryHandle strictly after a teardown command is serialized). Specialize this
// functor struct for a specific command type with an operator()(Args&&) taking a NonCopyable
// movable struct to require callers of Client::SerializeCommand to pass it via move before any
// CommandExtensions, and to run cleanup strictly after command and extension serialization
// completes.
template <typename Cmd>
struct PostSerializeCommand {
    void operator()() const {}
};

class Client : public ClientBase {
  public:
    Client(CommandSerializer* serializer, MemoryTransferService* memoryTransferService);
    ~Client() override;

    // Make<T>(arg1, arg2, arg3) creates a new T, calling a constructor of the form:
    //
    //   T::T(ObjectBaseParams, arg1, arg2, arg3)
    template <typename T, typename... Args>
    Ref<T> Make(Args&&... args) {
        constexpr ObjectType type = ObjectTypeToTypeEnum<T>;

        ObjectBaseParams params = {this, mObjects[type].ReserveHandle()};
        Ref<T> object = AcquireRef(new T(params, std::forward<Args>(args)...));

        mObjects[type].Insert(object.Get(), this);

        return object;
    }

    void Unregister(ObjectBase* obj, ObjectType type);

    template <typename T>
    Ref<T> Get(ObjectId id) {
        return mObjects[ObjectTypeToTypeEnum<T>].Get(id).template Cast<Ref<T>>();
    }

    // ChunkedCommandHandler implementation
    bool HandleCommands(Span<const volatile std::byte> commands) override;

    void QueueCommands(Span<const volatile std::byte> commands);
    bool HandleQueuedCommands();

    template <typename Predicate>
    bool WaitForCommands(std::optional<std::chrono::steady_clock::time_point> deadline,
                         Predicate&& hasReadyEvent) {
        return mPendingCommands.ConstUse([&](auto pending) {
            return pending.WaitUntil(deadline, [&](const PendingCommands& p) {
                return !p.storage.empty() || hasReadyEvent();
            });
        });
    }

    MemoryTransferService* GetMemoryTransferService() const { return mMemoryTransferService; }

    ReservedBuffer ReserveBuffer(Device* device, const BufferDescriptor* descriptor);
    ReservedTexture ReserveTexture(Device* device, const TextureDescriptor* descriptor);
    ReservedSurface ReserveSurface(Instance* instance, const SurfaceCapabilities* capabilities);
    ReservedInstance ReserveInstance(const InstanceDescriptor* descriptor);

    void ReclaimBufferReservation(const ReservedBuffer& reservation);
    void ReclaimTextureReservation(const ReservedTexture& reservation);
    void ReclaimSurfaceReservation(const ReservedSurface& reservation);
    void ReclaimInstanceReservation(const ReservedInstance& reservation);

    template <typename Cmd, typename... Extensions>
        requires(!std::is_lvalue_reference_v<Cmd> &&
                 (IsCommandExtension<std::remove_cvref_t<Extensions>>::value && ...))
    void SerializeCommand(Cmd&& cmd, Extensions&&... extensions) {
        mSerializer.SerializeCommand(std::forward<Cmd>(cmd), *this,
                                     std::forward<Extensions>(extensions)...);
        PostSerializeCommand<std::remove_cvref_t<Cmd>>{}();
    }

    template <typename Cmd, typename PostArg, typename... Extensions>
        requires(!std::is_lvalue_reference_v<Cmd> && !std::is_lvalue_reference_v<PostArg> &&
                 !std::is_copy_constructible_v<std::remove_cvref_t<PostArg>> &&
                 !IsCommandExtension<std::remove_cvref_t<PostArg>>::value &&
                 (IsCommandExtension<std::remove_cvref_t<Extensions>>::value && ...))
    void SerializeCommand(Cmd&& cmd, PostArg&& postArg, Extensions&&... extensions) {
        mSerializer.SerializeCommand(std::forward<Cmd>(cmd), *this,
                                     std::forward<Extensions>(extensions)...);
        PostSerializeCommand<std::remove_cvref_t<Cmd>>{}(std::forward<PostArg>(postArg));
    }

    template <typename Cmd, typename... Args>
    void SerializeCommand(Cmd&, Args&&...) = delete;

    void Disconnect();
    bool IsDisconnected() const;

  private:
    bool MarkDisconnectedAndFreeCommands();
    void UnregisterAllObjects();
    void ReclaimReservation(ObjectBase* obj, ObjectType type);

    template <typename T>
    void ReclaimReservation(T* obj) {
        ReclaimReservation(obj, ObjectTypeToTypeEnum<T>);
    }

    template <typename Event, typename... ReadyArgs>
    WireResult SetFutureReady(Ref<Instance> instance, FutureID futureID, ReadyArgs&&... readyArgs) {
        // Validate that the future id is a valid id.
        if (futureID <= kNullFutureID) {
            return WireResult::FatalError;
        }

        if (instance == nullptr) {
            // The instance might have been deleted or recreated so this isn't an error.
            return WireResult::Success;
        }

        return instance->GetEventManager()
            .SetFutureReady<Event>(futureID, std::forward<ReadyArgs>(readyArgs)...)
            .IntoResult();
    }

#include "dawn/wire/client/ClientPrototypes_autogen.inc"

    struct PendingCommands {
        // Queued incoming server->client wire bytes (always multiples of kWireBufferAlignment).
        std::vector<std::byte> storage;
        // Reusable buffer swapped into `storage` on drain to avoid steady-state allocations.
        std::vector<std::byte> spare;
    };

    ChunkedCommandSerializer mSerializer;
    PerObjectType<ObjectStore> mObjects;
    std::unique_ptr<MemoryTransferService> mOwnedMemoryTransferService = nullptr;
    raw_ptr<MemoryTransferService> mMemoryTransferService = nullptr;
    std::atomic<bool> mDisconnected = false;
    MutexCondVarProtected<PendingCommands> mPendingCommands;
};

// Right now, the Cmds are implemented with dawn::wire::* structs, but throughout the client code,
// we are using dawn::wire::client::* structs. We don't currently generate helpers to go from
// dawn::wire::client::* -> dawn::wire::*, but we do generate helpers to go to/from both and the C
// API. This helper does the conversions to make that transition easier. If we ever decide to make
// the wire Cmd explicitly use the client side structs for client commands, we could potentially
// remove this helper.
template <typename T>
auto ToWireCmd(T&& value) {
    return dawn::wire::FromAPI(ToAPI(std::forward<T>(value)));
}

}  // namespace dawn::wire::client

#endif  // SRC_DAWN_WIRE_CLIENT_CLIENT_H_
