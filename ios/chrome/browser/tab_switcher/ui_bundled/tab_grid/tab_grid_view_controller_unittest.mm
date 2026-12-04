// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_view_controller.h"

#import "base/test/metrics/user_action_tester.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/layout_state_test_passkey_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/snapshots/model/snapshot_browser_agent.h"
#import "ios/chrome/browser/snapshots/model/snapshot_source_tab_helper.h"
#import "ios/chrome/browser/snapshots/model/snapshot_tab_helper.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_container_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/incognito/incognito_grid_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/pinned_tabs/pinned_tabs_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/pinned_tabs/pinned_tabs_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_mutator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_bottom_toolbar.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_new_tab_button.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_top_toolbar.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/scoped_key_window.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

@interface TabGridViewController (Testing)
- (void)handleTraitChanges;
@end

namespace {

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

// Tests that grid view insets account for the App Bar in landscape when
// kChromeNextIA is enabled.
TEST_F(TabGridViewControllerTest, InsetsAccountForAppBarInLandscape) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kChromeNextIa, kFullscreenRefactoring},
                                       {});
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

// Tests that grid view bottom insets account for the App Bar in portrait when
// `kChromeNextIa` is enabled.
TEST_F(TabGridViewControllerTest, InsetsAccountForAppBarInPortrait) {
  base::test::ScopedFeatureList scoped_feature_list(kChromeNextIa);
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
// `layoutState` is assigned before `viewDidLoad` and when assistant/floaty
// state or App Bar position changes.
TEST_F(TabGridViewControllerTest, BottomToolbarClearsAppBarWithoutLayoutGuide) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kChromeNextIa, kAssistantContainer, kIOSGeminiBottomSheetMigration},
      {kFiveButtonAppBarLayout});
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

  const CGFloat full_height = CurrentAppBarHeightPortrait(
      /*gemini_floaty_invoked=*/NO, /*app_bar_locked_in_fullscreen=*/NO);
  const CGFloat compact_height = CurrentAppBarHeightPortrait(
      /*gemini_floaty_invoked=*/NO, /*app_bar_locked_in_fullscreen=*/YES);
  const CGFloat floaty_height = CurrentAppBarHeightPortrait(
      /*gemini_floaty_invoked=*/YES, /*app_bar_locked_in_fullscreen=*/NO);
  ASSERT_NE(full_height, compact_height);
  ASSERT_NE(full_height, floaty_height);
  EXPECT_EQ(-full_height, bottom_constraint.constant);

  // Assistant container invocation shrinks the portrait App Bar height and
  // updates grid bottom insets accordingly.
  [layout_state
      setAssistantContainerInvoked:YES
                           passKey:layout_state::LayoutStateTestPassKeyFactory::
                                       CreateAssistantKey()];
  EXPECT_EQ(-compact_height, bottom_constraint.constant);
  EXPECT_EQ(compact_height, incognito_grid.contentInsets.bottom);

  [layout_state
      setAssistantContainerInvoked:NO
                           passKey:layout_state::LayoutStateTestPassKeyFactory::
                                       CreateAssistantKey()];
  EXPECT_EQ(-full_height, bottom_constraint.constant);
  EXPECT_EQ(full_height, incognito_grid.contentInsets.bottom);

  // Gemini floaty invocation also shrinks the portrait App Bar height and
  // updates grid bottom insets accordingly.
  [layout_state
      setGeminiFloatyInvoked:YES
                     passKey:layout_state::LayoutStateTestPassKeyFactory::
                                 CreateAssistantKey()];
  EXPECT_EQ(-floaty_height, bottom_constraint.constant);
  EXPECT_EQ(floaty_height, incognito_grid.contentInsets.bottom);

  [layout_state
      setGeminiFloatyInvoked:NO
                     passKey:layout_state::LayoutStateTestPassKeyFactory::
                                 CreateAssistantKey()];
  EXPECT_EQ(-full_height, bottom_constraint.constant);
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

}  // namespace
