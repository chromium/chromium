// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/browser_content/ui_bundled/browser_content_coordinator.h"

#import <UIKit/UIKit.h>

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/browser_content/ui_bundled/browser_content_view_controller.h"
#import "ios/chrome/browser/browser_content/ui_bundled/edit_menu_alert_delegate.h"
#import "ios/chrome/browser/fullscreen/ui_bundled/fullscreen_controller.h"
#import "ios/chrome/browser/reader_mode/model/reader_mode_browser_agent_delegate.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/activity_service_commands.h"
#import "ios/chrome/browser/shared/public/commands/browser_coordinator_commands.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_commands.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_options_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/fullscreen/toolbars_size_browser_agent.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/strings/grit/ui_strings.h"

// Test fixture for BrowserContentCoordinator.
class BrowserContentCoordinatorTest : public PlatformTest {
 public:
  BrowserContentCoordinatorTest() {
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    mocked_activity_service_handler_ =
        OCMStrictProtocolMock(@protocol(ActivityServiceCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mocked_activity_service_handler_
                     forProtocol:@protocol(ActivityServiceCommands)];
    mocked_browser_coordinator_handler_ =
        OCMStrictProtocolMock(@protocol(BrowserCoordinatorCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mocked_browser_coordinator_handler_
                     forProtocol:@protocol(BrowserCoordinatorCommands)];
    mocked_settings_handler_ =
        OCMStrictProtocolMock(@protocol(SettingsCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mocked_settings_handler_
                     forProtocol:@protocol(SettingsCommands)];
    mocked_application_handler_ =
        OCMStrictProtocolMock(@protocol(SceneCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mocked_application_handler_
                     forProtocol:@protocol(SceneCommands)];
    mocked_reader_mode_handler_ =
        OCMStrictProtocolMock(@protocol(ReaderModeCommands));
    [browser_->GetCommandDispatcher()
        startDispatchingToTarget:mocked_reader_mode_handler_
                     forProtocol:@protocol(ReaderModeCommands)];

    // FullscreenController depends on ToolbarsSizeBrowserAgent, so the agent
    // must be created first. Please maintain this order.
    ToolbarsSizeBrowserAgent::CreateForBrowser(browser_.get());
    FullscreenController::CreateForBrowser(browser_.get());
  }

  BrowserContentCoordinator* CreateAndStartCoordinator() {
    BrowserContentCoordinator* coordinator = [[BrowserContentCoordinator alloc]
        initWithBaseViewController:nil
                           browser:browser_.get()];
    [coordinator start];
    [scoped_key_window_.Get() setRootViewController:coordinator.viewController];
    return coordinator;
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  id mocked_activity_service_handler_;
  id mocked_browser_coordinator_handler_;
  id mocked_settings_handler_;
  id mocked_application_handler_;
  id mocked_reader_mode_handler_;
  ScopedKeyWindow scoped_key_window_;
};

// Tests that the coordinator displays an alert with given title, message and
// actions.
TEST_F(BrowserContentCoordinatorTest, LinkToTextConsumerLinkGenerationFailed) {
  BrowserContentCoordinator* coordinator = CreateAndStartCoordinator();

  EditMenuAlertDelegateAction* action_ok = [[EditMenuAlertDelegateAction alloc]
      initWithTitle:l10n_util::GetNSString(IDS_APP_OK)
             action:^{
             }
              style:UIAlertActionStyleCancel
          preferred:NO];

  EditMenuAlertDelegateAction* action_share =
      [[EditMenuAlertDelegateAction alloc]
          initWithTitle:l10n_util::GetNSString(IDS_IOS_SHARE_PAGE_BUTTON_LABEL)
                 action:^{
                 }
                  style:UIAlertActionStyleDefault
              preferred:NO];

  id<EditMenuAlertDelegate> alert_delegate =
      static_cast<id<EditMenuAlertDelegate>>(coordinator);
  [alert_delegate showAlertWithTitle:@"alert title"
                             message:@"alert message"
                             actions:@[ action_ok, action_share ]];

  EXPECT_TRUE([coordinator.viewController.presentedViewController
      isKindOfClass:[UIAlertController class]]);
  UIAlertController* alert_controller =
      base::apple::ObjCCastStrict<UIAlertController>(
          coordinator.viewController.presentedViewController);
  ASSERT_EQ(2LU, alert_controller.actions.count);

  // First action should be the OK button.
  UIAlertAction* ok_action = alert_controller.actions[0];
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_APP_OK), ok_action.title);
  EXPECT_EQ(UIAlertActionStyleCancel, ok_action.style);

  // Second action should the Share button.
  UIAlertAction* share_action = alert_controller.actions[1];
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_SHARE_PAGE_BUTTON_LABEL),
              share_action.title);
  EXPECT_EQ(UIAlertActionStyleDefault, share_action.style);
  [coordinator stop];
}

// Tests that showing and hiding Reader Mode and its blur overlay attaches and
// detaches their view controllers on `BrowserContentViewController` below
// overlay containers.
TEST_F(BrowserContentCoordinatorTest,
       ShowAndHideReaderModeUpdatesViewController) {
  BrowserContentCoordinator* coordinator = CreateAndStartCoordinator();
  BrowserContentViewController* browser_content_view_controller =
      coordinator.viewController;
  id<ReaderModeBrowserAgentDelegate> reader_mode_delegate =
      static_cast<id<ReaderModeBrowserAgentDelegate>>(coordinator);

  [coordinator showReaderModeBlurOverlay:nil];
  ASSERT_TRUE(
      browser_content_view_controller.readerModeBlurOverlayViewController);
  UIView* blur_view =
      browser_content_view_controller.readerModeBlurOverlayViewController.view;

  [reader_mode_delegate readerModeBrowserAgent:nullptr showContentAnimated:NO];
  ASSERT_TRUE(browser_content_view_controller.readerModeViewController);
  UIView* reader_mode_view =
      browser_content_view_controller.readerModeViewController.view;

  NSArray<UIView*>* subviews = browser_content_view_controller.view.subviews;
  UIView* overlay_view = browser_content_view_controller
                             .webContentsOverlayContainerViewController.view;
  EXPECT_LT([subviews indexOfObject:blur_view],
            [subviews indexOfObject:reader_mode_view]);
  EXPECT_LT([subviews indexOfObject:reader_mode_view],
            [subviews indexOfObject:overlay_view]);

  [coordinator hideReaderModeBlurOverlay];
  EXPECT_FALSE(
      browser_content_view_controller.readerModeBlurOverlayViewController);
  EXPECT_FALSE(blur_view.superview);

  [reader_mode_delegate readerModeBrowserAgent:nullptr hideContentAnimated:NO];
  EXPECT_FALSE(browser_content_view_controller.readerModeViewController);
  EXPECT_FALSE(reader_mode_view.superview);

  [coordinator stop];
}

// Tests that stopping `BrowserContentCoordinator` stops its child
// `ReaderModeCoordinator` and clears the blur overlay so deallocating
// `BrowserContentCoordinator` does not crash.
TEST_F(BrowserContentCoordinatorTest, StopStopsReaderMode) {
  @autoreleasepool {
    BrowserContentCoordinator* coordinator = CreateAndStartCoordinator();
    [coordinator showReaderModeBlurOverlay:nil];

    id<ReaderModeBrowserAgentDelegate> reader_mode_delegate =
        static_cast<id<ReaderModeBrowserAgentDelegate>>(coordinator);
    [reader_mode_delegate readerModeBrowserAgent:nullptr
                             showContentAnimated:NO];

    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    EXPECT_TRUE([dispatcher
        dispatchingForProtocol:@protocol(ReaderModeOptionsCommands)]);

    [coordinator stop];
    EXPECT_FALSE([dispatcher
        dispatchingForProtocol:@protocol(ReaderModeOptionsCommands)]);
  }
}

// Tests that calling `showReaderModeBlurOverlay:` while already shown invokes
// the completion block immediately without replacing the view controller.
TEST_F(BrowserContentCoordinatorTest,
       ShowReaderModeBlurOverlayWhenAlreadyShownRunsCompletion) {
  BrowserContentCoordinator* coordinator = CreateAndStartCoordinator();
  BrowserContentViewController* content_view_controller =
      coordinator.viewController;

  [coordinator showReaderModeBlurOverlay:nil];
  UIViewController* blur_view_controller =
      content_view_controller.readerModeBlurOverlayViewController;
  ASSERT_TRUE(blur_view_controller);

  __block bool completion_called = false;
  [coordinator showReaderModeBlurOverlay:^{
    completion_called = true;
  }];
  EXPECT_TRUE(completion_called);
  EXPECT_EQ(content_view_controller.readerModeBlurOverlayViewController,
            blur_view_controller);

  [coordinator hideReaderModeBlurOverlay];
  EXPECT_FALSE(content_view_controller.readerModeBlurOverlayViewController);
  [coordinator stop];
}
