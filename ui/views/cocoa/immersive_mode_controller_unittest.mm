// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import <Cocoa/Cocoa.h>

#include <memory>
#include <optional>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/mac/mac_util.h"
#include "base/test/bind.h"
#include "components/remote_cocoa/app_shim/bridged_content_view.h"
#include "components/remote_cocoa/app_shim/immersive_mode_controller_cocoa.h"
#include "components/remote_cocoa/app_shim/native_widget_mac_nswindow.h"
#import "components/remote_cocoa/app_shim/native_widget_mac_overlay_nswindow.h"
#include "testing/gmock/include/gmock/gmock.h"
#import "ui/base/cocoa/window_size_constants.h"
#import "ui/base/test/cocoa_helper.h"
#include "ui/gfx/geometry/rect.h"

@interface NSTitlebarAccessoryViewController (Chrome)
- (void)setRevealAmount:(double)input;
@end

// Records toolbar visibility at the moments NSToolbar and the trailing tab
// titlebar accessory are attached to the browser window.
@interface ToolbarObservingBrowserWindow : BrowserNativeWidgetWindow
@property(nonatomic, readonly) std::optional<bool> toolbarVisibleOnAttach;
@property(nonatomic, readonly) std::optional<bool>
    toolbarVisibleOnTabAccessoryAdd;
- (void)resetObservations;
@end

@implementation ToolbarObservingBrowserWindow

@synthesize toolbarVisibleOnAttach = _toolbarVisibleOnAttach;
@synthesize toolbarVisibleOnTabAccessoryAdd = _toolbarVisibleOnTabAccessoryAdd;

- (void)resetObservations {
  _toolbarVisibleOnAttach.reset();
  _toolbarVisibleOnTabAccessoryAdd.reset();
}

- (void)setToolbar:(NSToolbar*)toolbar {
  if (toolbar) {
    _toolbarVisibleOnAttach = toolbar.visible;
  }
  [super setToolbar:toolbar];
}

- (void)addTitlebarAccessoryViewController:
    (NSTitlebarAccessoryViewController*)childViewController {
  if (childViewController.layoutAttribute == NSLayoutAttributeTrailing) {
    _toolbarVisibleOnTabAccessoryAdd = self.toolbar.visible;
  }
  [super addTitlebarAccessoryViewController:childViewController];
}

@end

namespace {

constexpr float kBrowserHeight = 200;
constexpr float kBrowserWidth = 400;
constexpr float kOverlayViewHeight = 100;
constexpr float kOverlayViewWidth = kBrowserWidth;
constexpr float kTabOverlayViewHeight = 50;
constexpr float kTabOverlayViewWidth = kBrowserWidth;
constexpr float kPopupHeight = 100;
constexpr float kPopupWidth = kPopupHeight;

void SetupWindow(NativeWidgetMacNSWindow* window,
                 CGFloat width,
                 CGFloat height) {
  window.releasedWhenClosed = NO;
  [window setFrame:NSMakeRect(0, 0, width, height) display:YES];
  window.contentView = [[BridgedContentView alloc] initWithBridge:nullptr
                                                           bounds:gfx::Rect()];
  [window.contentView setFrame:NSMakeRect(0, 0, width, height)];
}

BrowserNativeWidgetWindow* CreateBrowserWindow(CGFloat width, CGFloat height) {
  BrowserNativeWidgetWindow* browser_window = [[BrowserNativeWidgetWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                          NSWindowStyleMaskMiniaturizable |
                          NSWindowStyleMaskResizable
                  backing:NSBackingStoreBuffered
                    defer:NO];
  SetupWindow(browser_window, width, height);
  return browser_window;
}

NativeWidgetMacNSWindow* CreateNativeWidgetMacNSWindow(
    CGFloat width,
    CGFloat height,
    NSWindowStyleMask style_mask = NSWindowStyleMaskBorderless) {
  NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:style_mask
                  backing:NSBackingStoreBuffered
                    defer:NO];
  SetupWindow(window, width, height);
  return window;
}

NativeWidgetMacOverlayNSWindow* CreateNativeWidgetMacOverlayNSWindow(
    CGFloat width,
    CGFloat height,
    NSWindowStyleMask style_mask = NSWindowStyleMaskBorderless) {
  NativeWidgetMacOverlayNSWindow* window =
      [[NativeWidgetMacOverlayNSWindow alloc]
          initWithContentRect:ui::kWindowSizeDeterminedLater
                    styleMask:style_mask
                      backing:NSBackingStoreBuffered
                        defer:NO];
  SetupWindow(window, width, height);
  return window;
}

}  // namespace

namespace remote_cocoa {

class CocoaImmersiveModeControllerTest : public ui::CocoaTest {
 public:
  CocoaImmersiveModeControllerTest() = default;

  CocoaImmersiveModeControllerTest(const CocoaImmersiveModeControllerTest&) =
      delete;
  CocoaImmersiveModeControllerTest& operator=(
      const CocoaImmersiveModeControllerTest&) = delete;

  void SetUp() override {
    ui::CocoaTest::SetUp();

    // Create a blank browser window.
    browser_ = CreateBrowserWindow(kBrowserWidth, kBrowserHeight);
    [browser_ orderBack:nil];

    // Create a blank overlay window.
    overlay_ = CreateNativeWidgetMacOverlayNSWindow(kOverlayViewWidth,
                                                    kOverlayViewHeight);
    [browser_ addChildWindow:overlay_ ordered:NSWindowAbove];
    EXPECT_EQ(overlay_.visible, YES);

    // Create a blank tab overlay window as a child of overlay window.
    tab_overlay_ = CreateNativeWidgetMacOverlayNSWindow(kTabOverlayViewWidth,
                                                        kTabOverlayViewHeight);
    [overlay_ addChildWindow:tab_overlay_ ordered:NSWindowAbove];
    EXPECT_EQ(tab_overlay_.visible, YES);
  }

