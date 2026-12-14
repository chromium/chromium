// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/people_section.h"

#include <optional>
#include <string_view>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/commerce/shopping_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/regional_capabilities/regional_capabilities_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/sync/sync_ui_util.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/commerce/core/shopping_service.h"
#include "components/prefs/pref_service.h"
#include "components/regional_capabilities/regional_capabilities_service.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/identity_manager/identity_utils.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/features.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/service/sync_user_settings.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#include "chromeos/constants/pref_names.h"
#else
#include "chrome/browser/browser_process.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_pref_names.h"
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "components/signin/core/browser/account_list_utils.h"
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "components/metrics/metrics_reporting_choice_service.h"
#include "components/spellcheck/browser/pref_names.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kHomeBreadcrumbs[] = {IDS_SETTINGS_HOME};
constexpr int kAccountBreadcrumbs[] = {IDS_SETTINGS_HOME,
                                       IDS_SETTINGS_ACCOUNT_PAGE_TITLE};
constexpr int kSyncSetupBreadcrumbs[] = {
    IDS_SETTINGS_HOME, IDS_SETTINGS_SYNC_SYNC_AND_NON_PERSONALIZED_SERVICES};
constexpr int kSyncSetupAdvancedBreadcrumbs[] = {
    IDS_SETTINGS_HOME, IDS_SETTINGS_SYNC_SYNC_AND_NON_PERSONALIZED_SERVICES,
    IDS_SETTINGS_NEW_SYNC_ADVANCED_PAGE_TITLE};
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

struct SyncDataTypeItem {
  SettingId id;
  syncer::UserSelectableType type;
  int title_id;
};

constexpr SyncDataTypeItem kSharedSyncDataTypes[] = {
    {SettingId::kSyncBookmarks, syncer::UserSelectableType::kBookmarks,
     IDS_SETTINGS_BOOKMARKS_CHECKBOX_LABEL},
    {SettingId::kSyncReadingList, syncer::UserSelectableType::kReadingList,
     IDS_SETTINGS_READING_LIST_CHECKBOX_LABEL},
    {SettingId::kSyncAddressesAndMore, syncer::UserSelectableType::kAutofill,
     IDS_SETTINGS_AUTOFILL_CHECKBOX_LABEL},
    {SettingId::kSyncPaymentMethods, syncer::UserSelectableType::kPayments,
     IDS_SYNC_DATATYPE_PAYMENTS_AND_INFO},
    {SettingId::kSyncPasswordsAndPasskeys,
     syncer::UserSelectableType::kPasswords,
     IDS_SETTINGS_PASSWORDS_AND_PASSKEYS_CHECKBOX_LABEL},
    {SettingId::kSyncSettings, syncer::UserSelectableType::kPreferences,
     IDS_SETTINGS_SETTINGS_CHECKBOX_LABEL},
    {SettingId::kSyncApps, syncer::UserSelectableType::kApps,
     IDS_SETTINGS_APPS_CHECKBOX_LABEL},
    {SettingId::kSyncExtensions, syncer::UserSelectableType::kExtensions,
     IDS_SETTINGS_EXTENSIONS_CHECKBOX_LABEL},
    {SettingId::kSyncThemes, syncer::UserSelectableType::kThemes,
     IDS_SETTINGS_THEME_CHECKBOX_LABEL},
    {SettingId::kSyncProductComparisons,
     syncer::UserSelectableType::kProductComparison,
     IDS_SETTINGS_PRODUCT_COMPARISONS_CHECKBOX_LABEL},
};

constexpr SyncDataTypeItem kSyncOnlyDataTypes[] = {
    {SettingId::kSyncHistory, syncer::UserSelectableType::kHistory,
     IDS_SETTINGS_HISTORY_CHECKBOX_LABEL},
    {SettingId::kSyncOpenTabs, syncer::UserSelectableType::kTabs,
     IDS_SETTINGS_OPEN_TABS_CHECKBOX_LABEL},
    {SettingId::kSyncSavedTabGroups,
     syncer::UserSelectableType::kSavedTabGroups,
     IDS_SETTINGS_SAVED_TAB_GROUPS_CHECKBOX_LABEL},
};

