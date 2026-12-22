// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/settings_ui.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/strings/strcat.h"
#include "base/values.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/browser_features.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/commerce/shopping_service_factory.h"
#include "chrome/browser/compose/compose_enabling.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_context_service.h"
#include "chrome/browser/dictation/dictation_keyed_service.h"
#include "chrome/browser/dictation/features.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/metrics/variations/google_groups_manager_factory.h"
#include "chrome/browser/password_manager/chrome_password_change_service.h"
#include "chrome/browser/password_manager/password_change_service_factory.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_performance_tuning_manager.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_tuning_utils.h"
#include "chrome/browser/personal_context/personal_context_eligibility_service_factory.h"
#include "chrome/browser/preloading/preloading_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/regional_capabilities/regional_capabilities_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ssl/https_upgrades_util.h"
#include "chrome/browser/subscription_eligibility/subscription_eligibility_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/hats/hats_service.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/managed_ui.h"
#include "chrome/browser/ui/passwords/ui_utils.h"
#include "chrome/browser/ui/toasts/toast_features.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/batch_upload_promo/batch_upload_promo_handler.h"
#include "chrome/browser/ui/webui/cr_components/customize_color_scheme_mode/customize_color_scheme_mode_handler.h"
#include "chrome/browser/ui/webui/extension_control_handler.h"
#include "chrome/browser/ui/webui/favicon_source.h"
#include "chrome/browser/ui/webui/managed_ui_handler.h"
#include "chrome/browser/ui/webui/metrics_handler.h"
#include "chrome/browser/ui/webui/plural_string_handler.h"
#include "chrome/browser/ui/webui/sanitized_image/sanitized_image_source.h"
#include "chrome/browser/ui/webui/settings/about_handler.h"
#include "chrome/browser/ui/webui/settings/accessibility_main_handler.h"
#include "chrome/browser/ui/webui/settings/agents_handler.h"
#include "chrome/browser/ui/webui/settings/appearance_handler.h"
#include "chrome/browser/ui/webui/settings/browser_lifetime_handler.h"
#include "chrome/browser/ui/webui/settings/device_tab_visibility_handler.h"
#include "chrome/browser/ui/webui/settings/dictation_handler.h"
#include "chrome/browser/ui/webui/settings/downloads_handler.h"
#include "chrome/browser/ui/webui/settings/font_handler.h"
#include "chrome/browser/ui/webui/settings/glic_handler.h"
#include "chrome/browser/ui/webui/settings/hats_handler.h"
#include "chrome/browser/ui/webui/settings/import_data_handler.h"
#include "chrome/browser/ui/webui/settings/metrics_reporting_handler.h"
#include "chrome/browser/ui/webui/settings/omnibox_everywhere_settings_handler.h"
#include "chrome/browser/ui/webui/settings/on_startup_handler.h"
#include "chrome/browser/ui/webui/settings/password_manager_handler.h"
#include "chrome/browser/ui/webui/settings/people_handler.h"
#include "chrome/browser/ui/webui/settings/performance_handler.h"
#include "chrome/browser/ui/webui/settings/profile_info_handler.h"
#include "chrome/browser/ui/webui/settings/protocol_handlers_handler.h"
#include "chrome/browser/ui/webui/settings/reset_settings_handler.h"
#include "chrome/browser/ui/webui/settings/safety_hub_handler.h"
#include "chrome/browser/ui/webui/settings/saved_info_handler.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_handler.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/search/settings_sections.h"
#include "chrome/browser/ui/webui/settings/search_engines_handler.h"
#include "chrome/browser/ui/webui/settings/security_settings_provider.h"
#include "chrome/browser/ui/webui/settings/settings_clear_browsing_data_handler.h"
#include "chrome/browser/ui/webui/settings/settings_localized_strings_provider.h"
#include "chrome/browser/ui/webui/settings/settings_media_devices_selection_handler.h"
#include "chrome/browser/ui/webui/settings/settings_page_ui_handler.h"
#include "chrome/browser/ui/webui/settings/settings_secure_dns_handler.h"
#include "chrome/browser/ui/webui/settings/settings_security_key_handler.h"
#include "chrome/browser/ui/webui/settings/settings_startup_pages_handler.h"
#include "chrome/browser/ui/webui/settings/settings_telemetry_handler.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/browser/ui/webui/settings/shared_settings_localized_strings_provider.h"
#include "chrome/browser/ui/webui/settings/site_settings_handler.h"
#include "chrome/browser/ui/webui/theme_source.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/settings_resources.h"
#include "chrome/grit/settings_resources_map.h"
#include "components/account_manager_core/account_manager_facade.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/integrators/personal_context/personal_context_autofill_util.h"
#include "components/autofill/core/browser/permissions/autofill_ai/autofill_ai_permission_util.h"
#include "components/autofill/core/browser/permissions/device_reauth_util.h"
#include "components/autofill/core/browser/studies/autofill_experiments.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/browsing_data/core/features.h"
#include "components/commerce/core/commerce_feature_list.h"
#include "components/commerce/core/feature_utils.h"
#include "components/commerce/core/shopping_service.h"
#include "components/compose/core/browser/compose_features.h"
#include "components/content_settings/core/common/features.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/prefs.h"
#include "components/favicon_base/favicon_url_parser.h"
#include "components/history/core/browser/features.h"
#include "components/metrics/metrics_reporting_choice_service.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/password_manager/core/common/password_manager_features.h"
#include "components/performance_manager/public/features.h"
#include "components/personal_context/core/personal_context_eligibility_service.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_service.h"
#include "components/regional_capabilities/regional_capabilities_service.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_switches.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/strings/grit/components_strings.h"
#include "components/subscription_eligibility/subscription_eligibility_service.h"
#include "components/sync/base/features.h"
#include "components/wallet/core/browser/walletable_permission_utils.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/content_features.h"
#include "crypto/crypto_buildflags.h"
#include "printing/buildflags/buildflags.h"
#include "services/device/public/cpp/device_features.h"
#include "third_party/blink/public/public_buildflags.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/webui/tracked_element/tracked_element_handler_document_singleton.h"
#include "ui/webui/webui_util.h"

