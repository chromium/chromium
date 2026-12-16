// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_agent_activity_painter.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/callback.h"
#include "base/time/time.h"
#include "cc/paint/paint_canvas.h"
#include "cc/paint/paint_filter.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_style.h"
#include "chrome/browser/ui/views/tabs/common/tab_agent_activity_shader.h"
#include "chrome/browser/ui/views/tabs/shared/tab_strip_types.h"
#include "chrome/browser/ui/views/tabs/tab_style_views.h"
#include "content/public/browser/gpu_data_manager.h"
#include "third_party/skia/include/core/SkClipOp.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkM44.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "third_party/skia/include/core/SkRefCnt.h"
#include "third_party/skia/include/core/SkTileMode.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/compositor.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/tween.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/favicon_size.h"
#include "ui/gfx/geometry/insets_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/views/view.h"
#include "ui/views/view_observer.h"
#include "ui/views/widget/widget.h"

namespace {

constexpr base::TimeDelta kFadeDuration = base::Milliseconds(200);
constexpr double kMaxElapsedSeconds = 3600.0;

SkV4 ColorToVec4(SkColor color) {
  return SkV4{SkColorGetR(color) / 255.0f, SkColorGetG(color) / 255.0f,
              SkColorGetB(color) / 255.0f, 1.0f};
}

SkColor MixColor(SkColor a, SkColor b, double t) {
  return gfx::Tween::ColorValueBetween(t, a, b);
}

bool IsNeutralGrey(SkColor color) {
  const int r = SkColorGetR(color);
  const int g = SkColorGetG(color);
  const int b = SkColorGetB(color);
  // Cool neutral tokens under kChromeDarkNeutrals26 (e.g. #42444D, #DADBE5)
  // have an RGB spread of up to 11, while the lowest chromatic theme hover
  // token has a spread of 14.
  return std::max({r, g, b}) - std::min({r, g, b}) < 12;
}

SkColor GetPreferredColor(const ui::ColorProvider* color_provider,
                          ui::ColorId preferred,
                          ui::ColorId fallback) {
  const SkColor color = color_provider->GetColor(preferred);
  return color != gfx::kPlaceholderColor ? color
                                         : color_provider->GetColor(fallback);
}

struct HorizontalAgentActivityGeometry {
  float tab_width = 0.0f;
  float extension = 0.0f;
  float top_padding = 0.0f;
  float paint_bottom = 0.0f;
  float pill_height = 0.0f;
  float separator_overlap = 0.0f;
  float radius = 0.0f;
  bool is_left_split = false;
  bool is_right_split = false;
  bool active = false;
  bool is_closing = false;
};

TabAgentActivityPaintParams BuildVerticalPaintParams(
    const TabStyleViews& tab_styling) {
  const TabStyleViewDelegate* delegate = tab_styling.delegate();
  const views::View* view = delegate->GetView();
  TabAgentActivityPaintParams params;
  if (delegate->IsPinned() && delegate->IsSplit()) {
    params.paint_bounds = gfx::RectF(view->GetContentsBounds());
    params.shape_rect = params.paint_bounds;
    params.shape_radii = gfx::RoundedCornersF(std::max(
        0.0f, static_cast<float>(
                  GetLayoutConstant(LayoutConstant::kVerticalTabCornerRadius)) -
                  view->GetInsets().top() * 0.5f));
  } else {
    params.paint_bounds = gfx::RectF(view->GetLocalBounds());
    params.shape_rect = params.paint_bounds;
    const float corner_radius = static_cast<float>(
        GetLayoutConstant(LayoutConstant::kVerticalTabCornerRadius) +
        (delegate->IsSplit() ? view->GetInsets().height() : 0));
    params.shape_radii = gfx::RoundedCornersF(corner_radius);
  }
  params.mode = TabAgentActivityPaintParams::RenderMode::kInnerRim;
  return params;
}

TabAgentActivityPaintParams BuildPinnedPillPaintParams(
    const HorizontalAgentActivityGeometry& geom) {
  const float left = geom.extension;
  const float right = geom.tab_width - geom.extension;
  const float paint_left =
      geom.is_right_split ? (geom.extension - geom.separator_overlap * 0.5f)
                          : std::max(0.0f, left - geom.separator_overlap);
  const float paint_right =
      geom.is_left_split
          ? (geom.tab_width - geom.extension + geom.separator_overlap * 0.5f)
          : std::min(geom.tab_width, right + geom.separator_overlap);
  return {
      .paint_bounds =
          gfx::RectF(paint_left, 0.0f, std::max(0.0f, paint_right - paint_left),
                     geom.paint_bottom),
      .shape_rect =
          gfx::RectF(left, geom.top_padding, std::max(0.0f, right - left),
                     std::max(0.0f, geom.pill_height)),
      .shape_radii = gfx::RoundedCornersF(geom.radius),
      .mode = TabAgentActivityPaintParams::RenderMode::kOuterGlow,
      .fade_left_edge = true,
      .fade_right_edge = true,
  };
}

TabAgentActivityPaintParams BuildStandardHorizontalPaintParams(
    const HorizontalAgentActivityGeometry& geom) {
  float left = geom.extension;
  float right = geom.tab_width - geom.extension;
  const bool limited_tab_space =
      !geom.active && !geom.is_closing && (right - left) < gfx::kFaviconSize;
  if (limited_tab_space || geom.is_right_split) {
    left -= geom.separator_overlap * 0.5f;
  }
  if (limited_tab_space || geom.is_left_split) {
    right += geom.separator_overlap * 0.5f;
  }

  // Hard-clip split seams and touching narrow tabs at the pill boundary; clamp
  // other horizontal bounds to `separator_overlap` (6 DIP) outside `shape_rect`
  // so glow fades to zero at the neighbor's pill edge.
  const bool clip_left_seam = geom.is_right_split || limited_tab_space;
  const bool clip_right_seam = geom.is_left_split || limited_tab_space;
  const float paint_left =
      clip_left_seam ? left : std::max(0.0f, left - geom.separator_overlap);
  const float paint_right =
      clip_right_seam
          ? right
          : std::min(geom.tab_width, right + geom.separator_overlap);

  // Overhang clipped edges past `paint_bounds` to avoid AA vertical seams.
  constexpr float kSeamOverhangDip = 2.0f;
  const float shape_left = clip_left_seam ? (left - kSeamOverhangDip) : left;
  const float shape_right =
      clip_right_seam ? (right + kSeamOverhangDip) : right;
  const float shape_height =
      std::max(0.0f, geom.active ? (geom.paint_bottom - geom.top_padding)
                                 : geom.pill_height);
  const float tl_radius = geom.is_right_split ? 0.0f : geom.radius;
  const float tr_radius = geom.is_left_split ? 0.0f : geom.radius;

  return {
      .paint_bounds =
          gfx::RectF(paint_left, 0.0f, std::max(0.0f, paint_right - paint_left),
                     geom.paint_bottom),
      .shape_rect =
          gfx::RectF(shape_left, geom.top_padding,
                     std::max(0.0f, shape_right - shape_left), shape_height),
      .shape_radii =
          geom.active ? gfx::RoundedCornersF(tl_radius, tr_radius, 0.0f, 0.0f)
                      : gfx::RoundedCornersF(tl_radius, tr_radius, tr_radius,
                                             tl_radius),
      .mode = TabAgentActivityPaintParams::RenderMode::kOuterGlow,
      .fade_left_edge = !clip_left_seam,
      .fade_right_edge = !clip_right_seam,
  };
}

}  // namespace