  void TearDown() override {
    EXPECT_EQ(browser_.titlebarAccessoryViewControllers.count, 1u);

    [tab_overlay_ close];
    tab_overlay_ = nil;
    [overlay_ close];
    overlay_ = nil;
    [browser_ close];
    browser_ = nil;

    ui::CocoaTest::TearDown();
  }

  BrowserNativeWidgetWindow* browser() { return browser_; }
  NativeWidgetMacOverlayNSWindow* overlay() { return overlay_; }
  NativeWidgetMacOverlayNSWindow* tab_overlay() { return tab_overlay_; }
  NSArray<__kindof NSTitlebarAccessoryViewController*>* controllers() {
    return browser_.titlebarAccessoryViewControllers;
  }

 private:
  BrowserNativeWidgetWindow* __strong browser_;
  NativeWidgetMacOverlayNSWindow* __strong overlay_;
  NativeWidgetMacOverlayNSWindow* __strong tab_overlay_;
};

// Test ImmersiveModeController construction and destruction.
TEST_F(CocoaImmersiveModeControllerTest, ImmersiveModeController) {
  // Controller under test.
  auto immersive_mode_controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  immersive_mode_controller->Init();
  EXPECT_EQ(controllers().count, 2u);
  EXPECT_TRUE(overlay().ignoresMouseEvents);

  immersive_mode_controller.reset();
  EXPECT_FALSE(overlay().ignoresMouseEvents);
}

// Test that reveal locks work as expected.
TEST_F(CocoaImmersiveModeControllerTest, RevealLock) {
  // Controller under test.
  auto immersive_mode_controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  immersive_mode_controller->Init();

  // Autohide top chrome.
  immersive_mode_controller->UpdateToolbarVisibility(
      mojom::ToolbarVisibilityStyle::kAutohide);
  EXPECT_EQ(controllers().count, 2u);
  // The thin controller's height is 0.5px.
  EXPECT_EQ(controllers().firstObject.fullScreenMinHeight, 0.5);
  // The regular controller's height is 0.
  EXPECT_EQ(controllers().lastObject.fullScreenMinHeight, 0);

  // Grab 3 reveal locks and make sure that top chrome is displayed.
  EXPECT_EQ(immersive_mode_controller->reveal_lock_count(), 0);
  immersive_mode_controller->RevealLock();
  immersive_mode_controller->RevealLock();
  immersive_mode_controller->RevealLock();
  EXPECT_EQ(immersive_mode_controller->reveal_lock_count(), 3);
  EXPECT_EQ(controllers().lastObject.fullScreenMinHeight,
            controllers().lastObject.view.frame.size.height);

  // Let go of 2 reveal locks and make sure that top chrome is still displayed.
  immersive_mode_controller->RevealUnlock();
  immersive_mode_controller->RevealUnlock();
  EXPECT_EQ(controllers().lastObject.fullScreenMinHeight,
            controllers().lastObject.view.frame.size.height);

  // Let go of the final reveal lock and make sure top chrome is hidden.
  immersive_mode_controller->RevealUnlock();
  EXPECT_EQ(controllers().lastObject.fullScreenMinHeight, 0);
}

// Test that IsReveal() reflects the toolbar visibility.
TEST_F(CocoaImmersiveModeControllerTest, IsRevealed) {
  // Create a fake NSToolbarFullScreenWindow and associated views.
  NSView* titlebar_container_view = [[NSView alloc]
      initWithFrame:NSMakeRect(0, kOverlayViewHeight, kOverlayViewWidth,
                               kOverlayViewHeight)];

  NSWindow* fullscreen_window = [[NSWindow alloc]
      initWithContentRect:NSMakeRect(0, 0, kOverlayViewWidth, kBrowserHeight)
                styleMask:NSWindowStyleMaskBorderless
                  backing:NSBackingStoreBuffered
                    defer:NO];
  fullscreen_window.releasedWhenClosed = NO;
  [fullscreen_window.contentView addSubview:titlebar_container_view];
  [fullscreen_window orderBack:nil];

  auto immersive_mode_controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  base::WeakPtrFactory<ImmersiveModeControllerCocoa> weak_ptr_factory(
      immersive_mode_controller.get());

  NSTitlebarAccessoryViewController* titlebar_view_controller =
      immersive_mode_controller
          ->immersive_mode_titlebar_view_controller_for_testing();

  // Grab the content view from the controller and add it to the test
  // `titlebar_container_view`.
  BridgedContentView* overlay_view =
      immersive_mode_controller->overlay_content_view();
  [titlebar_container_view addSubview:overlay_view];
  overlay_view.frame = NSMakeRect(0, 0, kOverlayViewWidth, kOverlayViewHeight);

  [titlebar_view_controller setRevealAmount:0];
  titlebar_view_controller.fullScreenMinHeight = 0;
  EXPECT_FALSE(immersive_mode_controller->IsToolbarRevealed());

  [titlebar_view_controller setRevealAmount:1];
  EXPECT_TRUE(immersive_mode_controller->IsToolbarRevealed());

  [titlebar_view_controller setRevealAmount:0];
  titlebar_view_controller.fullScreenMinHeight = 100;
  EXPECT_TRUE(immersive_mode_controller->IsToolbarRevealed());

  [fullscreen_window close];
  fullscreen_window = nil;
}

// Test ImmersiveModeController toolbar visibility.
TEST_F(CocoaImmersiveModeControllerTest, ToolbarVisibility) {
  ASSERT_EQ(controllers().count, 1u);
  // Controller under test.
  auto immersive_mode_controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  immersive_mode_controller->Init();
  immersive_mode_controller->SetTabWindow(tab_overlay());

  // kAutoHide sets the NSWindowStyleMaskFullSizeContentView bit on the
  // browser's style mask.
  immersive_mode_controller->UpdateToolbarVisibility(
      mojom::ToolbarVisibilityStyle::kAutohide);

  // kAlways typically removes the NSWindowStyleMaskFullSizeContentView bit,
  // however is set until the fullscreen transition is complete.
  immersive_mode_controller->UpdateToolbarVisibility(
      mojom::ToolbarVisibilityStyle::kAlways);
  EXPECT_TRUE(browser().styleMask & NSWindowStyleMaskFullSizeContentView);
  immersive_mode_controller->FullscreenTransitionCompleted();
  EXPECT_FALSE(browser().styleMask & NSWindowStyleMaskFullSizeContentView);

  immersive_mode_controller->UpdateToolbarVisibility(
      mojom::ToolbarVisibilityStyle::kNone);
  // The first object is the permanent thin controller, if present.
  // The last object is the regular controller.
  EXPECT_EQ(controllers().count, 2u);
  EXPECT_TRUE(controllers().lastObject.hidden);

  immersive_mode_controller->UpdateToolbarVisibility(
      mojom::ToolbarVisibilityStyle::kAutohide);
  EXPECT_FALSE(controllers().lastObject.hidden);
}

// Test tabbed ImmersiveModeController construction and destruction.
TEST_F(CocoaImmersiveModeControllerTest, Tabbed) {
  // Controller under test.
  auto immersive_mode_controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  immersive_mode_controller->Init();
  immersive_mode_controller->SetTabWindow(tab_overlay());
  immersive_mode_controller->UpdateToolbarVisibility(
      mojom::ToolbarVisibilityStyle::kAutohide);

  EXPECT_EQ(controllers().count, 3u);
  immersive_mode_controller->UpdateToolbarVisibility(
      mojom::ToolbarVisibilityStyle::kNone);
  EXPECT_EQ(controllers().count, 2u);
}

// Test tabbed ImmersiveModeController reveal lock tests.
TEST_F(CocoaImmersiveModeControllerTest, TabbedRevealLock) {
  // Controller under test.
  auto immersive_mode_controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  immersive_mode_controller->Init();
  immersive_mode_controller->SetTabWindow(tab_overlay());
  immersive_mode_controller->FullscreenTransitionCompleted();

  // Autohide top chrome.
  immersive_mode_controller->UpdateToolbarVisibility(
      mojom::ToolbarVisibilityStyle::kAutohide);

  // A visible NSToolbar will reveal the titlebar, which hosts the tab view
  // controller. Make sure reveal lock and unlock work as expected.
  EXPECT_FALSE(browser().toolbar.visible);
  immersive_mode_controller->RevealLock();
  EXPECT_TRUE(browser().toolbar.visible);
  immersive_mode_controller->RevealUnlock();
  EXPECT_FALSE(browser().toolbar.visible);

  // Make sure the visibility state doesn't change while a reveal lock is
  // active.
  immersive_mode_controller->UpdateToolbarVisibility(
      mojom::ToolbarVisibilityStyle::kAlways);
  EXPECT_TRUE(browser().toolbar.visible);
  immersive_mode_controller->RevealLock();
  immersive_mode_controller->UpdateToolbarVisibility(
      mojom::ToolbarVisibilityStyle::kAutohide);
  EXPECT_TRUE(browser().toolbar.visible);

  // Make sure the visibility state updates after the last reveal lock has
  // been released.
  immersive_mode_controller->RevealUnlock();
  EXPECT_FALSE(browser().toolbar.visible);
}

// Test tabbed ImmersiveModeController child window observation.
TEST_F(CocoaImmersiveModeControllerTest, TabbedChildWindow) {
  // Controller under test.
  auto immersive_mode_controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  immersive_mode_controller->Init();
  immersive_mode_controller->SetTabWindow(tab_overlay());
  immersive_mode_controller->FullscreenTransitionCompleted();

  // Autohide top chrome.
  immersive_mode_controller->UpdateToolbarVisibility(
      mojom::ToolbarVisibilityStyle::kAutohide);

  // Create a popup.
  NSWindow* popup = CreateNativeWidgetMacNSWindow(kPopupWidth, kPopupHeight);
  EXPECT_EQ(immersive_mode_controller->reveal_lock_count(), 0);

  // Add the popup as a child of tab_overlay.
  [tab_overlay() addChildWindow:popup ordered:NSWindowAbove];
  EXPECT_EQ(immersive_mode_controller->reveal_lock_count(), 1);

  // Make sure that closing the popup results in the reveal lock count
  // decrementing.
  [popup close];
  EXPECT_EQ(immersive_mode_controller->reveal_lock_count(), 0);
}

// Test tabbed ImmersiveModeController z-order test.
TEST_F(CocoaImmersiveModeControllerTest, TabbedChildWindowZOrder) {
  // Controller under test.
  auto immersive_mode_controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  immersive_mode_controller->Init();
  immersive_mode_controller->SetTabWindow(tab_overlay());
  immersive_mode_controller->FullscreenTransitionCompleted();

  // Create a popup.
  NSWindow* popup = CreateNativeWidgetMacNSWindow(kPopupWidth, kPopupHeight);
  EXPECT_EQ(immersive_mode_controller->reveal_lock_count(), 0);

  // Add the popup as a child of overlay.
  [overlay() addChildWindow:popup ordered:NSWindowAbove];

  // Make sure the tab overlay window stays on z-order top.
  EXPECT_EQ(overlay().childWindows.lastObject, tab_overlay());

  [popup close];
}

// Regression test for https://crbug.com/576362377. When restoring a window into
// a fullscreen Split View space, AppKit can send
// -[NSWindowDelegate windowDidEnterFullScreen:] twice. Child windows that
// already hold a reveal lock must not be locked again.
TEST_F(CocoaImmersiveModeControllerTest,
       FullscreenTransitionCompletedTwiceWithChildWindow) {
  auto immersive_mode_controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  immersive_mode_controller->Init();
  immersive_mode_controller->SetTabWindow(tab_overlay());

  // A child window that exists before the fullscreen transition completes.
  NSWindow* popup1 = CreateNativeWidgetMacNSWindow(kPopupWidth, kPopupHeight);
  [overlay() addChildWindow:popup1 ordered:NSWindowAbove];
  EXPECT_EQ(immersive_mode_controller->reveal_lock_count(), 0);

  immersive_mode_controller->FullscreenTransitionCompleted();
  EXPECT_EQ(immersive_mode_controller->reveal_lock_count(), 1);

  // A child window added after the first completion notification.
  NSWindow* popup2 = CreateNativeWidgetMacNSWindow(kPopupWidth, kPopupHeight);
  [overlay() addChildWindow:popup2 ordered:NSWindowAbove];
  EXPECT_EQ(immersive_mode_controller->reveal_lock_count(), 2);

  // A second completion notification must not re-lock existing child windows.
  immersive_mode_controller->FullscreenTransitionCompleted();
  EXPECT_EQ(immersive_mode_controller->reveal_lock_count(), 2);

  [popup2 close];
  [popup1 close];
  EXPECT_EQ(immersive_mode_controller->reveal_lock_count(), 0);
}

class MockImmersiveModeControllerCocoa : public ImmersiveModeControllerCocoa {
 public:
  MockImmersiveModeControllerCocoa(
      BrowserNativeWidgetWindow* browser_window,
      NativeWidgetMacOverlayNSWindow* overlay_window)
      : ImmersiveModeControllerCocoa(browser_window, overlay_window) {}
  MOCK_METHOD(void, RevealLocked, (), (override));
  MOCK_METHOD(void, RevealUnlocked, (), (override));
};

TEST_F(CocoaImmersiveModeControllerTest,
       NoRevealUnlockedDuringChildReordering) {
  // Controller under test.
  testing::StrictMock<MockImmersiveModeControllerCocoa>
      immersive_mode_controller(browser(), overlay());
  immersive_mode_controller.Init();
  immersive_mode_controller.SetTabWindow(tab_overlay());
  immersive_mode_controller.FullscreenTransitionCompleted();

  // Create a popup.
  NSWindow* popup = CreateNativeWidgetMacNSWindow(100, 100);

  // Add the popup as a child of overlay.
  // Reveal lock once on child add.
  EXPECT_CALL(immersive_mode_controller, RevealLocked()).Times(1);
  [overlay() addChildWindow:popup ordered:NSWindowAbove];

  // During re-ordering, no reveal lock or unlock should happen.
  [overlay() orderWindowByShuffling:NSWindowAbove relativeTo:0];

  // Reveal unlock once on child removal.
  EXPECT_CALL(immersive_mode_controller, RevealUnlocked()).Times(1);
  [popup close];
}

TEST_F(CocoaImmersiveModeControllerTest, IgnoreRevealLocks) {
  // Controller under test.
  testing::StrictMock<MockImmersiveModeControllerCocoa>
      immersive_mode_controller(browser(), overlay());
  immersive_mode_controller.Init();
  immersive_mode_controller.SetTabWindow(tab_overlay());
  immersive_mode_controller.FullscreenTransitionCompleted();

  // Grab a reveal lock while ignore reveal locks is enabled. RevealLocked()
  // should not be called.
  EXPECT_CALL(immersive_mode_controller, RevealLocked()).Times(0);
  immersive_mode_controller.SetIgnoreRevealLocks(true);
  immersive_mode_controller.RevealLock();

  // Upon disabling ignore reveal locks, RevealLocked() should fire.
  EXPECT_CALL(immersive_mode_controller, RevealLocked()).Times(1);
  immersive_mode_controller.SetIgnoreRevealLocks(false);

  // Enable ignore reveal locks while there is an active reveal lock then call
  // RevealUnlock(). We expect RevealUnlocked() not to be called.
  EXPECT_CALL(immersive_mode_controller, RevealUnlocked()).Times(0);
  immersive_mode_controller.SetIgnoreRevealLocks(true);
  immersive_mode_controller.RevealUnlock();

  // Upon disabling ignore reveal locks, RevealUnlocked() should fire.
  EXPECT_CALL(immersive_mode_controller, RevealUnlocked()).Times(1);
  immersive_mode_controller.SetIgnoreRevealLocks(false);
}

// Regression test for https://crbug.com/482839673. Entering and exiting content
// fullscreen while reveal locks are held must hide top chrome during content
// fullscreen and restore autohide behavior once all reveal locks are released.
TEST_F(CocoaImmersiveModeControllerTest, ContentFullscreenAndRevealLocks) {
  // SetUp() attaches `tab_overlay()` as a child of `overlay()` for tabbed
  // controller tests. Detach it here so non-tabbed
  // `ImmersiveModeControllerCocoa` does not treat it as a popup child window
  // holding a reveal lock.
  [overlay() removeChildWindow:tab_overlay()];

  auto controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  controller->Init();
  controller->FullscreenTransitionCompleted();
  EXPECT_EQ(controller->reveal_lock_count(), 0);
  controller->OnTopViewBoundsChanged(
      gfx::Rect(kOverlayViewWidth, kOverlayViewHeight));

  ImmersiveModeTitlebarViewController* titlebar =
      controller->immersive_mode_titlebar_view_controller_for_testing();
  // Non-tabbed windows do not attach an NSToolbar.
  EXPECT_EQ(browser().toolbar, nil);

  // Browser fullscreen with an autohiding toolbar.
  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kAutohide);
  EXPECT_FALSE(controller->IsContentFullscreen());
  EXPECT_FALSE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, 0);

  // A prompt opens and holds top chrome on screen.
  controller->RevealLock();
  EXPECT_FALSE(controller->IsContentFullscreen());
  EXPECT_FALSE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, kOverlayViewHeight);
  EXPECT_TRUE(controller->IsToolbarRevealed());

  // Entering content fullscreen hides top chrome despite the active lock.
  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kNone);
  EXPECT_TRUE(controller->IsContentFullscreen());
  EXPECT_TRUE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, 0);
  EXPECT_FALSE(controller->IsToolbarRevealed());

  // Releasing that lock while in content fullscreen keeps top chrome hidden.
  controller->RevealUnlock();
  EXPECT_EQ(controller->reveal_lock_count(), 0);
  EXPECT_TRUE(controller->IsContentFullscreen());
  EXPECT_TRUE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, 0);
  EXPECT_FALSE(controller->IsToolbarRevealed());

  // Acquiring a new lock while in content fullscreen also keeps top chrome
  // hidden: content fullscreen ignores reveal locks.
  controller->RevealLock();
  EXPECT_EQ(controller->reveal_lock_count(), 1);
  EXPECT_TRUE(controller->IsContentFullscreen());
  EXPECT_TRUE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, 0);
  EXPECT_FALSE(controller->IsToolbarRevealed());

  // Exit content fullscreen back to browser fullscreen while the prompt is
  // still open. Reveal locks apply again, so top chrome comes back.
  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kAutohide);
  EXPECT_FALSE(controller->IsContentFullscreen());
  EXPECT_FALSE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, kOverlayViewHeight);
  EXPECT_TRUE(controller->IsToolbarRevealed());

  // Close the prompt, releasing the last reveal lock. Top chrome must settle
  // back into autohide rather than staying hidden.
  controller->RevealUnlock();
  EXPECT_EQ(controller->reveal_lock_count(), 0);
  EXPECT_FALSE(controller->IsContentFullscreen());
  EXPECT_FALSE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, 0);

  // Top chrome remains reachable: a new reveal lock brings it back, and
  // releasing it returns to autohide.
  controller->RevealLock();
  EXPECT_FALSE(controller->IsContentFullscreen());
  EXPECT_FALSE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, kOverlayViewHeight);
  EXPECT_TRUE(controller->IsToolbarRevealed());
  controller->RevealUnlock();
  EXPECT_FALSE(controller->IsContentFullscreen());
  EXPECT_FALSE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, 0);
}

