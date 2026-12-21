// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/experiences/arc/compat_mode/arc_resize_lock_shadow.h"

#include <compare>
#include <memory>
#include <optional>

#include "base/check_op.h"
#include "cc/paint/paint_canvas.h"
#include "cc/paint/paint_flags.h"
#include "third_party/skia/include/core/SkClipOp.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/decoration/decoration.h"
#include "ui/decoration/decoration_details.h"
#include "ui/decoration/decoration_source.h"
#include "ui/decoration/decoration_util.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/outsets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/scoped_canvas.h"

namespace arc {

namespace {

struct ArcResizeLockShadowValue {
  int corner_radius;
  int thickness;
  SkColor color;

  friend bool operator==(const ArcResizeLockShadowValue&,
                         const ArcResizeLockShadowValue&) = default;
  friend auto operator<=>(const ArcResizeLockShadowValue&,
                          const ArcResizeLockShadowValue&) = default;
};

struct ArcResizeLockShadowGenerator {
  static gfx::Outsets GetMargins(const ArcResizeLockShadowValue& value) {
    return gfx::Outsets(value.thickness);
  }

  static gfx::Insets GetNineboxApertureInsets(
      const ArcResizeLockShadowValue& value,
      const gfx::RoundedCornersF& rounded_corners) {
    // Each corner patch must cover both the border and window corner, and stay
    // at least `corner_radius` so the outer arc stays outside the center
    // aperture.
    gfx::Insets insets =
        ui::decoration::GetInsetsForRoundedCorners(rounded_corners) +
        gfx::Insets(value.thickness);
    insets.SetToMax(gfx::Insets(value.corner_radius));
    return insets;
  }

  static void Draw(gfx::Canvas* canvas,
                   const ArcResizeLockShadowValue& value,
                   const gfx::RoundedCornersF& rounded_corners,
                   const gfx::Rect& content_rect) {
    gfx::ScopedCanvas scoped_canvas(canvas);

    // Only paint outside of the window.
    canvas->sk_canvas()->clipRRect(
        gfx::RoundedRectToSkRRect(content_rect, rounded_corners),
        SkClipOp::kDifference, /*do_anti_alias=*/true);

    gfx::Rect border_rect = content_rect;
    border_rect.Outset(value.thickness);
    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setColor(value.color);
    canvas->DrawRoundRect(gfx::RectF(border_rect), value.corner_radius, flags);
  }
};

using ArcResizeLockShadowDetails =
    ui::decoration::DecorationDetails<ArcResizeLockShadowValue,
                                      ArcResizeLockShadowGenerator>;

}  // namespace

DEFINE_SAFE_CAST_TARGET(ArcResizeLockShadow)

// static
std::unique_ptr<ui::Decoration> ArcResizeLockShadow::Create(int corner_radius) {
  static constexpr int kDefaultThickness = 6;
  // Fixed color across light/dark themes, matching the legacy lock resize
  // shadow with 30% opacity baked into the nine-patch image.
  static constexpr SkColor kDefaultColor =
      SkColorSetA(gfx::kGoogleGrey900, 0x4D);
  return ui::Decoration::Create(
      std::make_unique<ArcResizeLockShadow>(corner_radius, kDefaultThickness,
                                            kDefaultColor),
      /*debug_name=*/"ArcResizeLockShadow");
}

ArcResizeLockShadow::ArcResizeLockShadow(int corner_radius,
                                         int thickness,
                                         SkColor color)
    : corner_radius_(corner_radius), thickness_(thickness), color_(color) {
  CHECK_GE(corner_radius_, 0);
  CHECK_GT(thickness_, 0);
}

ArcResizeLockShadow::~ArcResizeLockShadow() = default;

std::optional<ui::decoration::DecorationSource::Details>
ArcResizeLockShadow::GetDetails(const gfx::Rect& content_bounds,
                                const gfx::RoundedCornersF& rounded_corners) {
  const ArcResizeLockShadowValue spec{corner_radius_, thickness_, color_};
  gfx::Rect layer_bounds = content_bounds;
  layer_bounds.Outset(ArcResizeLockShadowGenerator::GetMargins(spec));
  const gfx::Insets aperture_insets =
      ArcResizeLockShadowGenerator::GetNineboxApertureInsets(spec,
                                                             rounded_corners);
  if (aperture_insets.width() > layer_bounds.width() ||
      aperture_insets.height() > layer_bounds.height()) {
    return std::nullopt;
  }

  const ArcResizeLockShadowDetails& details =
      ArcResizeLockShadowDetails::Get(rounded_corners, spec);

  // The window covers everything inside of its rounded corners.
  gfx::Rect occlusion_rect(content_bounds.size());
  occlusion_rect.Inset(
      ui::decoration::GetInsetsForRoundedCorners(rounded_corners));

  return Details{
      .appearance =
          {
              .nine_patch_image = details.nine_patch_image,
              .aperture_insets = details.aperture_insets,
              .margins = details.margins,
          },
      .occlusion_rect = occlusion_rect,
  };
}

}  // namespace arc
