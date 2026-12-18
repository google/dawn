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

#include "gtest/gtest.h"
#include "src/dawn/common/GPUInfo.h"
#include "src/dawn/native/vulkan/VulkanInfo.h"

namespace dawn::native::vulkan {
namespace {

VulkanDeviceInfo MakeDeviceInfoWithDriverId(VkDriverId driverId,
                                            uint32_t vendorId = gpu_info::kVendorID_Intel,
                                            uint32_t driverVersion = 0) {
    VulkanDeviceInfo info = {};
    info.extensions.set(DeviceExt::DriverProperties, true);
    info.driverProperties.driverID = driverId;
    info.properties.vendorID = vendorId;
    info.properties.driverVersion = driverVersion;
    return info;
}

TEST(VulkanInfoTests, IsMesaForMesaDriverIds) {
    const VkDriverId kMesaDriverIds[] = {
        VK_DRIVER_ID_MESA_RADV,       VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA,
        VK_DRIVER_ID_MESA_LLVMPIPE,   VK_DRIVER_ID_MESA_TURNIP,
        VK_DRIVER_ID_MESA_V3DV,       VK_DRIVER_ID_MESA_PANVK,
        VK_DRIVER_ID_MESA_VENUS,      VK_DRIVER_ID_MESA_DOZEN,
        VK_DRIVER_ID_MESA_NVK,        VK_DRIVER_ID_IMAGINATION_OPEN_SOURCE_MESA,
        VK_DRIVER_ID_MESA_HONEYKRISP, VK_DRIVER_ID_MESA_KOSMICKRISP,
        VK_DRIVER_ID_MESA_GFXSTREAM,
#if VK_HEADER_VERSION >= 371
        VK_DRIVER_ID_MESA_DORAJI,
#endif
#if VK_HEADER_VERSION >= 372
        VK_DRIVER_ID_MESA_ETNAVK,
#endif
    };

    for (VkDriverId id : kMesaDriverIds) {
        VulkanDeviceInfo info = MakeDeviceInfoWithDriverId(id);
        EXPECT_TRUE(info.IsMesaDriver()) << "driverID=" << static_cast<int>(id);
    }
}

TEST(VulkanInfoTests, IsMesaFalseForNonMesaDriverIds) {
    const VkDriverId kNonMesaDriverIds[] = {
        static_cast<VkDriverId>(0),
        VK_DRIVER_ID_AMD_PROPRIETARY,
        VK_DRIVER_ID_AMD_OPEN_SOURCE,
        VK_DRIVER_ID_NVIDIA_PROPRIETARY,
        VK_DRIVER_ID_INTEL_PROPRIETARY_WINDOWS,
        VK_DRIVER_ID_IMAGINATION_PROPRIETARY,
        VK_DRIVER_ID_QUALCOMM_PROPRIETARY,
        VK_DRIVER_ID_ARM_PROPRIETARY,
        VK_DRIVER_ID_GOOGLE_SWIFTSHADER,
        VK_DRIVER_ID_MOLTENVK,
        VK_DRIVER_ID_SAMSUNG_PROPRIETARY,
    };

    for (VkDriverId id : kNonMesaDriverIds) {
        VulkanDeviceInfo info = MakeDeviceInfoWithDriverId(id);
        EXPECT_FALSE(info.IsMesaDriver()) << "driverID=" << static_cast<int>(id);
    }
}

TEST(VulkanInfoTests, IsMesaWithoutDriverPropertiesExtension) {
    VulkanDeviceInfo intelWithoutExt = {};
    intelWithoutExt.properties.vendorID = gpu_info::kVendorID_Intel;
    intelWithoutExt.driverProperties.driverID = VK_DRIVER_ID_INTEL_OPEN_SOURCE_MESA;
    EXPECT_FALSE(intelWithoutExt.IsMesaDriver());

    VulkanDeviceInfo mesaSoftwareWithoutExt = {};
    mesaSoftwareWithoutExt.properties.vendorID = gpu_info::kVendorID_Mesa;
    EXPECT_TRUE(mesaSoftwareWithoutExt.IsMesaDriver());
}

}  // anonymous namespace
}  // namespace dawn::native::vulkan
