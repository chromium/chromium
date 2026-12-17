// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/whats_new/whats_new_ui.h"

#include <string>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/ref_counted_memory.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/version.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/public/glic_whats_new_invoke.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/browser_command/browser_command_handler.h"
#include "chrome/browser/ui/webui/whats_new/whats_new_fetcher.h"
#include "chrome/browser/ui/webui/whats_new/whats_new_handler.h"
#include "chrome/browser/ui/webui/whats_new/whats_new_util.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/theme_resources.h"
#include "chrome/grit/whats_new_resources.h"
#include "chrome/grit/whats_new_resources_map.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "components/user_education/webui/whats_new_registry.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "net/base/net_errors.h"
#include "net/base/url_util.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/webui/webui_util.h"

namespace {

bool IsAutoOpenUrl(const GURL& url) {
  std::string auto_param;
  return net::GetValueForKeyInQuery(url, "auto", &auto_param) &&
         auto_param == "true";
}

void CreateAndAddWhatsNewUIHtmlSource(Profile* profile, bool enable_staging) {
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      profile, chrome::kChromeUIWhatsNewHost);

  webui::SetupWebUIDataSource(source, kWhatsNewResources,
                              IDR_WHATS_NEW_WHATS_NEW_HTML);

  static constexpr webui::LocalizedString kStrings[] = {
      {"title", IDS_WHATS_NEW_TITLE},
  };
  source->AddLocalizedStrings(kStrings);
  source->AddBoolean("isStaging", enable_staging);

  // Allow embedding of iframe from chrome.com
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::FrameSrc,
      enable_staging
          ? "frame-src chrome://webui-test https://www.google.com/ "
            "https://chrome-staging.corp.google.com/;"
          : "frame-src chrome://webui-test https://www.google.com/;");
}

}  // namespace

WhatsNewUIConfig::WhatsNewUIConfig()
    : DefaultWebUIConfig(content::kChromeUIScheme,
                         chrome::kChromeUIWhatsNewHost) {}

bool WhatsNewUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  return whats_new::IsEnabled();
}

// static
void WhatsNewUI::RegisterLocalStatePrefs(PrefRegistrySimple* registry) {
  registry->RegisterDictionaryPref(prefs::kWhatsNewEditionUsed);
  registry->RegisterListPref(prefs::kWhatsNewFirstEnabledOrder);
  registry->RegisterIntegerPref(prefs::kWhatsNewVersionUsed, 0);
}

WhatsNewUI::WhatsNewUI(content::WebUI* web_ui)
    : ui::MojoWebUIController(web_ui, /*enable_chrome_send=*/true),
      content::WebContentsObserver(web_ui->GetWebContents()),
      page_factory_receiver_(this),
      browser_command_factory_receiver_(this),
      profile_(Profile::FromWebUI(web_ui)) {
  GURL url = web_ui->GetWebContents()->GetVisibleURL();
  is_auto_open_ = IsAutoOpenUrl(url);
  const bool staging_param_enabled = url.query().compare("staging=true") == 0;
  const bool enable_staging =
      staging_param_enabled || whats_new::UseStagingOverrideEnabled();
  CreateAndAddWhatsNewUIHtmlSource(profile_, enable_staging);
}

// static
scoped_refptr<base::RefCountedMemory> WhatsNewUI::GetFaviconResourceBytes(
    ui::ResourceScaleFactor scale_factor) {
  return ui::ResourceBundle::GetSharedInstance().LoadDataResourceBytesForScale(
      IDR_NTP_FAVICON, scale_factor);
}

WEB_UI_CONTROLLER_TYPE_IMPL(WhatsNewUI)

void WhatsNewUI::BindInterface(
    mojo::PendingReceiver<whats_new::mojom::PageHandlerFactory> receiver) {
  page_factory_receiver_.reset();
  page_factory_receiver_.Bind(std::move(receiver));
}

void WhatsNewUI::CreatePageHandler(
    mojo::PendingReceiver<whats_new::mojom::PageHandler> receiver) {
  page_handler_ = std::make_unique<WhatsNewHandler>(
      std::move(receiver), profile_, web_ui()->GetWebContents(),
      navigation_start_time_,
      g_browser_process->GetFeatures()->whats_new_registry());
}