// Same as above for the tabbed controller, which detaches the tab strip's
// titlebar accessory view controller in content fullscreen and must reattach it
// when returning to browser fullscreen even while a reveal lock is held.
TEST_F(CocoaImmersiveModeControllerTest,
       TabbedContentFullscreenAndRevealLocks) {
  auto controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  controller->Init();
  controller->SetTabWindow(tab_overlay());
  controller->FullscreenTransitionCompleted();
  controller->OnTopViewBoundsChanged(
      gfx::Rect(kOverlayViewWidth, kOverlayViewHeight));

  ImmersiveModeTitlebarViewController* titlebar =
      controller->immersive_mode_titlebar_view_controller_for_testing();

  // Browser fullscreen with an autohiding toolbar. The tab strip accessory
  // controller is attached (thin + regular + tab = 3); NSToolbar is hidden.
  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kAutohide);
  EXPECT_FALSE(controller->IsContentFullscreen());
  EXPECT_EQ(controllers().count, 3u);
  EXPECT_FALSE(browser().toolbar.visible);
  EXPECT_FALSE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, 0);

  // A prompt opens and holds top chrome and the tab strip on screen.
  controller->RevealLock();
  EXPECT_FALSE(controller->IsContentFullscreen());
  EXPECT_EQ(controllers().count, 3u);
  EXPECT_TRUE(browser().toolbar.visible);
  EXPECT_FALSE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, kOverlayViewHeight);
  EXPECT_TRUE(controller->IsToolbarRevealed());

  // Entering content fullscreen detaches the tab strip controller and hides
  // top chrome despite the active lock.
  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kNone);
  EXPECT_TRUE(controller->IsContentFullscreen());
  EXPECT_EQ(controllers().count, 2u);
  EXPECT_FALSE(browser().toolbar.visible);
  EXPECT_TRUE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, 0);
  EXPECT_FALSE(controller->IsToolbarRevealed());

  // Releasing that lock while in content fullscreen keeps the tab strip
  // detached and top chrome hidden.
  controller->RevealUnlock();
  EXPECT_EQ(controller->reveal_lock_count(), 0);
  EXPECT_TRUE(controller->IsContentFullscreen());
  EXPECT_EQ(controllers().count, 2u);
  EXPECT_FALSE(browser().toolbar.visible);
  EXPECT_TRUE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, 0);
  EXPECT_FALSE(controller->IsToolbarRevealed());

  // Acquiring a new lock while in content fullscreen also keeps the tab strip
  // detached and top chrome hidden.
  controller->RevealLock();
  EXPECT_EQ(controller->reveal_lock_count(), 1);
  EXPECT_TRUE(controller->IsContentFullscreen());
  EXPECT_EQ(controllers().count, 2u);
  EXPECT_FALSE(browser().toolbar.visible);
  EXPECT_TRUE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, 0);
  EXPECT_FALSE(controller->IsToolbarRevealed());

  // Exit content fullscreen while the prompt is still open. The tab strip
  // controller must be reattached and top chrome revealed.
  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kAutohide);
  EXPECT_FALSE(controller->IsContentFullscreen());
  EXPECT_EQ(controllers().count, 3u);
  EXPECT_TRUE(browser().toolbar.visible);
  EXPECT_FALSE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, kOverlayViewHeight);
  EXPECT_TRUE(controller->IsToolbarRevealed());

  // Close the prompt. Top chrome settles back into autohide while keeping the
  // tab strip controller attached and titlebar unhidden.
  controller->RevealUnlock();
  EXPECT_EQ(controller->reveal_lock_count(), 0);
  EXPECT_FALSE(controller->IsContentFullscreen());
  EXPECT_EQ(controllers().count, 3u);
  EXPECT_FALSE(browser().toolbar.visible);
  EXPECT_FALSE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, 0);

  // The tab strip and toolbar can be revealed and autohidden again.
  controller->RevealLock();
  EXPECT_FALSE(controller->IsContentFullscreen());
  EXPECT_EQ(controllers().count, 3u);
  EXPECT_TRUE(browser().toolbar.visible);
  EXPECT_FALSE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, kOverlayViewHeight);
  EXPECT_TRUE(controller->IsToolbarRevealed());
  controller->RevealUnlock();
  EXPECT_FALSE(controller->IsContentFullscreen());
  EXPECT_EQ(controllers().count, 3u);
  EXPECT_FALSE(browser().toolbar.visible);
  EXPECT_FALSE(titlebar.hidden);
  EXPECT_EQ(titlebar.fullScreenMinHeight, 0);
}

