// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/capture/native_screen_capture_picker_mac.h"

#import <AppKit/AppKit.h>
#import <CoreMedia/CoreMedia.h>
#import <CoreVideo/CoreVideo.h>
#import <Foundation/Foundation.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/extend.h"
#include "base/containers/span.h"
#include "base/features.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/power_monitor/power_monitor.h"
#include "base/strings/strcat.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "base/threading/thread_checker.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/timer/timer.h"
#include "content/browser/media/capture/desktop_capture_util_mac.h"
#include "content/browser/media/capture/native_screen_capture_picker.h"
#include "content/browser/media/capture/screen_capture_kit_device_mac.h"
#include "content/browser/screenlock_monitor/screenlock_monitor.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/desktop_capture.h"
#include "content/public/browser/desktop_media_id.h"
#include "media/base/media_switches.h"
#include "media/capture/video/video_capture_device.h"
#include "skia/ext/skia_utils_mac.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkPixmap.h"
#include "third_party/webrtc/modules/desktop_capture/mac/window_list_utils.h"
#include "ui/base/cocoa/permissions_utils.h"
#include "ui/display/display.h"
#include "ui/display/display_observer.h"

// Enables the allowsChangingSelectedContent property on the native macOS
// picker (SCContentSharingPicker). This allows users to select a new window or
// screen to share without restarting the stream and enables the capture to
// follow an app into its fullscreen presentation mode.
// TODO(crbug.com/409475502): Remove this feature once it has been rolled out to
// stable for a few milestones.
BASE_FEATURE(kAllowChangingSelectedContent, base::FEATURE_ENABLED_BY_DEFAULT);

using Source = webrtc::DesktopCapturer::Source;
using PickerErrorCallback = base::RepeatingCallback<void(NSError*)>;

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class SCContentSharingPickerOperation {
  kPresentScreen_Start = 0,
  kPresentScreen_Update = 1,
  kPresentScreen_Cancel = 2,
  kPresentScreen_Error = 3,
  kPresentWindow_Start = 4,
  kPresentWindow_Update = 5,
  kPresentWindow_Cancel = 6,
  kPresentWindow_Error = 7,
  kMaxValue = kPresentWindow_Error
};

void API_AVAILABLE(macos(14.0))
    LogToUma(SCContentSharingPickerOperation operation) {
  base::UmaHistogramEnumeration(
      "Media.ScreenCaptureKit.SCContentSharingPicker2", operation);
}

void API_AVAILABLE(macos(14.0))
    LogUpdateToUma(content::DesktopMediaID::Type type) {
  LogToUma(type == content::DesktopMediaID::Type::TYPE_SCREEN
               ? SCContentSharingPickerOperation::kPresentScreen_Update
               : SCContentSharingPickerOperation::kPresentWindow_Update);
}

void API_AVAILABLE(macos(14.0))
    LogCancelToUma(content::DesktopMediaID::Type type) {
  LogToUma(type == content::DesktopMediaID::Type::TYPE_SCREEN
               ? SCContentSharingPickerOperation::kPresentScreen_Cancel
               : SCContentSharingPickerOperation::kPresentWindow_Cancel);
}

void API_AVAILABLE(macos(14.0))
    LogErrorToUma(content::DesktopMediaID::Type type) {
  LogToUma(type == content::DesktopMediaID::Type::TYPE_SCREEN
               ? SCContentSharingPickerOperation::kPresentScreen_Error
               : SCContentSharingPickerOperation::kPresentWindow_Error);
}

API_AVAILABLE(macos(14.0))
@interface PickerObserver : NSObject <SCContentSharingPickerObserver>
- (instancetype)
    initWithPickerCallback:
        (base::RepeatingCallback<void(SCContentFilter*, SCStream*)>)
            pickerCallback
            cancelCallback:
                (base::RepeatingCallback<void(SCStream*)>)cancelCallback
             errorCallback:
                 (base::RepeatingCallback<void(NSError*)>)errorCallback
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;
@end

@implementation PickerObserver {
  base::RepeatingCallback<void(SCContentFilter*, SCStream*)> _pickerCallback;
  base::RepeatingCallback<void(SCStream*)> _cancelCallback;
  PickerErrorCallback _errorCallback;
}

- (instancetype)initWithPickerCallback:
                    (base::RepeatingCallback<void(SCContentFilter*, SCStream*)>)
                        pickerCallback
                        cancelCallback:
                            (base::RepeatingCallback<void(SCStream*)>)
                                cancelCallback
                         errorCallback:(PickerErrorCallback)errorCallback {
  if ((self = [super init])) {
    _pickerCallback = std::move(pickerCallback);
    _cancelCallback = std::move(cancelCallback);
    _errorCallback = std::move(errorCallback);
  }
  return self;
}

- (void)contentSharingPicker:(SCContentSharingPicker*)picker
         didUpdateWithFilter:(SCContentFilter*)filter
                   forStream:(SCStream*)stream {
  _pickerCallback.Run(filter, stream);
}

- (void)contentSharingPicker:(SCContentSharingPicker*)picker
          didCancelForStream:(SCStream*)stream {
  _cancelCallback.Run(stream);
}

- (void)contentSharingPickerStartDidFailWithError:(NSError*)error {
  _errorCallback.Run(error);
}
@end

namespace {

// Frame queue depth for one-shot screenshot capture. Setting to 1 minimizes
// frame buffer allocation and latency in ScreenCaptureKit.
constexpr NSInteger kScreenshotQueueDepth = 1;

// Maximum duration to wait for a frame from ScreenCaptureKit before timing out.
constexpr base::TimeDelta kScreenshotTimeout = base::Seconds(5);

// Delay allowing the system picker window to complete its fade-out animation
// before capturing the screen.
constexpr base::TimeDelta kPickerFadeOutDelay = base::Milliseconds(250);

// Default resolution used as fallback when filter content rect is empty.
constexpr int kDefaultFallbackWidth = 1920;
constexpr int kDefaultFallbackHeight = 1080;

}  // namespace

// Helper object that captures a single video frame from an SCStream and stops
// capture immediately. SCScreenshotManager unconditionally enforces
// system-level TCC screen recording permissions in macOS System Settings
// (returning error -3801 when not granted), whereas SCStream is officially
// authorized by Apple to capture without global permissions when using an
// SCContentFilter originating from the SCContentSharingPicker.
API_AVAILABLE(macos(14.0))
@interface EphemeralFrameGrabber : NSObject <SCStreamOutput, SCStreamDelegate>
- (instancetype)initWithCallback:
    (base::OnceCallback<void(const SkBitmap&)>)callback
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;
- (void)startWithFilter:(SCContentFilter*)filter
          configuration:(SCStreamConfiguration*)config;
- (void)finishWithBitmap:(const SkBitmap&)bitmap;
@end

API_AVAILABLE(macos(14.0))
@implementation EphemeralFrameGrabber {
  base::OnceCallback<void(const SkBitmap&)> _callback;
  SCStream* __strong _stream;
  std::unique_ptr<base::OneShotTimer> _timeoutTimer;
  scoped_refptr<base::SingleThreadTaskRunner> _taskRunner;
  EphemeralFrameGrabber* __strong _selfRetain;
}

- (instancetype)initWithCallback:
    (base::OnceCallback<void(const SkBitmap&)>)callback {
  if ((self = [super init])) {
    _callback = std::move(callback);
    _taskRunner = base::SingleThreadTaskRunner::GetCurrentDefault();
    _timeoutTimer = std::make_unique<base::OneShotTimer>();
  }
  return self;
}

