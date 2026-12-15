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

#ifndef SRC_DAWN_NATIVE_CMDREFS_H_
#define SRC_DAWN_NATIVE_CMDREFS_H_

#include <tuple>
#include <vector>

#include "src/dawn/common/Ref.h"
#include "src/dawn/native/CmdRefed.h"
#include "src/dawn/native/Forward.h"
#include "src/dawn/native/IntegerTypes.h"
#include "src/dawn/native/RefedByCmd.h"
#include "src/utils/assert.h"

namespace dawn::native {

// Holds Refs to objects referenced by a CommandBuffer or RenderBundle, grouped by object type.
//
// Owned by EncodingContext while recording and moved into CommandBufferBase or RenderBundleBase at
// Finish(). Objects are deduplicated using a per-device ID stored intrusively in CmdRefed
// (best-effort: concurrent encoders or interleaved encoding may cause benign duplicates, so
// callers iterating these lists must tolerate duplicates).
//
// KeepAlive() returns a RefedByCmd<T> so that RefedByCmd<T> fields in Commands.h can only be
// populated by keeping the object alive here.
class CmdRefs {
  public:
    CmdRefs();
    explicit CmdRefs(CmdRefsID id);
    ~CmdRefs();

    CmdRefs(const CmdRefs&) = delete;
    CmdRefs& operator=(const CmdRefs&) = delete;
    CmdRefs(CmdRefs&& other) noexcept;
    CmdRefs& operator=(CmdRefs&& other) noexcept;

    bool IsValid() const { return mID != kInvalidCmdRefsID; }

    // Keeps `object` alive for the lifetime of this CmdRefs and returns a RefedByCmd<T> that can
    // be stored in recorded commands. `object` must not be null.
    template <CmdRefable T>
    RefedByCmd<T> KeepAlive(T* object) {
        DAWN_ASSERT(object != nullptr);
        DAWN_CHECK(IsValid());
        if (object->ShouldReferenceIn(mID)) {
            std::get<std::vector<Ref<T>>>(mLists).emplace_back(object);
        }
        return RefedByCmd<T>(object);
    }

    // Note: these lists may contain duplicates if the same object was used across interleaved or
    // concurrent encoders.
    template <CmdRefable T>
    const std::vector<Ref<T>>& Get() const {
        return std::get<std::vector<Ref<T>>>(mLists);
    }

  private:
    CmdRefsID mID = kInvalidCmdRefsID;

    // TODO(crbug.com/491867541): Replace std::vector<Ref<T>> with a grow-only container that
    // allocates blocks from MemoryBlockAllocator and supports range-for iteration.
    std::tuple<std::vector<Ref<AttachmentState>>,
               std::vector<Ref<BindGroupBase>>,
               std::vector<Ref<BufferBase>>,
               std::vector<Ref<ComputePipelineBase>>,
               std::vector<Ref<QuerySetBase>>,
               std::vector<Ref<RenderBundleBase>>,
               std::vector<Ref<RenderPipelineBase>>,
               std::vector<Ref<ResourceTableBase>>,
               std::vector<Ref<TextureBase>>,
               std::vector<Ref<TextureViewBase>>>
        mLists;
};

}  // namespace dawn::native

#endif  // SRC_DAWN_NATIVE_CMDREFS_H_
