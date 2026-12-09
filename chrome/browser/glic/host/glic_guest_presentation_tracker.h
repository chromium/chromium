// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_HOST_GLIC_GUEST_PRESENTATION_TRACKER_H_
#define CHROME_BROWSER_GLIC_HOST_GLIC_GUEST_PRESENTATION_TRACKER_H_

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"

namespace content {
class WebContents;
}  // namespace content

namespace glic {

// Tracks guest presentation state for `Glic.Instance.TimeToActionable` and
// `Glic.Instance.TimeToSubmittable`.
//
// The guest page emits `performance.mark("gemini.interactive")` when its input
// UI is rendered and `performance.mark("gemini.submittable")` when prompt
// submission is wired up. Once the guest is attached to a `Host`, shown in the
// panel (`guest_mounted_`), and has emitted a mark, this class waits for the
// renderer to submit an independent compositor frame
// (`InsertVisualStateCallback`) for each milestone and notifies
// `GlicInstanceMetrics`.
class GlicGuestPresentationTracker {
 public:
  GlicGuestPresentationTracker();
  ~GlicGuestPresentationTracker();

  GlicGuestPresentationTracker(const GlicGuestPresentationTracker&) = delete;
  GlicGuestPresentationTracker& operator=(const GlicGuestPresentationTracker&) =
      delete;

  void OnAttachedToHost(GlicInstanceMetrics& instance_metrics);
  void ObserveGuestContents(content::WebContents& guest_contents);
  void SetGuestMounted(bool mounted);
  void Reset();

 private:
  using GuestMilestone = GlicInstanceMetrics::GuestMilestone;
  static constexpr size_t kMilestoneCount =
      GlicInstanceMetrics::kGuestMilestoneCount;

  struct MilestoneState {
    std::optional<base::TimeTicks> mark_time;
    bool visual_state_pending = false;
  };

  static constexpr size_t ToIndex(GuestMilestone milestone) {
    return static_cast<size_t>(milestone);
  }

  void InvalidateVisualStateCallbacks();
  void MaybeRequestVisualStateCallbacks();
  void OnMarkObserved(std::string_view mark_name, base::TimeTicks mark_time);
  void MaybeRequestVisualStateCallback(GuestMilestone milestone);
  void OnVisualStateCallback(GuestMilestone milestone, bool updated);

  base::WeakPtr<content::WebContents> guest_contents_;
  // Null while warming in `GlicWebContentsWarmingPool`; set once in
  // `OnAttachedToHost()`. Must outlive `this` (guaranteed because
  // `GlicInstanceImpl::~GlicInstanceImpl()` hibernates `host_` before
  // `instance_metrics_` is destroyed).
  raw_ptr<GlicInstanceMetrics> instance_metrics_ = nullptr;
  // True when the guest WebContents is shown in the panel (not hidden or
  // covered by a loading/error overlay).
  bool guest_mounted_ = false;
  std::array<MilestoneState, kMilestoneCount> milestones_{};

  base::WeakPtrFactory<GlicGuestPresentationTracker>
      guest_mark_weak_ptr_factory_{this};
  // Invalidated when unmounting or resetting to cancel all in-flight
  // `InsertVisualStateCallback` requests.
  base::WeakPtrFactory<GlicGuestPresentationTracker>
      visual_state_weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_HOST_GLIC_GUEST_PRESENTATION_TRACKER_H_
