// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_TASK_PERMISSION_REQUEST_H_
#define CHROME_BROWSER_AGENTS_AGENT_TASK_PERMISSION_REQUEST_H_

#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "ui/base/models/image_model.h"
#include "url/origin.h"

namespace agents {

// A tab that an agent asks to read or actuate during a task. Chrome fills this
// in from its own tab state, never from agent-provided strings, so the user
// sees the tab's real title and origin.
struct AgentTaskPermissionTab {
  std::u16string title;
  url::Origin origin;
};

// What an agent asks to access when it starts a task. The permission prompt
// shows this to the user, who either allows or denies all of it.
//
// TODO(romanarora): Fill this in from AgentPermissionsManager once the
// startTask() / BiDi session.setAcl() contract is settled.
struct AgentTaskPermissionRequest {
  AgentTaskPermissionRequest();
  AgentTaskPermissionRequest(const AgentTaskPermissionRequest&);
  AgentTaskPermissionRequest& operator=(const AgentTaskPermissionRequest&);
  AgentTaskPermissionRequest(AgentTaskPermissionRequest&&) noexcept;
  AgentTaskPermissionRequest& operator=(AgentTaskPermissionRequest&&) noexcept;
  ~AgentTaskPermissionRequest();

  // From the agent's extension.
  std::u16string agent_title;
  ui::ImageModel agent_icon;

  // Untrusted text supplied by the agent.
  std::u16string task_title;
  std::u16string task_description;

  // Tabs the agent may read (screenshots) but not actuate.
  std::vector<AgentTaskPermissionTab> read_tabs;
  // Tabs the agent may read and actuate.
  std::vector<AgentTaskPermissionTab> write_tabs;
  // Origins the agent may navigate to.
  std::vector<url::Origin> allowed_origins;
};

// How the user responded to an AgentTaskPermissionRequest.
enum class AgentTaskPermissionDecision {
  // The user allowed the task.
  kAllowed,
  // The user explicitly denied the task.
  kDenied,
  // The prompt closed without an explicit choice, e.g. the window closed.
  // Treated as a denial.
  kDismissed,
};

using AgentTaskPermissionCallback =
    base::OnceCallback<void(AgentTaskPermissionDecision)>;

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_TASK_PERMISSION_REQUEST_H_
