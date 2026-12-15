// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/main/coordinator/browser_layout_coordinator.h"

#import <optional>

#import "base/apple/foundation_util.h"
#import "base/run_loop.h"
#import "base/scoped_observation.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "ios/chrome/browser/browser_view/ui_bundled/fake_browser_view_controller.h"
#import "ios/chrome/browser/browser_view/ui_bundled/safe_area_provider.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent.h"
#import "ios/chrome/browser/fullscreen/model/fullscreen_browser_agent_observer.h"
#import "ios/chrome/browser/main/ui/browser_layout_view_controller.h"
#import "ios/chrome/browser/shared/coordinator/layout_guide/layout_guide_scene_agent.h"
#import "ios/chrome/browser/shared/coordinator/scene/scene_state.h"
#import "ios/chrome/browser/shared/coordinator/scene/state/browser_layout_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/browser/shared/ui/util/vertical_bar_util.h"
#import "ios/chrome/browser/tab_switcher/tab_strip/ui/swift_constants_for_objective_c.h"
#import "ios/chrome/browser/toolbar/legacy/ui_bundled/public/toolbar_utils.h"
#import "ios/testing/scoped_block_swizzler.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/device_form_factor.h"

// Exposes the iPhone Duo status band region so tests can inject it.
@interface BrowserLayoutViewController (Testing)
- (UIEdgeInsets)statusBandBarRegionInsets;
@end

// Subclass of `SafeAreaProvider` that counts `safeArea` queries.
@interface CountingSafeAreaProvider : SafeAreaProvider
@property(nonatomic, assign) NSInteger safeAreaCallCount;
@end

@implementation CountingSafeAreaProvider
- (UIEdgeInsets)safeArea {
  _safeAreaCallCount++;
  return [super safeArea];
}
@end

namespace {

// Top bar layout region insets measured on the iPhone Duo inner display
// (951pt wide, landscape), where the status bar takes the top right corner.
// Both sides include the bar's normal edge margin.
constexpr UIEdgeInsets kStatusBandInsets = {26, 16, 599, 144};
// Top bar layout region insets once the status bar moved to the left edge, e.g.
// after a 180-degree rotation.
constexpr UIEdgeInsets kSwappedStatusBandInsets = {
    kStatusBandInsets.top, kStatusBandInsets.right, kStatusBandInsets.bottom,
    kStatusBandInsets.left};
// Additional safe area insets of the tab strip for `kStatusBandInsets`: only
// the status bar's width beyond the bar's edge margin, on its side.
constexpr UIEdgeInsets kStatusBandTabStripSafeAreaInsets = {
    0, 0, 0, kStatusBandInsets.right - kStatusBandInsets.left};
// Additional safe area insets of the tab strip once the status bar moved to the
// other edge, e.g. after a 180-degree rotation.
constexpr UIEdgeInsets kSwappedStatusBandTabStripSafeAreaInsets = {
    0, kStatusBandTabStripSafeAreaInsets.right, 0, 0};
// Top safe area inset of the iPhone Duo inner display with the status bar
// shown, the bottom of the status band. It drops to 0 when the status bar is
// hidden.
constexpr CGFloat kStatusBandBottom = 82;

// Fullscreen observer contributing a top toolbar range, like the main toolbar.
class TopToolbarRangeObserver : public FullscreenBrowserAgentObserver {
 public:
  TopToolbarRangeObserver(CGFloat collapsed_height, CGFloat expanded_height)
      : collapsed_height_(collapsed_height),
        expanded_height_(expanded_height) {}

  void WillUpdateObscuredInsetRange(FullscreenBrowserAgent* agent) override {
    agent->AddObscuredInsetRange(UIRectEdgeTop, collapsed_height_,
                                 expanded_height_);
  }

 private:
  const CGFloat collapsed_height_;
  const CGFloat expanded_height_;
};

// Returns the hidden subview of `view` that is constrained to one of its layout
// guides, which follows the status band's region, or nil if there is none.
UIView* StatusBandRegionTracker(UIView* view) {
  for (NSLayoutConstraint* constraint in view.constraints) {
    UIView* tracker = base::apple::ObjCCast<UIView>(constraint.firstItem);
    if (tracker.superview == view && tracker.hidden &&
        [view.layoutGuides containsObject:constraint.secondItem]) {
      return tracker;
    }
  }
  return nil;
}

}  // namespace

// `SafeAreaProvider` reporting `topInset` as the top inset.
@interface FixedSafeAreaProvider : SafeAreaProvider
// The top safe area inset, which drops to 0 while the status bar is hidden.
@property(nonatomic, assign) CGFloat topInset;
@end

@implementation FixedSafeAreaProvider
- (UIEdgeInsets)safeArea {
  return UIEdgeInsetsMake(self.topInset, 0, 0, 0);
}
@end

class BrowserLayoutCoordinatorTest : public PlatformTest {
 protected:
  // The fullscreen engine that a fixture runs with.
  enum class FullscreenEngine { kRefactored, kLegacy };

