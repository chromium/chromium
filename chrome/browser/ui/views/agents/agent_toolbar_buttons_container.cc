// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"
#include "extensions/common/extension_id.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view_utils.h"

namespace agents {

AgentToolbarButtonsContainer::AgentToolbarButtonsContainer(
    BrowserWindowInterface* browser,
    AgentService& agent_service)
    : browser_(browser), agent_service_(agent_service), flyout_(browser) {
  // Space the buttons like other toolbar buttons.
  SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(),
      GetLayoutConstant(LayoutConstant::kToolbarIconDefaultMargin)));
  UpdateButtons();
  SetVisible(!children().empty());
  agent_service_observation_.Observe(&agent_service);
}

AgentToolbarButtonsContainer::~AgentToolbarButtonsContainer() {
  // The buttons refer to this container, so destroy them first.
  RemoveAllChildViews();
}

void AgentToolbarButtonsContainer::ShowFlyout(AgentToolbarButton* button) {
  agent_service_->MarkConversationsSeen(button->extension_id());
  flyout_.ShowForHover(button, button->extension_id());
}

void AgentToolbarButtonsContainer::MarkConversationsSeen(
    const extensions::ExtensionId& extension_id) {
  agent_service_->MarkConversationsSeen(extension_id);
}

void AgentToolbarButtonsContainer::CloseFlyout() {
  flyout_.Close();
}

bool AgentToolbarButtonsContainer::HasButtonFor(
    const extensions::ExtensionId& extension_id) const {
  return std::ranges::any_of(children(), [&](const views::View* view) {
    return views::AsViewClass<AgentToolbarButton>(view)->extension_id() ==
           extension_id;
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

void AgentToolbarButtonsContainer::MaybeCloseFlyoutWhenHidden() {
  if (IsDrawn() && !bounds().IsEmpty()) {
    return;
  }
  for (views::View* child : children()) {
    views::AsViewClass<AgentToolbarButton>(child)->CancelPendingFlyout();
  }
  CloseFlyout();
}

void AgentToolbarButtonsContainer::OnAgentsChanged() {
  UpdateButtons();
}

void AgentToolbarButtonsContainer::UpdateButtons() {
  const std::vector<Agent>& agents = agent_service_->agents();
  // Only used before RemoveAllChildViews() below invalidates it.
  const auto& buttons = children();
  const bool same_agents = std::ranges::equal(
      agents, buttons, [](const Agent& agent, const views::View* view) {
        return agent.extension_id ==
               views::AsViewClass<AgentToolbarButton>(view)->extension_id();
      });
  if (same_agents) {
    for (size_t i = 0; i < agents.size(); ++i) {
      views::AsViewClass<AgentToolbarButton>(buttons[i])
          ->UpdateFromAgent(agents[i]);
    }
    return;
  }
  // The flyout may be anchored to a button that is about to be removed.
  CloseFlyout();
  RemoveAllChildViews();
  for (const Agent& agent : agents) {
    AddChildView(std::make_unique<AgentToolbarButton>(browser_, agent, *this));
  }
  SetVisible(!agents.empty());
  UpdateActiveSidePanelButton();
  PreferredSizeChanged();
}

void AgentToolbarButtonsContainer::UpdateActiveSidePanelButton() {
  for (views::View* child : children()) {
    auto* button = views::AsViewClass<AgentToolbarButton>(child);
    button->SetSidePanelActive(active_side_panel_extension_id_.has_value() &&
                               button->extension_id() ==
                                   *active_side_panel_extension_id_);
  }
}

BEGIN_METADATA(AgentToolbarButtonsContainer)
END_METADATA

}  // namespace agents
