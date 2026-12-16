// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/get_pointer/pointer_image_annotator.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/span.h"
#include "base/numerics/checked_math.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_snapshot.h"
#include "skia/ext/font_utils.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkCanvas.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkFont.h"
#include "third_party/skia/include/core/SkFontTypes.h"
#include "third_party/skia/include/core/SkImage.h"
#include "third_party/skia/include/core/SkPaint.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "third_party/skia/include/core/SkRect.h"
#include "third_party/skia/include/core/SkSamplingOptions.h"
#include "third_party/skia/include/core/SkSize.h"
#include "ui/gfx/codec/jpeg_codec.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"

namespace actor {

namespace {

// The marks, in DIPs: a red ring with a white halo and a red crosshair, and
// for several points a white badge below each with its number in red.
constexpr float kRingRadius = 14;
constexpr float kArmLength = 24;
constexpr float kLineWidth = 2;
constexpr float kHaloWidth = 4;
constexpr float kAreaCornerRadius = 4;
constexpr float kBadgeFontSize = 14;
constexpr float kBadgeHeight = 22;
constexpr float kBadgePadding = 12;
constexpr float kBadgeOffsetY = 18;
constexpr float kBadgeBaseline = 16;
constexpr float kHeaderHeight = 26;
constexpr float kHeaderPaddingX = 8;
constexpr float kHeaderBaseline = 18;
constexpr float kSeparatorHeight = 2;
constexpr SkColor kMarkColor = SK_ColorRED;
constexpr SkColor kHaloColor = SK_ColorWHITE;
constexpr SkColor kSeparatorColor = SkColorSetRGB(0xCC, 0xCC, 0xCC);

constexpr int kJpegQuality = 85;

// Device scale factors are small. Anything else is a bug in the caller, and
// would make the sizes above overflow.
constexpr float kMaxScaleFactor = 100;

constexpr int kMaxStackedHeightPx = 8192;
// Area crops can span a full viewport height; capping each annotated area crop
// keeps up to `kMaxPointerSnapshotsPerResult` (5) areas at 3x scale within
// `kMaxStackedHeightPx` when stacked vertically.
constexpr int kMaxAreaCropHeightPx = 1440;

SkPaint Stroke(SkColor color, float width) {
  SkPaint paint;
  paint.setStyle(SkPaint::kStroke_Style);
  paint.setColor(color);
  paint.setStrokeWidth(width);
  paint.setAntiAlias(true);
  return paint;
}

SkPaint Fill(SkColor color) {
  SkPaint paint;
  paint.setColor(color);
  paint.setAntiAlias(true);
  return paint;
}

// Draws the ring and crosshair for `point`, in the canvas's pixels, with the
// sizes above scaled by `scale_factor`.
void DrawCrosshair(SkCanvas& canvas, SkPoint point, float scale_factor) {
  const float radius = kRingRadius * scale_factor;
  canvas.drawCircle(point, radius,
                    Stroke(kHaloColor, kHaloWidth * scale_factor));
  const SkPaint mark = Stroke(kMarkColor, kLineWidth * scale_factor);
  canvas.drawCircle(point, radius, mark);
  const float arm = kArmLength * scale_factor;
  canvas.drawLine(point.x() - arm, point.y(), point.x() + arm, point.y(), mark);
  canvas.drawLine(point.x(), point.y() - arm, point.x(), point.y() + arm, mark);
}

// Draws the badge with `number` for `point`: below the point, or above it if
// that would run off the bottom, and moved as needed to stay inside the image.
void DrawBadge(SkCanvas& canvas,
               const SkFont& font,
               SkPoint point,
               float scale_factor,
               size_t number) {
  const std::string text = base::NumberToString(number);
  const float width =
      font.measureText(text.data(), text.size(), SkTextEncoding::kUTF8) +
      kBadgePadding * scale_factor;
  const float height = kBadgeHeight * scale_factor;
  const SkISize image = canvas.getBaseLayerSize();
  float top = point.y() + kBadgeOffsetY * scale_factor;
  if (top + height > image.height()) {
    top = point.y() - kBadgeOffsetY * scale_factor - height;
  }
  // The image may be smaller than the badge.
  top = std::clamp(top, 0.0f, std::max(0.0f, image.height() - height));
  const float left = std::clamp(point.x() - width / 2, 0.0f,
                                std::max(0.0f, image.width() - width));
  canvas.drawRect(SkRect::MakeXYWH(left, top, width, height), Fill(kHaloColor));
  canvas.drawString(text.c_str(), left + kBadgePadding * scale_factor / 2,
                    top + kBadgeBaseline * scale_factor, font,
                    Fill(kMarkColor));
}

bool PrepareAnnotatedCrop(const SkBitmap& viewport,
                          const gfx::Rect& crop_dip,
                          float scale_factor,
                          SkBitmap& out_image,
                          gfx::Rect& out_crop_px) {
  // Written so that a scale factor that is not a number is rejected too.
  if (viewport.drawsNothing() ||
      !(scale_factor > 0 && scale_factor <= kMaxScaleFactor)) {
    return false;
  }
  out_crop_px = gfx::ScaleToEnclosingRect(crop_dip, scale_factor);
  out_crop_px.Intersect(gfx::Rect(viewport.width(), viewport.height()));
  if (out_crop_px.IsEmpty()) {
    return false;
  }
  return out_image.tryAllocN32Pixels(out_crop_px.width(), out_crop_px.height(),
                                     /*isOpaque=*/true) &&
         viewport.readPixels(out_image.pixmap(), out_crop_px.x(),
                             out_crop_px.y());
}

}  // namespace

std::optional<std::vector<uint8_t>> AnnotatePointerImage(
    const SkBitmap& viewport,
    const gfx::Rect& crop_dip,
    base::span<const gfx::PointF> points,
    float scale_factor) {
  SkBitmap image;
  gfx::Rect crop;
  if (!PrepareAnnotatedCrop(viewport, crop_dip, scale_factor, image, crop)) {
    return std::nullopt;
  }
  SkCanvas canvas(image);
  const auto to_pixels = [&](const gfx::PointF& point) {
    return SkPoint::Make(point.x() * scale_factor - crop.x(),
                         point.y() * scale_factor - crop.y());
  };
  // All the crosshairs first, so that none is drawn over a badge. Points that
  // are not numbers are left out; Skia does not accept them.
  for (const gfx::PointF& point : points) {
    if (const SkPoint pixels = to_pixels(point); pixels.isFinite()) {
      DrawCrosshair(canvas, pixels, scale_factor);
    }
  }
  if (points.size() > 1) {
    SkFont font = skia::DefaultFont();
    font.setSize(kBadgeFontSize * scale_factor);
    font.setEmbolden(true);
    for (size_t i = 0; i < points.size(); ++i) {
      if (const SkPoint pixels = to_pixels(points[i]); pixels.isFinite()) {
        DrawBadge(canvas, font, pixels, scale_factor, i + 1);
      }
    }
  }

  return gfx::JPEGCodec::Encode(image, kJpegQuality);
}

// Encodes `image` as JPEG, downscaling proportionally if its height exceeds
// `kMaxAreaCropHeightPx` so stacked multi-area results remain bounded.
std::optional<std::vector<uint8_t>> EncodePossiblyDownscaledAreaBitmap(
    const SkBitmap& image) {
  if (image.height() <= kMaxAreaCropHeightPx) {
    return gfx::JPEGCodec::Encode(image, kJpegQuality);
  }
  const int scaled_width = std::max(
      1, static_cast<int>(std::lround(static_cast<double>(image.width()) *
                                      kMaxAreaCropHeightPx / image.height())));
  SkBitmap scaled;
  if (!scaled.tryAllocN32Pixels(scaled_width, kMaxAreaCropHeightPx,
                                /*isOpaque=*/true)) {
    return std::nullopt;
  }
  SkCanvas scaled_canvas(scaled);
  scaled_canvas.drawImageRect(
      image.asImage(), SkRect::MakeIWH(scaled_width, kMaxAreaCropHeightPx),
      SkSamplingOptions(SkFilterMode::kLinear, SkMipmapMode::kLinear));
  return gfx::JPEGCodec::Encode(scaled, kJpegQuality);
}

std::optional<std::vector<uint8_t>> AnnotatePointerAreaImage(
    const SkBitmap& viewport,
    const gfx::Rect& crop_dip,
    const gfx::RectF& area_bounds_dip,
    float scale_factor) {
  if (area_bounds_dip.IsEmpty() || !std::isfinite(area_bounds_dip.x()) ||
      !std::isfinite(area_bounds_dip.y()) ||
      !std::isfinite(area_bounds_dip.width()) ||
      !std::isfinite(area_bounds_dip.height())) {
    return std::nullopt;
  }
  SkBitmap image;
  gfx::Rect crop;
  if (!PrepareAnnotatedCrop(viewport, crop_dip, scale_factor, image, crop)) {
    return std::nullopt;
  }
  const float raw_left = area_bounds_dip.x() * scale_factor - crop.x();
  const float raw_top = area_bounds_dip.y() * scale_factor - crop.y();
  const float raw_right = area_bounds_dip.right() * scale_factor - crop.x();
  const float raw_bottom = area_bounds_dip.bottom() * scale_factor - crop.y();
  if (raw_right <= 0.0f || raw_left >= image.width() || raw_bottom <= 0.0f ||
      raw_top >= image.height()) {
    return std::nullopt;
  }

  const float pad = kHaloWidth * scale_factor / 2;
  if (image.width() <= 2 * pad || image.height() <= 2 * pad) {
    return std::nullopt;
  }
  const float max_x = image.width() - pad;
  const float max_y = image.height() - pad;
  const float min_extent = 1.0f * scale_factor;
  auto clamp_span = [&](float raw_start, float raw_end, float max_coord) {
    float start = std::clamp(raw_start, pad, max_coord);
    float end = std::clamp(raw_end, pad, max_coord);
    if (end <= start) {
      if (start + min_extent <= max_coord) {
        end = start + min_extent;
      } else {
        start = std::max(pad, end - min_extent);
      }
    }
    return std::pair(start, end);
  };
  const auto [left, right] = clamp_span(raw_left, raw_right, max_x);
  const auto [top, bottom] = clamp_span(raw_top, raw_bottom, max_y);
  if (right <= left || bottom <= top) {
    return std::nullopt;
  }
  SkCanvas canvas(image);
  const SkRect area_rect = SkRect::MakeLTRB(left, top, right, bottom);
  const float corner = kAreaCornerRadius * scale_factor;
  canvas.drawRoundRect(area_rect, corner, corner,
                       Stroke(kHaloColor, kHaloWidth * scale_factor));
  canvas.drawRoundRect(area_rect, corner, corner,
                       Stroke(kMarkColor, kLineWidth * scale_factor));
  return EncodePossiblyDownscaledAreaBitmap(image);
}

std::optional<std::vector<uint8_t>> StackLabeledPointerImages(
    base::span<const LabeledPointerImage> images) {
  if (images.empty() || images.size() > kMaxPointerSnapshotsPerResult) {
    return std::nullopt;
  }

  struct Panel {
    SkBitmap bitmap;
    int header_px = 0;
    int separator_px = 0;
  };
  std::vector<Panel> panels;
  panels.reserve(images.size());

  int total_width = 0;
  base::CheckedNumeric<int> total_height = 0;
  for (size_t i = 0; i < images.size(); ++i) {
    const LabeledPointerImage& input = images[i];
    if (!(input.scale_factor > 0 && input.scale_factor <= kMaxScaleFactor)) {
      return std::nullopt;
    }
    SkBitmap bitmap = gfx::JPEGCodec::Decode(input.jpeg);
    if (bitmap.drawsNothing()) {
      return std::nullopt;
    }
    const int header_px = std::max(
        1, static_cast<int>(std::lround(kHeaderHeight * input.scale_factor)));
    const int separator_px =
        i > 0 ? std::max(1, static_cast<int>(std::lround(kSeparatorHeight *
                                                         input.scale_factor)))
              : 0;
    total_width = std::max(total_width, bitmap.width());
    total_height += separator_px;
    total_height += header_px;
    total_height += bitmap.height();
    panels.push_back({.bitmap = std::move(bitmap),
                      .header_px = header_px,
                      .separator_px = separator_px});
  }

  int height = 0;
  if (total_width <= 0 || !total_height.AssignIfValid(&height) || height <= 0 ||
      height > kMaxStackedHeightPx) {
    return std::nullopt;
  }

  SkBitmap stacked;
  if (!stacked.tryAllocN32Pixels(total_width, height, /*isOpaque=*/true)) {
    return std::nullopt;
  }
  SkCanvas canvas(stacked);
  canvas.clear(kHaloColor);

  SkFont font = skia::DefaultFont();
  font.setEmbolden(true);
  const SkPaint text_paint = Fill(kMarkColor);
  const SkPaint separator_paint = Fill(kSeparatorColor);

  int y = 0;
  for (size_t i = 0; i < panels.size(); ++i) {
    const LabeledPointerImage& input = images[i];
    const Panel& panel = panels[i];
    if (panel.separator_px > 0) {
      canvas.drawRect(SkRect::MakeXYWH(0, y, total_width, panel.separator_px),
                      separator_paint);
      y += panel.separator_px;
    }
    font.setSize(kBadgeFontSize * input.scale_factor);
    canvas.drawString(input.label.c_str(), kHeaderPaddingX * input.scale_factor,
                      y + kHeaderBaseline * input.scale_factor, font,
                      text_paint);
    y += panel.header_px;
    if (!canvas.writePixels(panel.bitmap, 0, y)) {
      return std::nullopt;
    }
    y += panel.bitmap.height();
  }

  return gfx::JPEGCodec::Encode(stacked, kJpegQuality);
}

}  // namespace actor
