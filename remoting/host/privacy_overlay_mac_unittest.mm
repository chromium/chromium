// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "remoting/host/privacy_overlay_mac.h"

#import <Cocoa/Cocoa.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <dispatch/dispatch.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/rtl.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/sys_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/icu_test_util.h"
#include "base/test/mock_chrome_application_mac.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "remoting/base/string_resources.h"
#include "remoting/host/host_mock_objects.h"
#include "remoting/host/input_monitor/local_input_monitor.h"
#include "remoting/host/resources.h"
#include "remoting/protocol/errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/gtest_mac.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/events/types/event_type.h"

@interface TestPrivacyOverlayBackdropView : PrivacyOverlayBackdropView
@property(nonatomic, readonly) NSUInteger displayInvalidationCount;
@end

@implementation TestPrivacyOverlayBackdropView {
  NSUInteger _displayInvalidationCount;
}

- (NSUInteger)displayInvalidationCount {
  return _displayInvalidationCount;
}

- (void)setNeedsDisplay:(BOOL)needsDisplay {
  if (needsDisplay) {
    ++_displayInvalidationCount;
  }
  [super setNeedsDisplay:needsDisplay];
}

@end

@interface TestPrivacyOverlayButtonView : PrivacyOverlayButtonView
@property(nonatomic, readonly) NSUInteger displayInvalidationCount;
@end

@implementation TestPrivacyOverlayButtonView {
  NSUInteger _displayInvalidationCount;
}

- (NSUInteger)displayInvalidationCount {
  return _displayInvalidationCount;
}

- (void)setNeedsDisplay:(BOOL)needsDisplay {
  if (needsDisplay) {
    ++_displayInvalidationCount;
  }
  [super setNeedsDisplay:needsDisplay];
}

@end

@interface FakeVoiceOverKvoTarget : NSObject
@property(nonatomic, assign) BOOL voiceOverEnabled;
@end

@implementation FakeVoiceOverKvoTarget
@synthesize voiceOverEnabled = _voiceOverEnabled;
@end

namespace remoting {

namespace {

using ::testing::_;
using ::testing::NiceMock;
using ::testing::ReturnRef;

constexpr CGFloat kGoogleBlueRed = 26.0 / 255.0;
constexpr CGFloat kGoogleBlueGreen = 115.0 / 255.0;
constexpr CGFloat kGoogleBlueBlue = 232.0 / 255.0;
constexpr CGFloat kColorComponentTolerance = 0.04;
// Matches `kVerticalSpacing` in `privacy_overlay_mac.mm`.
constexpr CGFloat kVerticalMargin = 16.0;

NSColor* GoogleBlueColor() {
  return [NSColor colorWithSRGBRed:kGoogleBlueRed
                             green:kGoogleBlueGreen
                              blue:kGoogleBlueBlue
                             alpha:1.0];
}

void ExpectBitmapPixelNearColor(NSBitmapImageRep* rep,
                                NSInteger x,
                                NSInteger y,
                                NSColor* expected_color) {
  ASSERT_NE(rep, nil);
  ASSERT_NE(expected_color, nil);
  // `[NSBitmapImageRep colorAtX:y:]` returns the raw pixel components stored in
  // `rep` tagged with `NSCalibratedRGBColorSpace`. Convert `expected_color`
  // into `rep.colorSpace` (the color space used by
  // `cacheDisplayInRect:toBitmapImageRep:`) and compare raw RGB components
  // directly without re-converting `pixel`.
  NSColorSpace* rep_color_space = rep.colorSpace ?: NSColorSpace.sRGBColorSpace;
  NSColor* expected_in_rep =
      [expected_color colorUsingColorSpace:rep_color_space];
  ASSERT_NE(expected_in_rep, nil);
  NSColor* pixel = [rep colorAtX:x y:y];
  ASSERT_NE(pixel, nil);
  EXPECT_NEAR(pixel.redComponent, expected_in_rep.redComponent,
              kColorComponentTolerance);
  EXPECT_NEAR(pixel.greenComponent, expected_in_rep.greenComponent,
              kColorComponentTolerance);
  EXPECT_NEAR(pixel.blueComponent, expected_in_rep.blueComponent,
              kColorComponentTolerance);
}

int CountNonBackgroundCenterPixels(NSBitmapImageRep* rep, NSSize point_size) {
  NSColor* corner_color = [rep colorAtX:10 y:10];
  if (!corner_color || point_size.width <= 0.0 || point_size.height <= 0.0) {
    return 0;
  }
  CGFloat scale_x = static_cast<CGFloat>(rep.pixelsWide) / point_size.width;
  CGFloat scale_y = static_cast<CGFloat>(rep.pixelsHigh) / point_size.height;
  NSInteger center_x = rep.pixelsWide / 2;
  NSInteger center_y = rep.pixelsHigh / 2;
  NSInteger half_box_x =
      std::min<NSInteger>(std::lround(160.0 * scale_x), center_x - 1);
  NSInteger half_box_y =
      std::min<NSInteger>(std::lround(160.0 * scale_y), center_y - 1);
  NSInteger step_x = std::max<NSInteger>(2, std::lround(2.0 * scale_x));
  NSInteger step_y = std::max<NSInteger>(2, std::lround(2.0 * scale_y));
  int non_background_pixels = 0;
  for (NSInteger y = center_y - half_box_y; y < center_y + half_box_y;
       y += step_y) {
    for (NSInteger x = center_x - half_box_x; x < center_x + half_box_x;
         x += step_x) {
      NSColor* pixel = [rep colorAtX:x y:y];
      if (pixel && ![pixel isEqual:corner_color]) {
        ++non_background_pixels;
      }
    }
  }
  return non_background_pixels;
}

class FakeLocalInputMonitor : public LocalInputMonitor {
 public:
  using StartMonitoringCallback = base::OnceCallback<
      void(PointerMoveCallback, KeyPressedCallback, base::RepeatingClosure)>;

  explicit FakeLocalInputMonitor(StartMonitoringCallback callback)
      : callback_(std::move(callback)) {}
  ~FakeLocalInputMonitor() override = default;

  void StartMonitoringForClientSession(
      base::WeakPtr<ClientSessionControl> client_session_control) override {}

  void StartMonitoring(PointerMoveCallback on_pointer_input,
                       KeyPressedCallback on_keyboard_input,
                       base::RepeatingClosure on_error) override {
    std::move(callback_).Run(std::move(on_pointer_input),
                             std::move(on_keyboard_input), std::move(on_error));
  }

 private:
  StartMonitoringCallback callback_;
};

class SynchronousErrorLocalInputMonitor : public LocalInputMonitor {
 public:
  explicit SynchronousErrorLocalInputMonitor(bool* destroyed_flag)
      : destroyed_flag_(destroyed_flag) {}
  ~SynchronousErrorLocalInputMonitor() override {
    if (destroyed_flag_) {
      *destroyed_flag_ = true;
    }
  }

  void StartMonitoringForClientSession(
      base::WeakPtr<ClientSessionControl> client_session_control) override {}

  void StartMonitoring(PointerMoveCallback /*on_pointer_input*/,
                       KeyPressedCallback /*on_keyboard_input*/,
                       base::RepeatingClosure on_error) override {
    // `StopAutoHideBehavior()` defers monitor destruction via `DeleteSoon`;
    // ASan covers the synchronous use-after-free case while the test asserts
    // `*destroyed_flag_` remains false until the task queue runs.
    on_error.Run();
  }

 private:
  raw_ptr<bool> destroyed_flag_;
};

class PrivacyOverlayMacTest : public testing::Test {
 protected:
  void SetUp() override {
    if (!NSApp) {
      mock_cr_app::RegisterMockCrApp();
    }
    ASSERT_TRUE(LoadResources("en-US"));
    ON_CALL(client_session_control_, client_jid())
        .WillByDefault(ReturnRef(client_jid_));
  }

  void TearDown() override { DestroyOverlay(); }

  void StartOverlay() {
    auto monitor = std::make_unique<FakeLocalInputMonitor>(base::BindOnce(
        [](PrivacyOverlayMacTest* test,
           LocalInputMonitor::PointerMoveCallback on_pointer,
           LocalInputMonitor::KeyPressedCallback on_keyboard,
           base::RepeatingClosure on_error) {
          test->pointer_callback_ = std::move(on_pointer);
          test->keyboard_callback_ = std::move(on_keyboard);
          test->error_callback_ = std::move(on_error);
        },
        base::Unretained(this)));
    overlay_ = std::make_unique<PrivacyOverlayMac>(std::move(monitor));
    overlay_->Start(weak_factory_.GetWeakPtr());
    if (overlay_->button_window_for_testing() != nil) {
      ASSERT_TRUE(pointer_callback_);
      ASSERT_TRUE(keyboard_callback_);
      ASSERT_TRUE(error_callback_);
    }
  }

  void DestroyOverlay() {
    pointer_callback_.Reset();
    keyboard_callback_.Reset();
    error_callback_.Reset();
    overlay_.reset();
  }

  void SimulatePointerMove(const webrtc::DesktopVector& pos,
                           ui::EventType type = ui::EventType::kMouseMoved) {
    ASSERT_TRUE(pointer_callback_);
    pointer_callback_.Run(pos, type);
  }

  void SimulateKeyPress(uint32_t usb_keycode) {
    ASSERT_TRUE(keyboard_callback_);
    keyboard_callback_.Run(usb_keycode);
  }

  void SimulateError() {
    ASSERT_TRUE(error_callback_);
    error_callback_.Run();
  }

  void ActivateDisconnectButtonOnPrimaryScreen() {
    NSScreen* primary_screen = NSScreen.screens.firstObject;
    ASSERT_NE(primary_screen, nil);
    overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(
        NSMidX(primary_screen.frame), NSMidY(primary_screen.frame)));
  }

  // Declared before `task_environment_` so it outlives any pending `DeleteSoon`
  // task if an assertion aborts a test before `RunUntilIdle()`.
  bool synchronous_error_monitor_destroyed_ = false;
  // Records remote pointer events re-posted by the Disconnect button window
  // instead of posting them to the test machine's WindowServer.
  std::vector<base::apple::ScopedCFTypeRef<CGEventRef>> reposted_events_;
  base::AutoReset<PrivacyOverlayMac::RemotePointerEventReposter>
      reposter_override_ =
          PrivacyOverlayMac::SetRemotePointerEventReposterForTesting(
              base::BindLambdaForTesting([this](CGEventRef event) {
                reposted_events_.emplace_back(event,
                                              base::scoped_policy::RETAIN);
              }));
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::ScopedClosureRunner universal_access_override_ =
      PrivacyOverlayMac::SetUniversalAccessDefaultsForTesting(nil, nil);
  // Keep tests hermetic when VoiceOver is running on the test machine.
  base::AutoReset<PrivacyOverlayMac::VoiceOverStatusProvider>
      voice_over_override_ =
          PrivacyOverlayMac::SetVoiceOverStatusProviderForTesting(
              base::BindRepeating([]() { return false; }));
  std::string client_jid_ = "user@domain/jid123";
  NiceMock<MockClientSessionControl> client_session_control_;
  LocalInputMonitor::PointerMoveCallback pointer_callback_;
  LocalInputMonitor::KeyPressedCallback keyboard_callback_;
  base::RepeatingClosure error_callback_;
  std::unique_ptr<PrivacyOverlayMac> overlay_;
  base::WeakPtrFactory<ClientSessionControl> weak_factory_{
      &client_session_control_};
};

TEST_F(PrivacyOverlayMacTest,
       CreatesBackdropWindowsWithExpectedStylesAndAttributes) {
  StartOverlay();

  NSArray<NSScreen*>* screens = NSScreen.screens;
  NSArray<PrivacyOverlayBackdropWindow*>* backdrops =
      overlay_->backdrop_windows_for_testing();
  ASSERT_GT(backdrops.count, 0u);
  ASSERT_EQ(backdrops.count, screens.count);

  for (NSUInteger i = 0; i < backdrops.count; ++i) {
    NSScreen* screen = screens[i];
    PrivacyOverlayBackdropWindow* window = backdrops[i];
    EXPECT_TRUE(window.isVisible);
    EXPECT_TRUE(NSEqualRects(window.frame, screen.frame));
    EXPECT_EQ(window.styleMask, NSWindowStyleMaskBorderless);
    EXPECT_FALSE(window.canHide);
    EXPECT_FALSE(window.isMovable);
    EXPECT_TRUE(window.ignoresMouseEvents);
    EXPECT_TRUE(window.isOpaque);
    EXPECT_FALSE(window.hasShadow);
    EXPECT_EQ(window.level, NSScreenSaverWindowLevel);
    EXPECT_EQ(window.sharingType, NSWindowSharingNone);
    EXPECT_FALSE(window.canBecomeKeyWindow);
    EXPECT_FALSE(window.canBecomeMainWindow);
    NSRect unconstrained_rect = NSMakeRect(-50.0, -50.0, 3000.0, 2000.0);
    EXPECT_TRUE(NSEqualRects([window constrainFrameRect:unconstrained_rect
                                               toScreen:screen],
                             unconstrained_rect));
    EXPECT_NE(
        window.collectionBehavior & NSWindowCollectionBehaviorCanJoinAllSpaces,
        0u);
    EXPECT_NE(window.collectionBehavior &
                  NSWindowCollectionBehaviorFullScreenAuxiliary,
              0u);
    EXPECT_NE(window.collectionBehavior & NSWindowCollectionBehaviorStationary,
              0u);
    EXPECT_NE(
        window.collectionBehavior & NSWindowCollectionBehaviorIgnoresCycle, 0u);

    PrivacyOverlayBackdropView* view =
        base::apple::ObjCCastStrict<PrivacyOverlayBackdropView>(
            window.contentView);
    ASSERT_NE(view, nil);
    EXPECT_TRUE(NSEqualSizes(view.frame.size, screen.frame.size));
  }
}

TEST_F(PrivacyOverlayMacTest,
       DestroyingOverlayClosesBackdropWindowsWithoutDisconnectingSession) {
  StartOverlay();
  ActivateDisconnectButtonOnPrimaryScreen();

  NSArray<PrivacyOverlayBackdropWindow*>* backdrops =
      [overlay_->backdrop_windows_for_testing() copy];
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_GT(backdrops.count, 0u);
  ASSERT_NE(button_window, nil);
  EXPECT_TRUE(button_window.isVisible);
  for (PrivacyOverlayBackdropWindow* window in backdrops) {
    EXPECT_TRUE(window.isVisible);
  }

  EXPECT_CALL(client_session_control_, DisconnectSession(_, _, _)).Times(0);
  DestroyOverlay();

  for (PrivacyOverlayBackdropWindow* window in backdrops) {
    EXPECT_FALSE(window.isVisible);
  }
  EXPECT_FALSE(button_window.isVisible);
}

TEST_F(PrivacyOverlayMacTest, PaintsGoogleBlueBackdropBackgroundByDefault) {
  StartOverlay();

  ASSERT_GT(overlay_->backdrop_windows_for_testing().count, 0u);
  PrivacyOverlayBackdropWindow* window =
      overlay_->backdrop_windows_for_testing().firstObject;
  PrivacyOverlayBackdropView* view =
      base::apple::ObjCCastStrict<PrivacyOverlayBackdropView>(
          window.contentView);
  ASSERT_NE(view, nil);
  [view setHighContrastOverrideForTesting:false];

  NSRect bounds = view.bounds;
  ASSERT_GT(NSWidth(bounds), 20.0);
  ASSERT_GT(NSHeight(bounds), 20.0);

  NSBitmapImageRep* rep = [view bitmapImageRepForCachingDisplayInRect:bounds];
  ASSERT_NE(rep, nil);
  [view cacheDisplayInRect:bounds toBitmapImageRep:rep];

  ExpectBitmapPixelNearColor(rep, 10, 10, GoogleBlueColor());
  ExpectBitmapPixelNearColor(rep, rep.pixelsWide - 10, rep.pixelsHigh - 10,
                             GoogleBlueColor());
}

TEST_F(PrivacyOverlayMacTest,
       PaintsHighContrastBackdropWhenIncreaseContrastEnabled) {
  StartOverlay();

  ASSERT_GT(overlay_->backdrop_windows_for_testing().count, 0u);
  PrivacyOverlayBackdropWindow* window =
      overlay_->backdrop_windows_for_testing().firstObject;
  PrivacyOverlayBackdropView* view =
      base::apple::ObjCCastStrict<PrivacyOverlayBackdropView>(
          window.contentView);
  ASSERT_NE(view, nil);
  [view setHighContrastOverrideForTesting:true];

  NSRect bounds = view.bounds;
  NSBitmapImageRep* rep = [view bitmapImageRepForCachingDisplayInRect:bounds];
  ASSERT_NE(rep, nil);
  [view cacheDisplayInRect:bounds toBitmapImageRep:rep];

  ExpectBitmapPixelNearColor(rep, 10, 10, NSColor.windowBackgroundColor);
  ExpectBitmapPixelNearColor(rep, rep.pixelsWide - 10, rep.pixelsHigh - 10,
                             NSColor.windowBackgroundColor);
}

TEST_F(PrivacyOverlayMacTest, DisconnectsSessionWhenNoDisplaysFound) {
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([]() { return std::vector<NSRect>{}; }));

  EXPECT_CALL(
      client_session_control_,
      DisconnectSession(protocol::ErrorCode::HOST_CONFIGURATION_ERROR, _, _))
      .Times(1);
  StartOverlay();

  EXPECT_EQ(overlay_->backdrop_windows_for_testing().count, 0u);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
}

