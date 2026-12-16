// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/ad_tracker/display_ad_element_monitor.h"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <utility>

#include "base/feature_list.h"
#include "base/notreached.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_client.h"
#include "third_party/blink/renderer/core/frame/settings.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/layout/hit_test_location.h"
#include "third_party/blink/renderer/core/layout/hit_test_result.h"
#include "third_party/blink/renderer/core/layout/layout_box_model_object.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_object_inlines.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/map_coordinates_flags.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/scrolling/sticky_position_scrolling_constraints.h"
#include "third_party/blink/renderer/core/paint/occlusion_utils.h"
#include "third_party/blink/renderer/core/paint/timing/paint_timing.h"
#include "third_party/blink/renderer/core/probe/core_probes.h"
#include "third_party/blink/renderer/platform/geometry/physical_offset.h"
#include "third_party/blink/renderer/platform/graphics/paint/display_item_client_types.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_artifact.h"
#include "third_party/blink/renderer/platform/heap/persistent.h"
#include "third_party/blink/renderer/platform/instrumentation/use_counter.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/size_conversions.h"

namespace blink {

namespace {

// Determines if a given element is eligible for ad monitoring.
bool ShouldMonitorElement(Element* element) {
  DCHECK(element);

  LocalFrame* frame = element->GetDocument().GetFrame();
  if (!frame) {
    return false;
  }

  if (!frame->View()) {
    return false;
  }

  // We only monitor the "root" ad element. If the element lives in an ad-tagged
  // iframe, we can skip it to avoid redundant monitoring.
  if (frame->IsAdFrame()) {
    return false;
  }

  // Restrict monitoring to elements within the outermost main frame's local
  // subtree.
  const LocalFrame& local_root_main_frame = frame->LocalFrameRoot();
  if (!local_root_main_frame.IsOutermostMainFrame()) {
    return false;
  }

  return true;
}

bool MeetsLargeStickyAdGeometry(const gfx::Rect& main_frame_viewport,
                                const gfx::Rect& rect_in_viewport) {
  gfx::Rect ad_visible_rect =
      IntersectRects(rect_in_viewport, main_frame_viewport);

  constexpr double kLargeAdSizeToViewportSizeThreshold = 0.3;
  bool is_large = (ad_visible_rect.size().Area64() >
                   main_frame_viewport.size().Area64() *
                       kLargeAdSizeToViewportSizeThreshold);

  bool is_at_bottom = ad_visible_rect.Contains(
      main_frame_viewport.width() / 2, main_frame_viewport.height() * 9 / 10);

  return is_large && is_at_bottom;
}

// Returns how far (20% of its height) an ad may move within the viewport while
// the page scrolls and still be considered to have stayed in place, as opposed
// to having scrolled along with the document. This accommodates JS-driven
// sticky ads that are not pixel-perfectly sticky but briefly lag behind
// scrolling before repositioning themselves to visually snap to the same
// position.
int StickyAdTolerance(int ad_height) {
  return ad_height / 5;
}

// Determines whether a newly sticky ad sticks where it was last seen inline
// (e.g., a `position: sticky` ad reaching the edge of the viewport), as opposed
// to having popped out elsewhere. Both rects are relative to the viewport but
// not clipped to it. Allows for some slack, e.g., due to fast scrolling between
// observations.
bool IsStuckInPlace(const gfx::Rect& last_inline_ad_rect,
                    const gfx::Rect& sticky_ad_rect) {
  uint64_t overlap_area =
      IntersectRects(last_inline_ad_rect, sticky_ad_rect).size().Area64();
  uint64_t larger_area = std::max(last_inline_ad_rect.size().Area64(),
                                  sticky_ad_rect.size().Area64());
  return overlap_area * 2 > larger_area;
}

// How the ad is positioned w.r.t. the main frame's document. For an ad in a
// subframe, its frame owner is evaluated.
struct AdPositioning {
  // Whether the ad's outermost container is static, i.e., the ad flows with the
  // document. In-flow elements cannot be sticky on their own, except via
  // `position: sticky`. Identifying them allows filtering out false positives
  // caused by layout shifts (e.g., scroll anchoring adjusting the scroll offset
  // when content expands above the viewport, while keeping the ad stationary in
  // the viewport).
  bool is_in_flow;

