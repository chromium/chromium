// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/content_extraction/ai_page_content_agent.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>
#include <utility>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/trace_id_helper.h"
#include "mojo/public/cpp/base/big_buffer.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom-blink.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom-forward.h"
#include "third_party/blink/renderer/core/accessibility/ax_object_cache.h"
#include "third_party/blink/renderer/core/css/properties/longhands.h"
#include "third_party/blink/renderer/core/display_lock/display_lock_document_state.h"
#include "third_party/blink/renderer/core/dom/attribute.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/dom_node_ids.h"
#include "third_party/blink/renderer/core/dom/dom_token_list.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/events/event.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/qualified_name.h"
#include "third_party/blink/renderer/core/dom/space_split_string.h"
#include "third_party/blink/renderer/core/dom/text.h"
#include "third_party/blink/renderer/core/dom/tree_scope.h"
#include "third_party/blink/renderer/core/editing/editing_utilities.h"
#include "third_party/blink/renderer/core/editing/frame_selection.h"
#include "third_party/blink/renderer/core/editing/ime/edit_context.h"
#include "third_party/blink/renderer/core/editing/ime/input_method_controller.h"
#include "third_party/blink/renderer/core/editing/selection_template.h"
#include "third_party/blink/renderer/core/editing/serializers/markup_formatter.h"
#include "third_party/blink/renderer/core/execution_context/security_context.h"
#include "third_party/blink/renderer/core/exported/web_view_impl.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/visual_viewport.h"
#include "third_party/blink/renderer/core/html/custom/element_internals.h"
#include "third_party/blink/renderer/core/html/custom_password_heuristics.h"
#include "third_party/blink/renderer/core/html/forms/html_form_control_element.h"
#include "third_party/blink/renderer/core/html/forms/html_form_control_element_with_state.h"
#include "third_party/blink/renderer/core/html/forms/html_form_element.h"
#include "third_party/blink/renderer/core/html/forms/html_input_element.h"
#include "third_party/blink/renderer/core/html/forms/html_label_element.h"
#include "third_party/blink/renderer/core/html/forms/html_option_element.h"
#include "third_party/blink/renderer/core/html/forms/html_select_element.h"
#include "third_party/blink/renderer/core/html/forms/option_list.h"
#include "third_party/blink/renderer/core/html/forms/step_range.h"
#include "third_party/blink/renderer/core/html/forms/text_control_element.h"
#include "third_party/blink/renderer/core/html/html_anchor_element.h"
#include "third_party/blink/renderer/core/html/html_details_element.h"
#include "third_party/blink/renderer/core/html/html_dialog_element.h"
#include "third_party/blink/renderer/core/html/html_head_element.h"
#include "third_party/blink/renderer/core/html/html_image_element.h"
#include "third_party/blink/renderer/core/html/html_meta_element.h"
#include "third_party/blink/renderer/core/html/html_summary_element.h"
#include "third_party/blink/renderer/core/html/media/html_video_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/input/event_handler.h"
#include "third_party/blink/renderer/core/keywords.h"
#include "third_party/blink/renderer/core/layout/adjust_for_absolute_zoom.h"
#include "third_party/blink/renderer/core/layout/geometry/physical_rect.h"
#include "third_party/blink/renderer/core/layout/inline/inline_item.h"
#include "third_party/blink/renderer/core/layout/inline/inline_item_span.h"
#include "third_party/blink/renderer/core/layout/inline/inline_node_data.h"
#include "third_party/blink/renderer/core/layout/inline/offset_mapping.h"
#include "third_party/blink/renderer/core/layout/layout_block_flow.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/layout/layout_embedded_content.h"
#include "third_party/blink/renderer/core/layout/layout_html_canvas.h"
#include "third_party/blink/renderer/core/layout/layout_iframe.h"
#include "third_party/blink/renderer/core/layout/layout_image.h"
#include "third_party/blink/renderer/core/layout/layout_image_resource.h"
#include "third_party/blink/renderer/core/layout/layout_media.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/layout/layout_text_fragment.h"
#include "third_party/blink/renderer/core/layout/layout_video.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/layout/map_coordinates_flags.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_image.h"
#include "third_party/blink/renderer/core/layout/svg/layout_svg_root.h"
#include "third_party/blink/renderer/core/layout/table/layout_table.h"
#include "third_party/blink/renderer/core/layout/table/layout_table_caption.h"
#include "third_party/blink/renderer/core/layout/table/layout_table_row.h"
#include "third_party/blink/renderer/core/layout/table/layout_table_section.h"
#include "third_party/blink/renderer/core/loader/resource/image_resource_content.h"
#include "third_party/blink/renderer/core/mathml/mathml_anchor_element.h"
#include "third_party/blink/renderer/core/mathml/mathml_element.h"
#include "third_party/blink/renderer/core/mathml_names.h"
#include "third_party/blink/renderer/core/page/chrome_client.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/page/page_animator.h"
#include "third_party/blink/renderer/core/paint/clip_path_clipper.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/script_tools/model_context.h"
#include "third_party/blink/renderer/core/script_tools/model_context_supplement.h"
#include "third_party/blink/renderer/core/style/computed_style.h"
#include "third_party/blink/renderer/core/style/computed_style_constants.h"
#include "third_party/blink/renderer/core/svg/svg_element.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/core/url/url_utils.h"
#include "third_party/blink/renderer/core/xlink_names.h"
#include "third_party/blink/renderer/modules/accessibility/ax_node_object.h"
#include "third_party/blink/renderer/modules/accessibility/ax_object.h"
#include "third_party/blink/renderer/modules/content_extraction/ai_page_content_debug_utils.h"
#include "third_party/blink/renderer/platform/geometry/infinite_int_rect.h"
#include "third_party/blink/renderer/platform/geometry/layout_unit.h"
#include "third_party/blink/renderer/platform/graphics/image.h"
#include "third_party/blink/renderer/platform/graphics/visual_rect_flags.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_vector.h"
#include "third_party/blink/renderer/platform/image-decoders/image_decoder.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_response.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"
#include "third_party/blink/renderer/platform/text/text_break_iterator.h"
#include "third_party/blink/renderer/platform/web_test_support.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/widget/frame_widget.h"
#include "third_party/blink/renderer/platform/wtf/decimal.h"
#include "third_party/blink/renderer/platform/wtf/shared_buffer.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/character_names.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"
#include "third_party/blink/renderer/platform/wtf/text/string_to_number.h"
#include "third_party/blink/renderer/platform/wtf/text/string_view.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"
#include "ui/accessibility/ax_role_properties.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/rect_conversions.h"

namespace blink {
#if DCHECK_IS_ON()
bool IsVisualViewportAlignedWithLayoutViewport(Document& document,
                                               LocalFrameView& view) {
  VisualViewport& visual_viewport = document.GetPage()->GetVisualViewport();
  PaintLayerScrollableArea* layout_viewport = view.LayoutViewport();

  // "Layout viewport" vs "visual viewport" terminology:
  // `docs/website/site/developers/design-documents/blink-coordinate-spaces/`
  // "visual viewport" APIs:
  // `third_party/blink/renderer/core/frame/visual_viewport.h`

  // If the scroll offsets differ, the viewports are not aligned.
  if (visual_viewport.GetScrollOffset() != layout_viewport->GetScrollOffset()) {
    return false;
  }

  // A non-zero browser-controls adjustment (e.g. mobile toolbar show/hide)
  // shifts the visual-viewport coordinate space even if the scroll offsets
  // match, so treat that as misaligned for these DCHECKs.
  if (visual_viewport.BrowserControlsAdjustment() != 0.f) {
    return false;
  }

  // If pinch-zoom is active (scale != 1), the visual viewport is transformed
  // relative to the layout viewport.
  if (visual_viewport.Scale() != 1.f) {
    return false;
  }

  return true;
}

class AutoBuildHelper final : public NativeEventListener {
 public:
  explicit AutoBuildHelper(AIPageContentAgent& agent) : agent_(agent) {}

  void Trace(Visitor* visitor) const override {
    EventListener::Trace(visitor);
    visitor->Trace(agent_);
  }

  void StartListening() {
    AIPageContentAgent* agent = agent_.Get();
    if (!agent) {
      return;
    }
    Document* document = agent->GetSupplementable();
    if (!document || listener_registered_) {
      return;
    }
    document->addEventListener(event_type_names::kDOMContentLoaded, this,
                               false);
    listener_registered_ = true;
  }

  void Invoke(ExecutionContext* execution_context, Event* event) override {
    DCHECK(execution_context->IsWindow());

    LocalDOMWindow& window = *To<LocalDOMWindow>(execution_context);
    Document& document = *window.document();
    AIPageContentAgent* agent = agent_.Get();
    if (!agent || agent->GetSupplementable() != &document) {
      return;
    }
    RunAfterDOMContentLoaded();
  }

  void RunAfterDOMContentLoaded() {
    AIPageContentAgent* agent = agent_.Get();
    if (!agent) {
      return;
    }
    Document* document = agent->GetSupplementable();
    if (!document) {
      return;
    }
    // When tracing is active (e.g. inspector-protocol tracing tests like
    // http/tests/inspector-protocol/tracing/rendering.js), APC auto-build can
    // trigger the list-based hit test used for actionable extraction. Inspector
    // tracing records list-based hit tests with `listBased`/`rect` fields
    // instead of `nodeId`/`nodeName`, which changes rendering-expected.txt.
    // Skip auto- build to keep those tests stable.
    if (base::TrackEvent::IsEnabled()) {
      return;
    }

    // Reuse the common APC request path so lifecycle handling matches mojo
    // calls.
    LOG(INFO) << "\n" << agent->DumpContentNodeTreeForTest();
  }

