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
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_ui.h"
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

  // Two keys are equal when the agent's extension ID, displayed title, and
  // loaded icon bitmap generation all match.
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
  pref_change_registrar_.Init(profile_->GetPrefs());
  auto on_change = base::BindRepeating(&AgentsHandler::OnOriginListsPrefChanged,
                                       base::Unretained(this));
  pref_change_registrar_.Add(agents::prefs::kAgentsAlwaysAllowedOrigins,
                             on_change);
  pref_change_registrar_.Add(agents::prefs::kAgentsAlwaysDisallowedOrigins,
                             on_change);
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
      snapshot.push_back(AgentDisplayKey{
          .id = agent.extension_id,
          .title = agent.title,
          .icon_generation_id = icon_generation_id,
      });
      std::optional<GURL> icon_url;
      if (!bitmap.drawsNothing()) {
        icon_url = GURL(webui::GetBitmapDataUrl(bitmap));
      }
      agents_list.push_back(settings_agents::mojom::AgentInfo::New(
          agent.extension_id, base::UTF16ToUTF8(agent.title),
          std::move(icon_url)));
    }
  }
  last_notified_agents_ = std::move(snapshot);
  std::move(callback).Run(std::move(agents_list));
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
      });
    }
  }
  return snapshot;
}

void AgentsHandler::OnOriginListsPrefChanged() {
  page_->OnOriginListsChanged();
}

}  // namespace settings
