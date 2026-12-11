// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/bubble/bubble_anchor.h"

#include <variant>

#include "ui/base/interaction/element_tracker.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/view.h"

namespace views {

namespace {

std::variant<std::nullptr_t, const View*, const ui::TrackedElement*>
NormalizeAnchor(const BubbleAnchor& anchor) {
  if (const View* view = anchor.GetIfView()) {
    return view;
  }
  if (const ui::TrackedElement* element = anchor.GetIfElement()) {
    if (const auto* element_views = element->AsA<TrackedElementViews>()) {
      if (const View* view = element_views->view()) {
        return view;
      }
      return nullptr;
    }
    return element;
  }
  return nullptr;
}

}  // namespace

BubbleAnchor::BubbleAnchor() = default;
BubbleAnchor::BubbleAnchor(View* view) {
  if (view) {
    anchor_ = view;
  }
}

BubbleAnchor::BubbleAnchor(ui::TrackedElement* element) {
  if (element) {
    anchor_ = element;
  }
}

BubbleAnchor::BubbleAnchor(const BubbleAnchor&) = default;

BubbleAnchor::~BubbleAnchor() = default;

BubbleAnchor& BubbleAnchor::operator=(const BubbleAnchor&) = default;

gfx::Rect BubbleAnchor::GetAnchorRect() const {
  if (const views::View* v = GetIfView()) {
    return v->GetAnchorBoundsInScreen();

  } else if (const ui::TrackedElement* e = GetIfElement()) {
    return e->GetScreenBounds();
  }

  NOTREACHED();
}

bool BubbleAnchor::IsSameAnchor(const BubbleAnchor& other) const {
  return NormalizeAnchor(*this) == NormalizeAnchor(other);
}

}  // namespace views