  explicit BrowserLayoutCoordinatorTest(
      FullscreenEngine engine = FullscreenEngine::kRefactored) {
    switch (engine) {
      case FullscreenEngine::kRefactored:
        feature_list_.InitAndEnableFeature(kFullscreenRefactoring);
        break;
      case FullscreenEngine::kLegacy:
        // Chrome Next IA implies the refactored engine.
        feature_list_.InitWithFeatures({},
                                       {kFullscreenRefactoring, kChromeNextIa});
        break;
    }
    profile_ = TestProfileIOS::Builder().Build();
    scene_state_ = [[SceneState alloc] init];
    LayoutGuideSceneAgent* layout_guide_scene_agent =
        [[LayoutGuideSceneAgent alloc] init];
    [scene_state_ addAgent:layout_guide_scene_agent];
    browser_ = std::make_unique<TestBrowser>(profile_.get(), scene_state_);
  }

  // Reports `region_insets` as the iPhone Duo status band region. This
  // bypasses the device check, which only passes on an iPhone Duo with the
  // iOS 27.1 SDK. `emplace` destroys a previous swizzle first, so it doesn't
  // undo this one when destroyed.
  void SwizzleStatusBandRegion(UIEdgeInsets region_insets) {
    status_band_swizzler_.emplace([BrowserLayoutViewController class],
                                  @selector(statusBandBarRegionInsets),
                                  ^UIEdgeInsets(id) {
                                    return region_insets;
                                  });
  }

  // Starts `coordinator` with a fake BVC in a regular x regular layout where
  // the tab strip shares the status band with the status bar, whose region has
  // `region_insets`. Returns the fake BVC.
  FakeBrowserViewController* StartWithStatusBand(
      BrowserLayoutCoordinator* coordinator,
      UIEdgeInsets region_insets = kStatusBandInsets) {
    if (duo_supported_for_status_band_) {
      duo_supported_.emplace();
    }
    [coordinator start];
    BrowserLayoutViewController* view_controller = coordinator.viewController;
    safe_area_provider_ =
        [[FixedSafeAreaProvider alloc] initWithBrowser:browser_.get()];
    safe_area_provider_.topInset = kStatusBandBottom;
    view_controller.safeAreaProvider = safe_area_provider_;
    FakeBrowserViewController* browser_view_controller =
        [[FakeBrowserViewController alloc] init];
    view_controller.browserViewController = browser_view_controller;
    SwizzleStatusBandRegion(region_insets);
    view_controller.traitOverrides.horizontalSizeClass =
        UIUserInterfaceSizeClassRegular;
    view_controller.traitOverrides.verticalSizeClass =
        UIUserInterfaceSizeClassRegular;
    [view_controller updateTraitsIfNeeded];
    // The tab strip may already show (e.g. on an unfolded iPhone Duo), so no
    // trait change picks up the safe area and the region. Apply them, as UIKit
    // does once they settle.
    [view_controller viewSafeAreaInsetsDidChange];
    [view_controller viewDidLayoutSubviews];
    return browser_view_controller;
  }

  // Reports the status band region without the status bar: its right inset
  // shrinks to the bar's edge margin.
  void SwizzleHiddenStatusBarRegion() {
    UIEdgeInsets hidden_insets = kStatusBandInsets;
    hidden_insets.right = kStatusBandInsets.left;
    SwizzleStatusBandRegion(hidden_insets);
  }

  // Simulates UIKit reporting the status bar hidden: the region loses it and
  // the top safe area inset drops to 0, and `view_controller` lays out.
  void SimulateStatusBarHidden(BrowserLayoutViewController* view_controller) {
    SwizzleHiddenStatusBarRegion();
    safe_area_provider_.topInset = 0;
    [view_controller viewSafeAreaInsetsDidChange];
    [view_controller viewDidLayoutSubviews];
  }

  // Updates `view_controller` for fullscreen moving the status band up by
  // `offset`, with the iPhone Duo unfolded inset range: the expanded toolbar
  // below the status band, and the toolbar collapsed to the top.
  void SetFullscreenOffset(BrowserLayoutViewController* view_controller,
                           CGFloat offset) {
    const CGFloat expanded_top_inset =
        kStatusBandBottom + expanded_toolbar_height_;
    [view_controller
        updateForFullscreenMinViewportInsets:UIEdgeInsetsMake(
                                                 collapsed_toolbar_height_, 0,
                                                 0, 0)
                           maxViewportInsets:UIEdgeInsetsMake(
                                                 expanded_top_inset, 0, 0, 0)];
    const CGFloat range = expanded_top_inset - collapsed_toolbar_height_;
    [view_controller updateForFullscreenProgress:1.0 - offset / range];
  }

  // Returns whether `view_controller` hides the status bar once the pending
  // fullscreen update is done.
  bool IsStatusBarHidden(BrowserLayoutViewController* view_controller) {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
    return view_controller.prefersStatusBarHidden;
  }

  // Updates `view_controller` for fullscreen moving the status band up by the
  // tab strip height, well past the small offset that hides the status bar.
  // Returns whether it's hidden.
  bool ScrollPastStatusBarHideOffset(
      BrowserLayoutViewController* view_controller) {
    SetFullscreenOffset(view_controller,
                        TabStripCollectionViewConstants.height);
    return IsStatusBarHidden(view_controller);
  }

  // Returns whether the browser layout state has the tab strip in the status
  // band.
  bool IsStatusBandActive() {
    return browser_->GetBrowserLayoutState().statusBandActive;
  }

