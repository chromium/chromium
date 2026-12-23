// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/test/pixel/ash_pixel_test_init_params.h"

#include <ostream>
#include <string>
#include <string_view>
#include <vector>

#include "base/notreached.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"

namespace ash::pixel_test {

namespace {

std::string SanitizeSingleDisplaySpec(std::string_view spec) {
  std::string out;
  out.reserve(spec.size() + 2);
  for (size_t i = 0; i < spec.size(); ++i) {
    const char ch = spec[i];
    if (ch == '*') {
      // Convert "*2" -> "_2x" and "*1.25" -> "_1p25x".
      out.push_back('_');
      size_t j = i + 1;
      while (j < spec.size() &&
             (base::IsAsciiDigit(spec[j]) || spec[j] == '.')) {
        out.push_back(spec[j] == '.' ? 'p' : spec[j]);
        ++j;
      }
      if (j > i + 1) {
        out.push_back('x');
        i = j - 1;
      }
    } else if (base::IsAsciiAlpha(ch) || base::IsAsciiDigit(ch) || ch == '_') {
      out.push_back(ch);
    } else {
      out.push_back('_');
    }
  }
  return out;
}

std::string SanitizeDisplaySpec(std::string_view spec) {
  const std::vector<std::string_view> displays = base::SplitStringPiece(
      spec, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  std::vector<std::string> sanitized;
  sanitized.reserve(displays.size());
  for (std::string_view display : displays) {
    sanitized.push_back(SanitizeSingleDisplaySpec(display));
  }
  return base::JoinString(sanitized, "__");
}

std::string_view ShelfAlignmentToken(ShelfAlignment alignment) {
  switch (alignment) {
    case ShelfAlignment::kBottom:
      return "BottomShelf";
    case ShelfAlignment::kLeft:
      return "LeftShelf";
    case ShelfAlignment::kRight:
      return "RightShelf";
    case ShelfAlignment::kBottomLocked:
      return "BottomLockedShelf";
  }
  NOTREACHED();
}

}  // namespace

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

std::string ToParamName(const InitParams& params) {
  std::vector<std::string> tokens;

  if (params.color_mode.has_value()) {
    tokens.push_back(*params.color_mode == ColorMode::kDark ? "Dark" : "Light");
  }
  if (params.system_blur_enabled.has_value()) {
    tokens.push_back(*params.system_blur_enabled ? "Blur" : "NoBlur");
  }
  if (params.under_rtl.has_value()) {
    tokens.push_back(*params.under_rtl ? "RTL" : "LTR");
  }
  if (params.tablet_mode_enabled.has_value()) {
    tokens.push_back(*params.tablet_mode_enabled ? "Tablet" : "Clamshell");
  }
  if (params.display_spec.has_value() && !params.display_spec->empty()) {
    tokens.push_back(SanitizeDisplaySpec(*params.display_spec));
  }
  if (params.shelf_alignment.has_value()) {
    tokens.emplace_back(ShelfAlignmentToken(*params.shelf_alignment));
  }
  if (params.wallpaper_init_type == WallpaperInitType::kPolicy) {
    tokens.push_back("PolicyWallpaper");
  }

  if (tokens.empty()) {
    return "Default";
  }
  return base::JoinString(tokens, "_");
}

std::string ParamNameGenerator::operator()(
    const testing::TestParamInfo<InitParams>& info) const {
  return ToParamName(info.param);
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
