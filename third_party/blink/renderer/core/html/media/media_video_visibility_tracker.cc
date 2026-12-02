// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/html/media/media_video_visibility_tracker.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/metrics/histogram_macros.h"
#include "base/no_destructor.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/fullscreen/fullscreen.h"
#include "third_party/blink/renderer/core/html/media/html_video_element.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/layout/hit_test_result.h"
#include "third_party/blink/renderer/core/layout/layout_video.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/paint/occlusion_utils.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/platform/graphics/paint/display_item.h"
#include "third_party/blink/renderer/platform/graphics/paint/display_item_list.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_artifact.h"
#include "third_party/blink/renderer/platform/wtf/text/format.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/skia_conversions.h"

namespace blink {

namespace {

// Do a rect-based penetrating list hit test, with a callback that is executed
// at each node.
HitTestResult HitTestForOcclusionRatio(
    const HTMLVideoElement& video_element,
    const PhysicalRect& hit_rect,
    std::optional<HitTestRequest::HitNodeCb> hit_node_cb) {
  LocalFrame* frame = video_element.GetDocument().GetFrame();
  DCHECK(!frame->View()->NeedsLayout());
  HitTestRequest::HitTestRequestType hit_type =
      HitTestRequest::kIgnorePointerEvents | HitTestRequest::kReadOnly |
      HitTestRequest::kIgnoreClipping |
      HitTestRequest::kIgnoreZeroOpacityObjects |
      HitTestRequest::kHitTestVisualOverflow | HitTestRequest::kListBased |
      HitTestRequest::kPenetratingList | HitTestRequest::kAvoidCache;
  HitTestLocation location(hit_rect);
  return frame->GetEventHandler().HitTestResultAtLocation(
      location, hit_type, video_element.GetLayoutObject(), true, hit_node_cb);
}

float ComputeArea(const PhysicalRect& rect) {
  return static_cast<float>(ToRoundedSize(rect.size).Area64());
}

bool HasEnoughVisibleAreaRemaining(float occluded_area,
                                   const PhysicalRect& video_element_rect,
                                   const int visibility_threshold) {
  return ComputeArea(video_element_rect) - occluded_area >=
         visibility_threshold;
}

constexpr char kComputeOccludingAreaDurationHistogram[] =
    "Media.MediaVideoVisibilityTracker.ComputeOcclusion.ComputeOccludingArea."
    "TotalDuration";

float ComputeOccludingArea(const Vector<SkIRect>& occluding_rects,
                           float video_element_area) {
  // Record the total time spent computing the occluding area.
  SCOPED_UMA_HISTOGRAM_TIMER_MICROS(kComputeOccludingAreaDurationHistogram);

  float occluding_area = 0.0;

  std::vector<SkIRect> sk_rects;
  for (const auto rect : occluding_rects) {
    sk_rects.push_back(rect);
  }

  SkRegion region;
  bool compute_area = region.setRects(sk_rects.data(), occluding_rects.size());

  if (!compute_area) {
    return occluding_area;
  }

  for (SkRegion::Iterator it(region); !it.done(); it.next()) {
    auto occluding_rect = it.rect();
    occluding_area +=
        ComputeArea(PhysicalRect(gfx::SkIRectToRect(occluding_rect)));

    if (occluding_area >= video_element_area) {
      return video_element_area;
    }
  }

  return occluding_area;
}

// Records various UMA metrics related to hit testing and occlusion. All metrics
// recorded by this method represent total counts/percentages after identifying
// whether the `VideoElement` visibility threshold is met (or not).
void RecordTotalCounts(const MediaVideoVisibilityTracker::Metrics& counts) {
  // Limit used to indicate whether a linear histogram will be recorded or not.
  // If any of the method parameters is <= kRecordLinearHistogramLimit, a linear
  // histogram will be recorded for that parameter.
  //
  // The limit is used to be able to get fine grained detail at the lower end of
  // the range. Once we know the overall distribution, future linear histograms
  // can be added as needed.
  const int kRecordLinearHistogramLimit = 101;

  //////////////////////////////////////////////////////////////////////////////
  // Record counts.

  // Record the total number of hit tested nodes that contribute to occlusion.
  UMA_HISTOGRAM_COUNTS_1000(
      "Media.MediaVideoVisibilityTracker."
      "HitTestedNodesContributingToOcclusionCount.ExponentialHistogram."
      "TotalCount",
      counts.total_hit_tested_nodes_contributing_to_occlusion);

  if (counts.total_hit_tested_nodes_contributing_to_occlusion <=
      kRecordLinearHistogramLimit) {
    UMA_HISTOGRAM_EXACT_LINEAR(
        "Media.MediaVideoVisibilityTracker."
        "HitTestedNodesContributingToOcclusionCount.LinearHistogram.TotalCount",
        counts.total_hit_tested_nodes_contributing_to_occlusion,
        kRecordLinearHistogramLimit);
  }

  // Record the total number of hit tested nodes.
  UMA_HISTOGRAM_COUNTS_1000(
      "Media.MediaVideoVisibilityTracker.HitTestedNodesCount."
      "ExponentialHistogram.TotalCount",
      counts.total_hit_tested_nodes);

  if (counts.total_hit_tested_nodes <= kRecordLinearHistogramLimit) {
    UMA_HISTOGRAM_EXACT_LINEAR(
        "Media.MediaVideoVisibilityTracker.HitTestedNodesCount.LinearHistogram."
        "TotalCount",
        counts.total_hit_tested_nodes, kRecordLinearHistogramLimit);
  }

  // Record the total number of hit tested nodes that are ignored due to not
  // being opaque.
  UMA_HISTOGRAM_COUNTS_1000(
      "Media.MediaVideoVisibilityTracker.IgnoredNodesNotOpaqueCount."
      "ExponentialHistogram.TotalCount",
      counts.total_ignored_nodes_not_opaque);

  if (counts.total_ignored_nodes_not_opaque <= kRecordLinearHistogramLimit) {
    UMA_HISTOGRAM_EXACT_LINEAR(
        "Media.MediaVideoVisibilityTracker.IgnoredNodesNotOpaqueCount."
        "LinearHistogram.TotalCount",
        counts.total_ignored_nodes_not_opaque, kRecordLinearHistogramLimit);
  }

  // Record the total number of hit tested nodes that are ignored due to being
  // in the shadow root and of user agent type.
  UMA_HISTOGRAM_COUNTS_1000(
      "Media.MediaVideoVisibilityTracker.IgnoredNodesUserAgentShadowRootCount."
      "ExponentialHistogram."
      "TotalCount",
      counts.total_ignored_nodes_user_agent_shadow_root);

  if (counts.total_ignored_nodes_user_agent_shadow_root <=
      kRecordLinearHistogramLimit) {
    UMA_HISTOGRAM_EXACT_LINEAR(
        "Media.MediaVideoVisibilityTracker."
        "IgnoredNodesUserAgentShadowRootCount.LinearHistogram.TotalCount",
        counts.total_ignored_nodes_user_agent_shadow_root,
        kRecordLinearHistogramLimit);
  }

  // Record the total number of occluding rects.
  UMA_HISTOGRAM_COUNTS_1000(
      "Media.MediaVideoVisibilityTracker.OccludingRectsCount."
      "ExponentialHistogram.TotalCount",
      counts.total_occluding_rects);

  if (counts.total_occluding_rects <= kRecordLinearHistogramLimit) {
    UMA_HISTOGRAM_EXACT_LINEAR(
        "Media.MediaVideoVisibilityTracker.OccludingRectsCount.LinearHistogram."
        "TotalCount",
        counts.total_occluding_rects, kRecordLinearHistogramLimit);
  }

  //////////////////////////////////////////////////////////////////////////////
  // Record percentages.

  int ignored_nodes_not_opaque_percentage = 0;
  int ignored_nodes_user_agent_shadow_root_percentage = 0;
  int total_hit_tested_nodes_contributing_to_occlusion_percentage = 0;

  if (counts.total_hit_tested_nodes != 0) {
    ignored_nodes_not_opaque_percentage =
        100 * counts.total_ignored_nodes_not_opaque /
        counts.total_hit_tested_nodes;
    ignored_nodes_user_agent_shadow_root_percentage =
        100 * counts.total_ignored_nodes_user_agent_shadow_root /
        counts.total_hit_tested_nodes;
    total_hit_tested_nodes_contributing_to_occlusion_percentage =
        100 * counts.total_hit_tested_nodes_contributing_to_occlusion /
        counts.total_hit_tested_nodes;
  }

  // Record the percentage of the total hit tested nodes that are ignored due to
  // not being opaque.
  UMA_HISTOGRAM_PERCENTAGE(
      "Media.MediaVideoVisibilityTracker.IgnoredNodesNotOpaque.Percentage",
      ignored_nodes_not_opaque_percentage);

  // Record the percentage of the total hit tested nodes that are ignored due to
  // being in the shadow root and of user agent type.
  UMA_HISTOGRAM_PERCENTAGE(
      "Media.MediaVideoVisibilityTracker.IgnoredNodesUserAgentShadowRoot."
      "Percentage",
      ignored_nodes_user_agent_shadow_root_percentage);

  // Record the percentage of the total hit tested nodes that contribute to
  // occlusion. total_hit_tested_nodes_contributing_to_occlusion_percentage
  UMA_HISTOGRAM_PERCENTAGE(
      "Media.MediaVideoVisibilityTracker."
      "NodesContributingToOcclusion.Percentage",
      total_hit_tested_nodes_contributing_to_occlusion_percentage);
}

const Vector<AtomicString>& FullscreenEventTypes() {
  static const base::NoDestructor<Vector<AtomicString>>
      fullscreen_change_event_types({event_type_names::kWebkitfullscreenchange,
                                     event_type_names::kFullscreenchange});
  return *fullscreen_change_event_types;
}

// Returns true if `target` has `listener` event listener registered.
bool HasEventListenerRegistered(EventTarget& target,
                                const AtomicString& event_type,
                                const EventListener* listener) {
  EventListenerVector* listeners = target.GetEventListeners(event_type);
  if (!listeners) {
    return false;
  }

  for (const auto& registered_listener : *listeners) {
    if (registered_listener->Callback() == listener) {
      return true;
    }
  }

  return false;
}

// Returns true if `type` is of content type, false otherwise.
//
// In the context of the `MediaVideoVisibilityTracker`, we consider a
// `DisplayItem::Type` to be of content type if it is used to draw content that
// is relevant to occlusion computations.
bool IsContentType(DisplayItem::Type type) {
  return !(type == DisplayItem::kFrameOverlay ||
           type == DisplayItem::kForeignLayerLinkHighlight ||
           type == DisplayItem::kForeignLayerViewportScroll ||
           type == DisplayItem::kForeignLayerViewportScrollbar);
}

// Returns true if `layout` is perceptually visible, false otherwise.
//
// In the context of `MediaVideoVisibilityTracker`, an element is considered
// perceptually visible if it and all of its ancestors have a non-zero opacity
// and its visibility style is set to visible.
bool IsPerceptuallyVisible(const LayoutObject* layout) {
  // Check if the element itself or any of its ancestors are styled to be
  // invisible. HasNonZeroEffectiveOpacity() is a pre-calculated check
  // performed during the PrePaint lifecycle phase.
  return layout && layout->HasNonZeroEffectiveOpacity() &&
         layout->Style().Visibility() == EVisibility::kVisible;
}

void RecordVideoOcclusionState(
    const HTMLVideoElement& video_element,
    const MediaVideoVisibilityTracker::OcclusionState& occlusion_state,
    bool has_sufficiently_visible_video,
    const int visibility_threshold) {
  std::ostringstream occluding_rects_stream;
  const auto& occluding_rects = occlusion_state.occluding_rects;

  for (wtf_size_t i = 0; i < occluding_rects.size(); ++i) {
    const auto& rect = gfx::SkIRectToRect(occluding_rects[i]);
    occluding_rects_stream << Format("[x: {}, y: {}, width: {}, height: {}]",
                                     rect.x(), rect.y(), rect.width(),
                                     rect.height());
    if (i < occluding_rects.size() - 1) {
      occluding_rects_stream << ", ";
    }
  }

  if (occluding_rects_stream.tellp() == 0) {
    occluding_rects_stream << "None";
  }

  const auto& intersection_rect = occlusion_state.intersection_rect;
  const String intersection_rect_string =
      intersection_rect.IsEmpty()
          ? "None"
          : Format("x: {}, y: {}, width: {}, height: {}",
                   intersection_rect.X().ToInt(), intersection_rect.Y().ToInt(),
                   intersection_rect.Width().ToInt(),
                   intersection_rect.Height().ToInt());

  const auto& video_element_rect = occlusion_state.video_element_rect;
  const String video_element_rect_string =
      video_element_rect.IsEmpty()
          ? "None"
          : Format("x: {}, y: {}, width: {}, height: {}",
                   video_element_rect.X().ToInt(),
                   video_element_rect.Y().ToInt(),
                   video_element_rect.Width().ToInt(),
                   video_element_rect.Height().ToInt());

  const String occlusion_state_string = Format(
      "has sufficiently visible video: {{{}}}, occluded area: {{{:.2f}}}, "
      "occluding rects: {{{}}}, intersection rect: {{{}}}, video element rect: "
      "{{{}}}, visibility threshold: {{{}}}",
      has_sufficiently_visible_video ? "True" : "False",
      occlusion_state.occluded_area, occluding_rects_stream.str(),
      intersection_rect_string.Ascii(), video_element_rect_string.Ascii(),
      visibility_threshold);

  video_element.RecordVideoOcclusionState(occlusion_state_string.Ascii());
}

}  // anonymous namespace

MediaVideoVisibilityTracker::MediaVideoVisibilityTracker(
    HTMLVideoElement& video,
    const int visibility_threshold,
    ReportContinuousVisibilityCb report_continuous_visibility_cb,
    base::TimeDelta hit_test_interval)
    : video_element_(video),
      visibility_threshold_(visibility_threshold),
      report_continuous_visibility_cb_(
          std::move(report_continuous_visibility_cb)),
      hit_test_interval_(hit_test_interval) {
  DCHECK_GT(visibility_threshold_, 0)
      << "Invalid threshold: " << visibility_threshold_;
  DCHECK_GE(hit_test_interval_, kMinimumAllowedHitTestInterval);
}

MediaVideoVisibilityTracker::~MediaVideoVisibilityTracker() {
  DCHECK(!tracker_attached_to_document_);
}

void MediaVideoVisibilityTracker::Attach() {
  const auto& video_element = VideoElement();
  auto* document = &video_element.GetDocument();
  auto* document_view = document->View();

  if (tracker_attached_to_document_) {
    DCHECK_EQ(tracker_attached_to_document_, document);
    return;
  }

  if (!video_element.isConnected() || !document_view) {
    return;
  }

  document_view->RegisterForLifecycleNotifications(this);
  MaybeAddFullscreenEventListeners();

  tracker_attached_to_document_ = document;
}

void MediaVideoVisibilityTracker::Detach() {
  if (!tracker_attached_to_document_) {
    return;
  }

  if (auto* view = tracker_attached_to_document_->View()) {
    view->UnregisterFromLifecycleNotifications(this);
  }

  MaybeRemoveFullscreenEventListeners();

  meets_visibility_threshold_ = false;
  tracker_attached_to_document_ = nullptr;
}

bool MediaVideoVisibilityTracker::HasActiveVisibilityRequests() const {
  return report_continuous_visibility_cb_ || on_demand_visibility_cb_ ||
         on_demand_visibility_ratio_cb_;
}

void MediaVideoVisibilityTracker::UpdateVisibilityTrackerState() {
  // If we don't have any active continuous visibility callbacks or pending
  // one-shot requests, we don't need the tracker. This ensures the tracker
  // dynamically detaches itself once its one-shot work (like a visibility
  // ratio report) is completed.
  if (!HasActiveVisibilityRequests()) {
    Detach();
    return;
  }

  const auto& video_element = VideoElement();

  // `fullscreen_element` is used to determine if any element within the
  // document is in fullscreen. This could be the video element itself, or any
  // other element.
  Element* fullscreen_element =
      Fullscreen::FullscreenElementFrom(video_element.GetDocument());

  if (video_element.GetWebMediaPlayer() &&
      video_element.GetExecutionContext() && !video_element.paused() &&
      !fullscreen_element) {
    Attach();
  } else {
    Detach();
  }
}

void MediaVideoVisibilityTracker::ElementDidMoveToNewDocument() {
  Detach();
}

void MediaVideoVisibilityTracker::Invoke(ExecutionContext* context,
                                         Event* event) {
  DCHECK(std::ranges::contains(FullscreenEventTypes(), event->type()));

  // Video is not loaded yet.
  if (VideoElement().getReadyState() < HTMLMediaElement::kHaveMetadata) {
    return;
  }

  UpdateVisibilityTrackerState();
}

void MediaVideoVisibilityTracker::MaybeAddFullscreenEventListeners() {
  auto& document = VideoElement().GetDocument();
  for (const auto& event_type : FullscreenEventTypes()) {
    // Ignore event listeners that have already been registered.
    if (HasEventListenerRegistered(document, event_type, this)) {
      continue;
    }
    document.addEventListener(event_type, this, true);
  }
}

void MediaVideoVisibilityTracker::MaybeRemoveFullscreenEventListeners() {
  DCHECK(tracker_attached_to_document_);
  auto& video_element = VideoElement();
  auto& document = VideoElement().GetDocument();

  if (video_element.isConnected() &&
      document == tracker_attached_to_document_) {
    return;
  }

  if (!video_element.isConnected()) {
    // Ignore event listeners that have already been removed.
    for (const auto& event_type : FullscreenEventTypes()) {
      if (!HasEventListenerRegistered(document, event_type, this)) {
        continue;
      }
      document.removeEventListener(event_type, this, true);
    }
  }

  if (document != tracker_attached_to_document_) {
    // Ignore event listeners that have already been removed.
    for (const auto& event_type : FullscreenEventTypes()) {
      if (!HasEventListenerRegistered(*tracker_attached_to_document_.Get(),
                                      event_type, this)) {
        continue;
      }
      tracker_attached_to_document_->removeEventListener(event_type, this,
                                                         true);
    }
  }
}

void MediaVideoVisibilityTracker::RequestVisibility(
    OnDemandRequestVisibilityCb request_visibility_callback) {
  // Latest requests take precedence over old ones. Therefore, if we had a
  // pending request, we simply run the current callback with `false` and store
  // the new one.
  if (on_demand_visibility_cb_) {
    std::move(on_demand_visibility_cb_).Run(false);
  }

  on_demand_visibility_cb_ = std::move(request_visibility_callback);
  Attach();
  MaybeComputeVisibility(ShouldReportVisibility::kNo);
}

void MediaVideoVisibilityTracker::RequestVisibilityRatio(
    OnDemandRequestVisibilityRatioCb callback) {
  on_demand_visibility_ratio_cb_ = std::move(callback);
  Attach();
  MaybeComputeVisibilityRatio();
}

const MediaVideoVisibilityTracker::ClientIdsSet
MediaVideoVisibilityTracker::GetClientIdsSet(
    DisplayItemClientId start_after_display_item_client_id) const {
  SCOPED_UMA_HISTOGRAM_TIMER(
      "Media.MediaVideoVisibilityTracker.GetClientIdsSet.SetConstruction."
      "TotalDuration");

  auto* document_view = VideoElement().GetDocument().View();

  if (!document_view) {
    return {};
  }

  LocalFrameView::InvalidationDisallowedScope invalidation_disallowed(
      *document_view);

  const auto& paint_artifact = document_view->GetPaintArtifact();
  const DisplayItemList& display_item_list =
      paint_artifact.GetDisplayItemList();
  if (display_item_list.IsEmpty()) {
    return {};
  }

  std::optional<wtf_size_t> start_index =
      FindFirstDisplayItem(paint_artifact, start_after_display_item_client_id);
  if (!start_index) {
    return {};
  }

  // Skip DisplayItem with `start_after_display_item_client_id`
  // DisplayItemClientId.
  wtf_size_t begin_index = *start_index + 1;
  wtf_size_t end_index = display_item_list.size();
  if (begin_index >= end_index) {
    return {};
  }

  // TODO(crbug.com/40275580): Remove `IsContentType` method, if the set size is
  // not significantly reduced.
  //
  // Ignore display items that are not of content type.
  // This is strictly an optimization, in an attempt to reduce the resulting set
  // size.
  //
  // We start at the end of the list, since the `DisplayItemList` entries are
  // stored in paint order. `DisplayItem` s that are not of content type can
  // still appear in other locations within the list, however for most cases,
  // these `DisplayItem` types are painted last.
  int not_content_type_count = 0;
  while (end_index > begin_index &&
         !IsContentType(display_item_list[end_index - 1].GetType())) {
    not_content_type_count++;
    end_index--;
  }
  UMA_HISTOGRAM_COUNTS_10000(
      "Media.MediaVideoVisibilityTracker.GetClientIdsSet.NotContentTypeCount."
      "TotalCount",
      not_content_type_count);

  if (begin_index == end_index) {
    return {};
  }

  // TODO(crbug.com/581487258): Determine whether to count only opaque content
  // (`PaintedContent::kOpaque`) as hiding the video, so that a translucent
  // scrim doesn't.
  MediaVideoVisibilityTracker::ClientIdsSet set = CollectPaintedClientIds(
      paint_artifact, begin_index, end_index, PaintedContent::kAny);

  int set_size = base::saturated_cast<int>(set.size());
  UMA_HISTOGRAM_COUNTS_10000(
      "Media.MediaVideoVisibilityTracker.GetClientIdsSet.ItemsInSetCount."
      "TotalCount",
      set_size);

  int not_content_type_percentage = 0;
  if (set_size > 0) {
    not_content_type_percentage = 100 * not_content_type_count / set_size;
  }
  UMA_HISTOGRAM_PERCENTAGE(
      "Media.MediaVideoVisibilityTracker.GetClientIdsSet.NotContentType."
      "Percentage",
      not_content_type_percentage);

  return set;
}

ListBasedHitTestBehavior MediaVideoVisibilityTracker::ComputeOcclusion(
    HitTestOcclusionTracker& occlusion_tracker,
    Metrics& counts,
    const Node& node,
    const PhysicalRect*,
    const gfx::QuadF*,
    const cc::Region*) {
  counts.total_hit_tested_nodes++;

  switch (occlusion_tracker.GetHitNodeOcclusion(node)) {
    case HitNodeOcclusion::kTarget:
      return kStopHitTesting;
    // Ignore nodes with a containing shadow root of type
    // ShadowRootType::kUserAgent (e.g Video Controls).
    case HitNodeOcclusion::kInUserAgentShadowTree:
      counts.total_ignored_nodes_user_agent_shadow_root++;
      return kContinueHitTesting;
    // Ignore nodes that are not opaque. We are only interested on evaluating
    // nodes that visually occlude the video, as seen by the user.
    case HitNodeOcclusion::kZeroOpacity:
      counts.total_ignored_nodes_not_opaque++;
      return kContinueHitTesting;
    // Ignore nodes that do not produce any visual content.
    case HitNodeOcclusion::kSeeThrough:
      return kContinueHitTesting;
    case HitNodeOcclusion::kOccluding:
      break;
  }

  // Only account for the intersection of |node_rect| BoundingBox with
  // |occlusion_state_.intersection_rect|. Note that BoundingBox represents an
  // approximation of the total area that is painted. The actual painted area
  // can be larger (e.g., if the object paints drop shadows), or smaller (e.g.,
  // if the object is clipped).
  PhysicalRect node_rect = node.BoundingBox();
  node_rect.Intersect(occlusion_state_.intersection_rect);

  // Add the current occluding node rect to `occlusion_state_.occluding_rects`
  // and compute the total occluded area.
  const gfx::Rect occluding_rect = ToPixelSnappedRect(node_rect);
  occlusion_state_.occluding_rects.push_back(
      gfx::RectToSkIRect(occluding_rect));
  {
    // Record the total time spent computing the occluding area.
    SCOPED_UMA_HISTOGRAM_TIMER_MICROS(kComputeOccludingAreaDurationHistogram);
    occlusion_tracker.AddOccludedRect(occluding_rect);
    occlusion_state_.occluded_area = occlusion_tracker.OccludedArea();
  }

  counts.total_hit_tested_nodes_contributing_to_occlusion++;

  if (HasEnoughVisibleAreaRemaining(occlusion_state_.occluded_area,
                                    occlusion_state_.video_element_rect,
                                    visibility_threshold_)) {
    return kContinueHitTesting;
  }

  return kStopHitTesting;
}

HitTestOcclusionTracker MediaVideoVisibilityTracker::CreateOcclusionTracker()
    const {
  // Without painted content to rely on, any node is deemed to paint.
  std::optional<ClientIdsSet> client_ids_set =
      GetClientIdsSet(VideoElement().GetLayoutObject()->Id());
  if (client_ids_set->empty()) {
    client_ids_set.reset();
  }
  HitTestOcclusionTracker occlusion_tracker(VideoElement(),
                                            std::move(client_ids_set));

  // The area occluded by the viewport is hidden too.
  for (const SkIRect& rect : occlusion_state_.occluding_rects) {
    occlusion_tracker.AddOccludedRect(gfx::SkIRectToRect(rect));
  }
  return occlusion_tracker;
}

bool MediaVideoVisibilityTracker::MeetsVisibilityThreshold(
    Metrics& counts,
    const PhysicalRect& rect) {
  HitTestOcclusionTracker occlusion_tracker = CreateOcclusionTracker();

  {
    // Record the total time spent computing occlusion.
    SCOPED_UMA_HISTOGRAM_TIMER(
        "Media.MediaVideoVisibilityTracker.ComputeOcclusion.TotalDuration");

    HitTestResult result(HitTestForOcclusionRatio(
        VideoElement(), rect,
        BindRepeating(&MediaVideoVisibilityTracker::ComputeOcclusion,
                      WrapPersistent(this), std::ref(occlusion_tracker),
                      std::ref(counts))));
  }

  return HasEnoughVisibleAreaRemaining(occlusion_state_.occluded_area,
                                       occlusion_state_.video_element_rect,
                                       visibility_threshold_);
}

bool MediaVideoVisibilityTracker::ComputeVisibility() {
  if (!IsPerceptuallyVisible(VideoElement().GetLayoutObject())) {
    return false;
  }

  ComputeAreaOccludedByViewport(
      *tracker_attached_to_document_->GetFrame()->View());

  auto intersection_area = ComputeArea(occlusion_state_.intersection_rect);

  // Return early if the area of the video that intersects with the view is
  // below |visibility_threshold_|.
  if (intersection_area < visibility_threshold_) {
    return false;
  }

  Metrics counts;
  bool meets_visibility_threshold =
      MeetsVisibilityThreshold(counts, occlusion_state_.intersection_rect);

  counts.total_occluding_rects =
      base::saturated_cast<int>(occlusion_state_.occluding_rects.size());
  RecordTotalCounts(counts);

  return meets_visibility_threshold;
}

double MediaVideoVisibilityTracker::ComputeVisibilityRatio() {
  if (!IsPerceptuallyVisible(VideoElement().GetLayoutObject())) {
    return 0.0;
  }

  ComputeAreaOccludedByViewport(
      *tracker_attached_to_document_->GetFrame()->View());

  auto total_area = ComputeArea(occlusion_state_.video_element_rect);
  if (total_area <= 0.0f) {
    return 0.0;
  }

  auto intersection_area = ComputeArea(occlusion_state_.intersection_rect);
  if (intersection_area > 0.0f) {
    Metrics counts;
    HitTestOcclusionTracker occlusion_tracker = CreateOcclusionTracker();

    {
      // The hit test triggers the `ComputeOcclusion` callback for each hit
      // node, which accumulates the occluding rects in `occlusion_state_`. The
      // `HitTestResult` is not used directly.
      HitTestResult result(HitTestForOcclusionRatio(
          VideoElement(), occlusion_state_.intersection_rect,
          BindRepeating(&MediaVideoVisibilityTracker::ComputeOcclusion,
                        WrapPersistent(this), std::ref(occlusion_tracker),
                        std::ref(counts))));
    }
  }

  occlusion_state_.occluded_area =
      ComputeOccludingArea(occlusion_state_.occluding_rects, total_area);

  float visible_area = total_area - occlusion_state_.occluded_area;
  return std::max(0.0f, visible_area) / total_area;
}

void MediaVideoVisibilityTracker::ComputeAreaOccludedByViewport(
    const LocalFrameView& local_frame_view) {
  DCHECK(VideoElement().GetLayoutObject());

  occlusion_state_ = {};
  LayoutBox* box = To<LayoutBox>(VideoElement().GetLayoutObject());
  gfx::Rect bounds(box->AbsoluteBoundingBoxRect());

  gfx::Rect content_bounds;
  if (auto* layout_video =
          DynamicTo<LayoutVideo>(VideoElement().GetLayoutObject())) {
    PhysicalRect content_rect = layout_video->ReplacedContentRect();
    content_bounds = VideoElement().GetDocument().View()->FrameToViewport(
        ToEnclosingRect(layout_video->LocalToAbsoluteRect(content_rect)));
    content_bounds.Intersect(bounds);
  }

  // Fallback to using the video element bounds, if the computed
  // `content_bounds` is empty.
  if (content_bounds.IsEmpty()) {
    content_bounds = bounds;
  }

  gfx::Rect viewport_in_root_frame = ToEnclosingRect(
      local_frame_view.GetFrame().GetPage()->GetVisualViewport().VisibleRect());
  gfx::Rect absolute_viewport(
      local_frame_view.ConvertFromRootFrame(viewport_in_root_frame));

  // `intersection_rect` is the area of the video element that intersects with
  // the viewport.
  occlusion_state_.intersection_rect =
      PhysicalRect(IntersectRects(absolute_viewport, content_bounds));

  // `video_element_rect` is the total area of the video element.
  occlusion_state_.video_element_rect = PhysicalRect(content_bounds);

  // Compute the VideoElement area that is occluded by the viewport, if any.
  SkRegion region;
  region.setRect(gfx::RectToSkIRect(content_bounds));
  if (region.op(gfx::RectToSkIRect(absolute_viewport),
                SkRegion::kDifference_Op)) {
    for (SkRegion::Iterator it(region); !it.done(); it.next()) {
      auto occluding_rect = it.rect();
      occlusion_state_.occluding_rects.push_back(occluding_rect);
    }
  }

  occlusion_state_.occluded_area =
      ComputeOccludingArea(occlusion_state_.occluding_rects,
                           ComputeArea(occlusion_state_.video_element_rect));
}

void MediaVideoVisibilityTracker::MaybeComputeVisibility(
    ShouldReportVisibility should_report_visibility) {
  if (!HasValidFrameAndLayout()) {
    if (on_demand_visibility_cb_) {
      RecordVideoOcclusionState(VideoElement(), occlusion_state_, false,
                                visibility_threshold_);
      std::move(on_demand_visibility_cb_).Run(false);
    }
    return;
  }

  if (!IsPaintClean()) {
    // If we have a pending visibility request, run it now with the cached
    // `meets_visibility_threshold_` value.
    if (on_demand_visibility_cb_) {
      RecordVideoOcclusionState(VideoElement(), occlusion_state_,
                                meets_visibility_threshold_,
                                visibility_threshold_);
      std::move(on_demand_visibility_cb_).Run(meets_visibility_threshold_);
    }
    return;
  }

  SCOPED_UMA_HISTOGRAM_TIMER(
      "Media.MediaVideoVisibilityTracker.UpdateTime.TotalDuration");

  meets_visibility_threshold_ = ComputeVisibility();
  if (should_report_visibility == ShouldReportVisibility::kYes) {
    if (report_continuous_visibility_cb_) {
      report_continuous_visibility_cb_.Run(meets_visibility_threshold_);
    }
  }
  if (on_demand_visibility_cb_) {
    RecordVideoOcclusionState(VideoElement(), occlusion_state_,
                              meets_visibility_threshold_,
                              visibility_threshold_);
    std::move(on_demand_visibility_cb_).Run(meets_visibility_threshold_);
  }
}

void MediaVideoVisibilityTracker::MaybeComputeVisibilityRatio() {
  if (!on_demand_visibility_ratio_cb_ || !HasValidFrameAndLayout() ||
      !IsPaintClean()) {
    return;
  }

  last_visibility_ratio_ = ComputeVisibilityRatio();
  std::move(on_demand_visibility_ratio_cb_).Run(last_visibility_ratio_);

  // Detach if no continuous reporting is needed, and we don't have a pending
  // visibility request.
  if (!HasActiveVisibilityRequests()) {
    Detach();
  }
}

void MediaVideoVisibilityTracker::DidFinishLifecycleUpdate(
    const LocalFrameView& local_frame_view) {
  const auto now = base::TimeTicks::Now();
  if ((now - last_hit_test_timestamp_ < hit_test_interval_) &&
      !on_demand_visibility_cb_ && !on_demand_visibility_ratio_cb_) {
    return;
  }

  if (!VideoElement().GetLayoutObject()) {
    return;
  }

  MaybeComputeVisibilityRatio();
  if (!tracker_attached_to_document_) {
    // If the ratio request was the only active request, the tracker will have
    // detached itself during `MaybeComputeVisibilityRatio`.
    return;
  }

  // We need to check if the interval has passed again, as we could have entered
  // this method solely to handle a ratio request.
  if ((now - last_hit_test_timestamp_ >= hit_test_interval_) ||
      on_demand_visibility_cb_) {
    last_hit_test_timestamp_ = now;
    MaybeComputeVisibility(ShouldReportVisibility::kYes);
  }
}

bool MediaVideoVisibilityTracker::HasValidFrameAndLayout() const {
  return tracker_attached_to_document_ &&
         tracker_attached_to_document_->GetFrame()->IsOutermostMainFrame() &&
         VideoElement().GetLayoutObject();
}

bool MediaVideoVisibilityTracker::IsPaintClean() const {
  return VideoElement().GetDocument().Lifecycle().GetState() ==
         DocumentLifecycle::kPaintClean;
}

void MediaVideoVisibilityTracker::Trace(Visitor* visitor) const {
  NativeEventListener::Trace(visitor);
  visitor->Trace(video_element_);
  visitor->Trace(tracker_attached_to_document_);
}

}  // namespace blink
