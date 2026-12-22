// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/capture/native_screen_capture_picker_mac.h"

#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/apple/scoped_objc_class_swizzler.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/mac/mac_util.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/run_loop.h"
#include "base/strings/sys_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/power_monitor_test.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "content/browser/media/capture/native_screen_capture_picker.h"
#include "content/browser/media/capture/screenshot_capture_request_impl.h"
#include "content/public/browser/desktop_capture.h"
#include "content/public/test/browser_task_environment.h"
#include "media/base/media_switches.h"
#include "media/capture/video/mac/test/screen_capture_kit_test_helper.h"
#include "media/capture/video/mock_video_capture_device_client.h"
#include "media/capture/video/video_capture_device.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/display/display.h"
#include "ui/display/display_list.h"
#include "ui/display/screen.h"
#include "ui/display/test/test_screen.h"
#include "ui/gfx/geometry/rect.h"

using Source = webrtc::DesktopCapturer::Source;

// --- Mocking helpers for GetApplicationAudioCaptureIdForNativeWindowId
// --------------------

static std::map<content::DesktopMediaID::Id, std::string>& GetBundleMap() {
  static base::NoDestructor<std::map<content::DesktopMediaID::Id, std::string>>
      bundle_map;
  return *bundle_map;
}

static pid_t GetWindowOwnerPidFake(content::DesktopMediaID::Id window_id) {
  // Use window_id as PID for simplicity.
  return static_cast<pid_t>(window_id);
}

@interface FakeNSRunningApplication : NSObject
@property(nonatomic, copy) NSString* bundleIdentifier;
@property(nonatomic, assign) pid_t processIdentifier;
@end

@implementation FakeNSRunningApplication
@synthesize bundleIdentifier = _bundleIdentifier;
@synthesize processIdentifier = _processIdentifier;
@end

@interface MockNSRunningApplication : NSObject
+ (nullable NSRunningApplication*)runningApplicationWithProcessIdentifier:
    (pid_t)pid;
@end

@implementation MockNSRunningApplication
+ (nullable NSRunningApplication*)runningApplicationWithProcessIdentifier:
    (pid_t)pid {
  auto it = GetBundleMap().find(static_cast<content::DesktopMediaID::Id>(pid));
  if (it == GetBundleMap().end()) {
    return nil;
  }
  FakeNSRunningApplication* fake_app = [[FakeNSRunningApplication alloc] init];
  fake_app.bundleIdentifier = base::SysUTF8ToNSString(it->second);
  fake_app.processIdentifier = pid;
  return (NSRunningApplication*)fake_app;
}
@end

@class FakeSCContentSharingPicker;
// Globals used for swizzling.
API_AVAILABLE(macos(14.0))
static FakeSCContentSharingPicker* g_fake_picker = nil;

// --- FakeSCContentSharingPicker ----------------------------------------------

API_AVAILABLE(macos(14.0))
@interface FakeSCContentSharingPicker : NSObject
@property(assign, readwrite) BOOL active;
@property(copy, readwrite)
    SCContentSharingPickerConfiguration* defaultConfiguration;
@property(copy, readwrite) NSNumber* maximumStreamCount;
@property(weak, readonly) id<SCContentSharingPickerObserver> observer;
@property(assign, readonly) SCShareableContentStyle lastPresentedContentStyle;
- (void)addObserver:(id<SCContentSharingPickerObserver>)observer;
- (void)presentPickerUsingContentStyle:(SCShareableContentStyle)contentStyle;
@end

@implementation FakeSCContentSharingPicker
@synthesize active = _active;
@synthesize defaultConfiguration = _defaultConfiguration;
@synthesize maximumStreamCount = _maximumStreamCount;
@synthesize observer = _observer;
@synthesize lastPresentedContentStyle = _lastPresentedContentStyle;

- (instancetype)init {
  if (self = [super init]) {
    _defaultConfiguration = [[SCContentSharingPickerConfiguration alloc] init];
  }
  return self;
}

- (void)addObserver:(id<SCContentSharingPickerObserver>)observer {
  _observer = observer;
}

- (void)presentPickerUsingContentStyle:(SCShareableContentStyle)contentStyle {
  _lastPresentedContentStyle = contentStyle;
}
@end

// --- Swizzling Categories ----------------------------------------------------

API_AVAILABLE(macos(14.0))
@interface SCContentSharingPicker (NativeScreenCapturePickerMacTest)
+ (SCContentSharingPicker*)fakeSharedPicker;
@end

@implementation SCContentSharingPicker (NativeScreenCapturePickerMacTest)
+ (SCContentSharingPicker*)fakeSharedPicker {
  return (SCContentSharingPicker*)g_fake_picker;
}
@end

@interface FakeSCContentFilter : NSObject
@property(strong) NSArray* includedWindows;
@property(strong) NSArray* includedDisplays;
@property(assign, readonly) CGRect contentRect;
@property(assign, readonly) float pointPixelScale;
@end

@implementation FakeSCContentFilter
@synthesize includedWindows = _includedWindows;
@synthesize includedDisplays = _includedDisplays;
- (CGRect)contentRect {
  return CGRectMake(0, 0, 100, 100);
}
- (float)pointPixelScale {
  return 1.0f;
}
@end

API_AVAILABLE(macos(14.0))
static CMSampleBufferRef g_fake_sample_buffer = nil;
API_AVAILABLE(macos(14.0))
static NSError* g_fake_stream_error = nil;

API_AVAILABLE(macos(14.0))
@interface FakeSCStreamForPicker : NSObject
@property(weak) id<SCStreamDelegate> delegate;
@property(weak) id<SCStreamOutput> output;
@property(strong) dispatch_queue_t sampleQueue;
- (instancetype)init NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithFilter:(SCContentFilter*)filter
                 configuration:(SCStreamConfiguration*)config
                      delegate:(id<SCStreamDelegate>)delegate;
- (BOOL)addStreamOutput:(id<SCStreamOutput>)output
                   type:(SCStreamOutputType)type
     sampleHandlerQueue:(dispatch_queue_t)sampleHandlerQueue
                  error:(NSError**)error;
- (BOOL)removeStreamOutput:(id<SCStreamOutput>)output
                      type:(SCStreamOutputType)type
                     error:(NSError**)error;
- (void)startCaptureWithCompletionHandler:
    (void (^)(NSError* _Nullable error))completionHandler;
- (void)stopCaptureWithCompletionHandler:
    (void (^)(NSError* _Nullable error))completionHandler;
- (void)deliverFakeFrame;
@end

API_AVAILABLE(macos(14.0))
static bool g_defer_fake_stream_delivery = false;
API_AVAILABLE(macos(14.0))
static NSMutableArray<FakeSCStreamForPicker*>* g_deferred_fake_streams = nil;
// The most recent stream created through the SCStream swizzle below. Weak, so
// tests can check that nothing keeps the stream alive.
API_AVAILABLE(macos(14.0))
static __weak FakeSCStreamForPicker* g_last_fake_picker_stream = nil;
static int g_fake_stream_create_count = 0;

@implementation FakeSCStreamForPicker
@synthesize delegate = _delegate;
@synthesize output = _output;
@synthesize sampleQueue = _sampleQueue;

- (instancetype)init {
  return [super init];
}

- (instancetype)initWithFilter:(SCContentFilter*)filter
                 configuration:(SCStreamConfiguration*)config
                      delegate:(id<SCStreamDelegate>)delegate {
  if ((self = [self init])) {
    _delegate = delegate;
    ++g_fake_stream_create_count;
  }
  return self;
}

- (BOOL)addStreamOutput:(id<SCStreamOutput>)output
                   type:(SCStreamOutputType)type
     sampleHandlerQueue:(dispatch_queue_t)sampleHandlerQueue
                  error:(NSError**)error {
  _output = output;
  _sampleQueue = sampleHandlerQueue;
  return YES;
}

- (BOOL)removeStreamOutput:(id<SCStreamOutput>)output
                      type:(SCStreamOutputType)type
                     error:(NSError**)error {
  _output = nil;
  return YES;
}

- (void)startCaptureWithCompletionHandler:
    (void (^)(NSError* _Nullable error))completionHandler {
  if (g_fake_stream_error) {
    completionHandler(g_fake_stream_error);
    return;
  }
  completionHandler(nil);
  if (g_defer_fake_stream_delivery) {
    [g_deferred_fake_streams addObject:self];
    return;
  }
  [self deliverFakeFrame];
}

- (void)deliverFakeFrame {
  if (g_fake_sample_buffer && _output) {
    [_output stream:(SCStream*)self
        didOutputSampleBuffer:g_fake_sample_buffer
                       ofType:SCStreamOutputTypeScreen];
  }
}

- (void)stopCaptureWithCompletionHandler:
    (void (^)(NSError* _Nullable error))completionHandler {
  if (completionHandler) {
    completionHandler(nil);
  }
}
@end

API_AVAILABLE(macos(14.0))
@interface SCStream (NativeScreenCapturePickerMacTest)
- (instancetype)initFakePickerWithFilter:(SCContentFilter*)filter
                           configuration:(SCStreamConfiguration*)config
                                delegate:(id<SCStreamDelegate>)delegate;
@end

@implementation SCStream (NativeScreenCapturePickerMacTest)
- (instancetype)initFakePickerWithFilter:(SCContentFilter*)filter
                           configuration:(SCStreamConfiguration*)config
                                delegate:(id<SCStreamDelegate>)delegate {
  if (@available(macOS 14.0, *)) {
    FakeSCStreamForPicker* stream =
        [[FakeSCStreamForPicker alloc] initWithFilter:filter
                                        configuration:config
                                             delegate:delegate];
    g_last_fake_picker_stream = stream;
    return (SCStream*)stream;
  }
  return nil;
}
@end

static CVPixelBufferRef CreateTestPixelBuffer(int width, int height) {
  CVPixelBufferRef pixel_buffer = nullptr;
  CVReturn status =
      CVPixelBufferCreate(kCFAllocatorDefault, width, height,
                          kCVPixelFormatType_32BGRA, nullptr, &pixel_buffer);
  if (status != kCVReturnSuccess || !pixel_buffer) {
    return nullptr;
  }
  return pixel_buffer;
}

static CMSampleBufferRef CreateTestSampleBuffer(CVPixelBufferRef pixel_buffer) {
  CMSampleBufferRef sample_buffer = nullptr;
  CMSampleTimingInfo timing_info = {.duration = kCMTimeInvalid,
                                    .presentationTimeStamp = CMTimeMake(0, 1),
                                    .decodeTimeStamp = kCMTimeInvalid};
  CMVideoFormatDescriptionRef format_desc = nullptr;
  OSStatus status = CMVideoFormatDescriptionCreateForImageBuffer(
      kCFAllocatorDefault, pixel_buffer, &format_desc);
  if (status != noErr || !format_desc) {
    return nullptr;
  }
  status = CMSampleBufferCreateForImageBuffer(
      kCFAllocatorDefault, pixel_buffer, true, nullptr, nullptr, format_desc,
      &timing_info, &sample_buffer);
  CFRelease(format_desc);
  if (status != noErr) {
    return nullptr;
  }
  return sample_buffer;
}

namespace content {

namespace {

constexpr int kTestFrameWidth = 100;
constexpr int kTestFrameHeight = 100;
constexpr base::TimeDelta kScreenshotFadeOutDelay = base::Milliseconds(250);
constexpr base::TimeDelta kScreenshotTimeout = base::Seconds(5);
constexpr base::TimeDelta kTestIdleTimeout = base::Minutes(30);

// Overrides the active `display::Screen` for the scope of a test and restores
// the previous instance on destruction.
class ScopedScreenOverride {
 public:
  explicit ScopedScreenOverride(display::Screen* new_screen)
      : old_screen_(display::Screen::SetScreenInstance(nullptr)) {
    display::Screen::SetScreenInstance(new_screen);
  }
  ~ScopedScreenOverride() {
    display::Screen::SetScreenInstance(nullptr);
    if (old_screen_) {
      display::Screen::SetScreenInstance(old_screen_);
    }
  }

 private:
  raw_ptr<display::Screen> old_screen_;
};

base::test::ScopedFeatureList CreateSessionCacheFeatureList(
    std::string_view max_idle_timeout) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      media::kMacNativeScreenCapturePickerSessionCache,
      {{media::kMacNativeScreenCapturePickerSessionCacheMaxIdleTimeout.name,
        std::string(max_idle_timeout)}});
  return feature_list;
}

}  // namespace

