// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/people_section.h"

#include "base/check.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/grit/branded_strings.h"
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "base/functional/bind.h"
#include "components/metrics/metrics_reporting_choice_service.h"
#include "components/prefs/pref_service.h"
#include "components/spellcheck/browser/pref_names.h"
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

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#if BUILDFLAG(IS_CHROMEOS)
constexpr SettingId kSpellCheckId = SettingId::kOpenChromeOsEnhancedSpellCheck;
#else
constexpr SettingId kSpellCheckId = SettingId::kEnhancedSpellCheck;
#endif
#endif

}  // namespace

PeopleSection::PeopleSection(SettingsSearchRegistry* registry, Profile* profile)
    : SettingsSection(registry), profile_(profile) {
  CHECK(profile_);
  RegisterSearchItems();
}

PeopleSection::~PeopleSection() = default;

void PeopleSection::RegisterSearchItems() {
  // Mirrors page_visibility.ts: guests don't get the People (or Home) page on
  // any platform.
  if (settings_utils::IsGuest(profile_)) {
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

  if (ProfileManager* profile_manager = g_browser_process->profile_manager();
      profile_manager && profile_manager->profile_shortcut_manager()) {
    profile_attributes_observation_.Observe(
        &profile_manager->GetProfileAttributesStorage());
    UpdateCreateProfileShortcutItem();
  }
#endif

  Page google_services(registry(), chrome::kGoogleServicesSubpage,
                       kGoogleServicesBreadcrumbs);
#if !BUILDFLAG(IS_CHROMEOS)
  // Mirrors loadTimeData "signinAvailable".
  if (settings_utils::IsSigninAvailable(profile_)) {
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
  if (settings_utils::ShouldShowSearchAggregatorSuggest(profile_)) {
    google_services.Add(SettingId::kSearchAggregatorSuggest,
                        IDS_SETTINGS_SEARCH_AGGREGATOR_PREF);
  }

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  pref_change_registrar_.Init(profile_->GetPrefs());
  pref_change_registrar_.Add(
      spellcheck::prefs::kSpellCheckDictionaries,
      base::BindRepeating(&PeopleSection::UpdateEnhancedSpellCheckItem,
                          base::Unretained(this)));
  UpdateEnhancedSpellCheckItem();
#endif
}

#if !BUILDFLAG(IS_CHROMEOS)
void PeopleSection::OnProfileAdded(const base::FilePath& profile_path) {
  UpdateCreateProfileShortcutItem();
}

void PeopleSection::OnProfileWasRemoved(const base::FilePath& profile_path,
                                        const std::u16string& profile_name) {
  UpdateCreateProfileShortcutItem();
}

void PeopleSection::UpdateCreateProfileShortcutItem() {
  const bool shown = settings_utils::IsProfileShortcutSettingVisible(profile_);
  if (shown == create_profile_shortcut_shown_) {
    return;
  }
  create_profile_shortcut_shown_ = shown;
  if (!shown) {
    registry()->RemoveItem(SettingId::kCreateProfileShortcut);
    return;
  }
  Page(registry(), chrome::kManageProfileSubPage, kManageProfileBreadcrumbs)
      .Add(SettingId::kCreateProfileShortcut, IDS_SETTINGS_CREATE_SHORTCUT);
}
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
void PeopleSection::UpdateEnhancedSpellCheckItem() {
  // LINT.IfChange(ShowSpellCheckControl)
  // Mirrors showSpellCheckControlToggle_() / showSpellCheckControlLink_() in
  // personalization_options.ts.
  const bool shown = !profile_->GetPrefs()
                          ->GetList(spellcheck::prefs::kSpellCheckDictionaries)
                          .empty();
  // LINT.ThenChange(
  //     //chrome/browser/resources/settings/privacy_page/personalization_options.ts:ShowSpellCheckControlToggle,
  //     //chrome/browser/resources/settings/privacy_page/personalization_options.ts:ShowSpellCheckControlLink)
  if (shown == enhanced_spell_check_shown_) {
    return;
  }
  enhanced_spell_check_shown_ = shown;
  if (!shown) {
    registry()->RemoveItem(kSpellCheckId);
    return;
  }
  Page(registry(), chrome::kGoogleServicesSubpage, kGoogleServicesBreadcrumbs)
      .Add(kSpellCheckId, IDS_SETTINGS_SPELLING_PREF);
}
#endif

}  // namespace settings_search
