// Copyright 2019 The Dawn & Tint Authors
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

#include <utility>
#include <vector>

#include "gtest/gtest.h"
#include "src/dawn/native/Adapter.h"
#include "src/dawn/native/Features.h"
#include "src/dawn/native/Instance.h"
#include "src/dawn/native/Limits.h"
#include "src/dawn/native/PhysicalDevice.h"
#include "src/dawn/native/Toggles.h"
#include "src/dawn/native/null/DeviceNull.h"
#include "src/dawn/utils/WGPUHelpers.h"
#include "src/utils/compiler.h"
#include "src/utils/span.h"

namespace dawn {
namespace {

using ::testing::Test;

class FeatureTests : public Test {
  public:
    FeatureTests()
        : Test(),
          mInstanceBase([]() -> Ref<dawn::native::InstanceBase> {
              static constexpr auto kMultipleDevicesPerAdapter =
                  wgpu::InstanceFeatureName::MultipleDevicesPerAdapter;
              dawn::native::InstanceDescriptor instanceDesc = {
                  .requiredFeatures = SpanFromRef(kMultipleDevicesPerAdapter),
              };
              return dawn::native::APICreateInstance(&instanceDesc);
          }()),
          mPhysicalDevice(native::null::PhysicalDevice::Create(mInstanceBase.Get())),
          mAdapterBase(mInstanceBase.Get(),
                       mPhysicalDevice.Get(),
                       wgpu::FeatureLevel::Core,
                       native::TogglesState(native::ToggleStage::Adapter)
                           .SetForTesting(native::Toggle::AllowExperimentalAPIs, true, false),
                       wgpu::PowerPreference::Undefined),
          mUnsafeAdapterBase(mInstanceBase.Get(),
                             mPhysicalDevice.Get(),
                             wgpu::FeatureLevel::Core,
                             native::TogglesState(native::ToggleStage::Adapter)
                                 .SetForTesting(native::Toggle::AllowUnsafeAPIs, true, true)
                                 .SetForTesting(native::Toggle::AllowExperimentalAPIs, true, true),
                             wgpu::PowerPreference::Undefined),
          mStableOnlyAdapterBase(
              mInstanceBase.Get(),
              mPhysicalDevice.Get(),
              wgpu::FeatureLevel::Core,
              native::TogglesState(native::ToggleStage::Adapter)
                  .SetForTesting(native::Toggle::AllowUnsafeAPIs, false, false)
                  .SetForTesting(native::Toggle::AllowExperimentalAPIs, false, false),
              wgpu::PowerPreference::Undefined) {}

    std::vector<wgpu::FeatureName> GetAllFeatureNames() {
        std::vector<wgpu::FeatureName> allFeatureNames(kTotalFeaturesCount);
        for (size_t i = 0; i < kTotalFeaturesCount; ++i) {
            allFeatureNames[i] = native::ToCppAPI(static_cast<native::Feature>(i));
        }
        return allFeatureNames;
    }

    static constexpr size_t kTotalFeaturesCount =
        static_cast<size_t>(native::kEnumCount<native::Feature>);

