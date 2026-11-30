// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/overscroll/overscroll_utils.h"

#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/pseudo_element.h"
#include "third_party/blink/renderer/core/layout/layout_box.h"
#include "third_party/blink/renderer/core/overscroll/overscroll_area_tracker.h"
#include "third_party/blink/renderer/core/style/computed_style.h"

namespace blink {

// static
void OverscrollUtils::ForEachPushAreaParent(
    const Element& container,
    base::FunctionRef<void(const LayoutBox&)> callback,
    const Element* stop_before) {
  const ComputedStyle* container_style = container.GetComputedStyle();
  if (!container_style ||
      !container_style->IsContentMovingOverscrollContainer()) {
    return;
  }
  OverscrollAreaTracker* tracker = container.GetOverscrollAreaTracker();
  if (!tracker) {
    return;
  }
  for (const Element* area : tracker->DOMSortedElements()) {
    if (area == stop_before) {
      break;
    }
    PseudoElement* area_parent =
        area->GetPseudoElement(kPseudoIdOverscrollAreaParent);
    if (const LayoutBox* area_parent_box =
            area_parent ? area_parent->GetLayoutBox() : nullptr) {
      callback(*area_parent_box);
    }
  }
}

// static
std::optional<gfx::Point> OverscrollUtils::FindPrecedingPushScrollOrigin(
    const LayoutBox& box) {
  Element* overscroll_container = box.IsOverscrollAreaParent()
                                      ? To<PseudoElement>(box.GetNode())
                                            ->UltimateOriginatingElement()
                                            .GetOverscrollContainer()
                                      : DynamicTo<Element>(box.GetNode());
  if (!overscroll_container) {
    return std::nullopt;
  }
  const LayoutBox* container_box = overscroll_container->GetLayoutBox();
  if (!container_box || !container_box->IsContentMovingOverscrollContainer()) {
    return std::nullopt;
  }
  OverscrollAreaTracker* tracker =
      overscroll_container->GetOverscrollAreaTracker();
  if (!tracker) {
    return std::nullopt;
  }
  const VectorOf<Element>& areas = tracker->DOMSortedElements();
  wtf_size_t index =
      box.IsOverscrollAreaParent()
          ? areas.Find(
                To<PseudoElement>(box.GetNode())->UltimateOriginatingElement())
          : areas.size();
  if (index == kNotFound) {
    return std::nullopt;
  }
  for (wtf_size_t i = index; i > 0; --i) {
    PseudoElement* pseudo =
        areas[i - 1]->GetPseudoElement(kPseudoIdOverscrollAreaParent);
    if (const LayoutBox* layout_box =
            pseudo ? pseudo->GetLayoutBox() : nullptr) {
      return layout_box->ScrollOrigin();
    }
  }
  return std::nullopt;
}

}  // namespace blink
