// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_notification_center_tab_strip_button.h"

#include <algorithm>
#include <utility>

#include "base/auto_reset.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/views/agents/agent_tab_strip_button.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/text_constants.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_state.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/widget/widget.h"

namespace agents {

namespace {

// Horizontal padding around the tab strip button's icon and label.
constexpr int kTabStripHorizontalPadding = 8;

// Spacing between the tab strip button's icon and label.
constexpr int kTabStripImageLabelSpacing = 4;

}  // namespace

AgentNotificationCenterTabStripButton::AgentNotificationCenterTabStripButton(
    BrowserWindowInterface* browser,
    PressedCallback callback,
    base::RepeatingClosure press_started_callback)
    : TabStripControlButton(browser,
                            std::move(callback),
                            gfx::VectorIcon::EmptyIcon()),
      AgentNotificationCenterButtonBase(std::move(press_started_callback)),
      browser_(browser) {
  InitLabelButton();
  SetHorizontalAlignment(gfx::ALIGN_CENTER);
  SetImageLabelSpacing(kTabStripImageLabelSpacing);
  set_paint_transparent_for_custom_image_theme(false);
  ApplyThemeColorIds();
}

AgentNotificationCenterTabStripButton::
    ~AgentNotificationCenterTabStripButton() = default;

void AgentNotificationCenterTabStripButton::UpdateButtonBorder(
    const gfx::Insets& border_insets) {
  if (GetInsets() == border_insets) {
    return;
  }
  SetBorder(views::CreateEmptyBorder(border_insets));
  // Refresh the background painter so the rounded rect insets match the new
  // border insets.
  UpdateBackground();
}

views::LabelButton* AgentNotificationCenterTabStripButton::GetLabelButton() {
  return this;
}

gfx::Size AgentNotificationCenterTabStripButton::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  // TabStripControlButton has a fixed square size, so widen it to fit the
  // label inside the pill.
  const gfx::Size control_size =
      TabStripControlButton::CalculatePreferredSize(available_size);
  if (GetText().empty()) {
    return control_size;
  }
  const int content_width =
      views::LabelButton::CalculatePreferredSize(available_size).width();
  return gfx::Size(std::max(control_size.width(),
                            content_width + 2 * kTabStripHorizontalPadding),
                   control_size.height());
}

int AgentNotificationCenterTabStripButton::GetCornerRadius() const {
  return kTabStripCornerRadius;
}

void AgentNotificationCenterTabStripButton::UpdateIcon() {
  UpdateStatusIcon();
}

void AgentNotificationCenterTabStripButton::UpdateColors() {
  if (suppress_color_updates_) {
    return;
  }
  if (const views::Widget* widget = GetWidget();
      widget && !widget->IsClosed()) {
    SetInkdropHoverColorId(widget->ShouldPaintAsActive()
                               ? kColorTabBackgroundInactiveHoverFrameActive
                               : kColorTabBackgroundInactiveHoverFrameInactive);
  }
  TabStripControlButton::UpdateColors();
}

void AgentNotificationCenterTabStripButton::Layout(PassKey) {
  LayoutSuperclass<TabStripControlButton>(this);
  LayoutSpinner(image_container_view()->bounds());
}

void AgentNotificationCenterTabStripButton::AddedToWidget() {
  ApplyThemeColorIds();
  TabStripControlButton::AddedToWidget();
  UpdateSpinnerAnimation();
}

void AgentNotificationCenterTabStripButton::RemovedFromWidget() {
  StopSpinnerAnimation();
  TabStripControlButton::RemovedFromWidget();
}

void AgentNotificationCenterTabStripButton::VisibilityChanged(
    views::View* starting_from,
    bool is_visible) {
  TabStripControlButton::VisibilityChanged(starting_from, is_visible);
  UpdateSpinnerAnimation();
}

void AgentNotificationCenterTabStripButton::OnThemeChanged() {
  ApplyThemeColorIds();
  TabStripControlButton::OnThemeChanged();
}

bool AgentNotificationCenterTabStripButton::OnMousePressed(
    const ui::MouseEvent& event) {
  HandlePressStarted();
  return TabStripControlButton::OnMousePressed(event);
}

void AgentNotificationCenterTabStripButton::OnGestureEvent(
    ui::GestureEvent* event) {
  if (event->type() == ui::EventType::kGestureTapDown) {
    HandlePressStarted();
  }
  TabStripControlButton::OnGestureEvent(event);
}

void AgentNotificationCenterTabStripButton::NotifyClick(
    const ui::Event& event) {
  views::LabelButton::NotifyClick(event);
  // Skip TabStripControlButton's ACTION_TRIGGERED ripple while an anchor
  // highlight (e.g. from the open flyout) keeps the ink drop ACTIVATED, since
  // ACTION_TRIGGERED would clear it.
  views::InkDrop* ink_drop = views::InkDrop::Get(this)->GetInkDrop();
  if (ink_drop->GetTargetInkDropState() != views::InkDropState::ACTIVATED) {
    ink_drop->AnimateToState(views::InkDropState::ACTION_TRIGGERED);
  }
}

int AgentNotificationCenterTabStripButton::GetStatusIconSize() const {
  return kIconSize;
}

void AgentNotificationCenterTabStripButton::ApplyThemeColorIds() {
  const bool use_custom_theme_fallback =
      ShouldUseTabStripThemeFallback(browser_);
  if (using_custom_theme_fallback_ == use_custom_theme_fallback) {
    return;
  }
  using_custom_theme_fallback_ = use_custom_theme_fallback;
  // Suppress per-setter UpdateColors() calls; callers run UpdateColors() once
  // afterward.
  base::AutoReset<bool> suppress(&suppress_color_updates_, true);
  SetTabStripGlicButtonColorIds(*this, use_custom_theme_fallback);
}

ui::ColorId AgentNotificationCenterTabStripButton::GetStatusIconColorId() {
  if (using_custom_theme_fallback_.value() ||
      !(GetWidget() && GetWidget()->ShouldPaintAsActive())) {
    return GetForegroundColor();
  }
  return ui::kColorSysPrimary;
}

BEGIN_METADATA(AgentNotificationCenterTabStripButton)
END_METADATA

}  // namespace agents
