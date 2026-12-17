/*
 * Copyright 2026 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
@file:JvmName("GPUTextures")

package androidx.webgpu

import android.graphics.Bitmap
import java.nio.ByteBuffer
import java.util.concurrent.Executor
import kotlinx.coroutines.CompletableDeferred

private const val BYTES_PER_ROW_ALIGNMENT: Int = 256

/**
 * Creates a [GPUTexture] with [TextureFormat.RGBA8Unorm] format and [TextureUsage.TextureBinding],
 * [TextureUsage.CopyDst], and [TextureUsage.RenderAttachment] usage flags, initialized with the
 * pixel contents of [bitmap].
 *
 * Pixel bytes are copied verbatim from [bitmap] without alpha or color-space conversion: Android
 * [Bitmap.Config.ARGB_8888] bitmaps are premultiplied by default (unless
 * [Bitmap.isPremultiplied] is `false`), and the resulting texture uses linear
 * [TextureFormat.RGBA8Unorm] rather than sRGB. Bitmaps decoded as [Bitmap.Config.HARDWARE] must be
 * copied to a software [Bitmap.Config.ARGB_8888] bitmap first.
 *
 * @param bitmap The source [Bitmap], which must use [Bitmap.Config.ARGB_8888] and not be recycled.
 * @return A new [GPUTexture] containing the pixel contents of [bitmap].
 * @throws IllegalArgumentException if [bitmap] is recycled or does not use
 * [Bitmap.Config.ARGB_8888].
 */
public fun GPUDevice.createGPUTexture(bitmap: Bitmap): GPUTexture {
    require(!bitmap.isRecycled) { "Bitmap must not be recycled." }
    require(bitmap.config == Bitmap.Config.ARGB_8888) {
        "Bitmap config must be ARGB_8888 (copy HARDWARE or other configs to ARGB_8888 first). " +
            "Was ${bitmap.config}."
    }
    val pixels = ByteBuffer.allocateDirect(bitmap.byteCount)
    bitmap.copyPixelsToBuffer(pixels)

    val size = GPUExtent3D(width = bitmap.width, height = bitmap.height)
    val texture = createTexture(
        GPUTextureDescriptor(
            size = size,
            format = TextureFormat.RGBA8Unorm,
            usage = TextureUsage.TextureBinding or TextureUsage.CopyDst or
                    TextureUsage.RenderAttachment
        )
    )
    try {
        queue.use {
            it.writeTexture(
                dataLayout = GPUTexelCopyBufferLayout(
                    bytesPerRow = bitmap.rowBytes,
                    rowsPerImage = bitmap.height
                ),
                data = pixels,
                destination = GPUTexelCopyTextureInfo(texture = texture),
                writeSize = size
            )
        }
    } catch (t: Throwable) {
        texture.destroy()
        texture.close()
        throw t
    }
    return texture
}

/**
 * Reads the pixel contents of [texture] into a new [Bitmap.Config.ARGB_8888] [Bitmap].
 *
 * [texture] must be a non-multisampled 2D texture with positive dimensions,
 * [TextureUsage.CopySrc] usage, and [TextureFormat.RGBA8Unorm] or [TextureFormat.RGBA8UnormSrgb]
 * format. Reads from mip level 0 (and array layer 0 for 2D texture arrays). Pixel bytes are copied
 * verbatim without alpha or color-space conversion (Android treats [Bitmap.Config.ARGB_8888]
 * bitmaps as premultiplied sRGB by default). Any width is supported; rows are padded internally to
 * WebGPU's 256-byte `bytesPerRow` alignment when necessary.
 *
 * Because readback awaits GPU buffer mapping, the caller must invoke [GPUInstance.processEvents]
 * while this function is suspended. Serialize [GPUInstance.processEvents] with all [GPUDevice]
 * calls (for example, by running both on the same single-threaded dispatcher), because WebGPU
 * device operations are not thread-safe for concurrent access.
 *
 * @param texture The source [GPUTexture] to read back.
 * @return A new [Bitmap] containing the pixel contents of [texture].
 * @throws IllegalArgumentException if [texture] does not use [TextureFormat.RGBA8Unorm] or
 * [TextureFormat.RGBA8UnormSrgb], lacks [TextureUsage.CopySrc], is multisampled, is not 2D, or
 * has invalid dimensions.
 * @throws WebGpuException if mapping the readback buffer or popping an error scope fails.
 * @throws WebGpuRuntimeException if the GPU copy fails validation or runs out of memory (for
 * example, if [texture] has been destroyed or belongs to a different device).
 */