// LINT.IfChange(ShouldShowSyncTogglesForStatusAction)
// Mirrors shouldShowSyncTogglesForStatusAction() in sync_browser_proxy.ts.
bool ShouldShowSyncTogglesForStatusAction(SyncStatusActionType action) {
  switch (action) {
    case SyncStatusActionType::kEnterPassphrase:
    case SyncStatusActionType::kRetrieveTrustedVaultKeys:
    case SyncStatusActionType::kConfirmSyncSettings:
    case SyncStatusActionType::kShowBookmarksLimitHelpArticle:
      return true;
    case SyncStatusActionType::kNoAction:
    case SyncStatusActionType::kReauthenticate:
    case SyncStatusActionType::kUpgradeClient:
      return false;
  }
}
// LINT.ThenChange(//chrome/browser/resources/settings_shared/people_page/sync_browser_proxy.ts:ShouldShowSyncTogglesForStatusAction)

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

#if !BUILDFLAG(IS_CHROMEOS)
  Page home(registry(), /*sub_page=*/"", kHomeBreadcrumbs);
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

  if (ProfileManager* profile_manager = g_browser_process->profile_manager()) {
    profile_attributes_observation_.Observe(
        &profile_manager->GetProfileAttributesStorage());
    if (profile_manager->profile_shortcut_manager()) {
      UpdateCreateProfileShortcutItem();
    }
  }
#endif

  if (signin::IdentityManager* identity_manager =
          IdentityManagerFactory::GetForProfile(profile_)) {
    identity_manager_observation_.Observe(identity_manager);
  }
  if (syncer::SyncService* sync_service =
          SyncServiceFactory::GetForProfile(profile_)) {
    sync_service_observation_.Observe(sync_service);
  }
  pref_change_registrar_.Init(profile_->GetPrefs());
#if BUILDFLAG(IS_CHROMEOS)
  pref_change_registrar_.Add(
      chromeos::prefs::kFloatingSsoEnabled,
      base::BindRepeating(&PeopleSection::UpdateSignInAndSyncItems,
                          base::Unretained(this)));
#else
  pref_change_registrar_.Add(
      prefs::kSigninAllowed,
      base::BindRepeating(&PeopleSection::UpdateSignInAndSyncItems,
                          base::Unretained(this)));
#endif
  UpdateSignInAndSyncItems();

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  pref_change_registrar_.Add(
      spellcheck::prefs::kSpellCheckDictionaries,
      base::BindRepeating(&PeopleSection::UpdateEnhancedSpellCheckItem,
                          base::Unretained(this)));
  UpdateEnhancedSpellCheckItem();
#endif
}

SettingsSection::Page PeopleSection::GoogleServicesPage() {
  if (is_syncing_) {
    return Page(registry(), chrome::kSyncSetupSubPage, kSyncSetupBreadcrumbs);
  }
  return Page(registry(), chrome::kGoogleServicesSubpage,
              kGoogleServicesBreadcrumbs);
}

struct PeopleSection::SignInSyncState {
  raw_ptr<signin::IdentityManager> identity_manager = nullptr;
  signin::SignedInState signed_in_state = signin::SignedInState::kSignedOut;
  bool is_signed_in = false;
  bool is_syncing = false;
  bool has_error = false;
  SyncStatusActionType status_action = SyncStatusActionType::kNoAction;
};

void PeopleSection::AddTrackedItem(Page& page,
                                   SettingId id,
                                   int title_id,
                                   std::optional<int> synonyms_id) {
  page.Add(id, title_id, synonyms_id);
  signin_sync_item_ids_.push_back(id);
}

void PeopleSection::AddTrackedLink(Page& page,
                                   SettingId id,
                                   std::string_view sub_page,
                                   int title_id,
                                   std::optional<int> synonyms_id) {
  page.AddLink(id, sub_page, title_id, synonyms_id);
  signin_sync_item_ids_.push_back(id);
}

