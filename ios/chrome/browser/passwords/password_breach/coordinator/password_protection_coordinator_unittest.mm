// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/password_breach/coordinator/password_protection_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>
#import <optional>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/test/ios/wait_util.h"
#import "components/safe_browsing/core/browser/password_protection/metrics_util.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/passwords/password_breach/ui/password_protection_view_controller.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/password_protection_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/common/ui/button_stack/button_stack_configuration.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_action_handler.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

constexpr char kChangePasswordURL[] = "https://example.com/change_password";
NSString* const kWarningText = @"Warning text";

class PasswordProtectionCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    animations_were_enabled_ = [UIView areAnimationsEnabled];
    [UIView setAnimationsEnabled:NO];

    profile_ = TestProfileIOS::Builder().Build();
    SetUpBrowser(profile_.get());
    base_view_controller_ = [[UIViewController alloc] init];
    scoped_key_window_.Get().rootViewController = base_view_controller_;
  }

  void TearDown() override {
    [coordinator_ stop];
    coordinator_ = nil;
    if (base_view_controller_.presentedViewController ||
        base_view_controller_.transitionCoordinator) {
      UIViewController* base_view_controller = base_view_controller_;
      EXPECT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
          base::test::ios::kWaitForUIElementTimeout, ^{
            return base_view_controller.presentedViewController == nil &&
                   base_view_controller.transitionCoordinator == nil;
          }));
    }
    base_view_controller_ = nil;
    browser_.reset();
    profile_.reset();
    [UIView setAnimationsEnabled:animations_were_enabled_];
    PlatformTest::TearDown();
  }

  // Initializes `browser_` for `profile` and registers mock command handlers.
  void SetUpBrowser(ProfileIOS* profile) {
    browser_.emplace(profile);
    CommandDispatcher* dispatcher = browser_->GetCommandDispatcher();
    scene_handler_ = OCMStrictProtocolMock(@protocol(SceneCommands));
    [dispatcher startDispatchingToTarget:scene_handler_
                             forProtocol:@protocol(SceneCommands)];
    settings_handler_ = OCMStrictProtocolMock(@protocol(SettingsCommands));
    [dispatcher startDispatchingToTarget:settings_handler_
                             forProtocol:@protocol(SettingsCommands)];
    password_protection_handler_ =
        OCMStrictProtocolMock(@protocol(PasswordProtectionCommands));
    [dispatcher startDispatchingToTarget:password_protection_handler_
                             forProtocol:@protocol(PasswordProtectionCommands)];
  }

  // Creates and starts `coordinator_` for `change_password_url` and outputs the
  // presented `PasswordProtectionViewController`.
  void StartCoordinator(
      GURL change_password_url,
      void (^completion)(safe_browsing::WarningAction),
      PasswordProtectionViewController** out_view_controller) {
    coordinator_ = [[PasswordProtectionCoordinator alloc]
        initWithBaseViewController:base_view_controller_
                           browser:&browser_.value()
                       warningText:kWarningText
                 changePasswordURL:std::move(change_password_url)];
    [coordinator_ startWithCompletion:completion];
    UIViewController* base_view_controller = base_view_controller_;
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForUIElementTimeout, ^{
          return base_view_controller.presentedViewController != nil &&
                 base_view_controller.transitionCoordinator == nil;
        }));
    UINavigationController* navigation_controller =
        base::apple::ObjCCastStrict<UINavigationController>(
            base_view_controller_.presentedViewController);
    *out_view_controller =
        base::apple::ObjCCastStrict<PasswordProtectionViewController>(
            navigation_controller.topViewController);
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::optional<TestBrowser> browser_;
  ScopedKeyWindow scoped_key_window_;
  UIViewController* base_view_controller_;
  PasswordProtectionCoordinator* coordinator_;
  id<SceneCommands> scene_handler_;
  id<SettingsCommands> settings_handler_;
  id<PasswordProtectionCommands> password_protection_handler_;
  bool animations_were_enabled_ = true;
};

