// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_group_view_controller.h"

#import <memory>
#import <optional>
#import <set>

#import "base/apple/foundation_util.h"
#import "base/memory/weak_ptr.h"
#import "components/tab_groups/tab_group_color.h"
#import "components/tab_groups/tab_group_id.h"
#import "components/tab_groups/tab_group_visual_data.h"
#import "ios/chrome/browser/saved_tab_groups/ui/tab_group_removal_type.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/public/commands/tab_groups_commands.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_group_removal_commands.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_groups_constants.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/web/public/web_state_id.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util_mac.h"

using tab_groups::SharingState;

// Fake TabGroupsCommands handler recording the tab group edition requests.
@interface FakeTabGroupEditionHandler : NSObject <TabGroupsCommands>

// Number of times the edition of a tab group has been requested.
@property(nonatomic, readonly) int editionRequestCount;

// Returns the group passed to the last edition request, or nullptr if it is no
// longer valid.
- (const TabGroup*)lastEditedGroup;

@end

@implementation FakeTabGroupEditionHandler {
  base::WeakPtr<const TabGroup> _lastEditedGroup;
}

- (const TabGroup*)lastEditedGroup {
  return _lastEditedGroup.get();
}

#pragma mark - TabGroupsCommands

- (void)showTabGroup:(const TabGroup*)tabGroup {
}

- (void)hideTabGroup {
}

- (void)showTabGroupCreationForTabs:
    (const std::set<web::WebStateID>&)identifiers {
}

- (void)showTabGroupCreationWithoutTabs {
}

- (void)hideTabGroupCreationAnimated:(BOOL)animated {
}

- (void)showTabGroupEditionForGroup:(base::WeakPtr<const TabGroup>)tabGroup {
  _editionRequestCount++;
  _lastEditedGroup = tabGroup;
}

- (void)showActiveTab {
}

- (void)showTabGridTabGroupSnackbarAfterClosingGroups:
    (int)numberOfClosedGroups {
}

- (void)showRecentActivityForGroup:(base::WeakPtr<const TabGroup>)tabGroup {
}

- (void)showManageForGroup:(base::WeakPtr<const TabGroup>)tabGroup {
}

- (void)showShareForGroup:(base::WeakPtr<const TabGroup>)tabGroup {
}

@end

// Fake TabGroupRemovalCommands handler recording the tab group removal
// requests.
@interface FakeTabGroupRemovalHandler : NSObject <TabGroupRemovalCommands>

// Number of times a tab group removal has been requested.
@property(nonatomic, readonly) int removalRequestCount;

// Action type of the last request, if any.
@property(nonatomic, readonly) std::optional<TabGroupRemovalType>
    lastRemovalType;

// Source view of the last request.
@property(nonatomic, readonly) UIView* lastSourceView;

// Group passed to the last request, or nullptr if it is no longer valid.
@property(nonatomic, readonly) const TabGroup* lastGroup;

@end

@implementation FakeTabGroupRemovalHandler {
  base::WeakPtr<const TabGroup> _lastGroup;
}

- (const TabGroup*)lastGroup {
  return _lastGroup.get();
}

#pragma mark - TabGroupRemovalCommands

- (void)requestTabGroupRemoval:(TabGroupRemovalType)removalType
                         group:(base::WeakPtr<const TabGroup>)group
                    sourceView:(UIView*)sourceView {
  _removalRequestCount++;
  _lastRemovalType = removalType;
  _lastGroup = group;
  _lastSourceView = sourceView;
}

@end

namespace {

// Returns the action titled `title` in `menu` or its submenus, or nil.
UIAction* FindActionWithTitle(UIMenu* menu, NSString* title) {
  for (UIMenuElement* element in menu.children) {
    if (UIMenu* submenu = base::apple::ObjCCast<UIMenu>(element)) {
      UIAction* match = FindActionWithTitle(submenu, title);
      if (match) {
        return match;
      }
      continue;
    }
    UIAction* action = base::apple::ObjCCast<UIAction>(element);
    if ([action.title isEqualToString:title]) {
      return action;
    }
  }
  return nil;
}

class TabGroupViewControllerTest : public PlatformTest {
 protected:
  TabGroupViewControllerTest()
      : tab_group_(std::make_unique<TabGroup>(
            tab_groups::TabGroupId::GenerateNew(),
            tab_groups::TabGroupVisualData(
                u"Group",
                tab_groups::TabGroupColorId::kGrey))),
        handler_([[FakeTabGroupEditionHandler alloc] init]),
        view_controller_([[TabGroupViewController alloc]
            initWithHandler:handler_
                  incognito:NO
                   tabGroup:tab_group_.get()]) {
    // The title is set by the mediator before the view loads in production.
    [view_controller_ setGroupTitle:@"Group"];
  }

