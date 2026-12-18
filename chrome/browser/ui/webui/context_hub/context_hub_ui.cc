// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/context_hub/context_hub_ui.h"

#include <memory>
#include <string>
#include <utility>

#include "base/feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/context_hub/features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"
#include "chrome/browser/ui/webui/context_hub/context_hub_page_handler.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/context_hub_resources.h"
#include "chrome/grit/context_hub_resources_map.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "ui/webui/webui_util.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/launchpad/features.h"                    // nogncheck
#include "chrome/browser/launchpad/launchpad_service.h"           // nogncheck
#include "chrome/browser/launchpad/launchpad_task.h"              // nogncheck
#include "chrome/browser/signin/identity_manager_factory.h"       // nogncheck
#include "chrome/browser/ui/webui/favicon_source.h"               // nogncheck
#include "chrome/browser/ui/webui/launchpad/launchpad_page_handler.h"  // nogncheck
#include "chrome/browser/ui/webui/sanitized_image/sanitized_image_source.h"  // nogncheck
#include "components/favicon_base/favicon_url_parser.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "content/public/browser/url_data_source.h"

namespace {

std::string GetUserGivenName(Profile* profile) {
  const signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager) {
    return std::string();
  }
  const CoreAccountInfo primary_account =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  if (primary_account.IsEmpty()) {
    return std::string();
  }
  const AccountInfo account_info =
      identity_manager->FindExtendedAccountInfo(primary_account);
  return std::string(account_info.GetGivenName().value_or(""));
}

}  // namespace
#endif

bool ContextHubUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return profile && !profile->IsOffTheRecord();
}

ContextHubUI::ContextHubUI(content::WebUI* web_ui)
    : ui::MojoWebUIController(web_ui) {
  Profile* profile = Profile::FromWebUI(web_ui);
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      profile, chrome::kChromeUIContextHubHost);

  webui::SetupWebUIDataSource(source, kContextHubResources,
                              IDR_CONTEXT_HUB_CONTEXT_HUB_HTML);

  source->AddResourcePath("save_to_memory_bank",
                          IDR_CONTEXT_HUB_SAVE_TO_MEMORY_BANK_HTML);
  source->AddResourcePath("topic_details", IDR_CONTEXT_HUB_TOPIC_DETAILS_HTML);
  source->AddResourcePath("memory_banks_palette",
                          IDR_CONTEXT_HUB_MEMORY_BANKS_PALETTE_HTML);

  source->AddBoolean("kAutoTabGroups",
                     base::FeatureList::IsEnabled(
                         browser::context_hub::mojom::kAutoTabGroups));
#if !BUILDFLAG(IS_ANDROID)
  source->AddBoolean("kLaunchpad", base::FeatureList::IsEnabled(
                                       launchpad::features::kLaunchpad));
  source->AddBoolean("can_act_on_web",
                     launchpad::LaunchpadService::CanActOnWeb(profile));
  source->AddString("kBugReportUrl",
                    launchpad::features::kBugReportUrl.Get());
  source->AddString("kGeneralFeedbackFormUrl",
                    launchpad::features::kGeneralFeedbackFormUrl.Get());
  source->AddString("kTaskLevelFeedbackFormUrl",
                    launchpad::features::kTaskLevelFeedbackFormUrl.Get());
  // TODO(crbug.com/598615095): Observe IdentityManager changes to push
  // userGivenName updates live to Context Hub and NTP.
  source->AddString("userGivenName", GetUserGivenName(profile));
#else
  source->AddBoolean("kLaunchpad", false);
  source->AddBoolean("can_act_on_web", false);
  source->AddString("kBugReportUrl", "");
  source->AddString("kGeneralFeedbackFormUrl", "");
  source->AddString("kTaskLevelFeedbackFormUrl", "");
  source->AddString("userGivenName", "");
#endif
  source->AddBoolean(
      "kSmartSearch",
      base::FeatureList::IsEnabled(browser::context_hub::mojom::kSmartSearch));
  source->AddBoolean("kTopics", base::FeatureList::IsEnabled(
                                    browser::context_hub::mojom::kTopics));
  source->AddBoolean(
      "kRecordReplay",
      base::FeatureList::IsEnabled(browser::context_hub::mojom::kRecordReplay));
  source->AddBoolean("kProjectResume",
                     base::FeatureList::IsEnabled(
                         browser::context_hub::mojom::kProjectResume));
  source->AddBoolean(
      "kTopicsFishfoodFeedback",
      base::FeatureList::IsEnabled(browser::context_hub::mojom::kTopics) &&
          context_hub::features::kTopicsFishfoodFeedback.Get());
  source->AddString("kTopicsFeedbackFormUrl",
                    context_hub::features::kTopicsFeedbackFormUrl.Get());
  source->AddInteger("kMaxTabGroupChatHistoryTurns",
                     context_hub::features::kMaxTabGroupChatHistoryTurns.Get());
  source->AddInteger(
      "kMaxMemoryBankChatHistoryTurns",
      context_hub::features::kMaxMemoryBankChatHistoryTurns.Get());

#if !BUILDFLAG(IS_ANDROID)
  content::URLDataSource::Add(
      profile, std::make_unique<FaviconSource>(
                   profile, chrome::FaviconUrlFormat::kFavicon2));
  content::URLDataSource::Add(profile,
                              std::make_unique<SanitizedImageSource>(profile));
#endif
}

ContextHubUI::~ContextHubUI() = default;

void ContextHubUI::BindInterface(
    mojo::PendingReceiver<browser::context_hub::mojom::PageHandlerFactory>
        receiver) {
  page_factory_receiver_.reset();
  page_factory_receiver_.Bind(std::move(receiver));
}

#if !BUILDFLAG(IS_ANDROID)
void ContextHubUI::BindInterface(
    mojo::PendingReceiver<launchpad::mojom::PageHandlerFactory> receiver) {
  launchpad_factory_receiver_.reset();
  launchpad_factory_receiver_.Bind(std::move(receiver));
}
#endif

void ContextHubUI::CreatePageHandler(
    mojo::PendingRemote<browser::context_hub::mojom::Page> page,
    mojo::PendingReceiver<browser::context_hub::mojom::PageHandler> handler) {
  page_handler_ = std::make_unique<ContextHubPageHandler>(
      std::move(page), std::move(handler), Profile::FromWebUI(web_ui()),
      web_ui()->GetWebContents());
}

#if !BUILDFLAG(IS_ANDROID)
void ContextHubUI::CreatePageHandler(
    mojo::PendingRemote<launchpad::mojom::Page> page,
    mojo::PendingReceiver<launchpad::mojom::PageHandler> handler) {
  launchpad_page_handler_ = std::make_unique<LaunchpadPageHandler>(
      std::move(handler), std::move(page), web_ui()->GetWebContents(),
      launchpad::TaskSurface::kContextHub);
}
#endif

WEB_UI_CONTROLLER_TYPE_IMPL(ContextHubUI)
