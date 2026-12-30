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

#ifndef SRC_DAWN_WIRE_CLIENT_EVENTMANAGER_H_
#define SRC_DAWN_WIRE_CLIENT_EVENTMANAGER_H_

#include <atomic>
#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <utility>

#include "dawn/wire/client/wgpu_structs_autogen.h"
#include "partition_alloc/pointers/raw_ptr.h"
#include "src/dawn/common/FutureUtils.h"
#include "src/dawn/common/MutexProtected.h"
#include "src/dawn/common/Ref.h"
#include "src/dawn/common/RefCounted.h"
#include "src/dawn/wire/WireResult.h"
#include "src/utils/non_copyable.h"
#include "src/utils/non_movable.h"
#include "src/utils/span.h"

namespace dawn::wire::client {

class Client;

enum class EventType {
    CompilationInfo,
    CreateComputePipeline,
    CreateRenderPipeline,
    DeviceLost,
    MapAsync,
    PopErrorScope,
    RequestAdapter,
    RequestDevice,
    WorkDone,
};

// Implementations of TrackedEvents must implement the GetType, CompleteImpl, and ReadyHook
// functions. In most scenarios, the CompleteImpl function should call the callbacks while the
// ReadyHook should process and copy memory (if necessary) from the wire deserialization buffer
// into a local copy that can be readily used by the user callback. Specifically, the wire
// deserialization data is guaranteed to be alive when the ReadyHook is called, but not when
// CompleteImpl is called.
class TrackedEvent : public RefCounted {
  public:
    explicit TrackedEvent(WGPUCallbackMode mode);
    ~TrackedEvent() override;

    virtual EventType GetType() = 0;

    WGPUCallbackMode GetCallbackMode() const;

    bool IsReady() const;
    bool IsRunningOrComplete() const;

    // Transitions the event from |Pending| to |Ready| if it is still |Pending|.
    // Returns true iff this call performed the transition.
    bool SetReady();
    void Complete(FutureID futureID, EventCompletionType type);

  protected:
    virtual void CompleteImpl(FutureID futureID, EventCompletionType type) = 0;

    const WGPUCallbackMode mMode;
    enum class EventState {
        Pending,
        Ready,
        Running,
        Complete,
    };
    std::atomic<EventState> mEventState = EventState::Pending;
    std::once_flag mFlag;
};

// Subcomponent which tracks callback events for the Future-based callback
// entrypoints. All events from this instance (regardless of whether from an adapter, device, queue,
// etc.) are tracked here, and used by the instance-wide ProcessEvents and WaitAny entrypoints.
class EventManager final : NonMovable {
  public:
    using EventMap = std::map<FutureID, Ref<TrackedEvent>>;

    // Move-only result returned by SetFutureReady that holds the WireResult and any pending
    // AllowSpontaneous event. Callers must explicitly consume it via IntoResult(), which runs any
    // spontaneous callback and returns the WireResult. This gives callers control over when
    // spontaneous callbacks run (e.g. after serializing commands) and ensures neither the
    // WireResult nor spontaneous completion is accidentally ignored.
    class [[nodiscard]] ReadyEventResult : dawn::NonCopyable {
      public:
        explicit(false) ReadyEventResult(WireResult result);
        ReadyEventResult(ReadyEventResult&& other);
        ReadyEventResult& operator=(ReadyEventResult&& other);
        ~ReadyEventResult();

        // Runs any pending AllowSpontaneous callback and returns the WireResult.
        [[nodiscard]] WireResult IntoResult() &&;

      private:
        friend class EventManager;
        ReadyEventResult(WireResult result,
                         EventManager* eventManager,
                         FutureID futureID,
                         Ref<TrackedEvent> event);

        std::optional<WireResult> mResult;
        // Safe because ReadyEventResult can only be created by EventManager::SetFutureReady and is
        // scoped to callers that hold a reference to the owning Instance (and EventManager).
        raw_ptr<EventManager> mEventManager = nullptr;
        FutureID mFutureID = kNullFutureID;
        Ref<TrackedEvent> mEvent;
    };