TEST_F(PrivacyOverlayMacTest,
       DisconnectsSessionWhenInitialCaptureExclusionFails) {
  std::vector<NSRect> frames = {NSMakeRect(0.0, 0.0, 1440.0, 900.0),
                                NSMakeRect(1440.0, 0.0, 1920.0, 1080.0)};
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([&frames]() { return frames; }));

  int call_count = 0;
  auto reset_applier = PrivacyOverlayMac::SetCaptureExclusionApplierForTesting(
      base::BindLambdaForTesting(
          [&call_count](NSWindow* /*window*/, NSSize /*size*/) {
            ++call_count;
            // Succeed on the first display and fail on the second so
            // `EndOverlay()` also closes the first display's window.
            return call_count == 1;
          }));

  EXPECT_CALL(
      client_session_control_,
      DisconnectSession(protocol::ErrorCode::HOST_CONFIGURATION_ERROR, _, _))
      .Times(1);
  StartOverlay();

  EXPECT_EQ(call_count, 2);
  EXPECT_EQ(overlay_->backdrop_windows_for_testing().count, 0u);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
}

TEST_F(PrivacyOverlayMacTest,
       UpdateBackdropsReusesResizesAndClosesExcessWindows) {
  struct CaptureExclusionCall {
    NSInteger window_number;
    NSSize size;
  };

  std::vector<NSRect> frames = {NSMakeRect(0.0, 0.0, 1440.0, 900.0)};
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([&frames]() { return frames; }));

  std::vector<CaptureExclusionCall> calls;
  auto reset_applier = PrivacyOverlayMac::SetCaptureExclusionApplierForTesting(
      base::BindLambdaForTesting([&calls](NSWindow* window, NSSize size) {
        if ([window isKindOfClass:[PrivacyOverlayBackdropWindow class]]) {
          calls.push_back({window.windowNumber, size});
        }
        return true;
      }));

  StartOverlay();

  NSArray<PrivacyOverlayBackdropWindow*>* backdrops =
      overlay_->backdrop_windows_for_testing();
  ASSERT_EQ(backdrops.count, 1u);
  PrivacyOverlayBackdropWindow* primary_window = backdrops[0];
  EXPECT_TRUE(
      NSEqualRects(primary_window.frame, NSMakeRect(0.0, 0.0, 1440.0, 900.0)));
  ASSERT_EQ(calls.size(), 1u);
  EXPECT_EQ(calls[0].window_number, primary_window.windowNumber);
  EXPECT_TRUE(NSEqualSizes(calls[0].size, NSMakeSize(1440.0, 900.0)));

  PrivacyOverlayBackdropView* initial_view =
      base::apple::ObjCCastStrict<PrivacyOverlayBackdropView>(
          primary_window.contentView);
  TestPrivacyOverlayBackdropView* tracked_view =
      [[TestPrivacyOverlayBackdropView alloc] initWithFrame:initial_view.frame];
  tracked_view.titleText = initial_view.titleText;
  tracked_view.sharingText = initial_view.sharingText;
  tracked_view.iconImage = initial_view.iconImage;
  tracked_view.isRTL = initial_view.isRTL;
  primary_window.contentView = tracked_view;
  const NSUInteger invalidations_before_grow =
      tracked_view.displayInvalidationCount;

  // Transition 1 -> 2 displays while growing display 0 (`1440x900` ->
  // `2560x1440`). `primary_window` must be reused in-place with both a
  // pre-resize `union_size` exclusion update and a post-`setFrame:` exclusion
  // refresh.
  calls.clear();
  frames = {NSMakeRect(0.0, 0.0, 2560.0, 1440.0),
            NSMakeRect(2560.0, 0.0, 1920.0, 1080.0)};
  ASSERT_TRUE(overlay_->UpdateBackdropsForTesting());

  ASSERT_EQ(backdrops.count, 2u);
  EXPECT_EQ(backdrops[0], primary_window);
  EXPECT_TRUE(
      NSEqualRects(primary_window.frame, NSMakeRect(0.0, 0.0, 2560.0, 1440.0)));
  EXPECT_TRUE(NSEqualSizes(primary_window.contentView.frame.size,
                           NSMakeSize(2560.0, 1440.0)));
  const NSUInteger invalidations_after_grow =
      tracked_view.displayInvalidationCount;
  EXPECT_GT(invalidations_after_grow, invalidations_before_grow);

  PrivacyOverlayBackdropWindow* secondary_window = backdrops[1];
  EXPECT_TRUE(secondary_window.isVisible);
  EXPECT_TRUE(NSEqualRects(secondary_window.frame,
                           NSMakeRect(2560.0, 0.0, 1920.0, 1080.0)));

  ASSERT_EQ(calls.size(), 3u);
  EXPECT_EQ(calls[0].window_number, primary_window.windowNumber);
  EXPECT_TRUE(NSEqualSizes(calls[0].size, NSMakeSize(2560.0, 1440.0)));
  EXPECT_EQ(calls[1].window_number, primary_window.windowNumber);
  EXPECT_TRUE(NSEqualSizes(calls[1].size, NSMakeSize(2560.0, 1440.0)));
  EXPECT_EQ(calls[2].window_number, secondary_window.windowNumber);
  EXPECT_TRUE(NSEqualSizes(calls[2].size, NSMakeSize(1920.0, 1080.0)));

  // Transition 2 -> 1 display while shrinking display 0 (`2560x1440` ->
  // `1280x720`). `secondary_window` must be closed and removed, and
  // `primary_window` must refresh capture exclusion once after shrinking.
  calls.clear();
  frames = {NSMakeRect(0.0, 0.0, 1280.0, 720.0)};
  ASSERT_TRUE(overlay_->UpdateBackdropsForTesting());

  ASSERT_EQ(backdrops.count, 1u);
  EXPECT_EQ(backdrops[0], primary_window);
  EXPECT_FALSE(secondary_window.isVisible);
  EXPECT_TRUE(
      NSEqualRects(primary_window.frame, NSMakeRect(0.0, 0.0, 1280.0, 720.0)));
  EXPECT_TRUE(NSEqualSizes(primary_window.contentView.frame.size,
                           NSMakeSize(1280.0, 720.0)));
  const NSUInteger invalidations_after_shrink =
      tracked_view.displayInvalidationCount;
  EXPECT_GT(invalidations_after_shrink, invalidations_after_grow);

  ASSERT_EQ(calls.size(), 1u);
  EXPECT_EQ(calls[0].window_number, primary_window.windowNumber);
  EXPECT_TRUE(NSEqualSizes(calls[0].size, NSMakeSize(1280.0, 720.0)));

  // Re-running `UpdateBackdrops()` with unchanged screen geometry must not
  // trigger redundant display invalidations.
  ASSERT_TRUE(overlay_->UpdateBackdropsForTesting());
  EXPECT_EQ(tracked_view.displayInvalidationCount, invalidations_after_shrink);
}

TEST_F(PrivacyOverlayMacTest,
       UpdateBackdropsFailsClosedWhenResizeCaptureExclusionFails) {
  std::vector<NSRect> frames = {NSMakeRect(0.0, 0.0, 1440.0, 900.0)};
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([&frames]() { return frames; }));

  StartOverlay();
  ASSERT_EQ(overlay_->backdrop_windows_for_testing().count, 1u);

  auto reset_applier = PrivacyOverlayMac::SetCaptureExclusionApplierForTesting(
      base::BindLambdaForTesting(
          [](NSWindow* /*window*/, NSSize /*size*/) { return false; }));

  // Growing fails closed on the pre-resize `union_size` exclusion update.
  frames = {NSMakeRect(0.0, 0.0, 2560.0, 1440.0)};
  EXPECT_FALSE(overlay_->UpdateBackdropsForTesting());

  // Shrinking fails closed on the post-`setFrame:` exclusion refresh.
  frames = {NSMakeRect(0.0, 0.0, 1280.0, 720.0)};
  EXPECT_FALSE(overlay_->UpdateBackdropsForTesting());
}

TEST_F(PrivacyOverlayMacTest,
       RendersCenteredContentAndConfiguresAccessibilityOnBackdrop) {
  StartOverlay();

  ASSERT_GT(overlay_->backdrop_windows_for_testing().count, 0u);
  PrivacyOverlayBackdropWindow* window =
      overlay_->backdrop_windows_for_testing().firstObject;
  EXPECT_GT(window.title.length, 0u);

  PrivacyOverlayBackdropView* view =
      base::apple::ObjCCastStrict<PrivacyOverlayBackdropView>(
          window.contentView);
  ASSERT_NE(view, nil);
  EXPECT_NE(view.iconImage, nil);
  EXPECT_TRUE(view.isAccessibilityElement);
  EXPECT_NSEQ(view.accessibilityRole, NSAccessibilityStaticTextRole);
  EXPECT_GT(view.accessibilityLabel.length, 0u);
  EXPECT_NSEQ(view.accessibilityLabel, view.titleText);
  EXPECT_NSEQ(view.accessibilityValue, view.sharingText);
  EXPECT_TRUE([view.accessibilityValue containsString:@"user@domain"]);

  NSString* original_title_text = view.titleText;
  view.titleText = nil;
  EXPECT_NSEQ(view.accessibilityLabel, @"");
  view.titleText = original_title_text;

  NSString* original_sharing_text = view.sharingText;
  view.sharingText = nil;
  EXPECT_NSEQ(view.accessibilityValue, @"");
  view.sharingText = original_sharing_text;

  NSRect bounds = view.bounds;
  [view setHighContrastOverrideForTesting:false];
  NSBitmapImageRep* blue_rep =
      [view bitmapImageRepForCachingDisplayInRect:bounds];
  ASSERT_NE(blue_rep, nil);
  [view cacheDisplayInRect:bounds toBitmapImageRep:blue_rep];
  EXPECT_GT(CountNonBackgroundCenterPixels(blue_rep, bounds.size), 0);

  [view setHighContrastOverrideForTesting:true];
  NSBitmapImageRep* hc_rep =
      [view bitmapImageRepForCachingDisplayInRect:bounds];
  ASSERT_NE(hc_rep, nil);
  [view cacheDisplayInRect:bounds toBitmapImageRep:hc_rep];
  EXPECT_GT(CountNonBackgroundCenterPixels(hc_rep, bounds.size), 0);
}

TEST_F(PrivacyOverlayMacTest,
       BackdropViewRendersIconOnlyAndSkipsRedundantInvalidations) {
  NSRect bounds = NSMakeRect(0.0, 0.0, 400.0, 400.0);
  TestPrivacyOverlayBackdropView* view =
      [[TestPrivacyOverlayBackdropView alloc] initWithFrame:bounds];
  [view setHighContrastOverrideForTesting:false];

  NSBitmapImageRep* empty_rep =
      [view bitmapImageRepForCachingDisplayInRect:bounds];
  ASSERT_NE(empty_rep, nil);
  [view cacheDisplayInRect:bounds toBitmapImageRep:empty_rep];
  EXPECT_EQ(CountNonBackgroundCenterPixels(empty_rep, bounds.size), 0);

  NSImage* white_icon = [NSImage imageWithSize:NSMakeSize(64.0, 64.0)
                                       flipped:NO
                                drawingHandler:^BOOL(NSRect dst_rect) {
                                  [NSColor.whiteColor setFill];
                                  NSRectFill(dst_rect);
                                  return YES;
                                }];
  view.iconImage = white_icon;
  NSBitmapImageRep* icon_rep =
      [view bitmapImageRepForCachingDisplayInRect:bounds];
  ASSERT_NE(icon_rep, nil);
  [view cacheDisplayInRect:bounds toBitmapImageRep:icon_rep];
  EXPECT_GT(CountNonBackgroundCenterPixels(icon_rep, bounds.size), 0);

  view.titleText = @"Chrome Remote Desktop";
  view.sharingText = @"Sharing with user@domain.com";
  view.isRTL = YES;
  const NSUInteger baseline_invalidations = view.displayInvalidationCount;

  // Reassigning equal values or identical frame size must not trigger display
  // invalidations.
  view.titleText = [NSMutableString stringWithString:@"Chrome Remote Desktop"];
  view.sharingText =
      [NSMutableString stringWithString:@"Sharing with user@domain.com"];
  view.iconImage = white_icon;
  view.isRTL = YES;
  [view setFrameSize:bounds.size];
  EXPECT_EQ(view.displayInvalidationCount, baseline_invalidations);

  // Mutating each property or resizing must trigger a display invalidation.
  view.titleText = @"Updated Title";
  const NSUInteger after_title = view.displayInvalidationCount;
  EXPECT_GT(after_title, baseline_invalidations);

  view.sharingText = @"Sharing with other@domain.com";
  const NSUInteger after_sharing = view.displayInvalidationCount;
  EXPECT_GT(after_sharing, after_title);

  NSImage* second_icon = [[NSImage alloc] initWithSize:NSMakeSize(32.0, 32.0)];
  view.iconImage = second_icon;
  const NSUInteger after_icon = view.displayInvalidationCount;
  EXPECT_GT(after_icon, after_sharing);

  view.isRTL = NO;
  const NSUInteger after_rtl = view.displayInvalidationCount;
  EXPECT_GT(after_rtl, after_icon);

  [view setFrameSize:NSMakeSize(600.0, 500.0)];
  EXPECT_GT(view.displayInvalidationCount, after_rtl);
}

TEST_F(PrivacyOverlayMacTest,
       ConfiguresLtrReadingOrderWithoutBiDiEmailWrapping) {
  base::test::ScopedRestoreICUDefaultLocale ltr_locale("en-US");
  ASSERT_FALSE(base::i18n::IsRTL());

  client_jid_ = "user@domain.com/resource123";
  StartOverlay();

  EXPECT_FALSE(overlay_->is_rtl_for_testing());
  ASSERT_GT(overlay_->backdrop_windows_for_testing().count, 0u);
  PrivacyOverlayBackdropView* view =
      base::apple::ObjCCastStrict<PrivacyOverlayBackdropView>(
          overlay_->backdrop_windows_for_testing().firstObject.contentView);
  ASSERT_NE(view, nil);
  EXPECT_FALSE(view.isRTL);
  EXPECT_EQ(view.userInterfaceLayoutDirection,
            NSUserInterfaceLayoutDirectionLeftToRight);

  std::u16string sharing_text = base::SysNSStringToUTF16(view.sharingText);
  EXPECT_NE(sharing_text.find(u"user@domain.com"), std::u16string::npos);
  EXPECT_EQ(sharing_text.find(base::i18n::kLeftToRightEmbeddingMark),
            std::u16string::npos);
}

TEST_F(PrivacyOverlayMacTest,
       ConfiguresRtlReadingOrderAndWrapsEmailWithLtrMarks) {
  base::test::ScopedRestoreICUDefaultLocale rtl_locale("ar");
  ASSERT_TRUE(base::i18n::IsRTL());

  client_jid_ = "user@domain.com/resource123";
  StartOverlay();

  EXPECT_TRUE(overlay_->is_rtl_for_testing());
  ASSERT_GT(overlay_->backdrop_windows_for_testing().count, 0u);
  PrivacyOverlayBackdropView* view =
      base::apple::ObjCCastStrict<PrivacyOverlayBackdropView>(
          overlay_->backdrop_windows_for_testing().firstObject.contentView);
  ASSERT_NE(view, nil);
  EXPECT_TRUE(view.isRTL);
  EXPECT_EQ(view.userInterfaceLayoutDirection,
            NSUserInterfaceLayoutDirectionRightToLeft);

  // `FormatEmailForDisplay()` already wraps LTR emails as
  // `RLM + LRE + email + PDF + RLM` on macOS when `base::i18n::IsRTL()` is
  // true; `BeginOverlay()` must preserve those marks without nesting an outer
  // `LRE` around `RLM`.
  std::u16string expected_locale_adjusted_email =
      u"\u200F\u202Auser@domain.com\u202C\u200F";
  std::u16string sharing_text = base::SysNSStringToUTF16(view.sharingText);
  EXPECT_NE(sharing_text.find(expected_locale_adjusted_email),
            std::u16string::npos);
  EXPECT_EQ(sharing_text.find(u"\u202A\u200F"), std::u16string::npos);
}

TEST_F(PrivacyOverlayMacTest,
       WrapsEmailWithLtrMarksWhenMessageContainsRtlInLtrLocale) {
  base::test::ScopedRestoreICUDefaultLocale ltr_locale("en-US");
  ASSERT_FALSE(base::i18n::IsRTL());

  ui::ResourceBundle::GetSharedInstance().OverrideLocaleStringResource(
      IDS_MESSAGE_SHARED,
      u"\u0645\u0634\u0627\u0631\u0643\u0629 \u0645\u0639 $1");

  client_jid_ = "user@domain.com/resource123";
  StartOverlay();

  EXPECT_TRUE(overlay_->is_rtl_for_testing());
  ASSERT_GT(overlay_->backdrop_windows_for_testing().count, 0u);
  PrivacyOverlayBackdropView* view =
      base::apple::ObjCCastStrict<PrivacyOverlayBackdropView>(
          overlay_->backdrop_windows_for_testing().firstObject.contentView);
  ASSERT_NE(view, nil);
  EXPECT_TRUE(view.isRTL);
  EXPECT_EQ(view.userInterfaceLayoutDirection,
            NSUserInterfaceLayoutDirectionRightToLeft);

  std::u16string expected_wrapped_email = u"user@domain.com";
  base::i18n::WrapStringWithLTRFormatting(&expected_wrapped_email);
  std::u16string sharing_text = base::SysNSStringToUTF16(view.sharingText);
  EXPECT_NE(sharing_text.find(expected_wrapped_email), std::u16string::npos);
  EXPECT_EQ(sharing_text.find(u"\u202A\u200F"), std::u16string::npos);
}

