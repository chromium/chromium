// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/capture/desktop_capture_device.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <algorithm>
#include <memory>
#include <utility>

#include "base/check_op.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/message_loop/message_pump_type.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/notreached.h"
#include "base/numerics/checked_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/synchronization/lock.h"
#include "base/task/single_thread_task_runner.h"
#include "base/threading/thread.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/tick_clock.h"
#include "base/timer/timer.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "content/browser/gpu/browser_gpu_channel_host_factory.h"
#include "content/browser/media/capture/desktop_capture_device_uma_types.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/desktop_capture.h"
#include "content/public/browser/desktop_media_id.h"
#include "content/public/browser/device_service.h"
#include "content/public/browser/gpu_data_manager.h"
#include "content/public/common/content_switches.h"
#include "gpu/command_buffer/client/client_shared_image.h"
#include "gpu/command_buffer/client/shared_image_interface.h"
#include "gpu/command_buffer/common/shared_image_usage.h"
#include "gpu/config/gpu_info.h"
#include "gpu/ipc/client/gpu_channel_host.h"
#include "media/base/color_plane_layout.h"
#include "media/base/format_utils.h"
#include "media/base/media_switches.h"
#include "media/base/video_frame.h"
#include "media/base/video_frame_converter.h"
#include "media/base/video_frame_layout.h"
#include "media/base/video_util.h"
#include "media/capture/content/capture_resolution_chooser.h"
#include "media/webrtc/webrtc_features.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/device/public/mojom/wake_lock.mojom.h"
#include "services/device/public/mojom/wake_lock_provider.mojom.h"
#include "skia/ext/color_profile.h"
#include "third_party/libyuv/include/libyuv/convert.h"
#include "third_party/libyuv/include/libyuv/scale.h"
#include "third_party/webrtc/modules/desktop_capture/cropped_desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/cropping_window_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_and_cursor_composer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capture_options.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capture_types.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/fake_desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/mouse_cursor_monitor.h"
#include "third_party/webrtc_overrides/rtc_base/diagnostic_logging.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "base/win/windows_version.h"
#endif

namespace content {

namespace {

// Maximum CPU time percentage of a single core that can be consumed for desktop
// capturing. This means that on systems where screen scraping is slow we may
// need to capture at frame rate lower than requested. This is necessary to keep
// UI responsive.
const int kDefaultMaximumCpuConsumptionPercentage = 50;

// Constant which sets the cutoff frequency in an an exponential moving average
// (EMA) filter used to calculate the current frame rate (in frames per second).
constexpr float kAlpha = 0.1;

const char* DesktopMediaTypeToString(DesktopMediaID::Type type) {
  switch (type) {
    case DesktopMediaID::TYPE_NONE:
      return "NONE";
    case DesktopMediaID::TYPE_SCREEN:
      return "SCREEN";
    case DesktopMediaID::TYPE_WINDOW:
      return "WINDOW";
    case DesktopMediaID::TYPE_WEB_CONTENTS:
      return "WEB_CONTENTS";
    default:
      return "UNKNOWN";
  }
}

void BindWakeLockProvider(
    mojo::PendingReceiver<device::mojom::WakeLockProvider> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  GetDeviceService().BindWakeLockProvider(std::move(receiver));
}

void LogDesktopCaptureFrameIsRefresh(DesktopMediaID::Type capturer_type,
                                     bool is_refresh_frame) {
  if (capturer_type == DesktopMediaID::TYPE_SCREEN) {
    UMA_HISTOGRAM_BOOLEAN("WebRTC.DesktopCapture.FrameIsRefresh.Screen",
                          is_refresh_frame);
  } else {
    UMA_HISTOGRAM_BOOLEAN("WebRTC.DesktopCapture.FrameIsRefresh.Window",
                          is_refresh_frame);
  }
}

void LogDesktopCaptureFrameRate(DesktopMediaID::Type capturer_type,
                                int frame_rate_fps) {
  if (capturer_type == DesktopMediaID::TYPE_SCREEN) {
    UMA_HISTOGRAM_COUNTS_100("WebRTC.DesktopCapture.FrameRate.Screen",
                             frame_rate_fps);
  } else {
    UMA_HISTOGRAM_COUNTS_100("WebRTC.DesktopCapture.FrameRate.Window",
                             frame_rate_fps);
  }
}

void LogDesktopCaptureRequestRefreshRate(DesktopMediaID::Type capturer_type,
                                         int rrf_rate_fps) {
  if (capturer_type == DesktopMediaID::TYPE_SCREEN) {
    UMA_HISTOGRAM_COUNTS_100("WebRTC.DesktopCapture.RefreshRate.Screen",
                             rrf_rate_fps);
  } else {
    UMA_HISTOGRAM_COUNTS_100("WebRTC.DesktopCapture.RefreshRate.Window",
                             rrf_rate_fps);
  }
}

// Helper class which request that the system-global Windows timer interrupt
// frequency be raised at construction. The corresponding deactivation is done
// at destruction. How high the frequency is raised depends on the system's
// power state and possibly other options. Only supported on Windows.
class ScopedHighResolutionTimer {
 public:
#if !BUILDFLAG(IS_WIN)
  ScopedHighResolutionTimer() {}
#else
  ScopedHighResolutionTimer() {
    if (!base::Time::IsHighResolutionTimerInUse()) {
      enabled_ = base::Time::ActivateHighResolutionTimer(true);
    }
  }
  ~ScopedHighResolutionTimer() {
    if (enabled_) {
      base::Time::ActivateHighResolutionTimer(false);
    }
  }

 private:
  bool enabled_ = false;
#endif
};

// Helper class to temporarily hook webrtc RTC_LOG macro to
// DesktopCaptureDevice::Client::OnLog
// With this RTC_LOG messages in webrtc code for desktop capturers
// will be forwarded to webrtc log, as they already do in the renderer
// process where webrtc is running.
// This is not thread safe and can't be used in other places.
class ScopedWebrtcDebugLogging {
 public:
  explicit ScopedWebrtcDebugLogging(DesktopCaptureDevice::Client* client) {
    {
      base::AutoLock auto_lock(GetClientLock());
      g_client_ = client;
    }
    webrtc::InitDiagnosticLoggingDelegateFunction(
        &ScopedWebrtcDebugLogging::OnLog);
  }

  static void OnLog(const std::string& s) {
    base::AutoLock auto_lock(GetClientLock());
    // g_client_ may be nullptr here because this is
    // called via RTC_LOG macro by some background thread,
    // which didn't set up ScopedWebrtcDebugLogging.
    if (g_client_) {
      g_client_->OnLog(s);
    }
  }

  ~ScopedWebrtcDebugLogging() {
    {
      base::AutoLock auto_lock(GetClientLock());
      g_client_ = nullptr;
    }
    webrtc::ResetDiagnosticLoggingDelegateFunction();
  }

 private:
  static DesktopCaptureDevice::Client* g_client_;