TEST_F(CocoaImmersiveModeControllerTest,
       UpdateToolbarVisibilityAlwaysWithActiveRevealLock) {
  [overlay() removeChildWindow:tab_overlay()];
  browser().styleMask |= NSWindowStyleMaskFullSizeContentView;
  auto controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  controller->Init();
  controller->FullscreenTransitionCompleted();
  controller->OnTopViewBoundsChanged(
      gfx::Rect(kOverlayViewWidth, kOverlayViewHeight));
  controller->RevealLock();
  ASSERT_TRUE(browser().styleMask & NSWindowStyleMaskFullSizeContentView);

  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kAlways);

  EXPECT_FALSE(browser().styleMask & NSWindowStyleMaskFullSizeContentView);
  EXPECT_TRUE(controller->IsToolbarRevealed());
}

TEST_F(CocoaImmersiveModeControllerTest, ToggleTabWindowInAlwaysMode) {
  [overlay() removeChildWindow:tab_overlay()];
  NSView* original_tab_content_view = tab_overlay().contentView;
  auto controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  controller->Init();
  controller->FullscreenTransitionCompleted();
  controller->OnTopViewBoundsChanged(
      gfx::Rect(kOverlayViewWidth, kOverlayViewHeight));
  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kAlways);
  ASSERT_FALSE(controller->IsTabbed());
  ASSERT_FALSE(browser().styleMask & NSWindowStyleMaskFullSizeContentView);
  ASSERT_EQ(controllers().count, 2u);
  ASSERT_EQ(browser().toolbar, nil);

  controller->SetTabWindow(tab_overlay());

  EXPECT_TRUE(controller->IsTabbed());
  EXPECT_TRUE([overlay().childWindows containsObject:tab_overlay()]);
  EXPECT_EQ(controllers().count, 3u);
  EXPECT_NE(browser().toolbar, nil);
  EXPECT_TRUE(browser().toolbar.visible);
  EXPECT_FALSE(browser().styleMask & NSWindowStyleMaskFullSizeContentView);
  EXPECT_TRUE(controller->IsToolbarRevealed());
  EXPECT_NE(tab_overlay().contentView, original_tab_content_view);
  EXPECT_TRUE(tab_overlay().ignoresMouseEvents);

  controller->SetTabWindow(nil);

  EXPECT_FALSE(controller->IsTabbed());
  EXPECT_FALSE([overlay().childWindows containsObject:tab_overlay()]);
  EXPECT_EQ(controllers().count, 2u);
  EXPECT_EQ(browser().toolbar, nil);
  EXPECT_FALSE(browser().styleMask & NSWindowStyleMaskFullSizeContentView);
  EXPECT_TRUE(controller->IsToolbarRevealed());
  EXPECT_EQ(tab_overlay().contentView, original_tab_content_view);
  EXPECT_FALSE(tab_overlay().ignoresMouseEvents);
}