TEST_F(PrivacyOverlayMacTest, TruncatesOverlongClientEmailWithEllipsis) {
  std::string long_local_part(180, 'a');
  std::string long_domain_part(180, 'b');
  client_jid_ =
      long_local_part + "@" + long_domain_part + ".example.com/resource123";
  StartOverlay();

  ASSERT_GT(overlay_->backdrop_windows_for_testing().count, 0u);
  PrivacyOverlayBackdropView* view =
      base::apple::ObjCCastStrict<PrivacyOverlayBackdropView>(
          overlay_->backdrop_windows_for_testing().firstObject.contentView);
  ASSERT_NE(view, nil);

  std::u16string sharing_text = base::SysNSStringToUTF16(view.sharingText);
  EXPECT_NE(sharing_text.find(u"\u2026"), std::u16string::npos);

  NSRect sharing_rect = [view contentLayoutForBounds:view.bounds].sharing_rect;
  EXPECT_GT(NSWidth(sharing_rect), 0.0);
  EXPECT_GT(NSHeight(sharing_rect), 0.0);

  // Verify `contentLayoutForBounds:` remains origin-invariant even on short
  // bounds where the top-overflow clamp engages.
  NSRect zero_origin_short_bounds = NSMakeRect(0.0, 0.0, 300.0, 140.0);
  NSRect offset_short_bounds = NSMakeRect(120.0, 240.0, 300.0, 140.0);
  NSRect rect_at_zero =
      [view contentLayoutForBounds:zero_origin_short_bounds].sharing_rect;
  NSRect rect_at_offset =
      [view contentLayoutForBounds:offset_short_bounds].sharing_rect;
  EXPECT_TRUE(
      NSEqualRects(rect_at_offset, NSOffsetRect(rect_at_zero, 120.0, 240.0)));
}

TEST_F(PrivacyOverlayMacTest,
       CreatesButtonWindowHiddenAndClickThroughInitially) {
  StartOverlay();

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.isVisible);
  EXPECT_TRUE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 0.0);
  EXPECT_EQ(button_window.styleMask,
            NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel);
  EXPECT_FALSE(button_window.hidesOnDeactivate);
  EXPECT_FALSE(button_window.canHide);
  EXPECT_FALSE(button_window.isMovable);
  EXPECT_EQ(button_window.level, NSScreenSaverWindowLevel + 1);
  EXPECT_EQ(button_window.sharingType, NSWindowSharingNone);
  EXPECT_FALSE(button_window.canBecomeKeyWindow);
  EXPECT_FALSE(button_window.canBecomeMainWindow);
  NSRect unconstrained_rect = NSMakeRect(-50.0, -50.0, 400.0, 100.0);
  EXPECT_TRUE(NSEqualRects(
      [button_window constrainFrameRect:unconstrained_rect
                               toScreen:NSScreen.screens.firstObject],
      unconstrained_rect));
  ASSERT_NE(button_window.disconnectButton, nil);
  EXPECT_GT(button_window.disconnectButton.title.length, 0u);
  EXPECT_GT(button_window.disconnectButton.accessibilityLabel.length, 0u);
  EXPECT_DOUBLE_EQ(NSWidth(button_window.frame),
                   NSWidth(button_window.disconnectButton.frame) + 24.0);
  EXPECT_DOUBLE_EQ(NSHeight(button_window.frame),
                   NSHeight(button_window.disconnectButton.frame) + 24.0);
}

TEST_F(PrivacyOverlayMacTest,
       PaintsGoogleBlueAndHighContrastButtonWindowBackgrounds) {
  StartOverlay();

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  PrivacyOverlayButtonView* button_view = button_window.buttonView;
  ASSERT_NE(button_view, nil);

  NSRect bounds = button_view.bounds;
  ASSERT_GT(NSWidth(bounds), 24.0);
  ASSERT_GT(NSHeight(bounds), 24.0);

  [button_view setHighContrastOverrideForTesting:false];
  NSBitmapImageRep* blue_rep =
      [button_view bitmapImageRepForCachingDisplayInRect:bounds];
  ASSERT_NE(blue_rep, nil);
  [button_view cacheDisplayInRect:bounds toBitmapImageRep:blue_rep];
  CGFloat scale_x = static_cast<CGFloat>(blue_rep.pixelsWide) / NSWidth(bounds);
  NSInteger sample_x = std::max<NSInteger>(3, std::lround(6.0 * scale_x));
  NSInteger sample_y = blue_rep.pixelsHigh / 2;

  ExpectBitmapPixelNearColor(blue_rep, sample_x, sample_y, GoogleBlueColor());

  [button_view setHighContrastOverrideForTesting:true];
  NSBitmapImageRep* hc_rep =
      [button_view bitmapImageRepForCachingDisplayInRect:bounds];
  ASSERT_NE(hc_rep, nil);
  [button_view cacheDisplayInRect:bounds toBitmapImageRep:hc_rep];
  ExpectBitmapPixelNearColor(hc_rep, sample_x, sample_y,
                             NSColor.windowBackgroundColor);
}

TEST_F(PrivacyOverlayMacTest,
       LocalClickOnDisconnectButtonDisconnectsSessionAndKeepsBackdropsUp) {
  StartOverlay();
  ActivateDisconnectButtonOnPrimaryScreen();

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_GT(overlay_->backdrop_windows_for_testing().count, 0u);
  NSArray<PrivacyOverlayBackdropWindow*>* backdrop_windows =
      [overlay_->backdrop_windows_for_testing() copy];

  base::RunLoop disconnect_loop;
  EXPECT_CALL(client_session_control_,
              DisconnectSession(protocol::ErrorCode::OK, _, _))
      .WillOnce([&disconnect_loop]() { disconnect_loop.Quit(); });
  [button_window.disconnectButton performClick:nil];
  disconnect_loop.Run();
  testing::Mock::VerifyAndClearExpectations(&client_session_control_);

  // The button is hidden, but the backdrops stay up until session teardown
  // destroys the overlay.
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.isVisible);
  EXPECT_EQ(overlay_->backdrop_windows_for_testing().count,
            backdrop_windows.count);
  for (PrivacyOverlayBackdropWindow* window in backdrop_windows) {
    EXPECT_TRUE(window.isVisible);
  }

  // Local input and monitor errors that were queued before the monitor was
  // released do not reveal the button again.
  SimulatePointerMove(webrtc::DesktopVector(10, 10));
  SimulatePointerMove(webrtc::DesktopVector(400, 400),
                      ui::EventType::kMousePressed);
  SimulateKeyPress(0x04);
  SimulateError();
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.isVisible);
  for (PrivacyOverlayBackdropWindow* window in backdrop_windows) {
    EXPECT_TRUE(window.isVisible);
  }

  // Session teardown destroys the overlay and closes its windows.
  EXPECT_CALL(client_session_control_, DisconnectSession(_, _, _)).Times(0);
  DestroyOverlay();
  for (PrivacyOverlayBackdropWindow* window in backdrop_windows) {
    EXPECT_FALSE(window.isVisible);
  }
}

TEST_F(PrivacyOverlayMacTest,
       LocalDisconnectEndsOverlayIfSessionTeardownTimesOut) {
  StartOverlay();
  ActivateDisconnectButtonOnPrimaryScreen();

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_GT(overlay_->backdrop_windows_for_testing().count, 0u);

  base::RunLoop disconnect_loop;
  EXPECT_CALL(client_session_control_,
              DisconnectSession(protocol::ErrorCode::OK, _, _))
      .WillOnce([&disconnect_loop]() { disconnect_loop.Quit(); });
  [button_window.disconnectButton performClick:nil];
  disconnect_loop.Run();
  testing::Mock::VerifyAndClearExpectations(&client_session_control_);

  task_environment_.FastForwardBy(
      DisconnectWindowBase::kSessionTeardownTimeout - base::Milliseconds(1));
  EXPECT_GT(overlay_->backdrop_windows_for_testing().count, 0u);

  // The overlay is removed without a second disconnect request.
  EXPECT_CALL(client_session_control_, DisconnectSession(_, _, _)).Times(0);
  task_environment_.FastForwardBy(base::Milliseconds(1));

  EXPECT_EQ(overlay_->button_window_for_testing(), nil);
  EXPECT_EQ(overlay_->backdrop_windows_for_testing().count, 0u);
}

TEST_F(PrivacyOverlayMacTest,
       BackdropUpdateFailureWhileDisconnectPendingRemovesOverlayImmediately) {
  std::vector<NSRect> frames = {NSMakeRect(0.0, 0.0, 1440.0, 900.0)};
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([&frames]() { return frames; }));

  StartOverlay();
  ActivateDisconnectButtonOnPrimaryScreen();
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_EQ(overlay_->backdrop_windows_for_testing().count, 1u);

  base::RunLoop disconnect_loop;
  EXPECT_CALL(client_session_control_,
              DisconnectSession(protocol::ErrorCode::OK, _, _))
      .WillOnce([&disconnect_loop]() { disconnect_loop.Quit(); });
  [button_window.disconnectButton performClick:nil];
  disconnect_loop.Run();
  testing::Mock::VerifyAndClearExpectations(&client_session_control_);
  ASSERT_EQ(overlay_->backdrop_windows_for_testing().count, 1u);

  // Fail-closed paths still remove the overlay right away while a disconnect
  // is pending.
  frames.clear();
  EXPECT_CALL(
      client_session_control_,
      DisconnectSession(protocol::ErrorCode::HOST_CONFIGURATION_ERROR, _, _))
      .Times(1);
  [NSNotificationCenter.defaultCenter
      postNotificationName:NSApplicationDidChangeScreenParametersNotification
                    object:NSApp];
  testing::Mock::VerifyAndClearExpectations(&client_session_control_);
  EXPECT_EQ(overlay_->button_window_for_testing(), nil);
  EXPECT_EQ(overlay_->backdrop_windows_for_testing().count, 0u);

  // The pending teardown timeout then does nothing.
  EXPECT_CALL(client_session_control_, DisconnectSession(_, _, _)).Times(0);
  task_environment_.FastForwardBy(
      DisconnectWindowBase::kSessionTeardownTimeout);
  testing::Mock::VerifyAndClearExpectations(&client_session_control_);
}

TEST_F(PrivacyOverlayMacTest,
       LocalClickHandlesSynchronousSessionTeardownInDisconnectSession) {
  StartOverlay();
  ActivateDisconnectButtonOnPrimaryScreen();

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_GT(overlay_->backdrop_windows_for_testing().count, 0u);
  NSArray<PrivacyOverlayBackdropWindow*>* backdrop_windows =
      [overlay_->backdrop_windows_for_testing() copy];

  base::RunLoop disconnect_loop;
  EXPECT_CALL(client_session_control_,
              DisconnectSession(protocol::ErrorCode::OK, _, _))
      .WillOnce([this, &disconnect_loop]() {
        DestroyOverlay();
        disconnect_loop.Quit();
      });
  [button_window.disconnectButton performClick:nil];
  disconnect_loop.Run();

  EXPECT_EQ(overlay_, nullptr);
  EXPECT_FALSE(button_window.isVisible);
  for (PrivacyOverlayBackdropWindow* window in backdrop_windows) {
    EXPECT_FALSE(window.isVisible);
  }
  task_environment_.FastForwardBy(
      DisconnectWindowBase::kSessionTeardownTimeout);
}

TEST_F(PrivacyOverlayMacTest,
       IgnoresRemoteInjectedMouseEventOnDisconnectButton) {
  StartOverlay();
  ActivateDisconnectButtonOnPrimaryScreen();

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);

  // `CGEventCreateMouseEvent` and `CGEventCreateKeyboardEvent` stamp
  // `kCGEventSourceUnixProcessID` with `getpid()`, matching events synthesized
  // by `InputInjectorMac`.
  CGFloat primary_height = NSHeight(NSScreen.screens.firstObject.frame);
  NSRect button_screen_rect =
      [button_window convertRectToScreen:button_window.disconnectButton.frame];
  CGPoint quartz_click_point = CGPointMake(
      NSMidX(button_screen_rect), primary_height - NSMidY(button_screen_rect));
  base::apple::ScopedCFTypeRef<CGEventRef> cg_down(CGEventCreateMouseEvent(
      nullptr, kCGEventLeftMouseDown, quartz_click_point, kCGMouseButtonLeft));
  ASSERT_TRUE(cg_down);
  ASSERT_EQ(
      CGEventGetIntegerValueField(cg_down.get(), kCGEventSourceUnixProcessID),
      static_cast<int64_t>(getpid()));

  NSEvent* injected_mouse_down = [NSEvent eventWithCGEvent:cg_down.get()];
  ASSERT_NE(injected_mouse_down, nil);
  EXPECT_TRUE(
      PrivacyOverlayMac::IsRemoteInjectedEventForTesting(injected_mouse_down));

  // Negative control: clearing `kCGEventSourceUnixProcessID` to `0` on a
  // separate `CGEventRef` (matching physical hardware events) must not be
  // classified as remote-injected.
  base::apple::ScopedCFTypeRef<CGEventRef> cg_local_down(
      CGEventCreateMouseEvent(nullptr, kCGEventLeftMouseDown,
                              quartz_click_point, kCGMouseButtonLeft));
  ASSERT_TRUE(cg_local_down);
  CGEventSetIntegerValueField(cg_local_down.get(), kCGEventSourceUnixProcessID,
                              0);
  NSEvent* local_mouse_down = [NSEvent eventWithCGEvent:cg_local_down.get()];
  ASSERT_NE(local_mouse_down, nil);
  ASSERT_EQ(CGEventGetIntegerValueField(local_mouse_down.CGEvent,
                                        kCGEventSourceUnixProcessID),
            0);
  EXPECT_FALSE(
      PrivacyOverlayMac::IsRemoteInjectedEventForTesting(local_mouse_down));

  // Keyboard positive (`getpid()`) and negative (`0`) controls.
  base::apple::ScopedCFTypeRef<CGEventRef> cg_key(
      CGEventCreateKeyboardEvent(nullptr, /*virtualKey=*/0, /*keyDown=*/true));
  ASSERT_TRUE(cg_key);
  NSEvent* injected_key_down = [NSEvent eventWithCGEvent:cg_key.get()];
  ASSERT_NE(injected_key_down, nil);
  EXPECT_TRUE(
      PrivacyOverlayMac::IsRemoteInjectedEventForTesting(injected_key_down));
  CGEventSetIntegerValueField(cg_key.get(), kCGEventSourceUnixProcessID, 0);
  NSEvent* local_key_down = [NSEvent eventWithCGEvent:cg_key.get()];
  ASSERT_NE(local_key_down, nil);
  EXPECT_FALSE(
      PrivacyOverlayMac::IsRemoteInjectedEventForTesting(local_key_down));

  // `NSEventTypeFlagsChanged` must not be filtered even when stamped with
  // `getpid()` (crbug.com/578661739).
  base::apple::ScopedCFTypeRef<CGEventRef> cg_flags(
      CGEventCreateKeyboardEvent(nullptr, /*virtualKey=*/56, /*keyDown=*/true));
  ASSERT_TRUE(cg_flags);
  CGEventSetType(cg_flags.get(), kCGEventFlagsChanged);
  CGEventSetFlags(cg_flags.get(), kCGEventFlagMaskShift);
  NSEvent* flags_changed = [NSEvent eventWithCGEvent:cg_flags.get()];
  ASSERT_NE(flags_changed, nil);
  EXPECT_EQ(flags_changed.type, NSEventTypeFlagsChanged);
  EXPECT_FALSE(
      PrivacyOverlayMac::IsRemoteInjectedEventForTesting(flags_changed));

  // Non-input AppKit housekeeping events and `nil` must never be filtered.
  NSEvent* app_defined =
      [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                         location:NSZeroPoint
                    modifierFlags:0
                        timestamp:0
                     windowNumber:button_window.windowNumber
                          context:nil
                          subtype:0
                            data1:0
                            data2:0];
  EXPECT_FALSE(PrivacyOverlayMac::IsRemoteInjectedEventForTesting(app_defined));
  NSEvent* mouse_entered =
      [NSEvent enterExitEventWithType:NSEventTypeMouseEntered
                             location:NSZeroPoint
                        modifierFlags:0
                            timestamp:0
                         windowNumber:button_window.windowNumber
                              context:nil
                          eventNumber:0
                       trackingNumber:0
                             userData:nullptr];
  EXPECT_FALSE(
      PrivacyOverlayMac::IsRemoteInjectedEventForTesting(mouse_entered));
  EXPECT_FALSE(PrivacyOverlayMac::IsRemoteInjectedEventForTesting(nil));

  EXPECT_CALL(client_session_control_, DisconnectSession(_, _, _)).Times(0);
  [button_window sendEvent:injected_mouse_down];
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&client_session_control_);

  EXPECT_NE(overlay_->button_window_for_testing(), nil);
  EXPECT_GT(overlay_->backdrop_windows_for_testing().count, 0u);
  EXPECT_EQ(reposted_events_.size(), 1u);

  // Local assistive technology (`AXPress` -> `accessibilityPerformPress`) must
  // still disconnect cleanly after a remote-injected event was passed through.
  EXPECT_CALL(client_session_control_,
              DisconnectSession(protocol::ErrorCode::OK, _, _))
      .Times(1);
  [button_window.disconnectButton accessibilityPerformPress];
  task_environment_.RunUntilIdle();
  testing::Mock::VerifyAndClearExpectations(&client_session_control_);

  // The backdrops stay up until session teardown destroys the overlay.
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_GT(overlay_->backdrop_windows_for_testing().count, 0u);
}

TEST_F(PrivacyOverlayMacTest,
       KeepsSessionActiveWhenButtonWindowInitialCaptureExclusionFails) {
  int button_applier_calls = 0;
  auto reset_applier = PrivacyOverlayMac::SetCaptureExclusionApplierForTesting(
      base::BindLambdaForTesting(
          [&button_applier_calls](NSWindow* window, NSSize /*size*/) {
            if ([window isKindOfClass:[PrivacyOverlayButtonWindow class]]) {
              ++button_applier_calls;
              return false;
            }
            return true;
          }));

  EXPECT_CALL(client_session_control_, DisconnectSession(_, _, _)).Times(0);
  StartOverlay();
  testing::Mock::VerifyAndClearExpectations(&client_session_control_);

  EXPECT_EQ(button_applier_calls, 1);
  EXPECT_GT(overlay_->backdrop_windows_for_testing().count, 0u);
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  EXPECT_EQ(button_window.sharingType, NSWindowSharingNone);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
}

