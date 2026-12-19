// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/test/pixel/ash_pixel_test_init_params.h"

#include <ostream>

namespace ash::pixel_test {

bool IsValidInitParams(const InitParams& params) {
  if (params.tablet_mode_enabled.value_or(false) &&
      params.shelf_alignment.has_value() &&
      *params.shelf_alignment != ShelfAlignment::kBottom) {
    return false;
  }

  if (params.display_spec.has_value() && params.display_spec->empty()) {
    return false;
  }

  return true;
}

void PrintTo(const InitParams& params, std::ostream* os) {
  *os << "InitParams{wallpaper="
      << (params.wallpaper_init_type == WallpaperInitType::kRegular
              ? "kRegular"
              : "kPolicy");
  if (params.color_mode.has_value()) {
    *os << ", color_mode="
        << (*params.color_mode == ColorMode::kDark ? "kDark" : "kLight");
  }
  if (params.system_blur_enabled.has_value()) {
    *os << ", system_blur=" << (*params.system_blur_enabled ? "true" : "false");
  }
  if (params.under_rtl.has_value()) {
    *os << ", under_rtl=" << (*params.under_rtl ? "true" : "false");
  }
  if (params.tablet_mode_enabled.has_value()) {
    *os << ", tablet_mode=" << (*params.tablet_mode_enabled ? "true" : "false");
  }
  if (params.display_spec.has_value()) {
    *os << ", display_spec=\"" << *params.display_spec << "\"";
  }
  if (params.shelf_alignment.has_value()) {
    *os << ", shelf_alignment=" << *params.shelf_alignment;
  }
  *os << "}";
}

}  // namespace ash::pixel_test
