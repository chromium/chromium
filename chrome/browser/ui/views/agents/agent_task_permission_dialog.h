// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TASK_PERMISSION_DIALOG_H_
#define CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TASK_PERMISSION_DIALOG_H_

#include <cstddef>
#include <memory>

#include "base/auto_reset.h"
#include "base/functional/callback.h"
#include "chrome/browser/agents/agent_task_permission_request.h"

class BrowserWindowInterface;

namespace ui {
class DialogModel;
}  // namespace ui

namespace agents {

// Maximum lengths of agent-supplied text shown in the dialog. Longer text is
// truncated so an agent can't push the buttons or the tab list out of view.
inline constexpr size_t kMaxAgentTitleLength = 50;
inline constexpr size_t kMaxTaskTitleLength = 100;
inline constexpr size_t kMaxTaskDescriptionLength = 300;
inline constexpr size_t kMaxTabTitleLength = 80;

// Builds the window-modal prompt that asks the user whether an agent may start
// a task with the access in `request`. `callback` runs exactly once: with
// kAllowed or kDenied when the user picks a button, and with kDismissed when
// the dialog closes any other way, including when it is destroyed with its
// window.
std::unique_ptr<ui::DialogModel> CreateAgentTaskPermissionDialogModel(
    AgentTaskPermissionRequest request,
    AgentTaskPermissionCallback callback);

// Shows the dialog built by CreateAgentTaskPermissionDialogModel() as a
// window-modal dialog over `browser`.
void ShowAgentTaskPermissionDialog(BrowserWindowInterface& browser,
                                   AgentTaskPermissionRequest request,
                                   AgentTaskPermissionCallback callback);

using AgentTaskPermissionPromptCallback =
    base::RepeatingCallback<void(AgentTaskPermissionRequest,
                                 AgentTaskPermissionCallback)>;

// Overrides ShowAgentTaskPermissionDialog() for testing.
base::AutoReset<AgentTaskPermissionPromptCallback>
SetPermissionPromptCallbackForTesting(
    AgentTaskPermissionPromptCallback callback);

}  // namespace agents

#endif  // CHROME_BROWSER_UI_VIEWS_AGENTS_AGENT_TASK_PERMISSION_DIALOG_H_