@Throws(WebGpuException::class, WebGpuRuntimeException::class)
public suspend fun GPUDevice.createBitmap(texture: GPUTexture): Bitmap {
    require(
        texture.format == TextureFormat.RGBA8Unorm ||
            texture.format == TextureFormat.RGBA8UnormSrgb
    ) {
        "Texture format must be RGBA8Unorm or RGBA8UnormSrgb. " +
            "Was ${TextureFormat.toString(texture.format)}."
    }
    require((texture.usage and TextureUsage.CopySrc) != 0) {
        "Texture must have TextureUsage.CopySrc usage."
    }
    require(texture.sampleCount == 1) {
        "Texture must not be multisampled. Was sampleCount=${texture.sampleCount}."
    }
    require(texture.dimension == TextureDimension._2D) {
        "Texture dimension must be 2D. Was ${TextureDimension.toString(texture.dimension)}."
    }
    require(texture.width > 0 && texture.height > 0) {
        "Texture dimensions must be positive. Was ${texture.width}x${texture.height}."
    }

    val width = texture.width
    val height = texture.height
    val rowBytesLong = width.toLong() * Int.SIZE_BYTES
    val alignedBytesPerRowLong =
        (rowBytesLong + BYTES_PER_ROW_ALIGNMENT - 1) and (BYTES_PER_ROW_ALIGNMENT - 1).toLong().inv()
    require(
        alignedBytesPerRowLong <= Int.MAX_VALUE &&
            height <= Int.MAX_VALUE / alignedBytesPerRowLong
    ) {
        "Texture is too large to read back into a Bitmap: ${width}x${height}."
    }
    val rowBytes = rowBytesLong.toInt()
    val alignedBytesPerRow = alignedBytesPerRowLong.toInt()
    val bufferSize = alignedBytesPerRowLong * height
    val pixelBytes = rowBytes * height

    val validationError = CompletableDeferred<Throwable?>()
    val outOfMemoryError = CompletableDeferred<Throwable?>()
    pushErrorScope(ErrorFilter.OutOfMemory)
    val readbackBuffer = try {
        pushErrorScope(ErrorFilter.Validation)
        try {
            val buffer = createBuffer(
                GPUBufferDescriptor(
                    size = bufferSize,
                    usage = BufferUsage.CopyDst or BufferUsage.MapRead
                )
            )
            try {
                val commandBuffer = createCommandEncoder().use { encoder ->
                    encoder.copyTextureToBuffer(
                        source = GPUTexelCopyTextureInfo(texture = texture),
                        destination = GPUTexelCopyBufferInfo(
                            layout = GPUTexelCopyBufferLayout(
                                offset = 0,
                                bytesPerRow = alignedBytesPerRow,
                                rowsPerImage = height
                            ),
                            buffer = buffer
                        ),
                        copySize = GPUExtent3D(width = width, height = height)
                    )
                    encoder.finish()
                }
                commandBuffer.use { cmd ->
                    queue.use { it.submit(arrayOf(cmd)) }
                }
            } catch (t: Throwable) {
                buffer.destroy()
                buffer.close()
                throw t
            }
            buffer
        } finally {
            popErrorScope(
                Executor(Runnable::run),
                object : GPURequestCallback<Int> {
                    override fun onResult(result: Int) {
                        validationError.complete(null)
                    }

                    override fun onError(exception: Exception) {
                        validationError.complete(exception)
                    }
                }
            )
        }
    } finally {
        popErrorScope(
            Executor(Runnable::run),
            object : GPURequestCallback<Int> {
                override fun onResult(result: Int) {
                    outOfMemoryError.complete(null)
                }

                override fun onError(exception: Exception) {
                    outOfMemoryError.complete(exception)
                }
            }
        )
    }

    var directBitmap: Bitmap? = null
    val packed: ByteArray? = readbackBuffer.use { buffer ->
        try {
            outOfMemoryError.await()?.let { throw it }
            validationError.await()?.let { throw it }
            buffer.mapAndAwait(MapMode.Read, 0, bufferSize)
            val mapped = buffer.getConstMappedRange(size = bufferSize)
            if (alignedBytesPerRow == rowBytes || height == 1) {
                val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
                try {
                    bitmap.copyPixelsFromBuffer(mapped)
                } catch (t: Throwable) {
                    bitmap.recycle()
                    throw t
                }
                directBitmap = bitmap
                null
            } else {
                ByteArray(pixelBytes).also { bytes ->
                    for (row in 0 until height) {
                        mapped.position(row * alignedBytesPerRow)
                        mapped.get(bytes, row * rowBytes, rowBytes)
                    }
                }
            }
        } finally {
            buffer.destroy()
        }
    }

    directBitmap?.let { return it }
    val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
    try {
        bitmap.copyPixelsFromBuffer(ByteBuffer.wrap(checkNotNull(packed)))
    } catch (t: Throwable) {
        bitmap.recycle()
        throw t
    }
    return bitmap
}
