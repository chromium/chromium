// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/remote_cocoa/app_shim/browser_native_widget_window_mac.h"

#include <AppKit/AppKit.h>
#import <objc/runtime.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#import "base/apple/scoped_objc_class_swizzler.h"
#include "base/functional/callback.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#import "components/remote_cocoa/app_shim/features.h"
#import "components/remote_cocoa/app_shim/native_widget_mac_nswindow.h"
#import "components/remote_cocoa/app_shim/native_widget_ns_window_bridge.h"
#import "components/remote_cocoa/app_shim/native_widget_ns_window_host_helper.h"
#import "components/remote_cocoa/app_shim/views_nswindow_delegate.h"
#import "components/remote_cocoa/app_shim/window_move_loop.h"
#include "components/remote_cocoa/common/native_widget_ns_window_host.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/platform_test.h"
#include "ui/accelerated_widget_mac/ca_transaction_observer.h"
#include "ui/base/cocoa/window_size_constants.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/display/screen.h"
#import "ui/gfx/mac/coordinate_conversion.h"

using NativeWidgetMacOverlayNSWindowTest = PlatformTest;

@interface NSWindow (PrivateTestAPI)
- (void)_setFrame:(NSRect)frameRect
    fromAdjustmentToScreen:(NSScreen*)screen
            anchorIfNeeded:(CGPoint*)anchor
                   animate:(BOOL)animate;
- (void)_setFrameAfterMove:(NSRect)frameRect;
@end

namespace {
const char kAfterMoveCallsKey = 0;
const char kAdjustmentCallsKey = 0;
}  // namespace

// Swizzled onto NSWindow so NativeWidgetMacNSWindow's overrides stay active.
@interface FrameAdjustmentTestWindow : NSWindow
@end

@implementation FrameAdjustmentTestWindow

- (void)_setFrameAfterMove:(NSRect)frameRect {
  int after_move_calls =
      [objc_getAssociatedObject(self, &kAfterMoveCallsKey) intValue] + 1;
  objc_setAssociatedObject(self, &kAfterMoveCallsKey, @(after_move_calls),
                           OBJC_ASSOCIATION_RETAIN_NONATOMIC);
  // Bound recursion even if a regression removes the production guards.
  if (after_move_calls > 1) {
    return;
  }
  [self _setFrameAfterMove:frameRect];
  [self _setFrame:frameRect
      fromAdjustmentToScreen:nil
              anchorIfNeeded:nullptr
                     animate:NO];
}

- (void)_setFrame:(NSRect)frameRect
    fromAdjustmentToScreen:(NSScreen*)screen
            anchorIfNeeded:(CGPoint*)anchor
                   animate:(BOOL)animate {
  int adjustment_calls =
      [objc_getAssociatedObject(self, &kAdjustmentCallsKey) intValue] + 1;
  objc_setAssociatedObject(self, &kAdjustmentCallsKey, @(adjustment_calls),
                           OBJC_ASSOCIATION_RETAIN_NONATOMIC);
  if (adjustment_calls > 1) {
    return;
  }
  [self _setFrame:frameRect
      fromAdjustmentToScreen:screen
              anchorIfNeeded:anchor
                     animate:animate];
  [self _setFrameAfterMove:frameRect];
  [self setFrame:frameRect display:NO];
}

@end

namespace {
NSArray* g_fake_screens = nil;
NSPoint g_fake_mouse_location = {};
}  // namespace

@interface FakeMoveLoopScreen : NSObject
@property(nonatomic) NSRect frame;
@property(nonatomic) NSRect visibleFrame;
@end

@implementation FakeMoveLoopScreen
@synthesize frame = _frame;
@synthesize visibleFrame = _visibleFrame;
@end

@interface FakeScreensDonor : NSObject
+ (NSArray<NSScreen*>*)screens;
@end

@implementation FakeScreensDonor
+ (NSArray<NSScreen*>*)screens {
  return g_fake_screens;
}
@end

@interface FakeMouseLocationDonor : NSObject
+ (NSPoint)mouseLocation;
@end

@implementation FakeMouseLocationDonor
+ (NSPoint)mouseLocation {
  return g_fake_mouse_location;
}
@end

@interface NSThemeFrame (PrivateTrafficLightsAPI)
- (void)setButtonRevealAmount:(double)amount;
@property(readonly) NSView* closeButton;
@property(readonly) NSView* minimizeButton;
@property(readonly) NSView* zoomButton;
@end

