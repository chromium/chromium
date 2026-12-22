// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/capture/screen_capture_kit_device_mac.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>
#import <objc/runtime.h>

#include "base/apple/scoped_cftyperef.h"
#include "base/apple/scoped_objc_class_swizzler.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "content/public/test/browser_task_environment.h"
#include "media/capture/video/mac/test/screen_capture_kit_test_helper.h"
#include "media/capture/video/mock_video_capture_device_client.h"
#include "media/capture/video/video_capture_device.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using testing::_;

// Globals used for swizzling.
// `g_simulated_windows` and `g_simulated_displays` are inputs to the swizzled
// API. `g_captured_stream` is an output captured from the swizzled API.
// WARNING: This pattern is NOT thread-safe for parallel test execution within
// the same process. Ensure tests run sequentially.
static NSArray* g_simulated_windows = nil;
static NSArray* g_simulated_displays = nil;
static id g_captured_stream = nil;

// --- Swizzling Categories ----------------------------------------------------

@interface SCShareableContent (ScreenCaptureKitDeviceMacTest)
+ (void)fakeGetShareableContentWithCompletionHandler:
    (void (^)(SCShareableContent*, NSError*))completionHandler;
@end

@implementation SCShareableContent (ScreenCaptureKitDeviceMacTest)
+ (void)fakeGetShareableContentWithCompletionHandler:
    (void (^)(SCShareableContent*, NSError*))completionHandler {
  NSArray* windows = g_simulated_windows ? g_simulated_windows : @[];
  NSArray* displays = g_simulated_displays ? g_simulated_displays : @[];

  id content = [[FakeSCShareableContent alloc]
      initWithWindows:(NSArray<FakeSCWindow*>*)windows
             displays:(NSArray<FakeSCDisplay*>*)displays];
  completionHandler(content, nil);
}
@end

@interface SCContentFilter (ScreenCaptureKitDeviceMacTest)
- (instancetype)initFakeWithDisplay:(id)display
                   excludingWindows:(NSArray*)windows;
- (instancetype)initFakeWithDesktopIndependentWindow:(id)window;
@end

@implementation SCContentFilter (ScreenCaptureKitDeviceMacTest)
- (instancetype)initFakeWithDisplay:(id)display
                   excludingWindows:(NSArray*)windows {
  return [super init];
}
- (instancetype)initFakeWithDesktopIndependentWindow:(id)window {
  return [super init];
}
@end

@interface FakeSCStream : NSObject
@property(class, copy) void (^onCreate)(FakeSCStream*);
@property(copy) void (^onStart)(void (^)(NSError*));
@property(copy) void (^onStop)(void (^)(NSError*));
@property(strong) id<SCStreamOutput> output;
@property(assign) BOOL stopCalled;
- (instancetype)initWithFilter:(SCContentFilter*)filter
                 configuration:(SCStreamConfiguration*)config
                      delegate:(id<SCStreamDelegate>)delegate
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;
@end

@implementation FakeSCStream
@synthesize onStart = _onStart;
@synthesize onStop = _onStop;
@synthesize output = _output;
@synthesize stopCalled = _stopCalled;

static void (^g_onCreate)(FakeSCStream*) = nil;

+ (void (^)(FakeSCStream*))onCreate {
  return g_onCreate;
}

+ (void)setOnCreate:(void (^)(FakeSCStream*))onCreate {
  g_onCreate = onCreate;
}

- (instancetype)initWithFilter:(SCContentFilter*)filter
                 configuration:(SCStreamConfiguration*)config
                      delegate:(id<SCStreamDelegate>)delegate {
  if (self = [super init]) {
    if (g_onCreate) {
      g_onCreate(self);
    }
  }
  return self;
}

- (BOOL)addStreamOutput:(id<SCStreamOutput>)output
                   type:(SCStreamOutputType)type
     sampleHandlerQueue:(dispatch_queue_t)sampleHandlerQueue
                  error:(NSError**)error {
  self.output = output;
  return YES;
}

