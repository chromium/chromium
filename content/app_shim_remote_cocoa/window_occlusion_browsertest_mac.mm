// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#import "base/apple/foundation_util.h"
#include "base/apple/scoped_objc_class_swizzler.h"
#include "base/command_line.h"
#import "base/mac/mac_util.h"
#import "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_timeouts.h"
#import "components/remote_cocoa/app_shim/window_occlusion_checker_mac.h"
#import "content/app_shim_remote_cocoa/web_contents_view_cocoa.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/common/features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/content_browser_test.h"
#include "ui/base/ui_base_switches.h"

using content::DropData;
using remote_cocoa::mojom::DraggingInfo;
using remote_cocoa::mojom::DraggingInfoPtr;
using remote_cocoa::mojom::SelectionDirection;

namespace {

const int kNeverCalled = -100;

struct Version {
  int packed_version;
  bool supported;
};

}  // namespace

// An NSWindow subclass that enables programmatic setting of macOS occlusion and
// miniaturize states.
@interface WebContentsHostWindowForOcclusionTesting : NSWindow {
  BOOL _miniaturizedForTesting;
}
@property(assign, nonatomic) BOOL occludedForTesting;
@property(assign, nonatomic) BOOL keyWindowForTesting;
@property(assign, nonatomic) BOOL mainWindowForTesting;
@property(assign, nonatomic) BOOL canBecomeKeyOrMainForTesting;
@property(assign, nonatomic) BOOL modifyingChildWindowList;
@property(assign, nonatomic) BOOL forceHiddenForTesting;
@end

@implementation WebContentsHostWindowForOcclusionTesting

@synthesize occludedForTesting = _occludedForTesting;
@synthesize keyWindowForTesting = _keyWindowForTesting;
@synthesize mainWindowForTesting = _mainWindowForTesting;
@synthesize canBecomeKeyOrMainForTesting = _canBecomeKeyOrMainForTesting;
@synthesize modifyingChildWindowList = _modifyingChildWindowList;
@synthesize forceHiddenForTesting = _forceHiddenForTesting;

- (NSWindowOcclusionState)occlusionState {
  return _occludedForTesting ? 0 : NSWindowOcclusionStateVisible;
}

- (BOOL)isKeyWindow {
  return _keyWindowForTesting || [super isKeyWindow];
}

- (BOOL)isMainWindow {
  return _mainWindowForTesting || [super isMainWindow];
}

- (BOOL)canBecomeKeyWindow {
  return _canBecomeKeyOrMainForTesting || _keyWindowForTesting ||
         [super canBecomeKeyWindow];
}

- (BOOL)canBecomeMainWindow {
  return _canBecomeKeyOrMainForTesting || _mainWindowForTesting ||
         [super canBecomeMainWindow];
}

- (void)miniaturize:(id)sender {
  // Miniaturizing a window doesn't immediately take effect (isMiniaturized
  // returns false) so fake it with a flag and removal from window list.
  _miniaturizedForTesting = YES;
  [self orderOut:nil];
}

- (void)deminiaturize:(id)sender {
  _miniaturizedForTesting = NO;
  [self orderFront:nil];
}

- (BOOL)isMiniaturized {
  return _miniaturizedForTesting;
}

- (void)addChildWindow:(NSWindow*)childWindow
               ordered:(NSWindowOrderingMode)place {
  _modifyingChildWindowList = YES;
  [super addChildWindow:childWindow ordered:place];
  _modifyingChildWindowList = NO;
}

- (void)removeChildWindow:(NSWindow*)childWindow {
  _modifyingChildWindowList = YES;
  [super removeChildWindow:childWindow];
  _modifyingChildWindowList = NO;
}

- (BOOL)isVisible {
  return _forceHiddenForTesting ? NO : [super isVisible];
}

@end

@interface WebContentsViewCocoaForOcclusionTesting : WebContentsViewCocoa
@end

@implementation WebContentsViewCocoaForOcclusionTesting

- (void)updateWebContentsVisibility:
    (remote_cocoa::mojom::Visibility)windowVisibility {
  WebContentsHostWindowForOcclusionTesting* hostWindow =
      base::apple::ObjCCast<WebContentsHostWindowForOcclusionTesting>(
          [self window]);

  EXPECT_FALSE([hostWindow modifyingChildWindowList]);

  [super updateWebContentsVisibility:windowVisibility];
}

@end

// A class that waits for invocations of the private
// -performOcclusionStateUpdates method in
// WindowOcclusionCheckerMac to complete.
@interface WebContentVisibilityUpdateWatcher : NSObject
@end

@implementation WebContentVisibilityUpdateWatcher

+ (std::unique_ptr<base::apple::ScopedObjCClassSwizzler>&)
    performOcclusionStateUpdatesSwizzler {
  // The swizzler needs to be generally available (i.e. not stored in an
  // instance variable) because we want to call the original
  // -performOcclusionStateUpdates from the swapped-in version
  // defined below. At the point where the swapped-in version is
  // called, the callee is an instance of WindowOcclusionCheckerMac,
  // not WebContentVisibilityUpdateWatcher, so it has no access to any
  // instance variables we define for WebContentVisibilityUpdateWatcher.
  // Storing the swizzler in a static makes it available to any caller.
  static base::NoDestructor<
      std::unique_ptr<base::apple::ScopedObjCClassSwizzler>>
      performOcclusionStateUpdatesSwizzler;

  return *performOcclusionStateUpdatesSwizzler;
}

+ (std::unique_ptr<base::apple::ScopedObjCClassSwizzler>&)
    setWebContentsOccludedSwizzler {
  static base::NoDestructor<
      std::unique_ptr<base::apple::ScopedObjCClassSwizzler>>
      setWebContentsOccludedSwizzler;

  return *setWebContentsOccludedSwizzler;
}

// A global place to stash the runLoop.
+ (base::RunLoop**)runLoop {
  static base::RunLoop* runLoop = nullptr;

  return &runLoop;
}

- (instancetype)init {
  self = [super init];

  [WebContentVisibilityUpdateWatcher performOcclusionStateUpdatesSwizzler] =
      std::make_unique<base::apple::ScopedObjCClassSwizzler>(
          [WindowOcclusionCheckerMac class],
          [WebContentVisibilityUpdateWatcher class],
          @selector(performOcclusionStateUpdates));

  [WebContentVisibilityUpdateWatcher setWebContentsOccludedSwizzler] =
      std::make_unique<base::apple::ScopedObjCClassSwizzler>(
          [WebContentsViewCocoa class],
          [WebContentVisibilityUpdateWatcher class],
          @selector(performDelayedSetWebContentsOccluded));

  return self;
}

