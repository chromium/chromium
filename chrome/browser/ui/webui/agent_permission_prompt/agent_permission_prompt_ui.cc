// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/agent_permission_prompt/agent_permission_prompt_ui.h"

#include "base/feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/agent_permission_prompt_resources.h"
#include "chrome/grit/agent_permission_prompt_resources_map.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "ui/webui/webui_util.h"

AgentPermissionPromptUIConfig::AgentPermissionPromptUIConfig()
    : DefaultWebUIConfig(content::kChromeUIScheme,
                         chrome::kChromeUIAgentPermissionPromptHost) {}

bool AgentPermissionPromptUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return profile && profile->IsRegularProfile() &&
         base::FeatureList::IsEnabled(features::kAgents);
}

AgentPermissionPromptUI::AgentPermissionPromptUI(content::WebUI* web_ui)
    : ui::MojoWebUIController(web_ui) {
  auto* profile = Profile::FromWebUI(web_ui);
  auto* source = content::WebUIDataSource::CreateAndAdd(
      profile, chrome::kChromeUIAgentPermissionPromptHost);
  webui::SetupWebUIDataSource(source, kAgentPermissionPromptResources,
                              IDR_AGENT_PERMISSION_PROMPT_INDEX_HTML);
}

AgentPermissionPromptUI::~AgentPermissionPromptUI() = default;

WEB_UI_CONTROLLER_TYPE_IMPL(AgentPermissionPromptUI)
