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

#include "src/dawn/wire/client/EventManager.h"

#include <map>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "src/dawn/common/Time.h"
#include "src/dawn/wire/client/Client.h"
#include "src/utils/log.h"

namespace dawn::wire::client {

// TrackedEvent

TrackedEvent::TrackedEvent(WGPUCallbackMode mode) : mMode(mode) {}

TrackedEvent::~TrackedEvent() {
    DAWN_ASSERT(mEventState == EventState::Complete);
}

WGPUCallbackMode TrackedEvent::GetCallbackMode() const {
    return mMode;
}

bool TrackedEvent::IsReady() const {
    return mEventState == EventState::Ready;
}

bool TrackedEvent::IsRunningOrComplete() const {
    EventState state = mEventState;
    return state == EventState::Running || state == EventState::Complete;
}

bool TrackedEvent::SetReady() {
    // Only transition Pending -> Ready: a client-side abort, server response, or shutdown
    // completion can race on the same event and must not revert Running/Complete back to Ready.
    EventState expected = EventState::Pending;
    return mEventState.compare_exchange_strong(expected, EventState::Ready);
}

void TrackedEvent::Complete(FutureID futureID, EventCompletionType type) {
    // If the callback is already in a running state, that means that the std::call_once below is
    // already running on some thread. Normally |Complete| is not called re-entrantly, however, in
    // the case when a callback may drop the last reference to the Instance, because we only remove
    // the Event from the tracking list after the callback is completed, the teardown of the
    // EventManager will cause us to re-iterate all events and call |Complete| again on this one
    // with EventCompletionType::Shutdown. In that case, we don't want to call the std::call_once
    // below because it would cause a self-deadlock. During shutdown, it's not as important that
    // |Complete| waits until the callback completes, and instead we rely on the destructor's ASSERT
    // to ensure the invariant.
    if (type == EventCompletionType::Shutdown && mEventState == EventState::Running) {
        return;
    }

    std::call_once(mFlag, [&]() {
        mEventState = EventState::Running;
        CompleteImpl(futureID, type);
        mEventState = EventState::Complete;
    });
}

// EventManager::ReadyEventResult

EventManager::ReadyEventResult::ReadyEventResult(WireResult result) : mResult(result) {}

EventManager::ReadyEventResult::ReadyEventResult(WireResult result,
                                                 EventManager* eventManager,
                                                 FutureID futureID,
                                                 Ref<TrackedEvent> event)
    : mResult(result), mEventManager(eventManager), mFutureID(futureID), mEvent(std::move(event)) {}

EventManager::ReadyEventResult::ReadyEventResult(ReadyEventResult&& other)
    : mResult(std::exchange(other.mResult, std::nullopt)),
      mEventManager(std::exchange(other.mEventManager, nullptr)),
      mFutureID(std::exchange(other.mFutureID, kNullFutureID)),
      mEvent(std::move(other.mEvent)) {}

EventManager::ReadyEventResult& EventManager::ReadyEventResult::operator=(
    ReadyEventResult&& other) {
    if (this != &other) {
        DAWN_ASSERT(!mResult.has_value());
        DAWN_ASSERT(mEvent == nullptr);
        mResult = std::exchange(other.mResult, std::nullopt);
        mEventManager = std::exchange(other.mEventManager, nullptr);
        mFutureID = std::exchange(other.mFutureID, kNullFutureID);
        mEvent = std::move(other.mEvent);
    }
    return *this;
}

EventManager::ReadyEventResult::~ReadyEventResult() {
    DAWN_ASSERT(!mResult.has_value());
    DAWN_ASSERT(mEvent == nullptr);
}

WireResult EventManager::ReadyEventResult::IntoResult() && {
    DAWN_ASSERT(mResult.has_value());
    WireResult result = *std::exchange(mResult, std::nullopt);
    if (mEvent) {
        Ref<TrackedEvent> event = std::move(mEvent);
        EventManager* eventManager = std::exchange(mEventManager, nullptr);
        FutureID futureID = std::exchange(mFutureID, kNullFutureID);

        event->Complete(futureID, EventCompletionType::Ready);
        eventManager->mTrackedEvents.Use(
            [&](auto trackedEvents) { trackedEvents->erase(futureID); });
    }
    return result;
}

// EventManager

EventManager::EventManager(size_t timedWaitAnyMaxCount)
    : mTimedWaitAnyMaxCount(timedWaitAnyMaxCount) {}

EventManager::~EventManager() {
    Destroy();
}

std::pair<FutureID, bool> EventManager::TrackEvent(Ref<TrackedEvent>&& event) {
    if (!ValidateCallbackMode(event->GetCallbackMode())) {
        dawn::ErrorLog() << "Invalid callback mode: " << event->GetCallbackMode();
        return {kNullFutureID, false};
    }

    FutureID futureID = mNextFutureID++;

    if (mIsDestroyed) {
        event->Complete(futureID, EventCompletionType::Shutdown);
        return {futureID, false};
    }

    mTrackedEvents.Use([&](auto trackedEvents) {
        auto [it, inserted] = trackedEvents->emplace(futureID, std::move(event));
        DAWN_ASSERT(inserted);
    });

    return {futureID, true};
}

void EventManager::Destroy() {
    if (mIsDestroyed) {
        return;
    }

    mIsDestroyed = true;

    while (true) {
        EventMap events;
        mTrackedEvents.Use([&](auto trackedEvents) { events = std::move(*trackedEvents); });
        if (events.empty()) {
            break;
        }
        for (auto& [futureID, event] : events) {
            event->Complete(futureID, EventCompletionType::Shutdown);
        }
    }
}

void EventManager::ProcessPollEvents() {
    std::vector<std::pair<FutureID, Ref<TrackedEvent>>> eventsToComplete;
    mTrackedEvents.ConstUse([&](auto trackedEvents) {
        for (auto& [futureID, event] : *trackedEvents) {
            WGPUCallbackMode callbackMode = event->GetCallbackMode();
            if ((callbackMode == WGPUCallbackMode_AllowProcessEvents ||
                 callbackMode == WGPUCallbackMode_AllowSpontaneous) &&
                event->IsReady()) {
                eventsToComplete.emplace_back(futureID, event);
            }
        }
    });

    // Since events were initially stored and iterated from an ordered map, they must be ordered.
    for (auto& [futureID, event] : eventsToComplete) {
        event->Complete(futureID, EventCompletionType::Ready);
    }

    mTrackedEvents.Use([&](auto trackedEvents) {
        for (auto& [futureID, _] : eventsToComplete) {
            trackedEvents->erase(futureID);
        }
    });
}

namespace {
bool UpdateAnyCompletedOrReady(Span<FutureWaitInfo> waitInfos,
                               const EventManager::EventMap& allEvents,
                               EventManager::EventMap* eventsToComplete) {
    DAWN_ASSERT(eventsToComplete->empty());

    bool anyCompleted = false;
    for (auto& waitInfo : waitInfos) {
        auto it = allEvents.find(waitInfo.future.id);
        if (it == allEvents.end()) {
            waitInfo.completed = true;
            anyCompleted = true;
            continue;
        }

        auto& event = it->second;
        if (event->IsReady()) {
            waitInfo.completed = true;
            anyCompleted = true;
            eventsToComplete->emplace(it->first, event);
        }
    }

    DAWN_ASSERT(eventsToComplete->empty() || anyCompleted);
    return anyCompleted;
}
}  // anonymous namespace

wgpu::WaitStatus EventManager::ValidateWaitAny(size_t count, uint64_t timeoutNS) const {
    if (timeoutNS > 0) {
        if (mTimedWaitAnyMaxCount == 0) {
            dawn::ErrorLog() << "Instance only supports timed wait anys if "
                                "WGPUInstanceFeatureName_TimedWaitAny is enabled.";
            return wgpu::WaitStatus::Error;
        }
        if (count > mTimedWaitAnyMaxCount) {
            dawn::ErrorLog() << "Instance only supports up to (" << mTimedWaitAnyMaxCount
                             << ") timed wait anys.";
            return wgpu::WaitStatus::Error;
        }
    }
    return wgpu::WaitStatus::Success;
}

bool EventManager::HasAnyCompletedOrReady(Span<const FutureWaitInfo> infos) const {
    return mTrackedEvents.ConstUse([&](auto trackedEvents) {
        for (const auto& waitInfo : infos) {
            auto it = trackedEvents->find(waitInfo.future.id);
            if (it == trackedEvents->end() || it->second->IsReady()) {
                return true;
            }
        }
        return false;
    });
}

wgpu::WaitStatus EventManager::PollWaitAny(Span<FutureWaitInfo> infos) {
    if (infos.empty()) {
        return wgpu::WaitStatus::Success;
    }

    // Since the user can specify the FutureIDs in any order, we need to use another ordered map
    // here to ensure that the result is ordered for JS event ordering.
    EventMap eventsToComplete;
    bool anyCompleted = mTrackedEvents.ConstUse([&](auto trackedEvents) {
        return UpdateAnyCompletedOrReady(infos, *trackedEvents, &eventsToComplete);
    });

    for (auto& [futureID, event] : eventsToComplete) {
        // .completed has already been set to true (before the callback, per API contract).
        event->Complete(futureID, EventCompletionType::Ready);
    }

    mTrackedEvents.Use([&](auto trackedEvents) {
        for (auto& [futureID, _] : eventsToComplete) {
            trackedEvents->erase(futureID);
        }
    });

    return anyCompleted ? wgpu::WaitStatus::Success : wgpu::WaitStatus::TimedOut;
}

}  // namespace dawn::wire::client
