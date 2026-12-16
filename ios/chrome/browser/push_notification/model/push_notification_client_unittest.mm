// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/push_notification/model/push_notification_client.h"

#import <vector>

#import "base/functional/bind.h"
#import "base/memory/raw_ptr.h"
#import "base/test/task_environment.h"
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
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

class PushNotificationClientTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();

    profile_ =
        profile_manager_.AddProfileWithBuilder(TestProfileIOS::Builder());
    client_ = std::make_unique<SendTabPushNotificationClient>(profile_);
  }

  base::test::TaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<ProfileIOS> profile_;
  std::unique_ptr<PushNotificationClient> client_;
};

#pragma mark - Test cases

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
