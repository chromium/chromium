// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/media/capture/screenshot_capture_request_impl.h"

#include <optional>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/threading/thread_checker.h"
#include "build/build_config.h"
#include "content/public/browser/browser_thread.h"
#include "third_party/libyuv/include/libyuv.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColorType.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capture_options.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"

#if BUILDFLAG(IS_MAC)
#include "base/feature_list.h"
#include "base/mac/mac_util.h"
#include "content/browser/media/capture/native_screen_capture_picker_mac.h"
#include "media/base/media_switches.h"
#endif

namespace content::desktop_capture {

namespace {

#if BUILDFLAG(IS_MAC)
// Minimum macOS version supporting native picker session caching. Keep in sync
// with `MaybeCreateNativeScreenCapturePicker()` in
// `content/browser/media/capture/native_screen_capture_picker.cc` and
// `ShouldUseSCContentSharingPicker()` in
// `chrome/browser/media/webrtc/desktop_media_picker_utils.cc`.
constexpr int kMinMacOSVersionForSessionCache = 26'04'00;

constinit std::optional<int> g_macos_version_override;

int GetMacOSVersionForSessionCache() {
  return g_macos_version_override.has_value() ? *g_macos_version_override
                                              : base::mac::MacOSVersion();
}
#endif  // BUILDFLAG(IS_MAC)

class ScreenshotCaptureRequestImpl : public ScreenshotCaptureRequest {
 public:
  ScreenshotCaptureRequestImpl(
      std::unique_ptr<webrtc::DesktopCapturer> capturer,
      base::OnceCallback<void(const SkBitmap&)> callback) {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
    worker_ = base::MakeRefCounted<CaptureWorker>(std::move(capturer),
                                                  std::move(callback));
    worker_->Start();
  }

  ~ScreenshotCaptureRequestImpl() override {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
    worker_->Cancel();
  }

 private:
  class CaptureWorker : public base::RefCountedThreadSafe<CaptureWorker>,
                        public webrtc::DesktopCapturer::Callback {
   public:
    CaptureWorker(std::unique_ptr<webrtc::DesktopCapturer> capturer,
                  base::OnceCallback<void(const SkBitmap&)> callback)
        : capturer_(std::move(capturer)),
          callback_(std::move(callback)),
          caller_task_runner_(
              base::SingleThreadTaskRunner::GetCurrentDefault()),
          // WebRTC desktop capturers (e.g. `ScreenCapturerMac`) enforce OS
          // thread affinity across `Start()`, `CaptureFrame()`, and
          // destruction, so all capturer operations must run on a single
          // thread rather than an arbitrary thread-pool sequence.
          capturer_task_runner_(base::ThreadPool::CreateSingleThreadTaskRunner(
              {base::MayBlock(), base::TaskPriority::USER_VISIBLE})) {}

    void Start() {
      capturer_task_runner_->PostTask(
          FROM_HERE,
          base::BindOnce(&CaptureWorker::StartAndCaptureOnBackgroundThread,
                         base::RetainedRef(this)));
    }

    void Cancel() {
      callback_.Reset();
      capturer_task_runner_->PostTask(
          FROM_HERE, base::BindOnce(&CaptureWorker::StopOnBackgroundThread,
                                    base::RetainedRef(this)));
    }

    // webrtc::DesktopCapturer::Callback (called on background thread):
    void OnCaptureResult(webrtc::DesktopCapturer::Result result,
                         std::unique_ptr<webrtc::DesktopFrame> frame) override {
      CHECK(capturer_task_runner_->BelongsToCurrentThread(),
            base::NotFatalUntil::M160);
      SkBitmap bitmap;
      if (result == webrtc::DesktopCapturer::Result::SUCCESS && frame) {
        bitmap.allocN32Pixels(frame->size().width(), frame->size().height());
        uint8_t* pixels_data = reinterpret_cast<uint8_t*>(bitmap.getPixels());
        if constexpr (kN32_SkColorType == kBGRA_8888_SkColorType) {
          libyuv::ARGBCopy(frame->data(), frame->stride(), pixels_data,
                           bitmap.rowBytes(), frame->size().width(),
                           frame->size().height());
        } else {
          libyuv::ABGRToARGB(frame->data(), frame->stride(), pixels_data,
                             bitmap.rowBytes(), frame->size().width(),
                             frame->size().height());
        }
      }

      caller_task_runner_->PostTask(
          FROM_HERE,
          base::BindOnce(&CaptureWorker::RunCallbackOnCallerThread,
                         base::RetainedRef(this), std::move(bitmap)));
    }

   private:
    friend class base::RefCountedThreadSafe<CaptureWorker>;
    ~CaptureWorker() override = default;

    void StartAndCaptureOnBackgroundThread() {
      CHECK(capturer_task_runner_->BelongsToCurrentThread(),
            base::NotFatalUntil::M160);
      if (!capturer_) {
        caller_task_runner_->PostTask(
            FROM_HERE, base::BindOnce(&CaptureWorker::RunCallbackOnCallerThread,
                                      base::RetainedRef(this), SkBitmap()));
        return;
      }
      capturer_->Start(this);
      capturer_->CaptureFrame();
    }

    void StopOnBackgroundThread() {
      CHECK(capturer_task_runner_->BelongsToCurrentThread(),
            base::NotFatalUntil::M160);
      capturer_.reset();
    }

    void RunCallbackOnCallerThread(SkBitmap bitmap) {
      CHECK(caller_task_runner_->BelongsToCurrentThread(),
            base::NotFatalUntil::M160);
      if (callback_) {
        std::move(callback_).Run(bitmap);
      }
    }

    std::unique_ptr<webrtc::DesktopCapturer> capturer_;
    base::OnceCallback<void(const SkBitmap&)> callback_;

    scoped_refptr<base::SingleThreadTaskRunner> caller_task_runner_;
    scoped_refptr<base::SingleThreadTaskRunner> capturer_task_runner_;
  };

