// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/level_up/model/level_up_promo_display_handler.h"

#import "base/test/metrics/user_action_tester.h"
#import "ios/chrome/browser/level_up/public/level_up_entry_point.h"
#import "ios/chrome/browser/shared/public/commands/level_up_commands.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

using LevelUpPromoDisplayHandlerTest = PlatformTest;

// Tests that `handleDisplay` records the promo display user action and opens
// Level Up with `LevelUpEntryPoint::kPromo`.
TEST_F(LevelUpPromoDisplayHandlerTest,
       HandleDisplayOpensLevelUpWithPromoEntryPoint) {
  base::UserActionTester user_action_tester;
  id<LevelUpCommands> mock_level_up_handler =
      OCMStrictProtocolMock(@protocol(LevelUpCommands));
  LevelUpPromoDisplayHandler* display_handler =
      [[LevelUpPromoDisplayHandler alloc]
          initWithLevelUpCommandsHandler:mock_level_up_handler];

  OCMExpect([mock_level_up_handler
      showLevelUpFromEntryPoint:LevelUpEntryPoint::kPromo]);

  [display_handler handleDisplay];

  EXPECT_EQ(1, user_action_tester.GetActionCount("LevelUp.Promo.Displayed"));
  EXPECT_OCMOCK_VERIFY((id)mock_level_up_handler);
}

}  // namespace