TEST_F(CocoaImmersiveModeControllerTest,
       ClosingDetachedTabWindowWhileControllerAliveDoesNotCrash) {
  [overlay() removeChildWindow:tab_overlay()];
  NativeWidgetMacOverlayNSWindow* local_tab_window =
      CreateNativeWidgetMacOverlayNSWindow(kTabOverlayViewWidth,
                                           kTabOverlayViewHeight);
  [overlay() addChildWindow:local_tab_window ordered:NSWindowAbove];
  auto controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  controller->Init();
  controller->SetTabWindow(local_tab_window);
  controller->FullscreenTransitionCompleted();
  ASSERT_TRUE([overlay().childWindows containsObject:local_tab_window]);

  controller->SetTabWindow(nil);
  [local_tab_window close];

  EXPECT_FALSE(controller->IsTabbed());
  EXPECT_FALSE([overlay().childWindows containsObject:local_tab_window]);
  EXPECT_EQ(controller->reveal_lock_count(), 0);
}

TEST_F(CocoaImmersiveModeControllerTest,
       ToggleTabWindowInContentFullscreenWithRevealLock) {
  [overlay() removeChildWindow:tab_overlay()];
  auto controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  controller->Init();
  controller->FullscreenTransitionCompleted();
  controller->OnTopViewBoundsChanged(
      gfx::Rect(kOverlayViewWidth, kOverlayViewHeight));
  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kAutohide);
  controller->RevealLock();
  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kNone);
  ASSERT_TRUE(controller->IsContentFullscreen());
  ASSERT_FALSE(controller->IsToolbarRevealed());

  controller->SetTabWindow(tab_overlay());

  EXPECT_TRUE(controller->IsTabbed());
  EXPECT_TRUE(controller->IsContentFullscreen());
  EXPECT_EQ(controller->reveal_lock_count(), 1);
  EXPECT_EQ(controllers().count, 2u);
  EXPECT_FALSE(browser().toolbar.visible);
  EXPECT_FALSE(controller->IsToolbarRevealed());

  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kAutohide);

  EXPECT_FALSE(controller->IsContentFullscreen());
  EXPECT_EQ(controllers().count, 3u);
  EXPECT_TRUE(browser().toolbar.visible);
  EXPECT_TRUE(controller->IsToolbarRevealed());
}

