// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_GLIC_PREF_NAMES_H_
#define CHROME_BROWSER_GLIC_GLIC_PREF_NAMES_H_

#include <optional>

#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/host/glic.mojom-forward.h"
#include "components/glic/glic_pref_names.h"
#include "components/prefs/pref_registry_simple.h"

class PrefRegistrySimple;
class PrefService;
namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

namespace glic::prefs {

// ************* LOCAL STATE PREFS ***************
// These prefs are per-Chrome-installation.

// Boolean pref that enables or disables the launcher.
inline constexpr char kGlicLauncherEnabled[] = "glic.launcher_enabled";

// String pref that keeps track of the non-localized version of the registered
// hotkey for Glic. Note that on Android, this hotkey is implemented in
// local_hotkey_manager.cc, otherwise it is implemented in
// chrome/browser/background/.
// TODO(b/517917926): Migrate handling of the launcher to
// local_hotkey_manager.cc.
inline constexpr char kGlicLauncherHotkey[] = "glic.launcher_hotkey";

// Boolean pref that determines if the Glic hotkey scope is global (true) or
// local (false).
inline constexpr char kGlicHotkeyGlobalScopeEnabled[] =
    "glic.hotkey_global_scope_enabled";

// Values for the "glic.default_hotkey_scope" pref.
// TODO(b/563018760): Deprecate and remove after 6-12 months.
enum class DefaultHotkeyScope {
  kMinValue = 0,

  kNotMigrated = kMinValue,
  kGlobal = 1,
  kLocal = 2,

  kMaxValue = kLocal
};

// Integer pref that tracks the default hotkey scope determined during
// migration: NotMigrated (0), Global (1), or Local (2).
// TODO(b/563018760): Deprecate and remove after 6-12 months.
inline constexpr char kGlicDefaultHotkeyScope[] = "glic.default_hotkey_scope";

// Deprecated prefs to be removed after 6-12 months.
// TODO(b/563018760): Deprecate and remove after 6-12 months.
inline constexpr char kGlicHotkeyGlobalScopeMigratedV2[] =
    "glic.hotkey_global_scope_migrated_v2";

// String pref that keeps track of the non-localized version of the registered
// selection hotkey for Glic.
inline constexpr char kGlicSelectionHotkey[] = "glic.selection_hotkey";

// Boolean pref set once the user accepts the Quick Answers FRE.
inline constexpr char kGlicQuickAnswersFreAccepted[] =
    "glic.quick_answers_fre_accepted";

// String pref that keeps track of the non-localized version of the registered
// hotkey for toggling focus between Glic and the browser window.
inline constexpr char kGlicFocusToggleHotkey[] = "glic.focus_toggle_hotkey";

// String prefs that keep track of user-configured Glic guest URL presets for
// different environments.
inline constexpr char kGlicGuestUrlPresetAutopush[] =
    "glic.guest_url_preset_autopush";
inline constexpr char kGlicGuestUrlPresetStaging[] =
    "glic.guest_url_preset_staging";
inline constexpr char kGlicGuestUrlPresetPreprod[] =
    "glic.guest_url_preset_preprod";
inline constexpr char kGlicGuestUrlPresetProd[] = "glic.guest_url_preset_prod";

// String prefs that keep track of the user-configured Glic web continuity
// originating host URL
inline constexpr char kGlicWebContinuityOriginatingHostUrlPreset[] =
    "glic.web_continuity_originating_host_url_preset";

// String pref that overrides the UI language (`hl` query parameter) for the
// Glic guest web client. Empty string means use Chrome's UI language.
inline constexpr char kGlicUiLocaleOverride[] = "glic.ui_locale_override";

// ************* PROFILE PREFS ***************
// Prefs below are tied to a user profile.

// Per-profile guest URL preset selection. Evaluated once at profile
// initialization by `GlicProviderLatchFactory`; changing it requires a browser
// restart. `kDefault` uses the default guest URL. The four preset URL strings
// themselves live in local state.
enum class GuestUrlPreset {
  kDefault = 0,
  kAutopush = 1,
  kStaging = 2,
  kPreprod = 3,
  kProd = 4,
  kMaxValue = kProd,
};
inline constexpr char kGlicGuestUrlPresetType[] = "glic.guest_url_preset_type";

// Per-profile assistant selection preference. Evaluated once at profile
// initialization by `geic::ShouldLatchToGeminiEnterprise()` (via
// `GlicProviderLatchFactory`); changing it requires a browser restart.
// LINT.IfChange(AssistantSelection)
enum class AssistantSelection {
  kAuto = 0,
  kConsumer = 1,
  kEnterprise = 2,
  kMaxValue = kEnterprise,
};
// LINT.ThenChange(//chrome/browser/resources/settings/ai_page/constants.ts:GlicAssistantSelection)
inline constexpr char kGlicAssistantSelection[] = "glic.assistant_selection";

// Whether the one-time migration of `kGlicAssistantSelection` from `kAuto` to
// `kEnterprise` is done: it ran for a profile that could switch providers in
// Settings while the assistant choice prompt was enabled.
// TODO(b/593092350): Remove 3 milestones after
// `features::kGeicSidePanelAssistantChoice` is enabled by default, and clear it
// in `MigrateObsoleteProfilePrefs()`.
inline constexpr char kGlicAssistantSelectionAutoMigrated[] =
    "glic.assistant_selection_auto_migrated";

// Values for the "glic.actuation_on_web" pref.
enum class GlicActuationOnWebPolicyState {
  kMinValue = 0,

