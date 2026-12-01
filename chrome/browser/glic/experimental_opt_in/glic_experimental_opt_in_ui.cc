// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/experimental_opt_in/glic_experimental_opt_in_ui.h"

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"
#include "chrome/browser/glic/experimental_opt_in/glic_experimental_opt_in_metrics.h"
#include "chrome/browser/glic/experimental_opt_in/glic_experimental_opt_in_page_handler.h"
#include "chrome/browser/glic/experimental_opt_in/glic_experimental_opt_in_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/resources/grit/glic_browser_resources.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/glic_experimental_opt_in_resources.h"
#include "chrome/grit/glic_experimental_opt_in_resources_map.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "extensions/buildflags/buildflags.h"
#include "net/base/url_util.h"
#include "ui/webui/webui_util.h"

#if !BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/grit/guest_view_shared_resources_map.h"  // nogncheck
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/webui/theme_source.h"  // nogncheck
#endif

namespace glic {

namespace {

std::string RequiredExperimentalOptInToString(RequiredExperimentalOptIn state) {
  switch (state) {
    case RequiredExperimentalOptIn::kGlic:
      return "glic";
    case RequiredExperimentalOptIn::kActuation:
      return "actuation";
    case RequiredExperimentalOptIn::kExperimental:
      return "experimental";
    case RequiredExperimentalOptIn::kNotNeeded:
      NOTREACHED();
  }
}

GURL GetExperimentalTriggeringOptInURL(Profile* profile,
                                       RequiredExperimentalOptIn state) {
  auto* command_line = base::CommandLine::ForCurrentProcess();
  bool has_url_override =
      command_line->HasSwitch(::switches::kGlicExperimentalFreURL);
  GURL url = GURL(has_url_override
                      ? command_line->GetSwitchValueASCII(
                            ::switches::kGlicExperimentalFreURL)
                      : GetGlicProviderSpec(profile)
                            .GetExperimentalTriggeringFeatureParams()
                            .opt_in_url);
  if (url.is_empty()) {
    LOG(ERROR) << "No glic experimental triggering opt in url";
    return GURL();
  }

  url = net::AppendOrReplaceQueryParameter(
      url, "experimental_triggering_opt_in",
      RequiredExperimentalOptInToString(state));

  return DecorateGlicOptInUrl(profile, url);
}

}  // namespace

GlicExperimentalOptInUIConfig::GlicExperimentalOptInUIConfig()
    : DefaultWebUIConfig(content::kChromeUIScheme,
                         chrome::kChromeUIGlicExperimentalOptInHost) {}

GlicExperimentalOptInUIConfig::~GlicExperimentalOptInUIConfig() = default;

bool GlicExperimentalOptInUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return GetGlicProviderSpec(profile).SupportsFeature(
             GlicFeature::kExperimentalTriggering) &&
         GlicEnabling::IsProfileEligible(profile);
}

GlicExperimentalOptInUI::GlicExperimentalOptInUI(content::WebUI* web_ui)
    : ui::MojoWebUIController(web_ui,
                              /*enable_chrome_send=*/false,
                              /*enable_chrome_histograms=*/true) {
  Profile* profile = Profile::FromWebUI(web_ui);
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      profile, chrome::kChromeUIGlicExperimentalOptInHost);

#if !BUILDFLAG(IS_ANDROID)
  content::URLDataSource::Add(profile, std::make_unique<ThemeSource>(profile));
#endif

  webui::SetupWebUIDataSource(
      source, kGlicExperimentalOptInResources,
      IDR_GLIC_EXPERIMENTAL_OPT_IN_EXPERIMENTAL_OPT_IN_HTML);

#if !BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  auto bindings = web_ui->GetBindings();
  bindings.Put(content::BindingsPolicyValue::kSlimWebView);
  web_ui->SetBindings(bindings);
  source->AddResourcePaths(kGuestViewSharedResources);
