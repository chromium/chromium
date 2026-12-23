// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_tab_strip_button.h"

#include "base/auto_reset.h"
#include "base/functional/bind.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "skia/ext/image_operations.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_state.h"
#include "ui/views/border.h"
#include "ui/views/widget/widget.h"

namespace agents {

bool ShouldUseTabStripThemeFallback(BrowserWindowInterface* browser) {
  Profile* profile = browser ? browser->GetProfile() : nullptr;
  ThemeService* theme_service =
      profile ? ThemeServiceFactory::GetForProfile(profile) : nullptr;
  return theme_service && theme_service->UsingExtensionTheme();
}

void SetTabStripGlicButtonColorIds(TabStripControlButton& button,
                                   bool use_custom_theme_fallback) {
  if (use_custom_theme_fallback) {
    button.SetBackgroundFrameActiveColorId(
        kColorNewTabButtonCRBackgroundFrameActive);
    button.SetBackgroundFrameInactiveColorId(
        kColorNewTabButtonCRBackgroundFrameInactive);
    button.SetForegroundFrameActiveColorId(
        kColorTabForegroundInactiveFrameActive);
    button.SetForegroundFrameInactiveColorId(
        kColorTabForegroundInactiveFrameInactive);
  } else {
    button.SetBackgroundFrameActiveColorId(ui::kColorSysBase);
    button.SetBackgroundFrameInactiveColorId(
        kColorNewTabButtonCRBackgroundFrameInactive);
    button.SetForegroundFrameActiveColorId(ui::kColorSysOnSurface);
    button.SetForegroundFrameInactiveColorId(
        kColorNewTabButtonForegroundFrameInactive);
  }
}

AgentTabStripButton::AgentTabStripButton(
    BrowserWindowInterface* browser,
    const Agent& agent,
    AgentToolbarButtonsContainer& container)
    : TabStripControlButton(
          browser,
          base::BindRepeating(&AgentTabStripButton::ButtonPressed,
                              base::Unretained(this)),
          gfx::VectorIcon::EmptyIcon()),
      AgentButtonBase(browser, agent, container) {
  InitLabelButton();
  set_paint_transparent_for_custom_image_theme(false);
  ApplyThemeColorIds();
}

AgentTabStripButton::~AgentTabStripButton() {
  DestroyStatusOverlay();
}

void AgentTabStripButton::UpdateButtonBorder(const gfx::Insets& border_insets) {
  if (GetInsets() == border_insets) {
    return;
  }
  SetBorder(views::CreateEmptyBorder(border_insets));
  // Refresh the background painter so the rounded rect insets match the new
  // border insets.
  UpdateBackground();
}

views::LabelButton* AgentTabStripButton::GetLabelButton() {
  return this;
}

int AgentTabStripButton::GetCornerRadius() const {
  return kTabStripCornerRadius;
}

void AgentTabStripButton::UpdateIcon() {
  const ui::ColorProvider* const color_provider = GetColorProvider();
  if (!color_provider) {
    return;
  }
  const ui::ImageModel& agent_icon = icon();
  if (agent_icon.IsVectorIcon()) {
    const gfx::VectorIcon& vector_icon =
        *agent_icon.GetVectorIcon().vector_icon();
    const ui::ImageModel normal_model = ui::ImageModel::FromVectorIcon(
        vector_icon, GetForegroundColor(), kIconSize);
    SetImageModel(ButtonState::STATE_NORMAL, normal_model);
    SetImageModel(ButtonState::STATE_HOVERED, normal_model);
    SetImageModel(ButtonState::STATE_PRESSED, normal_model);

    const ui::ImageModel disabled_model = ui::ImageModel::FromVectorIcon(
        vector_icon,
        SkColorSetA(color_provider->GetColor(GetForegroundColor()),
                    gfx::kDisabledControlAlpha),
        kIconSize);
    SetImageModel(ButtonState::STATE_DISABLED, disabled_model);
    return;
  }

  const gfx::Size icon_size(kIconSize, kIconSize);
  gfx::ImageSkia image = agent_icon.Rasterize(color_provider);
  if (!image.isNull() && image.size() != icon_size) {
    image = gfx::ImageSkiaOperations::CreateResizedImage(
        image, skia::ImageOperations::RESIZE_BEST, icon_size);
  }
  const ui::ImageModel image_model = ui::ImageModel::FromImageSkia(image);
  for (auto state : {ButtonState::STATE_NORMAL, ButtonState::STATE_HOVERED,
                     ButtonState::STATE_PRESSED, ButtonState::STATE_DISABLED}) {
    SetImageModel(state, image_model);
  }
}

void AgentTabStripButton::UpdateColors() {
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
  ScheduleStatusOverlayPaint();
}

void AgentTabStripButton::Layout(PassKey) {
  LayoutSuperclass<TabStripControlButton>(this);
  UpdateStatusOverlayBounds();
}

void AgentTabStripButton::AddedToWidget() {
  ApplyThemeColorIds();
  TabStripControlButton::AddedToWidget();
}

void AgentTabStripButton::OnThemeChanged() {
  ApplyThemeColorIds();
  TabStripControlButton::OnThemeChanged();
}

void AgentTabStripButton::OnMouseEntered(const ui::MouseEvent& event) {
  TabStripControlButton::OnMouseEntered(event);
  HandleMouseEntered();
}

void AgentTabStripButton::OnMouseExited(const ui::MouseEvent& event) {
  TabStripControlButton::OnMouseExited(event);
  HandleMouseExited();
}

bool AgentTabStripButton::OnMousePressed(const ui::MouseEvent& event) {
  HandlePressStarted();
  return TabStripControlButton::OnMousePressed(event);
}

void AgentTabStripButton::OnGestureEvent(ui::GestureEvent* event) {
  if (event->type() == ui::EventType::kGestureTapDown) {
    HandlePressStarted();
  }
  TabStripControlButton::OnGestureEvent(event);
}

void AgentTabStripButton::NotifyClick(const ui::Event& event) {
  views::LabelButton::NotifyClick(event);
  // Skip TabStripControlButton's post-click ACTION_TRIGGERED ripple when the
  // button already has an active anchor highlight (e.g., from an open side
  // panel or flyout), since ACTION_TRIGGERED transitions the ink drop back to
  // HIDDEN and clears the ACTIVATED state.
  views::InkDrop* ink_drop = views::InkDrop::Get(this)->GetInkDrop();
  if (IsDrawn() && !is_side_panel_active() &&
      ink_drop->GetTargetInkDropState() != views::InkDropState::ACTIVATED) {
    ink_drop->AnimateToState(views::InkDropState::ACTION_TRIGGERED);
  }
}

void AgentTabStripButton::UpdateAgentIcon() {
  UpdateIcon();
}

gfx::Rect AgentTabStripButton::GetStatusOverlayBounds() const {
  return GetContentsBounds();
}

ui::ColorId AgentTabStripButton::GetStatusOverlayHaloColorId() {
  return GetBackgroundColor();
}

void AgentTabStripButton::ButtonPressed(const ui::Event& event) {
  HandleButtonPressed(event);
}

void AgentTabStripButton::ApplyThemeColorIds() {
  const bool use_custom_theme_fallback =
      ShouldUseTabStripThemeFallback(browser());
  if (using_custom_theme_fallback_ == use_custom_theme_fallback) {
    return;
  }
  using_custom_theme_fallback_ = use_custom_theme_fallback;

  // Suppress per-setter UpdateColors() calls; callers run UpdateColors() once
  // afterward.
  base::AutoReset<bool> suppress(&suppress_color_updates_, true);
  SetTabStripGlicButtonColorIds(*this, use_custom_theme_fallback);
}

BEGIN_METADATA(AgentTabStripButton)
END_METADATA

}  // namespace agents
