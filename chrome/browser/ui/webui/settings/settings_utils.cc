// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/settings_utils.h"

#include <optional>
#include <string>

#include "base/check.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/autofill/autofill_client_util.h"
#include "chrome/browser/autofill/personal_data_manager_factory.h"
#include "chrome/browser/compose/compose_enabling.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service.h"
#include "chrome/browser/dictation/dictation_keyed_service.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/enterprise/browser_management/management_identity.h"
#include "chrome/browser/enterprise/util/managed_browser_utils.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/password_manager/chrome_password_change_service.h"
#include "chrome/browser/password_manager/password_change_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/subscription_eligibility/subscription_eligibility_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/sync/sync_ui_util.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/browser/universal_optout/universal_optout_service_factory.h"
#include "chrome/browser/voice/features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/branded_strings.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/compose/buildflags.h"
#include "components/compose/core/browser/compose_features.h"
#include "components/contextual_tasks/public/features.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/permissions/features.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/strings/grit/components_strings.h"
#include "components/subresource_filter/core/browser/subresource_filter_features.h"
#include "components/subscription_eligibility/subscription_eligibility_service.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/universal_optout/features.h"
#include "components/universal_optout/prefs.h"
#include "components/universal_optout/universal_optout_service.h"
#include "components/url_formatter/url_fixer.h"
#include "components/wallet/core/browser/data_models/country_type.h"
#include "components/wallet/core/browser/walletable_permission_utils.h"
#include "content/public/browser/isolated_web_apps_policy.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "device/vr/buildflags/buildflags.h"
#include "media/base/media_switches.h"
#include "services/device/public/cpp/device_features.h"
#include "services/network/public/cpp/features.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_shortcut_manager.h"
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/account_consistency_mode_manager.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "components/signin/public/browser/account_list_utils.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "components/user_manager/user_manager.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "device/fido/public/features.h"
#include "device/fido/win/webauthn_api.h"
#endif

#if BUILDFLAG(ENABLE_VR)
#include "device/vr/public/cpp/features.h"
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/browser/ui/webui/settings/on_device_ai_settings_handler.h"
#endif