- (void)startWithFilter:(SCContentFilter*)filter
          configuration:(SCStreamConfiguration*)config {
  CHECK(_taskRunner->RunsTasksInCurrentSequence(), base::NotFatalUntil::M160);
  NSError* error = nil;
  _stream = [[SCStream alloc] initWithFilter:filter
                               configuration:config
                                    delegate:self];
  if (!_stream) {
    [self finishWithBitmap:SkBitmap()];
    return;
  }

  if (![_stream addStreamOutput:self
                           type:SCStreamOutputTypeScreen
             sampleHandlerQueue:dispatch_get_main_queue()
                          error:&error] ||
      error) {
    [self finishWithBitmap:SkBitmap()];
    return;
  }

  _selfRetain = self;

  _timeoutTimer->Start(FROM_HERE, kScreenshotTimeout,
                       base::BindOnce(
                           [](EphemeralFrameGrabber* grabber) {
                             [grabber finishWithBitmap:SkBitmap()];
                           },
                           base::Unretained(self)));

  __block EphemeralFrameGrabber* strongSelf = self;
  [_stream startCaptureWithCompletionHandler:^(NSError* _Nullable startError) {
    if (startError) {
      [strongSelf finishWithBitmap:SkBitmap()];
    }
  }];
}

- (void)stream:(SCStream*)stream
    didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer
                   ofType:(SCStreamOutputType)type {
  CHECK(_taskRunner->RunsTasksInCurrentSequence(), base::NotFatalUntil::M160);
  if (type != SCStreamOutputTypeScreen || !_callback) {
    return;
  }

  CVPixelBufferRef pixelBuffer = CMSampleBufferGetImageBuffer(sampleBuffer);
  if (!pixelBuffer) {
    [self finishWithBitmap:SkBitmap()];
    return;
  }

  if (CVPixelBufferLockBaseAddress(pixelBuffer, kCVPixelBufferLock_ReadOnly) !=
      kCVReturnSuccess) {
    [self finishWithBitmap:SkBitmap()];
    return;
  }

  const size_t width = CVPixelBufferGetWidth(pixelBuffer);
  const size_t height = CVPixelBufferGetHeight(pixelBuffer);
  const size_t bytes_per_row = CVPixelBufferGetBytesPerRow(pixelBuffer);
  const void* src = CVPixelBufferGetBaseAddress(pixelBuffer);

  SkBitmap bitmap;
  if (src && width > 0 && height > 0) {
    SkImageInfo info = SkImageInfo::Make(width, height, kBGRA_8888_SkColorType,
                                         kPremul_SkAlphaType);
    if (bitmap.tryAllocPixels(info)) {
      SkPixmap src_pixmap(info, src, bytes_per_row);
      bitmap.writePixels(src_pixmap);
      // Mark immutable so coalesced callbacks safely share the pixel buffer.
      bitmap.setImmutable();
    }
  }
  CVPixelBufferUnlockBaseAddress(pixelBuffer, kCVPixelBufferLock_ReadOnly);

  [self finishWithBitmap:bitmap];
}

- (void)stream:(SCStream*)stream didStopWithError:(NSError*)error {
  [self finishWithBitmap:SkBitmap()];
}

- (void)finishWithBitmap:(const SkBitmap&)bitmap {
  if (!_taskRunner->RunsTasksInCurrentSequence()) {
    _taskRunner->PostTask(
        FROM_HERE,
        base::BindOnce([](EphemeralFrameGrabber* grabber,
                          SkBitmap bmp) { [grabber finishWithBitmap:bmp]; },
                       base::Unretained(self), bitmap));
    return;
  }

  if (!_callback) {
    return;
  }

  _timeoutTimer->Stop();
  auto callback = std::move(_callback);
  SCStream* stream = _stream;
  _stream = nil;

  if (stream) {
    [stream stopCaptureWithCompletionHandler:^(NSError* _Nullable error){
    }];
  }

  std::move(callback).Run(bitmap);
  _selfRetain = nil;
}
@end