TabAgentActivityPainter::TabAgentActivityPainter(
    views::View* host_view,
    base::RepeatingClosure on_fade_out_complete)
    : host_view_(CHECK_DEREF(host_view)),
      on_fade_out_complete_(std::move(on_fade_out_complete)) {
  // Ambient agent activity effects remain visible for the full task lifetime.
  set_check_active_duration(false);

  content::GpuDataManager* gpu_data_manager =
      content::GpuDataManager::GetInstance();
  has_hardware_acceleration_ =
      gpu_data_manager->IsGpuRasterizationForUIEnabled();
  gpu_data_manager_observation_.Observe(gpu_data_manager);
  host_view_observation_.Observe(&host_view_.get());
  palette_ = ResolvePalette(host_view_->GetColorProvider());
}

TabAgentActivityPainter::~TabAgentActivityPainter() = default;

void TabAgentActivityPainter::SetState(tabs::AgentActivityState state) {
  if (target_state_ == state) {
    return;
  }

  const bool was_showing = IsShowing();
  target_state_ = state;
  if (state != tabs::AgentActivityState::kNone) {
    rendered_state_ = state;
  }

  if (gfx::Animation::PrefersReducedMotion() || !IsHostVisible()) {
    if (state == tabs::AgentActivityState::kNone) {
      FinalizeFadeOut(/*notify=*/was_showing);
      return;
    }
    SnapOpacity(1.0f);
    StopObservingCompositor();
    host_view_->SchedulePaint();
    return;
  }

  if (state == tabs::AgentActivityState::kNone && opacity_ <= 0.0f) {
    FinalizeFadeOut(/*notify=*/was_showing);
    return;
  }

  fade_start_opacity_ = opacity_;
  fade_start_time_ = base::TimeTicks();

  if (NeedsAnimation(IsHostVisible())) {
    StartObservingCompositor();
    if (!compositor_observation_.IsObserving()) {
      if (state == tabs::AgentActivityState::kNone) {
        FinalizeFadeOut(/*notify=*/was_showing);
        return;
      }
      SnapOpacity(1.0f);
    }
  } else {
    StopObservingCompositor();
  }
  host_view_->SchedulePaint();
}

