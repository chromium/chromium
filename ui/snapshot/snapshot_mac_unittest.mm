// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/snapshot/snapshot.h"

#import <Cocoa/Cocoa.h>
#import <ReplayKit/ReplayKit.h>
#include <dispatch/dispatch.h>

#include "base/functional/callback_helpers.h"
#include "base/mac/mac_util.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkColor.h"
#import "ui/base/test/cocoa_helper.h"
#import "ui/base/test/windowed_nsnotification_observer.h"
#include "ui/gfx/apple/owned_objc.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/snapshot/snapshot_mac.h"

namespace ui {
namespace {

class GrabWindowSnapshotTest : public CocoaTest,
                               public testing::WithParamInterface<SnapshotAPI> {
 protected:
  void TearDown() override {
    ForceAPIUsageForTesting(SnapshotAPI::kUnspecified);
    CocoaTest::TearDown();
  }

 private:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::MainThreadType::UI};
};

// Order `kNewNewAPI` before `kNewAPI`: batched tests share a single process, so
// running `kNewAPI` first would pre-initialize the process-wide
// `RPScreenRecorder` singleton and mask a regression if `kNewNewAPI` ever
// started triggering `SCStream`/`RPScreenRecorder` initialization.
INSTANTIATE_TEST_SUITE_P(Snapshot,
                         GrabWindowSnapshotTest,
                         ::testing::Values(SnapshotAPI::kOldAPI,
                                           SnapshotAPI::kNewNewAPI,
                                           SnapshotAPI::kNewAPI),
                         [](const testing::TestParamInfo<SnapshotAPI>& info) {
                           switch (info.param) {
                             case SnapshotAPI::kOldAPI:
                               return "OldAPI";
                             case SnapshotAPI::kNewAPI:
                               return "NewAPI";
                             case SnapshotAPI::kNewNewAPI:
                               return "NewNewAPI";
                             case SnapshotAPI::kUnspecified:
                               NOTREACHED();
                           }
                         });

TEST_P(GrabWindowSnapshotTest, TestGrabWindowSnapshot) {
  SnapshotAPI api = GetParam();
  // The CGWindowListCreateImage API is not supported on macOS 26. Skip the
  // test case for the old API to prevent hangs and failures.
  if (api == SnapshotAPI::kOldAPI && base::mac::MacOSVersion() >= 26'00'00) {
    GTEST_SKIP() << "Old CGWindowList API is removed on macOS 26+.";
  }
  if (api == SnapshotAPI::kNewAPI && base::mac::MacOSVersion() < 14'04'00) {
    GTEST_SKIP() << "Cannot test macOS 14.4 API on pre-14.4 macOS";
  }
  if (api == SnapshotAPI::kNewNewAPI && base::mac::MacOSVersion() < 26'00'00) {
    GTEST_SKIP() << "Cannot test macOS 26.0 API on pre-26.0 macOS";
  }

  if (api == SnapshotAPI::kNewAPI) {
    // Work around FB14000126 (https://crbug.com/335449467):
    // `+[SCScreenshotManager
    //     captureImageWithFilter:configuration:completionHandler:]`
    // constructs an internal SCStream, which initializes SCStreamManager, which
    // initializes ReplayKit's `+[RPScreenRecorder sharedRecorder]` singleton.
    // `-[RPScreenRecorder init]` calls `updateStateWithActive:NO error:nil` ->
    // `setWindowRotationLocked:NO`, which dispatches a block to the main queue
    // that calls `-[RPScreenRecorder applicationWindow]`. That method caches
    // `NSApp.windows.firstObject` in the strong `_windowToRecord` ivar on the
    // singleton and never clears it (and also adds NSWindowStyleMaskResizable
    // to its styleMask), preventing the window from ever being deallocated.
    //
    // Pre-initializing RPScreenRecorder and draining the main dispatch queue
    // before creating `test_window()` ensures that block runs before
    // `test_window()` exists in `NSApp.windows`, so `test_window()` is never
    // retained in `_windowToRecord` and the `dispatch_once` initializer will
    // not run again during the capture.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    [RPScreenRecorder sharedRecorder];
#pragma clang diagnostic pop
    base::RunLoop run_loop;
    dispatch_async(dispatch_get_main_queue(),
                   base::CallbackToBlock(run_loop.QuitClosure()));
    run_loop.Run();
  }

  ForceAPIUsageForTesting(api);

  // The window snapshot code uses `CGWindowListCreateImage` which requires
  // going to the windowserver. By default, unittests are run with the
  // `NSApplicationActivationPolicyProhibited` policy which prohibits
  // windowserver connections, which would cause this test to fail for reasons
  // other than the code not actually working.
  NSApp.activationPolicy = NSApplicationActivationPolicyAccessory;

  // Launch a test window so we can take a snapshot.
  const NSUInteger window_size = 400;
  NSRect frame = NSMakeRect(0, 0, window_size, window_size);
  NSWindow* window = test_window();
  WindowedNSNotificationObserver* waiter =
      [[WindowedNSNotificationObserver alloc]
          initForNotification:NSWindowDidUpdateNotification
                       object:window];
  [window setFrame:frame display:false];
  window.backgroundColor = NSColor.blueColor;
  [window makeKeyAndOrderFront:nil];
  [window display];
  EXPECT_TRUE([waiter wait]);

  // Take the snapshot.
  base::test::TestFuture<gfx::Image> future;
  gfx::Rect bounds = gfx::Rect(0, 0, window_size, window_size);
  ui::GrabWindowSnapshot(gfx::NativeWindow(window), bounds,
                         future.GetCallback());

  gfx::Image image = future.Take();
  ASSERT_TRUE(!image.IsEmpty());
  NSImage* ns_image = image.ToNSImage();

  // Expect the image's size to match the size of the window, scaled
  // appropriately. Expect exactly one representation.
  EXPECT_EQ(window_size * window.backingScaleFactor, ns_image.size.width);
  EXPECT_EQ(window_size * window.backingScaleFactor, ns_image.size.height);
  EXPECT_EQ(1u, ns_image.representations.count);

  // Pick a pixel in the middle of the screenshot and expect it to be some
  // version of blue.
  SkColor color = gfx::test::GetPlatformImageColor(
      ui::OwnedNSImage(ns_image), window_size / 2, window_size / 2);

  EXPECT_LE(SkColorGetR(color), 10u);
  EXPECT_LE(SkColorGetG(color), 10u);
  EXPECT_GE(SkColorGetB(color), 245u);
  EXPECT_EQ(SkColorGetA(color), 255u);
}

}  // namespace
}  // namespace ui
