// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_view_controller.h"

#import <objc/runtime.h>

#import <optional>

#import "base/auto_reset.h"
#import "base/debug/dump_without_crashing.h"
#import "base/functional/bind.h"
#import "base/ios/ios_util.h"
#import "base/logging.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/histogram_macros.h"
#import "base/metrics/user_metrics.h"
#import "base/metrics/user_metrics_action.h"
#import "base/notimplemented.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/chrome/browser/app_bar/ui/app_bar_constants.h"
#import "ios/chrome/browser/bubble/ui_bundled/gesture_iph/gesture_in_product_help_view.h"
#import "ios/chrome/browser/bubble/ui_bundled/gesture_iph/gesture_in_product_help_view_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/keyboard/ui_bundled/UIKeyCommand+Chrome.h"
#import "ios/chrome/browser/menu/ui_bundled/action_factory.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/scene_layout_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/tab_grid_state.h"
#import "ios/chrome/browser/shared/model/web_state_list/tab_utils.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/tab_grid_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/elements/vertical_sidebar_view.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/layout_guide_names.h"
#import "ios/chrome/browser/shared/ui/util/rtl_geometry.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/util_swift.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/browser/tab_switcher/tab_grid/base_grid/suggested_actions/suggested_actions_delegate.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_collection_consumer.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_collection_drag_drop_handler.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/disabled_grid_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_commands.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_container_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/grid_empty_state_view.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/incognito/incognito_grid_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/grid/regular/regular_grid_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/pinned_tabs/pinned_tabs_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/pinned_tabs/pinned_tabs_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_context_menu/tab_context_menu_provider.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_activity_observer.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_constants.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_consumer.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_metrics.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_grid_mutator.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/tab_groups/tab_groups_panel_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_bottom_toolbar.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_new_tab_button.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_page_control.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_toolbar_background_view.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_top_toolbar.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/toolbars/tab_grid_vertical_sidebar_view_controller.h"
#import "ios/chrome/browser/tab_switcher/ui_bundled/tab_grid/transitions/tab_grid_transition_layout.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/thread/web_task_traits.h"
#import "ios/web/public/thread/web_thread.h"
#import "ios/web/public/web_state_id.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Space between the floating page control and the bottom of the content area,
// and between the page control and the grid content above it.
constexpr CGFloat kFloatingPageControlMargin = 8;

// Types of configurations of this view controller.
typedef NS_ENUM(NSUInteger, TabGridConfiguration) {
  TabGridConfigurationBottomToolbar = 1,
  TabGridConfigurationFloatingButton,
};

// Computes the page from the offset and width of `scrollView`.
TabGridPage GetPageFromScrollView(UIScrollView* scrollView) {
  CGFloat pageWidth = scrollView.frame.size.width;
  CGFloat offset = scrollView.contentOffset.x;
  NSUInteger page = lround(offset / pageWidth);
  // Fence `page` to valid values; page values of 3 (rounded up from 2.5) are
  // possible, as are large int values if `pageWidth` is somehow very small.
  page = page < TabGridPageIncognitoTabs ? TabGridPageIncognitoTabs : page;
  page = page > TabGridPageTabGroups ? TabGridPageTabGroups : page;
  TabGridPage tabGridPage = static_cast<TabGridPage>(page);
  if (UseRTLLayout()) {
    // In RTL, page indexes are inverted, so subtract `page` from the
    // TabGridPageTabGroups value.
    tabGridPage = static_cast<TabGridPage>(TabGridPageTabGroups - page);
  }
  return tabGridPage;
}

NSUInteger GetPageIndexFromPage(TabGridPage page) {
  if (UseRTLLayout()) {
    // In RTL, page indexes are inverted, so subtract `page` from the highest-
    // index TabGridPage value.
    return static_cast<NSUInteger>(TabGridPageTabGroups - page);
  }
  return static_cast<NSUInteger>(page);
}
}  // namespace

@interface TabGridViewController () <GestureInProductHelpViewDelegate,
                                     GridViewControllerDelegate,
                                     PinnedTabsViewControllerDelegate,
                                     SceneLayoutStateObserver,
                                     TabGridStateObserving,
                                     TabGroupsPanelViewControllerUIDelegate,
                                     UIGestureRecognizerDelegate,
                                     UIScrollViewAccessibilityDelegate>
// Whether the view is visible. Bookkeeping is based on
// `-contentWillAppearAnimated:` and
// `-contentWillDisappearAnimated methods. Note that the `Did` methods are not
// reliably called (e.g., edge case in multitasking).
@property(nonatomic, assign) BOOL viewVisible;

// Redefined as readwrite
@property(nonatomic, assign, readwrite) TabGridPage activePage;
// Setting the current page doesn't scroll the scroll view; use
// -scrollToPage:animated: for that. Redefined as readwrite.
@property(nonatomic, assign, readwrite) TabGridPage currentPage;

// Other UI components.
@property(nonatomic, weak) UIScrollView* scrollView;
@property(nonatomic, weak) UIView* scrollContentView;
// Scrim view to be presented when the search box in focused with no text.
@property(nonatomic, strong) UIControl* scrimView;
@property(nonatomic, assign) TabGridConfiguration configuration;
// The UIViewController corresponding with `currentPage`.
@property(nonatomic, readonly) UIViewController* currentPageViewController;
// Whether the scroll view is animating its content offset to the current page.
@property(nonatomic, assign, getter=isScrollViewAnimatingContentOffset)
    BOOL scrollViewAnimatingContentOffset;
// Constraints for the pinned tabs view.
@property(nonatomic, strong)
    NSArray<NSLayoutConstraint*>* pinnedTabsConstraints;
// The configuration for tab grid pages.
@property(nonatomic, assign) TabGridPageConfiguration pageConfiguration;
// Whether there is a search being performed in the tab grid or not.
@property(nonatomic, assign) BOOL isPerformingSearch;
// Pan gesture for when the search results view is scrolled during the search
// mode.
@property(nonatomic, strong) UIPanGestureRecognizer* searchResultPanRecognizer;

@property(nonatomic, assign, getter=isDragSessionInProgress)
    BOOL dragSessionInProgress;

// The timestamp of the user entering the tab grid.
@property(nonatomic, assign) base::TimeTicks tabGridEnterTime;

// The in-product help view to instruct the user to swipe to incognito, and its
// top and bottom constraints.
@property(nonatomic, strong) GestureInProductHelpView* swipeToIncognitoIPH;
@property(nonatomic, strong)
    NSLayoutConstraint* swipeToIncognitoIPHTopConstraint;
@property(nonatomic, strong)
    NSLayoutConstraint* swipeToIncognitoIPHBottomConstraint;

@end

@implementation TabGridViewController {
  // Searched text.
  NSString* _searchText;
  // Idle page status.
  // Tracks whether the user closed the tab switcher without doing any
  // `TabGridActionType::kInPageAction`s.
  BOOL _idleTabGrid;
  // Whether the user has done anything meaningful when the tab groups grid is
  // visible.
  BOOL _idleTabGroupsPage;
  // Whether the user has changed pages since entering the tab grid.
  BOOL _pageChangedSinceEntering;
  // Whether the user has put the app to background since entering tab grid.
  BOOL _backgroundedSinceEntering;
  // Current mode of the TabGrid.
  TabGridMode _mode;
  // Top and bottom toolbar background views.
  TabGridToolbarBackgroundView* _topToolbarBackground;
  TabGridToolbarBackgroundView* _bottomToolbarBackground;

  // The constraint for the bottom anchor of the bottom toolbar.
  NSLayoutConstraint* _bottomToolbarBottomConstraint;
  // Tracks the last known visibility of the bottom toolbar used for pinned
  // tabs.
  BOOL _bottomToolbarHiddenForPinnedTabs;
  // Whether the system vertical bar column (iPhone Duo folded) is active, so
  // that `verticalSidebarViewController` replaces the toolbars' buttons.
  BOOL _verticalSidebarActive;
  // Number of size transitions in progress. The vertical sidebar only switches
  // once they're all done, as safe area insets and traits go through
  // transient values during them (e.g. when folding).
  int _verticalSidebarSizeTransitionCount;
  // Container of the page control floating at the bottom of the content column
  // while the top toolbar is hidden for the vertical sidebar. Created on first
  // use.
  UIView* _floatingPageControlContainer;
  // YES while `-setScrollViewAndToolbarContentOffset:animated:` is calling
  // `-setContentOffset:animated:` on `self.scrollView`, used to ignore
  // synchronous `-scrollViewDidEndScrollingAnimation:` callbacks from
  // cancelled prior animations.
  BOOL _updatingScrollViewContentOffset;
  // Target page of the currently running animated scroll, if any.
  std::optional<TabGridPage> _scrollAnimationTargetPage;
}

- (instancetype)initWithPageConfiguration:
    (TabGridPageConfiguration)tabGridPageConfiguration {
  self = [super initWithNibName:nil bundle:nil];
  if (self) {
    _pageConfiguration = tabGridPageConfiguration;
    _dragSessionInProgress = NO;
  }
  return self;
}

- (void)setLayoutState:(SceneLayoutState*)layoutState {
  if (_layoutState == layoutState) {
    return;
  }
  if (_layoutState) {
    [_layoutState removeObserver:self];
  }
  _layoutState = layoutState;
  if (_layoutState) {
    [_layoutState addObserver:self];
  }
  _bottomToolbar.layoutState = layoutState;
  if (self.isViewLoaded) {
    [self updateAppBarBottomConstraints];
    [self updateGridViewContentInsets];
  }
}

- (void)setBottomToolbar:(TabGridBottomToolbar*)bottomToolbar {
  _bottomToolbar = bottomToolbar;
  _bottomToolbar.layoutState = self.layoutState;
}

- (void)maybeShowSwipeToIncognitoIPH {
  // Return if the regular tabs are visible.
  if (!self.viewVisible || self.currentPage != TabGridPageRegularTabs) {
    return;
  }
  // Check whether the user should see the IPH.
  if (![self.delegate tabGridIsUserEligibleForSwipeToIncognitoIPH]) {
    return;
  }
  // Return if the IPH has already been presented.
  if (self.swipeToIncognitoIPH) {
    return;
  }

  // Create the view.
  UIView* regularGridView = self.regularTabsViewController.view;
  CGSize expectedSize = CGSize();
  CGFloat expectedHeight = regularGridView.frame.size.height;
  // The IPH starts below the top toolbar, unless it's hidden for the vertical
  // sidebar (see `-updateSwipeToIncognitoIPHTopConstraint`).
  if (![self isTopToolbarHiddenForVerticalSidebar]) {
    expectedHeight -= self.topToolbar.bounds.size.height;
    expectedHeight -= self.view.window.windowScene.statusBarManager
                          .statusBarFrame.size.height;
  }
  if ([self shouldUseCompactLayout]) {
    expectedHeight -= self.bottomToolbar.bounds.size.height;
  }
  expectedSize.height = expectedHeight;
  CGFloat safeAreaInsetForArrowDirection =
      UseRTLLayout() ? regularGridView.safeAreaInsets.right
                     : regularGridView.safeAreaInsets.left;
  expectedSize.width =
      regularGridView.frame.size.width - safeAreaInsetForArrowDirection;

  int stringID = IDS_IOS_SWIPE_RIGHT_TO_INCOGNITO_IPH;
  int voiceOverAnnouncementStringID =
      IDS_IOS_SWIPE_RIGHT_TO_INCOGNITO_IPH_VOICEOVER;
  UISwipeGestureRecognizerDirection swipeDirection =
      UISwipeGestureRecognizerDirectionRight;
  if (UseRTLLayout()) {
    stringID = IDS_IOS_SWIPE_LEFT_TO_INCOGNITO_IPH;
    voiceOverAnnouncementStringID =
        IDS_IOS_SWIPE_LEFT_TO_INCOGNITO_IPH_VOICEOVER;
    swipeDirection = UISwipeGestureRecognizerDirectionLeft;
  }
  GestureInProductHelpView* gestureIPHView = [[GestureInProductHelpView alloc]
               initWithText:l10n_util::GetNSString(stringID)
         bubbleBoundingSize:expectedSize
             swipeDirection:swipeDirection
      voiceOverAnnouncement:l10n_util::GetNSString(
                                voiceOverAnnouncementStringID)];
  [gestureIPHView setTranslatesAutoresizingMaskIntoConstraints:NO];

  // Return if the view does NOT fit in the regular tab grid.
  CGSize smallestPossibleSizeOfIPH = [gestureIPHView
      systemLayoutSizeFittingSize:UILayoutFittingCompressedSize];
  if (smallestPossibleSizeOfIPH.width > expectedSize.width ||
      smallestPossibleSizeOfIPH.height > expectedSize.height) {
    return;
  }
  if (![self.delegate tabGridShouldPresentSwipeToIncognitoIPH]) {
    return;
  }
  gestureIPHView.delegate = self;
  self.swipeToIncognitoIPH = gestureIPHView;
  self.shouldShowSwipeToIncognitoIPH = NO;
  [self.view addSubview:self.swipeToIncognitoIPH];
  self.swipeToIncognitoIPHBottomConstraint = [gestureIPHView.bottomAnchor
      constraintEqualToAnchor:[self shouldUseCompactLayout]
                                  ? self.bottomToolbar.topAnchor
                                  : regularGridView.bottomAnchor];
  [NSLayoutConstraint activateConstraints:@[
    [gestureIPHView.leadingAnchor
        constraintEqualToAnchor:regularGridView.leadingAnchor],
    [gestureIPHView.trailingAnchor
        constraintEqualToAnchor:regularGridView.trailingAnchor],
    self.swipeToIncognitoIPHBottomConstraint
  ]];
  [self updateSwipeToIncognitoIPHTopConstraint];
  if (IsPageActionMenuEnabled() && !IsIOSGeminiBottomSheetMigrationEnabled()) {
    [self.geminiHandler
        hideFloatyIfInvokedAnimated:NO
                         fromSource:gemini::FloatyUpdateSource::GestureIph];
  }
  [self.swipeToIncognitoIPH startAnimation];
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.view.backgroundColor = [UIColor colorNamed:kGridBackgroundColor];
  [self setupScrollView];

  [self setupSearchUI];
  [self setupTopToolbar];
  [self setupBottomToolbar];
  [self configureViewControllerForCurrentSizeClassesAndPage];

  [self updateToolbarEdgeEffects];

  if (IsPinnedTabsEnabled()) {
    CHECK(self.pinnedTabsViewController);
    [self setupPinnedTabsViewController];
  }


  [self scrollToPage:self.currentPage animated:NO];

  [self updateAccessibilityElements];
  [self
      registerForTraitChanges:
          @[ UITraitVerticalSizeClass.class, UITraitHorizontalSizeClass.class ]
                   withAction:@selector(handleTraitChanges)];
  if (IsDuoVerticalBarSupported()) {
    [NSNotificationCenter.defaultCenter
        addObserver:self
           selector:@selector(sceneDidActivate:)
               name:UISceneDidActivateNotification
             object:nil];
  }
}