  protected:
    // By default AllowUnsafeAPIs is disabled in this instance.
    Ref<dawn::native::InstanceBase> mInstanceBase;
    Ref<native::null::PhysicalDevice> mPhysicalDevice;
    // Adapters configured with different toggle states on the same physical device:
    // - mAdapterBase: AllowUnsafeAPIs disabled, AllowExperimentalAPIs enabled.
    // - mUnsafeAdapterBase: both AllowUnsafeAPIs and AllowExperimentalAPIs enabled.
    // - mStableOnlyAdapterBase: both AllowUnsafeAPIs and AllowExperimentalAPIs disabled.
    native::AdapterBase mAdapterBase;
    native::AdapterBase mUnsafeAdapterBase;
    native::AdapterBase mStableOnlyAdapterBase;
};

// Test the creation of a device will fail if the requested feature is not supported on the
// Adapter.
TEST_F(FeatureTests, AdapterWithRequiredFeatureDisabled) {
    const std::vector<wgpu::FeatureName> kAllFeatureNames = GetAllFeatureNames();
    for (size_t i = 0; i < kTotalFeaturesCount; ++i) {
        native::Feature notSupportedFeature = static_cast<native::Feature>(i);

        std::vector<wgpu::FeatureName> featureNamesWithoutOne = kAllFeatureNames;
        featureNamesWithoutOne.erase(featureNamesWithoutOne.begin() + i);
        mPhysicalDevice->SetSupportedFeaturesForTesting(featureNamesWithoutOne);

        // Test that the default adapter validates features as expected.
        {
            native::Adapter adapterWithoutFeature(&mAdapterBase);

            wgpu::DeviceDescriptor deviceDescriptor;
            wgpu::FeatureName featureName = native::ToCppAPI(notSupportedFeature);
            deviceDescriptor.requiredFeatures = &featureName;
            deviceDescriptor.requiredFeatureCount = 1;

            WGPUDevice deviceWithFeature = adapterWithoutFeature.CreateDevice(
                reinterpret_cast<const WGPUDeviceDescriptor*>(&deviceDescriptor));
            ASSERT_EQ(nullptr, deviceWithFeature);
        }

        // Test that an adapter with AllowUnsafeApis enabled validates features as expected.
        {
            native::Adapter adapterWithoutFeature(&mUnsafeAdapterBase);

            wgpu::DeviceDescriptor deviceDescriptor;
            wgpu::FeatureName featureName = native::ToCppAPI(notSupportedFeature);
            deviceDescriptor.requiredFeatures = &featureName;
            deviceDescriptor.requiredFeatureCount = 1;

            WGPUDevice deviceWithFeature = adapterWithoutFeature.CreateDevice(
                reinterpret_cast<const WGPUDeviceDescriptor*>(&deviceDescriptor));
            ASSERT_EQ(nullptr, deviceWithFeature);
        }

        // Test that an adapter with both AllowUnsafeAPIs and AllowExperimentalAPIs disabled
        // validates features as expected.
        {
            native::Adapter adapterWithoutFeature(&mStableOnlyAdapterBase);

            wgpu::DeviceDescriptor deviceDescriptor;
            wgpu::FeatureName featureName = native::ToCppAPI(notSupportedFeature);
            deviceDescriptor.requiredFeatures = &featureName;
            deviceDescriptor.requiredFeatureCount = 1;

            WGPUDevice deviceWithFeature = adapterWithoutFeature.CreateDevice(
                reinterpret_cast<const WGPUDeviceDescriptor*>(&deviceDescriptor));
            ASSERT_EQ(nullptr, deviceWithFeature);
        }
    }
}

bool IsUnsafe(wgpu::FeatureName feature) {
    return native::kFeatureNameAndInfoList[native::FromCppAPI(feature)].featureSafety ==
           native::FeatureInfo::FeatureSafety::Unsafe;
}

bool IsExperimental(wgpu::FeatureName feature) {
    return native::kFeatureNameAndInfoList[native::FromCppAPI(feature)].featureStability ==
           native::FeatureInfo::FeatureStability::Experimental;
}

// Test creating device requiring a supported feature can succeed (with AllowUnsafeAPIs enabled on
// the adapter for unsafe features), and Device.APIGetFeatures() can return the enabled features
// correctly.
TEST_F(FeatureTests, RequireAndGetEnabledFeatures) {
    native::Adapter adapter(&mAdapterBase);
    native::Adapter unsafeAdapterAllow(&mUnsafeAdapterBase);
    native::Adapter stableOnlyAdapter(&mStableOnlyAdapterBase);

    for (size_t i = 0; i < kTotalFeaturesCount; ++i) {
        native::Feature feature = static_cast<native::Feature>(i);
        wgpu::FeatureName featureName = native::ToCppAPI(feature);

        // Enable features that are implicitly enabled by other features.
        absl::flat_hash_set<wgpu::FeatureName> requiredFeaturesSet =
            utils::FeatureAndImplicitlyEnabled(featureName);

        std::vector<wgpu::FeatureName> features(requiredFeaturesSet.cbegin(),
                                                requiredFeaturesSet.cend());
        bool requiredUnsafeFeature = false;
        bool requiredExperimentalFeature = false;
        for (auto requiredFeature : features) {
            requiredUnsafeFeature = requiredUnsafeFeature || IsUnsafe(requiredFeature);
            requiredExperimentalFeature =
                requiredExperimentalFeature || IsExperimental(requiredFeature);
        }

        wgpu::DeviceDescriptor deviceDescriptor;
        deviceDescriptor.requiredFeatures = features.data();
        deviceDescriptor.requiredFeatureCount = features.size();

        // Helper to check the returned device has all required features
        auto ExpectDeviceHasRequiredFeatures =
            [&requiredFeaturesSet](native::DeviceBase* deviceBase) {
                native::SupportedFeatures enabledFeatures;
                deviceBase->APIGetFeatures(&enabledFeatures);
                bool explicitlyRequireCore =
                    requiredFeaturesSet.contains(wgpu::FeatureName::CoreFeaturesAndLimits);
                // wgpu::FeatureName::CoreFeaturesAndLimits is required implicitly in core mode
                ASSERT_EQ(requiredFeaturesSet.size() + (explicitlyRequireCore ? 0 : 1),
                          enabledFeatures.features.size());
                for (wgpu::FeatureName enabledFeature : enabledFeatures.features) {
                    if (!explicitlyRequireCore &&
                        enabledFeature == wgpu::FeatureName::CoreFeaturesAndLimits) {
                        continue;
                    }
                    EXPECT_TRUE(requiredFeaturesSet.contains(enabledFeature));
                }
            };

        // Test with the default adapter.
        {
            native::DeviceBase* deviceBase = native::FromAPI(adapter.CreateDevice(
                reinterpret_cast<const WGPUDeviceDescriptor*>(&deviceDescriptor)));

            // Creating a device with unsafe feature requires the adapter enables
            // AllowUnsafeAPIs, otherwise expect validation error.
            if (requiredUnsafeFeature) {
                ASSERT_EQ(nullptr, deviceBase) << i;
            } else {
                // Requiring safe features should succeed.
                ASSERT_NE(nullptr, deviceBase);
                ExpectDeviceHasRequiredFeatures(deviceBase);
                deviceBase->APIRelease();
            }
        }

        // Test with the adapter with AllowUnsafeApis toggles enabled, creating device should always
        // succeed.
        {
            native::DeviceBase* deviceBase = native::FromAPI(unsafeAdapterAllow.CreateDevice(
                reinterpret_cast<const WGPUDeviceDescriptor*>(&deviceDescriptor)));

            ASSERT_NE(nullptr, deviceBase);
            ExpectDeviceHasRequiredFeatures(deviceBase);
            deviceBase->APIRelease();
        }

        // Test with an adapter that disables both AllowUnsafeAPIs and AllowExperimentalAPIs:
        // only Safe + Stable features succeed.
        {
            native::DeviceBase* deviceBase = native::FromAPI(stableOnlyAdapter.CreateDevice(
                reinterpret_cast<const WGPUDeviceDescriptor*>(&deviceDescriptor)));

            if (requiredUnsafeFeature || requiredExperimentalFeature) {
                ASSERT_EQ(nullptr, deviceBase) << i;
            } else {
                ASSERT_NE(nullptr, deviceBase) << i;
                ExpectDeviceHasRequiredFeatures(deviceBase);
                deviceBase->APIRelease();
            }
        }
    }
}

// A physical device that, like the Vulkan one, only finds out while gathering its limits whether
// it supports the core feature level. Contrary to null::PhysicalDevice it doesn't enable all the
// features, so CoreFeaturesAndLimits can only be enabled by PhysicalDeviceBase::Initialize().
class PhysicalDeviceWithLimitsBasedCoreSupport final : public native::PhysicalDeviceBase {
  public:
    PhysicalDeviceWithLimitsBasedCoreSupport(native::InstanceBase* instance,
                                             uint32_t maxTextureDimension2D)
        : PhysicalDeviceBase(instance, wgpu::BackendType::Null),
          mMaxTextureDimension2D(maxTextureDimension2D) {}