void TabAgentActivityPainter::StopImmediately() {
  target_state_ = tabs::AgentActivityState::kNone;
  rendered_state_ = tabs::AgentActivityState::kNone;
  SnapOpacity(0.0f);
  animation_start_time_ = base::TimeTicks();
  elapsed_seconds_ = 0.0f;
  StopObservingCompositor();
}

bool TabAgentActivityPainter::IsShowing() const {
  return rendered_state_ != tabs::AgentActivityState::kNone &&
         (target_state_ != tabs::AgentActivityState::kNone || opacity_ > 0.0f);
}

// static
TabAgentActivityPalette TabAgentActivityPainter::ResolvePalette(
    const ui::ColorProvider* color_provider) {
  if (!color_provider) {
    return TabAgentActivityPalette{};
  }

  const SkColor header =
      GetPreferredColor(color_provider, kColorTabBackgroundInactiveFrameActive,
                        ui::kColorSysHeader);
  const SkColor hover = GetPreferredColor(
      color_provider, kColorTabBackgroundInactiveHoverFrameActive,
      ui::kColorSysStateHeaderHover);
  if (header == gfx::kPlaceholderColor || hover == gfx::kPlaceholderColor) {
    return TabAgentActivityPalette{};
  }

  const bool is_dark = color_utils::IsDark(header);
  SkColor primary = color_provider->GetColor(ui::kColorSysPrimary);
  if (primary == gfx::kPlaceholderColor) {
    primary = hover;
  }
  SkColor header_container =
      color_provider->GetColor(ui::kColorSysHeaderContainer);
  if (header_container == gfx::kPlaceholderColor) {
    header_container = hover;
  }

  const SkColor neutral_hover = color_provider->GetColor(
      is_dark ? ui::kColorRefNeutral30 : ui::kColorRefNeutral80);
  const SkColor neutral_header = color_provider->GetColor(
      is_dark ? ui::kColorRefNeutral12 : ui::kColorRefNeutral90);
  const bool matches_neutral_tokens =
      neutral_hover != gfx::kPlaceholderColor &&
      neutral_header != gfx::kPlaceholderColor && hover == neutral_hover &&
      header == neutral_header;
  const bool is_grey =
      matches_neutral_tokens || (IsNeutralGrey(hover) && IsNeutralGrey(header));

  TabAgentActivityPalette palette;
  palette.is_dark = is_dark;

  if (is_dark) {
    palette.accent =
        ColorToVec4(is_grey ? hover : MixColor(hover, primary, 0.05));
    palette.comp = ColorToVec4(is_grey ? MixColor(hover, SK_ColorWHITE, 0.18)
                                       : MixColor(hover, primary, 0.27));
    palette.end = ColorToVec4(is_grey ? MixColor(hover, SK_ColorWHITE, 0.29)
                                      : MixColor(hover, primary, 0.40));
    palette.rim = ColorToVec4(is_grey ? MixColor(hover, SK_ColorWHITE, 0.38)
                                      : MixColor(hover, primary, 0.51));
    return palette;
  }

  constexpr SkColor kLightGreyRim = SkColorSetRGB(107, 107, 107);
  palette.accent = ColorToVec4(is_grey ? MixColor(hover, kLightGreyRim, 0.08)
                                       : MixColor(hover, primary, 0.09));
  palette.comp = ColorToVec4(is_grey ? MixColor(hover, kLightGreyRim, 0.07)
                                     : MixColor(hover, primary, 0.06));
  palette.end = ColorToVec4(is_grey ? MixColor(hover, SK_ColorWHITE, 0.18)
                                    : MixColor(hover, header_container, 0.23));
  palette.rim = ColorToVec4(is_grey ? MixColor(hover, kLightGreyRim, 0.38)
                                    : MixColor(hover, primary, 0.36));
  return palette;
}

