// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/default_browser/default_browser_modal_ui.h"

#include <memory>
#include <string>
#include <utility>

#include "build/build_config.h"
#include "chrome/browser/default_browser/default_browser_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/default_browser/default_browser_modal_handler.h"
#include "chrome/browser/ui/webui/theme_source.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/chrome_unscaled_resources.h"
#include "chrome/grit/default_browser_modal_resources.h"
#include "chrome/grit/default_browser_modal_resources_map.h"
#include "chrome/grit/generated_resources.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/message.h"
#include "net/base/url_util.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/webui/webui_util.h"

#if BUILDFLAG(IS_WIN)
#include "base/win/windows_version.h"
#endif

DefaultBrowserModalUIConfig::DefaultBrowserModalUIConfig()
    : DefaultTopChromeWebUIConfig(content::kChromeUIScheme,
                                  chrome::kChromeUIDefaultBrowserModalHost,
                                  ProcessModel::kDedicatedProcess) {}

DefaultBrowserModalUIConfig::~DefaultBrowserModalUIConfig() = default;

bool DefaultBrowserModalUIConfig::ShouldAutoResizeHost() {
  return true;
}

DefaultBrowserModalUI::DefaultBrowserModalUI(content::WebUI* web_ui)
    : TopChromeWebUIController(web_ui, /*enable_chrome_send=*/false) {
  bool use_settings_illustration = false;
  bool can_pin_to_taskbar = false;
  bool is_modal = false;
  std::string value;
  if (net::GetValueForKeyInQuery(web_ui->GetWebContents()->GetVisibleURL(),
                                 "illustration", &value)) {
    use_settings_illustration = value == "true";
  }
  if (net::GetValueForKeyInQuery(web_ui->GetWebContents()->GetVisibleURL(),
                                 "can_pin_to_taskbar", &value)) {
    can_pin_to_taskbar = value == "true";
  }
  if (net::GetValueForKeyInQuery(web_ui->GetWebContents()->GetVisibleURL(),
                                 "is_modal", &value)) {
    is_modal = value == "true";
  }

  Profile* profile = Profile::FromWebUI(web_ui);
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      profile, chrome::kChromeUIDefaultBrowserModalHost);
  content::URLDataSource::Add(profile, std::make_unique<ThemeSource>(profile));

  webui::SetupWebUIDataSource(
      source, kDefaultBrowserModalResources,
      IDR_DEFAULT_BROWSER_MODAL_DEFAULT_BROWSER_MODAL_HTML);

  static constexpr webui::LocalizedString kStrings[] = {
      {"confirmButton", IDS_DEFAULT_BROWSER_MODAL_CONFIRM_BUTTON},
      {"tryAgainButton", IDS_DEFAULT_BROWSER_MODAL_TRY_AGAIN_BUTTON},
      {"cancelButton", IDS_DEFAULT_BROWSER_MODAL_CANCEL_BUTTON},
      {"close", IDS_CLOSE},
  };
  source->AddLocalizedStrings(kStrings);

  source->AddLocalizedString(
      "title",
      use_settings_illustration
          ? IDS_DEFAULT_BROWSER_MODAL_TITLE_WITH_SETTINGS_ILLUSTRATION
          : IDS_DEFAULT_BROWSER_MODAL_TITLE_WITHOUT_SETTINGS_ILLUSTRATION);
  source->AddLocalizedString(
      "bodyText",
      use_settings_illustration
          ? can_pin_to_taskbar
                ? IDS_DEFAULT_BROWSER_MODAL_BODY_WITH_SETTINGS_ILLUSTRATION_UNPINNED
                : IDS_DEFAULT_BROWSER_MODAL_BODY_WITH_SETTINGS_ILLUSTRATION
      : can_pin_to_taskbar
          ? IDS_DEFAULT_BROWSER_MODAL_BODY_WITHOUT_SETTINGS_ILLUSTRATION_UNPINNED
          : IDS_DEFAULT_BROWSER_MODAL_BODY_WITHOUT_SETTINGS_ILLUSTRATION);

  source->AddResourcePath("chrome_logo.svg", IDR_PRODUCT_LOGO_SVG);

  source->AddBoolean("useSettingsIllustration", use_settings_illustration);
  bool is_win10 = false;
#if BUILDFLAG(IS_WIN)
  is_win10 = base::win::GetVersion() < base::win::Version::WIN11;
#endif
  source->AddBoolean("isWin10", is_win10);
  source->AddBoolean("isModal", is_modal);
  // Only query the sticky modal experiment for the real modal dialog. Pages
  // opened directly (e.g. by navigating to the URL) must not bind the Mojo
  // interface, which is rejected in `BindInterface()` when the modal prompt
  // surface is disabled, nor enroll the client in the experiment.
  source->AddBoolean(
      "isStickyModal",
      is_modal && default_browser::IsDefaultBrowserModalSticky());
}

WEB_UI_CONTROLLER_TYPE_IMPL(DefaultBrowserModalUI)

DefaultBrowserModalUI::~DefaultBrowserModalUI() = default;

void DefaultBrowserModalUI::CreatePageHandler(
    mojo::PendingRemote<default_browser_modal::mojom::Page> page,
    mojo::PendingReceiver<default_browser_modal::mojom::PageHandler> receiver) {
  page_handler_ = std::make_unique<DefaultBrowserModalHandler>(
      web_ui(), std::move(page), std::move(receiver));
}

void DefaultBrowserModalUI::BindInterface(
    mojo::PendingReceiver<default_browser_modal::mojom::PageHandlerFactory>
        receiver) {
  if (!default_browser::IsDefaultBrowserModalPromptSurfaceEnabled()) {
    mojo::ReportBadMessage("Default browser modal prompt is disabled.");
    return;
  }
  factory_receiver_.reset();
  factory_receiver_.Bind(std::move(receiver));
}