  // Need to lock access to g_client_ because there might be some
  // other thread already running capture and it may also invoke RTC_LOG macro.
  static base::Lock& GetClientLock() {
    static base::NoDestructor<base::Lock> lock;
    return *lock;
  }
};

DesktopCaptureDevice::Client* ScopedWebrtcDebugLogging::g_client_ = nullptr;

webrtc::DesktopRect ComputeLetterboxRect(
    const webrtc::DesktopSize& max_size,
    const webrtc::DesktopSize& source_size) {
  gfx::Rect result = media::ComputeLetterboxRegion(
      gfx::Rect(0, 0, max_size.width(), max_size.height()),
      gfx::Size(source_size.width(), source_size.height()));
  return webrtc::DesktopRect::MakeLTRB(result.x(), result.y(), result.right(),
                                       result.bottom());
}

bool IsFrameUnpackedOrInverted(webrtc::DesktopFrame* frame) {
  return frame->stride() !=
         frame->size().width() * webrtc::DesktopFrame::kBytesPerPixel;
}

gfx::ColorSpace GetFrameRgbColorSpace(const webrtc::DesktopFrame& frame) {
  if (!frame.icc_profile().empty()) {
    if (auto color_profile =
            skia::ColorProfile::Make(base::as_byte_span(frame.icc_profile()))) {
      return gfx::ColorSpace(color_profile->GetDisplaySkColorSpace().get());
    }
  }
  return gfx::ColorSpace::CreateSRGB();
}

// Creates a GpuMemoryBufferHandle from the platform-specific texture handle
// of a captured frame. Returns std::nullopt on failure.
std::optional<gfx::GpuMemoryBufferHandle> CreateGmbHandleFromTexture(
    const webrtc::DesktopFrame* frame) {
#if BUILDFLAG(IS_WIN)
  HANDLE shared_handle = frame->texture()->handle();
  if (shared_handle == INVALID_HANDLE_VALUE || !shared_handle) {
    LOG(ERROR) << "Invalid texture handle.";
    return std::nullopt;
  }

  HANDLE duplicated_handle = INVALID_HANDLE_VALUE;
  if (!DuplicateHandle(GetCurrentProcess(), shared_handle, GetCurrentProcess(),
                       &duplicated_handle, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
    LOG(ERROR) << "Failed to duplicate texture handle.";
    return std::nullopt;
  }

  return gfx::GpuMemoryBufferHandle{
      gfx::DXGIHandle(base::win::ScopedHandle(duplicated_handle))};
#else
  NOTREACHED();  // Texture capture is not implemented on this platform.
#endif
}

scoped_refptr<gpu::SharedImageInterface>
CreateSharedImageInterfaceOnUIThread() {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  auto* factory = BrowserGpuChannelHostFactory::instance();
  if (!factory) {
    LOG(ERROR) << "BrowserGpuChannelHostFactory is not available.";
    return nullptr;
  }

  // TODO(crbug.com/40929600): Consider using EstablishGpuChannel() so capture
  // does not fail if GPU channel establishment is currently in flight.
  auto* gpu_channel_host = factory->GetGpuChannel();
  if (!gpu_channel_host) {
    LOG(ERROR) << "Failed to get GpuChannelHost.";
    return nullptr;
  }

  auto sii = gpu_channel_host->CreateClientSharedImageInterface();
  if (!sii) {
    LOG(ERROR) << "Failed to get SharedImageInterface.";
  }
  return sii;
}

}  // namespace

BASE_FEATURE(kDesktopCaptureBudgetUseThreadTicks,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_WIN)
BASE_FEATURE(kStopScreenCaptureOnDisplayChange,
             base::FEATURE_ENABLED_BY_DEFAULT);

bool IsWgcEnabledForScreenCapture() {
  // Starting from WIN11 24H2 (build 26100), the Capture API returns empty
  // frame when the captured content is unchanged, helping to maintain
  // performance for 0Hz capture scenarios.
  return base::win::GetVersion() >= base::win::Version::WIN11_24H2;
}
#endif  // BUILDFLAG(IS_WIN)

media::VideoPixelFormat FourCCToVideoPixelFormat(webrtc::FourCC fourcc) {
  switch (fourcc) {
    case webrtc::FOURCC_ARGB:
      return media::PIXEL_FORMAT_ARGB;
    case webrtc::FOURCC_ABGR:
      return media::PIXEL_FORMAT_ABGR;
    case webrtc::FOURCC_I420:
      return media::PIXEL_FORMAT_I420;
    default:
      NOTREACHED();
  }
}

class DesktopCaptureDevice::Core : public webrtc::DesktopCapturer::Callback {
 public:
  Core(scoped_refptr<base::SingleThreadTaskRunner> task_runner,
       std::unique_ptr<webrtc::DesktopCapturer> capturer,
       DesktopMediaID::Type type,
       bool zero_hertz_is_supported);

  Core(const Core&) = delete;
  Core& operator=(const Core&) = delete;

  ~Core() override;

  // Implementation of VideoCaptureDevice methods.
  void AllocateAndStart(const media::VideoCaptureParams& params,
                        std::unique_ptr<Client> client);
  // Executes a refresh capture, if conditions permit. Otherwise, schedules a
  // later retry. If a refresh was already pending, a new request is ignored.
  void RequestRefreshFrame();

  base::TimeDelta GetDelayBeforeNextRefreshAttempt() const;

  void SetMockTimeForTesting(
      scoped_refptr<base::SingleThreadTaskRunner> task_runner,
      const base::TickClock* tick_clock,
      ThreadTicksCallback thread_ticks_callback);
  void SetSharedImageInterfaceGetterForTesting(
      SharedImageInterfaceGetter getter) {
    CHECK(task_runner_->BelongsToCurrentThread(), base::NotFatalUntil::M160);
    sii_getter_for_testing_ = std::move(getter);
  }
  void SetWakeLockForTesting(
      mojo::PendingRemote<device::mojom::WakeLock> wake_lock) {
    CHECK(task_runner_->BelongsToCurrentThread(), base::NotFatalUntil::M160);
    wake_lock_.Bind(std::move(wake_lock));
  }
  void InvalidateBuffers();

  base::WeakPtr<Core> GetWeakPtr() { return weak_factory_.GetWeakPtr(); }

#if BUILDFLAG(IS_WIN)
  void SetGpuLuid(CHROME_LUID luid) { active_gpu_luid_ = luid; }
#endif

 private:
  enum class TextureDeliveryResult {
    kDelivered,
    kNotReady,
    kFailed,
  };

  enum class SharedImageInterfaceState {
    kNotRequested,
    kPending,
    kReady,
    kFailed,
  };

  // webrtc::DesktopCapturer::Callback interface.
  // A side-effect of this method is to schedule the next frame.
  void OnCaptureResult(
    webrtc::DesktopCapturer::Result result,
    std::unique_ptr<webrtc::DesktopFrame> frame) override;

  void OnCaptureResultZeroCopy(const bool frame_is_refresh,
                               std::unique_ptr<webrtc::DesktopFrame> frame);
  void OnCaptureResultLegacy(const bool frame_is_refresh,
                             std::unique_ptr<webrtc::DesktopFrame> frame);

  // Delivers the texture of `frame` to the client. Returns `kNotReady` while
  // `SharedImageInterface` creation is still pending on the UI thread, or
  // `kFailed` on a permanent error (e.g. GPU crash or adapter LUID change).
  TextureDeliveryResult DeliverTextureToClient(
      const webrtc::DesktopFrame* frame);

  void RequestSharedImageInterface();
  void OnSharedImageInterfaceCreated(
      scoped_refptr<gpu::SharedImageInterface> sii);

  // Method that is scheduled on |task_runner_| to be called on regular interval
  // to capture a frame.
  void OnCaptureTimer();

  // Captures a frame. Upon completion, schedules the next frame. The frame type
  // is a refresh frame if `is_refresh_frame` is true and a default frame
  // otherwise. Sending refresh frames is expected to be a rare event since a
  // refresh request will be canceled by default capture events and they are
  // periodic.
  void CaptureFrame(bool is_refresh_frame);

  // Schedules a timer for the next call to |CaptureFrame|. This method assumes
  // that |CaptureFrame| has already been called at least once before.
  void ScheduleNextCaptureFrame();

  void RequestWakeLock();

  base::TimeTicks NowTicks() const;
  base::ThreadTicks NowThreadTicks() const;

  bool zero_hertz_is_supported() const { return zero_hertz_is_supported_; }

  // Requests high-resolution timers on Windows if not already active.
  // Created in AllocateAndStart() and destroyed in ~Core().
  std::unique_ptr<ScopedHighResolutionTimer> scoped_high_res_timer_;

  // Task runner used for capturing operations.
  scoped_refptr<base::SingleThreadTaskRunner> task_runner_;

  // The underlying DesktopCapturer instance used to capture frames.
  std::unique_ptr<webrtc::DesktopCapturer> desktop_capturer_;

  // The device client which proxies device events to the controller. Accessed
  // on the task_runner_ thread.
  std::unique_ptr<Client> client_;

  // Requested video capture frame rate.
  float requested_frame_rate_;

  // Inverse of the requested frame rate.
  base::TimeDelta requested_frame_duration_;

  // Contains the actual (measured) frame rate using an exponential moving
  // average (EMA) filter. Uses a simple filter with 0.1 weight of the current
  // sample. Unit is in frames per second (fps).
  float frame_rate_;

  // Contains the measured request-refresh rate using an exponential moving
  // average (EMA) filter. Uses a simple filter with 0.1 weight of the current
  // sample. Unit is in frames per second (fps).
  float rrf_rate_;

  // Records time of last call to CaptureFrame.
  base::TimeTicks capture_start_time_;
  base::ThreadTicks capture_start_thread_ticks_;

  // Size of frame most recently captured from the source (zero-copy path).
  gfx::Size last_frame_size_;

  // Size of frame most recently captured from the source (legacy path).
  webrtc::DesktopSize legacy_last_frame_size_;

  // DesktopFrame into which captured frames are down-scaled and/or letterboxed,
  // depending upon the caller's requested capture capabilities (legacy path).
  std::unique_ptr<webrtc::DesktopFrame> output_frame_;

  // True when the |output_frame_->data()| contains only zeros (legacy path).
  bool output_frame_is_black_ = false;

  // Used for conversion to I420 before scaling (legacy path).
  std::vector<uint8_t> temp_buffer_;

  // Used for conversion to I420 and scaling (zero-copy path).
  media::VideoFrameConverter video_frame_converter_;

  // Used as a fallback if the original frame cannot be wrapped directly.
  std::unique_ptr<webrtc::BasicDesktopFrame> unpacked_frame_;

  // Determines the size of frames to deliver to the |client_|.
  media::CaptureResolutionChooser resolution_chooser_;

  raw_ptr<const base::TickClock> tick_clock_ = nullptr;
  ThreadTicksCallback thread_ticks_callback_;

  // Timer used to capture the frame.
  std::unique_ptr<base::OneShotTimer> capture_timer_;

  // See above description of kDefaultMaximumCpuConsumptionPercentage.
  int max_cpu_consumption_percentage_;
  const bool use_thread_ticks_budget_;

  // True when waiting for |desktop_capturer_| to capture current frame.
  bool capture_in_progress_ = false;