#if !BUILDFLAG(OPTIMIZE_WEBUI)
#include "chrome/grit/settings_shared_resources.h"
#include "chrome/grit/settings_shared_resources_map.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/webui/settings/languages_handler.h"
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/webui/eche_app_ui/eche_app_manager.h"
#include "chrome/browser/ash/account_manager/account_apps_availability.h"
#include "chrome/browser/ash/account_manager/account_apps_availability_factory.h"
#include "chrome/browser/ash/account_manager/account_manager_util.h"
#include "chrome/browser/ash/eche_app/eche_app_manager_factory.h"
#include "chrome/browser/ash/multidevice_setup/multidevice_setup_client_factory.h"
#include "chrome/browser/ash/phonehub/phone_hub_manager_factory.h"
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/ui/webui/ash/settings/pages/multidevice/multidevice_handler.h"
#include "chrome/browser/ui/webui/ash/settings/pages/people/account_manager_ui_handler.h"
#include "chrome/common/chrome_switches.h"
#include "chromeos/ash/components/account_manager/account_manager_factory.h"
#include "chromeos/ash/components/login/auth/password_visibility_utils.h"
#include "chromeos/ash/components/phonehub/phone_hub_manager.h"
#include "chromeos/ash/experiences/arc/arc_util.h"
#include "chromeos/constants/chromeos_features.h"
#include "components/account_manager_core/chromeos/account_manager.h"
#include "components/user_manager/user.h"
#include "ui/base/ui_base_features.h"
#else  // !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/search/background/ntp_custom_background_service_factory.h"
#include "chrome/browser/signin/account_consistency_mode_manager.h"
#include "chrome/browser/ui/webui/cr_components/signin/signin_utils_handler.h"
#include "chrome/browser/ui/webui/cr_components/theme_color_picker/theme_color_picker_handler.h"
#include "chrome/browser/ui/webui/settings/captions_handler.h"
#include "chrome/browser/ui/webui/settings/settings_default_browser_handler.h"
#include "chrome/browser/ui/webui/settings/settings_manage_profile_handler.h"
#include "chrome/browser/ui/webui/settings/system_handler.h"
#include "chrome/browser/ui/webui/whats_new/whats_new_util.h"
#include "components/language/core/common/language_experiments.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
#include "chrome/browser/ui/webui/settings/on_device_ai_settings_handler.h"
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/ui/webui/settings/mac_system_settings_handler.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "chrome/install_static/install_util.h"
#endif  // BUILDFLAG(IS_WIN)

namespace settings {

namespace {

std::string_view GetAiSettingsSection(
    Profile* profile,
    const glic::GlicEnabling::ProfileEnablement& enablement) {
  // Profiles without a GlicKeyedService (shown via
  // kAiSettingsPageForceAvailable) get the Gemini section from
  // GetGlicProviderSpec()'s fallback.
  return enablement.ShouldShowSettingsPage()
             ? glic::GetGlicProviderSpec(profile).GetSettingsSectionId()
             : "";
}

bool IsAgentsSettingsEnabled(Profile* profile) {
  return agents::AgentServiceFactory::GetForProfile(profile) != nullptr;
}

}  // namespace

using optimization_guide::UserVisibleFeatureKey;

// static
void SettingsUI::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterBooleanPref(prefs::kImportDialogAutofillFormData, true);
  registry->RegisterBooleanPref(prefs::kImportDialogBookmarks, true);
  registry->RegisterBooleanPref(prefs::kImportDialogHistory, true);
  registry->RegisterBooleanPref(prefs::kImportDialogSavedPasswords, true);
  registry->RegisterBooleanPref(prefs::kImportDialogSearchEngine, true);
}

SettingsUI::SettingsUI(content::WebUI* web_ui)
    : ui::MojoWebUIController(web_ui, /*enable_chrome_send=*/true) {
  Profile* profile = Profile::FromWebUI(web_ui);
  content::WebUIDataSource* html_source =
      content::WebUIDataSource::CreateAndAdd(
          web_ui->GetWebContents()->GetBrowserContext(),
          chrome::kChromeUISettingsHost);
  html_source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::WorkerSrc,
      "worker-src blob: chrome://resources 'self';");

  AddSettingsPageUIHandler(std::make_unique<AppearanceHandler>(web_ui));

#if BUILDFLAG(IS_CHROMEOS)
  AddSettingsPageUIHandler(std::make_unique<LanguagesHandler>(profile));
#endif  // BUILDFLAG(IS_CHROMEOS)

  AddSettingsPageUIHandler(std::make_unique<AccessibilityMainHandler>());
  AddSettingsPageUIHandler(std::make_unique<BrowserLifetimeHandler>());
  AddSettingsPageUIHandler(
      std::make_unique<ClearBrowsingDataHandler>(web_ui, profile));
  if (!settings_utils::IsGuest(profile)) {
    AddSettingsPageUIHandler(std::make_unique<SafetyHubHandler>(profile));
  }
  if (base::FeatureList::IsEnabled(syncer::kDeviceTabVisibilitySettings)) {
    AddSettingsPageUIHandler(
        std::make_unique<DeviceTabVisibilityHandler>(profile));
  }
  AddSettingsPageUIHandler(std::make_unique<DictationHandler>());
  AddSettingsPageUIHandler(std::make_unique<DownloadsHandler>(profile));
  AddSettingsPageUIHandler(std::make_unique<ExtensionControlHandler>());
  AddSettingsPageUIHandler(std::make_unique<FontHandler>(profile));
  AddSettingsPageUIHandler(std::make_unique<ImportDataHandler>());
  AddSettingsPageUIHandler(std::make_unique<HatsHandler>());

#if BUILDFLAG(IS_WIN)
  AddSettingsPageUIHandler(std::make_unique<LanguagesHandler>());
#endif  // BUILDFLAG(IS_WIN)

  AddSettingsPageUIHandler(
      std::make_unique<MediaDevicesSelectionHandler>(profile));
