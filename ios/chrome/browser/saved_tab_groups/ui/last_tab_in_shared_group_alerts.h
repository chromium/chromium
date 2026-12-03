// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_UI_LAST_TAB_IN_SHARED_GROUP_ALERTS_H_
#define IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_UI_LAST_TAB_IN_SHARED_GROUP_ALERTS_H_

#import <UIKit/UIKit.h>

#import "base/ios/block_types.h"

// The alerts below are returned unpresented: the caller presents them, and
// dismisses them if needed. No block is run when an alert is dismissed
// programmatically.

// Returns the confirmation shown when the last tab of the shared group named
// `group_name` is about to leave the group. It offers to delete the group if
// `is_owner` is true, or to leave it otherwise (`leave_or_delete_action`), and
// to keep the group (`keep_action`). A "Cancel" action, doing nothing, is added
// only if `can_cancel` is true; otherwise dismissing the confirmation keeps the
// group. The confirmation is an action sheet anchored to
// `source_view`, or an alert if `source_view` is nil. Any block can be `nil`.
UIAlertController* CreateLastTabInSharedGroupAlert(
    bool is_owner,
    NSString* group_name,
    UIView* source_view,
    bool can_cancel,
    ProceduralBlock leave_or_delete_action,
    ProceduralBlock keep_action);

// Returns the error alert shown instead of
// `CreateLastTabInSharedGroupAlert()` when the role of the user in the shared
// group is not known yet. Tapping its only action runs `ok_action`.
UIAlertController* CreateSharedTabGroupUnknownRoleAlert(
    ProceduralBlock ok_action);

#endif  // IOS_CHROME_BROWSER_SAVED_TAB_GROUPS_UI_LAST_TAB_IN_SHARED_GROUP_ALERTS_H_
