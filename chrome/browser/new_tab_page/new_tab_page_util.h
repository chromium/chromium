// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_NEW_TAB_PAGE_NEW_TAB_PAGE_UTIL_H_
#define CHROME_BROWSER_NEW_TAB_PAGE_NEW_TAB_PAGE_UTIL_H_

#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/feature_list.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/ntp_tiles/tile_type.h"

class PrefService;
class Profile;

namespace variations {
class VariationsService;
}  // namespace variations

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(NtpShortcutsAutoRemovalReason)
enum class NtpShortcutsAutoRemovalReason {
  kManagedPreference = 0,
  kNotVisible = 1,
  kDisabled = 2,
  kStaleDaysCount = 3,
  kMaxValue = kStaleDaysCount,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/new_tab_page/enums.xml:NtpShortcutsAutoRemovalReason)

bool IsCartModuleEnabled();
bool IsDriveModuleEnabled();
bool IsDriveModuleEnabledForProfile(bool is_managed_profile, Profile* profile);
bool IsDriveWidgetEnabled();
bool IsDriveWidgetEnabledForProfile(bool is_managed_profile);
bool IsEnUSLocaleOnlyFeatureEnabled(const base::Feature& ntp_feature);
bool IsFeatureEnabled(const base::Feature& feature);
bool IsFeatureForceEnabled(const base::Feature& feature);
bool IsGoogleCalendarModuleEnabled(bool is_managed_profile, Profile* profile);
bool IsLaunchpadWidgetEnabled(bool is_managed_profile, Profile* profile);
bool IsMicrosoftFilesModuleEnabledForProfile(Profile* profile);
bool IsMostRelevantTabResumeModuleEnabled(Profile* profile);
bool IsOutlookCalendarModuleEnabledForProfile(Profile* profile);
bool IsMicrosoftModuleEnabledForProfile(Profile* profile);
bool IsProfileSignedIn(Profile* profile);

namespace ntp {

// Returns whether the profile's primary account is a managed (hosted-domain)
// account. This is an account check, not browser or profile policy management.
// Returns false if there is no primary account, its hosted domain isn't known
// yet, or signin is disabled.
bool IsManagedProfile(Profile* profile);

// Returns whether the NTP widget platform is enabled for `pref_service`.
// Returns false when `pref_service` is null, `ntp_features::kNtpWidgetPlatform`
// is disabled, or `prefs::kNtpModulesVisible` is managed by enterprise policy
// (e.g. `NTPCardsVisible`).
bool IsWidgetPlatformEnabled(const PrefService* pref_service);

}  // namespace ntp

// Return the country code as provided by the variations service.
std::string GetVariationsServiceCountryCode(
    variations::VariationsService* variations_service);
void LogModuleEnablement(const base::Feature& feature,
                         bool enabled,
                         const std::string& reason);
void LogModuleEnablement(std::string_view name,
                         bool enabled,
                         const std::string& reason);
void LogModuleDismissed(const base::Feature& feature,
                        bool enabled,
                        const std::string& remaining_hours);
void LogModuleError(const base::Feature& feature,
                    const std::string& error_message);

bool IsTopSitesEnabled(Profile* profile);
bool IsCustomLinksEnabled(Profile* profile);
bool IsEnterpriseShortcutsEnabled(Profile* profile);
bool IsPersonalShortcutsVisible(Profile* profile);
// Returns the set of enabled NTP tile types.
std::set<ntp_tiles::TileType> GetEnabledTileTypes(Profile* profile);

// Updates the staleness information for shortcuts.
void UpdateShortcutsStaleness(Profile* profile);

// Updates the staleness counters for modules iff:
// (1) It's not the first staleness update.
// (2) Time since last update is above the staleness update threshold.
// (3) Auto-removal feature is not disabled for all modules.
// (4) Auto-removal feature is not disabled for the module.
void UpdateModulesStaleness(Profile* profile,
                            const std::vector<std::string>& module_ids);

// Sets the kNtpShortcutsAutoRemovalDisabled pref to true for the module.
void DisableShortcutsAutoRemoval(Profile* profile);

// Sets the kNtpModulesAutoRemovalDisabledDict pref to true for the module.
void DisableModuleAutoRemoval(Profile* profile, const std::string& module_id);

// Sets the kNtpModulesAutoRemovalDisabledDict pref to true for the modules.
void DisableModuleListAutoRemoval(Profile* profile,
                                  const std::vector<std::string>& module_ids);

// Logs the auto-removal metrics for shortcuts, including:
// (1) The reason the shortcuts were not auto-removed
// (2) The new staleness count for the shortcuts if applicable
void RecordShortcutsAutoRemovalMetrics(Profile* profile, int prev_count);

// Logs the auto-removal metrics for the module, including:
// (1) The reason the module was not auto-removed
// (2) The new staleness count for the module if applicable
void RecordModuleAutoRemovalMetrics(
    Profile* profile,
    const base::DictValue& auto_removal_disabled_dict,
    const std::string& module_id,
    const int prev_count);

// Records the `NewTabPage.TimeSinceLastNTP` and `NewTabPage.HasCredentials`
// histograms for a New Tab Page navigation that starts at `now`, and stores
// `now` in `ntp_prefs::kNtpPrevNavigationTime`.
void RecordNewTabPageNavigationMetrics(Profile* profile, base::Time now);

#endif  // CHROME_BROWSER_NEW_TAB_PAGE_NEW_TAB_PAGE_UTIL_H_
