// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_group_style.h"

#include <cmath>
#include <memory>
#include <numbers>
#include <optional>

#include "base/i18n/rtl.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/views/tabs/common/horizontal_tab_style_views.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "third_party/skia/include/core/SkTileMode.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/views/background.h"
#include "ui/views/controls/focus_ring.h"
#include "ui/views/view.h"

namespace {

constexpr int kHeaderHeight = 20;
constexpr int kFocusedHeaderHeight = 28;
constexpr int kCornerRadius = 6;
constexpr int kFocusedCornerRadius = 10;
constexpr int kFocusedInnerCornerRadius = 2;
constexpr int kVerticalCornerRadius = 8;
constexpr int kVerticalHeaderHorizontalInset = 8;
constexpr int kTabGroupOverlapAdjustment = 2;
constexpr int kFocusedHeadersGap = 2;
// Vertical insets are intentionally 0 so `TabGroupHeaderView`'s title label
// uses the full chip height without clipping tall glyphs; icons stay centered
// via the container's cross-axis alignment.
constexpr gfx::Insets kFocusedHeaderInsets = gfx::Insets::TLBR(0, 12, 0, 10);
constexpr gfx::Insets kFocusedUnfocusButtonInsets =
    gfx::Insets::TLBR(2, 10, 2, 10);

int GetHeaderCornerRadius(TabStripOrientation orientation,
                          bool in_focused_state) {
  if (orientation == TabStripOrientation::kVertical) {
    return kVerticalCornerRadius;
  }
  return in_focused_state ? kFocusedCornerRadius : kCornerRadius;
}

// Builds corner radii for one of the two adjacent elements in focus mode:
// the Unfocus button (`is_leading = true`) and the group header
// (`is_leading = false`). The inner corners face the adjacent element.
gfx::RoundedCornersF MakeAdjacentCornerRadii(TabStripOrientation orientation,
                                             float inner_radius,
                                             float outer_radius,
                                             bool is_leading) {
  if (orientation == TabStripOrientation::kVertical) {
    return is_leading ? gfx::RoundedCornersF(outer_radius, outer_radius,
                                             inner_radius, inner_radius)
                      : gfx::RoundedCornersF(inner_radius, inner_radius,
                                             outer_radius, outer_radius);
  }
  const bool inner_on_right = is_leading != base::i18n::IsRTL();
  return inner_on_right ? gfx::RoundedCornersF(outer_radius, inner_radius,
                                               inner_radius, outer_radius)
                        : gfx::RoundedCornersF(inner_radius, outer_radius,
                                               outer_radius, inner_radius);
}

float GetTrailingSeparatorOpacity(bool is_collapsed,
                                  bool is_dragging,
                                  int tab_count,
                                  const TabStyleViewDelegate* adjacent_tab) {
  if (!is_collapsed || is_dragging) {
    return 0.0f;
  }

  // Do not show separators if the tab strip is in a decluttered state.
  if (tab_count >= TabStyle::kTabStripDeclutterMinTabsForSeparatorHide) {
    return 0.0f;
  }

  // If the following tab belongs to another group, that group's header sits
  // between this collapsed header and `adjacent_tab`.
  if (adjacent_tab && adjacent_tab->GetGroup().has_value()) {
    adjacent_tab = nullptr;
  }

  // Do not show when the adjacent tab is displaying a visible shape.
  if (adjacent_tab &&
      HorizontalTabStyleViews::HasVisibleBackground(adjacent_tab)) {
    return 0.0f;
  }

  // The header has no hover animation of its own, so only the adjacent tab's
  // hover state is taken into account.
  return HorizontalTabStyleViews::GetHoverInterpolatedSeparatorOpacity(
      /*for_layout=*/false, adjacent_tab, /*hover_value=*/0.0f);
}

class AgentHeaderGradientBackground : public views::Background {
 public:
  AgentHeaderGradientBackground(ui::ColorId start_color_id,
                                ui::ColorId end_color_id,
                                const gfx::RoundedCornersF& radii)
      : start_color_id_(start_color_id),
        end_color_id_(end_color_id),
        radii_(radii) {}

  AgentHeaderGradientBackground(const AgentHeaderGradientBackground&) = delete;
  AgentHeaderGradientBackground& operator=(
      const AgentHeaderGradientBackground&) = delete;
  ~AgentHeaderGradientBackground() override = default;