namespace settings_utils {

namespace {

bool HasPaidAiSubscriptionTier(Profile* profile) {
  auto* subscription_service = subscription_eligibility::
      SubscriptionEligibilityServiceFactory::GetForProfile(profile);
  return subscription_service &&
         subscription_service->GetAiSubscriptionTier() > 0;
}

}  // namespace

bool IsGuest(const Profile* profile) {
  CHECK(profile);
#if BUILDFLAG(IS_CHROMEOS)
  const user_manager::UserManager* user_manager =
      user_manager::UserManager::Get();
  CHECK(user_manager);
  return user_manager->IsLoggedInAsGuest() ||
         user_manager->IsLoggedInAsManagedGuestSession();
#else
  return profile->IsGuestSession();
#endif
}

bool IsSecurityKeysSubpageEnabled() {
#if BUILDFLAG(IS_WIN)
  if (base::FeatureList::IsEnabled(device::kWebAuthUseNativeWinApi) &&
      device::WinWebAuthnApi::GetDefault()->IsAvailable()) {
    return false;
  }
#endif
  return true;
}

bool ShouldShowUniversalOptOutSettings(Profile* profile) {
  CHECK(profile);
  if (!base::FeatureList::IsEnabled(
          universal_optout::features::kUniversalOptOut) ||
      !base::FeatureList::IsEnabled(
          universal_optout::features::kUniversalOptOutSettings)) {
    return false;
  }
  if (profile->GetPrefs()->GetBoolean(
          universal_optout::prefs::kUniversalOptOutEnabled)) {
    return true;
  }
  const universal_optout::UniversalOptOutService* service =
      universal_optout::UniversalOptOutServiceFactory::GetForProfile(profile);
  return service && service->IsEligible();
}

bool IsHandTrackingContentSettingEnabled() {
#if BUILDFLAG(ENABLE_VR)
  return device::features::IsHandTrackingEnabled();
#else
  return false;
#endif
}

bool IsLocalNetworkAccessSettingEnabled() {
  return base::FeatureList::IsEnabled(
             network::features::kLocalNetworkAccessChecks) &&
         !network::features::kLocalNetworkAccessChecksWarn.Get();
}

#if BUILDFLAG(ENABLE_SMART_CARD)
bool IsSmartCardReadersContentSettingEnabled(Profile* profile) {
  CHECK(profile);
  return base::FeatureList::IsEnabled(blink::features::kSmartCard) &&
         content::AreIsolatedWebAppsEnabled(profile);
}
#endif

bool IsAdsContentSettingEnabled() {
  return base::FeatureList::IsEnabled(
      subresource_filter::kSafeBrowsingSubresourceFilter);
}

bool IsBlockAutoplayContentSettingEnabled() {
  return base::FeatureList::IsEnabled(media::kAutoplayDisableSettings);
}

bool IsPaymentHandlerContentSettingEnabled() {
  return base::FeatureList::IsEnabled(features::kServiceWorkerPaymentApps);
}

bool IsFederatedIdentityApiContentSettingEnabled() {
  return base::FeatureList::IsEnabled(features::kFedCm);
}

bool AreExperimentalWebPlatformFeaturesEnabled() {
  return base::CommandLine::ForCurrentProcess()->HasSwitch(
      switches::kEnableExperimentalWebPlatformFeatures);
}

bool IsBluetoothDevicesContentSettingEnabled() {
  return base::FeatureList::IsEnabled(
      features::kWebBluetoothNewPermissionsBackend);
}

bool IsCapturedSurfaceControlContentSettingEnabled() {
  return base::FeatureList::IsEnabled(blink::features::kCapturedSurfaceControl);
}

bool IsKeyboardLockContentSettingEnabled() {
  return base::FeatureList::IsEnabled(
      permissions::features::kKeyboardLockPrompt);
}

bool IsWebAppInstallationContentSettingEnabled() {
  return base::FeatureList::IsEnabled(blink::features::kWebAppInstallation);
}

#if BUILDFLAG(IS_CHROMEOS)
bool IsWebPrintingContentSettingEnabled(Profile* profile) {
  CHECK(profile);
  return content::AreIsolatedWebAppsEnabled(profile);
}
#endif

int GetSensorsSiteSettingTitleId() {
  return base::FeatureList::IsEnabled(features::kGenericSensorExtraClasses)
             ? IDS_SITE_SETTINGS_TYPE_MOTION_AND_LIGHT_SENSORS
             : IDS_SITE_SETTINGS_TYPE_MOTION_SENSORS;
}

bool IsSigninAvailable(const Profile* profile) {
  CHECK(profile);
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  ProfileAttributesEntry* profile_entry =
      g_browser_process->profile_manager()
          ? g_browser_process->profile_manager()
                ->GetProfileAttributesStorage()
                .GetProfileAttributesWithPath(profile->GetPath())
          : nullptr;
  return AccountConsistencyModeManager::IsDiceSignInAllowed(profile_entry);
#else
  return false;
#endif
}

bool ShouldShowSearchAggregatorSuggest(Profile* profile) {
  CHECK(profile);
  const TemplateURLService* template_url_service =
      TemplateURLServiceFactory::GetForProfile(profile);
  return template_url_service &&
         template_url_service->GetEnterpriseSearchAggregatorEngine();
}

SyncStatusLabels GetSyncStatusLabelsForPeopleSettings(Profile* profile) {
  CHECK(profile);
  syncer::SyncService* service = SyncServiceFactory::GetForProfile(profile);
  SyncStatusLabels status_labels = GetSyncStatusLabelsForSettings(service);
  if (service) {
    const syncer::SyncService::UserActionableError error =
        service->GetUserActionableError();
    const signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile);
    // Avoid reacting to UserActionableError::kSignInNeedsUpdate in case of no
    // sync consent, as the signin-pending state is not considered to be an
    // error here.
    if (error != syncer::SyncService::UserActionableError::kNone &&
        (error !=
             syncer::SyncService::UserActionableError::kSignInNeedsUpdate ||
         (identity_manager &&
          identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSync)))) {
      status_labels = GetAvatarSyncErrorLabelsForSettings(profile, error);
    }
  }
  return status_labels;
}