PeopleSection::SignInSyncState PeopleSection::ComputeSignInSyncState() const {
  SignInSyncState state;
  state.identity_manager = IdentityManagerFactory::GetForProfile(profile_);
  state.signed_in_state = state.identity_manager
                              ? signin::GetSignedInState(state.identity_manager)
                              : signin::SignedInState::kSignedOut;
  state.is_signed_in =
      state.signed_in_state == signin::SignedInState::kSignedIn;
  state.is_syncing =
      state.signed_in_state == signin::SignedInState::kSyncing ||
      state.signed_in_state == signin::SignedInState::kSyncPaused;

  const SyncStatusLabels status_labels =
      settings_utils::GetSyncStatusLabelsForPeopleSettings(profile_);
  state.has_error =
      status_labels.message_type == SyncStatusMessageType::kSyncError ||
      status_labels.message_type ==
          SyncStatusMessageType::kPasswordsOnlySyncError;
  state.status_action = status_labels.action_type;
  return state;
}

void PeopleSection::UpdateSignInAndSyncItems() {
  for (SettingId id : signin_sync_item_ids_) {
    registry()->RemoveItem(id);
  }
  signin_sync_item_ids_.clear();

  const SignInSyncState state = ComputeSignInSyncState();
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  const bool was_syncing = is_syncing_;
#endif
  is_syncing_ = state.is_syncing;

  RegisterHomeSignInItems(state);
  if (state.is_signed_in) {
    RegisterAccountItems(state);
  }
  RegisterSyncControlsItems(state);
  RegisterGoogleServicesItems(state);

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // Re-register Enhanced spell check if its host page switched between
  // `/googleServices` and `/syncSetup`.
  if (was_syncing != is_syncing_ && enhanced_spell_check_shown_) {
    registry()->RemoveItem(kSpellCheckId);
    enhanced_spell_check_shown_ = false;
    UpdateEnhancedSpellCheckItem();
  }
#endif
}

void PeopleSection::RegisterHomeSignInItems(const SignInSyncState& state) {
  Page home(registry(), /*sub_page=*/"", kHomeBreadcrumbs);
  if (state.is_signed_in) {
    AddTrackedLink(home, SettingId::kAccount, chrome::kAccountSubPage,
                   IDS_SETTINGS_ACCOUNT_PAGE_TITLE,
                   IDS_SETTINGS_TAG_YOUR_ACCOUNT);
  }
  if (state.is_syncing) {
    AddTrackedLink(home, SettingId::kSyncAndGoogleServices,
                   chrome::kSyncSetupSubPage,
                   IDS_SETTINGS_SYNC_SYNC_AND_NON_PERSONALIZED_SERVICES,
                   IDS_SETTINGS_TAG_SYNC_AND_GOOGLE_SERVICES);
  } else {
    AddTrackedLink(home, SettingId::kGoogleServices,
                   chrome::kGoogleServicesSubpage,
                   IDS_SETTINGS_GOOGLE_SERVICES_PAGE_TITLE);
  }

#if !BUILDFLAG(IS_CHROMEOS)
  const bool signin_allowed =
      profile_->GetPrefs()->GetBoolean(prefs::kSigninAllowed);
  const bool sync_system_enabled =
      SyncServiceFactory::GetForProfile(profile_) != nullptr;
  // Mirrors sync_account_control.html.ts: sign-in button is shown while signed
  // out or web-only signed in.
  if (sync_system_enabled && signin_allowed &&
      (state.signed_in_state == signin::SignedInState::kSignedOut ||
       state.signed_in_state == signin::SignedInState::kWebOnlySignedIn)) {
    AddTrackedItem(home, SettingId::kSignIn,
                   IDS_PROFILE_MENU_SIGNIN_PROMO_BUTTON);
  }

  const bool has_blocking_sync_error =
      state.has_error &&
      state.status_action != SyncStatusActionType::kUpgradeClient &&
      state.status_action !=
          SyncStatusActionType::kShowBookmarksLimitHelpArticle;

  // LINT.IfChange(ShouldShowGoogleAccount)
  // Mirrors people_page.ts: on non-ChromeOS, "Manage your Google Account" sits
  // on the top-level People/Home page while syncing.
  if (state.is_syncing && signin_allowed && !has_blocking_sync_error) {
    AddTrackedItem(home, SettingId::kManageGoogleAccount,
                   IDS_SETTINGS_MANAGE_GOOGLE_ACCOUNT,
                   IDS_SETTINGS_TAG_MANAGE_GOOGLE_ACCOUNT);
  }
  // LINT.ThenChange(//chrome/browser/resources/settings/people_page/people_page.ts:ShouldShowGoogleAccount)
#endif
}

