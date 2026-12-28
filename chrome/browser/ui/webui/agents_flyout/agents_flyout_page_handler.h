// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_AGENTS_FLYOUT_AGENTS_FLYOUT_PAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_AGENTS_FLYOUT_AGENTS_FLYOUT_PAGE_HANDLER_H_

#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/ui/webui/agents_flyout/agents_flyout.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"

class Profile;

// Serves agents data from agents::AgentService to the agents flyout WebUI.
class AgentsFlyoutPageHandler : public agents_flyout::mojom::PageHandler,
                                public agents::AgentService::Observer {
 public:
  AgentsFlyoutPageHandler(
      mojo::PendingRemote<agents_flyout::mojom::Page> page,
      mojo::PendingReceiver<agents_flyout::mojom::PageHandler> receiver,
      Profile& profile,
      base::RepeatingClosure show_ui_callback,
      base::RepeatingClosure close_ui_callback,
      base::RepeatingCallback<std::optional<int>()> get_active_tab_id_callback);
  AgentsFlyoutPageHandler(const AgentsFlyoutPageHandler&) = delete;
  AgentsFlyoutPageHandler& operator=(const AgentsFlyoutPageHandler&) = delete;
  ~AgentsFlyoutPageHandler() override;

  // agents_flyout::mojom::PageHandler:
  void GetAgents(GetAgentsCallback callback) override;
  void ShowUI() override;
  void NewConversation(const std::string& extension_id) override;
  void ChatAboutTab(const std::string& extension_id) override;
  void OpenConversation(const std::string& extension_id,
                        const std::string& conversation_id) override;
  void OpenShortcut(const std::string& extension_id,
                    const std::string& shortcut_id) override;
  void ClickNotification(const std::string& extension_id,
                         const std::string& notification_id) override;

  // agents::AgentService::Observer:
  void OnAgentsChanged() override;

 private:
  // Forwards `action` to the agent backed by `extension_id`, then closes the
  // WebUI.
  void NotifyFlyoutActionAndClose(const std::string& extension_id,
                                  agents::AgentService::FlyoutAction action);

  mojo::Remote<agents_flyout::mojom::Page> page_;
  mojo::Receiver<agents_flyout::mojom::PageHandler> receiver_;
  // Owns the WebUI, which owns this.
  const raw_ref<Profile> profile_;
  // Shows the WebUI in its embedder, if any.
  base::RepeatingClosure show_ui_callback_;
  // Closes the WebUI in its embedder, if any.
  base::RepeatingClosure close_ui_callback_;
  // Returns the extension API ID of the active tab in the WebUI's window, if
  // any.
  base::RepeatingCallback<std::optional<int>()> get_active_tab_id_callback_;
  base::ScopedObservation<agents::AgentService, agents::AgentService::Observer>
      agent_service_observation_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_AGENTS_FLYOUT_AGENTS_FLYOUT_PAGE_HANDLER_H_