  // Creates the fullscreen agent, with an observer contributing a top toolbar
  // range like the main toolbar. Returns the agent.
  FullscreenBrowserAgent* CreateFullscreenAgent() {
    FullscreenBrowserAgent::CreateForBrowser(browser_.get());
    FullscreenBrowserAgent* agent =
        FullscreenBrowserAgent::FromBrowser(browser_.get());
    toolbar_observation_.Observe(agent);
    return agent;
  }

  // Declared before `task_environment_` so that the feature state outlives it.
  base::test::ScopedFeatureList feature_list_;
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  SceneState* scene_state_;
  // Keeps the provider alive, as `BrowserLayoutViewController` holds it weakly.
  FixedSafeAreaProvider* safe_area_provider_;
  // Reports the status band region once `StartWithStatusBand()` runs.
  std::optional<ScopedBlockSwizzler> status_band_swizzler_;
  // Whether `StartWithStatusBand()` supports the iPhone Duo layout, which the
  // status band needs, on any device.
  bool duo_supported_for_status_band_ = true;
  std::optional<ScopedDuoVerticalBarSupportedForTesting> duo_supported_;
  // Toolbar heights that `toolbar_observer_` contributes to fullscreen.
  const CGFloat collapsed_toolbar_height_ =
      ToolbarCollapsedHeight(UIContentSizeCategoryLarge);
  const CGFloat expanded_toolbar_height_ =
      ToolbarExpandedHeight(UIContentSizeCategoryLarge);
  TopToolbarRangeObserver toolbar_observer_{collapsed_toolbar_height_,
                                            expanded_toolbar_height_};
  // Declared after `browser_`, so that it stops observing before the
  // fullscreen agent goes away.
  base::ScopedObservation<FullscreenBrowserAgent,
                          FullscreenBrowserAgentObserver>
      toolbar_observation_{&toolbar_observer_};
};

// Tests that the coordinator can be started and stopped without crashing.
TEST_F(BrowserLayoutCoordinatorTest, StartStop) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];

  [coordinator start];

  // Verify that the view controller is created.
  EXPECT_TRUE(coordinator.viewController);
  EXPECT_TRUE([coordinator.viewController
      isKindOfClass:[BrowserLayoutViewController class]]);

  [coordinator stop];

  // Verify that the view controller is released/cleared.
  EXPECT_FALSE(coordinator.viewController);
}

// Tests that the incognito property is correctly set on the view controller.
TEST_F(BrowserLayoutCoordinatorTest, IncognitoState) {
  // Regular browser.
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  [coordinator start];
  EXPECT_FALSE(coordinator.viewController.incognito);
  [coordinator stop];

  // Incognito browser.
  ProfileIOS* incognito_profile = profile_->GetOffTheRecordProfile();
  std::unique_ptr<TestBrowser> incognito_test_browser =
      std::make_unique<TestBrowser>(incognito_profile, scene_state_);

  BrowserLayoutCoordinator* incognito_coordinator =
      [[BrowserLayoutCoordinator alloc]
          initWithBrowser:incognito_test_browser.get()];
  [incognito_coordinator start];
  EXPECT_TRUE(incognito_coordinator.viewController.incognito);
  [incognito_coordinator stop];
}

// Tests that setting browserViewController on the coordinator's view controller
// works as expected.
TEST_F(BrowserLayoutCoordinatorTest, BrowserViewControllerAssignment) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  [coordinator start];

  FakeBrowserViewController* bvc = [[FakeBrowserViewController alloc] init];
  coordinator.viewController.browserViewController = bvc;
  EXPECT_EQ(coordinator.viewController.browserViewController, bvc);

  [coordinator stop];
}

// Test that the tab strip view controller is created on start for tablet or
// lazily when traits change to regular size class on phone, and updates
// BrowserLayoutState.tabStripVisible.
TEST_F(BrowserLayoutCoordinatorTest, TabStripVisibility) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  [coordinator start];

  if (CanShowTabStrip(coordinator.viewController)) {
    EXPECT_NE(coordinator.viewController.tabStripViewController, nil);
    EXPECT_TRUE(browser_->GetBrowserLayoutState().tabStripVisible);
  } else {
    EXPECT_EQ(coordinator.viewController.tabStripViewController, nil);
    EXPECT_FALSE(browser_->GetBrowserLayoutState().tabStripVisible);
    coordinator.viewController.traitOverrides.horizontalSizeClass =
        UIUserInterfaceSizeClassRegular;
    coordinator.viewController.traitOverrides.verticalSizeClass =
        UIUserInterfaceSizeClassRegular;
    [coordinator.viewController updateTraitsIfNeeded];
    EXPECT_NE(coordinator.viewController.tabStripViewController, nil);
    EXPECT_TRUE(browser_->GetBrowserLayoutState().tabStripVisible);
  }

  [coordinator stop];
}

