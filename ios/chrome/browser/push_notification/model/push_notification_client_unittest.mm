// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/push_notification/model/push_notification_client.h"

#import <UserNotifications/UserNotifications.h>

#import <vector>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/time/time.h"
#import "ios/chrome/browser/push_notification/model/push_notification_prefs.h"
#import "ios/chrome/browser/safety_check_notifications/utils/constants.h"
#import "ios/chrome/browser/safety_check_notifications/utils/utils.h"
#import "ios/chrome/browser/send_tab_to_self/model/send_tab_push_notification_client.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/model/browser/browser_list.h"
#import "ios/chrome/browser/shared/model/browser/browser_list_factory.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/open_new_tab_command.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/tips_notifications/model/utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/testing/scoped_block_swizzler.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

class PushNotificationClientTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    mock_notification_center_ = OCMClassMock([UNUserNotificationCenter class]);

    // Swizzle in the mock notification center.
    UNUserNotificationCenter* (^swizzle_block)() =
        ^UNUserNotificationCenter*() {
          return mock_notification_center_;
        };

    notification_center_swizzler_ = std::make_unique<ScopedBlockSwizzler>(
        [UNUserNotificationCenter class], @selector(currentNotificationCenter),
        swizzle_block);

    profile_ =
        profile_manager_.AddProfileWithBuilder(TestProfileIOS::Builder());
    client_ = std::make_unique<SendTabPushNotificationClient>(profile_);
  }

  // Stubs the notification center's completion callback for
  // getPendingNotificationRequestsWithCompletionHandler.
  void StubGetPendingRequests(NSArray<UNNotificationRequest*>* requests) {
    auto completionCaller =
        ^BOOL(void (^completion)(NSArray<UNNotificationRequest*>* requests)) {
          completion(requests);
          return YES;
        };
    OCMStub([mock_notification_center_
        getPendingNotificationRequestsWithCompletionHandler:
            [OCMArg checkWithBlock:completionCaller]]);
  }

  base::test::TaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<ProfileIOS> profile_;
  std::unique_ptr<PushNotificationClient> client_;
  id mock_notification_center_;
  std::unique_ptr<ScopedBlockSwizzler> notification_center_swizzler_;
};

#pragma mark - Test cases

// Tests that scheduling a tips notification is delayed by 1 day when there is
// an already scheduled safety check notification.
TEST_F(PushNotificationClientTest, VerifyDelayNotification) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kNotificationCollisionManagement);

  id safety_check_notification = OCMClassMock([UNNotificationRequest class]);
  OCMStub([safety_check_notification identifier])
      .andReturn(kSafetyCheckUpdateChromeNotificationID);

  StubGetPendingRequests(@[ safety_check_notification ]);

  ScheduledNotificationRequest tip_request = {
      kTipsNotificationId,
      ContentForTipsNotificationType(TipsNotificationType::kDefaultBrowser,
                                     false, ""),
      TipsNotificationTriggerDelta(false, TipsNotificationUserType::kUnknown)};

  id request_check =
      [OCMArg checkWithBlock:^BOOL(UNNotificationRequest* request) {
        // verify that it is scheduled for longer than 3 days (the default),
        // which is a proxy that it is set to 4 days without having to be
        // exactly correct.
        UNTimeIntervalNotificationTrigger* trigger =
            (UNTimeIntervalNotificationTrigger*)request.trigger;
        EXPECT_GT(trigger.timeInterval, base::Days(3).InSecondsF());
        return YES;
      }];

  auto completionCaller = ^BOOL(void (^completion)(NSError* error)) {
    completion(nil);
    return YES;
  };
  OCMExpect([mock_notification_center_
      addNotificationRequest:request_check
       withCompletionHandler:[OCMArg checkWithBlock:completionCaller]]);

  base::RunLoop run_loop;
  client_->CheckRateLimitBeforeSchedulingNotification(
      tip_request, base::IgnoreArgs<NSError*>(run_loop.QuitClosure()));
  run_loop.Run();
  EXPECT_OCMOCK_VERIFY(mock_notification_center_);
}

// Tests that `LoadUrlInNewTab()` only opens valid HTTP(S) URLs and ignores all
// other schemes and invalid URLs without invoking the callback.
TEST_F(PushNotificationClientTest, LoadUrlInNewTabOnlyAllowsHttpAndHttps) {
  SceneState* scene_state = [[SceneState alloc] init];
  scene_state.activationLevel = SceneActivationLevelForegroundActive;
  TestBrowser browser(profile_, scene_state);
  BrowserList* browser_list = BrowserListFactory::GetForProfile(profile_);
  browser_list->AddBrowser(&browser);

  id scene_handler = OCMProtocolMock(@protocol(SceneCommands));
  [browser.GetCommandDispatcher()
      startDispatchingToTarget:scene_handler
                   forProtocol:@protocol(SceneCommands)];

  // Allowed HTTP and HTTPS URLs open in a new tab and invoke the callback.
  const std::vector<const char*> allowed_urls = {
      "http://example.com/",
      "https://example.com/",
  };
  for (const char* allowed : allowed_urls) {
    GURL url(allowed);
    bool callback_called = false;
    OCMExpect([scene_handler
        openURLInNewTab:[OCMArg
                            checkWithBlock:^BOOL(OpenNewTabCommand* command) {
                              return command.URL == url;
                            }]]);
    client_->LoadUrlInNewTab(
        url, base::BindOnce([](bool* called, Browser*) { *called = true; },
                            &callback_called));
    EXPECT_TRUE(callback_called) << allowed;
  }
  EXPECT_OCMOCK_VERIFY(scene_handler);

  // Non-HTTP(S) and invalid URLs are ignored and do not invoke the callback.
  OCMReject([scene_handler openURLInNewTab:[OCMArg any]]);
  const std::vector<const char*> rejected_urls = {
      "",
      "not-a-valid-url",
      "chrome://version",
      "javascript:alert(1)",
      "file:///etc/passwd",
      "data:text/html,<h1>phish</h1>",
      "tel:1234567890",
  };
  for (const char* rejected : rejected_urls) {
    bool callback_called = false;
    client_->LoadUrlInNewTab(
        GURL(rejected),
        base::BindOnce([](bool* called, Browser*) { *called = true; },
                       &callback_called));
    EXPECT_FALSE(callback_called) << rejected;
  }
  EXPECT_OCMOCK_VERIFY(scene_handler);
  browser_list->RemoveBrowser(&browser);
}
