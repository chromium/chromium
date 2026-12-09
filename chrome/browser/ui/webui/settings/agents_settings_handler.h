// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_AGENTS_SETTINGS_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_AGENTS_SETTINGS_HANDLER_H_

#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/ui/webui/settings/settings_page_ui_handler.h"

class Profile;

namespace base {
class ListValue;
}  // namespace base

namespace settings {

// WebUI message handler for the `chrome://settings/ai/agents` subpage.
class AgentsSettingsHandler : public SettingsPageUIHandler,
                              public agents::AgentService::Observer {
 public:
  explicit AgentsSettingsHandler(Profile* profile);

  AgentsSettingsHandler(const AgentsSettingsHandler&) = delete;
  AgentsSettingsHandler& operator=(const AgentsSettingsHandler&) = delete;

  ~AgentsSettingsHandler() override;

  // SettingsPageUIHandler:
  void RegisterMessages() override;
  void OnJavascriptAllowed() override;
  void OnJavascriptDisallowed() override;

  // agents::AgentService::Observer:
  void OnAgentsChanged() override;
  void OnAutoApprovePermissionsChanged(bool auto_approve) override;

 private:
  void HandleGetAutoApprovePermissions(const base::ListValue& args);
  void HandleSetAutoApprovePermissions(const base::ListValue& args);

  const raw_ref<Profile> profile_;
  base::ScopedObservation<agents::AgentService, agents::AgentService::Observer>
      agent_service_observation_{this};
};

}  // namespace settings

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_AGENTS_SETTINGS_HANDLER_H_
