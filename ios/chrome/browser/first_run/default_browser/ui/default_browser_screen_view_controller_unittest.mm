// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/first_run/default_browser/ui/default_browser_screen_view_controller.h"

#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/first_run/public/features.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/common/string_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Unit tests for `DefaultBrowserScreenViewController`.
class DefaultBrowserScreenViewControllerTest : public PlatformTest {
 protected:
  // Returns whether the screen shows the instruction step for `message_id`.
  bool ShowsStep(int message_id) {
    // Instruction labels show the string without its bold tags.
    NSString* step = PutBoldPartInString(l10n_util::GetNSString(message_id),
                                         UIFontTextStyleBody)
                         .string;
    return chrome_test_util::FindLabelWithText(view_controller_.view, step) !=
           nil;
  }

  DefaultBrowserScreenViewController* view_controller_ =
      [[DefaultBrowserScreenViewController alloc] init];
};

// Tests that the steps match the iOS Default Apps settings when they are the
// destination of the screen.
TEST_F(DefaultBrowserScreenViewControllerTest, ShowsDefaultAppsSteps) {
  if (!IsDefaultAppsDestinationAvailable()) {
    GTEST_SKIP() << "The Default Apps destination is not available.";
  }
  base::test::ScopedFeatureList feature_list(
      first_run::kDefaultAppsDestinationInFRE);

  EXPECT_TRUE(ShowsStep(
      IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_DEFAULT_APPS_FIRST_STEP));
  EXPECT_TRUE(ShowsStep(
      IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_DEFAULT_APPS_SECOND_STEP));
  EXPECT_FALSE(ShowsStep(IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_FIRST_STEP));
  EXPECT_FALSE(ShowsStep(IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SECOND_STEP));
}

// Tests that the steps match Chrome's page in the iOS settings when the Default
// Apps destination is disabled.
TEST_F(DefaultBrowserScreenViewControllerTest, ShowsChromeSettingsSteps) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(first_run::kDefaultAppsDestinationInFRE);

  EXPECT_TRUE(ShowsStep(IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_FIRST_STEP));
  EXPECT_TRUE(ShowsStep(IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_SECOND_STEP));
  EXPECT_FALSE(ShowsStep(
      IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_DEFAULT_APPS_FIRST_STEP));
  EXPECT_FALSE(ShowsStep(
      IDS_IOS_FIRST_RUN_DEFAULT_BROWSER_SCREEN_DEFAULT_APPS_SECOND_STEP));
}

}  // namespace