- (BOOL)removeStreamOutput:(id<SCStreamOutput>)output
                      type:(SCStreamOutputType)type
                     error:(NSError**)error {
  self.output = nil;
  return YES;
}

- (void)startCaptureWithCompletionHandler:
    (void (^)(NSError* error))completionHandler {
  if (self.onStart) {
    self.onStart(completionHandler);
  } else {
    completionHandler(nil);
  }
}

- (void)stopCaptureWithCompletionHandler:
    (void (^)(NSError* error))completionHandler {
  self.stopCalled = YES;
  if (self.onStop) {
    self.onStop(completionHandler);
  } else {
    completionHandler(nil);
  }
}

- (void)updateConfiguration:(SCStreamConfiguration*)streamConfiguration
          completionHandler:(void (^)(NSError* error))completionHandler {
  completionHandler(nil);
}

- (void)updateContentFilter:(SCContentFilter*)contentFilter
          completionHandler:(void (^)(NSError* error))completionHandler {
  completionHandler(nil);
}

@end

@interface SCStream (ScreenCaptureKitDeviceMacTest)
- (instancetype)initFakeWithFilter:(SCContentFilter*)filter
                     configuration:(SCStreamConfiguration*)config
                          delegate:(id<SCStreamDelegate>)delegate;
@end

@implementation SCStream (ScreenCaptureKitDeviceMacTest)
- (instancetype)initFakeWithFilter:(SCContentFilter*)filter
                     configuration:(SCStreamConfiguration*)config
                          delegate:(id<SCStreamDelegate>)delegate {
  // We return a new FakeSCStream instead of self.
  return (SCStream*)[[FakeSCStream alloc] initWithFilter:filter
                                           configuration:config
                                                delegate:delegate];
}
@end

namespace content {

class ScreenCaptureKitDeviceMacTest : public testing::Test {
 public:
  ScreenCaptureKitDeviceMacTest() = default;

  void SetUp() override {
    if (@available(macOS 13.2, *)) {
      shareable_content_swizzler_ =
          std::make_unique<base::apple::ScopedObjCClassSwizzler>(
              [SCShareableContent class],
              @selector(getShareableContentWithCompletionHandler:),
              @selector(fakeGetShareableContentWithCompletionHandler:));

      content_filter_window_swizzler_ =
          std::make_unique<base::apple::ScopedObjCClassSwizzler>(
              [SCContentFilter class],
              @selector(initWithDesktopIndependentWindow:),
              @selector(initFakeWithDesktopIndependentWindow:));

      content_filter_display_swizzler_ =
          std::make_unique<base::apple::ScopedObjCClassSwizzler>(
              [SCContentFilter class],
              @selector(initWithDisplay:excludingWindows:),
              @selector(initFakeWithDisplay:excludingWindows:));

      sc_stream_init_swizzler_ =
          std::make_unique<base::apple::ScopedObjCClassSwizzler>(
              [SCStream class],
              @selector(initWithFilter:configuration:delegate:),
              @selector(initFakeWithFilter:configuration:delegate:));
    } else {
      GTEST_SKIP() << "Skipping tests on macOS < 13.2";
    }
  }

  void TearDown() override {
    device_ = nullptr;
    shareable_content_swizzler_.reset();
    content_filter_window_swizzler_.reset();
    content_filter_display_swizzler_.reset();
    sc_stream_init_swizzler_.reset();
    g_simulated_windows = nil;
    g_simulated_displays = nil;
    g_captured_stream = nil;

    [FakeSCStream setOnCreate:nil];
  }