class NativeScreenCapturePickerMacTest : public testing::Test {
 public:
  NativeScreenCapturePickerMacTest()
      : task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    GetBundleMap().clear();
    if (@available(macOS 14.0, *)) {
      g_fake_picker = [[FakeSCContentSharingPicker alloc] init];
      picker_swizzler_ = std::make_unique<base::apple::ScopedObjCClassSwizzler>(
          [SCContentSharingPicker class], @selector(sharedPicker),
          @selector(fakeSharedPicker));
      ns_running_app_swizzler_ =
          std::make_unique<base::apple::ScopedObjCClassSwizzler>(
              [NSRunningApplication class], [MockNSRunningApplication class],
              @selector(runningApplicationWithProcessIdentifier:));
      NativeScreenCapturePickerMac::SetGetWindowOwnerPidForTesting(
          base::BindRepeating(&GetWindowOwnerPidFake));
      // Default to no global Screen Recording TCC so tests are deterministic
      // regardless of host permissions.
      NativeScreenCapturePickerMac::SetIsScreenCaptureAllowedForTesting(
          base::BindRepeating([] { return false; }));
      g_fake_sample_buffer = nil;
      g_fake_stream_error = nil;
      g_defer_fake_stream_delivery = false;
      g_deferred_fake_streams = [[NSMutableArray alloc] init];
      g_last_fake_picker_stream = nil;
      g_fake_stream_create_count = 0;
      stream_swizzler_ = std::make_unique<base::apple::ScopedObjCClassSwizzler>(
          [SCStream class], @selector(initWithFilter:configuration:delegate:),
          @selector(initFakePickerWithFilter:configuration:delegate:));
      picker_ = CreateNativeScreenCapturePickerMac();
    } else {
      GTEST_SKIP() << "Skipping tests on macOS < 14.0";
    }
  }

  void TearDown() override {
    devices_.clear();
    picker_.reset();
    picker_swizzler_.reset();
    ns_running_app_swizzler_.reset();
    stream_swizzler_.reset();
    if (@available(macOS 14.0, *)) {
      g_fake_picker = nil;
      NativeScreenCapturePickerMac::SetGetWindowOwnerPidForTesting(
          base::NullCallback());
      NativeScreenCapturePickerMac::SetIsScreenCaptureAllowedForTesting(
          base::NullCallback());
      if (g_fake_sample_buffer) {
        CFRelease(g_fake_sample_buffer);
        g_fake_sample_buffer = nil;
      }
      g_fake_stream_error = nil;
      g_defer_fake_stream_delivery = false;
      g_deferred_fake_streams = nil;
      g_last_fake_picker_stream = nil;
      g_fake_stream_create_count = 0;
    }
  }

  // Helper to create a fake window.
  FakeSCWindow* CreateFakeWindow(CGWindowID window_id) {
    return [[FakeSCWindow alloc] initWithID:window_id
                                      title:@""
                          owningApplication:nil
                                windowLayer:0
                                      frame:CGRectZero
                                   onScreen:YES];
  }

  // Helper to create a fake display.
  FakeSCDisplay* CreateFakeDisplay(CGDirectDisplayID display_id) {
    return [[FakeSCDisplay alloc] initWithID:display_id frame:CGRectZero];
  }

  // Triggers a picker observer update. If |window_id| is provided, the filter
  // will include that specific window (macOS 15.2+). If |display_id| is
  // provided, the filter will include that display (macOS 15.2+).
  void TriggerUpdate(std::optional<CGWindowID> window_id = std::nullopt,
                     std::optional<CGDirectDisplayID> display_id = std::nullopt,
                     SCStream* stream = nil) {
    if (@available(macOS 14.0, *)) {
      FakeSCContentFilter* filter = [[FakeSCContentFilter alloc] init];
      if (window_id.has_value()) {
        if (@available(macOS 15.2, *)) {
          filter.includedWindows = @[ CreateFakeWindow(*window_id) ];
        }
      }
      if (display_id.has_value()) {
        if (@available(macOS 15.2, *)) {
          filter.includedDisplays =
              @[ (SCDisplay*)CreateFakeDisplay(*display_id) ];
        }
      }
      [g_fake_picker.observer
          contentSharingPicker:(SCContentSharingPicker*)g_fake_picker
           didUpdateWithFilter:(SCContentFilter*)filter
                     forStream:stream];
    }
  }

  // Simulates the stream-created callback that ScreenCaptureKitDeviceMac
  // posts back to the picker after it creates an SCStream. Sends it from the
  // session's active device if there is one, and otherwise as a late callback
  // from a device the picker no longer tracks.
  void RegisterStream(DesktopMediaID::Id session_id, SCStream* stream) {
    if (@available(macOS 14.0, *)) {
      auto* picker = NativeScreenCapturePickerMac::GetInstance();
      NativeScreenCapturePickerMac::DeviceToken device = 0;  // Never issued.
      for (const auto& [token, id] : picker->active_devices_) {
        if (id == session_id) {
          device = token;
        }
      }
      picker->UpdateStreamMap(device, session_id, stream);
    }
  }

  // Creates a device for `session_id`, as production does before any stream
  // exists, then registers a fake stream for it.
  SCStream* CreateAndRegisterFakeStream(DesktopMediaID::Id session_id) {
    if (@available(macOS 14.0, *)) {
      devices_.push_back(picker_->CreateDevice(
          DesktopMediaID(DesktopMediaID::TYPE_WINDOW, session_id)));
      SCStream* fake_stream = (SCStream*)[[FakeSCStreamForPicker alloc] init];
      RegisterStream(session_id, fake_stream);
      return fake_stream;
    }
    return nil;
  }

  // Delivers a screen lock event through the public observer interface.
  void LockScreen() {
    if (@available(macOS 14.0, *)) {
      static_cast<ScreenlockObserver*>(
          NativeScreenCapturePickerMac::GetInstance())
          ->OnScreenLocked();
    }
  }

  // Returns whether the picker still holds any state for `session_id`.
  bool HasSession(DesktopMediaID::Id session_id) {
    if (@available(macOS 14.0, *)) {
      return NativeScreenCapturePickerMac::GetInstance()->sessions_.contains(
          session_id);
    }
    return false;
  }

  // Returns whether `stream` is currently registered in `stream_to_id_map_`.
  bool HasRegisteredStream(SCStream* stream) {
    if (@available(macOS 14.0, *)) {
      return NativeScreenCapturePickerMac::GetInstance()
          ->stream_to_id_map_.contains(stream);
    }
    return false;
  }

  // Makes the fake stream deliver a frame of `kTestFrameWidth` by
  // `kTestFrameHeight` pixels to every screenshot that follows.
  void SetUpFakeFrame() {
    if (@available(macOS 14.0, *)) {
      g_fake_stream_error = nil;
      CVPixelBufferRef pixel_buffer =
          CreateTestPixelBuffer(kTestFrameWidth, kTestFrameHeight);
      ASSERT_NE(pixel_buffer, nullptr);
      if (g_fake_sample_buffer) {
        CFRelease(g_fake_sample_buffer);
      }
      g_fake_sample_buffer = CreateTestSampleBuffer(pixel_buffer);
      CVPixelBufferRelease(pixel_buffer);
      ASSERT_NE(g_fake_sample_buffer, nullptr);
    }
  }

  // Takes a screenshot of `session_id` and returns it. Advancing mock time by
  // `kScreenshotFadeOutDelay` covers the initial post-picker fade-out delay;
  // repeat captures complete before the advance.
  SkBitmap CaptureScreenshotAndWait(DesktopMediaID::Id session_id) {
    if (@available(macOS 14.0, *)) {
      base::test::TestFuture<const SkBitmap&> future;
      NativeScreenCapturePickerMac::GetInstance()->CaptureScreenshot(
          session_id, future.GetCallback());
      task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
      EXPECT_TRUE(future.IsReady());
      return future.Get();
    }
    return SkBitmap();
  }

  // Runs the tasks already posted to this thread, such as a device's
  // stream-created and teardown callbacks.
  void FlushPostedTasks() {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // Starts `device` so it creates its SCStream, lets the picker register it,
  // and returns that stream.
  SCStream* StartDevice(media::VideoCaptureDevice* device) {
    if (@available(macOS 14.0, *)) {
      g_last_fake_picker_stream = nil;
      media::VideoCaptureParams params;
      params.requested_format = media::VideoCaptureFormat(
          gfx::Size(100, 100), 30.0f, media::PIXEL_FORMAT_NV12);
      device->AllocateAndStart(
          params,
          std::make_unique<
              testing::NiceMock<media::MockVideoCaptureDeviceClient>>());
      FlushPostedTasks();
      return (SCStream*)g_last_fake_picker_stream;
    }
    return nil;
  }

  void TriggerCancel() {
    if (@available(macOS 14.0, *)) {
      [g_fake_picker.observer
          contentSharingPicker:(SCContentSharingPicker*)g_fake_picker
            didCancelForStream:nil];
    }
  }

  void TriggerError(NSInteger error_code = -3801) {
    if (@available(macOS 14.0, *)) {
      NSError* error = [NSError errorWithDomain:@"com.apple.ScreenCaptureKit"
                                           code:error_code
                                       userInfo:nil];
      [g_fake_picker.observer contentSharingPickerStartDidFailWithError:error];
    }
  }

  // Opens the picker and triggers an update for the specified source type.
  DesktopMediaID::Id OpenPickerAndSelect(
      DesktopMediaID::Type type,
      std::optional<CGWindowID> window_id = std::nullopt,
      base::OnceCallback<void(DesktopMediaID::Id)> stop_audio_callback =
          base::DoNothing()) {
    DesktopMediaID::Id id = 0;
    if (@available(macOS 14.0, *)) {
      base::RunLoop run_loop;
      picker_->Open(type, base::DoNothing(),
                    base::BindLambdaForTesting([&](Source source) {
                      id = source.id;
                      run_loop.Quit();
                    }),
                    base::DoNothing(), base::DoNothing(),
                    std::move(stop_audio_callback));
      TriggerUpdate(window_id);
      run_loop.Run();
    }
    return id;
  }

  // Opens the screen picker and triggers an update for `display_id`.
  DesktopMediaID::Id OpenPickerAndSelectDisplay(CGDirectDisplayID display_id) {
    DesktopMediaID::Id id = 0;
    if (@available(macOS 15.2, *)) {
      base::RunLoop run_loop;
      picker_->Open(DesktopMediaID::TYPE_SCREEN, base::DoNothing(),
                    base::BindLambdaForTesting([&](Source source) {
                      id = source.id;
                      run_loop.Quit();
                    }),
                    base::DoNothing(), base::DoNothing(), base::DoNothing());
      TriggerUpdate(/*window_id=*/std::nullopt, display_id);
      run_loop.Run();
    }
    return id;
  }

  // Calls GetApplicationAudioCaptureId and verifies the result.
  void VerifyApplicationAudioCaptureId(
      DesktopMediaID::Id session_id,
      const std::optional<std::string>& expected_bundle_id) {
    base::test::TestFuture<
        const std::optional<desktop_capture::ApplicationAudioCaptureId>&>
        future;
    picker_->GetApplicationAudioCaptureId(session_id, future.GetCallback());
    const auto& capture_id = future.Get();
    if (expected_bundle_id.has_value()) {
      ASSERT_TRUE(capture_id.has_value());
      EXPECT_EQ(capture_id->bundle_id, *expected_bundle_id);
    } else {
      EXPECT_FALSE(capture_id.has_value());
    }
  }

 protected:
  explicit NativeScreenCapturePickerMacTest(
      base::test::ScopedFeatureList feature_list)
      : feature_list_(std::move(feature_list)),
        task_environment_(base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  // Declared before `task_environment_` so feature overrides are installed
  // before background threads start and torn down after they stop.
  base::test::ScopedFeatureList feature_list_;
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<NativeScreenCapturePicker> picker_;
  // Devices created by CreateAndRegisterFakeStream().
  std::vector<std::unique_ptr<media::VideoCaptureDevice>> devices_;
  std::unique_ptr<base::apple::ScopedObjCClassSwizzler> picker_swizzler_;
  std::unique_ptr<base::apple::ScopedObjCClassSwizzler>
      ns_running_app_swizzler_;
  std::unique_ptr<base::apple::ScopedObjCClassSwizzler> stream_swizzler_;
};

TEST_F(NativeScreenCapturePickerMacTest, OpenCallsSystemPickerForScreen) {
  if (@available(macOS 14.0, *)) {
    picker_->Open(
        DesktopMediaID::TYPE_SCREEN,
        base::BindOnce([](DesktopMediaID::Id id) { EXPECT_EQ(id, 1); }),
        base::DoNothing(), base::DoNothing(), base::DoNothing(),
        base::DoNothing());

    EXPECT_TRUE(g_fake_picker.active);
    EXPECT_EQ(g_fake_picker.lastPresentedContentStyle,
              SCShareableContentStyleDisplay);
    EXPECT_EQ([g_fake_picker.maximumStreamCount intValue], 50);
    EXPECT_EQ(g_fake_picker.defaultConfiguration.allowedPickerModes,
              SCContentSharingPickerModeSingleDisplay);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, OpenCallsSystemPickerForWindow) {
  if (@available(macOS 14.0, *)) {
    picker_->Open(
        DesktopMediaID::TYPE_WINDOW,
        base::BindOnce([](DesktopMediaID::Id id) { EXPECT_EQ(id, 1); }),
        base::DoNothing(), base::DoNothing(), base::DoNothing(),
        base::DoNothing());

    EXPECT_TRUE(g_fake_picker.active);
    EXPECT_EQ(g_fake_picker.lastPresentedContentStyle,
              SCShareableContentStyleWindow);
    EXPECT_EQ([g_fake_picker.maximumStreamCount intValue], 50);
    EXPECT_EQ(g_fake_picker.defaultConfiguration.allowedPickerModes,
              SCContentSharingPickerModeSingleWindow);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, ObserverUpdateCallback) {
  if (@available(macOS 14.0, *)) {
    DesktopMediaID::Id captured_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    EXPECT_EQ(captured_id, 1);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, ObserverUpdatePopulatesDisplayId) {
  if (@available(macOS 15.2, *)) {
    Source selected_source;
    base::RunLoop run_loop;
    picker_->Open(DesktopMediaID::TYPE_SCREEN, base::DoNothing(),
                  base::BindLambdaForTesting([&](Source source) {
                    selected_source = source;
                    run_loop.Quit();
                  }),
                  base::DoNothing(), base::DoNothing(), base::DoNothing());
    constexpr CGDirectDisplayID kTestDisplayId = 42;
    TriggerUpdate(/*window_id=*/std::nullopt, kTestDisplayId);
    run_loop.Run();

    EXPECT_EQ(selected_source.id, 1);
    EXPECT_EQ(selected_source.display_id, kTestDisplayId);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, CleanupLogic) {
  if (@available(macOS 14.0, *)) {
    DesktopMediaID::Id id = OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);

    // Use CreateDevice to ensure the picker stays active.
    DesktopMediaID device_id(DesktopMediaID::TYPE_SCREEN, id);
    auto device = picker_->CreateDevice(device_id);
    EXPECT_TRUE(g_fake_picker.active);

    picker_->Close(device_id);
    EXPECT_FALSE(g_fake_picker.active);
    EXPECT_TRUE(HasSession(id));

    // Non-retained sessions keep their content filter for the 60-second grace
    // period in case the stream restarts (e.g., on `applyConstraints()`).
    task_environment_.FastForwardBy(base::Seconds(59));
    EXPECT_TRUE(HasSession(id));

    // Fast forward so CleanupContentFilter has a chance to run.
    task_environment_.FastForwardBy(base::Seconds(1));
    EXPECT_FALSE(HasSession(id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest, DeactivateOnlyWhenLastDeviceClosed) {
  if (@available(macOS 14.0, *)) {
    DesktopMediaID::Id id1 = OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    DesktopMediaID device_id1(DesktopMediaID::TYPE_SCREEN, id1);
    auto device1 = picker_->CreateDevice(device_id1);

    DesktopMediaID::Id id2 = OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    DesktopMediaID device_id2(DesktopMediaID::TYPE_SCREEN, id2);
    auto device2 = picker_->CreateDevice(device_id2);

    EXPECT_TRUE(g_fake_picker.active);

    picker_->Close(device_id1);
    EXPECT_TRUE(g_fake_picker.active);

    picker_->Close(device_id2);
    EXPECT_FALSE(g_fake_picker.active);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, MultipleOpenCalls) {
  if (@available(macOS 14.0, *)) {
    EXPECT_EQ(OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN), 1);
    EXPECT_EQ(OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW), 2);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       SecondOpenIsRejectedWhilePickerIsShowing) {
  if (@available(macOS 14.0, *)) {
    std::optional<DesktopMediaID::Id> first_selected_id;
    bool first_error_called = false;
    picker_->Open(
        DesktopMediaID::TYPE_WINDOW,
        base::BindOnce([](DesktopMediaID::Id id) { EXPECT_EQ(id, 1); }),
        base::BindLambdaForTesting(
            [&](Source source) { first_selected_id = source.id; }),
        base::DoNothing(),
        base::BindLambdaForTesting([&]() { first_error_called = true; }),
        base::DoNothing());

    // A second request arrives while the system picker is still showing for
    // the first one.
    bool second_created_called = false;
    bool second_selected_called = false;
    bool second_error_called = false;
    picker_->Open(
        DesktopMediaID::TYPE_WINDOW,
        base::BindLambdaForTesting(
            [&](DesktopMediaID::Id id) { second_created_called = true; }),
        base::BindLambdaForTesting(
            [&](Source source) { second_selected_called = true; }),
        base::DoNothing(),
        base::BindLambdaForTesting([&]() { second_error_called = true; }),
        base::DoNothing());
    EXPECT_FALSE(second_created_called);
    EXPECT_TRUE(second_error_called);

    // The user makes a selection in the system picker. It must be delivered to
    // the original request that opened the picker.
    TriggerUpdate();
    base::RunLoop fence_run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, fence_run_loop.QuitClosure());
    fence_run_loop.Run();

    ASSERT_TRUE(first_selected_id.has_value());
    EXPECT_EQ(*first_selected_id, 1);
    EXPECT_FALSE(first_error_called);
    EXPECT_FALSE(second_selected_called);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, OpenAfterCancel) {
  if (@available(macOS 14.0, *)) {
    base::RunLoop cancel_run_loop;
    picker_->Open(
        DesktopMediaID::TYPE_WINDOW,
        base::BindOnce([](DesktopMediaID::Id id) { EXPECT_EQ(id, 1); }),
        base::DoNothing(), cancel_run_loop.QuitClosure(), base::DoNothing(),
        base::DoNothing());
    TriggerCancel();
    cancel_run_loop.Run();

    // After the first request is cancelled, a new request can be served.
    EXPECT_EQ(OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW), 2);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, OpenAfterClose) {
  if (@available(macOS 14.0, *)) {
    DesktopMediaID::Id id1 = 0;
    bool selected_called = false;
    bool cancel_called = false;
    bool error_called = false;
    picker_->Open(
        DesktopMediaID::TYPE_WINDOW,
        base::BindLambdaForTesting([&](DesktopMediaID::Id id) { id1 = id; }),
        base::BindLambdaForTesting(
            [&](Source source) { selected_called = true; }),
        base::BindLambdaForTesting([&]() { cancel_called = true; }),
        base::BindLambdaForTesting([&]() { error_called = true; }),
        base::DoNothing());
    EXPECT_EQ(id1, 1);

    // Closing the active session while the picker is still open clears the
    // in-flight request.
    picker_->Close(DesktopMediaID(DesktopMediaID::TYPE_WINDOW, id1));

    // Fast-forward past the cleanup timer so the closed session is erased.
    task_environment_.FastForwardBy(base::Seconds(60));

    // Late observer callbacks for the closed session are ignored.
    TriggerUpdate();
    TriggerCancel();
    base::RunLoop fence_run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, fence_run_loop.QuitClosure());
    fence_run_loop.Run();
    EXPECT_FALSE(selected_called);
    EXPECT_FALSE(cancel_called);
    EXPECT_FALSE(error_called);

    // A subsequent request can now be served.
    EXPECT_EQ(OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW), 2);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       DetectsPrimaryApplicationOnFirstUpdate) {
  if (@available(macOS 15.2, *)) {
    const CGWindowID kWindowId = 101;
    const std::string kExpectedBundleId = "com.example.app";
    GetBundleMap()[kWindowId] = kExpectedBundleId;

    OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW, kWindowId);
    ASSERT_NO_FATAL_FAILURE(
        VerifyApplicationAudioCaptureId(1, kExpectedBundleId));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       TriggersStopAudioWhenPrimaryAppIsRemoved) {
  if (@available(macOS 15.2, *)) {
    base::RunLoop stop_audio_run_loop;
    const CGWindowID kWindowA = 101;
    const CGWindowID kWindowB = 102;
    GetBundleMap()[kWindowA] = "com.example.AppA";
    GetBundleMap()[kWindowB] = "com.example.AppB";

    DesktopMediaID::Id session_id = OpenPickerAndSelect(
        DesktopMediaID::TYPE_WINDOW, kWindowA,
        base::BindLambdaForTesting([&](DesktopMediaID::Id id) {
          EXPECT_EQ(id, 1);
          stop_audio_run_loop.Quit();
        }));
    SCStream* fake_stream = CreateAndRegisterFakeStream(session_id);
    TriggerUpdate(kWindowB, /*display_id=*/std::nullopt, fake_stream);

    stop_audio_run_loop.Run();
    EXPECT_TRUE(true);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       MaintainsAudioIfPrimaryAppStillPresent) {
  if (@available(macOS 15.2, *)) {
    bool stop_audio_called = false;
    const CGWindowID kWindowA = 101;
    const CGWindowID kWindowB = 102;
    GetBundleMap()[kWindowA] = "com.example.AppA";
    GetBundleMap()[kWindowB] = "com.example.AppB";

    DesktopMediaID::Id session_id = OpenPickerAndSelect(
        DesktopMediaID::TYPE_WINDOW, kWindowA,
        base::BindLambdaForTesting(
            [&](DesktopMediaID::Id id) { stop_audio_called = true; }));
    SCStream* fake_stream = CreateAndRegisterFakeStream(session_id);

    // Update with both windows (A and B).
    FakeSCContentFilter* filter = [[FakeSCContentFilter alloc] init];
    filter.includedWindows =
        @[ CreateFakeWindow(kWindowA), CreateFakeWindow(kWindowB) ];
    [g_fake_picker.observer
        contentSharingPicker:(SCContentSharingPicker*)g_fake_picker
         didUpdateWithFilter:(SCContentFilter*)filter
                   forStream:fake_stream];

    base::RunLoop fence_run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, fence_run_loop.QuitClosure());
    fence_run_loop.Run();

    EXPECT_FALSE(stop_audio_called);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, SequentialOpenCalls) {
  if (@available(macOS 15.2, *)) {
    const CGWindowID kWindow1 = 101;
    const std::string kBundle1 = "com.example.app1";
    GetBundleMap()[kWindow1] = kBundle1;

    OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW, kWindow1);
    ASSERT_NO_FATAL_FAILURE(VerifyApplicationAudioCaptureId(1, kBundle1));

    const CGWindowID kWindow2 = 102;
    const std::string kBundle2 = "com.example.app2";
    GetBundleMap()[kWindow2] = kBundle2;

    OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW, kWindow2);
    ASSERT_NO_FATAL_FAILURE(VerifyApplicationAudioCaptureId(1, kBundle1));
    ASSERT_NO_FATAL_FAILURE(VerifyApplicationAudioCaptureId(2, kBundle2));
  }
}

TEST_F(NativeScreenCapturePickerMacTest, CaptureScreenshotSuccess) {
  if (@available(macOS 14.0, *)) {
    // 1. Create a fake session.
    const CGWindowID kWindowId = 101;
    DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW, kWindowId);

    // 2. Set up fake CMSampleBuffer.
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    // 3. Trigger CaptureScreenshot.
    base::test::TestFuture<const SkBitmap&> future;
    NativeScreenCapturePickerMac::GetInstance()->CaptureScreenshot(
        session_id, future.GetCallback());

    // 4. Fast forward delayed capture trigger.
    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);

    // 5. Verify screenshot was captured and has correct size.
    const SkBitmap& bitmap = future.Get();
    EXPECT_FALSE(bitmap.drawsNothing());
    EXPECT_EQ(bitmap.width(), kTestFrameWidth);
    EXPECT_EQ(bitmap.height(), kTestFrameHeight);
    EXPECT_FALSE(g_fake_picker.active);

    // 6. A session that is not retained is released after its screenshot.
    EXPECT_FALSE(HasSession(session_id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest, CaptureScreenshotError) {
  if (@available(macOS 14.0, *)) {
    // 1. Create a fake session.
    const CGWindowID kWindowId = 101;
    DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW, kWindowId);

    // 2. Set up error.
    if (g_fake_sample_buffer) {
      CFRelease(g_fake_sample_buffer);
      g_fake_sample_buffer = nil;
    }
    g_fake_stream_error = [NSError errorWithDomain:@"TestDomain"
                                              code:-1
                                          userInfo:nil];

    // 3. Trigger CaptureScreenshot.
    base::test::TestFuture<const SkBitmap&> future;
    NativeScreenCapturePickerMac::GetInstance()->CaptureScreenshot(
        session_id, future.GetCallback());

    // 4. Fast forward delayed capture trigger.
    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);

    // 5. Verify it returns an empty bitmap.
    const SkBitmap& bitmap = future.Get();
    EXPECT_TRUE(bitmap.drawsNothing());
    EXPECT_FALSE(g_fake_picker.active);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, CaptureScreenshotInvalidSession) {
  if (@available(macOS 14.0, *)) {
    // Trigger CaptureScreenshot on a non-existent session.
    base::test::TestFuture<const SkBitmap&> future;
    NativeScreenCapturePickerMac::GetInstance()->CaptureScreenshot(
        999, future.GetCallback());

    // Should return immediately with empty bitmap (no task delay).
    ASSERT_TRUE(future.IsReady());
    const SkBitmap& bitmap = future.Get();
    EXPECT_TRUE(bitmap.drawsNothing());
    EXPECT_FALSE(g_fake_picker.active);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, CancelPickerDeactivatesSystemPicker) {
  if (@available(macOS 14.0, *)) {
    base::RunLoop cancel_run_loop;
    picker_->Open(DesktopMediaID::TYPE_SCREEN, base::DoNothing(),
                  base::DoNothing(),
                  base::BindLambdaForTesting([&]() { cancel_run_loop.Quit(); }),
                  base::DoNothing(), base::DoNothing());

    EXPECT_TRUE(g_fake_picker.active);

    [g_fake_picker.observer
        contentSharingPicker:(SCContentSharingPicker*)g_fake_picker
          didCancelForStream:nil];

    cancel_run_loop.Run();
    EXPECT_FALSE(g_fake_picker.active);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, OpenExcludesHiddenWindows) {
  if (@available(macOS 14.0, *)) {
    // Ensure NSApplication is initialized so created NSWindows are tracked in
    // [NSApp windows].
    [NSApplication sharedApplication];

    NSWindow* hidden_window =
        [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 400, 300)
                                    styleMask:NSWindowStyleMaskTitled
                                      backing:NSBackingStoreBuffered
                                        defer:NO];
    [hidden_window setReleasedWhenClosed:NO];
    [hidden_window orderOut:nil];
    ASSERT_FALSE([hidden_window isVisible]);
    ASSERT_GT([hidden_window windowNumber], 0);

    NSWindow* visible_window =
        [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 400, 300)
                                    styleMask:NSWindowStyleMaskTitled
                                      backing:NSBackingStoreBuffered
                                        defer:NO];
    [visible_window setReleasedWhenClosed:NO];
    [visible_window orderFront:nil];
    ASSERT_TRUE([visible_window isVisible]);
    ASSERT_GT([visible_window windowNumber], 0);

    picker_->Open(DesktopMediaID::TYPE_WINDOW, base::DoNothing(),
                  base::DoNothing(), base::DoNothing(), base::DoNothing(),
                  base::DoNothing());

    NSArray<NSNumber*>* excluded_ids =
        g_fake_picker.defaultConfiguration.excludedWindowIDs;
    EXPECT_TRUE([excluded_ids containsObject:@([hidden_window windowNumber])]);
    EXPECT_FALSE(
        [excluded_ids containsObject:@([visible_window windowNumber])]);

    [hidden_window close];
    [visible_window close];
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       CloseImmediatelyReleasesStreamReference) {
  if (@available(macOS 14.0, *)) {
    DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW);
    DesktopMediaID device_id(DesktopMediaID::TYPE_WINDOW, session_id);

    __weak SCStream* weak_stream = nil;
    @autoreleasepool {
      SCStream* fake_stream = CreateAndRegisterFakeStream(session_id);
      weak_stream = fake_stream;
      ASSERT_NE(weak_stream, nil);
      picker_->Close(device_id);
    }
    // The SCStream reference should be released immediately on Close()
    // without waiting for the 60-second filter cleanup timer.
    EXPECT_EQ(weak_stream, nil);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       OnScreenLockedClearsCachedSessionsImmediately) {
  if (@available(macOS 15.2, *)) {
    const CGWindowID kWindowId = 101;
    const std::string kExpectedBundleId = "com.example.app";
    GetBundleMap()[kWindowId] = kExpectedBundleId;

    DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW, kWindowId);
    DesktopMediaID device_id(DesktopMediaID::TYPE_WINDOW, session_id);
    auto device = picker_->CreateDevice(device_id);
    picker_->Close(device_id);

    // Before the 60-second timer expires, the session is still cached.
    ASSERT_NO_FATAL_FAILURE(
        VerifyApplicationAudioCaptureId(session_id, kExpectedBundleId));

    // Locking the screen should immediately clear cached sessions without
    // waiting for the 60-second timer.
    LockScreen();
    ASSERT_NO_FATAL_FAILURE(
        VerifyApplicationAudioCaptureId(session_id, std::nullopt));
    EXPECT_FALSE(g_fake_picker.active);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       LateStreamCallbackAfterCloseDoesNotRetainStream) {
  if (@available(macOS 14.0, *)) {
    DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW);
    DesktopMediaID device_id(DesktopMediaID::TYPE_WINDOW, session_id);
    auto device = picker_->CreateDevice(device_id);
    picker_->Close(device_id);

    __weak SCStream* weak_stream = nil;
    @autoreleasepool {
      SCStream* fake_stream = (SCStream*)[[FakeSCStreamForPicker alloc] init];
      weak_stream = fake_stream;
      // The device's stream-created callback is posted, so it can arrive
      // after Close(). It must not register the stream at that point.
      RegisterStream(session_id, fake_stream);
    }
    EXPECT_EQ(weak_stream, nil);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       CloseAfterScreenLockDoesNotScheduleCleanup) {
  if (@available(macOS 14.0, *)) {
    DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW);
    DesktopMediaID device_id(DesktopMediaID::TYPE_WINDOW, session_id);
    auto device = picker_->CreateDevice(device_id);

    // In production, VideoCaptureManager's Close() reaches the picker after
    // the picker has already handled the lock.
    LockScreen();
    const size_t pending_tasks =
        task_environment_.GetPendingMainThreadTaskCount();
    picker_->Close(device_id);

    // Close() must not recreate the purged session and start a new 60-second
    // cleanup timer for it.
    EXPECT_EQ(task_environment_.GetPendingMainThreadTaskCount(), pending_tasks);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       OnScreenLockedClearsStateBeforeRunningCancelCallback) {
  if (@available(macOS 14.0, *)) {
    bool reopened = false;
    picker_->Open(DesktopMediaID::TYPE_WINDOW, base::DoNothing(),
                  base::DoNothing(), base::BindLambdaForTesting([&]() {
                    // A cancel callback may start a new request right away.
                    picker_->Open(
                        DesktopMediaID::TYPE_WINDOW,
                        base::BindLambdaForTesting(
                            [&](DesktopMediaID::Id) { reopened = true; }),
                        base::DoNothing(), base::DoNothing(), base::DoNothing(),
                        base::DoNothing());
                  }),
                  base::DoNothing(), base::DoNothing());
    ASSERT_TRUE(g_fake_picker.active);

    LockScreen();

    // The picker opened from the cancel callback must survive the lock
    // handler's cleanup.
    EXPECT_TRUE(reopened);
    EXPECT_TRUE(g_fake_picker.active);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       ClosingOtherSessionKeepsPendingPickerActive) {
  if (@available(macOS 14.0, *)) {
    DesktopMediaID::Id first_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW);
    DesktopMediaID first_device_id(DesktopMediaID::TYPE_WINDOW, first_id);
    auto device = picker_->CreateDevice(first_device_id);

    // Open a second picker and leave it waiting for the user.
    picker_->Open(DesktopMediaID::TYPE_WINDOW, base::DoNothing(),
                  base::DoNothing(), base::DoNothing(), base::DoNothing(),
                  base::DoNothing());
    ASSERT_TRUE(g_fake_picker.active);

    // Closing the first session leaves no active sources, but the second
    // picker is still waiting for a choice and must stay up.
    picker_->Close(first_device_id);
    EXPECT_TRUE(g_fake_picker.active);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       CreateDeviceAfterScreenLockReturnsNull) {
  if (@available(macOS 14.0, *)) {
    DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW);
    DesktopMediaID device_id(DesktopMediaID::TYPE_WINDOW, session_id);

    // The lock and the launcher's Close() can both reach the picker before
    // the in-flight device launch calls CreateDevice().
    LockScreen();
    picker_->Close(device_id);
    auto device = picker_->CreateDevice(device_id);

    // CreateDevice() must not bring the session back, mark the source active,
    // or turn the picker back on while the screen is locked.
    EXPECT_FALSE(device);
    EXPECT_FALSE(g_fake_picker.active);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RetainSessionForScreenshotsUnknownIdReturnsFalse) {
  if (@available(macOS 14.0, *)) {
    constexpr DesktopMediaID::Id kUnknownSessionId = 999;
    EXPECT_FALSE(
        NativeScreenCapturePickerMac::GetInstance()
            ->RetainSessionForScreenshots(kUnknownSessionId, kTestIdleTimeout));

    // A rejected call must not leave a session behind for the unknown id.
    EXPECT_FALSE(HasSession(kUnknownSessionId));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RetainSessionForScreenshotsWithoutFilterReturnsFalse) {
  if (@available(macOS 14.0, *)) {
    // Open the picker without selecting anything, so that the session exists
    // but has no content filter yet.
    DesktopMediaID::Id session_id = 0;
    picker_->Open(DesktopMediaID::TYPE_SCREEN,
                  base::BindLambdaForTesting(
                      [&](DesktopMediaID::Id id) { session_id = id; }),
                  base::DoNothing(), base::DoNothing(), base::DoNothing(),
                  base::DoNothing());
    ASSERT_TRUE(HasSession(session_id));

    EXPECT_FALSE(
        NativeScreenCapturePickerMac::GetInstance()
            ->RetainSessionForScreenshots(session_id, kTestIdleTimeout));

    // No idle timer was started, so the pending picker request keeps its
    // session.
    task_environment_.FastForwardBy(kTestIdleTimeout);
    EXPECT_TRUE(HasSession(session_id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RetainSessionForScreenshotsRejectsNonPositiveIdleTimeout) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();

    EXPECT_FALSE(
        picker_mac->RetainSessionForScreenshots(session_id, base::TimeDelta()));
    EXPECT_FALSE(
        picker_mac->RetainSessionForScreenshots(session_id, -kTestIdleTimeout));

    // The rejected calls leave the session as it was, so it can still be
    // retained.
    EXPECT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RetainedSessionIsReleasedAfterIdleTimeout) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        NativeScreenCapturePickerMac::GetInstance()
            ->RetainSessionForScreenshots(session_id, kTestIdleTimeout));

    task_environment_.FastForwardBy(kTestIdleTimeout - base::Seconds(1));
    EXPECT_TRUE(HasSession(session_id));
    EXPECT_TRUE(g_fake_picker.active);

    task_environment_.FastForwardBy(base::Seconds(1));
    EXPECT_FALSE(HasSession(session_id));
    EXPECT_FALSE(g_fake_picker.active);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RetainedSessionExpirationKeepsPickerActiveDuringLiveCapture) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id live_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    const DesktopMediaID live_device_id(DesktopMediaID::TYPE_SCREEN, live_id);
    auto live_device = picker_->CreateDevice(live_device_id);
    ASSERT_TRUE(live_device);

    const DesktopMediaID::Id retained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        NativeScreenCapturePickerMac::GetInstance()
            ->RetainSessionForScreenshots(retained_id, kTestIdleTimeout));

    task_environment_.FastForwardBy(kTestIdleTimeout);
    EXPECT_FALSE(HasSession(retained_id));
    EXPECT_TRUE(HasSession(live_id));
    EXPECT_TRUE(g_fake_picker.active);

    picker_->Close(live_device_id);
    EXPECT_FALSE(g_fake_picker.active);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RetainSessionForScreenshotsRejectsActiveDevice) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    const DesktopMediaID device_id(DesktopMediaID::TYPE_SCREEN, session_id);
    auto device = picker_->CreateDevice(device_id);
    ASSERT_TRUE(device);

    EXPECT_FALSE(
        NativeScreenCapturePickerMac::GetInstance()
            ->RetainSessionForScreenshots(session_id, kTestIdleTimeout));

    // No idle timer was started, so the live capture keeps its session and
    // leaves the picker active.
    task_environment_.FastForwardBy(kTestIdleTimeout);
    EXPECT_TRUE(HasSession(session_id));
    EXPECT_TRUE(g_fake_picker.active);

    picker_->Close(device_id);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       CreateDeviceReturnsNullForRetainedSession) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        NativeScreenCapturePickerMac::GetInstance()
            ->RetainSessionForScreenshots(session_id, kTestIdleTimeout));

    const DesktopMediaID device_id(DesktopMediaID::TYPE_SCREEN, session_id);
    EXPECT_FALSE(picker_->CreateDevice(device_id));

    // The rejected `CreateDevice()` must not stop the idle timer or mark the
    // session active.
    task_environment_.FastForwardBy(kTestIdleTimeout - base::Seconds(1));
    EXPECT_TRUE(HasSession(session_id));
    EXPECT_TRUE(g_fake_picker.active);

    task_environment_.FastForwardBy(base::Seconds(1));
    EXPECT_FALSE(HasSession(session_id));
    EXPECT_FALSE(g_fake_picker.active);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RetainSessionForScreenshotsClampsIdleTimeout) {
  if (@available(macOS 14.0, *)) {
    const base::TimeDelta default_max_idle_timeout =
        media::kMacNativeScreenCapturePickerSessionCacheMaxIdleTimeout
            .default_value;
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(NativeScreenCapturePickerMac::GetInstance()
                    ->RetainSessionForScreenshots(
                        session_id, default_max_idle_timeout + base::Hours(1)));

    task_environment_.FastForwardBy(default_max_idle_timeout -
                                    base::Seconds(1));
    EXPECT_TRUE(HasSession(session_id));
    EXPECT_TRUE(g_fake_picker.active);

    // The session is released at the default maximum, not at the longer
    // timeout that was requested.
    task_environment_.FastForwardBy(base::Seconds(1));
    EXPECT_FALSE(HasSession(session_id));
    EXPECT_FALSE(g_fake_picker.active);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RetainedSessionServesRepeatedScreenshots) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        NativeScreenCapturePickerMac::GetInstance()
            ->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    for (int i = 0; i < 2; ++i) {
      SCOPED_TRACE(i);
      const SkBitmap bitmap = CaptureScreenshotAndWait(session_id);
      EXPECT_FALSE(bitmap.drawsNothing());
      EXPECT_EQ(bitmap.width(), kTestFrameWidth);
      EXPECT_EQ(bitmap.height(), kTestFrameHeight);

      // The session keeps its content filter for the next screenshot while
      // leaving `SCContentSharingPicker.active` off (the filter itself retains
      // ScreenCaptureKit authorization across `SCStream` instances).
      EXPECT_TRUE(HasSession(session_id));
      EXPECT_FALSE(g_fake_picker.active);
    }
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       ScreenshotRestartsIdleTimerOfRetainedSession) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        NativeScreenCapturePickerMac::GetInstance()
            ->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    // Take a screenshot shortly before the session would be released.
    task_environment_.FastForwardBy(kTestIdleTimeout - base::Seconds(1));
    ASSERT_TRUE(HasSession(session_id));
    EXPECT_FALSE(CaptureScreenshotAndWait(session_id).drawsNothing());

    // The idle timeout is counted from when that screenshot completed.
    task_environment_.FastForwardBy(kTestIdleTimeout - base::Milliseconds(1));
    EXPECT_TRUE(HasSession(session_id));

    task_environment_.FastForwardBy(base::Milliseconds(1));
    EXPECT_FALSE(HasSession(session_id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       CaptureScreenshotJustBeforeIdleTimeoutSucceeds) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        NativeScreenCapturePickerMac::GetInstance()
            ->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    // Request a screenshot with less than `kScreenshotFadeOutDelay` left before
    // the idle timeout would have fired.
    task_environment_.FastForwardBy(kTestIdleTimeout - base::Milliseconds(100));
    ASSERT_TRUE(HasSession(session_id));
    EXPECT_FALSE(CaptureScreenshotAndWait(session_id).drawsNothing());
    EXPECT_TRUE(HasSession(session_id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       FailedScreenshotReleasesRetainedSession) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        NativeScreenCapturePickerMac::GetInstance()
            ->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    g_fake_stream_error = [NSError errorWithDomain:@"TestDomain"
                                              code:-1
                                          userInfo:nil];

    EXPECT_TRUE(CaptureScreenshotAndWait(session_id).drawsNothing());

    // A session that cannot be captured is not kept, so that its next
    // screenshot goes through the picker again.
    EXPECT_FALSE(HasSession(session_id));
    EXPECT_FALSE(g_fake_picker.active);

    // Even if subsequent streams would succeed, the released session can no
    // longer produce frames.
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());
    EXPECT_TRUE(CaptureScreenshotAndWait(session_id).drawsNothing());
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       ScreenshotTimeoutReleasesRetainedSession) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        NativeScreenCapturePickerMac::GetInstance()
            ->RetainSessionForScreenshots(session_id, kTestIdleTimeout));

    // With no fake frame and no error, `EphemeralFrameGrabber` times out after
    // `kScreenshotTimeout` and returns an empty bitmap.
    base::test::TestFuture<const SkBitmap&> future;
    NativeScreenCapturePickerMac::GetInstance()->CaptureScreenshot(
        session_id, future.GetCallback());
    task_environment_.FastForwardBy(kScreenshotFadeOutDelay +
                                    kScreenshotTimeout);

    ASSERT_TRUE(future.IsReady());
    EXPECT_TRUE(future.Get().drawsNothing());
    EXPECT_FALSE(HasSession(session_id));
    EXPECT_FALSE(g_fake_picker.active);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       CloseReleasesRetainedSessionImmediately) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        NativeScreenCapturePickerMac::GetInstance()
            ->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    picker_->Close(DesktopMediaID(DesktopMediaID::TYPE_SCREEN, session_id));

    // Unlike live capture devices, retained sessions are dropped right away
    // without a 60-second grace period.
    EXPECT_FALSE(HasSession(session_id));
    EXPECT_FALSE(g_fake_picker.active);
    EXPECT_TRUE(CaptureScreenshotAndWait(session_id).drawsNothing());
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       CloseDuringInFlightScreenshotDoesNotResurrectRetainedSession) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());
    g_defer_fake_stream_delivery = true;

    base::test::TestFuture<const SkBitmap&> first_future;
    base::test::TestFuture<const SkBitmap&> second_future;
    picker_mac->CaptureScreenshot(session_id, first_future.GetCallback());
    picker_mac->CaptureScreenshot(session_id, second_future.GetCallback());
    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    ASSERT_EQ(g_deferred_fake_streams.count, 1u);
    ASSERT_FALSE(first_future.IsReady());
    ASSERT_FALSE(second_future.IsReady());

    // Closing the session drops it while the stream is still running and
    // resolves every coalesced callback immediately with an empty bitmap.
    picker_->Close(DesktopMediaID(DesktopMediaID::TYPE_SCREEN, session_id));
    EXPECT_FALSE(HasSession(session_id));
    ASSERT_TRUE(first_future.IsReady());
    ASSERT_TRUE(second_future.IsReady());
    EXPECT_TRUE(first_future.Get().drawsNothing());
    EXPECT_TRUE(second_future.Get().drawsNothing());

    // Completing the in-flight frame after the session was closed drops the
    // frame without resurrecting the session.
    [g_deferred_fake_streams[0] deliverFakeFrame];
    EXPECT_FALSE(HasSession(session_id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       ScreenLockDuringInFlightScreenshotDoesNotKeepRetainedSession) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        NativeScreenCapturePickerMac::GetInstance()
            ->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());
    g_defer_fake_stream_delivery = true;

    base::test::TestFuture<const SkBitmap&> future;
    NativeScreenCapturePickerMac::GetInstance()->CaptureScreenshot(
        session_id, future.GetCallback());
    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    ASSERT_EQ(g_deferred_fake_streams.count, 1u);
    ASSERT_FALSE(future.IsReady());

    LockScreen();
    EXPECT_FALSE(HasSession(session_id));
    ASSERT_TRUE(future.IsReady());
    EXPECT_TRUE(future.Get().drawsNothing());

    // Completing the in-flight frame after a screen lock drops the frame and
    // leaves the session cleared.
    [g_deferred_fake_streams[0] deliverFakeFrame];
    EXPECT_FALSE(HasSession(session_id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       FirstScreenshotWaitsForFadeOutAndRepeatSkipsDelay) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    // The first screenshot after picking waits `kScreenshotFadeOutDelay` so the
    // system picker UI finishes fading out.
    base::test::TestFuture<const SkBitmap&> first_future;
    picker_mac->CaptureScreenshot(session_id, first_future.GetCallback());
    EXPECT_FALSE(first_future.IsReady());

    task_environment_.FastForwardBy(kScreenshotFadeOutDelay -
                                    base::Milliseconds(1));
    EXPECT_FALSE(first_future.IsReady());

    task_environment_.FastForwardBy(base::Milliseconds(1));
    ASSERT_TRUE(first_future.IsReady());
    EXPECT_FALSE(first_future.Get().drawsNothing());
    EXPECT_EQ(first_future.Get().width(), kTestFrameWidth);
    EXPECT_EQ(first_future.Get().height(), kTestFrameHeight);

    // Repeat screenshots on the retained session skip the fade-out delay and
    // start capturing immediately without advancing the clock.
    for (int i = 0; i < 2; ++i) {
      SCOPED_TRACE(i);
      base::test::TestFuture<const SkBitmap&> repeat_future;
      picker_mac->CaptureScreenshot(session_id, repeat_future.GetCallback());
      ASSERT_TRUE(repeat_future.IsReady());
      EXPECT_FALSE(repeat_future.Get().drawsNothing());
      EXPECT_EQ(repeat_future.Get().width(), kTestFrameWidth);
      EXPECT_EQ(repeat_future.Get().height(), kTestFrameHeight);
      EXPECT_TRUE(HasSession(session_id));
      EXPECT_FALSE(g_fake_picker.active);
    }
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RepeatScreenshotStartsStreamImmediatelyAndRestartsIdleTimer) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    // Complete the initial screenshot so `has_captured_screenshot` is set.
    ASSERT_FALSE(CaptureScreenshotAndWait(session_id).drawsNothing());

    // Advance until 1 ms before the idle timeout expires, then start a repeat
    // screenshot whose frame delivery is deferred.
    task_environment_.FastForwardBy(kTestIdleTimeout - base::Milliseconds(1));
    ASSERT_TRUE(HasSession(session_id));
    g_defer_fake_stream_delivery = true;

    base::test::TestFuture<const SkBitmap&> repeat_future;
    picker_mac->CaptureScreenshot(session_id, repeat_future.GetCallback());

    // The `SCStream` starts immediately, without advancing the clock for
    // `kScreenshotFadeOutDelay`, and the idle timer is restarted so the session
    // survives while waiting for ScreenCaptureKit to deliver the frame.
    ASSERT_EQ(g_deferred_fake_streams.count, 1u);
    EXPECT_FALSE(repeat_future.IsReady());

    task_environment_.FastForwardBy(base::Seconds(1));
    EXPECT_TRUE(HasSession(session_id));
    EXPECT_FALSE(repeat_future.IsReady());

    [g_deferred_fake_streams[0] deliverFakeFrame];
    ASSERT_TRUE(repeat_future.IsReady());
    EXPECT_FALSE(repeat_future.Get().drawsNothing());

    // Completion restarts the idle timeout again from that point.
    task_environment_.FastForwardBy(kTestIdleTimeout - base::Milliseconds(1));
    EXPECT_TRUE(HasSession(session_id));
    task_environment_.FastForwardBy(base::Milliseconds(1));
    EXPECT_FALSE(HasSession(session_id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       ScreenshotRequestedDuringInitialFadeOutStillWaitsForFadeOut) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    base::test::TestFuture<const SkBitmap&> first_future;
    picker_mac->CaptureScreenshot(session_id, first_future.GetCallback());
    EXPECT_FALSE(first_future.IsReady());

    // A second request arriving during the initial fade-out coalesces into the
    // in-flight capture, so both resolve together from one stream after
    // `kScreenshotFadeOutDelay`.
    task_environment_.FastForwardBy(base::Milliseconds(50));
    ASSERT_FALSE(first_future.IsReady());

    base::test::TestFuture<const SkBitmap&> second_future;
    picker_mac->CaptureScreenshot(session_id, second_future.GetCallback());
    EXPECT_FALSE(second_future.IsReady());

    task_environment_.FastForwardBy(kScreenshotFadeOutDelay -
                                    base::Milliseconds(50) -
                                    base::Milliseconds(1));
    EXPECT_FALSE(first_future.IsReady());
    EXPECT_FALSE(second_future.IsReady());

    task_environment_.FastForwardBy(base::Milliseconds(1));
    EXPECT_EQ(g_fake_stream_create_count, 1);
    ASSERT_TRUE(first_future.IsReady());
    ASSERT_TRUE(second_future.IsReady());
    EXPECT_FALSE(first_future.Get().drawsNothing());
    EXPECT_FALSE(second_future.Get().drawsNothing());

    // Confirm no orphaned second delayed capture fires 50 ms later.
    task_environment_.FastForwardBy(base::Milliseconds(50));
    EXPECT_EQ(g_fake_stream_create_count, 1);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       FailedRepeatScreenshotReleasesRetainedSession) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    // Complete one valid screenshot so `has_captured_screenshot` is set and the
    // next capture takes the immediate path in `CaptureScreenshot()`.
    ASSERT_FALSE(CaptureScreenshotAndWait(session_id).drawsNothing());
    ASSERT_TRUE(HasSession(session_id));

    g_fake_stream_error = [NSError errorWithDomain:@"TestDomain"
                                              code:-1
                                          userInfo:nil];
    base::test::TestFuture<const SkBitmap&> failed_repeat_future;
    picker_mac->CaptureScreenshot(session_id,
                                  failed_repeat_future.GetCallback());

    // The failing repeat capture finishes without waiting for
    // `kScreenshotFadeOutDelay`, releases the retained session, and leaves the
    // picker inactive.
    ASSERT_TRUE(failed_repeat_future.IsReady());
    EXPECT_TRUE(failed_repeat_future.Get().drawsNothing());
    EXPECT_FALSE(HasSession(session_id));
    EXPECT_FALSE(g_fake_picker.active);

    // Once released, a subsequent capture on the same session id returns an
    // empty bitmap immediately without waiting for `kScreenshotFadeOutDelay`.
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());
    base::test::TestFuture<const SkBitmap&> after_release_future;
    picker_mac->CaptureScreenshot(session_id,
                                  after_release_future.GetCallback());
    ASSERT_TRUE(after_release_future.IsReady());
    EXPECT_TRUE(after_release_future.Get().drawsNothing());
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       ConcurrentRepeatScreenshotsCoalesceIntoSingleStream) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    ASSERT_FALSE(CaptureScreenshotAndWait(session_id).drawsNothing());
    g_fake_stream_create_count = 0;
    g_defer_fake_stream_delivery = true;

    base::test::TestFuture<const SkBitmap&> first_future;
    base::test::TestFuture<const SkBitmap&> second_future;
    picker_mac->CaptureScreenshot(session_id, first_future.GetCallback());
    picker_mac->CaptureScreenshot(session_id, second_future.GetCallback());

    EXPECT_EQ(g_fake_stream_create_count, 1);
    ASSERT_EQ(g_deferred_fake_streams.count, 1u);
    EXPECT_FALSE(first_future.IsReady());
    EXPECT_FALSE(second_future.IsReady());

    [g_deferred_fake_streams[0] deliverFakeFrame];
    ASSERT_TRUE(first_future.IsReady());
    ASSERT_TRUE(second_future.IsReady());
    EXPECT_EQ(first_future.Get().width(), kTestFrameWidth);
    EXPECT_EQ(first_future.Get().height(), kTestFrameHeight);
    EXPECT_TRUE(first_future.Get().isImmutable());
    EXPECT_EQ(second_future.Get().width(), kTestFrameWidth);
    EXPECT_EQ(second_future.Get().height(), kTestFrameHeight);
    EXPECT_TRUE(second_future.Get().isImmutable());
    EXPECT_TRUE(HasSession(session_id));

    // A follow-up request starts a fresh stream instead of sticking in the
    // coalesced state.
    base::test::TestFuture<const SkBitmap&> third_future;
    picker_mac->CaptureScreenshot(session_id, third_future.GetCallback());
    EXPECT_EQ(g_fake_stream_create_count, 2);
    ASSERT_EQ(g_deferred_fake_streams.count, 2u);
    [g_deferred_fake_streams[1] deliverFakeFrame];
    ASSERT_TRUE(third_future.IsReady());
    EXPECT_FALSE(third_future.Get().drawsNothing());
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       ScreenLockMidCaptureResolvesAllCoalescedCallbacksWithEmptyBitmap) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    base::test::TestFuture<const SkBitmap&> first_future;
    base::test::TestFuture<const SkBitmap&> second_future;
    picker_mac->CaptureScreenshot(session_id, first_future.GetCallback());
    picker_mac->CaptureScreenshot(session_id, second_future.GetCallback());
    EXPECT_FALSE(first_future.IsReady());
    EXPECT_FALSE(second_future.IsReady());

    LockScreen();
    EXPECT_FALSE(HasSession(session_id));
    ASSERT_TRUE(first_future.IsReady());
    ASSERT_TRUE(second_future.IsReady());
    EXPECT_TRUE(first_future.Get().drawsNothing());
    EXPECT_TRUE(second_future.Get().drawsNothing());

    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    EXPECT_EQ(g_fake_stream_create_count, 0);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       IdleTimeoutMidCaptureResolvesAllCoalescedCallbacksWithEmptyBitmap) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    constexpr base::TimeDelta kShortTimeout = base::Seconds(2);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kShortTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());
    g_defer_fake_stream_delivery = true;

    base::test::TestFuture<const SkBitmap&> first_future;
    base::test::TestFuture<const SkBitmap&> second_future;
    picker_mac->CaptureScreenshot(session_id, first_future.GetCallback());
    picker_mac->CaptureScreenshot(session_id, second_future.GetCallback());
    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    ASSERT_EQ(g_deferred_fake_streams.count, 1u);

    task_environment_.FastForwardBy(kShortTimeout - kScreenshotFadeOutDelay);
    EXPECT_FALSE(HasSession(session_id));
    EXPECT_FALSE(g_fake_picker.active);
    ASSERT_TRUE(first_future.IsReady());
    ASSERT_TRUE(second_future.IsReady());
    EXPECT_TRUE(first_future.Get().drawsNothing());
    EXPECT_TRUE(second_future.Get().drawsNothing());

    [g_deferred_fake_streams[0] deliverFakeFrame];
    EXPECT_FALSE(HasSession(session_id));
  }
}