// Test that private NSThemeFrame traffic light methods can be used to always
// show the traffic lights.
TEST(BrowserNativeWidgetWindowTest, AlwaysShowTrafficLights) {
  BrowserNativeWidgetWindow* browser_window = [[BrowserNativeWidgetWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                          NSWindowStyleMaskMiniaturizable |
                          NSWindowStyleMaskResizable
                  backing:NSBackingStoreBuffered
                    defer:NO];
  NSThemeFrame* theme_frame = base::apple::ObjCCastStrict<NSThemeFrame>(
      browser_window.contentView.superview);

  // Make sure the `NSThemeFrame` responds to the private API we are declaring.
  ASSERT_TRUE([theme_frame respondsToSelector:@selector(closeButton)]);
  ASSERT_TRUE([theme_frame respondsToSelector:@selector(minimizeButton)]);
  ASSERT_TRUE([theme_frame respondsToSelector:@selector(zoomButton)]);
  ASSERT_TRUE(
      [theme_frame respondsToSelector:@selector(setButtonRevealAmount:)]);

  // Ensure the traffic lights are visible.
  EXPECT_EQ(theme_frame.closeButton.alphaValue, 1.0);
  EXPECT_EQ(theme_frame.minimizeButton.alphaValue, 1.0);
  EXPECT_EQ(theme_frame.zoomButton.alphaValue, 1.0);

  // Hide the traffic lights.
  [theme_frame setButtonRevealAmount:0];
  EXPECT_EQ(theme_frame.closeButton.alphaValue, 0.0);
  EXPECT_EQ(theme_frame.minimizeButton.alphaValue, 0.0);
  EXPECT_EQ(theme_frame.zoomButton.alphaValue, 0.0);

  // Always show the traffic lights.
  [browser_window setAlwaysShowTrafficLights:YES];
  EXPECT_EQ(theme_frame.closeButton.alphaValue, 1.0);
  EXPECT_EQ(theme_frame.minimizeButton.alphaValue, 1.0);
  EXPECT_EQ(theme_frame.zoomButton.alphaValue, 1.0);

  // Try to hide the traffic lights again, they should remain visible.
  [theme_frame setButtonRevealAmount:0.0];
  EXPECT_EQ(theme_frame.closeButton.alphaValue, 1.0);
  EXPECT_EQ(theme_frame.minimizeButton.alphaValue, 1.0);
  EXPECT_EQ(theme_frame.zoomButton.alphaValue, 1.0);

  // Remove the always show pin, the traffic lights should be able hide again.
  [browser_window setAlwaysShowTrafficLights:NO];

  // Subsequent calls to `-setButtonRevealAmount:` with the same parameter value
  // will have no effect. Call with a temporary value, then with the desired
  // value.
  [theme_frame setButtonRevealAmount:1.0];
  [theme_frame setButtonRevealAmount:0];
  EXPECT_EQ(theme_frame.closeButton.alphaValue, 0.0);
  EXPECT_EQ(theme_frame.minimizeButton.alphaValue, 0.0);
  EXPECT_EQ(theme_frame.zoomButton.alphaValue, 0.0);
}

// Test that a window with enforceNeverMadeVisible cannot be ordered in.
// This prevents external frameworks (e.g., AuthenticationServicesCore)
// from making the invisible proxy window visible as a side effect of
// presenting modal dialogs. See https://crbug.com/325931972.
TEST(NativeWidgetMacNSWindowTest, EnforceNeverMadeVisibleBlocksOrderIn) {
  NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskBorderless
                  backing:NSBackingStoreBuffered
                    defer:NO];

  [window enforceNeverMadeVisible];
  EXPECT_FALSE([window isVisible]);

  // orderWindow:NSWindowAbove should be blocked.
  [window orderWindow:NSWindowAbove relativeTo:0];
  EXPECT_FALSE([window isVisible]);

  // orderWindow:NSWindowBelow should also be blocked.
  [window orderWindow:NSWindowBelow relativeTo:0];
  EXPECT_FALSE([window isVisible]);

  // orderWindow:NSWindowOut should still work (ordering out is fine).
  [window orderWindow:NSWindowOut relativeTo:0];
  EXPECT_FALSE([window isVisible]);
}

