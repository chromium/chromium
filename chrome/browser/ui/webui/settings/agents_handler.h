// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_AGENTS_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_AGENTS_HANDLER_H_

#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "base/scoped_observation.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/ui/webui/settings/agents/mojom/agents.mojom.h"
#include "components/prefs/pref_change_registrar.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_prefs_observer.h"
#include "extensions/common/extension_id.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "url/origin.h"

class Profile;

namespace content {
class WebUI;
}  // namespace content

namespace settings {

// Mojo handler for the `chrome://settings/ai/agents` subpage. Exposes the
// profile's enabled agents from `AgentService` and notifies the page when
// agents are added, removed, or their displayed metadata, tab access, or pinned
// state changes.
class AgentsHandler : public settings_agents::mojom::AgentsHandler,
                      public agents::AgentService::Observer,
                      public extensions::ExtensionPrefsObserver {
 public:
  // `profile` and `web_ui` must be non-null and must outlive this
  // `AgentsHandler`.
  AgentsHandler(
      mojo::PendingReceiver<settings_agents::mojom::AgentsHandler> receiver,
      mojo::PendingRemote<settings_agents::mojom::AgentsPage> page,
      Profile* profile,
      content::WebUI* web_ui);
  AgentsHandler(const AgentsHandler&) = delete;
  AgentsHandler& operator=(const AgentsHandler&) = delete;
  ~AgentsHandler() override;

  // Sets a callback to be invoked if the `AgentsHandler` Mojo pipe disconnects.
  void SetDisconnectHandler(base::OnceClosure handler);

  // settings_agents::mojom::AgentsHandler:
  void GetAgents(GetAgentsCallback callback) override;
  void SetTabAccessAllowed(const std::string& agent_id,
                           bool allowed,
                           SetTabAccessAllowedCallback callback) override;
  void SetAgentPinned(const std::string& agent_id,
                      bool pinned,
                      SetAgentPinnedCallback callback) override;
  void GetOriginLists(GetOriginListsCallback callback) override;
  void AddAlwaysAllowedOrigin(const std::string& origin,
                              AddAlwaysAllowedOriginCallback callback) override;
  void RemoveAlwaysAllowedOrigin(
      const url::Origin& origin,
      RemoveAlwaysAllowedOriginCallback callback) override;
  void AddAlwaysDisallowedOrigin(
      const std::string& origin,
      AddAlwaysDisallowedOriginCallback callback) override;
  void RemoveAlwaysDisallowedOrigin(
      const url::Origin& origin,
      RemoveAlwaysDisallowedOriginCallback callback) override;

  // agents::AgentService::Observer:
  void OnAgentsChanged() override;

  // extensions::ExtensionPrefsObserver:
  void OnExtensionPrefsUpdated(
      const extensions::ExtensionId& extension_id) override;
  void OnExtensionPrefsWillBeDestroyed(
      extensions::ExtensionPrefs* prefs) override;

 private:
  struct AgentDisplayKey;

  // Builds the current display snapshot from `AgentService` without encoding
  // icons.
  std::vector<AgentDisplayKey> BuildDisplaySnapshot() const;

  // Called when either origin list preference changes.
  void OnOriginListsPrefChanged();

  mojo::Receiver<settings_agents::mojom::AgentsHandler> receiver_;
  mojo::Remote<settings_agents::mojom::AgentsPage> page_;
  // Safe because `AgentsHandler` is owned by `SettingsUI`, which is owned by
  // `web_ui_`, and `Profile` outlives `WebUI`.
  const raw_ref<Profile> profile_;
  // Safe because `AgentsHandler` is owned by `SettingsUI`, which is owned by
  // `web_ui_`.
  const raw_ref<content::WebUI> web_ui_;
  std::optional<std::vector<AgentDisplayKey>> last_notified_agents_;
  PrefChangeRegistrar pref_change_registrar_;
  base::ScopedObservation<agents::AgentService, agents::AgentService::Observer>
      agent_service_observation_{this};
  base::ScopedObservation<extensions::ExtensionPrefs,
                          extensions::ExtensionPrefsObserver>
      extension_prefs_observation_{this};
};

}  // namespace settings

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_AGENTS_HANDLER_H_
