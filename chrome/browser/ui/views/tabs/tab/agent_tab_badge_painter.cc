// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab/agent_tab_badge_painter.h"

#include <cmath>
#include <optional>

#include "base/check.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_icon.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "components/tabs/public/tab_alert.h"
#include "third_party/skia/include/core/SkClipOp.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/gfx/scoped_canvas.h"

namespace {

tabs::TabAlert FallbackAlertForState(tabs::AgentIndicatorState state) {
  switch (state) {
    case tabs::AgentIndicatorState::kNeedsAttention:
      return tabs::TabAlert::kAgentNeedsAttention;
    case tabs::AgentIndicatorState::kDone:
      return tabs::TabAlert::kAgentDone;
    case tabs::AgentIndicatorState::kWorking:
    case tabs::AgentIndicatorState::kNone:
      return tabs::TabAlert::kAgentWorking;
  }
}

}  // namespace

gfx::ImageSkia RasterizeAgentTabBadgeIcon(
    const ui::ImageModel& agent_icon,
    tabs::AgentIndicatorState state,
    const ui::ColorProvider* color_provider) {
  if (!color_provider) {
    return gfx::ImageSkia();
  }

  ui::ImageModel icon_model;
  if (agent_icon.IsEmpty()) {
    icon_model = ui::ImageModel::FromVectorIcon(
        tabs::GetAlertIcon(FallbackAlertForState(state)), ui::kColorSysPrimary,
        kAgentTabBadgeIconSize);
  } else if (agent_icon.IsVectorIcon()) {
    // Re-tint and size vector icons (e.g., Agent::GetPlaceholderIcon())
    // directly at kAgentTabBadgeIconSize instead of downscaling a 24px raster.
    const ui::VectorIconModel vector_icon = agent_icon.GetVectorIcon();
    icon_model = ui::ImageModel::FromVectorIcon(
        *vector_icon.vector_icon(), ui::kColorSysPrimary,
        kAgentTabBadgeIconSize, vector_icon.badge_icon());
  } else {
    icon_model = agent_icon;
  }

  gfx::ImageSkia icon_skia = icon_model.Rasterize(color_provider);
  const gfx::Size target_size(kAgentTabBadgeIconSize, kAgentTabBadgeIconSize);
  if (!icon_skia.isNull() && icon_skia.size() != target_size) {
    icon_skia = gfx::ImageSkiaOperations::CreateResizedImage(
        icon_skia, skia::ImageOperations::RESIZE_BEST, target_size);
  }
  return icon_skia;
}