TEST_F(PrivacyOverlayMacTest,
       KeepsSessionAndRevealsButtonWhenActivateCaptureExclusionFails) {
  StartOverlay();

  NSArray<PrivacyOverlayBackdropWindow*>* backdrops =
      [overlay_->backdrop_windows_for_testing() copy];
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_GT(backdrops.count, 0u);
  ASSERT_NE(button_window, nil);
  ASSERT_FALSE(button_window.isVisible);

  auto reset_applier = PrivacyOverlayMac::SetCaptureExclusionApplierForTesting(
      base::BindLambdaForTesting(
          [](NSWindow* /*window*/, NSSize /*size*/) { return false; }));

  EXPECT_CALL(client_session_control_, DisconnectSession(_, _, _)).Times(0);
  ActivateDisconnectButtonOnPrimaryScreen();
  testing::Mock::VerifyAndClearExpectations(&client_session_control_);

  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_FALSE(button_window.ignoresMouseEvents);
  EXPECT_EQ(button_window.sharingType, NSWindowSharingNone);
  for (PrivacyOverlayBackdropWindow* backdrop in backdrops) {
    EXPECT_TRUE(backdrop.isVisible);
  }
}

TEST_F(PrivacyOverlayMacTest,
       ActivateDisconnectButtonSkipsRedundantWorkWhenAlreadyVisible) {
  std::vector<NSRect> frames = {NSMakeRect(0.0, 0.0, 1440.0, 900.0)};
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([&frames]() { return frames; }));

  int button_exclusion_calls = 0;
  auto reset_applier = PrivacyOverlayMac::SetCaptureExclusionApplierForTesting(
      base::BindLambdaForTesting(
          [&button_exclusion_calls](NSWindow* window, NSSize /*size*/) {
            if ([window isKindOfClass:[PrivacyOverlayButtonWindow class]]) {
              ++button_exclusion_calls;
            }
            return true;
          }));

  StartOverlay();
  ASSERT_EQ(button_exclusion_calls, 1);

  // First activation transitions `is_button_hidden_` from true to false and
  // refreshes capture exclusion.
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_EQ(button_exclusion_calls, 2);

  // Repeated activation while already visible at the same origin is a no-op.
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));
  EXPECT_EQ(button_exclusion_calls, 2);

  // Changing the target origin refreshes capture exclusion even while visible.
  frames = {NSMakeRect(200.0, 100.0, 1440.0, 900.0)};
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));
  EXPECT_EQ(button_exclusion_calls, 3);
}

TEST_F(PrivacyOverlayMacTest,
       PositionsButtonWindowCenteredAndBelowBackdropSharingText) {
  const NSRect kScreenFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kScreenFrame]() { return std::vector<NSRect>{kScreenFrame}; }));

  StartOverlay();
  overlay_->ActivateDisconnectButtonForTesting(
      NSMakePoint(NSMidX(kScreenFrame), NSMidY(kScreenFrame)));

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_FALSE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 1.0);

  NSRect button_frame = button_window.frame;
  EXPECT_NEAR(NSMidX(button_frame), NSMidX(kScreenFrame), 1.0);
  EXPECT_GE(NSMinY(button_frame), NSMinY(kScreenFrame) + kVerticalMargin);

  ASSERT_TRUE(overlay_->expected_x().has_value());
  ASSERT_TRUE(overlay_->expected_y().has_value());
  EXPECT_EQ(*overlay_->expected_x(),
            static_cast<int>(std::lround(NSMinX(button_frame))));
  EXPECT_EQ(*overlay_->expected_y(),
            static_cast<int>(std::lround(NSMinY(button_frame))));

  PrivacyOverlayBackdropView* backdrop_view =
      base::apple::ObjCCastStrict<PrivacyOverlayBackdropView>(
          overlay_->backdrop_windows_for_testing().firstObject.contentView);
  ASSERT_NE(backdrop_view, nil);
  NSRect sharing_rect =
      [backdrop_view contentLayoutForBounds:backdrop_view.bounds].sharing_rect;
  CGFloat sharing_bottom_in_cocoa = NSMaxY(kScreenFrame) - NSMaxY(sharing_rect);
  EXPECT_LE(NSMaxY(button_frame), sharing_bottom_in_cocoa);
}

TEST_F(PrivacyOverlayMacTest,
       PositionsButtonBelowMultiLineWrappedSharingTextWithoutOverlap) {
  std::vector<NSRect> frames = {NSMakeRect(0.0, 0.0, 500.0, 900.0)};
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([&frames]() { return frames; }));

  // Measure the baseline sharing-text height and button top for the default
  // short message first.
  const NSRect narrow_frame = frames[0];
  StartOverlay();
  overlay_->ActivateDisconnectButtonForTesting(
      NSMakePoint(NSMidX(narrow_frame), NSMidY(narrow_frame)));
  PrivacyOverlayBackdropView* baseline_view =
      base::apple::ObjCCastStrict<PrivacyOverlayBackdropView>(
          overlay_->backdrop_windows_for_testing().firstObject.contentView);
  ASSERT_NE(baseline_view, nil);
  const CGFloat baseline_sharing_height = NSHeight(
      [baseline_view contentLayoutForBounds:baseline_view.bounds].sharing_rect);
  const CGFloat baseline_button_max_y =
      NSMaxY(overlay_->button_window_for_testing().frame);
  DestroyOverlay();

  // `FormatEmailForDisplay()` elides `client_jid_` to 36 characters, so
  // override `IDS_MESSAGE_SHARED` with a multi-sentence string that wraps
  // across enough lines on the 500pt display to exceed `kButtonTopOffset` and
  // overflow a 240pt display.
  ui::ResourceBundle::GetSharedInstance().OverrideLocaleStringResource(
      IDS_MESSAGE_SHARED,
      u"Your desktop is currently being shared in privacy mode with $1 while "
      u"remote assistance is active on this machine. Local screen contents are "
      u"hidden from people nearby, and moving the physical mouse or pressing a "
      u"local key reveals the Stop Sharing button below this message so you "
      u"can end the remote session at any time without exposing your screen.");
  StartOverlay();

  overlay_->ActivateDisconnectButtonForTesting(
      NSMakePoint(NSMidX(narrow_frame), NSMidY(narrow_frame)));

  PrivacyOverlayBackdropView* backdrop_view =
      base::apple::ObjCCastStrict<PrivacyOverlayBackdropView>(
          overlay_->backdrop_windows_for_testing().firstObject.contentView);
  ASSERT_NE(backdrop_view, nil);
  NSRect sharing_rect =
      [backdrop_view contentLayoutForBounds:backdrop_view.bounds].sharing_rect;
  ASSERT_GT(NSHeight(sharing_rect), baseline_sharing_height);
  CGFloat sharing_bottom_in_cocoa = NSMaxY(narrow_frame) - NSMaxY(sharing_rect);

  NSRect button_frame = overlay_->button_window_for_testing().frame;
  EXPECT_LT(NSMaxY(button_frame), baseline_button_max_y);
  EXPECT_NEAR(NSMaxY(button_frame), sharing_bottom_in_cocoa - kVerticalMargin,
              1.0);
  EXPECT_GE(NSMinY(button_frame), NSMinY(narrow_frame) + kVerticalMargin);

  // On an extremely short display where wrapped text extends past the bottom,
  // `max_flipped_button_top` wins so the button clamps to `kVerticalMargin`
  // above the bottom edge (overlapping the wrapped text to stay on-screen).
  const NSRect short_frame = NSMakeRect(0.0, 0.0, 500.0, 240.0);
  frames = {short_frame};
  overlay_->ActivateDisconnectButtonForTesting(
      NSMakePoint(NSMidX(short_frame), NSMidY(short_frame)));
  NSRect clamped_frame = overlay_->button_window_for_testing().frame;
  EXPECT_DOUBLE_EQ(NSMinY(clamped_frame), kVerticalMargin);
  NSRect short_sharing_rect =
      [backdrop_view
          contentLayoutForBounds:NSMakeRect(0.0, 0.0, NSWidth(short_frame),
                                            NSHeight(short_frame))]
          .sharing_rect;
  CGFloat short_sharing_bottom_in_cocoa =
      NSMaxY(short_frame) - NSMaxY(short_sharing_rect);
  EXPECT_GT(NSMaxY(clamped_frame), short_sharing_bottom_in_cocoa);
}

TEST_F(PrivacyOverlayMacTest,
       PositionsButtonOnTargetDisplayIncludingTopEdgeAndNearestFallback) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  const NSRect kRightGapFrame = NSMakeRect(1600.0, -120.0, 1920.0, 1080.0);
  // Touching vertical neighbors sharing `y == 900` and `y == 0` with
  // `kPrimaryFrame`, offset horizontally so `NSMidX` distinguishes displays.
  const NSRect kUpperFrame = NSMakeRect(200.0, 900.0, 1920.0, 1080.0);
  const NSRect kBelowFrame = NSMakeRect(200.0, -900.0, 1920.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame, kRightGapFrame, kUpperFrame, kBelowFrame]() {
            return std::vector<NSRect>{kPrimaryFrame, kRightGapFrame,
                                       kUpperFrame, kBelowFrame};
          }));

  StartOverlay();
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);

  // 1. Interior point on `kRightGapFrame` centers the button there and records
  // global Cocoa coordinates.
  overlay_->ActivateDisconnectButtonForTesting(
      NSMakePoint(NSMidX(kRightGapFrame), NSMidY(kRightGapFrame)));
  NSRect button_frame = button_window.frame;
  EXPECT_NEAR(NSMidX(button_frame), NSMidX(kRightGapFrame), 1.0);
  EXPECT_GE(NSMinY(button_frame), NSMinY(kRightGapFrame) + kVerticalMargin);
  EXPECT_LE(NSMaxY(button_frame), NSMaxY(kRightGapFrame) - kVerticalMargin);
  EXPECT_EQ(overlay_->expected_x(),
            static_cast<int>(std::lround(NSMinX(button_frame))));
  EXPECT_EQ(overlay_->expected_y(),
            static_cast<int>(std::lround(NSMinY(button_frame))));

  // 2. Shared boundary `y == 900` (`NSMaxY(kPrimaryFrame) ==
  // NSMinY(kUpperFrame)`): start on `kUpperFrame`, then activate at `y == 900`.
  // `NSMouseInRect(..., NO)` selects `kPrimaryFrame` (whereas `NSPointInRect`
  // would select `kUpperFrame`).
  overlay_->ActivateDisconnectButtonForTesting(
      NSMakePoint(NSMidX(kUpperFrame), NSMidY(kUpperFrame)));
  ASSERT_NEAR(NSMidX(button_window.frame), NSMidX(kUpperFrame), 1.0);

  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 900.0));
  EXPECT_NEAR(NSMidX(button_window.frame), NSMidX(kPrimaryFrame), 1.0);
  EXPECT_LE(NSMaxY(button_window.frame),
            NSMaxY(kPrimaryFrame) - kVerticalMargin);

  // 3. Shared boundary `y == 0` (`NSMaxY(kBelowFrame) ==
  // NSMinY(kPrimaryFrame)`): `NSMouseInRect(..., NO)` rejects `kPrimaryFrame`
  // (`y > NSMinY` is false) and selects the secondary `kBelowFrame` (`y <=
  // NSMaxY` is true), whereas `NSPointInRect` would match `kPrimaryFrame`.
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 0.0));
  EXPECT_NEAR(NSMidX(button_window.frame), NSMidX(kBelowFrame), 1.0);
  EXPECT_LE(NSMaxY(button_window.frame), NSMaxY(kBelowFrame) - kVerticalMargin);

  // 4. Points in the inter-display gap `[1440, 1600)` select the nearest
  // display (`1460` -> `kPrimaryFrame`, `1580` -> `kRightGapFrame`), and a far
  // off-screen point (`4000, -100`) selects `kRightGapFrame`.
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(1460.0, 450.0));
  EXPECT_NEAR(NSMidX(button_window.frame), NSMidX(kPrimaryFrame), 1.0);

  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(1580.0, 450.0));
  EXPECT_NEAR(NSMidX(button_window.frame), NSMidX(kRightGapFrame), 1.0);

  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(4000.0, -100.0));
  EXPECT_NEAR(NSMidX(button_window.frame), NSMidX(kRightGapFrame), 1.0);
}

TEST_F(PrivacyOverlayMacTest,
       LocalMouseMovementRevealsButtonAndAutoHidesAfterTimeout) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  // Cocoa `(400, 500)` on a `1440 x 900` primary display corresponds to Quartz
  // `(400, 400)`.
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));

  StartOverlay();

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.isVisible);

  SimulatePointerMove(webrtc::DesktopVector(425, 425));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_FALSE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 1.0);

  // Move again after 5s to reset the 10s auto-hide timer.
  task_environment_.FastForwardBy(base::Seconds(5));
  SimulatePointerMove(webrtc::DesktopVector(450, 450));
  task_environment_.FastForwardBy(base::Seconds(6));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);

  // Advance the remaining 4s of the 10s timeout.
  task_environment_.FastForwardBy(base::Seconds(4));
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.isVisible);
  EXPECT_TRUE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 0.0);
}

TEST_F(PrivacyOverlayMacTest,
       LocalMouseMovementMigratesButtonAcrossVerticallyStackedDisplays) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  // Upper display above primary (`Cocoa y in [900, 1980)` <-> negative Quartz
  // `y in [-1080, 0)`), and lower display below primary (`Cocoa y in [-900, 0)`
  // <-> Quartz `y in [900, 1800)`), offset horizontally so `NSMidX` uniquely
  // identifies each display.
  const NSRect kUpperFrame = NSMakeRect(200.0, 900.0, 1920.0, 1080.0);
  const NSRect kLowerFrame = NSMakeRect(400.0, -900.0, 1600.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([kPrimaryFrame, kUpperFrame, kLowerFrame]() {
        return std::vector<NSRect>{kPrimaryFrame, kUpperFrame, kLowerFrame};
      }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(720.0, 450.0); }));

  int button_exclusion_calls = 0;
  auto reset_applier = PrivacyOverlayMac::SetCaptureExclusionApplierForTesting(
      base::BindLambdaForTesting(
          [&button_exclusion_calls](NSWindow* window, NSSize /*size*/) {
            if ([window isKindOfClass:[PrivacyOverlayButtonWindow class]]) {
              ++button_exclusion_calls;
            }
            return true;
          }));

  StartOverlay();
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(overlay_->is_button_hidden_for_testing());
  const int baseline_exclusion_calls = button_exclusion_calls;

  // 1. Move to negative Quartz Y `(1160, -540)` -> Cocoa `(1160, 1440)` on
  // `kUpperFrame`.
  SimulatePointerMove(webrtc::DesktopVector(1160, -540));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_NEAR(NSMidX(button_window.frame), NSMidX(kUpperFrame), 1.0);
  EXPECT_GE(NSMinY(button_window.frame), NSMinY(kUpperFrame));
  EXPECT_LE(NSMaxY(button_window.frame), NSMaxY(kUpperFrame));
  EXPECT_EQ(button_exclusion_calls, baseline_exclusion_calls + 1);

  // 2. Subsequent local pointer movement on the same display (`kUpperFrame`)
  // keeps the button visible and skips redundant repositioning / capture
  // exclusion work.
  SimulatePointerMove(webrtc::DesktopVector(1200, -500));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_NEAR(NSMidX(button_window.frame), NSMidX(kUpperFrame), 1.0);
  EXPECT_EQ(button_exclusion_calls, baseline_exclusion_calls + 1);

  // 3. Move to Quartz Y >= primary height `(1200, 1350)` -> Cocoa
  // `(1200, -450)` on `kLowerFrame`.
  SimulatePointerMove(webrtc::DesktopVector(1200, 1350));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_NEAR(NSMidX(button_window.frame), NSMidX(kLowerFrame), 1.0);
  EXPECT_GE(NSMinY(button_window.frame), NSMinY(kLowerFrame));
  EXPECT_LE(NSMaxY(button_window.frame), NSMaxY(kLowerFrame));
  EXPECT_EQ(button_exclusion_calls, baseline_exclusion_calls + 2);

  // 4. Move back onto `kPrimaryFrame` at Quartz `(720, 450)` -> Cocoa
  // `(720, 450)`.
  SimulatePointerMove(webrtc::DesktopVector(720, 450));
  EXPECT_NEAR(NSMidX(button_window.frame), NSMidX(kPrimaryFrame), 1.0);
  EXPECT_GE(NSMinY(button_window.frame), NSMinY(kPrimaryFrame));
  EXPECT_LE(NSMaxY(button_window.frame), NSMaxY(kPrimaryFrame));
  EXPECT_EQ(button_exclusion_calls, baseline_exclusion_calls + 3);
}

