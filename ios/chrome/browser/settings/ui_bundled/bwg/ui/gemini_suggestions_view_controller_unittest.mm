// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/bwg/ui/gemini_suggestions_view_controller.h"

#import "base/test/metrics/user_action_tester.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_settings_mutator.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_link_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_utils.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

namespace {

using GeminiSuggestionsViewControllerTest = PlatformTest;

// Tests that tapping the footer "Learn more" link records the user action and
// asks the mutator to open the URL in a new tab.
TEST_F(GeminiSuggestionsViewControllerTest, DidTapLearnMoreLinkRecordsAction) {
  base::UserActionTester user_action_tester;
  id<GeminiSettingsMutator> mutator =
      OCMStrictProtocolMock(@protocol(GeminiSettingsMutator));

  GeminiSuggestionsViewController* view_controller =
      [[GeminiSuggestionsViewController alloc]
          initWithStyle:ChromeTableViewStyle()];
  view_controller.mutator = mutator;

  GURL learn_more_url("https://support.google.com/chrome");
  CrURL* cr_url = [[CrURL alloc] initWithGURL:learn_more_url];
  OCMExpect([mutator openNewTabWithURL:cr_url.gurl]);

  id<TableViewLinkHeaderFooterItemDelegate> link_delegate =
      static_cast<id<TableViewLinkHeaderFooterItemDelegate>>(view_controller);
  [link_delegate view:nil didTapLinkURL:cr_url];

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "MobileGeminiSuggestionsSettingsLearnMoreTapped"));
  EXPECT_OCMOCK_VERIFY((id)mutator);
}

// Tests that activating the "Turning off" row triggers `openSyncSettings` once
// via `performPrimaryActionForRowAtIndexPath:` and is not duplicated by
// `didSelectRowAtIndexPath:`.
TEST_F(GeminiSuggestionsViewControllerTest,
       ActivatingTurningOffRowOpensSyncSettingsOnce) {
  id<GeminiSettingsMutator> mutator =
      OCMStrictProtocolMock(@protocol(GeminiSettingsMutator));

  GeminiSuggestionsViewController* view_controller =
      [[GeminiSuggestionsViewController alloc]
          initWithStyle:ChromeTableViewStyle()];
  view_controller.mutator = mutator;
  [view_controller loadViewIfNeeded];

  NSIndexPath* turning_off_index_path = [NSIndexPath indexPathForRow:1
                                                           inSection:2];
  OCMExpect([mutator openSyncSettings]);
  [view_controller tableView:view_controller.tableView
      performPrimaryActionForRowAtIndexPath:turning_off_index_path];
  [view_controller tableView:view_controller.tableView
      didSelectRowAtIndexPath:turning_off_index_path];

  EXPECT_OCMOCK_VERIFY((id)mutator);
}

}  // namespace
