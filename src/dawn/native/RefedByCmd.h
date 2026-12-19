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

#ifndef SRC_DAWN_NATIVE_REFEDBYCMD_H_
#define SRC_DAWN_NATIVE_REFEDBYCMD_H_

#include <concepts>
#include <cstddef>

#include "partition_alloc/pointers/raw_ptr_exclusion.h"
#include "src/dawn/native/CmdRefed.h"

namespace dawn::native {

class CmdRefs;

// A non-owning pointer to an object used by a recorded command (in a CommandBuffer or
// RenderBundle). It holds no Ref so that commands are trivially destructible: CmdRefs::KeepAlive()
// takes the Ref, which the command buffer (or render bundle) owns from Finish() and releases after
// freeing the commands.
//
// Only CmdRefs::KeepAlive() can construct a non-null RefedByCmd<T>, ensuring raw pointers cannot
// enter recorded commands without being kept alive. Never copy a RefedByCmd across different
// encoders/command buffers. To hold an object past the command buffer's lifetime, take a Ref<T>
// from Get().
template <CmdRefable T>
class RefedByCmd {
  public:
    RefedByCmd() = default;
    explicit(false) constexpr RefedByCmd(std::nullptr_t) {}
    RefedByCmd(const RefedByCmd&) = default;
    RefedByCmd& operator=(const RefedByCmd&) = default;
    RefedByCmd(RefedByCmd&&) = default;
    RefedByCmd& operator=(RefedByCmd&&) = default;

    template <CmdRefable U>
        requires std::convertible_to<U*, T*>
    explicit(false) RefedByCmd(const RefedByCmd<U>& other) : mObject(other.mObject) {}

    template <CmdRefable U>
        requires std::convertible_to<U*, T*>
    RefedByCmd& operator=(const RefedByCmd<U>& other) {
        mObject = other.mObject;
        return *this;
    }

    RefedByCmd& operator=(std::nullptr_t) {
        mObject = nullptr;
        return *this;
    }

    static RefedByCmd CreateForTesting(T* object) { return RefedByCmd(object); }

    T* Get() const { return mObject; }
    T* operator->() const { return mObject; }
    explicit operator bool() const { return mObject != nullptr; }
    bool operator==(std::nullptr_t) const { return mObject == nullptr; }
    bool operator==(const RefedByCmd&) const = default;

  private:
    friend class CmdRefs;
    template <CmdRefable U>
    friend class RefedByCmd;

    explicit RefedByCmd(T* object) : mObject(object) {}

    // RAW_PTR_EXCLUSION: raw_ptr<T> isn't trivially destructible, and commands must be trivially
    // destructible so that they can be freed without visiting them. The object is kept alive by
    // the CmdRefs owned by the CommandBuffer or RenderBundle.
    RAW_PTR_EXCLUSION T* mObject = nullptr;
};

}  // namespace dawn::native

#endif  // SRC_DAWN_NATIVE_REFEDBYCMD_H_
