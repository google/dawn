package androidx.webgpu

import java.lang.reflect.Modifier
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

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
