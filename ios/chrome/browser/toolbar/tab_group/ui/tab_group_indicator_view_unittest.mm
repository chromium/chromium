// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/tab_group/ui/tab_group_indicator_view.h"

#import <UIKit/UIKit.h>

#import <optional>

#import "base/apple/foundation_util.h"
#import "components/tab_groups/tab_group_id.h"
#import "ios/chrome/browser/share_kit/model/sharing_state.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_height_delegate.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

using tab_groups::SharingState;

// Records the calls to the `TabGroupIndicatorView` delegates.
@interface FakeTabGroupIndicatorViewDelegate
    : NSObject <TabGroupIndicatorViewDelegate, ToolbarHeightDelegate>
@property(nonatomic, assign) int visibleUpdateCount;
@property(nonatomic, assign) int hiddenUpdateCount;
@property(nonatomic, assign) int heightChangeCount;
@end

@implementation FakeTabGroupIndicatorViewDelegate

- (void)tabGroupIndicatorViewVisibilityUpdated:(BOOL)visible {
  if (visible) {
    ++self.visibleUpdateCount;
  } else {
    ++self.hiddenUpdateCount;
  }
}

- (void)toolbarsHeightChanged {
  ++self.heightChangeCount;
}

- (void)secondaryToolbarMovedAboveKeyboard {
}

- (void)secondaryToolbarRemovedFromKeyboard {
}

- (void)adjustSecondaryToolbarForKeyboardHeight:(CGFloat)keyboardHeight
                                    isCollapsed:(BOOL)isCollapsed
                                       duration:(NSTimeInterval)duration
                                          curve:(UIViewAnimationCurve)curve {
}

@end

namespace {

// Returns the button presenting the menu of `view`, or nil if not found.
UIButton* MenuButton(UIView* view) {
  for (UIView* subview in view.subviews) {
    UIButton* button = base::apple::ObjCCast<UIButton>(subview);
    if (button.showsMenuAsPrimaryAction) {
      return button;
    }
  }
  return nil;
}

class TabGroupIndicatorViewTest : public PlatformTest {
 protected:
  TabGroupIndicatorViewTest()
      : view_([[TabGroupIndicatorView alloc] init]),
        delegate_([[FakeTabGroupIndicatorViewDelegate alloc] init]) {
    view_.delegate = delegate_;
    view_.toolbarHeightDelegate = delegate_;
  }

  TabGroupIndicatorView* view_;
  FakeTabGroupIndicatorViewDelegate* delegate_;
};

// Tests that the view starts hidden with its menu built.
TEST_F(TabGroupIndicatorViewTest, InitialState) {
  EXPECT_TRUE(view_.hidden);
  UIButton* menu_button = MenuButton(view_);
  ASSERT_NE(nil, menu_button);
  EXPECT_NE(nil, menu_button.menu);
}

// Tests that the view is shown once it is available and has a title, and that
// the delegates are notified only when the visibility changes.
TEST_F(TabGroupIndicatorViewTest, ShowsWhenAvailableWithTitle) {
  view_.available = YES;
  EXPECT_TRUE(view_.hidden);
  EXPECT_EQ(0, delegate_.visibleUpdateCount);

  [view_ setTabGroupTitle:@"Group" tabGroupColorPalette:nil];
  EXPECT_FALSE(view_.hidden);
  EXPECT_EQ(1, delegate_.visibleUpdateCount);
  EXPECT_EQ(1, delegate_.heightChangeCount);

  // Setting the same inputs again doesn't notify the delegates.
  view_.available = YES;
  [view_ setTabGroupTitle:@"Group" tabGroupColorPalette:nil];
  EXPECT_EQ(1, delegate_.visibleUpdateCount);
  EXPECT_EQ(1, delegate_.heightChangeCount);
  EXPECT_EQ(0, delegate_.hiddenUpdateCount);
}

// Tests that the view is hidden when its title is cleared.
TEST_F(TabGroupIndicatorViewTest, HidesWhenTitleCleared) {
  view_.available = YES;
  [view_ setTabGroupTitle:@"Group" tabGroupColorPalette:nil];
  ASSERT_FALSE(view_.hidden);

  [view_ setTabGroupTitle:nil tabGroupColorPalette:nil];
  EXPECT_TRUE(view_.hidden);
  EXPECT_EQ(1, delegate_.hiddenUpdateCount);
  EXPECT_EQ(2, delegate_.heightChangeCount);
}

// Tests that the view is hidden when it becomes unavailable.
TEST_F(TabGroupIndicatorViewTest, HidesWhenUnavailable) {
  view_.available = YES;
  [view_ setTabGroupTitle:@"Group" tabGroupColorPalette:nil];
  ASSERT_FALSE(view_.hidden);

  view_.available = NO;
  EXPECT_TRUE(view_.hidden);
  EXPECT_EQ(1, delegate_.hiddenUpdateCount);
  EXPECT_EQ(2, delegate_.heightChangeCount);
}

// Tests that the menu is rebuilt only when one of its inputs changes.
TEST_F(TabGroupIndicatorViewTest, RebuildsMenuOnlyWhenInputsChange) {
  UIButton* menu_button = MenuButton(view_);
  ASSERT_NE(nil, menu_button);
  UIMenu* menu = menu_button.menu;
  ASSERT_NE(nil, menu);

  // Unchanged inputs keep the same menu.
  [view_ setTabGroupID:std::nullopt];
  view_.displayedOnNTP = NO;
  view_.incognito = NO;
  [view_ setShareAvailable:NO];
  [view_ setSharingState:SharingState::kNotShared];
  EXPECT_EQ(menu, menu_button.menu);

  // Each changed input rebuilds the menu.
  [view_ setTabGroupID:tab_groups::TabGroupId::GenerateNew()];
  EXPECT_NE(menu, menu_button.menu);
  menu = menu_button.menu;

  view_.displayedOnNTP = YES;
  EXPECT_NE(menu, menu_button.menu);
  menu = menu_button.menu;

  view_.incognito = YES;
  EXPECT_NE(menu, menu_button.menu);
  menu = menu_button.menu;

  [view_ setShareAvailable:YES];
  EXPECT_NE(menu, menu_button.menu);
  menu = menu_button.menu;

  [view_ setSharingState:SharingState::kShared];
  EXPECT_NE(menu, menu_button.menu);
}

}  // namespace
