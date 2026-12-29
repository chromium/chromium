// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/ui_bundled/bwg/model/gemini_settings_action.h"

#import "ios/chrome/browser/settings/ui_bundled/bwg/model/gemini_settings_action_type.h"
#import "testing/platform_test.h"

namespace {
const char kTestURL[] = "http://www.example.com/";
}  // namespace

using GeminiSettingsActionTest = PlatformTest;

// Tests configuration validity for URL type with valid parameters.
TEST_F(GeminiSettingsActionTest, CheckValidURLConfigurationIsValid) {
  NSURL* test_url = [NSURL URLWithString:@(kTestURL)];

  GeminiSettingsAction* action =
      [[GeminiSettingsAction alloc] initWithType:GeminiSettingsActionTypeURL
                                             URL:test_url
                                  viewController:nil
                                         handler:nil];

  EXPECT_NE(nil, action);
}

// Tests configuration validity for ViewController type with valid parameters.
TEST_F(GeminiSettingsActionTest, CheckValidViewControllerConfigurationIsValid) {
  UIViewController* view_controller = [[UIViewController alloc] init];

  GeminiSettingsAction* action = [[GeminiSettingsAction alloc]
        initWithType:GeminiSettingsActionTypeViewController
                 URL:nil
      viewController:view_controller
             handler:nil];
  EXPECT_NE(nil, action);
}

// Tests configuration validity for Unknown type with valid parameters.
TEST_F(GeminiSettingsActionTest, CheckValidUnknownConfigurationIsValid) {
  GeminiSettingsAction* action =
      [[GeminiSettingsAction alloc] initWithType:GeminiSettingsActionTypeUnknown
                                             URL:nil
                                  viewController:nil
                                         handler:nil];
  EXPECT_NE(nil, action);
}

// Tests configuration validity for ViewController type with missing
// ViewController parameter.
TEST_F(GeminiSettingsActionTest,
       CheckInvalidViewControllerConfigurationMissingViewController) {
  GeminiSettingsAction* action = [[GeminiSettingsAction alloc]
        initWithType:GeminiSettingsActionTypeViewController
                 URL:nil
      viewController:nil
             handler:nil];
  EXPECT_EQ(nil, action);
}

// Tests configuration validity for ViewController type with redundant URL
// parameter.
TEST_F(GeminiSettingsActionTest,
       CheckInvalidViewControllerConfigurationRedundantURL) {
  NSURL* test_url = [NSURL URLWithString:@(kTestURL)];
  UIViewController* view_controller = [[UIViewController alloc] init];

  GeminiSettingsAction* action = [[GeminiSettingsAction alloc]
        initWithType:GeminiSettingsActionTypeViewController
                 URL:test_url
      viewController:view_controller
             handler:nil];
  EXPECT_EQ(nil, action);
}

// Tests configuration validity for URL type with missing URL parameter.
TEST_F(GeminiSettingsActionTest, CheckInvalidURLConfigurationMissingURL) {
  GeminiSettingsAction* action =
      [[GeminiSettingsAction alloc] initWithType:GeminiSettingsActionTypeURL
                                             URL:nil
                                  viewController:nil
                                         handler:nil];
  EXPECT_EQ(nil, action);
}

// Tests configuration validity for URL type with redundant ViewController
// parameter.
TEST_F(GeminiSettingsActionTest,
       CheckInvalidURLConfigurationRedundantViewController) {
  NSURL* test_url = [NSURL URLWithString:@(kTestURL)];
  UIViewController* view_controller = [[UIViewController alloc] init];

  GeminiSettingsAction* action =
      [[GeminiSettingsAction alloc] initWithType:GeminiSettingsActionTypeURL
                                             URL:test_url
                                  viewController:view_controller
                                         handler:nil];
  EXPECT_EQ(nil, action);
}

// Tests that `GeminiSettingsActionTypeHandler` is valid with only a handler.
TEST_F(GeminiSettingsActionTest, CheckValidHandlerConfigurationIsValid) {
  GeminiSettingsActionHandler handler =
      ^(UIViewController* presentingViewController) {
      };

  GeminiSettingsAction* action =
      [[GeminiSettingsAction alloc] initWithType:GeminiSettingsActionTypeHandler
                                             URL:nil
                                  viewController:nil
                                         handler:handler];
  EXPECT_NE(nil, action);
  EXPECT_NE(nil, action.handler);
}

// Tests that `GeminiSettingsActionTypeHandler` rejects a nil handler.
TEST_F(GeminiSettingsActionTest,
       CheckInvalidHandlerConfigurationMissingHandler) {
  GeminiSettingsAction* action =
      [[GeminiSettingsAction alloc] initWithType:GeminiSettingsActionTypeHandler
                                             URL:nil
                                  viewController:nil
                                         handler:nil];
  EXPECT_EQ(nil, action);
}

// Tests that `GeminiSettingsActionTypeHandler` rejects a non-nil URL.
TEST_F(GeminiSettingsActionTest, CheckInvalidHandlerConfigurationRedundantURL) {
  NSURL* test_url = [NSURL URLWithString:@(kTestURL)];
  GeminiSettingsActionHandler handler =
      ^(UIViewController* presentingViewController) {
      };

  GeminiSettingsAction* action =
      [[GeminiSettingsAction alloc] initWithType:GeminiSettingsActionTypeHandler
                                             URL:test_url
                                  viewController:nil
                                         handler:handler];
  EXPECT_EQ(nil, action);
}

// Tests that `GeminiSettingsActionTypeHandler` rejects a non-nil view
// controller.
TEST_F(GeminiSettingsActionTest,
       CheckInvalidHandlerConfigurationRedundantViewController) {
  UIViewController* view_controller = [[UIViewController alloc] init];
  GeminiSettingsActionHandler handler =
      ^(UIViewController* presentingViewController) {
      };

  GeminiSettingsAction* action =
      [[GeminiSettingsAction alloc] initWithType:GeminiSettingsActionTypeHandler
                                             URL:nil
                                  viewController:view_controller
                                         handler:handler];
  EXPECT_EQ(nil, action);
}

// Tests that `GeminiSettingsActionTypeURL` rejects a non-nil handler.
TEST_F(GeminiSettingsActionTest, CheckInvalidURLConfigurationRedundantHandler) {
  NSURL* test_url = [NSURL URLWithString:@(kTestURL)];
  GeminiSettingsActionHandler handler =
      ^(UIViewController* presentingViewController) {
      };

  GeminiSettingsAction* action =
      [[GeminiSettingsAction alloc] initWithType:GeminiSettingsActionTypeURL
                                             URL:test_url
                                  viewController:nil
                                         handler:handler];
  EXPECT_EQ(nil, action);
}

// Tests that `GeminiSettingsActionTypeViewController` rejects a non-nil
// handler.
TEST_F(GeminiSettingsActionTest,
       CheckInvalidViewControllerConfigurationRedundantHandler) {
  UIViewController* view_controller = [[UIViewController alloc] init];
  GeminiSettingsActionHandler handler =
      ^(UIViewController* presentingViewController) {
      };

  GeminiSettingsAction* action = [[GeminiSettingsAction alloc]
        initWithType:GeminiSettingsActionTypeViewController
                 URL:nil
      viewController:view_controller
             handler:handler];
  EXPECT_EQ(nil, action);
}