namespace content {

// When enabled, this allows you to change the maximum number of streams you can
// share with the native picker to kMaxContentShareCountValue.
BASE_FEATURE(kMaxContentShareCount, base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<int> kMaxContentShareCountValue = {
    &kMaxContentShareCount, "max_content_share_count", 50};

namespace {

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class SCContentSharingPickerSessionEvent {
  kPickerOpened = 0,
  kWindowListUpdated = 1,
  kPrimaryAppRemoved = 2,
  kApplicationAudioRequested = 3,
  kMaxValue = kApplicationAudioRequested
};

void LogSessionEvent(SCContentSharingPickerSessionEvent event) {
  base::UmaHistogramEnumeration(
      "Media.ScreenCaptureKit.SCContentSharingPicker.SessionEvent", event);
}

void LogSessionCacheEndReason(ScreenCaptureKitSessionCacheEndReason reason) {
  base::UmaHistogramEnumeration(
      "Media.ScreenCaptureKit.SessionCache.SessionEndReason", reason);
}

void LogSessionCacheHit(bool is_hit) {
  base::UmaHistogramBoolean("Media.ScreenCaptureKit.SessionCache.CacheHit",
                            is_hit);
}

void LogSessionCacheLatency(bool is_cached, base::TimeDelta elapsed) {
  base::UmaHistogramTimes(
      is_cached ? "Media.ScreenCaptureKit.SessionCache.Latency.Cached"
                : "Media.ScreenCaptureKit.SessionCache.Latency.Uncached",
      elapsed);
}

std::string_view GetPickerTypeHistogramSuffix(DesktopMediaID::Type type) {
  switch (type) {
    case DesktopMediaID::Type::TYPE_SCREEN:
      return "Screen";
    case DesktopMediaID::Type::TYPE_WINDOW:
      return "Window";
    case DesktopMediaID::Type::TYPE_NONE:
    case DesktopMediaID::Type::TYPE_WEB_CONTENTS:
      NOTREACHED();
  }
}

// LINT.IfChange(SCContentSharingPickerRequestOutcomeSuffix)
std::string_view GetRequestOutcomeHistogramSuffix(
    SCContentSharingPickerRequestOutcome outcome) {
  switch (outcome) {
    case SCContentSharingPickerRequestOutcome::kSelected:
      return "Selected";
    case SCContentSharingPickerRequestOutcome::kCancelledByUser:
      return "CancelledByUser";
    case SCContentSharingPickerRequestOutcome::kFailedWithError:
      return "FailedWithError";
    case SCContentSharingPickerRequestOutcome::kClosedBeforeResponse:
      return "ClosedBeforeResponse";
    case SCContentSharingPickerRequestOutcome::kScreenLockedBeforeResponse:
      return "ScreenLockedBeforeResponse";
    case SCContentSharingPickerRequestOutcome::kDestroyedBeforeResponse:
      return "DestroyedBeforeResponse";
    case SCContentSharingPickerRequestOutcome::kRejectedAlreadyPending:
      return "RejectedAlreadyPending";
  }
}
// LINT.ThenChange(//tools/metrics/histograms/metadata/media/histograms.xml:SCContentSharingPickerRequestOutcomeSuffix)

void LogPickerRequestTracking(DesktopMediaID::Type type,
                              SCContentSharingPickerRequestTracking step) {
  base::UmaHistogramEnumeration(
      base::StrCat(
          {"Media.ScreenCaptureKit.SCContentSharingPicker.RequestTracking.",
           GetPickerTypeHistogramSuffix(type)}),
      step);
}

void LogPickerRequestOutcome(DesktopMediaID::Type type,
                             SCContentSharingPickerRequestOutcome outcome,
                             base::TimeDelta elapsed) {
  LogPickerRequestTracking(
      type, SCContentSharingPickerRequestTracking::kOutcomeRecorded);
  const std::string_view type_suffix = GetPickerTypeHistogramSuffix(type);
  base::UmaHistogramEnumeration(
      base::StrCat(
          {"Media.ScreenCaptureKit.SCContentSharingPicker.RequestOutcome.",
           type_suffix}),
      outcome);
  base::UmaHistogramLongTimes(
      base::StrCat(
          {"Media.ScreenCaptureKit.SCContentSharingPicker.TimeToOutcome.",
           type_suffix, ".", GetRequestOutcomeHistogramSuffix(outcome)}),
      elapsed);
}

API_AVAILABLE(macos(14.0))
NativeScreenCapturePickerMac::GetWindowOwnerPidCallback& GetTestingCallback() {
  static base::NoDestructor<
      NativeScreenCapturePickerMac::GetWindowOwnerPidCallback>
      callback;
  return *callback;
}

API_AVAILABLE(macos(14.0))
pid_t GetWindowOwnerPid(DesktopMediaID::Id id) {
  if (auto& testing_callback = GetTestingCallback()) {
    return testing_callback.Run(id);
  }
  return webrtc::GetWindowOwnerPid(id);
}

API_AVAILABLE(macos(14.0))
NativeScreenCapturePickerMac::IsScreenCaptureAllowedCallback&
GetScreenCaptureAllowedTestingCallback() {
  static base::NoDestructor<
      NativeScreenCapturePickerMac::IsScreenCaptureAllowedCallback>
      callback;
  return *callback;
}

API_AVAILABLE(macos(14.0))
bool IsGlobalScreenCaptureAllowed() {
  if (auto& testing_callback = GetScreenCaptureAllowedTestingCallback()) {
    return testing_callback.Run();
  }
  return ui::IsScreenCaptureAllowed();
}

// Returns the backing scale factor of the NSScreen that contains the majority
// of the given `rect` (specified in ScreenCaptureKit's logical coordinates).
CGFloat GetBackingScaleFactorForRect(CGRect rect) {
  NSRect flipped_rect;
  flipped_rect.origin.x = rect.origin.x;
  flipped_rect.size = rect.size;

  // Convert ScreenCaptureKit coordinates (y=0 at the top-left of primary
  // screen) to AppKit coordinates (y=0 at the bottom-left of primary screen).
  NSArray<NSScreen*>* screens = [NSScreen screens];
  if (screens.count == 0) {
    return 1.0;
  }

  CGFloat primary_height = screens[0].frame.size.height;
  flipped_rect.origin.y = primary_height - (rect.origin.y + rect.size.height);

  // We find the screen with the largest overlapping intersection area with our
  // rect. We do not use a simple contains check because the window might span
  // multiple monitors or be partially offscreen.
  NSScreen* best_screen = screens[0];
  CGFloat max_area = 0;
  for (NSScreen* screen in screens) {
    const NSRect intersection = NSIntersectionRect(screen.frame, flipped_rect);
    const CGFloat area = intersection.size.width * intersection.size.height;
    if (area > max_area) {
      max_area = area;
      best_screen = screen;
    }
  }
  return best_screen.backingScaleFactor;
}

API_AVAILABLE(macos(14.0))
std::atomic<NativeScreenCapturePickerMac*> g_instance{nullptr};

base::TimeDelta GetMaxCachedSessionIdleTimeout() {
  const base::TimeDelta max_timeout =
      media::kMacNativeScreenCapturePickerSessionCacheMaxIdleTimeout.Get();
  return (max_timeout.is_positive() && !max_timeout.is_inf())
             ? max_timeout
             : media::kMacNativeScreenCapturePickerSessionCacheMaxIdleTimeout
                   .default_value;
}

class MacScreenshotCaptureRequest
    : public desktop_capture::ScreenshotCaptureRequest {
 public:
  explicit MacScreenshotCaptureRequest(
      base::OnceCallback<void(const SkBitmap&)> callback)
      : callback_(std::move(callback)) {}
  ~MacScreenshotCaptureRequest() override = default;

  void OnResult(const SkBitmap& bitmap) {
    if (callback_) {
      std::move(callback_).Run(bitmap);
    }
  }

  base::WeakPtr<MacScreenshotCaptureRequest> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  base::OnceCallback<void(const SkBitmap&)> callback_;
  base::WeakPtrFactory<MacScreenshotCaptureRequest> weak_ptr_factory_{this};
};

class API_AVAILABLE(macos(14.0)) MacRetainedNativeScreenCaptureSession
    : public desktop_capture::RetainedNativeScreenCaptureSession {
 public:
  MacRetainedNativeScreenCaptureSession(
      base::WeakPtr<NativeScreenCapturePickerMac> picker,
      DesktopMediaID::Id session_id)
      : picker_(std::move(picker)), session_id_(session_id) {
    CHECK_CURRENTLY_ON(BrowserThread::UI);
  }

  MacRetainedNativeScreenCaptureSession(
      const MacRetainedNativeScreenCaptureSession&) = delete;
  MacRetainedNativeScreenCaptureSession& operator=(
      const MacRetainedNativeScreenCaptureSession&) = delete;

  ~MacRetainedNativeScreenCaptureSession() override {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
    // Tests and shutdown-ordered owners may destroy the handle after
    // `BrowserThread::UI` has already been torn down, at which point the picker
    // instance is gone and nothing remains to release.
    if (!BrowserThread::IsThreadInitialized(BrowserThread::UI)) {
      return;
    }
    CHECK_CURRENTLY_ON(BrowserThread::UI);
    if (picker_) {
      picker_->ReleaseRetainedSession(session_id_);
    }
  }

  // RetainedNativeScreenCaptureSession:
  std::unique_ptr<desktop_capture::ScreenshotCaptureRequest> CaptureScreenshot(
      base::OnceCallback<void(const SkBitmap&)> callback) override {
    CHECK_CURRENTLY_ON(BrowserThread::UI);
    auto request =
        std::make_unique<MacScreenshotCaptureRequest>(std::move(callback));
    auto result_callback = base::BindOnce(
        &MacScreenshotCaptureRequest::OnResult, request->GetWeakPtr());
    if (picker_) {
      picker_->CaptureScreenshot(
          session_id_,
          base::BindPostTaskToCurrentDefault(std::move(result_callback)));
    } else {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(result_callback), SkBitmap()));
    }
    return request;
  }

 private:
  base::WeakPtr<NativeScreenCapturePickerMac> picker_;
  const DesktopMediaID::Id session_id_;
  THREAD_CHECKER(thread_checker_);
};
}  // namespace

// static
NativeScreenCapturePickerMac* NativeScreenCapturePickerMac::GetInstance() {
  CHECK(BrowserThread::CurrentlyOn(BrowserThread::UI));
  return g_instance.load();
}

void API_AVAILABLE(macos(14.0))
    NativeScreenCapturePickerMac::SetGetWindowOwnerPidForTesting(  // IN-TEST
        GetWindowOwnerPidCallback callback) {
  GetTestingCallback() = std::move(callback);
}

void API_AVAILABLE(macos(14.0)) NativeScreenCapturePickerMac::
    SetIsScreenCaptureAllowedForTesting(  // IN-TEST
        IsScreenCaptureAllowedCallback callback) {
  GetScreenCaptureAllowedTestingCallback() = std::move(callback);
}

NativeScreenCapturePickerMac::PendingScreenshotRequest::
    PendingScreenshotRequest(ScreenshotCallback callback)
    : callback(std::move(callback)) {}
NativeScreenCapturePickerMac::PendingScreenshotRequest::
    PendingScreenshotRequest(PendingScreenshotRequest&&) = default;
NativeScreenCapturePickerMac::PendingScreenshotRequest&
NativeScreenCapturePickerMac::PendingScreenshotRequest::operator=(
    PendingScreenshotRequest&&) = default;
NativeScreenCapturePickerMac::PendingScreenshotRequest::
    ~PendingScreenshotRequest() = default;

NativeScreenCapturePickerMac::CaptureSession::CaptureSession() = default;
NativeScreenCapturePickerMac::CaptureSession::~CaptureSession() = default;

// static
void NativeScreenCapturePickerMac::ResolveScreenshotRequests(
    std::vector<PendingScreenshotRequest> requests,
    const SkBitmap& bitmap) {
  for (auto& request : requests) {
    if (request.callback) {
      std::move(request.callback).Run(bitmap);
    }
  }
}

NativeScreenCapturePickerMac::NativeScreenCapturePickerMac()
    : device_task_runner_(base::SingleThreadTaskRunner::GetCurrentDefault()) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(!g_instance.load())
      << "Only one instance of NativeScreenCapturePickerMac is allowed.";
  g_instance.store(this);
  if (ScreenlockMonitor* monitor = ScreenlockMonitor::Get()) {
    monitor->AddObserver(this);
  }
  base::PowerMonitor::GetInstance()->AddPowerSuspendObserver(this);
}