// Tests that tapping the primary action with an enterprise change-password URL
// invokes `completion` once, opens the URL via `SceneCommands`, and ignores a
// second tap.
TEST_F(PasswordProtectionCoordinatorTest,
       PrimaryActionOpensEnterpriseURLAndGuardsDoubleTap) {
  const GURL change_password_url(kChangePasswordURL);
  __block int completion_calls = 0;
  __block safe_browsing::WarningAction captured_action =
      safe_browsing::WarningAction::SHOWN;
  PasswordProtectionViewController* view_controller = nil;
  ASSERT_NO_FATAL_FAILURE(StartCoordinator(
      change_password_url,
      ^(safe_browsing::WarningAction action) {
        completion_calls++;
        captured_action = action;
      },
      &view_controller));
  ASSERT_NE(view_controller, nil);
  [view_controller loadViewIfNeeded];
  EXPECT_NSEQ(view_controller.titleString,
              l10n_util::GetNSString(IDS_PAGE_INFO_CHANGE_PASSWORD_SUMMARY));
  EXPECT_NSEQ(view_controller.configuration.primaryActionString,
              l10n_util::GetNSString(IDS_PAGE_INFO_CHANGE_PASSWORD_BUTTON));
  EXPECT_NSEQ(view_controller.subtitleString, kWarningText);

  OCMExpect([scene_handler_
      openURLInNewTab:[OCMArg checkWithBlock:^BOOL(OpenNewTabCommand* command) {
        return command.URL == change_password_url && command.fromChrome &&
               !command.inIncognito;
      }]]);

  [view_controller.actionHandler confirmationAlertPrimaryAction];
  // Second tap should be a no-op because `completion` was cleared.
  [view_controller.actionHandler confirmationAlertPrimaryAction];

  EXPECT_EQ(completion_calls, 1);
  EXPECT_EQ(captured_action, safe_browsing::WarningAction::CHANGE_PASSWORD);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)scene_handler_);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)settings_handler_);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)password_protection_handler_);
}

// Tests that tapping the primary action in an incognito browser opens the
// enterprise change-password URL with `inIncognito` set to `YES`.
TEST_F(PasswordProtectionCoordinatorTest,
       PrimaryActionOpensEnterpriseURLInIncognito) {
  ProfileIOS* off_the_record_profile = profile_->GetOffTheRecordProfile();
  SetUpBrowser(off_the_record_profile);

  const GURL change_password_url(kChangePasswordURL);
  PasswordProtectionViewController* view_controller = nil;
  ASSERT_NO_FATAL_FAILURE(
      StartCoordinator(change_password_url,
                       ^(safe_browsing::WarningAction action){
                       },
                       &view_controller));
  ASSERT_NE(view_controller, nil);

  OCMExpect([scene_handler_
      openURLInNewTab:[OCMArg checkWithBlock:^BOOL(OpenNewTabCommand* command) {
        return command.URL == change_password_url && command.fromChrome &&
               command.inIncognito;
      }]]);

  [view_controller.actionHandler confirmationAlertPrimaryAction];

  EXPECT_OCMOCK_VERIFY((OCMockObject*)scene_handler_);
}

// Tests that tapping the primary action with an empty URL opens Saved
// Passwords Settings via `SettingsCommands`.
TEST_F(PasswordProtectionCoordinatorTest,
       PrimaryActionOpensSavedPasswordsSettingsForEmptyURL) {
  __block int completion_calls = 0;
  __block safe_browsing::WarningAction captured_action =
      safe_browsing::WarningAction::SHOWN;
  PasswordProtectionViewController* view_controller = nil;
  ASSERT_NO_FATAL_FAILURE(StartCoordinator(
      GURL(),
      ^(safe_browsing::WarningAction action) {
        completion_calls++;
        captured_action = action;
      },
      &view_controller));
  ASSERT_NE(view_controller, nil);
  [view_controller loadViewIfNeeded];
  EXPECT_NSEQ(view_controller.titleString,
              l10n_util::GetNSString(
                  IDS_PAGE_INFO_CHANGE_PASSWORD_SAVED_PASSWORD_SUMMARY));
  EXPECT_NSEQ(view_controller.configuration.primaryActionString,
              l10n_util::GetNSString(IDS_PAGE_INFO_CHECK_PASSWORDS_BUTTON));

  OCMExpect([settings_handler_
      showSavedPasswordsSettingsFromViewController:base_view_controller_]);

  [view_controller.actionHandler confirmationAlertPrimaryAction];

  EXPECT_EQ(completion_calls, 1);
  EXPECT_EQ(captured_action, safe_browsing::WarningAction::CHANGE_PASSWORD);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)scene_handler_);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)settings_handler_);
}

// Tests that non-HTTP(S) `changePasswordURL` values fall back to Saved
// Passwords Settings instead of opening via `SceneCommands`.
TEST_F(PasswordProtectionCoordinatorTest,
       NonHttpChangePasswordURLFallsBackToSavedPasswordMode) {
  PasswordProtectionViewController* view_controller = nil;
  ASSERT_NO_FATAL_FAILURE(
      StartCoordinator(GURL("javascript:alert(1)"),
                       ^(safe_browsing::WarningAction action){
                       },
                       &view_controller));
  ASSERT_NE(view_controller, nil);
  [view_controller loadViewIfNeeded];
  EXPECT_NSEQ(view_controller.titleString,
              l10n_util::GetNSString(
                  IDS_PAGE_INFO_CHANGE_PASSWORD_SAVED_PASSWORD_SUMMARY));
  EXPECT_NSEQ(view_controller.configuration.primaryActionString,
              l10n_util::GetNSString(IDS_PAGE_INFO_CHECK_PASSWORDS_BUTTON));

  OCMExpect([settings_handler_
      showSavedPasswordsSettingsFromViewController:base_view_controller_]);

  [view_controller.actionHandler confirmationAlertPrimaryAction];

  EXPECT_OCMOCK_VERIFY((OCMockObject*)scene_handler_);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)settings_handler_);
}

