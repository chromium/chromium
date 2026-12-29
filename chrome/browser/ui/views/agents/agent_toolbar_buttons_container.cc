// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_toolbar_buttons_container.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/views/agents/agent_button_base.h"
#include "chrome/browser/ui/views/agents/agent_conversation_summary.h"
#include "chrome/browser/ui/views/agents/agent_flyout_bubble_controller.h"
#include "chrome/browser/ui/views/agents/agent_notification_center_button_base.h"
#include "chrome/browser/ui/views/agents/agent_notification_center_tab_strip_button.h"
#include "chrome/browser/ui/views/agents/agent_notification_center_toolbar_button.h"
#include "chrome/browser/ui/views/agents/agent_tab_strip_button.h"
#include "chrome/browser/ui/views/agents/agent_toolbar_button.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "extensions/common/extension_id.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/bubble/bubble_anchor.h"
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
  // Unretained is safe because this container owns the notification center
  // button.
  auto pressed_callback = base::BindRepeating(
      &AgentToolbarButtonsContainer::HandleNotificationCenterButtonPressed,
      base::Unretained(this));
  auto press_started_callback = base::BindRepeating(
      &AgentToolbarButtonsContainer::HandleNotificationCenterButtonPressStarted,
      base::Unretained(this));
  if (style_ == Style::kTabStrip) {
    notification_center_button_ =
        AddChildView(std::make_unique<AgentNotificationCenterTabStripButton>(
            browser_, std::move(pressed_callback),
            std::move(press_started_callback)));
  } else {
    notification_center_button_ =
        AddChildView(std::make_unique<AgentNotificationCenterToolbarButton>(
            std::move(pressed_callback), std::move(press_started_callback)));
  }
  notification_center_button_->GetLabelButton()->SetVisible(false);
  Profile* profile = browser_ ? browser_->GetProfile() : nullptr;
  PrefService* pref_service = profile ? profile->GetPrefs() : nullptr;
  show_notification_center_button_ =
      prefs::ShouldShowNotificationCenterButton(pref_service);
  if (pref_service) {
    pref_change_registrar_.Init(pref_service);
    // Unretained is safe because this container owns the registrar.
    pref_change_registrar_.Add(
        prefs::kAgentsShowNotificationCenterButton,
        base::BindRepeating(&AgentToolbarButtonsContainer::
                                UpdateNotificationCenterButtonPreference,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        prefs::kAgentsUnpinnedExtensionIds,
        base::BindRepeating(
            &AgentToolbarButtonsContainer::UpdateButtonVisibilities,
            base::Unretained(this)));
  }
  UpdateButtons();
  UpdateVisibility();
  agent_service_observation_.Observe(&agent_service);
  if (AgentNotificationManager* notification_manager =
          agent_service.GetNotificationManager()) {
    notification_manager_observation_.Observe(notification_manager);
  }
}