namespace {

class DummyNativeWidgetNSWindowHost
    : public remote_cocoa::mojom::NativeWidgetNSWindowHost {
 public:
  DummyNativeWidgetNSWindowHost() = default;
  ~DummyNativeWidgetNSWindowHost() override = default;

  const gfx::Rect& last_window_bounds_in_screen_dips() const {
    return last_window_bounds_in_screen_dips_;
  }
  void set_on_window_geometry_changed(base::RepeatingClosure callback) {
    on_window_geometry_changed_ = std::move(callback);
  }
  void set_on_window_has_closed(base::OnceClosure callback) {
    on_window_has_closed_ = std::move(callback);
  }

 private:
  void OnVisibilityChanged(bool visible) override {}
  void OnSpaceActivationChanged(bool is_space_active) override {}
  void OnWindowOcclusionChanged(bool occluded) override {}
  void OnWindowNativeThemeChanged() override {}
  void OnViewSizeChanged(const gfx::Size& new_size) override {}
  void SetKeyboardAccessible(bool enabled) override {}
  void OnIsFirstResponderChanged(bool is_first_responder) override {}
  void OnMouseCaptureActiveChanged(bool capture_is_active) override {}
  void OnScrollEvent(std::unique_ptr<ui::Event> event) override {}
  void OnMouseEvent(std::unique_ptr<ui::Event> event) override {}
  void OnGestureEvent(std::unique_ptr<ui::Event> event) override {}
  void OnWindowGeometryChanged(
      const gfx::Rect& window_bounds_in_screen_dips,
      const gfx::Rect& content_bounds_in_screen_dips) override {
    last_window_bounds_in_screen_dips_ = window_bounds_in_screen_dips;
    if (on_window_geometry_changed_) {
      on_window_geometry_changed_.Run();
    }
  }
  void OnWindowWillMove() override {}
  void OnWindowDidEndMove() override {}
  void OnWindowWillStartLiveResize() override {}
  void OnWindowDidEndLiveResize() override {}
  void OnWindowFullscreenTransitionStart(
      bool target_fullscreen_state) override {}
  void OnWindowFullscreenTransitionComplete(bool is_fullscreen) override {}
  void OnWindowMiniaturizedChanged(bool miniaturized) override {}
  void OnWindowZoomedChanged(bool zoomed) override {}
  void OnWindowDisplayChanged(const display::Display& display) override {}
  void OnWindowWillClose() override {}
  void OnWindowHasClosed() override {
    if (on_window_has_closed_) {
      std::move(on_window_has_closed_).Run();
    }
  }
  void OnWindowKeyStatusChanged(bool is_key,
                                bool is_content_first_responder,
                                bool full_keyboard_access_enabled) override {}
  void OnWindowStateRestorationDataChanged(
      const std::vector<uint8_t>& data) override {}
  void OnVisibleOnAllWorkspacesChanged(bool visible) override {}
  void OnSheetModalShown() override {}
  void OnSheetModalClosed() override {}
  void OnImmersiveFullscreenToolbarRevealChanged(bool is_revealed) override {}
  void OnImmersiveFullscreenMenuBarRevealChanged(
      double reveal_amount) override {}
  void OnAutohidingMenuBarHeightChanged(int menu_bar_height) override {}
  void OnImmersiveFullscreenTitlebarFrameChanged(
      const gfx::Rect& frame) override {}
  void DoDialogButtonAction(ui::mojom::DialogButton button) override {}
  void OnFocusWindowToolbar() override {}
  void SetRemoteAccessibilityTokens(
      const std::vector<uint8_t>& window_token,
      const std::vector<uint8_t>& view_token) override {}
  void GetSheetOffsetY(GetSheetOffsetYCallback callback) override {
    std::move(callback).Run(0);
  }
  void DispatchKeyEventRemote(
      std::unique_ptr<ui::Event> event,
      DispatchKeyEventRemoteCallback callback) override {
    std::move(callback).Run(false);
  }
  void DispatchKeyEventToMenuControllerRemote(
      std::unique_ptr<ui::Event> event,
      DispatchKeyEventToMenuControllerRemoteCallback callback) override {
    std::move(callback).Run(false, false);
  }
  void DispatchMonitorEvent(std::unique_ptr<ui::Event> event,
                            bool target_is_this_window,
                            DispatchMonitorEventCallback callback) override {
    std::move(callback).Run(false);
  }
  void GetHasMenuController(GetHasMenuControllerCallback callback) override {
    std::move(callback).Run(false);
  }
  void GetHitTestResult(const gfx::Point& location_in_content,
                        GetHitTestResultCallback callback) override {
    std::move(callback).Run(remote_cocoa::mojom::HitTestResult::kOther);
  }
  void GetTooltipTextAt(const gfx::Point& location_in_content,
                        GetTooltipTextAtCallback callback) override {
    std::move(callback).Run(std::u16string());
  }
  void GetIsFocusedViewTextual(
      GetIsFocusedViewTextualCallback callback) override {
    std::move(callback).Run(false);
  }
  void GetWidgetIsModal(GetWidgetIsModalCallback callback) override {
    std::move(callback).Run(false);
  }
  void GetDialogButtonInfo(ui::mojom::DialogButton button,
                           GetDialogButtonInfoCallback callback) override {
    std::move(callback).Run(false, std::u16string(), false, false);
  }
  void GetDoDialogButtonsExist(
      GetDoDialogButtonsExistCallback callback) override {
    std::move(callback).Run(false);
  }
  void GetShouldShowWindowTitle(
      GetShouldShowWindowTitleCallback callback) override {
    std::move(callback).Run(false);
  }
  bool GetShouldShowWindowTitle(bool* show_title) override {
    *show_title = false;
    return true;
  }
  void GetCanWindowBecomeKey(GetCanWindowBecomeKeyCallback callback) override {
    std::move(callback).Run(false);
  }
  void GetAlwaysRenderWindowAsKey(
      GetAlwaysRenderWindowAsKeyCallback callback) override {
    std::move(callback).Run(false);
  }
  bool GetAlwaysRenderWindowAsKey(bool* always_render_as_key) override {
    *always_render_as_key = false;
    return true;
  }
  void OnWindowCloseRequested(
      OnWindowCloseRequestedCallback callback) override {
    std::move(callback).Run(false);
  }
  void GetWindowFrameTitlebarHeight(
      GetWindowFrameTitlebarHeightCallback callback) override {
    std::move(callback).Run(false, 0.0f);
  }
  void GetRootViewAccessibilityToken(
      GetRootViewAccessibilityTokenCallback callback) override {
    std::move(callback).Run(base::kNullProcessId, std::vector<uint8_t>());
  }
  void ValidateUserInterfaceItem(
      int32_t command,
      ValidateUserInterfaceItemCallback callback) override {
    std::move(callback).Run(
        remote_cocoa::mojom::ValidateUserInterfaceItemResult::New());
  }
  void WillExecuteCommand(
      int32_t command,
      ui::mojom::WindowOpenDisposition window_open_disposition,
      bool is_before_first_responder,
      ExecuteCommandCallback callback) override {
    std::move(callback).Run(false);
  }
  void ExecuteCommand(int32_t command,
                      ui::mojom::WindowOpenDisposition window_open_disposition,
                      bool is_before_first_responder,
                      ExecuteCommandCallback callback) override {
    std::move(callback).Run(false);
  }
  void HandleAccelerator(const ui::Accelerator& accelerator,
                         bool require_priority_handler,
                         HandleAcceleratorCallback callback) override {
    std::move(callback).Run(false);
  }

  gfx::Rect last_window_bounds_in_screen_dips_;
  base::RepeatingClosure on_window_geometry_changed_;
  base::OnceClosure on_window_has_closed_;
};

class DummyNativeWidgetNSWindowHostHelper
    : public remote_cocoa::NativeWidgetNSWindowHostHelper {
 public:
  DummyNativeWidgetNSWindowHostHelper() = default;
  ~DummyNativeWidgetNSWindowHostHelper() override = default;

 private:
  id GetNativeViewAccessible() override { return nil; }
  void DispatchKeyEvent(ui::KeyEvent* event) override {}
  bool DispatchKeyEventToMenuController(ui::KeyEvent* event) override {
    return false;
  }
  void GetWordAt(const gfx::Point& location_in_content,
                 bool* found_word,
                 gfx::DecoratedText* decorated_word,
                 gfx::Point* baseline_point) override {
    *found_word = false;
  }
  remote_cocoa::DragDropClient* GetDragDropClient() override { return nullptr; }
  ui::TextInputClient* GetTextInputClient() override { return nullptr; }
};

}  // namespace

@interface TestLiveResizeNSWindow : NativeWidgetMacNSWindow
@property(nonatomic, assign) BOOL mockInLiveResize;
@property(nonatomic, assign) NSWindowLiveResizeEdges mockLiveResizeEdges;
@end

@implementation TestLiveResizeNSWindow
@synthesize mockInLiveResize = _mockInLiveResize;
@synthesize mockLiveResizeEdges = _mockLiveResizeEdges;

- (BOOL)inLiveResize {
  return _mockInLiveResize;
}

- (NSWindowLiveResizeEdges)liveResizeEdges {
  return _mockLiveResizeEdges;
}
@end

// Subclass that runs -constrainFrameRect:toScreen: during
// -setFrame:display:animate: even when the test window is not ordered on
// screen, matching AppKit's behavior for visible dragged windows.
@interface TestConstrainingNSWindow : NativeWidgetMacNSWindow
@end

@implementation TestConstrainingNSWindow
- (void)setFrame:(NSRect)frameRect display:(BOOL)flag animate:(BOOL)animate {
  NSRect constrained = [self constrainFrameRect:frameRect
                                       toScreen:[NSScreen mainScreen]];
  [super setFrame:constrained display:flag animate:animate];
}
@end