// static
TabAgentActivityPaintParams TabAgentActivityPainter::BuildPaintParams(
    const TabStyleViews& tab_styling,
    TabStripOrientation orientation) {
  if (orientation == TabStripOrientation::kVertical) {
    return BuildVerticalPaintParams(tab_styling);
  }

  const TabStyle* style = tab_styling.tab_style();
  const TabStyleViewDelegate* delegate = tab_styling.delegate();
  const views::View* view = delegate->GetView();
  const float tab_width = static_cast<float>(view->width());
  const float top_padding =
      static_cast<float>(GetLayoutConstant(LayoutConstant::kTabStripPadding));
  const float toolbar_overlap = static_cast<float>(
      GetLayoutConstant(LayoutConstant::kTabstripToolbarOverlap));
  const float ideal_radius = static_cast<float>(style->GetTopCornerRadius());
  bool is_left_split = delegate->IsSplit() && delegate->IsLeftSplitTab();
  bool is_right_split = delegate->IsSplit() && delegate->IsRightSplitTab();
  if (is_left_split && is_right_split) {
    // Guard transient single-child SplitTabView teardown frames.
    is_left_split = false;
    is_right_split = false;
  }

  const HorizontalAgentActivityGeometry geom = {
      .tab_width = tab_width,
      .extension = static_cast<float>(style->GetBottomCornerRadius()),
      .top_padding = top_padding,
      .paint_bottom =
          std::max(0.0f, static_cast<float>(view->height()) - toolbar_overlap),
      .pill_height =
          static_cast<float>(GetLayoutConstant(LayoutConstant::kTabHeight)) -
          top_padding - toolbar_overlap,
      .separator_overlap =
          static_cast<float>(style->GetSeparatorMargins().width() +
                             style->GetSeparatorSize().width()),
      .radius = std::clamp((tab_width - 2.0f * ideal_radius) / 3.0f, 0.0f,
                           ideal_radius),
      .is_left_split = is_left_split,
      .is_right_split = is_right_split,
      .active = delegate->IsActive(),
      .is_closing = delegate->IsClosing(),
  };

  if (delegate->IsPinned() && !delegate->IsActive() &&
      tabs::IsNewHorizontalPinnedTabStylingEnabled()) {
    return BuildPinnedPillPaintParams(geom);
  }
  return BuildStandardHorizontalPaintParams(geom);
}