#endif  // !BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  GlicKeyedService* service =
      GlicKeyedServiceFactory::GetGlicKeyedService(profile);
  required_state_ = service->enabling().GetRequiredExperimentalOptIn();
  RecordExperimentalOptInShown(required_state_);
  if (required_state_ == RequiredExperimentalOptIn::kGlic) {
    service->metrics()->OnOptInShown(OptInFlow::kExperimentalTriggering);
  }

  if (required_state_ == RequiredExperimentalOptIn::kNotNeeded) {
    // It's theoretically possible that between the decision by the controller
    // to show the dialog, and when the dialog actually loads and this code
    // executes, opt-in is no longer required (e.g. changing toggle in a
    // different tab). That case should be very rare, and we can fallback to the
    // experimental opt-in.
    required_state_ = RequiredExperimentalOptIn::kExperimental;
  }

  source->AddInteger(
      "glicExperimentalOptInDefaultHeight",
      (required_state_ == RequiredExperimentalOptIn::kExperimental)
          ? kGlicExperimentalOptInDefaultHeightExperimental
          : kGlicExperimentalOptInDefaultHeightGlic);
  source->AddInteger("glicExperimentalOptInDefaultWidth",
                     kGlicExperimentalOptInDefaultWidth);
  source->AddString("glicRequiredExperimentalOptInState",
                    RequiredExperimentalOptInToString(required_state_));
  source->AddString(
      "glicExperimentalTriggeringOptInURL",
      GetExperimentalTriggeringOptInURL(profile, required_state_).spec());
  const base::TimeDelta load_timeout =
      GetGlicProviderSpec(profile)
          .GetExperimentalTriggeringFeatureParams()
          .load_timeout;
  source->AddInteger(
      "glicExperimentalOptInLoadTimeoutMs",
      base::saturated_cast<int>(
          (load_timeout.is_positive() ? load_timeout : base::Seconds(10))
              .InMilliseconds()));
  source->AddBoolean(
      "glicDevEnabled",
      base::CommandLine::ForCurrentProcess()->HasSwitch(::switches::kGlicDev));
  source->AddBoolean(
      "glicOptInDialogA11yFixEnabled",
      base::FeatureList::IsEnabled(features::kGlicOptInDialogA11yFix));

  static constexpr webui::LocalizedString kStrings[] = {
      {"offlineNoticeHeader", IDS_GLIC_OFFLINE_NOTICE_HEADER},
      {"experimentalOptInOfflineNoticeMessage",
       IDS_GLIC_EXPERIMENTAL_OPT_IN_OFFLINE_NOTICE_MESSAGE},
      {"closeButtonLabel", IDS_GLIC_NOTICE_CLOSE_BUTTON_LABEL},
      {"errorNoticeHeader", IDS_GLIC_ERROR_NOTICE_HEADER},
      {"experimentalOptInErrorNoticeMessage", IDS_GLIC_ERROR_NOTICE},
      {"tryAgainButtonLabel", IDS_GLIC_ERROR_NOTICE_ACTION_BUTTON},
  };
  source->AddLocalizedStrings(kStrings);
  source->AddLocalizedString(
      "glicWindowTitle",
      base::FeatureList::IsEnabled(features::kGlicOptInDialogA11yFix)
          ? IDS_GLIC_EXPERIMENTAL_OPT_IN_TITLE
          : IDS_GLIC_WINDOW_TITLE);
}

GlicExperimentalOptInUI::~GlicExperimentalOptInUI() = default;

void GlicExperimentalOptInUI::BindInterface(
    mojo::PendingReceiver<mojom::ExperimentalOptInPageHandler> receiver) {
  page_handler_ = std::make_unique<GlicExperimentalOptInPageHandler>(
      Profile::FromWebUI(web_ui()), required_state_, std::move(receiver));
}

WEB_UI_CONTROLLER_TYPE_IMPL(GlicExperimentalOptInUI)

}  // namespace glic
