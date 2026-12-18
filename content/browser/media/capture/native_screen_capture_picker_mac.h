// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_MEDIA_CAPTURE_NATIVE_SCREEN_CAPTURE_PICKER_MAC_H_
#define CONTENT_BROWSER_MEDIA_CAPTURE_NATIVE_SCREEN_CAPTURE_PICKER_MAC_H_

#include <memory>

#include "base/functional/callback_forward.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "content/common/content_export.h"
#include "content/public/browser/desktop_media_id.h"

static_assert(BUILDFLAG(IS_MAC));

#if defined(__OBJC__)
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <cstdint>
#include <optional>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/power_monitor/power_observer.h"
#include "base/task/single_thread_task_runner.h"
#include "base/timer/elapsed_timer.h"
#include "base/timer/timer.h"
#include "content/browser/media/capture/native_screen_capture_picker.h"
#include "content/public/browser/desktop_capture.h"
#include "content/public/browser/screenlock_observer.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "ui/display/display_observer.h"

@class PickerObserver;
#endif  // defined(__OBJC__)

namespace media {
class VideoCaptureDevice;
}  // namespace media

class SkBitmap;

namespace content {

class NativeScreenCapturePicker;

namespace desktop_capture {
class RetainedNativeScreenCaptureSession;
class ScreenshotCaptureRequest;
}  // namespace desktop_capture

// Tracks whether an `Open()` attempt reached any terminal `RequestOutcome`,
// allowing comparison of `kOpened` against `kOutcomeRecorded` within a single
// histogram.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(SCContentSharingPickerRequestTracking)
enum class SCContentSharingPickerRequestTracking {
  kOpened = 0,
  kOutcomeRecorded = 1,
  kMaxValue = kOutcomeRecorded,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/media/enums.xml:SCContentSharingPickerRequestTracking)

// Outcome of a single `NativeScreenCapturePickerMac::Open()` request.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(SCContentSharingPickerRequestOutcome)
enum class SCContentSharingPickerRequestOutcome {
  kSelected = 0,
  kCancelledByUser = 1,
  kFailedWithError = 2,
  kClosedBeforeResponse = 3,
  kScreenLockedBeforeResponse = 4,
  kDestroyedBeforeResponse = 5,
  kRejectedAlreadyPending = 6,
  kMaxValue = kRejectedAlreadyPending,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/media/enums.xml:SCContentSharingPickerRequestOutcome)

// Reason a retained screenshot session in `NativeScreenCapturePickerMac` ended.
// Every retained session records a single mutually exclusive terminal sample
// when its lifetime ends.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(ScreenCaptureKitSessionCacheEndReason)
enum class ScreenCaptureKitSessionCacheEndReason {
  kIdleTimeout = 0,
  kFailedCapture = 1,
  kScreenLock = 2,
  kSupersededByPickerSelection = 3,
  kDisplayChanged = 4,
  kSystemSleep = 5,
  kReleased = 6,
  kClosed = 7,
  kPickerDestroyed = 8,
  kMaxValue = kPickerDestroyed,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/media/enums.xml:ScreenCaptureKitSessionCacheEndReason)

CONTENT_EXPORT std::unique_ptr<NativeScreenCapturePicker>
CreateNativeScreenCapturePickerMac();

// Captures a single screenshot for `session_id` on the active
// `NativeScreenCapturePickerMac` instance and invokes `callback` asynchronously
// on the calling sequence. Destroying the returned handle (on the calling
// sequence) drops `callback`.
CONTENT_EXPORT std::unique_ptr<desktop_capture::ScreenshotCaptureRequest>
CaptureScreenshotFromMacNativePicker(
    DesktopMediaID::Id session_id,
    base::OnceCallback<void(const ::SkBitmap&)> callback);

// Retains `session_id` for repeated screenshots on the active
// `NativeScreenCapturePickerMac` instance and returns a handle that captures
// from it and releases it on destruction. Returns nullptr if there is no active
// picker instance or the session cannot be retained. Must be called on the UI
// thread.
std::unique_ptr<desktop_capture::RetainedNativeScreenCaptureSession>
CreateMacRetainedNativeScreenCaptureSession(DesktopMediaID::Id session_id,
                                            base::TimeDelta idle_timeout);

#if defined(__OBJC__)

class API_AVAILABLE(macos(14.0)) CONTENT_EXPORT NativeScreenCapturePickerMac
    : public NativeScreenCapturePicker,
      public ScreenlockObserver,
      public display::DisplayObserver,
      public base::PowerSuspendObserver {
 public:
  using PickerUpdateCallback =
      base::RepeatingCallback<void(SCContentFilter*, SCStream*)>;
  using PickerCancelCallback = base::RepeatingCallback<void(SCStream*)>;
  using GetWindowOwnerPidCallback =
      base::RepeatingCallback<pid_t(DesktopMediaID::Id)>;
  using IsScreenCaptureAllowedCallback = base::RepeatingCallback<bool()>;

  // Must be called on the UI thread.
  static NativeScreenCapturePickerMac* GetInstance();

  NativeScreenCapturePickerMac();
  ~NativeScreenCapturePickerMac() override;

  // Marks the session `session_id` as retained for screenshots and starts its
  // idle timer. Once `idle_timeout` elapses, clamped to
  // `media::kMacNativeScreenCapturePickerSessionCacheMaxIdleTimeout` (falling
  // back to its default if non-positive or infinite), the session's content
  // filter is released and the picker is deactivated if no other capture or
  // picker request is active.
  //
  // Retained sessions are for repeated screenshots only (`CreateDevice()`
  // returns nullptr for them). A retained session keeps its content filter
  // after a successful `CaptureScreenshot()`, and both requesting and
  // completing a successful screenshot restart its idle timer. A retained
  // session may be evicted early on failed captures or OS/lifecycle events
  // (such as screen lock or a superseding picker selection without global
  // Screen Recording permission), and `Close()` releases it immediately rather
  // than keeping the 60-second grace period used for live capture devices.
  // Callers must retain a session before `CaptureScreenshot()` completes;
  // otherwise the unretained session is released before its callback runs.
  //
  // Returns false without creating or changing any state if:
  // - `idle_timeout` is not positive or is infinite (`base::TimeDelta::Max()`),
  // - `session_id` is already retained or has an active capture device, or
  // - no session with that id holds a content filter (e.g., nothing was picked
  //   yet or it was already cleaned up).
  bool RetainSessionForScreenshots(DesktopMediaID::Id session_id,
                                   base::TimeDelta idle_timeout);

  // Releases `session_id` immediately if it is currently retained for
  // screenshots (and deactivates the picker if nothing else is active).
  // No-op if the session was already released, evicted, or is not retained.
  void ReleaseRetainedSession(DesktopMediaID::Id session_id);

  // Retains `session_id` and returns a handle bound to this picker instance, or
  // nullptr if retention fails.
  std::unique_ptr<desktop_capture::RetainedNativeScreenCaptureSession>
  CreateRetainedSession(DesktopMediaID::Id session_id,
                        base::TimeDelta idle_timeout);

  // Captures a single screenshot for `session_id`. The first screenshot waits
  // `kPickerFadeOutDelay` for the picker UI to fade out; repeat screenshots on
  // a retained session start immediately. Concurrent calls on the same session
  // coalesce into one capture, and evicting the session mid-capture resolves
  // all pending callbacks with an empty bitmap.
  //
  // May invoke `callback` synchronously if `session_id` is not capturable or
  // immediate stream setup fails; `CaptureScreenshotFromMacNativePicker()` and
  // `CreateMacRetainedNativeScreenCaptureSession()` always invoke `callback`
  // asynchronously.
  void CaptureScreenshot(DesktopMediaID::Id session_id,
                         base::OnceCallback<void(const SkBitmap&)> callback);

  void Open(
      DesktopMediaID::Type type,
      base::OnceCallback<void(DesktopMediaID::Id)> created_callback,
      base::OnceCallback<void(webrtc::DesktopCapturer::Source)> picker_callback,
      base::OnceClosure cancel_callback,
      base::OnceClosure error_callback,
      base::OnceCallback<void(DesktopMediaID::Id)> stop_audio_callback)
      override;
  void Close(DesktopMediaID device_id) override;
  void GetApplicationAudioCaptureId(
      DesktopMediaID::Id session_id,
      GetApplicationAudioCaptureIdCallback callback) override;
  std::unique_ptr<media::VideoCaptureDevice> CreateDevice(
      const DesktopMediaID& source) override;

  static void SetGetWindowOwnerPidForTesting(
      GetWindowOwnerPidCallback callback);
  static void SetIsScreenCaptureAllowedForTesting(
      IsScreenCaptureAllowedCallback callback);

 private:
  friend class NativeScreenCapturePickerMacTest;
  using ScreenshotCallback = base::OnceCallback<void(const SkBitmap&)>;

  struct PendingScreenshotRequest {
    explicit PendingScreenshotRequest(ScreenshotCallback callback);
    PendingScreenshotRequest(PendingScreenshotRequest&&);
    PendingScreenshotRequest& operator=(PendingScreenshotRequest&&);
    ~PendingScreenshotRequest();

    ScreenshotCallback callback;
    base::ElapsedTimer timer;
  };

  struct CaptureSession {
    CaptureSession();
    ~CaptureSession();

    // The filter defining what is being captured.
    SCContentFilter* __strong filter;
    // Tracks if the initial OS response (update/cancel/error) has occurred.
    bool received_first_response = false;
    // True once `RetainSessionForScreenshots()` has succeeded for this session.
    bool is_retained_for_screenshots = false;
    // True once a screenshot has completed for this session, meaning the system
    // picker's fade-out animation has finished and subsequent captures can skip
    // `kPickerFadeOutDelay`.
    bool has_captured_screenshot = false;
    // The display ID (`CGDirectDisplayID`) reported by the picker's content
    // filter when this session was selected (macOS 15.2+). Used to evict
    // retained sessions when that display is removed or reconfigured.
    std::optional<int64_t> display_id;
    // How long a retained session may stay idle before `cleanup_timer` releases
    // it. Already clamped to the configured maximum idle timeout. Only
    // meaningful when `is_retained_for_screenshots` is true.
    base::TimeDelta idle_timeout;
    // Timer to cleanup the session state, either after the device is closed or
    // once a retained session has been idle for `idle_timeout`.
    base::OneShotTimer cleanup_timer;
    // Requests coalesced into an in-flight screenshot on this session.
    // Non-empty from `CaptureScreenshot()` (including `kPickerFadeOutDelay`)
    // until completion or session eviction.
    std::vector<PendingScreenshotRequest> pending_screenshot_requests;

    std::optional<desktop_capture::ApplicationAudioCaptureId>
        primary_audio_capture_id;
    base::OnceCallback<void(DesktopMediaID::Id)> stop_audio_callback;

    bool window_list_updated_logged = false;
    bool primary_app_removed_logged = false;
    bool application_audio_requested_logged = false;
  };

  // Identifies one device created by CreateDevice(). A session id is reused
  // when a capture restarts (for example after applyConstraints()), so
  // per-device state must not be keyed by session id alone.
  using DeviceToken = uint64_t;

  struct StreamEntry {
    DesktopMediaID::Id session_id;
    DeviceToken device;
  };

  // ScreenlockObserver:
  void OnScreenLocked() override;

  // base::PowerSuspendObserver:
  void OnSuspend() override;

  // display::DisplayObserver:
  void OnDisplaysRemoved(const display::Displays& removed_displays) override;
  void OnDisplayMetricsChanged(const display::Display& display,
                               uint32_t changed_metrics) override;

  // Evicts every retained session matching `predicate`, recording `reason` for
  // each evicted session, deactivates the picker if no sessions remain active,
  // and resolves pending screenshot callbacks with an empty bitmap.
  void EvictRetainedSessionsIf(
      base::FunctionRef<bool(DesktopMediaID::Id, const CaptureSession&)>
          predicate,
      ScreenCaptureKitSessionCacheEndReason reason);

  // Callbacks called by PickerObserver when it receives an event from the OS.
  void OnPickerObserverUpdated(SCContentFilter* filter, SCStream* stream);
  void OnPickerObserverCancelled(SCStream* stream);
  void OnPickerObserverEncounteredError(NSError* error);

  void UpdateAudioStatusForSession(CaptureSession& session,
                                   DesktopMediaID::Id session_id,
                                   SCContentFilter* filter);

  void ScheduleCleanup(DesktopMediaID::Id id);
  // Removes session state without invoking callbacks. Callers must run the
  // returned requests via `ResolveScreenshotRequests()` after updating picker
  // state (e.g. `MaybeDeactivatePicker()`).
  [[nodiscard]] std::vector<PendingScreenshotRequest>
  TakePendingRequestsAndEraseSession(DesktopMediaID::Id id);
  [[nodiscard]] std::vector<PendingScreenshotRequest>
  TakePendingRequestsAndEraseRetainedSessionsIf(
      base::FunctionRef<bool(DesktopMediaID::Id, const CaptureSession&)>
          predicate,
      ScreenCaptureKitSessionCacheEndReason reason);
  [[nodiscard]] std::vector<PendingScreenshotRequest>
  TakeAllPendingRequestsAndEraseSessions(
      ScreenCaptureKitSessionCacheEndReason reason);
  static void ResolveScreenshotRequests(
      std::vector<PendingScreenshotRequest> requests,
      const SkBitmap& bitmap);
  void CleanupContentFilter(DesktopMediaID::Id id);
  void OnRetainedSessionIdleTimeout(DesktopMediaID::Id id);
  void StartRetainedSessionIdleTimer(DesktopMediaID::Id session_id,
                                     CaptureSession& session);

  // Callback called by `ScreenCaptureKitDeviceMac` on creating a new stream.
  void UpdateStreamMap(DeviceToken device,
                       DesktopMediaID::Id id,
                       SCStream* stream);
  // Called when the device for `device` stops or is destroyed. This is the
  // only signal for a device whose launch was aborted after Close() already
  // ran, so it must release everything that device registered.
  void OnDeviceTornDown(DeviceToken device);
  // Drops every `stream_to_id_map_` entry for `id`, releasing those streams.
  void EraseStreamsForSession(DesktopMediaID::Id id);
  // Drops every `stream_to_id_map_` entry registered by `device`.
  void EraseStreamsForDevice(DeviceToken device);
  // Drops every active device for `id`.
  void EraseDevicesForSession(DesktopMediaID::Id id);
  bool HasActiveDevice(DesktopMediaID::Id id) const;

  void CaptureScreenshotInternal(DesktopMediaID::Id session_id);
  void OnScreenshotCaptured(DesktopMediaID::Id session_id,
                            const SkBitmap& bitmap);

  void MaybeDeactivatePicker();

  // Records `outcome` and elapsed wait duration for the currently pending
  // picker request, then clears `active_picker_timer_`.
  void RecordPendingPickerOutcome(SCContentSharingPickerRequestOutcome outcome);

  // Get the capture session or create it if it doesn't exist.
  CaptureSession& GetOrCreateCaptureSession(DesktopMediaID::Id id);

  // There is only one picker observer which has callbacks initialized only
  // once.
  PickerObserver* __strong picker_observer_;
  base::OnceCallback<void(webrtc::DesktopCapturer::Source)> picker_callback_;
  base::OnceClosure cancel_callback_;
  base::OnceClosure error_callback_;
  std::optional<base::ElapsedTimer> active_picker_timer_;

  // On every new getDisplayMedia request, we increment
  // `active_picker_source_id_` and assign `active_picker_type_` the type of the
  // request. Only one pending request is tracked at a time; Open() rejects new
  // requests while a selection is in progress so the callbacks above always
  // belong to the request that opened the system picker.
  DesktopMediaID::Id active_picker_source_id_ = 0;
  DesktopMediaID::Type active_picker_type_;

  // Map of all sessions, indexed by their unique DesktopMediaID::Id.
  absl::flat_hash_map<DesktopMediaID::Id, std::unique_ptr<CaptureSession>>
      sessions_;
  // Devices that are currently running, mapped to their session id. The
  // picker stays active while this is non-empty.
  absl::flat_hash_map<DeviceToken, DesktopMediaID::Id> active_devices_;
  // Next token handed out by CreateDevice(). Starts at 1 so 0 is never used.
  DeviceToken next_device_token_ = 1;
  // Reverse lookup to find the session (and the device that registered it)
  // when the OS provides an SCStream*.
  absl::flat_hash_map<SCStream*, StreamEntry> stream_to_id_map_;

  const scoped_refptr<base::SingleThreadTaskRunner> device_task_runner_;
  // Lazily registers with `display::Screen` on the first retained session so
  // embedders installing `display::Screen` after construction are observed and
  // unused pickers incur no observer overhead. Reset explicitly in the
  // destructor before session teardown.
  std::optional<display::ScopedOptionalDisplayObserver> display_observer_;
  base::WeakPtrFactory<NativeScreenCapturePickerMac> weak_ptr_factory_{this};
};

#endif  // defined(__OBJC__)

}  // namespace content

#endif  // CONTENT_BROWSER_MEDIA_CAPTURE_NATIVE_SCREEN_CAPTURE_PICKER_MAC_H_