void WhatsNewUI::DidStartNavigation(
    content::NavigationHandle* navigation_handle) {
  if (navigation_handle->GetURL() == GURL(chrome::kChromeUIWhatsNewURL)) {
    navigation_start_time_ = base::Time::Now();
  }
}

void WhatsNewUI::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (navigation_handle->HasCommitted() &&
      !navigation_handle->IsSameDocument() &&
      navigation_handle->IsInPrimaryMainFrame() &&
      navigation_handle->GetRenderFrameHost() ==
          web_ui()->GetRenderFrameHost()) {
    is_auto_open_ = IsAutoOpenUrl(navigation_handle->GetURL());
    handled_auto_open_csp_block_ = false;
    return;
  }
  if (!base::FeatureList::IsEnabled(whats_new::kCrossOriginCspMitigation) ||
      !whats_new::kHandleAutoOpenCspBlock.Get()) {
    return;
  }
  if (!is_auto_open_ || handled_auto_open_csp_block_) {
    return;
  }
  if (navigation_handle->IsInPrimaryMainFrame() ||
      navigation_handle->IsSameDocument()) {
    return;
  }
  if (navigation_handle->GetNetErrorCode() != net::ERR_BLOCKED_BY_CSP) {
    return;
  }
  content::RenderFrameHost* parent_rfh = navigation_handle->GetParentFrame();
  if (!parent_rfh || !parent_rfh->IsInPrimaryMainFrame() ||
      parent_rfh != web_ui()->GetRenderFrameHost()) {
    return;
  }

  handled_auto_open_csp_block_ = true;
  // Post asynchronously to avoid closing or navigating the WebContents
  // re-entrantly inside DidFinishNavigation.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&WhatsNewUI::HandleAutoOpenCspBlock,
                                weak_ptr_factory_.GetWeakPtr()));
}

void WhatsNewUI::HandleAutoOpenCspBlock() {
  if (!web_contents() || !web_ui() ||
      web_ui()->GetRenderFrameHost() != web_contents()->GetPrimaryMainFrame()) {
    return;
  }
  auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents());
  auto* browser = tab ? tab->GetBrowserWindowInterface() : nullptr;
  if (browser && browser->GetTabStripModel()->count() > 1) {
    base::UmaHistogramEnumeration("WhatsNew.LoadEvent",
                                  whats_new::LoadEvent::kLoadFailAndCloseTab);
    tab->Close();
    return;
  }
  base::UmaHistogramEnumeration(
      "WhatsNew.LoadEvent", whats_new::LoadEvent::kLoadFailAndFallbackToNtp);
  content::NavigationController::LoadURLParams params{
      GURL(chrome::kChromeUINewTabURL)};
  params.transition_type = ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
  params.should_replace_current_entry = true;
  web_contents()->GetController().LoadURLWithParams(params);
}

void WhatsNewUI::BindInterface(
    mojo::PendingReceiver<browser_command::mojom::CommandHandlerFactory>
        pending_receiver) {
  if (browser_command_factory_receiver_.is_bound()) {
    browser_command_factory_receiver_.reset();
  }
  browser_command_factory_receiver_.Bind(std::move(pending_receiver));
}

void WhatsNewUI::CreateBrowserCommandHandler(
    mojo::PendingReceiver<browser_command::mojom::CommandHandler>
        pending_handler) {
  std::vector<browser_command::mojom::Command> supported_commands = {};

  auto* registry = g_browser_process->GetFeatures()->whats_new_registry();
  CHECK(registry);
  supported_commands = registry->GetActiveCommands();

  // Legacy list. Do not add browser commands here. Browser commands
  // should instead be added through the WhatsNewRegistry.
  supported_commands.insert(
      supported_commands.end(),
      {
          browser_command::mojom::Command::kStartSavedTabGroupTutorial,
          browser_command::mojom::Command::kOpenAISettings,
          browser_command::mojom::Command::kOpenSafetyCheckFromWhatsNew,
      });
  command_handler_ = std::make_unique<BrowserCommandHandler>(
      std::move(pending_handler), profile_, supported_commands,
      web_ui()->GetWebContents(),
      glic::InvokeFromWhatsNewPasskeyProvider::GetPassKey());
}

WhatsNewUI::~WhatsNewUI() = default;
