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

#ifndef SRC_DAWN_NATIVE_CMDREFED_H_
#define SRC_DAWN_NATIVE_CMDREFED_H_

#include <atomic>
#include <concepts>

#include "src/dawn/native/IntegerTypes.h"

namespace dawn::native {

// Mixin for objects that can be referenced by a CommandBuffer or RenderBundle. Stores the last
// CmdRefsID that took a Ref to this object so that repeated uses within the same encoder can skip
// taking redundant Refs.
class CmdRefed {
  protected:
    CmdRefed() = default;
    ~CmdRefed() = default;

  private:
    friend class CmdRefs;

    // Returns true and updates the last recorded ID if this object has not just been referenced by
    // `id`. Concurrent calls from other encoders may race on this relaxed atomic, which can only
    // cause a benign duplicate Ref (never a missed Ref, since IDs are unique per device and only
    // the CmdRefs with `id` ever writes `id`). Callers must only pass IDs from this object's own
    // device (enforced by EncodingContext::KeepAlive()). Private so callers cannot mark an object
    // without also taking a Ref in CmdRefs::KeepAlive().
    bool ShouldReferenceIn(CmdRefsID id);

    std::atomic<CmdRefsID> mLastCmdRefedIn{kInvalidCmdRefsID};
};

template <typename T>
concept CmdRefable = std::derived_from<T, CmdRefed>;

}  // namespace dawn::native

#endif  // SRC_DAWN_NATIVE_CMDREFED_H_