- (void)dealloc {
  [WebContentVisibilityUpdateWatcher performOcclusionStateUpdatesSwizzler]
      .reset();
  [WebContentVisibilityUpdateWatcher setWebContentsOccludedSwizzler].reset();
}

- (void)waitForOcclusionUpdate:(NSTimeInterval)delayInMilliseconds {
  // -performOcclusionStateUpdates is invoked by
  // -performSelector:afterDelay: which means it will only get called after
  // a turn of the run loop. So, we don't have to worry that it might have
  // already been called, which would block us here until the test timed out.
  base::RunLoop runLoop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, runLoop.QuitClosure(),
      base::Milliseconds(delayInMilliseconds));
  (*[WebContentVisibilityUpdateWatcher runLoop]) = &runLoop;
  runLoop.Run();
  (*[WebContentVisibilityUpdateWatcher runLoop]) = nullptr;
}

- (void)performOcclusionStateUpdates {
  // Proceed with the notification.
  [WebContentVisibilityUpdateWatcher performOcclusionStateUpdatesSwizzler]
      ->InvokeOriginal<void>(self, @selector(performOcclusionStateUpdates));

  if (*[WebContentVisibilityUpdateWatcher runLoop]) {
    (*[WebContentVisibilityUpdateWatcher runLoop])->Quit();
  }
}

- (void)performDelayedSetWebContentsOccluded {
  // Proceed with the notification.
  [WebContentVisibilityUpdateWatcher setWebContentsOccludedSwizzler]
      ->InvokeOriginal<void>(self,
                             @selector(performDelayedSetWebContentsOccluded));

  if (*[WebContentVisibilityUpdateWatcher runLoop]) {
    (*[WebContentVisibilityUpdateWatcher runLoop])->Quit();
  }
}

@end

// A class that counts invocations of the public
// -scheduleOcclusionStateUpdates method in WindowOcclusionCheckerMac.
@interface WebContentVisibilityUpdateCounter : NSObject
@end

@implementation WebContentVisibilityUpdateCounter

+ (std::unique_ptr<base::apple::ScopedObjCClassSwizzler>&)swizzler {
  static base::NoDestructor<
      std::unique_ptr<base::apple::ScopedObjCClassSwizzler>>
      swizzler;

  return *swizzler;
}

+ (NSInteger&)methodInvocationCount {
  static NSInteger invocationCount = 0;

  return invocationCount;
}

+ (BOOL)methodNeverCalled {
  return
      [WebContentVisibilityUpdateCounter methodInvocationCount] == kNeverCalled;
}

- (instancetype)init {
  self = [super init];

  // Set up the swizzling.
  [WebContentVisibilityUpdateCounter swizzler] =
      std::make_unique<base::apple::ScopedObjCClassSwizzler>(
          [WindowOcclusionCheckerMac class],
          [WebContentVisibilityUpdateCounter class],
          @selector(scheduleOcclusionStateUpdates));

  [WebContentVisibilityUpdateCounter methodInvocationCount] = kNeverCalled;

  return self;
}

- (void)dealloc {
  [WebContentVisibilityUpdateCounter methodInvocationCount] = 0;
}

- (void)scheduleOcclusionStateUpdates {
  // Proceed with the scheduling.
  [WebContentVisibilityUpdateCounter swizzler]->InvokeOriginal<void>(
      self, @selector(scheduleOcclusionStateUpdates));

  NSInteger count = [WebContentVisibilityUpdateCounter methodInvocationCount];
  if (count < 0) {
    count = 0;
  }
  [WebContentVisibilityUpdateCounter methodInvocationCount] = count + 1;
}

@end

@interface TestOrderedWindowsSwizzler : NSObject
+ (NSArray<NSWindow*>* __strong*)testOrderedWindows;
+ (std::unique_ptr<base::apple::ScopedObjCClassSwizzler>&)swizzler;
@end

@implementation TestOrderedWindowsSwizzler
+ (NSArray<NSWindow*>* __strong*)testOrderedWindows {
  static NSArray<NSWindow*>* windows = nil;
  return &windows;
}
- (NSArray<NSWindow*>*)orderedWindows {
  if (NSArray<NSWindow*>* windows =
          *[TestOrderedWindowsSwizzler testOrderedWindows]) {
    return windows;
  }
  return [TestOrderedWindowsSwizzler swizzler]
      ->InvokeOriginal<NSArray<NSWindow*>*>(self, _cmd);
}
+ (std::unique_ptr<base::apple::ScopedObjCClassSwizzler>&)swizzler {
  static base::NoDestructor<
      std::unique_ptr<base::apple::ScopedObjCClassSwizzler>>
      swizzler;
  return *swizzler;
}
@end

namespace content {

// A stub class for WebContentsNSViewHost.
class WebContentsNSViewHostStub
    : public remote_cocoa::mojom::WebContentsNSViewHost {
 public:
  WebContentsNSViewHostStub() = default;

  void OnMouseEvent(std::unique_ptr<ui::Event> event) override {}

  void OnBecameFirstResponder(SelectionDirection direction) override {}

  void OnWindowVisibilityChanged(
      remote_cocoa::mojom::Visibility visibility) override {
    _visibility = visibility;
  }

  remote_cocoa::mojom::Visibility WebContentsVisibility() {
    return _visibility;
  }

  void SetDropData(const ::content::DropData& drop_data) override {}

  bool DraggingEntered(DraggingInfoPtr dragging_info,
                       uint32_t* out_result) override {
    return false;
  }

  void DraggingEntered(DraggingInfoPtr dragging_info,
                       DraggingEnteredCallback callback) override {}

  void DraggingExited() override {}

  void DraggingUpdated(DraggingInfoPtr dragging_info,
                       DraggingUpdatedCallback callback) override {}

  bool PerformDragOperation(DraggingInfoPtr dragging_info,
                            bool* out_result) override {
    return false;
  }

  void PerformDragOperation(DraggingInfoPtr dragging_info,
                            PerformDragOperationCallback callback) override {}

  bool DragPromisedFileTo(content::ChildProcessId render_process_id,
                          const blink::DocumentToken& document_token,
                          const ::base::FilePath& file_path,
                          const ::content::DropData& drop_data,
                          ::base::FilePath* out_file_path) override {
    return false;
  }

  void DragPromisedFileTo(content::ChildProcessId render_process_id,
                          const blink::DocumentToken& document_token,
                          const ::base::FilePath& file_path,
                          const ::content::DropData& drop_data,
                          DragPromisedFileToCallback callback) override {}

  void EndDrag(uint32_t drag_operation,
               const ::gfx::PointF& local_point,
               const ::gfx::PointF& screen_point) override {}

 private:
  remote_cocoa::mojom::Visibility _visibility;
};

// Sets up occlusion tests.
class WindowOcclusionBrowserTestMac : public ContentBrowserTest {
 public:
  void SetUp() override {
    if (base::mac::MacOSMajorVersion() == 13) {
      GTEST_SKIP()
          << "Flaky on MacOS 13 builders; see https://crbug.com/537434839";
    }
    if (![WindowOcclusionCheckerMac
            manualOcclusionDetectionSupportedForCurrentMacOSVersion]) {
      GTEST_SKIP()
          << "Manual window occlusion detection is broken on macOS 13.0-13.2.";
    }
    ContentBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    ContentBrowserTest::SetUpOnMainThread();

    // Occlusion is normally disabled for testing to prevent test flakiness,
    // but is enabled here because this suite tests occlusion.
    base::CommandLine::ForCurrentProcess()->RemoveSwitch(
        switches::kDisableBackgroundingOccludedWindowsForTesting);
  }