TEST_F(PrivacyOverlayMacTest, SubThresholdMouseJitterDoesNotRevealButton) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  // Initial Cocoa `(400, 500)` -> Quartz `(400, 400)`.
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));

  StartOverlay();
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);

  // Sub-threshold moves (`<= 2pt` per axis, including diagonal `(2, 2)`) must
  // not reveal the button or update `mouse_position_`.
  SimulatePointerMove(webrtc::DesktopVector(400, 400),
                      ui::EventType::kMouseMoved);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.isVisible);

  SimulatePointerMove(webrtc::DesktopVector(402, 402),
                      ui::EventType::kMouseMoved);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.isVisible);

  SimulatePointerMove(webrtc::DesktopVector(398, 398),
                      ui::EventType::kMouseMoved);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.isVisible);

  // Cumulative sub-threshold moves (`(400, 400)` -> `(402, 402)` ->
  // `(403, 402)`) reach +3pt from the last revealed baseline `(400, 400)` and
  // reveal the button.
  SimulatePointerMove(webrtc::DesktopVector(402, 402),
                      ui::EventType::kMouseMoved);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  SimulatePointerMove(webrtc::DesktopVector(403, 402),
                      ui::EventType::kMouseMoved);
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);

  // Auto-hide (`mouse_position_` is now `(403, 402)`), then verify the direct
  // +3pt boundary check (`(403, 405)`).
  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_TRUE(overlay_->is_button_hidden_for_testing());
  SimulatePointerMove(webrtc::DesktopVector(403, 405),
                      ui::EventType::kMouseMoved);
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);

  // Auto-hide (`mouse_position_` is now `(403, 405)`), then verify a stationary
  // sub-threshold `kMousePressed` click still reveals the button.
  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_TRUE(overlay_->is_button_hidden_for_testing());
  SimulatePointerMove(webrtc::DesktopVector(403, 405),
                      ui::EventType::kMousePressed);
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
}

TEST_F(PrivacyOverlayMacTest,
       LocalKeyPressRevealsButtonAndAutoHidesAfterTimeout) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));

  StartOverlay();

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());

  SimulateKeyPress(0x070029);
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_FALSE(button_window.ignoresMouseEvents);

  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.isVisible);
  EXPECT_TRUE(button_window.ignoresMouseEvents);
}

TEST_F(PrivacyOverlayMacTest,
       InputMonitorErrorPermanentlyRevealsDisconnectButton) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));

  // 1. Error while the button is still in its initial hidden state reveals it
  // permanently.
  StartOverlay();

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());

  SimulateError();
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_FALSE(button_window.ignoresMouseEvents);

  task_environment_.FastForwardBy(base::Seconds(60));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);

  // 2. Error after local input has already revealed the button cancels the
  // pending 10s auto-hide timer and keeps the button permanently visible.
  DestroyOverlay();
  StartOverlay();
  button_window = overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);

  SimulateKeyPress(0x070029);
  ASSERT_FALSE(overlay_->is_button_hidden_for_testing());
  ASSERT_TRUE(button_window.isVisible);

  task_environment_.FastForwardBy(base::Seconds(4));
  SimulateError();
  task_environment_.FastForwardBy(base::Seconds(60));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_FALSE(button_window.ignoresMouseEvents);
}

TEST_F(PrivacyOverlayMacTest,
       SynchronousErrorDuringStartMonitoringDefersDestructionAndRevealsButton) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));

  synchronous_error_monitor_destroyed_ = false;
  overlay_ = std::make_unique<PrivacyOverlayMac>(
      std::make_unique<SynchronousErrorLocalInputMonitor>(
          &synchronous_error_monitor_destroyed_));
  overlay_->Start(weak_factory_.GetWeakPtr());

  // `DeleteSoon` keeps the monitor alive until the current task unwinds, while
  // `StopAutoHideBehavior()` has already revealed the Disconnect button.
  EXPECT_FALSE(synchronous_error_monitor_destroyed_);
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);

  task_environment_.RunUntilIdle();
  EXPECT_TRUE(synchronous_error_monitor_destroyed_);

  task_environment_.FastForwardBy(base::Seconds(60));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
}

TEST_F(PrivacyOverlayMacTest,
       NullInputMonitorStartsWithDisconnectButtonPermanentlyVisible) {
  overlay_ = std::make_unique<PrivacyOverlayMac>(nullptr);
  overlay_->Start(weak_factory_.GetWeakPtr());

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_FALSE(button_window.ignoresMouseEvents);

  task_environment_.FastForwardBy(base::Seconds(60));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
}

// `CGEventCreateMouseEvent` and `CGEventCreateScrollWheelEvent` stamp
// `kCGEventSourceUnixProcessID` with `getpid()`, matching events synthesized by
// `InputInjectorMac`.
NSEvent* CreateRemoteInjectedPointerEvent(CGEventType type) {
  base::apple::ScopedCFTypeRef<CGEventRef> cg_event;
  if (type == kCGEventScrollWheel) {
    cg_event.reset(CGEventCreateScrollWheelEvent(
        nullptr, kCGScrollEventUnitPixel, /*wheelCount=*/1, 5));
  } else {
    cg_event.reset(CGEventCreateMouseEvent(nullptr, type, CGPointMake(10, 10),
                                           kCGMouseButtonLeft));
  }
  EXPECT_TRUE(cg_event);
  EXPECT_EQ(
      CGEventGetIntegerValueField(cg_event.get(), kCGEventSourceUnixProcessID),
      static_cast<int64_t>(getpid()));
  return [NSEvent eventWithCGEvent:cg_event.get()];
}

TEST_F(PrivacyOverlayMacTest,
       RemoteMovesAndKeysDoNotAffectVisibleDisconnectButton) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));

  StartOverlay();
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(button_window.isVisible);
  ASSERT_FALSE(button_window.ignoresMouseEvents);
  ASSERT_DOUBLE_EQ(button_window.alphaValue, 1.0);

  // Remote moves and key events must not re-post, hide the button, make it
  // click-through, or arm the restore timer.
  [button_window
      sendEvent:CreateRemoteInjectedPointerEvent(kCGEventMouseMoved)];
  base::apple::ScopedCFTypeRef<CGEventRef> cg_key(
      CGEventCreateKeyboardEvent(nullptr, /*virtualKey=*/0, /*keyDown=*/true));
  ASSERT_TRUE(cg_key);
  [button_window sendEvent:[NSEvent eventWithCGEvent:cg_key.get()]];

  EXPECT_TRUE(reposted_events_.empty());
  EXPECT_FALSE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 1.0);
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(
      overlay_->is_click_targeting_restore_timer_running_for_testing());
}

TEST_F(PrivacyOverlayMacTest,
       RemotePointerEventsHideAndPassThroughAutoHidingDisconnectButton) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));

  StartOverlay();
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(button_window.isVisible);
  ASSERT_FALSE(button_window.ignoresMouseEvents);

  EXPECT_CALL(client_session_control_, DisconnectSession(_, _, _)).Times(0);

  // 1. A remote mouse-down hides the auto-hiding button while click-through so
  // a visible button can never pass a local click through, and synchronously
  // re-posts the event with cleared routing fields ahead of any queued
  // `InputInjectorMac` UI tasks.
  base::apple::ScopedCFTypeRef<CGEventRef> cg_down(CGEventCreateMouseEvent(
      nullptr, kCGEventLeftMouseDown, CGPointMake(10, 10), kCGMouseButtonLeft));
  ASSERT_TRUE(cg_down);
  CGEventSetIntegerValueField(cg_down.get(), kCGEventTargetUnixProcessID, 123);
  CGEventSetIntegerValueField(cg_down.get(), kCGEventTargetProcessSerialNumber,
                              456);
  CGEventSetIntegerValueField(cg_down.get(),
                              kCGMouseEventWindowUnderMousePointer, 789);
  CGEventSetIntegerValueField(
      cg_down.get(), kCGMouseEventWindowUnderMousePointerThatCanHandleThisEvent,
      789);
  NSEvent* ns_down = [NSEvent eventWithCGEvent:cg_down.get()];
  ASSERT_NE(ns_down, nil);
  ASSERT_NE(ns_down.CGEvent, nullptr);
  ASSERT_NE(
      CGEventGetIntegerValueField(ns_down.CGEvent, kCGEventTargetUnixProcessID),
      0);
  ASSERT_NE(CGEventGetIntegerValueField(ns_down.CGEvent,
                                        kCGEventTargetProcessSerialNumber),
            0);
  ASSERT_NE(CGEventGetIntegerValueField(ns_down.CGEvent,
                                        kCGMouseEventWindowUnderMousePointer),
            0);
  ASSERT_NE(CGEventGetIntegerValueField(
                ns_down.CGEvent,
                kCGMouseEventWindowUnderMousePointerThatCanHandleThisEvent),
            0);

  std::vector<CGEventType> posted_order;
  bool ignores_mouse_at_repost = false;
  bool hidden_at_repost = false;
  {
    auto observe_repost =
        PrivacyOverlayMac::SetRemotePointerEventReposterForTesting(
            base::BindLambdaForTesting([&](CGEventRef event) {
              ignores_mouse_at_repost = button_window.ignoresMouseEvents;
              hidden_at_repost = overlay_->is_button_hidden_for_testing() &&
                                 !button_window.isVisible;
              posted_order.push_back(CGEventGetType(event));
              reposted_events_.emplace_back(event, base::scoped_policy::RETAIN);
            }));

    // Simulate a follow-up `MouseUp` already queued by `InputInjectorMac` on
    // the UI task runner before `-sendEvent:` handles `MouseDown`. Synchronous
    // re-posting ensures `MouseDown` is posted before the queued `MouseUp`.
    base::RunLoop queued_up_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          posted_order.push_back(kCGEventLeftMouseUp);
          queued_up_loop.Quit();
        }));

    [button_window sendEvent:ns_down];
    ASSERT_EQ(reposted_events_.size(), 1u);
    EXPECT_TRUE(ignores_mouse_at_repost);
    EXPECT_TRUE(hidden_at_repost);
    queued_up_loop.Run();
  }
  ASSERT_EQ(posted_order.size(), 2u);
  EXPECT_EQ(posted_order[0], kCGEventLeftMouseDown);
  EXPECT_EQ(posted_order[1], kCGEventLeftMouseUp);

  EXPECT_TRUE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 0.0);
  EXPECT_FALSE(button_window.isVisible);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(
      overlay_->is_click_targeting_restore_timer_running_for_testing());
  CGEventRef reposted_down = reposted_events_[0].get();
  EXPECT_EQ(CGEventGetType(reposted_down), kCGEventLeftMouseDown);
  EXPECT_EQ(
      CGEventGetIntegerValueField(reposted_down, kCGEventSourceUnixProcessID),
      static_cast<int64_t>(getpid()));
  EXPECT_NE(CGEventGetIntegerValueField(reposted_down, kCGEventSourceUserData),
            0);
  EXPECT_EQ(
      CGEventGetIntegerValueField(reposted_down, kCGEventTargetUnixProcessID),
      0);
  EXPECT_EQ(CGEventGetIntegerValueField(reposted_down,
                                        kCGEventTargetProcessSerialNumber),
            0);
  EXPECT_EQ(CGEventGetIntegerValueField(reposted_down,
                                        kCGMouseEventWindowUnderMousePointer),
            0);
  EXPECT_EQ(CGEventGetIntegerValueField(
                reposted_down,
                kCGMouseEventWindowUnderMousePointerThatCanHandleThisEvent),
            0);

  // 2. Following drag, mouse-up, and scroll events are re-posted in FIFO order.
  [button_window
      sendEvent:CreateRemoteInjectedPointerEvent(kCGEventLeftMouseDragged)];
  [button_window
      sendEvent:CreateRemoteInjectedPointerEvent(kCGEventLeftMouseUp)];
  [button_window
      sendEvent:CreateRemoteInjectedPointerEvent(kCGEventScrollWheel)];
  ASSERT_EQ(reposted_events_.size(), 4u);
  EXPECT_EQ(CGEventGetType(reposted_events_[1].get()),
            kCGEventLeftMouseDragged);
  EXPECT_EQ(CGEventGetType(reposted_events_[2].get()), kCGEventLeftMouseUp);
  EXPECT_EQ(CGEventGetType(reposted_events_[3].get()), kCGEventScrollWheel);

  // 3. While auto-hide is enabled, the restore timer is not armed; the button
  // stays hidden past the restore delay until local input arrives.
  task_environment_.FastForwardBy(base::Milliseconds(600));
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.ignoresMouseEvents);

  // 4. Even a stationary local click (no cursor movement) reveals the button
  // with click targeting restored.
  SimulatePointerMove(webrtc::DesktopVector(400, 400),
                      ui::EventType::kMousePressed);
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 1.0);
  EXPECT_TRUE(button_window.isVisible);

  // 5. A re-posted copy routed back to the button is dropped: it is not
  // re-posted and does not hide or make the button click-through again.
  [button_window sendEvent:[NSEvent eventWithCGEvent:reposted_down]];
  EXPECT_EQ(reposted_events_.size(), 4u);
  EXPECT_FALSE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 1.0);
  EXPECT_TRUE(button_window.isVisible);

  // 6. Auto-hide still applies; a later reveal is clickable.
  task_environment_.FastForwardBy(base::Seconds(11));
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  SimulateKeyPress(0x070029);
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 1.0);
  EXPECT_FALSE(button_window.ignoresMouseEvents);
}

TEST_F(
    PrivacyOverlayMacTest,
    RemotePassThroughRestoresVisibilityAndClickTargetingWithoutInputMonitor) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));

  StartOverlay();
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  // Local input monitoring failed: the button is kept ordered in and no local
  // input will be reported.
  SimulateError();
  ASSERT_TRUE(button_window.isVisible);
  ASSERT_DOUBLE_EQ(button_window.alphaValue, 1.0);
  ASSERT_FALSE(button_window.ignoresMouseEvents);

  // Remote mouse moves must not hide the button or arm the restore timer.
  [button_window
      sendEvent:CreateRemoteInjectedPointerEvent(kCGEventMouseMoved)];
  EXPECT_FALSE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 1.0);
  EXPECT_FALSE(
      overlay_->is_click_targeting_restore_timer_running_for_testing());

  // Remote click hides visually while click-through and arms a bounded restore.
  // Verify `ignoresMouseEvents` and `alphaValue` are already updated when the
  // event is re-posted.
  bool click_through_at_repost = false;
  {
    auto observe_repost =
        PrivacyOverlayMac::SetRemotePointerEventReposterForTesting(
            base::BindLambdaForTesting([&](CGEventRef event) {
              click_through_at_repost = button_window.ignoresMouseEvents &&
                                        button_window.alphaValue == 0.0;
              reposted_events_.emplace_back(event, base::scoped_policy::RETAIN);
            }));
    [button_window
        sendEvent:CreateRemoteInjectedPointerEvent(kCGEventLeftMouseDown)];
  }
  EXPECT_TRUE(click_through_at_repost);
  EXPECT_TRUE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 0.0);
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_TRUE(overlay_->is_click_targeting_restore_timer_running_for_testing());
  task_environment_.FastForwardBy(base::Milliseconds(499));
  EXPECT_TRUE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 0.0);

  // Further remote clicks must not restart the timer and starve restoration.
  [button_window
      sendEvent:CreateRemoteInjectedPointerEvent(kCGEventLeftMouseUp)];
  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_FALSE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 1.0);
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_FALSE(
      overlay_->is_click_targeting_restore_timer_running_for_testing());
  EXPECT_EQ(reposted_events_.size(), 2u);
}

TEST_F(
    PrivacyOverlayMacTest,
    RemotePassThroughKeepsButtonOrderedInForVoiceOverAndRestoresOnLocalInput) {
  std::vector<NSRect> screen_frames{NSMakeRect(0.0, 0.0, 1440.0, 900.0)};
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([&screen_frames]() { return screen_frames; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));
  auto reset_voice_over =
      PrivacyOverlayMac::SetVoiceOverStatusProviderForTesting(
          base::BindRepeating([]() { return true; }));

  StartOverlay();
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(button_window.isVisible);
  ASSERT_DOUBLE_EQ(button_window.alphaValue, 1.0);
  ASSERT_FALSE(button_window.ignoresMouseEvents);

  // While VoiceOver is running, remote pass-through hides visually while
  // keeping the window ordered in for the accessibility tree.
  [button_window
      sendEvent:CreateRemoteInjectedPointerEvent(kCGEventLeftMouseDown)];
  EXPECT_TRUE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 0.0);
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(overlay_->is_click_targeting_restore_timer_running_for_testing());

  // Local input restores visibility and click targeting immediately.
  SimulateKeyPress(0x070029);
  EXPECT_FALSE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 1.0);
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_FALSE(
      overlay_->is_click_targeting_restore_timer_running_for_testing());

  // Local input restores click targeting even when screen frames are briefly
  // empty during a display transition.
  [button_window
      sendEvent:CreateRemoteInjectedPointerEvent(kCGEventLeftMouseDown)];
  ASSERT_TRUE(button_window.ignoresMouseEvents);
  ASSERT_DOUBLE_EQ(button_window.alphaValue, 0.0);
  ASSERT_TRUE(overlay_->is_click_targeting_restore_timer_running_for_testing());
  screen_frames.clear();
  SimulateKeyPress(0x070029);
  EXPECT_FALSE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 1.0);
  EXPECT_FALSE(
      overlay_->is_click_targeting_restore_timer_running_for_testing());
}

