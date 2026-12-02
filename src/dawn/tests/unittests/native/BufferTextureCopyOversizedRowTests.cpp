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

#include <cstdint>
#include <optional>
#include <vector>

#include "src/dawn/native/BufferTextureCopyOversizedRow.h"
#include "src/dawn/native/Commands.h"

namespace dawn::native {
namespace {

// Directly test `NeedsBufferTextureCopySplitForOversizedRow` thresholds without command mocking.
TEST(BufferTextureCopyOversizedRowTests, NeedsSplit) {
    // Synthetic 32-byte block (real formats are checked <= kMaxTexelBlockByteSize in Format.cpp)
    // to exercise the bytesPerRow threshold independently of texelsPerRow.
    constexpr TypedTexelBlockInfo kBlock32B{32, TexelCount{1u}, TexelCount{1u}};
    constexpr TypedTexelBlockInfo kRGBA32{16, TexelCount{1u}, TexelCount{1u}};
    constexpr TypedTexelBlockInfo kRGBA8{4, TexelCount{1u}, TexelCount{1u}};
    constexpr TypedTexelBlockInfo kR8{1, TexelCount{1u}, TexelCount{1u}};
    constexpr BlockExtent3D kSingleSlice{BlockCount{2u}, BlockCount{2u}, BlockCount{1u}};
    constexpr BlockExtent3D kMultiSlice{BlockCount{2u}, BlockCount{2u}, BlockCount{2u}};

    auto MakeCopy = [](uint32_t blocksPerRow, uint32_t rowsPerImage) {
        BufferCopy copy;
        copy.blocksPerRow = BlockCount{blocksPerRow};
        copy.rowsPerImage = BlockCount{rowsPerImage};
        return copy;
    };

    // bytesPerRow threshold (> 256 KiB == 16384 RGBA32 blocks, or 8192 32-byte blocks where
    // texelsPerRow == 8192 <= 16384).
    EXPECT_FALSE(
        NeedsBufferTextureCopySplitForOversizedRow(MakeCopy(16384, 2), kSingleSlice, kRGBA32));
    EXPECT_TRUE(
        NeedsBufferTextureCopySplitForOversizedRow(MakeCopy(16385, 2), kSingleSlice, kRGBA32));
    EXPECT_FALSE(
        NeedsBufferTextureCopySplitForOversizedRow(MakeCopy(8192, 2), kSingleSlice, kBlock32B));
    EXPECT_TRUE(
        NeedsBufferTextureCopySplitForOversizedRow(MakeCopy(8193, 2), kSingleSlice, kBlock32B));

    // texelsPerRow threshold (> 16384 R8 blocks, even though bytesPerRow == 16 KiB <= 256 KiB).
    EXPECT_FALSE(NeedsBufferTextureCopySplitForOversizedRow(MakeCopy(16384, 2), kSingleSlice, kR8));
    EXPECT_TRUE(NeedsBufferTextureCopySplitForOversizedRow(MakeCopy(16385, 2), kSingleSlice, kR8));

    // bytesPerImage threshold (>= 256 MiB == 64 RGBA8 blocks/row * 2^20 rows/image) applies only
    // to multi-slice copies, and handles max `uint32_t` layout strides without `uint64_t` overflow.
    EXPECT_FALSE(NeedsBufferTextureCopySplitForOversizedRow(MakeCopy(64, 0x0010'0000), kSingleSlice,
                                                            kRGBA8));
    EXPECT_FALSE(
        NeedsBufferTextureCopySplitForOversizedRow(MakeCopy(64, 0x000F'FFFF), kMultiSlice, kRGBA8));
    EXPECT_TRUE(
        NeedsBufferTextureCopySplitForOversizedRow(MakeCopy(64, 0x0010'0000), kMultiSlice, kRGBA8));
    EXPECT_TRUE(NeedsBufferTextureCopySplitForOversizedRow(MakeCopy(0xFFFF'FFFFu / 4, 0xFFFF'FFFFu),
                                                           kMultiSlice, kRGBA8));
}

// Directly test the `TexelCopyBufferLayout` overload of
// `NeedsBufferTextureCopySplitForOversizedRow`, including non-block-aligned `bytesPerRow`.
TEST(BufferTextureCopyOversizedRowTests, NeedsSplitLayout) {
    // Synthetic 32-byte block (real formats are checked <= kMaxTexelBlockByteSize in Format.cpp)
    // to exercise the bytesPerRow threshold independently of texelsPerRow.
    constexpr TypedTexelBlockInfo kBlock32B{32, TexelCount{1u}, TexelCount{1u}};
    constexpr TypedTexelBlockInfo kRGBA32{16, TexelCount{1u}, TexelCount{1u}};
    constexpr TypedTexelBlockInfo kRGBA8{4, TexelCount{1u}, TexelCount{1u}};
    constexpr TypedTexelBlockInfo kR8{1, TexelCount{1u}, TexelCount{1u}};
    constexpr BlockExtent3D kSingleSlice{BlockCount{2u}, BlockCount{2u}, BlockCount{1u}};
    constexpr BlockExtent3D kMultiSlice{BlockCount{2u}, BlockCount{2u}, BlockCount{2u}};

    auto MakeLayout = [](uint32_t bytesPerRow, uint32_t rowsPerImage) {
        TexelCopyBufferLayout layout = {};
        layout.bytesPerRow = bytesPerRow;
        layout.rowsPerImage = rowsPerImage;
        return layout;
    };

    // bytesPerRow (> 256 KiB == 1u << 18) and texelsPerRow (> 16384, including non-block-aligned
    // `16384 * 4 + 1` which rounds up to 16385 RGBA8 blocks).
    EXPECT_FALSE(NeedsBufferTextureCopySplitForOversizedRow(MakeLayout(1u << 18, 2), kSingleSlice,
                                                            kBlock32B));
    EXPECT_TRUE(NeedsBufferTextureCopySplitForOversizedRow(MakeLayout((1u << 18) + 1, 2),
                                                           kSingleSlice, kBlock32B));
    EXPECT_FALSE(
        NeedsBufferTextureCopySplitForOversizedRow(MakeLayout(1u << 18, 2), kSingleSlice, kRGBA32));
    EXPECT_TRUE(NeedsBufferTextureCopySplitForOversizedRow(MakeLayout((1u << 18) + 1, 2),
                                                           kSingleSlice, kRGBA32));
    EXPECT_FALSE(
        NeedsBufferTextureCopySplitForOversizedRow(MakeLayout(16384, 2), kSingleSlice, kR8));
    EXPECT_TRUE(
        NeedsBufferTextureCopySplitForOversizedRow(MakeLayout(16385, 2), kSingleSlice, kR8));
    EXPECT_FALSE(
        NeedsBufferTextureCopySplitForOversizedRow(MakeLayout(16384 * 4, 2), kSingleSlice, kRGBA8));
    EXPECT_TRUE(NeedsBufferTextureCopySplitForOversizedRow(MakeLayout(16384 * 4 + 1, 2),
                                                           kSingleSlice, kRGBA8));

    // Multi-slice bytesPerImage threshold (>= 256 MiB == 256 * 2^20) and max `uint32_t` strides.
    EXPECT_FALSE(NeedsBufferTextureCopySplitForOversizedRow(MakeLayout(256, 0x0010'0000),
                                                            kSingleSlice, kRGBA8));
    EXPECT_FALSE(NeedsBufferTextureCopySplitForOversizedRow(MakeLayout(256, 0x000F'FFFF),
                                                            kMultiSlice, kRGBA8));
    EXPECT_TRUE(NeedsBufferTextureCopySplitForOversizedRow(MakeLayout(256, 0x0010'0000),
                                                           kMultiSlice, kRGBA8));
    EXPECT_TRUE(NeedsBufferTextureCopySplitForOversizedRow(MakeLayout(0xFFFF'FFFFu, 0xFFFF'FFFFu),
                                                           kMultiSlice, kRGBA8));
}

struct RecordedSubCopy {
    uint64_t offset;
    TexelOrigin3D origin;
    BlockExtent3D copySize;
};

// Runs `ForEachSplitBufferTextureCopyForOversizedRow`, verifies every (y, z) slice-row of
// `{baseOrigin, copySize}` is covered exactly once at the matching buffer offset without gaps or
// overlaps, and returns the emitted sub-copy count.
uint64_t SplitAndCheckCoverage(const BlockOrigin3D& baseOrigin,
                               const BlockExtent3D& copySize,
                               uint64_t baseOffset,
                               BlockCount blocksPerRow,
                               BlockCount rowsPerImage,
                               const TypedTexelBlockInfo& blockInfo) {
    BufferCopy bufferCopy;
    bufferCopy.offset = baseOffset;
    bufferCopy.blocksPerRow = blocksPerRow;
    bufferCopy.rowsPerImage = rowsPerImage;

    TextureCopy textureCopy;
    textureCopy.origin = blockInfo.ToTexel(baseOrigin);

    std::vector<RecordedSubCopy> subCopies;
    MaybeError result = ForEachSplitBufferTextureCopyForOversizedRow(
        bufferCopy, textureCopy, copySize, blockInfo,
        [&](const BufferCopy& subBuffer, const TextureCopy& subTexture,
            const BlockExtent3D& subSize) -> MaybeError {
            subCopies.push_back({subBuffer.offset, subTexture.origin, subSize});
            return {};
        });
    EXPECT_FALSE(result.IsError());
    EXPECT_FALSE(subCopies.empty());

    const uint64_t totalWidth = static_cast<uint64_t>(copySize.width);
    const uint64_t totalHeight = static_cast<uint64_t>(copySize.height);
    const uint64_t totalDepth = static_cast<uint64_t>(copySize.depthOrArrayLayers);

    struct SliceRowEnd {
        uint64_t y;
        uint64_t z;
    };
    std::optional<SliceRowEnd> prevEnd;
    uint64_t totalCoveredSliceRows = 0;

    for (const RecordedSubCopy& sub : subCopies) {
        const BlockOrigin3D subOrigin = blockInfo.ToBlock(sub.origin);
        EXPECT_EQ(subOrigin.x, baseOrigin.x);
        EXPECT_GE(subOrigin.y, baseOrigin.y);
        EXPECT_GE(subOrigin.z, baseOrigin.z);

        const uint64_t dy = static_cast<uint64_t>(subOrigin.y - baseOrigin.y);
        const uint64_t dz = static_cast<uint64_t>(subOrigin.z - baseOrigin.z);
        const uint64_t w = static_cast<uint64_t>(sub.copySize.width);
        const uint64_t h = static_cast<uint64_t>(sub.copySize.height);
        const uint64_t d = static_cast<uint64_t>(sub.copySize.depthOrArrayLayers);
        EXPECT_EQ(w, totalWidth);
        EXPECT_LE(dy + h, totalHeight);
        EXPECT_LE(dz + d, totalDepth);

        const uint64_t expectedOffset =
            baseOffset + blockInfo.ToBytes(BlockCount{dz} * rowsPerImage * blocksPerRow +
                                           BlockCount{dy} * blocksPerRow);
        EXPECT_EQ(sub.offset, expectedOffset);

        // Strictly monotone (z, y) ordering guarantees sub-copies are mutually non-overlapping.
        if (prevEnd.has_value()) {
            const bool strictlyAfter =
                prevEnd->z <= dz || (prevEnd->z == dz + d && prevEnd->y <= dy);
            EXPECT_TRUE(strictlyAfter);
        }
        prevEnd = {dy + h, dz + d};
        totalCoveredSliceRows += h * d;
    }

    EXPECT_EQ(totalCoveredSliceRows, totalHeight * totalDepth);
    return subCopies.size();
}

// A compact 16384-wide RGBA32Float copy (256 KiB/row, 16384 texels/row) hits both inclusive limits
// simultaneously and emits a single copy without splitting.
TEST(BufferTextureCopyOversizedRowTests, SplitNoSplitAtExactLimits) {
    constexpr TypedTexelBlockInfo kRGBA32{16, TexelCount{1u}, TexelCount{1u}};
    constexpr BlockCount kWidth{16384u};
    constexpr BlockCount kHeight{2u};
    constexpr BlockExtent3D kCopySize{kWidth, kHeight, BlockCount{1u}};
    EXPECT_EQ(SplitAndCheckCoverage(BlockOrigin3D{}, kCopySize, /*baseOffset=*/0u, kWidth, kHeight,
                                    kRGBA32),
              1u);
}

// Multi-slice copies where only bytesPerImage (>= kMaxBytesPerImage == 256 MiB) is oversized split
// into one whole-slice sub-copy per slice (including depth/stencil-sized 16384x8192 slices).
TEST(BufferTextureCopyOversizedRowTests, SplitOversizedBytesPerImageBySlice) {
    constexpr TypedTexelBlockInfo kRGBA8{4, TexelCount{1u}, TexelCount{1u}};
    constexpr TypedTexelBlockInfo kDepth16{2, TexelCount{1u}, TexelCount{1u}};
    // 8192x8192 RGBA8 == 256 MiB per slice.
    EXPECT_EQ(
        SplitAndCheckCoverage(BlockOrigin3D{},
                              BlockExtent3D{BlockCount{8192u}, BlockCount{8192u}, BlockCount{2u}},
                              /*baseOffset=*/0u, BlockCount{8192u}, BlockCount{8192u}, kRGBA8),
        2u);
    // 16384x8192 Depth16Unorm == 256 MiB per slice, within per-row limits.
    EXPECT_EQ(
        SplitAndCheckCoverage(BlockOrigin3D{},
                              BlockExtent3D{BlockCount{16384u}, BlockCount{8192u}, BlockCount{2u}},
                              /*baseOffset=*/0u, BlockCount{16384u}, BlockCount{8192u}, kDepth16),
        2u);
}

// Padded 16384-wide RGBA8 rows (> kMaxTexelsPerRow) split into one full-width sub-copy per row.
TEST(BufferTextureCopyOversizedRowTests, SplitOversizedPaddedRowByRow) {
    constexpr TypedTexelBlockInfo kRGBA8{4, TexelCount{1u}, TexelCount{1u}};
    constexpr BlockCount kWidth{16384u};
    constexpr BlockCount kHeight{2u};
    constexpr BlockCount kBlocksPerRow{16384u + 64u};  // +256 bytes padding
    EXPECT_EQ(SplitAndCheckCoverage(BlockOrigin3D{}, BlockExtent3D{kWidth, kHeight, BlockCount{1u}},
                                    /*baseOffset=*/0u, kBlocksPerRow, kHeight, kRGBA8),
              static_cast<uint64_t>(kHeight));
}

// Directly test `ForEachSplitBufferTextureCopyForOversizedRow` with non-power-of-two compressed
// block widths (ASTC 12x12) and non-zero buffer offset and texture origin.
TEST(BufferTextureCopyOversizedRowTests, SplitCompressedBlocksAndNonZeroOrigin) {
    constexpr TypedTexelBlockInfo kASTC12x12{16, TexelCount{12u}, TexelCount{12u}};
    // 1408 blocks/row = 22528 bytes (256-byte aligned) = 16896 > 16384 texels, so the copy splits
    // into one full-width unpadded sub-copy per row.
    constexpr BlockCount kWidthBlocks{16u};
    constexpr BlockCount kHeightBlocks{2u};
    constexpr BlockCount kLayers{2u};
    constexpr uint64_t kBaseOffset = 64;
    constexpr BlockCount kBlocksPerRow{1408u};
    constexpr BlockCount kRowsPerImage{3u};
    constexpr BlockOrigin3D kBaseOrigin{BlockCount{2u}, BlockCount{3u}, BlockCount{1u}};

    EXPECT_EQ(
        SplitAndCheckCoverage(kBaseOrigin, BlockExtent3D{kWidthBlocks, kHeightBlocks, kLayers},
                              kBaseOffset, kBlocksPerRow, kRowsPerImage, kASTC12x12),
        static_cast<uint64_t>(kHeightBlocks * kLayers));
}

}  // anonymous namespace
}  // namespace dawn::native