    bool SupportsExternalImages() const override { return false; }

    bool SupportsFeatureLevel(wgpu::FeatureLevel featureLevel) const override {
        return featureLevel == wgpu::FeatureLevel::Compatibility || mSupportsCoreFeatureLevel;
    }

    void SetupBackendAdapterToggles(platform::Platform* platform,
                                    native::TogglesState* adapterToggles) const override {}

    void SetupBackendDeviceToggles(platform::Platform* platform,
                                   const native::FeaturesSet& requiredFeatures,
                                   native::TogglesState* deviceToggles) const override {}

    void PopulateBackendProperties(native::UnpackedPtr<native::AdapterInfo>& info,
                                   const native::TogglesState& adapterToggles) const override {}

    native::ResultOrError<native::PhysicalDeviceSurfaceCapabilities> GetSurfaceCapabilities(
        const native::Surface* surface) const override {
        return native::PhysicalDeviceSurfaceCapabilities{};
    }

  private:
    native::ResultOrError<Ref<native::DeviceBase>> CreateDeviceImpl(
        native::AdapterBase* adapter,
        const native::UnpackedPtr<native::DeviceDescriptor>& descriptor,
        const native::TogglesState& deviceToggles,
        Ref<native::DeviceBase::DeviceLostEvent>&& lostEvent) override {
        return native::null::Device::Create(adapter, descriptor, deviceToggles,
                                            std::move(lostEvent));
    }