TEST_F(PrivacyOverlayMacTest,
       RemotePassThroughDoesNotRestoreClickTargetingAfterDisconnectRequest) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));

  StartOverlay();
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  SimulateError();
  ASSERT_TRUE(button_window.isVisible);

  // Request the disconnect. Before the deferred disconnect callback runs, a
  // remote pass-through arms `click_targeting_restore_timer_`; running
  // `OnDisconnectButtonClicked()` must stop that timer so it cannot restore
  // click targeting during session teardown.
  base::RunLoop disconnect_run_loop;
  EXPECT_CALL(client_session_control_, DisconnectSession(_, _, _))
      .WillOnce([&disconnect_run_loop]() { disconnect_run_loop.Quit(); });
  [button_window.disconnectButton performClick:nil];
  [button_window
      sendEvent:CreateRemoteInjectedPointerEvent(kCGEventLeftMouseDown)];
  ASSERT_TRUE(overlay_->is_click_targeting_restore_timer_running_for_testing());
  ASSERT_EQ(reposted_events_.size(), 1u);
  disconnect_run_loop.Run();
  ASSERT_EQ(overlay_->button_window_for_testing(), button_window);
  ASSERT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(
      overlay_->is_click_targeting_restore_timer_running_for_testing());

  // A remote pointer event that reaches the window after disconnect must not
  // re-post, arm the restore timer, or make the hidden button clickable again.
  [button_window
      sendEvent:CreateRemoteInjectedPointerEvent(kCGEventLeftMouseDown)];
  EXPECT_EQ(reposted_events_.size(), 1u);
  EXPECT_FALSE(
      overlay_->is_click_targeting_restore_timer_running_for_testing());
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(button_window.ignoresMouseEvents);
  EXPECT_DOUBLE_EQ(button_window.alphaValue, 0.0);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_EQ(reposted_events_.size(), 1u);

  // Destroying the overlay also prevents a late remote pointer event sent to a
  // retained button window from being re-posted.
  DestroyOverlay();
  [button_window
      sendEvent:CreateRemoteInjectedPointerEvent(kCGEventLeftMouseDown)];
  EXPECT_EQ(reposted_events_.size(), 1u);
}

TEST_F(PrivacyOverlayMacTest,
       RemotePassThroughDoesNotRepostAfterEndOverlayWhileAlive) {
  std::vector<NSRect> screens{NSMakeRect(0.0, 0.0, 1440.0, 900.0)};
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([&screens]() { return screens; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));

  StartOverlay();
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);

  // Trigger `EndOverlay()` without setting `is_awaiting_session_teardown_` or
  // destroying `overlay_` (simulating backdrop update failure on empty
  // screens).
  EXPECT_CALL(
      client_session_control_,
      DisconnectSession(protocol::ErrorCode::HOST_CONFIGURATION_ERROR, _, _))
      .Times(1);
  screens.clear();
  overlay_->OnScreenParametersChanged();
  ASSERT_EQ(overlay_->button_window_for_testing(), nil);

  // A late remote pointer event sent to the retained button window must be
  // dropped by the `is_ending_ || !button_window_` guard without re-posting.
  [button_window
      sendEvent:CreateRemoteInjectedPointerEvent(kCGEventLeftMouseDown)];
  EXPECT_TRUE(reposted_events_.empty());
}

TEST_F(PrivacyOverlayMacTest,
       VoiceOverRunningAtStartKeepsDisconnectButtonVisible) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));
  auto reset_voice_over =
      PrivacyOverlayMac::SetVoiceOverStatusProviderForTesting(
          base::BindRepeating([]() { return true; }));

  StartOverlay();
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_FALSE(button_window.ignoresMouseEvents);

  task_environment_.FastForwardBy(base::Seconds(60));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);

  // Local input does not re-arm auto-hide while VoiceOver is running.
  SimulateKeyPress(0x070029);
  task_environment_.FastForwardBy(base::Seconds(60));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
}

TEST_F(PrivacyOverlayMacTest, VoiceOverStatusChangesPauseAndResumeAutoHide) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));
  bool voice_over_running = false;
  auto reset_voice_over =
      PrivacyOverlayMac::SetVoiceOverStatusProviderForTesting(
          base::BindLambdaForTesting(
              [&voice_over_running]() { return voice_over_running; }));
  NSMutableArray<NSString*>* announcements = [NSMutableArray array];
  auto reset_announcements =
      PrivacyOverlayMac::SetAccessibilityAnnouncementObserverForTesting(
          base::BindLambdaForTesting([announcements](NSString* announcement) {
            [announcements addObject:announcement];
          }));
  int layout_change_count = 0;
  auto reset_layout_changes =
      PrivacyOverlayMac::SetAccessibilityLayoutChangedObserverForTesting(
          base::BindLambdaForTesting(
              [&layout_change_count]() { ++layout_change_count; }));

  StartOverlay();
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  ASSERT_EQ(announcements.count, 1u);
  EXPECT_EQ(layout_change_count, 0);
  [announcements removeAllObjects];

  // 0. A redundant `false -> false` notification while hidden must not reveal
  // the button or post an announcement.
  overlay_->OnVoiceOverStatusChanged();
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.isVisible);
  EXPECT_EQ(announcements.count, 0u);
  EXPECT_EQ(layout_change_count, 0);

  // 1. VoiceOver starting while the button is hidden reveals it and announces
  // the Disconnect button.
  voice_over_running = true;
  overlay_->OnVoiceOverStatusChanged();
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
  ASSERT_EQ(announcements.count, 1u);
  EXPECT_NSEQ(announcements[0], button_window.disconnectButton.title);
  EXPECT_EQ(layout_change_count, 1);
  task_environment_.FastForwardBy(base::Seconds(60));
  EXPECT_TRUE(button_window.isVisible);

  // 2. VoiceOver stopping re-arms auto-hide without announcing.
  voice_over_running = false;
  overlay_->OnVoiceOverStatusChanged();
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_EQ(announcements.count, 1u);
  EXPECT_EQ(layout_change_count, 1);
  task_environment_.FastForwardBy(base::Seconds(11));
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.isVisible);

  // 3. VoiceOver starting while a reveal is pending cancels the auto-hide
  // timer and announces the Disconnect button.
  SimulateKeyPress(0x070029);
  ASSERT_TRUE(button_window.isVisible);
  EXPECT_EQ(layout_change_count, 2);
  task_environment_.FastForwardBy(base::Seconds(4));
  voice_over_running = true;
  overlay_->OnVoiceOverStatusChanged();
  EXPECT_EQ(announcements.count, 2u);
  EXPECT_EQ(layout_change_count, 3);
  task_environment_.FastForwardBy(base::Seconds(60));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);

  // 4. A redundant `true -> true` notification does not change state or
  // announce again.
  overlay_->OnVoiceOverStatusChanged();
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_EQ(announcements.count, 2u);
  EXPECT_EQ(layout_change_count, 3);

  // 5. VoiceOver starting while awaiting session teardown does not reveal the
  // button again or announce it.
  voice_over_running = false;
  overlay_->OnVoiceOverStatusChanged();
  ASSERT_TRUE(button_window.isVisible);
  base::RunLoop disconnect_loop;
  EXPECT_CALL(client_session_control_, DisconnectSession(_, _, _))
      .WillOnce([&] { disconnect_loop.Quit(); });
  [button_window.disconnectButton performClick:nil];
  disconnect_loop.Run();
  ASSERT_TRUE(overlay_->is_button_hidden_for_testing());
  voice_over_running = true;
  overlay_->OnVoiceOverStatusChanged();
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.isVisible);
  EXPECT_EQ(announcements.count, 2u);
  EXPECT_EQ(layout_change_count, 3);
}

TEST_F(PrivacyOverlayMacTest,
       VoiceOverKvoObserverForwardsMainAndBackgroundThreadChanges) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));
  bool voice_over_running = false;
  auto reset_voice_over =
      PrivacyOverlayMac::SetVoiceOverStatusProviderForTesting(
          base::BindLambdaForTesting(
              [&voice_over_running]() { return voice_over_running; }));
  FakeVoiceOverKvoTarget* kvo_target = [[FakeVoiceOverKvoTarget alloc] init];
  auto reset_kvo_target =
      PrivacyOverlayMac::SetVoiceOverObservationTargetForTesting(kvo_target);

  StartOverlay();
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_NE(kvo_target.observationInfo, nullptr);

  // Main-thread KVO notification updates the overlay synchronously.
  voice_over_running = true;
  kvo_target.voiceOverEnabled = YES;
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);

  // Turn VoiceOver off on the main thread and let auto-hide re-hide the button.
  voice_over_running = false;
  kvo_target.voiceOverEnabled = NO;
  task_environment_.FastForwardBy(base::Seconds(11));
  ASSERT_TRUE(overlay_->is_button_hidden_for_testing());
  ASSERT_FALSE(button_window.isVisible);

  // Off-main-thread KVO notification hops asynchronously to the main queue
  // without mutating the process-wide `NSWorkspace.sharedWorkspace` singleton.
  voice_over_running = true;
  dispatch_group_t group = dispatch_group_create();
  dispatch_group_async(
      group, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        kvo_target.voiceOverEnabled = YES;
      });
  ASSERT_EQ(dispatch_group_wait(
                group, dispatch_time(DISPATCH_TIME_NOW, 5 * NSEC_PER_SEC)),
            0);
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());

  __block bool main_queue_drained = false;
  dispatch_async(dispatch_get_main_queue(), ^{
    main_queue_drained = true;
  });
  for (int i = 0; i < 500 && !main_queue_drained; ++i) {
    CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01,
                       /*returnAfterSourceHandled=*/true);
  }
  ASSERT_TRUE(main_queue_drained);
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);

  // Destroying the overlay unregisters the KVO observer cleanly.
  DestroyOverlay();
  EXPECT_EQ(kvo_target.observationInfo, nullptr);
  kvo_target.voiceOverEnabled = NO;
}

TEST_F(PrivacyOverlayMacTest,
       VoiceOverEnableWithEmptyScreenFramesRecoversWhenDisplaysReturn) {
  std::vector<NSRect> screens = {NSMakeRect(0.0, 0.0, 1440.0, 900.0)};
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([&screens]() { return screens; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));
  bool voice_over_running = false;
  auto reset_voice_over =
      PrivacyOverlayMac::SetVoiceOverStatusProviderForTesting(
          base::BindLambdaForTesting(
              [&voice_over_running]() { return voice_over_running; }));
  NSMutableArray<NSString*>* announcements = [NSMutableArray array];
  auto reset_announcements =
      PrivacyOverlayMac::SetAccessibilityAnnouncementObserverForTesting(
          base::BindLambdaForTesting([announcements](NSString* announcement) {
            if (announcement) {
              [announcements addObject:announcement];
            }
          }));
  int layout_change_count = 0;
  auto reset_layout_changes =
      PrivacyOverlayMac::SetAccessibilityLayoutChangedObserverForTesting(
          base::BindLambdaForTesting(
              [&layout_change_count]() { ++layout_change_count; }));

  StartOverlay();
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(overlay_->is_button_hidden_for_testing());
  [announcements removeAllObjects];

  // Simulate transiently empty screen frames when VoiceOver turns on:
  // `ActivateDisconnectButtonForQuartzPoint()` returns early leaving the
  // button hidden, so no announcement should be posted.
  screens.clear();
  voice_over_running = true;
  overlay_->OnVoiceOverStatusChanged();

  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.isVisible);
  EXPECT_EQ(announcements.count, 0u);
  EXPECT_EQ(layout_change_count, 0);

  // Once displays return, `OnScreenParametersChanged()` reveals and announces
  // the Disconnect button without arming auto-hide.
  screens = {NSMakeRect(0.0, 0.0, 1440.0, 900.0)};
  overlay_->OnScreenParametersChanged();

  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
  ASSERT_EQ(announcements.count, 1u);
  EXPECT_NSEQ(announcements[0], button_window.disconnectButton.title);
  EXPECT_EQ(layout_change_count, 1);
  task_environment_.FastForwardBy(base::Seconds(60));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
}

TEST_F(PrivacyOverlayMacTest,
       ScreenParametersChangedKeepsHiddenButtonHiddenWhenVoiceOverOff) {
  std::vector<NSRect> screens = {NSMakeRect(0.0, 0.0, 1440.0, 900.0)};
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([&screens]() { return screens; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));
  auto reset_voice_over =
      PrivacyOverlayMac::SetVoiceOverStatusProviderForTesting(
          base::BindLambdaForTesting([]() { return false; }));
  NSMutableArray<NSString*>* announcements = [NSMutableArray array];
  auto reset_announcements =
      PrivacyOverlayMac::SetAccessibilityAnnouncementObserverForTesting(
          base::BindLambdaForTesting([announcements](NSString* announcement) {
            if (announcement) {
              [announcements addObject:announcement];
            }
          }));
  int layout_change_count = 0;
  auto reset_layout_changes =
      PrivacyOverlayMac::SetAccessibilityLayoutChangedObserverForTesting(
          base::BindLambdaForTesting(
              [&layout_change_count]() { ++layout_change_count; }));

  StartOverlay();
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(overlay_->is_button_hidden_for_testing());
  [announcements removeAllObjects];

  // Reconfiguring displays while VoiceOver is off must not reveal or announce
  // a hidden Disconnect button.
  screens = {NSMakeRect(0.0, 0.0, 1920.0, 1080.0)};
  overlay_->OnScreenParametersChanged();

  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(button_window.isVisible);
  EXPECT_EQ(announcements.count, 0u);
  EXPECT_EQ(layout_change_count, 0);
}

TEST_F(PrivacyOverlayMacTest,
       VoiceOverStoppingKeepsButtonVisibleAfterInputMonitorError) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(400.0, 500.0); }));
  bool voice_over_running = true;
  auto reset_voice_over =
      PrivacyOverlayMac::SetVoiceOverStatusProviderForTesting(
          base::BindLambdaForTesting(
              [&voice_over_running]() { return voice_over_running; }));

  StartOverlay();
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  // Both keyboard and mouse monitors share `on_error`; invoking it twice must
  // remain idempotent.
  SimulateError();
  SimulateError();

  voice_over_running = false;
  overlay_->OnVoiceOverStatusChanged();
  task_environment_.FastForwardBy(base::Seconds(60));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
}

TEST_F(PrivacyOverlayMacTest,
       SnapBackRepositionsDisplacedButtonWindowAndResetsAttempts) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(720.0, 450.0); }));

  StartOverlay();
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(overlay_->expected_x().has_value());
  ASSERT_TRUE(overlay_->expected_y().has_value());
  const int expected_x = *overlay_->expected_x();
  const int expected_y = *overlay_->expected_y();
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(), 0);

  // Every external displacement snaps back to `(expected_x, expected_y)`, and
  // the consecutive-attempt counter resets only after the 1 s settle window
  // elapses without further displacement, so unrelated displacements beyond
  // `kMaxRepositionAttempts` (3) over the session still snap back.
  for (int i = 1; i <= DisconnectWindowBase::kMaxRepositionAttempts + 2; ++i) {
    SCOPED_TRACE(i);
    [button_window
        setFrameOrigin:NSMakePoint(expected_x + 50, expected_y + 50)];
    EXPECT_EQ(overlay_->consecutive_reposition_attempts(), 1);
    EXPECT_TRUE(overlay_->is_reposition_settle_timer_running_for_testing());
    EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.x)),
              expected_x);
    EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.y)),
              expected_y);
    task_environment_.FastForwardBy(base::Milliseconds(999));
    EXPECT_EQ(overlay_->consecutive_reposition_attempts(), 1);
    task_environment_.FastForwardBy(base::Milliseconds(1));
    EXPECT_EQ(overlay_->consecutive_reposition_attempts(), 0);
    EXPECT_FALSE(overlay_->is_reposition_settle_timer_running_for_testing());
  }
}

TEST_F(PrivacyOverlayMacTest,
       SnapBackLoopGuardStopsAfterAsyncFightingWindowManager) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(720.0, 450.0); }));

  StartOverlay();
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(overlay_->expected_x().has_value());
  ASSERT_TRUE(overlay_->expected_y().has_value());
  const int expected_x = *overlay_->expected_x();
  const int expected_y = *overlay_->expected_y();

  // Simulate an out-of-process window manager reacting asynchronously over AX /
  // Mach IPC before the 1 s settle delay elapses: each snap-back lands
  // synchronously at `(expected_x, expected_y)`, then the external mover shifts
  // the window away 100 ms later.
  for (int i = 1; i <= DisconnectWindowBase::kMaxRepositionAttempts; ++i) {
    SCOPED_TRACE(i);
    [button_window
        setFrameOrigin:NSMakePoint(expected_x + 50 + i * 10, expected_y + 50)];
    EXPECT_EQ(overlay_->consecutive_reposition_attempts(), i);
    EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.x)),
              expected_x);
    EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.y)),
              expected_y);
    task_environment_.FastForwardBy(base::Milliseconds(100));
  }

  // The next asynchronous displacement cancels the pending settle timer and
  // hits `kMaxRepositionAttempts` without snapping back.
  ASSERT_TRUE(overlay_->is_reposition_settle_timer_running_for_testing());
  [button_window setFrameOrigin:NSMakePoint(expected_x + 120, expected_y + 60)];
  EXPECT_FALSE(overlay_->is_reposition_settle_timer_running_for_testing());
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(),
            DisconnectWindowBase::kMaxRepositionAttempts);
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.x)),
            expected_x + 120);
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.y)),
            expected_y + 60);

  // Advancing past the settle delay must not reset attempts while displaced.
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(),
            DisconnectWindowBase::kMaxRepositionAttempts);
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.x)),
            expected_x + 120);
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.y)),
            expected_y + 60);

  // An external move back to the exact expected origin must not bypass the 1 s
  // settle window by clearing attempts immediately; it arms the settle timer
  // and resets only after 1 s of quiet.
  [button_window setFrameOrigin:NSMakePoint(expected_x, expected_y)];
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(),
            DisconnectWindowBase::kMaxRepositionAttempts);
  EXPECT_TRUE(overlay_->is_reposition_settle_timer_running_for_testing());
  task_environment_.FastForwardBy(base::Milliseconds(999));
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(),
            DisconnectWindowBase::kMaxRepositionAttempts);
  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(), 0);
  EXPECT_FALSE(overlay_->is_reposition_settle_timer_running_for_testing());
}

