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

#include "src/dawn/native/CmdRefs.h"

#include <cstddef>
#include <type_traits>
#include <utility>

#include "src/dawn/native/AttachmentState.h"
#include "src/dawn/native/BindGroup.h"
#include "src/dawn/native/Buffer.h"
#include "src/dawn/native/ComputePipeline.h"
#include "src/dawn/native/QuerySet.h"
#include "src/dawn/native/RenderBundle.h"
#include "src/dawn/native/RenderPipeline.h"
#include "src/dawn/native/ResourceTable.h"
#include "src/dawn/native/Texture.h"

namespace dawn::native {

namespace {

// Verify CmdRefable and RefedByCmd<T> invariants for every type tracked in CmdRefs::mLists.
template <typename T>
constexpr bool CheckRefedByCmdInvariants() {
    static_assert(CmdRefable<T>);
    static_assert(std::is_trivially_destructible_v<RefedByCmd<T>>);
    static_assert(std::is_trivially_copyable_v<RefedByCmd<T>>);
    static_assert(std::is_copy_constructible_v<RefedByCmd<T>>);
    static_assert(std::is_copy_assignable_v<RefedByCmd<T>>);
    static_assert(std::is_constructible_v<RefedByCmd<T>, std::nullptr_t>);
    static_assert(!std::is_constructible_v<RefedByCmd<T>, T*>);
    static_assert(!std::is_assignable_v<RefedByCmd<T>&, T*>);
    static_assert(!std::is_constructible_v<RefedByCmd<T>, const Ref<T>&>);
    static_assert(!std::is_assignable_v<RefedByCmd<T>&, const Ref<T>&>);
    static_assert(!std::is_constructible_v<RefedByCmd<T>, RefedByCmd<CmdRefed>>);
    return true;
}

template <typename Tuple>
struct CheckCmdRefsTypes;

template <typename... Ts>
struct CheckCmdRefsTypes<std::tuple<std::vector<Ref<Ts>>...>> {
    static constexpr bool kValid = (CheckRefedByCmdInvariants<Ts>() && ...);
};

}  // namespace

// CmdRefs is move-only and nothrow-movable.
static_assert(!std::is_copy_constructible_v<CmdRefs>);
static_assert(!std::is_copy_assignable_v<CmdRefs>);
static_assert(std::is_nothrow_move_constructible_v<CmdRefs>);
static_assert(std::is_nothrow_move_assignable_v<CmdRefs>);

CmdRefs::CmdRefs() = default;

CmdRefs::CmdRefs(CmdRefsID id) : mID(id) {
    static_assert(CheckCmdRefsTypes<decltype(mLists)>::kValid);
    DAWN_ASSERT(mID != kInvalidCmdRefsID);
}

CmdRefs::~CmdRefs() = default;

CmdRefs::CmdRefs(CmdRefs&& other) noexcept
    : mID(std::exchange(other.mID, kInvalidCmdRefsID)), mLists(std::move(other.mLists)) {}

CmdRefs& CmdRefs::operator=(CmdRefs&& other) noexcept {
    if (this != &other) {
        mID = std::exchange(other.mID, kInvalidCmdRefsID);
        mLists = std::exchange(other.mLists, {});
    }
    return *this;
}

}  // namespace dawn::native
