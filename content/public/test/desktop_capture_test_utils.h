// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_TEST_DESKTOP_CAPTURE_TEST_UTILS_H_
#define CONTENT_PUBLIC_TEST_DESKTOP_CAPTURE_TEST_UTILS_H_

#include <memory>

#include "build/build_config.h"
#include "content/public/browser/desktop_media_id.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"

#if !BUILDFLAG(IS_IOS)
#include <map>
#include <set>
#include <vector>

#include "base/memory/weak_ptr.h"
#include "base/threading/thread_checker.h"
#include "base/time/time.h"
#include "third_party/skia/include/core/SkBitmap.h"
#endif

namespace webrtc {
class DesktopCapturer;
}

namespace content::desktop_capture {

#if !BUILDFLAG(IS_IOS)
class RetainedNativeScreenCaptureSession;
#endif

// Scoped desktop capturer override for testing to prevent leaks across tests.
class ScopedDesktopCapturerForTesting {
 public:
  explicit ScopedDesktopCapturerForTesting(
      std::unique_ptr<webrtc::DesktopCapturer> capturer);
  ~ScopedDesktopCapturerForTesting();

  ScopedDesktopCapturerForTesting(const ScopedDesktopCapturerForTesting&) =
      delete;
  ScopedDesktopCapturerForTesting& operator=(
      const ScopedDesktopCapturerForTesting&) = delete;
};

#if BUILDFLAG(IS_MAC)
// Scoped native screen capture picker override for testing.
class ScopedNativePickerForTesting {
 public:
  enum class Action { kSelectSource, kCancel, kError };

  explicit ScopedNativePickerForTesting(
      Action action,
      DesktopMediaID::Id session_id = 1,
      webrtc::DesktopCapturer::Source source = {42, "Mock Native Window"});
  ~ScopedNativePickerForTesting();

  ScopedNativePickerForTesting(const ScopedNativePickerForTesting&) = delete;
  ScopedNativePickerForTesting& operator=(const ScopedNativePickerForTesting&) =
      delete;
};
#endif

#if !BUILDFLAG(IS_IOS)
// Scoped override of RetainNativeScreenCaptureSession() for testing.
//
// While an instance is alive, RetainNativeScreenCaptureSession() hands out
// fake sessions whose screenshots complete asynchronously with bitmaps that the
// test scripts (or fail synchronously by returning nullptr), and the instance
// records which sessions were retained and released. Duplicate retain calls for
// a session that is already active return nullptr.
//
// Must be created, used, and destroyed on the UI thread, and only one instance
// may be alive at a time.
class ScopedRetainedNativeScreenCaptureSessionFactoryForTesting {
 public:
  // The arguments of one RetainNativeScreenCaptureSession() call.
  struct RetainCall {
    DesktopMediaID source;
    base::TimeDelta idle_timeout;
  };

  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting();
  ~ScopedRetainedNativeScreenCaptureSessionFactoryForTesting();

  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting(
      const ScopedRetainedNativeScreenCaptureSessionFactoryForTesting&) =
      delete;
  ScopedRetainedNativeScreenCaptureSessionFactoryForTesting& operator=(
      const ScopedRetainedNativeScreenCaptureSessionFactoryForTesting&) =
      delete;

  // Sets whether RetainNativeScreenCaptureSession() returns a fake session,
  // which is the default, or nullptr. Calls are recorded either way.
  void set_retention_available(bool available) {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
    retention_available_ = available;
  }

  // Sets the bitmap that later screenshots of the session `session_id`
  // complete with. An empty bitmap simulates a session that can no longer be
  // captured.
  //
  // Without a scripted result, screenshots complete with a small non-empty
  // bitmap.
  void SetCaptureResult(DesktopMediaID::Id session_id, const SkBitmap& bitmap);

  // Sets whether later `CaptureScreenshot()` calls on the session `session_id`
  // fail synchronously by returning nullptr without invoking the callback.
  void SetCaptureStartFails(DesktopMediaID::Id session_id, bool fails);

  // All RetainNativeScreenCaptureSession() calls that reached this factory so
  // far, in order (excluding calls rejected upfront for invalid arguments).
  const std::vector<RetainCall>& retain_calls() const {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
    return retain_calls_;
  }

  // The ids of the fake sessions that have been destroyed so far, in order.
  const std::vector<DesktopMediaID::Id>& released_session_ids() const {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
    return released_session_ids_;
  }

 private:
  class FakeSession;

  std::unique_ptr<RetainedNativeScreenCaptureSession> Retain(
      DesktopMediaID source,
      base::TimeDelta idle_timeout);

  // Records that the fake session for `session_id` was destroyed.
  void OnSessionReleased(DesktopMediaID::Id session_id);

  // Returns whether `CaptureScreenshot()` for `session_id` should return
  // nullptr immediately instead of starting a capture.
  bool CaptureStartFails(DesktopMediaID::Id session_id) const;

  // Returns the bitmap that a screenshot of `session_id` completes with.
  SkBitmap GetCaptureResult(DesktopMediaID::Id session_id) const;

  bool retention_available_ = true;
  std::map<DesktopMediaID::Id, SkBitmap> capture_results_;
  std::set<DesktopMediaID::Id> active_session_ids_;
  std::set<DesktopMediaID::Id> failed_capture_start_session_ids_;
  std::vector<RetainCall> retain_calls_;
  std::vector<DesktopMediaID::Id> released_session_ids_;
  THREAD_CHECKER(thread_checker_);
  base::WeakPtrFactory<
      ScopedRetainedNativeScreenCaptureSessionFactoryForTesting>
      weak_ptr_factory_{this};
};
#endif  // !BUILDFLAG(IS_IOS)

}  // namespace content::desktop_capture

#endif  // CONTENT_PUBLIC_TEST_DESKTOP_CAPTURE_TEST_UTILS_H_
