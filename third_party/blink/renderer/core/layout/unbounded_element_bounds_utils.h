// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_UNBOUNDED_ELEMENT_BOUNDS_UTILS_H_
#define THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_UNBOUNDED_ELEMENT_BOUNDS_UTILS_H_

#include <optional>

#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"

namespace blink {

class LayoutObject;

struct UnboundedElementBounds {
  // Everything that the element and its descendants paint.
  gfx::Rect visual_bounds;
  // `visual_bounds` without ink overflow (e.g. box-shadow, outline, filters),
  // which hit testing also ignores. May be empty.
  std::optional<gfx::Rect> bounds_without_ink_overflow;
};

// Returns the bounds of the unbounded element `object` in absolute
// coordinates, constrained to what it may cover. Only computes
// `bounds_without_ink_overflow` if `include_bounds_without_ink_overflow`.
UnboundedElementBounds ComputeUnboundedElementBounds(
    const LayoutObject& object,
    bool include_bounds_without_ink_overflow);

// The bounds of the window of an active unbounded element, in DIPs relative to
// the widget of its local root.
struct UnboundedSurfaceBounds {
  // At least 1x1.
  gfx::Rect bounds;
  // The insets of the part of `bounds` that only shows ink overflow. Only set
  // for privileged documents, the only ones for which the browser lets input
  // there through to what is beneath the window.
  gfx::Insets ink_overflow_insets;
};

// Returns the bounds of the window of the active unbounded element `object`,
// or a 1x1 window at the origin if there is no `object`.
UnboundedSurfaceBounds ComputeUnboundedSurfaceBounds(
    const LayoutObject* object);

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_CORE_LAYOUT_UNBOUNDED_ELEMENT_BOUNDS_UTILS_H_