std::optional<std::string> GetManagedAccountDomain(Profile* profile) {
  CHECK(profile);
  const signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager ||
      !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin) ||
      !enterprise_util::UserAcceptedAccountManagement(profile)) {
    return std::nullopt;
  }
  const CoreAccountInfo primary_account_info =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  std::string domain =
      enterprise_util::GetDomainFromEmail(primary_account_info.email);
  if (domain.empty()) {
    return std::nullopt;
  }
  return domain;
}

bool IsSyncPassphraseRequiredForSettings(
    const syncer::SyncUserSettings* sync_user_settings) {
  CHECK(sync_user_settings);
  // Use IsPassphraseRequired() rather than
  // IsPassphraseRequiredForPreferredDataTypes() so the passphrase UI shows
  // even when no encrypted data types are enabled. Special-case incomplete
  // initial sync setup so the user isn't prompted before confirming setup.
  return sync_user_settings->IsPassphraseRequired() &&
         sync_user_settings->IsInitialSyncFeatureSetupComplete();
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
AccountInfo GetChromeSigninUserChoiceAccount(Profile* profile) {
  CHECK(profile);
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager) {
    return AccountInfo();
  }
  // Gets the Chrome signed-in account or the first signed-in account in the
  // cookie jar (with an available refresh token).
  return signin::GetSingleAccountForPromos(
      identity_manager,
      AccountPreviewDataServiceFactory::GetForProfile(profile),
      g_browser_process->local_state());
}
#endif

#if !BUILDFLAG(IS_CHROMEOS)
bool IsProfileShortcutSettingVisible(const Profile* profile) {
  CHECK(profile);
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  if (!profile_manager ||
      profile_manager->GetProfileAttributesStorage().GetNumberOfProfiles() <=
          1u) {
    return false;
  }
  ProfileShortcutManager* shortcut_manager =
      profile_manager->profile_shortcut_manager();
  return shortcut_manager &&
         shortcut_manager->CanCreateProfileShortcut(profile->GetPath());
}
#endif

std::string_view GetAiSettingsSection(Profile* profile,
                                      bool should_show_glic_settings_page) {
  CHECK(profile);
  // Profiles without a GlicKeyedService (shown via
  // kAiSettingsPageForceAvailable) get the Gemini section from
  // GetGlicProviderSpec()'s fallback.
  return should_show_glic_settings_page
             ? glic::GetGlicProviderSpec(profile).GetSettingsSectionId()
             : "";
}

bool IsAgentsSettingsEnabled(Profile* profile) {
  CHECK(profile);
  return agents::AgentServiceFactory::GetForProfile(profile) != nullptr;
}

bool ShouldShowInlineCueMenuControl(Profile* profile,
                                    bool should_show_glic_settings_page) {
  CHECK(profile);
  return (glic::GetGlicProviderSpec(profile).SupportsFeature(
              glic::GlicFeature::kSelectionInlineCue) &&
          should_show_glic_settings_page) ||
         base::FeatureList::IsEnabled(
             optimization_guide::features::kAiSettingsPageForceAvailable);
}