  void Paint(gfx::Canvas* canvas, views::View* view) const override {
    const gfx::Rect local_bounds = view->GetLocalBounds();
    const ui::ColorProvider* color_provider = view->GetColorProvider();
    if (local_bounds.IsEmpty() || !color_provider) {
      return;
    }

    const SkColor start_color = color_provider->GetColor(start_color_id_);
    const SkColor end_color = color_provider->GetColor(end_color_id_);

    // Matches CSS `linear-gradient(155deg, start 14%, end 79%)` flowing from
    // leading-top to trailing-bottom (mirrored horizontally in RTL).
    constexpr float kAngleRadians = 155.0f * std::numbers::pi_v<float> / 180.0f;
    float dx = std::sin(kAngleRadians);
    const float dy = -std::cos(kAngleRadians);
    if (base::i18n::IsRTL()) {
      dx = -dx;
    }
    const gfx::RectF bounds(local_bounds);
    const float length =
        std::abs(bounds.width() * dx) + std::abs(bounds.height() * dy);
    const gfx::PointF center = bounds.CenterPoint();
    const SkPoint points[2] = {
        SkPoint::Make(center.x() - dx * length * 0.5f,
                      center.y() - dy * length * 0.5f),
        SkPoint::Make(center.x() + dx * length * 0.5f,
                      center.y() + dy * length * 0.5f),
    };
    const SkColor4f colors[2] = {
        SkColor4f::FromColor(start_color),
        SkColor4f::FromColor(end_color),
    };
    constexpr SkScalar kPositions[2] = {0.14f, 0.79f};

    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setStyle(cc::PaintFlags::kFill_Style);
    flags.setShader(cc::PaintShader::MakeLinearGradient(
        points, colors, kPositions, /*count=*/2, SkTileMode::kClamp));

    const SkPath path =
        SkPath::RRect(gfx::RoundedRectToSkRRect(local_bounds, radii_));
    canvas->DrawPath(path, flags);
  }

  void OnViewThemeChanged(views::View* view) override {
    if (const ui::ColorProvider* color_provider = view->GetColorProvider()) {
      set_color(color_utils::AlphaBlend(
          color_provider->GetColor(start_color_id_),
          color_provider->GetColor(end_color_id_), 0.5f));
    }
    view->SchedulePaint();
  }

  std::optional<gfx::RoundedCornersF> GetRoundedCornerRadii() const override {
    return radii_;
  }

 private:
  const ui::ColorId start_color_id_;
  const ui::ColorId end_color_id_;
  const gfx::RoundedCornersF radii_;
};

}  // namespace

// static
int TabGroupStyle::GetHeaderHeight(bool in_focused_state) {
  return in_focused_state ? kFocusedHeaderHeight : kHeaderHeight;
}

// static
gfx::Point TabGroupStyle::GetHeaderOffset(std::optional<int> header_height) {
  const int total_space =
      GetLayoutConstant(LayoutConstant::kTabStripHeight) -
      header_height.value_or(GetHeaderHeight(/*in_focused_state=*/false)) -
      GetLayoutConstant(LayoutConstant::kTabstripToolbarOverlap);
  return gfx::Point(GetLeadingGroupHeaderPadding(), total_space / 2);
}

// static
gfx::Insets TabGroupStyle::GetHeaderInsets(TabStripOrientation orientation,
                                           bool in_focused_state) {
  if (orientation == TabStripOrientation::kVertical) {
    return gfx::Insets::VH(0, kVerticalHeaderHorizontalInset);
  }
  return in_focused_state ? kFocusedHeaderInsets
                          : gfx::Insets::VH(0, kCornerRadius);
}

// static
gfx::RoundedCornersF TabGroupStyle::GetHeaderCornerRadii(
    TabStripOrientation orientation,
    float focus_progress) {
  const float resting_radius =
      GetHeaderCornerRadius(orientation, /*in_focused_state=*/false);
  const float inner_radius = gfx::Tween::FloatValueBetween(
      focus_progress, resting_radius, kFocusedInnerCornerRadius);
  const float outer_radius = gfx::Tween::FloatValueBetween(
      focus_progress, resting_radius,
      GetHeaderCornerRadius(orientation, /*in_focused_state=*/true));
  return MakeAdjacentCornerRadii(orientation, inner_radius, outer_radius,
                                 /*is_leading=*/false);
}

// static
ui::ImageModel TabGroupStyle::ResolveAgentHeaderIcon(
    const ui::ImageModel& agent_icon,
    SkColor foreground_color,
    int icon_size,
    const ui::ColorProvider* color_provider) {
  if (agent_icon.IsVectorIcon()) {
    const ui::VectorIconModel vector_icon = agent_icon.GetVectorIcon();
    return ui::ImageModel::FromVectorIcon(*vector_icon.vector_icon(),
                                          foreground_color, icon_size,
                                          vector_icon.badge_icon());
  }
  const U8CPU alpha = SkColorGetA(foreground_color);
  if (alpha < SK_AlphaOPAQUE && color_provider && !agent_icon.IsEmpty()) {
    return ui::ImageModel::FromImageSkia(
        gfx::ImageSkiaOperations::CreateTransparentImage(
            agent_icon.Rasterize(color_provider), alpha / 255.0));
  }
  return agent_icon;
}