- (void)viewDidLayoutSubviews {
  [super viewDidLayoutSubviews];

  // Runs before `setInsetForGridViews`, since activating the sidebar changes
  // the bottom toolbar's height. Switching the sidebar requests one more
  // layout pass, which settles since it only switches on a state change.
  [self updateVerticalSidebar];

  // Modify Incognito and Regular Tabs Insets.
  [self setInsetForGridViews];

  if (IsPinnedTabsEnabled()) {
    if (self.bottomToolbar.hidden != _bottomToolbarHiddenForPinnedTabs) {
      [self updatePinnedTabsViewControllerConstraints];
    }
  }
}

- (void)viewWillTransitionToSize:(CGSize)size
       withTransitionCoordinator:
           (id<UIViewControllerTransitionCoordinator>)coordinator {
  [super viewWillTransitionToSize:size withTransitionCoordinator:coordinator];
  // Without a coordinator, no completion would end the transition for the
  // vertical sidebar.
  if (!coordinator) {
    return;
  }
  _verticalSidebarSizeTransitionCount++;
  __weak TabGridViewController* weakSelf = self;
  auto animate = ^(id<UIViewControllerTransitionCoordinatorContext> context) {
    [weakSelf animateTransition:context];
  };
  auto completion = ^(id<UIViewControllerTransitionCoordinatorContext>) {
    [weakSelf verticalSidebarSizeTransitionDidComplete];
  };
  [coordinator animateAlongsideTransition:animate completion:completion];
}

- (void)animateTransition:
    (id<UIViewControllerTransitionCoordinatorContext>)context {
  // Sync the scroll view offset to the current page value. Since this is
  // invoked inside an animation block, the scrolling doesn't need to be
  // animated.
  [self scrollToPage:_currentPage animated:NO];
  [self configureViewControllerForCurrentSizeClassesAndPage];
  [self setInsetForGridViews];
}

- (UIStatusBarStyle)preferredStatusBarStyle {
  return UIStatusBarStyleLightContent;
}

- (void)dismissViewControllerAnimated:(BOOL)flag
                           completion:(void (^)())completion {
  __weak TabGridViewController* weakSelf = self;
  [super dismissViewControllerAnimated:flag
                            completion:^() {
                              if (completion) {
                                completion();
                              }
                              [weakSelf showGeminiFloatyIfInvoked];
                            }];
}

#pragma mark - UIScrollViewDelegate

- (void)scrollViewDidScroll:(UIScrollView*)scrollView {
  if (scrollView.dragging || scrollView.decelerating) {
    // Only when user initiates scroll through dragging.
    CGFloat offsetWidth =
        self.scrollView.contentSize.width - self.scrollView.frame.size.width;
    CGFloat offset = scrollView.contentOffset.x / offsetWidth;
    // In RTL, flip the offset.
    if (UseRTLLayout()) {
      offset = 1.0 - offset;
    }
    self.topToolbar.pageControl.sliderPosition = offset;
    [self.topToolbar setBackgroundContentOffset:scrollView.contentOffset
                                       animated:NO];
    [self.bottomToolbar setBackgroundContentOffset:scrollView.contentOffset
                                          animated:NO];

    TabGridPage page = GetPageFromScrollView(scrollView);
    // Notify even if `self.currentPage` has not updated yet, e.g. when a drag
    // interrupts an in-flight page-control scroll back to the starting page;
    // the mutator deduplicates unchanged pages.
    [self.mutator pageChanged:page
                  interaction:TabSwitcherPageChangeInteraction::kScrollDrag];
    if (page != self.currentPage) {
      self.currentPage = page;
      [self broadcastIncognitoContentVisibility];
    }
  }
}

- (void)scrollViewWillBeginDragging:(UIScrollView*)scrollView {
  // User dragging cancels any in-flight `setContentOffset:animated:YES` without
  // UIKit invoking `-scrollViewDidEndScrollingAnimation:`.
  self.scrollViewAnimatingContentOffset = NO;
  // Disable the page control when the user drags on the scroll view since
  // tapping on the page control during scrolling can result in erratic
  // scrolling.
  self.topToolbar.pageControl.userInteractionEnabled = NO;
}

- (void)scrollViewDidEndDragging:(UIScrollView*)scrollView
                  willDecelerate:(BOOL)decelerate {
  // Re-enable the page control since the user isn't dragging anymore.
  self.topToolbar.pageControl.userInteractionEnabled = YES;
}

- (void)scrollViewDidEndDecelerating:(UIScrollView*)scrollView {
  // Update currentPage if scroll view has moved to a new page. Especially
  // important here for 3-finger accessibility swipes since it's not registered
  // as dragging in scrollViewDidScroll:
  TabGridPage page = GetPageFromScrollView(scrollView);
  [self.mutator
      pageChanged:page
      interaction:TabSwitcherPageChangeInteraction::kAccessibilitySwipe];
  if (page != self.currentPage) {
    self.currentPage = page;
    [self broadcastIncognitoContentVisibility];
    [self.topToolbar.pageControl setSelectedPage:page animated:YES];
  }
}

- (void)scrollViewDidEndScrollingAnimation:(UIScrollView*)scrollView {
  if (_updatingScrollViewContentOffset) {
    return;
  }
  TabGridPage currentPage = GetPageFromScrollView(scrollView);
  if (currentPage != self.currentPage && self.isDragSessionInProgress) {
    // This happens when the user drags an item from one scroll view into
    // another.
    [self.mutator pageChanged:currentPage
                  interaction:TabSwitcherPageChangeInteraction::kItemDrag];
    [self.topToolbar.pageControl setSelectedPage:currentPage animated:YES];
  }
  self.currentPage = currentPage;
  self.scrollViewAnimatingContentOffset = NO;
  [self broadcastIncognitoContentVisibility];
  if (!self.isDragSessionInProgress) {
    [self maybeShowSwipeToIncognitoIPH];
  }
}

#pragma mark - UIAccessibilityAction

- (BOOL)accessibilityPerformEscape {
  [self.tabGridHandler exitTabGrid];
  return YES;
}

#pragma mark - UIScrollViewAccessibilityDelegate

- (NSString*)accessibilityScrollStatusForScrollView:(UIScrollView*)scrollView {
  // This reads the new page whenever the user scrolls in VoiceOver.
  int stringID;
  switch (self.currentPage) {
    case TabGridPageIncognitoTabs:
      stringID = IDS_IOS_TAB_GRID_INCOGNITO_TABS_TITLE;
      break;
    case TabGridPageRegularTabs:
      stringID = IDS_IOS_TAB_GRID_REGULAR_TABS_WITH_GROUPS_TITLE;
      break;
    case TabGridPageTabGroups:
      stringID = IDS_IOS_TAB_GRID_TAB_GROUPS_TITLE;
      break;
  }
  return l10n_util::GetNSString(stringID);
}

#pragma mark - Public Methods

- (void)contentWillAppearAnimated:(BOOL)animated {
  _pageChangedSinceEntering = NO;
  _backgroundedSinceEntering = NO;
  [self resetIdlePageStatus];
  self.viewVisible = YES;
  [self.topToolbar.pageControl setSelectedPage:self.currentPage animated:NO];
  [self configureViewControllerForCurrentSizeClassesAndPage];
  // Ensure grid content insets reflect the updated configuration before child
  // grids scroll the selected tab into view on first appearance.
  [self updateGridViewContentInsets];
  [self broadcastIncognitoContentVisibility];

  [self.incognitoTabsViewController contentWillAppearAnimated:animated];
  [self.regularTabsViewController contentWillAppearAnimated:animated];
  [self.pinnedTabsViewController contentWillAppearAnimated:animated];

  // Record when the tab switcher is presented.
  self.tabGridEnterTime = base::TimeTicks::Now();
  [self updateAccessibilityElements];
}

- (void)contentDidAppear {
  [self maybeShowSwipeToIncognitoIPH];
}

- (void)contentWillDisappearAnimated:(BOOL)animated {
  [self recordIdlePageStatus];
  [self exitSearchModeAndUnfocusSearchBar];

  [self.swipeToIncognitoIPH
      dismissWithReason:IPHDismissalReasonType::kTappedOutsideIPHAndAnchorView];


  self.viewVisible = NO;
  [self updateAccessibilityElements];

  [self.pinnedTabsViewController contentWillDisappear];

  self.tabGridEnterTime = base::TimeTicks();
}

- (void)setCurrentPageAndPageControl:(TabGridPage)page animated:(BOOL)animated {
  if (self.topToolbar.pageControl.selectedPage != page) {
    [self.topToolbar.pageControl setSelectedPage:page animated:animated];
  }
  if (animated && self.scrollViewAnimatingContentOffset &&
      _scrollAnimationTargetPage == page) {
    return;
  }
  if (self.currentPage != page || self.scrollViewAnimatingContentOffset) {
    [self.mutator pageChanged:page
                  interaction:TabSwitcherPageChangeInteraction::kNone];
    self.currentPage = page;
    [self scrollToPage:page animated:animated];
  }
}

- (void)updateActivePageToCurrent {
  TabGridPage newActivePage = self.currentPage;

  if (self.currentPage == TabGridPageTabGroups) {
    _idleTabGroupsPage = YES;
    newActivePage = self.activePage;
  }

  [self.mutator pageChanged:newActivePage
                interaction:TabSwitcherPageChangeInteraction::kNone];
  [self setActivePage:newActivePage behavior:TabGridScrollBehaviorNone];
}

#pragma mark - Public Properties

- (void)setIncognitoTabsViewController:
    (IncognitoGridViewController*)incognitoTabsViewController {
  _incognitoTabsViewController = incognitoTabsViewController;
  _incognitoTabsViewController.delegate = self;
  _incognitoTabsViewController.view.accessibilityElementsHidden =
      self.currentPage != TabGridPageIncognitoTabs;
}

- (void)setIncognitoDisabledGridViewController:
    (UIViewController*)incognitoDisabledGridViewController {
  _incognitoDisabledGridViewController = incognitoDisabledGridViewController;
  _incognitoDisabledGridViewController.view.accessibilityElementsHidden =
      self.currentPage != TabGridPageIncognitoTabs;
}

- (void)setRegularTabsViewController:
    (RegularGridViewController*)regularTabsViewController {
  _regularTabsViewController = regularTabsViewController;
  _regularTabsViewController.delegate = self;
  _regularTabsViewController.view.accessibilityElementsHidden =
      self.currentPage != TabGridPageRegularTabs;
}