  THREAD_CHECKER(thread_checker_);
  scoped_refptr<CaptureWorker> worker_;
};

std::unique_ptr<webrtc::DesktopCapturer>& GetInjectedDesktopCapturer() {
  static base::NoDestructor<std::unique_ptr<webrtc::DesktopCapturer>> capturer;
  return *capturer;
}

RetainNativeScreenCaptureSessionCallbackForTesting&
GetRetainSessionTestingCallback() {
  static base::NoDestructor<RetainNativeScreenCaptureSessionCallbackForTesting>
      callback;
  return *callback;
}

}  // namespace

void SetDesktopCapturerForTesting(  // IN-TEST
    std::unique_ptr<webrtc::DesktopCapturer> capturer) {
  GetInjectedDesktopCapturer() = std::move(capturer);
}

void SetRetainNativeScreenCaptureSessionCallbackForTesting(  // IN-TEST
    RetainNativeScreenCaptureSessionCallbackForTesting callback) {
  // Tests using `RenderViewHostTestHarness` shut down the task environment in
  // `TearDown()`, before destroying scoped test helper members, so clearing
  // this callback from a destructor can run after `BrowserThread::UI` is gone.
  if (BrowserThread::IsThreadInitialized(BrowserThread::UI)) {
    CHECK_CURRENTLY_ON(BrowserThread::UI);
  }
  auto& current = GetRetainSessionTestingCallback();
  CHECK(!callback || !current);
  current = std::move(callback);
}

#if BUILDFLAG(IS_MAC)
ScopedMacOSVersionOverrideForTesting::ScopedMacOSVersionOverrideForTesting(
    std::optional<int> macos_version)
    : previous_version_(
          std::exchange(g_macos_version_override, macos_version)) {
  if (BrowserThread::IsThreadInitialized(BrowserThread::UI)) {
    CHECK_CURRENTLY_ON(BrowserThread::UI);
  }
}

ScopedMacOSVersionOverrideForTesting::~ScopedMacOSVersionOverrideForTesting() {
  if (BrowserThread::IsThreadInitialized(BrowserThread::UI)) {
    CHECK_CURRENTLY_ON(BrowserThread::UI);
  }
  g_macos_version_override = previous_version_;
}
#endif  // BUILDFLAG(IS_MAC)

std::unique_ptr<ScreenshotCaptureRequest> CreateScreenshotCaptureRequest(
    DesktopMediaID source,
    base::OnceCallback<void(const ::SkBitmap&)> callback) {
  std::unique_ptr<webrtc::DesktopCapturer> capturer =
      std::exchange(GetInjectedDesktopCapturer(), nullptr);

#if BUILDFLAG(IS_MAC)
  // Check for native picker sessions in production. An injected test capturer
  // takes precedence so tests can mock frame capture without OS dependencies.
  if (!capturer &&
      source.id_type == DesktopMediaID::IdType::kNativePickerSession) {
    return CaptureScreenshotFromMacNativePicker(source.id, std::move(callback));
  }
#endif

  if (!capturer) {
    auto options = CreateDesktopCaptureOptions();
    if (source.type == content::DesktopMediaID::TYPE_SCREEN) {
      capturer = CreateScreenCapturer(options, /*for_snapshot=*/true);
    } else if (source.type == content::DesktopMediaID::TYPE_WINDOW) {
      capturer = CreateWindowCapturer(options);
    }
  }

  if (!capturer || !capturer->SelectSource(source.id)) {
    return nullptr;
  }

  return std::make_unique<ScreenshotCaptureRequestImpl>(std::move(capturer),
                                                        std::move(callback));
}

std::unique_ptr<RetainedNativeScreenCaptureSession>
CreateRetainedNativeScreenCaptureSession(DesktopMediaID source,
                                         base::TimeDelta idle_timeout) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  // Reject infinite timeouts upfront; finite upper bounds on `idle_timeout` are
  // enforced by the platform backend (e.g.
  // `media::kMacNativeScreenCapturePickerSessionCacheMaxIdleTimeout` on
  // macOS).
  if (source.id_type != DesktopMediaID::IdType::kNativePickerSession ||
      source.is_null() || source.id == DesktopMediaID::kNullId ||
      !idle_timeout.is_positive() || idle_timeout.is_max()) {
    return nullptr;
  }
  if (const auto& testing_callback = GetRetainSessionTestingCallback()) {
    return testing_callback.Run(source, idle_timeout);
  }
#if BUILDFLAG(IS_MAC)
  // Window sessions are never cached; only screen sessions on macOS 26.4+ can
  // be retained.
  if (source.type != DesktopMediaID::TYPE_SCREEN ||
      GetMacOSVersionForSessionCache() < kMinMacOSVersionForSessionCache ||
      !base::FeatureList::IsEnabled(
          media::kMacNativeScreenCapturePickerSessionCache)) {
    return nullptr;
  }
  return CreateMacRetainedNativeScreenCaptureSession(source.id, idle_timeout);
#else
  return nullptr;
#endif
}

}  // namespace content::desktop_capture
