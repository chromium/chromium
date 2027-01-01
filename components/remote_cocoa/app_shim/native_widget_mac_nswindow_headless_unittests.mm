// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/remote_cocoa/app_shim/native_widget_mac_nswindow_headless.h"

#include <AppKit/AppKit.h>
#import <objc/runtime.h>

#include <array>
#include <memory>
#include <tuple>
#include <vector>

#import "base/apple/foundation_util.h"
#import "base/apple/scoped_objc_class_swizzler.h"
#include "base/test/mock_chrome_application_mac.h"
#include "base/test/task_environment.h"
#import "components/remote_cocoa/app_shim/native_widget_mac_nswindow.h"
#import "components/remote_cocoa/app_shim/native_widget_mac_overlay_nswindow.h"
#import "components/remote_cocoa/app_shim/native_widget_ns_window_bridge.h"
#import "components/remote_cocoa/app_shim/views_nswindow_delegate.h"
#include "components/remote_cocoa/common/native_widget_ns_window_host.mojom-test-utils.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#include "ui/base/cocoa/window_size_constants.h"
#include "ui/display/display.h"
#import "ui/display/mac/test/test_screen_mac.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/mac/coordinate_conversion.h"

namespace {

struct CallbackRecord {
  SEL selector = nullptr;
  NSNotification* __strong notification;
};

struct ExpectedCallback {
  SEL selector = nullptr;
  NSNotificationName name = nil;
};

class RecordingNativeWidgetNSWindowHost
    : public remote_cocoa::mojom::
          NativeWidgetNSWindowHostInterceptorForTesting {
 public:
  RecordingNativeWidgetNSWindowHost() {
    // Drop the receiver so forwarded one-way calls are discarded instead of
    // buffering on an unread pipe.
    std::ignore = remote_.BindNewPipeAndPassReceiver();
  }

  const std::vector<bool>& key_status_changes() const {
    return key_status_changes_;
  }

 private:
  NativeWidgetNSWindowHost* GetForwardingInterface() override {
    return remote_.get();
  }
  void OnWindowKeyStatusChanged(bool is_key,
                                bool is_content_first_responder,
                                bool full_keyboard_access_enabled) override {
    key_status_changes_.push_back(is_key);
  }
  // Sync overloads hit NOTREACHED() on the base class unless overridden.
  using NativeWidgetNSWindowHost::GetAlwaysRenderWindowAsKey;
  using NativeWidgetNSWindowHost::GetCanWindowBecomeKey;
  using NativeWidgetNSWindowHost::GetShouldShowWindowTitle;
  bool GetShouldShowWindowTitle(bool* show_title) override {
    *show_title = false;
    return true;
  }
  bool GetCanWindowBecomeKey(bool* can_become_key) override {
    *can_become_key = false;
    return true;
  }
  bool GetAlwaysRenderWindowAsKey(bool* always_render_as_key) override {
    *always_render_as_key = false;
    return true;
  }

  mojo::Remote<NativeWidgetNSWindowHost> remote_;
  std::vector<bool> key_status_changes_;
};

}  // namespace

@interface RecordingViewsNSWindowDelegate : ViewsNSWindowDelegate
- (const std::vector<CallbackRecord>&)callbacks;
@end

@implementation RecordingViewsNSWindowDelegate {
  std::vector<CallbackRecord> _callbacks;
}
- (const std::vector<CallbackRecord>&)callbacks {
  return _callbacks;
}
- (void)windowDidBecomeKey:(NSNotification*)n {
  _callbacks.push_back({_cmd, n});
}
- (void)windowDidResignKey:(NSNotification*)n {
  _callbacks.push_back({_cmd, n});
}
- (void)windowWillEnterFullScreen:(NSNotification*)n {
  _callbacks.push_back({_cmd, n});
}
- (void)windowDidEnterFullScreen:(NSNotification*)n {
  _callbacks.push_back({_cmd, n});
}
- (void)windowWillExitFullScreen:(NSNotification*)n {
  _callbacks.push_back({_cmd, n});
}
- (void)windowDidExitFullScreen:(NSNotification*)n {
  _callbacks.push_back({_cmd, n});
}
- (void)windowDidMiniaturize:(NSNotification*)n {
  _callbacks.push_back({_cmd, n});
}
- (void)windowDidDeminiaturize:(NSNotification*)n {
  _callbacks.push_back({_cmd, n});
}
- (void)onWindowOrderChanged:(NSNotification*)n {
}
- (void)windowDidChangeOcclusionState:(NSNotification*)n {
}
- (void)windowDidMove:(NSNotification*)n {
}
- (void)windowDidResize:(NSNotification*)n {
}
@end

