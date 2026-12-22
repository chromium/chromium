// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/ui/composebox_input_plate_view_controller.h"

#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "base/test/run_until.h"
#import "base/test/task_environment.h"
#import "ios/chrome/browser/composebox/public/composebox_entrypoint.h"
#import "ios/chrome/browser/composebox/public/composebox_input_item_source.h"
#import "ios/chrome/browser/composebox/public/composebox_input_plate_position.h"
#import "ios/chrome/browser/composebox/public/composebox_theme.h"
#import "ios/chrome/browser/composebox/shared/ui/composebox_ui_constants.h"
#import "ios/chrome/browser/composebox/ui/composebox_input_item.h"
#import "ios/chrome/browser/composebox/ui/composebox_ui_config.h"
#import "ios/chrome/browser/composebox/ui/composebox_ui_input_state.h"
#import "ios/chrome/browser/composebox/ui/composebox_ui_test_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

class ComposeboxInputPlateViewControllerTest : public PlatformTest {
 protected:
  ComposeboxInputPlateViewControllerTest() {
    ComposeboxTheme* theme = [[ComposeboxTheme alloc]
        initWithInputPlatePosition:ComposeboxInputPlatePosition::kBottom
                         incognito:NO
                             isNTP:NO];
    view_controller_ = [[ComposeboxInputPlateViewController alloc]
        initWithTheme:theme
           entrypoint:ComposeboxEntrypoint::kOther];
    // Like the mediator, set the state before the view loads, as the mode pills
    // get their titles from the UI config.
    ComposeboxUIInputState* state = [[ComposeboxUIInputState alloc] init];
    state.uiConfig = [ComposeboxUIConfig localFallbackUIConfig];
    [view_controller_ setUIInputState:state];
    [view_controller_ loadViewIfNeeded];
  }

  base::test::TaskEnvironment task_environment_;
  ComposeboxInputPlateViewController* view_controller_;
};

// Tests that the Plus button shows its label in the Large Content Viewer, as it
// only has an image.
TEST_F(ComposeboxInputPlateViewControllerTest, TestPlusButtonLargeContent) {
  UIView* plus_button = chrome_test_util::FindViewById(
      view_controller_.view, kComposeboxPlusButtonAccessibilityIdentifier);
  ASSERT_TRUE(plus_button);

  EXPECT_TRUE(plus_button.showsLargeContentViewer);
  EXPECT_TRUE(HasLargeContentViewerInteraction(plus_button));
  EXPECT_NSEQ(l10n_util::GetNSString(
                  IDS_IOS_COMPOSEBOX_ADD_ATTACHMENT_BUTTON_ACCESSIBILITY_LABEL),
              plus_button.largeContentTitle);
}

// Test that the AI Mode pill shows the Large Content Viewer.
TEST_F(ComposeboxInputPlateViewControllerTest, TestAIMButtonLargeContent) {
  UIButton* aim_button = chrome_test_util::FindViewById<UIButton>(
      view_controller_.view, kComposeboxAIMButtonAccessibilityIdentifier);
  ASSERT_TRUE(aim_button);

  EXPECT_TRUE(aim_button.showsLargeContentViewer);
  EXPECT_TRUE(HasLargeContentViewerInteraction(aim_button));
}

// Test that the Create Image pill shows the Large Content Viewer.
TEST_F(ComposeboxInputPlateViewControllerTest,
       TestImageGenerationButtonLargeContent) {
  UIButton* image_generation_button = chrome_test_util::FindViewById<UIButton>(
      view_controller_.view,
      kComposeboxImageGenerationButtonAccessibilityIdentifier);
  ASSERT_TRUE(image_generation_button);

  EXPECT_TRUE(image_generation_button.showsLargeContentViewer);
  EXPECT_TRUE(HasLargeContentViewerInteraction(image_generation_button));
}

// Tests that the send button is enabled when items are in `kDeferred` or
// `kLoaded`, and disabled when an item is in `kLoading`, `kUploading`, or
// `kError`.
TEST_F(ComposeboxInputPlateViewControllerTest,
       SendButtonEnabledForDeferredAndLoadedItems) {
  UIButton* send_button =
      base::apple::ObjCCast<UIButton>(chrome_test_util::FindViewById(
          view_controller_.view, kComposeboxSendButtonAccessibilityIdentifier));
  ASSERT_TRUE(send_button);

  ComposeboxInputItem* item = [[ComposeboxInputItem alloc]
      initWithComposeboxInputItemType:ComposeboxInputItemType::
                                          kComposeboxInputItemTypeTab
                               source:ComposeboxInputItemSource::kCurrentTab];
  ASSERT_EQ(item.state, ComposeboxInputItemState::kLoading);

  [view_controller_ setItems:@[ item ]];
  EXPECT_TRUE(base::test::RunUntil([&]() { return !send_button.enabled; }));

  [view_controller_ updateState:ComposeboxInputItemState::kDeferred
          forItemWithIdentifier:item.identifier];
  EXPECT_TRUE(base::test::RunUntil([&]() { return send_button.enabled; }));

  [view_controller_ updateState:ComposeboxInputItemState::kUploading
          forItemWithIdentifier:item.identifier];
  EXPECT_TRUE(base::test::RunUntil([&]() { return !send_button.enabled; }));

  [view_controller_ updateState:ComposeboxInputItemState::kLoaded
          forItemWithIdentifier:item.identifier];
  EXPECT_TRUE(base::test::RunUntil([&]() { return send_button.enabled; }));

  [view_controller_ updateState:ComposeboxInputItemState::kError
          forItemWithIdentifier:item.identifier];
  EXPECT_TRUE(base::test::RunUntil([&]() { return !send_button.enabled; }));
}

// Tests that the send button shows an activity indicator and is disabled while
// a send is pending, and is restored afterwards.
TEST_F(ComposeboxInputPlateViewControllerTest,
       SendButtonShowsActivityIndicatorWhileSendPending) {
  UIButton* send_button =
      base::apple::ObjCCast<UIButton>(chrome_test_util::FindViewById(
          view_controller_.view, kComposeboxSendButtonAccessibilityIdentifier));
  ASSERT_TRUE(send_button);

  ComposeboxInputItem* item = [[ComposeboxInputItem alloc]
      initWithComposeboxInputItemType:ComposeboxInputItemType::
                                          kComposeboxInputItemTypeTab
                               source:ComposeboxInputItemSource::kCurrentTab];
  item.state = ComposeboxInputItemState::kDeferred;
  [view_controller_ setItems:@[ item ]];
  ASSERT_TRUE(base::test::RunUntil([&]() { return send_button.enabled; }));
  EXPECT_FALSE(send_button.configuration.showsActivityIndicator);
  EXPECT_TRUE(send_button.configuration.image);

  [view_controller_ setSendPending:YES];
  [send_button layoutIfNeeded];
  EXPECT_TRUE(send_button.configuration.showsActivityIndicator);
  // The arrow image is removed, so that the activity indicator has its default
  // size rather than the size of the image.
  EXPECT_FALSE(send_button.configuration.image);
  EXPECT_FALSE(send_button.enabled);

  [view_controller_ setSendPending:NO];
  [send_button layoutIfNeeded];
  EXPECT_FALSE(send_button.configuration.showsActivityIndicator);
  EXPECT_TRUE(send_button.configuration.image);
  EXPECT_TRUE(send_button.enabled);
}

}  // namespace