TEST_F(
    NativeScreenCapturePickerMacTest,
    PickerDestructionMidCaptureResolvesAllCoalescedCallbacksWithEmptyBitmap) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());
    g_defer_fake_stream_delivery = true;

    base::test::TestFuture<const SkBitmap&> first_future;
    base::test::TestFuture<const SkBitmap&> second_future;
    picker_mac->CaptureScreenshot(session_id, first_future.GetCallback());
    picker_mac->CaptureScreenshot(session_id, second_future.GetCallback());
    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    ASSERT_EQ(g_deferred_fake_streams.count, 1u);

    picker_.reset();
    ASSERT_TRUE(first_future.IsReady());
    ASSERT_TRUE(second_future.IsReady());
    EXPECT_TRUE(first_future.Get().drawsNothing());
    EXPECT_TRUE(second_future.Get().drawsNothing());
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       UnretainedCaptureRetainedMidFlightCoalescesFollowUp) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    base::test::TestFuture<const SkBitmap&> first_future;
    picker_mac->CaptureScreenshot(session_id, first_future.GetCallback());

    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));

    base::test::TestFuture<const SkBitmap&> second_future;
    picker_mac->CaptureScreenshot(session_id, second_future.GetCallback());

    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    EXPECT_EQ(g_fake_stream_create_count, 1);
    ASSERT_TRUE(first_future.IsReady());
    ASSERT_TRUE(second_future.IsReady());
    EXPECT_FALSE(first_future.Get().drawsNothing());
    EXPECT_FALSE(second_future.Get().drawsNothing());
    EXPECT_TRUE(HasSession(session_id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       ConcurrentUnretainedScreenshotsCoalesceIntoSingleStreamAndRelease) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    base::test::TestFuture<const SkBitmap&> first_future;
    base::test::TestFuture<const SkBitmap&> second_future;
    picker_mac->CaptureScreenshot(session_id, first_future.GetCallback());
    picker_mac->CaptureScreenshot(session_id, second_future.GetCallback());
    EXPECT_FALSE(first_future.IsReady());
    EXPECT_FALSE(second_future.IsReady());

    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    EXPECT_EQ(g_fake_stream_create_count, 1);
    ASSERT_TRUE(first_future.IsReady());
    ASSERT_TRUE(second_future.IsReady());
    EXPECT_EQ(first_future.Get().width(), kTestFrameWidth);
    EXPECT_EQ(first_future.Get().height(), kTestFrameHeight);
    EXPECT_TRUE(first_future.Get().isImmutable());
    EXPECT_EQ(second_future.Get().width(), kTestFrameWidth);
    EXPECT_EQ(second_future.Get().height(), kTestFrameHeight);
    EXPECT_TRUE(second_future.Get().isImmutable());
    EXPECT_FALSE(HasSession(session_id));
    EXPECT_FALSE(g_fake_picker.active);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       TimeoutMidCaptureResolvesAllCoalescedCallbacksAndReleasesSession) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));

    base::test::TestFuture<const SkBitmap&> first_future;
    base::test::TestFuture<const SkBitmap&> second_future;
    picker_mac->CaptureScreenshot(session_id, first_future.GetCallback());
    picker_mac->CaptureScreenshot(session_id, second_future.GetCallback());

    task_environment_.FastForwardBy(kScreenshotFadeOutDelay +
                                    kScreenshotTimeout);
    EXPECT_EQ(g_fake_stream_create_count, 1);
    ASSERT_TRUE(first_future.IsReady());
    ASSERT_TRUE(second_future.IsReady());
    EXPECT_TRUE(first_future.Get().drawsNothing());
    EXPECT_TRUE(second_future.Get().drawsNothing());
    EXPECT_FALSE(HasSession(session_id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RetainedSessionPreservedOnNewSelectionWhenGlobalScreenCaptureAllowed) {
  if (@available(macOS 14.0, *)) {
    NativeScreenCapturePickerMac::SetIsScreenCaptureAllowedForTesting(
        base::BindRepeating([] { return true; }));
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    const DesktopMediaID::Id retained_1 =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_1, kTestIdleTimeout));

    // With global Screen Recording TCC granted, confirming a second display
    // does not eagerly evict the first retained session.
    const DesktopMediaID::Id retained_2 =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_2, kTestIdleTimeout));
    EXPECT_TRUE(HasSession(retained_1));
    EXPECT_TRUE(HasSession(retained_2));
    EXPECT_FALSE(CaptureScreenshotAndWait(retained_1).drawsNothing());
    EXPECT_FALSE(CaptureScreenshotAndWait(retained_2).drawsNothing());
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       PickerSelectionWithoutPriorRetainedSessionSkipsTccCheck) {
  if (@available(macOS 14.0, *)) {
    int tcc_check_count = 0;
    base::ScopedClosureRunner reset_tcc_callback(base::BindOnce(
        &NativeScreenCapturePickerMac::SetIsScreenCaptureAllowedForTesting,
        NativeScreenCapturePickerMac::IsScreenCaptureAllowedCallback()));
    NativeScreenCapturePickerMac::SetIsScreenCaptureAllowedForTesting(
        base::BindLambdaForTesting([&] {
          ++tcc_check_count;
          return false;
        }));

    OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW, /*window_id=*/42);
    EXPECT_EQ(tcc_check_count, 0);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       SupersededRetainedSessionEvictedOnPickerSelectionWithoutTcc) {
  if (@available(macOS 14.0, *)) {
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    int tcc_check_count = 0;
    base::ScopedClosureRunner reset_tcc_callback(base::BindOnce(
        &NativeScreenCapturePickerMac::SetIsScreenCaptureAllowedForTesting,
        NativeScreenCapturePickerMac::IsScreenCaptureAllowedCallback()));
    NativeScreenCapturePickerMac::SetIsScreenCaptureAllowedForTesting(
        base::BindLambdaForTesting([&] {
          ++tcc_check_count;
          return false;
        }));

    const DesktopMediaID::Id live_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    const DesktopMediaID live_device_id(DesktopMediaID::TYPE_SCREEN, live_id);
    auto live_device = picker_->CreateDevice(live_device_id);
    ASSERT_TRUE(live_device);

    const DesktopMediaID::Id retained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_id, kTestIdleTimeout));
    EXPECT_EQ(tcc_check_count, 0);

    // Confirming a new picker selection eagerly evicts the prior retained
    // session while leaving the live unretained device intact.
    const DesktopMediaID::Id newest_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    EXPECT_EQ(tcc_check_count, 1);
    EXPECT_FALSE(HasSession(retained_id));
    EXPECT_TRUE(HasSession(newest_id));
    EXPECT_TRUE(HasSession(live_id));
    EXPECT_TRUE(g_fake_picker.active);

    picker_->Close(live_device_id);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       PickerCancellationAndInStreamUpdateKeepRetainedSession) {
  if (@available(macOS 14.0, *)) {
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    int tcc_check_count = 0;
    base::ScopedClosureRunner reset_tcc_callback(base::BindOnce(
        &NativeScreenCapturePickerMac::SetIsScreenCaptureAllowedForTesting,
        NativeScreenCapturePickerMac::IsScreenCaptureAllowedCallback()));
    NativeScreenCapturePickerMac::SetIsScreenCaptureAllowedForTesting(
        base::BindLambdaForTesting([&] {
          ++tcc_check_count;
          return false;
        }));

    const DesktopMediaID::Id live_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW, /*window_id=*/10);
    SCStream* live_stream = CreateAndRegisterFakeStream(live_id);
    ASSERT_NE(live_stream, nil);

    const DesktopMediaID::Id retained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_id, kTestIdleTimeout));

    // Cancelling a new picker leaves the retained session intact without
    // querying TCC.
    base::RunLoop cancel_loop;
    picker_->Open(DesktopMediaID::TYPE_SCREEN, base::DoNothing(),
                  base::DoNothing(), cancel_loop.QuitClosure(),
                  base::DoNothing(), base::DoNothing());
    TriggerCancel();
    cancel_loop.Run();
    EXPECT_TRUE(HasSession(retained_id));
    EXPECT_EQ(tcc_check_count, 0);

    // An in-stream filter update (`stream != nil`) also leaves retained
    // sessions intact without querying TCC.
    TriggerUpdate(/*window_id=*/20, /*display_id=*/std::nullopt, live_stream);
    FlushPostedTasks();
    EXPECT_TRUE(HasSession(retained_id));
    EXPECT_EQ(tcc_check_count, 0);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       SupersededMidCaptureResolvesCoalescedCallbacksAfterPickerCallback) {
  if (@available(macOS 14.0, *)) {
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    const DesktopMediaID::Id retained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_id, kTestIdleTimeout));
    g_defer_fake_stream_delivery = true;

    std::vector<std::string> events;
    base::test::TestFuture<const SkBitmap&> first_future;
    base::test::TestFuture<const SkBitmap&> second_future;
    picker_mac->CaptureScreenshot(
        retained_id, base::BindLambdaForTesting([&](const SkBitmap& bitmap) {
          events.push_back("screenshot_1");
          first_future.SetValue(bitmap);
        }));
    picker_mac->CaptureScreenshot(
        retained_id, base::BindLambdaForTesting([&](const SkBitmap& bitmap) {
          events.push_back("screenshot_2");
          second_future.SetValue(bitmap);
        }));
    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    ASSERT_EQ(g_deferred_fake_streams.count, 1u);

    DesktopMediaID::Id newest_id = 0;
    base::RunLoop run_loop;
    picker_->Open(DesktopMediaID::TYPE_WINDOW, base::DoNothing(),
                  base::BindLambdaForTesting([&](Source source) {
                    newest_id = source.id;
                    events.push_back("picker_selected");
                    run_loop.Quit();
                  }),
                  base::DoNothing(), base::DoNothing(), base::DoNothing());
    TriggerUpdate(/*window_id=*/42);
    run_loop.Run();

    EXPECT_FALSE(HasSession(retained_id));
    EXPECT_TRUE(HasSession(newest_id));
    EXPECT_TRUE(g_fake_picker.active);
    ASSERT_TRUE(first_future.IsReady());
    ASSERT_TRUE(second_future.IsReady());
    EXPECT_TRUE(first_future.Get().drawsNothing());
    EXPECT_TRUE(second_future.Get().drawsNothing());
    EXPECT_THAT(events, testing::ElementsAre("picker_selected", "screenshot_1",
                                             "screenshot_2"));

    // A stale timeout on the superseded session's already-running grabber does
    // not resurrect the evicted session.
    task_environment_.FastForwardBy(kScreenshotTimeout);
    EXPECT_FALSE(HasSession(retained_id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       DisplayRemovedEvictsOnlyMatchingRetainedSession) {
  if (@available(macOS 15.2, *)) {
    constexpr CGDirectDisplayID kDisplay1 = 101;
    constexpr CGDirectDisplayID kDisplay2 = 202;
    constexpr CGDirectDisplayID kDisplay3 = 303;

    // Installing `ScopedScreenOverride` without recreating `picker_` also
    // verifies that `display_observer_` registers lazily on
    // `RetainSessionForScreenshots()`.
    display::test::TestScreen test_screen(/*create_display=*/false,
                                          /*register_screen=*/false);
    ScopedScreenOverride screen_override(&test_screen);
    test_screen.display_list().AddDisplay(
        display::Display(kDisplay1, gfx::Rect(0, 0, 800, 600)),
        display::DisplayList::Type::PRIMARY);
    test_screen.display_list().AddDisplay(
        display::Display(kDisplay2, gfx::Rect(800, 0, 800, 600)),
        display::DisplayList::Type::NOT_PRIMARY);
    test_screen.display_list().AddDisplay(
        display::Display(kDisplay3, gfx::Rect(1600, 0, 800, 600)),
        display::DisplayList::Type::NOT_PRIMARY);
    base::ScopedClosureRunner cleanup_picker(base::BindLambdaForTesting([&] {
      devices_.clear();
      picker_.reset();
    }));

    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    // Open the unretained session first so selecting it does not supersede
    // `retained_2`.
    const DesktopMediaID::Id unretained_2 =
        OpenPickerAndSelectDisplay(kDisplay2);
    const DesktopMediaID::Id retained_2 = OpenPickerAndSelectDisplay(kDisplay2);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_2, kTestIdleTimeout));

    // Removing an unrelated display leaves display 2's retained session intact.
    test_screen.display_list().RemoveDisplay(kDisplay3);
    EXPECT_TRUE(HasSession(retained_2));
    EXPECT_FALSE(CaptureScreenshotAndWait(retained_2).drawsNothing());

    // Removing display 2 evicts only the retained session for display 2.
    test_screen.display_list().RemoveDisplay(kDisplay2);
    EXPECT_FALSE(HasSession(retained_2));
    EXPECT_TRUE(HasSession(unretained_2));

    // The evicted session returns an empty bitmap.
    base::test::TestFuture<const SkBitmap&> evicted_future;
    picker_mac->CaptureScreenshot(retained_2, evicted_future.GetCallback());
    ASSERT_TRUE(evicted_future.IsReady());
    EXPECT_TRUE(evicted_future.Get().drawsNothing());
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       DisplayBoundsAndScaleChangeEvictMatchingRetainedSession) {
  if (@available(macOS 15.2, *)) {
    constexpr CGDirectDisplayID kDisplay1 = 101;
    constexpr CGDirectDisplayID kDisplay2 = 202;

    picker_.reset();
    display::test::TestScreen test_screen(/*create_display=*/false,
                                          /*register_screen=*/false);
    ScopedScreenOverride screen_override(&test_screen);
    display::Display display1(kDisplay1, gfx::Rect(0, 0, 800, 600));
    display1.set_device_scale_factor(1.0f);
    test_screen.display_list().AddDisplay(display1,
                                          display::DisplayList::Type::PRIMARY);
    display::Display display2(kDisplay2, gfx::Rect(800, 0, 800, 600));
    display2.set_device_scale_factor(1.0f);
    test_screen.display_list().AddDisplay(
        display2, display::DisplayList::Type::NOT_PRIMARY);
    picker_ = CreateNativeScreenCapturePickerMac();
    base::ScopedClosureRunner cleanup_picker(
        base::BindLambdaForTesting([&] { picker_.reset(); }));

    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();

    const DesktopMediaID::Id retained_2 = OpenPickerAndSelectDisplay(kDisplay2);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_2, kTestIdleTimeout));

    // Unrelated work area changes and changes on another display do not evict
    // display 2's retained session.
    display2.set_work_area(gfx::Rect(800, 25, 800, 575));
    test_screen.display_list().UpdateDisplay(
        display2, display::DisplayList::Type::NOT_PRIMARY);
    display1.set_bounds(gfx::Rect(0, 0, 1280, 720));
    display1.set_device_scale_factor(2.0f);
    test_screen.display_list().UpdateDisplay(
        display1, display::DisplayList::Type::PRIMARY);
    EXPECT_TRUE(HasSession(retained_2));

    // Bounds change evicts display 2's retained session.
    display2.set_bounds(gfx::Rect(800, 0, 1920, 1080));
    test_screen.display_list().UpdateDisplay(
        display2, display::DisplayList::Type::NOT_PRIMARY);
    EXPECT_FALSE(HasSession(retained_2));

    // Scale factor change also evicts display 2's retained session.
    const DesktopMediaID::Id retained_2b =
        OpenPickerAndSelectDisplay(kDisplay2);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_2b, kTestIdleTimeout));
    display2.set_device_scale_factor(2.0f);
    test_screen.display_list().UpdateDisplay(
        display2, display::DisplayList::Type::NOT_PRIMARY);
    EXPECT_FALSE(HasSession(retained_2b));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       DisplayChangeMidCaptureResolvesCoalescedCallbacksWithEmptyBitmap) {
  if (@available(macOS 15.2, *)) {
    constexpr CGDirectDisplayID kDisplay1 = 101;
    constexpr CGDirectDisplayID kDisplay2 = 202;

    picker_.reset();
    display::test::TestScreen test_screen(/*create_display=*/false,
                                          /*register_screen=*/false);
    ScopedScreenOverride screen_override(&test_screen);
    test_screen.display_list().AddDisplay(
        display::Display(kDisplay1, gfx::Rect(0, 0, 800, 600)),
        display::DisplayList::Type::PRIMARY);
    test_screen.display_list().AddDisplay(
        display::Display(kDisplay2, gfx::Rect(800, 0, 800, 600)),
        display::DisplayList::Type::NOT_PRIMARY);
    picker_ = CreateNativeScreenCapturePickerMac();
    base::ScopedClosureRunner cleanup_picker(
        base::BindLambdaForTesting([&] { picker_.reset(); }));

    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());
    g_defer_fake_stream_delivery = true;

    const DesktopMediaID::Id session_id = OpenPickerAndSelectDisplay(kDisplay2);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));

    base::test::TestFuture<const SkBitmap&> first_future;
    base::test::TestFuture<const SkBitmap&> second_future;
    picker_mac->CaptureScreenshot(session_id, first_future.GetCallback());
    picker_mac->CaptureScreenshot(session_id, second_future.GetCallback());
    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    ASSERT_EQ(g_deferred_fake_streams.count, 1u);

    test_screen.display_list().RemoveDisplay(kDisplay2);
    EXPECT_FALSE(HasSession(session_id));
    ASSERT_TRUE(first_future.IsReady());
    ASSERT_TRUE(second_future.IsReady());
    EXPECT_TRUE(first_future.Get().drawsNothing());
    EXPECT_TRUE(second_future.Get().drawsNothing());
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       SystemSleepEvictsRetainedSessionsAndLeavesOthersAlone) {
  if (@available(macOS 14.0, *)) {
    base::test::ScopedPowerMonitorTestSource power_monitor_source;
    // Reset `picker_` before `power_monitor_source` unwinds so its
    // `PowerSuspendObserver` is removed before `ShutdownForTesting()`.
    base::ScopedClosureRunner cleanup_picker(
        base::BindLambdaForTesting([&] { picker_.reset(); }));
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    const DesktopMediaID::Id live_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    const DesktopMediaID live_device_id(DesktopMediaID::TYPE_SCREEN, live_id);
    auto live_device = picker_->CreateDevice(live_device_id);
    ASSERT_TRUE(live_device);

    const DesktopMediaID::Id retained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_id, kTestIdleTimeout));

    power_monitor_source.GenerateSuspendEvent();

    EXPECT_FALSE(HasSession(retained_id));
    EXPECT_TRUE(HasSession(live_id));
    EXPECT_TRUE(g_fake_picker.active);

    base::test::TestFuture<const SkBitmap&> evicted_future;
    picker_mac->CaptureScreenshot(retained_id, evicted_future.GetCallback());
    ASSERT_TRUE(evicted_future.IsReady());
    EXPECT_TRUE(evicted_future.Get().drawsNothing());

    picker_->Close(live_device_id);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       SystemSleepMidCaptureResolvesCoalescedCallbacksWithEmptyBitmap) {
  if (@available(macOS 14.0, *)) {
    base::test::ScopedPowerMonitorTestSource power_monitor_source;
    // Reset `picker_` before `power_monitor_source` unwinds so its
    // `PowerSuspendObserver` is removed before `ShutdownForTesting()`.
    base::ScopedClosureRunner cleanup_picker(
        base::BindLambdaForTesting([&] { picker_.reset(); }));
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());
    g_defer_fake_stream_delivery = true;

    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));

    base::test::TestFuture<const SkBitmap&> first_future;
    base::test::TestFuture<const SkBitmap&> second_future;
    picker_mac->CaptureScreenshot(session_id, first_future.GetCallback());
    picker_mac->CaptureScreenshot(session_id, second_future.GetCallback());
    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    ASSERT_EQ(g_deferred_fake_streams.count, 1u);

    power_monitor_source.GenerateSuspendEvent();

    EXPECT_FALSE(HasSession(session_id));
    EXPECT_FALSE(g_fake_picker.active);
    ASSERT_TRUE(first_future.IsReady());
    ASSERT_TRUE(second_future.IsReady());
    EXPECT_TRUE(first_future.Get().drawsNothing());
    EXPECT_TRUE(second_future.Get().drawsNothing());
  }
}