// Verifies that adding the tab titlebar accessory in unlocked autohide mode
// (both directly mid-fullscreen and when exiting content fullscreen after a
// mid-fullscreen attach) sees a visible NSToolbar before TitlebarHide()
// transitions `toolbar.visible` to NO so AppKit collapses the accessory
// instead of leaving it visible without the toolbar.
TEST_F(CocoaImmersiveModeControllerTest,
       AttachTabWindowInAutohideTransitionsToolbarVisibleToHidden) {
  ToolbarObservingBrowserWindow* local_browser =
      [[ToolbarObservingBrowserWindow alloc]
          initWithContentRect:ui::kWindowSizeDeterminedLater
                    styleMask:NSWindowStyleMaskTitled |
                              NSWindowStyleMaskClosable |
                              NSWindowStyleMaskMiniaturizable |
                              NSWindowStyleMaskResizable
                      backing:NSBackingStoreBuffered
                        defer:NO];
  SetupWindow(local_browser, kBrowserWidth, kBrowserHeight);
  [local_browser orderBack:nil];
  NativeWidgetMacOverlayNSWindow* local_overlay =
      CreateNativeWidgetMacOverlayNSWindow(kOverlayViewWidth,
                                           kOverlayViewHeight);
  [local_browser addChildWindow:local_overlay ordered:NSWindowAbove];
  NativeWidgetMacOverlayNSWindow* local_tab_overlay =
      CreateNativeWidgetMacOverlayNSWindow(kTabOverlayViewWidth,
                                           kTabOverlayViewHeight);
  base::ScopedClosureRunner close_windows(base::BindLambdaForTesting([&]() {
    [local_tab_overlay close];
    [local_overlay close];
    [local_browser close];
  }));
  auto controller = std::make_unique<ImmersiveModeControllerCocoa>(
      local_browser, local_overlay);
  controller->Init();
  controller->FullscreenTransitionCompleted();
  controller->OnTopViewBoundsChanged(
      gfx::Rect(kOverlayViewWidth, kOverlayViewHeight));
  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kAutohide);
  ASSERT_EQ(local_browser.toolbar, nil);
  ASSERT_FALSE(local_browser.toolbarVisibleOnAttach.has_value());
  ASSERT_FALSE(local_browser.toolbarVisibleOnTabAccessoryAdd.has_value());

  controller->SetTabWindow(local_tab_overlay);

  EXPECT_EQ(local_browser.toolbarVisibleOnAttach, false);
  EXPECT_EQ(local_browser.toolbarVisibleOnTabAccessoryAdd, true);
  EXPECT_NE(local_browser.toolbar, nil);
  EXPECT_FALSE(local_browser.toolbar.visible);
  EXPECT_EQ(local_browser.titlebarAccessoryViewControllers.count, 3u);
  EXPECT_TRUE(local_browser.styleMask & NSWindowStyleMaskFullSizeContentView);

  controller->SetTabWindow(nil);
  [local_browser resetObservations];
  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kNone);
  controller->SetTabWindow(local_tab_overlay);
  EXPECT_EQ(local_browser.toolbarVisibleOnAttach, false);
  EXPECT_FALSE(local_browser.toolbarVisibleOnTabAccessoryAdd.has_value());
  EXPECT_EQ(local_browser.titlebarAccessoryViewControllers.count, 2u);
  EXPECT_FALSE(local_browser.toolbar.visible);

  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kAutohide);

  EXPECT_EQ(local_browser.toolbarVisibleOnTabAccessoryAdd, true);
  EXPECT_EQ(local_browser.titlebarAccessoryViewControllers.count, 3u);
  EXPECT_FALSE(local_browser.toolbar.visible);
  EXPECT_TRUE(local_browser.styleMask & NSWindowStyleMaskFullSizeContentView);
}

