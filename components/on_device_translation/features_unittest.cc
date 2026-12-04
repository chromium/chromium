// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/on_device_translation/features.h"

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features_generated.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace on_device_translation {
namespace {

TEST(IsValidTranslateKitVersionTest, InvalidEmptyVersion) {
  EXPECT_FALSE(IsValidTranslateKitVersion(""));
}

TEST(IsValidTranslateKitVersionTest, InvalidZeroVersion) {
  EXPECT_FALSE(IsValidTranslateKitVersion("0.0.0.0"));
}

TEST(IsValidTranslateKitVersionTest, InvalidWildcardVersion) {
  EXPECT_FALSE(IsValidTranslateKitVersion("*"));
  EXPECT_FALSE(IsValidTranslateKitVersion("2025.*"));
  EXPECT_FALSE(IsValidTranslateKitVersion("2025.1.*"));
  EXPECT_FALSE(IsValidTranslateKitVersion("2025.1.10.*"));
}

TEST(IsValidTranslateKitVersionTest, InvalidTruncatedVersion) {
  EXPECT_FALSE(IsValidTranslateKitVersion("0.0.0"));

  EXPECT_FALSE(IsValidTranslateKitVersion("2024.1.1"));

  EXPECT_FALSE(IsValidTranslateKitVersion("2"));
  EXPECT_FALSE(IsValidTranslateKitVersion("2024"));
  EXPECT_FALSE(IsValidTranslateKitVersion("2025"));

  EXPECT_FALSE(IsValidTranslateKitVersion("2025.1"));
  EXPECT_FALSE(IsValidTranslateKitVersion("2025.1.1"));
  EXPECT_FALSE(IsValidTranslateKitVersion("2025.1.10"));

  EXPECT_FALSE(IsValidTranslateKitVersion("2026"));
}

TEST(IsValidTranslateKitVersionTest, InvalidLowerThanMinimumVersion) {
  EXPECT_FALSE(IsValidTranslateKitVersion("2024.1.1.1"));
  EXPECT_FALSE(IsValidTranslateKitVersion("2024.9.9.9"));
  EXPECT_FALSE(IsValidTranslateKitVersion("2024.10.10.10"));
  EXPECT_FALSE(IsValidTranslateKitVersion("2024.11.11.11"));

  EXPECT_FALSE(IsValidTranslateKitVersion("2025.1.1.1"));
  EXPECT_FALSE(IsValidTranslateKitVersion("2025.1.9.9"));
  EXPECT_FALSE(IsValidTranslateKitVersion("2025.1.9.10"));
}

TEST(IsValidTranslateKitVersionTest, MinimumVersion) {
  EXPECT_TRUE(IsValidTranslateKitVersion("2025.1.10.0"));
}

TEST(IsValidTranslateKitVersionTest, GreaterThanMinimumVersion) {
  EXPECT_TRUE(IsValidTranslateKitVersion("3025.1.1.0"));
  EXPECT_TRUE(IsValidTranslateKitVersion("3025.1.1.1"));
  EXPECT_TRUE(IsValidTranslateKitVersion("3025.1.1.10"));

  EXPECT_TRUE(IsValidTranslateKitVersion("3025.1.10.0"));
  EXPECT_TRUE(IsValidTranslateKitVersion("3025.1.10.1"));
  EXPECT_TRUE(IsValidTranslateKitVersion("3025.1.10.10"));

  EXPECT_TRUE(IsValidTranslateKitVersion("3025.10.1.0"));
  EXPECT_TRUE(IsValidTranslateKitVersion("3025.10.1.1"));
  EXPECT_TRUE(IsValidTranslateKitVersion("3025.10.1.10"));

  EXPECT_TRUE(IsValidTranslateKitVersion("3025.10.10.0"));
  EXPECT_TRUE(IsValidTranslateKitVersion("3025.10.10.1"));
  EXPECT_TRUE(IsValidTranslateKitVersion("3025.10.10.10"));

  EXPECT_TRUE(IsValidTranslateKitVersion("3025.12.1.0"));
  EXPECT_TRUE(IsValidTranslateKitVersion("3025.12.1.1"));
  EXPECT_TRUE(IsValidTranslateKitVersion("3025.12.1.10"));
}

#if BUILDFLAG(IS_ANDROID)
TEST(OnDeviceTranslationFeaturesTest, AndroidMobileAndDesktopDefaults) {
  base::ScopedClosureRunner reset_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));

  base::android::device_info::set_is_desktop_for_testing(false);
  EXPECT_EQ(GetTranslationAPIMaxServiceCount(), 2u);
  EXPECT_EQ(GetTranslationAPIMaxInstalledLanguagePacks(), 0);

  base::android::device_info::set_is_desktop_for_testing(true);
  EXPECT_EQ(GetTranslationAPIMaxServiceCount(), 10u);
  EXPECT_EQ(GetTranslationAPIMaxInstalledLanguagePacks(), 0);
}

TEST(OnDeviceTranslationFeaturesTest, AndroidDesktopRespectsFinchOverrides) {
  base::ScopedClosureRunner reset_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kTranslationAPI,
      {{"TranslationAPIMaxServiceCount", "5"},
       {"TranslationAPIMaxInstalledLanguagePacks", "4"}});

  base::android::device_info::set_is_desktop_for_testing(false);
  EXPECT_EQ(GetTranslationAPIMaxServiceCount(), 5u);
  EXPECT_EQ(GetTranslationAPIMaxInstalledLanguagePacks(), 4);

  base::android::device_info::set_is_desktop_for_testing(true);
  EXPECT_EQ(GetTranslationAPIMaxServiceCount(), 5u);
  EXPECT_EQ(GetTranslationAPIMaxInstalledLanguagePacks(), 4);
}

TEST(OnDeviceTranslationFeaturesTest, NegativeMaxServiceCountFallsBack) {
  base::ScopedClosureRunner reset_desktop(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kTranslationAPI,
      {{"TranslationAPIMaxServiceCount", "-1"}});

  base::android::device_info::set_is_desktop_for_testing(false);
  EXPECT_EQ(GetTranslationAPIMaxServiceCount(), 2u);

  base::android::device_info::set_is_desktop_for_testing(true);
  EXPECT_EQ(GetTranslationAPIMaxServiceCount(), 10u);
}
#else
TEST(OnDeviceTranslationFeaturesTest, DesktopDefaultsAndFinchOverrides) {
  EXPECT_EQ(GetTranslationAPIMaxServiceCount(), 10u);
  EXPECT_EQ(GetTranslationAPIMaxInstalledLanguagePacks(), 0);

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        blink::features::kTranslationAPI,
        {{"TranslationAPIMaxServiceCount", "5"},
         {"TranslationAPIMaxInstalledLanguagePacks", "4"}});
    EXPECT_EQ(GetTranslationAPIMaxServiceCount(), 5u);
    EXPECT_EQ(GetTranslationAPIMaxInstalledLanguagePacks(), 4);
  }

  base::test::ScopedFeatureList negative_feature_list;
  negative_feature_list.InitAndEnableFeatureWithParameters(
      blink::features::kTranslationAPI,
      {{"TranslationAPIMaxServiceCount", "-1"}});
  EXPECT_EQ(GetTranslationAPIMaxServiceCount(), 10u);
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace
}  // namespace on_device_translation