  // Returns the overflow menu button of the loaded view.
  UIButton* MenuButton() {
    [view_controller_ loadViewIfNeeded];
    return chrome_test_util::FindViewById<UIButton>(
        view_controller_.view, kTabGroupOverflowMenuButtonIdentifier);
  }

  // Triggers the action of the overflow menu titled with the string
  // `message_id`.
  void TriggerMenuAction(int message_id) {
    UIButton* menu_button = MenuButton();
    ASSERT_TRUE(menu_button);
    UIAction* action = FindActionWithTitle(menu_button.menu,
                                           l10n_util::GetNSString(message_id));
    ASSERT_TRUE(action);
    [action performWithSender:nil target:nil];
  }

  // Expects a single request for `removal_type` on the displayed group, from
  // the overflow menu button.
  void ExpectSingleRequest(TabGroupRemovalType removal_type) {
    EXPECT_EQ(1, removal_handler_.removalRequestCount);
    EXPECT_EQ(removal_type, removal_handler_.lastRemovalType);
    EXPECT_EQ(tab_group_.get(), removal_handler_.lastGroup);
    EXPECT_NSEQ(MenuButton(), removal_handler_.lastSourceView);
  }

  std::unique_ptr<TabGroup> tab_group_;
  FakeTabGroupEditionHandler* handler_;
  FakeTabGroupRemovalHandler* removal_handler_ =
      [[FakeTabGroupRemovalHandler alloc] init];
  TabGroupViewController* view_controller_;
};

// Tests that tapping the title of the group requests its edition.
TEST_F(TabGroupViewControllerTest, TapTitleRequestsEdition) {
  ASSERT_EQ(0, handler_.editionRequestCount);
  ASSERT_EQ(nullptr, [handler_ lastEditedGroup]);

  [view_controller_ tabGroupHeaderDidTapTitle:nil];

  EXPECT_EQ(1, handler_.editionRequestCount);
  EXPECT_EQ(tab_group_.get(), [handler_ lastEditedGroup]);
}

// Tests that tapping the title after the group has been destroyed, while the
// view controller is still alive (e.g. during its dismissal animation), doesn't
// access the destroyed group.
TEST_F(TabGroupViewControllerTest, TapTitleAfterGroupDestruction) {
  tab_group_.reset();
  ASSERT_EQ(0, handler_.editionRequestCount);
  ASSERT_EQ(nullptr, [handler_ lastEditedGroup]);

  [view_controller_ tabGroupHeaderDidTapTitle:nil];

  EXPECT_EQ(1, handler_.editionRequestCount);
  EXPECT_EQ(nullptr, [handler_ lastEditedGroup]);
}

// Tests that the ungroup menu action requests the ungroup action from the group
// action handler.
TEST_F(TabGroupViewControllerTest, UngroupRequestsGroupAction) {
  view_controller_.tabGroupRemovalHandler = removal_handler_;

  TriggerMenuAction(IDS_IOS_CONTENT_CONTEXT_UNGROUP);

  ExpectSingleRequest(TabGroupRemovalType::kUngroup);
}

// Tests that the delete menu action requests the delete action from the group
// action handler.
TEST_F(TabGroupViewControllerTest, DeleteRequestsGroupAction) {
  view_controller_.tabGroupRemovalHandler = removal_handler_;

  TriggerMenuAction(IDS_IOS_CONTENT_CONTEXT_DELETEGROUP);

  ExpectSingleRequest(TabGroupRemovalType::kDelete);
}

// Tests that the leave menu action of a shared group requests the leave shared
// action from the group action handler.
TEST_F(TabGroupViewControllerTest, LeaveSharedRequestsGroupAction) {
  view_controller_.tabGroupRemovalHandler = removal_handler_;
  [view_controller_ loadViewIfNeeded];
  [view_controller_ setSharingState:SharingState::kShared];

  TriggerMenuAction(IDS_IOS_CONTENT_CONTEXT_LEAVESHAREDGROUP);

  ExpectSingleRequest(TabGroupRemovalType::kLeaveShared);
}

// Tests that the delete menu action of an owned shared group requests the
// delete shared action from the group action handler.
TEST_F(TabGroupViewControllerTest, DeleteSharedRequestsGroupAction) {
  view_controller_.tabGroupRemovalHandler = removal_handler_;
  [view_controller_ loadViewIfNeeded];
  [view_controller_ setSharingState:SharingState::kSharedAndOwned];

  TriggerMenuAction(IDS_IOS_CONTENT_CONTEXT_DELETESHAREDGROUP);

  ExpectSingleRequest(TabGroupRemovalType::kDeleteShared);
}

}  // namespace