    explicit EventManager(size_t timedWaitAnyMaxCount);
    ~EventManager();

    // Returns a pair of the FutureID and a bool that is true iff the event was successfuly tracked,
    // false otherwise. Events may not be tracked if the client is already disconnected.
    std::pair<FutureID, bool> TrackEvent(Ref<TrackedEvent>&& event);

    // Destroys the EventManager. Any existing tracked events' callbacks are immediately called.
    void Destroy();

    template <typename Event, typename... ReadyArgs>
    [[nodiscard]] ReadyEventResult SetFutureReady(FutureID futureID, ReadyArgs&&... readyArgs) {
        // If the future id is greater than what we have assigned, it must be invalid.
        if (futureID > mNextFutureID) {
            return ReadyEventResult(WireResult::FatalError);
        }

        Ref<TrackedEvent> trackedEvent;
        WireResult result = mTrackedEvents.Use([&](auto trackedEvents) {
            auto it = trackedEvents->find(futureID);
            if (it == trackedEvents->end()) {
                // If the future is not found, it must've already been completed.
                return WireResult::Success;
            }
            trackedEvent = it->second;

            if (trackedEvent->GetType() != Event::kType) {
                // Assert here for debugging, before returning a fatal error that is handled upwards
                // in production.
                DAWN_ASSERT(trackedEvent->GetType() == Event::kType);
                return WireResult::FatalError;
            }

            if (trackedEvent->IsRunningOrComplete()) {
                // Events remain in `mTrackedEvents` until their callbacks finish running. If a
                // late response arrives while the event is already running or complete, ignore it
                // so we do not invoke ReadyHook on an active/completed event or re-enter Complete.
                trackedEvent = nullptr;
            }
            return WireResult::Success;
        });

        if (result != WireResult::Success || !trackedEvent) {
            return ReadyEventResult(result);
        }

        // The ReadyHook function is assumed to be thread-safe or only triggered by a server
        // response (which only happens in a single thread). The only events that can be triggered
        // from the client directly as of writing are MapAsync and DeviceLost.
        result = static_cast<Event*>(trackedEvent.Get())
                     ->ReadyHook(futureID, std::forward<ReadyArgs>(readyArgs)...);

        // Mark the event ready under the lock so concurrent polls observe the transition.
        if (!mTrackedEvents.Use([&](auto trackedEvents) { return trackedEvent->SetReady(); })) {
            // The event was already Ready, Running, or Complete (e.g. from a client-side abort or
            // concurrent/re-entrant completion), so skip spontaneous completion to avoid
            // double-completing or re-entering std::call_once.
            return ReadyEventResult(result);
        }

        // Defer spontaneous completion until the caller invokes IntoResult().
        if (trackedEvent->GetCallbackMode() == WGPUCallbackMode_AllowSpontaneous) {
            return ReadyEventResult(result, this, futureID, std::move(trackedEvent));
        }
        return ReadyEventResult(result);
    }

    void ProcessPollEvents();
    wgpu::WaitStatus ValidateWaitAny(size_t count, uint64_t timeoutNS) const;
    bool HasAnyCompletedOrReady(Span<const FutureWaitInfo> infos) const;
    wgpu::WaitStatus PollWaitAny(Span<FutureWaitInfo> infos);

  private:
    const size_t mTimedWaitAnyMaxCount = 0;

    bool mIsDestroyed = false;

    // Tracks all kinds of events (for both WaitAny and ProcessEvents). We use an ordered map so
    // that in most cases, event ordering is already implicit when we iterate the map. (Not true for
    // WaitAny though because the user could specify the FutureIDs out of order.) Timed WaitAny
    // sleeps on Client's condvar.
    MutexProtected<EventMap> mTrackedEvents;
    std::atomic<FutureID> mNextFutureID = 1;
};

}  // namespace dawn::wire::client

#endif  // SRC_DAWN_WIRE_CLIENT_EVENTMANAGER_H_
