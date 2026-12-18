// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_notification_center_button_base.h"

#include "base/notimplemented.h"
#include "chrome/browser/ui/views/agents/agent_conversation_summary.h"

namespace agents {

AgentNotificationCenterButtonBase::AgentNotificationCenterButtonBase(
    base::RepeatingClosure press_started_callback) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
}

AgentNotificationCenterButtonBase::~AgentNotificationCenterButtonBase() =
    default;

Agent::Status AgentNotificationCenterButtonBase::GetDisplayState() const {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
  return Agent::Status::kIdle;
}

void AgentNotificationCenterButtonBase::UpdateFromSummary(
    const AgentConversationSummary& summary) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
}

void AgentNotificationCenterButtonBase::InitLabelButton() {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
}

void AgentNotificationCenterButtonBase::UpdateStatusIcon() {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
}

void AgentNotificationCenterButtonBase::LayoutSpinner(
    const gfx::Rect& icon_bounds) {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
}

void AgentNotificationCenterButtonBase::HandlePressStarted() {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
}

void AgentNotificationCenterButtonBase::UpdateSpinnerAnimation() {
  // TODO(crbug.com/597891133): Implement.
  NOTIMPLEMENTED();
}

}  // namespace agents