  // True when waiting for |desktop_capturer_| to capture current frame as a
  // response to refresh frame request.
  bool refresh_in_progress_ = false;

  // True if the first capture call has returned. Used to log the first capture
  // result.
  bool first_capture_returned_ = false;

  // True if the first capture permanent error has been logged. Used to log the
  // first capture permanent error.
  bool first_permanent_error_logged = false;

  // The type of the capturer.
  DesktopMediaID::Type capturer_type_;

  // True if we support dropping captured frames where the updated region
  // contains no change since last captured frame. To support this 0Hz mode,
  // the utilized capturer implementation must updates the
  // |DesktopFrame::updated_region()| desktop region for each captured frame.
  const bool zero_hertz_is_supported_;

  // The system time when we receive the first frame.
  base::TimeTicks first_ref_time_;

  // The time when Core::CaptureFrame() is called. Used to derive the delta
  // time since last call. The delta time then drives the frame-rate filter
  // which results in an average capture frame rate in `frame_rate_`.
  base::TimeTicks last_capture_time_;

  // The time when Core::RequestRefreshFrame() is called. Used to derive the
  // delta time since last call. The delta time then drives the refresh-rate
  // filter which results in an average refresh rate in `rrf_rate_`.
  base::TimeTicks last_rrf_time_;

  // TODO(jiayl): Remove wake_lock_ when there is an API to keep the
  // screen from sleeping for the drive-by web.
  mojo::Remote<device::mojom::WakeLock> wake_lock_;

  // Cached SharedImageInterface used to create shared images from DXGI
  // texture handles in texture capture mode. Created on the UI thread and kept
  // alive as a member so that the shared images it creates remain valid in the
  // GPU process until the consumer (e.g. video encoder) has finished using
  // them.
  scoped_refptr<gpu::SharedImageInterface> sii_;
  SharedImageInterfaceState sii_state_ =
      SharedImageInterfaceState::kNotRequested;
  SharedImageInterfaceGetter sii_getter_for_testing_;

#if BUILDFLAG(IS_WIN)
  // The GPU adapter LUID that was passed to the WGC capturer at creation
  // time. Set in Create() via SetGpuLuid(). If the active LUID changes
  // mid-capture (e.g. GPU process crash), texture delivery must fail.
  CHROME_LUID active_gpu_luid_ = {};
#endif

