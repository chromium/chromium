// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/android/bubble_anchor.h"

namespace ui {

// static
BubbleAnchor BubbleAnchor::FromSlot(BubbleAnchorSlot slot) {
  return BubbleAnchor(slot, std::nullopt);
}

// static
BubbleAnchor BubbleAnchor::FromWindowRectDp(const gfx::Rect& rect_dp) {
  return BubbleAnchor(BubbleAnchorSlot::kTopCenter, rect_dp);
}

BubbleAnchor::BubbleAnchor(BubbleAnchorSlot slot,
                           std::optional<gfx::Rect> window_rect_dp)
    : slot_(slot), window_rect_dp_(window_rect_dp) {}

BubbleAnchor::BubbleAnchor(const BubbleAnchor&) = default;
BubbleAnchor& BubbleAnchor::operator=(const BubbleAnchor&) = default;
BubbleAnchor::~BubbleAnchor() = default;

}  // namespace ui