// Test that when there is no safe area top inset (e.g. on Duo devices on iOS
// 27.0) and the tab strip is showing, the tab strip top margin is at least
// 16.0pt and the browser view controller's top toolbar inset accounts for it.
TEST_F(BrowserLayoutCoordinatorTest, TabStripTopMarginWithoutSafeArea) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  [coordinator start];

  FakeBrowserViewController* bvc = [[FakeBrowserViewController alloc] init];
  coordinator.viewController.browserViewController = bvc;

  coordinator.viewController.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassRegular;
  coordinator.viewController.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;
  [coordinator.viewController updateTraitsIfNeeded];

  ASSERT_NE(coordinator.viewController.tabStripViewController, nil);
  EXPECT_EQ(
      coordinator.viewController.tabStripViewController.view.frame.origin.y,
      16.0);
  EXPECT_EQ(bvc.topToolbarInset, 60.0);

  [coordinator stop];
}

// Tests that when the tab strip shares the status band with the status bar
// (iPhone Duo unfolded), the toolbar starts right below the band, the tab strip
// sits right above the toolbar, and it keeps clear of the status bar.
TEST_F(BrowserLayoutCoordinatorTest, TabStripSharesStatusBand) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  FakeBrowserViewController* browser_view_controller =
      StartWithStatusBand(coordinator);
  UIViewController* tab_strip =
      coordinator.viewController.tabStripViewController;
  ASSERT_NE(tab_strip, nil);

  EXPECT_EQ(browser_view_controller.topToolbarInset, kStatusBandBottom);
  EXPECT_TRUE(IsStatusBandActive());
  EXPECT_EQ(CGRectGetMaxY(tab_strip.view.frame), kStatusBandBottom);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                            kStatusBandTabStripSafeAreaInsets));

  [coordinator stop];
}

// Tests that the tab strip moves into the status band once its region settles,
// which happens after the status bar is laid out.
TEST_F(BrowserLayoutCoordinatorTest, TabStripMovesIntoStatusBandWhenSettled) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  FakeBrowserViewController* browser_view_controller =
      StartWithStatusBand(coordinator, UIEdgeInsetsZero);
  BrowserLayoutViewController* view_controller = coordinator.viewController;
  UIViewController* tab_strip = view_controller.tabStripViewController;
  ASSERT_NE(tab_strip, nil);
  // Below the status band.
  ASSERT_EQ(tab_strip.view.frame.origin.y, kStatusBandBottom);
  ASSERT_TRUE(UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                            UIEdgeInsetsZero));

  SwizzleStatusBandRegion(kStatusBandInsets);
  [view_controller viewDidLayoutSubviews];
  EXPECT_EQ(CGRectGetMaxY(tab_strip.view.frame), kStatusBandBottom);
  EXPECT_EQ(browser_view_controller.topToolbarInset, kStatusBandBottom);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                            kStatusBandTabStripSafeAreaInsets));

  [coordinator stop];
}

// Tests that while fullscreen hides the status bar, the layout keeps the status
// band measured while the status bar showed, rather than following the top safe
// area inset and the region, so that nothing moves.
TEST_F(BrowserLayoutCoordinatorTest, MeasuredStatusBandKeptWhileHidden) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  FakeBrowserViewController* browser_view_controller =
      StartWithStatusBand(coordinator);
  BrowserLayoutViewController* view_controller = coordinator.viewController;
  UIViewController* tab_strip = view_controller.tabStripViewController;
  ASSERT_NE(tab_strip, nil);
  ASSERT_TRUE(ScrollPastStatusBarHideOffset(view_controller));

  // The region loses the status bar before the top safe area inset drops.
  SwizzleHiddenStatusBarRegion();
  [view_controller viewDidLayoutSubviews];
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                            kStatusBandTabStripSafeAreaInsets));

  SimulateStatusBarHidden(view_controller);
  EXPECT_EQ(browser_view_controller.topToolbarInset, kStatusBandBottom);
  EXPECT_TRUE(IsStatusBandActive());
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                            kStatusBandTabStripSafeAreaInsets));

  // Until showing the status bar again is applied, UIKit still reports it
  // hidden.
  SetFullscreenOffset(view_controller, 0);
  [view_controller viewDidLayoutSubviews];
  EXPECT_EQ(browser_view_controller.topToolbarInset, kStatusBandBottom);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                            kStatusBandTabStripSafeAreaInsets));

  // Applying it gives the top safe area inset and the region back.
  safe_area_provider_.topInset = kStatusBandBottom;
  SwizzleStatusBandRegion(kStatusBandInsets);
  ASSERT_FALSE(IsStatusBarHidden(view_controller));
  EXPECT_EQ(browser_view_controller.topToolbarInset, kStatusBandBottom);
  EXPECT_TRUE(IsStatusBandActive());
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                            kStatusBandTabStripSafeAreaInsets));

  [coordinator stop];
}

// Tests that the tab strip's safe area follows the status band region, e.g.
// when a 180-degree rotation moves the status bar to the left edge.
TEST_F(BrowserLayoutCoordinatorTest, TabStripSafeAreaFollowsStatusBandRegion) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  StartWithStatusBand(coordinator);
  BrowserLayoutViewController* view_controller = coordinator.viewController;
  UIViewController* tab_strip = view_controller.tabStripViewController;
  ASSERT_NE(tab_strip, nil);

  SwizzleStatusBandRegion(kSwappedStatusBandInsets);
  [view_controller viewDidLayoutSubviews];
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                    kSwappedStatusBandTabStripSafeAreaInsets));

  [coordinator stop];
}