  base::WeakPtrFactory<Core> weak_factory_{this};
};

DesktopCaptureDevice::Core::Core(
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    std::unique_ptr<webrtc::DesktopCapturer> capturer,
    DesktopMediaID::Type type,
    bool zero_hertz_is_supported)
    : task_runner_(task_runner),
      desktop_capturer_(std::move(capturer)),
      capture_timer_(new base::OneShotTimer()),
      max_cpu_consumption_percentage_(kDefaultMaximumCpuConsumptionPercentage),
      use_thread_ticks_budget_(
          base::FeatureList::IsEnabled(kDesktopCaptureBudgetUseThreadTicks)),
      capture_in_progress_(false),
      first_capture_returned_(false),
      first_permanent_error_logged(false),
      capturer_type_(type),
      zero_hertz_is_supported_(zero_hertz_is_supported) {}

DesktopCaptureDevice::Core::~Core() {
  CHECK(task_runner_->BelongsToCurrentThread(), base::NotFatalUntil::M160);
  client_.reset();
  output_frame_.reset();
  last_frame_size_.SetSize(0, 0);
  legacy_last_frame_size_.set(0, 0);
  desktop_capturer_.reset();
}

void DesktopCaptureDevice::Core::AllocateAndStart(
    const media::VideoCaptureParams& params,
    std::unique_ptr<Client> client) {
  CHECK(task_runner_->BelongsToCurrentThread(), base::NotFatalUntil::M160);
  CHECK_GT(params.requested_format.frame_size.GetArea(), 0,
           base::NotFatalUntil::M160);
  CHECK_GT(params.requested_format.frame_rate, 0);
  CHECK(desktop_capturer_, base::NotFatalUntil::M160);
  CHECK(client, base::NotFatalUntil::M160);
  CHECK(!client_, base::NotFatalUntil::M160);

  scoped_high_res_timer_ = std::make_unique<ScopedHighResolutionTimer>();
  client_ = std::move(client);
  requested_frame_rate_ = params.requested_format.frame_rate;
  frame_rate_ = requested_frame_rate_;
  rrf_rate_ = 0;
  requested_frame_duration_ = base::Hertz(requested_frame_rate_);

  // Pass the min/max resolution and fixed aspect ratio settings from |params|
  // to the CaptureResolutionChooser.
  const auto constraints = params.SuggestConstraints();
  resolution_chooser_.SetConstraints(constraints.min_frame_size,
                                     constraints.max_frame_size,
                                     constraints.fixed_aspect_ratio);
  VLOG(1) << __func__ << " (requested_frame_rate=" << requested_frame_rate_
          << ", max_frame_size=" << constraints.max_frame_size.ToString()
          << ", requested_frame_duration="
          << requested_frame_duration_.InMilliseconds()
          << ", max_cpu_consumption_percentage="
          << max_cpu_consumption_percentage_ << ")";

  if (!wake_lock_) {
    RequestWakeLock();
  }

  desktop_capturer_->Start(this);
  // Assume it will be always started successfully for now.
  client_->OnStarted();

  CaptureFrame(/*is_refresh_frame=*/false);
}

void DesktopCaptureDevice::Core::RequestRefreshFrame() {
  CHECK(task_runner_->BelongsToCurrentThread(), base::NotFatalUntil::M160);
  TRACE_EVENT0("webrtc", __func__);
  VLOG(2) << __func__;

  if (!client_) {
    return;
  }

  const base::TimeTicks now = NowTicks();
  if (last_rrf_time_.is_null()) {
    last_rrf_time_ = now;
  } else {
    const base::TimeDelta delta_ms = now - last_rrf_time_;
    // We use an exponential moving average (EMA) filter to calculate the
    // current RRF frame rate (in frames per second).
    const float input_frame_rate_fps = (1000.0 / delta_ms.InMillisecondsF());
    rrf_rate_ = kAlpha * input_frame_rate_fps + (1.0 - kAlpha) * rrf_rate_;
    last_rrf_time_ = now;
    VLOG(2) << " rrf_delta_ms=" << delta_ms.InMillisecondsF()
            << ", rrf_rate=" << frame_rate_ << " [fps]";
    const int rrf_rate_fps = base::saturated_cast<int>(frame_rate_ + 0.5);
    LogDesktopCaptureRequestRefreshRate(capturer_type_, rrf_rate_fps);
  }

  if (!capture_in_progress_) {
    CaptureFrame(/*is_refresh_frame=*/true);
  }
}

void DesktopCaptureDevice::Core::SetMockTimeForTesting(
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    const base::TickClock* tick_clock,
    ThreadTicksCallback thread_ticks_callback) {
  CHECK(thread_ticks_callback);
  tick_clock_ = tick_clock;
  thread_ticks_callback_ = std::move(thread_ticks_callback);
  capture_timer_ = std::make_unique<base::OneShotTimer>(tick_clock_);
  capture_timer_->SetTaskRunner(task_runner);
}

void DesktopCaptureDevice::Core::InvalidateBuffers() {
  CHECK(client_);
  client_->InvalidateBuffers();
}

void DesktopCaptureDevice::Core::OnCaptureResult(
    webrtc::DesktopCapturer::Result result,
    std::unique_ptr<webrtc::DesktopFrame> frame) {
  CHECK(task_runner_->BelongsToCurrentThread(), base::NotFatalUntil::M160);
  CHECK(client_, base::NotFatalUntil::M160);
  CHECK(capture_in_progress_ || refresh_in_progress_,
        base::NotFatalUntil::M160);
  capture_in_progress_ = false;
  const bool frame_is_refresh = refresh_in_progress_;
  refresh_in_progress_ = false;
  TRACE_EVENT1("webrtc", __func__, "frame_is_refresh", frame_is_refresh);

  bool success = result == webrtc::DesktopCapturer::Result::SUCCESS;

  if (!first_capture_returned_) {
    first_capture_returned_ = true;
    if (capturer_type_ == DesktopMediaID::TYPE_SCREEN) {
      IncrementDesktopCaptureCounter(success ? FIRST_SCREEN_CAPTURE_SUCCEEDED
                                             : FIRST_SCREEN_CAPTURE_FAILED);
    } else {
      IncrementDesktopCaptureCounter(success ? FIRST_WINDOW_CAPTURE_SUCCEEDED
                                             : FIRST_WINDOW_CAPTURE_FAILED);
    }
  }

  if (!success) {
    VLOG(2) << __func__ << " [ERROR]";
    if (result == webrtc::DesktopCapturer::Result::ERROR_PERMANENT) {
      if (!first_permanent_error_logged) {
        first_permanent_error_logged = true;
        if (capturer_type_ == DesktopMediaID::TYPE_SCREEN) {
          IncrementDesktopCaptureCounter(SCREEN_CAPTURER_PERMANENT_ERROR);
        } else {
          IncrementDesktopCaptureCounter(WINDOW_CAPTURER_PERMANENT_ERROR);
        }
      }
      client_->OnError(media::VideoCaptureError::
                           kDesktopCaptureDeviceWebrtcDesktopCapturerHasFailed,
                       FROM_HERE, "The desktop capturer has failed.");
      return;
    }
    // Continue capturing frames in the temporary error case.
    ScheduleNextCaptureFrame();
    return;
  }
  CHECK(frame, base::NotFatalUntil::M160);

  // Continue capturing frames when there are no changes in updated regions
  // since the last captured frame but don't send the same frame again to the
  // client. Checking `first_ref_time_` ensures that at least one frame has been
  // captured before 0Hz can be activated. The zero-hertz mode is disabled if
  // the captured frame is a refresh frame to guarantee that the client actually
  // receives a new frame when explicitly asking for it.
  // |zero_hertz_is_supported()| can be false in combination with capturers that
  // do not support the 0Hz mode, e.g. Windows capturers using the WGC API.
  const bool zero_hertz_is_active =
      zero_hertz_is_supported() && !first_ref_time_.is_null() &&
      !frame_is_refresh && frame->updated_region().is_empty();
  VLOG(2) << __func__ << " [SUCCESS]" << (frame_is_refresh ? "[RRF]" : "")
          << (zero_hertz_is_active ? "[0Hz]" : "");
  if (zero_hertz_is_active) {
    ScheduleNextCaptureFrame();
    return;
  }

  if (frame->texture()) {
    switch (DeliverTextureToClient(frame.get())) {
      case TextureDeliveryResult::kDelivered:
      case TextureDeliveryResult::kNotReady:
        ScheduleNextCaptureFrame();
        return;
      case TextureDeliveryResult::kFailed:
        // Texture delivery failed. This is typically caused by a GPU process
        // crash or GPU adapter LUID change, which means the WGC capturer's
        // D3D11 device may be on the wrong adapter and future texture frames
        // cannot be delivered. Report a permanent error so the capture
        // pipeline can restart cleanly.
        // TODO(crbug.com/40929600): Instead of failing, read back the texture
        // to system memory and deliver as a software YUV frame to survive GPU
        // crashes like non-texture capture does.
        client_->OnError(
            media::VideoCaptureError::kDesktopCaptureDeviceGpuAdapterChanged,
            FROM_HERE,
            "Texture delivery failed (GPU adapter may have changed).");
        return;
    }
  }

  // Time how long it takes to get the frame into a capture buffer, so the
  // ZeroCopyDesktopCapture study can measure the copies it removes.
  const base::TimeTicks processing_start = NowTicks();
  if (base::FeatureList::IsEnabled(media::kZeroCopyDesktopCapture)) {
    OnCaptureResultZeroCopy(frame_is_refresh, std::move(frame));
  } else {
    OnCaptureResultLegacy(frame_is_refresh, std::move(frame));
  }
  base::UmaHistogramCustomMicrosecondsTimes(
      "Media.VideoCapture.DesktopCaptureDevice.FrameProcessingTime",
      NowTicks() - processing_start, base::Microseconds(1),
      base::Milliseconds(100), 50);
}

void DesktopCaptureDevice::Core::OnCaptureResultZeroCopy(
    const bool frame_is_refresh,
    std::unique_ptr<webrtc::DesktopFrame> frame) {
  // If the frame size has changed, determine the new output size.
  const gfx::Size frame_size =
      gfx::Size(frame->size().width(), frame->size().height());
  if (last_frame_size_ != frame_size) {
    resolution_chooser_.SetSourceSize(frame_size);
    last_frame_size_ = frame_size;
  }
  // Align to 2x2 pixel boundaries, as required by OnIncomingCapturedData() so
  // it can convert the frame to I420 format.
  gfx::Size output_size(resolution_chooser_.capture_size().width() & ~1,
                        resolution_chooser_.capture_size().height() & ~1);
  if (output_size.IsEmpty()) {
    // Even RESOLUTION_POLICY_ANY_WITHIN_LIMIT is used, a non-empty size should
    // be guaranteed.
    output_size = gfx::Size(2, 2);
  }
  Client::Buffer buffer;
  auto reservation_result_code = client_->ReserveOutputBuffer(
      output_size, media::PIXEL_FORMAT_I420, 0, &buffer, nullptr, nullptr);

  if (reservation_result_code != Client::ReserveResult::kSucceeded) {
    // The buffer pool fills up when the consumer falls behind, for example a
    // busy WebRTC encoder. Drop this frame and keep capturing, like
    // OnIncomingCapturedData() does, instead of ending the capture session.
    client_->OnFrameDropped(media::ConvertReservationFailureToFrameDropReason(
        reservation_result_code));
    ScheduleNextCaptureFrame();
    return;
  }

  base::TimeTicks now = NowTicks();
  if (first_ref_time_.is_null()) {
    first_ref_time_ = now;
  }

  // I420 requires frames to have even dimensions. While we can crop larger
  // frames (e.g. 1281x767) to an even amount and output them with valid
  // content, frames that have 1 or 0 as a dimension do not have valid content
  // and we thus leave output_rect empty.
  // While we still want to send these zero area frames downstream to keep the
  // video stream alive, they do not have valid content and we can skip scaling.
  const bool has_valid_content =
      frame->size().width() > 1 && frame->size().height() > 1;
  gfx::Rect output_rect;
  if (has_valid_content) {
    output_rect = media::ComputeLetterboxRegionForI420(gfx::Rect(output_size),
                                                       frame_size);
  }

  std::unique_ptr<media::VideoCaptureBufferHandle> buffer_access =
      buffer.handle_provider->GetHandleForInProcessAccess();
  scoped_refptr<media::VideoFrame> dest_frame =
      media::VideoFrame::WrapExternalData(
          media::PIXEL_FORMAT_I420, output_size,
          output_rect.IsEmpty()
              ? gfx::Rect(output_size.width(), output_size.height())
              : output_rect,
          output_size, buffer_access->data(), now - first_ref_time_);

  if (!dest_frame) {
    client_->OnError(media::VideoCaptureError::
                         kDesktopCaptureDeviceWebrtcDesktopCapturerHasFailed,
                     FROM_HERE, "Failed to wrap output buffer.");
    return;
  }

  // Clear the whole frame (or letterboxed areas) to I420 black.
  media::LetterboxVideoFrame(dest_frame.get(), output_rect);

  // If the output rect is empty, we can completely skip scaling and cropping.
  if (!output_rect.IsEmpty()) {
    // Scaling frame with odd dimensions to even dimensions will cause
    // blurring. See https://crbug.com/737278.
    // Since chromium always requests frames to be with even dimensions,
    // i.e. for I420 format and video codec, always cropping captured frame
    // to even dimensions.
    if (frame_size.width() % 2 == 1 || frame_size.height() % 2 == 1) {
      frame = webrtc::CreateCroppedDesktopFrame(
          std::move(frame),
          webrtc::DesktopRect::MakeWH(frame_size.width() & ~1,
                                      frame_size.height() & ~1));
    }
    CHECK(frame, base::NotFatalUntil::M160);

    const gfx::Size src_size(frame->size().width(), frame->size().height());
    // A negative stride means the frame is inverted (bottom-to-top). We handle
    // inverted frames by making a fallback copy. CopyPixelsFrom will properly
    // invert the frame and remove padding.
    // Ideally WebRTC would return frames in a consistent pixel order.
    int32_t src_stride = frame->stride();
    const uint8_t* src_pixels = frame->data();
    if (src_stride < 0) {
      if (!unpacked_frame_ || !unpacked_frame_->size().equals(frame->size())) {
        unpacked_frame_ = std::make_unique<webrtc::BasicDesktopFrame>(
            frame->size(), frame->pixel_format());
      }
      unpacked_frame_->CopyPixelsFrom(
          *frame, webrtc::DesktopVector(),
          webrtc::DesktopRect::MakeSize(frame->size()));
      src_stride = unpacked_frame_->stride();
      src_pixels = unpacked_frame_->data();
    }

    // Cropped frames, for example from CroppingWindowCapturer, point into a
    // larger parent buffer and keep the parent's stride. When the crop reaches
    // the bottom of the parent, fewer than `stride` bytes follow the start of
    // the last row. Only claim the bytes the pixels actually use.
    const size_t row_bytes = base::checked_cast<size_t>(src_size.width()) *
                             webrtc::DesktopFrame::kBytesPerPixel;
    size_t src_data_size = 0;
    const bool src_data_size_valid =
        (base::CheckMul(base::checked_cast<size_t>(src_stride),
                        base::checked_cast<size_t>(src_size.height() - 1)) +
         row_bytes)
            .AssignIfValid(&src_data_size);

    scoped_refptr<media::VideoFrame> src_frame;
    if (src_data_size_valid) {
      // TODO(bugs.webrtc.org/519632883): Add span accessors for
      // webrtc::DesktopFrame and friends.
      // SAFETY: `src_pixels` points to `src_size.height()` rows that are
      // `src_stride` bytes apart, and each row holds `row_bytes` bytes of
      // pixels, so (height - 1) * stride + row_bytes bytes are readable.
      const base::span<const uint8_t> src_data =
          UNSAFE_BUFFERS(base::span<const uint8_t>(src_pixels, src_data_size));
      if (base::checked_cast<size_t>(src_stride) == row_bytes) {
        src_frame = media::VideoFrame::WrapExternalData(
            FourCCToVideoPixelFormat(frame->pixel_format()), src_size,
            gfx::Rect(src_size), src_size, src_data, base::TimeDelta());
      } else {
        const std::optional<media::VideoFrameLayout> layout =
            media::VideoFrameLayout::CreateWithPlanes(
                FourCCToVideoPixelFormat(frame->pixel_format()), src_size,
                {media::ColorPlaneLayout(base::checked_cast<size_t>(src_stride),
                                         /*offset=*/0, src_data_size)});
        if (layout) {
          src_frame = media::VideoFrame::WrapExternalDataWithLayout(
              *layout, gfx::Rect(src_size), src_size, src_data,
              base::TimeDelta());
        }
      }
    }

    if (src_frame) {
      media::EncoderStatus status =
          video_frame_converter_.ConvertAndScale(*src_frame, *dest_frame);
      if (!status.is_ok()) {
        DLOG(ERROR) << "ConvertAndScale failed: " << status.message();
      }
    }
  }

  // Set color space correctly.
  gfx::ColorSpace frame_color_space;
  if (!frame->icc_profile().empty()) {
    // ConvertAndScale() converts untagged RGB to BT.709 limited-range I420.
    frame_color_space = GetFrameRgbColorSpace(*frame).GetWithMatrixAndRange(
        gfx::ColorSpace::MatrixID::BT709, gfx::ColorSpace::RangeID::LIMITED);
  } else {
    frame_color_space = dest_frame->ColorSpace();
  }

  // Note: `metadata` is only populated for "additional fields" here since
  // OnIncomingCapturedBufferExt() takes color space and several other
  // video frame properties as explicit, separate parameters.
  media::VideoFrameMetadata metadata;
  metadata.capture.source_size =
      gfx::Size(frame->size().width(), frame->size().height());
  metadata.device_scale_factor = frame->device_scale_factor();

  // Explicitly reset dest_frame and buffer_access before moving buffer to
  // avoid dangling pointers.
  dest_frame.reset();
  buffer_access.reset();

  client_->OnIncomingCapturedBufferExt(
      std::move(buffer),
      media::VideoCaptureFormat(
          gfx::Size(output_size.width(), output_size.height()),
          requested_frame_rate_, media::PIXEL_FORMAT_I420),
      frame_color_space, now, now - first_ref_time_, std::nullopt,
      gfx::Rect(output_size.width(), output_size.height()), metadata);

  ScheduleNextCaptureFrame();
}

void DesktopCaptureDevice::Core::OnCaptureResultLegacy(
    const bool frame_is_refresh,
    std::unique_ptr<webrtc::DesktopFrame> frame) {
  // If the frame size has changed, drop the output frame (if any), and
  // determine the new output size.
  if (!legacy_last_frame_size_.equals(frame->size())) {
    output_frame_.reset();
    resolution_chooser_.SetSourceSize(
        gfx::Size(frame->size().width(), frame->size().height()));
    legacy_last_frame_size_ = frame->size();
  }
  // Align to 2x2 pixel boundaries, as required by OnIncomingCapturedData() so
  // it can convert the frame to I420 format.
  webrtc::DesktopSize output_size(
      resolution_chooser_.capture_size().width() & ~1,
      resolution_chooser_.capture_size().height() & ~1);
  if (output_size.is_empty()) {
    // Even RESOLUTION_POLICY_ANY_WITHIN_LIMIT is used, a non-empty size should
    // be guaranteed.
    output_size.set(2, 2);
  }
  VLOG(2) << __func__ << " [output_size=(" << output_size.width() << "x"
          << output_size.height() << ")]";

  webrtc::DesktopFrame* returned_frame = nullptr;

  if (frame->size().width() <= 1 || frame->size().height() <= 1) {
    // On OSX We receive a 1x1 frame when the shared window is minimized. It
    // cannot be subsampled to I420 and will be dropped downstream. So we
    // replace it with a black frame to avoid the video appearing frozen at the
    // last frame.
    if (!output_frame_ || !output_frame_->size().equals(output_size)) {
      // The new frame will be black by default.
      output_frame_ = std::make_unique<webrtc::BasicDesktopFrame>(
          output_size, webrtc::FOURCC_ARGB);
      output_frame_is_black_ = true;
    }
    if (!output_frame_is_black_) {
      output_frame_->SetFrameDataToBlack();
      output_frame_is_black_ = true;
    }
    returned_frame = output_frame_.get();
  } else {
    // Scaling frame with odd dimensions to even dimensions will cause
    // blurring. See https://crbug.com/737278.
    // Since chromium always requests frames to be with even dimensions,
    // i.e. for I420 format and video codec, always cropping captured frame
    // to even dimensions.
    const int32_t frame_width = frame->size().width();
    const int32_t frame_height = frame->size().height();
    // TODO(braveyao): remove the check once |CreateCroppedDesktopFrame| can
    // do this check internally.
    if (frame_width & 1 || frame_height & 1) {
      frame = webrtc::CreateCroppedDesktopFrame(
          std::move(frame),
          webrtc::DesktopRect::MakeWH(frame_width & ~1, frame_height & ~1));
    }
    CHECK(frame, base::NotFatalUntil::M160);
    CHECK(!frame->size().is_empty(), base::NotFatalUntil::M160);

    if (!frame->size().equals(output_size)) {
      VLOG(2) << "  Downscaling: frame->size=(" << frame->size().width() << "x"
              << frame->size().height() << ")";
      // Down-scale and/or letterbox to the target format if the frame does
      // not match the output size.

      // Allocate a buffer of the correct size to scale the frame into.
      // |output_frame_| is cleared whenever the output size changes, so we
      // don't need to worry about clearing out stale pixel data in
      // letterboxed areas.
      if (!output_frame_) {
        output_frame_ = std::make_unique<webrtc::BasicDesktopFrame>(
            output_size, webrtc::FOURCC_I420);
      }
      CHECK(output_frame_->size().equals(output_size),
            base::NotFatalUntil::M160);

      const int temp_width_y = frame->size().width();
      const int temp_height_y = frame->size().height();
      const int temp_plane_size_y = temp_width_y * temp_height_y;

      // In I420, U and V planes have half the resolution.
      const int temp_width_uv = temp_width_y / 2;
      const int temp_height_uv = temp_height_y / 2;
      const int temp_plane_size_uv = temp_width_uv * temp_height_uv;

      const size_t i420_buffer_size =
          temp_plane_size_y + 2 * temp_plane_size_uv;
      if (temp_buffer_.size() < i420_buffer_size) {
        temp_buffer_.resize(i420_buffer_size);
      }

      // SAFETY: libyuv interface requires raw pointers.
      // temp_buffer_ is allocated to be enough to store I420 frame.
      uint8_t* temp_buffer_y = temp_buffer_.data();
      uint8_t* temp_buffer_u =
          UNSAFE_BUFFERS(temp_buffer_y + temp_plane_size_y);
      uint8_t* temp_buffer_v =
          UNSAFE_BUFFERS(temp_buffer_u + temp_plane_size_uv);

      const int temp_stride_y = temp_width_y;
      const int temp_stride_u = temp_width_uv;
      const int temp_stride_v = temp_width_uv;

      switch (frame->pixel_format()) {
        case webrtc::FOURCC_ARGB:
          libyuv::ARGBToI420(frame->data(), frame->stride(), temp_buffer_y,
                             temp_stride_y, temp_buffer_u, temp_stride_u,
                             temp_buffer_v, temp_stride_v,
                             frame->size().width(), frame->size().height());
          break;
        case webrtc::FOURCC_ABGR:
          libyuv::ABGRToI420(frame->data(), frame->stride(), temp_buffer_y,
                             temp_stride_y, temp_buffer_u, temp_stride_u,
                             temp_buffer_v, temp_stride_v,
                             frame->size().width(), frame->size().height());
          break;
        default:
          // TODO(crbug.com/352187279): Support other pixel formats.
          NOTREACHED() << "Unsupported pixel format.";
      }

      webrtc::DesktopRect output_rect =
          ComputeLetterboxRect(output_size, frame->size());

      // output_rect for I420 format must start and end at even offsets
      // because of UV planes subsampling.
      if ((output_rect.top() & 1) || (output_rect.left() & 1)) {
        output_rect.Translate(-(output_rect.left() & 1),
                              -(output_rect.top() & 1));
      }
      if ((output_rect.bottom() & 1) || (output_rect.right() & 1)) {
        output_rect.Extend(0, 0, output_rect.right() & 1,
                           output_rect.bottom() & 1);
      }

      CHECK_LE(output_rect.right(), output_size.width());
      CHECK_LE(output_rect.bottom(), output_size.height());

      const int output_width_y = output_size.width();
      const int output_height_y = output_size.height();
      const int output_plane_size_y = output_width_y * output_height_y;

      const int output_width_uv = output_width_y / 2;
      const int output_height_uv = output_height_y / 2;
      const int output_plane_size_uv = output_width_uv * output_height_uv;

      // Offsets of the top-left pixel for the output rect inside each plane.
      const int offset_y =
          output_rect.left() + output_rect.top() * output_width_y;
      // UV planes have half the resolution, so coordinates are also halved.
      const int offset_uv =
          output_rect.left() / 2 + (output_rect.top() / 2) * output_width_uv;

      uint8_t* output_data_base = output_frame_->data();

      // SAFETY: libyuv interface requires raw pointers.
      // output_frame_ is big enough to store ARGB frame and I420
      // is smaller.
      uint8_t* output_y = UNSAFE_BUFFERS(output_data_base + offset_y);
      uint8_t* output_u =
          UNSAFE_BUFFERS(output_data_base + output_plane_size_y + offset_uv);
      uint8_t* output_v =
          UNSAFE_BUFFERS(output_data_base + output_plane_size_y +
                         output_plane_size_uv + offset_uv);

      const int output_stride_y = output_width_y;
      const int output_stride_u = output_width_uv;
      const int output_stride_v = output_width_uv;

      libyuv::I420Scale(temp_buffer_y, temp_stride_y, temp_buffer_u,
                        temp_stride_u, temp_buffer_v, temp_stride_v,
                        frame->size().width(), frame->size().height(), output_y,
                        output_stride_y, output_u, output_stride_u, output_v,
                        output_stride_v, output_rect.width(),
                        output_rect.height(), libyuv::kFilterBox);

      returned_frame = output_frame_.get();
      output_frame_is_black_ = false;
    } else if (IsFrameUnpackedOrInverted(frame.get())) {
      // If |frame| is not packed top-to-bottom then create a packed
      // top-to-bottom copy. This is required if the frame is inverted (see
      // crbug.com/306876), or if |frame| is cropped form a larger frame (see
      // crbug.com/437740).
      if (!output_frame_) {
        output_frame_ = std::make_unique<webrtc::BasicDesktopFrame>(
            output_size, frame->pixel_format());
      }
      output_frame_->CopyPixelsFrom(
          *frame, webrtc::DesktopVector(),
          webrtc::DesktopRect::MakeSize(frame->size()));
      returned_frame = output_frame_.get();
      output_frame_is_black_ = false;
    } else {
      // If the captured frame matches the output size, we can return the pixel
      // data directly.
      returned_frame = frame.get();
      output_frame_is_black_ = false;
    }
  }

  CHECK(returned_frame);
  const webrtc::FourCC output_format = returned_frame->pixel_format();
  // SAFETY: DesktopFrame is backed by a contiguous buffer of stride * height
  // bytes.
  base::span<const uint8_t> output_data = UNSAFE_BUFFERS(base::span(
      returned_frame->data(),
      base::CheckMul(returned_frame->stride(), returned_frame->size().height())
          .ValueOrDie<size_t>()));

  gfx::ColorSpace frame_color_space = GetFrameRgbColorSpace(*frame);
  if (frame->pixel_format() != output_format &&
      output_format == webrtc::FOURCC_I420) {
    // Conversion ARGB->I420 via libyuv uses BT.601 limited-range coefficients
    // while preserving the RGB primaries and transfer function.
    frame_color_space = frame_color_space.GetWithMatrixAndRange(
        gfx::ColorSpace::MatrixID::SMPTE170M,
        gfx::ColorSpace::RangeID::LIMITED);
  }

  base::TimeTicks now = NowTicks();
  if (first_ref_time_.is_null())
    first_ref_time_ = now;

  // This passes the information to the frame metadata for screen and non-chrome
  // window captures.
  media::VideoFrameMetadata metadata;
  metadata.capture.source_size =
      gfx::Size(frame->size().width(), frame->size().height());
  metadata.device_scale_factor = frame->device_scale_factor();

  client_->OnIncomingCapturedData(
      output_data,
      media::VideoCaptureFormat(
          gfx::Size(output_size.width(), output_size.height()),
          requested_frame_rate_, FourCCToVideoPixelFormat(output_format)),
      frame_color_space, 0 /* clockwise_rotation */, false /* flip_y */, now,
      now - first_ref_time_, /*capture_begin_timestamp=*/std::nullopt,
      metadata);

  ScheduleNextCaptureFrame();
}

DesktopCaptureDevice::Core::TextureDeliveryResult
DesktopCaptureDevice::Core::DeliverTextureToClient(
    const webrtc::DesktopFrame* frame) {
  CHECK(frame->texture(), base::NotFatalUntil::M160);
  TRACE_EVENT0(TRACE_DISABLED_BY_DEFAULT("video_and_image_capture"),
               "DesktopCaptureDevice::DeliverTextureToClient");

  // Check if the active GPU adapter LUID has changed (e.g. after GPU process
  // crash). The WGC capturer's D3D11 device (and thus all its textures) is
  // bound to the adapter that was active at creation time. If the active
  // adapter changes mid-capture, the textures are no longer usable by the
  // new GPU process.
#if BUILDFLAG(IS_WIN)
  if (GpuDataManager::Initialized()) {
    auto current_luid =
        GpuDataManager::GetInstance()->GetGPUInfo().active_gpu().luid;
    if (current_luid != active_gpu_luid_) {
      LOG(WARNING) << "Active GPU LUID changed, texture is on wrong adapter.";
      sii_.reset();
      sii_state_ = SharedImageInterfaceState::kFailed;
      return TextureDeliveryResult::kFailed;
    }
  }
#endif

  if (sii_state_ == SharedImageInterfaceState::kNotRequested) {
    RequestSharedImageInterface();
    return TextureDeliveryResult::kNotReady;
  }
  if (sii_state_ == SharedImageInterfaceState::kPending) {
    return TextureDeliveryResult::kNotReady;
  }
  if (sii_state_ == SharedImageInterfaceState::kFailed || !sii_ ||
      sii_->IsLost()) {
    LOG(ERROR) << "SharedImageInterface is unavailable or lost.";
    sii_.reset();
    sii_state_ = SharedImageInterfaceState::kFailed;
    return TextureDeliveryResult::kFailed;
  }

  gfx::Size texture_size(frame->size().width(), frame->size().height());

  CHECK_EQ(frame->pixel_format(), webrtc::FOURCC_ARGB,
           base::NotFatalUntil::M160);
  media::VideoPixelFormat pixel_format = media::PIXEL_FORMAT_ARGB;

  auto gmb_handle = CreateGmbHandleFromTexture(frame);
  if (!gmb_handle.has_value()) {
    return TextureDeliveryResult::kFailed;
  }

  auto si_format = media::VideoPixelFormatToSharedImageFormat(pixel_format);
  if (!si_format.has_value()) {
    LOG(ERROR) << "Unsupported pixel format for shared image.";
    return TextureDeliveryResult::kFailed;
  }

  constexpr auto kSharedImageUsage =
      gpu::SHARED_IMAGE_USAGE_DISPLAY_READ | gpu::SHARED_IMAGE_USAGE_SCANOUT |
      gpu::SHARED_IMAGE_USAGE_RASTER_READ |
      gpu::SHARED_IMAGE_USAGE_VIDEO_ENCODE_ACCELERATOR;
  auto shared_image = sii_->CreateSharedImage(
      {*si_format, texture_size, GetFrameRgbColorSpace(*frame),
       gpu::SharedImageUsageSet(kSharedImageUsage), "DesktopCaptureDevice"},
      std::move(*gmb_handle));
  if (!shared_image) {
    LOG(ERROR) << "Failed to create shared image.";
    return TextureDeliveryResult::kFailed;
  }

  // Trigger sync token verification on the capture thread by calling Export().
  // This ensures downstream Export() calls (e.g. in
  // SharedImageBufferTracker::GetVideoBufferHandle()) see a verified token
  // and do not trigger a synchronous IPC.
  shared_image->Export();

  base::TimeTicks now = NowTicks();
  if (first_ref_time_.is_null()) {
    first_ref_time_ = now;
  }

  // Update the resolution chooser with the source size so it can compute the
  // target output size based on constraints.
  const gfx::Size frame_size(frame->size().width(), frame->size().height());
  if (last_frame_size_ != frame_size) {
    resolution_chooser_.SetSourceSize(frame_size);
    last_frame_size_ = frame_size;
  }

  // Use the resolution chooser's capture size as natural_size so that
  // downstream consumers (e.g. video encoder) can scale the texture to the
  // target resolution on the GPU.
  gfx::Size natural_size = resolution_chooser_.capture_size();
  if (natural_size.IsEmpty()) {
    natural_size = texture_size;
  }

  client_->OnIncomingCapturedImage(
      std::move(shared_image),
      media::VideoCaptureFormat(texture_size, requested_frame_rate_,
                                pixel_format),
      0 /* clockwise_rotation */, now, now - first_ref_time_,
      /*capture_begin_timestamp=*/std::nullopt, natural_size,
      media::VideoFrameMetadata());
  return TextureDeliveryResult::kDelivered;
}

void DesktopCaptureDevice::Core::RequestSharedImageInterface() {
  CHECK(task_runner_->BelongsToCurrentThread(), base::NotFatalUntil::M160);
  if (sii_state_ != SharedImageInterfaceState::kNotRequested) {
    return;
  }

  sii_state_ = SharedImageInterfaceState::kPending;
  auto getter = sii_getter_for_testing_
                    ? std::move(sii_getter_for_testing_)
                    : base::BindOnce(&CreateSharedImageInterfaceOnUIThread);
  GetUIThreadTaskRunner({})->PostTaskAndReplyWithResult(
      FROM_HERE, std::move(getter),
      base::BindOnce(&Core::OnSharedImageInterfaceCreated, GetWeakPtr()));
}

void DesktopCaptureDevice::Core::OnSharedImageInterfaceCreated(
    scoped_refptr<gpu::SharedImageInterface> sii) {
  CHECK(task_runner_->BelongsToCurrentThread(), base::NotFatalUntil::M160);
  if (sii_state_ == SharedImageInterfaceState::kFailed) {
    // A permanent failure (e.g. GPU adapter LUID change) occurred while the
    // UI-thread request was in flight.
    return;
  }
  CHECK_EQ(sii_state_, SharedImageInterfaceState::kPending);
  if (!sii || sii->IsLost()) {
    sii_state_ = SharedImageInterfaceState::kFailed;
    return;
  }
  sii_ = std::move(sii);
  sii_state_ = SharedImageInterfaceState::kReady;

  if (!capture_in_progress_ && !refresh_in_progress_) {
    CaptureFrame(/*is_refresh_frame=*/true);
  }
}

void DesktopCaptureDevice::Core::OnCaptureTimer() {
  CHECK(task_runner_->BelongsToCurrentThread(), base::NotFatalUntil::M160);

  if (!client_)
    return;

  CaptureFrame(/*is_refresh_frame=*/false);
}

void DesktopCaptureDevice::Core::CaptureFrame(bool is_refresh_frame) {
  CHECK(task_runner_->BelongsToCurrentThread(), base::NotFatalUntil::M160);
  CHECK(!capture_in_progress_, base::NotFatalUntil::M160);
  TRACE_EVENT1("webrtc", __func__, "is_refresh_frame", is_refresh_frame);
  VLOG(2) << __func__ << "(is_refresh_frame=" << is_refresh_frame << ")";
  LogDesktopCaptureFrameIsRefresh(capturer_type_, is_refresh_frame);

  capture_start_time_ = NowTicks();
  capture_start_thread_ticks_ =
      use_thread_ticks_budget_ ? NowThreadTicks() : base::ThreadTicks();

  if (!is_refresh_frame) {
    capture_in_progress_ = true;
  } else {
    refresh_in_progress_ = true;
  }

  // Track the average frame rate for the default capture path. Frame rate for
  // request refresh frames is tracked separately by calls to
  // RequestRefreshFrame (see `rrf_rate_`);
  if (!is_refresh_frame) {
    if (last_capture_time_.is_null()) {
      last_capture_time_ = capture_start_time_;
    } else {
      const base::TimeDelta delta_ms = capture_start_time_ - last_capture_time_;
      // We use an exponential moving average (EMA) filter to calculate the
      // current frame rate (in frames per second). The filter has the following
      // difference (time-domain) equation:
      //   y[i]=α⋅x[i]+(1-α)⋅y[i−1]
      // where
      //   y is the output, [i] denotes the sample number, x is the input, and α
      //   is a constant which sets the cutoff frequency (a value between 0 and
      //   1 where 1 corresponds to "no filtering").
      // A value of α=0.1 results in a suitable amount of smoothing.
      const float input_frame_rate_fps = (1000.0 / delta_ms.InMillisecondsF());
      frame_rate_ =
          kAlpha * input_frame_rate_fps + (1.0 - kAlpha) * frame_rate_;
      last_capture_time_ = capture_start_time_;
      VLOG(2) << " delta_ms=" << delta_ms.InMillisecondsF()
              << ", frame_rate=" << frame_rate_ << " [fps]";
      const int frame_rate_fps = base::saturated_cast<int>(frame_rate_ + 0.5);
      LogDesktopCaptureFrameRate(capturer_type_, frame_rate_fps);
    }
  }

  desktop_capturer_->CaptureFrame();
}

void DesktopCaptureDevice::Core::ScheduleNextCaptureFrame() {
  // Make sure CaptureFrame() was called at least once before.
  CHECK(!capture_start_time_.is_null(), base::NotFatalUntil::M160);

  const base::TimeDelta last_capture_duration =
      NowTicks() - capture_start_time_;
  base::TimeDelta budget_duration = last_capture_duration;
  if (use_thread_ticks_budget_ && !capture_start_thread_ticks_.is_null()) {
    const base::ThreadTicks now_thread = NowThreadTicks();
    if (!now_thread.is_null() && now_thread >= capture_start_thread_ticks_) {
      budget_duration = std::min(last_capture_duration,
                                 now_thread - capture_start_thread_ticks_);
    }
  }
  VLOG(2) << __func__ << " [last_capture_duration="
          << last_capture_duration.InMilliseconds()
          << ", budget_duration=" << budget_duration.InMilliseconds() << "]";

  // Limit frame-rate to reduce CPU consumption.
  const base::TimeDelta capture_period =
      std::max((budget_duration * 100) / max_cpu_consumption_percentage_,
               requested_frame_duration_);
  const base::TimeDelta timer_delay =
      std::max(base::TimeDelta(), capture_period - last_capture_duration);
  VLOG(2) << "  capture_period=" << capture_period.InMilliseconds();
  VLOG(2) << "  timer(dT=" << timer_delay.InMilliseconds() << ")";

  // Schedule a task for the next frame.
  capture_timer_->Start(FROM_HERE, timer_delay, this, &Core::OnCaptureTimer);
}

void DesktopCaptureDevice::Core::RequestWakeLock() {
  mojo::Remote<device::mojom::WakeLockProvider> wake_lock_provider;
  auto receiver = wake_lock_provider.BindNewPipeAndPassReceiver();
  // TODO(crbug.com/41377723): Fix DesktopCaptureDeviceTest and remove
  // this conditional.
  if (BrowserThread::IsThreadInitialized(BrowserThread::UI)) {
    GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindOnce(&BindWakeLockProvider, std::move(receiver)));
  }