    native::MaybeError InitializeImpl() override { return {}; }

    void InitializeSupportedFeaturesImpl() override {}

    native::MaybeError InitializeSupportedLimitsImpl(native::CombinedLimits* limits) override {
        native::CombinedLimits coreLimits;
        native::GetDefaultLimits(&coreLimits, wgpu::FeatureLevel::Core);
        if (mMaxTextureDimension2D < coreLimits.v1.maxTextureDimension2D) {
            mSupportsCoreFeatureLevel = false;
        }

        GetDefaultLimitsForSupportedFeatureLevel(limits);
        limits->v1.maxTextureDimension2D = mMaxTextureDimension2D;
        return {};
    }

    native::FeatureValidationResult ValidateFeatureSupportedWithTogglesImpl(
        wgpu::FeatureName feature,
        const native::TogglesState& toggles) const override {
        return native::FeatureValidationResult();
    }

    const uint32_t mMaxTextureDimension2D;
    bool mSupportsCoreFeatureLevel = true;
};

class CoreFeaturesAndLimitsTests : public Test {
  protected:
    void SetUp() override {
        static constexpr auto kMultipleDevicesPerAdapter =
            wgpu::InstanceFeatureName::MultipleDevicesPerAdapter;
        native::InstanceDescriptor instanceDesc = {
            .requiredFeatures = SpanFromRef(kMultipleDevicesPerAdapter),
        };
        mInstance = native::APICreateInstance(&instanceDesc);
    }

    // Creates and initializes a physical device that supports everything core requires, except
    // possibly for maxTextureDimension2D.
    Ref<native::PhysicalDeviceBase> CreatePhysicalDevice(uint32_t maxTextureDimension2D) {
        Ref<native::PhysicalDeviceBase> physicalDevice = AcquireRef(
            new PhysicalDeviceWithLimitsBasedCoreSupport(mInstance.Get(), maxTextureDimension2D));
        EXPECT_TRUE(physicalDevice->Initialize().IsSuccess());
        return physicalDevice;
    }

    // Creates the adapter that the instance would return for |physicalDevice| when it is asked
    // for a compatibility adapter.
    Ref<native::AdapterBase> CreateCompatAdapter(Ref<native::PhysicalDeviceBase> physicalDevice) {
        return AcquireRef(new native::AdapterBase(
            mInstance.Get(), std::move(physicalDevice), wgpu::FeatureLevel::Compatibility,
            native::TogglesState(native::ToggleStage::Adapter), wgpu::PowerPreference::Undefined));
    }

