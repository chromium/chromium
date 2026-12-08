// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/default_browser/default_browser_settings_table_view_controller.h"

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/task_environment.h"
#import "ios/chrome/browser/settings/ui_bundled/settings_table_view_controller.h"
#import "ios/chrome/browser/shared/public/commands/picture_in_picture_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller_test.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

// Tests the items shown in DefaultBrowserSettingTableViewController.
class DefaultBrowserSettingsTableViewControllerTest
    : public LegacyChromeTableViewControllerTest {
 protected:
  DefaultBrowserSettingsTableViewControllerTest() {}

  void SetUp() override { LegacyChromeTableViewControllerTest::SetUp(); }

  void TearDown() override {
    if (!dismissed_in_test_) {
      [base::apple::ObjCCastStrict<DefaultBrowserSettingsTableViewController>(
          controller()) settingsWillBeDismissed];
    }
    LegacyChromeTableViewControllerTest::TearDown();
  }
  LegacyChromeTableViewController* InstantiateController() override {
    return [[DefaultBrowserSettingsTableViewController alloc] init];
  }

  base::test::TaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  bool dismissed_in_test_ = false;
};

TEST_F(DefaultBrowserSettingsTableViewControllerTest,
       TestDefaultBrowserInstructionsView) {
  CreateController();

  CheckTitleWithId(IDS_IOS_SETTINGS_SET_DEFAULT_BROWSER);

  EXPECT_EQ(0, NumberOfSections());
}

// Tests that tapping the primary CTA closes presented views on all iOS
// versions and records `kOpenIOSSettings` without also recording `kDismiss`.
TEST_F(DefaultBrowserSettingsTableViewControllerTest,
       TestPrimaryActionClosesPresentedViews) {
  base::HistogramTester histogram_tester;
  CreateController();
  DefaultBrowserSettingsTableViewController* view_controller =
      base::apple::ObjCCastStrict<DefaultBrowserSettingsTableViewController>(
          controller());
  view_controller.source = DefaultBrowserSettingsPageSource::kBannerPromo;

  id mock_scene_handler = OCMStrictProtocolMock(@protocol(SceneCommands));
  id mock_pip_handler = OCMProtocolMock(@protocol(PictureInPictureCommands));
  id mock_application = OCMPartialMock([UIApplication sharedApplication]);
  base::ScopedClosureRunner stop_mocking(
      base::BindOnce([](id mock) { [mock stopMocking]; }, mock_application));
  OCMStub([mock_application openURL:[OCMArg any]
                            options:[OCMArg any]
                  completionHandler:[OCMArg any]]);
  view_controller.sceneHandler = mock_scene_handler;
  view_controller.PIPHandler = mock_pip_handler;

  OCMExpect([mock_scene_handler closePresentedViews]).andDo(^(NSInvocation*) {
    [view_controller settingsWillBeDismissed];
    dismissed_in_test_ = true;
  });

  [view_controller didTapPrimaryActionButton];

  EXPECT_OCMOCK_VERIFY(mock_scene_handler);
  EXPECT_TRUE(dismissed_in_test_);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserSettingsPageUsage",
      DefaultBrowserSettingsPageUsage::kOpenIOSSettings, 1);
  histogram_tester.ExpectBucketCount("IOS.DefaultBrowserSettingsPageUsage",
                                     DefaultBrowserSettingsPageUsage::kDismiss,
                                     0);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserSettingsPageUsage.BannerPromo",
      DefaultBrowserSettingsPageUsage::kOpenIOSSettings, 1);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserSettingsPageUsage.BannerPromo",
      DefaultBrowserSettingsPageUsage::kDismiss, 0);
}

// Tests that tapping the primary CTA after `settingsWillBeDismissed` is
// ignored and does not re-invoke `closePresentedViews` or log open-settings
// metrics.
TEST_F(DefaultBrowserSettingsTableViewControllerTest,
       TestPrimaryActionIgnoredAfterDismissal) {
  base::HistogramTester histogram_tester;
  CreateController();
  DefaultBrowserSettingsTableViewController* view_controller =
      base::apple::ObjCCastStrict<DefaultBrowserSettingsTableViewController>(
          controller());
  view_controller.source = DefaultBrowserSettingsPageSource::kBannerPromo;

  id mock_scene_handler = OCMStrictProtocolMock(@protocol(SceneCommands));
  id mock_pip_handler =
      OCMStrictProtocolMock(@protocol(PictureInPictureCommands));
  id mock_application = OCMPartialMock([UIApplication sharedApplication]);
  base::ScopedClosureRunner stop_mocking(
      base::BindOnce([](id mock) { [mock stopMocking]; }, mock_application));
  OCMReject([mock_application openURL:[OCMArg any]
                              options:[OCMArg any]
                    completionHandler:[OCMArg any]]);
  view_controller.sceneHandler = mock_scene_handler;
  view_controller.PIPHandler = mock_pip_handler;

  [view_controller settingsWillBeDismissed];
  dismissed_in_test_ = true;

  [view_controller didTapPrimaryActionButton];

  EXPECT_OCMOCK_VERIFY(mock_scene_handler);
  EXPECT_OCMOCK_VERIFY(mock_pip_handler);
  EXPECT_OCMOCK_VERIFY(mock_application);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserSettingsPageUsage",
      DefaultBrowserSettingsPageUsage::kOpenIOSSettings, 0);
  histogram_tester.ExpectBucketCount(
      "IOS.DefaultBrowserSettingsPageUsage.BannerPromo",
      DefaultBrowserSettingsPageUsage::kOpenIOSSettings, 0);
  histogram_tester.ExpectTotalCount("Settings.DefaultBrowserFromSource", 0);
}
}  // namespace