  wake_lock_provider->GetWakeLockWithoutContext(
      device::mojom::WakeLockType::kPreventDisplaySleep,
      device::mojom::WakeLockReason::kOther, "Native desktop capture",
      wake_lock_.BindNewPipeAndPassReceiver());

  wake_lock_->RequestWakeLock();
}

base::TimeTicks DesktopCaptureDevice::Core::NowTicks() const {
  return tick_clock_ ? tick_clock_->NowTicks() : base::TimeTicks::Now();
}

base::ThreadTicks DesktopCaptureDevice::Core::NowThreadTicks() const {
  if (thread_ticks_callback_) {
    return thread_ticks_callback_.Run();
  }
  if (!base::ThreadTicks::IsSupported()) {
    return base::ThreadTicks();
  }
  return base::ThreadTicks::Now();
}

// static
webrtc::DesktopCaptureOptions DesktopCaptureDevice::CreateOptions(
    DesktopMediaID::Type source_type) {
  auto options = desktop_capture::CreateDesktopCaptureOptions();

#if BUILDFLAG(IS_WIN)
  options.set_allow_cropping_window_capturer(true);

  // We prefer to allow the WGC and DXGI capturers to embed the cursor when
  // possible. The DXGI implementation uses this switch in combination with
  // internal checks for support of if it is possible to embed the cursor.
  // Note that, very few graphical adapters support embedding the cursor into
  // the captured frame in combination with DXGI; hence most cursors will be
  // added separately by a desktop and cursor composer even if this option is
  // set to true. GDI does not use this option.
  options.set_prefer_cursor_embedded(true);

  if (source_type == DesktopMediaID::TYPE_SCREEN) {
    // End single-screen captures if the display configuration changes.
    options.set_stop_on_display_change(
        base::FeatureList::IsEnabled(kStopScreenCaptureOnDisplayChange));
  }

#if defined(RTC_ENABLE_WIN_WGC)
  if (IsWgcEnabledForScreenCapture()) {
    options.set_allow_wgc_screen_capturer(true);
    // 0Hz support is enabled for WGC window capture and screen capture (on
    // compatible OS versions). When 0Hz is enabled, the WGC capturer will
    // compare the pixel values of the new frame and the previous frame and
    // update the DesktopRegion part of the frame to reflect if the content has
    // changed or not. DesktopFrame::updated_region() will be empty if nothing
    // has changed and contain one (damage) region corresponding to the complete
    // screen or window being captured if any change is detected.
    if (source_type == DesktopMediaID::TYPE_SCREEN) {
      options.set_allow_wgc_zero_hertz(true);
    }
  }
  options.set_allow_wgc_window_capturer(true);
  options.set_allow_fallback_for_wgc_window_capturer(
      base::FeatureList::IsEnabled(features::kWebRtcWgcWindowCroppingFallback));
  if (source_type == DesktopMediaID::TYPE_WINDOW) {
    options.set_allow_wgc_zero_hertz(true);
  }
  options.set_allow_wgc_using_texture(
      base::FeatureList::IsEnabled(features::kWebRtcAllowWgcUsingTexture));

  options.set_wgc_require_border(
      base::FeatureList::IsEnabled(features::kWebRtcWgcRequireBorder));

  // Set the GPU adapter LUID so the WGC capturer creates its D3D11 device on
  // the same adapter as the GPU process. This is required for DXGI shared
  // handle interop in texture capture mode.
  if (GpuDataManager::Initialized()) {
    auto luid = GpuDataManager::GetInstance()->GetGPUInfo().active_gpu().luid;
    options.set_d3d_device_luid({luid.LowPart, luid.HighPart});
  }
#endif
#endif

  return options;
}

// static
std::unique_ptr<media::VideoCaptureDevice> DesktopCaptureDevice::Create(
    const DesktopMediaID& source,
    Client* device_client) {
  ScopedWebrtcDebugLogging enable_webrtc_logging(device_client);
  CHECK(source.type == DesktopMediaID::TYPE_WINDOW ||
        source.type == DesktopMediaID::TYPE_SCREEN);

  VLOG(1) << __func__ << "(source=" << source.ToString() << ")";
  auto options = CreateOptions(source.type);
  std::unique_ptr<webrtc::DesktopCapturer> capturer;
  std::unique_ptr<media::VideoCaptureDevice> result;

#if BUILDFLAG(IS_WIN)
  std::ostringstream string_stream;
  string_stream << "DesktopCaptureOptions: options={prefer_cursor_embedded: "
                << options.prefer_cursor_embedded()
                << ", stop_on_display_change: "
                << options.stop_on_display_change();
#if defined(RTC_ENABLE_WIN_WGC)
  string_stream << ", allow_wgc_screen_capturer: "
                << options.allow_wgc_screen_capturer()
                << ", allow_wgc_window_capturer: "
                << options.allow_wgc_window_capturer()
                << ", allow_wgc_zero_hertz: " << options.allow_wgc_zero_hertz()
                << ", wgc_require_border: " << options.wgc_require_border()
                << ", allow_fallback_for_wgc_window_capturer: "
                << options.allow_fallback_for_wgc_window_capturer()
                << ", allow_wgc_using_texture: "
                << options.allow_wgc_using_texture();
#endif
  string_stream << "}";
  VLOG(1) << string_stream.str();
  if (device_client) {
    device_client->OnLog(string_stream.str());
  }
#endif

  // For browser tests, to create a fake desktop capturer.
  if (source.id == DesktopMediaID::kFakeId) {
    if (device_client) {
      device_client->OnLog(
          "DesktopCaptureDevice::Create creates FakeDesktopCapturer");
    }
    capturer = std::make_unique<webrtc::FakeDesktopCapturer>();
    result.reset(new DesktopCaptureDevice(std::move(capturer), source.type));
    return result;
  }

  switch (source.type) {
    case DesktopMediaID::TYPE_SCREEN: {
      std::unique_ptr<webrtc::DesktopCapturer> screen_capturer(
          desktop_capture::CreateScreenCapturer(options,
                                                /*for_snapshot=*/false));
      if (screen_capturer && screen_capturer->SelectSource(source.id)) {
        capturer = std::make_unique<webrtc::DesktopAndCursorComposer>(
            std::move(screen_capturer), options);
        IncrementDesktopCaptureCounter(SCREEN_CAPTURER_CREATED);
        IncrementDesktopCaptureCounter(
            source.audio_share ? SCREEN_CAPTURER_CREATED_WITH_AUDIO
                               : SCREEN_CAPTURER_CREATED_WITHOUT_AUDIO);
      } else if (device_client) {
        device_client->OnLog(
            "DesktopCaptureDevice::Create fails because either screen_capturer "
            "is null or screen_capturer->SelectSource(source.id) is false");
      }
      break;
    }

    case DesktopMediaID::TYPE_WINDOW: {
      std::unique_ptr<webrtc::DesktopCapturer> window_capturer =
          desktop_capture::CreateWindowCapturer(options);
      if (window_capturer && window_capturer->SelectSource(source.id)) {
        capturer = std::make_unique<webrtc::DesktopAndCursorComposer>(
            std::move(window_capturer), options);
        IncrementDesktopCaptureCounter(WINDOW_CAPTURER_CREATED);
      } else if (device_client) {
        device_client->OnLog(
            "DesktopCaptureDevice::Create fails because either window_capturer "
            "is null or window_capturer->SelectSource(source.id) is false");
      }
      break;
    }

    default: {
      NOTREACHED();
    }
  }

  if (capturer)
    result.reset(new DesktopCaptureDevice(std::move(capturer), source.type));

#if defined(RTC_ENABLE_WIN_WGC)
  // Pass the LUID to Core so it can detect adapter changes during capture.
  if (result) {
    auto luid = options.d3d_device_luid();
    static_cast<DesktopCaptureDevice*>(result.get())
        ->core_->SetGpuLuid({luid.LowPart, luid.HighPart});
  }
#endif

  return result;
}

DesktopCaptureDevice::~DesktopCaptureDevice() {
  // There is an edge case that `StopAndDeAllocate()` is not called before
  // destruction, which might happen during shutdown (can't repro it though).
  // It calls `StopAndDeAllocate()` here in order to ensure `core_` is deleted
  // on the `desktopCaptureThread`.
  StopAndDeAllocate();
}

void DesktopCaptureDevice::AllocateAndStart(
    const media::VideoCaptureParams& params,
    std::unique_ptr<Client> client) {
  thread_.task_runner()->PostTask(
      FROM_HERE, base::BindOnce(&Core::AllocateAndStart, core_->GetWeakPtr(),
                                params, std::move(client)));
}

void DesktopCaptureDevice::StopAndDeAllocate() {
  if (core_) {
    // This thread should mostly be an idle observer. Stopping it should be
    // fast.
    base::ScopedAllowBaseSyncPrimitivesOutsideBlockingScope allow_thread_join;
    thread_.task_runner()->DeleteSoon(FROM_HERE, core_.release());
    thread_.Stop();
  }
}

void DesktopCaptureDevice::RequestRefreshFrame() {
  // Refresh request shall have no effect after the capturer has been stopped.
  if (!core_) {
    return;
  }
  thread_.task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(&Core::RequestRefreshFrame, core_->GetWeakPtr()));
}