// Tests that AppKit frame adjustments (such as clamping window position to
// screen boundaries) are suppressed when a window move loop is active, allowing
// windows to be dragged smoothly across display boundaries without coordinate
// jumping.
TEST(NativeWidgetMacNSWindowTest,
     SuppressAppKitFrameAdjustmentsDuringMoveLoop) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      remote_cocoa::features::kSuppressAppKitFrameAdjustmentsDuringMoveLoop);

  display::ScopedNativeScreen screen;
  @autoreleasepool {
    NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        1, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);
    bridge->SetWindowMoveLoopForTesting(
        std::make_unique<remote_cocoa::CocoaWindowMoveLoop>(bridge.get(),
                                                            NSZeroPoint));

    // Verify that constraining the frame rect returns the requested offscreen
    // frame unchanged without AppKit clamping while the move loop is active.
    NSScreen* main_screen = [NSScreen mainScreen];
    NSRect offscreen_rect = NSMakeRect(-5000, -5000, 400, 400);
    NSRect constrained = [window constrainFrameRect:offscreen_rect
                                           toScreen:main_screen];
    EXPECT_TRUE(NSEqualRects(constrained, offscreen_rect));

    // Save initial frame and verify that AppKit internal frame adjustment
    // callbacks do not modify the frame while the move loop is active.
    NSRect initial_frame = [window frame];

    [window _setFrame:NSMakeRect(200, 200, 400, 400)
        fromAdjustmentToScreen:main_screen
                anchorIfNeeded:nullptr
                       animate:NO];
    EXPECT_TRUE(NSEqualRects([window frame], initial_frame));

    [window _setFrameAfterMove:NSMakeRect(300, 300, 400, 400)];
    EXPECT_TRUE(NSEqualRects([window frame], initial_frame));

    bridge->EndMoveLoop();
    [window close];
  }
}

// Tests that when the feature flag is disabled, AppKit frame adjustment
// delegation and SetBounds() do not suppress or re-baseline an active move
// loop.
TEST(NativeWidgetMacNSWindowTest,
     SuppressAppKitFrameAdjustmentsDuringMoveLoop_Disabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      remote_cocoa::features::kSuppressAppKitFrameAdjustmentsDuringMoveLoop);

  display::ScopedNativeScreen screen;
  @autoreleasepool {
    NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        2, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);
    bridge->SetWindowMoveLoopForTesting(
        std::make_unique<remote_cocoa::CocoaWindowMoveLoop>(bridge.get(),
                                                            NSZeroPoint));

    NSRect new_frame = NSMakeRect(200, 200, 400, 400);
    [window _setFrameAfterMove:new_frame];
    // When the feature is disabled, _setFrameAfterMove: forwards to super on
    // macOS versions where NSWindow implements this private selector, and
    // safely no-ops otherwise.
    if ([NSWindow instancesRespondToSelector:@selector(_setFrameAfterMove:)]) {
      EXPECT_TRUE(NSEqualRects([window frame], new_frame));
    }

    // With the feature disabled, SetBounds() must not re-baseline the active
    // move loop.
    gfx::Rect updated_bounds(300, 250, 500, 350);
    bridge->SetBounds(updated_bounds.origin(), updated_bounds.size(),
                      gfx::Size(100, 100), std::nullopt);
    EXPECT_TRUE(NSEqualRects(
        bridge->window_move_loop()->base_frame_for_testing(), NSZeroRect));

    bridge->EndMoveLoop();
    [window close];
  }
}

// Tests that AppKit frame adjustment callbacks (_setFrameAfterMove: and
// _setFrame:fromAdjustmentToScreen:anchorIfNeeded:animate:) are suppressed
// during live resize to prevent asynchronous move callbacks from triggering
// recursive resize loops.
TEST(NativeWidgetMacNSWindowTest,
     SuppressAppKitFrameAdjustmentsDuringLiveResize) {
  display::ScopedNativeScreen screen;
  @autoreleasepool {
    TestLiveResizeNSWindow* window = [[TestLiveResizeNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        1, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);

    const NSRect initial_frame = NSMakeRect(100, 100, 400, 300);
    [window setFrame:initial_frame display:NO];

    window.mockInLiveResize = YES;

    // Verify that AppKit internal frame adjustment callbacks do not modify the
    // frame while in live resize.
    NSScreen* main_screen = [NSScreen mainScreen];
    [window _setFrame:NSMakeRect(200, 200, 400, 400)
        fromAdjustmentToScreen:main_screen
                anchorIfNeeded:nullptr
                       animate:NO];
    EXPECT_TRUE(NSEqualRects([window frame], initial_frame));

    [window _setFrameAfterMove:NSMakeRect(300, 300, 400, 400)];
    EXPECT_TRUE(NSEqualRects([window frame], initial_frame));

    window.mockInLiveResize = NO;
    [window close];
  }
}

// Tests that AppKit frame adjustments remain suppressed while an async live
// resize frame is pending. This prevents AppKit from adjusting the window
// frame when inLiveResize clears before the final frame arrives.
TEST(NativeWidgetMacNSWindowTest,
     SuppressAppKitFrameAdjustmentsDuringPendingLiveResizeFrame) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kAsyncLiveResize);

  display::ScopedNativeScreen screen;
  @autoreleasepool {
    NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        2, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);

    const NSRect initial_frame = NSMakeRect(100, 100, 400, 300);
    [window setFrame:initial_frame display:NO];

    EXPECT_FALSE(bridge->HasPendingLiveResizeFrame());

    // Queue a pending live resize frame with different content size so it is
    // stored in live_resize_.pending_window_frame awaiting compositor response.
    const NSRect pending_frame = NSMakeRect(100, 100, 500, 400);
    bridge->SendWindowFrameChangeToHost(pending_frame);
    EXPECT_TRUE(bridge->HasPendingLiveResizeFrame());

    // Verify that AppKit internal frame adjustment callbacks do not modify the
    // frame while a live resize frame is pending.
    NSScreen* main_screen = [NSScreen mainScreen];
    [window _setFrame:NSMakeRect(200, 200, 400, 400)
        fromAdjustmentToScreen:main_screen
                anchorIfNeeded:nullptr
                       animate:NO];
    EXPECT_TRUE(NSEqualRects([window frame], initial_frame));

    [window _setFrameAfterMove:NSMakeRect(300, 300, 400, 400)];
    EXPECT_TRUE(NSEqualRects([window frame], initial_frame));

    [window close];
  }
}

