// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_TAB_PICKER_GLIC_TAB_PREVIEW_PROVIDER_H_
#define CHROME_BROWSER_GLIC_TAB_PICKER_GLIC_TAB_PREVIEW_PROVIDER_H_

#include <cstdint>
#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "content/public/browser/render_widget_host_view.h"
#include "mojo/public/cpp/base/big_buffer.h"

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
  GlicTabPreviewProvider();

  // Captures a scaled copy of `tab`'s active surface (if available) and encodes
  // it to JPEG bytes off the UI thread, calling `OnSurfacePreviewEncoded` on
  // the UI thread if `request_id` is still active.
  void RequestSurfaceCopy(tabs::TabInterface* tab, uint64_t request_id);

  // Invalidates any in-flight surface copy / encoding callbacks.
  void CancelSurfaceCopy();

  virtual void OnSurfacePreviewEncoded(
      uint64_t request_id,
      std::optional<mojo_base::BigBuffer> jpeg_data) = 0;

 private:
  void OnSurfaceCopyCompleted(uint64_t request_id,
                              const content::CopyFromSurfaceResult& result);

  base::WeakPtrFactory<GlicTabPreviewProvider> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_TAB_PICKER_GLIC_TAB_PREVIEW_PROVIDER_H_
