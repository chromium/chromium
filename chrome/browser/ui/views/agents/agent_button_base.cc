// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_button_base.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/i18n/rtl.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"
#include "chrome/grit/generated_resources.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/tabs/public/tab_interface.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkPathBuilder.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/events/event.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/linear_animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

namespace agents {

namespace {

std::u16string FormatButtonLabel(const std::u16string& title,
                                 Agent::Status status,
                                 const std::u16string& badge_tooltip) {
  if (!badge_tooltip.empty()) {
    return l10n_util::GetStringFUTF16(IDS_AGENTS_TOOLBAR_BUTTON_CUSTOM_TOOLTIP,
                                      title, badge_tooltip);
  }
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
    case Agent::Status::kFailed:
      return l10n_util::GetStringFUTF16(IDS_AGENTS_TOOLBAR_BUTTON_FAILED,
                                        title);
  }
}

void PaintOngoingLeadingDot(gfx::Canvas* canvas,
                            SkColor halo_color,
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
  dot_halo_flags.setColor(halo_color);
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
class AgentButtonBase::StatusOverlayView
    : public views::View,
      public views::AnimationDelegateViews {
  METADATA_HEADER(StatusOverlayView, views::View)

 public:
  // `button` must be non-null and outlive this `StatusOverlayView`.
  explicit StatusOverlayView(AgentButtonBase* button)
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
      case Agent::Status::kFailed:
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

    const SkColor halo_color =
        color_provider.GetColor(button_->GetStatusOverlayHaloColorId());
    PaintOngoingLeadingDot(canvas, halo_color, center, radius,
                           start_angle + kOngoingArcSweepDegrees,
                           primary_color);
  }

  // TODO(crbug.com/593046030): Render `Agent::Badge::count` when set.
  void PaintCornerBadge(gfx::Canvas* canvas,
                        const ui::ColorProvider& color_provider,
                        Agent::Status status) const {
    static constexpr float kCornerBadgeRadius = 5.5f;
    static constexpr float kCornerBadgeHaloStroke = 1.5f;
    static constexpr float kCornerBadgeIconOverlap = 3.0f;

    const gfx::Rect local_bounds = GetLocalBounds();
    gfx::Rect contents = button_->GetLabelButton()->GetContentsBounds();
    if (contents.IsEmpty()) {
      return;
    }
    contents.Offset(-bounds().OffsetFromOrigin());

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

    // Halo in the button's background color keeps the badge legible over
    // arbitrary agent icons.
    cc::PaintFlags halo_flags;
    halo_flags.setAntiAlias(true);
    halo_flags.setStyle(cc::PaintFlags::kFill_Style);
    halo_flags.setColor(
        color_provider.GetColor(button_->GetStatusOverlayHaloColorId()));
    canvas->DrawCircle(center, kCornerBadgeRadius + kCornerBadgeHaloStroke,
                       halo_flags);

    const bool is_completed = status == Agent::Status::kUnseenCompleted;
    SkColor badge_color = SK_ColorTRANSPARENT;
    SkColor glyph_color = SK_ColorTRANSPARENT;
    switch (status) {
      case Agent::Status::kUnseenCompleted:
        badge_color = color_provider.GetColor(ui::kColorAlertLowSeverity);
        glyph_color = color_utils::GetColorWithMaxContrast(badge_color);
        break;
      case Agent::Status::kNeedsHumanInput:
        badge_color = color_provider.GetColor(ui::kColorSysPrimary);
        glyph_color = color_provider.GetColor(ui::kColorSysOnPrimary);
        break;
      case Agent::Status::kFailed:
        badge_color = color_provider.GetColor(ui::kColorSysError);
        glyph_color = color_provider.GetColor(ui::kColorSysOnError);
        break;
      case Agent::Status::kIdle:
      case Agent::Status::kOngoing:
        NOTREACHED();
    }

    cc::PaintFlags bg_flags;
    bg_flags.setAntiAlias(true);
    bg_flags.setStyle(cc::PaintFlags::kFill_Style);
    bg_flags.setColor(badge_color);
    canvas->DrawCircle(center, kCornerBadgeRadius, bg_flags);

    PaintCornerBadgeGlyph(canvas, center, is_completed, glyph_color);
  }

  const raw_ptr<AgentButtonBase> button_;
  gfx::LinearAnimation spinner_animation_;
};

BEGIN_METADATA(AgentButtonBase, StatusOverlayView)
END_METADATA

AgentButtonBase::AgentButtonBase(BrowserWindowInterface* browser,
                                 const Agent& agent,
                                 AgentToolbarButtonsContainer& container)
    : browser_(browser),
      extension_id_(agent.extension_id),
      title_(agent.title),
      badge_tooltip_(agent.GetEffectiveBadgeTooltip()),
      flyout_url_(agent.flyout_url),
      flyout_disabled_(agent.flyout_disabled),
      icon_(agent.icon),
      status_(agent.GetStatus()),
      container_(container) {}

AgentButtonBase::~AgentButtonBase() {
  // Subclasses call DestroyStatusOverlay() while their View subclass is still
  // alive. Clean up defensively if a subclass didn't.
  if (status_overlay_ && status_overlay_->parent()) {
    status_overlay_->parent()->RemoveChildViewT(
        std::exchange(status_overlay_, nullptr));
  }
}

void AgentButtonBase::InitLabelButton() {
  views::LabelButton* button = GetLabelButton();
  const std::u16string label =
      FormatButtonLabel(title_, status_, badge_tooltip_);
  button->SetTooltipText(label);
  button->GetViewAccessibility().SetName(label);
  // Agent icons are brand icons and must not be mirrored in RTL.
  button->SetFlipCanvasOnPaintForRTLUI(false);
  status_overlay_ =
      button->AddChildView(std::make_unique<StatusOverlayView>(this));
  status_overlay_->SetVisible(show_status_indicator_ &&
                              status_ != Agent::Status::kIdle);
}

void AgentButtonBase::DestroyStatusOverlay() {
  if (status_overlay_) {
    GetLabelButton()->RemoveChildViewT(std::exchange(status_overlay_, nullptr));
  }
}

void AgentButtonBase::UpdateStatusOverlayBounds() {
  if (status_overlay_) {
    status_overlay_->SetBoundsRect(GetStatusOverlayBounds());
  }
}

void AgentButtonBase::ScheduleStatusOverlayPaint() {
  if (status_overlay_) {
    status_overlay_->SchedulePaint();
  }
}

void AgentButtonBase::UpdateFromAgent(const Agent& agent) {
  CHECK_EQ(extension_id_, agent.extension_id);
  views::LabelButton* button = GetLabelButton();
  const Agent::Status new_status = agent.GetStatus();
  const std::u16string new_badge_tooltip = agent.GetEffectiveBadgeTooltip();
  const bool status_changed = status_ != new_status;
  const bool title_changed = agent.title != title_;
  const bool tooltip_changed = new_badge_tooltip != badge_tooltip_;
  const bool flyout_changed = agent.flyout_url != flyout_url_ ||
                              agent.flyout_disabled != flyout_disabled_;
  status_ = new_status;
  title_ = agent.title;
  badge_tooltip_ = new_badge_tooltip;
  flyout_url_ = agent.flyout_url;
  flyout_disabled_ = agent.flyout_disabled;

  if (flyout_changed) {
    show_flyout_timer_.Stop();
    container_->CloseFlyoutForAgent(extension_id_);
  }

  if (title_changed || status_changed || tooltip_changed) {
    const std::u16string label =
        FormatButtonLabel(title_, status_, badge_tooltip_);
    button->SetTooltipText(label);
    button->GetViewAccessibility().SetName(label);
  }
  // Rasterizing and resizing the icon isn't free, so skip it if the icon
  // didn't change.
  if (agent.icon != icon_) {
    icon_ = agent.icon;
    UpdateAgentIcon();
  }
  if (status_changed) {
    UpdateStatusOverlayVisibility();
  }
}

void AgentButtonBase::SetShowStatusIndicator(bool show) {
  if (show_status_indicator_ == show) {
    return;
  }
  show_status_indicator_ = show;
  UpdateStatusOverlayVisibility();
}

void AgentButtonBase::UpdateStatusOverlayVisibility() {
  if (!status_overlay_) {
    return;
  }
  status_overlay_->SetVisible(show_status_indicator_ &&
                              status_ != Agent::Status::kIdle);
  status_overlay_->UpdateSpinnerAnimation();
  status_overlay_->SchedulePaint();
}

void AgentButtonBase::SetSidePanelActive(bool is_active) {
  if (is_active == side_panel_anchor_highlight_.has_value()) {
    return;
  }
  views::LabelButton* button = GetLabelButton();
  if (is_active) {
    side_panel_anchor_highlight_ = button->AddAnchorHighlight();
    button->GetViewAccessibility().SetIsExpanded();
  } else {
    side_panel_anchor_highlight_.reset();
    button->GetViewAccessibility().RemoveExpandCollapseState();
  }
}

void AgentButtonBase::CancelPendingFlyout() {
  show_flyout_timer_.Stop();
}

bool AgentButtonBase::IsSpinnerRunningForTesting() const {
  return status_overlay_ && status_overlay_->IsSpinnerRunning();
}

views::View* AgentButtonBase::StatusOverlayForTesting() {
  return status_overlay_;
}

void AgentButtonBase::HandleMouseEntered() {
  if (flyout_disabled_) {
    return;
  }
  // Only show the flyout if the pointer rests on the button in the active
  // window, so that brushing past the button or hovering over an inactive
  // window doesn't pop it up.
  views::Widget* widget = GetLabelButton()->GetWidget();
  if (!widget || !widget->IsActive()) {
    return;
  }
  const PrefService* prefs = GetPrefs();
  if (prefs::GetHoverBehavior(prefs) == prefs::HoverBehavior::kOff) {
    return;
  }
  const base::TimeDelta delay = prefs::GetHoverDelay(prefs);
  if (delay.is_zero()) {
    ShowFlyoutForHover();
    return;
  }
  show_flyout_timer_.Start(FROM_HERE, delay, this,
                           &AgentButtonBase::OnHoverTimerFired);
}

void AgentButtonBase::HandleMouseExited() {
  show_flyout_timer_.Stop();
}

void AgentButtonBase::HandlePressStarted() {
  show_flyout_timer_.Stop();
  suppress_next_flyout_toggle_ =
      container_->IsPersistentFlyoutShowingOrRecentlyDismissed(extension_id_);
}

void AgentButtonBase::HandleButtonPressed(const ui::Event& event) {
  const bool suppress_toggle =
      std::exchange(suppress_next_flyout_toggle_, false);
  show_flyout_timer_.Stop();
  if (is_side_panel_active()) {
    container_->CloseFlyout();
    container_->MarkConversationsSeen(extension_id_);
    if (SidePanelUI* side_panel_ui = SidePanelUI::From(browser_)) {
      side_panel_ui->Close();
      return;
    }
  }
  switch (prefs::GetLeftClickAction(GetPrefs())) {
    case prefs::LeftClickAction::kOpenFlyout:
      if (suppress_toggle && (event.IsMouseEvent() || event.IsGestureEvent())) {
        container_->CloseFlyout();
        return;
      }
      if (flyout_disabled_) {
        container_->CloseFlyout();
        if (browser_ && browser_->GetSessionID().is_valid()) {
          container_->NotifyEntryPointAction(
              extension_id_,
              {.type = AgentService::EntryPointAction::Type::kClick,
               .window_id = browser_->GetSessionID().id()});
        }
        return;
      }
      container_->ToggleFlyout(this);
      return;
    case prefs::LeftClickAction::kNewFullScreenChat:
      container_->CloseFlyout();
      container_->MarkConversationsSeen(extension_id_);
      container_->NotifyFlyoutAction(
          extension_id_,
          {.type = AgentService::FlyoutAction::Type::kNewConversation});
      if (browser_ && browser_->GetSessionID().is_valid()) {
        container_->NotifyEntryPointAction(
            extension_id_,
            {.type = AgentService::EntryPointAction::Type::kNewConversation,
             .window_id = browser_->GetSessionID().id()});
      }
      return;
    case prefs::LeftClickAction::kChatAboutCurrentTab: {
      container_->CloseFlyout();
      container_->MarkConversationsSeen(extension_id_);
      std::optional<int> tab_id;
      if (tabs::TabInterface* tab =
              browser_ ? browser_->GetActiveTabInterface() : nullptr) {
        const SessionID session_id =
            sessions::SessionTabHelper::IdForTab(tab->GetContents());
        if (session_id.is_valid()) {
          tab_id = session_id.id();
        }
      }
      container_->NotifyFlyoutAction(
          extension_id_,
          {.type = AgentService::FlyoutAction::Type::kChatAboutTab,
           .tab_id = tab_id});
      if (browser_ && browser_->GetSessionID().is_valid()) {
        container_->NotifyEntryPointAction(
            extension_id_,
            {.type = AgentService::EntryPointAction::Type::kChatAboutTab,
             .window_id = browser_->GetSessionID().id(),
             .tab_id = tab_id});
      }
      return;
    }
  }
}

const PrefService* AgentButtonBase::GetPrefs() const {
  Profile* profile = browser_ ? browser_->GetProfile() : nullptr;
  return profile ? profile->GetPrefs() : nullptr;
}

void AgentButtonBase::OnHoverTimerFired() {
  // The button may have shifted out from under a still cursor during layout
  // (e.g. when a sibling agent is added or removed) without Views sending a
  // mouse-exit event.
  if (!GetLabelButton()->IsMouseHovered()) {
    return;
  }
  ShowFlyoutForHover();
}

void AgentButtonBase::ShowFlyoutForHover() {
  if (flyout_disabled_) {
    return;
  }
  // The hosting container hides the agent buttons when switching locations or
  // running out of space, and the window may have lost focus while the hover
  // delay timer was running. Don't show a flyout if the button isn't drawn or
  // its window is no longer active.
  views::LabelButton* button = GetLabelButton();
  views::Widget* widget = button->GetWidget();
  if (!widget || !widget->IsActive() || !button->IsDrawn() ||
      button->bounds().IsEmpty()) {
    return;
  }
  const prefs::HoverBehavior behavior = prefs::GetHoverBehavior(GetPrefs());
  if (behavior == prefs::HoverBehavior::kOff) {
    return;
  }
  container_->ShowFlyout(this, /*persistent=*/behavior ==
                                   prefs::HoverBehavior::kOpenFlyoutPermanent);
}

}  // namespace agents