  // How far `position: sticky` currently shifts the ad vertically, counting
  // only boxes that stick to the main frame's viewport.
  int viewport_sticky_offset_y;
};

AdPositioning ComputeAdPositioning(Element* element) {
  DCHECK(element);

  // Subframe content moves with the main frame's scroll as its frame owner
  // does, so evaluate the outermost rendered frame owner instead.
  HTMLFrameOwnerElement* owner = element->GetDocument().LocalOwner();
  while (owner && owner->GetLayoutObject()) {
    element = owner;
    owner = owner->GetDocument().LocalOwner();
  }

  LayoutView* layout_view = element->GetDocument().GetLayoutView();
  LayoutObject* object = element->GetLayoutObject();

  // LayoutView is only created for Document, so an Element's LayoutObject can
  // never be the LayoutView.
  DCHECK_NE(object, layout_view);

  // Traverse the containing block chain to find the outermost container
  // directly under LayoutView. Because the element is attached and in a clean
  // post-paint state, Container() is guaranteed to reach LayoutView.
  LayoutObject* candidate = nullptr;
  LayoutUnit viewport_sticky_offset_y;
  for (; object != layout_view; object = object->Container()) {
    DCHECK(object);
    candidate = object;

    if (object->IsStickyPositioned()) {
      const auto* y_data =
          To<LayoutBoxModelObject>(object)->StickyConstraints().AxisData(
              PhysicalAxis::kVertical);
      if (y_data &&
          y_data->containing_scroll_container_layer == layout_view->Layer()) {
        viewport_sticky_offset_y += y_data->sticky_offset;
      }
    }
  }

  DCHECK(candidate);

  // 'candidate' is the outermost object whose position depends on the
  // document (e.g., <html> for in-flow content, or a fixed/absolute element).
  return {.is_in_flow = candidate->Style().GetPosition() == EPosition::kStatic,
          .viewport_sticky_offset_y = viewport_sticky_offset_y.Round()};
}

// Returns the clients that painted opaque content on top of `element_client_id`
// (or across `paint_artifact` if it painted nothing itself).
PaintedClientIds CollectOccludingClientIds(
    const PaintArtifact* paint_artifact,
    DisplayItemClientId element_client_id) {
  const wtf_size_t begin_index =
      FindFirstDisplayItem(*paint_artifact, element_client_id).value_or(0);
  return CollectPaintedClientIds(*paint_artifact, begin_index,
                                 paint_artifact->GetDisplayItemList().size(),
                                 PaintedContent::kOpaque);
}

// Maps `occlusion` to an `OverlayVisibility` decision, or nullopt if the hit
// node is looked through.
std::optional<DisplayAdElementMonitor::OverlayVisibility> DecidedVisibility(
    HitNodeOcclusion occlusion) {
  switch (occlusion) {
    case HitNodeOcclusion::kTarget:
      return DisplayAdElementMonitor::OverlayVisibility::kVisible;
    case HitNodeOcclusion::kOccluding:
      return DisplayAdElementMonitor::OverlayVisibility::kInvisible;
    // Defer to the shadow host, which is hit after its shadow tree.
    case HitNodeOcclusion::kInUserAgentShadowTree:
    case HitNodeOcclusion::kZeroOpacity:
    case HitNodeOcclusion::kSeeThrough:
      return std::nullopt;
  }
  NOTREACHED();
}

// Stops the hit test at the first node deciding whether the target is visible
// (see CheckOverlayVisibility()), so that the content behind it, which can't
// change the outcome, isn't hit-tested (e.g., the rest of the page under an
// anchor ad).
ListBasedHitTestBehavior StopAtDecidingNode(
    const HitTestOcclusionTracker* occlusion_tracker,
    const Node& node,
    const PhysicalRect*,
    const gfx::QuadF*,
    const cc::Region*) {
  return DecidedVisibility(occlusion_tracker->GetHitNodeOcclusion(node))
             ? kStopHitTesting
             : kContinueHitTesting;
}

// Returns the ad frame that `node` is, or is rendered within, if that frame
// covers exactly the box of `video_ad`. Such a frame is likely part of the
// video ad: a transparent layer that an ad SDK lays over the video it plays
// (e.g., as seen with the IMA SDK).
HTMLFrameOwnerElement* FindSameGeometryAdFrame(const Element& video_ad,
                                               Node* node) {
  // Find the frame owner in the document of `video_ad`: `node` itself (e.g.,
  // for an out-of-process frame), or the one whose frame `node` is nested in.
  const Document& document = video_ad.GetDocument();
  while (node && &node->GetDocument() != &document) {
    node = node->GetDocument().LocalOwner();
  }
  auto* frame_owner = DynamicTo<HTMLFrameOwnerElement>(node);
  if (!frame_owner || !frame_owner->IsAdRelated()) {
    return nullptr;
  }
  const LayoutObject* frame_object = frame_owner->GetLayoutObject();
  const LayoutObject* video_object = video_ad.GetLayoutObject();
  CHECK(video_object);
  return frame_object && frame_object->AbsoluteBoundingBoxRectF() ==
                             video_object->AbsoluteBoundingBoxRectF()
             ? frame_owner
             : nullptr;
}

}  // namespace

DisplayAdElementMonitor::DisplayAdElementMonitor(Element* element,
                                                 AdProvenance ad_provenance)
    : element_(element), ad_provenance_(std::move(ad_provenance)) {
  DCHECK(element_);
  probe::UpdateAdRelatedState(*element, ad_provenance_);

  EnsureStarted();
}

void DisplayAdElementMonitor::UpdateToVideoAd() {
  if (!is_video_ad_) {
    is_video_ad_ = true;
    InvalidatePaintForAdLabel();
  }
  MaybeRecordVideoAdUseCounter();

  if (is_sticky_ad_ && !is_sticky_video_ad_) {
    UpdateToStickyVideoAd();
  }

  if (is_sticky_pop_out_ad_ && !is_sticky_pop_out_video_ad_) {
    UpdateToStickyPopOutVideoAd();
  }
}

void DisplayAdElementMonitor::SetIsOverlayPopupAd() {
  if (is_overlay_popup_ad_) {
    return;
  }
  is_overlay_popup_ad_ = true;
  InvalidatePaintForAdLabel();
}

void DisplayAdElementMonitor::SetIsPrestitialAd() {
  if (is_prestitial_ad_) {
    return;
  }
  is_prestitial_ad_ = true;
  InvalidatePaintForAdLabel();
}

void DisplayAdElementMonitor::InvalidatePaintForAdLabel() {
  // If the highlight is turned on later, DidFinishLifecycleUpdate() invalidates
  // paint on that transition.
  if (should_highlight_ &&
      base::FeatureList::IsEnabled(features::kAdHighlightLabel)) {
    if (auto* layout_object = element_->GetLayoutObject()) {
      layout_object->SetShouldDoFullPaintInvalidation();
    }
  }
}

void DisplayAdElementMonitor::MaybeRecordVideoAdUseCounter() {
  if (!did_record_video_ad_use_counter_ && is_video_ad_ &&
      overlay_visibility_ == OverlayVisibility::kVisible &&
      !last_reported_rect_.IsEmpty()) {
    did_record_video_ad_use_counter_ = true;
    if (LocalFrame* frame = element_->GetDocument().GetFrame()) {
      UseCounter::Count(frame->LocalFrameRoot().GetDocument(),
                        WebFeature::kVideoAdDetected);
    }
  }
}

void DisplayAdElementMonitor::EnsureStarted() {
  if (started_ || !ShouldMonitorElement(element_.Get())) {
    return;
  }

  started_ = true;
  element_->GetDocument().View()->RegisterForLifecycleNotifications(this);
}

void DisplayAdElementMonitor::OnElementRemoved() {
  if (!started_) {
    return;
  }

  if (!last_reported_rect_.IsEmpty() && element_->isConnected()) {
    if (LocalFrame* frame = element_->GetDocument().GetFrame()) {
      const LocalFrame& local_root_main_frame = frame->LocalFrameRoot();
      if (local_root_main_frame.GetDocument()->IsActive()) {
        gfx::Rect empty_rect;
        local_root_main_frame.Client()->OnMainFrameAdRectangleChanged(
            element_->GetDomNodeId(), empty_rect);
        last_reported_rect_ = empty_rect;
      }
    }
  }

  if (element_->GetDocument().View()) {
    element_->GetDocument().View()->UnregisterFromLifecycleNotifications(this);
  }
  started_ = false;
}

void DisplayAdElementMonitor::WillDisposeView() {
  OnElementRemoved();
}

void DisplayAdElementMonitor::DidFinishLifecycleUpdate(
    const LocalFrameView& local_frame_view) {
  // Re-check eligibility. This is a safeguard against race conditions where the
  // element's state might have changed after the observer was attached.
  if (!ShouldMonitorElement(element_.Get())) {
    return;
  }

  LocalFrame* frame = element_->GetDocument().GetFrame();
  DCHECK(frame);
  const LocalFrame& local_root_main_frame = frame->LocalFrameRoot();

  if (PaintTiming::From(*(local_root_main_frame.GetDocument()))
          .FirstContentfulPaint()
          .is_null()) {
    return;
  }

  // We use this lifecycle update to check the "Highlight ads" settings, which
  // are toggled via the internals page and DevTools. If the combined state
  // changes, we trigger a repaint. While less precise than relying on direct
  // toggling events, reading this local state provides better robustness
  // against race conditions and missed updates.
  bool should_highlight =
      frame->GetPage()->GetSettings().GetHighlightAds() ||
      frame->GetPage()->GetSettings().GetInspectorHighlightAds();
  if (should_highlight != should_highlight_) {
    should_highlight_ = should_highlight;
    if (auto* layout_object = element_->GetLayoutObject()) {
      layout_object->SetShouldDoFullPaintInvalidation();
    }
  }

  gfx::Rect rect_to_report;
  if (LayoutObject* r = element_->GetLayoutObject()) {
    // Get the element's floating-point bounding box relative to the main
    // frame's viewport. Preserving floating-point coordinates prior to
    // unscaling avoids `ToEnclosingRect` and scroll-offset snapping errors that
    // would otherwise cause unscaled size or document-relative position to
    // fluctuate by 1px during scrolling under fractional zoom factors.
    gfx::RectF rect_f_in_viewport = r->AbsoluteBoundingBoxRectF(
        {MapCoordinatesMode::kTraverseDocumentBoundaries});

    const float inverse_zoom = 1.0f / local_root_main_frame.LayoutZoomFactor();
    gfx::Size unscaled_size = gfx::ToRoundedSize(
        gfx::ScaleSize(rect_f_in_viewport.size(), inverse_zoom));

    // Exclude ads that are invisible or too small (e.g. tracking pixels).
    if (unscaled_size.width() > 1 && unscaled_size.height() > 1) {
      gfx::Rect rect_in_viewport = gfx::ToEnclosingRect(rect_f_in_viewport);
      OverlayVisibility overlay_visibility =
          CheckOverlayVisibility(local_root_main_frame, rect_in_viewport);

      // If the visibility check was skipped due to throttling, use the previous
      // result. Otherwise, update our status.
      if (overlay_visibility != OverlayVisibility::kSkipped) {
        overlay_visibility_ = overlay_visibility;
      }

      CHECK_NE(overlay_visibility_, OverlayVisibility::kSkipped);

      // `CalculateStickyAdState` may re-check visibility using an unthrottled
      // hit-test, which gives a more accurate response; use this result if
      // available.
      if (overlay_visibility_ == OverlayVisibility::kVisible) {
        OverlayVisibility sticky_ad_visibility =
            CalculateStickyAdState(local_root_main_frame, rect_in_viewport);
        if (sticky_ad_visibility != OverlayVisibility::kSkipped) {
          overlay_visibility_ = sticky_ad_visibility;
        }
      }

      if (overlay_visibility_ == OverlayVisibility::kVisible) {
        // Adding `OffsetForFixedPosition()` (`ScrolledContentOffset()`) matches
        // the `LayoutUnit`-floored offset subtracted during
        // `AbsoluteBoundingBoxRectF`, ensuring the viewport scroll translation
        // cancels out for non-fixed elements.
        const PhysicalOffset viewport_scroll_offset =
            local_root_main_frame.ContentLayoutObject()
                ->OffsetForFixedPosition();

        // Maps the ad's Y-position to the document's coordinate system in
        // `LayoutUnit`s (see `InlineAdMeasurement`). Flooring loses nothing for
        // an ad that scrolls along with the document: its viewport Y-position
        // is its document position less the scroll offset, both `LayoutUnit`s.
        CalculateInlineAdState(
            local_root_main_frame, rect_in_viewport,
            LayoutUnit::FromFloatFloor(rect_f_in_viewport.y()) +
                viewport_scroll_offset.top,
            viewport_scroll_offset.top);

        // Maps the rectangle from its coordinates within the viewport's
        // coordinate system to the document's coordinate system before
        // unscaling by the layout zoom factor to report in CSS pixels.
        gfx::PointF origin_in_document = rect_f_in_viewport.origin() +
                                         gfx::Vector2dF(viewport_scroll_offset);
        rect_to_report = gfx::Rect(gfx::ToRoundedPoint(gfx::ScalePoint(
                                       origin_in_document, inverse_zoom)),
                                   unscaled_size);
      }
    }
  }

  if (last_reported_rect_ != rect_to_report) {
    local_root_main_frame.Client()->OnMainFrameAdRectangleChanged(
        element_->GetDomNodeId(), rect_to_report);
    last_reported_rect_ = rect_to_report;
  }

  MaybeRecordVideoAdUseCounter();
}

DisplayAdElementMonitor::OverlayVisibility
DisplayAdElementMonitor::CheckOverlayVisibility(
    const LocalFrame& main_frame,
    const gfx::Rect& rect_in_viewport,
    bool ignore_throttling) {
  DCHECK(element_->GetLayoutObject());

  constexpr base::TimeDelta kFireInterval = base::Seconds(1);

  base::TimeTicks now = base::TimeTicks::Now();

  if (!ignore_throttling && !last_overlay_check_time_.is_null() &&
      now < last_overlay_check_time_ + kFireInterval) {
    return OverlayVisibility::kSkipped;
  }

  // The paint artifact is only accessible while the main frame is paint-clean.
  if (main_frame.GetDocument()->Lifecycle().GetState() !=
      DocumentLifecycle::kPaintClean) {
    return OverlayVisibility::kSkipped;
  }

  last_overlay_check_time_ = now;

  gfx::Rect viewport =
      gfx::Rect(gfx::Point(), main_frame.GetOutermostMainFrameSize());

  // For performance reasons, we only check for overlay visibility for elements
  // within the viewport.
  gfx::Rect intersection_rect = IntersectRects(rect_in_viewport, viewport);
  if (intersection_rect.IsEmpty()) {
    return OverlayVisibility::kSkipped;
  }

  // Hit-tests at the center of `intersection_rect` to see if the element is
  // visible to the user.
  gfx::Point intersection_rect_center =
      gfx::Point(intersection_rect.x() + intersection_rect.width() / 2,
                 intersection_rect.y() + intersection_rect.height() / 2);

  HitTestLocation location(intersection_rect_center);

  // Collect all the nodes at the sample point, so that see-through content in
  // front of the element (e.g., a translucent dimming layer) can be looked
  // through.
  HitTestRequest::HitTestRequestType hit_type =
      HitTestRequest::kReadOnly | HitTestRequest::kAllowChildFrameContent |
      HitTestRequest::kIgnorePointerEvents |
      HitTestRequest::kIgnoreZeroOpacityObjects |
      HitTestRequest::kHitTestVisualOverflow | HitTestRequest::kListBased |
      HitTestRequest::kPenetratingList | HitTestRequest::kAvoidCache;

  const HitTestOcclusionTracker occlusion_tracker(
      *element_,
      BindOnce(&CollectOccludingClientIds,
               WrapPersistent(&main_frame.View()->GetPaintArtifact()),
               element_->GetLayoutObject()->Id()));

  // No stop node on purpose: it would skip the element's descendants, so a
  // container (e.g., a <body> whose background image is an ad) covered by
  // non-ad content would still be hit. Instead, stop once a node deciding the
  // outcome is hit: nodes are hit after their descendants, so the content
  // covering such a container has been collected by then. Nodes hit in
  // subframes skip the callback, but are still covered by the walk below.
  // `UnretainedException` is safe because `request` is only used synchronously
  // below and does not outlive `occlusion_tracker` on the stack.
  HitTestRequest request(
      hit_type, /*stop_node=*/nullptr,
      BindRepeating(&StopAtDecidingNode,
                    blink::subtle::UnretainedException(&occlusion_tracker)));
  HitTestResult result(request, location);

  main_frame.ContentLayoutObject()->HitTestNoLifecycleUpdate(location, result);

  // Walk the nodes from front to back, skipping see-through content.
  OverlayVisibility visibility = OverlayVisibility::kInvisible;
  // The node that decided `visibility`, or the back-most node hit if none did
  // (e.g., when the hit test ended inside a see-through in-process frame).
  Node* last_node = nullptr;
  for (const auto& node : result.ListBasedTestResult()) {
    last_node = node;
    if (const std::optional<OverlayVisibility> decided =
            DecidedVisibility(occlusion_tracker.GetHitNodeOcclusion(*node))) {
      visibility = *decided;
      break;
    }
  }

  // A video ad hidden by the frame that an ad SDK lays over it (see
  // FindSameGeometryAdFrame()) isn't reported; that frame is instead. Upgrade
  // the frame to a video ad, so that the ad is still tracked as one.
  if (is_video_ad_ && visibility == OverlayVisibility::kInvisible) {
    if (HTMLFrameOwnerElement* frame =
            FindSameGeometryAdFrame(*element_, last_node)) {
      frame->UpdateToVideoAd();
    }
  }
  return visibility;
}

void DisplayAdElementMonitor::CalculateInlineAdState(
    const LocalFrame& local_root_main_frame,
    const gfx::Rect& rect_in_viewport,
    LayoutUnit ad_y_position_in_document,
    LayoutUnit viewport_scroll_offset) {
  // Only measure the ad while it's within the viewport.
  gfx::Rect main_frame_viewport = gfx::Rect(
      gfx::Point(), local_root_main_frame.GetOutermostMainFrameSize());
  if (!rect_in_viewport.Intersects(main_frame_viewport)) {
    return;
  }

  if (!inline_ad_measurement_) {
    inline_ad_measurement_ = {viewport_scroll_offset,
                              ad_y_position_in_document};
    return;
  }

  if (ad_y_position_in_document !=
      inline_ad_measurement_->ad_y_position_in_document) {
    // The ad has moved relative to the document. Discard the previous anchor
    // and establish a new one.
    inline_ad_measurement_ = {viewport_scroll_offset,
                              ad_y_position_in_document};
    return;
  }

  // Mirroring the sticky ad detection, require a scroll beyond the tolerance
  // since the anchor was set, so that a JS-driven sticky ad isn't seen (or
  // tracked as last seen) inline while it briefly lags behind scrolling.
  LayoutUnit scroll_delta =
      viewport_scroll_offset - inline_ad_measurement_->viewport_scroll_offset;
  if (scroll_delta.Abs() <= StickyAdTolerance(rect_in_viewport.height())) {
    return;
  }

  placement_ = Placement::kInline;
  last_inline_ad_rect_in_viewport_ = rect_in_viewport;
}

DisplayAdElementMonitor::OverlayVisibility
DisplayAdElementMonitor::CalculateStickyAdState(
    const LocalFrame& local_root_main_frame,
    const gfx::Rect& rect_in_viewport) {
  // Nothing to measure while the ad is sticky.
  if (placement_ == Placement::kSticky) {
    DCHECK(!sticky_ad_measurement_);
    return OverlayVisibility::kSkipped;
  }

  gfx::Rect main_frame_viewport = gfx::Rect(
      gfx::Point(), local_root_main_frame.GetOutermostMainFrameSize());

  // If the ad isn't within the viewport, skip the measurement.
  if (!rect_in_viewport.Intersects(main_frame_viewport)) {
    return OverlayVisibility::kSkipped;
  }

  int current_scroll_position =
      local_root_main_frame.GetOutermostMainFrameScrollPosition().y();
  int current_ad_y_position_in_viewport = rect_in_viewport.y();
  AdPositioning positioning = ComputeAdPositioning(element_.Get());

  if (!sticky_ad_measurement_) {
    sticky_ad_measurement_ = {current_scroll_position,
                              current_ad_y_position_in_viewport,
                              positioning.viewport_sticky_offset_y};
  } else {
    int tolerance = StickyAdTolerance(rect_in_viewport.height());
    int y_difference =
        std::abs(sticky_ad_measurement_->ad_y_position_in_viewport -
                 current_ad_y_position_in_viewport);

    if (y_difference > tolerance) {
      // The ad has moved beyond the tolerance. Discard the previous anchor and
      // establish a new one.
      sticky_ad_measurement_ = {current_scroll_position,
                                current_ad_y_position_in_viewport,
                                positioning.viewport_sticky_offset_y};
    } else {
      // If the scroll position changes substantially (by more than the ad's
      // height) and the current y-position in the viewport hasn't changed
      // much (within tolerance), consider this a sticky ad.
      //
      // Requiring a scroll distance greater than the ad's height prevents
      // transient sticky ads from being inadvertently categorized (e.g.,
      // parallax or scroller ads that will soon dismiss after a short scroll).
      int scroll_delta = current_scroll_position -
                         sticky_ad_measurement_->viewport_scroll_position;
      if (std::abs(scroll_delta) > rect_in_viewport.height()) {
        // Avoid declaring in-flow elements sticky when layout shifts (e.g.,
        // scroll anchoring) alter scroll offset without moving the element,
        // unless `position: sticky` kept them in place (i.e., their sticky
        // offset changed along with the scroll offset).
        int sticky_offset_delta =
            positioning.viewport_sticky_offset_y -
            sticky_ad_measurement_->viewport_sticky_offset_y;
        if (positioning.is_in_flow &&
            std::abs(scroll_delta - sticky_offset_delta) > tolerance) {
          sticky_ad_measurement_.reset();
          return OverlayVisibility::kSkipped;
        }

        // Verify the ad is currently visible before declaring it sticky. This
        // handles edge cases like fast scrolling past a parallax ad before the
        // frequency-capped visibility check updates the state.
        OverlayVisibility hit_test_result =
            CheckOverlayVisibility(local_root_main_frame, rect_in_viewport,
                                   /*ignore_throttling=*/true);
        if (hit_test_result != OverlayVisibility::kVisible) {
          sticky_ad_measurement_.reset();
          return hit_test_result;
        }

        UpdateToStickyAd(local_root_main_frame, main_frame_viewport,
                         rect_in_viewport);

        // Drop the anchor: it's not needed while the ad is sticky, and it'd be
        // stale by the time the ad is found inline and measuring resumes.
        sticky_ad_measurement_.reset();
        return hit_test_result;
      }
    }
  }

  return OverlayVisibility::kSkipped;
}

void DisplayAdElementMonitor::UpdateToStickyAd(
    const LocalFrame& local_root_main_frame,
    const gfx::Rect& main_frame_viewport,
    const gfx::Rect& rect_in_viewport) {
  CHECK_NE(placement_, Placement::kSticky);

  Placement old_placement = std::exchange(placement_, Placement::kSticky);
  is_sticky_ad_ = true;
  InvalidatePaintForAdLabel();

  // Determine if the newly sticky ad matches any sub-types (e.g., "large
  // sticky ad", "sticky video ad", "sticky pop-out ad") to record metrics and
  // send notifications.
  //
  // For large sticky ads, geometry checks are done only upon stickiness
  // detection. We accept potential false negatives (e.g., if the ad resizes to
  // become large while it stays sticky) in favor of simplicity and performance.
  // For sticky video ads, detection is recorded either here (if already tagged
  // as a video ad) or when the ad transitions to a video ad later via
  // `UpdateToVideoAd`.
  if (MeetsLargeStickyAdGeometry(main_frame_viewport, rect_in_viewport)) {
    UseCounter::Count(local_root_main_frame.GetDocument(),
                      WebFeature::kLargeStickyAd);

    local_root_main_frame.Client()->OnLargeStickyAdDetected();
  }

  if (is_video_ad_ && !is_sticky_video_ad_) {
    UpdateToStickyVideoAd();
  }

  // A pop-out ad is displayed inline before it sticks elsewhere within the
  // viewport, e.g., by docking in a corner of the viewport once the user
  // scrolls past it, as opposed to sticking in place.
  if (old_placement == Placement::kInline && !is_sticky_pop_out_ad_ &&
      !IsStuckInPlace(last_inline_ad_rect_in_viewport_, rect_in_viewport)) {
    UpdateToStickyPopOutAd();
  }
}

void DisplayAdElementMonitor::UpdateToStickyVideoAd() {
  CHECK(is_sticky_ad_);
  CHECK(is_video_ad_);
  CHECK(!is_sticky_video_ad_);

  is_sticky_video_ad_ = true;

  if (LocalFrame* frame = element_->GetDocument().GetFrame()) {
    UseCounter::Count(frame->LocalFrameRoot().GetDocument(),
                      WebFeature::kStickyVideoAdDetected);
  }
}

void DisplayAdElementMonitor::UpdateToStickyPopOutAd() {
  CHECK(!is_sticky_pop_out_ad_);

  is_sticky_pop_out_ad_ = true;

  // Like for sticky video ads, detection is recorded either here or in
  // `UpdateToVideoAd`.
  if (is_video_ad_ && !is_sticky_pop_out_video_ad_) {
    UpdateToStickyPopOutVideoAd();
  }
}

void DisplayAdElementMonitor::UpdateToStickyPopOutVideoAd() {
  CHECK(is_sticky_pop_out_ad_);
  CHECK(is_video_ad_);
  CHECK(!is_sticky_pop_out_video_ad_);

  is_sticky_pop_out_video_ad_ = true;

  if (LocalFrame* frame = element_->GetDocument().GetFrame()) {
    UseCounter::Count(frame->LocalFrameRoot().GetDocument(),
                      WebFeature::kStickyPopOutVideoAdDetected);
  }
}

void DisplayAdElementMonitor::Trace(Visitor* visitor) const {
  visitor->Trace(element_);
  NodeRareDataField::Trace(visitor);
}

}  // namespace blink