NativeScreenCapturePickerMac::~NativeScreenCapturePickerMac() {
  if (picker_callback_) {
    RecordPendingPickerOutcome(
        SCContentSharingPickerRequestOutcome::kDestroyedBeforeResponse);
  }
  if (ScreenlockMonitor* monitor = ScreenlockMonitor::Get()) {
    monitor->RemoveObserver(this);
  }
  display_observer_.reset();
  base::PowerMonitor::GetInstance()->RemovePowerSuspendObserver(this);
  std::vector<PendingScreenshotRequest> pending_requests =
      TakeAllPendingRequestsAndEraseSessions(
          ScreenCaptureKitSessionCacheEndReason::kPickerDestroyed);
  g_instance.store(nullptr);
  // Invalidate weak pointers before running callbacks so none can reach this
  // dying picker instance.
  weak_ptr_factory_.InvalidateWeakPtrs();
  ResolveScreenshotRequests(std::move(pending_requests), SkBitmap());
}

void NativeScreenCapturePickerMac::Open(
    DesktopMediaID::Type type,
    base::OnceCallback<void(DesktopMediaID::Id)> created_callback,
    base::OnceCallback<void(Source)> picker_callback,
    base::OnceClosure cancel_callback,
    base::OnceClosure error_callback,
    base::OnceCallback<void(DesktopMediaID::Id)> stop_audio_callback) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M160);
  CHECK(type == DesktopMediaID::Type::TYPE_SCREEN ||
        type == DesktopMediaID::Type::TYPE_WINDOW);
  if (@available(macOS 14.0, *)) {
    LogPickerRequestTracking(type,
                             SCContentSharingPickerRequestTracking::kOpened);
    if (picker_callback_) {
      // The system picker is already showing for another request; reject this
      // one rather than displacing the in-flight selection.
      CHECK(active_picker_timer_.has_value());
      LogPickerRequestOutcome(
          type, SCContentSharingPickerRequestOutcome::kRejectedAlreadyPending,
          active_picker_timer_->Elapsed());
      std::move(error_callback).Run();
      return;
    }

    active_picker_source_id_++;
    active_picker_type_ = type;
    LogSessionEvent(SCContentSharingPickerSessionEvent::kPickerOpened);
    picker_callback_ = std::move(picker_callback);
    cancel_callback_ = std::move(cancel_callback);
    error_callback_ = std::move(error_callback);
    active_picker_timer_.emplace();

    // Ensure the session entry exists and store the stop_audio_callback.
    auto& session = GetOrCreateCaptureSession(active_picker_source_id_);
    session.stop_audio_callback = std::move(stop_audio_callback);
    session.primary_audio_capture_id.reset();

    PickerUpdateCallback observer_update_callback = base::BindPostTask(
        device_task_runner_,
        base::BindRepeating(
            &NativeScreenCapturePickerMac::OnPickerObserverUpdated,
            weak_ptr_factory_.GetWeakPtr()));

    PickerCancelCallback observer_cancel_callback = base::BindPostTask(
        device_task_runner_,
        base::BindRepeating(
            &NativeScreenCapturePickerMac::OnPickerObserverCancelled,
            weak_ptr_factory_.GetWeakPtr()));

    PickerErrorCallback observer_error_callback = base::BindPostTask(
        device_task_runner_,
        base::BindRepeating(
            &NativeScreenCapturePickerMac::OnPickerObserverEncounteredError,
            weak_ptr_factory_.GetWeakPtr()));
    SCContentSharingPicker* picker = [SCContentSharingPicker sharedPicker];
    if (!picker_observer_) {
      picker_observer_ = [[PickerObserver alloc]
          initWithPickerCallback:std::move(observer_update_callback)
                  cancelCallback:std::move(observer_cancel_callback)
                   errorCallback:std::move(observer_error_callback)];
      [picker addObserver:picker_observer_];
    }

    std::move(created_callback).Run(active_picker_source_id_);
    picker.active = true;
    SCContentSharingPickerConfiguration* config = [picker defaultConfiguration];
    if (base::FeatureList::IsEnabled(kAllowChangingSelectedContent)) {
      config.allowsChangingSelectedContent = true;
    } else {
      config.allowsChangingSelectedContent = false;
    }
    NSMutableArray<NSNumber*>* excluded_window_ids = [NSMutableArray array];
    for (NSWindow* window in [NSApp windows]) {
      if (![window isVisible] && ![window isMiniaturized] &&
          [window windowNumber] > 0) {
        [excluded_window_ids addObject:@([window windowNumber])];
      }
    }
    config.excludedWindowIDs = excluded_window_ids;
    NSNumber* max_stream_count = @(kMaxContentShareCountValue.Get());
    if (type == DesktopMediaID::Type::TYPE_SCREEN) {
      config.allowedPickerModes = SCContentSharingPickerModeSingleDisplay;
      picker.defaultConfiguration = config;
      picker.maximumStreamCount = max_stream_count;
      [picker presentPickerUsingContentStyle:SCShareableContentStyleDisplay];
      VLOG(1) << "NSCPM::Open: Show screen-sharing picker for source id = "
              << active_picker_source_id_;
      LogToUma(SCContentSharingPickerOperation::kPresentScreen_Start);
    } else {
      config.allowedPickerModes = SCContentSharingPickerModeSingleWindow;
      picker.defaultConfiguration = config;
      picker.maximumStreamCount = max_stream_count;
      [picker presentPickerUsingContentStyle:SCShareableContentStyleWindow];
      VLOG(1) << "NSCPM::Open: Show window-sharing picker for source id = "
              << active_picker_source_id_;
      LogToUma(SCContentSharingPickerOperation::kPresentWindow_Start);
    }
  } else {
    NOTREACHED();
  }
}

void NativeScreenCapturePickerMac::UpdateAudioStatusForSession(
    CaptureSession& session,
    DesktopMediaID::Id session_id,
    SCContentFilter* filter) {
  if (@available(macOS 15.2, *)) {
    // At the initial update, set `primary_audio_capture_id` to the
    // ApplicationAudioCaptureId of the application that owns the
    // first of the selected windows. Since the picker is run in
    // single-window mode, this list should typically only contain one
    // window.
    if (!session.primary_audio_capture_id && filter.includedWindows.count > 0) {
      SCWindow* first_window = filter.includedWindows.firstObject;
      session.primary_audio_capture_id = GetApplicationAudioCaptureIdForProcess(
          GetWindowOwnerPid(first_window.windowID));
      if (session.primary_audio_capture_id) {
        VLOG(1) << "NSCPM::UpdateAudioStatus: session " << session_id
                << " Set primary_audio_capture_id = "
                << session.primary_audio_capture_id->bundle_id;
      }
    }

    // If no window owned by the primary application remains in the
    // selection, the `stop_audio_callback` is called to signal that
    // audio capture should stop.
    if (session.primary_audio_capture_id && session.stop_audio_callback) {
      bool primary_app_present = false;
      for (SCWindow* window in filter.includedWindows) {
        if (GetApplicationAudioCaptureIdForProcess(GetWindowOwnerPid(
                window.windowID)) == session.primary_audio_capture_id) {
          primary_app_present = true;
          break;
        }
      }

      if (!primary_app_present) {
        VLOG(1) << "NSCPM::UpdateAudioStatus: session " << session_id
                << " Primary application no longer present. Triggering "
                   "stop_audio_callback.";
        if (!session.primary_app_removed_logged) {
          session.primary_app_removed_logged = true;
          LogSessionEvent(
              SCContentSharingPickerSessionEvent::kPrimaryAppRemoved);
        }
        std::move(session.stop_audio_callback).Run(session_id);
      }
    }
  }
}