// Simulates an active NSApplication whose real keyWindow is nil (the headless
// state when makeKeyAndOrderFront: is swizzled).
@interface FakeActiveNilKeyNSAppDonor : NSObject
@end

@implementation FakeActiveNilKeyNSAppDonor
- (BOOL)isActive {
  return YES;
}
- (NSWindow*)keyWindow {
  return nil;
}
@end

namespace {

// Owns a headless NativeWidgetMacNSWindow + bridge and restores any swapped
// delegate before closing so NativeWidgetNSWindowBridge cleans up cleanly.
struct ScopedHeadlessBridgeWindow {
  explicit ScopedHeadlessBridgeWindow(bool record_callbacks) {
    if (!NSApp) {
      mock_cr_app::RegisterMockCrApp();
    }
    window = [[NativeWidgetMacNSWindow alloc]
        initWithContentRect:ui::kWindowSizeDeterminedLater
                  styleMask:NSWindowStyleMaskResizable |
                            NSWindowStyleMaskClosable |
                            NSWindowStyleMaskMiniaturizable
                    backing:NSBackingStoreBuffered
                      defer:NO];
    bridge = std::make_unique<remote_cocoa::NativeWidgetNSWindowBridge>(
        1, &host, /*host_helper=*/nullptr, /*text_input_host=*/nullptr);
    bridge->SetWindow(window);
    if (record_callbacks) {
      original_delegate =
          base::apple::ObjCCastStrict<ViewsNSWindowDelegate>(window.delegate);
      recording_delegate = [[RecordingViewsNSWindowDelegate alloc]
          initWithBridgedNativeWidget:bridge.get()];
      window.delegate = recording_delegate;
    }
    [window setIsHeadless:YES];
  }

  ~ScopedHeadlessBridgeWindow() {
    if (original_delegate) {
      window.delegate = original_delegate;
    }
    [window close];
  }

  // Declared in reverse teardown order: `bridge` before `host` before
  // `task_environment`.
  base::test::SingleThreadTaskEnvironment task_environment;
  RecordingNativeWidgetNSWindowHost host;
  std::unique_ptr<remote_cocoa::NativeWidgetNSWindowBridge> bridge;
  ViewsNSWindowDelegate* __strong original_delegate;
  RecordingViewsNSWindowDelegate* __strong recording_delegate;
  NativeWidgetMacNSWindow* __strong window;
};

class NativeWidgetMacNSWindowHeadlessTest : public ::testing::Test {
 public:
  NativeWidgetMacNSWindowHeadlessTest() = default;
  ~NativeWidgetMacNSWindowHeadlessTest() override = default;

  NativeWidgetMacNSWindowHeadlessTest(
      const NativeWidgetMacNSWindowHeadlessTest&) = delete;
  NativeWidgetMacNSWindowHeadlessTest& operator=(
      const NativeWidgetMacNSWindowHeadlessTest&) = delete;

  void TearDown() override {
    if (display::Screen::Get() == test_screen_.get()) {
      display::Screen::SetScreenInstance(nullptr);
    }
  }

 protected:
  void CreateTestScreen(const gfx::Size& size) {
    test_screen_ = std::make_unique<display::test::TestScreenMac>(size);
    display::Screen::SetScreenInstance(test_screen_.get());
  }

  std::unique_ptr<display::test::TestScreenMac> test_screen_;
};

TEST_F(NativeWidgetMacNSWindowHeadlessTest, HeadlessInfoCreated) {
  NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskBorderless
                  backing:NSBackingStoreBuffered
                    defer:NO];

  // In headless mode the NativeWidgetMacNSWindow wrapper visibility follows the
  // expectations, however, the underlying platform NSWindow is always hidden.
  [window setIsHeadless:YES];
  EXPECT_TRUE([window isHeadless]);
  EXPECT_FALSE([window isVisible]);
  EXPECT_FALSE([window invokeOriginalIsVisibleForTesting]);

  EXPECT_NE([window headlessInfo], nullptr);
}