TEST_F(NativeScreenCapturePickerMacTest, SessionEndReasonLoggedOnIdleTimeout) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        NativeScreenCapturePickerMac::GetInstance()
            ->RetainSessionForScreenshots(session_id, kTestIdleTimeout));

    task_environment_.FastForwardBy(kTestIdleTimeout);
    EXPECT_FALSE(HasSession(session_id));
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason",
        ScreenCaptureKitSessionCacheEndReason::kIdleTimeout, 1);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       SessionEndReasonLoggedOnFailedCapture) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();

    // Non-retained session failure does not emit a session end reason.
    const DesktopMediaID::Id unretained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    g_fake_stream_error = [NSError errorWithDomain:@"TestDomain"
                                              code:-1
                                          userInfo:nil];
    EXPECT_TRUE(CaptureScreenshotAndWait(unretained_id).drawsNothing());
    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason", 0);

    // Retained session stream error logs `kFailedCapture`.
    const DesktopMediaID::Id error_session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(picker_mac->RetainSessionForScreenshots(error_session_id,
                                                        kTestIdleTimeout));
    EXPECT_TRUE(CaptureScreenshotAndWait(error_session_id).drawsNothing());
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason",
        ScreenCaptureKitSessionCacheEndReason::kFailedCapture, 1);

    // Retained session timeout also logs `kFailedCapture`.
    g_fake_stream_error = nil;
    const DesktopMediaID::Id timeout_session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(picker_mac->RetainSessionForScreenshots(timeout_session_id,
                                                        kTestIdleTimeout));
    base::test::TestFuture<const SkBitmap&> timeout_future;
    picker_mac->CaptureScreenshot(timeout_session_id,
                                  timeout_future.GetCallback());
    task_environment_.FastForwardBy(kScreenshotFadeOutDelay +
                                    kScreenshotTimeout);
    ASSERT_TRUE(timeout_future.IsReady());
    EXPECT_TRUE(timeout_future.Get().drawsNothing());
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason",
        ScreenCaptureKitSessionCacheEndReason::kFailedCapture, 2);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       SessionEndReasonLoggedOnNormalTeardown) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();

    // Explicit `Close()` logs `kClosed` once for retained sessions.
    const DesktopMediaID::Id closed_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(closed_id, kTestIdleTimeout));
    picker_->Close(DesktopMediaID(DesktopMediaID::TYPE_SCREEN, closed_id));
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason",
        ScreenCaptureKitSessionCacheEndReason::kClosed, 1);

    // `ReleaseRetainedSession()` logs `kReleased` once (and a redundant call
    // logs nothing).
    const DesktopMediaID::Id released_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(released_id, kTestIdleTimeout));
    picker_mac->ReleaseRetainedSession(released_id);
    picker_mac->ReleaseRetainedSession(released_id);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason",
        ScreenCaptureKitSessionCacheEndReason::kReleased, 1);

    // Picker destruction logs `kPickerDestroyed` once per retained session and
    // ignores non-retained sessions.
    const DesktopMediaID::Id unretained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    EXPECT_TRUE(HasSession(unretained_id));
    const DesktopMediaID::Id retained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_id, kTestIdleTimeout));
    picker_.reset();
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason",
        ScreenCaptureKitSessionCacheEndReason::kPickerDestroyed, 1);
    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason", 3);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, SessionEndReasonLoggedOnScreenLock) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();

    // Screen lock logs once per retained session and ignores non-retained ones.
    // Open the unretained session first so selecting it does not supersede the
    // retained session before screen lock.
    const DesktopMediaID::Id unretained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    EXPECT_TRUE(HasSession(unretained_id));
    const DesktopMediaID::Id retained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_id, kTestIdleTimeout));

    LockScreen();
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason",
        ScreenCaptureKitSessionCacheEndReason::kScreenLock, 1);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       SessionEndReasonLoggedWhenSupersededByPickerSelection) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    // When global Screen Recording TCC is granted, new picker selections keep
    // prior retained sessions and emit no end-reason samples.
    NativeScreenCapturePickerMac::SetIsScreenCaptureAllowedForTesting(
        base::BindRepeating([] { return true; }));
    const DesktopMediaID::Id retained_1 =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_1, kTestIdleTimeout));
    const DesktopMediaID::Id retained_2 =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_2, kTestIdleTimeout));
    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason", 0);

    // Without global TCC, cancelling the picker logs nothing.
    NativeScreenCapturePickerMac::SetIsScreenCaptureAllowedForTesting(
        base::BindRepeating([] { return false; }));
    base::RunLoop cancel_loop;
    picker_->Open(DesktopMediaID::TYPE_SCREEN, base::DoNothing(),
                  base::DoNothing(), cancel_loop.QuitClosure(),
                  base::DoNothing(), base::DoNothing());
    TriggerCancel();
    cancel_loop.Run();
    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason", 0);

    // Confirming a new pick mid-capture logs `kSupersededByPickerSelection`
    // once per evicted retained session.
    g_defer_fake_stream_delivery = true;
    base::test::TestFuture<const SkBitmap&> pending_future;
    picker_mac->CaptureScreenshot(retained_2, pending_future.GetCallback());
    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    ASSERT_EQ(g_deferred_fake_streams.count, 1u);

    OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW, /*window_id=*/42);
    ASSERT_TRUE(pending_future.IsReady());
    EXPECT_TRUE(pending_future.Get().drawsNothing());
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason",
        ScreenCaptureKitSessionCacheEndReason::kSupersededByPickerSelection, 2);

    // A stale timeout on the superseded session's already-running grabber must
    // not double-log `kFailedCapture`.
    task_environment_.FastForwardBy(kScreenshotTimeout);
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason",
        ScreenCaptureKitSessionCacheEndReason::kSupersededByPickerSelection, 2);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       SessionEndReasonLoggedOnDisplayChange) {
  if (@available(macOS 15.2, *)) {
    constexpr CGDirectDisplayID kDisplay1 = 101;
    constexpr CGDirectDisplayID kDisplay2 = 202;

    display::test::TestScreen test_screen(/*create_display=*/false,
                                          /*register_screen=*/false);
    ScopedScreenOverride screen_override(&test_screen);
    base::ScopedClosureRunner cleanup_picker(
        base::BindLambdaForTesting([&] { picker_.reset(); }));
    display::Display display1(kDisplay1, gfx::Rect(0, 0, 800, 600));
    display1.set_device_scale_factor(1.0f);
    test_screen.display_list().AddDisplay(display1,
                                          display::DisplayList::Type::PRIMARY);
    display::Display display2(kDisplay2, gfx::Rect(800, 0, 800, 600));
    display2.set_device_scale_factor(1.0f);
    test_screen.display_list().AddDisplay(
        display2, display::DisplayList::Type::NOT_PRIMARY);

    base::HistogramTester histogram_tester;
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();

    const DesktopMediaID::Id retained_2 = OpenPickerAndSelectDisplay(kDisplay2);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_2, kTestIdleTimeout));

    // Unrelated work area changes do not emit a session end sample.
    display2.set_work_area(gfx::Rect(800, 25, 800, 575));
    test_screen.display_list().UpdateDisplay(
        display2, display::DisplayList::Type::NOT_PRIMARY);
    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason", 0);

    // Bounds change, scale factor change, and removal each emit
    // `kDisplayChanged`.
    display2.set_bounds(gfx::Rect(800, 0, 1920, 1080));
    test_screen.display_list().UpdateDisplay(
        display2, display::DisplayList::Type::NOT_PRIMARY);
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason",
        ScreenCaptureKitSessionCacheEndReason::kDisplayChanged, 1);

    const DesktopMediaID::Id retained_2b =
        OpenPickerAndSelectDisplay(kDisplay2);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_2b, kTestIdleTimeout));
    display2.set_device_scale_factor(2.0f);
    test_screen.display_list().UpdateDisplay(
        display2, display::DisplayList::Type::NOT_PRIMARY);
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason",
        ScreenCaptureKitSessionCacheEndReason::kDisplayChanged, 2);

    const DesktopMediaID::Id retained_2c =
        OpenPickerAndSelectDisplay(kDisplay2);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_2c, kTestIdleTimeout));
    test_screen.display_list().RemoveDisplay(kDisplay2);
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason",
        ScreenCaptureKitSessionCacheEndReason::kDisplayChanged, 3);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, SessionEndReasonLoggedOnSystemSleep) {
  if (@available(macOS 14.0, *)) {
    base::test::ScopedPowerMonitorTestSource power_monitor_source;
    // Reset `picker_` before `power_monitor_source` unwinds so its
    // `PowerSuspendObserver` is removed before `ShutdownForTesting()`.
    base::ScopedClosureRunner cleanup_picker(
        base::BindLambdaForTesting([&] { picker_.reset(); }));
    base::HistogramTester histogram_tester;
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();

    const DesktopMediaID::Id unretained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    EXPECT_TRUE(HasSession(unretained_id));
    const DesktopMediaID::Id retained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_id, kTestIdleTimeout));

    power_monitor_source.GenerateSuspendEvent();

    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SessionCache.SessionEndReason",
        ScreenCaptureKitSessionCacheEndReason::kSystemSleep, 1);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       SessionCacheHitLogsMissThenHitForRetainedSession) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    // Initial capture after the picker prompt is a cache miss.
    ASSERT_FALSE(CaptureScreenshotAndWait(session_id).drawsNothing());
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SessionCache.CacheHit", false, 1);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SessionCache.CacheHit", true, 0);

    // Subsequent captures on the retained session are cache hits, including
    // coalesced requests delivered from the same frame.
    g_defer_fake_stream_delivery = true;
    base::test::TestFuture<const SkBitmap&> repeat_future_1;
    base::test::TestFuture<const SkBitmap&> repeat_future_2;
    picker_mac->CaptureScreenshot(session_id, repeat_future_1.GetCallback());
    picker_mac->CaptureScreenshot(session_id, repeat_future_2.GetCallback());
    ASSERT_EQ(g_deferred_fake_streams.count, 1u);
    [g_deferred_fake_streams[0] deliverFakeFrame];
    ASSERT_TRUE(repeat_future_1.IsReady());
    ASSERT_TRUE(repeat_future_2.IsReady());
    EXPECT_FALSE(repeat_future_1.Get().drawsNothing());
    EXPECT_FALSE(repeat_future_2.Get().drawsNothing());
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SessionCache.CacheHit", false, 1);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SessionCache.CacheHit", true, 2);

    // Capturing a superseded (eagerly evicted) session records no extra sample.
    OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    base::test::TestFuture<const SkBitmap&> evicted_future;
    picker_mac->CaptureScreenshot(session_id, evicted_future.GetCallback());
    ASSERT_TRUE(evicted_future.IsReady());
    EXPECT_TRUE(evicted_future.Get().drawsNothing());
    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SessionCache.CacheHit", 3);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       SessionCacheHitExcludesUnretainedAndFailedCaptures) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    // Unretained session capture does not emit a cache hit/miss sample.
    const DesktopMediaID::Id unretained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_FALSE(CaptureScreenshotAndWait(unretained_id).drawsNothing());
    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SessionCache.CacheHit", 0);

    // A failed repeat capture on an already-captured retained session must not
    // record a false-positive cache hit.
    const DesktopMediaID::Id retained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(retained_id, kTestIdleTimeout));
    ASSERT_FALSE(CaptureScreenshotAndWait(retained_id).drawsNothing());
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SessionCache.CacheHit", false, 1);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SessionCache.CacheHit", true, 0);

    g_fake_stream_error = [NSError errorWithDomain:@"TestDomain"
                                              code:-3801
                                          userInfo:nil];
    base::test::TestFuture<const SkBitmap&> failed_repeat_future;
    picker_mac->CaptureScreenshot(retained_id,
                                  failed_repeat_future.GetCallback());
    ASSERT_TRUE(failed_repeat_future.IsReady());
    EXPECT_TRUE(failed_repeat_future.Get().drawsNothing());
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SessionCache.CacheHit", false, 1);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SessionCache.CacheHit", true, 0);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       SessionCacheLatencyLogsUncachedAndCachedVariants) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());
    g_defer_fake_stream_delivery = true;

    // Initial (uncached) capture includes the picker fade-out delay plus stream
    // frame delivery time.
    base::test::TestFuture<const SkBitmap&> uncached_future;
    picker_mac->CaptureScreenshot(session_id, uncached_future.GetCallback());
    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    ASSERT_EQ(g_deferred_fake_streams.count, 1u);
    task_environment_.FastForwardBy(base::Milliseconds(40));
    [g_deferred_fake_streams[0] deliverFakeFrame];
    ASSERT_TRUE(uncached_future.IsReady());
    EXPECT_FALSE(uncached_future.Get().drawsNothing());

    histogram_tester.ExpectUniqueTimeSample(
        "Media.ScreenCaptureKit.SessionCache.Latency.Uncached",
        kScreenshotFadeOutDelay + base::Milliseconds(40), 1);
    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SessionCache.Latency.Cached", 0);

    // Repeat (cached) capture skips the fade-out delay; each coalesced request
    // records its own wait duration before any callbacks run, so work inside
    // an earlier callback does not skew a sibling request's latency.
    base::test::TestFuture<const SkBitmap&> cached_future_1;
    base::test::TestFuture<const SkBitmap&> cached_future_2;
    picker_mac->CaptureScreenshot(
        session_id, base::BindLambdaForTesting([&](const SkBitmap& bitmap) {
          task_environment_.FastForwardBy(base::Milliseconds(100));
          cached_future_1.SetValue(bitmap);
        }));
    ASSERT_EQ(g_deferred_fake_streams.count, 2u);
    task_environment_.FastForwardBy(base::Milliseconds(20));
    picker_mac->CaptureScreenshot(session_id, cached_future_2.GetCallback());
    task_environment_.FastForwardBy(base::Milliseconds(30));
    [g_deferred_fake_streams[1] deliverFakeFrame];
    ASSERT_TRUE(cached_future_1.IsReady());
    ASSERT_TRUE(cached_future_2.IsReady());

    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SessionCache.Latency.Cached", 2);
    histogram_tester.ExpectTimeBucketCount(
        "Media.ScreenCaptureKit.SessionCache.Latency.Cached",
        base::Milliseconds(50), 1);
    histogram_tester.ExpectTimeBucketCount(
        "Media.ScreenCaptureKit.SessionCache.Latency.Cached",
        base::Milliseconds(30), 1);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       SessionCacheLatencyExcludesFailuresAndUnretainedSessions) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    // Unretained successful capture does not record session cache latency.
    const DesktopMediaID::Id unretained_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_FALSE(CaptureScreenshotAndWait(unretained_id).drawsNothing());

    // Retained failed initial capture does not record session cache latency.
    const DesktopMediaID::Id failed_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(failed_id, kTestIdleTimeout));
    g_fake_stream_error = [NSError errorWithDomain:@"TestDomain"
                                              code:-1
                                          userInfo:nil];
    EXPECT_TRUE(CaptureScreenshotAndWait(failed_id).drawsNothing());

    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SessionCache.Latency.Uncached", 0);
    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SessionCache.Latency.Cached", 0);

    // Retained failed repeat capture does not record cached latency.
    g_fake_stream_error = nil;
    const DesktopMediaID::Id repeat_failed_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(picker_mac->RetainSessionForScreenshots(repeat_failed_id,
                                                        kTestIdleTimeout));
    ASSERT_FALSE(CaptureScreenshotAndWait(repeat_failed_id).drawsNothing());
    g_fake_stream_error = [NSError errorWithDomain:@"TestDomain"
                                              code:-3801
                                          userInfo:nil];
    base::test::TestFuture<const SkBitmap&> repeat_failed_future;
    picker_mac->CaptureScreenshot(repeat_failed_id,
                                  repeat_failed_future.GetCallback());
    ASSERT_TRUE(repeat_failed_future.IsReady());
    EXPECT_TRUE(repeat_failed_future.Get().drawsNothing());

    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SessionCache.Latency.Uncached", 1);
    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SessionCache.Latency.Cached", 0);
  }
}