  ~WindowOcclusionBrowserTestMac() override {
    [WindowOcclusionCheckerMac resetSharedInstanceForTesting];
  }

  bool WebContentsAwaitingUpdates() {
    NSMutableArray<WebContentsViewCocoa*>* allWebContentsViewCocoa =
        [NSMutableArray array];

    [allWebContentsViewCocoa
        addObjectsFromArray:[window_a_ webContentsViewCocoa]];
    [allWebContentsViewCocoa
        addObjectsFromArray:[window_b_ webContentsViewCocoa]];

    // Add these explicitly, in case they've been removed from their host
    // windows.
    if (window_a_web_contents_view_cocoa_ &&
        ![allWebContentsViewCocoa
            containsObject:window_a_web_contents_view_cocoa_]) {
      [allWebContentsViewCocoa addObject:window_a_web_contents_view_cocoa_];
    }

    if (window_b_web_contents_view_cocoa_ &&
        ![allWebContentsViewCocoa
            containsObject:window_b_web_contents_view_cocoa_]) {
      [allWebContentsViewCocoa addObject:window_b_web_contents_view_cocoa_];
    }

    for (WebContentsViewCocoa* webContentsViewCocoa in
             allWebContentsViewCocoa) {
      if ([webContentsViewCocoa
              willSetWebContentsOccludedAfterDelayForTesting]) {
        return true;
      }
    }

    return false;
  }

  // Waits for scheduled `WindowOcclusionCheckerMac` updates and any resulting
  // delayed `WebContentsViewCocoa` occlusion updates to complete.
  void WaitForOcclusionUpdate() {
    while ([[WindowOcclusionCheckerMac sharedInstance]
               occlusionStateUpdatesAreScheduledForTesting] ||
           WebContentsAwaitingUpdates()) {
      WebContentVisibilityUpdateWatcher* watcher =
          [[WebContentVisibilityUpdateWatcher alloc] init];
      [watcher waitForOcclusionUpdate:1200];
    }
  }

  // Waits for scheduled `WindowOcclusionCheckerMac` updates to complete,
  // without waiting for delayed `WebContentsViewCocoa` occlusion updates.
  void WaitForOcclusionCheckerUpdate() {
    // `WebContentVisibilityUpdateWatcher` quits its `RunLoop` as soon as
    // `performOcclusionStateUpdates` returns (via
    // `performOcclusionStateUpdatesSwizzler`).
    while ([[WindowOcclusionCheckerMac sharedInstance]
        occlusionStateUpdatesAreScheduledForTesting]) {
      WebContentVisibilityUpdateWatcher* watcher =
          [[WebContentVisibilityUpdateWatcher alloc] init];
      [watcher waitForOcclusionUpdate:1200];
    }
  }

  struct WindowAndWebContents {
    WebContentsHostWindowForOcclusionTesting* __strong window;
    WebContentsViewCocoaForOcclusionTesting* __strong web_contents_view;
  };

  static WindowAndWebContents MakeWindowAndWebContents(
      NSRect contentRect,
      NSWindowStyleMask styleMask = NSWindowStyleMaskClosable) {
    WebContentsHostWindowForOcclusionTesting* window =
        [[WebContentsHostWindowForOcclusionTesting alloc]
            initWithContentRect:contentRect
                      styleMask:styleMask
                        backing:NSBackingStoreBuffered
                          defer:YES];
    NSRect window_frame = [NSWindow frameRectForContentRect:contentRect
                                                  styleMask:styleMask];
    window_frame.origin = NSMakePoint(20.0, 200.0);
    [window setFrame:window_frame display:NO];
    window.releasedWhenClosed = NO;

    const NSRect kWebContentsFrame = NSMakeRect(0.0, 0.0, 10.0, 10.0);
    WebContentsViewCocoaForOcclusionTesting* web_contents_view =
        [[WebContentsViewCocoaForOcclusionTesting alloc]
            initWithFrame:kWebContentsFrame];
    [window.contentView addSubview:web_contents_view];

    return {.window = window, .web_contents_view = web_contents_view};
  }

  // Creates |window_a| with a visible (i.e. unoccluded) WebContentsViewCocoa.
  void InitWindowA() {
    const NSRect kWindowAContentRect = NSMakeRect(0.0, 0.0, 80.0, 60.0);
    WindowAndWebContents window_and_web_contents =
        MakeWindowAndWebContents(kWindowAContentRect);
    window_a_ = window_and_web_contents.window;
    window_a_web_contents_view_cocoa_ =
        window_and_web_contents.web_contents_view;
    window_a_.title = @"window_a";

    // Set up a fake host so we can check the occlusion status.
    [window_a_web_contents_view_cocoa_ setHost:&host_a_];

    // Bring the browser window onscreen.
    OrderWindowFront(window_a_);

    // Init visibility state.
    SetWindowAWebContentsVisibility(remote_cocoa::mojom::Visibility::kVisible);
  }

