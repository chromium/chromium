// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/saved_tab_groups/ui/last_tab_in_shared_group_alerts.h"

#import "base/check.h"
#import "base/strings/sys_string_conversions.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/strings/grit/ui_strings.h"

namespace {

// Suffix of the accessibility identifier of the actions, matching the one used
// by `AlertCoordinator`.
NSString* const kAlertActionIdentifierSuffix = @"AlertAction";

// Adds an action titled `title` and running `block` to `alert`.
void AddAction(UIAlertController* alert,
               NSString* title,
               UIAlertActionStyle style,
               ProceduralBlock block) {
  UIAlertAction* action = [UIAlertAction actionWithTitle:title
                                                   style:style
                                                 handler:^(UIAlertAction*) {
                                                   if (block) {
                                                     block();
                                                   }
                                                 }];
  action.accessibilityIdentifier =
      [title stringByAppendingString:kAlertActionIdentifierSuffix];
  [alert addAction:action];
}

// Returns the message of the confirmation shown for the last tab of the shared
// group named `group_name`.
NSString* LastTabInSharedGroupMessage(bool is_owner, NSString* group_name) {
  if (!is_owner) {
    return l10n_util::GetNSString(
        IDS_IOS_SHARED_TAB_GROUP_CONFIRMATION_KEEP_OR_LEAVE_MESSAGE);
  }
  CHECK(group_name);
  return [NSString
      stringWithFormat:
          @"%@\n%@",
          l10n_util::GetNSString(
              IDS_IOS_SHARED_TAB_GROUP_CONFIRMATION_KEEP_OR_DELETE_MESSAGE),
          l10n_util::GetNSStringF(
              IDS_IOS_SHARED_TAB_GROUP_CONFIRMATION_KEEP_OR_DELETE_MESSAGE_EXPLANATION_PART,
              base::SysNSStringToUTF16(group_name))];
}

}  // namespace

UIAlertController* CreateLastTabInSharedGroupAlert(
    bool is_owner,
    NSString* group_name,
    UIView* source_view,
    bool can_cancel,
    ProceduralBlock leave_or_delete_action,
    ProceduralBlock keep_action) {
  UIAlertController* alert = [UIAlertController
      alertControllerWithTitle:l10n_util::GetNSString(
                                   IDS_IOS_TAB_GROUP_CONFIRMATION_KEEP_TITLE)
                       message:LastTabInSharedGroupMessage(is_owner, group_name)
                preferredStyle:source_view ? UIAlertControllerStyleActionSheet
                                           : UIAlertControllerStyleAlert];
  if (source_view) {
    UIPopoverPresentationController* popover =
        alert.popoverPresentationController;
    popover.sourceView = source_view;
    popover.sourceRect = source_view.bounds;
    popover.permittedArrowDirections =
        UIPopoverArrowDirectionDown | UIPopoverArrowDirectionUp;
  }

  AddAction(alert,
            l10n_util::GetNSString(
                is_owner ? IDS_IOS_CONTENT_CONTEXT_DELETESHAREDGROUP
                         : IDS_IOS_CONTENT_CONTEXT_LEAVESHAREDGROUP),
            UIAlertActionStyleDestructive, leave_or_delete_action);
  // Without a "Cancel" action, keeping the group is the action taken when the
  // confirmation is dismissed by tapping outside of it.
  AddAction(alert,
            l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_KEEPSHAREDGROUP),
            can_cancel ? UIAlertActionStyleDefault : UIAlertActionStyleCancel,
            keep_action);
  if (can_cancel) {
    AddAction(alert, l10n_util::GetNSString(IDS_CANCEL),
              UIAlertActionStyleCancel, /*block=*/nil);
  }
  return alert;
}

UIAlertController* CreateSharedTabGroupUnknownRoleAlert(
    ProceduralBlock ok_action) {
  UIAlertController* alert = [UIAlertController
      alertControllerWithTitle:l10n_util::GetNSString(
                                   IDS_IOS_SHARED_GROUP_ERROR_TITLE)
                       message:l10n_util::GetNSString(
                                   IDS_IOS_SHARED_GROUP_ERROR_MESSAGE)
                preferredStyle:UIAlertControllerStyleAlert];
  AddAction(alert, l10n_util::GetNSString(IDS_APP_OK),
            UIAlertActionStyleDefault, ok_action);
  return alert;
}
