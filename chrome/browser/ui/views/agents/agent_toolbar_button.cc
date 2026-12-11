// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_window_controller.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"
#include "chrome/grit/generated_resources.h"
#include "skia/ext/image_operations.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/linear_animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

namespace agents {

namespace {

std::u16string FormatButtonLabel(const std::u16string& title,
                                 Agent::Status status) {
  switch (status) {
    case Agent::Status::kIdle:
      return title;
    case Agent::Status::kOngoing:
      return l10n_util::GetStringFUTF16(IDS_AGENTS_TOOLBAR_BUTTON_WORKING,
                                        title);
    case Agent::Status::kUnseenCompleted:
      return l10n_util::GetStringFUTF16(IDS_AGENTS_TOOLBAR_BUTTON_COMPLETED,
                                        title);
    case Agent::Status::kNeedsHumanInput:
      return l10n_util::GetStringFUTF16(IDS_AGENTS_TOOLBAR_BUTTON_NEEDS_INPUT,
                                        title);
  }
}

void PaintOngoingLeadingDot(gfx::Canvas* canvas,
                            const ui::ColorProvider& color_provider,
                            const gfx::PointF& center,
                            float radius,
                            float arc_end_degrees,
                            SkColor primary_color) {
  static constexpr float kOngoingDotGapDegrees = 22.0f;
  static constexpr float kOngoingDotRadius = 2.2f;
  static constexpr float kOngoingDotHaloPadding = 1.2f;

  const float dot_angle_rad = (arc_end_degrees + kOngoingDotGapDegrees) *
                              (std::numbers::pi_v<float> / 180.0f);
  const gfx::PointF dot_center(center.x() + radius * std::cos(dot_angle_rad),
                               center.y() + radius * std::sin(dot_angle_rad));

  cc::PaintFlags dot_halo_flags;
  dot_halo_flags.setAntiAlias(true);
  dot_halo_flags.setStyle(cc::PaintFlags::kFill_Style);
  dot_halo_flags.setColor(color_provider.GetColor(kColorToolbar));
  canvas->DrawCircle(dot_center, kOngoingDotRadius + kOngoingDotHaloPadding,
                     dot_halo_flags);

  cc::PaintFlags dot_flags;
  dot_flags.setAntiAlias(true);
  dot_flags.setStyle(cc::PaintFlags::kFill_Style);
  dot_flags.setColor(primary_color);
  canvas->DrawCircle(dot_center, kOngoingDotRadius, dot_flags);
}

void PaintCornerBadgeGlyph(gfx::Canvas* canvas,
                           const gfx::PointF& center,
                           bool is_completed,
                           SkColor glyph_color) {
  cc::PaintFlags glyph_flags;
  glyph_flags.setAntiAlias(true);
  glyph_flags.setColor(glyph_color);
  glyph_flags.setStrokeCap(cc::PaintFlags::kRound_Cap);
  glyph_flags.setStrokeJoin(cc::PaintFlags::kRound_Join);
  glyph_flags.setStyle(cc::PaintFlags::kStroke_Style);
  glyph_flags.setStrokeWidth(1.5f);

  if (is_completed) {
    SkPath check = SkPathBuilder()
                       .moveTo(center.x() - 2.4f, center.y() + 0.1f)
                       .lineTo(center.x() - 0.6f, center.y() + 1.9f)
                       .lineTo(center.x() + 2.5f, center.y() - 1.7f)
                       .detach();
    canvas->DrawPath(check, glyph_flags);
  } else {
    canvas->DrawLine(gfx::PointF(center.x(), center.y() - 2.4f),
                     gfx::PointF(center.x(), center.y() + 0.3f), glyph_flags);
    glyph_flags.setStyle(cc::PaintFlags::kFill_Style);
    canvas->DrawCircle(gfx::PointF(center.x(), center.y() + 2.3f), 0.85f,
                       glyph_flags);
  }
}

}  // namespace

// Paints the working spinner ring or status corner badge above the button's
// icon without intercepting input events or changing the button's layout size.
class AgentToolbarButton::StatusOverlayView
    : public views::View,
      public views::AnimationDelegateViews {
  METADATA_HEADER(StatusOverlayView, views::View)

 public:
  // `button` must be non-null and outlive this `StatusOverlayView`.
  explicit StatusOverlayView(const AgentToolbarButton* button)
      : views::AnimationDelegateViews(this),
        button_(button),
        spinner_animation_(kSpinnerPeriod,
                           gfx::LinearAnimation::kDefaultFrameRate,
                           this) {
    CHECK(button_);
    // Paint to a dedicated non-opaque layer so this overlay stays stacked
    // above LabelButton's dynamically layered image container and ink drop
    // (created on hover, press, and anchor highlights, and always on Windows).
    SetPaintToLayer();
    layer()->SetFillsBoundsOpaquely(false);
    SetCanProcessEventsWithinSubtree(false);
    SetProperty(views::kViewIgnoredByLayoutKey, true);
    SetFlipCanvasOnPaintForRTLUI(false);
    SetVisible(false);
  }
  StatusOverlayView(const StatusOverlayView&) = delete;
  StatusOverlayView& operator=(const StatusOverlayView&) = delete;
  ~StatusOverlayView() override { spinner_animation_.Stop(); }

  void UpdateSpinnerAnimation() {
    if (ShouldAnimate()) {
      if (!spinner_animation_.is_animating()) {
        spinner_animation_.Start();
      }
    } else {
      spinner_animation_.Stop();
    }
  }

  bool IsSpinnerRunning() const { return spinner_animation_.is_animating(); }

  // views::View:
  void OnPaint(gfx::Canvas* canvas) override {
    const ui::ColorProvider* color_provider = GetColorProvider();
    if (!color_provider || bounds().IsEmpty()) {
      return;
    }
    switch (button_->status()) {
      case Agent::Status::kIdle:
        return;
      case Agent::Status::kOngoing:
        PaintOngoingRing(canvas, *color_provider);
        return;
      case Agent::Status::kUnseenCompleted:
      case Agent::Status::kNeedsHumanInput:
        PaintCornerBadge(canvas, *color_provider, button_->status());
        return;
    }
  }

  void AddedToWidget() override {
    views::View::AddedToWidget();
    UpdateSpinnerAnimation();
  }

  void RemovedFromWidget() override {
    spinner_animation_.Stop();
    views::View::RemovedFromWidget();
  }

  void VisibilityChanged(views::View* starting_from, bool is_visible) override {
    views::View::VisibilityChanged(starting_from, is_visible);
    UpdateSpinnerAnimation();
  }

  // views::AnimationDelegateViews:
  void AnimationProgressed(const gfx::Animation* animation) override {
    if (animation == &spinner_animation_) {
      SchedulePaint();
    }
  }

  void AnimationEnded(const gfx::Animation* animation) override {
    if (animation == &spinner_animation_ && ShouldAnimate()) {
      spinner_animation_.Start();
    }
  }

 private:
  static constexpr base::TimeDelta kSpinnerPeriod = base::Milliseconds(1800);

  bool ShouldAnimate() const {
    return button_->status() == Agent::Status::kOngoing && GetWidget() &&
           IsDrawn() && gfx::Animation::ShouldRenderRichAnimation();
  }

  float GetSpinnerRotationDegrees() const {
    if (!spinner_animation_.is_animating()) {
      return 0.0f;
    }
    return static_cast<float>(spinner_animation_.GetCurrentValue() * 360.0);
  }

  void PaintOngoingRing(gfx::Canvas* canvas,
                        const ui::ColorProvider& color_provider) const {
    static constexpr float kOngoingRingInset = 3.5f;
    static constexpr float kOngoingRingStrokeWidth = 2.0f;
    static constexpr float kOngoingArcStartDegrees = -90.0f;
    static constexpr float kOngoingArcSweepDegrees = 115.0f;

    const gfx::Rect local_bounds = GetLocalBounds();
    const float radius =
        std::min(local_bounds.width(), local_bounds.height()) / 2.0f -
        kOngoingRingInset;
    if (radius <= kOngoingRingStrokeWidth) {
      return;
    }

    const gfx::PointF center = gfx::RectF(local_bounds).CenterPoint();
    const SkRect ring_rect =
        SkRect::MakeLTRB(center.x() - radius, center.y() - radius,
                         center.x() + radius, center.y() + radius);

    // Subtle full-circle track surrounding the agent icon.
    cc::PaintFlags track_flags;
    track_flags.setAntiAlias(true);
    track_flags.setStyle(cc::PaintFlags::kStroke_Style);
    track_flags.setStrokeWidth(kOngoingRingStrokeWidth);
    track_flags.setColor(
        color_provider.GetColor(kColorDownloadToolbarButtonRingBackground));
    canvas->DrawCircle(center, radius, track_flags);

    const SkColor primary_color = color_provider.GetColor(ui::kColorSysPrimary);
    const float start_angle =
        kOngoingArcStartDegrees + GetSpinnerRotationDegrees();

    // Rotating primary-colored progress arc.
    cc::PaintFlags arc_flags;
    arc_flags.setAntiAlias(true);
    arc_flags.setStyle(cc::PaintFlags::kStroke_Style);
    arc_flags.setStrokeWidth(kOngoingRingStrokeWidth);
    arc_flags.setStrokeCap(cc::PaintFlags::kRound_Cap);
    arc_flags.setColor(primary_color);
    SkPath arc = SkPathBuilder()
                     .addArc(ring_rect, start_angle, kOngoingArcSweepDegrees)
                     .detach();
    canvas->DrawPath(arc, arc_flags);

    PaintOngoingLeadingDot(canvas, color_provider, center, radius,
                           start_angle + kOngoingArcSweepDegrees,
                           primary_color);
  }

  void PaintCornerBadge(gfx::Canvas* canvas,
                        const ui::ColorProvider& color_provider,
                        Agent::Status status) const {
    static constexpr float kCornerBadgeRadius = 5.5f;
    static constexpr float kCornerBadgeHaloStroke = 1.5f;
    static constexpr float kCornerBadgeIconOverlap = 3.0f;

    const gfx::Rect local_bounds = GetLocalBounds();
    const gfx::Rect contents = button_->GetContentsBounds();
    if (contents.IsEmpty()) {
      return;
    }

    const float max_x = local_bounds.right() - kCornerBadgeRadius -
                        kCornerBadgeHaloStroke - 0.5f;
    const float max_y = local_bounds.bottom() - kCornerBadgeRadius -
                        kCornerBadgeHaloStroke - 0.5f;
    float center_x = std::min(
        max_x, contents.right() - kCornerBadgeRadius + kCornerBadgeIconOverlap);
    const float center_y =
        std::min(max_y, contents.bottom() - kCornerBadgeRadius +
                            kCornerBadgeIconOverlap);
    if (base::i18n::IsRTL()) {
      center_x = local_bounds.width() - center_x;
    }
    const gfx::PointF center(center_x, center_y);

    // Halo in the toolbar color keeps the badge legible over arbitrary agent
    // icons.
    cc::PaintFlags halo_flags;
    halo_flags.setAntiAlias(true);
    halo_flags.setStyle(cc::PaintFlags::kFill_Style);
    halo_flags.setColor(color_provider.GetColor(kColorToolbar));
    canvas->DrawCircle(center, kCornerBadgeRadius + kCornerBadgeHaloStroke,
                       halo_flags);

    const bool is_completed = status == Agent::Status::kUnseenCompleted;
    const SkColor badge_color = color_provider.GetColor(
        is_completed ? ui::kColorAlertLowSeverity : ui::kColorSysPrimary);
    const SkColor glyph_color =
        is_completed ? color_utils::GetColorWithMaxContrast(badge_color)
                     : color_provider.GetColor(ui::kColorSysOnPrimary);

    cc::PaintFlags bg_flags;
    bg_flags.setAntiAlias(true);
    bg_flags.setStyle(cc::PaintFlags::kFill_Style);
    bg_flags.setColor(badge_color);
    canvas->DrawCircle(center, kCornerBadgeRadius, bg_flags);

    PaintCornerBadgeGlyph(canvas, center, is_completed, glyph_color);
  }

  const raw_ptr<const AgentToolbarButton> button_;
  gfx::LinearAnimation spinner_animation_;
};

BEGIN_METADATA(AgentToolbarButton, StatusOverlayView)
END_METADATA

AgentToolbarButton::AgentToolbarButton(BrowserWindowInterface* browser,
                                       const Agent& agent,
                                       AgentToolbarButtonsContainer& container)
    : ToolbarButton(base::BindRepeating(&AgentToolbarButton::ButtonPressed,
                                        base::Unretained(this))),
      browser_(browser),
      extension_id_(agent.extension_id),
      title_(agent.title),
      icon_(agent.icon),
      status_(agent.GetStatus()),
      container_(container) {
  const std::u16string label = FormatButtonLabel(title_, status_);
  SetTooltipText(label);
  GetViewAccessibility().SetName(label);
  // ToolbarButton flips its canvas in RTL for directional icons, but agent
  // icons are brand icons and must not be mirrored.
  SetFlipCanvasOnPaintForRTLUI(false);
  status_overlay_ = AddChildView(std::make_unique<StatusOverlayView>(this));
  status_overlay_->SetVisible(status_ != Agent::Status::kIdle);
  // The icon is set in UpdateIcon(), which ToolbarButton calls from
  // OnThemeChanged() once a ColorProvider is available.
}

AgentToolbarButton::~AgentToolbarButton() {
  // `status_overlay_` holds a pointer to `this`, so destroy it before
  // `AgentToolbarButton`'s own state tears down.
  if (status_overlay_) {
    RemoveChildViewT(std::exchange(status_overlay_, nullptr));
  }
}

void AgentToolbarButton::UpdateFromAgent(const Agent& agent) {
  CHECK_EQ(extension_id_, agent.extension_id);
  const Agent::Status new_status = agent.GetStatus();
  const bool status_changed = status_ != new_status;
  const bool title_changed = agent.title != title_;
  status_ = new_status;
  title_ = agent.title;

  if (title_changed || status_changed) {
    const std::u16string label = FormatButtonLabel(title_, status_);
    SetTooltipText(label);
    GetViewAccessibility().SetName(label);
  }
  // Rasterizing and resizing the icon isn't free, so skip it if the icon
  // didn't change.
  if (agent.icon != icon_) {
    icon_ = agent.icon;
    UpdateIcon();
  }
  if (status_changed && status_overlay_) {
    status_overlay_->SetVisible(status_ != Agent::Status::kIdle);
    status_overlay_->UpdateSpinnerAnimation();
    status_overlay_->SchedulePaint();
  }
}

void AgentToolbarButton::SetSidePanelActive(bool is_active) {
  if (is_active == side_panel_anchor_highlight_.has_value()) {
    return;
  }
  if (is_active) {
    side_panel_anchor_highlight_ = AddAnchorHighlight();
    GetViewAccessibility().SetIsExpanded();
  } else {
    side_panel_anchor_highlight_.reset();
    GetViewAccessibility().RemoveExpandCollapseState();
  }
}

void AgentToolbarButton::UpdateIcon() {
  if (!GetColorProvider()) {
    return;
  }
  // Vector icons are recolored and resized to match other toolbar buttons.
  if (icon_.IsVectorIcon()) {
    UpdateIconsWithStandardColors(*icon_.GetVectorIcon().vector_icon());
    return;
  }
  // Raster icons, e.g. from an extension, are scaled to the toolbar icon size.
  const gfx::Size icon_size(GetIconSize(), GetIconSize());
  gfx::ImageSkia image = icon_.Rasterize(GetColorProvider());
  if (!image.isNull() && image.size() != icon_size) {
    image = gfx::ImageSkiaOperations::CreateResizedImage(
        image, skia::ImageOperations::RESIZE_BEST, icon_size);
  }
  // Set every state, since a previous vector icon set images for all of them.
  const ui::ImageModel image_model = ui::ImageModel::FromImageSkia(image);
  for (auto state : {ButtonState::STATE_NORMAL, ButtonState::STATE_HOVERED,
                     ButtonState::STATE_PRESSED, ButtonState::STATE_DISABLED}) {
    SetImageModel(state, image_model);
  }
}

void AgentToolbarButton::Layout(PassKey) {
  LayoutSuperclass<ToolbarButton>(this);
  if (status_overlay_) {
    status_overlay_->SetBoundsRect(GetLocalBounds());
  }
}

void AgentToolbarButton::OnThemeChanged() {
  ToolbarButton::OnThemeChanged();
  if (status_overlay_) {
    status_overlay_->SchedulePaint();
  }
}

void AgentToolbarButton::OnMouseEntered(const ui::MouseEvent& event) {
  ToolbarButton::OnMouseEntered(event);
  // Only show the flyout if the pointer rests on the button in the active
  // window, so that brushing past the button or hovering over an inactive
  // window doesn't pop it up.
  if (!GetWidget() || !GetWidget()->IsActive()) {
    return;
  }
  show_flyout_timer_.Start(FROM_HERE, kHoverDelay, this,
                           &AgentToolbarButton::ShowFlyout);
}

void AgentToolbarButton::OnMouseExited(const ui::MouseEvent& event) {
  ToolbarButton::OnMouseExited(event);
  show_flyout_timer_.Stop();
}

void AgentToolbarButton::CancelPendingFlyout() {
  show_flyout_timer_.Stop();
}

bool AgentToolbarButton::IsSpinnerRunningForTesting() const {
  return status_overlay_ && status_overlay_->IsSpinnerRunning();
}

views::View* AgentToolbarButton::StatusOverlayForTesting() {
  return status_overlay_;
}

void AgentToolbarButton::ButtonPressed() {
  show_flyout_timer_.Stop();
  container_->CloseFlyout();
  container_->MarkConversationsSeen(extension_id_);
  if (is_side_panel_active()) {
    if (SidePanelUI* side_panel_ui = SidePanelUI::From(browser_)) {
      side_panel_ui->Close();
      return;
    }
  }
  if (AgentWindowController* controller =
          AgentWindowController::From(browser_)) {
    controller->OpenAgentWebsite(extension_id_);
  }
}

void AgentToolbarButton::ShowFlyout() {
  // The toolbar hides the agent buttons when it runs out of space. Don't anchor
  // a flyout to a button that isn't drawn.
  if (!IsDrawn() || bounds().IsEmpty()) {
    return;
  }
  container_->ShowFlyout(this);
}

BEGIN_METADATA(AgentToolbarButton)
END_METADATA

}  // namespace agents
