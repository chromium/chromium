// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_notification_center_button_base.h"

#include <memory>
#include <string>
#include <utility>

#include "base/numerics/safe_conversions.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/ui/views/agents/agent_conversation_summary.h"
#include "chrome/grit/generated_resources.h"
#include "components/vector_icons/vector_icons.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/color/color_id.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/throbber.h"
#include "ui/views/view_class_properties.h"

namespace agents {

namespace {

Agent::Status GetDisplayStateForSummary(
    const AgentConversationSummary& summary) {
  if (summary.needs_human_input_count > 0) {
    return Agent::Status::kNeedsHumanInput;
  }
  if (summary.unseen_failed_count > 0) {
    return Agent::Status::kFailed;
  }
  if (summary.unseen_finished_count > 0) {
    return Agent::Status::kUnseenCompleted;
  }
  if (summary.ongoing_count > 0) {
    return Agent::Status::kOngoing;
  }
  return Agent::Status::kIdle;
}

std::u16string GetLabel(Agent::Status state,
                        const AgentConversationSummary& summary) {
  switch (state) {
    case Agent::Status::kIdle:
      return std::u16string();
    case Agent::Status::kNeedsHumanInput:
      return l10n_util::GetStringUTF16(
          IDS_AGENTS_NOTIFICATION_CENTER_BUTTON_NEEDS_INPUT);
    case Agent::Status::kFailed:
      return l10n_util::GetStringUTF16(
          IDS_AGENTS_NOTIFICATION_CENTER_BUTTON_FAILED);
    case Agent::Status::kUnseenCompleted:
      return l10n_util::GetStringFUTF16Int(
          IDS_AGENTS_NOTIFICATION_CENTER_BUTTON_FINISHED,
          base::checked_cast<int>(summary.unseen_finished_count));
    case Agent::Status::kOngoing:
      return l10n_util::GetStringFUTF16Int(
          IDS_AGENTS_NOTIFICATION_CENTER_BUTTON_WORKING,
          base::checked_cast<int>(summary.ongoing_count));
  }
}

ui::ImageModel GetStatusIcon(Agent::Status state,
                             ui::ColorId color_id,
                             int icon_size) {
  switch (state) {
    case Agent::Status::kIdle:
      return ui::ImageModel();
    case Agent::Status::kNeedsHumanInput:
      return ui::ImageModel::FromVectorIcon(vector_icons::kErrorIcon, color_id,
                                            icon_size);
    case Agent::Status::kFailed:
      return ui::ImageModel::FromVectorIcon(vector_icons::kErrorIcon, color_id,
                                            icon_size);
    case Agent::Status::kUnseenCompleted:
      return ui::ImageModel::FromVectorIcon(vector_icons::kCheckCircleIcon,
                                            color_id, icon_size);
    case Agent::Status::kOngoing:
      // A transparent icon reserves the icon slot for the spinner.
      return ui::ImageModel::FromVectorIcon(vector_icons::kCheckCircleIcon,
                                            SK_ColorTRANSPARENT, icon_size);
  }
}

}  // namespace

AgentNotificationCenterButtonBase::AgentNotificationCenterButtonBase(
    base::RepeatingClosure press_started_callback)
    : press_started_callback_(std::move(press_started_callback)) {}

AgentNotificationCenterButtonBase::~AgentNotificationCenterButtonBase() =
    default;

Agent::Status AgentNotificationCenterButtonBase::GetDisplayState() const {
  return display_state_;
}

void AgentNotificationCenterButtonBase::UpdateFromSummary(
    const AgentConversationSummary& summary) {
  views::LabelButton* button = GetLabelButton();
  const Agent::Status new_state = GetDisplayStateForSummary(summary);
  const std::u16string label = GetLabel(new_state, summary);
  const bool state_changed = new_state != display_state_;
  if (state_changed) {
    // Update the icon before SetText() so ToolbarButton::SetText() computes the
    // corner radius and label side spacing from the final height, rather than
    // resizing during BoxLayout::ApplyLayout().
    display_state_ = new_state;
    UpdateStatusIcon();
  }
  // Set the tooltip first, since an empty label falls back to the tooltip
  // for the accessible name. TabStripControlButton::SetText() doesn't set the
  // accessible name, so set it explicitly.
  button->SetTooltipText(label);
  button->SetText(label);
  button->GetViewAccessibility().SetName(label);
  if (state_changed) {
    UpdateSpinnerAnimation();
  }
}

void AgentNotificationCenterButtonBase::InitLabelButton() {
  // Status icons draw their circle at about 80% of the icon size, while the
  // throbber fills its whole bounds.
  const int spinner_size = base::ClampRound(GetStatusIconSize() * 0.8f);
  spinner_ = GetLabelButton()->AddChildView(
      std::make_unique<views::Throbber>(spinner_size));
  // Paint to a layer so repaints do not invalidate the toolbar and the
  // spinner stays above the LabelButton ink drop layer.
  spinner_->SetPaintToLayer();
  spinner_->layer()->SetFillsBoundsOpaquely(false);
  spinner_->SetCanProcessEventsWithinSubtree(false);
  spinner_->SetProperty(views::kViewIgnoredByLayoutKey, true);
  spinner_->SetVisible(false);
}

void AgentNotificationCenterButtonBase::UpdateStatusIcon() {
  const ui::ColorId color_id = GetStatusIconColorId();
  const ui::ImageModel icon =
      GetStatusIcon(display_state_, color_id, GetStatusIconSize());
  for (auto state :
       {views::Button::STATE_NORMAL, views::Button::STATE_HOVERED,
        views::Button::STATE_PRESSED, views::Button::STATE_DISABLED}) {
    GetLabelButton()->SetImageModel(state, icon);
  }
  spinner_->SetColorId(color_id);
  spinner_->SchedulePaint();
}

void AgentNotificationCenterButtonBase::LayoutSpinner(
    const gfx::Rect& icon_bounds) {
  gfx::Rect spinner_bounds = icon_bounds;
  spinner_bounds.ClampToCenteredSize(spinner_->GetPreferredSize());
  spinner_->SetBoundsRect(spinner_bounds);
}

void AgentNotificationCenterButtonBase::HandlePressStarted() {
  press_started_callback_.Run();
}

void AgentNotificationCenterButtonBase::UpdateSpinnerAnimation() {
  const bool is_working = display_state_ == Agent::Status::kOngoing;
  spinner_->SetVisible(is_working);
  if (is_working && GetLabelButton()->IsDrawn()) {
    spinner_->Start();
  } else {
    spinner_->Stop();
  }
}

void AgentNotificationCenterButtonBase::StopSpinnerAnimation() {
  spinner_->Stop();
}

}  // namespace agents