#if BUILDFLAG(GOOGLE_CHROME_BRANDING) && !BUILDFLAG(IS_CHROMEOS)
  AddSettingsPageUIHandler(std::make_unique<MetricsReportingHandler>());
#endif

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  AddSettingsPageUIHandler(std::make_unique<OnDeviceAiSettingsHandler>());
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
  AddSettingsPageUIHandler(std::make_unique<OnStartupHandler>(profile));
  AddSettingsPageUIHandler(std::make_unique<PeopleHandler>(profile));
  AddSettingsPageUIHandler(std::make_unique<ProfileInfoHandler>(profile));
  AddSettingsPageUIHandler(std::make_unique<ProtocolHandlersHandler>(profile));
  AddSettingsPageUIHandler(std::make_unique<SearchEnginesHandler>(profile));
  AddSettingsPageUIHandler(
      std::make_unique<OmniboxEverywhereSettingsHandler>());
  AddSettingsPageUIHandler(std::make_unique<SecureDnsHandler>());
  AddSettingsPageUIHandler(std::make_unique<SiteSettingsHandler>(profile));
  AddSettingsPageUIHandler(std::make_unique<StartupPagesHandler>(web_ui));
  AddSettingsPageUIHandler(std::make_unique<SettingsTelemetryHandler>());
  AddSettingsPageUIHandler(std::make_unique<SecurityKeysPINHandler>());
  AddSettingsPageUIHandler(std::make_unique<SecurityKeysResetHandler>());
  AddSettingsPageUIHandler(std::make_unique<SecurityKeysCredentialHandler>());
  AddSettingsPageUIHandler(
      std::make_unique<SecurityKeysBioEnrollmentHandler>());
  AddSettingsPageUIHandler(std::make_unique<PasswordManagerHandler>());
  AddSettingsPageUIHandler(std::make_unique<SavedInfoHandler>(profile));
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  AddSettingsPageUIHandler(std::make_unique<PasskeysHandler>());
#endif

#if BUILDFLAG(IS_CHROMEOS)
  InitBrowserSettingsWebUIHandlers();
#else
  AddSettingsPageUIHandler(
      std::make_unique<CaptionsHandler>(profile->GetPrefs()));
  AddSettingsPageUIHandler(std::make_unique<DefaultBrowserHandler>());
  AddSettingsPageUIHandler(std::make_unique<ManageProfileHandler>(profile));
  AddSettingsPageUIHandler(std::make_unique<SystemHandler>());

#endif

#if BUILDFLAG(IS_MAC)
  AddSettingsPageUIHandler(std::make_unique<MacSystemSettingsHandler>());
#endif

  if (features::IsSettingsSearch2026Enabled()) {
    settings_search_registry_ =
        std::make_unique<settings_search::SettingsSearchRegistry>();
    settings_sections_ = settings_search::CreateSettingsSections(
        settings_search_registry_.get(), profile);
  }

  html_source->AddBoolean("signinAllowed", !profile->IsGuestSession() &&
                                               profile->GetPrefs()->GetBoolean(
                                                   prefs::kSigninAllowed));

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  html_source->AddBoolean("replaceManageProfileWithDialog",
                          switches::IsManageProfileDialogEnabled());
#else
  html_source->AddBoolean("replaceManageProfileWithDialog", false);
#endif

  html_source->AddBoolean("shouldUseMetricsConsentRestructure",
                          metrics::MetricsReportingChoiceService::
                              ShouldUseMetricsConsentRestructure());

  ProfileAttributesEntry* entry =
      g_browser_process->profile_manager()
          ->GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile->GetPath());

  html_source->AddBoolean("isDasherlessProfile",
                          entry && entry->IsDasherlessManagement());

  html_source->AddBoolean("hasEnterpriseLabel",
                          entry && !entry->GetEnterpriseProfileLabel().empty());

  commerce::ShoppingService* shopping_service =
      commerce::ShoppingServiceFactory::GetForBrowserContext(profile);
  html_source->AddBoolean("changePriceEmailNotificationsEnabled",
                          shopping_service->IsShoppingListEligible());
  if (shopping_service->IsShoppingListEligible()) {
    commerce::ShoppingServiceFactory::GetForBrowserContext(profile)
        ->FetchPriceEmailPref();
  }

  html_source->AddBoolean(
      "showSearchAggregatorSuggest",
      settings_utils::ShouldShowSearchAggregatorSuggest(profile));

  regional_capabilities::RegionalCapabilitiesService* regional_capabilties =
      regional_capabilities::RegionalCapabilitiesServiceFactory::GetForProfile(
          profile);
  html_source->AddBoolean(
      "mayShowLinkedGoogleServicesSetting",
      regional_capabilties->MayShowLinkedGoogleServicesSetting());

#if BUILDFLAG(IS_CHROMEOS)
  html_source->AddBoolean(
      "userCannotManuallyEnterPassword",
      !ash::password_visibility::AccountHasUserFacingPassword(
          g_browser_process->local_state(), ash::ProfileHelper::Get()
                                                ->GetUserByProfile(profile)
                                                ->GetAccountId()));

  // This is the browser settings page.
  html_source->AddBoolean("isOSSettings", false);
#endif  // BUILDFLAG(IS_CHROMEOS)

  bool show_privacy_guide =
      base::FeatureList::IsEnabled(features::kPrivacyGuideForceAvailable) ||
      (!ShouldDisplayManagedUi(profile) && !profile->IsChild());
  html_source->AddBoolean("showPrivacyGuide", show_privacy_guide);

  html_source->AddBoolean(
      "enableHandTrackingContentSetting",
      settings_utils::IsHandTrackingContentSettingEnabled());

  html_source->AddBoolean("sensorsAllowAskBlockPermissionModelEnabled",
                          base::FeatureList::IsEnabled(
                              features::kSensorsAllowAskBlockPermissionModel));

  html_source->AddBoolean(
      "enableKeyboardLockPrompt",
      settings_utils::IsKeyboardLockContentSettingEnabled());

