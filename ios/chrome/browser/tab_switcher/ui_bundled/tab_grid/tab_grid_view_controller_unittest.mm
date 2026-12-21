// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_view_controller.h"

#import <cmath>
#import <optional>

#import "base/apple/foundation_util.h"
#import "base/test/metrics/user_action_tester.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_test_passkey_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/elements/vertical_sidebar_view.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/browser/snapshots/model/snapshot_browser_agent.h"
#import "ios/chrome/browser/snapshots/model/snapshot_source_tab_helper.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_container_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/incognito/incognito_grid_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/regular/regular_grid_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/pinned_tabs/pinned_tabs_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/pinned_tabs/pinned_tabs_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_mutator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_bottom_toolbar.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_new_tab_button.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_page_control.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_top_toolbar.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_vertical_sidebar_view_controller.h"
#import "ios/chrome/test/app/uikit_test_util.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

@interface TabGridViewController (Testing)
@property(nonatomic, assign, getter=isScrollViewAnimatingContentOffset)
    BOOL scrollViewAnimatingContentOffset;
- (void)handleTraitChanges;
- (void)scrollViewWillBeginDragging:(UIScrollView*)scrollView;
- (void)scrollViewDidScroll:(UIScrollView*)scrollView;
- (void)scrollViewDidEndScrollingAnimation:(UIScrollView*)scrollView;
@end

namespace {

// Frame of the tab grid view on iPhone Duo folded, in portrait.
constexpr CGRect kFoldedViewFrame = {{0, 0}, {466, 678}};
// Frame of the vertical bar column on the right edge of `kFoldedViewFrame`.
constexpr CGRect kRightColumnFrame = {{382, 0}, {84, 678}};
// Frame of the vertical bar column on the left edge of `kFoldedViewFrame`.
constexpr CGRect kLeftColumnFrame = {{0, 0}, kRightColumnFrame.size};

// Lays `view` out at `kFoldedViewFrame`.
void LayOutFolded(UIView* view) {
  view.frame = kFoldedViewFrame;
  [view layoutIfNeeded];
}

// Changes the vertical bar column to `frame`, and lays `view` out for it.
void SetColumnFrame(ScopedVerticalBarColumnFrameForTesting& column_frame,
                    CGRect frame,
                    UIView* view) {
  column_frame.SetFrame(frame);
  [view setNeedsLayout];
  [view layoutIfNeeded];
}

// Returns the number of views with `identifier` in `view`'s hierarchy.
NSUInteger CountViews(UIView* view, NSString* identifier) {
  return chrome_test_util::FindViewsWithPredicate(
             view,
             ^BOOL(UIView* candidate) {
               return [candidate.accessibilityIdentifier
                   isEqualToString:identifier];
             })
      .count;
}

// Expects the tab grid toolbars to hold their buttons, the top toolbar the ones
// with `top_toolbar_identifiers`.
void ExpectToolbarButtons(UIView* top_toolbar,
                          UIView* bottom_toolbar,
                          NSArray<NSString*>* top_toolbar_identifiers) {
  for (NSString* identifier in top_toolbar_identifiers) {
    EXPECT_EQ(1u, CountViews(top_toolbar, identifier)) << identifier;
  }
  // Both the small and the large New Tab buttons have the identifier.
  EXPECT_EQ(2u, CountViews(bottom_toolbar, kTabGridNewTabButtonIdentifier));
  EXPECT_EQ(1u,
            CountViews(bottom_toolbar, kTabGridExitTabGridButtonIdentifier));
}

// Fake WebStateList delegate that attaches the required tab helper.
class TabGridFakeWebStateListDelegate : public FakeWebStateListDelegate {
 public:
  TabGridFakeWebStateListDelegate() {}
  ~TabGridFakeWebStateListDelegate() override {}

