// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/paint/embedded_content_painter.h"

#include <optional>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "cc/layers/view_transition_content_layer.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-blink.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/frame/embedded_content_view.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/layout/layout_embedded_content.h"
#include "third_party/blink/renderer/core/layout/layout_view.h"
#include "third_party/blink/renderer/core/paint/box_painter.h"
#include "third_party/blink/renderer/core/paint/object_painter.h"
#include "third_party/blink/renderer/core/paint/paint_info.h"
#include "third_party/blink/renderer/core/paint/paint_layer.h"
#include "third_party/blink/renderer/core/paint/paint_property_tree_builder.h"
#include "third_party/blink/renderer/core/paint/replaced_painter.h"
#include "third_party/blink/renderer/core/paint/scrollable_area_painter.h"
#include "third_party/blink/renderer/core/view_transition/view_transition.h"
#include "third_party/blink/renderer/platform/geometry/physical_offset.h"
#include "third_party/blink/renderer/platform/graphics/paint/display_item_cache_skipper.h"
#include "third_party/blink/renderer/platform/graphics/paint/drawing_recorder.h"
#include "third_party/blink/renderer/platform/graphics/paint/effect_paint_property_node.h"
#include "third_party/blink/renderer/platform/graphics/paint/foreign_layer_display_item.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_controller.h"
#include "third_party/blink/renderer/platform/graphics/paint/scoped_paint_chunk_properties.h"
#include "third_party/blink/renderer/platform/runtime_enabled_features.h"
#include "ui/gfx/geometry/point.h"