AiPageVisibility GetAiPageVisibility(Profile* profile,
                                     bool should_show_glic_settings_page) {
  CHECK(profile);
  AiPageVisibility visibility;
  visibility.ai_settings_section =
      GetAiSettingsSection(profile, should_show_glic_settings_page);

#if BUILDFLAG(ENABLE_COMPOSE)
  const bool compose_enabled = ComposeEnabling::IsEnabledForProfile(profile);
  const bool compose_visible = ComposeEnabling::IsSettingVisible(profile);
#else
  const bool compose_enabled = false;
  const bool compose_visible = false;
#endif  // BUILDFLAG(ENABLE_COMPOSE)
  visibility.enable_compose_proactive_nudge =
      compose_enabled && base::FeatureList::IsEnabled(
                             compose::features::kEnableComposeProactiveNudge);

  auto* dictation_keyed_service =
      dictation::DictationKeyedService::Get(profile);
  const bool dictation_visible =
      dictation_keyed_service &&
      dictation_keyed_service->ShouldShowSettingsPage();
  visibility.show_dictation_on_device_setting =
      dictation_visible &&
      base::FeatureList::IsEnabled(dictation::kDictationOnDeviceSetting);
  auto* ttc_keyed_service = ttc::TtcKeyedService::Get(profile);
  const bool ttc_visible = ttc_keyed_service && ttc_keyed_service->IsEnabled();

  auto* password_change_service =
      PasswordChangeServiceFactory::GetForProfile(profile);
  const bool password_change_visible =
      password_change_service &&
      password_change_service->UserIsActivePasswordChangeUser();
  const bool ai_suggestions_visible =
      base::FeatureList::IsEnabled(contextual_cueing::kContextualCueingV2);
  const bool skills_visible =
      glic::GetGlicProviderSpec(profile).SupportsFeature(
          glic::GlicFeature::kSkills);
  const bool indigo_visible = base::FeatureList::IsEnabled(features::kIndigo);
  const bool workspace_visible =
      base::FeatureList::IsEnabled(features::kGoogleSearchAiModeWorkspace);

  const bool force_available = base::FeatureList::IsEnabled(
      optimization_guide::features::kAiSettingsPageForceAvailable);

  visibility.show_compose_control = compose_visible || force_available;
  visibility.show_password_change_control =
      password_change_visible || force_available;
  visibility.show_ai_suggestions_control =
      ai_suggestions_visible || force_available;
  visibility.show_inline_cue_menu_control =
      ShouldShowInlineCueMenuControl(profile, should_show_glic_settings_page);
  visibility.show_skills_setting_page = skills_visible || force_available;
  visibility.show_indigo_control = indigo_visible || force_available;
  visibility.show_google_search_ai_mode_workspace_control =
      workspace_visible || force_available;
  visibility.show_dictation_control = dictation_visible || force_available;
  visibility.show_ttc_control = ttc_visible || force_available;
  const bool voice_features_enabled =
      base::FeatureList::IsEnabled(voice::kVoiceFeaturesSettings);
  visibility.show_voice_features_page =
      visibility.show_ttc_control ||
      (visibility.show_dictation_control && voice_features_enabled);
  visibility.show_dictation_page =
      visibility.show_dictation_control && !visibility.show_voice_features_page;

  visibility.enable_ai_mode_search_setting =
      contextual_tasks::ContextualTasksContextService::
          GetIsSmartTabSharingEnabled(profile) &&
      base::FeatureList::IsEnabled(
          contextual_tasks::
              kContextualTasksContextSmartTabSharingDefaultOnAvailability);

  bool show_ai_features_section =
      force_available || compose_visible || password_change_visible ||
      ai_suggestions_visible || visibility.show_inline_cue_menu_control ||
      skills_visible || indigo_visible || workspace_visible ||
      dictation_visible || ttc_visible;

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // The AI features section is always shown on branded builds (it hosts the On
  // Device AI setting).
  visibility.show_on_device_ai_advanced_settings =
      base::FeatureList::IsEnabled(features::kOnDeviceModelAdvancedSettings);
  show_ai_features_section = true;
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

  visibility.show_agents_settings = IsAgentsSettingsEnabled(profile);
  show_ai_features_section |= visibility.show_agents_settings;

  visibility.show_ai_features_section = show_ai_features_section;
  visibility.show_ai_page = !visibility.ai_settings_section.empty() ||
                            show_ai_features_section ||
                            visibility.enable_ai_mode_search_setting;
  return visibility;
}