AgentToolbarButtonsContainer::~AgentToolbarButtonsContainer() {
  notification_manager_observation_.Reset();
  agent_service_observation_.Reset();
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
  if (persistent) {
    flyout_.Show(views::BubbleAnchor(button->GetLabelButton()),
                 button->extension_id());
  } else {
    flyout_.ShowForHover(views::BubbleAnchor(button->GetLabelButton()),
                         button->extension_id());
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
  return IsPersistentFlyoutShowingOrRecentlyDismissed(
      AgentFlyoutBubbleController::Target::ForAgent(extension_id));
}

bool AgentToolbarButtonsContainer::IsPersistentFlyoutShowingOrRecentlyDismissed(
    const AgentFlyoutBubbleController::Target& target) const {
  return (flyout_.IsShowingFor(target) && !flyout_.is_showing_for_hover() &&
          !flyout_.is_showing_for_notification()) ||
         flyout_.WasRecentlyClosedByDeactivation(target);
}

void AgentToolbarButtonsContainer::NotifyFlyoutAction(
    const extensions::ExtensionId& extension_id,
    const AgentService::FlyoutAction& action) {
  agent_service_->NotifyFlyoutAction(extension_id, action);
}

void AgentToolbarButtonsContainer::NotifyEntryPointAction(
    const extensions::ExtensionId& extension_id,
    const AgentService::EntryPointAction& action) {
  agent_service_->NotifyEntryPointAction(extension_id, action);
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

void AgentToolbarButtonsContainer::CloseFlyoutForAgent(
    const extensions::ExtensionId& extension_id) {
  if (flyout_.IsShowingFor(
          AgentFlyoutBubbleController::Target::ForAgent(extension_id))) {
    flyout_.Close();
  }
}

bool AgentToolbarButtonsContainer::HandlesAgent(
    const extensions::ExtensionId& extension_id) const {
  return agent_service_->GetAgent(extension_id) != nullptr;
}

const std::optional<extensions::ExtensionId>&
AgentToolbarButtonsContainer::GetActiveSidePanelExtensionId() const {
  return active_side_panel_extension_id_;
}

void AgentToolbarButtonsContainer::SetActiveSidePanelExtensionId(
    std::optional<extensions::ExtensionId> extension_id) {
  if (active_side_panel_extension_id_ == extension_id) {
    return;
  }
  active_side_panel_extension_id_ = std::move(extension_id);
  UpdateButtonVisibilities();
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
  const bool has_visible_agent_button =
      std::ranges::any_of(buttons_, [](AgentButtonBase* button) {
        return button->GetLabelButton()->GetVisible();
      });
  SetVisible(can_show_ &&
             (has_visible_agent_button ||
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

void AgentToolbarButtonsContainer::OnNotificationsChanged(
    const extensions::ExtensionId& extension_id) {
  UpdateNotificationCenterButton();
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
    UpdateNotificationCenterButton();
    return;
  }
  const auto active_ids = base::MakeFlatSet<extensions::ExtensionId>(
      agents, {}, &Agent::extension_id);
  CHECK_EQ(active_ids.size(), agents.size());

  auto existing_buttons =
      base::MakeFlatMap<extensions::ExtensionId, AgentButtonBase*>(
          buttons_, {}, [](AgentButtonBase* button) {
            return std::make_pair(button->extension_id(), button);
          });
  // Drop only removed buttons before teardown so surviving buttons remain
  // visible to synchronous observers while `raw_ptr` entries never dangle.
  std::erase_if(buttons_, [&](const AgentButtonBase* button) {
    return !active_ids.contains(button->extension_id());
  });

  for (auto it = existing_buttons.begin(); it != existing_buttons.end();) {
    if (active_ids.contains(it->first)) {
      ++it;
      continue;
    }
    const extensions::ExtensionId removed_id = it->first;
    AgentButtonBase* button = it->second;
    it = existing_buttons.erase(it);
    button->CancelPendingFlyout();
    // Close only the removed agent's flyout here so surviving buttons keep
    // their hover timers; UpdateNotificationCenterButton() handles the
    // all-agents flyout separately.
    CloseFlyoutForAgent(removed_id);
    RemoveChildViewT(button->GetLabelButton());
  }

  const size_t child_index_offset =
      notification_center_button_edge_ == NotificationCenterButtonEdge::kLeading
          ? 1u
          : 0u;
  std::vector<raw_ptr<AgentButtonBase>> new_buttons;
  new_buttons.reserve(agents.size());
  for (size_t i = 0; i < agents.size(); ++i) {
    const Agent& agent = agents[i];
    const size_t child_index = i + child_index_offset;
    if (auto it = existing_buttons.find(agent.extension_id);
        it != existing_buttons.end()) {
      AgentButtonBase* button = it->second;
      button->UpdateFromAgent(agent);
      ReorderChildView(button->GetLabelButton(), child_index);
      new_buttons.push_back(button);
    } else if (style_ == Style::kTabStrip) {
      auto button =
          std::make_unique<AgentTabStripButton>(browser_, agent, *this);
      button->SetShowStatusIndicator(!show_notification_center_button_);
      auto* button_ptr = AddChildViewAt(std::move(button), child_index);
      if (!button_border_insets_.IsEmpty()) {
        button_ptr->UpdateButtonBorder(button_border_insets_);
      }
      new_buttons.push_back(button_ptr);
    } else {
      auto button =
          std::make_unique<AgentToolbarButton>(browser_, agent, *this);
      button->SetShowStatusIndicator(!show_notification_center_button_);
      new_buttons.push_back(AddChildViewAt(std::move(button), child_index));
    }
  }
  buttons_ = std::move(new_buttons);
  UpdateNotificationCenterButtonPosition();
  UpdateNotificationCenterButton();
  UpdateButtonVisibilities();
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

void AgentToolbarButtonsContainer::UpdateNotificationCenterButton() {
  const AgentConversationSummary summary =
      show_notification_center_button_
          ? SummarizeConversations(agent_service_->agents(),
                                   agent_service_->GetNotificationManager())
          : AgentConversationSummary();
  const bool visible = !summary.IsEmpty();
  if (visible) {
    notification_center_button_->UpdateFromSummary(summary);
  } else if (flyout_.IsShowingFor(
                 AgentFlyoutBubbleController::Target::AllAgents())) {
    flyout_.Close();
  }
  views::View* notification_view =
      notification_center_button_->GetLabelButton();
  if (notification_view->GetVisible() == visible) {
    return;
  }
  notification_view->SetVisible(visible);
  if (!visible) {
    notification_center_button_->UpdateFromSummary(summary);
  }
  UpdateVisibility();
  PreferredSizeChanged();
}

void AgentToolbarButtonsContainer::UpdateNotificationCenterButtonPreference() {
  show_notification_center_button_ =
      prefs::ShouldShowNotificationCenterButton(pref_change_registrar_.prefs());
  for (AgentButtonBase* button : buttons_) {
    button->SetShowStatusIndicator(!show_notification_center_button_);
  }
  UpdateNotificationCenterButton();
}

void AgentToolbarButtonsContainer::
    HandleNotificationCenterButtonPressStarted() {
  suppress_next_notification_center_toggle_ =
      IsPersistentFlyoutShowingOrRecentlyDismissed(
          AgentFlyoutBubbleController::Target::AllAgents());
}

void AgentToolbarButtonsContainer::HandleNotificationCenterButtonPressed(
    const ui::Event& event) {
  const bool suppress_toggle =
      std::exchange(suppress_next_notification_center_toggle_, false);
  // A press that dismissed the flyout by deactivating it shouldn't reopen it.
  if (suppress_toggle && (event.IsMouseEvent() || event.IsGestureEvent())) {
    CloseFlyout();
    return;
  }
  // The all-agents flyout is never shown for hover. A press while it shows for
  // a notification makes it persistent instead of closing it.
  if (flyout_.IsShowingFor(AgentFlyoutBubbleController::Target::AllAgents()) &&
      !flyout_.is_showing_for_notification()) {
    CloseFlyout();
    return;
  }
  flyout_.ShowAll(
      views::BubbleAnchor(notification_center_button_->GetLabelButton()));
}

bool AgentToolbarButtonsContainer::ShouldShowAgentButton(
    const extensions::ExtensionId& extension_id) const {
  return prefs::IsAgentPinned(pref_change_registrar_.prefs(), extension_id) ||
         active_side_panel_extension_id_ == extension_id;
}

void AgentToolbarButtonsContainer::UpdateButtonVisibilities() {
  bool any_changed = false;
  for (AgentButtonBase* button : buttons_) {
    const bool should_show = ShouldShowAgentButton(button->extension_id());
    views::LabelButton* label_button = button->GetLabelButton();
    if (label_button->GetVisible() == should_show) {
      continue;
    }
    if (!should_show) {
      button->CancelPendingFlyout();
      CloseFlyoutForAgent(button->extension_id());
    }
    label_button->SetVisible(should_show);
    any_changed = true;
  }
  if (any_changed) {
    UpdateVisibility();
    PreferredSizeChanged();
  }
}

BEGIN_METADATA(AgentToolbarButtonsContainer)
END_METADATA

}  // namespace agents
