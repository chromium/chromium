// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/bwg/ui/gemini_auto_browse_view_controller.h"

#import "base/apple/foundation_util.h"
#import "base/test/metrics/user_action_tester.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/settings/ui_bundled/bwg/coordinator/gemini_settings_mutator.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_link_header_footer_item.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_switch_item.h"
#import "ios/chrome/browser/shared/ui/table_view/legacy_chrome_table_view_controller_test.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_model.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_utils.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

namespace {

class GeminiAutoBrowseViewControllerTest
    : public LegacyChromeTableViewControllerTest {
 protected:
  LegacyChromeTableViewController* InstantiateController() override {
    GeminiAutoBrowseViewController* view_controller =
        [[GeminiAutoBrowseViewController alloc]
            initWithStyle:ChromeTableViewStyle()];
    view_controller.mutator = mutator_;
    return view_controller;
  }

  void SetUp() override {
    LegacyChromeTableViewControllerTest::SetUp();
    mutator_ = OCMStrictProtocolMock(@protocol(GeminiSettingsMutator));
  }

  GeminiAutoBrowseViewController* AutoBrowseController() {
    return base::apple::ObjCCastStrict<GeminiAutoBrowseViewController>(
        controller());
  }

  id mutator_ = nil;
};

// Tests that the Auto Browse subpage loads all three sections with the expected
// item counts.
TEST_F(GeminiAutoBrowseViewControllerTest, LoadsExpectedSections) {
  CreateController();
  CheckController();

  EXPECT_EQ(3, NumberOfSections());
  EXPECT_EQ(1, NumberOfItemsInSection(0));
  EXPECT_EQ(2, NumberOfItemsInSection(1));
  EXPECT_EQ(2, NumberOfItemsInSection(2));
}

// Tests that toggling the Auto Browse switch forwards the new value to the
// mutator, records the toggle user action, and that `setAutoBrowseEnabled:`
// reconfigures the switch item.
TEST_F(GeminiAutoBrowseViewControllerTest, AutoBrowseSwitchToggle) {
  base::UserActionTester user_action_tester;
  CreateController();
  [AutoBrowseController() setAutoBrowseEnabled:YES];
  CheckController();

  NSIndexPath* switchIndexPath = [NSIndexPath indexPathForRow:0 inSection:0];
  TableViewSwitchItem* switchItem = base::apple::ObjCCast<TableViewSwitchItem>(
      [controller().tableViewModel itemAtIndexPath:switchIndexPath]);
  ASSERT_TRUE(switchItem);
  EXPECT_TRUE(switchItem.isOn);

  UITableViewCell* cell = [controller() tableView:controller().tableView
                            cellForRowAtIndexPath:switchIndexPath];
  UISwitch* switchView = chrome_test_util::FindViewByClass<UISwitch>(cell);
  ASSERT_TRUE(switchView);
  EXPECT_TRUE(switchView.isOn);

  OCMExpect([mutator_ setAutoBrowsePref:NO]);
  switchView.on = NO;
  [switchView sendActionsForControlEvents:UIControlEventValueChanged];
  EXPECT_OCMOCK_VERIFY(mutator_);
  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "MobileGeminiAutoBrowseSettingsToggledOff"));

  [AutoBrowseController() setAutoBrowseEnabled:NO];
  EXPECT_FALSE(switchItem.isOn);
}

// Tests that tapping the footer "Learn more" link records the user action and
// asks the mutator to open the URL in a new tab.
TEST_F(GeminiAutoBrowseViewControllerTest, DidTapLearnMoreLinkOpensNewTab) {
  base::UserActionTester user_action_tester;
  CreateController();
  CheckController();

  GURL learnMoreURL(kGeminiAutoBrowseHelpCenterURL);
  CrURL* crURL = [[CrURL alloc] initWithGURL:learnMoreURL];
  OCMExpect([mutator_ openNewTabWithURL:crURL.gurl]);

  id<TableViewLinkHeaderFooterItemDelegate> linkDelegate =
      static_cast<id<TableViewLinkHeaderFooterItemDelegate>>(
          AutoBrowseController());
  [linkDelegate view:nil didTapLinkURL:crURL];

  EXPECT_EQ(1, user_action_tester.GetActionCount(
                   "MobileGeminiAutoBrowseSettingsLearnMoreTapped"));
  EXPECT_OCMOCK_VERIFY(mutator_);
}

// Tests that the safety consideration cell configures both inline links
// ("safely" and "unexpected results") with their expected URLs.
TEST_F(GeminiAutoBrowseViewControllerTest,
       SafetyCellConfiguresBothInlineLinks) {
  CreateController();
  CheckController();

  NSIndexPath* safetyIndexPath = [NSIndexPath indexPathForRow:1 inSection:2];
  UITableViewCell* cell = [controller() tableView:controller().tableView
                            cellForRowAtIndexPath:safetyIndexPath];
  UITextView* textView = chrome_test_util::FindViewByClass<UITextView>(cell);
  ASSERT_TRUE(textView);

  NSMutableArray<NSURL*>* foundURLs = [NSMutableArray array];
  [textView.attributedText
      enumerateAttribute:NSLinkAttributeName
                 inRange:NSMakeRange(0, textView.attributedText.length)
                 options:0
              usingBlock:^(id value, NSRange range, BOOL* stop) {
                if ([value isKindOfClass:[NSURL class]]) {
                  [foundURLs addObject:value];
                }
              }];

  ASSERT_EQ(2u, foundURLs.count);
  EXPECT_NSEQ([NSURL URLWithString:@(kGoogleGenerativeAIUsePolicyURL)],
              foundURLs[0]);
  EXPECT_NSEQ([NSURL URLWithString:@(kGeminiUnexpectedResultsHelpCenterURL)],
              foundURLs[1]);
}

}  // namespace
