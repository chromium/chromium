// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_FRAME_FRAME_VIEW_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_FRAME_FRAME_VIEW_H_

#include <optional>

#include "base/time/time.h"
#include "third_party/blink/public/mojom/frame/lifecycle.mojom-blink-forward.h"
#include "third_party/blink/public/mojom/frame/viewport_intersection_state.mojom-blink-forward.h"
#include "third_party/blink/renderer/core/core_export.h"
#include "third_party/blink/renderer/core/frame/embedded_content_view.h"
#include "third_party/blink/renderer/core/intersection_observer/intersection_observation.h"
#include "third_party/blink/renderer/core/layout/geometry/physical_rect.h"
#include "third_party/blink/renderer/platform/wtf/casting.h"

namespace blink {

class Frame;
class ComputeIntersectionsContext;
struct NaturalSizingInfo;

class CORE_EXPORT FrameView : public EmbeddedContentView {
 public:
  explicit FrameView(const gfx::Rect& frame_rect);
  ~FrameView() override = default;

  virtual void UpdateIntersectionObserverStatus() = 0;
  virtual bool HasActiveIntersectionObservations() const = 0;
  virtual bool NeedsOcclusionTracking() const = 0;

  // parent_flags is the result of calling GetIntersectionObservationFlags on
  // the LocalFrameView parent of this FrameView (if any). It contains dirty
  // bits based on whether geometry may have changed in the parent frame.
  virtual void UpdateViewportIntersectionsForSubtree(
      IntersectionObservation::ComputeFlags parent_flags,
      ComputeIntersectionsContext&) = 0;

  virtual std::optional<NaturalSizingInfo> GetNaturalDimensions() const = 0;
  virtual void ClearNaturalDimensions() = 0;

  // True if this frame contains an SVG document.
  virtual bool ContainsSVGDocument() const = 0;

  // Returns true if this frame could potentially skip rendering and avoid
  // scheduling visual updates.
  virtual bool CanThrottleRendering() const = 0;

  // A display:none iframe cannot be throttled, but its child frames can be
  // throttled. This method will return 'true' for the the display:none iframe.
  // It is used to set the subtree_throttled_ flag on child frames.
  bool CanThrottleRenderingForPropagation() const;

  bool IsFrameView() const override { return true; }

  Frame& GetFrame() const;
  std::optional<mojom::blink::FrameVisibility> GetFrameVisibility() const {
    return frame_visibility_;
  }

  // This is used to control render throttling, which determines whether
  // lifecycle updates in the child frame will skip rendering work.
  bool IsHiddenForThrottling() const { return hidden_for_throttling_; }
  bool IsSubtreeThrottled() const { return subtree_throttled_; }
  // This indicates whether this is an iframe whose contents are display-locked
  // due to an active DisplayLock in the parent frame. Note that this value must
  // be stable between main frames, and only gets updated when
  // UpdateRenderThrottlingStatus is called (during FrameView creation, DOM
  // moves, or UpdateViewportIntersection in post-lifecycle steps).
  bool IsDisplayLockThrottled() const { return display_lock_throttled_; }
  virtual void UpdateRenderThrottlingStatus(bool hidden_for_throttling,
                                            bool subtree_throttled,
                                            bool display_locked,
                                            bool recurse = false);

  bool RectInParentIsStable(const base::TimeTicks& timestamp) const;

  // See kTargetFrameMovedRecentlyForIOv2 in web_input_event.h.
  bool RectInParentIsStableForIOv2(const base::TimeTicks& timestamp) const;

 protected:
  virtual void SetViewportIntersection(
      const mojom::blink::ViewportIntersectionState& intersection_state) = 0;
  virtual void VisibilityForThrottlingChanged() = 0;
  virtual bool LifecycleUpdatesThrottled() const { return false; }
  void UpdateViewportIntersection(IntersectionObservation::ComputeFlags flags,
                                  bool needs_occlusion_tracking);

  // FrameVisibility is tracked by the browser process, which may suppress
  // lifecycle updates for a frame outside the viewport.
  void UpdateFrameVisibility(bool);

  virtual void VisibilityChanged(mojom::blink::FrameVisibility visibilty) = 0;
  std::optional<mojom::blink::FrameVisibility> frame_visibility() const {
    return frame_visibility_;
  }

 private:
  PhysicalRect rect_in_parent_;
  PhysicalRect rect_in_parent_for_iov2_;
  base::TimeTicks rect_in_parent_stable_since_;
  base::TimeTicks rect_in_parent_stable_since_for_iov2_;
  // The visibility of this frame, which takes into account the intersection
  // with the viewport. Nullopt means this is not known yet.
  std::optional<mojom::blink::FrameVisibility> frame_visibility_;
  bool hidden_for_throttling_ = false;
  bool subtree_throttled_ = false;
  bool display_lock_throttled_ = false;
};

template <>
struct DowncastTraits<FrameView> {
  static bool AllowFrom(const EmbeddedContentView& embedded_content_view) {
    return embedded_content_view.IsFrameView();
  }
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_FRAME_FRAME_VIEW_H_