#if BUILDFLAG(ENABLE_COMPOSE)
  const bool compose_enabled = ComposeEnabling::IsEnabledForProfile(profile);
  const bool compose_visible = ComposeEnabling::IsSettingVisible(profile);
#else
  const bool compose_enabled = false;
  const bool compose_visible = false;
#endif  // BUILDFLAG(ENABLE_COMPOSE)

  html_source->AddBoolean(
      "enableComposeProactiveNudge",
      compose_enabled && base::FeatureList::IsEnabled(
                             compose::features::kEnableComposeProactiveNudge));

  auto* subscription_service = subscription_eligibility::
      SubscriptionEligibilityServiceFactory::GetForProfile(profile);

  const bool use_paid_tier =
      subscription_service && subscription_service->GetAiSubscriptionTier() > 0;

  html_source->AddBoolean(
      "showGeminiPersonalContextLink",
      base::FeatureList::IsEnabled(features::kGlicPersonalContext) &&
          use_paid_tier);
  html_source->AddBoolean(
      "showInstructionLink",
      (base::FeatureList::IsEnabled(features::kGlicPersonalContext) &&
       !use_paid_tier) ||
          (base::FeatureList::IsEnabled(features::kGlicGeminiInstructions) &&
           !base::FeatureList::IsEnabled(features::kGlicPersonalContext)));

#if BUILDFLAG(IS_CHROMEOS)
  const bool download_bubble_controlled_by_pref = false;
#else
  const bool download_bubble_controlled_by_pref = true;
#endif
  html_source->AddBoolean("downloadBubblePartialViewControlledByPref",
                          download_bubble_controlled_by_pref);

  AddSettingsPageUIHandler(std::make_unique<AboutHandler>(profile));
  AddSettingsPageUIHandler(std::make_unique<ResetSettingsHandler>(profile));

  // Add a handler to provide pluralized strings.
  auto plural_string_handler = std::make_unique<PluralStringHandler>();
  plural_string_handler->AddLocalizedString("securityKeysNewPIN",
                                            IDS_SETTINGS_SECURITY_KEYS_NEW_PIN);
  plural_string_handler->AddLocalizedString(
      "safetyHubExtensionsReviewLabel",
      IDS_SETTINGS_SAFETY_CHECK_REVIEW_EXTENSIONS);
  plural_string_handler->AddLocalizedString(
      "safetyHubUnusedSitePermissionsPrimaryLabel",
      IDS_SETTINGS_SAFETY_CHECK_UNUSED_SITE_PERMISSIONS_PRIMARY_LABEL);
  plural_string_handler->AddLocalizedString(
      "safetyHubRevokedPermissionsSecondaryLabel",
      IDS_SETTINGS_SAFETY_HUB_REVOKED_PERMISSIONS_SECONDARY_LABEL);
  plural_string_handler->AddLocalizedString(
      "safetyHubUnusedSitePermissionsToastBulkLabel",
      IDS_SETTINGS_SAFETY_CHECK_UNUSED_SITE_PERMISSIONS_TOAST_BULK_LABEL);
  plural_string_handler->AddLocalizedString(
      "batchUploadPromoLabel", IDS_BATCH_UPLOAD_PROMO_SUBTITLE_ITEMS_WITH_LINK);
  plural_string_handler->AddLocalizedString("cpuPerformanceCores",
                                            IDS_SETTINGS_CPU_PERFORMANCE_CORES);
  web_ui->AddMessageHandler(std::move(plural_string_handler));

  // Add the metrics handler to write uma stats.
  web_ui->AddMessageHandler(std::make_unique<MetricsHandler>());

  webui::SetupWebUIDataSource(html_source, kSettingsResources,
                              IDR_SETTINGS_SETTINGS_HTML);

#if !BUILDFLAG(OPTIMIZE_WEBUI)
  html_source->AddResourcePaths(kSettingsSharedResources);
#endif

  AddLocalizedStrings(html_source, profile);
  AddSecurityData(html_source);

  ManagedUIHandler::Initialize(web_ui, html_source);

  content::URLDataSource::Add(
      profile, std::make_unique<FaviconSource>(
                   profile, chrome::FaviconUrlFormat::kFavicon2));
  content::URLDataSource::Add(profile,
                              std::make_unique<SanitizedImageSource>(profile));
  content::URLDataSource::Add(profile, std::make_unique<ThemeSource>(profile));

  // Performance
  AddSettingsPageUIHandler(std::make_unique<PerformanceHandler>());
  html_source->AddBoolean(
      "isBatterySaverModeManagedByOS",
      performance_manager::user_tuning::IsBatterySaverModeManagedByOS());

  html_source->AddBoolean(
      "enableCapturedSurfaceControl",
      settings_utils::IsCapturedSurfaceControlContentSettingEnabled());

#if BUILDFLAG(ENABLE_SMART_CARD)
  html_source->AddBoolean(
      "enableSmartCardReadersContentSetting",
      settings_utils::IsSmartCardReadersContentSettingEnabled(profile));
#endif

#if BUILDFLAG(IS_CHROMEOS)
  html_source->AddBoolean(
      "enableWebPrintingContentSetting",
      settings_utils::IsWebPrintingContentSettingEnabled(profile));
#endif

#if BUILDFLAG(IS_WIN) && BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // System
  html_source->AddBoolean(
      "showFeatureNotificationsSetting",
      base::FeatureList::IsEnabled(features::kRegisterOsUpdateHandlerWin));
#endif  // BUILDFLAG(IS_WIN) && BUILDFLAG(GOOGLE_CHROME_BRANDING)

#if BUILDFLAG(IS_WIN)
  html_source->AddBoolean(
      "showProcessIsolationSetting",
      install_static::IsSystemInstall() &&
          (base::FeatureList::IsEnabled(features::kProcessIsolationSettings) ||
           g_browser_process->local_state()->GetBoolean(
               prefs::kProcessIsolationEnabled)));
