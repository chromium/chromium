// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/tab_picker/glic_tab_preview_provider.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/bind_post_task.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "components/tabs/public/tab_interface.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace glic {
namespace {

constexpr gfx::Size kSurfacePreviewMaxSize(640, 400);
constexpr int kSurfacePreviewJpegQuality = 80;

gfx::Size ComputePreviewCopySize(const gfx::Size& view_size) {
  if (view_size.IsEmpty()) {
    return kSurfacePreviewMaxSize;
  }
  const double scale = std::min(
      {1.0,
       static_cast<double>(kSurfacePreviewMaxSize.width()) / view_size.width(),
       static_cast<double>(kSurfacePreviewMaxSize.height()) /
           view_size.height()});
  return gfx::Size(
      std::max(1, static_cast<int>(std::round(view_size.width() * scale))),
      std::max(1, static_cast<int>(std::round(view_size.height() * scale))));
}

std::optional<mojo_base::BigBuffer> EncodeBitmapToJpeg(SkBitmap bitmap) {
  std::optional<std::vector<uint8_t>> jpeg_bytes =
      gfx::JPEGCodec::Encode(bitmap, kSurfacePreviewJpegQuality);
  if (!jpeg_bytes || jpeg_bytes->empty()) {
    return std::nullopt;
  }
  return mojo_base::BigBuffer(base::span<const uint8_t>(*jpeg_bytes));
}

}  // namespace

GlicTabPreviewProvider::GlicTabPreviewProvider() = default;
GlicTabPreviewProvider::~GlicTabPreviewProvider() = default;

void GlicTabPreviewProvider::RequestSurfaceCopy(tabs::TabInterface* tab,
                                                uint64_t request_id) {
  if (!tab || !tab->GetContents()) {
    return;
  }
  content::RenderWidgetHostView* rwhv =
      tab->GetContents()->GetRenderWidgetHostView();
  if (!rwhv || !rwhv->IsSurfaceAvailableForCopy()) {
    return;
  }
  const gfx::Size copy_size =
      ComputePreviewCopySize(rwhv->GetViewBounds().size());
  rwhv->CopyFromSurface(gfx::Rect(), copy_size, base::TimeDelta(),
                        base::BindPostTaskToCurrentDefault(base::BindOnce(
                            &GlicTabPreviewProvider::OnSurfaceCopyCompleted,
                            weak_ptr_factory_.GetWeakPtr(), request_id)));
}

void GlicTabPreviewProvider::CancelSurfaceCopy() {
  weak_ptr_factory_.InvalidateWeakPtrs();
}

void GlicTabPreviewProvider::OnSurfaceCopyCompleted(
    uint64_t request_id,
    const content::CopyFromSurfaceResult& result) {
  if (!result.has_value() || result->bitmap.drawsNothing()) {
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&EncodeBitmapToJpeg, result->bitmap),
      base::BindOnce(&GlicTabPreviewProvider::OnSurfacePreviewEncoded,
                     weak_ptr_factory_.GetWeakPtr(), request_id));
}

}  // namespace glic
