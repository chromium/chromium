// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/paint/occlusion_utils.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/node.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/html/html_frame_owner_element.h"
#include "third_party/blink/renderer/core/layout/layout_box_model_object.h"
#include "third_party/blink/renderer/core/layout/layout_object.h"
#include "third_party/blink/renderer/core/paint/paint_layer_scrollable_area.h"
#include "third_party/blink/renderer/core/paint/paint_phase.h"
#include "third_party/blink/renderer/platform/graphics/paint/display_item_list.h"
#include "third_party/blink/renderer/platform/graphics/paint/drawing_display_item.h"
#include "third_party/blink/renderer/platform/graphics/paint/effect_paint_property_node.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_artifact.h"
#include "third_party/blink/renderer/platform/graphics/paint/paint_chunk.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/skia_conversions.h"

namespace blink {

namespace {

// Returns whether `effect` or an ancestor makes content translucent, however
// slightly: an opacity of 0.99 deliberately counts like one of 0.01. A
// threshold couldn't be applied consistently, since all that's known about
// most content is whether it's opaque (see IsKnownToBeOpaque()), not how
// translucent it is.
bool IsTranslucent(const EffectPaintPropertyNodeOrAlias& effect) {
  for (const EffectPaintPropertyNode* node = &effect.Unalias(); node;
       node = node->UnaliasedParent()) {
    if (node->Opacity() < 1.f) {
      return true;
    }
  }
  return false;
}

// Returns whether `item` paints page content known to be opaque, ignoring
// effects.
bool IsKnownToBeOpaque(const DisplayItem& item) {
  // Ignore browser-drawn overlays (e.g., the DevTools ad highlight and its
  // opaque label), which aren't page content.
  if (item.GetType() == DisplayItem::kFrameOverlay) {
    return false;
  }
  if (const auto* drawing = DynamicTo<DrawingDisplayItem>(item)) {
    // RectKnownToBeOpaque() gives up on a box painting a shadow before its
    // background, so also check BackgroundColor().
    return !drawing->RectKnownToBeOpaque().IsEmpty() ||
           (item.GetType() == DisplayItem::kBoxDecorationBackground &&
            drawing->BackgroundColor().color.isOpaque());
  }
  switch (item.GetType()) {
    // What these render can't be looked into, so assume it's opaque.
    case DisplayItem::kForeignLayerCanvas:
    case DisplayItem::kForeignLayerPlugin:
    case DisplayItem::kForeignLayerRemoteFrame:
    case DisplayItem::kForeignLayerVideo:
      return true;
    default:
      return false;
  }
}

// Returns whether `node` renders `element` itself (see
// HitNodeOcclusion::kTarget).
bool IsRenderedByElement(const Node& node, const Element& element) {
  const Element* hit_element = node.IsElementNode() && !node.IsPseudoElement()
                                   ? To<Element>(&node)
                                   : node.parentElement();
  // A frame owner also renders everything in its frame, nested frames included.
  const auto* frame_owner = DynamicTo<HTMLFrameOwnerElement>(element);
  const LocalFrame* frame = node.GetDocument().GetFrame();
  return hit_element == &element ||
         (frame_owner && frame &&
          frame->IsDescendantOf(frame_owner->ContentFrame()));
}

// Returns whether a display item of `type` is painted by its client over its
// descendants (the DevTools ad highlight, an outline), as opposed to behind
// them.
bool IsPaintedOverDescendants(DisplayItem::Type type) {
  return type == DisplayItem::kFrameOverlay ||
         type == DisplayItem::PaintPhaseToDrawingType(PaintPhase::kOutline) ||
         type ==
             DisplayItem::PaintPhaseToDrawingType(PaintPhase::kSelfOutlineOnly);
}

// Returns whether `object` painted as one of `client_ids`.
bool PaintedAsAnyOf(const LayoutObject& object,
                    const PaintedClientIds& client_ids) {
  if (client_ids.Contains(object.Id())) {
    return true;
  }
  // A scroller may paint its background as a separate client, so that it
  // scrolls along with its contents.
  const auto* box_model_object = DynamicTo<LayoutBoxModelObject>(object);
  const PaintLayerScrollableArea* scrollable_area =
      box_model_object ? box_model_object->GetScrollableArea() : nullptr;
  return scrollable_area &&
         client_ids.Contains(
             scrollable_area->GetScrollingBackgroundDisplayItemClient().Id());
}

}  // namespace

std::optional<wtf_size_t> FindFirstDisplayItem(
    const PaintArtifact& paint_artifact,
    DisplayItemClientId client_id) {
  const DisplayItemList& display_item_list =
      paint_artifact.GetDisplayItemList();
  for (wtf_size_t index = 0; index < display_item_list.size(); ++index) {
    const DisplayItem& item = display_item_list[index];
    if (item.ClientId() == client_id &&
        !IsPaintedOverDescendants(item.GetType())) {
      return index;
    }
  }
  return std::nullopt;
}

PaintedClientIds CollectPaintedClientIds(const PaintArtifact& paint_artifact,
                                         wtf_size_t begin_index,
                                         wtf_size_t end_index,
                                         PaintedContent content) {
  const DisplayItemList& display_item_list =
      paint_artifact.GetDisplayItemList();
  PaintedClientIds client_ids;
  for (const PaintChunk& chunk : paint_artifact.GetPaintChunks()) {
    // Chunks are in display-item order.
    if (chunk.begin_index >= end_index) {
      break;
    }
    const wtf_size_t chunk_begin_index =
        std::max(chunk.begin_index, begin_index);
    const wtf_size_t chunk_end_index = std::min(chunk.end_index, end_index);
    if (chunk_begin_index >= chunk_end_index ||
        (content == PaintedContent::kOpaque &&
         IsTranslucent(chunk.properties.Effect()))) {
      continue;
    }
    for (const DisplayItem& item :
         display_item_list.ItemsInRange(chunk_begin_index, chunk_end_index)) {
      if (item.ClientId() != kInvalidDisplayItemClientId &&
          (content == PaintedContent::kAny || IsKnownToBeOpaque(item))) {
        client_ids.insert(item.ClientId());
      }
    }
  }
  return client_ids;
}

HitTestOcclusionTracker::HitTestOcclusionTracker(
    const Element& target,
    std::optional<PaintedClientIds> occluding_client_ids)
    : target_(&target),
      occluding_client_ids_(std::move(occluding_client_ids)) {}

HitTestOcclusionTracker::HitTestOcclusionTracker(
    const Element& target,
    CollectOccludingClientIdsCallback collect_occluding_client_ids)
    : target_(&target),
      collect_occluding_client_ids_(std::move(collect_occluding_client_ids)) {
  DCHECK(collect_occluding_client_ids_);
}

HitNodeOcclusion HitTestOcclusionTracker::GetHitNodeOcclusion(
    const Node& node) const {
  if (IsRenderedByElement(node, *target_)) {
    return HitNodeOcclusion::kTarget;
  }
  if (node.IsInUserAgentShadowRoot()) {
    return HitNodeOcclusion::kInUserAgentShadowTree;
  }
  const LayoutObject* object = node.GetLayoutObject();
  if (!object) {
    return HitNodeOcclusion::kSeeThrough;
  }
  if (!object->HasNonZeroEffectiveOpacity()) {
    return HitNodeOcclusion::kZeroOpacity;
  }
  if (collect_occluding_client_ids_) {
    occluding_client_ids_ = std::move(collect_occluding_client_ids_).Run();
  }
  if (occluding_client_ids_ &&
      !PaintedAsAnyOf(*object, *occluding_client_ids_)) {
    return HitNodeOcclusion::kSeeThrough;
  }
  return HitNodeOcclusion::kOccluding;
}

void HitTestOcclusionTracker::AddOccludedRect(const gfx::Rect& rect) {
  occluded_region_.op(gfx::RectToSkIRect(rect), SkRegion::kUnion_Op);
}

float HitTestOcclusionTracker::OccludedArea() const {
  float area = 0.0f;
  for (SkRegion::Iterator it(occluded_region_); !it.done(); it.next()) {
    area += static_cast<float>(it.rect().width()) *
            static_cast<float>(it.rect().height());
  }
  return area;
}

void HitTestOcclusionTracker::Reset() {
  occluded_region_.setEmpty();
}

void HitTestOcclusionTracker::Trace(Visitor* visitor) const {
  visitor->Trace(target_);
}

}  // namespace blink