struct MaxIdleTimeoutParamTestCase {
  std::string_view name;
  std::string_view param_value;
  base::TimeDelta requested_timeout;
  base::TimeDelta expected_timeout;
};

class NativeScreenCapturePickerMacMaxIdleTimeoutTest
    : public testing::WithParamInterface<MaxIdleTimeoutParamTestCase>,
      public NativeScreenCapturePickerMacTest {
 public:
  NativeScreenCapturePickerMacMaxIdleTimeoutTest()
      : NativeScreenCapturePickerMacTest(
            CreateSessionCacheFeatureList(GetParam().param_value)) {}
};

TEST_P(NativeScreenCapturePickerMacMaxIdleTimeoutTest,
       RetainSessionForScreenshotsUsesConfiguredMaxIdleTimeout) {
  if (@available(macOS 14.0, *)) {
    const MaxIdleTimeoutParamTestCase& test_case = GetParam();
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    ASSERT_TRUE(NativeScreenCapturePickerMac::GetInstance()
                    ->RetainSessionForScreenshots(session_id,
                                                  test_case.requested_timeout));

    task_environment_.FastForwardBy(test_case.expected_timeout -
                                    base::Seconds(1));
    EXPECT_TRUE(HasSession(session_id));
    EXPECT_TRUE(g_fake_picker.active);

    task_environment_.FastForwardBy(base::Seconds(1));
    EXPECT_FALSE(HasSession(session_id));
    EXPECT_FALSE(g_fake_picker.active);
  }
}

