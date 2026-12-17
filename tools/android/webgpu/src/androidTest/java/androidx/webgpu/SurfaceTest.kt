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

import android.graphics.SurfaceTexture
import android.view.Surface
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.filters.SmallTest
import androidx.webgpu.ValidationException
import androidx.webgpu.helper.WebGpu
import androidx.webgpu.helper.createWebGpu
import java.util.concurrent.Executors
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.ExecutorCoroutineDispatcher
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertThrows
import org.junit.Assume
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
@SmallTest
class SurfaceTest {

  companion object {
    private const val WIDTH = 600
    private const val HEIGHT = 800
  }

  private val dispatcher: CoroutineDispatcher = Executors.newSingleThreadExecutor { runnable ->
    Thread(runnable, "Test-WebGPU-Thread")
  }.asCoroutineDispatcher()
  private val testScope = CoroutineScope(dispatcher)
  private lateinit var surfaceTexture: SurfaceTexture
  private lateinit var validSurface: Surface
  private lateinit var webGpu: WebGpu

  @Before
  fun setup(): Unit = runBlocking {
    surfaceTexture = SurfaceTexture(0)
    surfaceTexture.setDefaultBufferSize(WIDTH, HEIGHT)
    validSurface = Surface(surfaceTexture)

    webGpu = createWebGpu(dispatcher = dispatcher, surface = validSurface)
    testScope.launch {
      webGpu.processEventsLoop()
    }
  }

  @After
  fun teardown() {
    if (::webGpu.isInitialized) {
      webGpu.close()
    }
    validSurface.release()
    surfaceTexture.release()
    testScope.cancel()
    (dispatcher as? ExecutorCoroutineDispatcher)?.close()
  }

  /**
   * Tests the basic surface lifecycle.
   * This test verifies that a surface can be successfully:
   * 1. Created from an Android Surface.
   * 2. Configured with valid parameters (dimensions, format).
   * 3. Used to acquire a texture that matches the configuration.
   * 4. Presented successfully to the underlying system.
   */
  @Test
  fun surfaceLifecycle_configureAndPresent_succeeds() {
    runBlocking {
      webGpu.execute {
        val surface = webGpu.webgpuSurface
        val adapter = webGpu.adapter

        val capabilities = surface.getCapabilities(adapter)
        val desiredFormat = TextureFormat.RGBA8Unorm

        if (desiredFormat !in capabilities.formats) {
          // If not, skip this test. It's not a failure, just not applicable.
          Assume.assumeTrue("Adapter does not support $desiredFormat for this surface", false)
        }
        val config =
          GPUSurfaceConfiguration(
            device = webGpu.device,
            format = desiredFormat,
            height = HEIGHT,
            width = WIDTH,
          )
        surface.configure(config)
        // ensure no errors are thrown
        val currentTexture = surface.getCurrentTexture().texture
        assertEquals(currentTexture.format, desiredFormat)
        assertEquals(currentTexture.height, HEIGHT)
        assertEquals(currentTexture.width, WIDTH)
        // The testcase will fail in case present() throws WebGpuException
        surface.present()
      }
    }
  }

  /**
   * Verifies that configuring a surface with invalid parameters (e.g., negative width)
   * results in a validation error.
   */
  @Test
  fun configure_withInvalidParameters_fails() {
    runBlocking {
      webGpu.execute<Unit> {
        val surface = webGpu.webgpuSurface
        val invalidConfig =
          GPUSurfaceConfiguration(
            device = webGpu.device,
            format = TextureFormat.RGBA8Unorm,
            height = HEIGHT,
            width = -1, // Invalid parameter
          )

        // Assert that calling configure with this invalid descriptor throws an error.
        assertThrows(ValidationException::class.java) { surface.configure(invalidConfig) }
      }
    }
  }

  /**
   * Verifies that [GPUSurfaceDescriptor] binds a valid Android [Surface] (both directly and via
   * [GPUSurfaceDescriptor.Builder]) and rejects a released [Surface] with
   * [IllegalArgumentException].
   */
  @Test
  fun createSurface_withValidAndReleasedSurface() {
    runBlocking {
      webGpu.execute<Unit> {
        webGpu.instance.createSurface(
          GPUSurfaceDescriptor(label = "test-surface", surface = validSurface)
        ).use { gpuSurface ->
          assertNotEquals(0L, gpuSurface.handle)
          assertNotNull(gpuSurface.getCapabilities(webGpu.adapter))
        }

        webGpu.instance.createSurface(
          GPUSurfaceDescriptor.Builder()
            .setLabel("builder-surface")
            .setSurface(validSurface)
            .build()
        ).use { gpuSurface ->
          assertNotEquals(0L, gpuSurface.handle)
          assertNotNull(gpuSurface.getCapabilities(webGpu.adapter))
        }

        val tempTexture = SurfaceTexture(0)
        val releasedSurface = Surface(tempTexture)
        releasedSurface.release()
        try {
          assertThrows(IllegalArgumentException::class.java) {
            webGpu.instance.createSurface(GPUSurfaceDescriptor(surface = releasedSurface)).close()
          }
        } finally {
          tempTexture.release()
        }
      }
    }
  }

  /**
   * Verifies that Dawn retains its own native window reference for the lifetime of a [GPUSurface]:
   * releasing the Android [Surface] before closing [GPUSurface] does not crash, and repeated
   * [GPUSurface] creation/destruction does not over-release the underlying window.
   */
  @Test
  fun createSurface_retainsAndReleasesNativeWindowSafely() {
    runBlocking {
      webGpu.execute {
        val tempTexture = SurfaceTexture(0)
        tempTexture.setDefaultBufferSize(WIDTH, HEIGHT)
        val tempSurface = Surface(tempTexture)
        var gpuSurface: GPUSurface? = null
        try {
          gpuSurface = webGpu.instance.createSurface(
            GPUSurfaceDescriptor(label = "temp-surface", surface = tempSurface)
          )
          assertNotEquals(0L, gpuSurface.handle)
          // Release the Java Surface while GPUSurface is still alive; Dawn must hold its own ref.
          tempSurface.release()
          // Exercise Dawn's retained ANativeWindow before releasing tempTexture.
          assertNotNull(gpuSurface.getCapabilities(webGpu.adapter))
        } finally {
          gpuSurface?.close()
          tempSurface.release()
          tempTexture.release()
        }

        // Repeatedly create and close GPUSurfaces for validSurface to verify refcount balance.
        repeat(10) {
          webGpu.instance.createSurface(
            GPUSurfaceDescriptor(surface = validSurface)
          ).use { repeatedSurface ->
            assertNotEquals(0L, repeatedSurface.handle)
          }
        }
        assertNotNull(webGpu.webgpuSurface.getCapabilities(webGpu.adapter))
      }
    }
  }
}
