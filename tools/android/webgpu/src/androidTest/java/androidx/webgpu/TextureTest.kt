/*
 * Copyright 2025 The Android Open Source Project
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
package androidx.webgpu

import android.graphics.Bitmap
import android.graphics.Color
import androidx.test.filters.SmallTest
import androidx.webgpu.WebGpuTestConstants.EMULATOR_TESTS_MIN_API_LEVEL
import androidx.webgpu.helper.WebGpu
import androidx.webgpu.helper.createWebGpu
import java.nio.ByteBuffer
import java.util.concurrent.Executor
import java.util.concurrent.Executors
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.ExecutorCoroutineDispatcher
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.cancel
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withContext
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Before
import org.junit.Rule
import org.junit.Test

@Suppress("UNUSED_VARIABLE")
@SmallTest
class TextureTest {
  private val dispatcher: CoroutineDispatcher = Executors.newSingleThreadExecutor { runnable ->
    Thread(runnable, "Test-WebGPU-Thread")
  }.asCoroutineDispatcher()
  private val testScope = CoroutineScope(dispatcher)
  private lateinit var device: GPUDevice
  private lateinit var webGpu: WebGpu

  @get:Rule
  val apiSkipRule = ApiLevelSkipRule()

  @Before
  fun setup(): Unit = runBlocking {
    webGpu = createWebGpu(dispatcher)
    device = webGpu.device
    testScope.launch {
      webGpu.processEventsLoop()
    }
  }

  @After
  fun teardown() {
    if (::webGpu.isInitialized) {
      webGpu.close()
    }
    testScope.cancel()
    (dispatcher as? ExecutorCoroutineDispatcher)?.close()
  }

  @Test
  fun testTextureProperties() {
    runBlocking {
      val unused = webGpu.execute {
        val testTextureDescriptor = GPUTextureDescriptor(
          size = GPUExtent3D(width = 32, height = 16, depthOrArrayLayers = 1),
          format = TextureFormat.RGBA8Unorm,
          usage = TextureUsage.TextureBinding or TextureUsage.CopyDst,
          mipLevelCount = 1,
          sampleCount = 1,
          dimension = TextureDimension._2D
        )
        val texture = device.createTexture(testTextureDescriptor)
        try {
          assertEquals(testTextureDescriptor.size.width, texture.width)
          assertEquals(testTextureDescriptor.size.height, texture.height)
          assertEquals(testTextureDescriptor.size.depthOrArrayLayers, texture.depthOrArrayLayers)
          assertEquals(testTextureDescriptor.format, texture.format)
          assertEquals(testTextureDescriptor.usage, texture.usage)
          assertEquals(testTextureDescriptor.mipLevelCount, texture.mipLevelCount)
          assertEquals(testTextureDescriptor.sampleCount, texture.sampleCount)
          assertEquals(testTextureDescriptor.dimension, texture.dimension)
        } finally {
          texture.destroy()
        }
      }
    }
  }

  /**
   * Verifies that creating a texture with an invalid combination of usage flags
   * (e.g., multisampling with storage binding) fails validation.
   */
  @Test
  fun createTexture_withInvalidUsageCombination_fails() {
    runBlocking {
      val unused = webGpu.execute {
        // According to the WebGPU specification, a multisampled texture (sampleCount > 1)
        // cannot have the StorageBinding usage flag. This is a guaranteed validation error.
        val invalidDescriptor = GPUTextureDescriptor(
          size = GPUExtent3D(width = 32, height = 16, depthOrArrayLayers = 1),
          format = TextureFormat.RGBA8Unorm,  // A standard format is fine.
          sampleCount = 4,  // Multisampled.
          usage = TextureUsage.RenderAttachment or TextureUsage.StorageBinding // Invalid combination
        )

        assertThrows(ValidationException::class.java) {
          val unusedGPUTexture = device.createTexture(invalidDescriptor)
        }
      }
    }
  }

  /**
   * Verifies that using a view from a destroyed texture generates an uncaptured error
   * upon submission to the queue.
   */
  @Test
  fun useOfDestroyedTextureView_firesUncapturedError() {
    runBlocking {
      val unused = webGpu.execute {
        val textureDescriptor = GPUTextureDescriptor(
          size = GPUExtent3D(width = 32, height = 16, depthOrArrayLayers = 1),
          format = TextureFormat.RGBA8Unorm,
          usage = TextureUsage.RenderAttachment
        )

        val texture = device.createTexture(textureDescriptor)
        texture.destroy()

        val invalidView = texture.createView()

        val encoder = device.createCommandEncoder()
        try {
          val passEncoder = encoder.beginRenderPass(
            GPURenderPassDescriptor(
              colorAttachments = arrayOf(
                GPURenderPassColorAttachment(
                  view = invalidView,
                  loadOp = LoadOp.Clear,
                  storeOp = StoreOp.Store,
                  clearValue = GPUColor(r = 1.0, g = 0.0, b = 0.0, a = 1.0)
                )
              )
            )
          )
          passEncoder.end()
          val commandBuffer = encoder.finish()

          val queue = device.getQueue()
          val unusedAssert = assertThrowsSuspend(ValidationException::class.java) {
            queue.submit(arrayOf(commandBuffer))
            val unusedQueueWorkDoneReturn = queue.onSubmittedWorkDone()
          }
        } finally {
          encoder.close()
        }
      }
    }
  }

  /**
   * Verifies that [GPUDevice.createBitmap] rejects unsupported texture formats such as BGRA8Unorm.
   */
  @Test
  fun createBitmap_withUnsupportedFormat_fails() {
    runBlocking {
      val unused = webGpu.execute {
        val descriptor = GPUTextureDescriptor(
          size = GPUExtent3D(width = 64, height = 16, depthOrArrayLayers = 1),
          format = TextureFormat.BGRA8Unorm,
          usage = TextureUsage.CopySrc
        )
        val texture = device.createTexture(descriptor)
        try {
          assertThrowsSuspend(IllegalArgumentException::class.java) {
            val unusedBm = device.createBitmap(texture)
          }
        } finally {
          texture.destroy()
          texture.close()
        }
      }
    }
  }

  /**
   * Verifies that creating a GPU texture from a Bitmap succeeds and preserves dimensions, format,
   * and usage flags.
   */
  @Test
  fun createGPUTexture_fromBitmap_succeeds() {
    runBlocking {
      val unused = webGpu.execute {
        val bitmap = Bitmap.createBitmap(64, 16, Bitmap.Config.ARGB_8888)
        try {
          val texture = device.createGPUTexture(bitmap)
          try {
            assertEquals(64, texture.width)
            assertEquals(16, texture.height)
            assertEquals(TextureFormat.RGBA8Unorm, texture.format)
            assertEquals(
              TextureUsage.TextureBinding or TextureUsage.CopyDst or TextureUsage.RenderAttachment,
              texture.usage
            )
          } finally {
            texture.destroy()
            texture.close()
          }
        } finally {
          bitmap.recycle()
        }
      }
    }
  }

  /**
   * Verifies that [GPUDevice.createGPUTexture] uploads pixel data accurately and can be sampled
   * and read back via [GPUDevice.createBitmap] on a 256-byte-aligned width (64 px).
   */
  @Test
  @ApiRequirement(minApi = EMULATOR_TESTS_MIN_API_LEVEL, onlySkipOnEmulator = true)
  fun createGPUTexture_uploadsPixelsAccurately() {
    assertBitmapRoundTrip(width = 64, height = 16)
  }

  /**
   * Verifies that [GPUDevice.createBitmap] supports widths that are not multiples of 64 by
   * padding `bytesPerRow` to 256-byte alignment and stripping row padding during readback.
   */
  @Test
  @ApiRequirement(minApi = EMULATOR_TESTS_MIN_API_LEVEL, onlySkipOnEmulator = true)
  fun createBitmap_withNonMultipleOf64Width_succeeds() {
    assertBitmapRoundTrip(width = 65, height = 16)
  }

  /**
   * Verifies that [GPUDevice.createBitmap] supports single-row unaligned widths without
   * intermediate row unpacking.
   */
  @Test
  @ApiRequirement(minApi = EMULATOR_TESTS_MIN_API_LEVEL, onlySkipOnEmulator = true)
  fun createBitmap_withSingleRowUnalignedWidth_succeeds() {
    assertBitmapRoundTrip(width = 65, height = 1)
  }

  /**
   * Verifies that [GPUDevice.createBitmap] reads back [TextureFormat.RGBA8UnormSrgb] textures
   * verbatim without alpha or color-space conversion.
   */
  @Test
  @ApiRequirement(minApi = EMULATOR_TESTS_MIN_API_LEVEL, onlySkipOnEmulator = true)
  fun createBitmap_withRGBA8UnormSrgb_succeeds() {
    runBlocking {
      val unused = webGpu.execute {
        val width = 65
        val height = 16
        val fillColor = Color.argb(255, 51, 153, 204)
        val row1Color = Color.argb(255, 34, 187, 85)
        val cornerColor = Color.argb(255, 221, 68, 17)
        val srcBitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888).apply {
          eraseColor(fillColor)
          setPixel(0, 1, row1Color)
          setPixel(width - 1, height - 1, cornerColor)
        }
        try {
          val pixels = ByteBuffer.allocateDirect(srcBitmap.byteCount)
          srcBitmap.copyPixelsToBuffer(pixels)
          val size = GPUExtent3D(width = width, height = height)
          val texture = device.createTexture(
            GPUTextureDescriptor(
              size = size,
              format = TextureFormat.RGBA8UnormSrgb,
              usage = TextureUsage.CopyDst or TextureUsage.CopySrc
            )
          )
          try {
            device.queue.use { queue ->
              queue.writeTexture(
                dataLayout = GPUTexelCopyBufferLayout(
                  bytesPerRow = srcBitmap.rowBytes,
                  rowsPerImage = height
                ),
                data = pixels,
                destination = GPUTexelCopyTextureInfo(texture = texture),
                writeSize = size
              )
            }
            val resultBitmap = device.createBitmap(texture)
            try {
              assertEquals(width, resultBitmap.width)
              assertEquals(height, resultBitmap.height)
              assertEquals(fillColor, resultBitmap.getPixel(0, 0))
              assertEquals(row1Color, resultBitmap.getPixel(0, 1))
              assertEquals(cornerColor, resultBitmap.getPixel(width - 1, height - 1))
            } finally {
              resultBitmap.recycle()
            }
          } finally {
            texture.destroy()
            texture.close()
          }
        } finally {
          srcBitmap.recycle()
        }
      }
    }
  }

  /**
   * Verifies that [GPUDevice.createBitmap] rejects textures without [TextureUsage.CopySrc].
   */
  @Test
  fun createBitmap_withoutCopySrcUsage_fails() {
    runBlocking {
      val unused = webGpu.execute {
        val texture = device.createTexture(
          GPUTextureDescriptor(
            size = GPUExtent3D(width = 16, height = 16),
            format = TextureFormat.RGBA8Unorm,
            usage = TextureUsage.TextureBinding
          )
        )
        try {
          assertThrowsSuspend(IllegalArgumentException::class.java) {
            val unusedBitmap = device.createBitmap(texture)
          }
        } finally {
          texture.destroy()
          texture.close()
        }
      }
    }
  }

  /**
   * Verifies that [GPUDevice.createBitmap] rejects multisampled textures.
   */
  @Test
  fun createBitmap_withMultisampledTexture_fails() {
    runBlocking {
      val unused = webGpu.execute {
        val texture = device.createTexture(
          GPUTextureDescriptor(
            size = GPUExtent3D(width = 16, height = 16),
            format = TextureFormat.RGBA8Unorm,
            sampleCount = 4,
            usage = TextureUsage.RenderAttachment or TextureUsage.CopySrc
          )
        )
        try {
          assertThrowsSuspend(IllegalArgumentException::class.java) {
            val unusedBitmap = device.createBitmap(texture)
          }
        } finally {
          texture.destroy()
          texture.close()
        }
      }
    }
  }

  /**
   * Verifies that [GPUDevice.createBitmap] rejects non-2D textures.
   */
  @Test
  fun createBitmap_withNon2DTexture_fails() {
    runBlocking {
      val unused = webGpu.execute {
        val texture = device.createTexture(
          GPUTextureDescriptor(
            size = GPUExtent3D(width = 16, height = 16, depthOrArrayLayers = 2),
            dimension = TextureDimension._3D,
            format = TextureFormat.RGBA8Unorm,
            usage = TextureUsage.CopySrc
          )
        )
        try {
          assertThrowsSuspend(IllegalArgumentException::class.java) {
            val unusedBitmap = device.createBitmap(texture)
          }
        } finally {
          texture.destroy()
          texture.close()
        }
      }
    }
  }

  /**
   * Verifies that [GPUDevice.createBitmap] throws [ValidationException] for a destroyed texture
   * even when the device uses a non-throwing [UncapturedErrorCallback].
   */
  @Test
  fun createBitmap_withDestroyedTexture_fails() {
    runBlocking {
      val silentWebGpu = createWebGpu(
        deviceDescriptor = GPUDeviceDescriptor(
          deviceLostCallback = DeviceLostCallback { _, _, _ -> },
          deviceLostCallbackExecutor = Executor(Runnable::run),
          uncapturedErrorCallback = UncapturedErrorCallback { _, _, _ -> },
          uncapturedErrorCallbackExecutor = Executor(Runnable::run),
        )
      )
      val pollingJob = launch { silentWebGpu.processEventsLoop() }
      try {
        val unused = silentWebGpu.execute {
          val texture = silentWebGpu.device.createTexture(
            GPUTextureDescriptor(
              size = GPUExtent3D(width = 16, height = 16),
              format = TextureFormat.RGBA8Unorm,
              usage = TextureUsage.CopySrc
            )
          )
          try {
            texture.destroy()
            assertThrowsSuspend(ValidationException::class.java) {
              val unusedBitmap = silentWebGpu.device.createBitmap(texture)
            }
          } finally {
            texture.close()
          }
        }
      } finally {
        withContext(NonCancellable) {
          pollingJob.cancelAndJoin()
        }
        silentWebGpu.close()
      }
    }
  }

  /**
   * Verifies that [GPUDevice.createGPUTexture] rejects non-ARGB_8888 bitmaps.
   */
  @Test
  fun createGPUTexture_withUnsupportedBitmapConfig_fails() {
    runBlocking {
      val unused = webGpu.execute {
        val bitmap = Bitmap.createBitmap(16, 16, Bitmap.Config.RGB_565)
        try {
          assertThrows(IllegalArgumentException::class.java) {
            device.createGPUTexture(bitmap)
          }
        } finally {
          bitmap.recycle()
        }
      }
    }
  }

  /**
   * Verifies that [GPUDevice.createGPUTexture] rejects recycled bitmaps.
   */
  @Test
  fun createGPUTexture_withRecycledBitmap_fails() {
    runBlocking {
      val unused = webGpu.execute {
        val bitmap = Bitmap.createBitmap(16, 16, Bitmap.Config.ARGB_8888)
        bitmap.recycle()
        assertThrows(IllegalArgumentException::class.java) {
          device.createGPUTexture(bitmap)
        }
      }
    }
  }

  private fun assertBitmapRoundTrip(width: Int, height: Int) {
    runBlocking {
      val unused = webGpu.execute {
        val fillColor = Color.argb(255, 51, 153, 204)
        val row1Color = Color.argb(255, 34, 187, 85)
        val cornerColor = Color.argb(255, 221, 68, 17)
        val srcBitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888).apply {
          eraseColor(fillColor)
          if (height > 1) {
            setPixel(0, 1, row1Color)
          }
          setPixel(width - 1, height - 1, cornerColor)
        }
        try {
          val srcTexture = device.createGPUTexture(srcBitmap)
          val dstTexture = device.createTexture(
            GPUTextureDescriptor(
              size = GPUExtent3D(width = width, height = height),
              format = TextureFormat.RGBA8Unorm,
              usage = TextureUsage.RenderAttachment or TextureUsage.CopySrc
            )
          )
          try {
            copyTextureViaRenderPass(srcTexture, dstTexture)
            val resultBitmap = device.createBitmap(dstTexture)
            try {
              assertEquals(width, resultBitmap.width)
              assertEquals(height, resultBitmap.height)
              assertEquals(fillColor, resultBitmap.getPixel(0, 0))
              if (height > 1) {
                assertEquals(row1Color, resultBitmap.getPixel(0, 1))
              }
              assertEquals(cornerColor, resultBitmap.getPixel(width - 1, height - 1))
            } finally {
              resultBitmap.recycle()
            }
          } finally {
            dstTexture.destroy()
            dstTexture.close()
            srcTexture.destroy()
            srcTexture.close()
          }
        } finally {
          srcBitmap.recycle()
        }
      }
    }
  }

  private fun copyTextureViaRenderPass(srcTexture: GPUTexture, dstTexture: GPUTexture) {
    val resources = mutableListOf<AutoCloseable>()
    fun <T : AutoCloseable> T.track(): T = also { resources.add(it) }
    try {
      val shaderModule = device.createShaderModule(
        GPUShaderModuleDescriptor(
          shaderSourceWGSL = GPUShaderSourceWGSL(
            code = """
              @group(0) @binding(0) var srcTex: texture_2d<f32>;

              @vertex fn vs(@builtin(vertex_index) idx: u32) -> @builtin(position) vec4f {
                var pos = array<vec2f, 3>(
                  vec2f(-1.0, -1.0),
                  vec2f(3.0, -1.0),
                  vec2f(-1.0, 3.0),
                );
                return vec4f(pos[idx], 0.0, 1.0);
              }

              @fragment fn fs(@builtin(position) pos: vec4f) -> @location(0) vec4f {
                return textureLoad(srcTex, vec2<i32>(pos.xy), 0);
              }
            """.trimIndent()
          )
        )
      ).track()
      val pipeline = device.createRenderPipeline(
        GPURenderPipelineDescriptor(
          vertex = GPUVertexState(module = shaderModule, entryPoint = "vs"),
          primitive = GPUPrimitiveState(topology = PrimitiveTopology.TriangleList),
          fragment = GPUFragmentState(
            module = shaderModule,
            entryPoint = "fs",
            targets = arrayOf(GPUColorTargetState(format = TextureFormat.RGBA8Unorm))
          )
        )
      ).track()
      val srcView = srcTexture.createView().track()
      val dstView = dstTexture.createView().track()
      val layout = pipeline.getBindGroupLayout(0).track()
      val bindGroup = device.createBindGroup(
        GPUBindGroupDescriptor(
          layout = layout,
          entries = arrayOf(GPUBindGroupEntry(binding = 0, textureView = srcView))
        )
      ).track()
      val encoder = device.createCommandEncoder().track()
      encoder.beginRenderPass(
        GPURenderPassDescriptor(
          colorAttachments = arrayOf(
            GPURenderPassColorAttachment(
              loadOp = LoadOp.Clear,
              storeOp = StoreOp.Store,
              clearValue = GPUColor(0.0, 0.0, 0.0, 0.0),
              view = dstView
            )
          )
        )
      ).use { pass ->
        pass.setPipeline(pipeline)
        pass.setBindGroup(0, bindGroup)
        pass.draw(3)
        pass.end()
      }
      val commandBuffer = encoder.finish().track()
      device.queue.use { it.submit(arrayOf(commandBuffer)) }
    } finally {
      resources.asReversed().forEach { it.close() }
    }
  }
}