- (void)setRegularDisabledGridViewController:
    (UIViewController*)regularDisabledGridViewController {
  _regularDisabledGridViewController = regularDisabledGridViewController;
  _regularDisabledGridViewController.view.accessibilityElementsHidden =
      self.currentPage != TabGridPageRegularTabs;
}

- (void)setTabGroupsPanelViewController:
    (TabGroupsPanelViewController*)tabGroupsPanelViewController {
  _tabGroupsPanelViewController = tabGroupsPanelViewController;
  _tabGroupsPanelViewController.UIDelegate = self;
  _tabGroupsPanelViewController.view.accessibilityElementsHidden =
      self.currentPage != TabGridPageTabGroups;
}

- (void)setTabGroupsDisabledGridViewController:
    (UIViewController*)tabGroupsDisabledGridViewController {
  _tabGroupsDisabledGridViewController = tabGroupsDisabledGridViewController;
  _tabGroupsDisabledGridViewController.view.accessibilityElementsHidden =
      self.currentPage != TabGridPageTabGroups;
}

- (void)setPriceCardDataSource:(id<PriceCardDataSource>)priceCardDataSource {
  self.regularTabsViewController.priceCardDataSource = priceCardDataSource;
  _priceCardDataSource = priceCardDataSource;
}

#pragma mark - Private

// Updates the content offset of `self.scrollView` and both toolbars, and
// updates `scrollViewAnimatingContentOffset` to match `animated`.
- (void)setScrollViewAndToolbarContentOffset:(CGPoint)targetOffset
                                    animated:(BOOL)animated {
  // UIKit synchronously invokes `-scrollViewDidEndScrollingAnimation:` for any
  // cancelled in-flight animation inside `-setContentOffset:animated:`. Ignore
  // that stale callback and update `scrollViewAnimatingContentOffset` for the
  // new transition afterwards so layout passes do not snap to the cancelled
  // page.
  base::AutoReset<BOOL> updating(&_updatingScrollViewContentOffset, YES);
  [self.scrollView setContentOffset:targetOffset animated:animated];
  self.scrollViewAnimatingContentOffset = animated;
  [self.topToolbar setBackgroundContentOffset:targetOffset animated:animated];
  [self.bottomToolbar setBackgroundContentOffset:targetOffset
                                        animated:animated];
}

// Returns the bottom offset needed to clear the App Bar in portrait, or 0 when
// the App Bar is not at the bottom.
- (CGFloat)appBarBottomOffset {
  SceneLayoutState* layoutState = self.layoutState;
  if (layoutState.appBarPosition != AppBarPosition::kBottom) {
    return 0;
  }
  return AppBarHeightPortrait();
}

// Updates the bottom toolbar and pinned tabs constraints to clear the App Bar.
// Returns YES if the offset changed.
- (BOOL)updateAppBarBottomConstraints {
  if (!self.isViewLoaded) {
    return NO;
  }
  CGFloat newConstant = -[self appBarBottomOffset];
  if (_bottomToolbarBottomConstraint.constant == newConstant) {
    return NO;
  }
  _bottomToolbarBottomConstraint.constant = newConstant;
  // When the bottom toolbar is visible, pinned tabs are anchored to its
  // `topAnchor` and follow `_bottomToolbarBottomConstraint` automatically.
  if (IsPinnedTabsEnabled() && self.bottomToolbar.hidden) {
    [self updatePinnedTabsViewControllerConstraints];
  }
  return YES;
}

// Updates elements in response to trait collection changes.
- (void)handleTraitChanges {
  [self configureViewControllerForCurrentSizeClassesAndPage];
  [self updateConstraintsOnTraitChange];
  [self updateToolbarEdgeEffects];
  UpdateVerticalBarConfiguration(self);
  // The vertical sidebar stays without a column only while the layout is
  // folded, so unfolding must update it even if the column went away first.
  [self.view setNeedsLayout];
}

// Updates the edge effects on the top and bottom toolbars based on the current
// layout.
- (void)updateToolbarEdgeEffects {
  UIView* topToolbar = self.topToolbar;
  UIView* bottomToolbar = self.bottomToolbar;

  // Show edge effects across all layouts on iOS 26+, and only in compact layout
  // on pre-iOS 26.
  BOOL shouldShowEdgeEffects = [self shouldUseCompactLayout];
  if (@available(iOS 26, *)) {
    shouldShowEdgeEffects = YES;
  }

  if (shouldShowEdgeEffects) {
    UIView* view = self.view;

    // `_topToolbarBackground` is only instantiated on iOS 26+.
    if (_topToolbarBackground && !_topToolbarBackground.superview) {
      [view insertSubview:_topToolbarBackground belowSubview:topToolbar];
      AddSameConstraintsToSides(_topToolbarBackground, view,
                                LayoutSides::kTop | LayoutSides::kHorizontal);
      [_topToolbarBackground.bottomAnchor
          constraintEqualToAnchor:topToolbar.bottomAnchor]
          .active = YES;
    }

    if (_bottomToolbarBackground && !_bottomToolbarBackground.superview) {
      [view insertSubview:_bottomToolbarBackground belowSubview:bottomToolbar];
      AddSameConstraintsToSides(
          _bottomToolbarBackground, view,
          LayoutSides::kBottom | LayoutSides::kHorizontal);
      [_bottomToolbarBackground.topAnchor
          constraintEqualToAnchor:bottomToolbar.topAnchor]
          .active = YES;
    }

  } else {
    [_bottomToolbarBackground removeFromSuperview];
  }
}

// Ends a size transition for the vertical sidebar, and switches it for the
// layout the last transition ended in.
- (void)verticalSidebarSizeTransitionDidComplete {
  CHECK_GT(_verticalSidebarSizeTransitionCount, 0);
  if (--_verticalSidebarSizeTransitionCount == 0) {
    [self updateVerticalSidebar];
  }
}

// Returns the vertical sidebar's view once it's hosted, or nil.
- (VerticalSidebarView*)hostedVerticalSidebar {
  TabGridVerticalSidebarViewController* sidebar =
      self.verticalSidebarViewController;
  return sidebar.parentViewController == self ? sidebar.view : nil;
}

// Hosts `verticalSidebarViewController` as a child view controller.
- (void)hostVerticalSidebar {
  TabGridVerticalSidebarViewController* sidebar =
      self.verticalSidebarViewController;
  CHECK(sidebar);
  [self addChildViewController:sidebar];
  // Above the toolbars and the pinned tabs, which span the full width, but
  // below views added later over the grid, such as the browser in the Legacy
  // IA.
  UIView* view = self.view;
  UIView* pinnedTabsView = self.pinnedTabsViewController.viewIfLoaded;
  UIView* viewBelowSidebar =
      pinnedTabsView.superview == view ? pinnedTabsView : self.bottomToolbar;
  [view insertSubview:sidebar.view aboveSubview:viewBelowSidebar];
  [sidebar didMoveToParentViewController:self];
}

// Places the hosted vertical sidebar at `frame` (the vertical bar column), and
// keeps it on that edge while the view resizes until the next update.
- (void)setVerticalSidebarFrame:(CGRect)frame {
  VerticalSidebarView* sidebar = [self hostedVerticalSidebar];
  BOOL onRight = CGRectGetMinX(frame) > CGRectGetMinX(self.view.bounds);
  sidebar.outerEdge = onRight ? UIRectEdgeRight : UIRectEdgeLeft;
  sidebar.autoresizingMask = UIViewAutoresizingFlexibleHeight |
                             (onRight ? UIViewAutoresizingFlexibleLeftMargin
                                      : UIViewAutoresizingFlexibleRightMargin);
  sidebar.frame = frame;
}

// Shows the vertical sidebar over the system vertical bar column while it's
// active (iPhone Duo folded), and hides it otherwise. Runs on layout, since the
// column's safe area inset appears after UIKit re-queries the window root's
// vertical bar preference.
- (void)updateVerticalSidebar {
  UIView* view = self.view;
  CGRect column = VerticalBarColumnFrame(view);
  BOOL active = !CGRectIsNull(column);
  if (_verticalSidebarSizeTransitionCount > 0) {
    if (active && _verticalSidebarActive) {
      [self setVerticalSidebarFrame:column];
    }
    return;
  }
  // Outside of a foreground active scene, a missing column is transient while
  // the layout stays folded, and the sidebar stays. E.g. UIKit lays the view
  // out in a separate window to take a snapshot of it in the background, and
  // that window's traits don't report the vertical bar. Tearing the folded
  // layout down there would show it in the snapshot. In a foreground active
  // scene, the column is gone for real, and the sidebar would cover the grid.
  BOOL losingColumn = !active && _verticalSidebarActive;
  BOOL columnLossIsTransient = IsDuoFoldedLayout(self.traitCollection) &&
                               ![self isInForegroundActiveScene];
  if (losingColumn && columnLossIsTransient) {
    return;
  }
  if (active) {
    if (![self hostedVerticalSidebar]) {
      [self hostVerticalSidebar];
    }
    [self setVerticalSidebarFrame:column];
  }
  if (active == _verticalSidebarActive) {
    return;
  }
  _verticalSidebarActive = active;
  [self updateVerticalSidebarVisibility];
  self.bottomToolbar.verticalSidebarActive = active;
  if (active) {
    [self floatPageControl];
  } else {
    [self.topToolbar restorePageControl];
  }
  [self updateTopToolbarVisibility];
  // The grid insets depend on the sidebar state, and this can run outside of a
  // layout pass (at the end of a size transition).
  [view setNeedsLayout];
}

// Lays out the page control floating at the bottom of the content column,
// since the top toolbar hosting it is hidden in normal mode while the vertical
// sidebar is active. The top toolbar takes it back when the sidebar goes away.
- (void)floatPageControl {
  if (!_floatingPageControlContainer) {
    _floatingPageControlContainer = [[UIView alloc] init];
    _floatingPageControlContainer.translatesAutoresizingMaskIntoConstraints =
        NO;
    _floatingPageControlContainer.accessibilityIdentifier =
        kTabGridFloatingPageControlIdentifier;
    // Like the top toolbar it comes from, since the window only turns dark once
    // the transition to the tab grid ends.
    _floatingPageControlContainer.overrideUserInterfaceStyle =
        UIUserInterfaceStyleDark;
    UIView* view = self.view;
    [view insertSubview:_floatingPageControlContainer
           belowSubview:[self hostedVerticalSidebar]];
    // The App Bar isn't shown while the vertical bar is active, so the bottom
    // of the safe area is free.
    UILayoutGuide* safeArea = view.safeAreaLayoutGuide;
    AddSameCenterXConstraint(_floatingPageControlContainer, safeArea);
    AddSameConstraintsToSidesWithInsets(
        _floatingPageControlContainer, safeArea, LayoutSides::kBottom,
        NSDirectionalEdgeInsets{0, 0, kFloatingPageControlMargin, 0});
  }
  // Moving the page control drops its constraints to the top toolbar.
  UIView* pageControl = self.topToolbar.pageControl;
  [_floatingPageControlContainer addSubview:pageControl];
  AddSameConstraints(_floatingPageControlContainer, pageControl);
}

// Lays the view out again once its scene is foreground active, so that the
// vertical sidebar goes away if the column went away while it wasn't (see
// `-updateVerticalSidebar`).
- (void)sceneDidActivate:(NSNotification*)notification {
  UIView* view = self.view;
  if (_verticalSidebarActive &&
      notification.object == view.window.windowScene) {
    [view setNeedsLayout];
  }
}

// Returns whether the view is in a window of a foreground active scene. Without
// a window or a scene (e.g. when UIKit lays the view out in a separate window
// for a snapshot), it isn't, so the snapshot case keeps the sidebar.
- (BOOL)isInForegroundActiveScene {
  UIWindowScene* scene = self.view.window.windowScene;
  return scene &&
         scene.activationState == UISceneActivationStateForegroundActive;
}

// Returns whether the top toolbar is hidden for the vertical sidebar: in normal
// mode the sidebar shows its buttons and its page control floats at the
// bottom. Search and selection modes still use it.
- (BOOL)isTopToolbarHiddenForVerticalSidebar {
  return _verticalSidebarActive && _mode == TabGridMode::kNormal;
}

// Shows the top toolbar while the grid content is visible, unless it's hidden
// for the vertical sidebar.
- (void)updateTopToolbarVisibility {
  BOOL hiddenForVerticalSidebar = [self isTopToolbarHiddenForVerticalSidebar];
  BOOL contentHidden = self.scrollView.hidden;
  self.topToolbar.hidden = hiddenForVerticalSidebar || contentHidden;
  _topToolbarBackground.hidden = hiddenForVerticalSidebar;
  [self updateSwipeToIncognitoIPHTopConstraint];
  // The top toolbar still drives the page control's visibility per mode.
  if (!_floatingPageControlContainer) {
    return;
  }
  _floatingPageControlContainer.hidden =
      !hiddenForVerticalSidebar || contentHidden;
  [self updateAccessibilityElements];
}

