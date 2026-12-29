// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/agents_handler.h"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_capabilities.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/agents/mojom/agents.mojom.h"
#include "chrome/common/extensions/api/agent/agent_info.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_ui.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_set.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/models/image_model.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/gfx/image/image.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace settings {

struct AgentsHandler::AgentDisplayKey {
  std::string id;
  std::u16string title;
  uint32_t icon_generation_id = 0;
  bool tab_access_allowed = true;
  bool pinned = true;

  // Two keys are equal when the agent's extension ID, displayed title, loaded
  // icon bitmap generation, tab access, and pinned state all match.
  friend bool operator==(const AgentDisplayKey&,
                         const AgentDisplayKey&) = default;
};

namespace {

SkBitmap GetAgentIconBitmap(const agents::Agent& agent,
                            float device_scale_factor) {
  if (!agent.icon.IsImage()) {
    return SkBitmap();
  }
  return agent.icon.GetImage()
      .AsImageSkia()
      .GetRepresentation(device_scale_factor)
      .GetBitmap();
}

}  // namespace

AgentsHandler::AgentsHandler(
    mojo::PendingReceiver<settings_agents::mojom::AgentsHandler> receiver,
    mojo::PendingRemote<settings_agents::mojom::AgentsPage> page,
    Profile* profile,
    content::WebUI* web_ui)
    : receiver_(this, std::move(receiver)),
      page_(std::move(page)),
      profile_(CHECK_DEREF(profile)),
      web_ui_(CHECK_DEREF(web_ui)) {
  if (agents::AgentService* service =
          agents::AgentServiceFactory::GetForProfile(&profile_.get())) {
    agent_service_observation_.Observe(service);
  }
  extension_prefs_observation_.Observe(
      extensions::ExtensionPrefs::Get(&profile_.get()));
  pref_change_registrar_.Init(profile_->GetPrefs());
  auto on_change = base::BindRepeating(&AgentsHandler::OnOriginListsPrefChanged,
                                       base::Unretained(this));
  pref_change_registrar_.Add(agents::prefs::kAgentsAlwaysAllowedOrigins,
                             on_change);
  pref_change_registrar_.Add(agents::prefs::kAgentsAlwaysDisallowedOrigins,
                             on_change);
  pref_change_registrar_.Add(
      agents::prefs::kAgentsUnpinnedExtensionIds,
      base::BindRepeating(&AgentsHandler::OnAgentsChanged,
                          base::Unretained(this)));
}

AgentsHandler::~AgentsHandler() = default;

void AgentsHandler::SetDisconnectHandler(base::OnceClosure handler) {
  receiver_.set_disconnect_handler(std::move(handler));
}

void AgentsHandler::GetAgents(GetAgentsCallback callback) {
  std::vector<AgentDisplayKey> snapshot;
  std::vector<settings_agents::mojom::AgentInfoPtr> agents_list;
  if (agents::AgentService* service =
          agents::AgentServiceFactory::GetForProfile(&profile_.get())) {
    const float device_scale_factor = web_ui_->GetDeviceScaleFactor();
    snapshot.reserve(service->agents().size());
    agents_list.reserve(service->agents().size());
    // TODO(crbug.com/593046030): Figure out the right display order for
    // installed agents (`AgentService::agents()` is currently sorted by
    // extension ID).
    for (const agents::Agent& agent : service->agents()) {
      SkBitmap bitmap = GetAgentIconBitmap(agent, device_scale_factor);
      const uint32_t icon_generation_id =
          bitmap.drawsNothing() ? 0 : bitmap.getGenerationID();
      const bool tab_access_allowed = agents::HasCapability(
          &profile_.get(), agent.extension_id, agents::Capability::kTabs);
      const bool pinned = agents::prefs::IsAgentPinned(profile_->GetPrefs(),
                                                       agent.extension_id);
      snapshot.push_back(AgentDisplayKey{
          .id = agent.extension_id,
          .title = agent.title,
          .icon_generation_id = icon_generation_id,
          .tab_access_allowed = tab_access_allowed,
          .pinned = pinned,
      });
      std::optional<GURL> icon_url;
      if (!bitmap.drawsNothing()) {
        icon_url = GURL(webui::GetBitmapDataUrl(bitmap));
      }
      agents_list.push_back(settings_agents::mojom::AgentInfo::New(
          agent.extension_id, base::UTF16ToUTF8(agent.title),
          std::move(icon_url), tab_access_allowed, pinned));
    }
  }
  last_notified_agents_ = std::move(snapshot);
  std::move(callback).Run(std::move(agents_list));
}

