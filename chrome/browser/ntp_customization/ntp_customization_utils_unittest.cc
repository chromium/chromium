// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ntp_customization/ntp_customization_utils.h"

#include "base/values.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "components/ntp_tiles/enterprise/enterprise_shortcuts_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"

namespace ntp_customization {

namespace {

constexpr int kMaxDimension = 2556;

SkBitmap CreateTestBitmap(int width, int height) {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(width, height);
  bitmap.eraseColor(SK_ColorBLUE);
  return bitmap;
}

TEST(NtpCustomizationUtilsTest, DownsampleImageIfNeeded_SmallImage) {
  SkBitmap small_bitmap = CreateTestBitmap(500, 500);
  SkBitmap result = DownsampleImageIfNeeded(small_bitmap, kMaxDimension);

  EXPECT_EQ(result.width(), 500);
  EXPECT_EQ(result.height(), 500);
}

TEST(NtpCustomizationUtilsTest,
     DownsampleImageIfNeeded_SlightlyExceedsMaxDimension) {
  // 3000x2000 exceeds 2556, but its halved dimension (1500) is < 2556.
  // Downsampling is not triggered, preserving full resolution sharpness.
  SkBitmap bitmap = CreateTestBitmap(3000, 2000);
  SkBitmap result = DownsampleImageIfNeeded(bitmap, kMaxDimension);

  EXPECT_EQ(result.width(), 3000);
  EXPECT_EQ(result.height(), 2000);
}

TEST(NtpCustomizationUtilsTest, DownsampleImageIfNeeded_MassiveImage) {
  // 6000x4000 has halved width 3000 >= 2556, so sample_size becomes 2.
  SkBitmap large_bitmap = CreateTestBitmap(6000, 4000);
  SkBitmap result = DownsampleImageIfNeeded(large_bitmap, kMaxDimension);

  EXPECT_EQ(result.width(), 3000);
  EXPECT_EQ(result.height(), 2000);
}

TEST(NtpCustomizationUtilsTest, DownsampleImageIfNeeded_PanoramicImage) {
  // 8000x1000 has halved width 4000 >= 2556, so sample_size becomes 2.
  SkBitmap panoramic_bitmap = CreateTestBitmap(8000, 1000);
  SkBitmap result = DownsampleImageIfNeeded(panoramic_bitmap, kMaxDimension);

  EXPECT_EQ(result.width(), 4000);
  EXPECT_EQ(result.height(), 500);
}

class EnterpriseShortcutsVisibilityTest : public testing::Test {
 protected:
  EnterpriseShortcutsVisibilityTest() {
    prefs_.registry()->RegisterListPref(
        ntp_tiles::prefs::kEnterpriseShortcutsPolicyList);
    prefs_.registry()->RegisterBooleanPref(
        ntp_prefs::kNtpEnterpriseShortcutsVisible, false);
  }

  void SetValidPolicy() {
    prefs_.SetList(
        ntp_tiles::prefs::kEnterpriseShortcutsPolicyList,
        base::ListValue().Append(base::DictValue()
                                     .Set("url", "https://corp.example.com/")
                                     .Set("title", "Corp")));
  }

  TestingPrefServiceSimple prefs_;
};

TEST_F(EnterpriseShortcutsVisibilityTest, PolicyUnset) {
  EXPECT_FALSE(IsEnterpriseShortcutsVisible(prefs_));

  // Without a policy, the user's pref has no effect.
  prefs_.SetBoolean(ntp_prefs::kNtpEnterpriseShortcutsVisible, true);
  EXPECT_FALSE(IsEnterpriseShortcutsVisible(prefs_));
}

TEST_F(EnterpriseShortcutsVisibilityTest, PolicySetAndPrefUnset) {
  SetValidPolicy();
  ASSERT_FALSE(prefs_.HasPrefPath(ntp_prefs::kNtpEnterpriseShortcutsVisible));

  // An unset pref counts as on, and reading it doesn't save anything.
  EXPECT_TRUE(IsEnterpriseShortcutsVisible(prefs_));
  EXPECT_FALSE(prefs_.HasPrefPath(ntp_prefs::kNtpEnterpriseShortcutsVisible));
}

TEST_F(EnterpriseShortcutsVisibilityTest, PolicySetAndUserTurnedOn) {
  SetValidPolicy();
  prefs_.SetBoolean(ntp_prefs::kNtpEnterpriseShortcutsVisible, true);

  EXPECT_TRUE(IsEnterpriseShortcutsVisible(prefs_));
}

TEST_F(EnterpriseShortcutsVisibilityTest, PolicySetAndUserTurnedOff) {
  SetValidPolicy();
  prefs_.SetBoolean(ntp_prefs::kNtpEnterpriseShortcutsVisible, false);

  EXPECT_FALSE(IsEnterpriseShortcutsVisible(prefs_));
}

TEST_F(EnterpriseShortcutsVisibilityTest,
       UserTurnedOffStaysOffAfterPolicyUpdate) {
  SetValidPolicy();
  prefs_.SetBoolean(ntp_prefs::kNtpEnterpriseShortcutsVisible, false);

  // The admin changes the shortcut list; the user's choice is kept.
  prefs_.SetList(
      ntp_tiles::prefs::kEnterpriseShortcutsPolicyList,
      base::ListValue().Append(base::DictValue()
                                   .Set("url", "https://hr.example.com/")
                                   .Set("title", "HR")));

  EXPECT_FALSE(IsEnterpriseShortcutsVisible(prefs_));
}

}  // namespace

}  // namespace ntp_customization