// Attaches the top of the swipe to Incognito IPH below the top toolbar, or to
// the top of the view while the top toolbar is hidden for the vertical sidebar,
// so that the IPH blurs the whole grid. The hidden top toolbar keeps its frame,
// which would otherwise leave a strip of unblurred grid above the IPH.
- (void)updateSwipeToIncognitoIPHTopConstraint {
  GestureInProductHelpView* iph = self.swipeToIncognitoIPH;
  UIView* view = self.view;
  if (iph.superview != view) {
    return;
  }
  NSLayoutYAxisAnchor* topAnchor = [self isTopToolbarHiddenForVerticalSidebar]
                                       ? view.topAnchor
                                       : self.topToolbar.bottomAnchor;
  self.swipeToIncognitoIPHTopConstraint.active = NO;
  self.swipeToIncognitoIPHTopConstraint =
      [iph.topAnchor constraintEqualToAnchor:topAnchor];
  self.swipeToIncognitoIPHTopConstraint.active = YES;
}

// Shows the vertical sidebar while it's active and the grid content is
// visible.
- (void)updateVerticalSidebarVisibility {
  VerticalSidebarView* sidebar = [self hostedVerticalSidebar];
  if (!sidebar) {
    return;
  }
  sidebar.hidden = !_verticalSidebarActive || self.scrollView.hidden;
  [self updateAccessibilityElements];
}

// Records the idle page status for the current `currentPage`.
- (void)recordIdlePageStatus {
  if (!self.viewVisible) {
    return;
  }

  switch (self.currentPage) {
    case TabGridPage::TabGridPageIncognitoTabs:
      base::UmaHistogramBoolean(
          kUMATabSwitcherIdleIncognitoTabGridPageHistogram, _idleTabGrid);
      break;
    case TabGridPage::TabGridPageRegularTabs:
      base::UmaHistogramBoolean(kUMATabSwitcherIdleRegularTabGridPageHistogram,
                                _idleTabGrid);
      break;
    case TabGridPage::TabGridPageTabGroups:
      base::UmaHistogramBoolean(kUMATabSwitcherIdleTabGroupsHistogram,
                                _idleTabGroupsPage);
      break;
  }
}

// Resets idle page status.
- (void)resetIdlePageStatus {
  _idleTabGrid = YES;
  // `_idleTabGroupsPage` is set to 'YES' if the "Done" button has been tapped
  // from the tab groups page or if the page has changed.
  _idleTabGroupsPage = NO;
}

// Updates the content insets on all grid view controllers without adjusting
// scroll position or posting accessibility notifications.
- (void)updateGridViewContentInsets {
  IncognitoGridViewController* incognitoGrid = self.incognitoTabsViewController;
  RegularGridViewController* regularGrid = self.regularTabsViewController;
  UIEdgeInsets gridInsets = [self calculateInsetsForGridView];
  incognitoGrid.contentInsets = gridInsets;
  regularGrid.contentInsets =
      [self calculateInsetsForRegularGridViewWithBaseInsets:gridInsets];
  self.tabGroupsPanelViewController.contentInsets = gridInsets;
  // The pages' own safe areas aren't updated as the scroll view pages, so pass
  // the scroll view's instead.
  UIEdgeInsets safeAreaInsets = self.scrollView.safeAreaInsets;
  incognitoGrid.safeAreaHorizontalInsets = safeAreaInsets;
  regularGrid.safeAreaHorizontalInsets = safeAreaInsets;
}

// Sets the proper insets for the Grid ViewControllers to accommodate for the
// safe area and toolbars.
- (void)setInsetForGridViews {
  // Sync the scroll view offset to the current page value if the scroll view
  // isn't scrolling. Don't animate this.
  if (!self.scrollViewAnimatingContentOffset && !self.scrollView.dragging &&
      !self.scrollView.decelerating) {
    [self scrollToPage:self.currentPage animated:NO];
  }

  [self updateGridViewContentInsets];
}

// Updates `activePage` and scrolls to it with animation. Does not notify
// `self.mutator`.
- (void)setActivePage:(TabGridPage)activePage {
  [self setActivePage:activePage behavior:TabGridScrollBehaviorAnimated];
}

// Updates `activePage` and scrolls according to `behavior`. Does not notify
// `self.mutator`, as callers already drive the page change.
- (void)setActivePage:(TabGridPage)activePage
             behavior:(TabGridScrollBehavior)behavior {
  switch (behavior) {
    case TabGridScrollBehaviorAnimated:
      [self scrollToPage:activePage animated:YES];
      break;
    case TabGridScrollBehaviorInstant:
      [self scrollToPage:activePage animated:NO];
      break;
    case TabGridScrollBehaviorNone:
      // Don't scroll.
      break;
  }
  [self.activityObserver updateLastActiveTabPage:activePage];
  if (activePage != _activePage) {
    // Usually, an active page change is a result of an in-page action happening
    // on a previously non-active page.
    [self tabGridDidPerformAction:TabGridActionType::kInPageAction];
  }
  _activePage = activePage;
}

- (void)setCurrentPage:(TabGridPage)currentPage {
  // Record the idle metric if the previous page was the tab groups page.
  if (_currentPage != currentPage) {
    [self exitSearchModeAndUnfocusSearchBar];
    [self tabGridDidPerformAction:TabGridActionType::kChangePage];
    if (_currentPage == TabGridPageTabGroups) {
      _idleTabGroupsPage = YES;
      [self recordIdlePageStatus];
      _idleTabGroupsPage = NO;
    }
  }

  // Original current page is about to not be visible. Disable it from being
  // focused by VoiceOver.
  self.currentPageViewController.view.accessibilityElementsHidden = YES;
  UIViewController* previousPageVC = self.currentPageViewController;
  _currentPage = currentPage;
  self.currentPageViewController.view.accessibilityElementsHidden = NO;
  [self updateAccessibilityElements];

  if (_mode == TabGridMode::kSearch) {
    // `UIAccessibilityLayoutChangedNotification` doesn't change the current
    // item focused by the voiceOver if the notification argument provided with
    // it is `nil`. In search mode, the item focused by the voiceOver needs to
    // be reset and to do that `UIAccessibilityScreenChangedNotification` should
    // be posted instead.
    UIAccessibilityPostNotification(UIAccessibilityScreenChangedNotification,
                                    nil);
    // If the search mode is active. the previous page should have the result
    // gesture recognizer installed, make sure to move the gesture recognizer to
    // the new page's view.
    [previousPageVC.view
        removeGestureRecognizer:self.searchResultPanRecognizer];
    [self.currentPageViewController.view
        addGestureRecognizer:self.searchResultPanRecognizer];
  } else {
    UIAccessibilityPostNotification(UIAccessibilityLayoutChangedNotification,
                                    nil);
  }
  // Dismiss IPH if not on regular page.
  if (currentPage != TabGridPage::TabGridPageRegularTabs) {
    [self.swipeToIncognitoIPH
        dismissWithReason:IPHDismissalReasonType::
                              kTappedOutsideIPHAndAnchorView];
  }
  if (IsPinnedTabsEnabled()) {
    const BOOL pinnedTabsAvailable =
        currentPage == TabGridPage::TabGridPageRegularTabs &&
        _mode == TabGridMode::kNormal;
    [self.pinnedTabsViewController pinnedTabsAvailable:pinnedTabsAvailable];
  }
  [self updateToolbarsAppearance];
  [self.delegate tabGridViewController:self didChangeCurrentPage:currentPage];
}

// Sets the value of `currentPage`, adjusting the position of the scroll view
// to match. If `animated` is YES, the scroll view change may animate; if it is
// NO, it will never animate.
- (void)scrollToPage:(TabGridPage)targetPage animated:(BOOL)animated {
  // This method should never early return if `targetPage` == `_currentPage`;
  // the ivar may have been set before the scroll view could be updated. Calling
  // this method should always update the scroll view's offset if possible.

  // When VoiceOver is running, the animation can cause state to get out of
  // sync. If the user swipes right during the animation, the VoiceOver cursor
  // goes to the old page, instead of the new page. See crbug.com/978673 for
  // more details.
  if (UIAccessibilityIsVoiceOverRunning()) {
    animated = NO;
  }

  // If the view isn't loaded yet, just do bookkeeping on `currentPage`.
  if (!self.viewLoaded) {
    self.currentPage = targetPage;
    return;
  }

  CGFloat pageWidth = self.scrollView.frame.size.width;
  NSUInteger pageIndex = GetPageIndexFromPage(targetPage);
  CGPoint targetOffset = CGPointMake(pageIndex * pageWidth, 0);
  BOOL changed = self.currentPage != targetPage;
  BOOL scrolled =
      !CGPointEqualToPoint(self.scrollView.contentOffset, targetOffset);

  // If the view is visible and `animated` is YES, animate the change.
  // Otherwise don't.
  if (!self.viewVisible || !animated) {
    [self setScrollViewAndToolbarContentOffset:targetOffset animated:NO];
    self.currentPage = targetPage;
    // Important updates (e.g., button configurations, incognito visibility) are
    // made at the end of scrolling animations after `self.currentPage` is set.
    // Since this codepath has no animations, updates must be called manually.
    [self broadcastIncognitoContentVisibility];
  } else {
    // Only set `scrollViewAnimatingContentOffset` to YES if there's an actual
    // change in the contentOffset, as `-scrollViewDidEndScrollingAnimation:` is
    // never called if the animation does not occur.
    if (scrolled) {
      [self setScrollViewAndToolbarContentOffset:targetOffset animated:YES];
      _scrollAnimationTargetPage = targetPage;
      // `self.currentPage` is set in scrollViewDidEndScrollingAnimation:
    } else {
      if (self.scrollViewAnimatingContentOffset) {
        // Cancel any in-flight scroll animation targeting another page before
        // `scrollView.contentOffset` has moved away from `targetOffset`;
        // otherwise the animation still finishes on the intermediate page and
        // `scrollViewDidEndScrollingAnimation:` sets `self.currentPage` to it.
        [self setScrollViewAndToolbarContentOffset:targetOffset animated:NO];
      }
      self.currentPage = targetPage;
      if (changed) {
        // When there is no scrolling and the page changed, it can be due to
        // the user dragging the slider and dropping it right on the spot.
        // Something easy to reproduce with the two edges (incognito / tabs
        // groups), but also possible with middle position (normal).
        [self broadcastIncognitoContentVisibility];
      }
    }
  }
}

- (UIViewController*)currentPageViewController {
  switch (self.currentPage) {
    case TabGridPageIncognitoTabs:
      return self.incognitoTabsViewController
                 ? self.incognitoTabsViewController
                 : self.incognitoDisabledGridViewController;
    case TabGridPageRegularTabs:
      return self.regularTabsViewController
                 ? self.regularTabsViewController
                 : self.regularDisabledGridViewController;
    case TabGridPage::TabGridPageTabGroups:
      return self.tabGroupsPanelViewController
                 ? self.tabGroupsPanelViewController
                 : self.tabGroupsDisabledGridViewController;
  }
}

- (void)setScrollViewAnimatingContentOffset:
    (BOOL)scrollViewAnimatingContentOffset {
  if (!scrollViewAnimatingContentOffset) {
    _scrollAnimationTargetPage.reset();
  }
  if (_scrollViewAnimatingContentOffset == scrollViewAnimatingContentOffset) {
    return;
  }
  _scrollViewAnimatingContentOffset = scrollViewAnimatingContentOffset;
}

