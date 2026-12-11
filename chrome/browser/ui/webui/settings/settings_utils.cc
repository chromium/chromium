// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/settings_utils.h"

#include "base/check.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/sync/sync_ui_util.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/browser/universal_optout/universal_optout_service_factory.h"
#include "components/permissions/features.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/strings/grit/components_strings.h"
#include "components/subresource_filter/core/browser/subresource_filter_features.h"
#include "components/sync/service/sync_service.h"
#include "components/universal_optout/features.h"
#include "components/universal_optout/prefs.h"
#include "components/universal_optout/universal_optout_service.h"
#include "components/url_formatter/url_fixer.h"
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
#include "url/gurl.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_shortcut_manager.h"
#endif

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/signin/account_consistency_mode_manager.h"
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

namespace settings_utils {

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
