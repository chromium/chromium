// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DEVTOOLS_PROTOCOL_HELPERS_BOUNDS_CONSTANTS_H_
#define COMPONENTS_DEVTOOLS_PROTOCOL_HELPERS_BOUNDS_CONSTANTS_H_

#include <cstdint>

namespace devtools::protocol_helpers {

inline constexpr int kMaxWindowCoordinate = 10000000;
// Per-dimension cap matching PageHandler::kMaxScreenshotDimension so headless
// clients can resize tall windows for full-page screenshots.
inline constexpr int kMaxWindowDimension = 128 * 1024;
// Maximum DIP area (width * height, matching PageHandler::kMaxScreenshotArea).
// Bounded in DIPs so both DIP area and up-to-2x physical pixel area stay
// within 32-bit int range in gfx::Size::GetArea() (physical pixel area at
// higher devicePixelRatio values up to kMaxDevicePixelRatio can exceed 32-bit
// int range).
inline constexpr int64_t kMaxWindowArea = 16384LL * 16384LL;

inline constexpr int kMaxScreenCoordinate = 10000000;
// Bounded so both physical pixel area and DIP area at minimum device pixel
// ratio (0.5) stay within 32-bit int range.
inline constexpr int kMaxScreenDimension = 16384;

inline constexpr double kMinDevicePixelRatio = 0.5;
inline constexpr double kMaxDevicePixelRatio = 100.0;

}  // namespace devtools::protocol_helpers

#endif  // COMPONENTS_DEVTOOLS_PROTOCOL_HELPERS_BOUNDS_CONSTANTS_H_
