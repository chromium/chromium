// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/saved_tab_groups/ui/last_tab_in_shared_group_alerts.h"

#import "components/strings/grit/components_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/strings/grit/ui_strings.h"

namespace {

// Runs the handler of `action`, as if it was tapped.
void TapAction(UIAlertAction* action) {
  void (^handler)(UIAlertAction*) = [action valueForKey:@"handler"];
  ASSERT_TRUE(handler);
  handler(action);
}

using LastTabInSharedGroupAlertsTest = PlatformTest;

// Tests that the owner of the group is offered to delete or keep the group, or
// to cancel, and that each action runs its block.
TEST_F(LastTabInSharedGroupAlertsTest, OffersDeleteKeepAndCancelToOwner) {
  UIView* source_view = [[UIView alloc] init];
  __block int deleted = 0;
  __block int kept = 0;
  UIAlertController* alert = CreateLastTabInSharedGroupAlert(
      /*is_owner=*/true, @"group_name", source_view, /*can_cancel=*/true,
      ^{
        deleted++;
      },
      ^{
        kept++;
      });

  EXPECT_EQ(UIAlertControllerStyleActionSheet, alert.preferredStyle);
  // Before iOS 26, action sheets are not presented as popovers on iPhone, so
  // there is no popover presentation controller to anchor.
  if (@available(iOS 26, *)) {
    EXPECT_EQ(source_view, alert.popoverPresentationController.sourceView);
  }
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_TAB_GROUP_CONFIRMATION_KEEP_TITLE),
              alert.title);
  NSString* expected_message = [NSString
      stringWithFormat:
          @"%@\n%@",
          l10n_util::GetNSString(
              IDS_IOS_SHARED_TAB_GROUP_CONFIRMATION_KEEP_OR_DELETE_MESSAGE),
          l10n_util::GetNSStringF(
              IDS_IOS_SHARED_TAB_GROUP_CONFIRMATION_KEEP_OR_DELETE_MESSAGE_EXPLANATION_PART,
              u"group_name")];
  EXPECT_NSEQ(expected_message, alert.message);

  ASSERT_EQ(3u, alert.actions.count);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_DELETESHAREDGROUP),
              alert.actions[0].title);
  EXPECT_EQ(UIAlertActionStyleDestructive, alert.actions[0].style);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_KEEPSHAREDGROUP),
              alert.actions[1].title);
  EXPECT_EQ(UIAlertActionStyleDefault, alert.actions[1].style);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_CANCEL), alert.actions[2].title);
  EXPECT_EQ(UIAlertActionStyleCancel, alert.actions[2].style);

  ASSERT_EQ(0, deleted);
  ASSERT_EQ(0, kept);
  TapAction(alert.actions[0]);
  EXPECT_EQ(1, deleted);
  EXPECT_EQ(0, kept);
  TapAction(alert.actions[1]);
  EXPECT_EQ(1, deleted);
  EXPECT_EQ(1, kept);
  TapAction(alert.actions[2]);
  EXPECT_EQ(1, deleted);
  EXPECT_EQ(1, kept);
}

// Tests that a member of the group is offered to leave or keep the group, and
// that keeping the group is the cancel action when the confirmation can't be
// cancelled.
TEST_F(LastTabInSharedGroupAlertsTest, UsesKeepAsCancelWhenNotCancellable) {
  UIAlertController* alert = CreateLastTabInSharedGroupAlert(
      /*is_owner=*/false, @"group_name", [[UIView alloc] init],
      /*can_cancel=*/false, nil, nil);

  EXPECT_NSEQ(l10n_util::GetNSString(
                  IDS_IOS_SHARED_TAB_GROUP_CONFIRMATION_KEEP_OR_LEAVE_MESSAGE),
              alert.message);
  ASSERT_EQ(2u, alert.actions.count);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_LEAVESHAREDGROUP),
              alert.actions[0].title);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_CONTENT_CONTEXT_KEEPSHAREDGROUP),
              alert.actions[1].title);
  EXPECT_EQ(UIAlertActionStyleCancel, alert.actions[1].style);

  // Actions with no block don't crash when tapped.
  TapAction(alert.actions[0]);
  TapAction(alert.actions[1]);
}

// Tests that the confirmation is an alert when there is no source view.
TEST_F(LastTabInSharedGroupAlertsTest, IsAlertWithoutSourceView) {
  UIAlertController* alert = CreateLastTabInSharedGroupAlert(
      /*is_owner=*/false, @"group_name", /*source_view=*/nil,
      /*can_cancel=*/true, nil, nil);

  EXPECT_EQ(UIAlertControllerStyleAlert, alert.preferredStyle);
}

// Tests the error alert shown when the role of the user is unknown.
TEST_F(LastTabInSharedGroupAlertsTest, ShowsErrorWhenRoleUnknown) {
  __block int acknowledged = 0;
  UIAlertController* alert = CreateSharedTabGroupUnknownRoleAlert(^{
    acknowledged++;
  });

  EXPECT_EQ(UIAlertControllerStyleAlert, alert.preferredStyle);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_SHARED_GROUP_ERROR_TITLE),
              alert.title);
  ASSERT_EQ(1u, alert.actions.count);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_APP_OK), alert.actions[0].title);

  ASSERT_EQ(0, acknowledged);
  TapAction(alert.actions[0]);
  EXPECT_EQ(1, acknowledged);
}

}  // namespace