void NativeScreenCapturePickerMac::OnPickerObserverUpdated(
    SCContentFilter* filter,
    SCStream* stream) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M160);

  DesktopMediaID::Id session_id = 0;
  if (stream) {
    auto it = stream_to_id_map_.find(stream);
    if (it != stream_to_id_map_.end()) {
      session_id = it->second.session_id;
    }
  } else {
    session_id = active_picker_source_id_;
  }

  if (session_id == 0) {
    VLOG(1) << "NSCPM::OnPickerObserverUpdated: session_id is 0";
    return;
  }

  if (!stream && !picker_callback_) {
    VLOG(1) << "NSCPM::OnPickerObserverUpdated: "
               "picker_callback_ is null for source id = "
            << session_id;
    return;
  }

  auto& session = GetOrCreateCaptureSession(session_id);
  session.filter = filter;

  UpdateAudioStatusForSession(session, session_id, filter);

  // If `stream` is non-nil, this is an update to an already active capture
  // session (e.g., the user added a window or changed their selection via the
  // native macOS UI). ScreenCaptureKit automatically applies the new filter to
  // the active SCStream under the hood. There is no need to manually call
  // `[stream updateContentFilter...]`. We only update `session.filter` above so
  // the correct filter is preserved if the stream needs to be recreated later
  // (e.g., due to applyConstraints() changing the resolution).
  if (stream) {
    VLOG(1) << "NSCPM::OnPickerObserverUpdated: "
               "stream found in stream_to_id_map_ for source id "
            << session_id;
    if (!session.window_list_updated_logged) {
      session.window_list_updated_logged = true;
      LogSessionEvent(SCContentSharingPickerSessionEvent::kWindowListUpdated);
    }
    return;
  }

  VLOG(1) << "NSCPM::OnPickerObserverUpdated: for source id = " << session_id;

  if (!session.received_first_response) {
    session.received_first_response = true;
    LogUpdateToUma(active_picker_type_);
  }
  RecordPendingPickerOutcome(SCContentSharingPickerRequestOutcome::kSelected);

  cancel_callback_.Reset();
  error_callback_.Reset();

  Source source;
  source.id = session_id;
  if (@available(macOS 15.2, *)) {
    if (filter && filter.includedDisplays.count > 0) {
      const CGDirectDisplayID display_id =
          filter.includedDisplays.firstObject.displayID;
      source.display_id = display_id;
      session.display_id = static_cast<int64_t>(display_id);
    }
  }

  // On macOS 26.4 without global Screen Recording permission, confirming a new
  // unassociated `SCContentSharingPicker` selection immediately invalidates any
  // previously retained stopped `SCContentFilter` (while leaving live
  // unretained capture streams untouched). Later attempting to start an
  // `SCStream` with an invalidated filter fails with `SCStreamErrorDomain`
  // -3801 and triggers a macOS System Settings Screen Recording prompt. When
  // global Screen Recording TCC is already granted, multiple stopped filters
  // remain capturable, so skip eager eviction in that case. Check for prior
  // retained sessions first so picks with no cached sessions avoid querying
  // TCC. `MaybeDeactivatePicker()` is omitted here because `picker_callback_`
  // is still set and would make deactivation a no-op anyway.
  std::vector<PendingScreenshotRequest> superseded_requests;
  const bool has_prior_retained =
      std::ranges::any_of(sessions_, [session_id](const auto& entry) {
        return entry.first != session_id &&
               entry.second->is_retained_for_screenshots;
      });
  if (has_prior_retained && !IsGlobalScreenCaptureAllowed()) {
    superseded_requests = TakePendingRequestsAndEraseRetainedSessionsIf(
        [session_id](DesktopMediaID::Id other_id, const CaptureSession&) {
          return other_id != session_id;
        },
        ScreenCaptureKitSessionCacheEndReason::kSupersededByPickerSelection);
  }

  // Deliver the new selection before resolving superseded callbacks so a
  // superseded caller cannot synchronously open another picker or deactivate
  // `picker.active` before `picker_callback_` receives `source`.
  std::move(picker_callback_).Run(source);
  ResolveScreenshotRequests(std::move(superseded_requests), SkBitmap());
}

void NativeScreenCapturePickerMac::OnPickerObserverCancelled(SCStream* stream) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M160);
  if (stream) {
    auto it = stream_to_id_map_.find(stream);
    if (it != stream_to_id_map_.end()) {
      VLOG(1) << "NSCPM::OnPickerObserverCancelled: source id = "
              << it->second.session_id;
      // TODO(https://crbug.com/409475502): Decide if we want to add logging
      // here or do something else.
    } else {
      VLOG(1) << "NSCPM::OnPickerObserverCancelled: "
                 "stream not found in stream_to_id_map_";
    }
    return;
  }

  if (!cancel_callback_) {
    VLOG(1) << "NSCPM::OnPickerObserverCancelled: "
               "cancel_callback_ is null for source id = "
            << active_picker_source_id_;
    return;
  }

  VLOG(1) << "NSCPM::OnPickerObserverCancelled: sourcce id = "
          << active_picker_source_id_;
  auto& session = GetOrCreateCaptureSession(active_picker_source_id_);
  if (!session.received_first_response) {
    session.received_first_response = true;
    LogCancelToUma(active_picker_type_);
  }
  if (picker_callback_) {
    RecordPendingPickerOutcome(
        SCContentSharingPickerRequestOutcome::kCancelledByUser);
  }
  picker_callback_.Reset();
  error_callback_.Reset();
  std::move(cancel_callback_).Run();
  MaybeDeactivatePicker();
}

void NativeScreenCapturePickerMac::OnPickerObserverEncounteredError(
    NSError* error) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M160);

  if (!error_callback_) {
    VLOG(1) << "NSCPM::OnPickerObserverEncounteredError: "
               "error_callback_ is null for source id = "
            << active_picker_source_id_;
    return;
  }

  VLOG(1) << "NSCPM::OnPickerObserverEncounteredError: source id = "
          << active_picker_source_id_ << ", code = " << [error code]
          << ", domain = " << [error domain]
          << ", description = " << [error localizedDescription];
  auto& session = GetOrCreateCaptureSession(active_picker_source_id_);
  if (!session.received_first_response) {
    session.received_first_response = true;
    LogErrorToUma(active_picker_type_);
  }
  if (picker_callback_) {
    RecordPendingPickerOutcome(
        SCContentSharingPickerRequestOutcome::kFailedWithError);
  }
  picker_callback_.Reset();
  cancel_callback_.Reset();
  std::move(error_callback_).Run();
  MaybeDeactivatePicker();
}

void NativeScreenCapturePickerMac::UpdateStreamMap(DeviceToken device,
                                                   DesktopMediaID::Id id,
                                                   SCStream* stream) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M160);
  if (@available(macOS 14.0, *)) {
    // This callback is posted, so it can arrive after Close(),
    // OnScreenLocked(), or the device's own teardown already dropped it.
    // Registering the stream then would keep it alive with nothing left to
    // release it.
    if (!stream || !active_devices_.contains(device)) {
      return;
    }
    EraseStreamsForSession(id);
    stream_to_id_map_[stream] = {id, device};

    VLOG(1) << "NSCPM::UpdateStreamMap: for source id = " << id;
  } else {
    NOTREACHED();
  }
}

void NativeScreenCapturePickerMac::OnDeviceTornDown(DeviceToken device) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());
  auto it = active_devices_.find(device);
  if (it == active_devices_.end()) {
    // Close() or OnScreenLocked() already released this device.
    return;
  }
  const DesktopMediaID::Id id = it->second;
  active_devices_.erase(it);
  EraseStreamsForDevice(device);
  // CreateDevice() stopped the session's cleanup timer, so start it again once
  // no device uses the session. Skip retained sessions, whose idle timer uses
  // the same `cleanup_timer` (retention is refused while a device exists).
  if (!HasActiveDevice(id)) {
    auto session_it = sessions_.find(id);
    if (session_it != sessions_.end() &&
        !session_it->second->is_retained_for_screenshots) {
      ScheduleCleanup(id);
    }
  }
  MaybeDeactivatePicker();
  VLOG(1) << "NSCPM::OnDeviceTornDown: for source id = " << id;
}

void NativeScreenCapturePickerMac::EraseStreamsForSession(
    DesktopMediaID::Id id) {
  absl::erase_if(stream_to_id_map_, [id](const auto& stream_entry) {
    return stream_entry.second.session_id == id;
  });
}

void NativeScreenCapturePickerMac::EraseStreamsForDevice(DeviceToken device) {
  absl::erase_if(stream_to_id_map_, [device](const auto& stream_entry) {
    return stream_entry.second.device == device;
  });
}

void NativeScreenCapturePickerMac::EraseDevicesForSession(
    DesktopMediaID::Id id) {
  absl::erase_if(active_devices_, [id](const auto& device_entry) {
    return device_entry.second == id;
  });
}