  kEnabled = kMinValue,
  kDisabled = 1,

  kMaxValue = kDisabled
};

// Values for the "glic.file_upload_allowed" pref.
enum class GlicFileUploadPolicyState {
  kMinValue = 0,

  kEnabled = kMinValue,
  kDisabled = 1,

  kMaxValue = kDisabled
};

// Values for the "glic.spark_setting" pref.
enum class GlicSparkPolicyState {
  kMinValue = 0,

  kEnabled = kMinValue,
  kDisabled = 1,

  kMaxValue = kDisabled
};

// Boolean pref that determines if the Glic button in the tabstrip is pinned.
inline constexpr char kGlicPinnedToTabstrip[] = "glic.pinned_to_tabstrip";

// Boolean pref that enables or disables geolocation access for Glic.
inline constexpr char kGlicGeolocationEnabled[] = "glic.geolocation_enabled";
// Boolean pref that enables or disables microphone access for Glic.
inline constexpr char kGlicMicrophoneEnabled[] = "glic.microphone_enabled";
// Boolean pref that enables or disables camera capture (e.g. the camera option
// in the "+" menu) for Glic. Currently only enforced on Android.
inline constexpr char kGlicCameraEnabled[] = "glic.camera_enabled";
// Boolean pref that enables or disables tab context for Glic.
inline constexpr char kGlicTabContextEnabled[] = "glic.tab_context_enabled";
// Boolean pref that enables or disables tab context for Glic by default when a
// new Glic session starts.
inline constexpr char kGlicDefaultTabContextEnabled[] =
    "glic.default_tab_context_enabled";

// Integer pref that determines if Glic Spark is enabled.
// Controlled by enterprise policy.
inline constexpr char kGlicSparkPolicySettings[] = "glic.spark_policy_settings";

// Boolean pref that determines the rollout eligibility for the user profile.
inline constexpr char kGlicRolloutEligibility[] =
    "sync.glic_rollout_eligibility";

// Dict pref that records user status.
inline constexpr char kGlicUserStatus[] = "glic.user_status";

// Integer pref that stores the zoom level for the Glic guest as a percentage
// (e.g. 100 indicates 100%).
inline constexpr char kGlicZoomLevel[] = "glic.zoom_level";

// Time pref that records the last time GlicNetworkWarmer successfully warmed
// the HTTP cache for this profile.
inline constexpr char kGlicLastNetworkWarmupTime[] =
    "glic.last_network_warmup_time";

// Integer prefs for the top right corner of the previous window position.
inline constexpr char kGlicPreviousPositionX[] = "glic.previous_bounds.x";
inline constexpr char kGlicPreviousPositionY[] = "glic.previous_bounds.y";

// Bool pref for the closed captioning setting.
inline constexpr char kGlicClosedCaptioningEnabled[] =
    "glic.closed_captioning_enabled";

// Bool pref for the media understanding setting.
inline constexpr char kGlicMediaUnderstandingEnabled[] =
    "glic.media_understanding_enabled";

// Bool pref that determines if errors are allowed to be shown.
inline constexpr char kGlicShowErrorAllowed[] = "glic.show_error_allowed";

// Bool pref for the daisy chain new tabs setting.
inline constexpr char kGlicKeepSidepanelOpenOnNewTabsEnabled[] =
    "glic.keep_sidepanel_open_on_new_tabs_enabled";

// Bool pref for enabling the shake trigger to capture region.
inline constexpr char kGlicShakeTriggerEnabled[] = "glic.shake_trigger_enabled";

// Integer pref that stores the last-used prompt endpoint in the Glic
// selection overlay (`selection::mojom::PromptEndpointId`).
inline constexpr char kGlicSelectionOverlayLastEndpoint[] =
    "glic.selection_overlay_last_endpoint";
// Integer pref that determines if Glic actuation is enabled. This is
// controlled from the enterprise policy. Only applicable to enterprise
// accounts.
inline constexpr char kGlicActuationOnWeb[] = "glic.actuation_on_web";

// Integer pref that determines if Glic file upload is enabled. This is
// controlled from the enterprise policy.
inline constexpr char kGlicFileUploadAllowed[] = "glic.file_upload_allowed";

// List prefs for allow/blocklists of URLs for more granular control than
// `kGlicActuationOnWeb`.
inline constexpr char kGlicActuationOnWebAllowedForURLs[] =
    "glic.actuation_on_web_allowed_for_urls";
inline constexpr char kGlicActuationOnWebBlockedForURLs[] =
    "glic.actuation_on_web_blocked_for_urls";

// String pref populated by the `GeminiEnterpriseUrl` enterprise policy. Stores
// the enterprise's Gemini Enterprise web application URL (e.g.
// `https://business.gemini.google/home/cid/<id>`). When `features::kGeic` is
// enabled, a valid URL here configures the GEiC guest URL and enables GEiC for
// the profile (unless overridden by `--geic-guest-url` or supplemented by
// `features::kGeicGuestURL`).
inline constexpr char kGlicGeminiEnterpriseUrl[] = "glic.gemini_enterprise_url";

// Deprecated pref that tracked if the Glic local storage keys were copied from
// the Glic partition to the main partition. Replaced by
// `kGlicLocalStorageCopiedToPrefs`.
// TODO(b/573595701): Remove after a few milestones.
inline constexpr char kGlicLocalStorageCopiedToMainPartition[] =
    "glic.local_storage_copied_to_main_partition";

// Boolean pref that tracks if the Glic local storage keys have been copied from
// the Glic partition to prefs.
inline constexpr char kGlicLocalStorageCopiedToPrefs[] =
    "glic.local_storage_copied_to_prefs";

// Dict pref that stores key-value pairs for the Glic web client's storage.
// Each provider's items are a nested dict at its guest URL key
// (`GlicProviderSpec::GetGuestUrlKey()`). `glic::kClientDataStorageVersionKey`
// holds the layout version.
inline constexpr char kGlicClientDataStorage[] = "glic.client_data_storage";

// String pref that holds the `GlicProviderKey::ToPrefString()` of the provider
// the user last onboarded to ("" for Gemini), so that they can be told when
// it's switched for them (see glic_provider_switch_notice.h). Unset until the
// user onboards to a provider. Profile-scoped and not synced.
inline constexpr char kGlicProviderSwitchNoticeKnownProviderKey[] =
    "glic.provider_switch_notice.known_provider_key";

// Dict pref storing URL query parameters to append to future Glic and GEiC
// guest URL loads for this profile. Each provider's parameters are a nested
// dict at its guest URL key (`GlicProviderSpec::GetGuestUrlKey()`).
inline constexpr char kGlicGuestUrlQueryParams[] =
    "glic.guest_url_query_params";
// Boolean pref that tracks if the Glic profile was previously ineligible.
inline constexpr char kGlicPreviouslyNotAllowed[] =
    "glic.previously_not_allowed";

// Integer pref that tracks the number of times the marketing promotion has
// auto-opened.
inline constexpr char kGlicMarketingAutoOpenCount[] =
    "glic.marketing_auto_open_count";

// The `mojom::InvocationSource` of this profile's first Glic open, for Ask
// Gemini Wayfinding. kUnsupported if the profile opened Glic before Wayfinding
// was enabled, or hasn't opened it yet.
inline constexpr char kGlicWayfindingFirstInvocationSource[] =
    "glic.wayfinding.first_invocation_source";

// Whether this profile has opened Glic from the Ask Gemini button or hotkey,
// which shows the user already knows how to reach it.
inline constexpr char kGlicWayfindingUsedSelfStartedOpen[] =
    "glic.wayfinding.used_self_started_open";

// How many times this profile has been cued by Ask Gemini Wayfinding, and
// when the last cue was.
inline constexpr char kGlicWayfindingCueCount[] = "glic.wayfinding.cue_count";
inline constexpr char kGlicWayfindingLastCueTime[] =
    "glic.wayfinding.last_cue_time";

// Whether cues were counted while the cue UI was off, so the user never saw
// them. The count and last cue time are reset once the UI is on.
inline constexpr char kGlicWayfindingCuesCountedWithoutUi[] =
    "glic.wayfinding.cues_counted_without_ui";

#if BUILDFLAG(IS_ANDROID)
// Boolean that records the outcome of the Glic toolbar button promo: false once
// the promo has been shown, true once it was accepted (or the Glic toolbar
// button was auto-pinned). Unset if the promo has not been evaluated yet.
// Migrated from the Android SharedPreferences key "Chrome.Glic.PromoAccepted".
inline constexpr char kGlicPromoAccepted[] = "glic.promo_accepted";

// Boolean that is true if the user has enabled the Glic button in the bottom
// bar. Migrated from the Android SharedPreferences key
// "Chrome.BottomBar.GlicButtonEnabled".
inline constexpr char kBottomBarGlicButtonEnabled[] =
    "bottom_bar.glic_button_enabled";

// Boolean that records the user tapping "Don't allow" in Chrome's camera dialog
// for Glic, so the next camera request shows a snackbar pointing to the camera
// setting instead of the dialog. Cleared when the user turns the camera setting
// on.
inline constexpr char kGlicCameraPermissionDialogDeclined[] =
    "glic.camera_permission_dialog_declined";
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_MAC)
inline constexpr char kGlicUseAltOSIcon[] = "glic.use_alt_os_icon";
#endif

// Returns the actuation capability policy state if the preference contains a
// valid enumerator value, or std::nullopt otherwise.
std::optional<GlicActuationOnWebPolicyState> GetActuationOnWebCapability(
    const PrefService* pref_service);

// Returns the file upload capability policy state. Defaults to kDisabled if the
// preference is missing or invalid.
glic::mojom::FileUploadPolicyState GetFileUploadAllowedCapability(
    const PrefService* pref_service);

void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);
void RegisterLocalStatePrefs(PrefRegistrySimple* registry);

}  // namespace glic::prefs

#endif  // CHROME_BROWSER_GLIC_GLIC_PREF_NAMES_H_