  // WebStateListDelegate implementation.
  void WillAddWebState(web::WebState* web_state) override {
    SnapshotTabHelper::CreateForWebState(web_state);
    SnapshotSourceTabHelper::CreateForWebState(web_state);
  }
};

class TabGridViewControllerTest : public PlatformTest,
                                  public ::testing::WithParamInterface<bool> {
 protected:
  TabGridViewControllerTest() {
    InitializeViewController(TabGridPageConfiguration::kAllPagesEnabled);

    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(
        profile_.get(), std::make_unique<TabGridFakeWebStateListDelegate>());
    SnapshotBrowserAgent::CreateForBrowser(browser_.get());
  }
  ~TabGridViewControllerTest() override {}

  void TearDown() override {
    if (scoped_key_window_) {
      scoped_key_window_->Get().rootViewController = nil;
      scoped_key_window_.reset();
    }
    PlatformTest::TearDown();
  }

  // Mounts `view_controller_` in a key window on `page` and lays it out.
  void MountViewControllerOnPage(TabGridPage page) {
    scoped_key_window_.emplace();
    UIWindow* window = scoped_key_window_->Get();
    window.rootViewController = view_controller_;
    UIView* view = view_controller_.view;
    [window layoutIfNeeded];
    [view layoutIfNeeded];

    [view_controller_ setCurrentPageAndPageControl:page animated:NO];
    [view_controller_ contentWillAppearAnimated:NO];
    [view layoutIfNeeded];
  }

  // Checks that `view_controller_` can perform the `action` with the given
  // `sender`.
  bool CanPerform(NSString* action, id sender) {
    return [view_controller_ canPerformAction:NSSelectorFromString(action)
                                   withSender:sender];
  }

  void InitializeViewController(TabGridPageConfiguration configuration) {
    view_controller_ =
        [[TabGridViewController alloc] initWithPageConfiguration:configuration];
    LayoutGuideCenter* layoutGuideCenter = [[LayoutGuideCenter alloc] init];
    view_controller_.layoutGuideCenter = layoutGuideCenter;
    view_controller_.topToolbar =
        [[TabGridTopToolbar alloc] initWithLayoutGuideCenter:layoutGuideCenter];
    view_controller_.bottomToolbar =
        [[TabGridBottomToolbar alloc] initWithFrame:CGRectZero];
    view_controller_.verticalSidebarViewController =
        [[TabGridVerticalSidebarViewController alloc] init];

    regular_grid_ = [[GridContainerViewController alloc] init];
    incognito_grid_ = [[GridContainerViewController alloc] init];
    third_panel_grid_ = [[GridContainerViewController alloc] init];
    view_controller_.incognitoGridContainerViewController = incognito_grid_;
    view_controller_.regularGridContainerViewController = regular_grid_;
    view_controller_.tabGroupsGridContainerViewController = third_panel_grid_;
    view_controller_.pinnedTabsViewController =
        [[PinnedTabsViewController alloc] init];

    tab_grid_state_ = [[TabGridState alloc] init];
    tab_grid_state_.tabGridVisible = YES;
    view_controller_.tabGridState = tab_grid_state_;

    view_controller_.mutator = mock_mutator_;
  }

  // Checks that `view_controller_` can perform the `action`. The sender is set
  // to nil when performing this check.
  bool CanPerform(NSString* action) { return CanPerform(action, nil); }

  void ExpectUMA(NSString* action, const std::string& user_action) {
    ASSERT_EQ(user_action_tester_.GetActionCount(user_action), 0);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Warc-performSelector-leaks"
    [view_controller_ performSelector:NSSelectorFromString(action)];
#pragma clang diagnostic pop
    EXPECT_EQ(user_action_tester_.GetActionCount(user_action), 1);
  }

  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  base::UserActionTester user_action_tester_;
  TabGridViewController* view_controller_;
  TabGridState* tab_grid_state_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  GridContainerViewController* regular_grid_;
  GridContainerViewController* incognito_grid_;
  GridContainerViewController* third_panel_grid_;
  std::optional<ScopedKeyWindow> scoped_key_window_;
  id mock_mutator_ = OCMProtocolMock(@protocol(TabGridMutator));
};

// Checks that TabGridViewController returns key commands.
TEST_F(TabGridViewControllerTest, ReturnsKeyCommands) {
  EXPECT_GT(view_controller_.keyCommands.count, 0u);
}

// Tests targetForAction resolves targets correctly for toolbar actions, VC
// actions, and unhandled actions.
TEST_F(TabGridViewControllerTest, TestTargetForAction) {
  id findTarget = [view_controller_ targetForAction:@selector(keyCommand_find)
                                         withSender:nil];
  EXPECT_EQ(findTarget, view_controller_.topToolbar);

  [view_controller_.topToolbar setCloseAllActionEnabled:YES];
  id closeAllTarget =
      [view_controller_ targetForAction:@selector(keyCommand_closeAll)
                             withSender:nil];
  EXPECT_EQ(closeAllTarget, view_controller_.topToolbar);

  id openTabTarget =
      [view_controller_ targetForAction:@selector(keyCommand_openNewRegularTab)
                             withSender:nil];
  EXPECT_EQ(openTabTarget, view_controller_);

  id unhandledTarget = [view_controller_ targetForAction:@selector(copy:)
                                              withSender:nil];
  EXPECT_EQ(unhandledTarget, nil);

  tab_grid_state_.tabGridVisible = NO;
  EXPECT_EQ([view_controller_ targetForAction:@selector(keyCommand_find)
                                   withSender:nil],
            nil);
  EXPECT_EQ([view_controller_ targetForAction:@selector(keyCommand_closeAll)
                                   withSender:nil],
            nil);
  EXPECT_EQ(
      [view_controller_ targetForAction:@selector(keyCommand_openNewRegularTab)
                             withSender:nil],
      nil);
}

// Checks whether TabGridViewController can perform the actions to open tabs.
TEST_F(TabGridViewControllerTest, CanPerform_OpenTabsActions) {
  NSArray<NSString*>* actions = @[
    @"keyCommand_openNewTab",
    @"keyCommand_openNewRegularTab",
    @"keyCommand_openNewIncognitoTab",
  ];

  [view_controller_ setCurrentPageAndPageControl:TabGridPageIncognitoTabs
                                        animated:NO];
  for (NSString* action in actions) {
    EXPECT_TRUE(CanPerform(action));
  }

  [view_controller_ setCurrentPageAndPageControl:TabGridPageRegularTabs
                                        animated:NO];
  for (NSString* action in actions) {
    EXPECT_TRUE(CanPerform(action));
  }

  [view_controller_ setCurrentPageAndPageControl:TabGridPageTabGroups
                                        animated:NO];
  for (NSString* action in actions) {
    EXPECT_FALSE(CanPerform(action));
  }

  [view_controller_ setCurrentPageAndPageControl:TabGridPageRegularTabs
                                        animated:NO];
  for (NSString* action in actions) {
    EXPECT_TRUE(CanPerform(action));
  }
}

// Checks that actions can't be performed when a modal is presented.
TEST_F(TabGridViewControllerTest, CantPerform_Actions_WhenModalPresented) {
  id mock_view_controller = OCMPartialMock(view_controller_);
  UIViewController* dummy_vc = [[UIViewController alloc] init];
  OCMStub([mock_view_controller presentedViewController]).andReturn(dummy_vc);

  EXPECT_FALSE(CanPerform(@"keyCommand_openNewTab"));
  EXPECT_FALSE(CanPerform(@"keyCommand_openNewRegularTab"));
  EXPECT_FALSE(CanPerform(@"keyCommand_openNewIncognitoTab"));
}

// Checks that opening regular tabs can't be performed when disabled.
TEST_F(TabGridViewControllerTest, CantPerform_OpenRegularTab_WhenDisabled) {
  InitializeViewController(TabGridPageConfiguration::kIncognitoPageOnly);

  EXPECT_FALSE(CanPerform(@"keyCommand_openNewRegularTab"));

  // Verify that incognito tabs can still be opened as a sanity check.
  EXPECT_TRUE(CanPerform(@"keyCommand_openNewIncognitoTab"));
}

// Checks that opening incognito tabs can't be performed when disabled.
TEST_F(TabGridViewControllerTest, CantPerform_OpenIncognitoTab_WhenDisabled) {
  InitializeViewController(TabGridPageConfiguration::kIncognitoPageDisabled);

  EXPECT_FALSE(CanPerform(@"keyCommand_openNewIncognitoTab"));

  // Verify that regular tabs can still be opened as a sanity check.
  EXPECT_TRUE(CanPerform(@"keyCommand_openNewRegularTab"));
}

// Checks that opening a tab on the current page can't be performed if the page
// is disabled.
TEST_F(TabGridViewControllerTest,
       CantPerform_OpenTab_OnCurrentPage_WhenDisabled) {
  InitializeViewController(TabGridPageConfiguration::kIncognitoPageDisabled);

  [view_controller_ setCurrentPageAndPageControl:TabGridPageIncognitoTabs
                                        animated:NO];

  EXPECT_FALSE(CanPerform(@"keyCommand_openNewTab"));
}

// Checks that TabGridViewController implements the following actions.
TEST_F(TabGridViewControllerTest, ImplementsActions) {
  // Load the view.
  std::ignore = view_controller_.view;

  [view_controller_ keyCommand_openNewTab];
  [view_controller_ keyCommand_openNewRegularTab];
  [view_controller_ keyCommand_openNewIncognitoTab];

  OCMStub([mock_mutator_ pageChanged:TabGridPageIncognitoTabs
                         interaction:TabSwitcherPageChangeInteraction::kNone]);
  [view_controller_ keyCommand_select1];
  EXPECT_OCMOCK_VERIFY(mock_mutator_);
  EXPECT_EQ(TabGridPageIncognitoTabs, view_controller_.currentPage);

  OCMStub([mock_mutator_ pageChanged:TabGridPageRegularTabs
                         interaction:TabSwitcherPageChangeInteraction::kNone]);
  [view_controller_ keyCommand_select2];
  EXPECT_OCMOCK_VERIFY(mock_mutator_);
  EXPECT_EQ(TabGridPageRegularTabs, view_controller_.currentPage);

  OCMStub([mock_mutator_ pageChanged:TabGridPageTabGroups
                         interaction:TabSwitcherPageChangeInteraction::kNone]);
  [view_controller_ keyCommand_select3];
  EXPECT_OCMOCK_VERIFY(mock_mutator_);
  EXPECT_EQ(TabGridPageTabGroups, view_controller_.currentPage);
}

// Checks that metrics are correctly reported.
TEST_F(TabGridViewControllerTest, Metrics) {
  // Load the view.
  std::ignore = view_controller_.view;
  ExpectUMA(@"keyCommand_openNewTab", "MobileKeyCommandOpenNewTab");
  ExpectUMA(@"keyCommand_openNewRegularTab",
            "MobileKeyCommandOpenNewRegularTab");
  ExpectUMA(@"keyCommand_openNewIncognitoTab",
            "MobileKeyCommandOpenNewIncognitoTab");
}

// Tests that `topToolbar` search bar is unfocused and search mode is quit on
// `contentWillDisappear`.
TEST_F(TabGridViewControllerTest, UnfocusesSearchBarOnDisappear) {
  // Load the view.
  std::ignore = view_controller_.view;
  [view_controller_ setMode:TabGridMode::kSearch];
  id mock_top_toolbar = OCMPartialMock(view_controller_.topToolbar);

  OCMExpect([mock_top_toolbar unfocusSearchBar]);
  OCMExpect([mock_mutator_ quitSearchMode]);

  [view_controller_ contentWillDisappearAnimated:NO];

  EXPECT_OCMOCK_VERIFY(mock_top_toolbar);
  EXPECT_OCMOCK_VERIFY(mock_mutator_);
  [mock_top_toolbar stopMocking];
}

// Tests that `topToolbar` search bar is unfocused and search mode is quit on
// page change.
TEST_F(TabGridViewControllerTest, UnfocusesSearchBarOnTransitionToTabGroups) {
  // Load the view.
  std::ignore = view_controller_.view;
  [view_controller_ setMode:TabGridMode::kSearch];
  id mock_top_toolbar = OCMPartialMock(view_controller_.topToolbar);

  OCMExpect([mock_top_toolbar unfocusSearchBar]);
  OCMExpect([mock_mutator_ quitSearchMode]);

  [view_controller_ setCurrentPageAndPageControl:TabGridPageTabGroups
                                        animated:NO];

  EXPECT_OCMOCK_VERIFY(mock_top_toolbar);
  EXPECT_OCMOCK_VERIFY(mock_mutator_);
  [mock_top_toolbar stopMocking];
}

// Tests that grid view insets account for the App Bar in landscape.
TEST_F(TabGridViewControllerTest, InsetsAccountForAppBarInLandscape) {
  InitializeViewController(TabGridPageConfiguration::kAllPagesEnabled);

  // Load the view.
  std::ignore = view_controller_.view;

  IncognitoGridViewController* incognito_grid =
      [[IncognitoGridViewController alloc] init];
  view_controller_.incognitoTabsViewController = incognito_grid;

  __block AppBarPosition current_app_bar_position = AppBarPosition::kRight;
  id mock_layout_state = OCMClassMock([SceneLayoutState class]);
  OCMStub([mock_layout_state appBarPosition]).andDo(^(NSInvocation* inv) {
    [inv setReturnValue:&current_app_bar_position];
  });
  view_controller_.layoutState = mock_layout_state;
  EXPECT_GE(incognito_grid.contentInsets.right, AppBarHeightLandscape());

  // Simulate App Bar position change to kRight.
  current_app_bar_position = AppBarPosition::kRight;
  [static_cast<id<SceneLayoutStateObserver>>(view_controller_)
                  layoutState:mock_layout_state
      didChangeAppBarPosition:AppBarPosition::kRight];

  UIEdgeInsets insets = incognito_grid.contentInsets;
  EXPECT_GE(insets.right, AppBarHeightLandscape());

  // Simulate App Bar position change to kLeft.
  current_app_bar_position = AppBarPosition::kLeft;
  [static_cast<id<SceneLayoutStateObserver>>(view_controller_)
                  layoutState:mock_layout_state
      didChangeAppBarPosition:AppBarPosition::kLeft];

  insets = incognito_grid.contentInsets;
  EXPECT_GE(insets.left, AppBarHeightLandscape());
}

// Tests that the grids get the scroll view's left and right safe area insets,
// without the App Bar that `contentInsets` accounts for.
TEST_F(TabGridViewControllerTest, SafeAreaHorizontalInsetsExcludeAppBar) {
  IncognitoGridViewController* incognito_grid =
      [[IncognitoGridViewController alloc] init];
  view_controller_.incognitoTabsViewController = incognito_grid;
  // `layoutState` is weak, so the test keeps it.
  SceneLayoutState* layout_state = [[SceneLayoutState alloc] init];
  view_controller_.layoutState = layout_state;
  [layout_state setAppBarPosition:AppBarPosition::kRight
                          passKey:layout_state::LayoutStateTestPassKeyFactory::
                                      CreateSceneKey()];
  MountViewControllerOnPage(TabGridPageIncognitoTabs);

  const CGFloat column_width = CGRectGetWidth(kRightColumnFrame);
  view_controller_.additionalSafeAreaInsets =
      UIEdgeInsetsMake(0, 0, 0, column_width);
  UIView* view = view_controller_.view;
  [view setNeedsLayout];
  [view layoutIfNeeded];

  const UIEdgeInsets safe_area = view.safeAreaInsets;
  ASSERT_GE(safe_area.right, column_width);
  EXPECT_EQ(incognito_grid.safeAreaHorizontalInsets.left, safe_area.left);
  EXPECT_EQ(incognito_grid.safeAreaHorizontalInsets.right, safe_area.right);
  EXPECT_EQ(incognito_grid.contentInsets.right,
            safe_area.right + AppBarHeightLandscape());
}

// Tests that grid view bottom insets account for the App Bar in portrait.
TEST_F(TabGridViewControllerTest, InsetsAccountForAppBarInPortrait) {
  InitializeViewController(TabGridPageConfiguration::kAllPagesEnabled);
  std::ignore = view_controller_.view;

  IncognitoGridViewController* incognito_grid =
      [[IncognitoGridViewController alloc] init];
  view_controller_.incognitoTabsViewController = incognito_grid;

  SceneLayoutState* layout_state = [[SceneLayoutState alloc] init];
  view_controller_.layoutState = layout_state;
  [layout_state setAppBarPosition:AppBarPosition::kBottom
                          passKey:layout_state::LayoutStateTestPassKeyFactory::
                                      CreateSceneKey()];
  EXPECT_EQ(incognito_grid.contentInsets.bottom, AppBarHeightPortrait());

  view_controller_.bottomToolbar.mode = TabGridMode::kSelection;
  [view_controller_ setMode:TabGridMode::kSelection];
  [view_controller_.view layoutIfNeeded];
  CGFloat bottom_toolbar_height =
      view_controller_.bottomToolbar.intrinsicContentSize.height;
  EXPECT_GT(bottom_toolbar_height, 0);
  EXPECT_EQ(incognito_grid.contentInsets.bottom,
            AppBarHeightPortrait() + bottom_toolbar_height);
}

// Tests that the bottom toolbar, pinned tabs, and grid insets account for the
// bottom App Bar without adding a tracking layout guide, including when
// `layoutState` is assigned before `viewDidLoad` and when App Bar position
// changes.
TEST_F(TabGridViewControllerTest, BottomToolbarClearsAppBarWithoutLayoutGuide) {
  InitializeViewController(TabGridPageConfiguration::kAllPagesEnabled);

  // Assign and mutate `layoutState` before loading the view (matching
  // `TabGridCoordinator -start`) to verify pre-viewDidLoad observers don't
  // crash and initial constraints pick up the current App Bar position.
  SceneLayoutState* layout_state = [[SceneLayoutState alloc] init];
  view_controller_.layoutState = layout_state;
  [layout_state setAppBarPosition:AppBarPosition::kBottom
                          passKey:layout_state::LayoutStateTestPassKeyFactory::
                                      CreateSceneKey()];
  EXPECT_FALSE(view_controller_.isViewLoaded);

  UIView* root_view = view_controller_.view;
  IncognitoGridViewController* incognito_grid =
      [[IncognitoGridViewController alloc] init];
  view_controller_.incognitoTabsViewController = incognito_grid;
  for (UILayoutGuide* guide in root_view.layoutGuides) {
    EXPECT_FALSE([guide isKindOfClass:[FrameLayoutGuide class]]);
  }

  auto find_bottom_constraint = ^NSLayoutConstraint*(UIView* item) {
    for (NSLayoutConstraint* constraint in root_view.constraints) {
      if (constraint.firstItem == item &&
          constraint.firstAttribute == NSLayoutAttributeBottom &&
          constraint.active) {
        return constraint;
      }
    }
    return nil;
  };

  NSLayoutConstraint* bottom_constraint =
      find_bottom_constraint(view_controller_.bottomToolbar);
  ASSERT_NE(nil, bottom_constraint);
  EXPECT_EQ(root_view, bottom_constraint.secondItem);

  const CGFloat full_height = AppBarHeightPortrait();
  EXPECT_EQ(-full_height, bottom_constraint.constant);
  [root_view setNeedsLayout];
  [root_view layoutIfNeeded];
  EXPECT_EQ(full_height, incognito_grid.contentInsets.bottom);

  const BOOL pinned_tabs_enabled = IsPinnedTabsEnabled();
  UIView* pinned_view = pinned_tabs_enabled
                            ? view_controller_.pinnedTabsViewController.view
                            : nil;
  if (pinned_tabs_enabled) {
    view_controller_.bottomToolbar.hidden = YES;
    [root_view setNeedsLayout];
    [root_view layoutIfNeeded];

    NSLayoutConstraint* pinned_constraint = find_bottom_constraint(pinned_view);
    ASSERT_NE(nil, pinned_constraint);
    EXPECT_EQ(root_view, pinned_constraint.secondItem);
    EXPECT_EQ(-(kPinnedViewBottomPadding + full_height),
              pinned_constraint.constant);
  }

  [layout_state setAppBarPosition:AppBarPosition::kLeft
                          passKey:layout_state::LayoutStateTestPassKeyFactory::
                                      CreateSceneKey()];
  EXPECT_EQ(0, bottom_constraint.constant);

  if (pinned_tabs_enabled) {
    NSLayoutConstraint* pinned_constraint = find_bottom_constraint(pinned_view);
    ASSERT_NE(nil, pinned_constraint);
    EXPECT_EQ(root_view.safeAreaLayoutGuide, pinned_constraint.secondItem);
    EXPECT_EQ(-kPinnedViewBottomPadding, pinned_constraint.constant);

    // Showing the bottom toolbar re-anchors pinned tabs to the toolbar top.
    view_controller_.bottomToolbar.hidden = NO;
    [root_view setNeedsLayout];
    [root_view layoutIfNeeded];
    pinned_constraint = find_bottom_constraint(pinned_view);
    ASSERT_NE(nil, pinned_constraint);
    EXPECT_EQ(view_controller_.bottomToolbar, pinned_constraint.secondItem);
    EXPECT_EQ(-kPinnedViewBottomPadding, pinned_constraint.constant);
  }
}

// Tests that `accessibilityElements` is reset to nil when inactive tabs are
// visible so VoiceOver can navigate the inactive tabs view.
TEST_F(TabGridViewControllerTest, AccessibilityElementsWithInactiveTabs) {
  std::ignore = view_controller_.view;
  [view_controller_ contentWillAppearAnimated:NO];
  EXPECT_NE(view_controller_.view.accessibilityElements, nil);

  tab_grid_state_.inactiveTabsVisible = YES;
  EXPECT_EQ(view_controller_.view.accessibilityElements, nil);

  tab_grid_state_.inactiveTabsVisible = NO;
  EXPECT_NE(view_controller_.view.accessibilityElements, nil);
}

// Tests that Incognito tab creation and closing shortcuts are blocked while the
// Incognito grid requires authentication, while regular tab shortcuts remain
// available.
TEST_F(TabGridViewControllerTest,
       CantPerformIncognitoShortcutsWhenAuthenticationRequired) {
  IncognitoGridViewController* incognito_grid =
      [[IncognitoGridViewController alloc] init];
  id mock_incognito_grid = OCMPartialMock(incognito_grid);
  OCMStub([mock_incognito_grid isGridEmpty]).andReturn(NO);
  incognito_grid.contentNeedsAuthentication = YES;
  view_controller_.incognitoTabsViewController = incognito_grid;

  [view_controller_ setActivePageFromPage:TabGridPageIncognitoTabs
                                 behavior:TabGridScrollBehaviorNone];
  [view_controller_ setCurrentPageAndPageControl:TabGridPageIncognitoTabs
                                        animated:NO];
  EXPECT_FALSE(CanPerform(@"keyCommand_openNewTab"));
  EXPECT_FALSE(CanPerform(@"keyCommand_openNewIncognitoTab"));
  EXPECT_FALSE(CanPerform(@"keyCommand_closeTab"));
  EXPECT_TRUE(CanPerform(@"keyCommand_openNewRegularTab"));

  // Switching to the Regular panel while the Incognito tab remains active must
  // still block Incognito tab creation and closing the locked Incognito tab.
  [view_controller_ setCurrentPageAndPageControl:TabGridPageRegularTabs
                                        animated:NO];
  EXPECT_FALSE(CanPerform(@"keyCommand_openNewIncognitoTab"));
  EXPECT_FALSE(CanPerform(@"keyCommand_closeTab"));
  EXPECT_TRUE(CanPerform(@"keyCommand_openNewTab"));
  EXPECT_TRUE(CanPerform(@"keyCommand_openNewRegularTab"));

  // Unlocking Incognito re-enables the Incognito shortcuts.
  incognito_grid.contentNeedsAuthentication = NO;
  [view_controller_ setCurrentPageAndPageControl:TabGridPageIncognitoTabs
                                        animated:NO];
  EXPECT_TRUE(CanPerform(@"keyCommand_openNewTab"));
  EXPECT_TRUE(CanPerform(@"keyCommand_openNewIncognitoTab"));
  EXPECT_TRUE(CanPerform(@"keyCommand_closeTab"));

  [mock_incognito_grid stopMocking];
}

// Tests that `handleTraitChanges` only runs on size-class changes and ignores
// unrelated trait changes such as `UITraitUserInterfaceStyle`.
TEST_F(TabGridViewControllerTest, OnlySizeClassChangesTriggerTraitUpdates) {
  ScopedKeyWindow scoped_key_window;
  UIWindow* window = scoped_key_window.Get();
  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  window.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;
  window.overrideUserInterfaceStyle = UIUserInterfaceStyleLight;
  window.rootViewController = view_controller_;
  [window layoutIfNeeded];
  [window updateTraitsIfNeeded];
  [view_controller_.view updateTraitsIfNeeded];

  id mock_vc = OCMPartialMock(view_controller_);
  __block int trait_change_count = 0;
  OCMStub([mock_vc handleTraitChanges]).andDo(^(NSInvocation*) {
    ++trait_change_count;
  });

  window.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  [window updateTraitsIfNeeded];
  [view_controller_.view updateTraitsIfNeeded];
  EXPECT_EQ(0, trait_change_count);

  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassRegular;
  [window updateTraitsIfNeeded];
  [view_controller_.view updateTraitsIfNeeded];
  EXPECT_EQ(1, trait_change_count);

  [mock_vc stopMocking];
  window.rootViewController = nil;
}

// Tests that while the vertical bar column is active (iPhone Duo folded), the
// tab grid hosts its vertical sidebar with the toolbars' buttons over the
// column, hides the top toolbar in normal mode only and floats the page
// control, and that it undoes all of it once the column goes away, leaving the
// toolbars' buttons in place throughout.
TEST_F(TabGridViewControllerTest, VerticalSidebarFollowsColumn) {
  CGRect column = kRightColumnFrame;
  ScopedVerticalBarColumnFrameForTesting column_frame(column);
  UIView* view = view_controller_.view;
  TabGridTopToolbar* top_toolbar = view_controller_.topToolbar;
  TabGridBottomToolbar* bottom_toolbar = view_controller_.bottomToolbar;
  TabGridVerticalSidebarViewController* sidebar_view_controller =
      view_controller_.verticalSidebarViewController;
  // Only loaded once the column is active.
  EXPECT_FALSE(sidebar_view_controller.viewLoaded);
  NSArray<NSString*>* top_toolbar_identifiers =
      @[ kTabGridSearchButtonIdentifier, kTabGridOverflowMenuButtonIdentifier ];
  NSArray<NSString*>* bottom_toolbar_identifiers =
      @[ kTabGridNewTabButtonIdentifier, kTabGridExitTabGridButtonIdentifier ];
  ExpectToolbarButtons(top_toolbar, bottom_toolbar, top_toolbar_identifiers);
  LayOutFolded(view);

  EXPECT_EQ(view_controller_, sidebar_view_controller.parentViewController);
  VerticalSidebarView* sidebar = base::apple::ObjCCast<VerticalSidebarView>(
      chrome_test_util::FindViewById(view, kTabGridVerticalSidebarIdentifier));
  ASSERT_NE(sidebar, nil);
  EXPECT_EQ(sidebar_view_controller.view, sidebar);
  EXPECT_FALSE(sidebar.hidden);
  EXPECT_TRUE(CGRectEqualToRect(column, sidebar.frame));
  EXPECT_EQ(UIRectEdgeRight, sidebar.outerEdge);
  // The sidebar has its own instance of each of the toolbars' buttons.
  for (NSString* identifier in [top_toolbar_identifiers
           arrayByAddingObjectsFromArray:bottom_toolbar_identifiers]) {
    EXPECT_EQ(1u, CountViews(sidebar, identifier)) << identifier;
  }
  EXPECT_TRUE(bottom_toolbar.verticalSidebarActive);
  EXPECT_TRUE(bottom_toolbar.hidden);
  EXPECT_TRUE(top_toolbar.hidden);
  ExpectToolbarButtons(top_toolbar, bottom_toolbar, top_toolbar_identifiers);
  UIView* page_control_container = chrome_test_util::FindViewById(
      view, kTabGridFloatingPageControlIdentifier);
  ASSERT_NE(page_control_container, nil);
  EXPECT_FALSE(page_control_container.hidden);

  // Search mode uses the top toolbar for its search bar, and drops Search
  // and the overflow menu from the sidebar, like from the toolbar. The
  // toolbars and the sidebar get the mode from their mediator.
  [view_controller_ setMode:TabGridMode::kSearch];
  top_toolbar.mode = TabGridMode::kSearch;
  bottom_toolbar.mode = TabGridMode::kSearch;
  sidebar_view_controller.mode = TabGridMode::kSearch;
  EXPECT_FALSE(top_toolbar.hidden);
  EXPECT_TRUE(page_control_container.hidden);
  for (NSString* identifier in top_toolbar_identifiers) {
    EXPECT_EQ(0u, CountViews(sidebar, identifier)) << identifier;
  }
  // Like the toolbars, no New Tab in search mode.
  EXPECT_EQ(0u, CountViews(sidebar, kTabGridNewTabButtonIdentifier));
  EXPECT_EQ(1u, CountViews(sidebar, kTabGridExitTabGridButtonIdentifier));
  [view_controller_ setMode:TabGridMode::kNormal];
  top_toolbar.mode = TabGridMode::kNormal;
  bottom_toolbar.mode = TabGridMode::kNormal;
  sidebar_view_controller.mode = TabGridMode::kNormal;
  EXPECT_TRUE(top_toolbar.hidden);
  for (NSString* identifier in top_toolbar_identifiers) {
    EXPECT_EQ(1u, CountViews(sidebar, identifier)) << identifier;
  }

  // The sidebar follows the column to the left edge (rotated the other way).
  column = kLeftColumnFrame;
  SetColumnFrame(column_frame, column, view);
  EXPECT_TRUE(CGRectEqualToRect(column, sidebar.frame));
  EXPECT_EQ(UIRectEdgeLeft, sidebar.outerEdge);
  EXPECT_EQ(
      UIViewAutoresizingFlexibleHeight | UIViewAutoresizingFlexibleRightMargin,
      sidebar.autoresizingMask);

  // The column goes away as the layout unfolds. While folded, the sidebar
  // would stay without it.
  view_controller_.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassRegular;
  [view_controller_ updateTraitsIfNeeded];
  SetColumnFrame(column_frame, CGRectNull, view);
  EXPECT_TRUE(sidebar.hidden);
  // Kept hosted, hidden, for the next time the column is active.
  EXPECT_EQ(view_controller_, sidebar_view_controller.parentViewController);
  EXPECT_FALSE(bottom_toolbar.verticalSidebarActive);
  EXPECT_FALSE(top_toolbar.hidden);
  EXPECT_TRUE(page_control_container.hidden);
  EXPECT_TRUE([top_toolbar.pageControl isDescendantOfView:top_toolbar]);
  ExpectToolbarButtons(top_toolbar, bottom_toolbar, top_toolbar_identifiers);
}

// Tests that the vertical sidebar only switches once size transitions end, and
// right away when there is no transition coordinator to end it.
TEST_F(TabGridViewControllerTest, VerticalSidebarWaitsForSizeTransitions) {
  // Unfolded, so that the sidebar doesn't stay without the column.
  view_controller_.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassRegular;
  ScopedVerticalBarColumnFrameForTesting column_frame;
  UIView* view = view_controller_.view;
  LayOutFolded(view);
  TabGridBottomToolbar* bottom_toolbar = view_controller_.bottomToolbar;
  ASSERT_FALSE(bottom_toolbar.verticalSidebarActive);

  // Nothing enforces a non-nil `coordinator` at runtime.
  id<UIViewControllerTransitionCoordinator> no_coordinator = nil;
  [view_controller_ viewWillTransitionToSize:view.bounds.size
                   withTransitionCoordinator:no_coordinator];
  SetColumnFrame(column_frame, kRightColumnFrame, view);
  EXPECT_TRUE(bottom_toolbar.verticalSidebarActive);

  __block void (^completion)(id<UIViewControllerTransitionCoordinatorContext>) =
      nil;
  id<UIViewControllerTransitionCoordinator> coordinator =
      OCMProtocolMock(@protocol(UIViewControllerTransitionCoordinator));
  OCMStub([coordinator
      animateAlongsideTransition:[OCMArg any]
                      completion:[OCMArg checkWithBlock:^BOOL(id block) {
                        completion = block;
                        return YES;
                      }]]);
  [view_controller_ viewWillTransitionToSize:view.bounds.size
                   withTransitionCoordinator:coordinator];
  SetColumnFrame(column_frame, CGRectNull, view);
  EXPECT_TRUE(bottom_toolbar.verticalSidebarActive);
  ASSERT_TRUE(completion);
  completion(nil);
  EXPECT_FALSE(bottom_toolbar.verticalSidebarActive);
}

// Tests that outside of a foreground active scene, while the layout stays
// folded, the vertical sidebar stays when the column goes away, and that it
// goes away once the layout unfolds. The view isn't in a window here, like
// when UIKit lays it out in a separate window to take a snapshot.
TEST_F(TabGridViewControllerTest,
       VerticalSidebarStaysWhileFoldedWithoutColumn) {
  ScopedDuoVerticalBarSupportedForTesting duo_supported;
  view_controller_.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassCompact;
  ScopedVerticalBarColumnFrameForTesting column_frame(kRightColumnFrame);
  UIView* view = view_controller_.view;
  LayOutFolded(view);
  TabGridBottomToolbar* bottom_toolbar = view_controller_.bottomToolbar;
  ASSERT_TRUE(bottom_toolbar.verticalSidebarActive);

  SetColumnFrame(column_frame, CGRectNull, view);
  EXPECT_TRUE(bottom_toolbar.verticalSidebarActive);

  view_controller_.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassRegular;
  [view_controller_ updateTraitsIfNeeded];
  [view layoutIfNeeded];
  EXPECT_FALSE(bottom_toolbar.verticalSidebarActive);
}

// Tests that in a foreground active scene, the vertical sidebar goes away with
// the column even while the layout stays folded, so it doesn't cover the grid.
TEST_F(TabGridViewControllerTest,
       VerticalSidebarFollowsColumnWhileFoldedInForegroundScene) {
  ScopedDuoVerticalBarSupportedForTesting duo_supported;
  ScopedKeyWindow scoped_key_window;
  id mock_scene = OCMPartialMock(scoped_key_window.GetScene());
  OCMStub([mock_scene activationState])
      .andReturn(UISceneActivationStateForegroundActive);
  UIWindow* window = scoped_key_window.Get();
  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  ScopedVerticalBarColumnFrameForTesting column_frame(kRightColumnFrame);
  window.rootViewController = view_controller_;
  UIView* view = view_controller_.view;
  [window layoutIfNeeded];
  TabGridBottomToolbar* bottom_toolbar = view_controller_.bottomToolbar;
  ASSERT_TRUE(bottom_toolbar.verticalSidebarActive);

  SetColumnFrame(column_frame, CGRectNull, view);
  EXPECT_FALSE(bottom_toolbar.verticalSidebarActive);

  window.rootViewController = nil;
  [mock_scene stopMocking];
}

// Tests that once its scene is foreground active again, the vertical sidebar
// goes away if the column went away while the scene wasn't.
TEST_F(TabGridViewControllerTest,
       VerticalSidebarFollowsColumnOnceSceneActivates) {
  ScopedDuoVerticalBarSupportedForTesting duo_supported;
  ScopedKeyWindow scoped_key_window;
  UIWindow* window = scoped_key_window.Get();
  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  ScopedVerticalBarColumnFrameForTesting column_frame(kRightColumnFrame);
  __block UISceneActivationState activation_state =
      UISceneActivationStateForegroundInactive;
  id mock_scene = OCMPartialMock(scoped_key_window.GetScene());
  OCMStub([mock_scene activationState]).andDo(^(NSInvocation* invocation) {
    [invocation setReturnValue:&activation_state];
  });
  window.rootViewController = view_controller_;
  UIView* view = view_controller_.view;
  [window layoutIfNeeded];
  TabGridBottomToolbar* bottom_toolbar = view_controller_.bottomToolbar;
  ASSERT_TRUE(bottom_toolbar.verticalSidebarActive);

  SetColumnFrame(column_frame, CGRectNull, view);
  EXPECT_TRUE(bottom_toolbar.verticalSidebarActive);

  activation_state = UISceneActivationStateForegroundActive;
  [NSNotificationCenter.defaultCenter
      postNotificationName:UISceneDidActivateNotification
                    object:scoped_key_window.GetScene()];
  [view layoutIfNeeded];
  EXPECT_FALSE(bottom_toolbar.verticalSidebarActive);

  window.rootViewController = nil;
  [mock_scene stopMocking];
}

// Tests that rapidly tapping back to the starting page mid-animation still
// notifies the mutator so toolbar button styling does not stay stuck on the
// intermediate page.
TEST_F(TabGridViewControllerTest, RapidPageControlTapBackNotifiesMutator) {
  MountViewControllerOnPage(TabGridPageRegularTabs);

  id strict_mutator = OCMStrictProtocolMock(@protocol(TabGridMutator));
  view_controller_.mutator = strict_mutator;

  OCMExpect([strict_mutator
      pageChanged:TabGridPageIncognitoTabs
      interaction:TabSwitcherPageChangeInteraction::kControlTap]);
  OCMExpect([strict_mutator
      pageChanged:TabGridPageRegularTabs
      interaction:TabSwitcherPageChangeInteraction::kControlTap]);

  TabGridPageControl* page_control = view_controller_.topToolbar.pageControl;
  [page_control setSelectedPage:TabGridPageIncognitoTabs animated:NO];
  [view_controller_ pageControlChangedPageByTap:page_control];

  // Still mid-animation: `currentPage` has not updated yet, but tapping back
  // must still notify the mutator and clear the in-flight animation state.
  ASSERT_EQ(view_controller_.currentPage, TabGridPageRegularTabs);
  ASSERT_TRUE(view_controller_.scrollViewAnimatingContentOffset);

  [page_control setSelectedPage:TabGridPageRegularTabs animated:NO];
  [view_controller_ pageControlChangedPageByTap:page_control];

  EXPECT_OCMOCK_VERIFY(strict_mutator);
  EXPECT_EQ(view_controller_.currentPage, TabGridPageRegularTabs);
  EXPECT_FALSE(view_controller_.scrollViewAnimatingContentOffset);
}

// Tests that rapidly dragging the page control back to the starting page
// mid-animation still notifies the mutator.
TEST_F(TabGridViewControllerTest, RapidPageControlDragBackNotifiesMutator) {
  MountViewControllerOnPage(TabGridPageIncognitoTabs);

  id strict_mutator = OCMStrictProtocolMock(@protocol(TabGridMutator));
  view_controller_.mutator = strict_mutator;

  OCMExpect([strict_mutator
      pageChanged:TabGridPageRegularTabs
      interaction:TabSwitcherPageChangeInteraction::kControlDrag]);
  OCMExpect([strict_mutator
      pageChanged:TabGridPageIncognitoTabs
      interaction:TabSwitcherPageChangeInteraction::kControlDrag]);

  TabGridPageControl* page_control = view_controller_.topToolbar.pageControl;
  [page_control setSelectedPage:TabGridPageRegularTabs animated:NO];
  [view_controller_ pageControlChangedPageByDrag:page_control];

  ASSERT_EQ(view_controller_.currentPage, TabGridPageIncognitoTabs);

  [page_control setSelectedPage:TabGridPageIncognitoTabs animated:NO];
  [view_controller_ pageControlChangedPageByDrag:page_control];

  EXPECT_OCMOCK_VERIFY(strict_mutator);
  EXPECT_EQ(view_controller_.currentPage, TabGridPageIncognitoTabs);
  EXPECT_FALSE(view_controller_.scrollViewAnimatingContentOffset);
}

// Tests that tapping a page after leaving mid-animation and re-entering the
// Tab Grid still notifies the mutator.
TEST_F(TabGridViewControllerTest, TapAfterReentryMidAnimationNotifiesMutator) {
  MountViewControllerOnPage(TabGridPageRegularTabs);

  TabGridPageControl* page_control = view_controller_.topToolbar.pageControl;
  // Leave TabGrid mid-animation after switching to Incognito, then re-enter on
  // Regular.
  [page_control setSelectedPage:TabGridPageIncognitoTabs animated:NO];
  [view_controller_ pageControlChangedPageByTap:page_control];
  [view_controller_ contentWillDisappearAnimated:NO];
  [view_controller_ contentWillAppearAnimated:NO];

  id strict_mutator = OCMStrictProtocolMock(@protocol(TabGridMutator));
  view_controller_.mutator = strict_mutator;
  OCMExpect([strict_mutator
      pageChanged:TabGridPageIncognitoTabs
      interaction:TabSwitcherPageChangeInteraction::kControlTap]);

  [page_control setSelectedPage:TabGridPageIncognitoTabs animated:NO];
  [view_controller_ pageControlChangedPageByTap:page_control];

  EXPECT_OCMOCK_VERIFY(strict_mutator);
}

// Tests that tapping back to the starting page while an animated programmatic
// `setActivePageFromPage:behavior:` scroll is in flight still notifies the
// mutator, and that a non-animated scroll cancels the in-flight animation flag.
TEST_F(TabGridViewControllerTest,
       ProgrammaticAnimatedScrollThenTapBackNotifiesMutator) {
  MountViewControllerOnPage(TabGridPageRegularTabs);

  [view_controller_ setActivePageFromPage:TabGridPageIncognitoTabs
                                 behavior:TabGridScrollBehaviorAnimated];
  ASSERT_EQ(view_controller_.currentPage, TabGridPageRegularTabs);
  ASSERT_TRUE(view_controller_.scrollViewAnimatingContentOffset);

  id strict_mutator = OCMStrictProtocolMock(@protocol(TabGridMutator));
  view_controller_.mutator = strict_mutator;
  OCMExpect([strict_mutator
      pageChanged:TabGridPageRegularTabs
      interaction:TabSwitcherPageChangeInteraction::kControlTap]);

  TabGridPageControl* page_control = view_controller_.topToolbar.pageControl;
  [page_control setSelectedPage:TabGridPageRegularTabs animated:NO];
  [view_controller_ pageControlChangedPageByTap:page_control];

  EXPECT_OCMOCK_VERIFY(strict_mutator);
  EXPECT_FALSE(view_controller_.scrollViewAnimatingContentOffset);

  // Start another animated scroll and verify an instant scroll clears the
  // in-flight animation flag.
  [view_controller_ setActivePageFromPage:TabGridPageIncognitoTabs
                                 behavior:TabGridScrollBehaviorAnimated];
  ASSERT_TRUE(view_controller_.scrollViewAnimatingContentOffset);
  [view_controller_ setActivePageFromPage:TabGridPageRegularTabs
                                 behavior:TabGridScrollBehaviorInstant];
  EXPECT_FALSE(view_controller_.scrollViewAnimatingContentOffset);
}

// Tests that dragging the scroll view back onto the starting page while a
// page-control scroll animation is in flight resets the in-flight animation
// flag and notifies the mutator as `kScrollDrag` even before `currentPage` has
// updated.
TEST_F(TabGridViewControllerTest,
       DragBackInterruptingAnimationNotifiesScrollDrag) {
  MountViewControllerOnPage(TabGridPageRegularTabs);

  TabGridPageControl* page_control = view_controller_.topToolbar.pageControl;
  [page_control setSelectedPage:TabGridPageIncognitoTabs animated:NO];
  [view_controller_ pageControlChangedPageByTap:page_control];
  ASSERT_EQ(view_controller_.currentPage, TabGridPageRegularTabs);
  ASSERT_TRUE(view_controller_.scrollViewAnimatingContentOffset);

  id strict_mutator = OCMStrictProtocolMock(@protocol(TabGridMutator));
  view_controller_.mutator = strict_mutator;
  OCMExpect([strict_mutator
      pageChanged:TabGridPageRegularTabs
      interaction:TabSwitcherPageChangeInteraction::kScrollDrag]);

  UIScrollView* scroll_view = [view_controller_ valueForKey:@"scrollView"];
  ASSERT_TRUE(scroll_view);
  id mock_scroll_view = OCMPartialMock(scroll_view);
  OCMStub([mock_scroll_view isDragging]).andReturn(YES);

  [view_controller_ scrollViewWillBeginDragging:mock_scroll_view];
  EXPECT_FALSE(view_controller_.scrollViewAnimatingContentOffset);

  [view_controller_ scrollViewDidScroll:mock_scroll_view];

  EXPECT_OCMOCK_VERIFY(strict_mutator);
  [mock_scroll_view stopMocking];
}

// Tests that tapping back to the starting page after the in-flight scroll
// animation has crossed the midpoint ignores the synchronous
// `-scrollViewDidEndScrollingAnimation:` fired by UIKit when cancelling the
// prior animation, keeping `scrollViewAnimatingContentOffset` set so layout
// passes do not snap back to the cancelled destination page.
TEST_F(TabGridViewControllerTest,
       RapidPageControlTapBackPastMidpointKeepsAnimationState) {
  MountViewControllerOnPage(TabGridPageRegularTabs);

  UIScrollView* scroll_view = [view_controller_ valueForKey:@"scrollView"];
  ASSERT_TRUE(scroll_view);
  CGFloat page_width = scroll_view.frame.size.width;
  ASSERT_GT(page_width, 0);

  TabGridPageControl* page_control = view_controller_.topToolbar.pageControl;
  [page_control setSelectedPage:TabGridPageTabGroups animated:NO];
  [view_controller_ pageControlChangedPageByTap:page_control];
  ASSERT_TRUE(view_controller_.scrollViewAnimatingContentOffset);

  // Advance the scroll offset past the midpoint toward TabGroups, and mimic
  // UIKit synchronously notifying the delegate that the prior animation ended
  // when a new `-setContentOffset:animated:YES` cancels it. Floor to a whole
  // point so UIScrollView's pixel-grid rounding (e.g. on 3x screens with odd
  // widths) preserves the exact offset.
  CGFloat past_midpoint_x = std::floor(page_width * 1.75);
  scroll_view.contentOffset = CGPointMake(past_midpoint_x, 0);

  id mock_scroll_view = OCMPartialMock(scroll_view);
  OCMStub([mock_scroll_view setContentOffset:CGPointMake(page_width, 0)
                                    animated:YES])
      .andDo(^(NSInvocation*) {
        [view_controller_ scrollViewDidEndScrollingAnimation:scroll_view];
      });

  [page_control setSelectedPage:TabGridPageRegularTabs animated:NO];
  [view_controller_ pageControlChangedPageByTap:page_control];

  EXPECT_EQ(view_controller_.currentPage, TabGridPageRegularTabs);
  EXPECT_TRUE(view_controller_.scrollViewAnimatingContentOffset);

  // Triggering a layout pass while the return animation is in flight must not
  // snap the scroll view to TabGroups.
  [view_controller_.view setNeedsLayout];
  [view_controller_.view layoutIfNeeded];
  EXPECT_EQ(scroll_view.contentOffset.x, past_midpoint_x);

  // Finishing the return animation updates the page and clears the flag.
  scroll_view.contentOffset = CGPointMake(page_width, 0);
  [view_controller_ scrollViewDidEndScrollingAnimation:scroll_view];
  EXPECT_EQ(view_controller_.currentPage, TabGridPageRegularTabs);
  EXPECT_FALSE(view_controller_.scrollViewAnimatingContentOffset);

  [mock_scroll_view stopMocking];
}

// Tests that calling `setCurrentPageAndPageControl:animated:YES` mid-animation
// skips re-entry when targeting the already in-flight destination page, while
// still notifying the mutator and cancelling the scroll when returning to the
// starting page.
TEST_F(TabGridViewControllerTest,
       SetCurrentPageMidAnimationSkipsTargetRepeatAndAllowsReturnToStart) {
  MountViewControllerOnPage(TabGridPageRegularTabs);

  id strict_mutator = OCMStrictProtocolMock(@protocol(TabGridMutator));
  view_controller_.mutator = strict_mutator;

  // First programmatic selection notifies once and starts an animated scroll.
  OCMExpect([strict_mutator
      pageChanged:TabGridPageIncognitoTabs
      interaction:TabSwitcherPageChangeInteraction::kNone]);
  [view_controller_ setCurrentPageAndPageControl:TabGridPageIncognitoTabs
                                        animated:YES];
  ASSERT_TRUE(view_controller_.scrollViewAnimatingContentOffset);
  EXPECT_OCMOCK_VERIFY(strict_mutator);

  // Repeating the same in-flight target mid-animation is ignored without
  // re-notifying the mutator.
  [view_controller_ setCurrentPageAndPageControl:TabGridPageIncognitoTabs
                                        animated:YES];
  EXPECT_TRUE(view_controller_.scrollViewAnimatingContentOffset);
  EXPECT_OCMOCK_VERIFY(strict_mutator);

  // Returning to the starting page mid-animation notifies the mutator and
  // cancels the in-flight animation.
  OCMExpect([strict_mutator
      pageChanged:TabGridPageRegularTabs
      interaction:TabSwitcherPageChangeInteraction::kNone]);
  [view_controller_ setCurrentPageAndPageControl:TabGridPageRegularTabs
                                        animated:YES];
  EXPECT_EQ(view_controller_.currentPage, TabGridPageRegularTabs);
  EXPECT_FALSE(view_controller_.scrollViewAnimatingContentOffset);
  EXPECT_OCMOCK_VERIFY(strict_mutator);

  // Tapping Incognito on the page control and then pressing a shortcut
  // targeting the same in-flight Incognito destination skips duplicate
  // notification.
  OCMExpect([strict_mutator
      pageChanged:TabGridPageIncognitoTabs
      interaction:TabSwitcherPageChangeInteraction::kControlTap]);
  TabGridPageControl* page_control = view_controller_.topToolbar.pageControl;
  [page_control setSelectedPage:TabGridPageIncognitoTabs animated:NO];
  [view_controller_ pageControlChangedPageByTap:page_control];
  ASSERT_EQ(view_controller_.currentPage, TabGridPageRegularTabs);
  ASSERT_TRUE(view_controller_.scrollViewAnimatingContentOffset);
  EXPECT_OCMOCK_VERIFY(strict_mutator);

  [view_controller_ setCurrentPageAndPageControl:TabGridPageIncognitoTabs
                                        animated:YES];
  EXPECT_TRUE(view_controller_.scrollViewAnimatingContentOffset);
  EXPECT_OCMOCK_VERIFY(strict_mutator);
}

// Tests that `contentWillAppearAnimated:` updates grid content insets for the
// compact bottom toolbar before child grids run `contentWillAppearAnimated:`
// and scroll the selected item into view.
TEST_F(TabGridViewControllerTest,
       ContentWillAppearUpdatesGridInsetsBeforeChildAppearance) {
  ScopedKeyWindow scoped_key_window;
  UIWindow* window = scoped_key_window.Get();
  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassCompact;
  window.traitOverrides.verticalSizeClass = UIUserInterfaceSizeClassRegular;

  RegularGridViewController* regular_grid =
      [[RegularGridViewController alloc] init];
  IncognitoGridViewController* incognito_grid =
      [[IncognitoGridViewController alloc] init];
  view_controller_.regularTabsViewController = regular_grid;
  view_controller_.incognitoTabsViewController = incognito_grid;

  window.rootViewController = view_controller_;
  view_controller_.bottomToolbar.mode = TabGridMode::kSelection;
  [view_controller_ setMode:TabGridMode::kSelection];
  [window layoutIfNeeded];
  [window updateTraitsIfNeeded];
  [view_controller_.view updateTraitsIfNeeded];
  [view_controller_.view layoutIfNeeded];

  CGFloat bottom_toolbar_height =
      view_controller_.bottomToolbar.intrinsicContentSize.height;
  ASSERT_GT(bottom_toolbar_height, 0);

  // Seed stale bottom insets immediately before parent appearance so the test
  // verifies `contentWillAppearAnimated:` refreshes them before child grids
  // scroll the selected item into view.
  regular_grid.contentInsets = UIEdgeInsetsZero;
  incognito_grid.contentInsets = UIEdgeInsetsZero;

  __block CGFloat regular_bottom_inset_at_appear = -1;
  __block CGFloat incognito_bottom_inset_at_appear = -1;
  id mock_regular_grid = OCMPartialMock(regular_grid);
  id mock_incognito_grid = OCMPartialMock(incognito_grid);
  OCMStub([mock_regular_grid contentWillAppearAnimated:NO])
      .andDo(^(NSInvocation*) {
        regular_bottom_inset_at_appear = regular_grid.contentInsets.bottom;
      });
  OCMStub([mock_incognito_grid contentWillAppearAnimated:NO])
      .andDo(^(NSInvocation*) {
        incognito_bottom_inset_at_appear = incognito_grid.contentInsets.bottom;
      });

  [view_controller_ contentWillAppearAnimated:NO];

  CGFloat expected_compact_bottom_inset =
      bottom_toolbar_height + view_controller_.view.safeAreaInsets.bottom;
  CGFloat expected_regular_bottom_inset = expected_compact_bottom_inset;
  if (IsPinnedTabsEnabled() &&
      view_controller_.pinnedTabsViewController.visible) {
    expected_regular_bottom_inset +=
        view_controller_.pinnedTabsViewController.view.bounds.size.height +
        kPinnedViewBottomPadding;
  }
  EXPECT_DOUBLE_EQ(regular_bottom_inset_at_appear,
                   expected_regular_bottom_inset);
  EXPECT_DOUBLE_EQ(incognito_bottom_inset_at_appear,
                   expected_compact_bottom_inset);

  // Switch to regular horizontal size class (floating-button layout) and
  // verify a stale compact bottom inset is cleared back to the safe area inset.
  view_controller_.bottomToolbar.mode = TabGridMode::kNormal;
  [view_controller_ setMode:TabGridMode::kNormal];
  window.traitOverrides.horizontalSizeClass = UIUserInterfaceSizeClassRegular;
  [window updateTraitsIfNeeded];
  [view_controller_.view updateTraitsIfNeeded];
  [view_controller_.view layoutIfNeeded];
  incognito_grid.contentInsets =
      UIEdgeInsetsMake(0, 0, expected_compact_bottom_inset, 0);
  incognito_bottom_inset_at_appear = -1;

  [view_controller_ contentWillAppearAnimated:NO];
  EXPECT_DOUBLE_EQ(incognito_bottom_inset_at_appear,
                   view_controller_.view.safeAreaInsets.bottom);

  [mock_regular_grid stopMocking];
  [mock_incognito_grid stopMocking];
  window.rootViewController = nil;
}

}  // namespace