bool NativeScreenCapturePickerMac::HasActiveDevice(
    DesktopMediaID::Id id) const {
  return std::ranges::any_of(active_devices_, [id](const auto& device_entry) {
    return device_entry.second == id;
  });
}

void NativeScreenCapturePickerMac::Close(DesktopMediaID device_id) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M160);
  if (@available(macOS 14.0, *)) {
    if (device_id.id == active_picker_source_id_) {
      if (picker_callback_) {
        RecordPendingPickerOutcome(
            SCContentSharingPickerRequestOutcome::kClosedBeforeResponse);
      }
      picker_callback_.Reset();
      cancel_callback_.Reset();
      error_callback_.Reset();
    }
    // Release right away rather than waiting for the device's teardown, which
    // follows shortly after. The teardown then finds nothing left to do.
    EraseStreamsForSession(device_id.id);
    EraseDevicesForSession(device_id.id);
    std::vector<PendingScreenshotRequest> pending_requests;
    if (auto it = sessions_.find(device_id.id);
        it != sessions_.end() && it->second->is_retained_for_screenshots) {
      // Retained sessions are for repeated screenshots only and never restart a
      // live capture device (e.g., on `applyConstraints()`), so release the
      // content filter immediately rather than keeping the 60-second grace
      // period.
      LogSessionCacheEndReason(ScreenCaptureKitSessionCacheEndReason::kClosed);
      pending_requests = TakePendingRequestsAndEraseSession(device_id.id);
    } else {
      ScheduleCleanup(device_id.id);
    }
    MaybeDeactivatePicker();
    VLOG(1) << "NSCPM::Close: for source id = " << device_id.id;
    ResolveScreenshotRequests(std::move(pending_requests), SkBitmap());
  } else {
    NOTREACHED();
  }
}

void NativeScreenCapturePickerMac::OnScreenLocked() {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M160);
  if (@available(macOS 14.0, *)) {
    VLOG(1) << "NSCPM::OnScreenLocked: clearing " << sessions_.size()
            << " session(s), " << stream_to_id_map_.size()
            << " stream mapping(s), pending picker = "
            << static_cast<bool>(cancel_callback_);
    if (picker_callback_) {
      RecordPendingPickerOutcome(
          SCContentSharingPickerRequestOutcome::kScreenLockedBeforeResponse);
    }
    picker_callback_.Reset();
    error_callback_.Reset();
    base::OnceClosure cancel_callback = std::move(cancel_callback_);
    std::vector<PendingScreenshotRequest> pending_requests =
        TakeAllPendingRequestsAndEraseSessions(
            ScreenCaptureKitSessionCacheEndReason::kScreenLock);
    MaybeDeactivatePicker();
    // Run pending screenshot and cancel callbacks last. They may call back into
    // this object (for example, to Open() a new picker), and that new state
    // must not be wiped by the clearing above.
    ResolveScreenshotRequests(std::move(pending_requests), SkBitmap());
    if (cancel_callback) {
      std::move(cancel_callback).Run();
    }
  }
}

void NativeScreenCapturePickerMac::OnSuspend() {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());
  EvictRetainedSessionsIf(
      [](DesktopMediaID::Id, const CaptureSession&) { return true; },
      ScreenCaptureKitSessionCacheEndReason::kSystemSleep);
}

void NativeScreenCapturePickerMac::OnDisplaysRemoved(
    const display::Displays& removed_displays) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());
  EvictRetainedSessionsIf(
      [&removed_displays](DesktopMediaID::Id, const CaptureSession& session) {
        return session.display_id.has_value() &&
               std::ranges::any_of(
                   removed_displays,
                   [id = *session.display_id](const display::Display& display) {
                     return display.id() == id;
                   });
      },
      ScreenCaptureKitSessionCacheEndReason::kDisplayChanged);
}

void NativeScreenCapturePickerMac::OnDisplayMetricsChanged(
    const display::Display& display,
    uint32_t changed_metrics) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());
  constexpr uint32_t kRelevantMetrics =
      display::DisplayObserver::DISPLAY_METRIC_BOUNDS |
      display::DisplayObserver::DISPLAY_METRIC_DEVICE_SCALE_FACTOR;
  if (changed_metrics & kRelevantMetrics) {
    const int64_t display_id = display.id();
    EvictRetainedSessionsIf(
        [display_id](DesktopMediaID::Id, const CaptureSession& session) {
          return session.display_id == display_id;
        },
        ScreenCaptureKitSessionCacheEndReason::kDisplayChanged);
  }
}

void NativeScreenCapturePickerMac::EvictRetainedSessionsIf(
    base::FunctionRef<bool(DesktopMediaID::Id, const CaptureSession&)>
        predicate,
    ScreenCaptureKitSessionCacheEndReason reason) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());
  const size_t sessions_before = sessions_.size();
  std::vector<PendingScreenshotRequest> pending_requests =
      TakePendingRequestsAndEraseRetainedSessionsIf(predicate, reason);
  if (sessions_.size() == sessions_before) {
    return;
  }
  MaybeDeactivatePicker();
  ResolveScreenshotRequests(std::move(pending_requests), SkBitmap());
}

void NativeScreenCapturePickerMac::GetApplicationAudioCaptureId(
    DesktopMediaID::Id session_id,
    GetApplicationAudioCaptureIdCallback callback) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M160);
  std::optional<desktop_capture::ApplicationAudioCaptureId>
      application_audio_capture_id;

  auto it = sessions_.find(session_id);
  if (it != sessions_.end()) {
    if (!it->second->application_audio_requested_logged) {
      it->second->application_audio_requested_logged = true;
      LogSessionEvent(
          SCContentSharingPickerSessionEvent::kApplicationAudioRequested);
    }
    application_audio_capture_id = it->second->primary_audio_capture_id;
  }

  std::move(callback).Run(application_audio_capture_id);
}

std::unique_ptr<media::VideoCaptureDevice>
NativeScreenCapturePickerMac::CreateDevice(const DesktopMediaID& source) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M160);

  // The launcher reaches here several thread hops after the session was
  // picked, so OnScreenLocked() or a cleanup may have dropped it by now.
  // Recreating it would mark the source active with no Close() to follow.
  // Returning null makes the launch fail or abort cleanly instead.
  auto it = sessions_.find(source.id);
  if (it == sessions_.end() || !it->second->filter) {
    VLOG(1) << "NSCPM::CreateDevice: no session for source.id = " << source.id;
    return nullptr;
  }
  CaptureSession& session = *it->second;
  if (session.is_retained_for_screenshots) {
    VLOG(1) << "NSCPM::CreateDevice: session is retained for screenshots, "
               "source.id = "
            << source.id;
    return nullptr;
  }
  const DeviceToken device = next_device_token_;
  std::unique_ptr<media::VideoCaptureDevice> capture_device =
      CreateScreenCaptureKitDeviceMac(
          source, /*is_native_picker=*/true, session.filter,
          base::BindPostTask(
              device_task_runner_,
              base::BindOnce(&NativeScreenCapturePickerMac::UpdateStreamMap,
                             weak_ptr_factory_.GetWeakPtr(), device)),
          /*pip_screen_capture_coordinator_proxy=*/nullptr,
          /*stop_callback=*/base::DoNothing(),
          /*teardown_callback=*/
          base::BindOnce(&NativeScreenCapturePickerMac::OnDeviceTornDown,
                         weak_ptr_factory_.GetWeakPtr(), device));
  if (!capture_device) {
    return nullptr;
  }

  ++next_device_token_;
  session.cleanup_timer.Stop();
  active_devices_[device] = source.id;
  SCContentSharingPicker* picker = [SCContentSharingPicker sharedPicker];
  picker.active = true;
  VLOG(1) << "NSCPM::CreateDevice: source.id = " << source.id
          << ", sessions_.count = " << sessions_.size();
  return capture_device;
}

