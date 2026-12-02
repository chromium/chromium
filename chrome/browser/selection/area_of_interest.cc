// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/selection/area_of_interest.h"

#include <algorithm>
#include <optional>
#include <variant>

#include "base/containers/span.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace selection {

AreaOfInterest::AreaOfInterest() = default;
AreaOfInterest::AreaOfInterest(const AreaOfInterest&) = default;
AreaOfInterest& AreaOfInterest::operator=(const AreaOfInterest&) = default;
AreaOfInterest::AreaOfInterest(AreaOfInterest&&) = default;
AreaOfInterest& AreaOfInterest::operator=(AreaOfInterest&&) = default;
AreaOfInterest::~AreaOfInterest() = default;

std::optional<gfx::Rect> AreaOfInterest::GetBoundingRect(
    const gfx::Size& image_size) const {
  return ::selection::GetBoundingRect(bounds, image_size);
}

std::optional<gfx::Rect> GetBoundingRect(const AreaOfInterest::Bounds& bounds,
                                         const gfx::Size& image_size) {
  return std::visit(
      absl::Overload{
          [](const gfx::Rect& rect) -> std::optional<gfx::Rect> {
            return rect;
          },
          [&image_size](base::span<const gfx::Point> coordinates)
              -> std::optional<gfx::Rect> {
            if (coordinates.empty()) {
              return std::nullopt;
            }

            int min_x = coordinates.front().x();
            int max_x = min_x;
            int min_y = coordinates.front().y();
            int max_y = min_y;
            for (const gfx::Point& pt : coordinates.subspan<1>()) {
              min_x = std::min(min_x, pt.x());
              max_x = std::max(max_x, pt.x());
              min_y = std::min(min_y, pt.y());
              max_y = std::max(max_y, pt.y());
            }

            if (!image_size.IsEmpty() && (min_x == max_x || min_y == max_y)) {
              auto axis_in_bounds = [](int min_v, int max_v, int limit) {
                return min_v == max_v ? (min_v >= 0 && min_v <= limit)
                                      : (max_v > 0 && min_v < limit);
              };
              auto expand_if_degenerate = [](int& min_v, int& max_v,
                                             int limit) {
                if (min_v != max_v) {
                  return;
                }
                if (min_v == limit) {
                  --min_v;
                } else {
                  ++max_v;
                }
              };
              if (axis_in_bounds(min_x, max_x, image_size.width()) &&
                  axis_in_bounds(min_y, max_y, image_size.height())) {
                expand_if_degenerate(min_x, max_x, image_size.width());
                expand_if_degenerate(min_y, max_y, image_size.height());
              }
            }

            gfx::Rect rect;
            rect.SetByBounds(min_x, min_y, max_x, max_y);
            return rect;
          },
      },
      bounds);
}

}  // namespace selection
