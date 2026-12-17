// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_AGENT_PERMISSION_PROMPT_AGENT_PERMISSION_PROMPT_PAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_AGENT_PERMISSION_PROMPT_AGENT_PERMISSION_PROMPT_PAGE_HANDLER_H_

#include <stdint.h>

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/agents/permissions/chrome_permission_prompt_state.h"
#include "chrome/browser/ui/webui/agent_permission_prompt/agent_permission_prompt.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

namespace content {
class WebContents;
}  // namespace content

namespace gfx {
class Size;
}  // namespace gfx

// Mojo PageHandler for chrome://agent-permission-prompt/, bridging
// ChromePermissionPromptState updates and user decisions with the WebUI page.
class AgentPermissionPromptPageHandler
    : public agent_permission_prompt::mojom::PageHandler,
      public agents::ChromePermissionPromptState::Observer {
 public:
  AgentPermissionPromptPageHandler(
      content::WebContents* web_contents,
      mojo::PendingRemote<agent_permission_prompt::mojom::Page> page,
      mojo::PendingReceiver<agent_permission_prompt::mojom::PageHandler>
          receiver);
  AgentPermissionPromptPageHandler(const AgentPermissionPromptPageHandler&) =
      delete;
  AgentPermissionPromptPageHandler& operator=(
      const AgentPermissionPromptPageHandler&) = delete;
  ~AgentPermissionPromptPageHandler() override;

  // agent_permission_prompt::mojom::PageHandler:
  void GetState(GetStateCallback callback) override;
  void Approve(
      uint64_t request_id,
      agent_permission_prompt::mojom::ApprovedPermissionsPtr approved) override;
  void Deny(uint64_t request_id) override;
  void SetPreferredSize(const gfx::Size& size) override;

  // agents::ChromePermissionPromptState::Observer:
  void OnPromptStateChanged() override;

 private:
  agents::ChromePermissionPromptState* GetPromptState();
  agent_permission_prompt::mojom::PromptStatePtr BuildPromptState();

  // Outlives `this` because `this` is owned by `AgentPermissionPromptUI`,
  // which is owned by `web_contents_`'s WebUI.
  raw_ptr<content::WebContents> web_contents_;
  mojo::Remote<agent_permission_prompt::mojom::Page> page_;
  mojo::Receiver<agent_permission_prompt::mojom::PageHandler> receiver_;
  base::ScopedObservation<agents::ChromePermissionPromptState,
                          agents::ChromePermissionPromptState::Observer>
      observation_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_AGENT_PERMISSION_PROMPT_AGENT_PERMISSION_PROMPT_PAGE_HANDLER_H_