  void InitWindowB(NSRect window_frame = NSZeroRect) {
    const NSRect kWindowBContentRect = NSMakeRect(0.0, 0.0, 40.0, 40.0);
    WindowAndWebContents window_and_web_contents =
        MakeWindowAndWebContents(kWindowBContentRect);
    window_b_ = window_and_web_contents.window;
    window_b_web_contents_view_cocoa_ =
        window_and_web_contents.web_contents_view;
    window_b_.title = @"window_b";

    if (NSIsEmptyRect(window_frame)) {
      window_frame.size = [NSWindow frameRectForContentRect:kWindowBContentRect
                                                  styleMask:window_b_.styleMask]
                              .size;
    }
    [window_b_ setFrame:window_frame display:NO];

    [window_b_web_contents_view_cocoa_ setHost:&host_b_];

    OrderWindowFront(window_b_);

    SetWindowBWebContentsVisibility(remote_cocoa::mojom::Visibility::kVisible);
  }

  void OrderWindowFront(NSWindow* window) {
    [[maybe_unused]] WebContentVisibilityUpdateCounter* watcher;

    [window orderFront:nil];
    ASSERT_TRUE([window isVisible]);

    WaitForOcclusionUpdate();
  }

  void OrderWindowOut(NSWindow* window) {
    [window orderOut:nil];
    ASSERT_FALSE(window.visible);

    WaitForOcclusionUpdate();
  }

  void CloseWindow(NSWindow* window) {
    [window close];
    ASSERT_FALSE(window.visible);

    WaitForOcclusionUpdate();
  }

  void MiniaturizeWindow(NSWindow* window) {
    [window miniaturize:nil];

    WaitForOcclusionUpdate();
  }

  void DeminiaturizeWindow(NSWindow* window) {
    [window deminiaturize:nil];

    WaitForOcclusionUpdate();
  }

  void AddSubviewOfView(NSView* subview, NSView* view) {
    [view addSubview:subview];

    WaitForOcclusionUpdate();
  }

  void SetViewHidden(NSView* view, BOOL hidden) {
    view.hidden = hidden;

    WaitForOcclusionUpdate();
  }

  void RemoveViewFromSuperview(NSView* view) {
    [view removeFromSuperview];

    WaitForOcclusionUpdate();
  }

  void PostNotification(NSString* notification_name, id object = nil) {
    [NSNotificationCenter.defaultCenter postNotificationName:notification_name
                                                      object:object
                                                    userInfo:nil];
    WaitForOcclusionUpdate();
  }

  void PostWorkspaceNotification(NSString* notification_name) {
    ASSERT_TRUE(NSWorkspace.sharedWorkspace.notificationCenter);
    [NSWorkspace.sharedWorkspace.notificationCenter
        postNotificationName:notification_name
                      object:nil
                    userInfo:nil];
    WaitForOcclusionUpdate();
  }

  remote_cocoa::mojom::Visibility WindowAWebContentsVisibility() {
    return host_a_.WebContentsVisibility();
  }

  void SetWindowAWebContentsVisibility(
      remote_cocoa::mojom::Visibility visibility) {
    host_a_.OnWindowVisibilityChanged(visibility);
  }

  remote_cocoa::mojom::Visibility WindowBWebContentsVisibility() {
    return host_b_.WebContentsVisibility();
  }

  void SetWindowBWebContentsVisibility(
      remote_cocoa::mojom::Visibility visibility) {
    host_b_.OnWindowVisibilityChanged(visibility);
  }

  void OverrideOrderedWindows(NSArray<NSWindow*>* windows) {
    if (![TestOrderedWindowsSwizzler swizzler]) {
      [TestOrderedWindowsSwizzler swizzler] =
          std::make_unique<base::apple::ScopedObjCClassSwizzler>(
              [NSApplication class], [TestOrderedWindowsSwizzler class],
              @selector(orderedWindows));
    }
    *[TestOrderedWindowsSwizzler testOrderedWindows] = windows;
  }

  void TearDownInProcessBrowserTestFixture() override {
    *[TestOrderedWindowsSwizzler testOrderedWindows] = nil;
    [TestOrderedWindowsSwizzler swizzler].reset();
    [window_a_web_contents_view_cocoa_ setHost:nullptr];
    [window_b_web_contents_view_cocoa_ setHost:nullptr];
  }

  WebContentsHostWindowForOcclusionTesting* __strong window_a_;
  WebContentsViewCocoa* __strong window_a_web_contents_view_cocoa_;
  WebContentsHostWindowForOcclusionTesting* __strong window_b_;
  WebContentsViewCocoa* __strong window_b_web_contents_view_cocoa_;

 private:
  base::test::ScopedFeatureList features_;
  WebContentsNSViewHostStub host_a_;
  WebContentsNSViewHostStub host_b_;
};

// Tests that we correctly disallow unsupported macOS versions.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac, MacOSVersionChecking) {
  std::vector<Version> versions = {
      {11'00'00, true},  {12'00'00, true},  {12'09'00, true}, {13'00'00, false},
      {13'01'00, false}, {13'02'00, false}, {13'03'00, true}, {14'00'00, true}};

  for (const auto& version : versions) {
    bool supported = [WindowOcclusionCheckerMac
        manualOcclusionDetectionSupportedForPackedVersion:version
                                                              .packed_version];
    EXPECT_EQ(supported, version.supported);
  }
}

// Test that we properly handle occlusion notifications from macOS.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       MacOSOcclusionNotifications) {
  InitWindowA();

  [window_a_ setOccludedForTesting:YES];
  PostNotification(NSWindowDidChangeOcclusionStateNotification, window_a_);

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  [window_a_ setOccludedForTesting:NO];
  PostNotification(NSWindowDidChangeOcclusionStateNotification, window_a_);

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
}