// Verifies that attaching `tab_overlay()` in autohide mode moves
// `tab_overlay()` offscreen even when its anchor view has an empty frame (e.g.,
// right after BridgedContentView::viewDidMoveToWindow zeroes its frame before
// AutoLayout).
TEST_F(CocoaImmersiveModeControllerTest,
       TabWindowMovedOffscreenInAutohideWhenAnchorFrameEmpty) {
  [overlay() removeChildWindow:tab_overlay()];
  auto controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  controller->Init();
  controller->FullscreenTransitionCompleted();
  controller->OnTopViewBoundsChanged(
      gfx::Rect(kOverlayViewWidth, kOverlayViewHeight));
  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kAutohide);
  NSTitlebarAccessoryViewController* titlebar =
      controller->immersive_mode_titlebar_view_controller_for_testing();
  NSView* original_tab_content_view = tab_overlay().contentView;
  controller->SetTabWindow(tab_overlay());
  // Non-fullscreen test windows keep `revealAmount` at 1.0 by default; set it
  // to 0 to simulate an autohidden fullscreen titlebar.
  [titlebar setRevealAmount:0];
  ASSERT_FALSE(controller->IsToolbarRevealed());
  [tab_overlay() setFrameOrigin:NSZeroPoint];
  ASSERT_TRUE(NSIntersectsRect(tab_overlay().frame, browser().frame));
  [original_tab_content_view setFrameSize:NSZeroSize];

  controller->Reanchor();

  EXPECT_FALSE(controller->IsToolbarRevealed());
  EXPECT_FALSE(browser().toolbar.visible);
  EXPECT_GE(NSMinY(tab_overlay().frame), NSMaxY(browser().frame));
  EXPECT_FALSE(NSIntersectsRect(tab_overlay().frame, browser().frame));
}