void PaintAgentTabBadgeWithContent(
    gfx::Canvas* canvas,
    const ui::ColorProvider* color_provider,
    const gfx::RectF& badge_rect,
    tabs::AgentIndicatorState state,
    bool mirror_dot_for_rtl,
    base::FunctionRef<void(gfx::Canvas*, const gfx::Rect&)> paint_content) {
  CHECK(canvas);
  if (!color_provider || state == tabs::AgentIndicatorState::kNone) {
    return;
  }

  const SkRRect badge_rrect = SkRRect::MakeRectXY(
      gfx::RectFToSkRect(badge_rect), kAgentTabBadgeCornerRadius,
      kAgentTabBadgeCornerRadius);

  // Determine the corner status dot before painting so its cutout halo can be
  // clipped cleanly out of the badge instead of overpainting an opaque color
  // onto the surrounding tab background.
  std::optional<ui::ColorId> dot_color_id;
  if (state == tabs::AgentIndicatorState::kNeedsAttention) {
    dot_color_id = kColorTabAlertAgentNeedsAttentionDot;
  } else if (state == tabs::AgentIndicatorState::kDone) {
    dot_color_id = kColorTabAlertAgentDoneDot;
  }
  const gfx::PointF dot_center(
      mirror_dot_for_rtl ? badge_rect.x() + 2.0f : badge_rect.right() - 2.0f,
      badge_rect.bottom() - 2.0f);

  {
    gfx::ScopedCanvas badge_scope(canvas);
    if (dot_color_id.has_value()) {
      SkPath halo_path = SkPath::Circle(dot_center.x(), dot_center.y(),
                                        kAgentTabBadgeDotHaloRadius);
      canvas->sk_canvas()->clipPath(halo_path, SkClipOp::kDifference,
                                    /*do_anti_alias=*/true);
    }

    // Paint soft-blue radial inner glow matching the agent tab indicator spec.
    const SkColor center_color =
        color_provider->GetColor(kColorTabAlertAgentBadgeCenter);
    const SkColor edge_color =
        color_provider->GetColor(kColorTabAlertAgentBadgeEdge);
    const SkColor mid_color =
        color_utils::AlphaBlend(edge_color, center_color, 0.45f);
    const SkColor4f gradient_colors[] = {
        SkColor4f::FromColor(center_color),
        SkColor4f::FromColor(center_color),
        SkColor4f::FromColor(mid_color),
        SkColor4f::FromColor(edge_color),
    };
    constexpr SkScalar gradient_pos[] = {0.0f, 0.52f, 0.82f, 1.0f};
    cc::PaintFlags bg_flags;
    bg_flags.setAntiAlias(true);
    bg_flags.setStyle(cc::PaintFlags::kFill_Style);
    bg_flags.setShader(cc::PaintShader::MakeRadialGradient(
        gfx::PointFToSkPoint(badge_rect.CenterPoint()),
        kAgentTabBadgeSize * 0.68f, gradient_colors, gradient_pos, 4,
        SkTileMode::kClamp));
    canvas->sk_canvas()->drawRRect(badge_rrect, bg_flags);

    // Subtle inner rim for crisp edge definition.
    {
      gfx::ScopedCanvas rim_scope(canvas);
      canvas->sk_canvas()->clipRRect(badge_rrect, /*do_anti_alias=*/true);
      cc::PaintFlags rim_flags;
      rim_flags.setAntiAlias(true);
      rim_flags.setStyle(cc::PaintFlags::kStroke_Style);
      rim_flags.setStrokeWidth(1.0f);
      rim_flags.setColor(SkColorSetA(edge_color, 0xD8));
      canvas->sk_canvas()->drawRRect(badge_rrect, rim_flags);
    }

    const int content_x = std::round(badge_rect.CenterPoint().x() -
                                     kAgentTabBadgeIconSize * 0.5f);
    const int content_y = std::round(badge_rect.CenterPoint().y() -
                                     kAgentTabBadgeIconSize * 0.5f);
    paint_content(canvas,
                  gfx::Rect(content_x, content_y, kAgentTabBadgeIconSize,
                            kAgentTabBadgeIconSize));
  }

  // Paint corner status dot for Needs Attention (orange) or Done (blue).
  if (dot_color_id.has_value()) {
    cc::PaintFlags dot_flags;
    dot_flags.setAntiAlias(true);
    dot_flags.setStyle(cc::PaintFlags::kFill_Style);
    dot_flags.setColor(color_provider->GetColor(*dot_color_id));
    canvas->DrawCircle(dot_center, kAgentTabBadgeDotRadius, dot_flags);
  }
}

void PaintAgentTabBadge(gfx::Canvas* canvas,
                        const ui::ColorProvider* color_provider,
                        const gfx::RectF& badge_rect,
                        const gfx::ImageSkia& icon_12x12,
                        tabs::AgentIndicatorState state,
                        bool mirror_dot_for_rtl) {
  PaintAgentTabBadgeWithContent(
      canvas, color_provider, badge_rect, state, mirror_dot_for_rtl,
      [&icon_12x12](gfx::Canvas* c, const gfx::Rect& content_rect) {
        if (!icon_12x12.isNull()) {
          c->DrawImageInt(icon_12x12, content_rect.x(), content_rect.y());
        }
      });
}
