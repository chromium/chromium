// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/tab_picker/glic_tab_preview_provider.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "components/tabs/public/tab_interface.h"
#include "mojo/public/cpp/base/big_buffer.h"

namespace glic {
namespace {

class GlicTabPreviewProviderAndroid final : public GlicTabPreviewProvider {
 public:
  GlicTabPreviewProviderAndroid() = default;
  ~GlicTabPreviewProviderAndroid() override { Cancel(); }

  void RequestPreview(tabs::TabInterface* tab,
                      PreviewCallback callback) override {
    Cancel();
    if (!tab) {
      return;
    }
    const uint64_t request_id = ++request_id_;
    callback_ = std::move(callback);
    RequestSurfaceCopy(tab, request_id, SurfaceCopyMode::kImmediateOnly);
  }

  void Cancel() override {
    ++request_id_;
    callback_.Reset();
    CancelSurfaceCopy();
  }

 private:
  void OnSurfacePreviewEncoded(
      uint64_t request_id,
      std::optional<mojo_base::BigBuffer> jpeg_data) override {
    if (request_id != request_id_ || !jpeg_data || jpeg_data->size() == 0 ||
        !callback_) {
      return;
    }
    callback_.Run(std::move(jpeg_data));
  }

  uint64_t request_id_ = 0;
  PreviewCallback callback_;
};

}  // namespace

// static
std::unique_ptr<GlicTabPreviewProvider> GlicTabPreviewProvider::Create() {
  return std::make_unique<GlicTabPreviewProviderAndroid>();
}

}  // namespace glic