#endif  // BUILDFLAG(IS_WIN)

  html_source->AddBoolean(
      "enableWebAppInstallation",
      settings_utils::IsWebAppInstallationContentSettingEnabled());

  html_source->AddBoolean("enableLocalNetworkAccessSetting",
                          settings_utils::IsLocalNetworkAccessSettingEnabled());

  html_source->AddBoolean(
      "siteDetailsHighlightConfiguredPermissions",
      base::FeatureList::IsEnabled(
          features::kSiteDetailsHighlightConfiguredPermissions));

  // Autofill
  const auto& autofill_client =
      *autofill::ContentAutofillClient::FromWebContents(
          web_ui->GetWebContents());
  const autofill::PaymentsDataManager& payments_data =
      autofill_client.GetPersonalDataManager().payments_data_manager();

  html_source->AddBoolean("migrationEnabled", false);
  html_source->AddBoolean("showIbansSettings",
                          autofill::ShouldShowIbanOnSettingsPage(
                              payments_data.GetCountryCodeForExperimentGroup(),
                              profile->GetPrefs()));
  html_source->AddBoolean("deviceAuthAvailable",
                          autofill::SupportsDeviceReauth(autofill_client));
  html_source->AddBoolean("cvcStorageAvailable", true);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_CHROMEOS)
  // The feature is already launched on Windows, Mac and ChromeOS.
  constexpr bool kIsMandatoryReauthFeatureFlagEnabled = true;
#else
  constexpr bool kIsMandatoryReauthFeatureFlagEnabled = false;
