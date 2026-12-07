// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/actor_close_tab_confirmation_alert.h"

#import <UIKit/UIKit.h>

#import "ios/chrome/grit/ios_strings.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Simulates a tap on `action`.
void TapAction(UIAlertAction* action) {
  void (^handler)(UIAlertAction*) = [action valueForKey:@"handler"];
  if (handler) {
    handler(action);
  }
}

}  // namespace

using ActorCloseTabConfirmationAlertTest = PlatformTest;

// Tests that the alert has its title, message, the preferred action ending the
// task and the action keeping it.
TEST_F(ActorCloseTabConfirmationAlertTest, Content) {
  UIAlertController* alert = CreateActorCloseTabConfirmationAlert(nil);

  EXPECT_EQ(UIAlertControllerStyleAlert, alert.preferredStyle);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_ACTOR_CLOSE_TAB_ALERT_TITLE),
              alert.title);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_ACTOR_CLOSE_TAB_ALERT_MESSAGE),
              alert.message);

  ASSERT_EQ(2u, alert.actions.count);
  UIAlertAction* end_task_action = alert.actions[0];
  EXPECT_NSEQ(
      l10n_util::GetNSString(IDS_IOS_ACTOR_CLOSE_TAB_ALERT_END_TASK_BUTTON),
      end_task_action.title);
  EXPECT_EQ(UIAlertActionStyleDefault, end_task_action.style);
  EXPECT_EQ(end_task_action, alert.preferredAction);

  UIAlertAction* keep_task_action = alert.actions[1];
  EXPECT_NSEQ(
      l10n_util::GetNSString(IDS_IOS_ACTOR_CLOSE_TAB_ALERT_KEEP_TASK_BUTTON),
      keep_task_action.title);
  EXPECT_EQ(UIAlertActionStyleCancel, keep_task_action.style);
}

// Tests that only the action ending the task runs the confirm action.
TEST_F(ActorCloseTabConfirmationAlertTest, Actions) {
  __block int confirm_count = 0;
  UIAlertController* alert = CreateActorCloseTabConfirmationAlert(^{
    confirm_count++;
  });
  ASSERT_EQ(2u, alert.actions.count);

  TapAction(alert.actions[1]);
  EXPECT_EQ(0, confirm_count);

  TapAction(alert.actions[0]);
  EXPECT_EQ(1, confirm_count);
}
