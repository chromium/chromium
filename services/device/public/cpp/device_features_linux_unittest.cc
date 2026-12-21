// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/device/public/cpp/device_features.h"

#include "base/nix/xdg_util.h"
#include "base/test/scoped_feature_list.h"
#include "services/device/public/mojom/geolocation_internals.mojom-shared.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace features {
namespace {

using ::base::nix::AppSandbox;
using ::base::nix::ScopedAppSandboxOverrideForTesting;
using ::device::mojom::LocationProviderManagerMode;

// Host installs keep using the network provider, which scans Wi-Fi through
// NetworkManager.
TEST(DeviceFeaturesLinuxTest, LocationProviderManagerModeUnsandboxed) {
  base::test::ScopedFeatureList scoped_feature_list(kLocationProviderManager);
  ScopedAppSandboxOverrideForTesting sandbox_override(AppSandbox::kNone);

  EXPECT_EQ(GetLocationProviderManagerMode(),
            LocationProviderManagerMode::kNetworkOnly);
}

// Sandboxed installs have no NetworkManager access, so they prefer the location
// portal and fall back to the network provider on errors.
TEST(DeviceFeaturesLinuxTest, LocationProviderManagerModeFlatpak) {
  base::test::ScopedFeatureList scoped_feature_list(kLocationProviderManager);
  ScopedAppSandboxOverrideForTesting sandbox_override(AppSandbox::kFlatpak);

  EXPECT_EQ(GetLocationProviderManagerMode(),
            LocationProviderManagerMode::kHybridPlatform2);
}

TEST(DeviceFeaturesLinuxTest, LocationProviderManagerModeSnap) {
  base::test::ScopedFeatureList scoped_feature_list(kLocationProviderManager);
  ScopedAppSandboxOverrideForTesting sandbox_override(AppSandbox::kSnap);

  EXPECT_EQ(GetLocationProviderManagerMode(),
            LocationProviderManagerMode::kHybridPlatform2);
}

// An explicitly configured mode wins over the sandbox-dependent default.
TEST(DeviceFeaturesLinuxTest, LocationProviderManagerModeExplicitParam) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kLocationProviderManager,
      {{kLocationProviderManagerParam.name, "PlatformOnly"}});

  {
    ScopedAppSandboxOverrideForTesting sandbox_override(AppSandbox::kNone);
    EXPECT_EQ(GetLocationProviderManagerMode(),
              LocationProviderManagerMode::kPlatformOnly);
  }
  {
    ScopedAppSandboxOverrideForTesting sandbox_override(AppSandbox::kFlatpak);
    EXPECT_EQ(GetLocationProviderManagerMode(),
              LocationProviderManagerMode::kPlatformOnly);
  }
}

TEST(DeviceFeaturesLinuxTest, LocationProviderManagerModeExplicitNetworkOnly) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kLocationProviderManager,
      {{kLocationProviderManagerParam.name, "NetworkOnly"}});
  ScopedAppSandboxOverrideForTesting sandbox_override(AppSandbox::kSnap);

  EXPECT_EQ(GetLocationProviderManagerMode(),
            LocationProviderManagerMode::kNetworkOnly);
}

// The portal is not used while the feature is disabled, which is the default.
TEST(DeviceFeaturesLinuxTest, LocationProviderManagerModeFeatureDisabled) {
  ScopedAppSandboxOverrideForTesting sandbox_override(AppSandbox::kFlatpak);

  EXPECT_EQ(GetLocationProviderManagerMode(),
            LocationProviderManagerMode::kNetworkOnly);
}

}  // namespace
}  // namespace features