    static native::DeviceBase* CreateDevice(native::AdapterBase* adapterBase,
                                            bool requireCoreFeaturesAndLimits) {
        static constexpr auto kCoreFeaturesAndLimits = wgpu::FeatureName::CoreFeaturesAndLimits;
        wgpu::DeviceDescriptor deviceDescriptor;
        if (requireCoreFeaturesAndLimits) {
            deviceDescriptor.requiredFeatures = &kCoreFeaturesAndLimits;
            deviceDescriptor.requiredFeatureCount = 1;
        }
        return native::FromAPI(native::Adapter(adapterBase).CreateDevice(&deviceDescriptor));
    }

    Ref<native::InstanceBase> mInstance;
};

// Test that the compatibility adapter of a physical device that supports the core feature level
// advertises CoreFeaturesAndLimits, so that devices can opt into core.
TEST_F(CoreFeaturesAndLimitsTests, PhysicalDeviceMeetingCoreLimits) {
    Ref<native::PhysicalDeviceBase> physicalDevice = CreatePhysicalDevice(8192);
    EXPECT_TRUE(physicalDevice->SupportsFeatureLevel(wgpu::FeatureLevel::Core));
    ASSERT_TRUE(physicalDevice->SupportsFeatureLevel(wgpu::FeatureLevel::Compatibility));

    Ref<native::AdapterBase> adapter = CreateCompatAdapter(physicalDevice);
    EXPECT_TRUE(adapter->APIHasFeature(wgpu::FeatureName::CoreFeaturesAndLimits));

    // Devices are in compatibility mode by default.
    {
        native::DeviceBase* device = CreateDevice(adapter.Get(), false);
        ASSERT_NE(nullptr, device);
        EXPECT_FALSE(device->HasFeature(native::Feature::CoreFeaturesAndLimits));
        EXPECT_EQ(4096u, device->GetLimits().v1.maxTextureDimension2D);
        device->APIRelease();
    }

    // Devices can opt into core.
    {
        native::DeviceBase* device = CreateDevice(adapter.Get(), true);
        ASSERT_NE(nullptr, device);
        EXPECT_TRUE(device->HasFeature(native::Feature::CoreFeaturesAndLimits));
        EXPECT_EQ(8192u, device->GetLimits().v1.maxTextureDimension2D);
        device->APIRelease();
    }
}

// Test that the compatibility adapter of a physical device that finds out while gathering its
// limits that it doesn't support the core feature level doesn't advertise CoreFeaturesAndLimits.
// This is the case of Vulkan devices that have all the features required by core but, for example,
// a maxImageDimension2D of 4096.
TEST_F(CoreFeaturesAndLimitsTests, PhysicalDeviceBelowCoreLimits) {
    Ref<native::PhysicalDeviceBase> physicalDevice = CreatePhysicalDevice(4096);
    EXPECT_FALSE(physicalDevice->SupportsFeatureLevel(wgpu::FeatureLevel::Core));
    ASSERT_TRUE(physicalDevice->SupportsFeatureLevel(wgpu::FeatureLevel::Compatibility));

    Ref<native::AdapterBase> adapter = CreateCompatAdapter(physicalDevice);
    EXPECT_FALSE(adapter->APIHasFeature(wgpu::FeatureName::CoreFeaturesAndLimits));

    // Creating a compatibility mode device still works.
    {
        native::DeviceBase* device = CreateDevice(adapter.Get(), false);
        ASSERT_NE(nullptr, device);
        EXPECT_FALSE(device->HasFeature(native::Feature::CoreFeaturesAndLimits));
        EXPECT_EQ(4096u, device->GetLimits().v1.maxTextureDimension2D);
        device->APIRelease();
    }

    // Devices cannot opt into core: they would get limits that the physical device doesn't
    // support.
    {
        native::DeviceBase* device = CreateDevice(adapter.Get(), true);
        EXPECT_EQ(nullptr, device);
        if (device != nullptr) {
            device->APIRelease();
        }
    }
}

}  // anonymous namespace
}  // namespace dawn