TEST_F(NativeWidgetMacNSWindowHeadlessTest, SubclassIsAlsoSwizzled) {
  NativeWidgetMacOverlayNSWindow* window =
      [[NativeWidgetMacOverlayNSWindow alloc]
          initWithContentRect:ui::kWindowSizeDeterminedLater
                    styleMask:NSWindowStyleMaskBorderless
                      backing:NSBackingStoreBuffered
                        defer:NO];

  [window setIsHeadless:YES];
  EXPECT_TRUE([window isHeadless]);
  EXPECT_FALSE([window isVisible]);
  EXPECT_FALSE([window invokeOriginalIsVisibleForTesting]);

  EXPECT_NE([window headlessInfo], nullptr);

  [window orderFront:nil];
  EXPECT_TRUE([window isVisible]);
  EXPECT_FALSE([window invokeOriginalIsVisibleForTesting]);
}

TEST_F(NativeWidgetMacNSWindowHeadlessTest, UnrelatedNSWindowIsNotAffected) {
  NativeWidgetMacOverlayNSWindow* window =
      [[NativeWidgetMacOverlayNSWindow alloc]
          initWithContentRect:ui::kWindowSizeDeterminedLater
                    styleMask:NSWindowStyleMaskBorderless
                      backing:NSBackingStoreBuffered
                        defer:NO];

  [window setIsHeadless:YES];
  EXPECT_TRUE([window isHeadless]);
  EXPECT_FALSE([window isVisible]);
  EXPECT_FALSE([window invokeOriginalIsVisibleForTesting]);

  [window orderFront:nil];
  EXPECT_TRUE([window isVisible]);
  EXPECT_FALSE([window invokeOriginalIsVisibleForTesting]);

  NSWindow* other_window =
      [[NSWindow alloc] initWithContentRect:ui::kWindowSizeDeterminedLater
                                  styleMask:NSWindowStyleMaskBorderless
                                    backing:NSBackingStoreBuffered
                                      defer:NO];
  EXPECT_FALSE([other_window isVisible]);
  [other_window orderFront:nil];
  EXPECT_TRUE([other_window isVisible]);
}

TEST_F(NativeWidgetMacNSWindowHeadlessTest, HeadlessWindowCanBeOrdered) {
  NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskBorderless
                  backing:NSBackingStoreBuffered
                    defer:NO];

  [window setIsHeadless:YES];
  ASSERT_TRUE([window isHeadless]);
  ASSERT_FALSE([window isVisible]);
  ASSERT_FALSE([window invokeOriginalIsVisibleForTesting]);

  [window orderFront:nil];
  EXPECT_TRUE([window isVisible]);
  EXPECT_FALSE([window invokeOriginalIsVisibleForTesting]);

  [window orderOut:nil];
  EXPECT_FALSE([window isVisible]);
  EXPECT_FALSE([window invokeOriginalIsVisibleForTesting]);

  [window orderBack:nil];
  EXPECT_TRUE([window isVisible]);
  EXPECT_FALSE([window invokeOriginalIsVisibleForTesting]);

  [window orderOut:nil];
  EXPECT_FALSE([window isVisible]);
  EXPECT_FALSE([window invokeOriginalIsVisibleForTesting]);

  [window orderWindow:NSWindowAbove relativeTo:0];
  EXPECT_TRUE([window isVisible]);
  EXPECT_FALSE([window invokeOriginalIsVisibleForTesting]);

  [window orderWindow:NSWindowOut relativeTo:0];
  EXPECT_FALSE([window isVisible]);
  EXPECT_FALSE([window invokeOriginalIsVisibleForTesting]);

  [window orderWindow:NSWindowBelow relativeTo:0];
  EXPECT_TRUE([window isVisible]);
  EXPECT_FALSE([window invokeOriginalIsVisibleForTesting]);

  [window orderOut:nil];
  EXPECT_FALSE([window isVisible]);
  EXPECT_FALSE([window invokeOriginalIsVisibleForTesting]);

  [window orderFrontRegardless];
  EXPECT_TRUE([window isVisible]);
  EXPECT_FALSE([window invokeOriginalIsVisibleForTesting]);
}

TEST_F(NativeWidgetMacNSWindowHeadlessTest,
       HeadlessWindowMakeKeyAndOrderFront) {
  NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskBorderless
                  backing:NSBackingStoreBuffered
                    defer:NO];

  [window setIsHeadless:YES];
  ASSERT_TRUE([window isHeadless]);
  ASSERT_FALSE([window isVisible]);
  ASSERT_FALSE([window isKeyWindow]);

  [window makeKeyAndOrderFront:nil];
  EXPECT_TRUE([window isVisible]);
  EXPECT_TRUE([window isKeyWindow]);

  [window orderOut:nil];
  EXPECT_FALSE([window isVisible]);
  EXPECT_FALSE([window isKeyWindow]);
}