INSTANTIATE_TEST_SUITE_P(
    All,
    NativeScreenCapturePickerMacMaxIdleTimeoutTest,
    testing::Values(
        MaxIdleTimeoutParamTestCase{
            .name = "ShorterThanDefault",
            .param_value = "2h",
            .requested_timeout = base::Hours(4),
            .expected_timeout = base::Hours(2),
        },
        MaxIdleTimeoutParamTestCase{
            .name = "LongerThanDefaultClamped",
            .param_value = "12h",
            .requested_timeout = base::Hours(13),
            .expected_timeout = base::Hours(12),
        },
        MaxIdleTimeoutParamTestCase{
            .name = "LongerThanDefaultNotClamped",
            .param_value = "12h",
            .requested_timeout = base::Hours(10),
            .expected_timeout = base::Hours(10),
        },
        MaxIdleTimeoutParamTestCase{
            .name = "ZeroFallsBackToDefault",
            .param_value = "0s",
            .requested_timeout = base::Hours(9),
            .expected_timeout = base::Hours(8),
        },
        MaxIdleTimeoutParamTestCase{
            .name = "NegativeFallsBackToDefault",
            .param_value = "-1m",
            .requested_timeout = base::Hours(9),
            .expected_timeout = base::Hours(8),
        },
        MaxIdleTimeoutParamTestCase{
            .name = "InfiniteFallsBackToDefault",
            .param_value = "inf",
            .requested_timeout = base::Hours(9),
            .expected_timeout = base::Hours(8),
        }),
    [](const testing::TestParamInfo<MaxIdleTimeoutParamTestCase>& info) {
      return std::string(info.param.name);
    });

