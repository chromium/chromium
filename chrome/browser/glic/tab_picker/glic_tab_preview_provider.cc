// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/tab_picker/glic_tab_preview_provider.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/task/bind_post_task.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "components/tabs/public/tab_interface.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/visibility.h"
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
constexpr base::TimeDelta kHiddenTabWakeDebounceDelay = base::Milliseconds(150);
constexpr base::TimeDelta kSurfaceCopyRetryDelay = base::Milliseconds(50);
// Shorter timeout for immediate copies of visible tabs or saved compositor
// frames so a stalled copy fails over quickly to the woken-tab path (or drops
// cleanly in `kImmediateOnly` mode).
constexpr base::TimeDelta kImmediateSurfaceCopyTimeout = base::Seconds(1);
// Hard wall-clock deadline for a woken background tab to produce a frame so
// `surface_copy_keepalive_` is never held indefinitely (including for frozen
// pages, which `stay_hidden=true` intentionally does not unfreeze).
constexpr base::TimeDelta kSurfaceCopyTimeout = base::Seconds(5);

bool CanCaptureSurface(content::WebContents* contents) {
  // Exclude discarded, crashed, and unloaded (`NeedsReload()`) tabs so
  // hovering in the picker never triggers background network reloads.
  return contents && !contents->IsBeingDestroyed() &&
         !contents->WasDiscarded() && !contents->IsCrashed() &&
         !contents->GetController().NeedsReload();
}

bool HasImmediatelyCopyableSurface(content::WebContents* contents,
                                   content::RenderWidgetHostView* rwhv) {
  if (!rwhv || !rwhv->IsSurfaceAvailableForCopy()) {
    return false;
  }
  return contents->GetVisibility() == content::Visibility::VISIBLE ||
         rwhv->HasSavedCompositorFrame();
}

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
                                                uint64_t request_id,
                                                SurfaceCopyMode mode) {
  CancelSurfaceCopy();
  if (!tab) {
    return;
  }
  content::WebContents* contents = tab->GetContents();
  if (!CanCaptureSurface(contents)) {
    return;
  }

  content::RenderWidgetHostView* rwhv = contents->GetRenderWidgetHostView();
  if (HasImmediatelyCopyableSurface(contents, rwhv)) {
    const gfx::Size copy_size =
        ComputePreviewCopySize(rwhv->GetViewBounds().size());
    rwhv->CopyFromSurface(gfx::Rect(), copy_size, kImmediateSurfaceCopyTimeout,
                          base::BindPostTaskToCurrentDefault(base::BindOnce(
                              &GlicTabPreviewProvider::OnSurfaceCopyCompleted,
                              weak_ptr_factory_.GetWeakPtr(),
                              contents->GetWeakPtr(), request_id, mode)));
    return;
  }

  if (mode == SurfaceCopyMode::kImmediateOnly) {
    return;
  }

  // Debounce before waking hidden tabs without a saved frame so rapid hover
  // sweeps, search typing, or arrow-key navigation do not wake transient tabs.
  surface_copy_retry_timer_.Start(
      FROM_HERE, kHiddenTabWakeDebounceDelay,
      base::BindOnce(&GlicTabPreviewProvider::StartWokenSurfaceCopy,
                     weak_ptr_factory_.GetWeakPtr(), contents->GetWeakPtr(),
                     request_id));
}

void GlicTabPreviewProvider::CancelSurfaceCopy() {
  surface_copy_deadline_timer_.Stop();
  surface_copy_retry_timer_.Stop();
  weak_ptr_factory_.InvalidateWeakPtrs();
  surface_copy_keepalive_.RunAndReset();
}

