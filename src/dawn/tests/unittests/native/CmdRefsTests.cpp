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

#include <gtest/gtest.h>
#include <webgpu/webgpu_cpp.h>

#include <cstdint>
#include <thread>
#include <type_traits>
#include <utility>

#include "src/dawn/native/Buffer.h"
#include "src/dawn/native/CmdRefed.h"
#include "src/dawn/native/CmdRefs.h"
#include "src/dawn/native/Device.h"
#include "src/dawn/native/ObjectBase.h"
#include "src/dawn/native/RefedByCmd.h"
#include "src/dawn/native/Texture.h"
#include "src/dawn/tests/DawnNativeTest.h"

namespace dawn::native {
namespace {

// RefedByCmd<T> must reject non-CmdRefable types and conversions between unrelated types.
template <typename T>
concept CanInstantiateRefedByCmd = requires { typename RefedByCmd<T>; };

static_assert(!CanInstantiateRefedByCmd<int>);
static_assert(!CanInstantiateRefedByCmd<ApiObjectBase>);
static_assert(!std::is_constructible_v<RefedByCmd<BufferBase>, RefedByCmd<TextureBase>>);

static_assert(!CmdRefable<int>);
static_assert(!CmdRefable<ApiObjectBase>);

class CmdRefsTests : public DawnNativeTest {
  protected:
    void SetUp() override {
        DawnNativeTest::SetUp();
        wgpu::BufferDescriptor descriptor;
        descriptor.size = 4;
        descriptor.usage = wgpu::BufferUsage::CopySrc | wgpu::BufferUsage::CopyDst;
        mBuffer = device.CreateBuffer(&descriptor);
        mBaseRefCount = Buffer()->GetRefCountForTesting();
    }

    CmdRefs MakeReferences() { return CmdRefs(FromAPI(device.Get())->GetNextCmdRefsID()); }

    BufferBase* Buffer() { return FromAPI(mBuffer.Get()); }
    uint64_t ExtraRefCount() { return Buffer()->GetRefCountForTesting() - mBaseRefCount; }