void NativeScreenCapturePickerMac::ScheduleCleanup(DesktopMediaID::Id id) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M160);
  // Don't bring back a session that was already dropped, for example by
  // OnScreenLocked() before a delayed Close() arrived.
  auto it = sessions_.find(id);
  if (it == sessions_.end()) {
    return;
  }
  // We need to retain the content filter for some time in case the device is
  // restarted, e.g., when ApplyConstraints is called on a MediaStreamTrack.
  it->second->cleanup_timer.Start(
      FROM_HERE, base::Seconds(60),
      base::BindOnce(
          &NativeScreenCapturePickerMac::CleanupContentFilter,
          // Passing `this` is safe since `sessions_` is owned by `this`.
          base::Unretained(this), id));
}

std::vector<NativeScreenCapturePickerMac::PendingScreenshotRequest>
NativeScreenCapturePickerMac::TakePendingRequestsAndEraseSession(
    DesktopMediaID::Id id) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M160);
  std::vector<PendingScreenshotRequest> pending_requests;
  if (auto it = sessions_.find(id); it != sessions_.end()) {
    pending_requests = std::move(it->second->pending_screenshot_requests);
    sessions_.erase(it);
  }
  EraseStreamsForSession(id);

  VLOG(1) << "NSCPM::TakePendingRequestsAndEraseSession: source id = " << id
          << ", sessions_.count = " << sessions_.size()
          << ", stream_to_id_map_.count = " << stream_to_id_map_.size();
  return pending_requests;
}

std::vector<NativeScreenCapturePickerMac::PendingScreenshotRequest>
NativeScreenCapturePickerMac::TakePendingRequestsAndEraseRetainedSessionsIf(
    base::FunctionRef<bool(DesktopMediaID::Id, const CaptureSession&)>
        predicate,
    ScreenCaptureKitSessionCacheEndReason reason) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());
  std::vector<DesktopMediaID::Id> to_erase;
  for (const auto& [session_id, session] : sessions_) {
    if (session->is_retained_for_screenshots &&
        predicate(session_id, *session)) {
      to_erase.push_back(session_id);
    }
  }
  std::vector<PendingScreenshotRequest> pending_requests;
  for (DesktopMediaID::Id id : to_erase) {
    LogSessionCacheEndReason(reason);
    base::Extend(pending_requests, TakePendingRequestsAndEraseSession(id));
  }
  return pending_requests;
}

std::vector<NativeScreenCapturePickerMac::PendingScreenshotRequest>
NativeScreenCapturePickerMac::TakeAllPendingRequestsAndEraseSessions(
    ScreenCaptureKitSessionCacheEndReason reason) {
  std::vector<PendingScreenshotRequest> pending_requests;
  for (auto& [session_id, session] : sessions_) {
    if (session->is_retained_for_screenshots) {
      LogSessionCacheEndReason(reason);
    }
    base::Extend(pending_requests,
                 std::move(session->pending_screenshot_requests));
  }
  sessions_.clear();
  stream_to_id_map_.clear();
  active_devices_.clear();
  return pending_requests;
}

void NativeScreenCapturePickerMac::CleanupContentFilter(DesktopMediaID::Id id) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M160);
  ResolveScreenshotRequests(TakePendingRequestsAndEraseSession(id), SkBitmap());
}

void NativeScreenCapturePickerMac::OnRetainedSessionIdleTimeout(
    DesktopMediaID::Id id) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());
  if (auto it = sessions_.find(id);
      it != sessions_.end() && it->second->is_retained_for_screenshots) {
    LogSessionCacheEndReason(
        ScreenCaptureKitSessionCacheEndReason::kIdleTimeout);
  }
  std::vector<PendingScreenshotRequest> pending_requests =
      TakePendingRequestsAndEraseSession(id);
  MaybeDeactivatePicker();
  ResolveScreenshotRequests(std::move(pending_requests), SkBitmap());
}

void NativeScreenCapturePickerMac::StartRetainedSessionIdleTimer(
    DesktopMediaID::Id session_id,
    CaptureSession& session) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());
  session.cleanup_timer.Start(
      FROM_HERE, session.idle_timeout,
      base::BindOnce(
          &NativeScreenCapturePickerMac::OnRetainedSessionIdleTimeout,
          // Passing `this` is safe since `sessions_` is owned by `this`.
          base::Unretained(this), session_id));
}

NativeScreenCapturePickerMac::CaptureSession&
NativeScreenCapturePickerMac::GetOrCreateCaptureSession(DesktopMediaID::Id id) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M160);
  std::unique_ptr<CaptureSession>& session = sessions_[id];
  if (!session) {
    session = std::make_unique<CaptureSession>();
  }
  return *session;
}

bool NativeScreenCapturePickerMac::RetainSessionForScreenshots(
    DesktopMediaID::Id session_id,
    base::TimeDelta idle_timeout) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());
  if (!idle_timeout.is_positive() || idle_timeout.is_max()) {
    return false;
  }

  // Look the session up without creating it. A session created here for an
  // unknown id would have neither a filter nor a timer to clean it up.
  auto it = sessions_.find(session_id);
  if (it == sessions_.end() || !it->second->filter) {
    VLOG(1) << "NSCPM::RetainSessionForScreenshots: no content filter for "
               "source id = "
            << session_id;
    return false;
  }

  // Retained sessions are mutually exclusive with active capture devices so the
  // idle timer cannot drop the filter or stream mapping of a live capture.
  if (HasActiveDevice(session_id)) {
    VLOG(1) << "NSCPM::RetainSessionForScreenshots: active capture device for "
               "source id = "
            << session_id;
    return false;
  }

  CaptureSession& session = *it->second;
  if (session.is_retained_for_screenshots) {
    VLOG(1) << "NSCPM::RetainSessionForScreenshots: session already retained "
               "for source id = "
            << session_id;
    return false;
  }
  session.is_retained_for_screenshots = true;
  if (!display_observer_) {
    display_observer_.emplace(this);
  }
  session.idle_timeout =
      std::min(idle_timeout, GetMaxCachedSessionIdleTimeout());
  StartRetainedSessionIdleTimer(session_id, session);
  VLOG(1) << "NSCPM::RetainSessionForScreenshots: source id = " << session_id
          << ", idle timeout = " << session.idle_timeout;
  return true;
}

void NativeScreenCapturePickerMac::ReleaseRetainedSession(
    DesktopMediaID::Id session_id) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());
  auto it = sessions_.find(session_id);
  if (it == sessions_.end() || !it->second->is_retained_for_screenshots) {
    return;
  }
  LogSessionCacheEndReason(ScreenCaptureKitSessionCacheEndReason::kReleased);
  std::vector<PendingScreenshotRequest> pending_requests =
      TakePendingRequestsAndEraseSession(session_id);
  MaybeDeactivatePicker();
  VLOG(1) << "NSCPM::ReleaseRetainedSession: for source id = " << session_id;
  ResolveScreenshotRequests(std::move(pending_requests), SkBitmap());
}

std::unique_ptr<desktop_capture::RetainedNativeScreenCaptureSession>
NativeScreenCapturePickerMac::CreateRetainedSession(
    DesktopMediaID::Id session_id,
    base::TimeDelta idle_timeout) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());
  if (!RetainSessionForScreenshots(session_id, idle_timeout)) {
    return nullptr;
  }
  return std::make_unique<MacRetainedNativeScreenCaptureSession>(
      weak_ptr_factory_.GetWeakPtr(), session_id);
}

void NativeScreenCapturePickerMac::CaptureScreenshot(
    DesktopMediaID::Id session_id,
    base::OnceCallback<void(const SkBitmap&)> callback) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());
  CHECK(callback);
  auto it = sessions_.find(session_id);
  if (it == sessions_.end() || !it->second->filter) {
    MaybeDeactivatePicker();
    std::move(callback).Run(SkBitmap());
    return;
  }
  CaptureSession& session = *it->second;
  if (session.is_retained_for_screenshots) {
    // Restart the idle timer so the session does not expire during
    // `kPickerFadeOutDelay` or while ScreenCaptureKit produces a frame.
    StartRetainedSessionIdleTimer(session_id, session);
  }
  // Coalesce concurrent requests on the same session so only one ephemeral
  // `SCStream` runs at a time.
  const bool already_in_flight = !session.pending_screenshot_requests.empty();
  session.pending_screenshot_requests.emplace_back(std::move(callback));
  if (already_in_flight) {
    return;
  }
  // Once a screenshot has completed on this session, the system picker UI has
  // already faded out, so repeat captures can start immediately.
  if (session.has_captured_screenshot) {
    CaptureScreenshotInternal(session_id);
    return;
  }
  // The system picker requires a short delay to fully close and fade out,
  // otherwise the picker UI itself is captured in the screenshot.
  device_task_runner_->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&NativeScreenCapturePickerMac::CaptureScreenshotInternal,
                     weak_ptr_factory_.GetWeakPtr(), session_id),
      kPickerFadeOutDelay);
}

