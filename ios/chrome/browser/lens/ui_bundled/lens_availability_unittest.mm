// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/lens/ui_bundled/lens_availability.h"

#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/lens/ui_bundled/lens_entrypoint.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/providers/lens/test_lens.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/device_form_factor.h"

namespace {

class LensAvailabilityTabletTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    if (ui::GetDeviceFormFactor() != ui::DEVICE_FORM_FACTOR_TABLET) {
      GTEST_SKIP() << "Requires tablet form factor.";
    }
  }

  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
};

// Tests that Lens is unavailable on tablet when `kEnableLensOnIPad` is
// disabled.
TEST_F(LensAvailabilityTabletTest, UnavailableWhenFlagDisabled) {
  ios::provider::test::ScopedLensSupported lens_supported(true);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kEnableLensOnIPad);
  base::HistogramTester histogram_tester;

  bool available = lens_availability::CheckAndLogAvailabilityForLensEntryPoint(
      LensEntrypoint::NewTabPage, /*is_google_default_search_engine=*/true);

  EXPECT_FALSE(available);
  EXPECT_FALSE(lens_availability::IsLensAvailable(
      /*is_google_default_search_engine=*/true));
  histogram_tester.ExpectUniqueSample(
      kIOSLensNewTabPageSupportStatusHistogramName,
      LensSupportStatus::DeviceFormFactorTablet, 1);
}

// Tests that Lens is available across NTP, address bar, and image context menu
// entrypoints on tablet when `kEnableLensOnIPad` is enabled.
TEST_F(LensAvailabilityTabletTest, AvailableForEntrypointsWhenFlagEnabled) {
  ios::provider::test::ScopedLensSupported lens_supported(true);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kEnableLensOnIPad);
  base::HistogramTester histogram_tester;

  struct EntrypointCase {
    LensEntrypoint entrypoint;
    const char* histogram_name;
  };
  constexpr EntrypointCase kCases[] = {
      {LensEntrypoint::NewTabPage,
       kIOSLensNewTabPageSupportStatusHistogramName},
      {LensEntrypoint::Composebox, "Mobile.ComposeBox.LensSupportStatus"},
      {LensEntrypoint::Keyboard, kIOSLensKeyboardSupportStatusHistogramName},
      {LensEntrypoint::ContextMenu,
       kIOSLensContextMenuSupportStatusHistogramName},
  };

  EXPECT_TRUE(lens_availability::IsLensAvailable(
      /*is_google_default_search_engine=*/true));
  for (const EntrypointCase& test_case : kCases) {
    SCOPED_TRACE(test_case.histogram_name);
    EXPECT_TRUE(lens_availability::CheckAndLogAvailabilityForLensEntryPoint(
        test_case.entrypoint, /*is_google_default_search_engine=*/true));
    histogram_tester.ExpectUniqueSample(
        test_case.histogram_name, LensSupportStatus::LensSearchSupported, 1);
  }
}

// Tests that Lens is unavailable on tablet for a non-Google default search
// engine even when `kEnableLensOnIPad` is enabled.
TEST_F(LensAvailabilityTabletTest, UnavailableWithNonGoogleSearchEngine) {
  ios::provider::test::ScopedLensSupported lens_supported(true);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kEnableLensOnIPad);
  base::HistogramTester histogram_tester;

  bool available = lens_availability::CheckAndLogAvailabilityForLensEntryPoint(
      LensEntrypoint::NewTabPage, /*is_google_default_search_engine=*/false);

  EXPECT_FALSE(available);
  histogram_tester.ExpectUniqueSample(
      kIOSLensNewTabPageSupportStatusHistogramName,
      LensSupportStatus::NonGoogleSearchEngine, 1);
}

// Tests that Lens is unavailable on tablet when disabled by enterprise policy.
TEST_F(LensAvailabilityTabletTest, UnavailableWhenDisabledByEnterprisePolicy) {
  ios::provider::test::ScopedLensSupported lens_supported(true);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kEnableLensOnIPad);
  GetApplicationContext()->GetLocalState()->SetBoolean(
      prefs::kLensCameraAssistedSearchPolicyAllowed, false);
  base::HistogramTester histogram_tester;

  bool available = lens_availability::CheckAndLogAvailabilityForLensEntryPoint(
      LensEntrypoint::NewTabPage, /*is_google_default_search_engine=*/true);

  EXPECT_FALSE(available);
  histogram_tester.ExpectUniqueSample(
      kIOSLensNewTabPageSupportStatusHistogramName,
      LensSupportStatus::DisabledByEnterprisePolicy, 1);
}

// Tests that Lens is unavailable on tablet when `kDisableLensCamera` is
// enabled.
TEST_F(LensAvailabilityTabletTest, UnavailableWhenCameraDisabledByFlag) {
  ios::provider::test::ScopedLensSupported lens_supported(true);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({kEnableLensOnIPad, kDisableLensCamera}, {});
  base::HistogramTester histogram_tester;

  bool available = lens_availability::CheckAndLogAvailabilityForLensEntryPoint(
      LensEntrypoint::NewTabPage, /*is_google_default_search_engine=*/true);

  EXPECT_FALSE(available);
  histogram_tester.ExpectUniqueSample(
      kIOSLensNewTabPageSupportStatusHistogramName,
      LensSupportStatus::DisabledByFlag, 1);
}

// Tests that Lens is unavailable on tablet when the Lens provider is
// unsupported.
TEST_F(LensAvailabilityTabletTest, UnavailableWhenProviderUnsupported) {
  ios::provider::test::ScopedLensSupported lens_supported(false);
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kEnableLensOnIPad);
  base::HistogramTester histogram_tester;

  bool available = lens_availability::CheckAndLogAvailabilityForLensEntryPoint(
      LensEntrypoint::NewTabPage, /*is_google_default_search_engine=*/true);

  EXPECT_FALSE(available);
  histogram_tester.ExpectUniqueSample(
      kIOSLensNewTabPageSupportStatusHistogramName,
      LensSupportStatus::ProviderUnsupported, 1);
}

}  // namespace