  private:
    wgpu::Buffer mBuffer;
    uint64_t mBaseRefCount = 0;
};

// Only one Ref is taken per object within a single CmdRefs (even when other objects are kept alive
// in between), and all Refs are released on destruction.
TEST_F(CmdRefsTests, OneRefPerObject) {
    wgpu::BufferDescriptor descriptor;
    descriptor.size = 4;
    descriptor.usage = wgpu::BufferUsage::CopyDst;
    wgpu::Buffer otherBuffer = device.CreateBuffer(&descriptor);
    BufferBase* otherBase = FromAPI(otherBuffer.Get());
    const uint64_t otherBaseRefs = otherBase->GetRefCountForTesting();

    {
        CmdRefs references = MakeReferences();
        references.KeepAlive(Buffer());
        references.KeepAlive(Buffer());
        references.KeepAlive(otherBase);
        references.KeepAlive(Buffer());
        ASSERT_EQ(references.Get<BufferBase>().size(), 2u);
        EXPECT_EQ(references.Get<BufferBase>()[0].Get(), Buffer());
        EXPECT_EQ(references.Get<BufferBase>()[1].Get(), otherBase);
        EXPECT_EQ(ExtraRefCount(), 1u);
        EXPECT_EQ(otherBase->GetRefCountForTesting(), otherBaseRefs + 1u);
    }
    EXPECT_EQ(ExtraRefCount(), 0u);
    EXPECT_EQ(otherBase->GetRefCountForTesting(), otherBaseRefs);
}

// When two CmdRefs use the same object in turn (like two encoders), each one keeps its own Ref.
// The overwritten mark only causes a benign duplicate Ref.
TEST_F(CmdRefsTests, InterleavedUse) {
    CmdRefs references1 = MakeReferences();
    CmdRefs references2 = MakeReferences();
    references1.KeepAlive(Buffer());
    references2.KeepAlive(Buffer());
    references1.KeepAlive(Buffer());
    references2.KeepAlive(Buffer());
    EXPECT_EQ(references1.Get<BufferBase>().size(), 2u);
    EXPECT_EQ(references2.Get<BufferBase>().size(), 2u);
    EXPECT_EQ(ExtraRefCount(), 4u);

    references1 = {};
    EXPECT_FALSE(references1.IsValid());
    EXPECT_TRUE(references1.Get<BufferBase>().empty());
    EXPECT_EQ(ExtraRefCount(), 2u);

    references2 = {};
    EXPECT_FALSE(references2.IsValid());
    EXPECT_TRUE(references2.Get<BufferBase>().empty());
    EXPECT_EQ(ExtraRefCount(), 0u);
}

// Default-constructed CmdRefs is invalid and empty; moving transfers ownership without changing
// refcounts, invalidates the moved-from CmdRefs, releases overwritten Refs immediately, and handles
// self-move-assignment safely.
TEST_F(CmdRefsTests, DefaultAndMoveOwnership) {
    CmdRefs empty;
    EXPECT_FALSE(empty.IsValid());
    EXPECT_TRUE(empty.Get<BufferBase>().empty());

    wgpu::BufferDescriptor descriptor;
    descriptor.size = 4;
    descriptor.usage = wgpu::BufferUsage::CopyDst;
    wgpu::Buffer otherBuffer = device.CreateBuffer(&descriptor);
    BufferBase* otherBase = FromAPI(otherBuffer.Get());
    const uint64_t otherBaseRefs = otherBase->GetRefCountForTesting();

    CmdRefs moved = MakeReferences();
    moved.KeepAlive(otherBase);
    EXPECT_EQ(otherBase->GetRefCountForTesting(), otherBaseRefs + 1u);

    {
        CmdRefs references = MakeReferences();
        EXPECT_TRUE(references.IsValid());
        references.KeepAlive(Buffer());
        EXPECT_EQ(ExtraRefCount(), 1u);

        CmdRefs moveConstructed(std::move(references));
        EXPECT_FALSE(references.IsValid());                 // NOLINT(bugprone-use-after-move)
        EXPECT_TRUE(references.Get<BufferBase>().empty());  // NOLINT(bugprone-use-after-move)
        EXPECT_TRUE(moveConstructed.IsValid());
        EXPECT_EQ(ExtraRefCount(), 1u);

        // Overwrite a non-empty destination: otherBase's Ref must be released immediately.
        moved = std::move(moveConstructed);
        EXPECT_FALSE(moveConstructed.IsValid());                 // NOLINT(bugprone-use-after-move)
        EXPECT_TRUE(moveConstructed.Get<BufferBase>().empty());  // NOLINT(bugprone-use-after-move)
        EXPECT_TRUE(moved.IsValid());
        EXPECT_EQ(ExtraRefCount(), 1u);
        EXPECT_EQ(otherBase->GetRefCountForTesting(), otherBaseRefs);
    }
    EXPECT_EQ(moved.Get<BufferBase>().size(), 1u);
    EXPECT_EQ(ExtraRefCount(), 1u);

    // Self-move-assignment must leave the CmdRefs intact.
    CmdRefs& alias = moved;
    moved = std::move(alias);
    EXPECT_TRUE(moved.IsValid());
    EXPECT_EQ(moved.Get<BufferBase>().size(), 1u);
    EXPECT_EQ(ExtraRefCount(), 1u);

    moved = {};
    EXPECT_FALSE(moved.IsValid());
    EXPECT_TRUE(moved.Get<BufferBase>().empty());
    EXPECT_EQ(ExtraRefCount(), 0u);
}

// KeepAlive() returns a RefedByCmd<T> that can be default/nullptr-constructed, copied, assigned,
// upcast to a CmdRefable base class, and cleared to nullptr.
TEST_F(CmdRefsTests, RefedByCmd) {
    CmdRefs references = MakeReferences();

    RefedByCmd<BufferBase> pointer;
    EXPECT_EQ(pointer.Get(), nullptr);
    EXPECT_FALSE(static_cast<bool>(pointer));
    EXPECT_TRUE(pointer == nullptr);

    RefedByCmd<BufferBase> nullCopyInit = nullptr;
    RefedByCmd<BufferBase> nullDirectInit(nullptr);
    EXPECT_EQ(nullCopyInit, nullptr);
    EXPECT_EQ(nullDirectInit, nullptr);

    pointer = references.KeepAlive(Buffer());
    EXPECT_EQ(pointer.Get(), Buffer());
    EXPECT_TRUE(static_cast<bool>(pointer));
    EXPECT_FALSE(pointer == nullptr);
    EXPECT_EQ(pointer->GetSize(), 4u);
    EXPECT_EQ(ExtraRefCount(), 1u);

    RefedByCmd<BufferBase> copy = pointer;
    EXPECT_EQ(copy, pointer);
    EXPECT_EQ(copy.Get(), Buffer());
    EXPECT_EQ(ExtraRefCount(), 1u);

    RefedByCmd<CmdRefed> baseCopy = pointer;
    EXPECT_EQ(baseCopy.Get(), Buffer());
    RefedByCmd<CmdRefed> baseAssigned;
    baseAssigned = references.KeepAlive(Buffer());
    EXPECT_EQ(baseAssigned.Get(), Buffer());
    EXPECT_EQ(ExtraRefCount(), 1u);

    pointer = nullptr;
    EXPECT_EQ(pointer.Get(), nullptr);
    EXPECT_NE(pointer, copy);
}

// Concurrent calls to KeepAlive() from multiple encoders on the same object may take benign
// duplicate Refs, but never miss taking a Ref.
TEST_F(CmdRefsTests, ConcurrentKeepAlive) {
    constexpr int kIterations = 2000;
    CmdRefs references1 = MakeReferences();
    CmdRefs references2 = MakeReferences();

    BufferBase* buffer = Buffer();
    std::thread t1([&]() {
        for (int i = 0; i < kIterations; ++i) {
            references1.KeepAlive(buffer);
        }
    });
    std::thread t2([&]() {
        for (int i = 0; i < kIterations; ++i) {
            references2.KeepAlive(buffer);
        }
    });
    t1.join();
    t2.join();

    EXPECT_GE(references1.Get<BufferBase>().size(), 1u);
    EXPECT_GE(references2.Get<BufferBase>().size(), 1u);
    EXPECT_EQ(ExtraRefCount(),
              references1.Get<BufferBase>().size() + references2.Get<BufferBase>().size());

    references1 = {};
    references2 = {};
    EXPECT_EQ(ExtraRefCount(), 0u);
}

}  // namespace
}  // namespace dawn::native