void PeopleSection::RegisterAccountItems(const SignInSyncState& state) {
  Page account(registry(), chrome::kAccountSubPage, kAccountBreadcrumbs);
  if (!state.has_error) {
    AddTrackedItem(account, SettingId::kManageGoogleAccount,
                   IDS_SETTINGS_MANAGE_GOOGLE_ACCOUNT,
                   IDS_SETTINGS_TAG_MANAGE_GOOGLE_ACCOUNT);
  }
#if BUILDFLAG(IS_CHROMEOS)
  AddTrackedItem(account, SettingId::kManageDeviceAccounts,
                 IDS_ACCOUNT_CHROMEOS_DEVICE_ACCOUNTS);
#else
  const bool has_domain =
      enterprise_util::UserAcceptedAccountManagement(profile_) &&
      !state.identity_manager
           ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
           .email.empty();
  if (state.status_action == SyncStatusActionType::kNoAction && !has_domain) {
    AddTrackedItem(account, SettingId::kSignOut, IDS_SETTINGS_SIGN_OUT,
                   IDS_SETTINGS_TAG_SIGN_OUT);
  }
#endif
  if (base::FeatureList::IsEnabled(syncer::kDeviceTabVisibilitySettings)) {
    AddTrackedLink(account, SettingId::kDeviceTabVisibility,
                   chrome::kDeviceTabVisibilitySubPage,
                   IDS_SETTINGS_DEVICE_TAB_VISIBILITY_TITLE);
  }
}