TEST_F(CocoaImmersiveModeControllerTest,
       DetachTabWindowReleasesTabChildRevealLock) {
  auto controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  controller->Init();
  controller->SetTabWindow(tab_overlay());
  controller->FullscreenTransitionCompleted();
  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kAutohide);
  NSWindow* popup = CreateNativeWidgetMacNSWindow(kPopupWidth, kPopupHeight);
  [tab_overlay() addChildWindow:popup ordered:NSWindowAbove];
  ASSERT_EQ(controller->reveal_lock_count(), 1);

  controller->SetTabWindow(nil);

  EXPECT_EQ(controller->reveal_lock_count(), 0);
  EXPECT_FALSE(controller->IsTabbed());

  [popup close];
}

// Verifies that child windows already on `tab_overlay()` before
// `SetTabWindow()` do not trigger removal crashes before fullscreen completes,
// receive a reveal lock once `FullscreenTransitionCompleted()` runs, and
// unlock cleanly when closed.
TEST_F(CocoaImmersiveModeControllerTest,
       PreExistingTabChildWindowLockedOnFullscreenComplete) {
  NSWindow* early_closed_popup =
      CreateNativeWidgetMacNSWindow(kPopupWidth, kPopupHeight);
  NSWindow* persistent_popup =
      CreateNativeWidgetMacNSWindow(kPopupWidth, kPopupHeight);
  [tab_overlay() addChildWindow:early_closed_popup ordered:NSWindowAbove];
  [tab_overlay() addChildWindow:persistent_popup ordered:NSWindowAbove];
  auto controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  controller->Init();
  controller->SetTabWindow(tab_overlay());
  ASSERT_EQ(controller->reveal_lock_count(), 0);

  [early_closed_popup close];
  EXPECT_EQ(controller->reveal_lock_count(), 0);

  controller->FullscreenTransitionCompleted();
  EXPECT_EQ(controller->reveal_lock_count(), 1);

  controller->FullscreenTransitionCompleted();
  EXPECT_EQ(controller->reveal_lock_count(), 1);

  [persistent_popup close];
  EXPECT_EQ(controller->reveal_lock_count(), 0);
}

// Verifies that attaching `tab_overlay()` after fullscreen completes locks any
// pre-existing child window after toolbar configuration settles and unlocks
// cleanly when the child closes.
TEST_F(CocoaImmersiveModeControllerTest,
       AttachTabWindowAfterFullscreenCompleteLocksPreExistingChild) {
  [overlay() removeChildWindow:tab_overlay()];
  auto controller =
      std::make_unique<ImmersiveModeControllerCocoa>(browser(), overlay());
  controller->Init();
  controller->FullscreenTransitionCompleted();
  controller->UpdateToolbarVisibility(mojom::ToolbarVisibilityStyle::kAutohide);
  NSWindow* popup = CreateNativeWidgetMacNSWindow(kPopupWidth, kPopupHeight);
  [tab_overlay() addChildWindow:popup ordered:NSWindowAbove];
  ASSERT_EQ(controller->reveal_lock_count(), 0);

  controller->SetTabWindow(tab_overlay());

  EXPECT_EQ(controller->reveal_lock_count(), 1);
  EXPECT_TRUE(browser().toolbar.visible);

  [popup close];

  EXPECT_EQ(controller->reveal_lock_count(), 0);
  EXPECT_FALSE(browser().toolbar.visible);
}

// Verifies that if a re-entrant observer closes a pre-existing child window
// during `ObserveChildWindows()`'s reveal lock application, the removal is
// observed so the reveal lock is not leaked.
TEST_F(CocoaImmersiveModeControllerTest,
       ReEntrantChildRemovalDuringObserveChildWindowsDoesNotLeak) {
  NSWindow* popup1 = CreateNativeWidgetMacNSWindow(kPopupWidth, kPopupHeight);
  NSWindow* popup2 = CreateNativeWidgetMacNSWindow(kPopupWidth, kPopupHeight);
  [tab_overlay() addChildWindow:popup1 ordered:NSWindowAbove];
  [tab_overlay() addChildWindow:popup2 ordered:NSWindowAbove];
  testing::StrictMock<MockImmersiveModeControllerCocoa> controller(browser(),
                                                                   overlay());
  controller.Init();
  controller.SetTabWindow(tab_overlay());
  EXPECT_CALL(controller, RevealLocked())
      .WillOnce([&popup2]() { [popup2 close]; })
      .WillOnce(testing::Return());
  EXPECT_CALL(controller, RevealUnlocked()).Times(1);

  controller.FullscreenTransitionCompleted();

  EXPECT_EQ(controller.reveal_lock_count(), 1);

  [popup1 close];

  EXPECT_EQ(controller.reveal_lock_count(), 0);
}

}  // namespace remote_cocoa
