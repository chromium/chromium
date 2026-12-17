// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_AGENT_PERMISSION_PROMPT_AGENT_PERMISSION_PROMPT_UI_H_
#define CHROME_BROWSER_UI_WEBUI_AGENT_PERMISSION_PROMPT_AGENT_PERMISSION_PROMPT_UI_H_

#include <memory>

#include "chrome/browser/ui/webui/agent_permission_prompt/agent_permission_prompt.mojom.h"
#include "content/public/browser/webui_config.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "ui/webui/mojo_web_ui_controller.h"

namespace content {
class BrowserContext;
class WebUI;
}  // namespace content

class AgentPermissionPromptPageHandler;
class AgentPermissionPromptUI;

// WebUIConfig for chrome://agent-permission-prompt/, gated on regular profiles,
// features::kAgents, and features::kAgentsPermissionElement.
class AgentPermissionPromptUIConfig
    : public content::DefaultWebUIConfig<AgentPermissionPromptUI> {
 public:
  AgentPermissionPromptUIConfig();

  // content::WebUIConfig:
  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
};

// WebUIController for chrome://agent-permission-prompt/, which hosts the
// browser-rendered permission prompt UI for <chrome-agent-permission>.
class AgentPermissionPromptUI
    : public ui::MojoWebUIController,
      public agent_permission_prompt::mojom::PageHandlerFactory {
 public:
  explicit AgentPermissionPromptUI(content::WebUI* web_ui);
  AgentPermissionPromptUI(const AgentPermissionPromptUI&) = delete;
  AgentPermissionPromptUI& operator=(const AgentPermissionPromptUI&) = delete;
  ~AgentPermissionPromptUI() override;

  void BindInterface(
      mojo::PendingReceiver<agent_permission_prompt::mojom::PageHandlerFactory>
          receiver);

 private:
  // agent_permission_prompt::mojom::PageHandlerFactory:
  void CreatePageHandler(
      mojo::PendingRemote<agent_permission_prompt::mojom::Page> page,
      mojo::PendingReceiver<agent_permission_prompt::mojom::PageHandler>
          receiver) override;

  std::unique_ptr<AgentPermissionPromptPageHandler> page_handler_;
  mojo::Receiver<agent_permission_prompt::mojom::PageHandlerFactory>
      page_factory_receiver_{this};

  WEB_UI_CONTROLLER_TYPE_DECL();
};

#endif  // CHROME_BROWSER_UI_WEBUI_AGENT_PERMISSION_PROMPT_AGENT_PERMISSION_PROMPT_UI_H_