  void CreateDevice(const DesktopMediaID& source) {
    if (@available(macOS 13.2, *)) {
      device_ = CreateScreenCaptureKitDeviceMac(
          source, /*is_native_picker=*/false, nil, base::DoNothing(), nullptr);
    }
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<media::VideoCaptureDevice> device_;
  std::unique_ptr<base::apple::ScopedObjCClassSwizzler>
      shareable_content_swizzler_;
  std::unique_ptr<base::apple::ScopedObjCClassSwizzler>
      content_filter_window_swizzler_;
  std::unique_ptr<base::apple::ScopedObjCClassSwizzler>
      content_filter_display_swizzler_;
  std::unique_ptr<base::apple::ScopedObjCClassSwizzler>
      sc_stream_init_swizzler_;

  void SetupContent(NSArray* windows, NSArray* displays = nil) {
    g_simulated_windows = windows;
    g_simulated_displays = displays;
  }

  void InitDevice(DesktopMediaID source) { CreateDevice(source); }

  void InitNativePickerDevice(const DesktopMediaID& source) {
    if (@available(macOS 13.2, *)) {
      FakeSCWindow* window = [[FakeSCWindow alloc] init];
      SCContentFilter* filter = [[SCContentFilter alloc]
          initWithDesktopIndependentWindow:(SCWindow*)window];
      device_ =
          CreateScreenCaptureKitDeviceMac(source, /*is_native_picker=*/true,
                                          filter, base::DoNothing(), nullptr);
    }
  }

  std::unique_ptr<media::MockVideoCaptureDeviceClient> CreateClient() {
    return std::make_unique<media::MockVideoCaptureDeviceClient>();
  }

  void StartDevice(
      std::unique_ptr<media::MockVideoCaptureDeviceClient> mock_client) {
    [FakeSCStream setOnCreate:^(FakeSCStream* stream) {
      g_captured_stream = stream;
    }];

    media::VideoCaptureParams params;
    params.requested_format = media::VideoCaptureFormat(
        gfx::Size(100, 100), 30.0f, media::PIXEL_FORMAT_NV12);

    base::RunLoop run_loop;
    EXPECT_CALL(*mock_client, OnStarted())
        .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

    device_->AllocateAndStart(params, std::move(mock_client));
    run_loop.Run();

    ASSERT_TRUE(g_captured_stream);
    ASSERT_TRUE(((FakeSCStream*)g_captured_stream).output);
  }

  void StartDeviceExpectingStartError(NSError* start_error) {
    [FakeSCStream setOnCreate:^(FakeSCStream* stream) {
      g_captured_stream = stream;
      stream.onStart = ^(void (^completionHandler)(NSError*)) {
        completionHandler(start_error);
      };
    }];

    auto mock_client = CreateClient();
    base::RunLoop error_loop;
    EXPECT_CALL(
        *mock_client,
        OnError(media::VideoCaptureError::kScreenCaptureKitFailedStartCapture,
                _, _))
        .WillOnce(base::test::RunClosure(error_loop.QuitClosure()));

    media::VideoCaptureParams params;
    params.requested_format = media::VideoCaptureFormat(
        gfx::Size(100, 100), 30.0f, media::PIXEL_FORMAT_NV12);
    device_->AllocateAndStart(params, std::move(mock_client));
    error_loop.Run();
  }

  void SimulateFrame() {
    ASSERT_TRUE(g_captured_stream);
    // Send a frame.
    base::apple::ScopedCFTypeRef<CMSampleBufferRef> sample_buffer;
    // Create dummy sample buffer.
    {
      base::apple::ScopedCFTypeRef<CVPixelBufferRef> pixel_buffer;
      // IOSurface-backed.
      NSDictionary* options = @{(id)kCVPixelBufferIOSurfacePropertiesKey : @{}};
      ASSERT_EQ(
          CVPixelBufferCreate(kCFAllocatorDefault, 100, 100,
                              kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange,
                              (__bridge CFDictionaryRef)options,
                              pixel_buffer.InitializeInto()),
          kCVReturnSuccess);

      base::apple::ScopedCFTypeRef<CMVideoFormatDescriptionRef> format_desc;
      ASSERT_EQ(CMVideoFormatDescriptionCreateForImageBuffer(
                    kCFAllocatorDefault, pixel_buffer.get(),
                    format_desc.InitializeInto()),
                noErr);

      CMSampleTimingInfo timing_info = {
          .duration = kCMTimeInvalid,
          .presentationTimeStamp = CMTimeMake(0, 1),
          .decodeTimeStamp = kCMTimeInvalid};

      ASSERT_EQ(
          CMSampleBufferCreateForImageBuffer(
              kCFAllocatorDefault, pixel_buffer.get(), true, nullptr, nullptr,
              format_desc.get(), &timing_info, sample_buffer.InitializeInto()),
          noErr);
    }

    [((FakeSCStream*)g_captured_stream).output
                       stream:(SCStream*)g_captured_stream
        didOutputSampleBuffer:sample_buffer.get()
                       ofType:SCStreamOutputTypeScreen];
  }

  void SimulateAndVerifyFrame(
      media::MockVideoCaptureDeviceClient* mock_client) {
    base::RunLoop frame_loop;
    EXPECT_CALL(*mock_client,
                OnIncomingCapturedExternalBuffer(_, _, _, _, _, _, _))
        .WillOnce(base::test::RunClosure(frame_loop.QuitClosure()));

    ASSERT_NO_FATAL_FAILURE(SimulateFrame());
    frame_loop.Run();
  }
};

TEST_F(ScreenCaptureKitDeviceMacTest, StartAndCaptureFrame) {
  if (@available(macOS 13.2, *)) {
    FakeSCRunningApplication* app =
        [[FakeSCRunningApplication alloc] initWithProcessID:100
                                            applicationName:@"Fake App"
                                           bundleIdentifier:@"com.fake.app"];
    FakeSCWindow* window =
        [[FakeSCWindow alloc] initWithID:1
                                   title:@"Fake Window"
                       owningApplication:app
                             windowLayer:0
                                   frame:CGRectMake(0, 0, 100, 100)
                                onScreen:YES];
    SetupContent(@[ window ]);

    DesktopMediaID source(DesktopMediaID::TYPE_WINDOW, 1);
    InitDevice(source);

    auto mock_client = CreateClient();
    media::MockVideoCaptureDeviceClient* mock_client_ptr = mock_client.get();

    // Transfer ownership to device.
    ASSERT_NO_FATAL_FAILURE(StartDevice(std::move(mock_client)));

    // Send frame and verify.
    ASSERT_NO_FATAL_FAILURE(SimulateAndVerifyFrame(mock_client_ptr));

    device_->StopAndDeAllocate();
  } else {
    GTEST_SKIP();
  }
}

TEST_F(ScreenCaptureKitDeviceMacTest,
       NativePickerSessionWithNilFilterReturnsError) {
  if (@available(macOS 13.2, *)) {
    DesktopMediaID source(DesktopMediaID::TYPE_SCREEN, 1);

    // Create device with is_native_picker = true and filter = nil.
    device_ = CreateScreenCaptureKitDeviceMac(source, /*is_native_picker=*/true,
                                              nil, base::DoNothing(), nullptr);

    auto mock_client = std::make_unique<media::MockVideoCaptureDeviceClient>();

    EXPECT_CALL(
        *mock_client,
        OnError(media::VideoCaptureError::kScreenCaptureKitFailedStartCapture,
                _, _))
        .Times(1);

    media::VideoCaptureParams params;
    device_->AllocateAndStart(params, std::move(mock_client));
  } else {
    GTEST_SKIP();
  }
}

TEST_F(ScreenCaptureKitDeviceMacTest, StopsCaptureOnScreensDidSleep) {
  if (@available(macOS 13.2, *)) {
    FakeSCRunningApplication* app =
        [[FakeSCRunningApplication alloc] initWithProcessID:100
                                            applicationName:@"Fake App"
                                           bundleIdentifier:@"com.fake.app"];
    FakeSCWindow* window =
        [[FakeSCWindow alloc] initWithID:1
                                   title:@"Fake Window"
                       owningApplication:app
                             windowLayer:0
                                   frame:CGRectMake(0, 0, 100, 100)
                                onScreen:YES];
    SetupContent(@[ window ]);

    DesktopMediaID source(DesktopMediaID::TYPE_WINDOW, 1);
    InitDevice(source);

    auto mock_client = CreateClient();
    base::RunLoop error_loop;
    EXPECT_CALL(
        *mock_client,
        OnError(media::VideoCaptureError::kScreenCaptureKitStreamError, _, _))
        .WillOnce(base::test::RunClosure(error_loop.QuitClosure()));

    ASSERT_NO_FATAL_FAILURE(StartDevice(std::move(mock_client)));

    [[[NSWorkspace sharedWorkspace] notificationCenter]
        postNotificationName:NSWorkspaceScreensDidSleepNotification
                      object:nil];
    error_loop.Run();

    EXPECT_TRUE(((FakeSCStream*)g_captured_stream).stopCalled);
    device_->StopAndDeAllocate();
  } else {
    GTEST_SKIP();
  }
}

TEST_F(ScreenCaptureKitDeviceMacTest, StopsCaptureOnApplicationWillTerminate) {
  if (@available(macOS 13.2, *)) {
    FakeSCRunningApplication* app =
        [[FakeSCRunningApplication alloc] initWithProcessID:100
                                            applicationName:@"Fake App"
                                           bundleIdentifier:@"com.fake.app"];
    FakeSCWindow* window =
        [[FakeSCWindow alloc] initWithID:1
                                   title:@"Fake Window"
                       owningApplication:app
                             windowLayer:0
                                   frame:CGRectMake(0, 0, 100, 100)
                                onScreen:YES];
    SetupContent(@[ window ]);

    DesktopMediaID source(DesktopMediaID::TYPE_WINDOW, 1);
    InitDevice(source);

    auto mock_client = CreateClient();
    base::RunLoop error_loop;
    EXPECT_CALL(
        *mock_client,
        OnError(media::VideoCaptureError::kScreenCaptureKitStreamError, _, _))
        .WillOnce(base::test::RunClosure(error_loop.QuitClosure()));

    ASSERT_NO_FATAL_FAILURE(StartDevice(std::move(mock_client)));

    [[NSNotificationCenter defaultCenter]
        postNotificationName:NSApplicationWillTerminateNotification
                      object:nil];
    error_loop.Run();

    EXPECT_TRUE(((FakeSCStream*)g_captured_stream).stopCalled);
    device_->StopAndDeAllocate();
  } else {
    GTEST_SKIP();
  }
}

TEST_F(ScreenCaptureKitDeviceMacTest,
       ScreensDidSleepDuringShareableContentLookupDoesNotStartStream) {
  if (@available(macOS 13.2, *)) {
    FakeSCRunningApplication* app =
        [[FakeSCRunningApplication alloc] initWithProcessID:100
                                            applicationName:@"Fake App"
                                           bundleIdentifier:@"com.fake.app"];
    FakeSCWindow* window =
        [[FakeSCWindow alloc] initWithID:1
                                   title:@"Fake Window"
                       owningApplication:app
                             windowLayer:0
                                   frame:CGRectMake(0, 0, 100, 100)
                                onScreen:YES];
    SetupContent(@[ window ]);

    DesktopMediaID source(DesktopMediaID::TYPE_WINDOW, 1);
    InitDevice(source);

    [FakeSCStream setOnCreate:^(FakeSCStream* stream) {
      g_captured_stream = stream;
    }];

    auto mock_client = CreateClient();
    EXPECT_CALL(*mock_client, OnStarted()).Times(0);
    EXPECT_CALL(
        *mock_client,
        OnError(media::VideoCaptureError::kScreenCaptureKitStreamError, _, _))
        .Times(1);

    media::VideoCaptureParams params;
    params.requested_format = media::VideoCaptureFormat(
        gfx::Size(100, 100), 30.0f, media::PIXEL_FORMAT_NV12);
    // The shareable content result is posted back to the device task runner,
    // so the lookup is still pending when AllocateAndStart() returns.
    device_->AllocateAndStart(params, std::move(mock_client));

    [[[NSWorkspace sharedWorkspace] notificationCenter]
        postNotificationName:NSWorkspaceScreensDidSleepNotification
                      object:nil];

    // The lookup result was posted to this task runner before the quit task,
    // so it has run (or been cancelled) by the time the loop quits.
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();

    // The pending lookup must not create a stream after the display slept.
    EXPECT_FALSE(g_captured_stream);
    device_->StopAndDeAllocate();
  } else {
    GTEST_SKIP();
  }
}

TEST_F(ScreenCaptureKitDeviceMacTest,
       StartCaptureUmaDoesNotRecordForChromePicker) {
  if (@available(macOS 13.2, *)) {
    base::HistogramTester histogram_tester;
    FakeSCRunningApplication* app =
        [[FakeSCRunningApplication alloc] initWithProcessID:100
                                            applicationName:@"Fake App"
                                           bundleIdentifier:@"com.fake.app"];
    FakeSCWindow* window =
        [[FakeSCWindow alloc] initWithID:1
                                   title:@"Fake Window"
                       owningApplication:app
                             windowLayer:0
                                   frame:CGRectMake(0, 0, 100, 100)
                                onScreen:YES];
    SetupContent(@[ window ]);

    DesktopMediaID source(DesktopMediaID::TYPE_WINDOW, 1);
    InitDevice(source);

    ASSERT_NO_FATAL_FAILURE(StartDevice(CreateClient()));

    histogram_tester.ExpectTotalCount(
        "Media.ScreenCaptureKit.SCContentSharingPicker.StartCaptureResult", 0);

    device_->StopAndDeAllocate();
  } else {
    GTEST_SKIP();
  }
}

TEST_F(ScreenCaptureKitDeviceMacTest,
       StartCaptureUmaRecordsSuccessForNativePicker) {
  if (@available(macOS 13.2, *)) {
    base::HistogramTester histogram_tester;
    DesktopMediaID source(DesktopMediaID::TYPE_WINDOW, 1);
    InitNativePickerDevice(source);

    ASSERT_NO_FATAL_FAILURE(StartDevice(CreateClient()));

    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.StartCaptureResult", 0,
        1);

    device_->StopAndDeAllocate();
  } else {
    GTEST_SKIP();
  }
}

TEST_F(ScreenCaptureKitDeviceMacTest,
       StartCaptureUmaRecordsSCStreamErrorForNativePicker) {
  if (@available(macOS 13.2, *)) {
    base::HistogramTester histogram_tester;
    DesktopMediaID source(DesktopMediaID::TYPE_WINDOW, 1);
    InitNativePickerDevice(source);

    NSError* start_error =
        [NSError errorWithDomain:SCStreamErrorDomain
                            code:SCStreamErrorMissingEntitlements
                        userInfo:nil];
    StartDeviceExpectingStartError(start_error);

    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.StartCaptureResult",
        SCStreamErrorMissingEntitlements, 1);

    device_->StopAndDeAllocate();
  } else {
    GTEST_SKIP();
  }
}