// Tests that kDisableBackgroundingOccludedWindowsForTesting causes occluded
// windows to report kVisible synchronously without scheduling a delayed
// occlusion update.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       DisableBackgroundingOccludedWindowsForTesting) {
  base::CommandLine::ForCurrentProcess()->AppendSwitch(
      switches::kDisableBackgroundingOccludedWindowsForTesting);

  InitWindowA();

  [window_a_ setOccludedForTesting:YES];
  // Simulate an AppKit occlusion notification with `userInfo:nil`, so it is
  // handled by `WindowOcclusionCheckerMac`. `WindowOcclusionCheckerMac`
  // schedules `performOcclusionStateUpdates` with `afterDelay:0`. Do not use
  // `PostNotification()`, because its `WaitForOcclusionUpdate()` also waits
  // out `WebContentsViewCocoa`'s 1s delayed occlusion update and would mask
  // whether one was scheduled.
  [NSNotificationCenter.defaultCenter
      postNotificationName:NSWindowDidChangeOcclusionStateNotification
                    object:window_a_
                  userInfo:nil];
  WaitForOcclusionCheckerUpdate();

  // Confirm `window_a_` was actually marked occluded so the checks below do not
  // pass vacuously, then verify `WebContentsViewCocoa` remapped `kOccluded` to
  // `kVisible` immediately instead of scheduling the 1s delayed update.
  ASSERT_TRUE([window_a_ isOccluded]);
  EXPECT_FALSE([window_a_web_contents_view_cocoa_
      willSetWebContentsOccludedAfterDelayForTesting]);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  [window_a_web_contents_view_cocoa_ setHidden:YES];
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kHidden);

  [window_a_web_contents_view_cocoa_ setHidden:NO];
  EXPECT_FALSE([window_a_web_contents_view_cocoa_
      willSetWebContentsOccludedAfterDelayForTesting]);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
}

IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       ManualOcclusionDetection) {
  InitWindowA();

  // Create a second window and place it exactly over window_a. Unlike macOS,
  // our manual occlusion detection will determine window_a is occluded.
  InitWindowB(window_a_.frame);
  WaitForOcclusionUpdate();
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  // Move window_b slightly in different directions and check the occlusion
  // state of window_a's web contents.
  const NSSize window_offsets[] = {
      {1.0, 0.0}, {-1.0, 0.0}, {0.0, 1.0}, {0.0, -1.0}};
  NSRect window_b_frame = window_b_.frame;
  for (auto window_offset : window_offsets) {
    // Move window b so that it no longer completely covers
    // window_a's webcontents.
    NSRect offset_window_frame =
        NSOffsetRect(window_b_frame, window_offset.width, window_offset.height);
    [window_b_ setFrame:offset_window_frame display:YES];

    WaitForOcclusionUpdate();
    EXPECT_EQ(WindowAWebContentsVisibility(),
              remote_cocoa::mojom::Visibility::kVisible);

    // Move it back.
    [window_b_ setFrame:window_b_frame display:YES];

    WaitForOcclusionUpdate();
    EXPECT_EQ(WindowAWebContentsVisibility(),
              remote_cocoa::mojom::Visibility::kOccluded);
  }
}

// Checks that a window which cannot visually cover the content beneath it
// (faded, click-through, or non-opaque with a clear background) does not
// occlude window_a's web contents.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       ManualOcclusionDetectionIgnoresNonOccludingWindows) {
  InitWindowA();

  // Size and position the second window so that it exactly covers the
  // first.
  InitWindowB(window_a_.frame);
  WaitForOcclusionUpdate();
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  auto expect_window_a_visibility =
      [&](remote_cocoa::mojom::Visibility visibility) {
        PostNotification(NSWindowDidChangeOcclusionStateNotification,
                         window_a_);
        EXPECT_EQ(WindowAWebContentsVisibility(), visibility);
      };

  // A faded window_b lets window_a's web contents show through.
  window_b_.alphaValue = 0.5;
  expect_window_a_visibility(remote_cocoa::mojom::Visibility::kVisible);
  window_b_.alphaValue = 1.0;
  expect_window_a_visibility(remote_cocoa::mojom::Visibility::kOccluded);

  // As does a click-through window_b.
  window_b_.ignoresMouseEvents = YES;
  expect_window_a_visibility(remote_cocoa::mojom::Visibility::kVisible);
  window_b_.ignoresMouseEvents = NO;
  expect_window_a_visibility(remote_cocoa::mojom::Visibility::kOccluded);

  // A window_b that macOS itself reports as occluded (e.g. a parked Stage
  // Manager strip window) cannot occlude window_a.
  [window_b_ setOccludedForTesting:YES];
  expect_window_a_visibility(remote_cocoa::mojom::Visibility::kVisible);
  [window_b_ setOccludedForTesting:NO];
  expect_window_a_visibility(remote_cocoa::mojom::Visibility::kOccluded);

  // As does a non-opaque window_b with a clear background.
  window_b_.opaque = NO;
  window_b_.backgroundColor = NSColor.clearColor;
  expect_window_a_visibility(remote_cocoa::mojom::Visibility::kVisible);
}

// Checks that when a window becomes the active key/main window while an
// inactive window of the same application still precedes it in -[NSApplication
// orderedWindows] (e.g. during animated window transitions, Cmd+` window
// cycling, or Stage Manager), the active window is marked kVisible and the
// inactive window covered by it is marked kOccluded.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       ManualOcclusionDetectionDoesNotOccludeActiveWindow) {
  InitWindowA();
  [window_a_ setCanBecomeKeyOrMainForTesting:YES];

  // Place window_b ahead of window_a in orderedWindows with an identical frame
  // as the initially active window.
  InitWindowB(window_a_.frame);
  [window_b_ setCanBecomeKeyOrMainForTesting:YES];
  [window_b_ setKeyWindowForTesting:YES];
  [window_b_ setMainWindowForTesting:YES];
  WaitForOcclusionUpdate();
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);
  EXPECT_EQ(WindowBWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  // Simulate focus switching from window_b to window_a while inactive window_b
  // remains ahead of window_a in -[NSApplication orderedWindows].
  [window_b_ setKeyWindowForTesting:NO];
  [window_b_ setMainWindowForTesting:NO];
  [window_a_ setKeyWindowForTesting:YES];
  [window_a_ setMainWindowForTesting:YES];
  PostNotification(NSWindowDidResignMainNotification, window_b_);
  PostNotification(NSWindowDidBecomeMainNotification, window_a_);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
  EXPECT_EQ(WindowBWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  // When focus switches back to window_b while still ahead of window_a,
  // window_a should be marked occluded again and window_b should be visible.
  [window_a_ setKeyWindowForTesting:NO];
  [window_a_ setMainWindowForTesting:NO];
  [window_b_ setKeyWindowForTesting:YES];
  [window_b_ setMainWindowForTesting:YES];
  PostNotification(NSWindowDidResignMainNotification, window_a_);
  PostNotification(NSWindowDidBecomeMainNotification, window_b_);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);
  EXPECT_EQ(WindowBWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
}

// Checks manual occlusion detection as windows change display order.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       ManualOcclusionDetectionOnWindowOrderChange) {
  InitWindowA();

  // Size and position the second window so that it exactly covers the
  // first.
  InitWindowB(window_a_.frame);
  WaitForOcclusionUpdate();
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  OrderWindowFront(window_a_);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  OrderWindowFront(window_b_);
  WaitForOcclusionUpdate();
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);
}