TEST_F(NativeWidgetMacNSWindowHeadlessTest, HeadlessWindowCanToggleFullScreen) {
  CreateTestScreen(gfx::Size(1600, 1200));

  NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskResizable |
                          NSWindowStyleMaskClosable |
                          NSWindowStyleMaskMiniaturizable
                  backing:NSBackingStoreBuffered
                    defer:NO];

  [window setIsHeadless:YES];
  ASSERT_TRUE([window isHeadless]);
  ASSERT_NE([window styleMask] & NSWindowStyleMaskFullScreen,
            NSWindowStyleMaskFullScreen);

  [window toggleFullScreen:nil];
  EXPECT_EQ([window styleMask] & NSWindowStyleMaskFullScreen,
            NSWindowStyleMaskFullScreen);

  [window toggleFullScreen:nil];
  EXPECT_NE([window styleMask] & NSWindowStyleMaskFullScreen,
            NSWindowStyleMaskFullScreen);
}

TEST_F(NativeWidgetMacNSWindowHeadlessTest, HeadlessWindowCanBeZoomedUnzoomed) {
  CreateTestScreen(gfx::Size(1600, 1200));

  NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskBorderless
                  backing:NSBackingStoreBuffered
                    defer:NO];

  [window setIsHeadless:YES];
  ASSERT_TRUE([window isHeadless]);
  ASSERT_FALSE([window isZoomed]);

  [window setIsZoomed:YES];
  EXPECT_TRUE([window isZoomed]);

  [window setIsZoomed:NO];
  EXPECT_FALSE([window isZoomed]);
}

TEST_F(NativeWidgetMacNSWindowHeadlessTest, HeadlessWindowCanPerformZoom) {
  CreateTestScreen(gfx::Size(1600, 1200));

  NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskResizable |
                          NSWindowStyleMaskClosable |
                          NSWindowStyleMaskMiniaturizable
                  backing:NSBackingStoreBuffered
                    defer:NO];

  [window setIsHeadless:YES];
  ASSERT_TRUE([window isHeadless]);
  ASSERT_FALSE([window isZoomed]);

  [window performZoom:nil];
  EXPECT_TRUE([window isZoomed]);

  [window performZoom:nil];
  EXPECT_FALSE([window isZoomed]);
}

TEST_F(NativeWidgetMacNSWindowHeadlessTest, SwizzledWindowIsZoomable) {
  CreateTestScreen(gfx::Size(1600, 1200));

  NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskResizable |
                          NSWindowStyleMaskClosable |
                          NSWindowStyleMaskMiniaturizable
                  backing:NSBackingStoreBuffered
                    defer:NO];

  // Make window headless to insall swizzlers.
  [window setIsHeadless:YES];
  ASSERT_TRUE([window isHeadless]);

  // Make window normal to enable fallback behavior in swizzlers.
  [window setIsHeadless:NO];
  ASSERT_FALSE([window isHeadless]);

  ASSERT_FALSE([window isZoomed]);

  [window setIsZoomed:YES];
  EXPECT_TRUE([window isZoomed]);
  [window setIsZoomed:NO];
  EXPECT_FALSE([window isZoomed]);
}

TEST_F(NativeWidgetMacNSWindowHeadlessTest, HeadlessWindowCanBeMiniaturized) {
  NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskResizable |
                          NSWindowStyleMaskClosable |
                          NSWindowStyleMaskMiniaturizable
                  backing:NSBackingStoreBuffered
                    defer:NO];

  [window setIsHeadless:YES];
  ASSERT_TRUE([window isHeadless]);
  ASSERT_FALSE([window isMiniaturized]);

  [window miniaturize:nil];
  EXPECT_TRUE([window isMiniaturized]);

  [window deminiaturize:nil];
  EXPECT_FALSE([window isMiniaturized]);
}