#endif
  html_source->AddBoolean("mandatoryReauthFeatureFlagEnabled",
                          kIsMandatoryReauthFeatureFlagEnabled);

  html_source->AddBoolean(
      "emailVerificationProtocolEnabled",
      base::FeatureList::IsEnabled(features::kEmailVerificationProtocol));
  // The Gmail OTP filling opt-in is shared by Actor OTP filling and Autofill
  // Gmail OTP suggestions. Show it when either feature is enabled so that the
  // two features don't depend on each other for launch.
  html_source->AddBoolean(
      "autofillGmailOtpFillingEnabled",
      base::FeatureList::IsEnabled(
          features::kGlicActorAutofillOneTimePassword) ||
          base::FeatureList::IsEnabled(
              autofill::features::kAutofillShowGmailOtpSuggestions));

  html_source->AddBoolean(
      "autofillEnableGradientGoogleLogos",
      base::FeatureList::IsEnabled(
          autofill::features::kAutofillEnableGradientGoogleLogos));

  html_source->AddBoolean(
      "enableAutofillAiWalletPrivatePasses",
      base::FeatureList::IsEnabled(
          autofill::features::kAutofillAiWalletPrivatePasses));

  html_source->AddBoolean(
      "enableWalletDisclosureNoticePublicPass",
      base::FeatureList::IsEnabled(
          autofill::features::kAutofillEnableWalletDisclosureNoticePublicPass));

  html_source->AddBoolean(
      "userEligibleForAutofillAi",
      autofill::MayPerformAutofillAiAction(autofill_client,
                                           autofill::AutofillAiAction::kOptIn));
  // TODO(crbug.com/515356902): Check enable/disable eligibility per entity
  // type, similar to how it is done on Clank. See crrev.com/c/7847781
  html_source->AddBoolean(
      "canEnableOrDisableAutofillAi",
      autofill::MayPerformAutofillAiAction(
          autofill_client, autofill::AutofillAiAction::kEnableOrDisable));
  html_source->AddBoolean(
      "isAutofillAiWalletPassBranding2026Enabled",
      base::FeatureList::IsEnabled(
          autofill::features::kAutofillAiWalletPassBranding2026));
  html_source->AddBoolean(
      "isAutofillRegionalizedPrivatePassesUxRefineEnabled",
      base::FeatureList::IsEnabled(
          autofill::features::kAutofillRegionalizedPrivatePassesUxRefine));
  html_source->AddBoolean(
      "mustShowEquallyWeightedButtonsForPrivatePasses",
      autofill::MustShowEquallyWeightedButtonsForPrivatePasses(
          autofill_client.GetIdentityManager()));
  html_source->AddBoolean(
      "isWalletServerStorageEnabled",
      base::FeatureList::IsEnabled(syncer::kSyncWalletFlightReservations) ||
          base::FeatureList::IsEnabled(
              syncer::kSyncWalletVehicleRegistrations));
  html_source->AddBoolean(
      "AutofillSettingsEnterprisePolicyEnabled",
      base::FeatureList::IsEnabled(
          autofill::features::kAutofillEnableAutofillSettingsEnterprisePolicy));
  html_source->AddBoolean(
      "isUserEligibleForWalletablePassDetection",
      wallet::IsEligibleForWalletablePassDetection(
          autofill_client.GetIdentityManager(),
          wallet::GeoIpCountryCode(
              autofill_client.GetVariationConfigCountryCode().value())));
  html_source->AddBoolean("autofillAiReauthOnViewingSensitiveDataEnabled",
                          base::FeatureList::IsEnabled(
                              autofill::features::kAutofillAiReauthRequired));
  html_source->AddBoolean("shouldShowPayOverTimeSettings",
                          payments_data.ShouldShowBnplSettings());
  html_source->AddBoolean(
      "shoppingIntegrationEnabled",
      base::FeatureList::IsEnabled(
          autofill::features::kAutofillAmbientAutofill) ||
          base::FeatureList::IsEnabled(
              autofill::features::kAutofillAiWalletShopping));
  html_source->AddBoolean(
      "offersAndLoyaltyCardsSettingsEnabled",
      base::FeatureList::IsEnabled(
          autofill::features::kAutofillEnableOffersAndLoyaltyCardsSettings));

  html_source->AddBoolean("enableInlineCueMenuContentSetting",
                          glic::GetGlicProviderSpec(profile).SupportsFeature(
                              glic::GlicFeature::kSelectionInlineCue));
  html_source->AddBoolean("enableQuickAnswersSelectionSuggestions",
                          base::FeatureList::IsEnabled(
                              features::kQuickAnswersSelectionSuggestions));
  html_source->AddBoolean(
      "enableGlicSelectionOverlayPromptBox",
      base::FeatureList::IsEnabled(features::kGlicSelectionOverlayPromptBox));

  // AI
  auto glic_enablement = glic::GlicEnabling::EnablementForProfile(profile);
  std::string_view ai_settings_section =
      GetAiSettingsSection(profile, glic_enablement);
  bool glic_disallowed_by_admin = glic_enablement.DisallowedByAdmin();

  if (glic_enablement.IsProfileEligible()) {
    AddSettingsPageUIHandler(std::make_unique<GlicHandler>());

    auto* glic_service = glic::GlicKeyedService::Get(profile);
    CHECK(glic_service);

    // `this` unretained because the subscription is owned by this and will
    // unregister the callback on destruction.
    glic_settings_state_subscription_ =
        glic_service->enabling().RegisterOnShowSettingsPageChanged(
            base::BindRepeating(&SettingsUI::UpdateAiSettingsSection,
                                base::Unretained(this)));
  }

  html_source->AddString("aiSettingsSection", ai_settings_section);
  html_source->AddBoolean("glicDisallowedByAdmin", glic_disallowed_by_admin);

  html_source->AddBoolean(
      "showAutofillAiControl",
      autofill::MayPerformAutofillAiAction(
          autofill_client,
          autofill::AutofillAiAction::kListEntityInstancesInSettings));
  auto* dictation_keyed_service =
      dictation::DictationKeyedService::Get(profile);
  bool show_dictation_control =
      dictation_keyed_service &&
      dictation_keyed_service->ShouldShowSettingsPage();
  html_source->AddBoolean(
      "showDictationOnDeviceSetting",
      show_dictation_control &&
          base::FeatureList::IsEnabled(dictation::kDictationOnDeviceSetting));

  std::pair<const std::string_view, bool> optimization_guide_features[] = {
      {"showComposeControl", compose_visible},
      {"showPasswordChangeControl",
       PasswordChangeServiceFactory::GetForProfile(profile) &&
           PasswordChangeServiceFactory::GetForProfile(profile)
               ->UserIsActivePasswordChangeUser()},
      {"showAiSuggestionsControl",
       base::FeatureList::IsEnabled(contextual_cueing::kContextualCueingV2)},
      {"showInlineCueMenuControl",
       glic::GetGlicProviderSpec(profile).SupportsFeature(
           glic::GlicFeature::kSelectionInlineCue) &&
           glic_enablement.ShouldShowSettingsPage()},
      {"showSkillsSettingPage",
       glic::GetGlicProviderSpec(profile).SupportsFeature(
           glic::GlicFeature::kSkills)},
      {"showIndigoControl", base::FeatureList::IsEnabled(features::kIndigo)},
      {"showGoogleSearchAiModeWorkspaceControl",
       base::FeatureList::IsEnabled(features::kGoogleSearchAiModeWorkspace)},
      {"showDictationControl", show_dictation_control},
  };

  html_source->AddString("aiSuggestionsHelpCenterArticleLink",
                         contextual_cueing::kHelpCenterArticleLink.Get());

  const bool enable_ai_mode_search =
      contextual_tasks::ContextualTasksContextService::
          GetIsSmartTabSharingEnabled(profile) &&
      base::FeatureList::IsEnabled(
          contextual_tasks::
              kContextualTasksContextSmartTabSharingDefaultOnAvailability);
  html_source->AddBoolean("enableAiModeSearchSetting", enable_ai_mode_search);

  const bool show_ai_settings_for_testing = base::FeatureList::IsEnabled(
      optimization_guide::features::kAiSettingsPageForceAvailable);

  // Show the AI features section in the AI page if any of the AI features are
  // enabled.
  bool show_ai_features_section = show_ai_settings_for_testing;
  for (auto [name, visible] : optimization_guide_features) {
    html_source->AddBoolean(name, visible || show_ai_settings_for_testing);
    show_ai_features_section |= visible;
  }

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  // The On Device AI setting is always shown on branded builds.
  // TODO(crbug.com/466442880): Grey out toggle based on device capability and
  // enterprise policy.
  html_source->AddBoolean(
      "showOnDeviceAiAdvancedSettings",
      base::FeatureList::IsEnabled(features::kOnDeviceModelAdvancedSettings));
  show_ai_features_section = true;
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)

  const bool show_agents_settings = IsAgentsSettingsEnabled(profile);
  html_source->AddBoolean("showAgentsSettings", show_agents_settings);
  show_ai_features_section |= show_agents_settings;

  // Within the AI subpage are separate sections for Glic, for GEIC, and for all
  // other AI features. The visibility of these is separately controlled, but
  // we want to show the subpage if any of them are enabled.
  html_source->AddBoolean("showAiPage", !ai_settings_section.empty() ||
                                            show_ai_features_section ||
                                            enable_ai_mode_search);
  html_source->AddBoolean("showAiPageAiFeatureSection",
                          show_ai_features_section);

  html_source->AddBoolean(
      "showBatchUploadPromo",
      SyncServiceFactory::GetForProfile(profile) != nullptr);

  html_source->AddBoolean(
      "searchSettingsUpdate",
      base::FeatureList::IsEnabled(switches::kSearchSettingsUpdate));
  html_source->AddBoolean(
      "pickerWithMoreEngines",
      base::FeatureList::IsEnabled(switches::kSearchSettingsWithMoreEngines));

  html_source->AddString(
      "settingsRefresh2026",
      features::IsSettingsRefresh2026Enabled() ? "settings-refresh-2026" : "");
#if !BUILDFLAG(IS_CHROMEOS)
  html_source->AddBoolean("showWhatsNewChip", whats_new::IsEnabled());