TEST_F(NativeScreenCapturePickerMacTest,
       RecordsSelectedOutcomeAndTimeWithoutDoubleCountingOnClose) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    DesktopMediaID::Id session_id = 0;
    base::RunLoop select_run_loop;
    picker_->Open(DesktopMediaID::TYPE_SCREEN, base::DoNothing(),
                  base::BindLambdaForTesting([&](Source source) {
                    session_id = source.id;
                    select_run_loop.Quit();
                  }),
                  base::DoNothing(), base::DoNothing(), base::DoNothing());

    // While pending, Opened is logged without OutcomeRecorded.
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Screen",
        SCContentSharingPickerRequestTracking::kOpened, 1);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Screen",
        SCContentSharingPickerRequestTracking::kOutcomeRecorded, 0);

    task_environment_.FastForwardBy(base::Seconds(3));
    TriggerUpdate();
    select_run_loop.Run();

    // Updating the active stream's content filter and later closing the session
    // must not emit additional request outcomes.
    SCStream* fake_stream = CreateAndRegisterFakeStream(session_id);
    TriggerUpdate(/*window_id=*/std::nullopt, /*display_id=*/std::nullopt,
                  fake_stream);
    base::RunLoop fence_run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, fence_run_loop.QuitClosure());
    fence_run_loop.Run();

    picker_->Close(DesktopMediaID(DesktopMediaID::TYPE_SCREEN, session_id));

    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Screen",
        SCContentSharingPickerRequestTracking::kOpened, 1);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Screen",
        SCContentSharingPickerRequestTracking::kOutcomeRecorded, 1);
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestOutcome.Screen",
        SCContentSharingPickerRequestOutcome::kSelected, 1);
    histogram_tester.ExpectUniqueTimeSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.TimeToOutcome.Screen."
        "Selected",
        base::Seconds(3), 1);
    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.TimeToOutcome.Screen."
        "ClosedBeforeResponse",
        0);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, RecordsCancelledByUserOutcomeAndTime) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    DesktopMediaID::Id session_id = 0;
    base::RunLoop cancel_run_loop;
    picker_->Open(DesktopMediaID::TYPE_WINDOW,
                  base::BindLambdaForTesting(
                      [&](DesktopMediaID::Id id) { session_id = id; }),
                  base::DoNothing(), cancel_run_loop.QuitClosure(),
                  base::DoNothing(), base::DoNothing());

    task_environment_.FastForwardBy(base::Seconds(5));
    TriggerCancel();
    cancel_run_loop.Run();

    picker_->Close(DesktopMediaID(DesktopMediaID::TYPE_WINDOW, session_id));

    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Window",
        SCContentSharingPickerRequestTracking::kOpened, 1);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Window",
        SCContentSharingPickerRequestTracking::kOutcomeRecorded, 1);
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestOutcome.Window",
        SCContentSharingPickerRequestOutcome::kCancelledByUser, 1);
    histogram_tester.ExpectUniqueTimeSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.TimeToOutcome.Window."
        "CancelledByUser",
        base::Seconds(5), 1);
  }
}

TEST_F(NativeScreenCapturePickerMacTest, RecordsFailedWithErrorOutcomeAndTime) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    base::RunLoop error_run_loop;
    picker_->Open(DesktopMediaID::TYPE_SCREEN, base::DoNothing(),
                  base::DoNothing(), base::DoNothing(),
                  error_run_loop.QuitClosure(), base::DoNothing());

    task_environment_.FastForwardBy(base::Milliseconds(200));
    TriggerError();
    error_run_loop.Run();

    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Screen",
        SCContentSharingPickerRequestTracking::kOpened, 1);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Screen",
        SCContentSharingPickerRequestTracking::kOutcomeRecorded, 1);
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestOutcome.Screen",
        SCContentSharingPickerRequestOutcome::kFailedWithError, 1);
    histogram_tester.ExpectUniqueTimeSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.TimeToOutcome.Screen."
        "FailedWithError",
        base::Milliseconds(200), 1);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RecordsClosedBeforeResponseOutcomeAndTimeWhenPickerHangs) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    DesktopMediaID::Id session_id = 0;
    picker_->Open(DesktopMediaID::TYPE_WINDOW,
                  base::BindLambdaForTesting(
                      [&](DesktopMediaID::Id id) { session_id = id; }),
                  base::DoNothing(), base::DoNothing(), base::DoNothing(),
                  base::DoNothing());

    // Simulate a silent OS picker drop where the user closes the tab at the
    // end of a 20-minute meeting without ever receiving an observer callback.
    task_environment_.FastForwardBy(base::Minutes(20));
    const DesktopMediaID device_id(DesktopMediaID::TYPE_WINDOW, session_id);
    picker_->Close(device_id);

    // Redundant Close() and picker destruction after closing must not emit a
    // second outcome.
    picker_->Close(device_id);
    picker_.reset();

    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Window",
        SCContentSharingPickerRequestTracking::kOpened, 1);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Window",
        SCContentSharingPickerRequestTracking::kOutcomeRecorded, 1);
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestOutcome.Window",
        SCContentSharingPickerRequestOutcome::kClosedBeforeResponse, 1);
    histogram_tester.ExpectUniqueTimeSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.TimeToOutcome.Window."
        "ClosedBeforeResponse",
        base::Minutes(20), 1);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RecordsRejectedAlreadyPendingOutcomeAndAgeOfPendingRequest) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    DesktopMediaID::Id first_id = 0;
    picker_->Open(DesktopMediaID::TYPE_SCREEN,
                  base::BindLambdaForTesting(
                      [&](DesktopMediaID::Id id) { first_id = id; }),
                  base::DoNothing(), base::DoNothing(), base::DoNothing(),
                  base::DoNothing());

    task_environment_.FastForwardBy(base::Seconds(12));

    bool second_error_called = false;
    picker_->Open(
        DesktopMediaID::TYPE_WINDOW, base::DoNothing(), base::DoNothing(),
        base::DoNothing(),
        base::BindLambdaForTesting([&]() { second_error_called = true; }),
        base::DoNothing());
    EXPECT_TRUE(second_error_called);

    // The rejected Window request immediately logs both Opened and
    // OutcomeRecorded, while the still-pending Screen request only has Opened.
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Window",
        SCContentSharingPickerRequestTracking::kOpened, 1);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Window",
        SCContentSharingPickerRequestTracking::kOutcomeRecorded, 1);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Screen",
        SCContentSharingPickerRequestTracking::kOpened, 1);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Screen",
        SCContentSharingPickerRequestTracking::kOutcomeRecorded, 0);

    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestOutcome.Window",
        SCContentSharingPickerRequestOutcome::kRejectedAlreadyPending, 1);
    histogram_tester.ExpectUniqueTimeSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.TimeToOutcome.Window."
        "RejectedAlreadyPending",
        base::Seconds(12), 1);

    // The original pending request continues tracking its own total wait time.
    task_environment_.FastForwardBy(base::Seconds(8));
    picker_->Close(DesktopMediaID(DesktopMediaID::TYPE_SCREEN, first_id));

    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Screen",
        SCContentSharingPickerRequestTracking::kOutcomeRecorded, 1);
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestOutcome.Screen",
        SCContentSharingPickerRequestOutcome::kClosedBeforeResponse, 1);
    histogram_tester.ExpectUniqueTimeSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.TimeToOutcome.Screen."
        "ClosedBeforeResponse",
        base::Seconds(20), 1);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RecordsScreenLockedBeforeResponseOutcomeAndTime) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    picker_->Open(DesktopMediaID::TYPE_SCREEN, base::DoNothing(),
                  base::DoNothing(), base::DoNothing(), base::DoNothing(),
                  base::DoNothing());

    task_environment_.FastForwardBy(base::Seconds(7));
    LockScreen();

    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Screen",
        SCContentSharingPickerRequestTracking::kOpened, 1);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Screen",
        SCContentSharingPickerRequestTracking::kOutcomeRecorded, 1);
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestOutcome.Screen",
        SCContentSharingPickerRequestOutcome::kScreenLockedBeforeResponse, 1);
    histogram_tester.ExpectUniqueTimeSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.TimeToOutcome.Screen."
        "ScreenLockedBeforeResponse",
        base::Seconds(7), 1);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RecordsDestroyedBeforeResponseOutcomeAndTime) {
  if (@available(macOS 14.0, *)) {
    base::HistogramTester histogram_tester;
    picker_->Open(DesktopMediaID::TYPE_WINDOW, base::DoNothing(),
                  base::DoNothing(), base::DoNothing(), base::DoNothing(),
                  base::DoNothing());

    task_environment_.FastForwardBy(base::Seconds(45));
    picker_.reset();

    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Window",
        SCContentSharingPickerRequestTracking::kOpened, 1);
    histogram_tester.ExpectBucketCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.Window",
        SCContentSharingPickerRequestTracking::kOutcomeRecorded, 1);
    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.RequestOutcome.Window",
        SCContentSharingPickerRequestOutcome::kDestroyedBeforeResponse, 1);
    histogram_tester.ExpectUniqueTimeSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.TimeToOutcome.Window."
        "DestroyedBeforeResponse",
        base::Seconds(45), 1);
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RetainSessionForScreenshotsRejectsInfiniteIdleTimeout) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();

    EXPECT_FALSE(picker_mac->RetainSessionForScreenshots(
        session_id, base::TimeDelta::Max()));

    // The rejected call leaves the session as it was, so it can still be
    // retained with a finite timeout.
    EXPECT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       RetainSessionForScreenshotsRejectsAlreadyRetainedSession) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    NativeScreenCapturePickerMac* picker_mac =
        NativeScreenCapturePickerMac::GetInstance();
    ASSERT_TRUE(
        picker_mac->RetainSessionForScreenshots(session_id, kTestIdleTimeout));

    // Advance partway through `kTestIdleTimeout`, then attempt a duplicate
    // retain with a longer timeout. It must fail without extending the timer.
    task_environment_.FastForwardBy(kTestIdleTimeout / 2);
    EXPECT_FALSE(picker_mac->RetainSessionForScreenshots(session_id,
                                                         kTestIdleTimeout * 2));

    task_environment_.FastForwardBy(kTestIdleTimeout - (kTestIdleTimeout / 2) -
                                    base::Seconds(1));
    EXPECT_TRUE(HasSession(session_id));

    task_environment_.FastForwardBy(base::Seconds(1));
    EXPECT_FALSE(HasSession(session_id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       AbortedLaunchAfterCloseReleasesStreamAndPicker) {
  if (@available(macOS 14.0, *)) {
    DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW);
    DesktopMediaID device_id(DesktopMediaID::TYPE_WINDOW, session_id);

    // Capture stops while the device is still launching, so the picker sees
    // Close() before the launcher's late CreateDevice().
    picker_->Close(device_id);

    __weak SCStream* weak_stream = nil;
    @autoreleasepool {
      std::unique_ptr<media::VideoCaptureDevice> device =
          picker_->CreateDevice(device_id);
      ASSERT_TRUE(device);
      weak_stream = StartDevice(device.get());
      ASSERT_NE(weak_stream, nil);
      EXPECT_TRUE(g_fake_picker.active);

      // The launcher sees the abort and destroys the device. No second
      // Close() follows, so only the device's teardown can clean up.
      device->StopAndDeAllocate();
      device.reset();
      FlushPostedTasks();
    }

    EXPECT_EQ(weak_stream, nil);
    EXPECT_FALSE(g_fake_picker.active);

    // CreateDevice() stopped Close()'s cleanup timer; teardown must restart it.
    EXPECT_TRUE(HasSession(session_id));
    task_environment_.FastForwardBy(base::Seconds(60));
    EXPECT_FALSE(HasSession(session_id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest, RestartKeepsNewDeviceActive) {
  if (@available(macOS 14.0, *)) {
    DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW);
    DesktopMediaID device_id(DesktopMediaID::TYPE_WINDOW, session_id);
    __weak SCStream* weak_old_stream = nil;
    __weak SCStream* weak_new_stream = nil;
    @autoreleasepool {
      std::unique_ptr<media::VideoCaptureDevice> old_device =
          picker_->CreateDevice(device_id);
      ASSERT_TRUE(old_device);
      weak_old_stream = StartDevice(old_device.get());
      ASSERT_NE(weak_old_stream, nil);
      EXPECT_TRUE(HasRegisteredStream(weak_old_stream));

      // An applyConstraints() restart closes the old capture and creates a new
      // device for the same session before the old device is destroyed.
      picker_->Close(device_id);
      EXPECT_FALSE(HasRegisteredStream(weak_old_stream));
      std::unique_ptr<media::VideoCaptureDevice> new_device =
          picker_->CreateDevice(device_id);
      ASSERT_TRUE(new_device);
      weak_new_stream = StartDevice(new_device.get());
      ASSERT_NE(weak_new_stream, nil);
      EXPECT_TRUE(HasRegisteredStream(weak_new_stream));

      // Stopping and tearing down the old device must keep the new stream
      // registered and avoid restarting the 60s cleanup timer.
      old_device->StopAndDeAllocate();
      old_device.reset();
      FlushPostedTasks();
      EXPECT_TRUE(g_fake_picker.active);
      EXPECT_TRUE(HasRegisteredStream(weak_new_stream));
      task_environment_.FastForwardBy(base::Seconds(61));
      EXPECT_TRUE(HasSession(session_id));
      EXPECT_TRUE(g_fake_picker.active);
      EXPECT_NE(weak_new_stream, nil);
      EXPECT_TRUE(HasRegisteredStream(weak_new_stream));

      new_device->StopAndDeAllocate();
      new_device.reset();
      FlushPostedTasks();
    }
    EXPECT_EQ(weak_old_stream, nil);
    EXPECT_EQ(weak_new_stream, nil);
    EXPECT_FALSE(g_fake_picker.active);
    EXPECT_TRUE(HasSession(session_id));
    task_environment_.FastForwardBy(base::Seconds(60));
    EXPECT_FALSE(HasSession(session_id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       OverlappingDeviceTeardownKeepsNewerDeviceActive) {
  if (@available(macOS 14.0, *)) {
    DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW);
    DesktopMediaID device_id(DesktopMediaID::TYPE_WINDOW, session_id);
    __weak SCStream* weak_old_stream = nil;
    __weak SCStream* weak_new_stream = nil;
    @autoreleasepool {
      std::unique_ptr<media::VideoCaptureDevice> old_device =
          picker_->CreateDevice(device_id);
      ASSERT_TRUE(old_device);
      weak_old_stream = StartDevice(old_device.get());
      ASSERT_NE(weak_old_stream, nil);

      // Creating and starting a second device without an intervening Close()
      // leaves both device tokens active. Starting the second device replaces
      // the session's stream mapping.
      std::unique_ptr<media::VideoCaptureDevice> new_device =
          picker_->CreateDevice(device_id);
      ASSERT_TRUE(new_device);
      weak_new_stream = StartDevice(new_device.get());
      ASSERT_NE(weak_new_stream, nil);
      EXPECT_FALSE(HasRegisteredStream(weak_old_stream));
      EXPECT_TRUE(HasRegisteredStream(weak_new_stream));

      // Tearing down the older active device must only erase its own token and
      // streams, leaving the newer device's stream registered and preventing
      // cleanup or picker deactivation.
      old_device->StopAndDeAllocate();
      old_device.reset();
      FlushPostedTasks();
      EXPECT_TRUE(g_fake_picker.active);
      EXPECT_TRUE(HasRegisteredStream(weak_new_stream));
      task_environment_.FastForwardBy(base::Seconds(61));
      EXPECT_TRUE(HasSession(session_id));
      EXPECT_TRUE(g_fake_picker.active);
      EXPECT_NE(weak_new_stream, nil);
      EXPECT_TRUE(HasRegisteredStream(weak_new_stream));

      new_device->StopAndDeAllocate();
      new_device.reset();
      FlushPostedTasks();
    }
    EXPECT_EQ(weak_old_stream, nil);
    EXPECT_EQ(weak_new_stream, nil);
    EXPECT_FALSE(g_fake_picker.active);
    EXPECT_TRUE(HasSession(session_id));
    task_environment_.FastForwardBy(base::Seconds(60));
    EXPECT_FALSE(HasSession(session_id));
  }
}

TEST_F(NativeScreenCapturePickerMacTest,
       CreateDeviceFailureLeavesSessionAndPickerUnchanged) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW);
    picker_->Close(DesktopMediaID(DesktopMediaID::TYPE_WINDOW, session_id));
    ASSERT_FALSE(g_fake_picker.active);

    // ScreenCaptureKitDeviceMac rejects non-screen/non-window types and
    // returns null.
    EXPECT_FALSE(picker_->CreateDevice(
        DesktopMediaID(DesktopMediaID::TYPE_NONE, session_id)));

    // A failed CreateDevice() must not activate the picker, leak an active
    // device token, or stop the session's cleanup timer.
    EXPECT_FALSE(g_fake_picker.active);
    EXPECT_TRUE(HasSession(session_id));
    task_environment_.FastForwardBy(base::Seconds(59));
    EXPECT_TRUE(HasSession(session_id));
    task_environment_.FastForwardBy(base::Seconds(1));
    EXPECT_FALSE(HasSession(session_id));
  }
}

class MacRetainedNativeScreenCaptureSessionDisabledTest
    : public NativeScreenCapturePickerMacTest {
 public:
  MacRetainedNativeScreenCaptureSessionDisabledTest()
      : NativeScreenCapturePickerMacTest(base::test::ScopedFeatureList(
            /*enabled_features=*/{},
            /*disabled_features=*/{
                media::kMacNativeScreenCapturePickerSessionCache})) {}
};

TEST_F(MacRetainedNativeScreenCaptureSessionDisabledTest,
       ReturnsNullWhenFeatureDisabled) {
  if (@available(macOS 14.0, *)) {
    desktop_capture::ScopedMacOSVersionOverrideForTesting macos_version(
        26'04'00);
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    DesktopMediaID source(DesktopMediaID::TYPE_SCREEN, session_id);
    source.id_type = DesktopMediaID::IdType::kNativePickerSession;

    // `RetainNativeScreenCaptureSession()` returns nullptr when
    // `kMacNativeScreenCapturePickerSessionCache` is disabled, even on macOS
    // 26.4+ when a valid screen session with a filter exists.
    EXPECT_FALSE(desktop_capture::RetainNativeScreenCaptureSession(
        source, kTestIdleTimeout));
  }
}

class MacRetainedNativeScreenCaptureSessionTest
    : public NativeScreenCapturePickerMacTest {
 public:
  MacRetainedNativeScreenCaptureSessionTest()
      : NativeScreenCapturePickerMacTest(base::test::ScopedFeatureList(
            media::kMacNativeScreenCapturePickerSessionCache)) {}

 protected:
  static DesktopMediaID MakeNativePickerSource(DesktopMediaID::Type type,
                                               DesktopMediaID::Id session_id) {
    DesktopMediaID source(type, session_id);
    source.id_type = DesktopMediaID::IdType::kNativePickerSession;
    return source;
  }

  SkBitmap CaptureFromRetainedSessionAndWait(
      desktop_capture::RetainedNativeScreenCaptureSession& session) {
    base::test::TestFuture<const SkBitmap&> future;
    std::unique_ptr<desktop_capture::ScreenshotCaptureRequest> request =
        session.CaptureScreenshot(future.GetCallback());
    EXPECT_TRUE(request);
    if (!request) {
      return SkBitmap();
    }
    // `CaptureScreenshot()` must never invoke its callback synchronously before
    // returning.
    EXPECT_FALSE(future.IsReady());
    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    EXPECT_TRUE(future.IsReady());
    if (!future.IsReady()) {
      return SkBitmap();
    }
    return future.Get();
  }
};

TEST_F(MacRetainedNativeScreenCaptureSessionTest,
       WindowSessionReturnsNullEvenWithValidFilter) {
  if (@available(macOS 14.0, *)) {
    desktop_capture::ScopedMacOSVersionOverrideForTesting macos_version(
        26'04'00);
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_WINDOW, /*window_id=*/101);
    const DesktopMediaID window_source =
        MakeNativePickerSource(DesktopMediaID::TYPE_WINDOW, session_id);

    // Window sessions are never cached, even when the picker session holds a
    // valid content filter.
    EXPECT_FALSE(desktop_capture::RetainNativeScreenCaptureSession(
        window_source, kTestIdleTimeout));
  }
}