void NativeScreenCapturePickerMac::CaptureScreenshotInternal(
    DesktopMediaID::Id session_id) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());

  auto it = sessions_.find(session_id);
  // If the session was closed or does not contain a valid capture filter
  // (e.g., if the user cancelled the picker or the window became invalid),
  // we cannot take a screenshot. Return a null bitmap.
  if (it == sessions_.end() || !it->second->filter) {
    std::vector<PendingScreenshotRequest> pending_requests;
    if (it != sessions_.end()) {
      pending_requests =
          std::exchange(it->second->pending_screenshot_requests, {});
    }
    MaybeDeactivatePicker();
    ResolveScreenshotRequests(std::move(pending_requests), SkBitmap());
    return;
  }

  SCContentFilter* filter = it->second->filter;
  SCStreamConfiguration* config = [[SCStreamConfiguration alloc] init];

  config.ignoreShadowsSingleWindow = YES;
  config.backgroundColor = CGColorGetConstantColor(kCGColorClear);
  config.scalesToFit = YES;
  // Request 32BGRA format to match SkBitmap's expected color type.
  config.pixelFormat = kCVPixelFormatType_32BGRA;
  config.showsCursor = NO;

  const CGRect rect = filter.contentRect;

  // ScreenCaptureKit's output dimensions (config.width/height) are specified in
  // physical pixels, while filter.contentRect is in logical points. We must
  // explicitly scale the dimensions by the backing scale factor to capture the
  // window at its native Retina resolution (otherwise it will be downscaled and
  // look blurry).
  //
  // If the content rect is empty (e.g., if the window is invalid or closed), we
  // fall back to a default size (1920x1080) to prevent passing 0 dimensions to
  // ScreenCaptureKit, which would cause a crash.
  if (!CGRectIsEmpty(rect)) {
    const CGFloat scale = GetBackingScaleFactorForRect(rect);
    config.width = rect.size.width * scale;
    config.height = rect.size.height * scale;
  } else {
    config.width = kDefaultFallbackWidth;
    config.height = kDefaultFallbackHeight;
  }

  config.queueDepth = kScreenshotQueueDepth;

  // Unlike `CreateDevice()` (which keeps `SCContentSharingPicker.active` on so
  // the system sharing controls can update or cancel a live stream), repeat
  // screenshots of a retained session intentionally leave `picker.active`
  // untouched after the first screenshot deactivates it. Once vended by the
  // picker, `SCContentFilter` carries its own ScreenCaptureKit capture
  // authorization even without global Screen Recording TCC permission, so
  // starting a new `SCStream` succeeds while `picker.active` is false.
  EphemeralFrameGrabber* grabber = [[EphemeralFrameGrabber alloc]
      initWithCallback:base::BindOnce(
                           &NativeScreenCapturePickerMac::OnScreenshotCaptured,
                           weak_ptr_factory_.GetWeakPtr(), session_id)];
  [grabber startWithFilter:filter configuration:config];
}

void NativeScreenCapturePickerMac::OnScreenshotCaptured(
    DesktopMediaID::Id session_id,
    const SkBitmap& bitmap) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());
  auto it = sessions_.find(session_id);
  if (it == sessions_.end()) {
    // Closed, expired, superseded, or dropped by a screen lock while the
    // capture ran. Pending callbacks were already resolved when the session was
    // removed.
    MaybeDeactivatePicker();
    return;
  }
  std::vector<PendingScreenshotRequest> pending_requests;
  if (it->second->is_retained_for_screenshots && !bitmap.drawsNothing()) {
    // A retained session keeps its content filter for the next screenshot, and
    // its idle timeout is counted from when this one completes.
    pending_requests =
        std::exchange(it->second->pending_screenshot_requests, {});
    const bool is_cached = it->second->has_captured_screenshot;
    for (const auto& request : pending_requests) {
      LogSessionCacheHit(is_cached);
      LogSessionCacheLatency(is_cached, request.timer.Elapsed());
    }
    it->second->has_captured_screenshot = true;
    StartRetainedSessionIdleTimer(session_id, *it->second);
  } else {
    // A session that is not retained is only good for one screenshot. A
    // retained session that failed to produce a frame is released as well, so
    // that its next screenshot goes through the picker again.
    if (it->second->is_retained_for_screenshots) {
      LogSessionCacheEndReason(
          ScreenCaptureKitSessionCacheEndReason::kFailedCapture);
    }
    pending_requests = TakePendingRequestsAndEraseSession(session_id);
  }
  MaybeDeactivatePicker();
  ResolveScreenshotRequests(std::move(pending_requests), bitmap);
}

void NativeScreenCapturePickerMac::MaybeDeactivatePicker() {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence(),
        base::NotFatalUntil::M160);
  // Don't deactivate the picker if there are any active capture sessions, or
  // while a picker request is waiting for the user to choose a surface. Every
  // path that ends a pending request resets `picker_callback_` first.
  if (active_devices_.empty() && !picker_callback_) {
    SCContentSharingPicker* picker = [SCContentSharingPicker sharedPicker];
    picker.active = false;
  }
}

void NativeScreenCapturePickerMac::RecordPendingPickerOutcome(
    SCContentSharingPickerRequestOutcome outcome) {
  CHECK(device_task_runner_->RunsTasksInCurrentSequence());
  CHECK(picker_callback_);
  CHECK(active_picker_timer_.has_value());
  const base::TimeDelta elapsed = active_picker_timer_->Elapsed();
  active_picker_timer_.reset();
  LogPickerRequestOutcome(active_picker_type_, outcome, elapsed);
}

std::unique_ptr<desktop_capture::ScreenshotCaptureRequest>
CaptureScreenshotFromMacNativePicker(
    DesktopMediaID::Id session_id,
    base::OnceCallback<void(const SkBitmap&)> callback) {
  // Construct `request` and bind its `WeakPtr` on the calling sequence before
  // posting to the UI thread so non-UI-thread callers can destroy it safely.
  auto request =
      std::make_unique<MacScreenshotCaptureRequest>(std::move(callback));
  auto bound_callback =
      base::BindPostTask(base::SingleThreadTaskRunner::GetCurrentDefault(),
                         base::BindOnce(&MacScreenshotCaptureRequest::OnResult,
                                        request->GetWeakPtr()));
  if (@available(macOS 14.0, *)) {
    content::GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](DesktopMediaID::Id session_id,
               base::OnceCallback<void(const SkBitmap&)> callback) {
              if (auto* picker = NativeScreenCapturePickerMac::GetInstance()) {
                picker->CaptureScreenshot(session_id, std::move(callback));
              } else {
                std::move(callback).Run(SkBitmap());
              }
            },
            session_id, std::move(bound_callback)));
    return request;
  }
  std::move(bound_callback).Run(SkBitmap());
  return request;
}

std::unique_ptr<desktop_capture::RetainedNativeScreenCaptureSession>
CreateMacRetainedNativeScreenCaptureSession(DesktopMediaID::Id session_id,
                                            base::TimeDelta idle_timeout) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  if (@available(macOS 14.0, *)) {
    if (auto* picker = NativeScreenCapturePickerMac::GetInstance()) {
      return picker->CreateRetainedSession(session_id, idle_timeout);
    }
  }
  return nullptr;
}

std::unique_ptr<NativeScreenCapturePicker>
CreateNativeScreenCapturePickerMac() {
  if (@available(macOS 14.0, *)) {
    return std::make_unique<NativeScreenCapturePickerMac>();
  }
  return nullptr;
}

}  // namespace content