// Tests that while fullscreen hides the status bar, the tab strip's safe area
// doesn't follow the region (e.g. after a 180-degree rotation), and that it
// does once showing the status bar is applied, even if the top safe area inset
// doesn't change then.
TEST_F(BrowserLayoutCoordinatorTest, RegionChangeWhileHiddenAppliesOnceShown) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  StartWithStatusBand(coordinator);
  BrowserLayoutViewController* view_controller = coordinator.viewController;
  UIViewController* tab_strip = view_controller.tabStripViewController;
  ASSERT_NE(tab_strip, nil);
  ASSERT_TRUE(ScrollPastStatusBarHideOffset(view_controller));
  SimulateStatusBarHidden(view_controller);

  // The status bar is to show at the left edge.
  SwizzleStatusBandRegion(kSwappedStatusBandInsets);
  [view_controller viewDidLayoutSubviews];
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                            kStatusBandTabStripSafeAreaInsets));

  safe_area_provider_.topInset = kStatusBandBottom;
  SetFullscreenOffset(view_controller, 0);
  ASSERT_FALSE(IsStatusBarHidden(view_controller));
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                    kSwappedStatusBandTabStripSafeAreaInsets));

  [coordinator stop];
}

// Tests that the status band follows a region change made after fullscreen
// requests hiding the status bar but before that's applied, which UIKit still
// reports with the status bar, also when fullscreen expands back before it's
// applied.
TEST_F(BrowserLayoutCoordinatorTest, RegionChangeBeforeHideAppliedIsKept) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  StartWithStatusBand(coordinator);
  BrowserLayoutViewController* view_controller = coordinator.viewController;
  UIViewController* tab_strip = view_controller.tabStripViewController;
  ASSERT_NE(tab_strip, nil);

  SetFullscreenOffset(view_controller, TabStripCollectionViewConstants.height);
  SwizzleStatusBandRegion(kSwappedStatusBandInsets);
  [view_controller viewDidLayoutSubviews];
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                    kSwappedStatusBandTabStripSafeAreaInsets));

  SetFullscreenOffset(view_controller, 0);
  ASSERT_FALSE(IsStatusBarHidden(view_controller));
  EXPECT_TRUE(
      UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                    kSwappedStatusBandTabStripSafeAreaInsets));

  [coordinator stop];
}

// Tests that losing the top safe area inset and the region while the status bar
// shows (e.g. in a window away from the top of the screen) takes the tab strip
// out of the status band right away.
TEST_F(BrowserLayoutCoordinatorTest, StatusBandLostWhileStatusBarShown) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  StartWithStatusBand(coordinator);
  BrowserLayoutViewController* view_controller = coordinator.viewController;
  UIViewController* tab_strip = view_controller.tabStripViewController;
  ASSERT_NE(tab_strip, nil);
  ASSERT_TRUE(IsStatusBandActive());

  safe_area_provider_.topInset = 0;
  SwizzleStatusBandRegion(UIEdgeInsetsZero);
  [view_controller viewSafeAreaInsetsDidChange];
  EXPECT_FALSE(IsStatusBandActive());
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                            UIEdgeInsetsZero));

  [coordinator stop];
}

// Tests that the status bar hides once the fullscreen update that requests it
// is done, and that the browser layout decides it itself rather than its BVC.
TEST_F(BrowserLayoutCoordinatorTest, StatusBarHiddenOnceFullscreenUpdateDone) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  StartWithStatusBand(coordinator);
  BrowserLayoutViewController* view_controller = coordinator.viewController;
  EXPECT_EQ(view_controller.childViewControllerForStatusBarHidden, nil);

  SetFullscreenOffset(view_controller, TabStripCollectionViewConstants.height);
  EXPECT_FALSE(view_controller.prefersStatusBarHidden);
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return view_controller.prefersStatusBarHidden; }));

  [coordinator stop];
}

// Tests that in a right-to-left layout, the tab strip's safe area doesn't
// change: both it and the region use physical edges.
TEST_F(BrowserLayoutCoordinatorTest, TabStripSafeAreaIsPhysicalInRightToLeft) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  StartWithStatusBand(coordinator);
  BrowserLayoutViewController* view_controller = coordinator.viewController;
  UIViewController* tab_strip = view_controller.tabStripViewController;
  ASSERT_NE(tab_strip, nil);

  view_controller.view.semanticContentAttribute =
      UISemanticContentAttributeForceRightToLeft;
  // Recomputes the layout, which a layout pass alone doesn't do for an
  // unchanged region.
  [view_controller viewSafeAreaInsetsDidChange];
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                            kStatusBandTabStripSafeAreaInsets));

  [coordinator stop];
}

// Tests that the tab strip's safe area leaves out the bar's edge margin, which
// the region includes on both sides and the tab strip adds itself: none is
// reserved when the region only has that margin on each side.
TEST_F(BrowserLayoutCoordinatorTest, TabStripSafeAreaLeavesOutBarMargin) {
  UIEdgeInsets margin_only_insets = kStatusBandInsets;
  margin_only_insets.right = kStatusBandInsets.left;
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  StartWithStatusBand(coordinator, margin_only_insets);
  UIViewController* tab_strip =
      coordinator.viewController.tabStripViewController;
  ASSERT_NE(tab_strip, nil);

  EXPECT_TRUE(IsStatusBandActive());
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                            UIEdgeInsetsZero));

  [coordinator stop];
}