TEST_F(MacRetainedNativeScreenCaptureSessionTest,
       RetainsScreenSessionCapturesRepeatedlyAndReleasesOnDestruction) {
  if (@available(macOS 14.0, *)) {
    desktop_capture::ScopedMacOSVersionOverrideForTesting macos_version(
        26'04'00);
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    const DesktopMediaID source =
        MakeNativePickerSource(DesktopMediaID::TYPE_SCREEN, session_id);
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    std::unique_ptr<desktop_capture::RetainedNativeScreenCaptureSession>
        session = desktop_capture::RetainNativeScreenCaptureSession(
            source, kTestIdleTimeout);
    ASSERT_TRUE(session);

    // Retaining an already-retained session returns nullptr without disturbing
    // the existing handle.
    EXPECT_FALSE(desktop_capture::RetainNativeScreenCaptureSession(
        source, kTestIdleTimeout));

    for (int i = 0; i < 2; ++i) {
      SCOPED_TRACE(i);
      const SkBitmap bitmap = CaptureFromRetainedSessionAndWait(*session);
      EXPECT_FALSE(bitmap.drawsNothing());
      EXPECT_EQ(bitmap.width(), kTestFrameWidth);
      EXPECT_EQ(bitmap.height(), kTestFrameHeight);
      EXPECT_TRUE(HasSession(session_id));
      EXPECT_FALSE(g_fake_picker.active);
    }

    // Destroying the handle immediately releases the session on the picker.
    session.reset();
    EXPECT_FALSE(HasSession(session_id));
    EXPECT_FALSE(g_fake_picker.active);
  }
}

TEST_F(MacRetainedNativeScreenCaptureSessionTest,
       DestroyingCaptureRequestDropsCallback) {
  if (@available(macOS 14.0, *)) {
    desktop_capture::ScopedMacOSVersionOverrideForTesting macos_version(
        26'04'00);
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    const DesktopMediaID source =
        MakeNativePickerSource(DesktopMediaID::TYPE_SCREEN, session_id);
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    std::unique_ptr<desktop_capture::RetainedNativeScreenCaptureSession>
        session = desktop_capture::RetainNativeScreenCaptureSession(
            source, kTestIdleTimeout);
    ASSERT_TRUE(session);

    bool callback_run = false;
    std::unique_ptr<desktop_capture::ScreenshotCaptureRequest> request =
        session->CaptureScreenshot(base::BindLambdaForTesting(
            [&](const SkBitmap&) { callback_run = true; }));
    ASSERT_TRUE(request);
    request.reset();

    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    EXPECT_FALSE(callback_run);

    // Cancelling one capture request leaves the retained session usable.
    EXPECT_TRUE(HasSession(session_id));
    EXPECT_FALSE(CaptureFromRetainedSessionAndWait(*session).drawsNothing());
  }
}

TEST_F(MacRetainedNativeScreenCaptureSessionTest,
       EvictedSessionDeliversEmptyBitmapAsynchronously) {
  if (@available(macOS 14.0, *)) {
    desktop_capture::ScopedMacOSVersionOverrideForTesting macos_version(
        26'04'00);
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    const DesktopMediaID source =
        MakeNativePickerSource(DesktopMediaID::TYPE_SCREEN, session_id);

    std::unique_ptr<desktop_capture::RetainedNativeScreenCaptureSession>
        session = desktop_capture::RetainNativeScreenCaptureSession(
            source, kTestIdleTimeout);
    ASSERT_TRUE(session);

    // Let the session expire so its content filter is gone while the caller
    // still holds `session`.
    task_environment_.FastForwardBy(kTestIdleTimeout);
    ASSERT_FALSE(HasSession(session_id));

    base::test::TestFuture<const SkBitmap&> future;
    std::unique_ptr<desktop_capture::ScreenshotCaptureRequest> request =
        session->CaptureScreenshot(future.GetCallback());
    ASSERT_TRUE(request);
    // Even when the underlying filter is already missing, `callback` must be
    // invoked asynchronously rather than before `CaptureScreenshot()` returns,
    // without waiting for `kScreenshotFadeOutDelay`.
    EXPECT_FALSE(future.IsReady());

    task_environment_.FastForwardBy(base::TimeDelta());
    ASSERT_TRUE(future.IsReady());
    EXPECT_TRUE(future.Get().drawsNothing());

    // Destroying an already-evicted handle is a no-op and does not deactivate
    // the system picker for another session.
    g_fake_picker.active = true;
    session.reset();
    EXPECT_TRUE(g_fake_picker.active);
  }
}

TEST_F(MacRetainedNativeScreenCaptureSessionTest,
       InFlightRequestOutlivesSessionHandle) {
  if (@available(macOS 14.0, *)) {
    desktop_capture::ScopedMacOSVersionOverrideForTesting macos_version(
        26'04'00);
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    const DesktopMediaID source =
        MakeNativePickerSource(DesktopMediaID::TYPE_SCREEN, session_id);
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    std::unique_ptr<desktop_capture::RetainedNativeScreenCaptureSession>
        session = desktop_capture::RetainNativeScreenCaptureSession(
            source, kTestIdleTimeout);
    ASSERT_TRUE(session);

    base::test::TestFuture<const SkBitmap&> future;
    std::unique_ptr<desktop_capture::ScreenshotCaptureRequest> request =
        session->CaptureScreenshot(future.GetCallback());
    ASSERT_TRUE(request);

    // Destroying `session` releases the underlying picker session, while the
    // outliving `request` still resolves cleanly with an empty bitmap.
    session.reset();
    EXPECT_FALSE(HasSession(session_id));

    task_environment_.FastForwardBy(kScreenshotFadeOutDelay);
    ASSERT_TRUE(future.IsReady());
    EXPECT_TRUE(future.Get().drawsNothing());
  }
}

TEST_F(MacRetainedNativeScreenCaptureSessionTest,
       CancellingOneCoalescedCaptureRequestDeliversFrameToRemainingRequest) {
  if (@available(macOS 14.0, *)) {
    desktop_capture::ScopedMacOSVersionOverrideForTesting macos_version(
        26'04'00);
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    const DesktopMediaID source =
        MakeNativePickerSource(DesktopMediaID::TYPE_SCREEN, session_id);
    ASSERT_NO_FATAL_FAILURE(SetUpFakeFrame());

    std::unique_ptr<desktop_capture::RetainedNativeScreenCaptureSession>
        session = desktop_capture::RetainNativeScreenCaptureSession(
            source, kTestIdleTimeout);
    ASSERT_TRUE(session);

    // Complete one capture so the follow-up captures run immediately.
    ASSERT_FALSE(CaptureFromRetainedSessionAndWait(*session).drawsNothing());
    g_fake_stream_create_count = 0;
    g_defer_fake_stream_delivery = true;

    bool first_called = false;
    std::unique_ptr<desktop_capture::ScreenshotCaptureRequest> first_request =
        session->CaptureScreenshot(base::BindLambdaForTesting(
            [&](const SkBitmap&) { first_called = true; }));
    base::test::TestFuture<const SkBitmap&> second_future;
    std::unique_ptr<desktop_capture::ScreenshotCaptureRequest> second_request =
        session->CaptureScreenshot(second_future.GetCallback());
    ASSERT_EQ(g_fake_stream_create_count, 1);
    ASSERT_EQ(g_deferred_fake_streams.count, 1u);

    first_request.reset();
    [g_deferred_fake_streams[0] deliverFakeFrame];
    task_environment_.FastForwardBy(base::TimeDelta());

    EXPECT_FALSE(first_called);
    ASSERT_TRUE(second_future.IsReady());
    EXPECT_FALSE(second_future.Get().drawsNothing());
  }
}

TEST_F(MacRetainedNativeScreenCaptureSessionTest,
       BelowMacOS26_4ReturnsNullEvenWithValidSession) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    const DesktopMediaID source =
        MakeNativePickerSource(DesktopMediaID::TYPE_SCREEN, session_id);

    for (const int version : {15'04'00, 26'00'00, 26'03'99}) {
      SCOPED_TRACE(version);
      desktop_capture::ScopedMacOSVersionOverrideForTesting below_min(version);
      EXPECT_FALSE(desktop_capture::RetainNativeScreenCaptureSession(
          source, kTestIdleTimeout));
    }

    // The rejected attempts leave the session untouched, so it can still be
    // retained on macOS 26.4.
    {
      desktop_capture::ScopedMacOSVersionOverrideForTesting min_version(
          26'04'00);
      EXPECT_TRUE(desktop_capture::RetainNativeScreenCaptureSession(
          source, kTestIdleTimeout));
    }

    // Later macOS releases also succeed.
    const DesktopMediaID::Id later_session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    const DesktopMediaID later_source =
        MakeNativePickerSource(DesktopMediaID::TYPE_SCREEN, later_session_id);
    {
      desktop_capture::ScopedMacOSVersionOverrideForTesting newer_version(
          27'00'00);
      EXPECT_TRUE(desktop_capture::RetainNativeScreenCaptureSession(
          later_source, kTestIdleTimeout));
    }
  }
}

TEST_F(MacRetainedNativeScreenCaptureSessionTest,
       UsesHostMacOSVersionByDefault) {
  if (@available(macOS 14.0, *)) {
    const DesktopMediaID::Id session_id =
        OpenPickerAndSelect(DesktopMediaID::TYPE_SCREEN);
    const DesktopMediaID source =
        MakeNativePickerSource(DesktopMediaID::TYPE_SCREEN, session_id);

    std::unique_ptr<desktop_capture::RetainedNativeScreenCaptureSession>
        session = desktop_capture::RetainNativeScreenCaptureSession(
            source, kTestIdleTimeout);
    EXPECT_EQ(session != nullptr, base::mac::MacOSVersion() >= 26'04'00);
  }
}

}  // namespace content
