// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"

#include <memory>

#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view_utils.h"

namespace agents {

AgentToolbarButtonsContainer::AgentToolbarButtonsContainer(
    BrowserWindowInterface* browser,
    const AgentService& agent_service)
    : flyout_(browser) {
  // Space the buttons like other toolbar buttons.
  SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(),
      GetLayoutConstant(LayoutConstant::kToolbarIconDefaultMargin)));
  // TODO(erikchen): Update the buttons when agents are added or removed.
  for (const Agent& agent : agent_service.agents()) {
    AddChildView(std::make_unique<AgentToolbarButton>(browser, agent, *this));
  }
}

AgentToolbarButtonsContainer::~AgentToolbarButtonsContainer() {
  // The buttons refer to this container, so destroy them first.
  RemoveAllChildViews();
}

void AgentToolbarButtonsContainer::ShowFlyout(AgentToolbarButton* button) {
  flyout_.ShowForHover(button, button->extension_id());
}

void AgentToolbarButtonsContainer::CloseFlyout() {
  flyout_.Close();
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

BEGIN_METADATA(AgentToolbarButtonsContainer)
END_METADATA

}  // namespace agents
