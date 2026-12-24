// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_eligibility.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/i18n/language_tag.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/global_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/remote_suggestions_service_simple.h"
#include "chrome/browser/ui/webui/new_tab_page/composebox/variations/composebox_fieldtrial.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/google/core/common/google_util.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_provider_client.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/browser/zero_suggest_provider.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search/ntp_features.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "third_party/metrics_proto/omnibox_focus_type.pb.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/input_type_config.pb.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "third_party/omnibox_proto/tool_config.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#endif

namespace action_chips {
namespace {

bool IsScaledActionChipsDefaultLocale() {
  if (!g_browser_process) {
    return false;
  }
  GlobalFeatures* features = g_browser_process->GetFeatures();
  if (!features || !features->application_locale_storage()) {
    return false;
  }
  const base::i18n::LanguageTag locale =
      features->application_locale_storage()->GetTag();
  return locale == base::i18n::GetKnownLanguageTag("en-US") ||
         locale == base::i18n::GetKnownLanguageTag("en-GB");
}

bool IsScaledActionChipsFeatureEnabled(const base::Feature& feature) {
  // Allow explicit Finch, command-line, or chrome://flags overrides (enable or
  // disable) to take precedence over the default locale gate so rest-of-world
  // experiments and killswitches work as expected.
  if (std::optional<bool> overridden =
          base::FeatureList::GetStateIfOverridden(feature);
      overridden.has_value()) {
    return *overridden;
  }
  return IsScaledActionChipsDefaultLocale() &&
         base::FeatureList::IsEnabled(feature);
}

#if !BUILDFLAG(IS_ANDROID)
// Returns true if `contents` should be skipped as a recent-tab chip candidate:
// Google SRP/AIM SRP, invalid URL, about:blank, or chrome(-untrusted):// pages.
bool IsInvalidMostRecentTab(const content::WebContents& contents) {
  const GURL& url = contents.GetLastCommittedURL();
  return google_util::IsGoogleSearchUrl(url) || !url.is_valid() ||
         url.IsAboutBlank() || url.SchemeIs(content::kChromeUIScheme) ||
         url.SchemeIs(content::kChromeUIUntrustedScheme);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

bool IsScaledActionChipsEnabled() {
  return IsScaledActionChipsFeatureEnabled(ntp_features::kNtpScaledActionChips);
}

bool IsScaledActionChipsSmallEnabled() {
  return IsScaledActionChipsFeatureEnabled(
      ntp_features::kNtpScaledActionChipsSmall);
}

bool AreActionChipsEligible(Profile* profile) {
  if (!profile || !ntp_realbox::IsNtpRealboxNextEnabled(profile) ||
      !base::FeatureList::IsEnabled(ntp_features::kNtpNextFeatures)) {
    return false;
  }
  if (IsScaledActionChipsEnabled() || IsScaledActionChipsSmallEnabled()) {
    return true;
  }

  const auto* aim_eligibility_service =
      AimEligibilityServiceFactory::GetForProfile(profile);
  if (!aim_eligibility_service || !aim_eligibility_service->IsAimEligible()) {
    return false;
  }

  int num_tools_eligible = 0;
  if (aim_eligibility_service->IsDeepSearchEligible()) {
    num_tools_eligible++;
  }
  if (aim_eligibility_service->IsCreateImagesEligible()) {
    num_tools_eligible++;
    if (base::FeatureList::IsEnabled(ntp_features::kNtpStarterChip)) {
      num_tools_eligible++;
    }
  }
  if (base::FeatureList::IsEnabled(ntp_features::kNtpNextCanvasChip) &&
      aim_eligibility_service->IsCanvasEligible()) {
    num_tools_eligible++;
  }
  return num_tools_eligible >= 2;
}

bool CanZeroSuggestPrefetchCarryActionChips(
    Profile* profile,
    const AutocompleteProviderClient* client) {
  if (!base::FeatureList::IsEnabled(omnibox::kZeroSuggestPrefetchActionChips)) {
    return false;
  }

  // Only opt in when action chips would actually be shown on the NTP.
  if (!profile || !client || !AreActionChipsEligible(profile)) {
    return false;
  }

  // Built-in static chips don't make a network request, so keep the prefetch
  // plain.
  if (ntp_features::kNtpNextShowStaticTextParam.Get() ||
      ntp_features::kNtpScaledActionChipsShowFallback.Get()) {
    return false;
  }

  // Verify ZPS prefetch itself can run (suggest enabled, non-OTR, Google DSE,
  // HTTPS suggest URL). If not, callers fall back to the direct chips request
  // instead of waiting on a prefetch that won't happen.
  if (!OmniboxFieldTrial::IsZeroSuggestPrefetchingEnabledInContext(
          metrics::OmniboxEventProto::NTP_ZPS_PREFETCH)) {
    return false;
  }

  AutocompleteInput input(/*text=*/u"",
                          metrics::OmniboxEventProto::NTP_ZPS_PREFETCH,
                          client->GetSchemeClassifier());
  input.set_focus_type(metrics::OmniboxFocusType::INTERACTION_FOCUS);

  const auto [result_type, eligible] =
      ZeroSuggestProvider::GetResultTypeAndEligibility(client, input);
  return result_type != ZeroSuggestProvider::ResultType::kNone && eligible;
}

std::vector<omnibox::ToolMode> GetAllowedTools(
    const AimEligibilityService* aim_eligibility_service) {
  std::vector<omnibox::ToolMode> tools;
  if (aim_eligibility_service == nullptr) {
    return tools;
  }
  const omnibox::SearchboxConfig* searchbox_config =
      aim_eligibility_service->GetSearchboxConfig();
  if (!searchbox_config) {
    return tools;
  }
  for (const auto& tool_config : searchbox_config->tool_configs()) {
    tools.push_back(tool_config.tool());
  }
  return tools;
}

std::vector<omnibox::InputType> GetAllowedInputs(
    const AimEligibilityService* aim_eligibility_service) {
  std::vector<omnibox::InputType> inputs;
  if (aim_eligibility_service == nullptr) {
    return inputs;
  }
  const omnibox::SearchboxConfig* searchbox_config =
      aim_eligibility_service->GetSearchboxConfig();
  if (!searchbox_config) {
    return inputs;
  }
  for (const auto& input_type_config : searchbox_config->input_type_configs()) {
    inputs.push_back(input_type_config.input_type());
  }
  return inputs;
}

tabs::TabInterface* FindMostRecentTab(content::WebContents* web_contents) {
#if !BUILDFLAG(IS_ANDROID)
  if (!web_contents) {
    return nullptr;
  }

  auto* browser_window_interface =
      webui::GetBrowserWindowInterface(web_contents);
  if (!browser_window_interface) {
    return nullptr;
  }

  auto* tab_strip_model = browser_window_interface->GetTabStripModel();
  tabs::TabInterface* most_recent_tab = nullptr;
  base::Time latest_active_time;

  for (int i = 0; i < tab_strip_model->count(); ++i) {
    tabs::TabInterface* tab = tab_strip_model->GetTabAtIndex(i);
    // TabInterface::GetContents returns a non-nullptr according to its comment.
    content::WebContents& contents = *tab->GetContents();
    if (IsInvalidMostRecentTab(contents)) {
      continue;
    }
    const base::Time last_active = contents.GetLastActiveTime();
    if (last_active > latest_active_time) {
      latest_active_time = last_active;
      most_recent_tab = tab;
    }
  }

  return most_recent_tab;
#else
  return nullptr;
#endif  // !BUILDFLAG(IS_ANDROID)
}

tabs::TabInterface* GetConsentedRecentTab(
    Profile* profile,
    const AutocompleteProviderClient* client,
    content::WebContents* web_contents) {
  if (!profile || !client || !web_contents ||
      !contextual_search::ContextualSearchService::IsContextSharingEnabled(
          profile->GetPrefs()) ||
      !client->IsPersonalizedUrlDataCollectionActive()) {
    return nullptr;
  }
  return FindMostRecentTab(web_contents);
}

std::optional<AutocompleteProviderClient::ActionChipsPrefetchParams>
GetActionChipsPrefetchParams(Profile* profile,
                             const AutocompleteProviderClient* client,
                             content::WebContents* web_contents) {
  if (!CanZeroSuggestPrefetchCarryActionChips(profile, client)) {
    return std::nullopt;
  }

  const auto* aim_eligibility_service =
      AimEligibilityServiceFactory::GetForProfile(profile);
  const std::vector<omnibox::ToolMode> allowed_tools =
      GetAllowedTools(aim_eligibility_service);
  const std::vector<omnibox::InputType> allowed_inputs =
      GetAllowedInputs(aim_eligibility_service);

  std::optional<std::u16string> tab_title;
  std::string tab_url;
  if (tabs::TabInterface* recent_tab =
          GetConsentedRecentTab(profile, client, web_contents)) {
    content::WebContents& tab_contents = *recent_tab->GetContents();
    tab_title = tab_contents.GetTitle();
    tab_url = tab_contents.GetLastCommittedURL().spec();
  }

  return AutocompleteProviderClient::ActionChipsPrefetchParams{
      .additional_query_params = CreateActionChipsQueryParams(
          tab_title, allowed_tools, allowed_inputs),
      .most_recent_tab_url = std::move(tab_url),
  };
}

}  // namespace action_chips