void DesktopCaptureDevice::InvalidateBuffers() {
  if (!core_) {
    return;
  }
  thread_.task_runner()->PostTask(
      FROM_HERE, base::BindOnce(&Core::InvalidateBuffers, core_->GetWeakPtr()));
}

DesktopCaptureDevice::DesktopCaptureDevice(
    std::unique_ptr<webrtc::DesktopCapturer> capturer,
    DesktopMediaID::Type type)
    : thread_("desktopCaptureThread") {
  DVLOG(1) << __func__ << "(type=" << DesktopMediaTypeToString(type) << ")";

  bool zero_hertz_is_supported = true;

#if BUILDFLAG(IS_ANDROID)
  thread_.Start();
#else
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  // On Windows/OSX the thread must be a UI thread.
  base::MessagePumpType thread_type = base::MessagePumpType::UI;
#else
  base::MessagePumpType thread_type = base::MessagePumpType::DEFAULT;
#endif
  thread_.StartWithOptions(base::Thread::Options(thread_type, 0));
#endif

  core_ = std::make_unique<Core>(thread_.task_runner(), std::move(capturer),
                                 type, zero_hertz_is_supported);
}

void DesktopCaptureDevice::SetMockTimeForTesting(
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    const base::TickClock* tick_clock,
    ThreadTicksCallback thread_ticks_callback) {
  core_->SetMockTimeForTesting(  // IN-TEST
      task_runner, tick_clock, std::move(thread_ticks_callback));
}

void DesktopCaptureDevice::SetSharedImageInterfaceGetterForTesting(
    SharedImageInterfaceGetter getter) {
  thread_.task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(&Core::SetSharedImageInterfaceGetterForTesting,  // IN-TEST
                     core_->GetWeakPtr(), std::move(getter)));
}

void DesktopCaptureDevice::SetWakeLockForTesting(
    mojo::PendingRemote<device::mojom::WakeLock> wake_lock) {
  thread_.task_runner()->PostTask(
      FROM_HERE,
      base::BindOnce(&Core::SetWakeLockForTesting,  // IN-TEST
                     core_->GetWeakPtr(), std::move(wake_lock)));
}

#if BUILDFLAG(IS_WIN)
void DesktopCaptureDevice::SetGpuLuidForTesting(CHROME_LUID luid) {
  thread_.task_runner()->PostTask(
      FROM_HERE, base::BindOnce(&Core::SetGpuLuid, core_->GetWeakPtr(), luid));
}
#endif

}  // namespace content