TEST_F(NativeWidgetMacNSWindowHeadlessTest,
       HeadlessWindowCanPerformMiniaturize) {
  NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskResizable |
                          NSWindowStyleMaskClosable |
                          NSWindowStyleMaskMiniaturizable
                  backing:NSBackingStoreBuffered
                    defer:NO];

  [window setIsHeadless:YES];
  ASSERT_TRUE([window isHeadless]);
  ASSERT_FALSE([window isMiniaturized]);

  [window performMiniaturize:nil];
  EXPECT_TRUE([window isMiniaturized]);

  [window performMiniaturize:nil];
  EXPECT_FALSE([window isMiniaturized]);
}

TEST_F(NativeWidgetMacNSWindowHeadlessTest,
       HeadlessWindowLargeScreenFullscreenRestoreResize) {
  CreateTestScreen(gfx::Size(3840, 2160));

  NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskResizable |
                          NSWindowStyleMaskClosable |
                          NSWindowStyleMaskMiniaturizable
                  backing:NSBackingStoreBuffered
                    defer:NO];

  [window setIsHeadless:YES];
  ASSERT_TRUE([window isHeadless]);

  // Set initial normal frame.
  const gfx::Rect initial_bounds(22, 22, 1200, 2116);
  const NSRect initial_frame = gfx::ScreenRectToNSRect(initial_bounds);
  [window setFrame:initial_frame display:NO animate:NO];
  EXPECT_TRUE(NSEqualRects([window frame], initial_frame));
  EXPECT_EQ(gfx::ScreenRectFromNSRect([window frame]), initial_bounds);

  // Toggle fullscreen.
  [window toggleFullScreen:nil];
  EXPECT_EQ([window styleMask] & NSWindowStyleMaskFullScreen,
            NSWindowStyleMaskFullScreen);
  const gfx::Rect fullscreen_bounds(0, 0, 3840, 2160);
  const NSRect fullscreen_frame = gfx::ScreenRectToNSRect(fullscreen_bounds);
  EXPECT_TRUE(NSEqualRects([window frame], fullscreen_frame));
  EXPECT_EQ(gfx::ScreenRectFromNSRect([window frame]), fullscreen_bounds);

  // Exit fullscreen.
  [window toggleFullScreen:nil];
  EXPECT_NE([window styleMask] & NSWindowStyleMaskFullScreen,
            NSWindowStyleMaskFullScreen);
  EXPECT_TRUE(NSEqualRects([window frame], initial_frame));
  EXPECT_EQ(gfx::ScreenRectFromNSRect([window frame]), initial_bounds);

  // Resize window in normal mode.
  const gfx::Rect new_bounds(22, 22, 850, 650);
  const NSRect new_frame = gfx::ScreenRectToNSRect(new_bounds);
  [window setFrame:new_frame display:NO animate:NO];
  EXPECT_TRUE(NSEqualRects([window frame], new_frame));
  EXPECT_EQ(gfx::ScreenRectFromNSRect([window frame]), new_bounds);
}

TEST_F(NativeWidgetMacNSWindowHeadlessTest,
       HeadlessWindowLargeScreenZoomRestoreResize) {
  CreateTestScreen(gfx::Size(3840, 2160));

  NativeWidgetMacNSWindow* window = [[NativeWidgetMacNSWindow alloc]
      initWithContentRect:ui::kWindowSizeDeterminedLater
                styleMask:NSWindowStyleMaskResizable |
                          NSWindowStyleMaskClosable |
                          NSWindowStyleMaskMiniaturizable
                  backing:NSBackingStoreBuffered
                    defer:NO];

  [window setIsHeadless:YES];
  ASSERT_TRUE([window isHeadless]);

  // Set initial normal frame.
  const gfx::Rect initial_bounds(22, 22, 1200, 2116);
  const NSRect initial_frame = gfx::ScreenRectToNSRect(initial_bounds);
  [window setFrame:initial_frame display:NO animate:NO];
  EXPECT_TRUE(NSEqualRects([window frame], initial_frame));
  EXPECT_EQ(gfx::ScreenRectFromNSRect([window frame]), initial_bounds);

  // Zoom window.
  [window setIsZoomed:YES];
  EXPECT_TRUE([window isZoomed]);
  const gfx::Rect zoomed_bounds(0, 0, 3840, 2160);
  const NSRect zoomed_frame = gfx::ScreenRectToNSRect(zoomed_bounds);
  EXPECT_TRUE(NSEqualRects([window frame], zoomed_frame));
  EXPECT_EQ(gfx::ScreenRectFromNSRect([window frame]), zoomed_bounds);

  // Unzoom window.
  [window setIsZoomed:NO];
  EXPECT_FALSE([window isZoomed]);
  EXPECT_TRUE(NSEqualRects([window frame], initial_frame));
  EXPECT_EQ(gfx::ScreenRectFromNSRect([window frame]), initial_bounds);

  // Resize window in normal mode.
  const gfx::Rect new_bounds(22, 22, 850, 650);
  const NSRect new_frame = gfx::ScreenRectToNSRect(new_bounds);
  [window setFrame:new_frame display:NO animate:NO];
  EXPECT_TRUE(NSEqualRects([window frame], new_frame));
  EXPECT_EQ(gfx::ScreenRectFromNSRect([window frame]), new_bounds);
}