// Tests that tapping close after primary action did not dismiss the sheet
// still invokes `dismissPasswordProtectionWarning` without re-invoking
// `completion`.
TEST_F(PasswordProtectionCoordinatorTest,
       PrimaryActionAndThenDismissDoesNotTrapModal) {
  __block int completion_calls = 0;
  PasswordProtectionViewController* view_controller = nil;
  ASSERT_NO_FATAL_FAILURE(StartCoordinator(
      GURL(kChangePasswordURL),
      ^(safe_browsing::WarningAction action) {
        completion_calls++;
      },
      &view_controller));
  ASSERT_NE(view_controller, nil);
  UIBarButtonItem* close_button =
      view_controller.navigationItem.rightBarButtonItem;
  ASSERT_NE(close_button, nil);

  OCMExpect([scene_handler_ openURLInNewTab:[OCMArg any]]);
  [view_controller.actionHandler confirmationAlertPrimaryAction];

  PasswordProtectionCoordinator* coordinator = coordinator_;
  OCMExpect([password_protection_handler_ dismissPasswordProtectionWarning])
      .andDo(^(NSInvocation* invocation) {
        [coordinator stop];
      });
  [UIApplication.sharedApplication sendAction:close_button.action
                                           to:close_button.target
                                         from:close_button
                                     forEvent:nil];

  EXPECT_EQ(completion_calls, 1);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)scene_handler_);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)password_protection_handler_);
}

// Tests that tapping the close button invokes `completion` with `CLOSE`,
// dismisses the warning via `PasswordProtectionCommands`, and `stop` clears
// `completion` and `actionHandler`.
TEST_F(PasswordProtectionCoordinatorTest, CloseAndStopCleanup) {
  __block int completion_calls = 0;
  __block safe_browsing::WarningAction captured_action =
      safe_browsing::WarningAction::SHOWN;
  PasswordProtectionViewController* view_controller = nil;
  ASSERT_NO_FATAL_FAILURE(StartCoordinator(
      GURL(kChangePasswordURL),
      ^(safe_browsing::WarningAction action) {
        completion_calls++;
        captured_action = action;
      },
      &view_controller));
  ASSERT_NE(view_controller, nil);
  UIBarButtonItem* close_button =
      view_controller.navigationItem.rightBarButtonItem;
  ASSERT_NE(close_button, nil);

  PasswordProtectionCoordinator* coordinator = coordinator_;
  OCMExpect([password_protection_handler_ dismissPasswordProtectionWarning])
      .andDo(^(NSInvocation* invocation) {
        [coordinator stop];
      });

  [UIApplication.sharedApplication sendAction:close_button.action
                                           to:close_button.target
                                         from:close_button
                                     forEvent:nil];

  EXPECT_EQ(completion_calls, 1);
  EXPECT_EQ(captured_action, safe_browsing::WarningAction::CLOSE);
  EXPECT_EQ(view_controller.actionHandler, nil);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)password_protection_handler_);
}

// Tests that `stop` clears `completion` and `actionHandler` before any user
// action.
TEST_F(PasswordProtectionCoordinatorTest,
       StopClearsCompletionAndActionHandler) {
  __block int completion_calls = 0;
  PasswordProtectionViewController* view_controller = nil;
  ASSERT_NO_FATAL_FAILURE(StartCoordinator(
      GURL(kChangePasswordURL),
      ^(safe_browsing::WarningAction action) {
        completion_calls++;
      },
      &view_controller));
  ASSERT_NE(view_controller, nil);
  id<ConfirmationAlertActionHandler> action_handler =
      view_controller.actionHandler;
  ASSERT_NE(action_handler, nil);
  UIBarButtonItem* close_button =
      view_controller.navigationItem.rightBarButtonItem;
  ASSERT_NE(close_button, nil);

  [coordinator_ stop];

  EXPECT_EQ(view_controller.actionHandler, nil);
  // Even if an action handler callback or close button action fires late,
  // `completion` is cleared and `_stopped` guards `dismiss`.
  [action_handler confirmationAlertPrimaryAction];
  [UIApplication.sharedApplication sendAction:close_button.action
                                           to:close_button.target
                                         from:close_button
                                     forEvent:nil];
  EXPECT_EQ(completion_calls, 0);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)scene_handler_);
  EXPECT_OCMOCK_VERIFY((OCMockObject*)password_protection_handler_);
}

}  // namespace