TEST_F(PrivacyOverlayMacTest, SnapBackLoopGuardStopsAfterFailedSnapBacks) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(720.0, 450.0); }));

  StartOverlay();
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(overlay_->expected_x().has_value());
  ASSERT_TRUE(overlay_->expected_y().has_value());
  const int expected_x = *overlay_->expected_x();
  const int expected_y = *overlay_->expected_y();

  // Simulate an external window manager fighting each snap-back by moving the
  // window away synchronously whenever `setFrameOrigin:` tries to restore
  // `(expected_x, expected_y)`.
  __block int snap_back_attempts_observed = 0;
  __block NSPoint fighting_origin =
      NSMakePoint(expected_x + 50, expected_y + 50);
  id<NSObject> fighting_mover = [NSNotificationCenter.defaultCenter
      addObserverForName:NSWindowDidMoveNotification
                  object:button_window
                   queue:nil
              usingBlock:^(NSNotification*) {
                const NSRect frame = button_window.frame;
                if (static_cast<int>(std::lround(frame.origin.x)) ==
                        expected_x &&
                    static_cast<int>(std::lround(frame.origin.y)) ==
                        expected_y) {
                  ++snap_back_attempts_observed;
                  [button_window setFrameOrigin:fighting_origin];
                }
              }];
  base::ScopedClosureRunner remove_observer(base::BindLambdaForTesting([&] {
    [NSNotificationCenter.defaultCenter removeObserver:fighting_mover];
  }));

  for (int i = 1; i <= DisconnectWindowBase::kMaxRepositionAttempts; ++i) {
    SCOPED_TRACE(i);
    // Use a distinct displaced origin on each iteration so AppKit always posts
    // `NSWindowDidMoveNotification`.
    fighting_origin = NSMakePoint(expected_x + 50 + i * 10, expected_y + 50);
    [button_window setFrameOrigin:fighting_origin];
    EXPECT_EQ(snap_back_attempts_observed, i);
    EXPECT_EQ(overlay_->consecutive_reposition_attempts(), i);
    EXPECT_FALSE(overlay_->is_reposition_settle_timer_running_for_testing());
    EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.x)),
              static_cast<int>(std::lround(fighting_origin.x)));
    EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.y)),
              static_cast<int>(std::lround(fighting_origin.y)));
  }

  // Because the snap-backs failed to land at `(expected_x, expected_y)`, no
  // settle timer was armed and advancing time must not reset the counter.
  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(),
            DisconnectWindowBase::kMaxRepositionAttempts);
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.x)),
            static_cast<int>(std::lround(fighting_origin.x)));
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.y)),
            static_cast<int>(std::lround(fighting_origin.y)));

  // Once `kMaxRepositionAttempts` consecutive snap-backs fail to land, the
  // next displacement must not trigger another snap-back or exceed the limit.
  const NSPoint final_displaced =
      NSMakePoint(expected_x + 120, expected_y + 60);
  [button_window setFrameOrigin:final_displaced];
  EXPECT_EQ(snap_back_attempts_observed,
            DisconnectWindowBase::kMaxRepositionAttempts);
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(),
            DisconnectWindowBase::kMaxRepositionAttempts);
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.x)),
            expected_x + 120);
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.y)),
            expected_y + 60);
}

TEST_F(PrivacyOverlayMacTest, HiddenButtonWindowIgnoresDisplacement) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(720.0, 450.0); }));

  StartOverlay();
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(overlay_->is_button_hidden_for_testing());
  ASSERT_TRUE(overlay_->expected_x().has_value());
  ASSERT_TRUE(overlay_->expected_y().has_value());
  const int expected_x = *overlay_->expected_x();
  const int expected_y = *overlay_->expected_y();

  // Moving the ordered-out window neither snaps it back nor counts as an
  // attempt.
  [button_window setFrameOrigin:NSMakePoint(expected_x + 50, expected_y + 50)];
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(), 0);
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.x)),
            expected_x + 50);

  // Revealing the button repositions it at the expected origin.
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.x)),
            *overlay_->expected_x());
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.y)),
            *overlay_->expected_y());

  // Hiding the button stops any pending settle timer from an earlier snap-back.
  [button_window setFrameOrigin:NSMakePoint(expected_x + 50, expected_y + 50)];
  ASSERT_TRUE(overlay_->is_reposition_settle_timer_running_for_testing());
  [button_window
      sendEvent:CreateRemoteInjectedPointerEvent(kCGEventLeftMouseDown)];
  EXPECT_TRUE(overlay_->is_button_hidden_for_testing());
  EXPECT_FALSE(overlay_->is_reposition_settle_timer_running_for_testing());
}

TEST_F(PrivacyOverlayMacTest, RevealResetsExhaustedRepositionAttempts) {
  const NSRect kPrimaryFrame = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting(
          [kPrimaryFrame]() { return std::vector<NSRect>{kPrimaryFrame}; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(720.0, 450.0); }));

  StartOverlay();
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(overlay_->expected_x().has_value());
  ASSERT_TRUE(overlay_->expected_y().has_value());
  const int expected_x = *overlay_->expected_x();
  const int expected_y = *overlay_->expected_y();

  // Exhaust `kMaxRepositionAttempts` rapidly while visible, then displace once
  // more so the loop guard stops snapping back and cancels the settle timer.
  // Same-display local input while still visible must not reset the counter.
  for (int i = 1; i <= DisconnectWindowBase::kMaxRepositionAttempts; ++i) {
    [button_window
        setFrameOrigin:NSMakePoint(expected_x + 40 + i * 10, expected_y + 40)];
  }
  [button_window setFrameOrigin:NSMakePoint(expected_x + 90, expected_y + 40)];
  ASSERT_EQ(overlay_->consecutive_reposition_attempts(),
            DisconnectWindowBase::kMaxRepositionAttempts);
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(),
            DisconnectWindowBase::kMaxRepositionAttempts);

  // Auto-hiding keeps the exhausted counter until `PositionDisconnectButton()`
  // resets it on reveal (`OnButtonWindowDidMove()` ignores notifications while
  // `is_button_hidden_` is still true during reveal).
  task_environment_.FastForwardBy(base::Seconds(11));
  ASSERT_TRUE(overlay_->is_button_hidden_for_testing());
  ASSERT_EQ(overlay_->consecutive_reposition_attempts(),
            DisconnectWindowBase::kMaxRepositionAttempts);
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(), 0);

  [button_window setFrameOrigin:NSMakePoint(expected_x + 50, expected_y + 50)];
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(), 1);
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.x)),
            expected_x);
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.y)),
            expected_y);

  // Also verify a same-origin hide/reveal (where `applyWindowFrame:` sees
  // `!frameChanged` and skips `setFrame:`): exhaust `kMaxRepositionAttempts`
  // leaving the button at `(expected_x, expected_y)`, hide before the 1 s
  // settle timer fires, and reveal at the same origin.
  for (int i = 2; i <= DisconnectWindowBase::kMaxRepositionAttempts; ++i) {
    [button_window
        setFrameOrigin:NSMakePoint(expected_x + 40 + i * 10, expected_y + 40)];
  }
  ASSERT_EQ(overlay_->consecutive_reposition_attempts(),
            DisconnectWindowBase::kMaxRepositionAttempts);
  ASSERT_EQ(static_cast<int>(std::lround(button_window.frame.origin.x)),
            expected_x);
  ASSERT_EQ(static_cast<int>(std::lround(button_window.frame.origin.y)),
            expected_y);
  [button_window
      sendEvent:CreateRemoteInjectedPointerEvent(kCGEventLeftMouseDown)];
  ASSERT_TRUE(overlay_->is_button_hidden_for_testing());
  ASSERT_FALSE(overlay_->is_reposition_settle_timer_running_for_testing());
  ASSERT_EQ(overlay_->consecutive_reposition_attempts(),
            DisconnectWindowBase::kMaxRepositionAttempts);
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(), 0);
}

TEST_F(PrivacyOverlayMacTest,
       ScreenParametersChangedUpdatesBackdropsRecentersButtonAndResetsGuard) {
  const NSRect kInitialPrimary = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  const NSRect kResizedPrimary = NSMakeRect(0.0, 0.0, 1920.0, 1080.0);
  const NSRect kSecondary = NSMakeRect(1920.0, 0.0, 1280.0, 800.0);
  std::vector<NSRect> frames = {kInitialPrimary};
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([&frames]() { return frames; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(720.0, 450.0); }));

  StartOverlay();
  ASSERT_EQ(overlay_->backdrop_windows_for_testing().count, 1u);
  EXPECT_TRUE(NSEqualRects(overlay_->backdrop_windows_for_testing()[0].frame,
                           kInitialPrimary));

  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));

  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(overlay_->expected_x().has_value());
  ASSERT_TRUE(overlay_->expected_y().has_value());
  const int initial_expected_x = *overlay_->expected_x();
  const int initial_expected_y = *overlay_->expected_y();

  [button_window setFrameOrigin:NSMakePoint(initial_expected_x + 30,
                                            initial_expected_y + 30)];
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(), 1);
  EXPECT_TRUE(overlay_->is_reposition_settle_timer_running_for_testing());

  // 1 -> 2 displays (with resized primary) via the real notification exercises
  // observer wiring plus backdrop resize, backdrop addition, reposition-guard
  // reset, and button recentering.
  frames = {kResizedPrimary, kSecondary};
  [NSNotificationCenter.defaultCenter
      postNotificationName:NSApplicationDidChangeScreenParametersNotification
                    object:NSApp];

  EXPECT_EQ(overlay_->consecutive_reposition_attempts(), 0);
  EXPECT_FALSE(overlay_->is_reposition_settle_timer_running_for_testing());
  ASSERT_EQ(overlay_->backdrop_windows_for_testing().count, 2u);
  EXPECT_TRUE(NSEqualRects(overlay_->backdrop_windows_for_testing()[0].frame,
                           kResizedPrimary));
  EXPECT_TRUE(NSEqualRects(overlay_->backdrop_windows_for_testing()[1].frame,
                           kSecondary));
  ASSERT_TRUE(overlay_->expected_x().has_value());
  ASSERT_TRUE(overlay_->expected_y().has_value());
  EXPECT_NE(*overlay_->expected_x(), initial_expected_x);
  EXPECT_NEAR(NSMidX(button_window.frame), NSMidX(kResizedPrimary), 1.0);
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.x)),
            *overlay_->expected_x());
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.y)),
            *overlay_->expected_y());
}

TEST_F(PrivacyOverlayMacTest,
       IgnoresSnapBackWhenDisplayRemovedBeforeScreenParametersChangedFires) {
  const NSRect kPrimary = NSMakeRect(0.0, 0.0, 1920.0, 1080.0);
  const NSRect kSecondary = NSMakeRect(1920.0, 0.0, 1280.0, 800.0);
  std::vector<NSRect> frames = {kPrimary, kSecondary};
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([&frames]() { return frames; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(960.0, 540.0); }));

  StartOverlay();
  ASSERT_EQ(overlay_->backdrop_windows_for_testing().count, 2u);

  // Reveal `button_window` on `kSecondary`, then remove `kSecondary`. If AppKit
  // relocates `button_window` onto `kPrimary` (`NSWindowDidMove`) before
  // `OnScreenParametersChanged()` runs, snap-back must not pull the button back
  // onto the removed display or consume a reposition attempt.
  SimulatePointerMove(webrtc::DesktopVector(2560, 400));
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(overlay_->expected_x().has_value());
  ASSERT_GE(*overlay_->expected_x(), 1920);

  frames = {kPrimary};
  [button_window setFrameOrigin:NSMakePoint(100.0, 100.0)];
  EXPECT_EQ(overlay_->consecutive_reposition_attempts(), 0);
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.x)), 100);
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.y)), 100);

  overlay_->OnScreenParametersChanged();
  ASSERT_EQ(overlay_->backdrop_windows_for_testing().count, 1u);
  EXPECT_TRUE(NSEqualRects(overlay_->backdrop_windows_for_testing()[0].frame,
                           kPrimary));
  ASSERT_TRUE(overlay_->expected_x().has_value());
  ASSERT_TRUE(overlay_->expected_y().has_value());
  EXPECT_NEAR(NSMidX(button_window.frame), NSMidX(kPrimary), 1.0);
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.x)),
            *overlay_->expected_x());
  EXPECT_EQ(static_cast<int>(std::lround(button_window.frame.origin.y)),
            *overlay_->expected_y());
}

TEST_F(PrivacyOverlayMacTest,
       AccessibilityDisplayOptionsChangedMarksOverlayViewsNeedsDisplay) {
  StartOverlay();

  ASSERT_GT(overlay_->backdrop_windows_for_testing().count, 0u);
  PrivacyOverlayBackdropWindow* backdrop_window =
      overlay_->backdrop_windows_for_testing().firstObject;
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(backdrop_window, nil);
  ASSERT_NE(button_window, nil);

  TestPrivacyOverlayBackdropView* backdrop_view =
      [[TestPrivacyOverlayBackdropView alloc]
          initWithFrame:backdrop_window.contentView.frame];
  TestPrivacyOverlayButtonView* button_view =
      [[TestPrivacyOverlayButtonView alloc]
          initWithFrame:button_window.contentView.frame];
  backdrop_window.contentView = backdrop_view;
  button_window.contentView = button_view;

  const NSUInteger backdrop_invalidations_before =
      backdrop_view.displayInvalidationCount;
  const NSUInteger button_invalidations_before =
      button_view.displayInvalidationCount;

  [NSWorkspace.sharedWorkspace.notificationCenter
      postNotificationName:
          NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification
                    object:NSWorkspace.sharedWorkspace];

  EXPECT_GT(backdrop_view.displayInvalidationCount,
            backdrop_invalidations_before);
  EXPECT_GT(button_view.displayInvalidationCount, button_invalidations_before);
}

TEST_F(PrivacyOverlayMacTest,
       ScreenParametersChangedDisconnectsSessionWhenUpdateBackdropsFails) {
  std::vector<NSRect> frames = {NSMakeRect(0.0, 0.0, 1440.0, 900.0)};
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([&frames]() { return frames; }));

  StartOverlay();
  ASSERT_EQ(overlay_->backdrop_windows_for_testing().count, 1u);
  PrivacyOverlayBackdropWindow* backdrop_window =
      overlay_->backdrop_windows_for_testing().firstObject;
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(backdrop_window, nil);
  ASSERT_NE(button_window, nil);

  frames.clear();
  // Destroy `overlay_` synchronously inside `DisconnectSession()` while
  // `-[PrivacyOverlayNotificationObserver onScreenParametersChanged:]` is still
  // on the stack to exercise the re-entrant observer teardown path.
  EXPECT_CALL(
      client_session_control_,
      DisconnectSession(protocol::ErrorCode::HOST_CONFIGURATION_ERROR, _, _))
      .WillOnce([this]() { DestroyOverlay(); });

  [NSNotificationCenter.defaultCenter
      postNotificationName:NSApplicationDidChangeScreenParametersNotification
                    object:NSApp];

  EXPECT_EQ(overlay_, nullptr);
  EXPECT_FALSE(backdrop_window.isVisible);
  EXPECT_FALSE(button_window.isVisible);
}

TEST_F(PrivacyOverlayMacTest,
       ScreenParametersChangedKeepsSessionWhenButtonCaptureExclusionFails) {
  const NSRect kInitialPrimary = NSMakeRect(0.0, 0.0, 1440.0, 900.0);
  const NSRect kResizedPrimary = NSMakeRect(0.0, 0.0, 1920.0, 1080.0);
  std::vector<NSRect> frames = {kInitialPrimary};
  auto reset_screens = PrivacyOverlayMac::SetScreenFramesProviderForTesting(
      base::BindLambdaForTesting([&frames]() { return frames; }));
  auto reset_mouse = PrivacyOverlayMac::SetMouseLocationProviderForTesting(
      base::BindLambdaForTesting([]() { return NSMakePoint(720.0, 450.0); }));

  StartOverlay();
  overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(720.0, 450.0));
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  ASSERT_NE(button_window, nil);
  ASSERT_TRUE(button_window.isVisible);

  int button_applier_calls = 0;
  auto reset_applier = PrivacyOverlayMac::SetCaptureExclusionApplierForTesting(
      base::BindLambdaForTesting(
          [&button_applier_calls](NSWindow* window, NSSize /*size*/) {
            if ([window isKindOfClass:[PrivacyOverlayButtonWindow class]]) {
              ++button_applier_calls;
              return false;
            }
            return true;
          }));

  EXPECT_CALL(client_session_control_, DisconnectSession(_, _, _)).Times(0);
  frames = {kResizedPrimary};
  [NSNotificationCenter.defaultCenter
      postNotificationName:NSApplicationDidChangeScreenParametersNotification
                    object:NSApp];
  testing::Mock::VerifyAndClearExpectations(&client_session_control_);

  EXPECT_EQ(button_applier_calls, 1);
  ASSERT_EQ(overlay_->backdrop_windows_for_testing().count, 1u);
  EXPECT_TRUE(NSEqualRects(overlay_->backdrop_windows_for_testing()[0].frame,
                           kResizedPrimary));
  EXPECT_FALSE(overlay_->is_button_hidden_for_testing());
  EXPECT_TRUE(button_window.isVisible);
  EXPECT_NEAR(NSMidX(button_window.frame), NSMidX(kResizedPrimary), 1.0);
}

