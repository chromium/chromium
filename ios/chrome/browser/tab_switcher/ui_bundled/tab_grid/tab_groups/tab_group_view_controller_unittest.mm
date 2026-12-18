// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_group_view_controller.h"

#import <UIKit/UIKit.h>

#import <algorithm>
#import <memory>
#import <optional>
#import <set>

#import "base/memory/weak_ptr.h"
#import "components/tab_groups/tab_group_color.h"
#import "components/tab_groups/tab_group_id.h"
#import "components/tab_groups/tab_group_visual_data.h"
#import "ios/chrome/browser/saved_tab_groups/ui/tab_group_removal_type.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_group.h"
#import "ios/chrome/browser/shared/public/commands/tab_groups_commands.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/tab_group_grid_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_group_removal_commands.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_groups_constants.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/web_state_id.h"
#import "testing/gtest/include/gtest/gtest.h"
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

// Tolerance when comparing laid-out coordinates, to absorb pixel rounding.
constexpr CGFloat kLayoutTolerance = 0.5;
// Horizontal margin between the safe area and the container in narrow layouts,
// and minimum margin when capping large layouts. Mirrors `kContainerMargin`.
constexpr CGFloat kContainerMargin = 12;
// Preferred width multiplier relative to the root view in non-narrow layouts.
// Mirrors `kContainerMultiplier`.
constexpr CGFloat kContainerMultiplier = 0.75;
// Width of an asymmetric horizontal safe area inset (e.g. vertical bar column).
constexpr CGFloat kColumnInset = 84;
// Symmetric horizontal safe area inset typical of a notched iPhone in
// landscape.
constexpr CGFloat kSymmetricLandscapeInset = 59;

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

  void TearDown() override {
    if (scoped_window_) {
      scoped_window_->Get().rootViewController = nil;
      scoped_window_.reset();
    }
    PlatformTest::TearDown();
  }

  // Hosts `view_controller_` in a key window and lays it out at `size` with the
  // given size classes and `additionalSafeAreaInsets`.
  void LayOutInWindow(CGSize size,
                      UIUserInterfaceSizeClass horizontal_size_class,
                      UIUserInterfaceSizeClass vertical_size_class,
                      UIEdgeInsets additional_insets) {
    if (!scoped_window_) {
      scoped_window_.emplace();
      scoped_window_->Get().rootViewController = view_controller_;
    }
    view_controller_.traitOverrides.horizontalSizeClass = horizontal_size_class;
    view_controller_.traitOverrides.verticalSizeClass = vertical_size_class;
    view_controller_.additionalSafeAreaInsets = additional_insets;
    UIView* view = view_controller_.view;
    view.frame = CGRectMake(0, 0, size.width, size.height);
    [view_controller_ updateTraitsIfNeeded];
    [view setNeedsLayout];
    [view layoutIfNeeded];
  }

  // Returns `subview`'s frame converted into `view_controller_.view`'s
  // coordinates.
  CGRect FrameInRootView(UIView* subview) {
    return [subview convertRect:subview.bounds toView:view_controller_.view];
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
    UIAction* action = chrome_test_util::FindActionWithTitle(
        menu_button.menu, l10n_util::GetNSString(message_id));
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
  std::optional<ScopedKeyWindow> scoped_window_;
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

// Tests that in a narrow layout, the container and top toolbar controls stay
// within the horizontal safe area whether the inset is on the right or left.
TEST_F(TabGroupViewControllerTest, NarrowLayoutStaysWithinHorizontalSafeArea) {
  LayOutInWindow(CGSizeMake(466, 678), UIUserInterfaceSizeClassCompact,
                 UIUserInterfaceSizeClassRegular,
                 UIEdgeInsetsMake(0, 0, 0, kColumnInset));
  UIView* root_view = view_controller_.view;
  ASSERT_GE(root_view.safeAreaInsets.right, kColumnInset);
  CGRect safe_area = root_view.safeAreaLayoutGuide.layoutFrame;
  CGRect grid_frame = FrameInRootView(view_controller_.gridViewController.view);
  EXPECT_NEAR(CGRectGetMinX(grid_frame),
              CGRectGetMinX(safe_area) + kContainerMargin, kLayoutTolerance);
  EXPECT_NEAR(CGRectGetMaxX(grid_frame),
              CGRectGetMaxX(safe_area) - kContainerMargin, kLayoutTolerance);

  UIButton* menu_button = MenuButton();
  UIButton* close_button = chrome_test_util::FindViewById<UIButton>(
      root_view, kTabGroupCloseButtonIdentifier);
  ASSERT_TRUE(menu_button);
  ASSERT_TRUE(close_button);
  EXPECT_LE(CGRectGetMaxX(FrameInRootView(menu_button)),
            CGRectGetMaxX(safe_area) + kLayoutTolerance);
  EXPECT_LE(CGRectGetMaxX(FrameInRootView(close_button)),
            CGRectGetMaxX(safe_area) + kLayoutTolerance);

  LayOutInWindow(CGSizeMake(466, 678), UIUserInterfaceSizeClassCompact,
                 UIUserInterfaceSizeClassRegular,
                 UIEdgeInsetsMake(0, kColumnInset, 0, 0));
  ASSERT_GE(root_view.safeAreaInsets.left, kColumnInset);
  safe_area = root_view.safeAreaLayoutGuide.layoutFrame;
  grid_frame = FrameInRootView(view_controller_.gridViewController.view);
  EXPECT_NEAR(CGRectGetMinX(grid_frame),
              CGRectGetMinX(safe_area) + kContainerMargin, kLayoutTolerance);
  EXPECT_NEAR(CGRectGetMaxX(grid_frame),
              CGRectGetMaxX(safe_area) - kContainerMargin, kLayoutTolerance);

  UILabel* title_label = chrome_test_util::FindViewById<UILabel>(
      root_view, kTabGroupViewTitleIdentifier);
  ASSERT_TRUE(title_label);
  EXPECT_GE(CGRectGetMinX(FrameInRootView(title_label)),
            CGRectGetMinX(safe_area) - kLayoutTolerance);
}

// Tests that in a non-narrow layout, the container keeps its proportional width
// relative to the full view (even with symmetric insets and a long title) and
// centers horizontally within the safe area.
TEST_F(TabGroupViewControllerTest,
       LargeLayoutCentersInSafeAreaAndPreservesPreferredWidth) {
  [view_controller_ setGroupTitle:[@"Very long tab group title "
                                      stringByPaddingToLength:200
                                                   withString:@"word "
                                              startingAtIndex:0]];

  LayOutInWindow(CGSizeMake(1000, 440), UIUserInterfaceSizeClassCompact,
                 UIUserInterfaceSizeClassCompact,
                 UIEdgeInsetsMake(0, kSymmetricLandscapeInset, 0,
                                  kSymmetricLandscapeInset));
  UIView* root_view = view_controller_.view;
  CGRect safe_area = root_view.safeAreaLayoutGuide.layoutFrame;
  CGFloat preferred_width =
      CGRectGetWidth(root_view.bounds) * kContainerMultiplier;
  ASSERT_LE(preferred_width, CGRectGetWidth(safe_area) - 2 * kContainerMargin);
  CGRect grid_frame = FrameInRootView(view_controller_.gridViewController.view);
  EXPECT_NEAR(CGRectGetWidth(grid_frame), preferred_width, kLayoutTolerance);
  EXPECT_NEAR(CGRectGetMidX(grid_frame), CGRectGetMidX(safe_area),
              kLayoutTolerance);

  LayOutInWindow(CGSizeMake(678, 466), UIUserInterfaceSizeClassCompact,
                 UIUserInterfaceSizeClassCompact,
                 UIEdgeInsetsMake(0, kColumnInset, 0, 0));
  ASSERT_GE(root_view.safeAreaInsets.left, kColumnInset);
  safe_area = root_view.safeAreaLayoutGuide.layoutFrame;
  preferred_width = CGRectGetWidth(root_view.bounds) * kContainerMultiplier;
  CGFloat expected_width = std::min(
      preferred_width, CGRectGetWidth(safe_area) - 2 * kContainerMargin);
  grid_frame = FrameInRootView(view_controller_.gridViewController.view);
  EXPECT_NEAR(CGRectGetWidth(grid_frame), expected_width, kLayoutTolerance);
  EXPECT_NEAR(CGRectGetMidX(grid_frame), CGRectGetMidX(safe_area),
              kLayoutTolerance);
}

// Tests that in a non-narrow layout whose safe area is narrower than the
// preferred proportional width, the container caps its width to the safe area.
TEST_F(TabGroupViewControllerTest, LargeLayoutCapsWidthToSafeArea) {
  LayOutInWindow(CGSizeMake(400, 300), UIUserInterfaceSizeClassCompact,
                 UIUserInterfaceSizeClassCompact,
                 UIEdgeInsetsMake(0, kColumnInset, 0, 0));
  UIView* root_view = view_controller_.view;
  CGRect safe_area = root_view.safeAreaLayoutGuide.layoutFrame;
  ASSERT_GT(CGRectGetWidth(root_view.bounds) * kContainerMultiplier,
            CGRectGetWidth(safe_area) - 2 * kContainerMargin);
  CGRect grid_frame = FrameInRootView(view_controller_.gridViewController.view);
  EXPECT_NEAR(CGRectGetMinX(grid_frame),
              CGRectGetMinX(safe_area) + kContainerMargin, kLayoutTolerance);
  EXPECT_NEAR(CGRectGetMaxX(grid_frame),
              CGRectGetMaxX(safe_area) - kContainerMargin, kLayoutTolerance);
}

}  // namespace
