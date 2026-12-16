// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/glic/tab_picker/glic_tab_preview_provider.h"
#include "chrome/browser/ui/thumbnails/thumbnail_image.h"
#include "chrome/browser/ui/thumbnails/thumbnail_tab_helper.h"
#include "components/tabs/public/tab_interface.h"
#include "mojo/public/cpp/base/big_buffer.h"

namespace glic {
namespace {

class GlicTabPreviewProviderImpl final : public GlicTabPreviewProvider {
 public:
  GlicTabPreviewProviderImpl() = default;
  ~GlicTabPreviewProviderImpl() override { Cancel(); }

  void RequestPreview(tabs::TabInterface* tab,
                      PreviewCallback callback) override {
    Cancel();
    if (!tab) {
      return;
    }

    const uint64_t request_id = ++request_id_;
    callback_ = std::move(callback);
    has_delivered_preview_ = false;

    ThumbnailTabHelper* helper = ThumbnailTabHelper::From(tab);
    const bool has_thumbnail_helper = helper && helper->thumbnail();
    if (has_thumbnail_helper) {
      scoped_refptr<ThumbnailImage> thumbnail = helper->thumbnail();
      thumbnail_subscription_ = thumbnail->Subscribe();
      thumbnail_subscription_->SetCompressedImageCallback(base::BindRepeating(
          &GlicTabPreviewProviderImpl::OnCompressedThumbnailData,
          weak_ptr_factory_.GetWeakPtr(), request_id));
      thumbnail->RequestCompressedThumbnailData();
    }

    if (!has_delivered_preview_) {
      // When `ThumbnailTabHelper` is present, it already manages background
      // tab capture via `ThumbnailScheduler`; only do an immediate surface copy
      // if a surface is already available. Wake hidden tabs on demand only when
      // `ThumbnailTabHelper` is absent (e.g. macOS default).
      RequestSurfaceCopy(tab, request_id,
                         has_thumbnail_helper
                             ? SurfaceCopyMode::kImmediateOnly
                             : SurfaceCopyMode::kWakeHiddenTabIfNeeded);
    }
  }

  void Cancel() override {
    ++request_id_;
    has_delivered_preview_ = false;
    callback_.Reset();
    thumbnail_subscription_.reset();
    weak_ptr_factory_.InvalidateWeakPtrs();
    CancelSurfaceCopy();
  }

 private:
  void OnCompressedThumbnailData(uint64_t request_id,
                                 ThumbnailImage::CompressedThumbnailData data) {
    if (request_id != request_id_ || !callback_) {
      return;
    }
    if (!data || data->data.empty()) {
      callback_.Run(std::nullopt);
      return;
    }
    has_delivered_preview_ = true;
    CancelSurfaceCopy();
    callback_.Run(mojo_base::BigBuffer(base::span<const uint8_t>(data->data)));
  }

  void OnSurfacePreviewEncoded(
      uint64_t request_id,
      std::optional<mojo_base::BigBuffer> jpeg_data) override {
    if (request_id != request_id_ || has_delivered_preview_ || !jpeg_data ||
        jpeg_data->size() == 0 || !callback_) {
      return;
    }
    has_delivered_preview_ = true;
    callback_.Run(std::move(jpeg_data));
  }

  uint64_t request_id_ = 0;
  bool has_delivered_preview_ = false;
  PreviewCallback callback_;
  std::unique_ptr<ThumbnailImage::Subscription> thumbnail_subscription_;
  base::WeakPtrFactory<GlicTabPreviewProviderImpl> weak_ptr_factory_{this};
};

}  // namespace

// static
std::unique_ptr<GlicTabPreviewProvider> GlicTabPreviewProvider::Create() {
  return std::make_unique<GlicTabPreviewProviderImpl>();
}

}  // namespace glic