// Tests that AppKit frame adjustments are suppressed specifically when dragging
// across display boundaries, ensuring position is not clamped or locked.
TEST(NativeWidgetMacNSWindowTest,
     SuppressAppKitFrameAdjustmentsAcrossDisplayBoundaries) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      remote_cocoa::features::kSuppressAppKitFrameAdjustmentsDuringMoveLoop);

  display::ScopedNativeScreen screen;
  @autoreleasepool {
    NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        3, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);

    // Set up an active move loop.
    bridge->SetWindowMoveLoopForTesting(
        std::make_unique<remote_cocoa::CocoaWindowMoveLoop>(bridge.get(),
                                                            NSZeroPoint));

    NSScreen* main_screen = [NSScreen mainScreen];

    // Position the test frame safely within the vertical visible bounds of
    // main_screen so that top-edge menu bar clamping does not alter its Y
    // position on low-resolution bot displays.
    CGFloat visible_top = NSMaxY(main_screen.visibleFrame);
    CGFloat frame_height = std::min<CGFloat>(200, visible_top / 3);
    CGFloat frame_y = visible_top - frame_height - 50;

    // Simulate window dragging across display boundary line (e.g. x = 1728).
    NSRect boundary_frame = NSMakeRect(1728, frame_y, 400, frame_height);
    [window setFrame:boundary_frame display:NO];

    // Verify constrainFrameRect returns the unconstrained boundary frame.
    NSRect constrained = [window constrainFrameRect:boundary_frame
                                           toScreen:main_screen];
    EXPECT_TRUE(NSEqualRects(constrained, boundary_frame));

    // Simulate stale AppKit frame adjustment events firing during drag across
    // boundary.
    NSRect stale_appkit_frame = NSMakeRect(1600, frame_y, 400, frame_height);

    [window _setFrame:stale_appkit_frame
        fromAdjustmentToScreen:main_screen
                anchorIfNeeded:nullptr
                       animate:NO];
    EXPECT_TRUE(NSEqualRects([window frame], boundary_frame));

    [window _setFrameAfterMove:stale_appkit_frame];
    EXPECT_TRUE(NSEqualRects([window frame], boundary_frame));

    // End the move loop and verify normal frame updates resume.
    bridge->EndMoveLoop();

    // Verify standard window frame updates resume after the move loop ends.
    [window setFrame:stale_appkit_frame display:NO];
    EXPECT_TRUE(NSEqualRects([window frame], stale_appkit_frame));

    // Calling private AppKit frame adjustment methods outside a move loop must
    // execute safely without recursion or crashing. On macOS versions where
    // NSWindow implements _setFrameAfterMove:, it updates the frame; otherwise
    // it safely no-ops.
    [window _setFrameAfterMove:boundary_frame];
    if ([NSWindow instancesRespondToSelector:@selector(_setFrameAfterMove:)]) {
      EXPECT_TRUE(NSEqualRects([window frame], boundary_frame));
    }

    // Verify _setFrame:fromAdjustmentToScreen:anchorIfNeeded:animate: can be
    // invoked safely outside the move loop with a valid or null anchor.
    CGPoint anchor_point = CGPointMake(1600, 200);
    [window _setFrame:boundary_frame
        fromAdjustmentToScreen:main_screen
                anchorIfNeeded:&anchor_point
                       animate:NO];

    EXPECT_EQ(
        [window respondsToSelector:@selector(_setFrame:fromAdjustmentToScreen:
                                             anchorIfNeeded:animate:)],
        [NSWindow
            instancesRespondToSelector:
                @selector(
                    _setFrame:fromAdjustmentToScreen:anchorIfNeeded:animate:)]);
    EXPECT_EQ(
        [window respondsToSelector:@selector(_setFrameAfterMove:)],
        [NSWindow instancesRespondToSelector:@selector(_setFrameAfterMove:)]);

    [window close];
  }
}

// Tests that during an active move loop, the window's top edge is constrained
// to the menu bar (screen visibleFrame top), while horizontal position is not
// clamped.
TEST(NativeWidgetMacNSWindowTest,
     SuppressAppKitFrameAdjustmentsConstrainsTopEdgeToMenuBar) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      remote_cocoa::features::kSuppressAppKitFrameAdjustmentsDuringMoveLoop);

  display::ScopedNativeScreen screen;
  @autoreleasepool {
    NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        5, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);

    bridge->SetWindowMoveLoopForTesting(
        std::make_unique<remote_cocoa::CocoaWindowMoveLoop>(bridge.get(),
                                                            NSZeroPoint));

    NSScreen* main_screen = [NSScreen mainScreen];
    CGFloat visible_top = NSMaxY(main_screen.visibleFrame);

    // Frame positioned so its top is 100 points above the menu bar / visible
    // top.
    NSRect above_menu_bar_frame =
        NSMakeRect(100, visible_top - 300 + 100, 500, 300);
    EXPECT_GT(NSMaxY(above_menu_bar_frame), visible_top);

    NSRect constrained = [window constrainFrameRect:above_menu_bar_frame
                                           toScreen:main_screen];

    // Verify the top edge is constrained to visible_top and X is preserved.
    EXPECT_EQ(NSMaxY(constrained), visible_top);
    EXPECT_EQ(constrained.origin.y, visible_top - 300);
    EXPECT_EQ(constrained.origin.x, 100);
    EXPECT_EQ(constrained.size.width, 500);
    EXPECT_EQ(constrained.size.height, 300);

    bridge->EndMoveLoop();
    [window close];
  }
}

// Tests that internal AppKit screen layout adjustments and _setFrameAfterMove:
// do not cause infinite recursion or stack overflow when delegated to super.
TEST(NativeWidgetMacNSWindowTest, AppKitScreenAdjustmentReentrancyAndSafety) {
  display::ScopedNativeScreen screen;
  @autoreleasepool {
    NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        4, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);

    NSScreen* main_screen = [NSScreen mainScreen];
    NSRect test_frame = NSMakeRect(100, 100, 500, 400);

    // 1. Calling _setFrame:fromAdjustmentToScreen:anchorIfNeeded:animate: with
    // a valid anchor pointer outside of a move loop must not crash or recurse.
    CGPoint anchor = CGPointMake(100, 100);
    [window _setFrame:test_frame
        fromAdjustmentToScreen:main_screen
                anchorIfNeeded:&anchor
                       animate:NO];

    // 2. Calling _setFrame:fromAdjustmentToScreen:anchorIfNeeded:animate: with
    // a null anchor pointer must not crash or recurse.
    [window _setFrame:test_frame
        fromAdjustmentToScreen:main_screen
                anchorIfNeeded:nullptr
                       animate:NO];

    // 3. Calling _setFrameAfterMove: (which AppKit's implementation routes to
    // _setFrame:fromAdjustmentToScreen:anchor:animate: ->
    // _setFrame:fromAdjustmentToScreen:anchorIfNeeded:animate:) must complete
    // cleanly without infinite recursion.
    [window _setFrameAfterMove:test_frame];

    [window close];
  }
}

