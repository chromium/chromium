// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_TASK_PERMISSION_REQUEST_H_
#define CHROME_BROWSER_AGENTS_AGENT_TASK_PERMISSION_REQUEST_H_

#include <string>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/callback_forward.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/models/image_model.h"
#include "url/origin.h"

namespace agents {

// A tab that an agent asks to read or actuate during a task. Chrome fills this
// in from its own tab state, never from agent-provided strings, so the user
// sees the tab's real title, origin, and favicon.
struct AgentTaskPermissionTab {
  AgentTaskPermissionTab();
  AgentTaskPermissionTab(const AgentTaskPermissionTab&);
  AgentTaskPermissionTab& operator=(const AgentTaskPermissionTab&);
  AgentTaskPermissionTab(AgentTaskPermissionTab&&) noexcept;
  AgentTaskPermissionTab& operator=(AgentTaskPermissionTab&&) noexcept;
  ~AgentTaskPermissionTab();

  tabs::TabHandle handle;
  std::u16string title;
  url::Origin origin;
  ui::ImageModel favicon;
};

// What an agent asks to access when it starts or updates a task. The permission
// prompt displays these tabs and origins to the user, who may allow (optionally
// deselecting tabs or adjusting per-tab read/write access) or deny the request.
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

  // Tabs the agent asks to read (screenshots) but not actuate.
  std::vector<AgentTaskPermissionTab> read_tabs;
  // Tabs the agent asks to read and actuate.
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

// The user's decision together with the approved per-tab access selection.
struct AgentTaskPermissionResult {
  AgentTaskPermissionResult();
  AgentTaskPermissionResult(const AgentTaskPermissionResult&);
  AgentTaskPermissionResult& operator=(const AgentTaskPermissionResult&);
  AgentTaskPermissionResult(AgentTaskPermissionResult&&) noexcept;
  AgentTaskPermissionResult& operator=(AgentTaskPermissionResult&&) noexcept;
  ~AgentTaskPermissionResult();

  AgentTaskPermissionDecision decision =
      AgentTaskPermissionDecision::kDismissed;
  // Populated when `decision == kAllowed`: the tabs the user approved for
  // read-only access or read-and-write access.
  base::flat_set<tabs::TabHandle> allowed_read_tabs;
  base::flat_set<tabs::TabHandle> allowed_write_tabs;
};

using AgentTaskPermissionCallback =
    base::OnceCallback<void(AgentTaskPermissionResult)>;

}  // namespace agents

#endif  // CHROME_BROWSER_AGENTS_AGENT_TASK_PERMISSION_REQUEST_H_
