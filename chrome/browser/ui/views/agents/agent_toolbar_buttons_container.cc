// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/views/agents/agent_button_base.h"
#include "chrome/browser/ui/views/agents/agent_notification_center_button_base.h"
#include "chrome/browser/ui/views/agents/agent_notification_center_tab_strip_button.h"
#include "chrome/browser/ui/views/agents/agent_notification_center_toolbar_button.h"
#include "chrome/browser/ui/views/agents/agent_tab_strip_button.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"
#include "extensions/common/extension_id.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/layout/box_layout.h"

namespace agents {

namespace {

// Default spacing between agent buttons in the tab strip before
// UpdateButtonBorders() supplies the frame's vertical inset (6px on non-touch
// desktop, matching TabStripGlicButton's left border inset).
constexpr int kDefaultTabStripButtonSpacing = 6;

}  // namespace

AgentToolbarButtonsContainer::AgentToolbarButtonsContainer(
    BrowserWindowInterface* browser,
    AgentService& agent_service,
    Style style)
    : browser_(browser),
      agent_service_(agent_service),
      style_(style),
      flyout_(browser) {
  const int between_child_spacing =
      style_ == Style::kTabStrip
          ? kDefaultTabStripButtonSpacing
          : GetLayoutConstant(LayoutConstant::kToolbarIconDefaultMargin);
  layout_manager_ = SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(),
      between_child_spacing));
  layout_manager_->set_cross_axis_alignment(
      views::BoxLayout::CrossAxisAlignment::kCenter);
  if (style_ == Style::kTabStrip) {
    notification_center_button_ =
        AddChildView(std::make_unique<AgentNotificationCenterTabStripButton>(
            browser_, views::Button::PressedCallback(), base::DoNothing()));
  } else {
    notification_center_button_ =
        AddChildView(std::make_unique<AgentNotificationCenterToolbarButton>(
            views::Button::PressedCallback(), base::DoNothing()));
  }
  notification_center_button_->GetLabelButton()->SetVisible(false);
  UpdateButtons();
  UpdateVisibility();
  agent_service_observation_.Observe(&agent_service);
}

AgentToolbarButtonsContainer::~AgentToolbarButtonsContainer() {
  // Clear the raw pointers before destroying the buttons, since the agent
  // buttons refer to this container.
  buttons_.clear();
  notification_center_button_ = nullptr;
  RemoveAllChildViews();
}

void AgentToolbarButtonsContainer::SetCanShow(bool can_show) {
  if (can_show_ == can_show) {
    return;
  }
  can_show_ = can_show;
  UpdateVisibility();
  PreferredSizeChanged();
}

void AgentToolbarButtonsContainer::UpdateButtonBorders(
    const gfx::Insets& border_insets) {
  if (style_ != Style::kTabStrip || button_border_insets_ == border_insets) {
    return;
  }
  button_border_insets_ = border_insets;
  layout_manager_->set_between_child_spacing(
      border_insets.top() > 0 ? border_insets.top()
                              : kDefaultTabStripButtonSpacing);
  for (AgentButtonBase* button : buttons_) {
    button->UpdateButtonBorder(button_border_insets_);
  }
  notification_center_button_->UpdateButtonBorder(button_border_insets_);
  PreferredSizeChanged();
}

void AgentToolbarButtonsContainer::SetFlyoutArrow(
    views::BubbleBorder::Arrow arrow) {
  flyout_.SetArrow(arrow);
}

void AgentToolbarButtonsContainer::SetNotificationCenterButtonEdge(
    NotificationCenterButtonEdge edge) {
  if (notification_center_button_edge_ == edge) {
    return;
  }
  notification_center_button_edge_ = edge;
  UpdateNotificationCenterButtonPosition();
}

void AgentToolbarButtonsContainer::ShowFlyout(AgentButtonBase* button,
                                              bool persistent) {
  agent_service_->MarkConversationsSeen(button->extension_id());
  if (persistent) {
    flyout_.Show(button->GetLabelButton(), button->extension_id());
  } else {
    flyout_.ShowForHover(button->GetLabelButton(), button->extension_id());
  }
}

void AgentToolbarButtonsContainer::ToggleFlyout(AgentButtonBase* button) {
  if (flyout_.IsShowingFor(AgentFlyoutBubbleController::Target::ForAgent(
          button->extension_id())) &&
      !flyout_.is_showing_for_hover()) {
    CloseFlyout();
    return;
  }
  ShowFlyout(button, /*persistent=*/true);
}

bool AgentToolbarButtonsContainer::IsPersistentFlyoutShowingOrRecentlyDismissed(
    const extensions::ExtensionId& extension_id) const {
  const AgentFlyoutBubbleController::Target target =
      AgentFlyoutBubbleController::Target::ForAgent(extension_id);
  return (flyout_.IsShowingFor(target) && !flyout_.is_showing_for_hover()) ||
         flyout_.WasRecentlyClosedByDeactivation(target);
}