 private:
  Member<AIPageContentAgent> agent_;
  bool listener_registered_ = false;
};
#endif  // DCHECK_IS_ON()

namespace {

// If a corresponding iOS APC change needs to be done as a follow-up, please
// add a TODO and/or file a bug to track the work.
// LINT.IfChange(AIPageContentExtractionHelpers)
String ReplaceUnpairedSurrogates(const StringView& node_text) {
  if (!RuntimeEnabledFeatures::AIPageContentConvertNodeTextToUtf8Enabled()) {
    return node_text.ToString();
  }

  if (node_text.IsNull() || node_text.empty()) {
    return node_text.ToString();
  }

  // These strings need to be converted between formats (mojom, protobuf, etc)
  // that might have varying tolerances for encoding jank, so we should
  // sanitize them as much as possible. DOM strings may contain unpaired
  // surrogates, which are a UTF-16 construct and not technically valid
  // Unicode. Calling Utf8() here with kStrictReplacingErrors will replace
  // unpaired surrogates with the default Unicode replacement character, which
  // means that downstream consumers can correctly move between encodings
  // (UTF-8, etc).
  //
  // But Utf8() conversion returns a std::string, so we need to convert back
  // to a blink::String for Blink usage.
  //
  // Strings that are already in 8 bit representation (like Latin1 encoding)
  // can't contain unpaired surrogates, so we can return those transparently.
  if (node_text.Is8Bit()) {
    return node_text.ToString();
  }

  return String::FromUtf8(
      node_text.Utf8(Utf8ConversionMode::kStrictReplacingErrors));
}

String ConvertNodeTextToUtf8(const AtomicString& node_text) {
  return ReplaceUnpairedSurrogates(node_text);
}

// Coordinate mapping flags
// - Viewport mapping: positions relative to the window/viewport origin.
constexpr MapCoordinatesFlags kMapToViewportFlags = {
    MapCoordinatesMode::kTraverseDocumentBoundaries,
    MapCoordinatesMode::kApplyRemoteViewportTransform};

constexpr float kHeading1FontSizeMultiplier = 2;
constexpr float kHeading3FontSizeMultiplier = 1.17;
constexpr float kHeading5FontSizeMultiplier = 0.83;
constexpr float kHeading6FontSizeMultiplier = 0.67;

// Computes the visible portion of a LayoutObject's bounding box.
//
// This function calculates what part of the object is actually visible in the
// viewport, taking into account:
// - The object's local bounding box (its natural size and position)
// - Viewport clipping (objects outside the viewport are clipped)
// - Scroll offsets (objects scrolled out of view are clipped)
// - CSS overflow clipping from ancestor containers
//
// The returned rectangle is in viewport coordinates (relative to the top-left
// of the visible area), which is why coordinates are always >= 0.
//
// When |local_bounding_box_out| is provided, populate it with the local-space
// bounding box used as input to the visual-rect mapping. This lets callers
// reuse the same local geometry for unclipped mapping without duplicating the
// clip-path/LocalBoundingBoxRectForAccessibility selection logic.
gfx::Rect ComputeVisibleBoundingBox(
    const LayoutObject& object,
    VisualRectFlags visual_rect_flags,
    gfx::RectF* local_bounding_box_out = nullptr) {
  // Layout must be complete before computing bounding boxes.
  DCHECK(object.GetDocument().Lifecycle().GetState() >=
         DocumentLifecycle::kLayoutClean)
      << "ComputeVisibleBoundingBox only works when layout is complete";

  // Get the object's local bounding box before viewport clipping.
  gfx::RectF local_object_rect =
      ClipPathClipper::LocalClipPathBoundingBox(object).value_or(
          object.LocalBoundingBoxRectForAccessibility(
              LayoutObject::IncludeDescendants(false)));
  if (local_bounding_box_out) {
    *local_bounding_box_out = local_object_rect;
  }

  // Transform the local bounding box to viewport coordinates, applying:
  // 1. All CSS transforms (translate, scale, rotate, etc.)
  // 2. Scroll offsets from all ancestor scroll containers
  // 3. Clipping from overflow:hidden containers
  // 4. Viewport clipping (anything outside the viewport is clipped)
  //
  // The nullptr ancestor means "map to the root of the document". When used
  // with `visual_rect_flags` from GetVisualRectFlags(), this gives us visual
  // viewport-relative coordinates, but clips to the layout viewport -- a
  // potential source of confusion.
  // TODO(khushalsagar): It might be more optimal to derive this from output of
  // paint.
  gfx::RectF visual_viewport_relative_rect = local_object_rect;
  object.MapToVisualRectInAncestorSpace(nullptr, visual_viewport_relative_rect,
                                        visual_rect_flags);

  // Why do we clamp/intersect after MapToVisualRectInAncestorSpace()?
  //
  // Visual vs layout viewport: the visual viewport can be offset relative to
  // the layout viewport (for example while browser controls animate during
  // scroll on mobile, or during pinch-zoom).
  //
  // In that situation, visual-rect mapping can legitimately return negative
  // coordinates even after viewport clipping. The visual viewport origin is no
  // longer at the layout viewport origin.
  //
  // APC's `visible_bounding_box` is defined to be viewport-relative with a
  // (0, 0) origin. Intersect with the local-root viewport to normalize into
  // that coordinate space and keep geometry DCHECKs from firing on valid
  // layouts.
  //
  // This is intentionally done here because MapToVisualRectInAncestorSpace()
  // clips in layout-viewport space before applying the visual-viewport
  // transform, so negative coordinates are a valid outcome for some viewport
  // configurations.
  //
  // For local subframes, the mapped rect is in local-root (main-frame)
  // coordinates, so clamp against the local-root viewport instead of the
  // subframe viewport.
  // TODO(crbug.com/474330989): Consider clamping to the visual viewport size
  // instead of the layout viewport size if those dimensions can diverge.
  if (RuntimeEnabledFeatures::AIPageContentVisualViewportClampEnabled()) {
    if (LocalFrameView* view = object.GetDocument().View()) {
      LocalFrame* frame = object.GetDocument().GetFrame();
      LocalFrameView* root_view =
          frame ? frame->LocalFrameRoot().View() : nullptr;
      LocalFrameView* viewport_view = root_view ? root_view : view;
      // `visual_viewport_relative_rect` is produced by
      // MapToVisualRectInAncestorSpace() in visual-viewport-relative
      // BlinkSpace: device pixels, which include the page zoom. Clamp against
      // the viewport's size in that same space, which is
      // LocalFrameView::GetLayoutSize(). ViewportWidth() and ViewportHeight()
      // are that size in CSS pixels, and those are only DIPs, which
      // FrameWidget::DIPsToBlinkSpace() could convert back, while the page is
      // not zoomed.
      const gfx::RectF local_root_viewport_rect_in_blink_space{
          gfx::SizeF(viewport_view->GetLayoutSize())};

#if DCHECK_IS_ON()
      gfx::RectF unclamped_rect = visual_viewport_relative_rect;

      const bool can_clamp_to_viewport =
          !frame || frame->LocalFrameRoot().IsMainFrame();
      if (can_clamp_to_viewport && frame && frame->IsMainFrame()) {
        const bool is_viewport_aligned =
            IsVisualViewportAlignedWithLayoutViewport(object.GetDocument(),
                                                      *viewport_view);
        if (is_viewport_aligned) {
          // When the visual viewport matches the layout viewport, the mapping
          // is expected to already be viewport-relative. Clamping should be a
          // no-op. We DCHECK this to detect any future cases where the mapping
          // still yields negative coordinates, which would indicate another
          // layout/visual-viewport discrepancy that APC should account for.
          DCHECK_GE(unclamped_rect.x(),
                    local_root_viewport_rect_in_blink_space.x());
          DCHECK_GE(unclamped_rect.y(),
                    local_root_viewport_rect_in_blink_space.y());
        }
      }
#endif
      // Skip clamping for out-of-process iframes because their geometry is
      // reported in main-frame coordinates, while the local viewport is
      // iframe-relative and would incorrectly zero out visible rects.
      if (!frame || frame->LocalFrameRoot().IsMainFrame()) {
        visual_viewport_relative_rect.Intersect(
            local_root_viewport_rect_in_blink_space);
      }
    }
  }

  gfx::Rect visible_box_in_viewport_coords =
      ToEnclosingRect(visual_viewport_relative_rect);

#if DCHECK_IS_ON()
  if (RuntimeEnabledFeatures::AIPageContentCheckGeometryEnabled()) {
    // The visible bounding box should always have non-negative coordinates
    // since it's relative to the viewport. Negative coordinates would indicate
    // a bug in the coordinate transformation.
    CHECK_GE(visible_box_in_viewport_coords.x(), 0)
        << "Visible bounding box should be viewport-relative with x >= 0, got: "
        << visible_box_in_viewport_coords.ToString()
        << " for object: " << object;
    CHECK_GE(visible_box_in_viewport_coords.y(), 0)
        << "Visible bounding box should be viewport-relative with y >= 0, got: "
        << visible_box_in_viewport_coords.ToString()
        << " for object: " << object;
  }
#endif

  return visible_box_in_viewport_coords;
}

gfx::Rect ComputeOuterBoundingBox(const LayoutObject& object) {
  const std::optional<gfx::RectF> clip_path_box =
      ClipPathClipper::LocalClipPathBoundingBox(object);

  if (clip_path_box.has_value()) {
    gfx::QuadF absolute_quad = object.LocalToAbsoluteQuad(
        gfx::QuadF(clip_path_box.value()), kMapToViewportFlags);
    return gfx::ToEnclosingRect(absolute_quad.BoundingBox());
  }

  gfx::Rect absolute_box = object.AbsoluteBoundingBoxRect(kMapToViewportFlags);
  // Normalize empty boxes to make test results easier to read.
  return absolute_box.IsEmpty() ? gfx::Rect() : absolute_box;
}

bool IsUnboundedOrSaturatedViewportRect(const gfx::Rect& rect) {
  // `InfiniteIntRect()` is a sentinel used for "unknown/unbounded" clip rects.
  if (rect == InfiniteIntRect()) {
    return true;
  }

  // When geometry is too large to represent in LayoutUnits, mapping paths that
  // go through PhysicalRect/LayoutUnit can clamp/saturate. Those saturated
  // rects are also "unknown/unbounded" for APC purposes.
  //
  // LayoutUnit uses a fixed-point int32 representation with 6 fractional bits.
  // Its maximum integer component is LayoutUnit::Max().ToInt().
  constexpr int kMaxLayoutInt = LayoutUnit::Max().ToInt();
  return rect.width() > kMaxLayoutInt || rect.height() > kMaxLayoutInt;
}

// Maps a local bounding box to an unclipped outer bounding box in viewport
// coordinates using MapToVisualRectInAncestorSpace() with `visual_rect_flags`.
gfx::Rect LocalToOuterBoundingBox(const LayoutObject& object,
                                  const gfx::RectF& local_bounding_box,
                                  VisualRectFlags visual_rect_flags) {
  // This mapping intentionally skips ancestor and viewport clips while still
  // applying transforms, scroll offsets, and filters. It keeps the math aligned
  // with ComputeVisibleBoundingBox() without re-deriving local geometry.
  gfx::RectF unclipped_box = local_bounding_box;
  const bool mapped_outer = object.MapToVisualRectInAncestorSpace(
      nullptr, unclipped_box,
      base::Union(visual_rect_flags,
                  {VisualRectFlag::kSkipAncestorAndViewportClips}));
  if (!mapped_outer || unclipped_box.IsEmpty()) {
    return gfx::Rect();
  }
  gfx::Rect outer_box = gfx::ToEnclosingRect(unclipped_box);

  // Under extreme transforms, MapToVisualRectInAncestorSpace() may saturate
  // and return blink::InfiniteIntRect() as a sentinel "unknown/unbounded"
  // rectangle. This is intentional and used by crash/fuzz-style tests (e.g.
  // WPT cases with scale(1e38)). The sentinel is not a meaningful "outer"
  // bounding box, and it may not contain the (clipped-to-viewport) visible
  // box because it ends at (0,0). Treat it as empty so callers can decide how
  // to fall back (e.g. clamp to the visible box in APC).
  if (IsUnboundedOrSaturatedViewportRect(outer_box)) {
    return gfx::Rect();
  }
  return outer_box;
}

mojom::blink::AIPageContentCssPosition ConvertCssPosition(
    EPosition css_position);

// Builds the geometry APC emits. Reachability checks use the same boxes so
// they make decisions from the geometry consumers will see.
mojom::blink::AIPageContentGeometryPtr ComputeNodeGeometry(
    const LayoutObject& object,
    VisualRectFlags visual_rect_flags) {
  auto geometry = mojom::blink::AIPageContentGeometry::New();
  geometry->css_position = ConvertCssPosition(object.Style().GetPosition());

  gfx::RectF local_bounding_box;
  geometry->visible_bounding_box =
      ComputeVisibleBoundingBox(object, visual_rect_flags, &local_bounding_box);
  const bool map_to_outer =
      RuntimeEnabledFeatures::AIPageContentOuterBoxMapToAncestorSpaceEnabled();
  geometry->outer_bounding_box =
      map_to_outer ? LocalToOuterBoundingBox(object, local_bounding_box,
                                             visual_rect_flags)
                   : ComputeOuterBoundingBox(object);

  // A visible rect is the best safe fallback when the unclipped outer mapping
  // fails or saturates.
  if (map_to_outer && geometry->outer_bounding_box.IsEmpty() &&
      !geometry->visible_bounding_box.IsEmpty()) {
    geometry->outer_bounding_box = geometry->visible_bounding_box;
  }

  return geometry;
}

const mojom::blink::AIPageContentGeometry& GetOrComputeNodeGeometry(
    const LayoutObject& object,
    const mojom::blink::AIPageContentNode* content_node,
    VisualRectFlags visual_rect_flags,
    mojom::blink::AIPageContentGeometryPtr& computed_geometry) {
  // Use the geometry already stored on the APC node when there is one.
  if (content_node && content_node->content_attributes &&
      content_node->content_attributes->geometry) {
    return *content_node->content_attributes->geometry;
  }

  computed_geometry = ComputeNodeGeometry(object, visual_rect_flags);
  return *computed_geometry;
}

// Returns whether `object` is reachable through its nearest overflow
// container. A scrollable dialog can reveal content below the fold; an
// overflow:hidden container can only reveal content inside its current clip.
bool IsReachableInOverflowContainer(const LayoutObject& object,
                                    const LayoutBox& overflow_container) {
  // Compare in the overflow container's coordinate space so current clipping
  // does not hide content that scrolling the container can reveal.
  gfx::RectF local_box =
      ClipPathClipper::LocalClipPathBoundingBox(object).value_or(
          object.LocalBoundingBoxRectForAccessibility(
              LayoutObject::IncludeDescendants(false)));

  [[maybe_unused]] const bool mapped_to_container =
      object.MapToVisualRectInAncestorSpace(
          &overflow_container, local_box,
          {VisualRectFlag::kSkipAncestorAndViewportClips});
  DCHECK(mapped_to_container);

  const PhysicalRect object_rect(ToEnclosingRect(local_box));

  if (overflow_container.IsUserScrollable()) {
    // User-scrollable containers can reveal anything in their scrollable area,
    // even if it is outside the current clip.
    return overflow_container.ScrollableOverflowRect().Intersects(object_rect);
  }

  // `overflow:hidden` creates a Blink scroll container, but users cannot scroll
  // it. Only the current overflow clip is reachable.
  return overflow_container.OverflowClipRect().Intersects(object_rect);
}

gfx::Rect ComputeDocumentBoundsInViewport(const LayoutView& layout_view) {
  const LocalFrameView* frame_view = layout_view.GetDocument().View();
  DCHECK(frame_view) << "A LayoutView should belong to a framed document.";

  // `DocumentRect()` starts in document coordinates. `DocumentToFrame()`
  // removes layout-viewport scrolling, then `FrameToViewport()` applies
  // visual-viewport offset and scale, such as browser-controls shifts or pinch
  // zoom.
  return frame_view->FrameToViewport(frame_view->DocumentToFrame(
      ToPixelSnappedRect(layout_view.DocumentRect())));
}

// Return true if the LayoutObject is positioned offscreen in such a way that it
// can never be scrolled to, effectively hiding it.
bool IsAnchoredOffscreen(const LayoutObject& object,
                         const mojom::blink::AIPageContentGeometry& geometry,
                         bool is_in_fixed_pos_subtree,
                         const LayoutBox* nearest_overflow_container,
                         bool is_inside_unreachable_overflow_container,
                         VisualRectFlags visual_rect_flags) {
  // Any visible pixels mean the node is reachable right now.
  if (!geometry.visible_bounding_box.IsEmpty()) {
    return false;
  }

  const bool fixed_non_actionability_enabled = RuntimeEnabledFeatures::
      AIPageContentAnchoredFixedOffscreenNonActionabilityEnabled();
  const bool non_fixed_non_actionability_enabled = RuntimeEnabledFeatures::
      AIPageContentAnchoredNonFixedOffscreenNonActionabilityEnabled();

  const bool relevant_offscreen_action_filter_enabled =
      is_in_fixed_pos_subtree ? fixed_non_actionability_enabled
                              : non_fixed_non_actionability_enabled;
  if (!relevant_offscreen_action_filter_enabled) {
    return false;
  }

  // Descendants cannot be reached through an overflow container that is itself
  // unreachable from its parent chain.
  if (is_inside_unreachable_overflow_container) {
    return true;
  }

  // Without an outer box, APC does not know where the node would land after
  // scrolling. That happens for fully clipped content, zero-size actionable
  // nodes, and wrappers that keep interactive semantics but have no paint
  // geometry of their own, so we cannot classify them as anchored offscreen.
  if (geometry.outer_bounding_box.IsEmpty()) {
    return false;
  }

  // Overflow containers define the local reachable area for their descendants.
  // This applies inside fixed subtrees too: a visible fixed scroller can reveal
  // items outside the current viewport by scrolling its own contents.
  if (nearest_overflow_container) {
    return !IsReachableInOverflowContainer(object, *nearest_overflow_container);
  }

  const LayoutView* layout_view = object.GetDocument().GetLayoutView();
  CHECK(layout_view) << "APC offscreen actionability runs while walking an "
                        "existing layout tree.";

  // Fixed nodes must intersect the viewport. Non-fixed nodes only need to
  // intersect the root document's scrollable bounds, because normal document
  // scrolling can still bring them onscreen later.
  const gfx::Rect reachable_bounds =
      is_in_fixed_pos_subtree
          ? ComputeVisibleBoundingBox(*layout_view, visual_rect_flags)
          : ComputeDocumentBoundsInViewport(*layout_view);
  return !geometry.outer_bounding_box.Intersects(reachable_bounds);
}

// Processes fragment bounding boxes for layout objects that can be split.
//
// Uses QuadsInAncestor() to retrieve quads for each object, then converts them
// to integer bounding rects.
//
// In CSS layout, some objects can be "fragmented" - split across multiple
// visual areas. This includes:
// - Text that wraps across multiple lines
// - Content that flows across CSS columns
//
// Each fragment represents a visual piece of the same logical object.
// We only store fragment boxes when there are multiple fragments (size > 1),
// as single fragments are redundant with the main bounding box.
void ComputeFragmentBoundingBoxes(
    const LayoutObject& object,
    mojom::blink::AIPageContentGeometry& geometry) {
  Vector<gfx::QuadF> fragment_quads_in_viewport_coords;
  object.QuadsInAncestor(fragment_quads_in_viewport_coords,
                         /*ancestor=*/nullptr, kMapToViewportFlags);

  Vector<gfx::Rect> fragment_rects_in_viewport_coords;
  for (const auto& fragment_quad_in_viewport_coords :
       fragment_quads_in_viewport_coords) {
    gfx::Rect fragment_enclosing_rect_in_viewport_coords =
        gfx::ToEnclosingRect(fragment_quad_in_viewport_coords.BoundingBox());
    // Clip to the viewport by intersecting with the element's visible bounding
    // box (viewport-relative).
    fragment_enclosing_rect_in_viewport_coords.Intersect(
        geometry.visible_bounding_box);
    if (!fragment_enclosing_rect_in_viewport_coords.IsEmpty()) {
      fragment_rects_in_viewport_coords.push_back(
          fragment_enclosing_rect_in_viewport_coords);
    }
  }

  if (fragment_rects_in_viewport_coords.size() > 1) {
    geometry.fragment_visible_bounding_boxes =
        std::move(fragment_rects_in_viewport_coords);
  }
}

#if DCHECK_IS_ON()
// Validates the relationship between the viewport, outer box and visible
// bounding boxes.
void ValidateBoundingBoxes(const gfx::Rect& outer_box_in_viewport_coords,
                           const gfx::Rect& visible_box_in_viewport_coords,
                           const LayoutObject& object) {
  if (visible_box_in_viewport_coords.IsEmpty()) {
    return;
  }

  // Skip validation when outer bounds are "unknown/unbounded" sentinels due to
  // extreme transforms or saturation. Containment is not meaningful then.
  if (IsUnboundedOrSaturatedViewportRect(outer_box_in_viewport_coords)) {
    return;
  }

  DCHECK(outer_box_in_viewport_coords.Contains(visible_box_in_viewport_coords))
      << "Visible box must lie within outer box. Visible: "
      << visible_box_in_viewport_coords.ToString()
      << ", Outer: " << outer_box_in_viewport_coords.ToString()
      << "\nFor: " << object;
}
#endif  // DCHECK_IS_ON()

void ComputeScrollerInfo(
    const LayoutObject& object,
    mojom::blink::AIPageContentNodeInteractionInfo& interaction_info) {
  if (!object.IsBoxModelObject()) {
    return;
  }

  auto* scrollable_area = To<LayoutBoxModelObject>(object).GetScrollableArea();
  if (!scrollable_area) {
    return;
  }

  const auto scrolling_bounds = scrollable_area->ContentsSize();
  const auto visible_area =
      scrollable_area->VisibleContentRect(kExcludeScrollbars);

  // If the visible area covers the scrollable area, scrolling this node will be
  // a no-op. Allow 1px of slop due to differences in rounding.
  constexpr int kTolerance = 1;
  if (scrolling_bounds.width() - visible_area.width() < kTolerance &&
      scrolling_bounds.height() - visible_area.height() < kTolerance) {
    return;
  }

  auto scroller_info = mojom::blink::AIPageContentScrollerInfo::New();
  scroller_info->scrolling_bounds = scrolling_bounds;
  scroller_info->visible_area = visible_area;
  scroller_info->user_scrollable_horizontal =
      scrollable_area->UserInputScrollable(kHorizontalScrollbar);
  scroller_info->user_scrollable_vertical =
      scrollable_area->UserInputScrollable(kVerticalScrollbar);
  interaction_info.scroller_info = std::move(scroller_info);
}

// TODO(crbug.com/383128653): This is duplicating logic from
// UnsupportedTagTypeValueForNode, consider reusing it.
bool IsHeadingTag(const Element& element) {
  return element.HasTagName(html_names::kH1Tag) ||
         element.HasTagName(html_names::kH2Tag) ||
         element.HasTagName(html_names::kH3Tag) ||
         element.HasTagName(html_names::kH4Tag) ||
         element.HasTagName(html_names::kH5Tag) ||
         element.HasTagName(html_names::kH6Tag);
}

mojom::blink::AIPageContentAnchorRel GetAnchorRel(const AtomicString& rel) {
  if (rel == "noopener") {
    return mojom::blink::AIPageContentAnchorRel::kRelationNoOpener;
  } else if (rel == "noreferrer") {
    return mojom::blink::AIPageContentAnchorRel::kRelationNoReferrer;
  } else if (rel == "opener") {
    return mojom::blink::AIPageContentAnchorRel::kRelationOpener;
  } else if (rel == "privacy-policy") {
    return mojom::blink::AIPageContentAnchorRel::kRelationPrivacyPolicy;
  } else if (rel == "terms-of-service") {
    return mojom::blink::AIPageContentAnchorRel::kRelationTermsOfService;
  }
  return mojom::blink::AIPageContentAnchorRel::kRelationUnknown;
}

// Returns the relative text size of the object compared to the document
// default. Ratios are based on browser defaults for headings, which are as
// follows:
//
// Heading 1: 2em
// Heading 2: 1.5em
// Heading 3: 1.17em
// Heading 4: 1em
// Heading 5: 0.83em
// Heading 6: 0.67em
mojom::blink::AIPageContentTextSize GetTextSize(
    const ComputedStyle& style,
    const ComputedStyle& document_style) {
  float font_size_multiplier =
      style.ComputedFontSize() / document_style.ComputedFontSize();
  if (font_size_multiplier >= kHeading1FontSizeMultiplier) {
    return mojom::blink::AIPageContentTextSize::kXL;
  } else if (font_size_multiplier >= kHeading3FontSizeMultiplier &&
             font_size_multiplier < kHeading1FontSizeMultiplier) {
    return mojom::blink::AIPageContentTextSize::kL;
  } else if (font_size_multiplier >= kHeading5FontSizeMultiplier &&
             font_size_multiplier < kHeading3FontSizeMultiplier) {
    return mojom::blink::AIPageContentTextSize::kM;
  } else if (font_size_multiplier >= kHeading6FontSizeMultiplier &&
             font_size_multiplier < kHeading5FontSizeMultiplier) {
    return mojom::blink::AIPageContentTextSize::kS;
  } else {  // font_size_multiplier < kHeading6FontSizeMultiplier
    return mojom::blink::AIPageContentTextSize::kXS;
  }
}

// If the style has a non-normal font weight, has applied text decorations, or
// is a super/subscript, then the text is considered to have emphasis.
bool HasEmphasis(const ComputedStyle& style) {
  return style.GetFontWeight() != kNormalWeightValue ||
         style.GetFontStyle() != kNormalSlopeValue ||
         style.TextDecorationsInEffect() != TextDecorationLine::kNone ||
         style.VerticalAlign() == EVerticalAlign::kSub ||
         style.VerticalAlign() == EVerticalAlign::kSuper;
}

RGBA32 GetColor(const ComputedStyle& style) {
  return style.VisitedDependentColor(GetCSSPropertyColor()).Rgb();
}

const LayoutIFrame* GetIFrame(const LayoutObject& object) {
  return DynamicTo<LayoutIFrame>(object);
}

bool IsVisible(const LayoutObject& object) {
  // Don't add content when node is invisible.
  return object.Style().Visibility() == EVisibility::kVisible;
}

bool HasEmptyGeometry(const mojom::blink::AIPageContentNode* content_node) {
  if (!content_node || !content_node->content_attributes ||
      !content_node->content_attributes->geometry) {
    return false;
  }
  return content_node->content_attributes->geometry->outer_bounding_box
      .IsEmpty();
}

// Accumulate geometry from a descendant APC node into an ancestor whose own
// layout box is 0x0. WalkChildren calls this as descendant branches produce
// geometry. A 0x0 descendant first accumulates geometry from its own branches,
// then passes the combined geometry upward.
//
// A common example is a position:absolute or position:fixed node whose own box
// is 0x0 but which has visible out-of-flow descendants. The ancestor unions
// outer and visible boxes from its descendant branches. Explicit fragments are
// copied when available; otherwise a descendant's visible box becomes one
// fragment. Repairing the ancestor gives downstream processing usable geometry
// for that node.
void MergeNodeGeometryIntoAncestor(
    const mojom::blink::AIPageContentNode& descendant,
    mojom::blink::AIPageContentNode& ancestor) {
  if (!descendant.content_attributes ||
      !descendant.content_attributes->geometry ||
      descendant.content_attributes->geometry->outer_bounding_box.IsEmpty()) {
    return;
  }

  DCHECK(ancestor.content_attributes);
  DCHECK(ancestor.content_attributes->geometry);
  const auto& descendant_geometry = *descendant.content_attributes->geometry;
  auto& ancestor_geometry = *ancestor.content_attributes->geometry;
  ancestor_geometry.outer_bounding_box.Union(
      descendant_geometry.outer_bounding_box);
  ancestor_geometry.visible_bounding_box.Union(
      descendant_geometry.visible_bounding_box);
  if (!descendant_geometry.fragment_visible_bounding_boxes.empty()) {
    ancestor_geometry.fragment_visible_bounding_boxes.append_range(
        descendant_geometry.fragment_visible_bounding_boxes);
  } else if (!descendant_geometry.visible_bounding_box.IsEmpty()) {
    ancestor_geometry.fragment_visible_bounding_boxes.push_back(
        descendant_geometry.visible_bounding_box);
  }
}

bool AreChildrenBlockedByDisplayLock(const LayoutObject& object) {
  return object.ChildLayoutBlockedByDisplayLock() ||
         object.ChildPrePaintBlockedByDisplayLock();
}

Vector<int32_t> GetAriaActionTargetNodeIds(Element& element) {
  Vector<int32_t> dom_node_ids;
  if (!element.FastHasAttribute(html_names::kAriaActionsAttr)) {
    return dom_node_ids;
  }

  SpaceSplitString action_ids(
      AXObject::AriaAttribute(element, html_names::kAriaActionsAttr));
  for (wtf_size_t i = 0; i < action_ids.size(); ++i) {
    Element* target = element.GetTreeScope().getElementById(action_ids[i]);
    if (!target) {
      continue;
    }
    if (DOMNodeId dom_node_id = DOMNodeIds::IdForNode(target)) {
      dom_node_ids.push_back(dom_node_id);
    }
  }

  return dom_node_ids;
}

void AddClickabilityReasons(
    const Element& element,
    const ax::mojom::Role role,
    mojom::blink::AIPageContentNodeInteractionInfo& interaction_info) {
  using Reason = mojom::blink::AIPageContentClickabilityReason;

  const auto* summary = DynamicTo<HTMLSummaryElement>(element);
  const bool is_main_summary = summary && summary->IsMainSummary();
  if (element.IsClickableFormControlNode() || is_main_summary) {
    interaction_info.clickability_reasons.push_back(Reason::kClickableControl);
  }

  if (element.HasJSBasedEventListeners(event_type_names::kClick)) {
    interaction_info.clickability_reasons.push_back(Reason::kClickEvents);
  }

  const bool has_mouseenter =
      element.HasJSBasedEventListeners(event_type_names::kMouseenter);
  const bool has_mouseover =
      element.HasJSBasedEventListeners(event_type_names::kMouseover);
  const bool has_mouse_click =
      element.HasJSBasedEventListeners(event_type_names::kMouseup) ||
      element.HasJSBasedEventListeners(event_type_names::kMousedown);
  if (has_mouseenter) {
    interaction_info.clickability_reasons.push_back(Reason::kMouseEnter);
  }
  if (has_mouseover) {
    interaction_info.clickability_reasons.push_back(Reason::kMouseOver);
  }
  if (has_mouse_click) {
    interaction_info.clickability_reasons.push_back(Reason::kMouseClick);
  }

  if (element.HasJSBasedEventListeners(event_type_names::kKeydown) ||
      element.HasJSBasedEventListeners(event_type_names::kKeypress) ||
      element.HasJSBasedEventListeners(event_type_names::kKeyup)) {
    interaction_info.clickability_reasons.push_back(Reason::kKeyEvents);
  }

  if (IsEditable(element)) {
    interaction_info.clickability_reasons.push_back(Reason::kEditable);
  }

  const ComputedStyle& style = element.ComputedStyleRef();
  if (style.Cursor() == ECursor::kPointer && !style.CursorIsInherited()) {
    interaction_info.clickability_reasons.push_back(Reason::kCursorPointer);
  }

  if (style.AffectedByHover()) {
    interaction_info.clickability_reasons.push_back(Reason::kHoverPseudoClass);
  }

  if (ui::IsClickable(role)) {
    interaction_info.clickability_reasons.push_back(Reason::kAriaRole);
  }

  if (AXObject::HasPopupFromAttribute(element)) {
    interaction_info.clickability_reasons.push_back(Reason::kAriaHasPopup);
  }

  // Preserve explicit ARIA state hints when authors mark a node as toggleable.
  if (AXObject::HasAriaAttribute(element, html_names::kAriaCheckedAttr) ||
      AXObject::HasAriaAttribute(element, html_names::kAriaPressedAttr)) {
    interaction_info.clickability_reasons.push_back(Reason::kAriaToggle);
  }

  // Preserve explicit ARIA state hints when authors mark a node as selectable.
  if (AXObject::HasAriaAttribute(element, html_names::kAriaSelectedAttr)) {
    interaction_info.clickability_reasons.push_back(Reason::kAriaSelectable);
  }

  bool aria_expanded = false;
  if (AXObject::AriaBooleanAttribute(element, html_names::kAriaExpandedAttr,
                                     &aria_expanded)) {
    if (aria_expanded) {
      interaction_info.clickability_reasons.push_back(
          Reason::kAriaExpandedTrue);
    } else {
      interaction_info.clickability_reasons.push_back(
          Reason::kAriaExpandedFalse);
    }
  } else if (is_main_summary) {
    const HTMLDetailsElement* details = summary->DetailsElement();
    CHECK(details);
    const bool is_open = details->FastHasAttribute(html_names::kOpenAttr);
    interaction_info.clickability_reasons.push_back(
        is_open ? Reason::kAriaExpandedTrue : Reason::kAriaExpandedFalse);
  }

  const auto& autocomplete =
      element.FastGetAttribute(html_names::kAutocompleteAttr);
  const auto& aria_autocomplete =
      element.FastGetAttribute(html_names::kAriaAutocompleteAttr);
  if ((autocomplete && autocomplete != keywords::kOff) ||
      (aria_autocomplete == "inline" || aria_autocomplete == "list" ||
       aria_autocomplete == "both")) {
    interaction_info.clickability_reasons.push_back(Reason::kAutocomplete);
  }

  if (element.HasTabIndexWasSetExplicitly()) {
    interaction_info.clickability_reasons.push_back(Reason::kTabIndex);
  }
}

bool IsActuallyDisabled(const Element* element) {
  const auto* form_control = DynamicTo<HTMLFormControlElement>(element);
  return form_control && form_control->IsActuallyDisabled();
}

bool ShouldSkipNonSalientNode(
    const LayoutObject& object,
    const mojom::blink::AIPageContentOptions& options) {
  if (!options.non_salient_content_config) {
    return false;
  }

  if (options.non_salient_content_config->exclude_ad_related) {
    if (auto* element = DynamicTo<Element>(object.GetNode())) {
      if (element->IsAdRelated()) {
        return true;
      }
    }

    if (auto* frame = object.GetDocument().GetFrame()) {
      if (frame->IsAdFrame()) {
        return true;
      }
    }
  }

  return false;
}

// Returns null for any text layout object, including <br>.
Element* GetElementFor(const LayoutObject& object) {
  return object.IsText() ? nullptr : DynamicTo<Element>(object.GetNode());
}

bool IsEmittedInlineItem(const InlineItem& item, const String& text_content) {
  if (item.Length() == 0) {
    return false;
  }
  if (item.Type() == InlineItem::kText) {
    return true;
  }
  // `kControl` represents inline text control characters (not form controls).
  // Match `LineBreaker::HandleControlItem`: only forced line breaks (`\n`) and
  // preserved tabs (`\t`, e.g. in `white-space: pre`) render; generated break
  // opportunities (U+200B), `\r`, and `\f` are ignored.
  if (item.Type() == InlineItem::kControl) {
    return item.IsForcedLineBreak() ||
           text_content[item.StartOffset()] == uchar::kTab;
  }
  return false;
}

// Collects emitted layout-collapsed text for `layout_text` into `out_text`
// (when non-null) and returns whether any text is emitted. Passing `nullptr`
// checks for non-empty text without allocating.
bool CollectEmittedInlineText(const LayoutText& layout_text,
                              StringBuilder* out_text) {
  // Exclude `<wbr>` (`LayoutWordBreak`, a `LayoutText` subclass) so it does not
  // emit a `kText` U+200B inside `text-combine-upright: all`.
  if (layout_text.IsWordBreak()) {
    return false;
  }
  if (layout_text.IsBR()) {
    // Suppress UA-shadow placeholder `<br>` elements inside text controls;
    // keep light-DOM `<br>` elements even if they reuse that id.
    const Node* node = layout_text.GetNode();
    if (node && node->IsInUserAgentShadowRoot() &&
        TextControlElement::IsPlaceholderBreakElement(node)) {
      return false;
    }
    // `AssociateItemsWithInlines()` skips `LayoutBR`; emit `'\n'` directly
    // (note: Blink renders `<br>` as `' '` inside `<rt>` and
    // `text-combine-upright: all`, a minor edge case left as-is).
    if (out_text) {
      out_text->Append('\n');
    }
    return true;
  }
  if (!layout_text.HasValidInlineItems()) {
    return false;
  }
  const LayoutBlockFlow* block_flow = layout_text.FragmentItemsContainer();
  const InlineNodeData* data =
      block_flow ? block_flow->GetInlineNodeData() : nullptr;
  if (!data) {
    return false;
  }

  bool did_emit = false;
  const String& text_content = data->text_content;
  for (const Member<InlineItem>& item : layout_text.GetInlineItems()->Items()) {
    if (!IsEmittedInlineItem(*item, text_content)) {
      continue;
    }
    if (!out_text) {
      return true;
    }
    out_text->Append(
        StringView(text_content, item->StartOffset(), item->Length()));
    did_emit = true;
  }
  return did_emit;
}

bool ShouldUseCollapsedInlineText(const LayoutText& layout_text) {
  if (!RuntimeEnabledFeatures::
          AIPageContentPreserveRenderedWhitespaceEnabled()) {
    return false;
  }
  if (layout_text.IsWordBreak() || layout_text.IsBR()) {
    return true;
  }
  // In default mode, throttled embedded frames can be walked while not
  // layout-clean (including recently unlocked display-locked blocks whose
  // child `LayoutText` nodes still report `HasValidInlineItems()` after
  // `ClearInlineNodeData()`, or dirty blocks with partially stale siblings).
  // Fall back to `TransformedText()` rather than dropping or mixing stale text.
  if (layout_text.GetDocument().Lifecycle().GetState() <
      DocumentLifecycle::kLayoutClean) {
    return false;
  }
  const LayoutBlockFlow* block_flow = layout_text.FragmentItemsContainer();
  if (block_flow &&
      (block_flow->NeedsCollectInlines() || block_flow->NeedsLayout())) {
    return false;
  }
  return true;
}

// Extracts the layout-collapsed text for `layout_text` from its already-built
// `InlineItems` and `InlineNodeData::text_content`, avoiding
// `LayoutText::PlainText()` (which lazily allocates `OffsetMapping`,
// duplicates `::first-letter` across sibling fragments, and runs a lossy
// stopgap path for anonymous pseudo-element text).
String ExtractLayoutText(const LayoutText& layout_text) {
  if (!ShouldUseCollapsedInlineText(layout_text)) {
    return layout_text.TransformedText();
  }
  StringBuilder result;
  return CollectEmittedInlineText(layout_text, &result) ? result.ReleaseString()
                                                        : g_empty_string;
}

bool ShouldSkipText(const LayoutText& layout_text) {
  if (!ShouldUseCollapsedInlineText(layout_text)) {
    return layout_text.IsAllCollapsibleWhitespace();
  }
  return !CollectEmittedInlineText(layout_text, /*out_text=*/nullptr);
}

// Maps a DOM selection endpoint position to its UTF-16 offset in the collapsed
// `text_content` emitted by `ExtractLayoutText()`. Only called for the at most
// two active selection endpoints, so `OffsetMapping` is never built otherwise.
int ComputeSelectionOffset(const Position& position) {
  const int raw_offset = position.ComputeOffsetInContainerNode();
  const Node* node = position.ComputeContainerNode();
  const auto* layout_text = node && node->IsTextNode()
                                ? DynamicTo<LayoutText>(node->GetLayoutObject())
                                : nullptr;
  if (!layout_text || !ShouldUseCollapsedInlineText(*layout_text)) {
    return raw_offset;
  }
  // For a remaining `LayoutTextFragment` (e.g. floated or `initial-letter`
  // `::first-letter` in a separate block), clamp offsets at or before the
  // fragment's start to 0 so `start_offset` cannot invert past `end_offset`.
  if (const auto* fragment = DynamicTo<LayoutTextFragment>(layout_text);
      fragment && fragment->IsRemainingTextLayoutObject()) {
    if (fragment->FragmentLength() == 0 ||
        raw_offset <= static_cast<int>(fragment->Start())) {
      return 0;
    }
  }
  if (!layout_text->HasValidInlineItems()) {
    return raw_offset;
  }
  const OffsetMapping* mapping = layout_text->GetOffsetMapping();
  const std::optional<unsigned> text_offset =
      mapping ? mapping->GetTextContentOffset(position) : std::nullopt;
  const LayoutBlockFlow* block_flow = layout_text->FragmentItemsContainer();
  const InlineNodeData* data =
      block_flow ? block_flow->GetInlineNodeData() : nullptr;
  if (!text_offset || !data) {
    return raw_offset;
  }
  int emitted_offset = 0;
  const String& text_content = data->text_content;
  for (const Member<InlineItem>& item :
       layout_text->GetInlineItems()->Items()) {
    if (!IsEmittedInlineItem(*item, text_content)) {
      continue;
    }
    if (*text_offset <= item->StartOffset()) {
      break;
    }
    emitted_offset +=
        std::min(*text_offset, item->EndOffset()) - item->StartOffset();
  }
  return emitted_offset;
}

bool ShouldSkipSubtree(const LayoutObject& object,
                       const mojom::blink::AIPageContentOptions& options) {
  auto* layout_embedded_content = DynamicTo<LayoutEmbeddedContent>(object);
  if (layout_embedded_content) {
    auto* layout_iframe = GetIFrame(object);

    // Skip embedded content that is not an iframe.
    // TODO(crbug.com/381273397): Add content for embed and object.
    if (!layout_iframe) {
      return true;
    }

    // Skip iframe nodes which don't have a Document.
    if (!layout_iframe->ChildFrameView()) {
      return true;
    }
  }

  // List markers are communicated by the kOrderedList and kUnorderedList
  // annotated roles.
  if (object.IsListMarker()) {
    return true;
  }

  // Skip empty text.
  auto* layout_text = DynamicTo<LayoutText>(object);
  if (layout_text && ShouldSkipText(*layout_text)) {
    return true;
  }

  if (ShouldSkipNonSalientNode(object, options)) {
    return true;
  }

  return false;
}

bool ShouldRedactSubtree(
    mojom::blink::AIPageContentRedactionDecision redaction_decision) {
  switch (redaction_decision) {
    case mojom::blink::AIPageContentRedactionDecision::kNoRedactionNecessary:
    case mojom::blink::AIPageContentRedactionDecision::
        kUnredacted_EmptyPassword:
    case mojom::blink::AIPageContentRedactionDecision::
        kUnredacted_EmptyCustomPassword:
      return false;
    case mojom::blink::AIPageContentRedactionDecision::
        kRedacted_HasBeenPassword:
    case mojom::blink::AIPageContentRedactionDecision::
        kRedacted_CustomPassword_CSS:
    case mojom::blink::AIPageContentRedactionDecision::
        kRedacted_CustomPassword_JS:
    case mojom::blink::AIPageContentRedactionDecision::
        kRedacted_SensitiveValueFilled:
      return true;
  }
}

mojom::blink::AIPageContentRedactionDecision GetRedactionDecision(
    const LayoutObject& object) {
  const auto* element = GetElementFor(object);
  if (!element) {
    return mojom::blink::AIPageContentRedactionDecision::kNoRedactionNecessary;
  }
  if (RuntimeEnabledFeatures::AIPageContentElementCSSRedactionEnabled() &&
      element->HasBeenHeuristicCustomPasswordCSS()) {
    return mojom::blink::AIPageContentRedactionDecision::
        kRedacted_CustomPassword_CSS;
  }
  if (const auto* form_control =
          DynamicTo<HTMLFormControlElementWithState>(element);
      form_control && form_control->SensitiveValueFilled()) {
    const auto* text_control = DynamicTo<TextControlElement>(form_control);
    const auto* input_element = DynamicTo<HTMLInputElement>(form_control);
    if (!text_control || (input_element && input_element->IsCheckable()) ||
        !text_control->Value().empty()) {
      return mojom::blink::AIPageContentRedactionDecision::
          kRedacted_SensitiveValueFilled;
    }
  }
  return mojom::blink::AIPageContentRedactionDecision::kNoRedactionNecessary;
}

bool ShouldSkipDescendants(
    const mojom::blink::AIPageContentNodePtr& content_node,
    const LayoutObject& object) {
  if (!content_node) {
    // Even if a node is excluded from the structured APC tree (e.g. because
    // it is a structural wrapper without extraction data ), we must still
    // respect the redaction state of the element to decide whether to skip its
    // entire subtree for privacy.
    return ShouldRedactSubtree(GetRedactionDecision(object));
  }
  // If the child is an iframe, it does its own tree walk.
  // TODO(crbug.com/405173553): Moving ProcessIframe here might simplify
  // tree construction and keep stack depth counting in one place.
  if (content_node->content_attributes->attribute_type ==
      mojom::blink::AIPageContentAttributeType::kIframe) {
    return true;
  }

  // If the feature is disabled, we don't capture the SVG layout internally so
  // there's no need to walk their tree.
  if (content_node->content_attributes->attribute_type ==
          mojom::blink::AIPageContentAttributeType::kSvgRoot &&
      !RuntimeEnabledFeatures::AIPageContentIncludeSVGSubtreeEnabled()) {
    return true;
  }

  // There's no layout nodes under a canvas, the content is just the
  // canvas buffer.
  if (content_node->content_attributes->attribute_type ==
      mojom::blink::AIPageContentAttributeType::kCanvas) {
    return true;
  }

  // Ensure that subtrees requiring redaction (e.g. passwords or masked
  // elements) are skipped even if the content is technically revealed.
  // The node-level redaction decision is now the canonical source.
  if (ShouldRedactSubtree(
          content_node->content_attributes->redaction_decision)) {
    return true;
  }

  return false;
}

void ProcessTextNode(const LayoutText& layout_text,
                     mojom::blink::AIPageContentAttributes& attributes,
                     const ComputedStyle& document_style) {
  attributes.attribute_type = mojom::blink::AIPageContentAttributeType::kText;
  CHECK(IsVisible(layout_text));

  // Secured text nodes are skipped by its ancestor, so no special handling
  // here.
  DCHECK(!ShouldRedactSubtree(attributes.redaction_decision));

  auto text_style = mojom::blink::AIPageContentTextStyle::New();
  text_style->text_size = GetTextSize(layout_text.Style(), document_style);
  text_style->has_emphasis = HasEmphasis(layout_text.Style());
  text_style->color = GetColor(layout_text.Style());
  text_style->preserves_whitespace =
      layout_text.Style().ShouldPreserveWhiteSpaces() &&
      RuntimeEnabledFeatures::AIPageContentPreserveRenderedWhitespaceEnabled();

  auto text_info = mojom::blink::AIPageContentTextInfo::New();
  text_info->text_content =
      ReplaceUnpairedSurrogates(ExtractLayoutText(layout_text));
  text_info->text_style = std::move(text_style);
  attributes.text_info = std::move(text_info);
}

// Resolves the active image URL for the given `layout_image`.
KURL ResolveImageUrl(const LayoutObject& layout_image) {
  Node* dom_node = layout_image.GetNode();
  if (!dom_node) {
    return KURL();
  }

  // Resolves the DOM element associated with the given `layout_image`, taking
  // care to traverse up to the owner shadow host if the layout node is inside
  // an internal shadow tree (e.g., a broken image fallback rendered by
  // `HTMLImageFallbackHelper`).
  Element* element = dom_node->IsInUserAgentShadowRoot()
                         ? dom_node->OwnerShadowHost()
                         : DynamicTo<Element>(dom_node);
  if (!element) {
    return KURL();
  }

  AtomicString dom_src = element->ImageSourceURL();
  if (!dom_src.empty()) {
    return element->GetDocument().CompleteURL(dom_src);
  }

  return KURL();
}

// Resolves the security origin for a given URL. For about:blank URLs, the
// origin is inherited from the document of the given node.
scoped_refptr<const SecurityOrigin> GetOriginForUrl(const KURL& url,
                                                    const Node* node) {
  if (url.IsEmpty()) {
    return nullptr;
  }

  const SecurityOrigin* reference_origin = nullptr;
  if (node && node->GetExecutionContext()) {
    reference_origin = node->GetExecutionContext()->GetSecurityOrigin();
  }

  return SecurityOrigin::CreateWithReferenceOrigin(url, reference_origin);
}

// Resolves the image resource content for the given layout object.
const ImageResourceContent* GetImageResourceContent(
    const LayoutObject& layout_object) {
  if (const auto* layout_image = DynamicTo<LayoutImage>(&layout_object)) {
    return layout_image->CachedImage();
  } else if (const auto* layout_svg_image =
                 DynamicTo<LayoutSVGImage>(&layout_object)) {
    if (const LayoutImageResource* image_resource =
            layout_svg_image->ImageResource()) {
      return image_resource->CachedImage();
    }
  }
  return nullptr;
}

// Resolves the security origin for the image element associated with the layout
// image. Prioritizes standard image resources, and falls back to DOM-level
// attributes.
scoped_refptr<const SecurityOrigin> GetImageSourceOrigin(
    const LayoutObject& layout_image,
    const ImageResourceContent* image_resource_content) {
  KURL image_url;

  if (image_resource_content) {
    image_url = image_resource_content->Url();
  }

  if (image_url.IsEmpty()) {
    image_url = ResolveImageUrl(layout_image);
  }

  return GetOriginForUrl(image_url, layout_image.GetNode());
}

bool IsImage(const LayoutObject& layout_object) {
  // LayoutImage is a superclass of LayoutMedia, which is a superclass of
  // LayoutVideo and LayoutAudio. We only want to process images here, so
  // we enforce that the object is not a media object.
  return (layout_object.IsImage() || layout_object.IsSVGImage()) &&
         !layout_object.IsMedia();
}

// Replaces unpaired Unicode surrogates and preserves surrounding whitespace.
// Treats whitespace-only text as empty so the next label source can be tried.
String NormalizeLabelCandidate(const StringView& text) {
  if (text.SubstringContainsOnlyWhitespaceOrEmpty(0, text.length())) {
    return String();
  }
  return ReplaceUnpairedSurrogates(text);
}

// Computes the combined normalized text from explicit aria-label and
// aria-labelledby / aria-labeledby attributes (including ElementInternals and
// IDL-reflected ariaLabelledByElements), or returns an empty String if none
// produce non-whitespace text.
String GetExplicitAriaLabel(const Element& element) {
  const ElementInternals* internals = element.GetElementInternals();
  const AtomicString& raw_aria_label =
      internals ? AXObject::AriaAttribute(element, html_names::kAriaLabelAttr)
                : element.FastGetAttribute(html_names::kAriaLabelAttr);
  const String aria_label = NormalizeLabelCandidate(raw_aria_label);

  // Guard before ElementsFromAttributeOrInternals() because
  // Element::GetAttrAssociatedElements() allocates a GCedHeapVector before
  // checking attribute presence. FastHasAttribute() checks Element's inline
  // Bloom filter before touching ElementData.
  const bool has_internals_labelledby =
      internals &&
      internals->GetElementArrayAttribute(html_names::kAriaLabelledbyAttr);
  const bool has_labelledby_source =
      element.FastHasAttribute(html_names::kAriaLabelledbyAttr) ||
      element.FastHasAttribute(html_names::kAriaLabeledbyAttr) ||
      has_internals_labelledby ||
      element.HasExplicitlySetAttrAssociatedElements(
          html_names::kAriaLabelledbyAttr);
  if (!has_labelledby_source) {
    return aria_label;
  }

  // This lookup accepts both aria-labelledby and the older aria-labeledby.
  const GCedHeapVector<Member<Element>>* aria_labelledby_elements =
      element.ElementsFromAttributeOrInternals(html_names::kAriaLabelledbyAttr);
  if (!aria_labelledby_elements) {
    return aria_label;
  }

  StringBuilder accumulated_text;
  if (!aria_label.empty()) {
    accumulated_text.Append(aria_label);
  }
  for (const auto& label_element : *aria_labelledby_elements) {
    // Use textContent because aria-labelledby can refer to hidden elements.
    const String text_content =
        NormalizeLabelCandidate(label_element->textContent(true));
    if (text_content.empty()) {
      continue;
    }
    if (!accumulated_text.empty()) {
      accumulated_text.Append(' ');
    }
    accumulated_text.Append(text_content);
  }
  return accumulated_text.ReleaseString();
}

// Reads the first <title> or <desc> child of this element. Does not use titles
// or descriptions from nested elements.
String GetSVGChildText(Element& element, const QualifiedName& tag) {
  Element* child = ElementTraversal::FirstChild(element, HasTagName(tag));
  if (!child) {
    return String();
  }
  // <title> and <desc> are not rendered, so innerText returns their
  // textContent.
  return NormalizeLabelCandidate(child->GetInnerTextWithoutUpdate());
}

// Uses the first nonempty source: the element's <title>, then xlink:title for
// SVG links, then <desc>.
String GetSVGFallbackLabel(SVGElement& element) {
  String label = GetSVGChildText(element, svg_names::kTitleTag);
  if (label.empty() && element.HasTagName(svg_names::kATag)) {
    // SVG <a> tags also support an xlink:title attribute.
    label = NormalizeLabelCandidate(
        element.FastGetAttribute(xlink_names::kTitleAttr));
  }
  // APC has no separate description field, so use the description as a
  // possible fallback label.
  if (label.empty()) {
    label = GetSVGChildText(element, svg_names::kDescTag);
  }
  return label;
}

mojom::blink::AIPageContentImageInfoPtr GetImageInfo(
    const LayoutObject& layout_image,
    const ImageResourceContent* image_resource_content) {
  CHECK(IsImage(layout_image));

  auto image_info = mojom::blink::AIPageContentImageInfo::New();
  if (auto* image_element =
          DynamicTo<HTMLImageElement>(layout_image.GetNode())) {
    // TODO(crbug.com/383127202): A11y stack generates alt text using image
    // data which could be reused for this.
    image_info->image_caption =
        ReplaceUnpairedSurrogates(image_element->AltText());
  } else if (RuntimeEnabledFeatures::
                 AIPageContentLabelExpandFallbackSourcesEnabled()) {
    if (auto* svg = DynamicTo<SVGElement>(layout_image.GetNode())) {
      image_info->image_caption = GetSVGFallbackLabel(*svg);
    }
  }

  image_info->source_origin =
      GetImageSourceOrigin(layout_image, image_resource_content);

  KURL image_url = ResolveImageUrl(layout_image);
  // Skip data: URLs for both performance and security.
  // 1. Performance: These URLs embed full binary content, which would
  //    significantly bloat the APC payload.
  // 2. Security: data: URLs use opaque origins to maintain isolation; exposing
  //    them here could bypass these protections.
  if (!image_url.ProtocolIsData()) {
    image_info->url = image_url;
  }

  if (image_resource_content) {
    const blink::Image* image = image_resource_content->GetImage();
    String mime_type = image ? image->MimeType() : String();
    if (mime_type.empty()) {
      mime_type = image_resource_content->GetResponse().MimeType();
    }
    if (!mime_type.empty()) {
      image_info->mime_type = mime_type;
    }
    if (image) {
      switch (image->GetC2PAManifestStatus()) {
        case C2PAManifestStatus::kDetected:
          image_info->has_c2pa_manifest = true;
          break;
        case C2PAManifestStatus::kNotDetected:
          image_info->has_c2pa_manifest = false;
          break;
        case C2PAManifestStatus::kUnknown:
          break;
      }
    }
  }

  return image_info;
}

// When ARIA provides no text, try CSS alternative text, then the element's
// alt, value, summary, or SVG title/description, then its tooltip.
String GetFallbackLabel(Element& element) {
  if (const String css_alt_text = AXNodeObject::GetCSSAltText(&element);
      !css_alt_text.IsNull()) {
    // An explicitly empty CSS alternative marks generated content as
    // decorative, like <img alt="">. Leave the fallback label empty.
    if (css_alt_text.empty()) {
      return String();
    }
    String label = NormalizeLabelCandidate(css_alt_text);
    if (!label.empty()) {
      return label;
    }
  }

  String label;
  const auto* input = DynamicTo<HTMLInputElement>(element);
  if (input &&
      input->FormControlType() == mojom::blink::FormControlType::kInputImage) {
    // APC treats loaded image buttons as images, so their alt or value must be
    // read directly here. Ignore HTMLInputElement::AltText(), which defaults to
    // a generic localized "Submit" string that might not be relevant.
    label =
        NormalizeLabelCandidate(element.FastGetAttribute(html_names::kAltAttr));
    if (label.empty()) {
      label = NormalizeLabelCandidate(input->Value());
    }
  } else if (element.HasTagName(html_names::kTableTag)) {
    label = NormalizeLabelCandidate(
        element.FastGetAttribute(html_names::kSummaryAttr));
  } else if (auto* svg = DynamicTo<SVGElement>(element)) {
    // SVG image titles and descriptions already supply the image caption.
    if (!svg->HasTagName(svg_names::kImageTag)) {
      label = GetSVGFallbackLabel(*svg);
    }
  }
  if (!label.empty()) {
    return label;
  }

  const String title =
      NormalizeLabelCandidate(element.FastGetAttribute(html_names::kTitleAttr));
  if (!title.empty()) {
    if (const auto* image = DynamicTo<HTMLImageElement>(element)) {
      const auto& alt = image->FastGetAttribute(html_names::kAltAttr);
      // An empty alt marks the image as decorative. A missing alt already
      // uses title as the image caption, so neither needs a fallback label.
      if (alt.empty()) {
        return String();
      }
    }
    return title;
  }

  return String();
}

// Matches whole words or phrases at word boundaries, ignoring case. For
// example, "lock" does not match "unlocked", but "Password" matches
// "Password:".
bool ContainsWholeWordLabel(const StringView& text,
                            const String& folded_label) {
  const String folded_text = text.ToString().FoldCase();
  wtf_size_t position = folded_text.find(folded_label);
  if (position == kNotFound) {
    return false;
  }
  TextBreakIterator* words = WordBreakIterator(folded_text);
  if (!words) {
    return false;
  }
  while (position != kNotFound) {
    if (words->isBoundary(base::checked_cast<int32_t>(position)) &&
        words->isBoundary(
            base::checked_cast<int32_t>(position + folded_label.length()))) {
      return true;
    }
    position = folded_text.find(folded_label, position + 1);
  }
  return false;
}

// Returns whether attributes.label duplicates attributes.image_info's caption
// or any text entry in subtree_texts (the trimmed text nodes in this node's
// subtree). After trimming surrounding whitespace:
// - With AIPageContentLabelRemoveRedundantWholeWordMatching disabled, matches
//   must be exact and case-sensitive.
// - With AIPageContentLabelRemoveRedundantWholeWordMatching enabled:
//   - The label only needs to match all or part of the caption or text entry,
//     as long as the match starts and ends at word boundaries.
//   - Matching ignores case.
bool IsRedundantLabel(const mojom::blink::AIPageContentAttributes& attributes,
                      base::span<const StringView> subtree_texts) {
  const StringView label = StringView(attributes.label).StripWhiteSpace();
  if (label.empty()) {
    return false;
  }
  const StringView image_caption =
      attributes.image_info
          ? StringView(attributes.image_info->image_caption).StripWhiteSpace()
          : StringView();
  if (image_caption == label || std::ranges::contains(subtree_texts, label)) {
    return true;
  }
  // The whole-word flag also matches within longer text, ignoring case.
  if (!RuntimeEnabledFeatures::
          AIPageContentLabelRemoveRedundantWholeWordMatchingEnabled()) {
    return false;
  }
  // Reuse the folded label for the caption and every text node in the subtree.
  const String folded_label = label.ToString().FoldCase();
  return (!image_caption.empty() &&
          ContainsWholeWordLabel(image_caption, folded_label)) ||
         std::ranges::any_of(subtree_texts, [&](const StringView& text) {
           return ContainsWholeWordLabel(text, folded_label);
         });
}

// Clears node's label if it is redundant with its image caption or any single
// text node in its subtree (see IsRedundantLabel). frame_texts accumulates each
// node's trimmed text content in DFS order. Each node checks only text from
// itself and its descendants, excluding text from earlier siblings.
void RemoveRedundantLabels(mojom::blink::AIPageContentNode& node,
                           Vector<StringView>& frame_texts) {
  auto& attributes = *node.content_attributes;
  if (attributes.iframe_data) {
    // Text in an embedded frame cannot replace labels in the containing frame.
    Vector<StringView> child_frame_texts;
    for (auto& child : node.children_nodes) {
      RemoveRedundantLabels(*child, child_frame_texts);
    }
    return;
  }

  const wtf_size_t subtree_start = frame_texts.size();
  if (attributes.text_info) {
    const StringView text =
        StringView(attributes.text_info->text_content).StripWhiteSpace();
    if (!text.empty()) {
      frame_texts.push_back(text);
    }
  }
  for (auto& child : node.children_nodes) {
    RemoveRedundantLabels(*child, frame_texts);
  }

  // After visiting all children, entries from subtree_start onward contain
  // all text nodes in this subtree.
  const auto subtree_texts = base::span(frame_texts).subspan(subtree_start);
  if (IsRedundantLabel(attributes, subtree_texts)) {
    attributes.label = g_empty_string;
  }
}

void ProcessImageNode(const LayoutObject& layout_image,
                      mojom::blink::AIPageContentAttributes& attributes) {
  attributes.attribute_type = mojom::blink::AIPageContentAttributeType::kImage;
  CHECK(IsVisible(layout_image));
  CHECK(IsImage(layout_image));

  attributes.image_info =
      GetImageInfo(layout_image, GetImageResourceContent(layout_image));
}

void ProcessSVGRoot(const LayoutSVGRoot& layout_svg,
                    mojom::blink::AIPageContentAttributes& attributes,
                    bool actionable_mode) {
  attributes.attribute_type =
      mojom::blink::AIPageContentAttributeType::kSvgRoot;
  CHECK(IsVisible(layout_svg));

  auto* element = DynamicTo<Element>(layout_svg.GetNode());
  if (!element) {
    return;
  }

  auto svg_root_data = mojom::blink::AIPageContentSvgRootData::New();
  // TODO(b/452908424): In non-actionable mode, omit the root's copy of visible
  // text once consumers can read that text from the SVG child nodes instead.

  if (!actionable_mode ||
      !RuntimeEnabledFeatures::AIPageContentLabelRemoveRedundantEnabled() ||
      !RuntimeEnabledFeatures::AIPageContentIncludeSVGSubtreeEnabled()) {
    svg_root_data->inner_text =
        ReplaceUnpairedSurrogates(element->GetInnerTextWithoutUpdate());
  }
  attributes.svg_root_data = std::move(svg_root_data);
}

void ProcessCanvasNode(const LayoutHTMLCanvas& layout_canvas,
                       mojom::blink::AIPageContentAttributes& attributes) {
  attributes.attribute_type = mojom::blink::AIPageContentAttributeType::kCanvas;
  CHECK(IsVisible(layout_canvas));

  auto canvas_data = mojom::blink::AIPageContentCanvasData::New();
  canvas_data->layout_size = ToRoundedSize(layout_canvas.StitchedSize());
  attributes.canvas_data = std::move(canvas_data);
}

void ProcessVideoNode(const HTMLVideoElement& video_element,
                      mojom::blink::AIPageContentAttributes& attributes) {
  attributes.attribute_type = mojom::blink::AIPageContentAttributeType::kVideo;
  if (!IsVisible(*video_element.GetLayoutObject())) {
    return;
  }

  auto video_data = mojom::blink::AIPageContentVideoData::New();
  const KURL& video_url = video_element.currentSrc();
  // TODO(b/382558422): Consider filtering out data URLs.
  video_data->url = video_url;
  video_data->source_origin = GetOriginForUrl(video_url, &video_element);
  attributes.video_data = std::move(video_data);
}

void ProcessAnchorNodeImpl(const UrlUtils& url_utils,
                           const DOMTokenList& rel_list,
                           const LayoutObject& layout_object,
                           mojom::blink::AIPageContentAttributes& attributes) {
  attributes.attribute_type = mojom::blink::AIPageContentAttributeType::kAnchor;
  if (!IsVisible(layout_object)) {
    return;
  }

  auto anchor_data = mojom::blink::AIPageContentAnchorData::New();
  anchor_data->url = url_utils.Url();
  for (unsigned i = 0; i < rel_list.length(); ++i) {
    anchor_data->rel.push_back(GetAnchorRel(rel_list.item(i)));
  }
  attributes.anchor_data = std::move(anchor_data);
}

void ProcessAnchorNode(const HTMLAnchorElement& anchor_element,
                       mojom::blink::AIPageContentAttributes& attributes) {
  ProcessAnchorNodeImpl(anchor_element, anchor_element.relList(),
                        *anchor_element.GetLayoutObject(), attributes);
}

void ProcessAnchorNode(const MathMLAnchorElement& anchor_element,
                       mojom::blink::AIPageContentAttributes& attributes) {
  CHECK(anchor_element.relList());
  ProcessAnchorNodeImpl(anchor_element, *anchor_element.relList(),
                        *anchor_element.GetLayoutObject(), attributes);
}

// Limits for MathML serialization:

// Maximum UTF-8 size of `stripped_mathml`.
constexpr size_t kMaxStrippedMathMLBytes = 65536;  // 64 KiB

// Maximum DOM nesting depth before aborting recursive MathML serialization.
constexpr int kMaxMathMLSerializationDepth = 64;

// Escapes XML special characters ('&', '<', '>', and attribute quotes/control
// chars per `entity_mask`) and '$' (for LLM LaTeX delimiter safety). Returns
// false if the size limit is exceeded.
bool AppendEscapedString(const StringView& text,
                         EntityMask entity_mask,
                         StringBuilder& builder) {
  if (builder.length() + text.length() > kMaxStrippedMathMLBytes) {
    return false;
  }
  bool is_first = true;
  for (const StringView& part : text.Split('$')) {
    if (!is_first) {
      builder.Append("&#36;");
    }
    is_first = false;
    MarkupFormatter::AppendCharactersReplacingEntities(part, entity_mask,
                                                       builder);
  }
  return builder.length() <= kMaxStrippedMathMLBytes;
}

// Allowlists only un-namespaced MathML attributes that carry equation
// meaning (`alttext`, which often holds the LaTeX source), symbol variant
// (`mathvariant`), or matrix cell span (`rowspan`, `columnspan`), stripping
// styling and general DOM/ARIA attributes.
bool ShouldSerializeMathMLAttribute(const QualifiedName& name) {
  if (!name.NamespaceURI().IsNull()) {
    return false;
  }
  const AtomicString& local_name = name.LocalName();
  return local_name == "alttext" ||
         local_name == mathml_names::kMathvariantAttr.LocalName() ||
         local_name == mathml_names::kRowspanAttr.LocalName() ||
         local_name == mathml_names::kColumnspanAttr.LocalName();
}

// Returns true if `element` is an outermost <math> element (i.e. not nested
// inside another <math> ancestor, such as via <mtext>).
bool IsRootMathElement(const MathMLElement& element) {
  if (!element.HasTagName(mathml_names::kMathTag)) {
    return false;
  }
  for (const Element* ancestor = element.parentElement(); ancestor;
       ancestor = ancestor->parentElement()) {
    if (ancestor->HasTagName(mathml_names::kMathTag)) {
      return false;
    }
  }
  return true;
}

// Recursively serializes `node` and its visible descendants into sanitized
// MathML in `builder`. `depth` is 1-indexed from the root <math> element.
// `should_preserve_whitespace` is true when inside token elements where
// whitespace is significant (<mtext>, <ms>). Returns false to abort early if
// depth or size limits are exceeded.
bool SerializeMathMLNode(const Node& node,
                         StringBuilder& builder,
                         int depth,
                         bool should_preserve_whitespace) {
  if (builder.length() > kMaxStrippedMathMLBytes ||
      depth > kMaxMathMLSerializationDepth) {
    return false;
  }

  if (const auto* text = DynamicTo<Text>(node)) {
    if (text->data().empty()) {
      return true;
    }
    // Non-whitespace text must have a LayoutObject so unrendered stray text
    // (e.g. directly inside <mrow> or <svg>) is skipped. Whitespace-only text
    // cannot rely on GetLayoutObject() because <mtext> (display: block math)
    // blockifies child elements, causing Blink to omit LayoutText for spaces
    // in e.g. `<span> </span>` or after `</svg>`.
    const bool should_keep_text = text->data().ContainsOnlyWhitespaceOrEmpty()
                                      ? should_preserve_whitespace
                                      : text->GetLayoutObject() != nullptr;
    if (!should_keep_text) {
      return true;
    }
    return AppendEscapedString(text->data(), kEntityMaskInPcdata, builder);
  }

  const auto* element = DynamicTo<Element>(node);
  if (!element) {
    return true;
  }
  // Drop <annotation>, <annotation-xml>, <script>, and <style> subtrees.
  // Note that <script> and <style> directly inside <math> are parsed into the
  // MathML namespace and receive layout objects from mathml.css.
  if (element->HasTagName(mathml_names::kAnnotationTag) ||
      element->HasTagName(mathml_names::kAnnotationXmlTag) ||
      EqualIgnoringAsciiCase(element->localName(), "script") ||
      EqualIgnoringAsciiCase(element->localName(), "style")) {
    return true;
  }
  // Drop hidden or redacted subtrees (display:none, visibility:hidden,
  // <mphantom>, or custom password CSS) so the serialized DOM matches visible
  // layout extraction.
  const LayoutObject* element_layout_object = element->GetLayoutObject();
  if (!element_layout_object || !IsVisible(*element_layout_object) ||
      ShouldRedactSubtree(GetRedactionDecision(*element_layout_object))) {
    return true;
  }

  const auto* mathml_element = DynamicTo<MathMLElement>(element);
  if (!mathml_element) {
    // Unwrap foreign (HTML/SVG) elements (e.g. `<mtext>if <b>n</b></mtext>`)
    // to keep their visible text without emitting non-MathML tags. Do not
    // preserve whitespace inside `<svg>` so formatting whitespace between SVG
    // tags (which has no LayoutObject) is not emitted.
    const bool should_foreign_preserve_whitespace =
        should_preserve_whitespace && !element->IsSVGElement();
    for (Node* child = element->firstChild(); child;
         child = child->nextSibling()) {
      if (!SerializeMathMLNode(*child, builder, depth + 1,
                               should_foreign_preserve_whitespace)) {
        return false;
      }
    }
    return true;
  }

  const AtomicString& tag_name = mathml_element->localName();
  builder.Append('<');
  builder.Append(tag_name);
  for (const auto& attribute : mathml_element->Attributes()) {
    if (ShouldSerializeMathMLAttribute(attribute.GetName())) {
      builder.Append(' ');
      builder.Append(attribute.LocalName());
      builder.Append("=\"");
      if (!AppendEscapedString(attribute.Value(), kEntityMaskInAttributeValue,
                               builder)) {
        return false;
      }
      builder.Append('"');
    }
  }
  builder.Append('>');
  // Only preserve whitespace-only text nodes inside <mtext> (prose text)
  // and <ms> (string literals), where spaces carry word/string separation
  // (including across inline HTML children like `<span> </span>`); between
  // other MathML tags, whitespace is source formatting ignored by layout.
  const bool should_preserve_child_whitespace =
      mathml_element->HasTagName(mathml_names::kMtextTag) ||
      mathml_element->HasTagName(mathml_names::kMsTag);
  for (Node* child = mathml_element->firstChild(); child;
       child = child->nextSibling()) {
    if (!SerializeMathMLNode(*child, builder, depth + 1,
                             should_preserve_child_whitespace)) {
      return false;
    }
  }
  builder.Append("</");
  builder.Append(tag_name);
  builder.Append('>');
  return builder.length() <= kMaxStrippedMathMLBytes;
}

void ProcessRootMathNode(const MathMLElement& mathml_element,
                         mojom::blink::AIPageContentAttributes& attributes) {
  attributes.attribute_type = mojom::blink::AIPageContentAttributeType::kMath;
  const LayoutObject& layout_object = *mathml_element.GetLayoutObject();
  if (!IsVisible(layout_object)) {
    return;
  }

  auto math_data = mojom::blink::AIPageContentMathData::New();
  math_data->is_block = !layout_object.IsInline();

  StringBuilder builder;
  if (SerializeMathMLNode(mathml_element, builder, /*depth=*/1,
                          /*should_preserve_whitespace=*/false)) {
    String serialized = ReplaceUnpairedSurrogates(builder);
    const size_t byte_size = serialized.Utf8().length();
    if (byte_size <= kMaxStrippedMathMLBytes) {
      base::UmaHistogramCounts1M(
          "OptimizationGuide.AIPageContent.MathSerializedSize",
          base::saturated_cast<int>(byte_size));
      math_data->stripped_mathml = std::move(serialized);
    }
  }
  attributes.math_data = std::move(math_data);
}

bool ShouldProcessMathElement(const MathMLElement& mathml_element) {
  if (!RuntimeEnabledFeatures::AIPageContentIncludeMathMLEnabled()) {
    return false;
  }
  // Only MathML <a> links and the root <math> element generate specialized
  // nodes. Non-root MathML descendants continue to fall through to the legacy
  // layout walk (emitting child kText, kTable, and kAnchor nodes) for backward
  // compatibility with consumers that do not yet read `stripped_mathml`.
  return IsA<MathMLAnchorElement>(mathml_element) ||
         IsRootMathElement(mathml_element);
}

void ProcessMathElement(const MathMLElement& mathml_element,
                        mojom::blink::AIPageContentAttributes& attributes) {
  if (const auto* mathml_anchor =
          DynamicTo<MathMLAnchorElement>(mathml_element)) {
    // Note: Also requires the MathMLAnchorElement feature to be enabled so the
    // parser creates a MathMLAnchorElement instead of a generic MathMLElement.
    ProcessAnchorNode(*mathml_anchor, attributes);
    return;
  }
  // ShouldProcessMathElement() only accepts MathML <a> links (handled above)
  // and root <math> elements.
  CHECK(IsRootMathElement(mathml_element));
  ProcessRootMathNode(mathml_element, attributes);
}

void ProcessTableNode(const LayoutTable& layout_table,
                      mojom::blink::AIPageContentAttributes& attributes) {
  attributes.attribute_type = mojom::blink::AIPageContentAttributeType::kTable;
  if (!IsVisible(layout_table)) {
    return;
  }

  auto table_data = mojom::blink::AIPageContentTableData::New();
  for (auto* section = layout_table.FirstChild(); section;
       section = section->NextSibling()) {
    if (section->IsTableCaption()) {
      auto* caption = To<LayoutTableCaption>(section);
      // `DisplayLockContext` force-unlocks `display: table` itself, while
      // `display: table-caption` can still be locked independently.
      if (AreChildrenBlockedByDisplayLock(*caption) &&
          RuntimeEnabledFeatures::
              AIPageContentPreserveRenderedWhitespaceEnabled()) {
        continue;
      }
      StringBuilder table_name;
      for (auto* child = caption->FirstChild(); child;
           child = child->NextSibling()) {
        if (const auto* layout_text = DynamicTo<LayoutText>(*child)) {
          table_name.Append(ExtractLayoutText(*layout_text));
        }
      }
      table_data->table_name = ReplaceUnpairedSurrogates(table_name);
    }
  }
  attributes.table_data = std::move(table_data);
}

void ProcessFormNode(const HTMLFormElement& form_element,
                     mojom::blink::AIPageContentAttributes& attributes) {
  attributes.attribute_type = mojom::blink::AIPageContentAttributeType::kForm;
  if (!IsVisible(*form_element.GetLayoutObject())) {
    return;
  }
  auto form_data = mojom::blink::AIPageContentFormData::New();
  if (const auto& name = form_element.GetName()) {
    form_data->form_name = ReplaceUnpairedSurrogates(name);
  }
  form_data->action_url = KURL(form_element.action());

  attributes.form_data = std::move(form_data);
}

// Roles that accept aria-checked, per WAI-ARIA. We only surface aria-checked
// for these roles to avoid exposing unsupported states.
bool RoleSupportsAriaChecked(ax::mojom::blink::Role role) {
  switch (role) {
    case ax::mojom::blink::Role::kCheckBox:
    case ax::mojom::blink::Role::kListBoxOption:
    case ax::mojom::blink::Role::kMenuItemCheckBox:
    case ax::mojom::blink::Role::kMenuItemRadio:
    case ax::mojom::blink::Role::kMenuListOption:
    case ax::mojom::blink::Role::kRadioButton:
    case ax::mojom::blink::Role::kSwitch:
    case ax::mojom::blink::Role::kTreeItem:
      return true;
    default:
      return false;
  }
}

// aria-placeholder is intended for text entry widgets, so scope to text fields
// and combobox-like roles.
bool RoleSupportsAriaPlaceholder(ax::mojom::blink::Role role) {
  return ui::IsTextField(role) || ui::IsComboBox(role);
}

// aria-autocomplete is defined on text fields (non-native role="combobox" maps
// to kComboBoxGrouping and is emitted as a container rather than a form
// control in Blink).
bool RoleSupportsAriaAutocomplete(ax::mojom::blink::Role role) {
  return ui::IsTextField(role);
}

std::optional<mojom::blink::AIPageContentAriaAutocomplete> GetAriaAutocomplete(
    const Element& element) {
  const AtomicString& value =
      AXObject::AriaAttribute(element, html_names::kAriaAutocompleteAttr);
  if (value.empty()) {
    return std::nullopt;
  }
  const StringView stripped = StringView(value).StripWhiteSpace();
  if (EqualIgnoringAsciiCase(stripped, "none")) {
    return mojom::blink::AIPageContentAriaAutocomplete::kNone;
  }
  if (EqualIgnoringAsciiCase(stripped, "inline")) {
    return mojom::blink::AIPageContentAriaAutocomplete::kInline;
  }
  if (EqualIgnoringAsciiCase(stripped, "list")) {
    return mojom::blink::AIPageContentAriaAutocomplete::kList;
  }
  if (EqualIgnoringAsciiCase(stripped, "both")) {
    return mojom::blink::AIPageContentAriaAutocomplete::kBoth;
  }
  return std::nullopt;
}

bool IsAriaRangeRole(ax::mojom::blink::Role role) {
  using ax::mojom::blink::Role;
  switch (role) {
    case Role::kMeter:
    case Role::kProgressIndicator:
    case Role::kScrollBar:
    case Role::kSlider:
    case Role::kSpinButton:
      return true;
    default:
      return false;
  }
}

bool IsNativeRangeControlType(mojom::blink::FormControlType form_control_type) {
  return form_control_type == mojom::blink::FormControlType::kInputRange ||
         form_control_type == mojom::blink::FormControlType::kInputNumber;
}

std::optional<double> ParseFiniteDouble(const StringView& value) {
  const StringView stripped = value.StripWhiteSpace();
  if (stripped.empty()) {
    return std::nullopt;
  }
  const std::optional<double> parsed = StringToDouble(stripped);
  if (!parsed.has_value() || !std::isfinite(*parsed)) {
    return std::nullopt;
  }
  return parsed;
}

std::optional<double> ParseAriaNumberAttribute(const Element& element,
                                               const QualifiedName& attribute) {
  return ParseFiniteDouble(AXObject::AriaAttribute(element, attribute));
}

bool HasAnyRangeData(const mojom::blink::AIPageContentRangeData& data) {
  return data.min_value.has_value() || data.max_value.has_value() ||
         data.current_value.has_value() || data.step.has_value();
}

void PopulateNativeInputRangeData(
    const HTMLInputElement& input_element,
    mojom::blink::AIPageContentAttributes& attributes) {
  if (!IsNativeRangeControlType(input_element.FormControlType())) {
    return;
  }

  auto range_data = mojom::blink::AIPageContentRangeData::New();
  const StepRange step_range = input_element.CreateStepRange(kRejectAny);
  if (step_range.HasMin()) {
    const double min_val = step_range.Minimum().ToDouble();
    if (std::isfinite(min_val)) {
      range_data->min_value = min_val;
    }
  }
  if (step_range.HasMax()) {
    const double max_val = step_range.Maximum().ToDouble();
    if (std::isfinite(max_val)) {
      range_data->max_value = max_val;
    }
  }
  if (range_data->min_value.has_value() && range_data->max_value.has_value() &&
      *range_data->max_value < *range_data->min_value) {
    range_data->max_value = range_data->min_value;
  }
  if (step_range.HasStep()) {
    const double step_val = step_range.Step().ToDouble();
    // `blink::Decimal` has a wider exponent range than `double`, so extreme
    // values (e.g. `step="1e-400"`) can underflow to `0.0` or overflow to
    // `Inf`. Fall back to the HTML default step of `1.0` rather than omitting
    // `step` (which signals `step="any"`).
    range_data->step =
        (std::isfinite(step_val) && step_val > 0.0) ? step_val : 1.0;
  }
  if (!ShouldRedactSubtree(attributes.redaction_decision)) {
    const double current_val = input_element.valueAsNumber();
    if (std::isfinite(current_val)) {
      range_data->current_value = current_val;
    }
  }
  if (HasAnyRangeData(*range_data)) {
    attributes.range_data = std::move(range_data);
  }
}

void PopulateAriaRangeData(const Element* element,
                           ax::mojom::blink::Role aria_role,
                           mojom::blink::AIPageContentAttributes& attributes) {
  if (!element || !IsAriaRangeRole(aria_role) || attributes.range_data ||
      attributes.redaction_decision !=
          mojom::blink::AIPageContentRedactionDecision::kNoRedactionNecessary) {
    return;
  }
  // Native `<input type="range">` / `<input type="number">` inputs already used
  // authoritative HTML bounds in `PopulateNativeInputRangeData()`.
  if (const auto* input_element = DynamicTo<HTMLInputElement>(element);
      input_element &&
      IsNativeRangeControlType(input_element->FormControlType())) {
    return;
  }

  const std::optional<double> min_value =
      ParseAriaNumberAttribute(*element, html_names::kAriaValueminAttr);
  std::optional<double> max_value =
      ParseAriaNumberAttribute(*element, html_names::kAriaValuemaxAttr);
  if (min_value.has_value() && max_value.has_value() &&
      *max_value < *min_value) {
    max_value = min_value;
  }
  const std::optional<double> current_value =
      ParseAriaNumberAttribute(*element, html_names::kAriaValuenowAttr);
  if (!min_value.has_value() && !max_value.has_value() &&
      !current_value.has_value()) {
    return;
  }

  auto range_data = mojom::blink::AIPageContentRangeData::New();
  range_data->min_value = min_value;
  range_data->max_value = max_value;
  range_data->current_value = current_value;
  attributes.range_data = std::move(range_data);
}

// Maps ARIA roles to a FormControlType where the semantics are clear enough to
// surface APC form control data.
bool FormControlTypeForAriaRole(ax::mojom::blink::Role role,
                                mojom::blink::FormControlType* out_type) {
  switch (role) {
    case ax::mojom::blink::Role::kCheckBox:
    case ax::mojom::blink::Role::kMenuItemCheckBox:
    case ax::mojom::blink::Role::kSwitch:
      *out_type = mojom::blink::FormControlType::kInputCheckbox;
      return true;
    case ax::mojom::blink::Role::kMenuItemRadio:
    case ax::mojom::blink::Role::kRadioButton:
      *out_type = mojom::blink::FormControlType::kInputRadio;
      return true;
    case ax::mojom::blink::Role::kSearchBox:
      *out_type = mojom::blink::FormControlType::kInputSearch;
      return true;
    case ax::mojom::blink::Role::kTextField:
    case ax::mojom::blink::Role::kTextFieldWithComboBox:
      *out_type = mojom::blink::FormControlType::kInputText;
      return true;
    default:
      return false;
  }
}

LayoutUnit ResolveDefaultLineHeight(const ComputedStyle& style) {
  if (!RuntimeEnabledFeatures::
          AIPageContentAvoidColdFontLoadForLineHeightEnabled()) {
    return style.ComputedLineHeightAsFixed();
  }
  // W3C CSS 2.1 section 10.8.1 recommended normal line-height multiplier.
  constexpr float kNormalLineHeightFactor = 1.2f;
  return style.ComputedLineHeightAsFixedIfFontCached().value_or(
      LayoutUnit::FromFloatRound(style.ComputedFontSize() *
                                 kNormalLineHeightFactor));
}

uint32_t ComputeDefaultLineHeightPx(const ComputedStyle& style) {
  const LayoutUnit adjusted_line_height =
      absolute_zoom::AdjustLayoutUnit(ResolveDefaultLineHeight(style), style);
  // Consumers use this as a minimum row size, so keep fractional and zero-ish
  // values conservative instead of rounding down to 0.
  return static_cast<uint32_t>(std::max(1, adjusted_line_height.Ceil()));
}

// Used only when there is no styled <html> LayoutObject, e.g. display:none or
// script removing the document element. In that case there is no meaningful
// author default, and browser callers only need a conservative positive hint.
constexpr uint32_t kDefaultLineHeightPx = 12;

uint32_t ComputeDefaultLineHeightPx(const LocalFrame& frame) {
  const Document& document = *frame.GetDocument();

  if (Element* document_element = document.documentElement()) {
    if (const LayoutObject* layout_object =
            document_element->GetLayoutObject()) {
      // Prefer the <html> style because authors set the frame default there.
      return ComputeDefaultLineHeightPx(layout_object->Style());
    }
  }

  // If the document element or its layout object is missing, use a stable
  // default instead of deriving frame data from the LayoutView.
  return kDefaultLineHeightPx;
}

// Populates form control data for ARIA-based controls (e.g. role=checkbox).
// Returns true if ARIA form control data should be emitted for this element.
bool ProcessAriaFormControlNode(
    const Element& element,
    ax::mojom::blink::Role aria_role,
    mojom::blink::AIPageContentAttributes& attributes) {
  // Unknown and non-control roles are rejected by the mapping below.
  mojom::blink::FormControlType form_control_type;
  if (!FormControlTypeForAriaRole(aria_role, &form_control_type)) {
    return false;
  }

  bool aria_required =
      ui::SupportsRequired(aria_role) &&
      AXObject::IsAriaAttributeTrue(element, html_names::kAriaRequiredAttr);
  bool aria_readonly =
      ui::IsReadOnlySupported(aria_role) &&
      AXObject::IsAriaAttributeTrue(element, html_names::kAriaReadonlyAttr);

  String aria_placeholder;
  if (RoleSupportsAriaPlaceholder(aria_role)) {
    const AtomicString& aria_placeholder_attribute =
        AXObject::AriaAttribute(element, html_names::kAriaPlaceholderAttr);
    if (!aria_placeholder_attribute.empty()) {
      aria_placeholder = aria_placeholder_attribute;
    }
  }

  bool has_aria_checked = false;
  bool aria_checked = false;
  if (RoleSupportsAriaChecked(aria_role)) {
    // Keep aria-checked handling simple: require the attribute to be present,
    // and treat any non-false value (including "mixed") as true.
    has_aria_checked =
        AXObject::HasAriaAttribute(element, html_names::kAriaCheckedAttr);
    if (has_aria_checked) {
      aria_checked =
          AXObject::IsAriaAttributeTrue(element, html_names::kAriaCheckedAttr);
    }
  }

  attributes.attribute_type =
      mojom::blink::AIPageContentAttributeType::kFormControl;

  // Do not gate ARIA form control metadata on visibility. The node can still be
  // included when visible descendants keep the subtree in the APC tree, so we
  // preserve ARIA semantics for downstream consumers.
  attributes.form_control_data =
      mojom::blink::AIPageContentFormControlData::New();
  auto& form_control_data = *attributes.form_control_data;
  form_control_data.form_control_type = form_control_type;
  form_control_data.is_required = aria_required;
  form_control_data.is_readonly = aria_readonly;

  if (!aria_placeholder.empty()) {
    form_control_data.placeholder = ReplaceUnpairedSurrogates(aria_placeholder);
  }

  if (has_aria_checked) {
    form_control_data.is_checked = aria_checked;
  }
  if (RoleSupportsAriaAutocomplete(aria_role)) {
    form_control_data.aria_autocomplete = GetAriaAutocomplete(element);
  }
  return true;
}

// Returns a modal/modeless dialog attribute type if relevant.
std::optional<mojom::blink::AIPageContentAttributeType> GetDialogAttributeType(
    const Element* element,
    ax::mojom::blink::Role aria_role) {
  using AttributeType = mojom::blink::AIPageContentAttributeType;

  // Layout objects without DOM elements cannot be dialogs.
  if (!element) {
    return std::nullopt;
  }

  // Native <dialog> tracks whether showModal() placed it in modal state.
  if (const auto* dialog = DynamicTo<HTMLDialogElement>(element)) {
    if (!dialog->IsOpen()) {
      return std::nullopt;
    }

    return dialog->IsModal() ? AttributeType::kDialogModal
                             : AttributeType::kDialogModeless;
  }

  // Map ARIA dialogs.
  if (!ui::IsDialog(aria_role)) {
    return std::nullopt;
  }

  // alertdialog defaults to modal unless aria-modal is explicitly set.
  bool is_aria_modal = false;
  const bool has_aria_modal = AXObject::AriaBooleanAttribute(
      *element, html_names::kAriaModalAttr, &is_aria_modal);
  if (has_aria_modal) {
    return is_aria_modal ? AttributeType::kDialogModal
                         : AttributeType::kDialogModeless;
  }

  if (aria_role == ax::mojom::blink::Role::kAlertDialog) {
    return AttributeType::kDialogModal;
  }

  return AttributeType::kDialogModeless;
}

void ProcessFormControlNode(const HTMLFormControlElement& form_control_element,
                            mojom::blink::AIPageContentAttributes& attributes) {
  attributes.attribute_type =
      mojom::blink::AIPageContentAttributeType::kFormControl;
  if (!IsVisible(*form_control_element.GetLayoutObject())) {
    return;
  }
  attributes.form_control_data =
      mojom::blink::AIPageContentFormControlData::New();
  auto* form_control_data = attributes.form_control_data.get();
  form_control_data->form_control_type = form_control_element.FormControlType();
  form_control_data->field_name =
      ConvertNodeTextToUtf8(form_control_element.GetName());
  form_control_data->is_required = form_control_element.IsRequired();
  form_control_data->is_readonly = form_control_element.IsReadOnly();

  // Honor aria-required for native controls (and aria-readonly for text
  // controls below) only when the native attributes are not set. This follows
  // WAI-ARIA host language conflict guidance by keeping native semantics
  // authoritative when present.
  if (!form_control_data->is_required &&
      AXObject::IsAriaAttributeTrue(form_control_element,
                                    html_names::kAriaRequiredAttr)) {
    form_control_data->is_required = true;
  }

  if (const auto* text_control_element =
          DynamicTo<TextControlElement>(form_control_element)) {
    // Don't include password values as they are sensitive.
    const auto* input_element =
        DynamicTo<HTMLInputElement>(text_control_element);
    const bool is_native_password =
        input_element && input_element->HasBeenPasswordField();
    const bool is_custom_password_css =
        text_control_element->HasBeenHeuristicCustomPasswordCSS();
    const bool is_custom_password_js =
        text_control_element->HasBeenHeuristicCustomPasswordJS();

    if (is_native_password || is_custom_password_css || is_custom_password_js) {
      // Treat non-empty `SuggestedValue()` as non-empty so page-load autofilled
      // passwords gated until a user gesture are redacted (preventing child
      // text extraction from the UA shadow `#placeholder` and enabling
      // screenshot redaction geometry).
      if (text_control_element->Value().empty() &&
          text_control_element->SuggestedValue().empty()) {
        attributes.redaction_decision =
            is_native_password ? mojom::blink::AIPageContentRedactionDecision::
                                     kUnredacted_EmptyPassword
                               : mojom::blink::AIPageContentRedactionDecision::
                                     kUnredacted_EmptyCustomPassword;
      } else {
        if (is_native_password) {
          attributes.redaction_decision = mojom::blink::
              AIPageContentRedactionDecision::kRedacted_HasBeenPassword;
        } else if (is_custom_password_css) {
          attributes.redaction_decision = mojom::blink::
              AIPageContentRedactionDecision::kRedacted_CustomPassword_CSS;
        } else if (is_custom_password_js) {
          attributes.redaction_decision = mojom::blink::
              AIPageContentRedactionDecision::kRedacted_CustomPassword_JS;
        }
      }
    }
    // In Blink, `HTMLInputElement` subclasses `TextControlElement` for all
    // input types. Skip `field_value` for checkboxes and radio buttons because
    // their `Value()` is a form-submission identifier (defaulting to "on" even
    // when unchecked) rather than user-entered text or checked state.
    const bool is_checkable_input =
        input_element && input_element->IsCheckable();
    if (!is_checkable_input &&
        !ShouldRedactSubtree(attributes.redaction_decision)) {
      String field_value = text_control_element->Value();
      // Surface human-readable `aria-valuetext` in `field_value` for native
      // range/number inputs while `range_data->current_value` holds the numeric
      // value. Require `kNoRedactionNecessary` so empty password-like inputs
      // (`kUnredacted_EmptyPassword` / `kUnredacted_EmptyCustomPassword`) do
      // not leak `aria-valuetext`.
      if (input_element &&
          attributes.redaction_decision ==
              mojom::blink::AIPageContentRedactionDecision::
                  kNoRedactionNecessary &&
          IsNativeRangeControlType(form_control_data->form_control_type)) {
        const AtomicString& aria_valuetext = AXObject::AriaAttribute(
            *input_element, html_names::kAriaValuetextAttr);
        if (!aria_valuetext.empty()) {
          field_value = aria_valuetext;
        }
      }
      form_control_data->field_value = ReplaceUnpairedSurrogates(field_value);
    }
    if (input_element) {
      PopulateNativeInputRangeData(*input_element, attributes);
    }
    // Use `StrippedPlaceholder()` rather than `GetPlaceholderValue()` because
    // `GetPlaceholderValue()` returns `SuggestedValue()` when non-empty (e.g.
    // for page-load autofilled passwords gated until a user gesture or
    // autofill previews).
    String placeholder_value = text_control_element->StrippedPlaceholder();
    if (placeholder_value.empty()) {
      const AtomicString& aria_placeholder = AXObject::AriaAttribute(
          form_control_element, html_names::kAriaPlaceholderAttr);
      if (!aria_placeholder.empty()) {
        placeholder_value = aria_placeholder;
      }
    }
    form_control_data->placeholder =
        ReplaceUnpairedSurrogates(placeholder_value);

    if (!form_control_data->is_readonly &&
        AXObject::IsAriaAttributeTrue(form_control_element,
                                      html_names::kAriaReadonlyAttr)) {
      form_control_data->is_readonly = true;
    }

    if (text_control_element->IsTextControl()) {
      form_control_data->aria_autocomplete =
          GetAriaAutocomplete(form_control_element);
    }
  }
  if (const auto* html_input_element =
          DynamicTo<HTMLInputElement>(form_control_element)) {
    if (!ShouldRedactSubtree(attributes.redaction_decision)) {
      form_control_data->is_checked = html_input_element->Checked();
    }
    form_control_data->has_datalist = html_input_element->DataList() != nullptr;
  }
  if (const auto* select_element =
          DynamicTo<HTMLSelectElement>(form_control_element);
      select_element && !ShouldRedactSubtree(attributes.redaction_decision)) {
    for (auto& option_element : select_element->GetOptionList()) {
      auto select_option = mojom::blink::AIPageContentSelectOption::New();
      select_option->value = ReplaceUnpairedSurrogates(option_element.value());
      select_option->text = ReplaceUnpairedSurrogates(option_element.text());
      if (select_option->text.empty()) {
        select_option->text =
            ReplaceUnpairedSurrogates(option_element.DisplayLabel());
      }
      select_option->is_selected = option_element.Selected();
      select_option->disabled = option_element.IsDisabledFormControl();
      form_control_data->select_options.push_back(std::move(select_option));
    }
  }
}

mojom::blink::AIPageContentTableRowType GetTableRowType(
    const LayoutTableRow& layout_table_row) {
  if (auto* section = layout_table_row.Section()) {
    if (auto* table_section_element =
            DynamicTo<HTMLElement>(section->GetNode())) {
      if (table_section_element->HasTagName(html_names::kTheadTag)) {
        return mojom::blink::AIPageContentTableRowType::kHeader;
      } else if (table_section_element->HasTagName(html_names::kTfootTag)) {
        return mojom::blink::AIPageContentTableRowType::kFooter;
      }
    }
  }
  return mojom::blink::AIPageContentTableRowType::kBody;
}

void ProcessTableRowNode(const LayoutTableRow& layout_table_row,
                         mojom::blink::AIPageContentAttributes& attributes) {
  attributes.attribute_type =
      mojom::blink::AIPageContentAttributeType::kTableRow;
  if (!IsVisible(layout_table_row)) {
    return;
  }

  auto table_row_data = mojom::blink::AIPageContentTableRowData::New();
  table_row_data->row_type = GetTableRowType(layout_table_row);
  attributes.table_row_data = std::move(table_row_data);
}

mojom::blink::AIPageContentCssPosition ConvertCssPosition(
    EPosition css_position) {
  switch (css_position) {
    case EPosition::kStatic:
      return mojom::blink::AIPageContentCssPosition::kStatic;
    case EPosition::kRelative:
      return mojom::blink::AIPageContentCssPosition::kRelative;
    case EPosition::kAbsolute:
      return mojom::blink::AIPageContentCssPosition::kAbsolute;
    case EPosition::kFixed:
      return mojom::blink::AIPageContentCssPosition::kFixed;
    case EPosition::kSticky:
      return mojom::blink::AIPageContentCssPosition::kSticky;
  }
  NOTREACHED();
}

// Records latency metrics for the given latency and total latency.
void RecordLatencyMetrics(base::TimeTicks start_time,
                          base::TimeTicks synchronous_execution_start_time,
                          base::TimeTicks end_time,
                          bool is_main_frame,
                          const mojom::blink::AIPageContentOptions& options) {
  const base::TimeDelta latency = end_time - synchronous_execution_start_time;
  const base::TimeDelta latency_with_scheduling_delay = end_time - start_time;

  const auto trace_track =
      perfetto::Track(base::trace_event::GetNextGlobalTraceId());

  if (is_main_frame) {
    UMA_HISTOGRAM_TIMES(
        "OptimizationGuide.AIPageContent.RendererLatency.MainFrame", latency);
    TRACE_EVENT_BEGIN("loading", "AIPageContentGenerationMainFrame",
                      trace_track, synchronous_execution_start_time);
  } else {
    UMA_HISTOGRAM_TIMES(
        "OptimizationGuide.AIPageContent.RendererLatency.RemoteSubFrame",
        latency);
    TRACE_EVENT_BEGIN("loading", "AIPageContentGenerationRemoteSubFrame",
                      trace_track, synchronous_execution_start_time);
  }
  TRACE_EVENT_END("loading", trace_track, end_time);

  if (options.on_critical_path) {
    if (is_main_frame) {
      UMA_HISTOGRAM_TIMES(
          "OptimizationGuide.AIPageContent.RendererLatencyWithSchedulingDelay."
          "Critical."
          "MainFrame",
          latency_with_scheduling_delay);
    } else {
      UMA_HISTOGRAM_TIMES(
          "OptimizationGuide.AIPageContent.RendererLatencyWithSchedulingDelay."
          "Critical."
          "RemoteSubFrame",
          latency_with_scheduling_delay);
    }
  } else {
    if (is_main_frame) {
      UMA_HISTOGRAM_TIMES(
          "OptimizationGuide.AIPageContent.RendererLatencyWithSchedulingDelay."
          "NonCritical."
          "MainFrame",
          latency_with_scheduling_delay);
    } else {
      UMA_HISTOGRAM_TIMES(
          "OptimizationGuide.AIPageContent.RendererLatencyWithSchedulingDelay."
          "NonCritical."
          "RemoteSubFrame",
          latency_with_scheduling_delay);
    }
  }
}

// Returns true if extracting the content can't be deferred until the next
// frame.
bool NeedsSyncExtraction(const mojom::blink::AIPageContentOptions& options) {
  return options.on_critical_path;
}

const mojom::blink::AIPageContentNode* FindContentNode(
    const mojom::blink::AIPageContentNode* current_node,
    DOMNodeId target_id) {
  if (!current_node) {
    return nullptr;
  }
  if (current_node->content_attributes &&
      current_node->content_attributes->dom_node_id == target_id) {
    return current_node;
  }
  for (const auto& child : current_node->children_nodes) {
    if (const mojom::blink::AIPageContentNode* found =
            FindContentNode(child.get(), target_id)) {
      return found;
    }
  }
  return nullptr;
}

// Recursively traverses the content node tree, applying the given `offset` to
// all geometry fields. This is used to translate the coordinates of a subtree
// from one coordinate space to another, for example, to adjust a popup's
// geometry to be relative to the main frame's viewport.
void OffsetNodeGeometry(mojom::blink::AIPageContentNode& node,
                        const gfx::Vector2d& offset) {
  if (node.content_attributes && node.content_attributes->geometry) {
    node.content_attributes->geometry->outer_bounding_box.Offset(offset);
    node.content_attributes->geometry->visible_bounding_box.Offset(offset);
    for (gfx::Rect& rect :
         node.content_attributes->geometry->fragment_visible_bounding_boxes) {
      rect.Offset(offset);
    }
  }
  for (mojom::blink::AIPageContentNodePtr& child : node.children_nodes) {
    OffsetNodeGeometry(*child, offset);
  }
}
// LINT.ThenChange(//components/content_extraction/core/resources/annotated_page_content_extraction.ts:ExtractAnnotatedPageContent)

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(GetImageBytesStatus)
enum class GetImageBytesStatus {
  kSuccess = 0,
  kNodeNotFound = 1,
  kTargetFrameNotFound = 2,
  kAgentFrameNotFound = 3,
  kCrossTreeQuery = 4,
  kNotAnImage = 5,
  kImageError = 6,
  kNoResourceBuffer = 7,
  kBigBufferCopyFailed = 8,
  kDocumentMismatch = 9,
  kMaxValue = kDocumentMismatch,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:AIPageContentGetImageBytesStatus)

void RecordGetImageBytesStatus(GetImageBytesStatus status) {
  base::UmaHistogramEnumeration(
      "OptimizationGuide.AIPageContent.GetImageBytes.Status", status);
}

}  // namespace

// static
const char AIPageContentAgent::kSupplementName[] = "AIPageContentAgent";

// static
AIPageContentAgent* AIPageContentAgent::From(Document& document) {
  return Supplement<Document>::From<AIPageContentAgent>(document);
}

// static
void AIPageContentAgent::BindReceiver(
    LocalFrame* frame,
    mojo::PendingReceiver<mojom::blink::AIPageContentAgent> receiver) {
  CHECK(frame && frame->GetDocument());
  CHECK(frame->IsLocalRoot());

  auto& document = *frame->GetDocument();
  auto* agent = AIPageContentAgent::From(document);
  if (!agent) {
    agent = MakeGarbageCollected<AIPageContentAgent>(
        base::PassKey<AIPageContentAgent>(), *frame);
    Supplement<Document>::ProvideTo(document, agent);
  }
  agent->Bind(std::move(receiver));
}

// static
AIPageContentAgent* AIPageContentAgent::GetOrCreateForTesting(
    Document& document) {
  auto* agent = AIPageContentAgent::From(document);
  if (!agent) {
    DCHECK(document.GetFrame());
    agent = MakeGarbageCollected<AIPageContentAgent>(
        base::PassKey<AIPageContentAgent>(), *document.GetFrame());
    Supplement<Document>::ProvideTo(document, agent);
  }
  return agent;
}

#if DCHECK_IS_ON()
// static
void AIPageContentAgent::
    EnableAutomaticActionableExtractionOnPageLoadForTesting(LocalFrame& frame) {
  // The caller, InstallSupplements(), runs right after a LocalDOMWindow
  // installs its Document, so `frame` should always expose one here.
  Document* document = frame.GetDocument();
  DCHECK(document);
  // Skip the initial empty document to avoid auto-build work before the real
  // navigation commits. Auto-builds for the initial empty document do not
  // provide useful coverage and can interfere with subsequent loads.
  if (document->IsInitialEmptyDocument()) {
    return;
  }
  auto* agent = AIPageContentAgent::GetOrCreateForTesting(*document);
  agent->ListenForDOMContentLoadedForAutoBuild();
}
#endif

AIPageContentAgent::AIPageContentAgent(base::PassKey<AIPageContentAgent>,
                                       LocalFrame& frame)
    : Supplement<Document>(*frame.GetDocument()),
      receiver_set_(this, frame.DomWindow()) {
  DCHECK(frame.GetDocument());
}

AIPageContentAgent::~AIPageContentAgent() = default;

void AIPageContentAgent::Bind(
    mojo::PendingReceiver<mojom::blink::AIPageContentAgent> receiver) {
  receiver_set_.Add(
      std::move(receiver),
      GetSupplementable()->GetTaskRunner(TaskType::kInternalUserInteraction));
}

void AIPageContentAgent::Trace(Visitor* visitor) const {
  visitor->Trace(receiver_set_);
  Supplement<Document>::Trace(visitor);
#if DCHECK_IS_ON()
  visitor->Trace(auto_build_helper_);
#endif
}

void AIPageContentAgent::DidFinishPostLifecycleSteps(const LocalFrameView&) {
  for (auto& task : std::move(async_extraction_tasks_)) {
    std::move(task).Run();
  }
  async_extraction_tasks_.clear();
}

void AIPageContentAgent::GetAIPageContent(
    mojom::blink::AIPageContentOptionsPtr options,
    GetAIPageContentCallback callback) {
  base::TimeTicks start_time = base::TimeTicks::Now();

  LocalFrameView* view = GetSupplementable()->View();

  // If there's no lifecycle pending, we can't rely on post lifecycle
  // notifications and the layout is likely clean.
  const bool can_do_sync_extraction = !view || !view->LifecycleUpdatePending();

  // TODO(b/467336183): Remove VLOGs once resolved.
  if (can_do_sync_extraction || NeedsSyncExtraction(*options)) {
    VLOG(1) << "GetAIPageContent SYNC MainFrame: "
            << GetSupplementable()->IsInMainFrame();
    GetAIPageContentSync(std::move(options), std::move(callback), start_time);
    VLOG(1) << "GetAIPageContent SYNC DONE";
    return;
  }

  VLOG(1) << "GetAIPageContent ASYNC";

  EnsureLifecycleObserverRegistered();

  // We don't expect many overlapping calls to this service as the browser will
  // only issue one request at a time.
  async_extraction_tasks_.push_back(blink::BindOnce(
      &AIPageContentAgent::GetAIPageContentSync, WrapWeakPersistent(this),
      std::move(options), std::move(callback), start_time));
}

void AIPageContentAgent::GetImageBytes(int32_t dom_node_id,
                                       const DocumentToken& document_token,
                                       GetImageBytesCallback callback) {
  const Node* node = DOMNodeIds::NodeForId(dom_node_id);
  if (!node) {
    RecordGetImageBytesStatus(GetImageBytesStatus::kNodeNotFound);
    std::move(callback).Run(/*result=*/nullptr);
    return;
  }

  LocalFrame* target_frame = node->GetDocument().GetFrame();
  if (!target_frame) {
    RecordGetImageBytesStatus(GetImageBytesStatus::kTargetFrameNotFound);
    std::move(callback).Run(/*result=*/nullptr);
    return;
  }

  // Ensure the target frame containing the requested DOM node belongs to the
  // same local frame tree as this agent. This prevents cross-page/cross-tree
  // node queries since `DOMNodeIds` are process-wide unique.
  LocalFrame* agent_frame = GetSupplementable()->GetFrame();
  if (!agent_frame) {
    RecordGetImageBytesStatus(GetImageBytesStatus::kAgentFrameNotFound);
    std::move(callback).Run(/*result=*/nullptr);
    return;
  }

  CHECK(agent_frame->IsLocalRoot());
  if (&target_frame->LocalFrameRoot() != agent_frame) {
    RecordGetImageBytesStatus(GetImageBytesStatus::kCrossTreeQuery);
    std::move(callback).Run(/*result=*/nullptr);
    return;
  }

  // Ensure the node belongs to the exact document resolved on the browser side,
  // not another frame sharing the same `LocalFrameRoot` or a newly navigated
  // document.
  if (node->GetDocument().Token() != document_token) {
    RecordGetImageBytesStatus(GetImageBytesStatus::kDocumentMismatch);
    std::move(callback).Run(/*result=*/nullptr);
    return;
  }

  const LayoutObject* layout_object = node->GetLayoutObject();
  if (!layout_object || !IsImage(*layout_object)) {
    RecordGetImageBytesStatus(GetImageBytesStatus::kNotAnImage);
    std::move(callback).Run(/*result=*/nullptr);
    return;
  }

  const ImageResourceContent* image_resource_content =
      GetImageResourceContent(*layout_object);
  if (!image_resource_content || image_resource_content->ErrorOccurred()) {
    RecordGetImageBytesStatus(GetImageBytesStatus::kImageError);
    std::move(callback).Run(/*result=*/nullptr);
    return;
  }

  scoped_refptr<const SharedBuffer> buffer =
      image_resource_content->ResourceBuffer();
  if (!buffer) {
    RecordGetImageBytesStatus(GetImageBytesStatus::kNoResourceBuffer);
    std::move(callback).Run(/*result=*/nullptr);
    return;
  }

  mojo_base::BigBuffer big_buffer(buffer->size());
  if (!buffer->GetBytes(base::span(big_buffer))) {
    RecordGetImageBytesStatus(GetImageBytesStatus::kBigBufferCopyFailed);
    std::move(callback).Run(/*result=*/nullptr);
    return;
  }

  auto result = mojom::blink::AIPageContentImageBytesResult::New();
  result->image_bytes = std::move(big_buffer);
  result->image_info = GetImageInfo(*layout_object, image_resource_content);

  RecordGetImageBytesStatus(GetImageBytesStatus::kSuccess);
  std::move(callback).Run(std::move(result));
}

void AIPageContentAgent::GetAIPageContentSync(
    mojom::blink::AIPageContentOptionsPtr options,
    GetAIPageContentCallback callback,
    base::TimeTicks start_time) const {
  const auto sync_start_time = base::TimeTicks::Now();

  auto content = GetAIPageContentInternal(*options);
  if (!content) {
    std::move(callback).Run(nullptr);
    return;
  }

  const auto end_time = base::TimeTicks::Now();
  RecordLatencyMetrics(start_time, sync_start_time, end_time,
                       GetSupplementable()->GetFrame()->IsOutermostMainFrame(),
                       *options);
  std::move(callback).Run(std::move(content));
}

void AIPageContentAgent::EnsureLifecycleObserverRegistered() {
  if (is_lifecycle_observer_registered_) {
    return;
  }
  DCHECK(GetSupplementable());
  if (auto* view = GetSupplementable()->View()) {
    view->RegisterForLifecycleNotifications(this);
    is_lifecycle_observer_registered_ = true;
  }
}

#if DCHECK_IS_ON()
AutoBuildHelper* AIPageContentAgent::GetOrCreateAutoBuildHelper() {
  if (!auto_build_helper_) {
    auto_build_helper_ = MakeGarbageCollected<AutoBuildHelper>(*this);
  }
  return auto_build_helper_.Get();
}

void AIPageContentAgent::ListenForDOMContentLoadedForAutoBuild() {
  Document* document = GetSupplementable();
  if (!document) {
    return;
  }

  // Register the DOMContentLoaded listener and schedule the auto-build after
  // the event dispatch completes. This keeps auto-build out of document
  // installation/handler execution windows where frame state can be unstable.
  GetOrCreateAutoBuildHelper()->StartListening();
}

void AIPageContentAgent::RunAutoBuildAfterDOMContentLoadedForTesting() {
  GetOrCreateAutoBuildHelper()->RunAfterDOMContentLoaded();
}
#endif

void AIPageContentAgent::ExtractPageContentForTest() {
  mojom::blink::AIPageContentOptions options;
  options.on_critical_path = true;
  options.mode = mojom::blink::AIPageContentMode::kActionableElements;
  auto content = GetAIPageContentInternal(options);
  CHECK(content);
  CHECK(content->root_node);
}

String AIPageContentAgent::DumpContentNodeTreeForTest() {
  mojom::blink::AIPageContentOptions options;
  options.on_critical_path = true;
  options.mode = mojom::blink::AIPageContentMode::kActionableElements;
  auto content = GetAIPageContentInternal(options);
  CHECK(content);
  CHECK(content->root_node);

  return ContentNodeTreeToString(content->root_node.get());
}

String AIPageContentAgent::DumpContentNodeForTest(Node* node) {
  CHECK(node);

  mojom::blink::AIPageContentOptions options;
  options.on_critical_path = true;
  options.mode = mojom::blink::AIPageContentMode::kActionableElements;
  auto content = GetAIPageContentInternal(options);
  CHECK(content);
  CHECK(content->root_node);

  DOMNodeId target_id = node->GetDomNodeId();
  if (target_id == kInvalidDOMNodeId) {
    return "Error: node has no DOMNodeId";
  }

  const mojom::blink::AIPageContentNode* found_node =
      FindContentNode(content->root_node.get(), target_id);

  if (!found_node) {
    return "Error: content node not found for the given DOM node";
  }

  return ContentNodeToString(found_node, /*format_on_single_line=*/false);
}

mojom::blink::AIPageContentPtr AIPageContentAgent::GetAIPageContentInternal(
    const mojom::blink::AIPageContentOptions& options) const {
  LocalFrame* frame = GetSupplementable()->GetFrame();
  if (!frame || !frame->GetDocument() || !frame->GetDocument()->View()) {
    return nullptr;
  }

  ContentBuilder builder(options);
  return builder.Build(*frame);
}

// If a corresponding iOS APC change needs to be done as a follow-up, please
// add a TODO and/or file a bug to track the work.
// LINT.IfChange(AIPageContentBuilder)
AIPageContentAgent::ContentBuilder::ContentBuilder(
    const mojom::blink::AIPageContentOptions& options)
    : options_(options) {
  // Build a typed O(1) membership set once so node-id policy checks do not
  // rescan the allowlisted attribute types for every content node in the tree.
  if (!options.node_id_allowlist) {
    return;
  }
  for (const auto attribute_type : *options.node_id_allowlist) {
    allowlisted_attribute_types_.Put(attribute_type);
  }
}

AIPageContentAgent::ContentBuilder::~ContentBuilder() = default;

namespace {

DOMNodeId GetAccessibilityFocusedDOMNodeId(const LocalFrame& frame) {
  const Document* document = frame.GetDocument();
  if (!document) {
    return kInvalidDOMNodeId;
  }

  AXObjectCache* ax_object_cache = document->ExistingAXObjectCache();
  if (!ax_object_cache) {
    return kInvalidDOMNodeId;
  }

  Node* ax_focused_node = ax_object_cache->GetAccessibilityFocus();
  if (!ax_focused_node) {
    return kInvalidDOMNodeId;
  }

  return DOMNodeIds::IdForNode(ax_focused_node);
}

}  // namespace

mojom::blink::AIPageContentPtr AIPageContentAgent::ContentBuilder::Build(
    LocalFrame& frame) {
  TRACE_EVENT0("blink", "AIPageContentAgent::ContentBuilder::Build");
  auto& document = *frame.GetDocument();

  mojom::blink::AIPageContentPtr page_content =
      mojom::blink::AIPageContent::New();
  if (RuntimeEnabledFeatures::
          AIPageContentPreserveRenderedWhitespaceEnabled()) {
    page_content->emits_rendered_whitespace = true;
  }

  DisplayLockDocumentState::ScopedForceActivatableDisplayLocks
      forced_activatable_locks;

  // If we're doing this extraction as a part of the document lifecycle, we
  // can't invalidate style/layout or dispatch script events.
  if (!document.InvalidationDisallowed()) {
    if (RuntimeEnabledFeatures::EditContextOnDemandEnabled()) {
      // Snapshot extracted local frames before calling
      // `CleanContextIfNeeded()`, since `contextrequest` listeners run
      // synchronously and may mutate the frame tree (e.g. removing an iframe)
      // or navigate `frame`. Walk `FirstChild()` / `NextSibling()` rather than
      // `TraverseNext()` so we do not cross `RemoteFrame` boundaries or descend
      // into redacted cross-site local subtrees.
      HeapVector<Member<LocalFrame>> frames = {&frame};
      for (wtf_size_t i = 0; i < frames.size(); ++i) {
        for (Frame* child = frames[i]->Tree().FirstChild(); child;
             child = child->Tree().NextSibling()) {
          auto* local_frame = DynamicTo<LocalFrame>(child);
          if (!local_frame) {
            continue;
          }
          if (options_->include_same_site_only &&
              !local_frame->IsOutermostMainFrame()) {
            const SecurityOrigin* frame_origin =
                local_frame->GetSecurityContext()->GetSecurityOrigin();
            const SecurityOrigin* main_frame_origin =
                local_frame->Top()->GetSecurityContext()->GetSecurityOrigin();
            CHECK(frame_origin);
            CHECK(main_frame_origin);
            if (!frame_origin->IsSameSiteWith(main_frame_origin)) {
              continue;
            }
          }
          frames.push_back(local_frame);
        }
      }
      for (const Member<LocalFrame>& target_frame : frames) {
        if (Document* target_document = target_frame->GetDocument();
            !target_document || !target_document->IsActive() ||
            target_document->InvalidationDisallowed()) {
          continue;
        }
        if (EditContext* edit_context = target_frame->GetInputMethodController()
                                            .GetActiveEditContext()) {
          edit_context->CleanContextIfNeeded();
        }
      }
      if (frame.GetDocument() != &document || !document.IsActive() ||
          !document.View()) {
        return nullptr;
      }
    }

    // Force activatable locks so content which is accessible via find-in-page
    // is styled/laid out and included when walking the tree below.
    //
    // content-visibility: auto locks are excluded: they are typically used to
    // skip rendering work for large amounts of off-screen content, and forcing
    // them makes extraction redo all of that work synchronously.
    const bool include_auto_locks =
        !RuntimeEnabledFeatures::
            AIPageContentSkipContentVisibilityAutoEnabled();
    forced_activatable_locks.Add(
        document.GetDisplayLockDocumentState().GetScopedForceActivatableLocks(
            include_auto_locks));
    document.View()->ForAllChildLocalFrameViews(
        [&](LocalFrameView& frame_view) {
          if (!frame_view.GetFrame().GetDocument()) {
            return;
          }

          forced_activatable_locks.Add(
              frame_view.GetFrame()
                  .GetDocument()
                  ->GetDisplayLockDocumentState()
                  .GetScopedForceActivatableLocks(include_auto_locks));
        });
  }

  UpdateLifecycle(document);

  auto* layout_view = document.GetLayoutView();
  const auto& document_style = layout_view->Style();

  if (ShouldSkipNonSalientNode(*layout_view, *options_)) {
    return nullptr;
  }

  // Add nodes which have a currently active user interaction (selection, focus
  // etc) before walking the tree to ensure we promote interactive DOM nodes to
  // ContentNodes.
  //
  // Note: This is different from `NodeInteractionInfo` which tracks whether a
  // node supports any interaction.
  AddPageInteractionInfo(document, *page_content);
  auto frame_data = mojom::blink::AIPageContentFrameData::New();
  AddFrameData(frame, is_local_root_pre_paint_clean_, *frame_data);
  page_content->frame_data = std::move(frame_data);

  RecursionData recursion_data(
      document_style, GetVisualRectFlags(is_local_root_pre_paint_clean_));
  recursion_data.accessibility_focused_node_id =
      GetAccessibilityFocusedDOMNodeId(frame);

  auto root_node = MaybeGenerateContentNode(*layout_view, recursion_data);
  CHECK(root_node);
  WalkChildren(*layout_view, *root_node, recursion_data);
  MaybeRemoveRedundantLabels(*root_node);
  page_content->root_node = std::move(root_node);
  page_content->visible_bounding_boxes_for_password_redaction =
      std::move(visible_bounding_boxes_for_redaction_);

  if (stack_depth_exceeded_) {
    ukm::builders::OptimizationGuide_AIPageContentAgent(document.UkmSourceID())
        .SetNodeDepthLimitExceeded(true)
        .Record(document.UkmRecorder());
  }

  return page_content;
}

void AIPageContentAgent::ContentBuilder::MaybeRemoveRedundantLabels(
    mojom::blink::AIPageContentNode& root_node) const {
  if (!actionable_mode() ||
      !RuntimeEnabledFeatures::AIPageContentLabelRemoveRedundantEnabled()) {
    return;
  }
  Vector<StringView> frame_texts;
  RemoveRedundantLabels(root_node, frame_texts);
}

VisualRectFlags AIPageContentAgent::ContentBuilder::GetVisualRectFlags(
    bool is_pre_paint_clean) const {
  VisualRectFlags flags = {VisualRectFlag::kApplyRemoteViewportTransform,
                           VisualRectFlag::kIgnoreFilters};
  if (!RuntimeEnabledFeatures::
          AIPageContentRequirePrePaintCleanForGeometryMapperEnabled() ||
      is_pre_paint_clean) {
    flags.Put(VisualRectFlag::kUseGeometryMapper);
  }
  return flags;
}

bool AIPageContentAgent::ContentBuilder::UpdateViewLifecycle(
    LocalFrameView& view) const {
  // Running lifecycle beyond layout is expensive and pre-paint data is only
  // needed for fast-path geometry when emitting geometry for the full tree in
  // actionable mode.
  if (actionable_mode()) {
    return view.UpdateAllLifecyclePhasesExceptPaint(
        DocumentUpdateReason::kUnknown);
  }
  view.UpdateLifecycleToLayoutClean(DocumentUpdateReason::kUnknown);
  return false;
}

void AIPageContentAgent::ContentBuilder::UpdateLifecycle(Document& document) {
  is_local_root_pre_paint_clean_ = UpdateViewLifecycle(*document.View());
  is_popup_pre_paint_clean_ = false;

  // If there's any popup opened, update the popup as well. A WebPagePopupImpl
  // owns a separate Page/LocalFrameView, so track its PrePaint-clean state
  // separately.
  WebViewImpl* web_view = document.GetPage()->GetChromeClient().GetWebView();
  WebPagePopupImpl* web_popup = web_view->GetPagePopup();
  if (!web_popup) {
    return;
  }
  LocalDOMWindow* popup_window = web_popup->Window();
  if (!popup_window) {
    return;
  }

  LocalFrame* popup_frame = popup_window->GetFrame();
  if (!popup_frame) {
    return;
  }

  Document* popup_document = popup_frame->GetDocument();
  if (!popup_document) {
    return;
  }

  LocalFrameView* popup_view = popup_document->View();
  if (!popup_view) {
    return;
  }

  is_popup_pre_paint_clean_ = UpdateViewLifecycle(*popup_view);
}

void AIPageContentAgent::ContentBuilder::AddMetaData(
    const LocalFrame& frame,
    Vector<mojom::blink::AIPageContentMetaPtr>& meta_data) const {
  int max = options_->max_meta_elements;
  if (max == 0) {
    return;
  }

  int count = 0;
  const HTMLHeadElement* head = frame.GetDocument()->head();
  if (!head) {
    return;
  }
  for (HTMLMetaElement& meta_element :
       Traversal<HTMLMetaElement>::ChildrenOf(*head)) {
    auto name = meta_element.GetName();
    if (name.empty()) {
      continue;
    }
    auto meta = mojom::blink::AIPageContentMeta::New();
    meta->name = ConvertNodeTextToUtf8(name);
    auto content = meta_element.Content();
    if (content.empty()) {
      meta->content = "";
    } else {
      meta->content = ConvertNodeTextToUtf8(content);
    }
    meta_data.push_back(std::move(meta));
    count++;
    if (count >= max) {
      break;
    }
  }
}

bool AIPageContentAgent::ContentBuilder::ShouldSkipSingleNode(
    const LayoutObject& object,
    const mojom::blink::AIPageContentAttributes& attributes) const {
  if (object.Style().GetPosition() == EPosition::kFixed) {
    // Fixed elements may implement blocking UI such as paywalls, so APC
    // normally preserves them. When enabled, the feature lets
    // pointer-transparent fixed wrappers be skipped via the normal rules for
    // containers.
    const bool should_preserve_as_fixed_overlay =
        !RuntimeEnabledFeatures::
            AIPageContentSkipUnclickableFixedOverlaysEnabled() ||
        object.Style().UsedPointerEvents() != EPointerEvents::kNone;
    if (should_preserve_as_fixed_overlay) {
      return false;
    }
  }

  if (object.Style().GetPosition() == EPosition::kSticky) {
    return false;
  }

  // This has some duplication with the scrollability in InteractionInfo but is
  // still required for 2 reasons:
  // 1. The interaction info is only computed when actionable elements are
  //    requested.
  // 2. The interaction info is meant to capture the current state (is the
  //    element scrollable given the current content). This is a heuristic to
  //    decide whether this node should stay in APC as a generic container
  //    based on the author making it scrollable.
  // TODO(khushalsagar): Consider removing this, no consumer relies on this
  // behaviour.
  if (object.Style().ScrollsOverflow()) {
    return false;
  }

  if (object.IsInTopOrViewTransitionLayer()) {
    return false;
  }

  if (const auto* element = DynamicTo<HTMLElement>(object.GetNode())) {
    if (element->HasTagName(html_names::kFigureTag)) {
      return false;
    }
  }

  if (!attributes.annotated_roles.empty()) {
    return false;
  }

  if (attributes.node_interaction_info) {
    return false;
  }

  if (attributes.label_for_dom_node_id) {
    return false;
  }

  if (RuntimeEnabledFeatures::AIPageContentEmitInterestingAriaEnabled()) {
    // Preserve elements with an explicit ARIA label (fallback label sources are
    // populated later only for kept nodes).
    if (!attributes.label.empty()) {
      return false;
    }

    // Preserve elements with an explicit ARIA role, except presentational
    // (role="none" / role="presentation") and generic wrappers.
    // `attributes.aria_role` is only populated in actionable mode.
    if (attributes.aria_role &&
        *attributes.aria_role != ax::mojom::blink::Role::kNone &&
        *attributes.aria_role != ax::mojom::blink::Role::kGenericContainer) {
      return false;
    }
  }

  // Do not skip nodes that are needed for their dom_node_id.
  if (interactive_dom_node_ids_.Contains(
          DOMNodeIds::ExistingIdForNode(object.GetNode()))) {
    return false;
  }

  return true;
}

DOMNodeId AIPageContentAgent::ContentBuilder::AddInteractiveNode(Node& node) {
  // This intentionally creates a DOM node id when missing for metadata-linked
  // nodes (focus, selection, label-for, popup opener).
  const DOMNodeId dom_node_id = DOMNodeIds::IdForNode(&node);
  AddInteractiveNode(dom_node_id);
  return dom_node_id;
}

void AIPageContentAgent::ContentBuilder::AddInteractiveNode(
    DOMNodeId dom_node_id) {
  CHECK_NE(dom_node_id, kInvalidDOMNodeId);
  // Adding the node id to this set forces the node to be emitted with a node id
  // and a fallback attribute type of kContainer when nothing else applies.
  interactive_dom_node_ids_.insert(dom_node_id);
}

bool AIPageContentAgent::ContentBuilder::WalkChildren(
    const LayoutObject& object,
    mojom::blink::AIPageContentNode& content_node,
    const RecursionData& recursion_data,
    mojom::blink::AIPageContentNode* ancestor_for_geometry_repair) {
  if (AreChildrenBlockedByDisplayLock(object)) {
    // APC only includes content with layout objects; display-locked subtrees
    // skip child layout/prepaint, so they are not included in the layout tree.
    return false;
  }

  // The max tree depth is the mojo kMaxRecursionDepth minus a buffer to leave
  // room for the root node, attributes of the final node, and mojo wrappers
  // used in message creation.
  static const int kMaxTreeDepth = kMaxRecursionDepth - 8;
  if (recursion_data.stack_depth > kMaxTreeDepth) {
    stack_depth_exceeded_ = true;
    return false;
  }

  bool has_visible_content = false;
  for (auto* child = object.SlowFirstChild(); child;
       child = child->NextSibling()) {
    if (ShouldSkipSubtree(*child, *options_)) {
      continue;
    }

    RecursionData child_recursion_data(recursion_data);
    auto* child_element = DynamicTo<Element>(child->GetNode());
    if (!child_recursion_data.is_aria_disabled && child_element &&
        AXObject::IsAriaAttributeTrue(*child_element,
                                      html_names::kAriaDisabledAttr)) {
      child_recursion_data.is_aria_disabled = true;
    }
    if (!child_recursion_data.is_aria_hidden && child_element &&
        AXObject::IsAriaAttributeTrue(*child_element,
                                      html_names::kAriaHiddenAttr)) {
      child_recursion_data.is_aria_hidden = true;
    }
    // Fixed-position tracking is only used for offscreen reachability in
    // actionable mode.
    const LayoutBox* child_box = nullptr;
    if (actionable_mode()) {
      child_box = DynamicTo<LayoutBox>(child);
      const bool child_is_fixed_to_view =
          child_box && child_box->IsFixedToView();
      child_recursion_data.is_in_fixed_pos_subtree =
          recursion_data.is_in_fixed_pos_subtree || child_is_fixed_to_view;
      if (child_is_fixed_to_view) {
        // Viewport-fixed content escapes ancestor overflow clips and scroll
        // offsets, so a DOM scroller ancestor should not constrain it.
        child_recursion_data.nearest_overflow_container = nullptr;
        child_recursion_data.is_inside_unreachable_overflow_container = false;
      }
    }

    has_visible_content |= IsVisible(*child);

    bool child_has_visible_content = false;
    auto child_content_node =
        MaybeGenerateContentNode(*child, child_recursion_data);

    // Overflow-container reachability is only evaluated in actionable mode
    // (matching iOS `annotated_page_content_extraction.ts`). Skip it in default
    // mode to avoid unnecessary geometry mapping for every scroll container
    // (including `overflow: hidden`).
    if (actionable_mode() && child_box && child_box->IsScrollContainer()) {
      mojom::blink::AIPageContentGeometryPtr computed_child_geometry;
      const auto& child_geometry = GetOrComputeNodeGeometry(
          *child_box, child_content_node.get(),
          child_recursion_data.visual_rect_flags, computed_child_geometry);
      // The child is checked against its parent chain. Descendants then check
      // against the child container's own reachable area.
      child_recursion_data.is_inside_unreachable_overflow_container |=
          IsAnchoredOffscreen(
              *child_box, child_geometry,
              child_recursion_data.is_in_fixed_pos_subtree,
              child_recursion_data.nearest_overflow_container,
              child_recursion_data.is_inside_unreachable_overflow_container,
              child_recursion_data.visual_rect_flags);
      child_recursion_data.nearest_overflow_container = child_box;
    }

    if (!ShouldSkipDescendants(child_content_node, *child)) {
      if (child_content_node) {
        // This layout object has an APC node. Walk its descendants under that
        // node, and let them repair its geometry if it starts empty.
        child_recursion_data.stack_depth++;
        // When repairing an ancestor's empty geometry, use only the first
        // nonempty APC node on each descendant branch.
        // * If this child already has geometry, leave this null so deeper nodes
        //   do not also repair the ancestor.
        // * Otherwise, collect geometry from its descendants into this child
        //   before using it to repair the ancestor.
        mojom::blink::AIPageContentNode*
            ancestor_for_descendant_geometry_repair = nullptr;
        if (HasEmptyGeometry(child_content_node.get())) {
          ancestor_for_descendant_geometry_repair = child_content_node.get();
        }
        child_has_visible_content =
            WalkChildren(*child, *child_content_node, child_recursion_data,
                         ancestor_for_descendant_geometry_repair);
      } else {
        // This layout object is omitted from APC. Continue walking so its APC
        // descendants can be added without this wrapper.
        child_has_visible_content =
            WalkChildren(*child, content_node, child_recursion_data,
                         ancestor_for_geometry_repair);
      }
      has_visible_content |= child_has_visible_content;
    }

    const bool should_add_node_for_child =
        IsVisible(*child) || child_has_visible_content;
    if (should_add_node_for_child && ancestor_for_geometry_repair &&
        child_content_node) {
      // If this node started empty, its walk has already repaired it from
      // deeper branches.
      MergeNodeGeometryIntoAncestor(*child_content_node,
                                    *ancestor_for_geometry_repair);
    }
    if (should_add_node_for_child && child_content_node) {
      content_node.children_nodes.emplace_back(std::move(child_content_node));
    }
  }

  return has_visible_content;
}

void AIPageContentAgent::ContentBuilder::ProcessIframe(
    const LayoutIFrame& object,
    mojom::blink::AIPageContentNode& content_node,
    const RecursionData& recursion_data) {
  CHECK(IsVisible(object));

  content_node.content_attributes->attribute_type =
      mojom::blink::AIPageContentAttributeType::kIframe;

  auto& frame = object.ChildFrameView()->GetFrame();

  auto iframe_data = mojom::blink::AIPageContentIframeData::New();
  iframe_data->frame_token = frame.GetFrameToken();

  content_node.content_attributes->iframe_data = std::move(iframe_data);

  auto* local_frame = DynamicTo<LocalFrame>(frame);
  if (!local_frame) {
    return;
  }

  if (options_->include_same_site_only && !frame.IsOutermostMainFrame()) {
    const SecurityOrigin* frame_origin =
        local_frame->GetSecurityContext()->GetSecurityOrigin();
    const SecurityOrigin* main_frame_origin =
        local_frame->Top()->GetSecurityContext()->GetSecurityOrigin();
    CHECK(frame_origin);
    CHECK(main_frame_origin);
    if (!frame_origin->IsSameSiteWith(main_frame_origin)) {
      content_node.content_attributes->iframe_data->content =
          mojom::blink::AIPageContentIframeContent::NewRedactedFrameMetadata(
              mojom::blink::RedactedFrameMetadata::New(
                  mojom::blink::RedactedFrameMetadata::Reason::kCrossSite));
      return;
    }
  }

  if (AreChildrenBlockedByDisplayLock(object)) {
    // Avoid forcing layout or hit-testing in display-locked iframe subtrees.
    if (local_frame->GetDocument()) {
      auto frame_data = mojom::blink::AIPageContentFrameData::New();
      frame_data->frame_interaction_info =
          mojom::blink::AIPageContentFrameInteractionInfo::New();
      // Browser conversion requires a positive frame-level line height even
      // when display locks prevent walking the iframe's layout subtree.
      frame_data->default_line_height_px =
          ComputeDefaultLineHeightPx(*local_frame);
      content_node.content_attributes->iframe_data->content =
          mojom::blink::AIPageContentIframeContent::NewLocalFrameData(
              std::move(frame_data));
    }
    return;
  }

  // Embedded local frames always take the embedder slow path in
  // MapToVisualRectInAncestorSpaceInternalFastPath() and may remain throttled
  // during post-lifecycle updates under AllowThrottlingScope.
  //
  // Add interaction metadata before walking the tree to ensure we promote
  // interactive DOM nodes to ContentNodes.
  if (local_frame->GetDocument()) {
    auto frame_data = mojom::blink::AIPageContentFrameData::New();
    AddFrameData(*local_frame, /*is_pre_paint_clean=*/false, *frame_data);
    content_node.content_attributes->iframe_data->content =
        mojom::blink::AIPageContentIframeContent::NewLocalFrameData(
            std::move(frame_data));
  }

  auto* child_layout_view = local_frame->ContentLayoutObject();
  if (child_layout_view) {
    RecursionData child_recursion_data(
        child_layout_view->Style(),
        GetVisualRectFlags(/*is_pre_paint_clean=*/false));
    // The aria attribute values don't pierce frame boundaries.
    child_recursion_data.is_aria_disabled = false;
    child_recursion_data.stack_depth = recursion_data.stack_depth + 1;
    child_recursion_data.accessibility_focused_node_id =
        GetAccessibilityFocusedDOMNodeId(*local_frame);
    // The iframe document has its own layout viewport and coordinate space, so
    // it cannot inherit the parent's nearest overflow container. It is still
    // hidden if the iframe element is inside an unreachable ancestor container.
    child_recursion_data.is_inside_unreachable_overflow_container =
        recursion_data.is_inside_unreachable_overflow_container;

    // Add a node for the iframe's LayoutView for consistency with remote
    // frames.
    auto child_content_node =
        MaybeGenerateContentNode(*child_layout_view, child_recursion_data);
    CHECK(child_content_node);

    // We could consider removing an iframe with no visible content. But this
    // is likely not common and should be done in the browser so it's
    // consistently done for local and remote frames.
    WalkChildren(*child_layout_view, *child_content_node, child_recursion_data);
    content_node.children_nodes.emplace_back(std::move(child_content_node));
  }
}

mojom::blink::AIPageContentNodePtr
AIPageContentAgent::ContentBuilder::MaybeGenerateContentNode(
    const LayoutObject& object,
    const RecursionData& recursion_data) {
  mojom::blink::AIPageContentNodePtr content_node =
      MaybeGenerateContentNodeImpl(object, recursion_data);
  if (!content_node) {
    // Even if a node is excluded from the structured APC tree (e.g. because
    // it is a structural wrapper without extraction data ), its geometry must
    // still be tracked if it requires redaction so that it can be obscured in
    // screenshots.
    CollectGeometryForRedactedNodes(object, GetRedactionDecision(object),
                                    recursion_data.visual_rect_flags);
  }
  return content_node;
}

mojom::blink::AIPageContentNodePtr
AIPageContentAgent::ContentBuilder::MaybeGenerateContentNodeImpl(
    const LayoutObject& object,
    const RecursionData& recursion_data) {
  auto content_node = mojom::blink::AIPageContentNode::New();
  content_node->content_attributes =
      mojom::blink::AIPageContentAttributes::New();
  mojom::blink::AIPageContentAttributes& attributes =
      *content_node->content_attributes;
  // Start every node in the non-redacted state and let specialized handlers
  // promote it when needed.
  attributes.redaction_decision = GetRedactionDecision(object);
  // Compute state that is used to decide whether this node generates a
  // ContentNode before making the decision below.
  auto* element = GetElementFor(object);
  // Resolve the explicit role once for all node metadata, in both modes.
  // Native or implicit roles must not supply ARIA-only semantics.
  const ax::mojom::blink::Role aria_role =
      element ? AXObject::DetermineRawAriaRole(*element)
              : ax::mojom::blink::Role::kUnknown;
  AddAnnotatedRoles(object, aria_role, attributes.annotated_roles);
  PopulateLabelForDomNodeId(object, attributes);

  if (actionable_mode() && element) {
    if (aria_role != ax::mojom::blink::Role::kUnknown) {
      // Missing, empty, and invalid roles have no role metadata to serialize.
      attributes.aria_role = aria_role;
    }
    if (RuntimeEnabledFeatures::AIPageContentEmitInterestingAriaEnabled()) {
      attributes.label = GetExplicitAriaLabel(*element);
    }
  }
  AddNodeInteractionInfo(object, aria_role, attributes);

  // Set the attribute type and add any special attributes if the attribute type
  // requires it.
  if (const auto* iframe = GetIFrame(object)) {
    // If the `iframe` is invisible, it's Document can't override this and must
    // also be invisible.
    if (!IsVisible(object)) {
      return nullptr;
    }
    ProcessIframe(*iframe, *content_node, recursion_data);
  } else if (object.IsLayoutView()) {
    attributes.attribute_type = mojom::blink::AIPageContentAttributeType::kRoot;
  } else if (object.IsText()) {
    // Since text is a leaf node, do not create a content node if should skip
    // content.
    if (!IsVisible(object)) {
      return nullptr;
    }
    ProcessTextNode(To<LayoutText>(object), attributes,
                    recursion_data.document_style);
  } else if (IsImage(object)) {
    // Since image is a leaf node, do not create a content node if should skip
    // content.
    if (!IsVisible(object)) {
      return nullptr;
    }
    ProcessImageNode(object, attributes);
  } else if (object.IsSVGRoot()) {
    // Since we add the full text under SVG directly, don't add anything if the
    // SVG is hidden.
    if (!IsVisible(object)) {
      return nullptr;
    }
    ProcessSVGRoot(To<LayoutSVGRoot>(object), attributes, actionable_mode());
  } else if (object.IsCanvas()) {
    // No content will be rendered if the canvas is hidden.
    if (!IsVisible(object)) {
      return nullptr;
    }
    ProcessCanvasNode(To<LayoutHTMLCanvas>(object), attributes);
  } else if (const auto* video_element =
                 DynamicTo<HTMLVideoElement>(object.GetNode())) {
    ProcessVideoNode(*video_element, attributes);
  } else if (const auto* mathml_element =
                 DynamicTo<MathMLElement>(object.GetNode());
             mathml_element && ShouldProcessMathElement(*mathml_element)) {
    ProcessMathElement(*mathml_element, attributes);
  } else if (const auto* anchor_element =
                 DynamicTo<HTMLAnchorElement>(object.GetNode())) {
    ProcessAnchorNode(*anchor_element, attributes);
  } else if (object.IsTable()) {
    ProcessTableNode(To<LayoutTable>(object), attributes);
  } else if (object.IsTableRow()) {
    ProcessTableRowNode(To<LayoutTableRow>(object), attributes);
  } else if (object.IsTableCell()) {
    attributes.attribute_type =
        mojom::blink::AIPageContentAttributeType::kTableCell;
  } else if (const auto* form_element =
                 DynamicTo<HTMLFormElement>(object.GetNode())) {
    ProcessFormNode(*form_element, attributes);
  } else if (const auto* form_control =
                 DynamicTo<HTMLFormControlElement>(object.GetNode())) {
    ProcessFormControlNode(*form_control, attributes);
  } else if (const auto* summary =
                 DynamicTo<HTMLSummaryElement>(object.GetNode());
             summary && summary->IsMainSummary()) {
    attributes.attribute_type =
        mojom::blink::AIPageContentAttributeType::kFormControl;
    if (IsVisible(object)) {
      attributes.form_control_data =
          mojom::blink::AIPageContentFormControlData::New();
      attributes.form_control_data->form_control_type =
          mojom::blink::FormControlType::kButtonButton;
    }
  } else if (auto dialog_attribute_type =
                 GetDialogAttributeType(element, aria_role)) {
    attributes.attribute_type = *dialog_attribute_type;
  } else if (element &&
             ProcessAriaFormControlNode(*element, aria_role, attributes)) {
    // ProcessAriaFormControlNode sets the attribute type and data.
  } else if (element &&
             RuntimeEnabledFeatures::AIPageContentIncludeLabelEnabled() &&
             (element->HasTagName(html_names::kLabelTag) ||
              element->HasTagName(html_names::kLegendTag) ||
              element->HasTagName(html_names::kCaptionTag) ||
              element->HasTagName(html_names::kFigcaptionTag))) {
    attributes.attribute_type =
        mojom::blink::AIPageContentAttributeType::kLabel;
  } else if (element && IsHeadingTag(*element)) {
    attributes.attribute_type =
        mojom::blink::AIPageContentAttributeType::kHeading;
  } else if (element && element->HasTagName(html_names::kPTag)) {
    attributes.attribute_type =
        mojom::blink::AIPageContentAttributeType::kParagraph;
  } else if (element && element->HasTagName(html_names::kOlTag)) {
    attributes.attribute_type =
        mojom::blink::AIPageContentAttributeType::kOrderedList;
  } else if (element && (element->HasTagName(html_names::kUlTag) ||
                         element->HasTagName(html_names::kDlTag))) {
    attributes.attribute_type =
        mojom::blink::AIPageContentAttributeType::kUnorderedList;
  } else if (element && (element->HasTagName(html_names::kLiTag) ||
                         element->HasTagName(html_names::kDtTag) ||
                         element->HasTagName(html_names::kDdTag))) {
    attributes.attribute_type =
        mojom::blink::AIPageContentAttributeType::kListItem;
  } else if (!ShouldSkipSingleNode(object, attributes)) {
    // We must keep the node and there is no more specific type -> kContainer.
    // Be sure to set annotated roles, explicit `aria_role` and `label`, and
    // interaction state before calling ShouldSkipSingleNode(), as it uses them
    // to decide whether this otherwise-unspecialized node should stay in APC.
    attributes.attribute_type =
        mojom::blink::AIPageContentAttributeType::kContainer;
  } else {
    // No attribute type set and we should skip -> don't create a content node.
    return nullptr;
  }

  // Extract explicit ARIA range values after `ProcessFormControlNode()` so
  // `<input type="text" role="spinbutton">` gets ARIA `range_data` while
  // `<input type="password" role="slider">` still respects redaction.
  PopulateAriaRangeData(element, aria_role, attributes);

  // Resolve and allocate DOM ids only when output policy needs them.
  if (ShouldEmitNodeIdForOutput(object, attributes)) {
    if (const DOMNodeId dom_node_id = DOMNodeIds::IdForNode(object.GetNode())) {
      attributes.dom_node_id = dom_node_id;
    }
  }

  AddNodeGeometry(object, attributes, recursion_data);
  AddInteractionDisabledReasons(object, aria_role, recursion_data, attributes);

  // Explicit ARIA labels are populated up front when
  // AIPageContentEmitInterestingAria is enabled so ShouldSkipSingleNode() can
  // inspect them; otherwise compute them here for kept nodes only. Try fallback
  // label sources only when no explicit ARIA label is present, and keep empty
  // labels as non-null "".
  if (actionable_mode() && element) {
    if (!RuntimeEnabledFeatures::AIPageContentEmitInterestingAriaEnabled()) {
      attributes.label = GetExplicitAriaLabel(*element);
    }
    if (attributes.label.empty() &&
        RuntimeEnabledFeatures::
            AIPageContentLabelExpandFallbackSourcesEnabled()) {
      attributes.label = GetFallbackLabel(*element);
    }
    if (attributes.label.empty()) {
      attributes.label = g_empty_string;
    }
  }
  attributes.is_ad_related = element && element->IsAdRelated();

  return content_node;
}

bool AIPageContentAgent::ContentBuilder::ShouldEmitNodeIdForOutput(
    const LayoutObject& object,
    const mojom::blink::AIPageContentAttributes& attributes) const {
  // Preserve existing behavior when node-id options are not provided.
  if (!options_->node_id_allowlist) {
    return true;
  }

  // The LayoutView-backed root must stay addressable in selective mode.
  if (object.IsLayoutView()) {
    return true;
  }

  // Actionable nodes participate in tool execution and need an id.
  if (actionable_mode() && attributes.node_interaction_info) {
    return true;
  }

  // Metadata-linked nodes (focused element, accessibility focus, selection
  // endpoints, label-for targets, popup openers) need an id.
  if (interactive_dom_node_ids_.Contains(
          DOMNodeIds::ExistingIdForNode(object.GetNode()))) {
    return true;
  }

  // Otherwise, fall back to per-attribute options policy.
  return IsNodeIdAttributeTypeAllowlisted(attributes.attribute_type);
}

bool AIPageContentAgent::ContentBuilder::IsNodeIdAttributeTypeAllowlisted(
    mojom::blink::AIPageContentAttributeType attribute_type) const {
  if (!options_->node_id_allowlist) {
    return false;
  }
  return allowlisted_attribute_types_.Has(attribute_type);
}

void AIPageContentAgent::ContentBuilder::PopulateLabelForDomNodeId(
    const LayoutObject& object,
    mojom::blink::AIPageContentAttributes& attributes) {
  if (!actionable_mode()) {
    return;
  }

  auto* label = DynamicTo<HTMLLabelElement>(object.GetNode());
  if (!label) {
    return;
  }

  auto* control = label->Control();
  if (!control) {
    return;
  }

  const DOMNodeId control_dom_node_id = AddInteractiveNode(*control);

  // Always emit the label target id regardless of node-id policy so
  // `label_for_dom_node_id` remains round-trippable and actions on the label
  // can resolve and trigger the associated control.
  attributes.label_for_dom_node_id = control_dom_node_id;
}

void AIPageContentAgent::ContentBuilder::AddAnnotatedRoles(
    const LayoutObject& object,
    ax::mojom::blink::Role aria_role,
    Vector<mojom::blink::AIPageContentAnnotatedRole>& annotated_roles) const {
  const auto& style = object.Style();
  if (style.ContentVisibility() == EContentVisibility::kHidden) {
    annotated_roles.push_back(
        mojom::blink::AIPageContentAnnotatedRole::kContentHidden);
  }

  // Element specific roles below.
  const auto* element = DynamicTo<HTMLElement>(GetElementFor(object));
  if (!element) {
    return;
  }
  if (element->HasTagName(html_names::kHeaderTag) ||
      aria_role == ax::mojom::blink::Role::kBanner) {
    annotated_roles.push_back(
        mojom::blink::AIPageContentAnnotatedRole::kHeader);
  }
  if (element->HasTagName(html_names::kNavTag) ||
      aria_role == ax::mojom::blink::Role::kNavigation) {
    annotated_roles.push_back(mojom::blink::AIPageContentAnnotatedRole::kNav);
  }
  if (element->HasTagName(html_names::kSearchTag) ||
      aria_role == ax::mojom::blink::Role::kSearch) {
    annotated_roles.push_back(
        mojom::blink::AIPageContentAnnotatedRole::kSearch);
  }
  if (element->HasTagName(html_names::kMainTag) ||
      aria_role == ax::mojom::blink::Role::kMain) {
    annotated_roles.push_back(mojom::blink::AIPageContentAnnotatedRole::kMain);
  }
  if (element->HasTagName(html_names::kArticleTag) ||
      aria_role == ax::mojom::blink::Role::kArticle) {
    annotated_roles.push_back(
        mojom::blink::AIPageContentAnnotatedRole::kArticle);
  }
  if (element->HasTagName(html_names::kSectionTag) ||
      aria_role == ax::mojom::blink::Role::kRegion) {
    annotated_roles.push_back(
        mojom::blink::AIPageContentAnnotatedRole::kSection);
  }
  if (element->HasTagName(html_names::kAsideTag) ||
      aria_role == ax::mojom::blink::Role::kComplementary) {
    annotated_roles.push_back(mojom::blink::AIPageContentAnnotatedRole::kAside);
  }
  if (element->HasTagName(html_names::kFooterTag) ||
      aria_role == ax::mojom::blink::Role::kContentInfo) {
    annotated_roles.push_back(
        mojom::blink::AIPageContentAnnotatedRole::kFooter);
  }
  if (paid_content_.IsPaidElement(element)) {
    annotated_roles.push_back(
        mojom::blink::AIPageContentAnnotatedRole::kPaidContent);
  }
}

void AIPageContentAgent::ContentBuilder::CollectGeometryForRedactedNodes(
    const LayoutObject& object,
    mojom::blink::AIPageContentRedactionDecision redaction_decision,
    VisualRectFlags visual_rect_flags,
    std::optional<gfx::Rect> visible_bounding_box) {
  const bool should_collect =
      options_->include_passwords_for_redaction ||
      (redaction_decision == mojom::blink::AIPageContentRedactionDecision::
                                 kRedacted_SensitiveValueFilled &&
       (options_->include_sensitive_payments_for_redaction ||
        options_->include_otps_for_redaction));
  if (!should_collect) {
    return;
  }

  if (!ShouldRedactSubtree(redaction_decision)) {
    return;
  }

  visible_bounding_boxes_for_redaction_.push_back(
      visible_bounding_box.has_value()
          ? *visible_bounding_box
          : ComputeVisibleBoundingBox(object, visual_rect_flags));
}

bool AIPageContentAgent::ContentBuilder::ShouldAddNodeGeometry(
    const LayoutObject& object,
    const mojom::blink::AIPageContentAttributes& attributes,
    DOMNodeId accessibility_focused_node_id) const {
  if (actionable_mode()) {
    return true;
  }

  // When in non-actionable mode, we only want to add geometry for the
  // accessibility focused node.
  if (attributes.dom_node_id == accessibility_focused_node_id) {
    return true;
  }

  // When sensitive payment or OTP redaction is enabled, the redaction decision
  // is made in the browser using Autofill data. We must provide geometry for
  // form controls that may contain sensitive values so the browser can record
  // their bounding boxes for client-side screenshot redaction.
  if (options_->include_sensitive_payments_for_redaction ||
      options_->include_otps_for_redaction) {
    if (const auto* form_control_element =
            DynamicTo<HTMLFormControlElement>(object.GetNode());
        form_control_element && form_control_element->IsAutofillable()) {
      return true;
    }
  }

  return false;
}

void AIPageContentAgent::ContentBuilder::AddNodeGeometry(
    const LayoutObject& object,
    mojom::blink::AIPageContentAttributes& attributes,
    const RecursionData& recursion_data) {
  if (!ShouldAddNodeGeometry(object, attributes,
                             recursion_data.accessibility_focused_node_id)) {
    CollectGeometryForRedactedNodes(object, attributes.redaction_decision,
                                    recursion_data.visual_rect_flags);
    return;
  }

  // Layout must be complete before computing geometry.
  DCHECK(object.GetDocument().Lifecycle().GetState() >=
         DocumentLifecycle::kLayoutClean)
      << "AddNodeGeometry only works when layout is complete for object: "
      << object;

  attributes.geometry =
      ComputeNodeGeometry(object, recursion_data.visual_rect_flags);
  mojom::blink::AIPageContentGeometry& geometry = *attributes.geometry;

  CollectGeometryForRedactedNodes(object, attributes.redaction_decision,
                                  recursion_data.visual_rect_flags,
                                  geometry.visible_bounding_box);

  // Validate the relationship between outer and visible bounding boxes
  // TODO(aleventhal): restore for Canary builds.
#if DCHECK_IS_ON()
  if (RuntimeEnabledFeatures::AIPageContentCheckGeometryEnabled()) {
    ValidateBoundingBoxes(geometry.outer_bounding_box,
                          geometry.visible_bounding_box, object);
  }
#endif

  // Compute fragment bounding boxes for objects that split across multiple
  // lines or containers (fragmentation). This happens when:
  // - Text wraps across multiple lines
  // - Content splits across columns (CSS multi-column layout)
  //
  // Fragment boxes help understand the visual layout of split content.
  ComputeFragmentBoundingBoxes(object, geometry);
}

void AIPageContentAgent::ContentBuilder::ComputeHitTestableNodesInViewport(
    const LocalFrame& frame,
    bool is_pre_paint_clean) {
  if (!actionable_mode()) {
    return;
  }

  const Document& document = *frame.GetDocument();
  if (!document.GetLayoutView()) {
    return;
  }

  const auto viewport_rect = ComputeVisibleBoundingBox(
      *document.GetLayoutView(), GetVisualRectFlags(is_pre_paint_clean));
  if (viewport_rect.IsEmpty()) {
    return;
  }

  const auto local_visible_viewport_rect =
      document.GetLayoutView()->AbsoluteToLocalRect(PhysicalRect(viewport_rect),
                                                    kMapToViewportFlags);
  HitTestLocation location(local_visible_viewport_rect);

  HitTestRequest request(HitTestRequest::kReadOnly | HitTestRequest::kActive |
                             HitTestRequest::kListBased |
                             HitTestRequest::kPenetratingList |
                             HitTestRequest::kAvoidCache,
                         nullptr);
  HitTestResult result(request, location);
  document.GetLayoutView()->HitTest(location, result);

  int32_t next_z_order = 1;
  // Use the list-based NodeSet directly to preserve insertion-order semantics
  // and duplicate filtering while avoiding intermediate storage.
  for (const auto& member_node :
       std::views::reverse(result.ListBasedTestResult())) {
    Node* node = member_node.Get();
    CHECK(node);
    if (!node->GetLayoutObject()) {
      continue;
    }
    if (dom_node_to_z_order_.Contains(node)) {
      continue;
    }

    if (!node->IsDocumentNode() &&
        !document.ElementForHitTest(node,
                                    TreeScope::HitTestPointType::kInternal)) {
      continue;
    }
    dom_node_to_z_order_.insert(node, next_z_order++);
  }
}

void AIPageContentAgent::ContentBuilder::AddPageInteractionInfo(
    const Document& document,
    mojom::blink::AIPageContent& page_content) {
  page_content.page_interaction_info =
      mojom::blink::AIPageContentPageInteractionInfo::New();
  mojom::blink::AIPageContentPageInteractionInfo& page_interaction_info =
      *page_content.page_interaction_info;

  // Focused element
  //
  // TODO(crbug.com/415778689): Remove when consumers move to the frame data.
  if (Element* element = document.FocusedElement()) {
    page_interaction_info.focused_dom_node_id = AddInteractiveNode(*element);
  }

  LocalFrame* frame = document.GetFrame();
  CHECK(frame);

  // Accessibility focus
  //
  // TODO(crbug.com/415778689): Remove when consumers move to the frame data.
  if (DOMNodeId accessibility_focused_node_id =
          GetAccessibilityFocusedDOMNodeId(*frame);
      accessibility_focused_node_id != kInvalidDOMNodeId) {
    page_interaction_info.accessibility_focused_dom_node_id =
        accessibility_focused_node_id;
    AddInteractiveNode(accessibility_focused_node_id);
  }

  // Mouse location
  EventHandler& event_handler = frame->GetEventHandler();
  page_interaction_info.mouse_position =
      gfx::ToRoundedPoint(event_handler.LastKnownMousePositionInRootFrame());
}

void AIPageContentAgent::ContentBuilder::AddFrameData(
    LocalFrame& frame,
    bool is_pre_paint_clean,
    mojom::blink::AIPageContentFrameData& frame_data) {
  frame_data.frame_interaction_info =
      mojom::blink::AIPageContentFrameInteractionInfo::New();
  frame_data.title = ReplaceUnpairedSurrogates(frame.GetDocument()->title());
  frame_data.default_line_height_px = ComputeDefaultLineHeightPx(frame);
  AddFrameInteractionInfo(frame, *frame_data.frame_interaction_info);
  AddMetaData(frame, frame_data.meta_data);

  if (RuntimeEnabledFeatures::AIPageContentPaidContentAnnotationEnabled()) {
    if (paid_content_.QueryPaidElements(*frame.GetDocument())) {
      frame_data.contains_paid_content = true;
    }
  }

  ComputeHitTestableNodesInViewport(frame, is_pre_paint_clean);

  if (auto* model_context =
          ModelContextSupplement::GetIfExists(*frame.GetDocument())) {
    model_context->ForEachNaturalLanguageTool([&](const ToolData& tool) {
      // Tools annotated with `debugging: true` are intended for developer
      // tooling only, and must not be exposed to AI consumers such as the
      // actor. Developer tooling introspects them via the WebMCP CDP domain.
      const mojom::blink::ScriptTool& script_tool = tool.ScriptTool();
      const auto& annotations =
          script_tool.natural_language_properties->annotations;
      if (annotations && annotations->debugging) {
        return;
      }
      frame_data.script_tools.push_back(script_tool.Clone());
    });
  }

  MaybeAddPopupData(frame, frame_data);
}

void AIPageContentAgent::ContentBuilder::AddFrameInteractionInfo(
    const LocalFrame& frame,
    mojom::blink::AIPageContentFrameInteractionInfo& frame_interaction_info) {
  // Selection. Editors using EditContext keep their text and selection in it
  // rather than in the DOM, so if the focused element owns the active
  // EditContext, use its selection. The offsets are into its text.
  Element* focused_element = frame.GetDocument()->FocusedElement();
  EditContext* edit_context =
      focused_element ? focused_element->editContext() : nullptr;
  if (edit_context != frame.GetInputMethodController().GetActiveEditContext()) {
    edit_context = nullptr;
  }
  const String edit_context_text =
      edit_context ? edit_context->text() : String();
  const uint32_t edit_context_start =
      edit_context ? std::min(edit_context->selectionStart(),
                              edit_context->selectionEnd())
                   : 0;
  const uint32_t edit_context_end =
      edit_context ? std::max(edit_context->selectionStart(),
                              edit_context->selectionEnd())
                   : 0;
  if (edit_context_start < edit_context_end &&
      edit_context_end <= edit_context_text.length()) {
    frame_interaction_info.selection =
        mojom::blink::AIPageContentSelection::New();
    mojom::blink::AIPageContentSelection& selection =
        *frame_interaction_info.selection;
    selection.selected_text =
        ReplaceUnpairedSurrogates(edit_context_text.substr(
            edit_context_start, edit_context_end - edit_context_start));
    selection.start_dom_node_id = AddInteractiveNode(*focused_element);
    selection.end_dom_node_id = selection.start_dom_node_id;
    selection.start_offset = edit_context_start;
    selection.end_offset = edit_context_end;
  } else if (!frame.SelectedText().empty()) {
    frame_interaction_info.selection =
        mojom::blink::AIPageContentSelection::New();
    mojom::blink::AIPageContentSelection& selection =
        *frame_interaction_info.selection;
    selection.selected_text = ReplaceUnpairedSurrogates(frame.SelectedText());

    const SelectionInDomTree& frame_selection =
        frame.Selection().GetSelectionInDomTree();
    const Position& start_position = frame_selection.ComputeStartPosition();
    const Position& end_position = frame_selection.ComputeEndPosition();
    Node* start_node = start_position.ComputeContainerNode();
    Node* end_node = end_position.ComputeContainerNode();

    if (start_node) {
      selection.start_dom_node_id = AddInteractiveNode(*start_node);

      selection.start_offset = ComputeSelectionOffset(start_position);
    }

    if (end_node) {
      selection.end_dom_node_id = AddInteractiveNode(*end_node);

      selection.end_offset = ComputeSelectionOffset(end_position);
    }
  }

  // Focused element
  if (Element* element = frame.GetDocument()->FocusedElement()) {
    frame_interaction_info.focused_dom_node_id = DOMNodeIds::IdForNode(element);
    AddInteractiveNode(*frame_interaction_info.focused_dom_node_id);
  }

  // Accessibility focus
  if (DOMNodeId accessibility_focused_node_id =
          GetAccessibilityFocusedDOMNodeId(frame);
      accessibility_focused_node_id != kInvalidDOMNodeId) {
    frame_interaction_info.accessibility_focused_dom_node_id =
        accessibility_focused_node_id;
    AddInteractiveNode(accessibility_focused_node_id);
  }
}

void AIPageContentAgent::ContentBuilder::MaybeAddPopupData(
    LocalFrame& frame,
    mojom::blink::AIPageContentFrameData& frame_data) {
  if (!base::FeatureList::IsEnabled(
          blink::features::kAIPageContentIncludePopupWindows)) {
    return;
  }

  // Check for an open popup window.
  WebViewImpl* web_view = frame.GetPage()->GetChromeClient().GetWebView();
  if (!web_view->HasOpenedPopup()) {
    return;
  }

  // Fetch the popup window and the element that opened it.
  WebPagePopupImpl* web_popup = web_view->GetPagePopup();
  Element& opener = web_popup->OwnerElement();

  // Only fill AIPageContentPopup if this frame owns the popup.
  if (opener.GetDocument() != frame.GetDocument()) {
    return;
  }
  LocalDOMWindow* popup_window = web_popup->Window();
  if (!popup_window) {
    return;
  }
  LocalFrame* popup_frame = popup_window->GetFrame();
  if (!popup_frame) {
    return;
  }
  LayoutView* web_popup_layout_view = popup_frame->ContentLayoutObject();
  if (!web_popup_layout_view) {
    return;
  }

  if (ShouldSkipNonSalientNode(*web_popup_layout_view, *options_)) {
    return;
  }

  ComputeHitTestableNodesInViewport(*popup_frame, is_popup_pre_paint_clean_);

  auto mojom_popup = mojom::blink::AIPageContentPopup::New();
  // Build the ContentNode tree. We don't set accessibility_focused_node_id for
  // popups because focus within transient popup windows is not tracked for
  // frame-level interactions.
  RecursionData popup_recursion_data(
      web_popup_layout_view->Style(),
      GetVisualRectFlags(is_popup_pre_paint_clean_));
  auto web_popup_root_node =
      MaybeGenerateContentNode(*web_popup_layout_view, popup_recursion_data);
  CHECK(web_popup_root_node);
  WalkChildren(*web_popup_layout_view, *web_popup_root_node,
               popup_recursion_data);
  MaybeRemoveRedundantLabels(*web_popup_root_node);

  // Currently the geometry for popup nodes is relative to the popup, offset to
  // relative to the main frame.
  gfx::Rect main_frame_view_rect_in_dips =
      options_->main_frame_view_rect_in_dips;
  gfx::Rect popup_view_rect_in_dips =
      static_cast<WebPagePopup*>(web_popup)->ViewRect();
  gfx::Vector2d offset_in_dips =
      popup_view_rect_in_dips.OffsetFromOrigin() -
      main_frame_view_rect_in_dips.OffsetFromOrigin();

  FrameWidget* local_frame_widget = frame.GetWidgetForLocalRoot();
  CHECK(local_frame_widget);
  gfx::Point offset_in_pixels =
      gfx::ToFlooredPoint(local_frame_widget->DIPsToBlinkSpace(
          gfx::PointF(gfx::Point() + offset_in_dips)));
  OffsetNodeGeometry(*web_popup_root_node, offset_in_pixels.OffsetFromOrigin());

  // The view_rect is relative to the screen while geometry in APC is relative
  // to the web content's viewport, i.e, the origin where the main frame's
  // content starts rendering. Therefore offsetting to be relative to the main
  // frame.
  popup_view_rect_in_dips.Offset(
      -main_frame_view_rect_in_dips.OffsetFromOrigin());
  mojom_popup->visible_bounding_box =
      ToEnclosingRect(local_frame_widget->DIPsToBlinkSpace(
          gfx::RectF(popup_view_rect_in_dips)));

  mojom_popup->root_node = std::move(web_popup_root_node);

  // Add identifier for the node which opened the popup.
  mojom_popup->opener_dom_node_id = opener.GetDomNodeId();
  DCHECK_NE(mojom_popup->opener_dom_node_id, kInvalidDOMNodeId);
  // Always keep the popup opener id regardless of node-id policy so popup
  // metadata can round-trip and browser-side actions can toggle the popup.
  AddInteractiveNode(mojom_popup->opener_dom_node_id);

  frame_data.popup = std::move(mojom_popup);
}

void AIPageContentAgent::ContentBuilder::AddInteractionInfoForHitTesting(
    const Node* node,
    mojom::blink::AIPageContentNodeInteractionInfo& interaction_info) const {
  if (!actionable_mode()) {
    return;
  }

  auto it = dom_node_to_z_order_.find(node);
  if (it != dom_node_to_z_order_.end()) {
    interaction_info.document_scoped_z_order = it->value;
  }
}

void AIPageContentAgent::ContentBuilder::AddNodeInteractionInfo(
    const LayoutObject& object,
    ax::mojom::blink::Role aria_role,
    mojom::blink::AIPageContentAttributes& attributes) {
  const ComputedStyle& style = object.Style();
  if (style.UsedPointerEvents() == EPointerEvents::kNone) {
    // Treat nodes exposed through pointer-events:none as non-actionable. This
    // includes elements the author explicitly removed from hit testing and
    // inert subtrees Blink maps to the same used value, such as [inert],
    // interactivity:inert, content outside an active modal dialog or fullscreen
    // element, and elements transitioning to display:none.
    return;
  }

  const auto* node = object.GetNode();
  if (!node) {
    return;
  }

  // Nodes which are not interactive can still consume events if they are
  // hit-testable.
  auto node_interaction_info =
      mojom::blink::AIPageContentNodeInteractionInfo::New();
  AddInteractionInfoForHitTesting(node, *node_interaction_info);

  auto* element = GetElementFor(object);
  // Strongly disabled nodes are not valid action targets, so do not populate
  // their normal clickability or focus signals. Keep hit-testing info for
  // visible nodes so consumers know they consume events in the viewport;
  // `AddInteractionDisabledReasons()` populates `is_disabled` and
  // `interaction_disabled_reasons` after geometry is computed.
  if (IsActuallyDisabled(element)) {
    if (node_interaction_info->document_scoped_z_order) {
      attributes.node_interaction_info = std::move(node_interaction_info);
    }
    return;
  }

  ComputeScrollerInfo(object, *node_interaction_info);

  // If experimental data is disabled, only scrollable nodes are included.
  if (!actionable_mode()) {
    if (node_interaction_info->scroller_info) {
      attributes.node_interaction_info = std::move(node_interaction_info);
    }

    return;
  }

  if (element) {
    AddClickabilityReasons(*element, aria_role, *node_interaction_info);
    const bool element_is_focusable =
        element->IsFocusable(Element::UpdateBehavior::kAssertNoLayoutUpdates);
    node_interaction_info->is_focusable = element_is_focusable;
    const bool has_non_negative_tabindex =
        FocusController::AdjustedTabIndex(*element) >= 0;
    // Overflow scroll containers are keyboard-focusable if there is nothing
    // focusable inside of them, but we consider them is_tabbable == true:
    // 1) We would need to call element->IsKeyboardFocusableSlow() which
    //    must check all descendants.
    // 2) The is_tabbable signal is used to help find clickable widgets, but in
    //    this case the only purpose of clicking is to allow keyboard scrolling,
    //    and not action.
    node_interaction_info->is_tabbable =
        element_is_focusable && has_non_negative_tabindex;
    // We check for the mere presence of the aria-activedescendant
    // attribute because aria-activedescendant="" means that while no
    // descendant is active currently, this widget supports active
    // descendants and there could be one in the future.
    node_interaction_info->has_aria_activedescendant =
        element->FastHasAttribute(html_names::kAriaActivedescendantAttr);
    node_interaction_info->aria_action_target_node_ids =
        GetAriaActionTargetNodeIds(*element);
    for (DOMNodeId dom_node_id :
         node_interaction_info->aria_action_target_node_ids) {
      AddInteractiveNode(dom_node_id);
    }
  }

  const bool needs_interaction_info =
      node_interaction_info->scroller_info ||
      node_interaction_info->is_focusable ||
      !node_interaction_info->aria_action_target_node_ids.empty() ||
      node_interaction_info->document_scoped_z_order ||
      !node_interaction_info->clickability_reasons.empty();

  if (!needs_interaction_info) {
    return;
  }

  attributes.node_interaction_info = std::move(node_interaction_info);
}

void AIPageContentAgent::ContentBuilder::AddInteractionDisabledReasons(
    const LayoutObject& object,
    ax::mojom::blink::Role aria_role,
    const RecursionData& recursion_data,
    mojom::blink::AIPageContentAttributes& attributes) const {
  // Interaction disabled reasons and offscreen reachability are only evaluated
  // in actionable mode (matching iOS `annotated_page_content_extraction.ts` and
  // WalkChildren(), which skips offscreen-reachability tracking in default
  // mode).
  if (!actionable_mode()) {
    return;
  }

  using Reason = mojom::blink::AIPageContentInteractionDisabledReason;
  Vector<Reason> reasons;

  // Some popups keep clickable content rendered but park it outside the area
  // reachable by scrolling until another control opens them. Such nodes can't
  // receive input, so drop their positive interaction signals. Unlike
  // `kDisabled` and `kPointerEventsNone`, which `AddNodeInteractionInfo()`
  // skips up front, this check needs geometry, so it runs here.
  if (attributes.node_interaction_info && attributes.geometry &&
      IsAnchoredOffscreen(
          object, *attributes.geometry, recursion_data.is_in_fixed_pos_subtree,
          recursion_data.nearest_overflow_container,
          recursion_data.is_inside_unreachable_overflow_container,
          recursion_data.visual_rect_flags)) {
    attributes.node_interaction_info.reset();
    reasons.push_back(Reason::kVisuallyUnreachable);
  }

  const auto* element = GetElementFor(object);
  if (!element) {
    return;
  }

  if (recursion_data.is_aria_disabled) {
    // aria-disabled asks consumers to avoid the node, but it does not prevent
    // DOM events. Record the advisory reason without setting `is_disabled`.
    reasons.push_back(Reason::kAriaDisabled);
  }

  if (recursion_data.is_aria_hidden) {
    // aria-hidden hides the node from assistive technology, but it does not
    // require click rejection. Record the reason without setting `is_disabled`.
    reasons.push_back(Reason::kAriaHidden);
  }

  // ARIA treats role=presentation and role=none as the same role. Blink's raw
  // ARIA role resolver reports both as kNone.
  if (aria_role == ax::mojom::blink::Role::kNone) {
    // A presentational role hides the node's role from assistive technology,
    // but it does not require click rejection. Record the reason without
    // setting `is_disabled`.
    reasons.push_back(Reason::kAriaRolePresentational);
  }

  const bool is_disabled = IsActuallyDisabled(element);
  if (is_disabled) {
    reasons.push_back(Reason::kDisabled);
  }

  const ComputedStyle& style = element->ComputedStyleRef();
  if (style.Cursor() == ECursor::kNotAllowed) {
    reasons.push_back(Reason::kCursorNotAllowed);
  }

  // UsedPointerEvents() evaluates the effective pointer events, returning none
  // for both pointer-events: none and inert subtrees.
  if (style.UsedPointerEvents() == EPointerEvents::kNone) {
    reasons.push_back(Reason::kPointerEventsNone);
  }

  if (reasons.empty()) {
    return;
  }
  if (!attributes.node_interaction_info) {
    attributes.node_interaction_info =
        mojom::blink::AIPageContentNodeInteractionInfo::New();
  }
  if (is_disabled) {
    attributes.node_interaction_info->is_disabled = true;
  }
  attributes.node_interaction_info->interaction_disabled_reasons =
      std::move(reasons);
}

// `visual_rect_flags` is computed once per document after UpdateLifecycle()
// since PrePaint-clean state is established upfront and does not become dirty
// during the tree walk.
AIPageContentAgent::ContentBuilder::RecursionData::RecursionData(
    const ComputedStyle& document_style,
    VisualRectFlags visual_rect_flags)
    : document_style(document_style), visual_rect_flags(visual_rect_flags) {}
// LINT.ThenChange(//components/content_extraction/core/resources/annotated_page_content_extraction.ts:ExtractAnnotatedPageContent)

}  // namespace blink