TEST_F(ScreenCaptureKitDeviceMacTest,
       StartCaptureUmaRecordsNonSCStreamErrorDomainForNativePicker) {
  if (@available(macOS 13.2, *)) {
    base::HistogramTester histogram_tester;
    DesktopMediaID source(DesktopMediaID::TYPE_WINDOW, 1);
    InitNativePickerDevice(source);

    NSError* start_error = [NSError errorWithDomain:NSCocoaErrorDomain
                                               code:4099
                                           userInfo:nil];
    StartDeviceExpectingStartError(start_error);

    histogram_tester.ExpectUniqueSample(
        "Media.ScreenCaptureKit.SCContentSharingPicker.StartCaptureResult", 1,
        1);

    device_->StopAndDeAllocate();
  } else {
    GTEST_SKIP();
  }
}

TEST_F(ScreenCaptureKitDeviceMacTest,
       DestroyDuringPendingStopDoesNotInvokeStopCallback) {
  if (@available(macOS 13.2, *)) {
    FakeSCRunningApplication* app =
        [[FakeSCRunningApplication alloc] initWithProcessID:100
                                            applicationName:@"Fake App"
                                           bundleIdentifier:@"com.fake.app"];
    FakeSCWindow* window =
        [[FakeSCWindow alloc] initWithID:1
                                   title:@"Fake Window"
                       owningApplication:app
                             windowLayer:0
                                   frame:CGRectMake(0, 0, 100, 100)
                                onScreen:YES];
    SetupContent(@[ window ]);

    DesktopMediaID source(DesktopMediaID::TYPE_WINDOW, 1);
    bool stop_callback_run = false;
    int teardown_count = 0;
    device_ = CreateScreenCaptureKitDeviceMac(
        source, /*is_native_picker=*/false, nil, base::DoNothing(), nullptr,
        base::BindLambdaForTesting([&]() { stop_callback_run = true; }),
        base::BindLambdaForTesting([&]() { ++teardown_count; }));

    ASSERT_NO_FATAL_FAILURE(StartDevice(CreateClient()));

    __block void (^pending_stop_handler)(NSError*) = nil;
    FakeSCStream* fake_stream = (FakeSCStream*)g_captured_stream;
    fake_stream.onStop = ^(void (^completionHandler)(NSError*)) {
      pending_stop_handler = [completionHandler copy];
    };

    device_->StopAndDeAllocate();
    EXPECT_TRUE(fake_stream.stopCalled);
    ASSERT_TRUE(pending_stop_handler);
    EXPECT_FALSE(stop_callback_run);

    // Destroying the device before the stream finishes stopping must not run
    // `stop_callback` early from the destructor's `OnStop()` call.
    device_.reset();
    EXPECT_FALSE(stop_callback_run);

    pending_stop_handler(nil);
    pending_stop_handler = nil;
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();

    EXPECT_FALSE(stop_callback_run);
    EXPECT_EQ(teardown_count, 1);
  } else {
    GTEST_SKIP();
  }
}