// Tests that the tab strip doesn't enter the status band when it doesn't fit
// below the top of the region, e.g. under a status bar spanning the whole
// width, so the toolbar stays below the band.
TEST_F(BrowserLayoutCoordinatorTest, NoStatusBandUnderFullWidthStatusBar) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  FakeBrowserViewController* browser_view_controller =
      StartWithStatusBand(coordinator, {kStatusBandBottom - 1, 0, 0, 0});
  UIViewController* tab_strip =
      coordinator.viewController.tabStripViewController;
  ASSERT_NE(tab_strip, nil);

  EXPECT_FALSE(IsStatusBandActive());
  EXPECT_EQ(tab_strip.view.frame.origin.y, kStatusBandBottom);
  EXPECT_EQ(browser_view_controller.topToolbarInset,
            kStatusBandBottom + TabStripCollectionViewConstants.height);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                            UIEdgeInsetsZero));

  [coordinator stop];
}

// Tests that on devices other than iPhone Duo, the layout never uses the status
// band, even if the top bar region looks like one, and fullscreen never hides
// the status bar.
TEST_F(BrowserLayoutCoordinatorTest, NoStatusBandOffDuo) {
  if (IsDuoVerticalBarSupported()) {
    GTEST_SKIP() << "Needs a device other than iPhone Duo.";
  }
  duo_supported_for_status_band_ = false;
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  FakeBrowserViewController* browser_view_controller =
      StartWithStatusBand(coordinator);
  BrowserLayoutViewController* view_controller = coordinator.viewController;
  UIViewController* tab_strip = view_controller.tabStripViewController;
  ASSERT_NE(tab_strip, nil);

  EXPECT_FALSE(IsStatusBandActive());
  EXPECT_EQ(tab_strip.view.frame.origin.y, kStatusBandBottom);
  EXPECT_EQ(browser_view_controller.topToolbarInset,
            kStatusBandBottom + TabStripCollectionViewConstants.height);
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(tab_strip.additionalSafeAreaInsets,
                                            UIEdgeInsetsZero));
  EXPECT_FALSE(ScrollPastStatusBarHideOffset(view_controller));
  EXPECT_FALSE(StatusBandRegionTracker(view_controller.view));

  [coordinator stop];
}

// Tests that on iPhone Duo, a hidden view follows the status band's region, so
// that its changes (e.g. the status bar getting wider) lay out the view.
TEST_F(BrowserLayoutCoordinatorTest, TracksStatusBandRegionOnDuo) {
#if defined(__IPHONE_27_1) && __IPHONE_OS_VERSION_MAX_ALLOWED >= __IPHONE_27_1
  if (@available(iOS 27.1, *)) {
    ScopedDuoVerticalBarSupportedForTesting duo_supported;
    BrowserLayoutCoordinator* coordinator =
        [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
    [coordinator start];

    UIView* tracker = StatusBandRegionTracker(coordinator.viewController.view);
    ASSERT_TRUE(tracker);
    EXPECT_FALSE(tracker.userInteractionEnabled);

    [coordinator stop];
    return;
  }
#endif
  GTEST_SKIP() << "Needs the iOS 27.1 SDK and runtime.";
}

// Tests that a layout pass after the status band's region changed, e.g. when
// the status bar gets wider during a call, updates the tab strip's safe area.
TEST_F(BrowserLayoutCoordinatorTest, LayoutPassAppliesStatusBandRegionChange) {
  // How much wider the status bar gets, e.g. with a call indicator.
  constexpr CGFloat kStatusBarWidthIncrease = 40;
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  StartWithStatusBand(coordinator);
  BrowserLayoutViewController* view_controller = coordinator.viewController;
  UIView* view = view_controller.view;
  UIViewController* tab_strip = view_controller.tabStripViewController;
  ASSERT_NE(tab_strip, nil);

  UIEdgeInsets wider_insets = kStatusBandInsets;
  wider_insets.right += kStatusBarWidthIncrease;
  SwizzleStatusBandRegion(wider_insets);
  [view setNeedsLayout];
  [view layoutIfNeeded];
  EXPECT_TRUE(UIEdgeInsetsEqualToEdgeInsets(
      tab_strip.additionalSafeAreaInsets,
      UIEdgeInsetsMake(
          0, 0, 0,
          kStatusBandTabStripSafeAreaInsets.right + kStatusBarWidthIncrease)));

  [coordinator stop];
}

// Tests that without a tab strip, the layout doesn't use the status band, so
// the toolbar stays below it and the status bar shows.
TEST_F(BrowserLayoutCoordinatorTest, NoStatusBandWithoutTabStrip) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  FakeBrowserViewController* browser_view_controller =
      StartWithStatusBand(coordinator);
  BrowserLayoutViewController* view_controller = coordinator.viewController;
  ASSERT_TRUE(ScrollPastStatusBarHideOffset(view_controller));

  view_controller.tabStripViewController = nil;
  [view_controller viewDidLayoutSubviews];
  EXPECT_FALSE(IsStatusBandActive());
  EXPECT_FALSE(IsStatusBarHidden(view_controller));
  EXPECT_EQ(browser_view_controller.topToolbarInset, kStatusBandBottom);

  [coordinator stop];
}

