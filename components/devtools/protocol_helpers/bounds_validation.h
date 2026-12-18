// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DEVTOOLS_PROTOCOL_HELPERS_BOUNDS_VALIDATION_H_
#define COMPONENTS_DEVTOOLS_PROTOCOL_HELPERS_BOUNDS_VALIDATION_H_

#include <optional>
#include <string_view>

namespace crdtp {
class DispatchResponse;
}  // namespace crdtp

namespace devtools::protocol_helpers {

// Validates optional browser window, target, or contents bounds. `target` is
// used as the label prefix in error messages (e.g. "Window" or "Contents"),
// and `min_dimension` sets the minimum allowed width/height (e.g. 0 for
// Browser.setWindowBounds and Target.createTarget so windows can apply their
// minimum size, 1 for Browser.setContentsSize). When only one of `width` or
// `height` is provided, `current_width` and `current_height` supply the
// existing dimension for the `kMaxWindowArea` check.
crdtp::DispatchResponse ValidateWindowBounds(
    std::optional<int> left,
    std::optional<int> top,
    std::optional<int> width,
    std::optional<int> height,
    int min_dimension = 0,
    std::string_view target = "Window",
    std::optional<int> current_width = std::nullopt,
    std::optional<int> current_height = std::nullopt);

// Validates optional screen geometry parameters for Emulation.addScreen and
// Emulation.updateScreen.
crdtp::DispatchResponse ValidateScreenGeometry(
    std::optional<int> left,
    std::optional<int> top,
    std::optional<int> width,
    std::optional<int> height,
    std::optional<int> top_work_area_inset,
    std::optional<int> left_work_area_inset,
    std::optional<int> bottom_work_area_inset,
    std::optional<int> right_work_area_inset,
    std::optional<double> device_pixel_ratio);

}  // namespace devtools::protocol_helpers

#endif  // COMPONENTS_DEVTOOLS_PROTOCOL_HELPERS_BOUNDS_VALIDATION_H_
