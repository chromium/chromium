// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"

#include "base/functional/bind.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "skia/ext/image_operations.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"

namespace agents {

AgentToolbarButton::AgentToolbarButton(BrowserWindowInterface* browser,
                                       const Agent& agent,
                                       AgentToolbarButtonsContainer& container)
    : ToolbarButton(base::BindRepeating(&AgentToolbarButton::ButtonPressed,
                                        base::Unretained(this))),
      AgentButtonBase(browser, agent, container) {
  InitLabelButton();
  // The icon is set in UpdateIcon(), which ToolbarButton calls from
  // OnThemeChanged() once a ColorProvider is available.
}

AgentToolbarButton::~AgentToolbarButton() {
  DestroyStatusOverlay();
}

views::LabelButton* AgentToolbarButton::GetLabelButton() {
  return this;
}

void AgentToolbarButton::UpdateIcon() {
  if (!GetColorProvider()) {
    return;
  }
  const ui::ImageModel& agent_icon = icon();
  // Vector icons are recolored and resized to match other toolbar buttons.
  if (agent_icon.IsVectorIcon()) {
    UpdateIconsWithStandardColors(*agent_icon.GetVectorIcon().vector_icon());
    return;
  }
  // Raster icons, e.g. from an extension, are scaled to the toolbar icon size.
  const gfx::Size icon_size(GetIconSize(), GetIconSize());
  gfx::ImageSkia image = agent_icon.Rasterize(GetColorProvider());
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
  UpdateStatusOverlayBounds();
}

void AgentToolbarButton::OnThemeChanged() {
  ToolbarButton::OnThemeChanged();
  ScheduleStatusOverlayPaint();
}

void AgentToolbarButton::OnMouseEntered(const ui::MouseEvent& event) {
  ToolbarButton::OnMouseEntered(event);
  HandleMouseEntered();
}

void AgentToolbarButton::OnMouseExited(const ui::MouseEvent& event) {
  ToolbarButton::OnMouseExited(event);
  HandleMouseExited();
}

bool AgentToolbarButton::OnMousePressed(const ui::MouseEvent& event) {
  HandlePressStarted();
  return ToolbarButton::OnMousePressed(event);
}

void AgentToolbarButton::OnGestureEvent(ui::GestureEvent* event) {
  if (event->type() == ui::EventType::kGestureTapDown) {
    HandlePressStarted();
  }
  ToolbarButton::OnGestureEvent(event);
}

void AgentToolbarButton::UpdateAgentIcon() {
  UpdateIcon();
}

gfx::Rect AgentToolbarButton::GetStatusOverlayBounds() const {
  return GetLocalBounds();
}

ui::ColorId AgentToolbarButton::GetStatusOverlayHaloColorId() {
  return kColorToolbar;
}

void AgentToolbarButton::ButtonPressed(const ui::Event& event) {
  HandleButtonPressed(event);
}

BEGIN_METADATA(AgentToolbarButton)
END_METADATA

}  // namespace agents