void TabAgentActivityPainter::Paint(
    gfx::Canvas* canvas,
    const TabAgentActivityPaintParams& params) const {
  if (!IsShowing() || opacity_ <= 0.0f || params.paint_bounds.IsEmpty() ||
      params.shape_rect.IsEmpty()) {
    return;
  }

  if (has_hardware_acceleration_) {
    const bool static_pose = gfx::Animation::PrefersReducedMotion();
    if (sk_sp<cc::PaintShader> shader = BuildTabAgentActivityShader(
            rendered_state_, params, palette_,
            static_pose ? 0.0f : elapsed_seconds_, opacity_, static_pose,
            canvas->image_scale())) {
      cc::PaintFlags flags;
      flags.setAntiAlias(true);
      flags.setShader(std::move(shader));
      canvas->DrawRect(params.paint_bounds, flags);
      return;
    }
  }

  PaintFallback(canvas, params);
}

void TabAgentActivityPainter::OnAnimationStep(base::TimeTicks timestamp) {
  const float target_opacity =
      target_state_ == tabs::AgentActivityState::kNone ? 0.0f : 1.0f;

  if (gfx::Animation::PrefersReducedMotion()) {
    if (target_state_ == tabs::AgentActivityState::kNone) {
      FinalizeFadeOut(/*notify=*/IsShowing());
      return;
    }
    SnapOpacity(1.0f);
    StopObservingCompositor();
    host_view_->SchedulePaint();
    return;
  }

  if (animation_start_time_.is_null()) {
    animation_start_time_ = timestamp;
  }

  const double raw_elapsed =
      std::max(0.0, (timestamp - animation_start_time_).InSecondsF());
  elapsed_seconds_ =
      static_cast<float>(std::fmod(raw_elapsed, kMaxElapsedSeconds));

  if (opacity_ != target_opacity) {
    if (fade_start_time_.is_null()) {
      fade_start_time_ = timestamp;
    }
    const double progress =
        std::clamp((timestamp - fade_start_time_) / kFadeDuration, 0.0, 1.0);
    opacity_ = static_cast<float>(gfx::Tween::DoubleValueBetween(
        progress, fade_start_opacity_, target_opacity));
    if (progress >= 1.0) {
      SnapOpacity(target_opacity);
    }
  }

  if (target_state_ == tabs::AgentActivityState::kNone && opacity_ <= 0.0f) {
    FinalizeFadeOut(/*notify=*/true);
    return;
  }
  if (!NeedsAnimation(IsHostVisible())) {
    StopObservingCompositor();
  }

  host_view_->SchedulePaint();
}

void TabAgentActivityPainter::OnCompositingShuttingDown(
    ui::Compositor* compositor) {
  CHECK(compositor_observation_.IsObservingSource(compositor));
  StopObservingCompositor();
  if (target_state_ == tabs::AgentActivityState::kNone && IsShowing()) {
    FinalizeFadeOut(/*notify=*/true);
  }
}

void TabAgentActivityPainter::OnGpuInfoUpdate() {
  content::GpuDataManager* gpu_data_manager =
      content::GpuDataManager::GetInstance();
  const bool hardware_accelerated =
      gpu_data_manager->IsGpuRasterizationForUIEnabled();
  if (has_hardware_acceleration_ == hardware_accelerated) {
    return;
  }
  has_hardware_acceleration_ = hardware_accelerated;
  SyncAnimationState();
}

void TabAgentActivityPainter::OnViewAddedToWidget(views::View* observed_view) {
  palette_ = ResolvePalette(host_view_->GetColorProvider());
  SyncAnimationState();
}

void TabAgentActivityPainter::OnViewRemovedFromWidget(
    views::View* observed_view) {
  StopObservingCompositor();
  if (target_state_ == tabs::AgentActivityState::kNone && IsShowing()) {
    FinalizeFadeOut(/*notify=*/true);
  }
}