void PeopleSection::RegisterSyncControlsItems(const SignInSyncState& state) {
  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile_);
  const bool has_blocking_sync_error =
      state.has_error &&
      state.status_action != SyncStatusActionType::kUpgradeClient &&
      state.status_action !=
          SyncStatusActionType::kShowBookmarksLimitHelpArticle;
  const bool disallowed_by_policy =
      sync_service &&
      sync_service->HasDisableReason(
          syncer::SyncService::DISABLE_REASON_ENTERPRISE_POLICY);
  const bool sync_disabled = !sync_service || disallowed_by_policy;
  const bool sync_prefs_available =
      SyncServiceFactory::IsSyncAllowed(profile_) && sync_service &&
      sync_service->IsEngineInitialized();
  const syncer::UserSelectableTypeSet registered_types =
      sync_prefs_available
          ? sync_service->GetUserSettings()->GetRegisteredSelectableTypes()
          : syncer::UserSelectableTypeSet();

  // LINT.IfChange(SyncControlsVisibility)
  // Mirrors sync_page.ts / sync_controls.ts.
  const bool show_sync_section =
      state.is_syncing && !sync_disabled &&
      (!state.has_error ||
       ShouldShowSyncTogglesForStatusAction(state.status_action));
  const bool show_account_sync_controls =
      state.is_signed_in && !has_blocking_sync_error &&
      !(sync_prefs_available && sync_service->IsLocalSyncEnabled());
  // LINT.ThenChange(
  //     //chrome/browser/resources/settings/people_page/sync_page.ts:ComputeSyncSectionDisabled,
  //     //chrome/browser/resources/settings/people_page/sync_controls.ts:SyncControlsHidden)

  if (show_sync_section) {
    Page sync_setup(registry(), chrome::kSyncSetupSubPage,
                    kSyncSetupBreadcrumbs);
    AddTrackedLink(sync_setup, SettingId::kManageWhatYouSync,
                   chrome::kSyncSetupAdvancedSubPage,
                   IDS_SETTINGS_NEW_SYNC_ADVANCED_PAGE_TITLE);
  }

  if (show_account_sync_controls || show_sync_section) {
    Page sync_controls =
        show_account_sync_controls
            ? Page(registry(), chrome::kAccountSubPage, kAccountBreadcrumbs)
            : Page(registry(), chrome::kSyncSetupAdvancedSubPage,
                   kSyncSetupAdvancedBreadcrumbs);
    if (show_account_sync_controls) {
      AddTrackedItem(sync_controls, SettingId::kSyncHistoryAndTabs,
                     IDS_SETTINGS_ACCOUNT_HISTORY_TOGGLE);
    }
    for (const SyncDataTypeItem& item : kSharedSyncDataTypes) {
      if (!sync_prefs_available || registered_types.Has(item.type)) {
        AddTrackedItem(sync_controls, item.id, item.title_id);
      }
    }
#if BUILDFLAG(IS_CHROMEOS)
    if (ash::features::IsFloatingSsoAllowed() &&
        profile_->GetPrefs()->GetBoolean(
            chromeos::prefs::kFloatingSsoEnabled) &&
        (!sync_prefs_available ||
         registered_types.Has(syncer::UserSelectableType::kCookies))) {
      AddTrackedItem(sync_controls, SettingId::kSyncCookies,
                     IDS_SETTINGS_COOKIES_CHECKBOX_LABEL);
    }
#endif
    if (show_sync_section) {
      for (const SyncDataTypeItem& item : kSyncOnlyDataTypes) {
        if (!sync_prefs_available || registered_types.Has(item.type)) {
          AddTrackedItem(sync_controls, item.id, item.title_id);
        }
      }
    }
  }

  if (state.is_signed_in || show_sync_section) {
    Page account_or_sync =
        state.is_signed_in
            ? Page(registry(), chrome::kAccountSubPage, kAccountBreadcrumbs)
            : Page(registry(), chrome::kSyncSetupSubPage,
                   kSyncSetupBreadcrumbs);
    if (!profile_->IsChild()) {
      AddTrackedItem(account_or_sync, SettingId::kManageSyncedData,
                     IDS_SETTINGS_ACCOUNT_DATA_DASHBOARD);
    }
    AddTrackedItem(account_or_sync, SettingId::kPersonalizeGoogleServices,
                   IDS_SETTINGS_PERSONALIZE_GOOGLE_SERVICES_TITLE_V2);
    if (regional_capabilities::
            RegionalCapabilitiesService* regional_capabilities =
                regional_capabilities::RegionalCapabilitiesServiceFactory::
                    GetForProfile(profile_);
        regional_capabilities &&
        regional_capabilities->MayShowLinkedGoogleServicesSetting()) {
      AddTrackedItem(account_or_sync, SettingId::kWebAndAppActivity,
                     IDS_SETTINGS_PERSONALIZE_GOOGLE_SERVICES_WAA_TITLE);
      AddTrackedItem(
          account_or_sync, SettingId::kLinkedGoogleServices,
          IDS_SETTINGS_PERSONALIZE_GOOGLE_SERVICES_LINKED_SERVICES_TITLE);
    }
    const bool passphrase_required =
        sync_prefs_available &&
        sync_service->GetUserSettings()->IsPassphraseRequired() &&
        sync_service->GetUserSettings()->IsInitialSyncFeatureSetupComplete();
    if (!passphrase_required) {
      AddTrackedItem(account_or_sync, SettingId::kEncryptionOptions,
                     IDS_SETTINGS_ENCRYPTION_OPTIONS);
    }
  }
}

