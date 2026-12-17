// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/agent_permission_prompt/agent_permission_prompt_ui.h"

#include <memory>
#include <utility>

#include "base/feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/agent_permission_prompt/agent_permission_prompt_page_handler.h"
#include "chrome/browser/ui/webui/favicon_source.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/agent_permission_prompt_resources.h"
#include "chrome/grit/agent_permission_prompt_resources_map.h"
#include "chrome/grit/generated_resources.h"
#include "components/favicon_base/favicon_url_parser.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/webui/webui_util.h"

AgentPermissionPromptUIConfig::AgentPermissionPromptUIConfig()
    : DefaultWebUIConfig(content::kChromeUIScheme,
                         chrome::kChromeUIAgentPermissionPromptHost) {}

bool AgentPermissionPromptUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return profile && profile->IsRegularProfile() &&
         base::FeatureList::IsEnabled(features::kAgents) &&
         base::FeatureList::IsEnabled(features::kAgentsPermissionElement);
}

AgentPermissionPromptUI::AgentPermissionPromptUI(content::WebUI* web_ui)
    : ui::MojoWebUIController(web_ui) {
  auto* profile = Profile::FromWebUI(web_ui);
  auto* source = content::WebUIDataSource::CreateAndAdd(
      profile, chrome::kChromeUIAgentPermissionPromptHost);

  static constexpr webui::LocalizedString kStrings[] = {
      {"title", IDS_AGENT_PERMISSION_PROMPT_TITLE},
      {"heading", IDS_AGENT_PERMISSION_PROMPT_HEADING},
      {"defaultRequester", IDS_AGENT_PERMISSION_PROMPT_DEFAULT_REQUESTER},
      {"shareTabsHeader", IDS_AGENT_PERMISSION_PROMPT_SHARE_TABS_HEADER},
      {"readOnly", IDS_AGENT_PERMISSION_PROMPT_READ_ONLY},
      {"actuate", IDS_AGENT_PERMISSION_PROMPT_ACTUATE},
      {"tabAccessModeLabel", IDS_AGENT_PERMISSION_PROMPT_TAB_ACCESS_MODE_LABEL},
      {"originsHeader", IDS_AGENT_PERMISSION_PROMPT_ORIGINS_HEADER},
      {"allow", IDS_AGENT_PERMISSION_PROMPT_ALLOW},
      {"deny", IDS_AGENT_PERMISSION_PROMPT_DENY},
      {"allowed", IDS_AGENT_PERMISSION_PROMPT_ALLOWED},
      {"denied", IDS_AGENT_PERMISSION_PROMPT_DENIED},
      {"idleStatus", IDS_AGENT_PERMISSION_PROMPT_IDLE},
  };
  source->AddLocalizedStrings(kStrings);

  webui::SetupWebUIDataSource(source, kAgentPermissionPromptResources,
                              IDR_AGENT_PERMISSION_PROMPT_INDEX_HTML);

  content::URLDataSource::Add(
      profile, std::make_unique<FaviconSource>(
                   profile, chrome::FaviconUrlFormat::kFavicon2));
}

AgentPermissionPromptUI::~AgentPermissionPromptUI() = default;

void AgentPermissionPromptUI::BindInterface(
    mojo::PendingReceiver<agent_permission_prompt::mojom::PageHandlerFactory>
        receiver) {
  page_factory_receiver_.reset();
  page_factory_receiver_.Bind(std::move(receiver));
}

void AgentPermissionPromptUI::CreatePageHandler(
    mojo::PendingRemote<agent_permission_prompt::mojom::Page> page,
    mojo::PendingReceiver<agent_permission_prompt::mojom::PageHandler>
        receiver) {
  page_handler_ = std::make_unique<AgentPermissionPromptPageHandler>(
      web_ui()->GetWebContents(), std::move(page), std::move(receiver));
}

WEB_UI_CONTROLLER_TYPE_IMPL(AgentPermissionPromptUI)
