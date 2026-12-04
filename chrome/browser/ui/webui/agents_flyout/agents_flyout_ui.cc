// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/agents_flyout/agents_flyout_ui.h"

#include <memory>

#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/theme_source.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/agents_flyout_resources.h"
#include "chrome/grit/agents_flyout_resources_map.h"
#include "chrome/grit/generated_resources.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "ui/webui/webui_util.h"

AgentsFlyoutUIConfig::AgentsFlyoutUIConfig()
    : DefaultTopChromeWebUIConfig(content::kChromeUIScheme,
                                  chrome::kChromeUIAgentsFlyoutHost) {}

bool AgentsFlyoutUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  // Match the profiles and feature state for which agents exist.
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return profile && agents::AgentServiceFactory::GetForProfile(profile);
}

bool AgentsFlyoutUIConfig::ShouldAutoResizeHost() {
  // The flyout bubble sizes itself to fit the page content.
  return true;
}

AgentsFlyoutUI::AgentsFlyoutUI(content::WebUI* web_ui)
    : TopChromeWebUIController(web_ui) {
  Profile* profile = Profile::FromWebUI(web_ui);
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      profile, chrome::kChromeUIAgentsFlyoutHost);

  static constexpr webui::LocalizedString kStrings[] = {
      {"title", IDS_AGENTS_FLYOUT_TITLE},
  };
  source->AddLocalizedStrings(kStrings);

  webui::SetupWebUIDataSource(source, kAgentsFlyoutResources,
                              IDR_AGENTS_FLYOUT_AGENTS_FLYOUT_HTML);

  content::URLDataSource::Add(profile, std::make_unique<ThemeSource>(profile));
}

AgentsFlyoutUI::~AgentsFlyoutUI() = default;

WEB_UI_CONTROLLER_TYPE_IMPL(AgentsFlyoutUI)
