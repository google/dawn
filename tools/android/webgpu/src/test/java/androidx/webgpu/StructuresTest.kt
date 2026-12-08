package androidx.webgpu

import android.view.Surface
import java.lang.reflect.Modifier
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertSame
import org.junit.Assert.assertTrue
import org.junit.Test
import org.mockito.Mockito.mock

class StructuresTest {
  @Test
  fun defaultZeroTest() {
    val bindingLayoutEntry = GPUBindGroupLayoutEntry(binding = 0, visibility = ShaderStage.Vertex)
    assertEquals("default=zero member structures not initializing enums to their zero value",
      SamplerBindingType.BindingNotUsed, bindingLayoutEntry.sampler.type)
  }

  @Test
  fun defaultTest() {
    val sampler = GPUSamplerBindingLayout()
    assertEquals("Non-defaulted structure not initialized enum to IDL-specified default",
      SamplerBindingType.Filtering, sampler.type)
  }

  @Test
  fun surfaceDescriptorDefaultsAndBuilderTest() {
    val defaultDesc = GPUSurfaceDescriptor()
    assertNull(defaultDesc.label)
    assertNull(defaultDesc.surface)
    assertNull(defaultDesc.surfaceColorManagement)

    val mockSurface = mock(Surface::class.java)
    val directDesc = GPUSurfaceDescriptor(label = "direct", surface = mockSurface)
    assertEquals("direct", directDesc.label)
    assertSame(mockSurface, directDesc.surface)

    val builtDesc = GPUSurfaceDescriptor.Builder()
      .setLabel("built")
      .setSurface(mockSurface)
      .build()
    assertEquals("built", builtDesc.label)
    assertSame(mockSurface, builtDesc.surface)
  }

  @Test
  fun renderPassDescriptorMaxDrawCountDefaultsAndBuilderTest() {
    val defaultDesc = GPURenderPassDescriptor()
    assertEquals(50_000_000L, defaultDesc.maxDrawCount)

    val directDesc = GPURenderPassDescriptor(maxDrawCount = 42L)
    assertEquals(42L, directDesc.maxDrawCount)

    val defaultBuiltDesc = GPURenderPassDescriptor.Builder().build()
    assertEquals(50_000_000L, defaultBuiltDesc.maxDrawCount)

    val builtDesc = GPURenderPassDescriptor.Builder()
      .setMaxDrawCount(7L)
      .build()
    assertEquals(7L, builtDesc.maxDrawCount)

    assertEquals(
      Long::class.javaPrimitiveType,
      GPURenderPassDescriptor::class.java.getMethod("getMaxDrawCount").returnType
    )
  }

  @Test
  fun gpuEntryPointsAreJvmStaticTest() {
    val gpuClass = GPU::class.java
    val staticMethods = listOf(
      gpuClass.getMethod("createGPUInstance"),
      gpuClass.getMethod("createGPUInstance", GPUInstanceDescriptor::class.java),
      gpuClass.getMethod("getInstanceFeatures"),
      gpuClass.getMethod("getInstanceLimits"),
      gpuClass.getMethod("hasInstanceFeature", Int::class.javaPrimitiveType)
    )
    for (method in staticMethods) {
      assertTrue("${method.name} must be public", Modifier.isPublic(method.modifiers))
      assertTrue("${method.name} must be @JvmStatic", Modifier.isStatic(method.modifiers))
    }
  }
}