void AgentToolbarButtonsContainer::NotifyFlyoutAction(
    const extensions::ExtensionId& extension_id,
    const AgentService::FlyoutAction& action) {
  agent_service_->NotifyFlyoutAction(extension_id, action);
}

void AgentToolbarButtonsContainer::MarkConversationsSeen(
    const extensions::ExtensionId& extension_id) {
  agent_service_->MarkConversationsSeen(extension_id);
}

void AgentToolbarButtonsContainer::CloseFlyout() {
  for (AgentButtonBase* button : buttons_) {
    button->CancelPendingFlyout();
  }
  flyout_.Close();
}

bool AgentToolbarButtonsContainer::HasButtonFor(
    const extensions::ExtensionId& extension_id) const {
  return std::ranges::any_of(buttons_, [&](const AgentButtonBase* button) {
    return button->extension_id() == extension_id;
  });
}

void AgentToolbarButtonsContainer::SetActiveSidePanelExtensionId(
    std::optional<extensions::ExtensionId> extension_id) {
  if (active_side_panel_extension_id_ == extension_id) {
    return;
  }
  active_side_panel_extension_id_ = std::move(extension_id);
  UpdateActiveSidePanelButton();
}

void AgentToolbarButtonsContainer::ClearActiveSidePanelExtensionId(
    const extensions::ExtensionId& extension_id) {
  if (active_side_panel_extension_id_ == extension_id) {
    SetActiveSidePanelExtensionId(std::nullopt);
  }
}

void AgentToolbarButtonsContainer::VisibilityChanged(views::View* starting_from,
                                                     bool is_visible) {
  views::View::VisibilityChanged(starting_from, is_visible);
  MaybeCloseFlyoutWhenHidden();
}

void AgentToolbarButtonsContainer::OnBoundsChanged(
    const gfx::Rect& previous_bounds) {
  views::View::OnBoundsChanged(previous_bounds);
  MaybeCloseFlyoutWhenHidden();
}

void AgentToolbarButtonsContainer::UpdateVisibility() {
  SetVisible(can_show_ &&
             (!buttons_.empty() ||
              notification_center_button_->GetLabelButton()->GetVisible()));
}

void AgentToolbarButtonsContainer::MaybeCloseFlyoutWhenHidden() {
  if (IsDrawn() && !bounds().IsEmpty()) {
    return;
  }
  CloseFlyout();
}

void AgentToolbarButtonsContainer::OnAgentsChanged() {
  UpdateButtons();
}

void AgentToolbarButtonsContainer::UpdateButtons() {
  const std::vector<Agent>& agents = agent_service_->agents();
  const bool same_agents = std::ranges::equal(
      agents, buttons_, [](const Agent& agent, const AgentButtonBase* button) {
        return agent.extension_id == button->extension_id();
      });
  if (same_agents) {
    for (size_t i = 0; i < agents.size(); ++i) {
      buttons_[i]->UpdateFromAgent(agents[i]);
    }
    return;
  }
  // The flyout may be anchored to a button that is about to be removed.
  CloseFlyout();
  // Remove only the agent buttons, so that the notification center button
  // stays.
  for (raw_ptr<AgentButtonBase>& button : std::exchange(buttons_, {})) {
    RemoveChildViewT(button.ExtractAsDangling()->GetLabelButton());
  }
  for (const Agent& agent : agents) {
    if (style_ == Style::kTabStrip) {
      auto* button = AddChildView(
          std::make_unique<AgentTabStripButton>(browser_, agent, *this));
      if (!button_border_insets_.IsEmpty()) {
        button->UpdateButtonBorder(button_border_insets_);
      }
      buttons_.push_back(button);
    } else {
      auto* button = AddChildView(
          std::make_unique<AgentToolbarButton>(browser_, agent, *this));
      buttons_.push_back(button);
    }
  }
  UpdateNotificationCenterButtonPosition();
  UpdateVisibility();
  UpdateActiveSidePanelButton();
  PreferredSizeChanged();
}

void AgentToolbarButtonsContainer::UpdateActiveSidePanelButton() {
  for (AgentButtonBase* button : buttons_) {
    button->SetSidePanelActive(active_side_panel_extension_id_.has_value() &&
                               button->extension_id() ==
                                   *active_side_panel_extension_id_);
  }
}

void AgentToolbarButtonsContainer::UpdateNotificationCenterButtonPosition() {
  switch (notification_center_button_edge_) {
    case NotificationCenterButtonEdge::kLeading:
      ReorderChildView(notification_center_button_->GetLabelButton(), 0);
      return;
    case NotificationCenterButtonEdge::kTrailing:
      ReorderChildView(notification_center_button_->GetLabelButton(),
                       children().size());
      return;
  }
}

BEGIN_METADATA(AgentToolbarButtonsContainer)
END_METADATA

}  // namespace agents