void TabAgentActivityPainter::OnViewVisibilityChanged(
    views::View* observed_view,
    views::View* starting_view,
    bool visible) {
  // When `starting_view` is null, the widget's visibility is changing and
  // `Widget::IsVisible()` may not reflect `visible` yet.
  const bool host_visible =
      starting_view ? IsHostVisible() : (visible && host_view_->IsDrawn());
  SyncAnimationStateForVisibility(host_visible);
}

void TabAgentActivityPainter::OnViewThemeChanged(views::View* observed_view) {
  palette_ = ResolvePalette(host_view_->GetColorProvider());
  SyncAnimationState();
}

void TabAgentActivityPainter::OnViewIsDeleting(views::View* observed_view) {
  StopObservingCompositor();
  host_view_observation_.Reset();
}

void TabAgentActivityPainter::SetHardwareAccelerationForTesting(bool enabled) {
  if (has_hardware_acceleration_ == enabled) {
    return;
  }
  has_hardware_acceleration_ = enabled;
  SyncAnimationState();
}

bool TabAgentActivityPainter::IsHostVisible() const {
  views::Widget* widget = host_view_->GetWidget();
  return widget && widget->IsVisible() && host_view_->IsDrawn();
}

bool TabAgentActivityPainter::NeedsAnimation(bool host_visible) const {
  if (gfx::Animation::PrefersReducedMotion() || !host_visible) {
    return false;
  }
  const float target_opacity =
      target_state_ == tabs::AgentActivityState::kNone ? 0.0f : 1.0f;
  if (opacity_ != target_opacity) {
    return true;
  }
  // Software fallback renders a static blurred stroke with no time-varying
  // motion, so stop ticking once the fade settles.
  return has_hardware_acceleration_ &&
         target_state_ != tabs::AgentActivityState::kNone;
}

void TabAgentActivityPainter::SyncAnimationState() {
  SyncAnimationStateForVisibility(IsHostVisible());
}

void TabAgentActivityPainter::SyncAnimationStateForVisibility(
    bool host_visible) {
  if (!host_visible) {
    StopObservingCompositor();
    if (target_state_ == tabs::AgentActivityState::kNone && IsShowing()) {
      FinalizeFadeOut(/*notify=*/true);
    }
    return;
  }

  if (gfx::Animation::PrefersReducedMotion()) {
    if (target_state_ == tabs::AgentActivityState::kNone) {
      if (IsShowing()) {
        FinalizeFadeOut(/*notify=*/true);
      }
      return;
    }
    SnapOpacity(1.0f);
    StopObservingCompositor();
    host_view_->SchedulePaint();
    return;
  }

  if (NeedsAnimation(host_visible)) {
    const float target_opacity =
        target_state_ == tabs::AgentActivityState::kNone ? 0.0f : 1.0f;
    if (opacity_ != target_opacity && !compositor_observation_.IsObserving()) {
      fade_start_opacity_ = opacity_;
      fade_start_time_ = base::TimeTicks();
    }
    StartObservingCompositor();
    if (!compositor_observation_.IsObserving()) {
      if (target_state_ == tabs::AgentActivityState::kNone) {
        FinalizeFadeOut(/*notify=*/IsShowing());
        return;
      }
      SnapOpacity(1.0f);
    }
    host_view_->SchedulePaint();
    return;
  }

  StopObservingCompositor();
  if (IsShowing()) {
    host_view_->SchedulePaint();
  }
}

void TabAgentActivityPainter::SnapOpacity(float opacity) {
  opacity_ = opacity;
  fade_start_opacity_ = opacity;
  fade_start_time_ = base::TimeTicks();
}

void TabAgentActivityPainter::FinalizeFadeOut(bool notify) {
  SnapOpacity(0.0f);
  rendered_state_ = tabs::AgentActivityState::kNone;
  animation_start_time_ = base::TimeTicks();
  elapsed_seconds_ = 0.0f;
  StopObservingCompositor();
  // Schedule paint before notifying the host so callbacks that destroy `this`
  // cannot cause a use-after-free.
  host_view_->SchedulePaint();
  if (notify && on_fade_out_complete_) {
    on_fade_out_complete_.Run();
  }
}