#endif
  html_source->AddBoolean("enableSettingsSearch2026",
                          features::IsSettingsSearch2026Enabled());

  personal_context::PersonalContextEligibilityService* eligibility_service =
      PersonalContextEligibilityServiceFactory::GetForProfile(profile);
  html_source->AddBoolean("showSuggestionsFromGeminiSettings",
                          autofill::ShouldShowPersonalContextAutofillSetting(
                              autofill_client, eligibility_service));

  html_source->AddString(
      "webuiRefresh2026",
      features::IsWebuiRefresh2026Enabled() ? "webui-refresh-2026" : "");
  html_source->AddString(
      "webuiRefresh2027",
      features::IsSettingsRefresh2026Enabled() ? "webui-refresh-2027" : "");

  html_source->AddBoolean(
      "showUniversalOptOutSettings",
      settings_utils::ShouldShowUniversalOptOutSettings(profile));

  ui::TrackedElementHandlerDocumentSingleton::Register(
      this, std::vector<ui::ElementIdentifier>{
                kEnhancedProtectionSettingElementId,
                kAnonymizedUrlCollectionPersonalizationSettingId,
                kInactiveTabSettingElementId,
                kGlicOsToggleElementId,
                kGlicOsWidgetKeyboardShortcutElementId,
                kTabStylingSettingElementId,
            });

  TryShowHatsSurveyWithTimeout();
}

SettingsUI::~SettingsUI() = default;

#if BUILDFLAG(IS_CHROMEOS)
void SettingsUI::InitBrowserSettingsWebUIHandlers() {
  Profile* profile = Profile::FromWebUI(web_ui());

  // TODO(jamescook): Sort out how account management is split between Chrome OS
  // and browser settings.
  if (ash::IsAccountManagerAvailable(profile)) {
    auto* account_manager =
        ash::AccountManagerFactory::Get()->GetAccountManager(
            profile->GetPath().value());
    CHECK(account_manager, base::NotFatalUntil::M162);
    auto* account_manager_facade =
        ash::AccountManagerFactory::Get()->GetAccountManagerFacade(
            profile->GetPath().value());
    CHECK(account_manager_facade, base::NotFatalUntil::M162);

    web_ui()->AddMessageHandler(
        std::make_unique<ash::settings::AccountManagerUIHandler>(
            account_manager, account_manager_facade,
            IdentityManagerFactory::GetForProfile(profile),
            ash::AccountAppsAvailabilityFactory::GetForProfile(profile)));
  }

  if (!profile->IsGuestSession()) {
    ash::phonehub::PhoneHubManager* phone_hub_manager =
        ash::phonehub::PhoneHubManagerFactory::GetForProfile(profile);
    ash::eche_app::EcheAppManager* eche_app_manager =
        ash::eche_app::EcheAppManagerFactory::GetForProfile(profile);

    web_ui()->AddMessageHandler(std::make_unique<
                                ash::settings::MultideviceHandler>(
        profile->GetPrefs(),
        ash::multidevice_setup::MultiDeviceSetupClientFactory::GetForProfile(
            profile),
        phone_hub_manager
            ? phone_hub_manager->GetMultideviceFeatureAccessManager()
            : nullptr,
        eche_app_manager ? eche_app_manager->GetAppsAccessManager() : nullptr,
        phone_hub_manager ? phone_hub_manager->GetCameraRollManager() : nullptr,
        phone_hub_manager ? phone_hub_manager->GetBrowserTabsModelProvider()
                          : nullptr));
  }
}
#else   // BUILDFLAG(IS_CHROMEOS)
void SettingsUI::BindInterface(
    mojo::PendingReceiver<
        theme_color_picker::mojom::ThemeColorPickerHandlerFactory>
        pending_receiver) {
  if (theme_color_picker_handler_factory_receiver_.is_bound()) {
    theme_color_picker_handler_factory_receiver_.reset();
  }
  theme_color_picker_handler_factory_receiver_.Bind(
      std::move(pending_receiver));
}