TEST_F(ScreenCaptureKitDeviceMacTest,
       TeardownCallbackPostedAsynchronouslyAndSafeToDestroyDevice) {
  if (@available(macOS 13.2, *)) {
    FakeSCRunningApplication* app =
        [[FakeSCRunningApplication alloc] initWithProcessID:100
                                            applicationName:@"Fake App"
                                           bundleIdentifier:@"com.fake.app"];
    FakeSCWindow* window =
        [[FakeSCWindow alloc] initWithID:1
                                   title:@"Fake Window"
                       owningApplication:app
                             windowLayer:0
                                   frame:CGRectMake(0, 0, 100, 100)
                                onScreen:YES];
    SetupContent(@[ window ]);

    DesktopMediaID source(DesktopMediaID::TYPE_WINDOW, 1);
    int teardown_count = 0;
    device_ = CreateScreenCaptureKitDeviceMac(
        source, /*is_native_picker=*/false, nil, base::DoNothing(), nullptr,
        base::DoNothing(), base::BindLambdaForTesting([&]() {
          ++teardown_count;
          device_.reset();
        }));

    auto mock_client = CreateClient();
    bool error_called = false;
    EXPECT_CALL(
        *mock_client,
        OnError(media::VideoCaptureError::kScreenCaptureKitStreamError, _, _))
        .WillOnce([&](media::VideoCaptureError, const base::Location&,
                      const std::string&) { error_called = true; });
    ASSERT_NO_FATAL_FAILURE(StartDevice(std::move(mock_client)));

    [[[NSWorkspace sharedWorkspace] notificationCenter]
        postNotificationName:NSWorkspaceScreensDidSleepNotification
                      object:nil];

    // `OnSystemSleepOrTerminate()` runs `client()->OnError()` immediately after
    // `OnStop()`. Posting `teardown_callback` guarantees it cannot destroy the
    // device before that call completes.
    EXPECT_TRUE(error_called);
    EXPECT_EQ(teardown_count, 0);
    EXPECT_TRUE(device_);

    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();

    EXPECT_EQ(teardown_count, 1);
    EXPECT_FALSE(device_);
  } else {
    GTEST_SKIP();
  }
}

}  // namespace content
