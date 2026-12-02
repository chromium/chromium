// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SELECTION_AREA_OF_INTEREST_H_
#define CHROME_BROWSER_SELECTION_AREA_OF_INTEREST_H_

#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace selection {

// Selection-specific area of interest within a page.
struct AreaOfInterest {
  using Bounds = std::variant<gfx::Rect, std::vector<gfx::Point>>;

  AreaOfInterest();
  AreaOfInterest(const AreaOfInterest&);
  AreaOfInterest& operator=(const AreaOfInterest&);
  AreaOfInterest(AreaOfInterest&&);
  AreaOfInterest& operator=(AreaOfInterest&&);
  ~AreaOfInterest();

  // Returns the enclosing pixel bounding rectangle for `bounds`, or
  // `std::nullopt` for an empty polyline. See `GetBoundingRect()`.
  std::optional<gfx::Rect> GetBoundingRect(const gfx::Size& image_size) const;

  // Selection geometry in physical screenshot pixel coordinates: either a
  // half-open `gfx::Rect` or polyline vertices (with a `[min, max)` bounding
  // box; degenerate collinear or single-point axes within `image_size` expand
  // by 1px in `GetBoundingRect()`).
  Bounds bounds;
  std::optional<std::u16string> selected_text;
  std::optional<std::u16string> text_surrounding_selection;
  // Whether `bounds` corresponds to a text selection rather than a manually
  // drawn spatial region.
  bool is_text_selection = false;
};

// Computes the enclosing pixel bounding rectangle for `bounds`. Returns
// `std::nullopt` for an empty polyline. When `image_size` is non-empty and an
// in-bounds polyline is collinear (or a single point), expands the degenerate
// axis by 1px within `image_size` so downstream cropping and highlighting
// receive a non-empty rectangle.
std::optional<gfx::Rect> GetBoundingRect(const AreaOfInterest::Bounds& bounds,
                                         const gfx::Size& image_size);

}  // namespace selection

#endif  // CHROME_BROWSER_SELECTION_AREA_OF_INTEREST_H_