// Regression test for crbug.com/565371514: verifies that AppKit's
// _setFrameAfterMove: can delegate to
// _setFrame:fromAdjustmentToScreen:anchorIfNeeded:animate: without being
// suppressed by a shared reentrancy guard, while direct and mutual recursion
// remain bounded.
TEST(NativeWidgetMacNSWindowTest,
     AppKitAfterMoveAllowsAdjustmentWithoutReentrancy) {
  SEL after_move = @selector(_setFrameAfterMove:);
  SEL adjustment =
      @selector(_setFrame:fromAdjustmentToScreen:anchorIfNeeded:animate:);
  // Production only delegates when NSWindow implements these private selectors.
  if (![NSWindow instancesRespondToSelector:after_move] ||
      ![NSWindow instancesRespondToSelector:adjustment]) {
    GTEST_SKIP() << "AppKit frame adjustment selectors are unavailable";
  }

  display::ScopedNativeScreen screen;
  @autoreleasepool {
    NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskResizable
                    backing:NSBackingStoreBuffered
                      defer:NO];
    [window setFrame:NSMakeRect(100, 100, 500, 400) display:NO];
    NSRect smaller_frame = window.frame;
    smaller_frame.size.width -= 100;

    {
      base::apple::ScopedObjCClassSwizzler after_move_swizzler(
          [NSWindow class], [FrameAdjustmentTestWindow class], after_move);
      base::apple::ScopedObjCClassSwizzler adjustment_swizzler(
          [NSWindow class], [FrameAdjustmentTestWindow class], adjustment);

      [window _setFrameAfterMove:smaller_frame];

      EXPECT_TRUE(NSEqualRects(window.frame, smaller_frame));
      EXPECT_EQ(
          [objc_getAssociatedObject(window, &kAfterMoveCallsKey) intValue], 1);
      EXPECT_EQ(
          [objc_getAssociatedObject(window, &kAdjustmentCallsKey) intValue], 1);
    }
    [window close];
  }
}

// Regression test for crbug.com/578189406: verifies that SetBounds() preserves
// the requested unclamped origin in the move loop's base frame when the window
// is clamped below the menu bar during a drag.
TEST(NativeWidgetMacNSWindowTest,
     SetBoundsPreservesUnclampedMoveLoopBaseFrame) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      remote_cocoa::features::kSuppressAppKitFrameAdjustmentsDuringMoveLoop);

  display::ScopedNativeScreen screen;
  @autoreleasepool {
    TestConstrainingNSWindow* window = [[TestConstrainingNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskResizable
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        6, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);

    bridge->SetWindowMoveLoopForTesting(
        std::make_unique<remote_cocoa::CocoaWindowMoveLoop>(
            bridge.get(), NSMakePoint(100, 100)));

    NSScreen* main_screen = [NSScreen mainScreen];
    CGFloat visible_top = NSMaxY(main_screen.visibleFrame);
    NSRect above_menu_bar_ns_frame =
        NSMakeRect(100, visible_top - 300 + 100, 500, 300);
    gfx::Rect above_menu_bar_bounds =
        gfx::ScreenRectFromNSRect(above_menu_bar_ns_frame);
    NSRect expected_base_frame = gfx::ScreenRectToNSRect(above_menu_bar_bounds);
    ASSERT_GT(NSMaxY(expected_base_frame), visible_top);

    bridge->SetBounds(above_menu_bar_bounds.origin(),
                      above_menu_bar_bounds.size(), gfx::Size(100, 100),
                      std::nullopt);

    EXPECT_LE(NSMaxY([window frame]), visible_top);
    EXPECT_TRUE(
        NSEqualRects(bridge->window_move_loop()->base_frame_for_testing(),
                     expected_base_frame));

    bridge->EndMoveLoop();
    [window close];
  }
}

// Tests that constrainFrameRectForMoveLoop: only skips menu-bar clamping when
// another display is directly adjacent above the target screen, not when a
// non-adjacent display sits higher up in a multi-display layout.
TEST(NativeWidgetMacNSWindowTest,
     ConstrainFrameRectForMoveLoopIgnoresNonAdjacentScreenAbove) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      remote_cocoa::features::kSuppressAppKitFrameAdjustmentsDuringMoveLoop);

  display::ScopedNativeScreen screen;
  @autoreleasepool {
    NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        7, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);
    bridge->SetWindowMoveLoopForTesting(
        std::make_unique<remote_cocoa::CocoaWindowMoveLoop>(bridge.get(),
                                                            NSZeroPoint));

    NSScreen* main_screen = [NSScreen mainScreen];

    FakeMoveLoopScreen* bottom_screen = [[FakeMoveLoopScreen alloc] init];
    bottom_screen.frame = NSMakeRect(0, 0, 1440, 600);
    bottom_screen.visibleFrame = NSMakeRect(0, 0, 1440, 575);

    FakeMoveLoopScreen* non_adjacent_upper = [[FakeMoveLoopScreen alloc] init];
    non_adjacent_upper.frame = NSMakeRect(0, 1200, 1440, 800);
    non_adjacent_upper.visibleFrame = NSMakeRect(0, 1200, 1440, 775);

    FakeMoveLoopScreen* adjacent_upper = [[FakeMoveLoopScreen alloc] init];
    adjacent_upper.frame = NSMakeRect(0, 600, 1440, 800);
    adjacent_upper.visibleFrame = NSMakeRect(0, 600, 1440, 775);

    NSArray* non_adjacent_screens = @[ bottom_screen, non_adjacent_upper ];
    NSArray* adjacent_screens = @[ bottom_screen, adjacent_upper ];
    NSRect above_menu_bar = NSMakeRect(100, 350, 500, 300);

    {
      g_fake_mouse_location = NSMakePoint(500, 300);
      g_fake_screens = non_adjacent_screens;
      base::apple::ScopedObjCClassSwizzler screens_swizzler(
          [NSScreen class], [FakeScreensDonor class], @selector(screens));
      base::apple::ScopedObjCClassSwizzler mouse_swizzler(
          [NSEvent class], [FakeMouseLocationDonor class],
          @selector(mouseLocation));

      NSRect clamped = [window constrainFrameRect:above_menu_bar
                                         toScreen:main_screen];
      EXPECT_EQ(NSMaxY(clamped), 575);
      EXPECT_EQ(clamped.origin.y, 275);
      EXPECT_EQ(clamped.origin.x, 100);

      g_fake_screens = adjacent_screens;
      NSRect unclamped = [window constrainFrameRect:above_menu_bar
                                           toScreen:main_screen];
      EXPECT_TRUE(NSEqualRects(unclamped, above_menu_bar));
    }
    g_fake_screens = nil;
    g_fake_mouse_location = NSZeroPoint;

    bridge->EndMoveLoop();
    [window close];
  }
}

