// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/agents_settings_handler.h"

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/values.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/web_ui.h"

namespace settings {

AgentsSettingsHandler::AgentsSettingsHandler(Profile* profile)
    : profile_(CHECK_DEREF(profile)) {}

AgentsSettingsHandler::~AgentsSettingsHandler() = default;

void AgentsSettingsHandler::RegisterMessages() {
  web_ui()->RegisterMessageCallback(
      "getAutoApprovePermissions",
      base::BindRepeating(
          &AgentsSettingsHandler::HandleGetAutoApprovePermissions,
          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setAutoApprovePermissions",
      base::BindRepeating(
          &AgentsSettingsHandler::HandleSetAutoApprovePermissions,
          base::Unretained(this)));
}

void AgentsSettingsHandler::OnJavascriptAllowed() {
  if (agents::AgentService* service =
          agents::AgentServiceFactory::GetForProfile(&profile_.get())) {
    agent_service_observation_.Observe(service);
  }
}

void AgentsSettingsHandler::OnJavascriptDisallowed() {
  agent_service_observation_.Reset();
}

void AgentsSettingsHandler::OnAgentsChanged() {}

void AgentsSettingsHandler::OnAutoApprovePermissionsChanged(bool auto_approve) {
  FireWebUIListener("agents-auto-approve-permissions-changed",
                    base::Value(auto_approve));
}

void AgentsSettingsHandler::HandleGetAutoApprovePermissions(
    const base::ListValue& args) {
  CHECK_EQ(1u, args.size());
  CHECK(args[0].is_string());
  AllowJavascript();
  const base::Value& callback_id = args[0];

  agents::AgentService* service =
      agents::AgentServiceFactory::GetForProfile(&profile_.get());
  const bool auto_approve = service && service->auto_approve_permissions();
  ResolveJavascriptCallback(callback_id, base::Value(auto_approve));
}

void AgentsSettingsHandler::HandleSetAutoApprovePermissions(
    const base::ListValue& args) {
  CHECK_EQ(1u, args.size());
  const bool auto_approve = args[0].GetBool();
  if (agents::AgentService* service =
          agents::AgentServiceFactory::GetForProfile(&profile_.get())) {
    service->SetAutoApprovePermissions(auto_approve);
  }
}

}  // namespace settings
