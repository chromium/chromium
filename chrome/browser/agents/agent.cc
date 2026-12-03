// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent.h"

#include <utility>

#include "components/vector_icons/vector_icons.h"
#include "ui/color/color_id.h"

namespace agents {

Agent::Conversation::Conversation() = default;
Agent::Conversation::Conversation(const Conversation&) = default;
Agent::Conversation& Agent::Conversation::operator=(const Conversation&) =
    default;
Agent::Conversation::Conversation(Conversation&&) = default;
Agent::Conversation& Agent::Conversation::operator=(Conversation&&) = default;
Agent::Conversation::~Conversation() = default;

Agent::Shortcut::Shortcut() = default;
Agent::Shortcut::Shortcut(const Shortcut&) = default;
Agent::Shortcut& Agent::Shortcut::operator=(const Shortcut&) = default;
Agent::Shortcut::Shortcut(Shortcut&&) = default;
Agent::Shortcut& Agent::Shortcut::operator=(Shortcut&&) = default;
Agent::Shortcut::~Shortcut() = default;

// static
ui::ImageModel Agent::GetPlaceholderIcon() {
  return ui::ImageModel::FromVectorIcon(vector_icons::kExtensionFilledIcon,
                                        ui::kColorIcon);
}

Agent::Agent(extensions::ExtensionId extension_id)
    : extension_id(std::move(extension_id)) {}
Agent::Agent(const Agent&) = default;
Agent& Agent::operator=(const Agent&) = default;
Agent::Agent(Agent&&) = default;
Agent& Agent::operator=(Agent&&) = default;
Agent::~Agent() = default;

}  // namespace agents