TEST_F(PrivacyOverlayMacTest,
       MapsAccessibilityFontSizeCategoryNamesToClampedScaleFactors) {
  EXPECT_DOUBLE_EQ(
      PrivacyOverlayMac::TextScaleFactorForCategoryNameForTesting(nil), 1.0);
  EXPECT_DOUBLE_EQ(
      PrivacyOverlayMac::TextScaleFactorForCategoryNameForTesting(@"DEFAULT"),
      1.0);
  EXPECT_DOUBLE_EQ(
      PrivacyOverlayMac::TextScaleFactorForCategoryNameForTesting(@"M"), 1.0);
  EXPECT_DOUBLE_EQ(
      PrivacyOverlayMac::TextScaleFactorForCategoryNameForTesting(@"XS"), 1.0);
  EXPECT_NEAR(PrivacyOverlayMac::TextScaleFactorForCategoryNameForTesting(@"L"),
              14.0 / 13.0, 1e-6);
  EXPECT_NEAR(
      PrivacyOverlayMac::TextScaleFactorForCategoryNameForTesting(@"XL"),
      15.0 / 13.0, 1e-6);
  EXPECT_NEAR(
      PrivacyOverlayMac::TextScaleFactorForCategoryNameForTesting(@"XXL"),
      16.0 / 13.0, 1e-6);
  EXPECT_NEAR(
      PrivacyOverlayMac::TextScaleFactorForCategoryNameForTesting(@"XXXL"),
      17.0 / 13.0, 1e-6);
  EXPECT_NEAR(
      PrivacyOverlayMac::TextScaleFactorForCategoryNameForTesting(@"AX1"),
      20.0 / 13.0, 1e-6);
  EXPECT_NEAR(
      PrivacyOverlayMac::TextScaleFactorForCategoryNameForTesting(@"AX2"),
      24.0 / 13.0, 1e-6);
  EXPECT_NEAR(
      PrivacyOverlayMac::TextScaleFactorForCategoryNameForTesting(@"AX3"),
      29.0 / 13.0, 1e-6);
  // `AX4` (35pt / 13pt ~= 2.69x) and `AX5` (42pt / 13pt ~= 3.23x) clamp to
  // `kMaxTextScaleFactor` (2.5x).
  EXPECT_DOUBLE_EQ(
      PrivacyOverlayMac::TextScaleFactorForCategoryNameForTesting(@"AX4"), 2.5);
  EXPECT_DOUBLE_EQ(
      PrivacyOverlayMac::TextScaleFactorForCategoryNameForTesting(@"AX5"), 2.5);
}

class PrivacyOverlayMacTextScaleTest : public PrivacyOverlayMacTest {
 protected:
  void SetUp() override {
    ASSERT_NO_FATAL_FAILURE(PrivacyOverlayMacTest::SetUp());
    suite_name_ = [NSString
        stringWithFormat:@"org.chromium.remoting.PrivacyOverlayMac.%@",
                         NSUUID.UUID.UUIDString];
    test_defaults_ = [[NSUserDefaults alloc] initWithSuiteName:suite_name_];
    ASSERT_NE(test_defaults_, nil);
    [test_defaults_ setObject:@{
      @"global" : @"DEFAULT",
      test_bundle_id_ : @"UseGlobal",
    }
                       forKey:@"FontSizeCategory"];
    reset_defaults_ = PrivacyOverlayMac::SetUniversalAccessDefaultsForTesting(
        test_defaults_, test_bundle_id_);
  }

  void TearDown() override {
    // Destroy `overlay_` before removing the persistent suite domain, even on
    // early `ASSERT_*`.
    DestroyOverlay();
    reset_defaults_.RunAndReset();
    if (test_defaults_ && suite_name_) {
      [test_defaults_ removePersistentDomainForName:suite_name_];
    }
    test_defaults_ = nil;
    suite_name_ = nil;
    PrivacyOverlayMacTest::TearDown();
  }

  void StartOverlayAndRevealButton() {
    ASSERT_NO_FATAL_FAILURE(StartOverlay());
    ASSERT_NE(overlay_, nullptr);
    overlay_->ActivateDisconnectButtonForTesting(NSMakePoint(640.0, 360.0));
    ASSERT_NE(overlay_->button_window_for_testing(), nil);
    ASSERT_NE(PrimaryBackdropView(), nil);
  }

  PrivacyOverlayBackdropView* PrimaryBackdropView() const {
    return base::apple::ObjCCastStrict<PrivacyOverlayBackdropView>(
        overlay_->backdrop_windows_for_testing().firstObject.contentView);
  }

  // Matches `PrivacyOverlayMac`'s 1x baseline typography and minimum button
  // window bounds (`kTitleFontSize = 21`, `kBodyFontSize = 14`,
  // `kVerticalSpacing = 16`, `kMinButtonWidth = 100`, `kMinButtonHeight = 24`,
  // `kButtonMargin = 12`).
  static constexpr CGFloat kBaselineTitleFontSizePt = 21.0;
  static constexpr CGFloat kBaselineBodyFontSizePt = 14.0;
  static constexpr CGFloat kBaselineSharingMinHeightPt =
      kBaselineBodyFontSizePt + 16.0;
  static constexpr CGFloat kBaselineMinButtonWindowWidth = 100.0 + 12.0 * 2.0;
  static constexpr CGFloat kBaselineMinButtonWindowHeight = 24.0 + 12.0 * 2.0;

  std::vector<NSRect> screen_frames_{NSMakeRect(0.0, 0.0, 1280.0, 720.0)};
  base::AutoReset<PrivacyOverlayMac::ScreenFramesProvider> reset_screens_ =
      PrivacyOverlayMac::SetScreenFramesProviderForTesting(
          base::BindLambdaForTesting([this]() { return screen_frames_; }));
  base::AutoReset<PrivacyOverlayMac::MouseLocationProvider> reset_mouse_ =
      PrivacyOverlayMac::SetMouseLocationProviderForTesting(
          base::BindLambdaForTesting(
              []() { return NSMakePoint(640.0, 360.0); }));
  base::AutoReset<PrivacyOverlayMac::CaptureExclusionApplier> reset_exclusion_ =
      PrivacyOverlayMac::SetCaptureExclusionApplierForTesting(
          base::BindRepeating(
              [](NSWindow* /*window*/, NSSize /*size*/) { return true; }));
  NSString* __strong test_bundle_id_ = @"com.google.chromeremoting.test";
  NSString* __strong suite_name_;
  NSUserDefaults* __strong test_defaults_;
  base::ScopedClosureRunner reset_defaults_;
};

TEST_F(PrivacyOverlayMacTextScaleTest,
       ScalesBackdropAndButtonFontsFromInitialGlobalFontSizeCategory) {
  // With the per-app entry set to `UseGlobal`, `BeginOverlay()` resolves the
  // `global` tier (`AX2`).
  constexpr CGFloat kAx2Scale = 24.0 / 13.0;
  [test_defaults_ setObject:@{
    @"global" : @"AX2",
    test_bundle_id_ : @"UseGlobal",
  }
                     forKey:@"FontSizeCategory"];

  ASSERT_NO_FATAL_FAILURE(StartOverlayAndRevealButton());
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  PrivacyOverlayBackdropView* backdrop_view = PrimaryBackdropView();
  const NSRect button_frame = button_window.frame;
  const BackdropContentLayout content_layout =
      [backdrop_view contentLayoutForBounds:backdrop_view.bounds];

  EXPECT_DOUBLE_EQ(backdrop_view.textScale, kAx2Scale);
  EXPECT_DOUBLE_EQ(button_window.disconnectButton.font.pointSize,
                   std::round(kBaselineBodyFontSizePt * kAx2Scale));
  EXPECT_GT(NSWidth(button_frame), kBaselineMinButtonWindowWidth);
  EXPECT_GT(NSHeight(button_frame), kBaselineMinButtonWindowHeight);
  EXPECT_NEAR(NSMidX(button_frame), NSMidX(screen_frames_.front()), 1.0);
  EXPECT_GE(NSHeight(content_layout.title_rect),
            std::round(kBaselineTitleFontSizePt * kAx2Scale));
  EXPECT_GT(NSHeight(content_layout.sharing_rect), kBaselineSharingMinHeightPt);
}

TEST_F(PrivacyOverlayMacTextScaleTest,
       PerAppFontSizeCategoryOverrideTakesPrecedenceOverGlobal) {
  constexpr CGFloat kXlScale = 15.0 / 13.0;
  [test_defaults_ setObject:@{
    @"global" : @"AX2",
    test_bundle_id_ : @"XL",
  }
                     forKey:@"FontSizeCategory"];

  ASSERT_NO_FATAL_FAILURE(StartOverlayAndRevealButton());
  EXPECT_DOUBLE_EQ(
      overlay_->button_window_for_testing().disconnectButton.font.pointSize,
      std::round(kBaselineBodyFontSizePt * kXlScale));
  EXPECT_DOUBLE_EQ(PrimaryBackdropView().textScale, kXlScale);
}

TEST_F(PrivacyOverlayMacTextScaleTest,
       PreventsBackdropElementOverlapAtMaxClampedTextScaleOnShortDisplay) {
  // Verify at max clamped scale (`AX5` -> 2.5x) on a short 1280x720 display
  // that `icon_rect`, `title_rect`, and `sharing_rect` never overlap.
  [test_defaults_ setObject:@{
    @"global" : @"AX5",
  }
                     forKey:@"FontSizeCategory"];
  ASSERT_NO_FATAL_FAILURE(StartOverlayAndRevealButton());
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  PrivacyOverlayBackdropView* backdrop_view = PrimaryBackdropView();

  EXPECT_DOUBLE_EQ(button_window.disconnectButton.font.pointSize,
                   std::round(kBaselineBodyFontSizePt * 2.5));
  const BackdropContentLayout layout_max =
      [backdrop_view contentLayoutForBounds:backdrop_view.bounds];
  EXPECT_LE(NSMaxY(layout_max.icon_rect), NSMinY(layout_max.title_rect));
  EXPECT_LE(NSMaxY(layout_max.title_rect), NSMinY(layout_max.sharing_rect));
}

TEST_F(PrivacyOverlayMacTextScaleTest,
       ClampsDisconnectButtonWidthOnNarrowDisplayPreservingAccessibilityLabel) {
  [test_defaults_ setObject:@{
    @"global" : @"AX5",
  }
                     forKey:@"FontSizeCategory"];

  ASSERT_NO_FATAL_FAILURE(StartOverlayAndRevealButton());
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  const CGFloat unclamped_width = NSWidth(button_window.frame);
  const CGFloat unclamped_height = NSHeight(button_window.frame);
  ASSERT_GT(unclamped_width, 180.0);
  EXPECT_EQ(button_window.disconnectButton.lineBreakMode,
            NSLineBreakByTruncatingTail);

  // Transition to a narrow display (180x480) at 2.5x scale and verify
  // `button_window_` clamps horizontally within the display bounds, wraps the
  // title onto more lines (growing the height) instead of truncating it, and
  // preserves the full VoiceOver `accessibilityLabel`.
  screen_frames_ = {NSMakeRect(0.0, 0.0, 180.0, 480.0)};
  overlay_->OnScreenParametersChanged();

  const NSRect clamped_button_frame = button_window.frame;
  NSButton* button = button_window.disconnectButton;
  EXPECT_LE(NSWidth(clamped_button_frame), 180.0);
  EXPECT_GE(NSMinX(clamped_button_frame), 0.0);
  EXPECT_LE(NSMaxX(clamped_button_frame), 180.0);
  EXPECT_GT(NSHeight(clamped_button_frame), unclamped_height);
  const NSSize required_wrapped_size =
      [button.cell cellSizeForBounds:NSMakeRect(0.0, 0.0, NSWidth(button.frame),
                                                CGFLOAT_MAX)];
  EXPECT_LE(required_wrapped_size.height, NSHeight(button.frame));
  NSMutableParagraphStyle* wrap_style = [[NSMutableParagraphStyle alloc] init];
  wrap_style.lineBreakMode = NSLineBreakByWordWrapping;
  const NSRect title_rect = [button.cell titleRectForBounds:button.bounds];
  const CGFloat available_text_width =
      NSWidth(title_rect) > 0.0
          ? std::min(NSWidth(title_rect), NSWidth(button.frame))
          : NSWidth(button.frame);
  const NSRect wrapped_text_rect = [button.title
      boundingRectWithSize:NSMakeSize(available_text_width, CGFLOAT_MAX)
                   options:NSStringDrawingUsesLineFragmentOrigin |
                           NSStringDrawingUsesFontLeading
                attributes:@{
                  NSFontAttributeName : button.font,
                  NSParagraphStyleAttributeName : wrap_style,
                }
                   context:nil];
  EXPECT_LE(std::ceil(NSHeight(wrapped_text_rect)), NSHeight(button.frame));
  EXPECT_EQ(button.lineBreakMode, NSLineBreakByWordWrapping);
  EXPECT_FALSE(button.usesSingleLineMode);
  EXPECT_TRUE(button.cell.wraps);
  EXPECT_TRUE(button.cell.truncatesLastVisibleLine);
  EXPECT_GT(button.accessibilityLabel.length, 0u);
  EXPECT_TRUE([button.accessibilityLabel isEqualToString:button.title]);

  // Returning to the wider display restores the natural unclamped button size
  // and single-line title.
  screen_frames_ = {NSMakeRect(0.0, 0.0, 1280.0, 720.0)};
  overlay_->OnScreenParametersChanged();
  EXPECT_DOUBLE_EQ(NSWidth(button_window.frame), unclamped_width);
  EXPECT_DOUBLE_EQ(NSHeight(button_window.frame), unclamped_height);
  EXPECT_EQ(button.lineBreakMode, NSLineBreakByTruncatingTail);
  EXPECT_TRUE(button.usesSingleLineMode);
  EXPECT_FALSE(button.cell.wraps);
  EXPECT_FALSE(button.cell.truncatesLastVisibleLine);
}

TEST_F(PrivacyOverlayMacTextScaleTest,
       RemeasuresSingleLineNaturalWidthWhenScaleChangesWhileWrapped) {
  constexpr CGFloat kSmallerScale = 1.5;
  [test_defaults_ setObject:@{
    @"global" : @"AX5",
  }
                     forKey:@"FontSizeCategory"];

  ASSERT_NO_FATAL_FAILURE(StartOverlayAndRevealButton());
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  NSButton* button = button_window.disconnectButton;

  // Measure the expected single-line natural size at `kSmallerScale` first.
  const NSSize expected_smaller_size =
      [button_window updateFontAndComputeWindowSizeForTextScale:kSmallerScale
                                                 maxWindowWidth:0.0
                                                maxWindowHeight:0.0];
  ASSERT_FALSE(button.cell.wraps);

  // Switch back to 2.5x on a narrow display so the button enters wrapping mode.
  screen_frames_ = {NSMakeRect(0.0, 0.0, 180.0, 480.0)};
  overlay_->OnScreenParametersChanged();
  ASSERT_TRUE(button.cell.wraps);
  ASSERT_FALSE(button.usesSingleLineMode);

  // Re-measuring at `kSmallerScale` while wrapped must reset single-line mode
  // before `sizeToFit`, yielding the exact single-line natural size on a wide
  // display.
  const NSSize remeasured_size =
      [button_window updateFontAndComputeWindowSizeForTextScale:kSmallerScale
                                                 maxWindowWidth:0.0
                                                maxWindowHeight:0.0];
  EXPECT_DOUBLE_EQ(remeasured_size.width, expected_smaller_size.width);
  EXPECT_DOUBLE_EQ(remeasured_size.height, expected_smaller_size.height);
  EXPECT_EQ(button.lineBreakMode, NSLineBreakByTruncatingTail);
  EXPECT_TRUE(button.usesSingleLineMode);
  EXPECT_FALSE(button.cell.wraps);
}

TEST_F(PrivacyOverlayMacTextScaleTest,
       ClampsWrappedDisconnectButtonHeightToShortDisplay) {
  [test_defaults_ setObject:@{
    @"global" : @"AX5",
  }
                     forKey:@"FontSizeCategory"];

  ASSERT_NO_FATAL_FAILURE(StartOverlayAndRevealButton());
  PrivacyOverlayButtonWindow* button_window =
      overlay_->button_window_for_testing();
  const CGFloat wide_height = NSHeight(button_window.frame);

  // On a narrow display the wrapped button is taller than on a wide one.
  screen_frames_ = {NSMakeRect(0.0, 0.0, 180.0, 480.0)};
  overlay_->OnScreenParametersChanged();
  const CGFloat wrapped_height = NSHeight(button_window.frame);
  ASSERT_GT(wrapped_height, wide_height);
  ASSERT_GT(wrapped_height, 16.0 * 2.0);
  ASSERT_EQ(button_window.disconnectButton.lineBreakMode,
            NSLineBreakByWordWrapping);
  EXPECT_TRUE(button_window.disconnectButton.cell.truncatesLastVisibleLine);

  // On a display that is also short, the height is clamped so the button keeps
  // 16pt above and below it and stays fully on-screen.
  const CGFloat short_display_height = wrapped_height;
  screen_frames_ = {NSMakeRect(0.0, 0.0, 180.0, short_display_height)};
  overlay_->OnScreenParametersChanged();
  const NSRect clamped_frame = button_window.frame;
  EXPECT_DOUBLE_EQ(NSHeight(clamped_frame), short_display_height - 16.0 * 2.0);
  EXPECT_GT(NSHeight(clamped_frame), 0.0);
  EXPECT_GE(NSMinY(clamped_frame), 0.0);
  EXPECT_LE(NSMaxY(clamped_frame), short_display_height);
  EXPECT_LE(NSWidth(clamped_frame), 180.0);

  // When display height <= 32pt (two 16pt margins), drop vertical margins in
  // both height clamping and placement so the button still stays on-screen.
  constexpr CGFloat kTinyDisplayHeight = 32.0;
  screen_frames_ = {NSMakeRect(0.0, 0.0, 180.0, kTinyDisplayHeight)};
  overlay_->OnScreenParametersChanged();
  const NSRect tiny_clamped_frame = button_window.frame;
  EXPECT_DOUBLE_EQ(NSHeight(tiny_clamped_frame), kTinyDisplayHeight);
  EXPECT_DOUBLE_EQ(NSMinY(tiny_clamped_frame), 0.0);
  EXPECT_DOUBLE_EQ(NSMaxY(tiny_clamped_frame), kTinyDisplayHeight);
}

}  // namespace
}  // namespace remoting