// Tests that NativeWidgetNSWindowBridge::SetBounds() returns safely if the
// bridge is destroyed synchronously during -[NSWindow
// setFrame:display:animate:] while a move loop is active.
TEST(NativeWidgetMacNSWindowTest,
     SetBoundsHandlesBridgeDestroyedDuringSetFrame) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      remote_cocoa::features::kSuppressAppKitFrameAdjustmentsDuringMoveLoop);

  display::ScopedNativeScreen screen;
  @autoreleasepool {
    NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        8, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);
    bridge->SetWindowMoveLoopForTesting(
        std::make_unique<remote_cocoa::CocoaWindowMoveLoop>(
            bridge.get(), NSMakePoint(100, 100)));

    bool closing = false;
    dummy_host.set_on_window_geometry_changed(base::BindLambdaForTesting([&]() {
      if (!closing) {
        closing = true;
        [window close];
      }
    }));
    dummy_host.set_on_window_has_closed(
        base::BindLambdaForTesting([&]() { bridge.reset(); }));

    gfx::Rect new_bounds(200, 200, 500, 400);
    bridge->SetBounds(new_bounds.origin(), new_bounds.size(),
                      gfx::Size(100, 100), std::nullopt);

    EXPECT_EQ(bridge, nullptr);
  }
}

// Tests that setting window bounds programmatically updates the
// CocoaWindowMoveLoop base frame during an active move loop.
TEST(NativeWidgetMacNSWindowTest, SetBoundsUpdatesMoveLoopBaseFrame) {
  display::ScopedNativeScreen screen;
  @autoreleasepool {
    NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        4, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);

    auto move_loop = std::make_unique<remote_cocoa::CocoaWindowMoveLoop>(
        bridge.get(), NSMakePoint(100, 100));
    bridge->SetWindowMoveLoopForTesting(std::move(move_loop));

    gfx::Rect new_bounds(500, 300, 600, 400);
    bridge->SetBounds(new_bounds.origin(), new_bounds.size(),
                      gfx::Size(100, 100), std::nullopt);

    EXPECT_EQ(gfx::ScreenRectFromNSRect([window frame]), new_bounds);
    EXPECT_TRUE(NSEqualRects(
        bridge->window_move_loop()->base_frame_for_testing(), [window frame]));
    EXPECT_TRUE(
        NSEqualRects(bridge->window_move_loop()->last_set_frame_for_testing(),
                     [window frame]));

    bridge->EndMoveLoop();
    [window close];
  }
}

