// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_guest_presentation_tracker.h"

#include <array>
#include <cstddef>
#include <string_view>

#include "base/check.h"
#include "base/functional/bind.h"
#include "chrome/browser/glic/host/glic_guest_page_load_metrics_observer.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"

namespace glic {

namespace {

using GuestMilestone = GlicInstanceMetrics::GuestMilestone;

struct MilestoneSpec {
  GuestMilestone milestone;
  std::string_view mark_name;
};

constexpr auto kMilestoneSpecs = std::to_array<MilestoneSpec>({
    {GuestMilestone::kActionable, "gemini.interactive"},
    {GuestMilestone::kSubmittable, "gemini.submittable"},
});

static_assert(kMilestoneSpecs.size() ==
              GlicInstanceMetrics::kGuestMilestoneCount);
static_assert([] {
  for (size_t i = 0; i < GlicInstanceMetrics::kGuestMilestoneCount; ++i) {
    if (static_cast<size_t>(kMilestoneSpecs[i].milestone) != i ||
        kMilestoneSpecs[i].mark_name.empty()) {
      return false;
    }
    for (size_t j = 0; j < i; ++j) {
      if (kMilestoneSpecs[i].mark_name == kMilestoneSpecs[j].mark_name) {
        return false;
      }
    }
  }
  return true;
}());

}  // namespace

GlicGuestPresentationTracker::GlicGuestPresentationTracker() = default;
GlicGuestPresentationTracker::~GlicGuestPresentationTracker() = default;

void GlicGuestPresentationTracker::OnAttachedToHost(
    GlicInstanceMetrics& instance_metrics) {
  CHECK(!instance_metrics_);
  instance_metrics_ = &instance_metrics;
  InvalidateVisualStateCallbacks();
  instance_metrics_->OnGuestReset();
  for (const MilestoneSpec& spec : kMilestoneSpecs) {
    if (const auto& mark_time =
            milestones_[ToIndex(spec.milestone)].mark_time) {
      // Replay any mark that fired while warming before `AttachToHost()`.
      instance_metrics_->OnGuestMilestoneMarkObserved(spec.milestone,
                                                      *mark_time);
    }
  }
  MaybeRequestVisualStateCallbacks();
}

void GlicGuestPresentationTracker::ObserveGuestContents(
    content::WebContents& guest_contents) {
  // Drop any mark callbacks bound to a previous `guest_contents`. This is
  // intentionally not invalidated in `Reset()` on navigation, because
  // `ObserveGlicGuestPageLoadMetrics` attaches a WebContents-scoped observer
  // once per `guest_contents` and reuses this callback across navigations of
  // that WebContents.
  guest_mark_weak_ptr_factory_.InvalidateWeakPtrs();
  guest_contents_ = guest_contents.GetWeakPtr();
  Reset();
  ObserveGlicGuestPageLoadMetrics(
      guest_contents,
      base::BindRepeating(&GlicGuestPresentationTracker::OnMarkObserved,
                          guest_mark_weak_ptr_factory_.GetWeakPtr()));
}

void GlicGuestPresentationTracker::SetGuestMounted(bool mounted) {
  guest_mounted_ = mounted;
  if (!guest_mounted_) {
    InvalidateVisualStateCallbacks();
    return;
  }
  MaybeRequestVisualStateCallbacks();
}

void GlicGuestPresentationTracker::Reset() {
  for (MilestoneState& state : milestones_) {
    state.mark_time.reset();
  }
  InvalidateVisualStateCallbacks();
  if (instance_metrics_) {
    instance_metrics_->OnGuestReset();
  }
}

void GlicGuestPresentationTracker::InvalidateVisualStateCallbacks() {
  visual_state_weak_ptr_factory_.InvalidateWeakPtrs();
  for (MilestoneState& state : milestones_) {
    state.visual_state_pending = false;
  }
}

void GlicGuestPresentationTracker::MaybeRequestVisualStateCallbacks() {
  for (const MilestoneSpec& spec : kMilestoneSpecs) {
    MaybeRequestVisualStateCallback(spec.milestone);
  }
}

void GlicGuestPresentationTracker::OnMarkObserved(std::string_view mark_name,
                                                  base::TimeTicks mark_time) {
  for (const MilestoneSpec& spec : kMilestoneSpecs) {
    if (spec.mark_name != mark_name) {
      continue;
    }
    MilestoneState& state = milestones_[ToIndex(spec.milestone)];
    // Only the first mark per guest document counts.
    if (state.mark_time) {
      return;
    }
    state.mark_time = mark_time;
    if (instance_metrics_) {
      instance_metrics_->OnGuestMilestoneMarkObserved(spec.milestone,
                                                      mark_time);
    }
    MaybeRequestVisualStateCallback(spec.milestone);
    return;
  }
}

void GlicGuestPresentationTracker::MaybeRequestVisualStateCallback(
    GuestMilestone milestone) {
  MilestoneState& state = milestones_[ToIndex(milestone)];
  if (!instance_metrics_ || !guest_mounted_ || !state.mark_time ||
      !instance_metrics_->IsWaitingForGuestMilestone(milestone) ||
      state.visual_state_pending) {
    return;
  }
  content::RenderFrameHost* rfh =
      guest_contents_ ? guest_contents_->GetPrimaryMainFrame() : nullptr;
  if (!rfh || !rfh->IsRenderFrameLive()) {
    return;
  }
  // Set `visual_state_pending` before `InsertVisualStateCallback` because the
  // callback can run synchronously (with `updated = false`) when the frame
  // widget is unavailable. Each milestone tracks its own pending flag so an
  // earlier milestone's frame cannot satisfy a mark that arrived later.
  state.visual_state_pending = true;
  rfh->InsertVisualStateCallback(
      base::BindOnce(&GlicGuestPresentationTracker::OnVisualStateCallback,
                     visual_state_weak_ptr_factory_.GetWeakPtr(), milestone));
}

void GlicGuestPresentationTracker::OnVisualStateCallback(
    GuestMilestone milestone,
    bool updated) {
  MilestoneState& state = milestones_[ToIndex(milestone)];
  state.visual_state_pending = false;
  // `InsertVisualStateCallback` only passes `updated = false` when the
  // renderer widget is missing or destroyed before completing the request
  // (including synchronously when `!blink_frame_widget_`), so do not
  // immediately re-request here.
  if (!updated || !instance_metrics_ || !guest_mounted_ || !state.mark_time ||
      !instance_metrics_->IsWaitingForGuestMilestone(milestone)) {
    return;
  }
  instance_metrics_->OnGuestMilestoneFrameSubmitted(milestone);
}

}  // namespace glic