void GlicTabPreviewProvider::StartWokenSurfaceCopy(
    base::WeakPtr<content::WebContents> contents,
    uint64_t request_id) {
  if (!CanCaptureSurface(contents.get())) {
    CancelSurfaceCopy();
    return;
  }

  surface_copy_deadline_timer_.Start(
      FROM_HERE, kSurfaceCopyTimeout,
      base::BindOnce(&GlicTabPreviewProvider::CancelSurfaceCopy,
                     weak_ptr_factory_.GetWeakPtr()));

  // Keep `stay_hidden=true` so previewing a background tab wakes its
  // compositor without firing page-visible events or updating tab activity.
  if (!surface_copy_keepalive_) {
    surface_copy_keepalive_ = contents->IncrementCapturerCount(
        gfx::Size(), /*stay_hidden=*/true, /*stay_awake=*/false,
        /*is_activity=*/false);
  }

  AttemptWokenSurfaceCopy(std::move(contents), request_id);
}

void GlicTabPreviewProvider::AttemptWokenSurfaceCopy(
    base::WeakPtr<content::WebContents> contents,
    uint64_t request_id) {
  if (!CanCaptureSurface(contents.get()) ||
      !surface_copy_deadline_timer_.IsRunning()) {
    CancelSurfaceCopy();
    return;
  }

  const base::TimeDelta remaining =
      surface_copy_deadline_timer_.desired_run_time() - base::TimeTicks::Now();
  if (remaining <= base::TimeDelta()) {
    CancelSurfaceCopy();
    return;
  }

  content::RenderWidgetHostView* rwhv = contents->GetRenderWidgetHostView();
  if (!rwhv || !rwhv->IsSurfaceAvailableForCopy()) {
    TryScheduleWokenSurfaceCopyRetry(std::move(contents), request_id);
    return;
  }

  const gfx::Size copy_size =
      ComputePreviewCopySize(rwhv->GetViewBounds().size());
  rwhv->CopyFromSurface(
      gfx::Rect(), copy_size, remaining,
      base::BindPostTaskToCurrentDefault(
          base::BindOnce(&GlicTabPreviewProvider::OnSurfaceCopyCompleted,
                         weak_ptr_factory_.GetWeakPtr(), std::move(contents),
                         request_id, SurfaceCopyMode::kWakeHiddenTabIfNeeded)));
}

void GlicTabPreviewProvider::TryScheduleWokenSurfaceCopyRetry(
    base::WeakPtr<content::WebContents> contents,
    uint64_t request_id) {
  if (!CanCaptureSurface(contents.get()) ||
      !surface_copy_deadline_timer_.IsRunning()) {
    CancelSurfaceCopy();
    return;
  }
  const base::TimeDelta remaining =
      surface_copy_deadline_timer_.desired_run_time() - base::TimeTicks::Now();
  if (remaining <= kSurfaceCopyRetryDelay) {
    CancelSurfaceCopy();
    return;
  }
  surface_copy_retry_timer_.Start(
      FROM_HERE, kSurfaceCopyRetryDelay,
      base::BindOnce(&GlicTabPreviewProvider::AttemptWokenSurfaceCopy,
                     weak_ptr_factory_.GetWeakPtr(), std::move(contents),
                     request_id));
}

void GlicTabPreviewProvider::OnSurfaceCopyCompleted(
    base::WeakPtr<content::WebContents> contents,
    uint64_t request_id,
    SurfaceCopyMode mode,
    const content::CopyFromSurfaceResult& result) {
  if (!result.has_value() || result->bitmap.drawsNothing()) {
    if (mode == SurfaceCopyMode::kImmediateOnly) {
      CancelSurfaceCopy();
      return;
    }
    if (!surface_copy_deadline_timer_.IsRunning()) {
      StartWokenSurfaceCopy(std::move(contents), request_id);
      return;
    }
    TryScheduleWokenSurfaceCopyRetry(std::move(contents), request_id);
    return;
  }

  // Stop the capture deadline and release the background-capture keepalive now
  // that the frame has been copied; JPEG encoding runs asynchronously on the
  // thread pool.
  surface_copy_deadline_timer_.Stop();
  surface_copy_keepalive_.RunAndReset();

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&EncodeBitmapToJpeg, result->bitmap),
      base::BindOnce(&GlicTabPreviewProvider::OnSurfacePreviewEncoded,
                     weak_ptr_factory_.GetWeakPtr(), request_id));
}

}  // namespace glic
