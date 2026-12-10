// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_AGENT_PERMISSION_PROMPT_AGENT_PERMISSION_PROMPT_UI_H_
#define CHROME_BROWSER_UI_WEBUI_AGENT_PERMISSION_PROMPT_AGENT_PERMISSION_PROMPT_UI_H_

#include "content/public/browser/webui_config.h"
#include "ui/webui/mojo_web_ui_controller.h"

namespace content {
class BrowserContext;
class WebUI;
}  // namespace content

class AgentPermissionPromptUI;

// WebUIConfig for chrome://agent-permission-prompt/, gated on regular profiles
// and features::kAgents.
class AgentPermissionPromptUIConfig
    : public content::DefaultWebUIConfig<AgentPermissionPromptUI> {
 public:
  AgentPermissionPromptUIConfig();

  // content::WebUIConfig:
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
};

// WebUIController for chrome://agent-permission-prompt/, which hosts the
// browser-rendered permission prompt UI for <chrome-agent-permission>.
class AgentPermissionPromptUI : public ui::MojoWebUIController {
 public:
  explicit AgentPermissionPromptUI(content::WebUI* web_ui);
  AgentPermissionPromptUI(const AgentPermissionPromptUI&) = delete;
  AgentPermissionPromptUI& operator=(const AgentPermissionPromptUI&) = delete;
  ~AgentPermissionPromptUI() override;

 private:
  WEB_UI_CONTROLLER_TYPE_DECL();
};

#endif  // CHROME_BROWSER_UI_WEBUI_AGENT_PERMISSION_PROMPT_AGENT_PERMISSION_PROMPT_UI_H_
