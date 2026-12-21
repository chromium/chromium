// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/child_view_targeter_delegate.h"

#include <algorithm>

#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/views/view.h"

ChildViewTargeterDelegate::ChildViewTargeterDelegate(gfx::Outsets outsets)
    : outsets_(outsets) {}

bool ChildViewTargeterDelegate::DoesIntersectRect(const views::View* target,
                                                  const gfx::Rect& rect) const {
  gfx::Rect hit_bounds = target->GetLocalBounds();
  if (hit_bounds.IsEmpty()) {
    return false;
  }
  hit_bounds.Outset(outsets_);
  if (!hit_bounds.Intersects(rect)) {
    return false;
  }
  return std::ranges::any_of(
      target->children(), [target, rect](const views::View* child) {
        if (!child->GetVisible() ||
            !child->GetCanProcessEventsWithinSubtree()) {
          return false;
        }
        gfx::RectF rect_in_child_coords_f(rect);
        views::View::ConvertRectToTarget(target, child,
                                         &rect_in_child_coords_f);
        return child->HitTestRect(gfx::ToEnclosingRect(rect_in_child_coords_f));
      });
}