// Checks that window_a, occluded by window_b, transitions to kVisible while the
// user resizes window_b.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       ManualOcclusionDetectionOnWindowLiveResize) {
  InitWindowA();

  // Size and position the second window so that it exactly covers the
  // first.
  InitWindowB(window_a_.frame);
  WaitForOcclusionUpdate();
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  // Fake the start of a live resize. window_a's web contents should
  // become kVisible because resizing window_b may expose whatever's
  // behind it.
  PostNotification(NSWindowWillStartLiveResizeNotification, window_b_);

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  // Fake the resize end, which should return window_a to kOccluded because
  // it's still completely covered by window_b.
  PostNotification(NSWindowDidEndLiveResizeNotification, window_b_);
  WaitForOcclusionUpdate();

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);
}

// Checks that window_a, occluded by window_b, transitions to kVisible when
// window_b is set to close.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       ManualOcclusionDetectionOnWindowClose) {
  InitWindowA();

  // Size and position the second window so that it exactly covers the
  // first.
  InitWindowB(window_a_.frame);
  WaitForOcclusionUpdate();
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  // Close window b.
  CloseWindow(window_b_);

  // window_a's web contents should be kVisible, so that it's properly
  // updated when window_b goes offscreen.
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
}

// Checks that window_a, occluded by window_b and window_c, remains kOccluded
// when window_b is set to close.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       ManualOcclusionDetectionOnMiddleWindowClose) {
  InitWindowA();

  // Size and position the second window so that it exactly covers the
  // first.
  InitWindowB(window_a_.frame);
  WaitForOcclusionUpdate();
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  // Create a window_c on top of them both.
  const NSRect kWindowCContentRect = NSMakeRect(0.0, 0.0, 80.0, 60.0);
  WindowAndWebContents window_and_web_contents =
      MakeWindowAndWebContents(kWindowCContentRect);
  NSWindow* window_c = window_and_web_contents.window;
  window_c.title = @"window_c";

  // Configure it for the test.
  [window_c setFrame:window_a_.frame display:NO];
  OrderWindowFront(window_c);

  // Close window_b.
  CloseWindow(window_b_);
  WaitForOcclusionUpdate();

  // window_a's web contents should remain kOccluded because of window_c.
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);
}

// Checks that web contents are marked kHidden on display sleep.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       OcclusionDetectionOnDisplaySleep) {
  InitWindowA();

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  // Fake a display sleep notification.
  PostWorkspaceNotification(NSWorkspaceScreensDidSleepNotification);

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  // Fake a display wake notification.
  PostWorkspaceNotification(NSWorkspaceScreensDidWakeNotification);

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
}

// Checks that occlusion updates are ignored in between fullscreen transition
// notifications.
IN_PROC_BROWSER_TEST_F(
    WindowOcclusionBrowserTestMac,
    IgnoreOcclusionUpdatesBetweenWindowFullscreenTransitionNotifications) {
  InitWindowA();

  [window_a_ setOccluded:NO];
  [window_a_ setOccludedForTesting:NO];

  // Fake a fullscreen transition notification.
  PostNotification(NSWindowWillEnterFullScreenNotification, window_a_);

  // An occlusion change should have no effect while in transition.
  [window_a_ setOccludedForTesting:YES];
  PostNotification(NSWindowDidChangeOcclusionStateNotification, window_a_);

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  // End the transition.
  PostNotification(NSWindowDidExitFullScreenNotification, window_a_);

  PostNotification(NSWindowDidChangeOcclusionStateNotification, window_a_);

  WaitForOcclusionUpdate();

  // Check the web contents visibility state rather than the window's occlusion
  // state because -isOccluded, added by a category, does not ever return YES
  // unless manual window occlusion is enabled.
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  // Reset.
  [window_a_ setOccluded:NO];
  [window_a_ setOccludedForTesting:NO];
  PostNotification(NSWindowDidChangeOcclusionStateNotification, window_a_);
  WaitForOcclusionUpdate();
  ASSERT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  // Fake the exit transition start.
  PostNotification(NSWindowWillExitFullScreenNotification, window_a_);

  [window_a_ setOccludedForTesting:YES];
  PostNotification(NSWindowDidChangeOcclusionStateNotification, window_a_);

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  // End the transition.
  PostNotification(NSWindowDidExitFullScreenNotification, window_a_);

  PostNotification(NSWindowDidChangeOcclusionStateNotification, window_a_);

  WaitForOcclusionUpdate();

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);
  //  EXPECT_TRUE([window_a isOccluded]);
}

// Tests that each web contents in a window receives an updated occlusion
// state updated.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       OcclusionDetectionForMultipleWebContents) {
  InitWindowA();

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  // Create a second web contents.
  const NSRect kWebContentsBFrame = NSMakeRect(0.0, 0.0, 10.0, 10.0);
  WebContentsViewCocoa* web_contents_b =
      [[WebContentsViewCocoaForOcclusionTesting alloc]
          initWithFrame:kWebContentsBFrame];
  [window_a_.contentView addSubview:web_contents_b];
  WebContentsNSViewHostStub host_2;
  [web_contents_b setHost:&host_2];
  host_2.OnWindowVisibilityChanged(remote_cocoa::mojom::Visibility::kVisible);

  const NSRect kWebContentsCFrame = NSMakeRect(0.0, 20.0, 10.0, 10.0);
  WebContentsViewCocoa* web_contents_c =
      [[WebContentsViewCocoaForOcclusionTesting alloc]
          initWithFrame:kWebContentsCFrame];
  [window_a_.contentView addSubview:web_contents_c];
  WebContentsNSViewHostStub host_3;
  [web_contents_c setHost:&host_3];
  host_3.OnWindowVisibilityChanged(remote_cocoa::mojom::Visibility::kVisible);

  // Add window_b to occlude window_a and its web contentses.
  InitWindowB(window_a_.frame);
  WaitForOcclusionUpdate();

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);
  EXPECT_EQ(host_2.WebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);
  EXPECT_EQ(host_3.WebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  // Close window b, which should expose the web contentses.
  CloseWindow(window_b_);

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
  EXPECT_EQ(host_2.WebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
  EXPECT_EQ(host_3.WebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  [web_contents_b setHost:nullptr];
  [web_contents_c setHost:nullptr];
}

// Checks that web contentses are marked kHidden on WebContentsViewCocoa hide.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       OcclusionDetectionOnWebContentsViewCocoaHide) {
  InitWindowA();

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  SetViewHidden(window_a_web_contents_view_cocoa_, YES);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kHidden);

  SetViewHidden(window_a_web_contents_view_cocoa_, NO);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  // Hiding the superview should have the same effect.
  SetViewHidden(window_a_web_contents_view_cocoa_.superview, YES);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kHidden);

  SetViewHidden(window_a_web_contents_view_cocoa_.superview, NO);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
}

