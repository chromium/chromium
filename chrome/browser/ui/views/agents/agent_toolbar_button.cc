// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"

#include "base/functional/bind.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_window_controller.h"
#include "chrome/browser/ui/side_panel/side_panel_ui.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"
#include "skia/ext/image_operations.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/widget/widget.h"

namespace agents {

AgentToolbarButton::AgentToolbarButton(BrowserWindowInterface* browser,
                                       const Agent& agent,
                                       AgentToolbarButtonsContainer& container)
    : ToolbarButton(base::BindRepeating(&AgentToolbarButton::ButtonPressed,
                                        base::Unretained(this))),
      browser_(browser),
      extension_id_(agent.extension_id),
      title_(agent.title),
      icon_(agent.icon),
      container_(container) {
  SetTooltipText(agent.title);
  GetViewAccessibility().SetName(agent.title);
  // ToolbarButton flips its canvas in RTL for directional icons, but agent
  // icons are brand icons and must not be mirrored.
  SetFlipCanvasOnPaintForRTLUI(false);
  // The icon is set in UpdateIcon(), which ToolbarButton calls from
  // OnThemeChanged() once a ColorProvider is available.
}

AgentToolbarButton::~AgentToolbarButton() = default;

void AgentToolbarButton::UpdateFromAgent(const Agent& agent) {
  CHECK_EQ(extension_id_, agent.extension_id);
  if (agent.title != title_) {
    title_ = agent.title;
    SetTooltipText(title_);
    GetViewAccessibility().SetName(title_);
  }
  // Rasterizing and resizing the icon isn't free, so skip it if the icon
  // didn't change.
  if (agent.icon != icon_) {
    icon_ = agent.icon;
    UpdateIcon();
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