// Tests that with the refactored fullscreen engine, the status band collapses
// like a header: it adds the measured band to the top obscured inset, down to
// 0 (the BVC then doesn't add the top safe area inset), and that hiding the
// status bar doesn't change that.
TEST_F(BrowserLayoutCoordinatorTest, RefactoredFullscreenCollapsesStatusBand) {
  FullscreenBrowserAgent* agent = CreateFullscreenAgent();

  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  StartWithStatusBand(coordinator);
  ASSERT_TRUE(IsStatusBandActive());
  EXPECT_EQ(agent->max_insets().top,
            kStatusBandBottom + expanded_toolbar_height_);
  EXPECT_EQ(agent->min_insets().top, collapsed_toolbar_height_);

  BrowserLayoutViewController* view_controller = coordinator.viewController;
  [view_controller updateForFullscreenProgress:0.0];
  ASSERT_TRUE(IsStatusBarHidden(view_controller));
  SimulateStatusBarHidden(view_controller);
  // Recomputes the obscured insets with the status bar hidden.
  agent->InvalidateInsetRange();
  EXPECT_EQ(agent->max_insets().top,
            kStatusBandBottom + expanded_toolbar_height_);
  EXPECT_EQ(agent->min_insets().top, collapsed_toolbar_height_);

  [coordinator stop];
}

// Tests that below the status band (e.g. under a status bar spanning the whole
// width), the tab strip adds its own height to the top obscured inset instead.
TEST_F(BrowserLayoutCoordinatorTest, TabStripAddsObscuredInsetBelowStatusBand) {
  FullscreenBrowserAgent* agent = CreateFullscreenAgent();

  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  StartWithStatusBand(coordinator, {kStatusBandBottom - 1, 0, 0, 0});
  ASSERT_FALSE(IsStatusBandActive());
  // Nothing about the band changed, so nothing updated the obscured insets.
  agent->InvalidateInsetRange();
  EXPECT_EQ(agent->max_insets().top,
            TabStripCollectionViewConstants.height + expanded_toolbar_height_);
  EXPECT_EQ(agent->min_insets().top, collapsed_toolbar_height_);

  [coordinator stop];
}

// Tests that the status bar doesn't hide for a small nudge near the top, hides
// once the status band starts collapsing, and shows again only once fully
// expanded, so that scrolling back and forth near the top doesn't toggle it.
TEST_F(BrowserLayoutCoordinatorTest,
       StatusBarHidesPastOffsetAndShowsOnceExpanded) {
  // A fullscreen offset below the one that hides the status bar.
  constexpr CGFloat kNudgeOffset = 1;
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  StartWithStatusBand(coordinator);
  BrowserLayoutViewController* view_controller = coordinator.viewController;

  SetFullscreenOffset(view_controller, kNudgeOffset);
  EXPECT_FALSE(IsStatusBarHidden(view_controller));
  EXPECT_TRUE(ScrollPastStatusBarHideOffset(view_controller));
  SetFullscreenOffset(view_controller, kNudgeOffset);
  EXPECT_TRUE(IsStatusBarHidden(view_controller));
  SetFullscreenOffset(view_controller, 0);
  EXPECT_FALSE(IsStatusBarHidden(view_controller));

  [coordinator stop];
}

// Tests that the status bar shows again when the tab strip can no longer show,
// e.g. after folding.
TEST_F(BrowserLayoutCoordinatorTest, StatusBarShownWhenTabStripHides) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  StartWithStatusBand(coordinator);
  BrowserLayoutViewController* view_controller = coordinator.viewController;
  ASSERT_TRUE(ScrollPastStatusBarHideOffset(view_controller));

  view_controller.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassCompact;
  [view_controller updateTraitsIfNeeded];
  EXPECT_FALSE(IsStatusBarHidden(view_controller));

  [coordinator stop];
}

// Tests that installing the tab strip into the status band updates the
// refactored fullscreen engine's obscured insets, even though the BVC's
// `topToolbarInset` doesn't change, as on first unfold, where the view
// controller lays out for the new size class before the coordinator installs
// the tab strip.
TEST_F(BrowserLayoutCoordinatorTest,
       InstallingTabStripInStatusBandUpdatesObscuredInsets) {
  FullscreenBrowserAgent* agent = CreateFullscreenAgent();
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  FakeBrowserViewController* browser_view_controller =
      StartWithStatusBand(coordinator);
  BrowserLayoutViewController* view_controller = coordinator.viewController;
  UIViewController* tab_strip = view_controller.tabStripViewController;
  ASSERT_NE(tab_strip, nil);

  view_controller.tabStripViewController = nil;
  ASSERT_EQ(browser_view_controller.topToolbarInset, kStatusBandBottom);
  ASSERT_EQ(agent->max_insets().top,
            TabStripCollectionViewConstants.height + expanded_toolbar_height_);

  view_controller.tabStripViewController = tab_strip;
  EXPECT_EQ(browser_view_controller.topToolbarInset, kStatusBandBottom);
  EXPECT_EQ(agent->max_insets().top,
            kStatusBandBottom + expanded_toolbar_height_);
  EXPECT_EQ(agent->min_insets().top, collapsed_toolbar_height_);

  [coordinator stop];
}