void AgentsHandler::SetTabAccessAllowed(const std::string& agent_id,
                                        bool allowed,
                                        SetTabAccessAllowedCallback callback) {
  // `SetCapability()` CHECKs for an installed agent, but the agent may have
  // been removed since the page last fetched the list.
  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(&profile_.get())
          ->enabled_extensions()
          .GetByID(agent_id);
  if (extension && extensions::AgentInfo::IsAgent(*extension)) {
    agents::SetCapability(&profile_.get(), agent_id, agents::Capability::kTabs,
                          allowed);
  }
  std::move(callback).Run();
}

void AgentsHandler::SetAgentPinned(const std::string& agent_id,
                                   bool pinned,
                                   SetAgentPinnedCallback callback) {
  if (const agents::AgentService* service =
          agents::AgentServiceFactory::GetForProfile(&profile_.get());
      service && service->GetAgent(agent_id)) {
    agents::prefs::SetAgentPinned(profile_->GetPrefs(), agent_id, pinned);
  }
  std::move(callback).Run();
}

void AgentsHandler::GetOriginLists(GetOriginListsCallback callback) {
  auto lists = settings_agents::mojom::OriginLists::New();
  const PrefService* prefs = profile_->GetPrefs();
  lists->always_allowed = agents::prefs::GetAlwaysAllowedOrigins(prefs);
  lists->always_disallowed = agents::prefs::GetAlwaysDisallowedOrigins(prefs);
  std::move(callback).Run(std::move(lists));
}

void AgentsHandler::AddAlwaysAllowedOrigin(
    const std::string& origin,
    AddAlwaysAllowedOriginCallback callback) {
  std::optional<url::Origin> parsed = agents::prefs::ParseOriginSetting(origin);
  const bool success =
      parsed.has_value() &&
      agents::prefs::AddAlwaysAllowedOrigin(profile_->GetPrefs(), *parsed);
  std::move(callback).Run(success);
}

void AgentsHandler::RemoveAlwaysAllowedOrigin(
    const url::Origin& origin,
    RemoveAlwaysAllowedOriginCallback callback) {
  agents::prefs::RemoveAlwaysAllowedOrigin(profile_->GetPrefs(), origin);
  std::move(callback).Run();
}

void AgentsHandler::AddAlwaysDisallowedOrigin(
    const std::string& origin,
    AddAlwaysDisallowedOriginCallback callback) {
  std::optional<url::Origin> parsed = agents::prefs::ParseOriginSetting(origin);
  const bool success =
      parsed.has_value() &&
      agents::prefs::AddAlwaysDisallowedOrigin(profile_->GetPrefs(), *parsed);
  std::move(callback).Run(success);
}

void AgentsHandler::RemoveAlwaysDisallowedOrigin(
    const url::Origin& origin,
    RemoveAlwaysDisallowedOriginCallback callback) {
  agents::prefs::RemoveAlwaysDisallowedOrigin(profile_->GetPrefs(), origin);
  std::move(callback).Run();
}

void AgentsHandler::OnAgentsChanged() {
  std::vector<AgentDisplayKey> snapshot = BuildDisplaySnapshot();
  if (last_notified_agents_ == snapshot) {
    return;
  }
  last_notified_agents_ = std::move(snapshot);
  page_->OnAgentsChanged();
}

void AgentsHandler::OnExtensionPrefsUpdated(
    const extensions::ExtensionId& extension_id) {
  // This runs for every pref of every extension. `OnAgentsChanged()` only
  // notifies the page if something it displays changed.
  OnAgentsChanged();
}

void AgentsHandler::OnExtensionPrefsWillBeDestroyed(
    extensions::ExtensionPrefs* prefs) {
  extension_prefs_observation_.Reset();
}

std::vector<AgentsHandler::AgentDisplayKey>
AgentsHandler::BuildDisplaySnapshot() const {
  std::vector<AgentDisplayKey> snapshot;
  if (agents::AgentService* service =
          agents::AgentServiceFactory::GetForProfile(&profile_.get())) {
    const float device_scale_factor = web_ui_->GetDeviceScaleFactor();
    snapshot.reserve(service->agents().size());
    for (const agents::Agent& agent : service->agents()) {
      SkBitmap bitmap = GetAgentIconBitmap(agent, device_scale_factor);
      const uint32_t icon_generation_id =
          bitmap.drawsNothing() ? 0 : bitmap.getGenerationID();
      snapshot.push_back(AgentDisplayKey{
          .id = agent.extension_id,
          .title = agent.title,
          .icon_generation_id = icon_generation_id,
          .tab_access_allowed = agents::HasCapability(
              &profile_.get(), agent.extension_id, agents::Capability::kTabs),
          .pinned = agents::prefs::IsAgentPinned(profile_->GetPrefs(),
                                                 agent.extension_id),
      });
    }
  }
  return snapshot;
}

void AgentsHandler::OnOriginListsPrefChanged() {
  page_->OnOriginListsChanged();
}

}  // namespace settings