// Adds the scroll view and its content and sets constraints.
- (void)setupScrollView {
  UIScrollView* scrollView = [[UIScrollView alloc] init];
  scrollView.translatesAutoresizingMaskIntoConstraints = NO;
  scrollView.pagingEnabled = YES;
  scrollView.showsHorizontalScrollIndicator = NO;
  scrollView.delegate = self;
  // Ensures that scroll view does not add additional margins based on safe
  // areas.
  scrollView.contentInsetAdjustmentBehavior =
      UIScrollViewContentInsetAdjustmentNever;

  [self addChildViewController:self.incognitoGridContainerViewController];
  [self addChildViewController:self.regularGridContainerViewController];
  [self addChildViewController:self.tabGroupsGridContainerViewController];
  UIStackView* gridsStack = [[UIStackView alloc] initWithArrangedSubviews:@[
    self.incognitoGridContainerViewController.view,
    self.regularGridContainerViewController.view,
    self.tabGroupsGridContainerViewController.view
  ]];
  gridsStack.translatesAutoresizingMaskIntoConstraints = NO;
  gridsStack.distribution = UIStackViewDistributionEqualSpacing;

  [scrollView addSubview:gridsStack];
  [self.view addSubview:scrollView];
  [self.incognitoGridContainerViewController
      didMoveToParentViewController:self];
  [self.regularGridContainerViewController didMoveToParentViewController:self];
  [self.tabGroupsGridContainerViewController
      didMoveToParentViewController:self];

  self.scrollView = scrollView;
  self.scrollView.scrollEnabled = YES;
  self.scrollView.accessibilityIdentifier = kTabGridScrollViewIdentifier;
  NSArray* constraints = @[
    [self.incognitoGridContainerViewController.view.widthAnchor
        constraintEqualToAnchor:self.view.widthAnchor],
    [self.regularGridContainerViewController.view.widthAnchor
        constraintEqualToAnchor:self.view.widthAnchor],
    [self.tabGroupsGridContainerViewController.view.widthAnchor
        constraintEqualToAnchor:self.view.widthAnchor],

    [scrollView.topAnchor constraintEqualToAnchor:self.view.topAnchor],
    [scrollView.bottomAnchor constraintEqualToAnchor:self.view.bottomAnchor],
    [scrollView.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
    [scrollView.trailingAnchor
        constraintEqualToAnchor:self.view.trailingAnchor],

    [gridsStack.topAnchor constraintEqualToAnchor:scrollView.topAnchor],
    [gridsStack.bottomAnchor constraintEqualToAnchor:scrollView.bottomAnchor],
    [gridsStack.leadingAnchor constraintEqualToAnchor:scrollView.leadingAnchor],
    [gridsStack.trailingAnchor
        constraintEqualToAnchor:scrollView.trailingAnchor],
    [gridsStack.heightAnchor constraintEqualToAnchor:scrollView.heightAnchor],
  ];
  [NSLayoutConstraint activateConstraints:constraints];
}

// Adds the top toolbar and sets constraints.
- (void)setupTopToolbar {
  UIView* topToolbar = self.topToolbar;
  CHECK(topToolbar);

  [self.view addSubview:topToolbar];

  [NSLayoutConstraint activateConstraints:@[
    [topToolbar.topAnchor
        constraintEqualToAnchor:self.view.safeAreaLayoutGuide.topAnchor],
    [topToolbar.leadingAnchor constraintEqualToAnchor:self.view.leadingAnchor],
    [topToolbar.trailingAnchor
        constraintEqualToAnchor:self.view.trailingAnchor],
  ]];

  if (@available(iOS 26, *)) {
    _topToolbarBackground = [[TabGridToolbarBackgroundView alloc]
        initWithPosition:TabGridToolbarBackgroundPosition::kTop];
    _topToolbarBackground.translatesAutoresizingMaskIntoConstraints = NO;
  }
}

// Adds the bottom toolbar and sets constraints.
- (void)setupBottomToolbar {
  UIView* bottomToolbar = self.bottomToolbar;
  CHECK(bottomToolbar);

  [self.view addSubview:bottomToolbar];

  _bottomToolbarBottomConstraint = [bottomToolbar.bottomAnchor
      constraintEqualToAnchor:self.view.bottomAnchor
                     constant:-[self appBarBottomOffset]];

  [NSLayoutConstraint activateConstraints:@[
    [bottomToolbar.leadingAnchor
        constraintEqualToAnchor:self.view.leadingAnchor],
    [bottomToolbar.trailingAnchor
        constraintEqualToAnchor:self.view.trailingAnchor],
    _bottomToolbarBottomConstraint,
  ]];

  [self.layoutGuideCenter referenceView:bottomToolbar
                              underName:kTabGridBottomToolbarGuide];

  _bottomToolbarBackground = [[TabGridToolbarBackgroundView alloc]
      initWithPosition:TabGridToolbarBackgroundPosition::kBottom];
  _bottomToolbarBackground.translatesAutoresizingMaskIntoConstraints = NO;
}

// Adds the PinnedTabsViewController and sets constraints.
- (void)setupPinnedTabsViewController {
  PinnedTabsViewController* pinnedTabsViewController =
      self.pinnedTabsViewController;
  pinnedTabsViewController.delegate = self;

  [self addChildViewController:pinnedTabsViewController];
  [self.view addSubview:pinnedTabsViewController.view];
  [pinnedTabsViewController didMoveToParentViewController:self];

  [self updatePinnedTabsViewControllerConstraints];
}

- (void)configureViewControllerForCurrentSizeClassesAndPage {
  self.configuration = TabGridConfigurationFloatingButton;
  if ([self shouldUseCompactLayout] || _mode == TabGridMode::kSelection) {
    // The bottom toolbar configuration is applied when the UI is narrow but
    // vertically long or the selection mode is enabled.
    self.configuration = TabGridConfigurationBottomToolbar;
  }
}

// Tells the appropriate delegate to create a new item, and then tells the
// presentation delegate to show the new item.
- (void)openNewTabInPage:(TabGridPage)page focusOmnibox:(BOOL)focusOmnibox {
  // Guard against opening new tabs in a page that is disabled. It is the job
  // of the caller to make sure to not open a new tab in a page that can't
  // perform the action. For example, it is an error to attempt to open a new
  // tab in the incognito page when incognito is disabled by policy.
  CHECK([self canPerformOpenNewTabActionForDestinationPage:page]);

  switch (page) {
    case TabGridPageIncognitoTabs:
      [self.incognitoTabsViewController prepareForDismissal];
      [self.incognitoGridHandler addNewItem];
      break;
    case TabGridPageRegularTabs:
      [self.regularTabsViewController prepareForDismissal];
      [self.regularGridHandler addNewItem];
      break;
    case TabGridPageTabGroups:
      NOTREACHED() << "It is invalid to open a new tab in Tab Groups.";
  }
  self.activePage = page;
  [self.tabPresentationDelegate showActiveTabInPage:page
                                       focusOmnibox:focusOmnibox];
}

// Creates and shows a new regular tab.
- (void)openNewRegularTabForKeyboardCommand {
  [self.handler dismissModalDialogsWithCompletion:nil];
  [self openNewTabInPage:TabGridPageRegularTabs focusOmnibox:YES];
  base::RecordAction(
      base::UserMetricsAction("MobileTabGridCreateRegularTabKeyboard"));
}

// Creates and shows a new incognito tab.
- (void)openNewIncognitoTabForKeyboardCommand {
  [self.handler dismissModalDialogsWithCompletion:nil];
  [self openNewTabInPage:TabGridPageIncognitoTabs focusOmnibox:YES];
  base::RecordAction(
      base::UserMetricsAction("MobileTabGridCreateIncognitoTabKeyboard"));
}

// Creates and shows a new tab in the current page.
- (void)openNewTabInCurrentPageForKeyboardCommand {
  switch (self.currentPage) {
    case TabGridPageIncognitoTabs:
      [self openNewIncognitoTabForKeyboardCommand];
      break;
    case TabGridPageRegularTabs:
      [self openNewRegularTabForKeyboardCommand];
      break;
    case TabGridPageTabGroups:
      NOTREACHED() << "It is invalid to open a new tab from Tab Groups.";
  }
}

// Closes the current active tab.
- (void)closeTabForKeyboardCommand {
  [self.delegate closeCurrentTab];
}

// Broadcasts whether incognito tabs are showing.
- (void)broadcastIncognitoContentVisibility {
  // It is programmer error to broadcast incognito content visibility when the
  // view is not visible.
  if (!self.viewVisible) {
    return;
  }
  BOOL incognitoContentVisible =
      (self.currentPage == TabGridPageIncognitoTabs &&
       !self.incognitoTabsViewController.gridEmpty);
  [self.handler setIncognitoContentVisible:incognitoContentVisible];
}

- (void)setupSearchUI {
  self.scrimView = [[UIControl alloc] init];
  self.scrimView.backgroundColor =
      [UIColor colorNamed:kDarkerScrimBackgroundColor];
  self.scrimView.translatesAutoresizingMaskIntoConstraints = NO;
  self.scrimView.accessibilityIdentifier = kTabGridScrimIdentifier;
  [self.scrimView addTarget:self
                     action:@selector(quitSearchMode)
           forControlEvents:UIControlEventTouchUpInside];
  // Add a gesture recognizer to identify when the user interactions with the
  // search results.
  self.searchResultPanRecognizer =
      [[UIPanGestureRecognizer alloc] initWithTarget:self.view
                                              action:@selector(endEditing:)];
  self.searchResultPanRecognizer.cancelsTouchesInView = NO;
  self.searchResultPanRecognizer.delegate = self;
}

// Shows scrim overlay.
- (void)showScrim {
  self.scrimView.alpha = 0.0f;
  self.scrimView.hidden = NO;
  if (!self.scrimView.superview) {
    [self.view insertSubview:self.scrimView aboveSubview:self.scrollView];
    AddSameConstraints(self.scrimView, self.view);
    [self.view layoutIfNeeded];
  }
  [self updateAccessibilityElements];
  self.currentPageViewController.accessibilityElementsHidden = YES;
  __weak __typeof(self) weakSelf = self;
  [UIView animateWithDuration:kAnimationDuration.InSecondsF()
      animations:^{
        TabGridViewController* strongSelf = weakSelf;
        if (!strongSelf) {
          return;
        }
        strongSelf.scrimView.alpha = 1.0f;
      }
      completion:^(BOOL finished) {
        TabGridViewController* strongSelf = weakSelf;
        if (!strongSelf) {
          return;
        }
        strongSelf.currentPageViewController.accessibilityElementsHidden = YES;
      }];
}

// Hides scrim overlay.
- (void)hideScrim {
  __weak TabGridViewController* weakSelf = self;
  [UIView animateWithDuration:kAnimationDuration.InSecondsF()
      animations:^{
        TabGridViewController* strongSelf = weakSelf;
        if (!strongSelf) {
          return;
        }

        strongSelf.scrimView.alpha = 0.0f;
      }
      completion:^(BOOL finished) {
        TabGridViewController* strongSelf = weakSelf;
        if (!strongSelf) {
          return;
        }
        strongSelf.scrimView.hidden = YES;
        [strongSelf updateAccessibilityElements];
        strongSelf.currentPageViewController.accessibilityElementsHidden = NO;
      }];
}

// Updates the appearance of the toolbars based on the scroll position of the
// currently active Grid.
- (void)updateToolbarsAppearance {
  CGFloat remainingScrollDistanceTop;
  CGFloat remainingScrollDistanceBottom;
  switch (self.currentPage) {
    case TabGridPageIncognitoTabs:
      remainingScrollDistanceTop =
          self.incognitoTabsViewController.remainingScrollDistanceTop;
      remainingScrollDistanceBottom =
          self.incognitoTabsViewController.remainingScrollDistanceBottom;
      break;
    case TabGridPageRegularTabs:
      remainingScrollDistanceTop =
          self.regularTabsViewController.remainingScrollDistanceTop;
      remainingScrollDistanceBottom =
          self.regularTabsViewController.remainingScrollDistanceBottom;
      break;
    case TabGridPage::TabGridPageTabGroups:
      remainingScrollDistanceTop =
          self.tabGroupsPanelViewController.remainingScrollDistanceTop;
      remainingScrollDistanceBottom =
          self.tabGroupsPanelViewController.remainingScrollDistanceBottom;
      break;
  }
  // Update modern background views when attached to the view hierarchy,
  // otherwise fall back to legacy discrete edge state updates on the toolbars
  // (e.g. on iPad / non-compact layout where the background views are
  // detached).
  if (_topToolbarBackground && _topToolbarBackground.superview) {
    _topToolbarBackground.remainingScrollDistance = remainingScrollDistanceTop;
  } else {
    [self.topToolbar
        setScrollViewScrolledToEdge:remainingScrollDistanceTop <= 0];
  }
  if (_bottomToolbarBackground && _bottomToolbarBackground.superview) {
    _bottomToolbarBackground.remainingScrollDistance =
        remainingScrollDistanceBottom;
  } else {
    [self.bottomToolbar
        setScrollViewScrolledToEdge:remainingScrollDistanceBottom <= 0];
  }
}

- (void)reportTabSelectionTime {
  if (self.tabGridEnterTime.is_null()) {
    // The enter time was not recorded. Bail out.
    return;
  }
  base::TimeDelta duration = base::TimeTicks::Now() - self.tabGridEnterTime;
  base::UmaHistogramLongTimes("IOS.TabSwitcher.TimeSpentOpeningExistingTab",
                              duration);
  self.tabGridEnterTime = base::TimeTicks();
}

// Returns YES if the switcher page is enabled. For example, the page may be
// disabled by policy, in which case NO is returned.
- (BOOL)isPageEnabled:(TabGridPage)page {
  switch (page) {
    case TabGridPageIncognitoTabs:
      return _pageConfiguration !=
             TabGridPageConfiguration::kIncognitoPageDisabled;
    case TabGridPageRegularTabs:
    case TabGridPageTabGroups:
      return _pageConfiguration != TabGridPageConfiguration::kIncognitoPageOnly;
  }
}

// Returns YES if a new tab action that targets the `destinationPage` can be
// performed. The _currentPage can be the same page as the `destinationPage`.
- (BOOL)canPerformOpenNewTabActionForDestinationPage:
    (TabGridPage)destinationPage {
  if (destinationPage == TabGridPageIncognitoTabs &&
      self.incognitoTabsViewController.contentNeedsAuthentication) {
    return NO;
  }
  return [self isPageEnabled:destinationPage] &&
         self.currentPage != TabGridPageTabGroups;
}

// Returns YES if a close tab action that targets the active page can be
// performed.
- (BOOL)canPerformCloseTab {
  switch (self.activePage) {
    case TabGridPageIncognitoTabs:
      return !self.incognitoTabsViewController.isGridEmpty &&
             !self.incognitoTabsViewController.contentNeedsAuthentication;
    case TabGridPageRegularTabs:
      return !self.regularTabsViewController.isGridEmpty ||
             (self.pinnedTabsViewController &&
              !self.pinnedTabsViewController.isCollectionEmpty);
    case TabGridPageTabGroups:
      return NO;
  }
}

// Returns transition layout provider for the regular tabs page.
- (TabGridTransitionItem*)transitionItemForRegularActiveCell {
  if (IsPinnedTabsEnabled() && self.pinnedTabsViewController.hasSelectedCell) {
    return [self.pinnedTabsViewController transitionItemForActiveCell];
  }

  return [self.regularTabsViewController transitionItemForActiveCell];
}

// Quit search mode.
- (void)quitSearchMode {
  [self.mutator quitSearchMode];
}

// Exits search mode if active and unfocuses the search bar.
- (void)exitSearchModeAndUnfocusSearchBar {
  if (_mode == TabGridMode::kSearch) {
    [self quitSearchMode];
  }
  [self.topToolbar unfocusSearchBar];
}

// Called when a drag will begin.
- (void)dragSessionWillBegin {
  self.dragSessionInProgress = YES;
  [self.mutator dragAndDropSessionStarted];

  // Actions on both bars should be disabled during dragging.
  self.topToolbar.pageControl.userInteractionEnabled = NO;
}

- (void)updateConstraintsOnTraitChange {
  if (IsPinnedTabsEnabled()) {
    [self updatePinnedTabsViewControllerConstraints];
  }
  if ([self.swipeToIncognitoIPH superview] == self.view) {
    self.swipeToIncognitoIPHBottomConstraint.active = NO;
    self.swipeToIncognitoIPHBottomConstraint =
        [self.swipeToIncognitoIPH.bottomAnchor
            constraintEqualToAnchor:[self shouldUseCompactLayout]
                                        ? self.bottomToolbar.topAnchor
                                        : self.regularTabsViewController.view
                                              .bottomAnchor];

    self.swipeToIncognitoIPHBottomConstraint.active = YES;
  }
}

// Helper method for dismissal block when attempting to show the Gemini floaty
// if invoked.
- (void)showGeminiFloatyIfInvoked {
  // Sheet swipe gesture triggers [dismissViewControllerAnimated:completion:].
  // Check if the presented view was truly dismissed which can be implied by
  // `presentedViewController` == nil or the scene is no longer active.
  if (self.presentedViewController ||
      self.view.window.windowScene.activationState !=
          UISceneActivationStateForegroundActive) {
    return;
  }
  if (IsPageActionMenuEnabled() && !IsIOSGeminiBottomSheetMigrationEnabled()) {
    [self.geminiHandler
        updateFloatyVisibilityIfEligibleAnimated:NO
                                      fromSource:gemini::FloatyUpdateSource::
                                                     ViewTransition];
  }
}

#pragma mark - UIGestureRecognizerDelegate

- (BOOL)gestureRecognizer:(UIGestureRecognizer*)gestureRecognizer
    shouldRecognizeSimultaneouslyWithGestureRecognizer:
        (UIGestureRecognizer*)otherGestureRecognizer {
  if (gestureRecognizer == self.searchResultPanRecognizer) {
    return YES;
  }
  return NO;
}

#pragma mark - UISearchBarDelegate

- (void)searchBarTextDidBeginEditing:(UISearchBar*)searchBar {
  _searchText = searchBar.text;
  [self updateScrimVisibilityForText:searchBar.text];
  [self.currentPageViewController.view
      addGestureRecognizer:self.searchResultPanRecognizer];
}

- (void)searchBarTextDidEndEditing:(UISearchBar*)searchBar {
  [self.currentPageViewController.view
      removeGestureRecognizer:self.searchResultPanRecognizer];
}

- (void)searchBarSearchButtonClicked:(UISearchBar*)searchBar {
  [searchBar resignFirstResponder];
}

- (void)searchBar:(UISearchBar*)searchBar textDidChange:(NSString*)searchText {
  if ([_searchText isEqualToString:searchText]) {
    // It seems that in some cases, the keyboard is triggered twice in the same
    // runloop. This is a tentative fix to avoid trigger duplicate updates. See
    // crbug.com/336515391.
    return;
  }

  // Exit early if the Tab Grid Mode is incompatible with the search bar.
  if (_mode != TabGridMode::kSearch) {
    return;
  }

  _searchText = searchText;
  searchBar.searchTextField.accessibilityIdentifier =
      [kTabGridSearchTextFieldIdentifierPrefix
          stringByAppendingString:searchText ?: @""];
  [self updateScrimVisibilityForText:searchText];
  switch (self.currentPage) {
    case TabGridPageIncognitoTabs:
      self.incognitoTabsViewController.searchText = searchText;
      [self updateSearchGrid:self.incognitoGridHandler
              withSearchText:searchText];
      break;
    case TabGridPageRegularTabs:
      self.regularTabsViewController.searchText = searchText;
      [self updateSearchGrid:self.regularGridHandler withSearchText:searchText];
      break;
    case TabGridPage::TabGridPageTabGroups:
      NOTREACHED() << "Tab Groups doesn't support searching";
  }
}

- (void)updateSearchGrid:(id<GridCommands>)tabsDelegate
          withSearchText:(NSString*)searchText {
  if (searchText.length) {
    [tabsDelegate searchItemsWithText:searchText];
  } else {
    // The expectation from searchItemsWithText is to search tabs from all
    // the available windows to the app. However in the case of empy string
    // the grid should revert back to its original state so it doesn't
    // display all the tabs from all the available windows.
    [tabsDelegate resetToAllItems];
  }
}

- (void)updateScrimVisibilityForText:(NSString*)searchText {
  if (_mode != TabGridMode::kSearch) {
    return;
  }
  if (searchText.length == 0) {
    self.isPerformingSearch = NO;
    [self showScrim];
  } else if (!self.isPerformingSearch) {
    self.isPerformingSearch = YES;
    // If no results have been presented yet, then hide the scrim to present
    // the results.
    [self hideScrim];
  }
}

// Calculates the proper insets for a Tab Grid panel to accommodate for the safe
// area and toolbar.
- (UIEdgeInsets)calculateInsetsForGridView {
  CGFloat bottomInset = 0;
  CGFloat appBarOffset = [self appBarBottomOffset];
  if (appBarOffset > 0) {
    bottomInset = appBarOffset + self.bottomToolbar.intrinsicContentSize.height;
  } else {
    // The content inset of the tab grids must be modified so that the toolbars
    // do not obscure the tabs. This may change depending on orientation.
    bottomInset = self.configuration == TabGridConfigurationBottomToolbar
                      ? self.bottomToolbar.intrinsicContentSize.height
                      : 0;
    bottomInset += self.scrollView.safeAreaInsets.bottom;
  }

  CGFloat topInset = 0;
  if ([self isTopToolbarHiddenForVerticalSidebar]) {
    // Keeps the last row of the grid above the floating page control.
    bottomInset += self.topToolbar.pageControl.intrinsicContentSize.height +
                   2 * kFloatingPageControlMargin;
  } else {
    topInset = self.topToolbar.intrinsicContentSize.height;
  }
  UIEdgeInsets inset = UIEdgeInsetsMake(topInset, 0, bottomInset, 0);
  inset.left = self.scrollView.safeAreaInsets.left;
  inset.right = self.scrollView.safeAreaInsets.right;
  inset.top += self.scrollView.safeAreaInsets.top;

  if (self.layoutState.appBarPosition == AppBarPosition::kRight) {
    inset.right += AppBarHeightLandscape();
  } else if (self.layoutState.appBarPosition == AppBarPosition::kLeft) {
    inset.left += AppBarHeightLandscape();
  }

  return inset;
}

// Calculates the proper insets for the Regular Grid ViewController by adding
// the Pinned Tabs tray height to `baseInsets` when pinned tabs are visible.
- (UIEdgeInsets)calculateInsetsForRegularGridViewWithBaseInsets:
    (UIEdgeInsets)baseInsets {
  if (IsPinnedTabsEnabled() && self.pinnedTabsViewController.visible) {
    CGFloat pinnedViewHeight =
        self.pinnedTabsViewController.view.bounds.size.height;
    baseInsets.bottom += pinnedViewHeight + kPinnedViewBottomPadding;
  }

  return baseInsets;
}

#pragma mark - TabGroupsPanelViewControllerUIDelegate

- (void)tabGroupsPanelViewControllerDidScroll:
    (TabGroupsPanelViewController*)tabGroupsPanelViewController {
  [self updateToolbarsAppearance];
}

#pragma mark - PinnedTabsViewControllerDelegate

- (void)pinnedTabsViewController:
            (PinnedTabsViewController*)pinnedTabsViewController
             didSelectItemWithID:(web::WebStateID)itemID {
  base::RecordAction(base::UserMetricsAction("MobileTabGridPinnedTabSelected"));
  // Record how long it took to select an item.
  [self reportTabSelectionTime];

  [self.regularGridHandler
            selectItemWithID:itemID
                 pinnedState:WebStateSearchCriteria::PinnedState::kPinned
      isFirstActionOnTabGrid:[self status]];

  self.activePage = self.currentPage;
  [self tabGridDidPerformAction:TabGridActionType::kInPageAction];

  [self.tabPresentationDelegate showActiveTabInPage:self.currentPage
                                       focusOmnibox:NO];
}

- (void)pinnedTabsViewControllerVisibilityDidChange:
    (PinnedTabsViewController*)pinnedTabsViewController {
  [self updateAccessibilityElements];
  UIEdgeInsets insets = [self calculateInsetsForRegularGridViewWithBaseInsets:
                                  [self calculateInsetsForGridView]];
  [UIView animateWithDuration:kPinnedViewInsetAnimationTime
                   animations:^{
                     self.regularTabsViewController.contentInsets = insets;
                   }];
}

- (void)pinnedTabsViewControllerDidMoveItem:
    (PinnedTabsViewController*)pinnedTabsViewController {
  [self tabGridDidPerformAction:TabGridActionType::kInPageAction];
}

- (void)pinnedTabsViewController:(BaseGridViewController*)gridViewController
             didRemoveItemWithID:(web::WebStateID)itemID {
  [self tabGridDidPerformAction:TabGridActionType::kInPageAction];
}

- (void)pinnedViewControllerDropAnimationWillBegin:
    (PinnedTabsViewController*)pinnedTabsViewController {
  self.regularTabsViewController.dropAnimationInProgress = YES;
}

- (void)pinnedViewControllerDropAnimationDidEnd:
    (PinnedTabsViewController*)pinnedTabsViewController {
  self.regularTabsViewController.dropAnimationInProgress = NO;
}

- (void)pinnedViewControllerDragSessionWillBegin:
    (PinnedTabsViewController*)pinnedTabsViewController {
  self.dragSessionInProgress = YES;
  [self.mutator dragAndDropSessionStarted];
}

- (void)pinnedViewControllerDragSessionDidEnd:
    (PinnedTabsViewController*)pinnedTabsViewController {
  self.dragSessionInProgress = NO;
  [self.mutator dragAndDropSessionEnded];
}

- (void)pinnedViewControllerDidRequestContextMenu:
    (PinnedTabsViewController*)pinnedTabsViewController {
  [self tabGridDidPerformAction:TabGridActionType::kInPageAction];
}

#pragma mark - GridViewControllerDelegate

- (void)gridViewController:(BaseGridViewController*)gridViewController
       didSelectItemWithID:(web::WebStateID)itemID {
  // Check that the current page matches the grid view being interacted with.
  BOOL isOnRegularTabsPage = self.currentPage == TabGridPageRegularTabs;
  BOOL isOnIncognitoTabsPage = self.currentPage == TabGridPageIncognitoTabs;
  BOOL isOnTabGroupsPage = self.currentPage == TabGridPageTabGroups;
  BOOL gridIsRegularTabs = gridViewController == self.regularTabsViewController;
  BOOL gridIsIncognitoTabs =
      gridViewController == self.incognitoTabsViewController;
  if ((isOnRegularTabsPage && !gridIsRegularTabs) ||
      (isOnIncognitoTabsPage && !gridIsIncognitoTabs) || isOnTabGroupsPage) {
    return;
  }

  if (_mode == TabGridMode::kSelection) {
    return;
  }

  id<GridCommands> tabsDelegate;
  if (gridViewController == self.regularTabsViewController) {
    tabsDelegate = self.regularGridHandler;
    base::RecordAction(base::UserMetricsAction("MobileTabGridOpenRegularTab"));
    if (_mode == TabGridMode::kSearch) {
      base::RecordAction(
          base::UserMetricsAction("MobileTabGridOpenRegularTabSearchResult"));
    }
  } else if (gridViewController == self.incognitoTabsViewController) {
    tabsDelegate = self.incognitoGridHandler;
    base::RecordAction(
        base::UserMetricsAction("MobileTabGridOpenIncognitoTab"));
    if (_mode == TabGridMode::kSearch) {
      base::RecordAction(
          base::UserMetricsAction("MobileTabGridOpenIncognitoTabSearchResult"));
    }
  }
  // Record how long it took to select an item.
  [self reportTabSelectionTime];

  // Check if the tab being selected is already selected.
  BOOL alreadySelected = [tabsDelegate isItemWithIDSelected:itemID];

  [tabsDelegate selectItemWithID:itemID
                     pinnedState:WebStateSearchCriteria::PinnedState::kAny
          isFirstActionOnTabGrid:[self status]];

  if (!alreadySelected) {
    [self tabGridDidPerformAction:TabGridActionType::kInPageAction];
  }

  if (_mode == TabGridMode::kSearch) {
    if (![tabsDelegate isItemWithIDSelected:itemID]) {
      // That can happen when the search result that was selected is from
      // another window. In that case don't change the active page for this
      // window and don't show the tab group view.
      base::RecordAction(base::UserMetricsAction(
          "MobileTabGridOpenTabGroupSearchResultInAnotherWindow"));
      return;
    } else {
      // Make sure that the keyboard is dismissed before starting the transition
      // to the selected tab.
      [self.view endEditing:YES];
    }
  }

  [self.tabPresentationDelegate showActiveTabInPage:self.currentPage
                                       focusOmnibox:NO];
}

- (void)gridViewController:(BaseGridViewController*)gridViewController
            didSelectGroup:(const TabGroup*)group {
  // Check that the current page matches the grid view being interacted with.
  BOOL isOnRegularTabsPage = self.currentPage == TabGridPageRegularTabs;
  BOOL isOnIncognitoTabsPage = self.currentPage == TabGridPageIncognitoTabs;
  BOOL isOnTabGroupsPage = self.currentPage == TabGridPageTabGroups;
  BOOL gridIsRegularTabs = gridViewController == self.regularTabsViewController;
  BOOL gridIsIncognitoTabs =
      gridViewController == self.incognitoTabsViewController;
  if ((isOnRegularTabsPage && !gridIsRegularTabs) ||
      (isOnIncognitoTabsPage && !gridIsIncognitoTabs) || isOnTabGroupsPage) {
    return;
  }

  if (_mode == TabGridMode::kSelection) {
    return;
  }

  id<GridCommands> tabsDelegate;
  if (gridViewController == self.regularTabsViewController) {
    tabsDelegate = self.regularGridHandler;
    base::RecordAction(
        base::UserMetricsAction("MobileTabGridOpenRegularTabGroup"));
    if (_mode == TabGridMode::kSearch) {
      base::RecordAction(base::UserMetricsAction(
          "MobileTabGridOpenRegularTabGroupSearchResult"));
    }
  } else if (gridViewController == self.incognitoTabsViewController) {
    tabsDelegate = self.incognitoGridHandler;
    base::RecordAction(
        base::UserMetricsAction("MobileTabGridOpenIncognitoTabGroup"));
    if (_mode == TabGridMode::kSearch) {
      base::RecordAction(base::UserMetricsAction(
          "MobileTabGridOpenIncognitoTabGroupSearchResult"));
    }
  }

  [self tabGridDidPerformAction:TabGridActionType::kInPageAction];

  [tabsDelegate selectTabGroup:group];

  if (_mode == TabGridMode::kSearch) {
    // Make sure that the keyboard is dismissed.
    [self.view endEditing:YES];
  }
}

// TODO(crbug.com/40273478): Remove once inactive tabs do not depends on it
// anymore.
- (void)gridViewController:(BaseGridViewController*)gridViewController
        didCloseItemWithID:(web::WebStateID)itemID {
  // No-op
}

- (void)gridViewControllerDidMoveItem:
    (BaseGridViewController*)gridViewController {
  [self tabGridDidPerformAction:TabGridActionType::kInPageAction];
}

- (void)gridViewController:(BaseGridViewController*)gridViewController
       didRemoveItemWithID:(web::WebStateID)itemID {
  [self tabGridDidPerformAction:TabGridActionType::kInPageAction];
}

- (void)gridViewControllerDragSessionWillBeginForTab:
    (BaseGridViewController*)gridViewController {
  [self dragSessionWillBegin];
  if (IsPinnedTabsEnabled()) {
    [self.pinnedTabsViewController dragSessionEnabled:YES];
  }
}

- (void)gridViewControllerDragSessionWillBeginForTabGroup:
    (BaseGridViewController*)gridViewController {
  [self dragSessionWillBegin];
}

- (void)gridViewControllerDragSessionDidEnd:
    (BaseGridViewController*)gridViewController {
  self.dragSessionInProgress = NO;
  [self.mutator dragAndDropSessionEnded];
  self.topToolbar.pageControl.userInteractionEnabled = YES;

  if (IsPinnedTabsEnabled()) {
    [self.pinnedTabsViewController dragSessionEnabled:NO];
  }
}

- (void)gridViewControllerScrollViewDidScroll:
    (BaseGridViewController*)gridViewController {
  [self updateToolbarsAppearance];
}

- (void)gridViewControllerDropAnimationWillBegin:
    (BaseGridViewController*)gridViewController {
  if (IsPinnedTabsEnabled()) {
    self.pinnedTabsViewController.dropAnimationInProgress = YES;
  }
}

- (void)gridViewControllerDropAnimationDidEnd:
    (BaseGridViewController*)gridViewController {
  if (IsPinnedTabsEnabled()) {
    [self.pinnedTabsViewController dropAnimationDidEnd];
  }
}

- (void)didTapInactiveTabsButtonInGridViewController:
    (BaseGridViewController*)gridViewController {
  if (self.currentPage != TabGridPageRegularTabs) {
    return;
  }
  base::RecordAction(base::UserMetricsAction("MobileTabGridShowInactiveTabs"));
  [self.delegate showInactiveTabs];
  [self tabGridDidPerformAction:TabGridActionType::kInPageAction];
}

- (void)didTapInactiveTabsSettingsLinkInGridViewController:
    (BaseGridViewController*)gridViewController {
  NOTREACHED();
}

- (void)gridViewControllerDidRequestContextMenu:
    (BaseGridViewController*)gridViewController {
  [self tabGridDidPerformAction:TabGridActionType::kInPageAction];
  // The searchBar must relinquish its status as first responder to become
  // interactable again.
  [self.topToolbar unfocusSearchBar];
}

- (void)gridViewControllerDropSessionDidEnter:
    (BaseGridViewController*)gridViewController {
  [self.mutator dragAndDropSessionStarted];
}

- (void)gridViewControllerDropSessionDidExit:
    (BaseGridViewController*)gridViewController {
  [self.mutator dragAndDropSessionEnded];
}

- (void)didTapButtonInActivitySummary:
    (BaseGridViewController*)gridViewController {
  NOTREACHED();
}

#pragma mark - TabGridToolbarsMainTabGridDelegate

- (void)pageControlChangedValue:(id)sender {
  // Map the page control slider position (in the range 0.0-1.0) to an
  // x-offset for the scroll view.
  CGFloat offset = self.topToolbar.pageControl.sliderPosition;
  // In RTL, flip the offset.
  if (UseRTLLayout()) {
    offset = 1.0 - offset;
  }

  // Total space available for the scroll view to scroll (horizontally).
  CGFloat offsetWidth =
      self.scrollView.contentSize.width - self.scrollView.frame.size.width;
  CGPoint contentOffset = self.scrollView.contentOffset;
  // Find the final offset by using `offset` as a fraction of the available
  // scroll width.
  contentOffset.x = offsetWidth * offset;
  self.scrollView.contentOffset = contentOffset;
  [self.topToolbar setBackgroundContentOffset:contentOffset animated:NO];
  [self.bottomToolbar setBackgroundContentOffset:contentOffset animated:NO];
}

- (void)pageControlChangedPageByDrag:(id)sender {
  TabGridPage newPage = self.topToolbar.pageControl.selectedPage;

  // Records when the user uses the pageControl to switch pages.
  [self.mutator pageChanged:newPage
                interaction:TabSwitcherPageChangeInteraction::kControlDrag];
  [self scrollToPage:newPage animated:YES];
}

- (void)pageControlChangedPageByTap:(id)sender {
  TabGridPage newPage = self.topToolbar.pageControl.selectedPage;

  // Records when the user uses the pageControl to switch pages.
  [self.mutator pageChanged:newPage
                interaction:TabSwitcherPageChangeInteraction::kControlTap];
  [self scrollToPage:newPage animated:YES];
}

#pragma mark - DisabledGridViewControllerDelegate

- (void)didTapLinkWithURL:(const GURL&)URL {
  [self.delegate openLinkWithURL:URL];
}

- (bool)isViewControllerSubjectToParentalControls {
  return _isSubjectToParentalControls;
}

#pragma mark - TabGridConsumer

- (void)updateParentalControlStatus:(BOOL)isSubjectToParentalControls {
  _isSubjectToParentalControls = isSubjectToParentalControls;
}

- (void)updateTabGridForIncognitoModeDisabled:(BOOL)isIncognitoModeDisabled {
  BOOL isTabGridUpdated = NO;

  if (isIncognitoModeDisabled &&
      _pageConfiguration == TabGridPageConfiguration::kAllPagesEnabled) {
    _pageConfiguration = TabGridPageConfiguration::kIncognitoPageDisabled;
    isTabGridUpdated = YES;
  } else if (!isIncognitoModeDisabled &&
             _pageConfiguration ==
                 TabGridPageConfiguration::kIncognitoPageDisabled) {
    _pageConfiguration = TabGridPageConfiguration::kAllPagesEnabled;
    isTabGridUpdated = YES;
  }

  if (isTabGridUpdated) {
    [self broadcastIncognitoContentVisibility];
  }
}

- (void)setMode:(TabGridMode)mode {
  if (_mode == mode) {
    return;
  }
  [self tabGridDidPerformAction:TabGridActionType::kInPageAction];
  if (self.swipeToIncognitoIPH) {
    [self.swipeToIncognitoIPH
        dismissWithReason:IPHDismissalReasonType::
                              kTappedOutsideIPHAndAnchorView];
  }

  TabGridMode previousMode = _mode;
  _mode = mode;

  if (previousMode == TabGridMode::kSearch) {
    _searchText = nil;
    self.regularTabsViewController.searchText = nil;
    self.incognitoTabsViewController.searchText = nil;
    [self.regularGridHandler resetToAllItems];
    [self.incognitoGridHandler resetToAllItems];
    [self hideScrim];
  }

  [self configureViewControllerForCurrentSizeClassesAndPage];
  [self updateTopToolbarVisibility];
  [self.view setNeedsLayout];
  self.scrollView.scrollEnabled = (_mode == TabGridMode::kNormal);
  [self updateAccessibilityElements];
}

#pragma mark - UIResponder

// To always be able to register key commands via -keyCommands, the VC must be
// able to become first responder.
- (BOOL)canBecomeFirstResponder {
  return YES;
}

- (NSArray<UIKeyCommand*>*)keyCommands {
  // As they are siblings, expose key commands of child toolbars (topToolbar and
  // bottomToolbar) along with TabGrid key commands.
  if (!self.tabGridState.tabGridVisible) {
    return nil;
  }
  NSMutableArray<UIKeyCommand*>* commands = [NSMutableArray array];
  if (self.topToolbar.keyCommands) {
    [commands addObjectsFromArray:self.topToolbar.keyCommands];
  }
  if (self.bottomToolbar.keyCommands) {
    [commands addObjectsFromArray:self.bottomToolbar.keyCommands];
  }
  [commands addObject:UIKeyCommand.cr_openNewRegularTab];
  [commands addObjectsFromArray:[super keyCommands]];
  return commands;
}

- (id)targetForAction:(SEL)action withSender:(id)sender {
  if (self.presentedViewController || !self.tabGridState.tabGridVisible) {
    return [super targetForAction:action withSender:sender];
  }
  if ([self.topToolbar canPerformAction:action withSender:sender]) {
    return self.topToolbar;
  }
  if ([self.bottomToolbar canPerformAction:action withSender:sender]) {
    return self.bottomToolbar;
  }
  return [super targetForAction:action withSender:sender];
}

- (BOOL)canPerformAction:(SEL)action withSender:(id)sender {
  if (self.presentedViewController || !self.tabGridState.tabGridVisible) {
    return NO;
  }

  if ([self.topToolbar canPerformAction:action withSender:sender]) {
    return YES;
  }
  if ([self.bottomToolbar canPerformAction:action withSender:sender]) {
    return YES;
  }

  if (sel_isEqual(action, @selector(keyCommand_closeTab))) {
    return [self canPerformCloseTab];
  }
  if (sel_isEqual(action, @selector(keyCommand_openNewTab))) {
    return [self canPerformOpenNewTabActionForDestinationPage:self.currentPage];
  }
  if (sel_isEqual(action, @selector(keyCommand_openNewRegularTab))) {
    return [self
        canPerformOpenNewTabActionForDestinationPage:TabGridPageRegularTabs];
  }
  if (sel_isEqual(action, @selector(keyCommand_openNewIncognitoTab))) {
    return [self
        canPerformOpenNewTabActionForDestinationPage:TabGridPageIncognitoTabs];
  }
  if (sel_isEqual(action, @selector(keyCommand_select1)) ||
      sel_isEqual(action, @selector(keyCommand_select2)) ||
      sel_isEqual(action, @selector(keyCommand_select3))) {
    return _viewVisible;
  }
  return [super canPerformAction:action withSender:sender];
}

- (void)validateCommand:(UICommand*)command {
  NSString* newTitle;
  if (command.action == @selector(keyCommand_find)) {
    newTitle = l10n_util::GetNSStringWithFixup(IDS_IOS_KEYBOARD_SEARCH_TABS);
  }
  if (command.action == @selector(keyCommand_select1)) {
    newTitle = l10n_util::GetNSStringWithFixup(
        IDS_IOS_KEYBOARD_GO_TO_INCOGNITO_TAB_GRID);
    command.image = SymbolWithConfiguration(SymbolIncognito, nil);
  }
  if (command.action == @selector(keyCommand_select2)) {
    newTitle = l10n_util::GetNSStringWithFixup(
        IDS_IOS_KEYBOARD_GO_TO_REGULAR_TAB_GRID);
    command.image = SymbolWithConfiguration(SymbolTabs, nil);
  }
  if (command.action == @selector(keyCommand_select3)) {
    newTitle =
        l10n_util::GetNSStringWithFixup(IDS_IOS_KEYBOARD_GO_TO_TAB_GROUPS_GRID);
    command.image = SymbolWithConfiguration(SymbolTabGroups, nil);
  }
  // If a new title was determined, set it on the command.
  if (newTitle.length > 0) {
    command.title = newTitle;
    // Keep the discoverability title in sync.
    command.discoverabilityTitle = newTitle;
  }
  [super validateCommand:command];
}

- (void)keyCommand_openNewTab {
  base::RecordAction(base::UserMetricsAction("MobileKeyCommandOpenNewTab"));
  [self openNewTabInCurrentPageForKeyboardCommand];
}

- (void)keyCommand_closeTab {
  RecordAction(base::UserMetricsAction("MobileKeyCommandCloseTab"));
  __weak TabGridViewController* weakSelf = self;
  [self.handler dismissModalDialogsWithCompletion:^{
    [weakSelf closeTabForKeyboardCommand];
  }];
}

- (void)keyCommand_openNewRegularTab {
  base::RecordAction(
      base::UserMetricsAction("MobileKeyCommandOpenNewRegularTab"));
  [self openNewRegularTabForKeyboardCommand];
}

- (void)keyCommand_openNewIncognitoTab {
  base::RecordAction(
      base::UserMetricsAction("MobileKeyCommandOpenNewIncognitoTab"));
  [self openNewIncognitoTabForKeyboardCommand];
}

- (void)keyCommand_select1 {
  base::RecordAction(
      base::UserMetricsAction("MobileKeyCommandGoToIncognitoTabGrid"));
  [self setCurrentPageAndPageControl:TabGridPageIncognitoTabs animated:YES];
}

- (void)keyCommand_select2 {
  base::RecordAction(
      base::UserMetricsAction("MobileKeyCommandGoToRegularTabGrid"));
  [self setCurrentPageAndPageControl:TabGridPageRegularTabs animated:YES];
}

- (void)keyCommand_select3 {
  base::RecordAction(
      base::UserMetricsAction("MobileKeyCommandGoToTabGroupsPanel"));
  [self setCurrentPageAndPageControl:TabGridPageTabGroups animated:YES];
}

// Returns `YES` if should use compact layout.
- (BOOL)shouldUseCompactLayout {
  return self.traitCollection.verticalSizeClass ==
             UIUserInterfaceSizeClassRegular &&
         self.traitCollection.horizontalSizeClass ==
             UIUserInterfaceSizeClassCompact;
}

// Updates and sets constraints for `pinnedTabsViewController`.
- (void)updatePinnedTabsViewControllerConstraints {
  if ([self.pinnedTabsConstraints count] > 0) {
    [NSLayoutConstraint deactivateConstraints:self.pinnedTabsConstraints];
    self.pinnedTabsConstraints = nil;
  }

  UIView* pinnedView = self.pinnedTabsViewController.view;
  NSMutableArray<NSLayoutConstraint*>* pinnedTabsConstraints =
      [[NSMutableArray alloc] init];
  BOOL compactLayout = [self shouldUseCompactLayout];

  BOOL bottomToolbarHidden = self.bottomToolbar.hidden;
  _bottomToolbarHiddenForPinnedTabs = bottomToolbarHidden;

  NSLayoutYAxisAnchor* bottomAnchor = self.bottomToolbar.topAnchor;
  CGFloat bottomConstant = -kPinnedViewBottomPadding;
  if (bottomToolbarHidden) {
    CGFloat appBarOffset = [self appBarBottomOffset];
    if (appBarOffset > 0) {
      bottomAnchor = self.view.bottomAnchor;
      bottomConstant -= appBarOffset;
    } else {
      bottomAnchor = self.view.safeAreaLayoutGuide.bottomAnchor;
    }
  }

  if (compactLayout) {
    [pinnedTabsConstraints addObjectsFromArray:@[
      [pinnedView.leadingAnchor
          constraintEqualToAnchor:self.view.leadingAnchor
                         constant:kPinnedViewHorizontalPadding],
      [pinnedView.trailingAnchor
          constraintEqualToAnchor:self.view.trailingAnchor
                         constant:-kPinnedViewHorizontalPadding],
      [pinnedView.bottomAnchor constraintEqualToAnchor:bottomAnchor
                                              constant:bottomConstant],
    ]];
  } else {
    [pinnedTabsConstraints addObjectsFromArray:@[
      [pinnedView.centerXAnchor
          constraintEqualToAnchor:self.view.centerXAnchor],
      [pinnedView.widthAnchor
          constraintEqualToAnchor:self.view.widthAnchor
                       multiplier:kPinnedViewMaxWidthInPercent],
      [pinnedView.bottomAnchor constraintEqualToAnchor:bottomAnchor
                                              constant:bottomConstant],
    ]];
  }

  self.pinnedTabsConstraints = pinnedTabsConstraints;
  [NSLayoutConstraint activateConstraints:self.pinnedTabsConstraints];
}

#pragma mark - GridConsumer

- (void)setActivePageFromPage:(TabGridPage)page
                     behavior:(TabGridScrollBehavior)behavior {
  [self setActivePage:page behavior:behavior];
}

- (void)prepareForDismissal {
  [self.incognitoTabsViewController prepareForDismissal];
  [self.regularTabsViewController prepareForDismissal];
}

#pragma mark - GestureInProductHelpViewDelegate

- (void)gestureInProductHelpView:(GestureInProductHelpView*)view
            didDismissWithReason:(IPHDismissalReasonType)reason {
  [self.delegate tabGridDidDismissSwipeToIncognitoIPHWithReason:reason];
  if (IsPageActionMenuEnabled() && !IsIOSGeminiBottomSheetMigrationEnabled()) {
    [self.geminiHandler
        updateFloatyVisibilityIfEligibleAnimated:NO
                                      fromSource:gemini::FloatyUpdateSource::
                                                     GestureIph];
  }
  self.swipeToIncognitoIPH = nil;
  [self updateAccessibilityElements];
}

- (void)gestureInProductHelpView:(GestureInProductHelpView*)view
    shouldHandleSwipeInDirection:(UISwipeGestureRecognizerDirection)direction {
  [self.mutator pageChanged:TabGridPageIncognitoTabs
                interaction:TabSwitcherPageChangeInteraction::kScrollDrag];
  [self setCurrentPageAndPageControl:TabGridPageIncognitoTabs animated:YES];
}

#pragma mark - TabGridIdleStatusHandler

- (BOOL)status {
  return _idleTabGrid && !_pageChangedSinceEntering &&
         !_backgroundedSinceEntering;
}

- (void)tabGridDidPerformAction:(TabGridActionType)type {
  if (self.viewVisible) {
    switch (type) {
      case TabGridActionType::kInPageAction:
        _idleTabGrid = NO;
        break;
      case TabGridActionType::kChangePage:
        _pageChangedSinceEntering = YES;
        break;
      case TabGridActionType::kBackground:
        _backgroundedSinceEntering = YES;
        break;
    }
  }
}

#pragma mark - SceneLayoutStateObserver

- (void)layoutState:(SceneLayoutState*)layoutState
    didChangeAppBarPosition:(AppBarPosition)appBarPosition {
  if (!self.isViewLoaded) {
    return;
  }
  [self updateAppBarBottomConstraints];
  [self setInsetForGridViews];
}

- (id<UIContextMenuInteractionAnimating>)activeContextMenuAnimator {
  id activeVC = self.currentPageViewController;
  return [activeVC respondsToSelector:@selector(activeContextMenuAnimator)]
             ? [activeVC activeContextMenuAnimator]
             : nil;
}

- (void)setTabGridState:(TabGridState*)tabGridState {
  if (_tabGridState == tabGridState) {
    return;
  }
  [_tabGridState removeObserver:self];
  _tabGridState = tabGridState;
  [_tabGridState addObserver:self];
}

#pragma mark - TabGridStateObserving

- (void)willShowTabGroup:(const TabGroup*)group {
  [self updateAccessibilityElements];
}

- (void)willHideTabGroup {
  [self updateAccessibilityElements];
}

- (void)willShowInactiveTabs {
  [self updateAccessibilityElements];
}

- (void)willHideInactiveTabs {
  [self updateAccessibilityElements];
}

#pragma mark - Accessibility

// Updates the accessibility elements on the root view to enforce a logical
// focus order (Top Toolbar -> Scrim -> Floating Page Control -> Scroll
// View/Active Page -> Pinned Tabs -> Bottom Toolbar -> Vertical Sidebar ->
// Transient Views).
- (void)updateAccessibilityElements {
  if (!self.viewVisible) {
    // To fix some EGTests on iOS 18.2, caused by OS bugs that prevents sibling
    // view's accessibility labels to be parsed.
    self.view.accessibilityElements = nil;
    return;
  }

  if (self.tabGridState.visibleTabGroup != nullptr ||
      self.tabGridState.inactiveTabsVisible) {
    self.view.accessibilityElements = nil;
    return;
  }

  NSMutableArray* elements = [[NSMutableArray alloc] init];
  if (self.topToolbar) {
    [elements addObject:self.topToolbar];
  }
  if (self.scrimView && !self.scrimView.hidden) {
    [elements addObject:self.scrimView];
  }
  if (_floatingPageControlContainer && !_floatingPageControlContainer.hidden) {
    [elements addObject:_floatingPageControlContainer];
  }
  if (self.scrollView) {
    [elements addObject:self.scrollView];
  }
  if (IsPinnedTabsEnabled() && self.pinnedTabsViewController.view &&
      !self.pinnedTabsViewController.view.hidden) {
    [elements addObject:self.pinnedTabsViewController.view];
  }
  if (self.bottomToolbar) {
    [elements addObject:self.bottomToolbar];
  }
  VerticalSidebarView* verticalSidebar = [self hostedVerticalSidebar];
  if (verticalSidebar && !verticalSidebar.hidden) {
    [elements addObject:verticalSidebar];
  }
  if (self.swipeToIncognitoIPH && !self.swipeToIncognitoIPH.hidden) {
    [elements addObject:self.swipeToIncognitoIPH];
  }
  self.view.accessibilityElements = elements;
}

@end