void TabAgentActivityPainter::StartObservingCompositor() {
  views::Widget* widget = host_view_->GetWidget();
  ui::Compositor* compositor = widget ? widget->GetCompositor() : nullptr;
  if (!compositor) {
    StopObservingCompositor();
    return;
  }
  if (compositor_observation_.IsObservingSource(compositor)) {
    return;
  }
  compositor_observation_.Reset();
  compositor_observation_.Observe(compositor);
}

void TabAgentActivityPainter::StopObservingCompositor() {
  compositor_observation_.Reset();
}

void TabAgentActivityPainter::PaintFallback(
    gfx::Canvas* canvas,
    const TabAgentActivityPaintParams& params) const {
  gfx::ScopedCanvas scoped_canvas(canvas);
  gfx::RectF clip_bounds = params.paint_bounds;
  if (params.mode == TabAgentActivityPaintParams::RenderMode::kOuterGlow) {
    // Keep software outer glow clear of the 1 DIP top window bevel.
    clip_bounds.Inset(gfx::InsetsF::TLBR(1.0f, 0.0f, 0.0f, 0.0f));
  }
  canvas->ClipRect(clip_bounds);

  const SkVector radii[4] = {
      {params.shape_radii.upper_left(), params.shape_radii.upper_left()},
      {params.shape_radii.upper_right(), params.shape_radii.upper_right()},
      {params.shape_radii.lower_right(), params.shape_radii.lower_right()},
      {params.shape_radii.lower_left(), params.shape_radii.lower_left()},
  };
  SkRRect rrect;
  rrect.setRectRadii(gfx::RectFToSkRect(params.shape_rect), radii);

  const SkV4& stroke_vec = palette_.is_dark ? palette_.rim : palette_.accent;
  const float alpha_scale =
      rendered_state_ == tabs::AgentActivityState::kPaused ? 0.68f : 0.95f;
  const SkColor4f glow_color{std::clamp(stroke_vec.x, 0.0f, 1.0f),
                             std::clamp(stroke_vec.y, 0.0f, 1.0f),
                             std::clamp(stroke_vec.z, 0.0f, 1.0f),
                             std::clamp(opacity_ * alpha_scale, 0.0f, 1.0f)};

  cc::PaintFlags flags;
  flags.setAntiAlias(true);
  flags.setStyle(cc::PaintFlags::kStroke_Style);
  flags.setStrokeWidth(
      params.mode == TabAgentActivityPaintParams::RenderMode::kInnerRim ? 2.0f
                                                                        : 3.0f);
  flags.setColor(glow_color);
  flags.setImageFilter(
      sk_make_sp<cc::BlurPaintFilter>(3.0f, 3.0f, SkTileMode::kDecal, nullptr));

  if (params.mode == TabAgentActivityPaintParams::RenderMode::kOuterGlow) {
    canvas->sk_canvas()->clipRRect(rrect, SkClipOp::kDifference,
                                   /*do_anti_alias=*/true);
  } else {
    canvas->sk_canvas()->clipRRect(rrect, SkClipOp::kIntersect,
                                   /*do_anti_alias=*/true);
  }

  if (rendered_state_ == tabs::AgentActivityState::kViewing) {
    const float left_inset = std::min(params.shape_radii.lower_left(),
                                      params.shape_rect.width() * 0.25f);
    const float right_inset = std::min(params.shape_radii.lower_right(),
                                       params.shape_rect.width() * 0.25f);
    flags.setStrokeCap(cc::PaintFlags::kRound_Cap);
    canvas->sk_canvas()->drawLine(params.shape_rect.x() + left_inset,
                                  params.shape_rect.bottom(),
                                  params.shape_rect.right() - right_inset,
                                  params.shape_rect.bottom(), flags);
    return;
  }

  canvas->sk_canvas()->drawRRect(rrect, flags);
}
