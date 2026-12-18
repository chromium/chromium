// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/devtools/protocol_helpers/bounds_validation.h"

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "build/build_config.h"
#include "components/devtools/protocol_helpers/bounds_constants.h"
#include "third_party/inspector_protocol/crdtp/dispatch.h"

namespace devtools::protocol_helpers {

namespace {

std::string FormatRangeError(std::string_view target,
                             std::string_view field,
                             int min_value,
                             int max_value) {
  return base::StrCat({target, " '", field, "' must be between ",
                       base::NumberToString(min_value), " and ",
                       base::NumberToString(max_value)});
}

}  // namespace

crdtp::DispatchResponse ValidateWindowBounds(
    std::optional<int> left,
    std::optional<int> top,
    std::optional<int> width,
    std::optional<int> height,
    int min_dimension,
    std::string_view target,
    std::optional<int> current_width,
    std::optional<int> current_height) {
  if (left && (*left < -kMaxWindowCoordinate || *left > kMaxWindowCoordinate)) {
    return crdtp::DispatchResponse::InvalidParams(FormatRangeError(
        target, "left", -kMaxWindowCoordinate, kMaxWindowCoordinate));
  }
  if (top && (*top < -kMaxWindowCoordinate || *top > kMaxWindowCoordinate)) {
    return crdtp::DispatchResponse::InvalidParams(FormatRangeError(
        target, "top", -kMaxWindowCoordinate, kMaxWindowCoordinate));
  }
  if (width && (*width < min_dimension || *width > kMaxWindowDimension)) {
    return crdtp::DispatchResponse::InvalidParams(
        FormatRangeError(target, "width", min_dimension, kMaxWindowDimension));
  }
  if (height && (*height < min_dimension || *height > kMaxWindowDimension)) {
    return crdtp::DispatchResponse::InvalidParams(
        FormatRangeError(target, "height", min_dimension, kMaxWindowDimension));
  }
  if (width || height) {
    const int64_t resolved_width = width.value_or(current_width.value_or(0));
    const int64_t resolved_height = height.value_or(current_height.value_or(0));
    if (resolved_width > 0 && resolved_height > 0 &&
        resolved_width * resolved_height > kMaxWindowArea) {
      return crdtp::DispatchResponse::InvalidParams(
          base::StrCat({target, " area ('width' * 'height') must not exceed ",
                        base::NumberToString(kMaxWindowArea)}));
    }
  }
  return crdtp::DispatchResponse::Success();
}

crdtp::DispatchResponse ValidateScreenGeometry(
    std::optional<int> left,
    std::optional<int> top,
    std::optional<int> width,
    std::optional<int> height,
    std::optional<int> top_work_area_inset,
    std::optional<int> left_work_area_inset,
    std::optional<int> bottom_work_area_inset,
    std::optional<int> right_work_area_inset,
    std::optional<double> device_pixel_ratio) {
  if (left && (*left < -kMaxScreenCoordinate || *left > kMaxScreenCoordinate)) {
    return crdtp::DispatchResponse::InvalidParams(FormatRangeError(
        "Screen", "left", -kMaxScreenCoordinate, kMaxScreenCoordinate));
  }
  if (top && (*top < -kMaxScreenCoordinate || *top > kMaxScreenCoordinate)) {
    return crdtp::DispatchResponse::InvalidParams(FormatRangeError(
        "Screen", "top", -kMaxScreenCoordinate, kMaxScreenCoordinate));
  }
  if (width && (*width <= 0 || *width > kMaxScreenDimension)) {
    return crdtp::DispatchResponse::InvalidParams(
        FormatRangeError("Screen", "width", 1, kMaxScreenDimension));
  }
  if (height && (*height <= 0 || *height > kMaxScreenDimension)) {
    return crdtp::DispatchResponse::InvalidParams(
        FormatRangeError("Screen", "height", 1, kMaxScreenDimension));
  }
  const std::optional<int> insets[] = {
      top_work_area_inset, left_work_area_inset, bottom_work_area_inset,
      right_work_area_inset};
  for (std::optional<int> inset : insets) {
    if (inset && (*inset < 0 || *inset > kMaxScreenDimension)) {
      return crdtp::DispatchResponse::InvalidParams(
          base::StrCat({"Screen 'workAreaInsets' values must be between 0 and ",
                        base::NumberToString(kMaxScreenDimension)}));
    }
  }
  if (device_pixel_ratio) {
    // Apply the same constraints as in `Display::SetScale()`, plus an upper
    // bound to prevent integer overflow and ToCeiledSize saturation.
    if (!std::isfinite(*device_pixel_ratio) ||
        *device_pixel_ratio < kMinDevicePixelRatio ||
        *device_pixel_ratio > kMaxDevicePixelRatio) {
      return crdtp::DispatchResponse::InvalidParams(base::StringPrintf(
          "Invalid device pixel ratio, must be between %g and %g",
          kMinDevicePixelRatio, kMaxDevicePixelRatio));
    }
#if BUILDFLAG(IS_APPLE)
    if (*device_pixel_ratio != static_cast<int>(*device_pixel_ratio)) {
      return crdtp::DispatchResponse::InvalidParams(
          "Invalid device pixel ratio, must be integral");
    }
#endif
  }
  return crdtp::DispatchResponse::Success();
}

}  // namespace devtools::protocol_helpers
