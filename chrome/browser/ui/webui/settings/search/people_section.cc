// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/people_section.h"

#include "base/check.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/grit/branded_strings.h"
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "components/metrics/metrics_reporting_choice_service.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kHomeBreadcrumbs[] = {IDS_SETTINGS_HOME};
#if !BUILDFLAG(IS_CHROMEOS)
constexpr int kManageProfileBreadcrumbs[] = {IDS_SETTINGS_HOME,
                                             IDS_SETTINGS_CUSTOMIZE_PROFILE};
#endif
constexpr int kGoogleServicesBreadcrumbs[] = {
    IDS_SETTINGS_HOME, IDS_SETTINGS_GOOGLE_SERVICES_PAGE_TITLE};

}  // namespace

PeopleSection::PeopleSection(SettingsSearchRegistry* registry, Profile* profile)
    : SettingsSection(registry) {
  CHECK(profile);
  RegisterSearchItems(profile);
}

PeopleSection::~PeopleSection() = default;

void PeopleSection::RegisterSearchItems(Profile* profile) {
  // Mirrors page_visibility.ts: guests don't get the People (or Home) page on
  // any platform.
  if (settings_utils::IsGuest(profile)) {
    return;
  }

  Page(registry(), /*sub_page=*/"", /*breadcrumb_ids=*/{})
      .Add(SettingId::kHome, IDS_SETTINGS_HOME, IDS_SETTINGS_TAG_HOME);

  Page home(registry(), /*sub_page=*/"", kHomeBreadcrumbs);
  // TODO(b/571674049): Hide `kGoogleServices` and route Google services
  // controls to `/syncSetup` while syncing in the sign-in/sync observer CL.
  home.AddLink(SettingId::kGoogleServices, chrome::kGoogleServicesSubpage,
               IDS_SETTINGS_GOOGLE_SERVICES_PAGE_TITLE);

#if !BUILDFLAG(IS_CHROMEOS)
  home.AddLink(SettingId::kCustomizeProfile, chrome::kManageProfileSubPage,
               IDS_SETTINGS_CUSTOMIZE_PROFILE,
               IDS_SETTINGS_TAG_CUSTOMIZE_PROFILE);
  // The route opens the Home page with the import dialog showing.
  home.AddLink(SettingId::kImportData, chrome::kImportDataSubPage,
               IDS_SETTINGS_IMPORT_SETTINGS_TITLE,
               IDS_SETTINGS_TAG_IMPORT_DATA);

  Page manage_profile(registry(), chrome::kManageProfileSubPage,
                      kManageProfileBreadcrumbs);
  manage_profile.Add(SettingId::kProfileName, IDS_SETTING_NAME_YOUR_PROFILE);
  manage_profile.Add(SettingId::kProfileThemeColor,
                     IDS_SETTINGS_PICK_A_THEME_COLOR);
  manage_profile.Add(SettingId::kProfileAvatar, IDS_SETTINGS_PICK_AN_AVATAR);
#endif

  Page google_services(registry(), chrome::kGoogleServicesSubpage,
                       kGoogleServicesBreadcrumbs);
#if !BUILDFLAG(IS_CHROMEOS)
  // Mirrors loadTimeData "signinAvailable".
  if (settings_utils::IsSigninAvailable(profile)) {
    google_services.Add(SettingId::kAllowChromeSignin,
                        IDS_SETTINGS_SIGNIN_ALLOWED);
  }
#endif
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // Mirrors loadTimeData "shouldUseMetricsConsentRestructure".
  if (!metrics::MetricsReportingChoiceService::
          ShouldUseMetricsConsentRestructure()) {
#if BUILDFLAG(IS_CHROMEOS)
    google_services.Add(SettingId::kOpenChromeOsMetricsReporting,
                        IDS_SETTINGS_ENABLE_LOGGING_PREF);
#else
    google_services.Add(SettingId::kMetricsReporting,
                        IDS_SETTINGS_ENABLE_LOGGING_PREF);
#endif
  }
#endif
  google_services.Add(SettingId::kMakeSearchesAndBrowsingBetter,
                      IDS_SETTINGS_ENABLE_URL_KEYED_ANONYMIZED_DATA_COLLECTION);
  google_services.Add(SettingId::kImproveSearchSuggestions,
                      IDS_SETTINGS_SUGGEST_PREF);

  // Mirrors loadTimeData "showSearchAggregatorSuggest".
  if (settings_utils::ShouldShowSearchAggregatorSuggest(profile)) {
    google_services.Add(SettingId::kSearchAggregatorSuggest,
                        IDS_SETTINGS_SEARCH_AGGREGATOR_PREF);
  }
}

}  // namespace settings_search
