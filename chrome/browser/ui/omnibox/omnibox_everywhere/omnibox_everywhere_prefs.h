// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_PREFS_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_PREFS_H_

#include <string>
#include <string_view>
#include <vector>

class PrefRegistrySimple;
class PrefService;
class Profile;

namespace user_prefs {
class PrefRegistrySyncable;
}

namespace ui {
class Accelerator;
}

namespace omnibox_everywhere {
namespace prefs {

// Returns true if the ephemeral model (close/hide on focus loss) is enabled.
bool IsEphemeralModelEnabled();

// Returns whether Omnibox Everywhere background mode is enabled, respecting
// the BackgroundModeEnabled enterprise policy. Returns false if `local_state`
// is null.
bool IsBackgroundModeEnabled(const PrefService* local_state);

// Returns whether Omnibox Everywhere launch on startup is enabled, respecting
// the LaunchOnStartupEnabled enterprise policy. Returns false if `local_state`
// is null.
bool IsLaunchOnStartupEnabled(const PrefService* local_state);

// Boolean preference specifying whether the global hotkey for Omnibox
// Everywhere is enabled.
inline constexpr char kHotkeyEnabled[] = "omnibox_everywhere.hotkey_enabled";

// String preference storing custom global hotkey combination for Omnibox
// Everywhere.
inline constexpr char kOmniboxEverywhereHotkey[] = "omnibox_everywhere.hotkey";

// LINT.IfChange(ShowShortcutsPrefValue)
// Preference value specifying whether site shortcuts or smart chips are shown
// in Omnibox Everywhere.
enum class ShowShortcutsPrefValue {
  kUnset = 0,       // Fall back to Customize Chrome / NTP shortcuts setting.
  kNone = 1,        // Explicitly hide both shortcuts and smart chips.
  kShortcuts = 2,   // Explicitly show site shortcuts.
  kSmartChips = 3,  // Explicitly show smart chips when available.
};
// LINT.ThenChange(//chrome/browser/resources/settings/search_page/omnibox_everywhere_section.ts:ShowShortcutsPrefValue)

// Integer preference specifying whether shortcuts or smart chips are shown in
// Omnibox Everywhere. See ShowShortcutsPrefValue for values.
inline constexpr char kOmniboxEverywhereShowShortcuts[] =
    "omnibox_everywhere.show_shortcuts";

// Boolean preference specifying whether Omnibox Everywhere (Search in Chrome)
// is enabled (main settings toggle) and status tray icon is shown.
inline constexpr char kOmniboxEverywhereEnabled[] =
    "omnibox_everywhere.enabled";

// Boolean preference specifying whether Omnibox Everywhere background mode
// is enabled.
inline constexpr char kOmniboxEverywhereBackgroundMode[] =
    "omnibox_everywhere.background_mode";

// Boolean preference specifying whether Omnibox Everywhere launches on OS
// startup.
inline constexpr char kOmniboxEverywhereLaunchOnStartup[] =
    "omnibox_everywhere.launch_on_startup";

// Boolean preference specifying whether Omnibox Everywhere uses the ephemeral
// (close/hide on focus loss) model instead of the persistent model.
inline constexpr char kOmniboxEverywhereEphemeralModel[] =
    "omnibox_everywhere.ephemeral_model";

// Boolean preference specifying whether AI Mode / Fusebox entrypoints are
// enabled in Omnibox Everywhere.
inline constexpr char kOmniboxEverywhereShowAiMode[] =
    "omnibox_everywhere.show_ai_mode";

// FilePath preference specifying the path of the last target profile set
// for Omnibox Everywhere.
inline constexpr char kLastTargetProfileDir[] =
    "omnibox_everywhere.last_target_profile_dir";

// Local State preferences for the Windows taskbar pinning nudge.
//
// Integer preference counting the queries completed toward the next offer of
// the nudge. It stops at the offer threshold and restarts from zero when an
// offer is ignored, so it is not a lifetime query count.
inline constexpr char kTaskbarPinNudgeQueryCount[] =
    "omnibox_everywhere.taskbar_pin_nudge_query_count";
// Boolean preference specifying whether the nudge was permanently dismissed
// and must never be offered again.
inline constexpr char kTaskbarPinNudgeDismissed[] =
    "omnibox_everywhere.taskbar_pin_nudge_dismissed";
// Integer preference counting the offers of the nudge that the user saw and
// ignored.
inline constexpr char kTaskbarPinNudgeIgnoreCount[] =
    "omnibox_everywhere.taskbar_pin_nudge_ignore_count";

// Boolean preference specifying whether the overall First Run Experience (FRE)
// modal for Omnibox Everywhere has been dismissed or completed.
inline constexpr char kFreDismissed[] = "omnibox_everywhere.fre_dismissed";

// Integer preference storing the legacy number of times the FRE modal was
// shown. Retained for compatibility with pre-multi-stage WebUI controllers.
inline constexpr char kFreImpressionCount[] =
    "omnibox_everywhere.fre_impression_count";

// Preferences for Stage 1: Intro Modal.
inline constexpr char kFreIntroDismissed[] =
    "omnibox_everywhere.fre_intro_dismissed";
inline constexpr char kFreIntroImpressionCount[] =
    "omnibox_everywhere.fre_intro_impression_count";
// Boolean preference specifying whether Stage 1 of the FRE was seen or
// dismissed while a non-Google default search engine was active. Used to
// re-show the regular (Google Lens) Stage 1 intro if the user later switches
// their default search engine to Google.
inline constexpr char kFreSeenWithNonGoogleDse[] =
    "omnibox_everywhere.fre_seen_with_non_google_dse";

// Preferences for Stage 2: Shortcut Setup Chin.
inline constexpr char kFreShortcutSetupDismissed[] =
    "omnibox_everywhere.fre_shortcut_setup_dismissed";
inline constexpr char kFreShortcutSetupImpressionCount[] =
    "omnibox_everywhere.fre_shortcut_setup_impression_count";

// Preferences for Stage 3: Shortcut Reminder Chin.
inline constexpr char kFreShortcutReminderDismissed[] =
    "omnibox_everywhere.fre_shortcut_reminder_dismissed";
inline constexpr char kFreShortcutReminderImpressionCount[] =
    "omnibox_everywhere.fre_shortcut_reminder_impression_count";

// Boolean preference specifying whether the user has accepted the screenshot
// sharing disclosure dialog in Omnibox Everywhere.
inline constexpr char kScreenshotDisclosureAccepted[] =
    "omnibox_everywhere.screenshot_disclosure_accepted";

// Boolean profile preference specifying whether the Omnibox Everywhere NTP
// promo has been completed.
inline constexpr char kNtpPromoCompleted[] =
    "omnibox_everywhere.ntp_promo_completed";

// Registers Local State preferences for Omnibox Everywhere.
void RegisterLocalStatePrefs(PrefRegistrySimple* registry);

// Registers Profile preferences for Omnibox Everywhere.
void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

// Returns the configured global hotkey accelerator for Omnibox Everywhere from
// local state, or an empty accelerator if unset or invalid.
ui::Accelerator GetOmniboxEverywhereHotkey(PrefService* local_state);

// Sets the configured global hotkey accelerator in local state.
void SetOmniboxEverywhereHotkey(PrefService* local_state,
                                std::string_view hotkey_str);

// Returns true if a global hotkey combination is explicitly configured for
// Omnibox Everywhere and enabled.
bool HasOmniboxEverywhereHotkey(PrefService* local_state);

// Returns token strings for the accelerator (e.g. ["Cmd", "Shift", "Space"]).
std::vector<std::string> GetOmniboxEverywhereHotkeyTokens(
    const ui::Accelerator& accelerator);

// Returns available shortcut presets for the current platform.
std::vector<std::string> GetAvailableHotkeyPresets();

// Returns whether any shortcuts (enterprise or personal) are available and
// enabled for the profile.
bool AreShortcutsAvailableForProfile(Profile* profile);

// Returns whether shortcuts should be shown in Omnibox Everywhere for
// `profile`, falling back to Customize Chrome / NTP settings
// (`kNtpShortcutsVisible`) when unset.
bool IsOmniboxEverywhereShortcutsVisible(Profile* profile);

// Returns whether smart chips should be shown in Omnibox Everywhere for
// `profile`. `smart_chips_available` indicates whether the feature flag and
// profile prerequisites (AI Mode and context sharing) are active.
bool IsOmniboxEverywhereSmartChipsVisible(Profile* profile,
                                          bool smart_chips_available);

// Sets `kOmniboxEverywhereShowShortcuts` to `value` for `profile`.
void SetShowShortcutsPrefValue(Profile* profile, ShowShortcutsPrefValue value);

// Returns whether the screenshot sharing disclosure dialog has been accepted
// for the given profile or preference service. This preference is machine-local
// and is intentionally not synced across devices.
bool IsScreenshotDisclosureAccepted(const PrefService* prefs);
bool IsScreenshotDisclosureAccepted(const Profile* profile);

// Sets whether the screenshot sharing disclosure dialog has been accepted
// for the given profile or preference service.
void SetScreenshotDisclosureAccepted(PrefService* prefs, bool accepted);
void SetScreenshotDisclosureAccepted(Profile* profile, bool accepted);

// Resets all profile-scoped preferences for Omnibox Everywhere for the given
// profile to their default state.
void ResetProfilePrefs(Profile* profile);

// Resets all device-scoped (Local State) preferences for Omnibox Everywhere to
// their default state.
void ResetLocalStatePrefs(PrefService* local_state);

}  // namespace prefs
}  // namespace omnibox_everywhere

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_PREFS_H_