// Checks that web contentses are marked kHidden on WebContentsViewCocoa removal
// from the view hierarchy.
IN_PROC_BROWSER_TEST_F(
    WindowOcclusionBrowserTestMac,
    OcclusionDetectionOnWebContentsViewCocoaRemoveFromSuperview) {
  InitWindowA();

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  RemoveViewFromSuperview(window_a_web_contents_view_cocoa_);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kHidden);

  // Adding it back should make it visible.
  AddSubviewOfView(window_a_web_contents_view_cocoa_, window_a_.contentView);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  // Try the same with its superview.
  const NSRect kTmpViewFrame = NSMakeRect(0.0, 0.0, 10.0, 10.0);
  NSView* tmpView = [[NSView alloc] initWithFrame:kTmpViewFrame];
  [window_a_.contentView addSubview:tmpView];
  AddSubviewOfView(tmpView, window_a_.contentView);
  RemoveViewFromSuperview(window_a_web_contents_view_cocoa_);
  AddSubviewOfView(window_a_web_contents_view_cocoa_, tmpView);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  RemoveViewFromSuperview(tmpView);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kHidden);

  AddSubviewOfView(tmpView, [window_a_ contentView]);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
}

// Checks that web contentses are marked kHidden on window miniaturize.
// TODO(crbug.com/575566703): Flaky on Mac.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       DISABLED_OcclusionDetectionOnWindowMiniaturize) {
  InitWindowA();

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  MiniaturizeWindow(window_a_);

  EXPECT_TRUE([window_a_ isMiniaturized]);
  EXPECT_NE(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  DeminiaturizeWindow(window_a_);

  EXPECT_FALSE([window_a_ isMiniaturized]);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
}

// Tests that occlusion updates only occur after a child window has been
// added to or removed from a parent. In Chrome, some webcontents visibility
// watchers add child windows (bubbles) when visibility changes. We want to
// avoid the situation where a browser component adds a child window,
// triggering a visibility update, which causes a visibility watcher to add
// a second child window (while we're still inside AppKit code adding the
// first).
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       ChildWindowListMutationDuringManualOcclusionDetection) {
  InitWindowA();

  const NSRect kContentRect = NSMakeRect(0.0, 0.0, 20.0, 20.0);
  WindowAndWebContents window_and_web_contents =
      MakeWindowAndWebContents(kContentRect, NSWindowStyleMaskBorderless);

  // Clear out any pending occlusion updates from the window creation.
  WaitForOcclusionUpdate();

  // Add the window with the webcontents as a child. The child window coming
  // onscreen should not trigger a visibility update (at least not from us).
  // A check inside the webcontents will also ensure no updates occur while
  // the window modifies its child window list.
  [window_a_ addChildWindow:window_and_web_contents.window
                    ordered:NSWindowAbove];

  EXPECT_FALSE([[WindowOcclusionCheckerMac sharedInstance]
      occlusionStateUpdatesAreScheduledForTesting]);

  // Modify the child window list by removing a child window.
  [window_a_ removeChildWindow:window_and_web_contents.window];

  EXPECT_FALSE([[WindowOcclusionCheckerMac sharedInstance]
      occlusionStateUpdatesAreScheduledForTesting]);
}

// Tests that when a window becomes a child, if the occlusion system
// previously marked it occluded, the window transitions to visible.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       WindowMadeChildForcedVisible) {
  InitWindowA();

  // Create a second window that occludes window_a.
  InitWindowB(window_a_.frame);
  WaitForOcclusionUpdate();
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  // Make window_a a child of window_b. The occlusion system ignores
  // child windows, so ensure window_a's occlusion state changes back
  // to visible.
  [window_b_ addChildWindow:window_a_ ordered:NSWindowAbove];

  WaitForOcclusionUpdate();
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
}

IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       HiddenWindowDoesNotPersistOcclusionState) {
  InitWindowA();

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  SetViewHidden(window_a_web_contents_view_cocoa_, YES);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kHidden);

  // Simulate an occlusion update after the window is hidden but before it
  // leaves the ordered window list.
  [window_a_ setForceHiddenForTesting:YES];
  [window_a_ setOccludedForTesting:YES];
  PostNotification(NSWindowDidChangeOcclusionStateNotification, window_a_);

  EXPECT_FALSE([window_a_ isVisible]);
  EXPECT_FALSE([window_a_ isOccluded]);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kHidden);

  // Unhide the view before AppKit reports the window as visible.
  [window_a_ setForceHiddenForTesting:NO];
  SetViewHidden(window_a_web_contents_view_cocoa_, NO);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  [window_a_ setOccludedForTesting:NO];
}

// Tests that a window marked occluded is reset to unoccluded once it no longer
// contains a webcontents, so that its occlusion state can't get stuck.
IN_PROC_BROWSER_TEST_F(WindowOcclusionBrowserTestMac,
                       OcclusionClearedWhenWebContentsRemoved) {
  InitWindowA();

  [window_a_ setOccludedForTesting:YES];
  PostNotification(NSWindowDidChangeOcclusionStateNotification, window_a_);
  ASSERT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);
  EXPECT_TRUE([window_a_ isOccluded]);

  RemoveViewFromSuperview(window_a_web_contents_view_cocoa_);
  EXPECT_FALSE([window_a_ isOccluded]);

  // A webcontents added back after the window becomes unoccluded starts out
  // visible.
  [window_a_ setOccludedForTesting:NO];
  AddSubviewOfView(window_a_web_contents_view_cocoa_, window_a_.contentView);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
}