// Tests that, when kAsyncLiveResize is enabled, normal edge resizing rejects
// synchronous resize, updates the host bounds with the opposite edge anchored,
// and accepts normal resize when not in live resize.
TEST(NativeWidgetMacNSWindowTest, AsyncLiveResizeNormalEdge) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kAsyncLiveResize);

  display::ScopedNativeScreen screen;
  @autoreleasepool {
    TestLiveResizeNSWindow* window = [[TestLiveResizeNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        10, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);

    const NSRect initial_frame = NSMakeRect(100, 100, 400, 300);
    [window setFrame:initial_frame display:NO];

    id<NSWindowDelegate> delegate = [window delegate];
    ASSERT_TRUE(delegate);

    // Verify dragging from the bottom-right resizes with the top-left corner as
    // the anchor.
    window.mockInLiveResize = YES;
    window.mockLiveResizeEdges =
        NSWindowLiveResizeEdgesBottom | NSWindowLiveResizeEdgesRight;

    NSSize target_size = NSMakeSize(440, 360);
    NSSize returned_size = [delegate windowWillResize:window
                                               toSize:target_size];

    // Synchronous resize is rejected in live resize mode by returning a size
    // other than target_size.
    EXPECT_TRUE(NSEqualSizes(returned_size, initial_frame.size));

    // Bottom edge moves origin.y down by height_delta (60), origin.x unchanged.
    NSRect expected_bottom_right_frame = NSMakeRect(100, 40, 440, 360);
    EXPECT_TRUE(NSEqualRects(
        gfx::ScreenRectToNSRect(dummy_host.last_window_bounds_in_screen_dips()),
        expected_bottom_right_frame));

    [window close];
  }

  @autoreleasepool {
    TestLiveResizeNSWindow* window = [[TestLiveResizeNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        11, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);

    const NSRect initial_frame = NSMakeRect(100, 100, 400, 300);
    [window setFrame:initial_frame display:NO];

    id<NSWindowDelegate> delegate = [window delegate];
    ASSERT_TRUE(delegate);

    // Verify dragging from the left edge resizes with the right edge anchored
    // (shifting origin.x by full width delta, origin.y unchanged).
    window.mockInLiveResize = YES;
    window.mockLiveResizeEdges = NSWindowLiveResizeEdgesLeft;

    NSSize target_size = NSMakeSize(440, 300);
    NSSize returned_size = [delegate windowWillResize:window
                                               toSize:target_size];

    EXPECT_TRUE(NSEqualSizes(returned_size, initial_frame.size));

    NSRect expected_left_frame = NSMakeRect(60, 100, 440, 300);
    EXPECT_TRUE(NSEqualRects(
        gfx::ScreenRectToNSRect(dummy_host.last_window_bounds_in_screen_dips()),
        expected_left_frame));

    // Verify that when not in live resize, windowWillResize returns target
    // size.
    window.mockInLiveResize = NO;
    returned_size = [delegate windowWillResize:window
                                        toSize:NSMakeSize(500, 420)];
    EXPECT_TRUE(NSEqualSizes(returned_size, NSMakeSize(500, 420)));

    [window close];
  }
}

// Tests that, when kAsyncLiveResize is enabled, resizing the window while
// holding the Option key (dragging a corner or edge) preserves the window's
// center by adjusting the origin by half the size delta along the active axes.
TEST(NativeWidgetMacNSWindowTest, AsyncLiveResizeOptionKeyCenterResize) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kAsyncLiveResize);

  display::ScopedNativeScreen screen;

  auto test_option_resize = [](uint64_t bridge_id,
                               NSWindowLiveResizeEdges edges,
                               NSSize target_size, NSRect expected_frame,
                               float center_tolerance = 0.0f) {
    @autoreleasepool {
      TestLiveResizeNSWindow* window = [[TestLiveResizeNSWindow alloc]
          initWithContentRect:ui::kWindowSizeDeterminedLater
                    styleMask:NSWindowStyleMaskBorderless
                      backing:NSBackingStoreBuffered
                        defer:NO];

      DummyNativeWidgetNSWindowHost dummy_host;
      DummyNativeWidgetNSWindowHostHelper dummy_helper;
      auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
          bridge_id, &dummy_host, &dummy_helper, nullptr);
      bridge->SetWindow(window);

      const NSRect initial_frame = NSMakeRect(100, 100, 400, 300);
      [window setFrame:initial_frame display:NO];

      id<NSWindowDelegate> delegate = [window delegate];
      ASSERT_TRUE(delegate);

      const NSPoint initial_center =
          NSMakePoint(NSMidX(initial_frame), NSMidY(initial_frame));

      window.mockInLiveResize = YES;
      window.mockLiveResizeEdges = edges;
      NSSize returned_size = [delegate windowWillResize:window
                                                 toSize:target_size];

      // Synchronous resize is rejected in live resize mode.
      EXPECT_TRUE(NSEqualSizes(returned_size, initial_frame.size));
      EXPECT_TRUE(
          NSEqualRects(gfx::ScreenRectToNSRect(
                           dummy_host.last_window_bounds_in_screen_dips()),
                       expected_frame));

      NSPoint new_center =
          NSMakePoint(NSMidX(expected_frame), NSMidY(expected_frame));
      EXPECT_NEAR(initial_center.x, new_center.x, center_tolerance);
      EXPECT_NEAR(initial_center.y, new_center.y, center_tolerance);

      [window close];
    }
  };

  // Verify corner expanding with Option key held down (both axes active).
  // Deltas relative to initial_frame: width +80, height +100.
  // Divisors are 2.0. origin.x shifts by -40, origin.y shifts by -50.
  test_option_resize(21, NSWindowLiveResizeEdgesAll, NSMakeSize(480, 400),
                     NSMakeRect(60, 50, 480, 400));

  // Verify corner contracting with Option key held down (both axes active).
  // Deltas relative to initial_frame: width -40, height -40.
  // Divisors are 2.0. origin.x shifts by +20, origin.y shifts by +20.
  test_option_resize(22, NSWindowLiveResizeEdgesAll, NSMakeSize(360, 260),
                     NSMakeRect(120, 120, 360, 260));

  // Verify vertical edge resizing with Option key held down.
  // Height delta (+60) is divided by 2.0, shifting origin.y by -30.
  // Horizontal axis is unchanged.
  test_option_resize(23, NSWindowLiveResizeEdgesVertical, NSMakeSize(400, 360),
                     NSMakeRect(100, 70, 400, 360));

  // Verify horizontal edge resizing with Option key held down.
  // Width delta (+40) is divided by 2.0, shifting origin.x by -20.
  // Vertical axis is unchanged.
  test_option_resize(24, NSWindowLiveResizeEdgesHorizontal,
                     NSMakeSize(440, 300), NSMakeRect(80, 100, 440, 300));

  // Verify odd-pixel delta rounding with Option key held down.
  // Width delta (+41) with divisor 2.0 rounds to 21, shifting origin.x by -21.
  // Height delta (+61) with divisor 2.0 rounds to 31, shifting origin.y by -31.
  test_option_resize(25, NSWindowLiveResizeEdgesAll, NSMakeSize(441, 361),
                     NSMakeRect(79, 69, 441, 361), 0.5f);
}

// Tests that, when kAsyncLiveResize is enabled, a live resize with no
// associated edges (e.g., resizing tiled windows via the native divider handle)
// is accepted synchronously rather than being intercepted for asynchronous live
// resize.
TEST(NativeWidgetMacNSWindowTest, AsyncLiveResizeNoEdges) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kAsyncLiveResize);

  display::ScopedNativeScreen screen;
  @autoreleasepool {
    TestLiveResizeNSWindow* window = [[TestLiveResizeNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        13, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);

    const NSRect initial_frame = NSMakeRect(100, 100, 400, 300);
    [window setFrame:initial_frame display:NO];

    id<NSWindowDelegate> delegate = [window delegate];
    ASSERT_TRUE(delegate);

    window.mockInLiveResize = YES;
    window.mockLiveResizeEdges = NSWindowLiveResizeEdgesNone;

    const NSSize target_size = NSMakeSize(500, 400);
    const NSSize returned_size = [delegate windowWillResize:window
                                                     toSize:target_size];

    // Synchronous resize should be accepted when there are no live resize
    // edges.
    EXPECT_TRUE(NSEqualSizes(returned_size, target_size));

    // No asynchronous live resize frame change should be dispatched to the
    // host.
    EXPECT_EQ(dummy_host.last_window_bounds_in_screen_dips(),
              gfx::ScreenRectFromNSRect(initial_frame));

    [window close];
  }
}

// Tests that, when kAsyncLiveResize is disabled, windowWillResize does not
// intercept the resize even during live resize.
TEST(NativeWidgetMacNSWindowTest, AsyncLiveResizeDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAsyncLiveResize);

  display::ScopedNativeScreen screen;
  @autoreleasepool {
    TestLiveResizeNSWindow* window = [[TestLiveResizeNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskBorderless
                    backing:NSBackingStoreBuffered
                      defer:NO];

    DummyNativeWidgetNSWindowHost dummy_host;
    DummyNativeWidgetNSWindowHostHelper dummy_helper;
    auto bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        12, &dummy_host, &dummy_helper, nullptr);
    bridge->SetWindow(window);

    id<NSWindowDelegate> delegate = [window delegate];
    ASSERT_TRUE(delegate);

    window.mockInLiveResize = YES;
    window.mockLiveResizeEdges = NSWindowLiveResizeEdgesAll;

    NSSize target_size = NSMakeSize(500, 400);
    NSSize returned_size = [delegate windowWillResize:window
                                               toSize:target_size];

    // When the feature is disabled, the target size is used.
    EXPECT_TRUE(NSEqualSizes(returned_size, target_size));

    [window close];
  }
}
