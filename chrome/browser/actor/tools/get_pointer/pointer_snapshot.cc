// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/get_pointer/pointer_snapshot.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "chrome/browser/actor/tool_result_data.h"
#include "chrome/browser/actor/tools/get_pointer/get_pointer_result_builder.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_context.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_context_capturer.h"
#include "content/public/browser/page.h"
#include "content/public/browser/web_contents.h"

namespace actor {

struct PointerSnapshotCapturer::PendingRequest {
  PendingRequest(PointerSnapshotTarget target, SnapshotCallback callback)
      : target(std::move(target)), callback(std::move(callback)) {}
  PendingRequest(PendingRequest&&) noexcept = default;
  PendingRequest& operator=(PendingRequest&&) noexcept = default;
  ~PendingRequest() = default;

  PointerSnapshotTarget target;
  SnapshotCallback callback;
};

PointerSnapshot::PointerSnapshot() = default;
PointerSnapshot::PointerSnapshot(const PointerSnapshot& other)
    : word(other.word),
      point(other.point),
      area_bounds(other.area_bounds),
      viewport(other.viewport),
      crop_region(other.crop_region),
      scale_factor(other.scale_factor),
      crop_jpeg(other.crop_jpeg),
      node(other.node ? std::make_optional(other.node->Clone()) : std::nullopt),
      page(other.page) {}
PointerSnapshot& PointerSnapshot::operator=(const PointerSnapshot& other) {
  if (this != &other) {
    *this = PointerSnapshot(other);
  }
  return *this;
}
PointerSnapshot::PointerSnapshot(PointerSnapshot&&) noexcept = default;
PointerSnapshot& PointerSnapshot::operator=(PointerSnapshot&&) noexcept =
    default;
PointerSnapshot::~PointerSnapshot() = default;

PointerSnapshotCapturer::PointerSnapshotCapturer(base::TimeDelta timeout)
    : timeout_(timeout) {}

PointerSnapshotCapturer::~PointerSnapshotCapturer() = default;

void PointerSnapshotCapturer::Capture(content::WebContents* web_contents,
                                      PointerSnapshotTarget target,
                                      SnapshotCallback callback) {
  if (!web_contents || web_contents->IsCrashed() ||
      !web_contents->GetRenderWidgetHostView()) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  content::Page& page = web_contents->GetPrimaryPage();
  if (capturer_ && (!target_page_ || &*target_page_ != &page)) {
    capturer_.reset();
    target_page_.reset();
    std::vector<PendingRequest> stale_requests = std::move(pending_requests_);
    pending_requests_.clear();
    base::WeakPtr<PointerSnapshotCapturer> weak_this =
        weak_factory_.GetWeakPtr();
    for (PendingRequest& request : stale_requests) {
      std::move(request.callback).Run(std::nullopt);
      if (!weak_this) {
        std::move(callback).Run(std::nullopt);
        return;
      }
    }
  }
  pending_requests_.emplace_back(std::move(target), std::move(callback));
  if (capturer_) {
    return;
  }
  target_page_ = page.GetWeakPtr();
  capturer_ = std::make_unique<PointerContextCapturer>(timeout_);
  ++capture_count_for_testing_;
  capturer_->Capture(web_contents,
                     base::BindOnce(&PointerSnapshotCapturer::OnCaptured,
                                    weak_factory_.GetWeakPtr()));
}

void PointerSnapshotCapturer::Cancel() {
  weak_factory_.InvalidateWeakPtrs();
  capturer_.reset();
  target_page_.reset();
  pending_requests_.clear();
}

void PointerSnapshotCapturer::OnCaptured(
    base::expected<PointerContext, ToolError> context) {
  capturer_.reset();
  base::WeakPtr<content::Page> target_page = std::move(target_page_);
  target_page_.reset();

  std::vector<PendingRequest> requests = std::move(pending_requests_);
  pending_requests_.clear();

  if (!context.has_value() || !target_page || !target_page->IsPrimary()) {
    base::WeakPtr<PointerSnapshotCapturer> weak_this =
        weak_factory_.GetWeakPtr();
    for (PendingRequest& request : requests) {
      std::move(request.callback).Run(std::nullopt);
      if (!weak_this) {
        return;
      }
    }
    return;
  }

  std::vector<PointerSnapshotTarget> targets;
  std::vector<SnapshotCallback> callbacks;
  targets.reserve(requests.size());
  callbacks.reserve(requests.size());
  for (PendingRequest& request : requests) {
    targets.push_back(std::move(request.target));
    callbacks.push_back(std::move(request.callback));
  }

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::TaskPriority::USER_BLOCKING},
      base::BindOnce(&BuildPointerSnapshots, std::move(context).value(),
                     std::move(targets)),
      base::BindOnce(&PointerSnapshotCapturer::OnSnapshotsBuilt,
                     weak_factory_.GetWeakPtr(), std::move(target_page),
                     std::move(callbacks)));
}

void PointerSnapshotCapturer::OnSnapshotsBuilt(
    base::WeakPtr<content::Page> target_page,
    std::vector<SnapshotCallback> callbacks,
    std::vector<std::optional<PointerSnapshot>> snapshots) {
  CHECK_EQ(callbacks.size(), snapshots.size());
  const bool page_is_primary = target_page && target_page->IsPrimary();
  base::WeakPtr<PointerSnapshotCapturer> weak_this = weak_factory_.GetWeakPtr();
  for (size_t i = 0; i < callbacks.size(); ++i) {
    std::optional<PointerSnapshot> snapshot;
    if (page_is_primary && snapshots[i].has_value()) {
      snapshot = std::move(snapshots[i]);
      snapshot->page = target_page;
    }
    std::move(callbacks[i]).Run(std::move(snapshot));
    if (!weak_this) {
      return;
    }
  }
}

}  // namespace actor