TEST_F(NativeWidgetMacNSWindowHeadlessTest,
       DelegateCallbacksPassNonNilNotifications) {
  CreateTestScreen(gfx::Size(1600, 1200));
  @autoreleasepool {
    ScopedHeadlessBridgeWindow test_window(/*record_callbacks=*/true);
    NativeWidgetMacNSWindow* window = test_window.window;
    ASSERT_TRUE([window isHeadless]);

    [window makeKeyAndOrderFront:nil];
    [window orderOut:nil];
    [window toggleFullScreen:nil];
    [window toggleFullScreen:nil];
    [window makeKeyAndOrderFront:nil];
    [window miniaturize:nil];
    [window deminiaturize:nil];

    const auto expected = std::to_array<ExpectedCallback>({
        {@selector(windowDidBecomeKey:), NSWindowDidBecomeKeyNotification},
        {@selector(windowDidResignKey:), NSWindowDidResignKeyNotification},
        {@selector(windowWillEnterFullScreen:),
         NSWindowWillEnterFullScreenNotification},
        {@selector(windowDidEnterFullScreen:),
         NSWindowDidEnterFullScreenNotification},
        {@selector(windowWillExitFullScreen:),
         NSWindowWillExitFullScreenNotification},
        {@selector(windowDidExitFullScreen:),
         NSWindowDidExitFullScreenNotification},
        {@selector(windowDidBecomeKey:), NSWindowDidBecomeKeyNotification},
        {@selector(windowDidResignKey:), NSWindowDidResignKeyNotification},
        {@selector(windowDidMiniaturize:), NSWindowDidMiniaturizeNotification},
        {@selector(windowDidDeminiaturize:),
         NSWindowDidDeminiaturizeNotification},
        {@selector(windowDidBecomeKey:), NSWindowDidBecomeKeyNotification},
    });
    const auto& actual = [test_window.recording_delegate callbacks];
    ASSERT_EQ(actual.size(), expected.size());
    for (size_t i = 0; i < actual.size(); ++i) {
      SCOPED_TRACE(i);
      EXPECT_STREQ(sel_getName(actual[i].selector),
                   sel_getName(expected[i].selector));
      ASSERT_NE(actual[i].notification, nil);
      EXPECT_NSEQ(actual[i].notification.name, expected[i].name);
      EXPECT_EQ(actual[i].notification.object, window);
    }
  }
}

TEST_F(NativeWidgetMacNSWindowHeadlessTest,
       WindowDidResignKeyNotifiesHostWhenAppActiveAndKeyWindowNil) {
  CreateTestScreen(gfx::Size(1600, 1200));
  @autoreleasepool {
    ScopedHeadlessBridgeWindow test_window(/*record_callbacks=*/false);
    ASSERT_TRUE(NSApp);
    NativeWidgetMacNSWindow* window = test_window.window;
    ASSERT_TRUE([window isHeadless]);

    base::apple::ScopedObjCClassSwizzler active_swizzler(
        [NSApplication class], [FakeActiveNilKeyNSAppDonor class],
        @selector(isActive));
    base::apple::ScopedObjCClassSwizzler key_swizzler(
        [NSApplication class], [FakeActiveNilKeyNSAppDonor class],
        @selector(keyWindow));
    ASSERT_TRUE([NSApp isActive]);
    ASSERT_EQ([NSApp keyWindow], nil);

    [window makeKeyAndOrderFront:nil];
    [window orderOut:nil];
    [window makeKeyAndOrderFront:nil];
    [window miniaturize:nil];
    EXPECT_EQ(test_window.host.key_status_changes(),
              (std::vector<bool>{true, false, true, false}));
  }
}

}  // namespace