// Tests that in the status band, the tab strip is fully faded out once
// fullscreen fully collapses, even when the collapse range is shorter than the
// tab strip's distance to the top (e.g. with a small toolbar collapse range).
TEST_F(BrowserLayoutCoordinatorTest,
       StatusBandTabStripFadesOutWithinShortFullscreenRange) {
  constexpr CGFloat kFullscreenRange = 20;
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  StartWithStatusBand(coordinator);
  BrowserLayoutViewController* view_controller = coordinator.viewController;
  UIViewController* tab_strip = view_controller.tabStripViewController;
  ASSERT_NE(tab_strip, nil);
  ASSERT_LT(kFullscreenRange, CGRectGetMinY(tab_strip.view.frame));

  [view_controller
      updateForFullscreenMinViewportInsets:UIEdgeInsetsMake(kStatusBandBottom,
                                                            0, 0, 0)
                         maxViewportInsets:UIEdgeInsetsMake(
                                               kStatusBandBottom +
                                                   kFullscreenRange,
                                               0, 0, 0)];
  [view_controller updateForFullscreenProgress:0];
  EXPECT_EQ(tab_strip.view.alpha, 0);

  [coordinator stop];
}

// Test fixture with the legacy fullscreen engine.
class BrowserLayoutCoordinatorLegacyFullscreenTest
    : public BrowserLayoutCoordinatorTest {
 protected:
  BrowserLayoutCoordinatorLegacyFullscreenTest()
      : BrowserLayoutCoordinatorTest(FullscreenEngine::kLegacy) {}
};

// Tests that the legacy fullscreen engine, which doesn't collapse the status
// band, keeps the status bar.
TEST_F(BrowserLayoutCoordinatorLegacyFullscreenTest, StatusBarStaysShown) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  StartWithStatusBand(coordinator);
  ASSERT_TRUE(IsStatusBandActive());

  EXPECT_FALSE(ScrollPastStatusBarHideOffset(coordinator.viewController));

  [coordinator stop];
}

// Tests that `BrowserLayoutViewController` skips `SafeAreaProvider` queries
// when the tab strip cannot be shown, and ignores trait changes that do not
// affect tab strip visibility (such as `userInterfaceStyle` changes during
// background snapshot capture).
TEST_F(BrowserLayoutCoordinatorTest,
       SkipsRedundantSafeAreaQueriesOnTraitAndLayoutUpdates) {
  BrowserLayoutCoordinator* coordinator =
      [[BrowserLayoutCoordinator alloc] initWithBrowser:browser_.get()];
  [coordinator start];

  CountingSafeAreaProvider* safe_area_provider =
      [[CountingSafeAreaProvider alloc] initWithBrowser:browser_.get()];
  coordinator.viewController.safeAreaProvider = safe_area_provider;

  // Force compact size class where the tab strip cannot be shown.
  coordinator.viewController.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassCompact;
  coordinator.viewController.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;
  [coordinator.viewController updateTraitsIfNeeded];

  safe_area_provider.safeAreaCallCount = 0;

  // Assigning `browserViewController` in compact size class should not query
  // `safeAreaProvider.safeArea` because `CanShowTabStrip` is false.
  FakeBrowserViewController* bvc = [[FakeBrowserViewController alloc] init];
  coordinator.viewController.browserViewController = bvc;
  EXPECT_EQ(safe_area_provider.safeAreaCallCount, 0);
  EXPECT_EQ(bvc.topToolbarInset, 0.0);

  // Safe area insets changes in compact mode should also skip querying
  // `safeAreaProvider.safeArea`.
  [coordinator.viewController viewSafeAreaInsetsDidChange];
  EXPECT_EQ(safe_area_provider.safeAreaCallCount, 0);

  // Transition to regular x regular size class so the tab strip is shown.
  coordinator.viewController.traitOverrides.horizontalSizeClass =
      UIUserInterfaceSizeClassRegular;
  coordinator.viewController.traitOverrides.verticalSizeClass =
      UIUserInterfaceSizeClassRegular;
  [coordinator.viewController updateTraitsIfNeeded];
  EXPECT_GT(safe_area_provider.safeAreaCallCount, 0);

  // Safe area insets changes with the tab strip shown should query
  // `safeAreaProvider.safeArea` exactly once to update the layout.
  safe_area_provider.safeAreaCallCount = 0;
  [coordinator.viewController viewSafeAreaInsetsDidChange];
  EXPECT_EQ(safe_area_provider.safeAreaCallCount, 1);

  // Changing an unrelated trait (e.g. `userInterfaceStyle` during background
  // snapshot capture) should not trigger `sizeClassDidChange` or query
  // `safeAreaProvider.safeArea`.
  safe_area_provider.safeAreaCallCount = 0;
  coordinator.viewController.traitOverrides.userInterfaceStyle =
      UIUserInterfaceStyleDark;
  [coordinator.viewController updateTraitsIfNeeded];
  EXPECT_EQ(safe_area_provider.safeAreaCallCount, 0);

  [coordinator stop];
}
