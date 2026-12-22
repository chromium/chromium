// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SETTINGS_UTILS_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SETTINGS_UTILS_H_

#include <optional>
#include <string>
#include <string_view>

#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "third_party/blink/public/public_buildflags.h"
#include "ui/base/interaction/element_tracker.h"

class AccountInfo;
class GURL;
class PrefService;
class Profile;
struct SyncStatusLabels;

namespace content {
class WebContents;
class WebUI;
}

namespace syncer {
class SyncUserSettings;
}

// Chrome settings utility methods.
namespace settings_utils {

// Returns whether Settings treats `profile` as a guest. On ChromeOS this is a
// property of the whole session and includes managed guest sessions.
bool IsGuest(const Profile* profile);

// Returns whether Settings shows the Security keys subpage, including its
// bio enrollment controls. On Windows, when device::kWebAuthUseNativeWinApi is
// enabled and the native WebAuthn API is available, Windows handles security
// keys instead.
bool IsSecurityKeysSubpageEnabled();

// Returns whether Settings shows the universal opt-out controls on the
// Third-party cookies page to `profile`.
bool ShouldShowUniversalOptOutSettings(Profile* profile);

// Returns whether Settings shows the Hand tracking site setting. Always false
// in builds without VR support.
bool IsHandTrackingContentSettingEnabled();

// Returns whether Settings shows the Local network and Apps on device site
// settings. They are hidden while Local Network Access checks only warn.
bool IsLocalNetworkAccessSettingEnabled();

#if BUILDFLAG(ENABLE_SMART_CARD)
// Returns whether Settings shows the Smart card readers site setting to
// `profile`, which must not be null. Only Isolated Web Apps can use smart card
// readers, so they must be enabled for `profile`.
bool IsSmartCardReadersContentSettingEnabled(Profile* profile);
#endif

// Returns whether Settings shows the Intrusive ads site setting.
bool IsAdsContentSettingEnabled();

// Returns whether Settings shows the toggle on the Sound site setting that
// lets Chrome choose when sites can play sound.
bool IsBlockAutoplayContentSettingEnabled();

// Returns whether Settings shows the Payment handlers site setting.
bool IsPaymentHandlerContentSettingEnabled();

// Returns whether Settings shows the Third-party sign-in site setting.
bool IsFederatedIdentityApiContentSettingEnabled();

// Returns whether Settings shows the site settings that need experimental web
// platform features, such as Bluetooth scanning.
bool AreExperimentalWebPlatformFeaturesEnabled();

// Returns whether Settings shows the Bluetooth devices site setting.
bool IsBluetoothDevicesContentSettingEnabled();

// Returns whether Settings shows the Scrolling and zooming shared tabs site
// setting.
bool IsCapturedSurfaceControlContentSettingEnabled();

// Returns whether Settings shows the Keyboard override site setting.
bool IsKeyboardLockContentSettingEnabled();

// Returns whether Settings shows the Web app installations site setting.
bool IsWebAppInstallationContentSettingEnabled();

#if BUILDFLAG(IS_CHROMEOS)
// Returns whether Settings shows the Advanced printer features site setting to
// `profile`, which must not be null. Only Isolated Web Apps can use advanced
// printer features, so they must be enabled for `profile`.
bool IsWebPrintingContentSettingEnabled(Profile* profile);
#endif

// Returns the string resource ID of the title Settings shows for the sensors
// site setting, which depends on whether sites can use more than motion
// sensors.
int GetSensorsSiteSettingTitleId();

// Returns whether Settings shows the "Allow Chrome sign-in" toggle to
// `profile`. Only available on DICE platforms.
bool IsSigninAvailable(const Profile* profile);

// Returns whether Settings shows the enterprise search aggregator suggestions
// toggle to `profile`.
bool ShouldShowSearchAggregatorSuggest(Profile* profile);

// Returns the sync status labels used by People settings for `profile` (which
// must not be null), applying the settings-specific handling of
// `kSignInNeedsUpdate` when the user has not consented to Sync.
SyncStatusLabels GetSyncStatusLabelsForPeopleSettings(Profile* profile);

// Returns the managed account's non-empty domain when `profile` (which must
// not be null) has a signed-in primary account with a non-empty email and has
// accepted account management, or std::nullopt otherwise (including when
// `profile` has no `IdentityManager` or `g_browser_process->profile_manager()`
// is absent).
std::optional<std::string> GetManagedAccountDomain(Profile* profile);

// Returns whether Settings treats a sync passphrase as required for
// `sync_user_settings` (which must not be null). Requires initial sync setup
// to be complete so the prompt does not appear before setup is confirmed.
bool IsSyncPassphraseRequiredForSettings(
    const syncer::SyncUserSettings* sync_user_settings);

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
// Returns the account for the "Chrome sign-in" user choice setting in
// `profile` (which must not be null), or an empty `AccountInfo` when the
// setting should be hidden or `profile` has no `IdentityManager`. Reads
// `g_browser_process->local_state()`.
AccountInfo GetChromeSigninUserChoiceAccount(Profile* profile);
#endif

#if !BUILDFLAG(IS_CHROMEOS)
// Returns whether Settings shows the "Create desktop shortcut" toggle to
// `profile`.
bool IsProfileShortcutSettingVisible(const Profile* profile);
#endif

// Load-time visibility of the sections and controls on chrome://settings/ai.
struct AiPageVisibility {
  // Points to static storage (`kGeminiSettingsSectionId`,
  // `kGeminiEnterpriseSettingsSectionId`, or `""`).
  std::string_view ai_settings_section;
  bool show_compose_control = false;
  bool enable_compose_proactive_nudge = false;
  bool show_password_change_control = false;
  bool show_ai_suggestions_control = false;
  bool show_inline_cue_menu_control = false;
  bool show_skills_setting_page = false;
  bool show_indigo_control = false;
  bool show_google_search_ai_mode_workspace_control = false;
  bool show_dictation_control = false;
  bool show_dictation_on_device_setting = false;
  bool show_dictation_page = false;
  bool show_voice_features_page = false;
  bool show_ttc_control = false;
  bool enable_ai_mode_search_setting = false;
  bool show_agents_settings = false;
  bool show_ai_features_section = false;
  bool show_ai_page = false;
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  bool show_on_device_ai_advanced_settings = false;
#endif
};

// Returns which Gemini section ("gemini", "geminiEnterprise", or "") Settings
// shows on chrome://settings/ai for `profile`, which must not be null.
std::string_view GetAiSettingsSection(Profile* profile,
                                      bool should_show_glic_settings_page);

// Returns whether Settings shows the Agents subpage to `profile`, which must
// not be null.
bool IsAgentsSettingsEnabled(Profile* profile);

// Returns whether Settings shows the "Select text to ask Gemini" control to
// `profile`, which must not be null. Includes the
// `kAiSettingsPageForceAvailable` override.
bool ShouldShowInlineCueMenuControl(Profile* profile,
                                    bool should_show_glic_settings_page);

// Computes the load-time visibility of chrome://settings/ai and its feature
// sections for `profile`, which must not be null.
AiPageVisibility GetAiPageVisibility(Profile* profile,
                                     bool should_show_glic_settings_page);

// Returns whether Settings shows the "Personal context" link on the Gemini
// subpage to `profile`, which must not be null.
bool ShouldShowGeminiPersonalContextLink(Profile* profile);

// Returns whether Settings shows the "Instructions for Gemini" link on the
// Gemini subpage to `profile`, which must not be null.
bool ShouldShowGeminiInstructionsLink(Profile* profile);

// Returns whether Settings shows the Glic shake-trigger toggle.
bool ShouldShowGlicShakeTrigger();

// Returns the device manager domain used to format Gemini / Gemini Enterprise
// provider-switcher strings, falling back to
// `IDS_SETTINGS_GEIC_DEFAULT_MANAGEMENT_DOMAIN` when unmanaged or when the
// manager identity is empty/unavailable.
std::u16string GetGeicDeviceManagerDomain();

// Returns whether Settings shows the Gmail OTP filling toggle.
bool IsAutofillGmailOtpFillingEnabled();

// Returns whether Settings shows the Shopping autofill subpage.
bool IsShoppingIntegrationEnabled();

// Returns whether `profile` is eligible for walletable pass detection settings.
bool IsUserEligibleForWalletablePassDetection(Profile* profile);

// Returns whether Settings shows Buy Now, Pay Later (Pay later) controls to
// `profile`.
bool ShouldShowPayOverTimeSettings(Profile* profile);

#if BUILDFLAG(IS_WIN)
// Returns whether Settings shows the "Isolate Chrome from other apps" toggle.
// Reads `install_static::IsSystemInstall()` and
// `g_browser_process->local_state()`.
bool ShouldShowProcessIsolationSetting();
#endif

// Invoke UI for network proxy settings.
void ShowNetworkProxySettings(content::WebContents* web_contents);

// Invoke UI for SSL certificates.
void ShowManageSSLCertificates(content::WebContents* web_contents);

// Returns whether |url_string| is a valid startup page. |fixed_url| is set to
// the fixed up, valid URL if not null.
bool FixupAndValidateStartupPage(const std::string& url_string,
                                 GURL* fixed_url);

// Dispatches `event_type` on the owning browser window's
// `kBrowserViewElementId` for Settings Critical User Journey (CUJ) telemetry.
// Resolving the window via `webui::GetBrowserWindowInterface` lets custom
// events emitted from both `chrome://settings` tabs and Side Panel WebUIs share
// a per-window `ElementContext` while keeping multi-window sessions isolated.
// No-ops when `metrics::kSettingsGlowupJourneys` is disabled or when
// `web_contents` has no associated `BrowserWindowInterface` (e.g., in unit
// tests using a detached `content::TestWebUI`).
void MaybeNotifySettingsCustomEvent(content::WebContents* web_contents,
                                    ui::CustomElementEventType event_type);
void MaybeNotifySettingsCustomEvent(content::WebUI* web_ui,
                                    ui::CustomElementEventType event_type);

#if BUILDFLAG(IS_MAC)
void ValidateSavedFonts(PrefService* prefs);
#endif

}  // namespace settings_utils

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SETTINGS_UTILS_H_