// Verifies that a child window is not occluded by its parent window, even if
// the parent is active and would otherwise occlude an inactive window, in
// either order in -[NSApplication orderedWindows].
IN_PROC_BROWSER_TEST_F(
    WindowOcclusionBrowserTestMac,
    ManualOcclusionDetectionActiveParentDoesNotOccludeChildWindow) {
  InitWindowA();
  [window_a_ setCanBecomeKeyOrMainForTesting:YES];

  InitWindowB(NSInsetRect(window_a_.frame, 10, 10));
  [window_b_ setCanBecomeKeyOrMainForTesting:YES];

  [window_a_ addChildWindow:window_b_ ordered:NSWindowAbove];
  WaitForOcclusionUpdate();

  OverrideOrderedWindows(@[ window_b_, window_a_ ]);

  [window_a_ setKeyWindowForTesting:YES];
  [window_a_ setMainWindowForTesting:YES];

  PostNotification(NSWindowDidBecomeMainNotification, window_a_);

  EXPECT_EQ(WindowBWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
  EXPECT_FALSE([window_b_ isOccluded]);
  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  // A stale list can put the parent ahead of its child. It still can't cover
  // the child.
  OverrideOrderedWindows(@[ window_a_, window_b_ ]);
  PostNotification(NSWindowDidBecomeMainNotification, window_a_);

  EXPECT_EQ(WindowBWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
  EXPECT_FALSE([window_b_ isOccluded]);

  [window_a_ removeChildWindow:window_b_];
}

// Verifies that a child window is still occluded by an unrelated active window
// that covers it, ensuring the parent exemption doesn't bypass all occlusion.
IN_PROC_BROWSER_TEST_F(
    WindowOcclusionBrowserTestMac,
    ManualOcclusionDetectionActiveNonParentOccludesChildWindow) {
  InitWindowA();
  [window_a_ setCanBecomeKeyOrMainForTesting:YES];

  InitWindowB(NSInsetRect(window_a_.frame, 10, 10));
  [window_b_ setCanBecomeKeyOrMainForTesting:YES];

  [window_a_ addChildWindow:window_b_ ordered:NSWindowAbove];
  WaitForOcclusionUpdate();

  WindowAndWebContents third = MakeWindowAndWebContents(window_a_.frame);
  [third.window setCanBecomeKeyOrMainForTesting:YES];
  OrderWindowFront(third.window);
  [third.window setKeyWindowForTesting:YES];
  [third.window setMainWindowForTesting:YES];

  OverrideOrderedWindows(@[ window_b_, third.window, window_a_ ]);

  PostNotification(NSWindowDidBecomeMainNotification, third.window);

  EXPECT_EQ(WindowBWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  // Simulate switching back to `window_a_` (the parent) while `third.window`
  // remains ahead of both `window_b_` and `window_a_` in `orderedWindows` (e.g.
  // during Cmd+` window cycling or in Stage Manager). Even though `window_b_`
  // itself is not key or main, its parent `window_a_` is active, so `window_b_`
  // should not be occluded by the now-inactive `third.window`.
  OverrideOrderedWindows(@[ third.window, window_b_, window_a_ ]);
  [third.window setKeyWindowForTesting:NO];
  [third.window setMainWindowForTesting:NO];
  [window_a_ setKeyWindowForTesting:YES];
  [window_a_ setMainWindowForTesting:YES];
  PostNotification(NSWindowDidResignKeyNotification, third.window);
  PostNotification(NSWindowDidBecomeKeyNotification, window_a_);

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
  EXPECT_EQ(WindowBWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
  EXPECT_FALSE([window_b_ isOccluded]);

  [window_a_ removeChildWindow:window_b_];
  [third.window close];
}

// Verifies that clicking a child modal dialog (e.g. a tab-modal alert) in
// `window_a_` while `window_b_` is active marks `window_a_` as visible and
// `window_b_` as occluded, even when AppKit leaves `window_b_` as the main
// window because child dialogs cannot become main (see crbug.com/40116493).
IN_PROC_BROWSER_TEST_F(
    WindowOcclusionBrowserTestMac,
    ManualOcclusionDetectionActiveChildDialogDoesNotOccludeParentWindow) {
  InitWindowA();
  [window_a_ setCanBecomeKeyOrMainForTesting:YES];

  // Create a child dialog window (without a WebContents, like a tab-modal
  // alert) attached to `window_a_`.
  WebContentsHostWindowForOcclusionTesting* child_dialog =
      [[WebContentsHostWindowForOcclusionTesting alloc]
          initWithContentRect:NSInsetRect(window_a_.frame, 10, 10)
                    styleMask:NSWindowStyleMaskBorderless
                      backing:NSBackingStoreBuffered
                        defer:YES];
  child_dialog.releasedWhenClosed = NO;
  [child_dialog setFrame:NSInsetRect(window_a_.frame, 10, 10) display:NO];
  OrderWindowFront(child_dialog);
  [window_a_ addChildWindow:child_dialog ordered:NSWindowAbove];
  WaitForOcclusionUpdate();

  // Open a second browser window `window_b_` covering `window_a_` as the
  // initially active key and main window.
  InitWindowB(window_a_.frame);
  [window_b_ setCanBecomeKeyOrMainForTesting:YES];
  [window_b_ setKeyWindowForTesting:YES];
  [window_b_ setMainWindowForTesting:YES];
  OverrideOrderedWindows(@[ window_b_, child_dialog, window_a_ ]);
  PostNotification(NSWindowDidBecomeMainNotification, window_b_);

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);
  EXPECT_EQ(WindowBWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);

  // Simulate clicking `child_dialog` in `window_a_` while `window_b_` is
  // active. Because child dialogs cannot become main, AppKit makes
  // `child_dialog` the key window, resigns key from `window_b_`, and leaves
  // `window_b_` as the main window while `window_a_` is neither key nor main
  // (crbug.com/40116493).
  [window_b_ setKeyWindowForTesting:NO];
  [child_dialog setKeyWindowForTesting:YES];
  OverrideOrderedWindows(@[ child_dialog, window_a_, window_b_ ]);
  PostNotification(NSWindowDidResignKeyNotification, window_b_);
  PostNotification(NSWindowDidBecomeKeyNotification, child_dialog);

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
  EXPECT_EQ(WindowBWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  // Also verify when `orderedWindows` is still stale (`window_b_` ahead of
  // `child_dialog` and `window_a_`).
  OverrideOrderedWindows(@[ window_b_, child_dialog, window_a_ ]);
  PostNotification(NSWindowDidBecomeKeyNotification, child_dialog);

  EXPECT_EQ(WindowAWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kVisible);
  EXPECT_EQ(WindowBWebContentsVisibility(),
            remote_cocoa::mojom::Visibility::kOccluded);

  [window_a_ removeChildWindow:child_dialog];
  [child_dialog close];
}

}  // namespace content