void PeopleSection::RegisterGoogleServicesItems(const SignInSyncState& state) {
  // Google services controls live on `/googleServices` when not syncing, and on
  // `/syncSetup` (Non-personalized services) while syncing.
  Page google_services = GoogleServicesPage();
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  if (state.identity_manager &&
      !signin::GetSingleAccountForPromos(
           state.identity_manager,
           AccountPreviewDataServiceFactory::GetForProfile(profile_),
           g_browser_process->local_state())
           .IsEmpty()) {
    AddTrackedItem(google_services, SettingId::kChromeSigninUserChoice,
                   IDS_SETTINGS_SIGNIN_CHROME_SIGNIN_OPTIONS_TITLE);
  }
#endif
#if !BUILDFLAG(IS_CHROMEOS)
  // Mirrors loadTimeData "signinAvailable".
  if (settings_utils::IsSigninAvailable(profile_)) {
    AddTrackedItem(google_services, SettingId::kAllowChromeSignin,
                   IDS_SETTINGS_SIGNIN_ALLOWED);
  }
#endif
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // Mirrors loadTimeData "shouldUseMetricsConsentRestructure".
  if (!metrics::MetricsReportingChoiceService::
          ShouldUseMetricsConsentRestructure()) {
#if BUILDFLAG(IS_CHROMEOS)
    AddTrackedItem(google_services, SettingId::kOpenChromeOsMetricsReporting,
                   IDS_SETTINGS_ENABLE_LOGGING_PREF);
#else
    AddTrackedItem(google_services, SettingId::kMetricsReporting,
                   IDS_SETTINGS_ENABLE_LOGGING_PREF);
#endif
  }
#endif
  AddTrackedItem(google_services, SettingId::kMakeSearchesAndBrowsingBetter,
                 IDS_SETTINGS_ENABLE_URL_KEYED_ANONYMIZED_DATA_COLLECTION);
  AddTrackedItem(google_services, SettingId::kImproveSearchSuggestions,
                 IDS_SETTINGS_SUGGEST_PREF);

  // Mirrors loadTimeData "showSearchAggregatorSuggest".
  if (settings_utils::ShouldShowSearchAggregatorSuggest(profile_)) {
    AddTrackedItem(google_services, SettingId::kSearchAggregatorSuggest,
                   IDS_SETTINGS_SEARCH_AGGREGATOR_PREF);
  }

  // LINT.IfChange(ShowPriceEmailNotificationsToggle)
  // Mirrors loadTimeData "changePriceEmailNotificationsEnabled" +
  // personalization_options.ts.
  if (commerce::ShoppingService* shopping_service =
          commerce::ShoppingServiceFactory::GetForBrowserContext(profile_);
      (state.is_signed_in || state.is_syncing) && shopping_service &&
      shopping_service->IsShoppingListEligible()) {
    AddTrackedItem(google_services, SettingId::kPriceTrackingNotifications,
                   IDS_PRICE_TRACKING_SETTINGS_TITLE);
  }
  // LINT.ThenChange(//chrome/browser/resources/settings/privacy_page/personalization_options.ts:ShowPriceEmailNotificationsToggle)
}

void PeopleSection::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  UpdateSignInAndSyncItems();
}

void PeopleSection::OnRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info) {
  UpdateSignInAndSyncItems();
}

void PeopleSection::OnRefreshTokenRemovedForAccount(
    const CoreAccountId& account_id) {
  UpdateSignInAndSyncItems();
}

void PeopleSection::OnAccountsInCookieUpdated(
    const signin::AccountsInCookieJarInfo& accounts_in_cookie_jar_info,
    const GoogleServiceAuthError& error) {
  UpdateSignInAndSyncItems();
}

void PeopleSection::OnErrorStateOfRefreshTokenUpdatedForAccount(
    const CoreAccountInfo& account_info,
    const GoogleServiceAuthError& error,
    signin_metrics::SourceForRefreshTokenOperation token_operation_source) {
  UpdateSignInAndSyncItems();
}

void PeopleSection::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  identity_manager_observation_.Reset();
}

void PeopleSection::OnStateChanged(syncer::SyncService* sync) {
  UpdateSignInAndSyncItems();
}

void PeopleSection::OnSyncShutdown(syncer::SyncService* sync) {
  sync_service_observation_.Reset();
}

#if !BUILDFLAG(IS_CHROMEOS)
void PeopleSection::OnProfileAdded(const base::FilePath& profile_path) {
  UpdateCreateProfileShortcutItem();
}

void PeopleSection::OnProfileWasRemoved(const base::FilePath& profile_path,
                                        const std::u16string& profile_name) {
  UpdateCreateProfileShortcutItem();
}

void PeopleSection::OnProfileUserManagementAcceptanceChanged(
    const base::FilePath& profile_path) {
  if (profile_path == profile_->GetPath()) {
    UpdateSignInAndSyncItems();
  }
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
  GoogleServicesPage().Add(kSpellCheckId, IDS_SETTINGS_SPELLING_PREF);
}
#endif

}  // namespace settings_search
