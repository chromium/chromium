// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_TAB_PICKER_GLIC_TAB_PREVIEW_PROVIDER_H_
#define CHROME_BROWSER_GLIC_TAB_PICKER_GLIC_TAB_PREVIEW_PROVIDER_H_

#include <cstdint>
#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "content/public/browser/render_widget_host_view.h"
#include "mojo/public/cpp/base/big_buffer.h"

namespace content {
class WebContents;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace glic {

// Platform-abstracted live/cached tab preview provider for
// chrome://glic-tab-picker/.
class GlicTabPreviewProvider {
 public:
  // Invoked on the UI thread with raw JPEG bytes whenever a preview image is
  // available, or `std::nullopt` when the preview should be cleared.
  using PreviewCallback =
      base::RepeatingCallback<void(std::optional<mojo_base::BigBuffer>)>;

  static std::unique_ptr<GlicTabPreviewProvider> Create();

  GlicTabPreviewProvider(const GlicTabPreviewProvider&) = delete;
  GlicTabPreviewProvider& operator=(const GlicTabPreviewProvider&) = delete;
  virtual ~GlicTabPreviewProvider();

  // Starts delivering preview updates for `tab`, cancelling any prior request.
  virtual void RequestPreview(tabs::TabInterface* tab,
                              PreviewCallback callback) = 0;

  // Cancels any pending or active preview request.
  virtual void Cancel() = 0;

 protected:
  enum class SurfaceCopyMode {
    // Only copies when a visible or saved compositor surface is already
    // available (no hidden-tab wake or retry loop).
    kImmediateOnly,
    // For non-visible tabs without a saved compositor frame, debounces briefly
    // before acquiring a bounded hidden-capture keepalive and retrying until a
    // frame is produced or the capture deadline expires.
    kWakeHiddenTabIfNeeded,
  };

  GlicTabPreviewProvider();

  // Captures a scaled copy of `tab`'s surface and encodes it to JPEG bytes off
  // the UI thread, calling `OnSurfacePreviewEncoded` on the UI thread if
  // `request_id` is still active.
  void RequestSurfaceCopy(tabs::TabInterface* tab,
                          uint64_t request_id,
                          SurfaceCopyMode mode);

  // Invalidates any in-flight surface copy / debounce / retry / encoding
  // callbacks and releases any background-capture keepalive.
  void CancelSurfaceCopy();

  virtual void OnSurfacePreviewEncoded(
      uint64_t request_id,
      std::optional<mojo_base::BigBuffer> jpeg_data) = 0;

 private:
  void StartWokenSurfaceCopy(base::WeakPtr<content::WebContents> contents,
                             uint64_t request_id);
  void AttemptWokenSurfaceCopy(base::WeakPtr<content::WebContents> contents,
                               uint64_t request_id);
  void TryScheduleWokenSurfaceCopyRetry(
      base::WeakPtr<content::WebContents> contents,
      uint64_t request_id);
  void OnSurfaceCopyCompleted(base::WeakPtr<content::WebContents> contents,
                              uint64_t request_id,
                              SurfaceCopyMode mode,
                              const content::CopyFromSurfaceResult& result);

  base::ScopedClosureRunner surface_copy_keepalive_;
  base::OneShotTimer surface_copy_deadline_timer_;
  base::OneShotTimer surface_copy_retry_timer_;
  base::WeakPtrFactory<GlicTabPreviewProvider> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_TAB_PICKER_GLIC_TAB_PREVIEW_PROVIDER_H_