bool ShouldShowGeminiPersonalContextLink(Profile* profile) {
  CHECK(profile);
  return base::FeatureList::IsEnabled(features::kGlicPersonalContext) &&
         HasPaidAiSubscriptionTier(profile);
}

bool ShouldShowGeminiInstructionsLink(Profile* profile) {
  CHECK(profile);
  if (base::FeatureList::IsEnabled(features::kGlicPersonalContext)) {
    return !HasPaidAiSubscriptionTier(profile);
  }
  return base::FeatureList::IsEnabled(features::kGlicGeminiInstructions);
}

bool ShouldShowGlicShakeTrigger() {
  return base::FeatureList::IsEnabled(features::kGlicShakeTrigger) &&
         features::kGlicShakeTriggerShouldTrigger.Get();
}

std::u16string GetGeicDeviceManagerDomain() {
  std::optional<std::string> device_manager = GetDeviceManagerIdentity();
  if (device_manager && !device_manager->empty()) {
    return base::UTF8ToUTF16(*device_manager);
  }
  return l10n_util::GetStringUTF16(IDS_SETTINGS_GEIC_DEFAULT_MANAGEMENT_DOMAIN);
}

bool IsAutofillGmailOtpFillingEnabled() {
  // The Gmail OTP filling opt-in is shared by Actor OTP filling and Autofill
  // Gmail OTP suggestions so the two features don't depend on each other for
  // launch.
  return base::FeatureList::IsEnabled(
             features::kGlicActorAutofillOneTimePassword) ||
         base::FeatureList::IsEnabled(
             autofill::features::kAutofillShowGmailOtpSuggestions);
}

bool IsShoppingIntegrationEnabled() {
  return base::FeatureList::IsEnabled(
             autofill::features::kAutofillAmbientAutofill) ||
         base::FeatureList::IsEnabled(
             autofill::features::kAutofillAiWalletShopping);
}

bool IsUserEligibleForWalletablePassDetection(Profile* profile) {
  CHECK(profile);
  return wallet::IsEligibleForWalletablePassDetection(
      IdentityManagerFactory::GetForProfile(profile->GetOriginalProfile()),
      wallet::GeoIpCountryCode(
          autofill::GetCountryCodeFromVariations().value()));
}

bool ShouldShowPayOverTimeSettings(Profile* profile) {
  CHECK(profile);
  const autofill::PersonalDataManager* pdm =
      autofill::PersonalDataManagerFactory::GetForBrowserContext(profile);
  CHECK(pdm);
  return pdm->payments_data_manager().ShouldShowBnplSettings();
}

bool FixupAndValidateStartupPage(const std::string& url_string,
                                 GURL* fixed_url) {
  GURL url = url_formatter::FixupURL(url_string);
  bool valid = url.is_valid() && !extensions::ExtensionTabUtil::IsKillURL(url);
  if (valid && fixed_url) {
    fixed_url->Swap(&url);
  }
  return valid;
}

void MaybeNotifySettingsCustomEvent(content::WebContents* web_contents,
                                    ui::CustomElementEventType event_type) {
  if (!base::FeatureList::IsEnabled(metrics::kSettingsGlowupJourneys)) {
    return;
  }
  // Unit tests (e.g., `SiteSettingsHandlerTest`, `SearchEnginesHandlerTest`)
  // run with a detached `TestWebUI` without a `WebContents` or
  // `BrowserWindowInterface`.
  if (!web_contents) {
    return;
  }
  BrowserWindowInterface* const browser =
      webui::GetBrowserWindowInterface(web_contents);
  if (!browser) {
    return;
  }
  BrowserElements* const browser_elements = BrowserElements::From(browser);
  if (!browser_elements) {
    return;
  }
  browser_elements->NotifyEvent(kBrowserViewElementId, event_type);
}

void MaybeNotifySettingsCustomEvent(content::WebUI* web_ui,
                                    ui::CustomElementEventType event_type) {
  CHECK(web_ui);
  MaybeNotifySettingsCustomEvent(web_ui->GetWebContents(), event_type);
}

}  // namespace settings_utils
