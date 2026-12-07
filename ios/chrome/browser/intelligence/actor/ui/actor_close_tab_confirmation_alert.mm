// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/ui/actor_close_tab_confirmation_alert.h"

#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

UIAlertController* CreateActorCloseTabConfirmationAlert(
    ProceduralBlock confirm_action) {
  UIAlertController* alert = [UIAlertController
      alertControllerWithTitle:l10n_util::GetNSString(
                                   IDS_IOS_ACTOR_CLOSE_TAB_ALERT_TITLE)
                       message:l10n_util::GetNSString(
                                   IDS_IOS_ACTOR_CLOSE_TAB_ALERT_MESSAGE)
                preferredStyle:UIAlertControllerStyleAlert];
  UIAlertAction* end_task_action = [UIAlertAction
      actionWithTitle:l10n_util::GetNSString(
                          IDS_IOS_ACTOR_CLOSE_TAB_ALERT_END_TASK_BUTTON)
                style:UIAlertActionStyleDefault
              handler:^(UIAlertAction*) {
                if (confirm_action) {
                  confirm_action();
                }
              }];
  [alert addAction:end_task_action];
  [alert addAction:[UIAlertAction
                       actionWithTitle:
                           l10n_util::GetNSString(
                               IDS_IOS_ACTOR_CLOSE_TAB_ALERT_KEEP_TASK_BUTTON)
                                 style:UIAlertActionStyleCancel
                               handler:nil]];
  // Ending the task is the emphasized choice: the system would otherwise
  // emphasize the cancel action.
  alert.preferredAction = end_task_action;
  return alert;
}