// static
std::unique_ptr<views::Background> TabGroupStyle::CreateAgentHeaderBackground(
    ui::ColorId start_color_id,
    ui::ColorId end_color_id,
    const gfx::RoundedCornersF& radii) {
  return std::make_unique<AgentHeaderGradientBackground>(start_color_id,
                                                         end_color_id, radii);
}

// static
int TabGroupStyle::GetUnfocusButtonHeight() {
  return kFocusedHeaderHeight;
}

// static
gfx::Insets TabGroupStyle::GetUnfocusButtonInsets(
    TabStripOrientation orientation) {
  return orientation == TabStripOrientation::kHorizontal
             ? kFocusedUnfocusButtonInsets
             : gfx::Insets::VH(0, kVerticalHeaderHorizontalInset);
}

// static
gfx::RoundedCornersF TabGroupStyle::GetUnfocusButtonCornerRadii(
    TabStripOrientation orientation,
    float focus_progress) {
  const float resting_radius =
      GetHeaderCornerRadius(orientation, /*in_focused_state=*/false);
  const float inner_radius = gfx::Tween::FloatValueBetween(
      focus_progress, resting_radius, kFocusedInnerCornerRadius);
  const float outer_radius =
      GetHeaderCornerRadius(orientation, /*in_focused_state=*/true);
  return MakeAdjacentCornerRadii(orientation, inner_radius, outer_radius,
                                 /*is_leading=*/true);
}

// static
int TabGroupStyle::GetOverlapAdjustment() {
  return kTabGroupOverlapAdjustment;
}

// static
int TabGroupStyle::GetPaddingBetweenCollapsedHeaders() {
  return TabStyle::Get()->GetTabOverlap() - 2 * GetOverlapAdjustment();
}

// static
int TabGroupStyle::GetLeadingGroupHeaderPadding() {
  return TabStyle::Get()->GetTabOverlap() - GetOverlapAdjustment();
}

// static
int TabGroupStyle::GetTrailingGroupHeaderPadding() {
  return GetLeadingGroupHeaderPadding();
}

// static
int TabGroupStyle::GetHeaderHorizontalHitMargin() {
  return TabStyle::Get()->GetTabOverlap() / 2 - GetOverlapAdjustment();
}

// static
int TabGroupStyle::GetFocusedHeadersGap() {
  return kFocusedHeadersGap;
}

// static
gfx::Rect TabGroupStyle::GetHorizontalHeaderHitBounds(const views::View& view,
                                                      bool is_frame_condensed,
                                                      int leading_margin,
                                                      int trailing_margin) {
  if (view.size().IsEmpty() || !view.parent()) {
    return gfx::Rect();
  }
  const int top_in_parent =
      is_frame_condensed ? 0
                         : GetLayoutConstant(LayoutConstant::kTabStripPadding);
  const int height = view.parent()->height() - top_in_parent;
  if (height <= 0) {
    return gfx::Rect();
  }
  const bool is_rtl = base::i18n::IsRTL();
  const int left_margin = is_rtl ? trailing_margin : leading_margin;
  const int right_margin = is_rtl ? leading_margin : trailing_margin;
  return gfx::Rect(-left_margin, top_in_parent - view.y(),
                   view.width() + left_margin + right_margin, height);
}

// static
int TabGroupStyle::GetUnderlineStrokeThickness() {
  return views::FocusRing::kDefaultHaloThickness;
}

// static
int TabGroupStyle::GetUnderlineStrokeInset() {
  return TabStyle::Get()->GetTabOverlap() - GetOverlapAdjustment() +
         GetUnderlineStrokeThickness();
}

// static
TabStyle::SeparatorOpacities TabGroupStyle::GetSeparatorOpacities(
    bool is_collapsed,
    bool is_dragging,
    int tab_count,
    const TabStyleViewDelegate* adjacent_tab) {
  const float trailing_opacity = GetTrailingSeparatorOpacity(
      is_collapsed, is_dragging, tab_count, adjacent_tab);

  // Return the opacities in physical order, rather than logical.
  if (base::i18n::IsRTL()) {
    return {trailing_opacity, 0.0f};
  }
  return {0.0f, trailing_opacity};
}
