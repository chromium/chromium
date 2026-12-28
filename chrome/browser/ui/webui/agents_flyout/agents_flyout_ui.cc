// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/agents_flyout/agents_flyout_ui.h"

#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/webui/agents_flyout/agents_flyout_page_handler.h"
#include "chrome/browser/ui/webui/theme_source.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/agents_flyout_resources.h"
#include "chrome/grit/agents_flyout_resources_map.h"
#include "chrome/grit/generated_resources.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/tabs/public/tab_interface.h"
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
      {"statusOngoing", IDS_AGENTS_FLYOUT_STATUS_ONGOING},
      {"statusNeedsHumanInput", IDS_AGENTS_FLYOUT_STATUS_NEEDS_HUMAN_INPUT},
      {"statusFinished", IDS_AGENTS_FLYOUT_STATUS_FINISHED},
      {"emptyTitle", IDS_AGENTS_FLYOUT_EMPTY_TITLE},
      {"emptySubtitle", IDS_AGENTS_FLYOUT_EMPTY_SUBTITLE},
  };
  source->AddLocalizedStrings(kStrings);

  webui::SetupWebUIDataSource(source, kAgentsFlyoutResources,
                              IDR_AGENTS_FLYOUT_AGENTS_FLYOUT_HTML);

  content::URLDataSource::Add(profile, std::make_unique<ThemeSource>(profile));
}

AgentsFlyoutUI::~AgentsFlyoutUI() = default;

void AgentsFlyoutUI::BindInterface(
    mojo::PendingReceiver<agents_flyout::mojom::PageHandlerFactory> receiver) {
  page_factory_receiver_.reset();
  page_factory_receiver_.Bind(std::move(receiver));
}

void AgentsFlyoutUI::CreatePageHandler(
    mojo::PendingRemote<agents_flyout::mojom::Page> page,
    mojo::PendingReceiver<agents_flyout::mojom::PageHandler> receiver) {
  page_handler_ = std::make_unique<AgentsFlyoutPageHandler>(
      std::move(page), std::move(receiver), *Profile::FromWebUI(web_ui()),
      base::BindRepeating(&AgentsFlyoutUI::ShowUI, base::Unretained(this)),
      base::BindRepeating(&AgentsFlyoutUI::CloseUI, base::Unretained(this)),
      base::BindRepeating(&AgentsFlyoutUI::GetActiveTabId,
                          base::Unretained(this)));
}

void AgentsFlyoutUI::ShowUI() {
  if (auto embedder = this->embedder()) {
    embedder->ShowUI();
  }
}

void AgentsFlyoutUI::CloseUI() {
  if (auto embedder = this->embedder()) {
    embedder->CloseUI();
  }
}

std::optional<int> AgentsFlyoutUI::GetActiveTabId() {
  BrowserWindowInterface* browser =
      webui::GetBrowserWindowInterface(web_ui()->GetWebContents());
  tabs::TabInterface* tab =
      browser ? browser->GetActiveTabInterface() : nullptr;
  if (!tab) {
    return std::nullopt;
  }
  // Matches extensions::ExtensionTabUtil::GetTabId().
  const SessionID tab_id =
      sessions::SessionTabHelper::IdForTab(tab->GetContents());
  return tab_id.is_valid() ? std::make_optional(tab_id.id()) : std::nullopt;
}

WEB_UI_CONTROLLER_TYPE_IMPL(AgentsFlyoutUI)