namespace blink {

namespace {
scoped_refptr<cc::ViewTransitionContentLayer> GetSubframeSnapshotLayer(
    const EmbeddedContentView& embedded_content_view,
    PaintPhase phase) {
  if (phase != PaintPhase::kForeground) {
    return nullptr;
  }

  auto* local_frame_view = DynamicTo<LocalFrameView>(embedded_content_view);
  if (!local_frame_view) {
    return nullptr;
  }

  auto* transition = ViewTransitionUtils::GetTransition(
      *local_frame_view->GetFrame().GetDocument());
  if (!transition) {
    return nullptr;
  }

  return transition->GetScopeSnapshotLayer();
}

bool IsRestrictedForSvgFilter(
    const EmbeddedContentView& embedded_content_view) {
  switch (embedded_content_view.SvgFilterPaintedCounter()) {
    case mojom::blink::WebFeature::kSvgFilterPaintedOnLocalFrame:
      return To<LocalFrameView>(embedded_content_view)
          .GetFrame()
          .IsCrossOriginToParentOrOuterDocument();
    case mojom::blink::WebFeature::kSvgFilterPaintedOnRemoteFrame:
    case mojom::blink::WebFeature::kSvgFilterPaintedOnWebPlugin:
      return true;
    default:
      NOTREACHED();
  }
}

}  // namespace

void EmbeddedContentPainter::PaintReplaced(const PaintInfo& paint_info,
                                           const PhysicalOffset& paint_offset) {
  EmbeddedContentView* embedded_content_view =
      layout_embedded_content_.GetEmbeddedContentView();
  if (!embedded_content_view)
    return;

  // When painting an SVG resource subtree (e.g., `<feImage>` element
  // references), there is no ancestor filter effect node to strip and
  // `PaintRecordBuilder` flattens all chunks into a `PaintRecord`, so
  // restricted embedded content must be skipped entirely.
  if (paint_info.IsRenderingResourceSubtree() &&
      RuntimeEnabledFeatures::
          SvgResourceSubtreePreventSvgFilterPaintEnabled() &&
      IsRestrictedForSvgFilter(*embedded_content_view)) {
    layout_embedded_content_.GetDocument().CountDeprecation(
        mojom::blink::WebFeature::kPreventSvgFilterPaint);
    return;
  }

  std::optional<ScopedPaintChunkProperties> removed_svg_filter_paint =
      RemoveSvgFilterPaint(layout_embedded_content_, paint_info);

  // Apply the translation to offset the content within the object's border-box
  // only if we're not using a transform node for this.
  // LINT.IfChange(FramePixelSnapping)
  gfx::Point paint_location = ToRoundedPoint(
      paint_offset + layout_embedded_content_.ReplacedContentRect().offset);
  // LINT.ThenChange(../layout/layout_embedded_content.cc:FramePixelSnapping)

  gfx::Vector2d view_paint_offset = paint_location.OffsetFromOrigin();
  CullRect adjusted_cull_rect;
  if (RuntimeEnabledFeatures::AvoidEmbeddedContentViewLocationEnabled()) {
    if (!paint_info.IntersectsCullRect(
            PhysicalRect(gfx::Rect(embedded_content_view->Size())),
            PhysicalOffset(view_paint_offset))) {
      return;
    }
    // `adjusted_cull_rect` won't be used in Paint().
  } else {
    view_paint_offset -=
        embedded_content_view->DeprecatedLocation().OffsetFromOrigin();
    adjusted_cull_rect = paint_info.GetCullRect();
    adjusted_cull_rect.Move(-view_paint_offset);
  }
  embedded_content_view->Paint(paint_info, adjusted_cull_rect,
                               view_paint_offset);

  // During a ViewTransition in a LocalFrame sub-frame, we need to keep painting
  // the old Document's last frame until the new Document is ready to start
  // rendering.
  //
  // Note: The iframe is throttled for the duration the new state is not ready
  // to display. This is true for both same-document transitions (the update
  // callback is running) and cross-document transitions (the new Document is
  // render-blocked).
  //
  // When the iframe is throttled, the embedded content view will not paint
  // anything but we still paint this foreign layer to keep displaying the old
  // content.
  if (auto layer =
          GetSubframeSnapshotLayer(*embedded_content_view, paint_info.phase)) {
    GraphicsContext& context = paint_info.context;
    layer->SetBounds(embedded_content_view->Size());
    layer->SetIsDrawable(true);
    PropertyTreeStateOrAlias properties =
        context.GetPaintController().CurrentPaintChunkProperties();
    properties.SetEffect(EffectForViewTransitionContent(
        properties.Effect(), layout_embedded_content_.GetDocument()));
    RecordForeignLayer(context, layout_embedded_content_,
                       DisplayItem::kForeignLayerViewTransitionContent,
                       std::move(layer), paint_location, &properties);
  }
}

// static
std::optional<ScopedPaintChunkProperties>
EmbeddedContentPainter::RemoveSvgFilterPaint(
    const LayoutEmbeddedContent& layout_embedded_content,
    const PaintInfo& paint_info) {
  // First, we differentiate per-type of embedded content.
  const EmbeddedContentView* embedded_content_view =
      layout_embedded_content.GetEmbeddedContentView();
  if (!embedded_content_view ||
      !IsRestrictedForSvgFilter(*embedded_content_view)) {
    return std::nullopt;
  }
  DisplayItem::Type display_item_type = DisplayItem::kUninitializedType;
  switch (embedded_content_view->SvgFilterPaintedCounter()) {
    case mojom::blink::WebFeature::kSvgFilterPaintedOnLocalFrame:
      // Inside read-back allowed rendering (html-in-canvas),
      // `FramePainter::Paint` already suppresses subframes that fail
      // `CanPaintSubframeForReadBack`, and
      // `PaintPropertyTreeBuilder::SetupContextForFrame` skips filter stripping
      // only for subframes that pass `CanPaintSubframeForReadBack`.
      if (paint_info.IsReadBackAllowedRendering()) {
        return std::nullopt;
      }
      // For in-process cross-origin frames (`LocalFrameView`), each descendant
      // LayoutObject paints using its own `LocalBorderBoxProperties()`, so the
      // filter cannot be removed via `ScopedPaintChunkProperties` here and was
      // already stripped during PrePaint in
      // `PaintPropertyTreeBuilder::SetupContextForFrame`. However, we still
      // fall through with `kUninitializedType` to record `CountDeprecation`
      // below when the frame is actually painted.
      break;
    case mojom::blink::WebFeature::kSvgFilterPaintedOnRemoteFrame:
      // Out-of-process frames (`RemoteFrameView`) are not walked by PrePaint
      // and instead emit a single `kForeignLayerRemoteFrame` display item using
      // the parent's current paint chunk properties, which we override below.
      display_item_type = DisplayItem::kForeignLayerRemoteFrame;
      break;
    case mojom::blink::WebFeature::kSvgFilterPaintedOnWebPlugin:
      display_item_type = DisplayItem::kWebPlugin;
      break;
    default:
      NOTREACHED();
  }

  // Then find the parent effect to overwrite with (if it exists).
  const blink::EffectPaintPropertyNodeOrAlias* candidate_effect =
      PaintPropertyTreeBuilder::GetFirstParentEffectWithoutReferenceFilter(
          &paint_info.context.GetPaintController()
               .CurrentPaintChunkProperties()
               .Effect());

  // We can exit early if there is no effect with a reference filter.
  if (!candidate_effect) {
    return std::nullopt;
  }
  layout_embedded_content.GetDocument().CountDeprecation(
      mojom::blink::WebFeature::kPreventSvgFilterPaint);

  // We can exit at this point if we don't have a targetable type.
  if (display_item_type == DisplayItem::kUninitializedType) {
    return std::nullopt;
  }

  // Finally we emplace the (revised) scoped properties.
  return std::optional<ScopedPaintChunkProperties>{
      std::in_place, paint_info.context.GetPaintController(), *candidate_effect,
      layout_embedded_content, display_item_type};
}

// static
const EffectPaintPropertyNodeOrAlias&
EmbeddedContentPainter::EffectForViewTransitionContent(
    const EffectPaintPropertyNodeOrAlias& effect,
    Document& document) {
  if (!RuntimeEnabledFeatures::ViewTransitionPreventSvgFilterPaintEnabled()) {
    return effect;
  }
  const EffectPaintPropertyNodeOrAlias* candidate_effect =
      PaintPropertyTreeBuilder::GetFirstParentEffectWithoutReferenceFilter(
          &effect);
  if (!candidate_effect) {
    return effect;
  }
  document.CountDeprecation(
      mojom::blink::WebFeature::kViewTransitionPreventSvgFilterPaint);
  return *candidate_effect;
}

}  // namespace blink
