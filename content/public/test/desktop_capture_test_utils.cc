// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/test/desktop_capture_test_utils.h"

#include <memory>
#include <utility>

#include "build/build_config.h"
#include "content/browser/media/capture/screenshot_capture_request_impl.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"

#if !BUILDFLAG(IS_IOS)
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "content/public/browser/desktop_capture.h"
#include "content/public/browser/desktop_media_id.h"
#include "third_party/skia/include/core/SkColor.h"
#endif

namespace content::desktop_capture {

#if !BUILDFLAG(IS_IOS)
namespace {

// Edge length, in pixels, of the bitmap that a fake session captures when the
// test has not scripted a result for it.
constexpr int kDefaultCaptureResultSize = 10;

SkBitmap CreateDefaultCaptureResult() {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(kDefaultCaptureResultSize, kDefaultCaptureResultSize,
                        /*isOpaque=*/true);
  bitmap.eraseColor(SK_ColorWHITE);
  return bitmap;
}

// A capture request that completes asynchronously with a fixed bitmap, unless
// it is destroyed first.
class FakeScreenshotCaptureRequest : public ScreenshotCaptureRequest {
 public:
  FakeScreenshotCaptureRequest(
      const SkBitmap& bitmap,
      base::OnceCallback<void(const SkBitmap&)> callback)
      : callback_(std::move(callback)) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&FakeScreenshotCaptureRequest::Complete,
                                  weak_ptr_factory_.GetWeakPtr(), bitmap));
  }
  ~FakeScreenshotCaptureRequest() override = default;

 private:
  void Complete(const SkBitmap& bitmap) { std::move(callback_).Run(bitmap); }

  base::OnceCallback<void(const SkBitmap&)> callback_;
  base::WeakPtrFactory<FakeScreenshotCaptureRequest> weak_ptr_factory_{this};
};

}  // namespace
#endif  // !BUILDFLAG(IS_IOS)

ScopedDesktopCapturerForTesting::ScopedDesktopCapturerForTesting(
    std::unique_ptr<webrtc::DesktopCapturer> capturer) {
  SetDesktopCapturerForTesting(std::move(capturer));
}

ScopedDesktopCapturerForTesting::~ScopedDesktopCapturerForTesting() {
  SetDesktopCapturerForTesting(nullptr);
}

#if BUILDFLAG(IS_MAC)
ScopedNativePickerForTesting::ScopedNativePickerForTesting(
    Action action,
    DesktopMediaID::Id session_id,
    webrtc::DesktopCapturer::Source source) {
  SetOpenNativeScreenCapturePickerCallbackForTesting(base::BindRepeating(
      [](Action action, DesktopMediaID::Id session_id,
         webrtc::DesktopCapturer::Source source,
         content::DesktopMediaID::Type /*type*/,
         base::OnceCallback<void(content::DesktopMediaID::Id)> created_cb,
         base::OnceCallback<void(webrtc::DesktopCapturer::Source)> picker_cb,
         base::OnceCallback<void()> cancel_cb,
         base::OnceCallback<void()> error_cb) {
        if (action == Action::kError) {
          std::move(error_cb).Run();
          return;
        }
        std::move(created_cb).Run(session_id);
        if (action == Action::kSelectSource) {
          std::move(picker_cb).Run(source);
        } else {
          std::move(cancel_cb).Run();
        }
      },
      action, session_id, std::move(source)));
}

ScopedNativePickerForTesting::~ScopedNativePickerForTesting() {
  SetOpenNativeScreenCapturePickerCallbackForTesting(base::NullCallback());
}
#endif

#if !BUILDFLAG(IS_IOS)
// A fake session that reports its destruction to the factory that created it
// and takes its screenshot results from that factory, for as long as the
// factory is alive.
class ScopedRetainedNativeScreenCaptureSessionFactoryForTesting::FakeSession
    : public RetainedNativeScreenCaptureSession {
 public:
  FakeSession(
      base::WeakPtr<ScopedRetainedNativeScreenCaptureSessionFactoryForTesting>
          factory,
      DesktopMediaID::Id session_id)
      : factory_(std::move(factory)), session_id_(session_id) {}

  ~FakeSession() override {
    if (factory_) {
      factory_->OnSessionReleased(session_id_);
    }
  }

  // RetainedNativeScreenCaptureSession:
  std::unique_ptr<ScreenshotCaptureRequest> CaptureScreenshot(
      base::OnceCallback<void(const SkBitmap&)> callback) override {
    if (factory_ && factory_->CaptureStartFails(session_id_)) {
      return nullptr;
    }
    // A session that has outlived its factory can no longer be captured.
    return std::make_unique<FakeScreenshotCaptureRequest>(
        factory_ ? factory_->GetCaptureResult(session_id_) : SkBitmap(),
        std::move(callback));
  }

 private:
  const base::WeakPtr<ScopedRetainedNativeScreenCaptureSessionFactoryForTesting>
      factory_;
  const DesktopMediaID::Id session_id_;
};

ScopedRetainedNativeScreenCaptureSessionFactoryForTesting::
    ScopedRetainedNativeScreenCaptureSessionFactoryForTesting() {
  // Unretained is safe because the destructor removes the callback.
  SetRetainNativeScreenCaptureSessionCallbackForTesting(base::BindRepeating(
      &ScopedRetainedNativeScreenCaptureSessionFactoryForTesting::Retain,
      base::Unretained(this)));
}

ScopedRetainedNativeScreenCaptureSessionFactoryForTesting::
    ~ScopedRetainedNativeScreenCaptureSessionFactoryForTesting() {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  SetRetainNativeScreenCaptureSessionCallbackForTesting(base::NullCallback());
}

void ScopedRetainedNativeScreenCaptureSessionFactoryForTesting::
    SetCaptureResult(DesktopMediaID::Id session_id, const SkBitmap& bitmap) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  capture_results_[session_id] = bitmap;
}

void ScopedRetainedNativeScreenCaptureSessionFactoryForTesting::
    SetCaptureStartFails(DesktopMediaID::Id session_id, bool fails) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  if (fails) {
    failed_capture_start_session_ids_.insert(session_id);
  } else {
    failed_capture_start_session_ids_.erase(session_id);
  }
}

std::unique_ptr<RetainedNativeScreenCaptureSession>
ScopedRetainedNativeScreenCaptureSessionFactoryForTesting::Retain(
    DesktopMediaID source,
    base::TimeDelta idle_timeout) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  retain_calls_.push_back({source, idle_timeout});
  if (!retention_available_ || active_session_ids_.contains(source.id)) {
    return nullptr;
  }
  active_session_ids_.insert(source.id);
  return std::make_unique<FakeSession>(weak_ptr_factory_.GetWeakPtr(),
                                       source.id);
}

void ScopedRetainedNativeScreenCaptureSessionFactoryForTesting::
    OnSessionReleased(DesktopMediaID::Id session_id) {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  active_session_ids_.erase(session_id);
  released_session_ids_.push_back(session_id);
}

bool ScopedRetainedNativeScreenCaptureSessionFactoryForTesting::
    CaptureStartFails(DesktopMediaID::Id session_id) const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  return failed_capture_start_session_ids_.contains(session_id);
}

SkBitmap
ScopedRetainedNativeScreenCaptureSessionFactoryForTesting::GetCaptureResult(
    DesktopMediaID::Id session_id) const {
  DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
  auto it = capture_results_.find(session_id);
  return it != capture_results_.end() ? it->second
                                      : CreateDefaultCaptureResult();
}
#endif  // !BUILDFLAG(IS_IOS)

}  // namespace content::desktop_capture