void SettingsUI::BindInterface(
    mojo::PendingReceiver<signin::mojom::SigninPageHandlerFactory>
        pending_receiver) {
  if (signin_handler_factory_receiver_.is_bound()) {
    signin_handler_factory_receiver_.reset();
  }
  signin_handler_factory_receiver_.Bind(std::move(pending_receiver));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

void SettingsUI::BindInterface(
    mojo::PendingReceiver<batch_upload_promo::mojom::PageHandlerFactory>
        pending_receiver) {
  if (batch_upload_promo_factory_receiver_.is_bound()) {
    batch_upload_promo_factory_receiver_.reset();
  }
  batch_upload_promo_factory_receiver_.Bind(std::move(pending_receiver));
}

void SettingsUI::BindInterface(
    mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandlerFactory>
        pending_receiver) {
  if (help_bubble_handler_factory_receiver_.is_bound()) {
    help_bubble_handler_factory_receiver_.reset();
  }
  help_bubble_handler_factory_receiver_.Bind(std::move(pending_receiver));
}

void SettingsUI::AddSettingsPageUIHandler(
    std::unique_ptr<content::WebUIMessageHandler> handler) {
  CHECK(handler, base::NotFatalUntil::M162);
  web_ui()->AddMessageHandler(std::move(handler));
}

void SettingsUI::TryShowHatsSurveyWithTimeout() {
  HatsService* hats_service =
      HatsServiceFactory::GetForProfile(Profile::FromWebUI(web_ui()),
                                        /* create_if_necessary = */ true);
  if (hats_service) {
    int timeout_ms =
        features::kHappinessTrackingSurveysForDesktopSettingsTime.Get()
            .InMilliseconds();
    hats_service->LaunchDelayedSurveyForWebContents(
        kHatsSurveyTriggerSettings, web_ui()->GetWebContents(), timeout_ms, {},
        {}, HatsService::NavigationBehavior::REQUIRE_SAME_ORIGIN);
  }
}

#if !BUILDFLAG(IS_CHROMEOS)
void SettingsUI::CreateThemeColorPickerHandler(
    mojo::PendingRemote<theme_color_picker::mojom::ThemeColorPickerClient>
        client,
    mojo::PendingReceiver<theme_color_picker::mojom::ThemeColorPickerHandler>
        handler) {
  theme_color_picker_handler_ = std::make_unique<ThemeColorPickerHandler>(
      std::move(handler), std::move(client),
      NtpCustomBackgroundServiceFactory::GetForProfile(
          Profile::FromWebUI(web_ui())),
      web_ui()->GetWebContents());
}

void SettingsUI::CreateSigninPageHandler(
    mojo::PendingReceiver<signin::mojom::SigninPageHandler> handler) {
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
  signin_handler_ = std::make_unique<SigninUtilsHandler>(
      std::move(handler), Profile::FromWebUI(web_ui()));
#endif
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

void SettingsUI::CreateBatchUploadPromoHandler(
    mojo::PendingRemote<batch_upload_promo::mojom::Page> pending_page,
    mojo::PendingReceiver<batch_upload_promo::mojom::PageHandler>
        pending_page_handler) {
  Profile* profile = Profile::FromWebUI(web_ui());
  CHECK(profile);

  // Batch upload needs the sync service to be present in order to start.
  if (!SyncServiceFactory::GetForProfile(profile)) {
    return;
  }

  batch_upload_promo_handler_ = std::make_unique<BatchUploadPromoHandler>(
      std::move(pending_page_handler), std::move(pending_page),
      Profile::FromWebUI(web_ui()), web_ui()->GetWebContents());
}

void SettingsUI::CreateHelpBubbleHandler(
    mojo::PendingRemote<help_bubble::mojom::HelpBubbleClient> client,
    mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandler> handler) {
  help_bubble_handler_ = std::make_unique<user_education::HelpBubbleHandler>(
      std::move(handler), std::move(client),
      ui::TrackedElementHandlerDocumentSingleton::GetOrCreate(
          web_ui()->GetRenderFrameHost()));
}

void SettingsUI::CreateCustomizeColorSchemeModeHandler(
    mojo::PendingRemote<
        customize_color_scheme_mode::mojom::CustomizeColorSchemeModeClient>
        client,
    mojo::PendingReceiver<
        customize_color_scheme_mode::mojom::CustomizeColorSchemeModeHandler>
        handler) {
  customize_color_scheme_mode_handler_ =
      std::make_unique<CustomizeColorSchemeModeHandler>(
          std::move(client), std::move(handler), Profile::FromWebUI(web_ui()));
}

void SettingsUI::BindInterface(
    mojo::PendingReceiver<customize_color_scheme_mode::mojom::
                              CustomizeColorSchemeModeHandlerFactory>
        pending_receiver) {
  if (customize_color_scheme_mode_handler_factory_receiver_.is_bound()) {
    customize_color_scheme_mode_handler_factory_receiver_.reset();
  }
  customize_color_scheme_mode_handler_factory_receiver_.Bind(
      std::move(pending_receiver));
}

void SettingsUI::BindInterface(
    mojo::PendingReceiver<settings_agents::mojom::AgentsHandlerFactory>
        pending_receiver) {
  if (!IsAgentsSettingsEnabled(Profile::FromWebUI(web_ui()))) {
    return;
  }
  agents_handler_.reset();
  agents_handler_factory_receiver_.reset();
  agents_handler_factory_receiver_.Bind(std::move(pending_receiver));
}

void SettingsUI::CreateAgentsHandler(
    mojo::PendingRemote<settings_agents::mojom::AgentsPage> page,
    mojo::PendingReceiver<settings_agents::mojom::AgentsHandler> handler) {
  Profile* profile = Profile::FromWebUI(web_ui());
  if (!IsAgentsSettingsEnabled(profile)) {
    return;
  }
  if (agents_handler_) {
    agents_handler_factory_receiver_.ReportBadMessage(
        "CreateAgentsHandler called more than once.");
    return;
  }
  agents_handler_ = std::make_unique<AgentsHandler>(
      std::move(handler), std::move(page), profile, web_ui());
  // `base::Unretained(this)` is safe because `agents_handler_` (and its
  // `mojo::Receiver`) is owned by `SettingsUI`, so the disconnect callback
  // cannot run after `this` is destroyed.
  agents_handler_->SetDisconnectHandler(base::BindOnce(
      &SettingsUI::OnAgentsHandlerDisconnected, base::Unretained(this)));
}

void SettingsUI::OnAgentsHandlerDisconnected() {
  agents_handler_.reset();
}

void SettingsUI::BindInterface(
    mojo::PendingReceiver<settings_search::mojom::SettingsSearchHandlerFactory>
        pending_receiver) {
  if (!features::IsSettingsSearch2026Enabled()) {
    return;
  }
  // Reset only the handler on reconnect; `settings_search_registry_` and
  // `settings_sections_` are kept so sections are registered once per
  // SettingsUI.
  settings_search_handler_.reset();
  settings_search_handler_factory_receiver_.reset();
  settings_search_handler_factory_receiver_.Bind(std::move(pending_receiver));
}

void SettingsUI::CreateSettingsSearchHandler(
    mojo::PendingReceiver<settings_search::mojom::SettingsSearchHandler>
        handler) {
  if (!features::IsSettingsSearch2026Enabled()) {
    return;
  }
  if (settings_search_handler_) {
    settings_search_handler_factory_receiver_.ReportBadMessage(
        "CreateSettingsSearchHandler called more than once.");
    return;
  }
  settings_search_handler_ =
      std::make_unique<settings_search::SettingsSearchHandler>(
          std::move(handler), settings_search_registry_.get());
}

void SettingsUI::UpdateAiSettingsSection() {
  // The visibility of the AI settings page section can change based on the user
  // accepting the FRE. Propagate this state to the WebUI value used to display
  // the settings page.
  Profile* profile = Profile::FromWebUI(web_ui());
  auto enablement = glic::GlicEnabling::EnablementForProfile(profile);

  std::string_view ai_settings_section =
      GetAiSettingsSection(profile, enablement);

  base::DictValue update;
  update.Set("aiSettingsSection", ai_settings_section);
  update.Set("glicDisallowedByAdmin", enablement.DisallowedByAdmin());
  if (!ai_settings_section.empty()) {
    update.Set("showAiPage", true);
  }

  content::WebUIDataSource::Update(
      web_ui()->GetWebContents()->GetBrowserContext(),
      chrome::kChromeUISettingsHost, std::move(update));
}

WEB_UI_CONTROLLER_TYPE_IMPL(SettingsUI)

}  // namespace settings
