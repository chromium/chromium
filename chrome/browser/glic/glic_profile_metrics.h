// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_GLIC_PROFILE_METRICS_H_
#define CHROME_BROWSER_GLIC_GLIC_PROFILE_METRICS_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/timer/timer.h"
#include "build/build_config.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/context/glic_tab_data.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"
#include "components/prefs/pref_change_registrar.h"
#include "services/metrics/public/cpp/ukm_source_id.h"

class Profile;

namespace glic {
class GlicEnabling;
class GlicOnboardingTracker;

// LINT.IfChange(EntryPointStatus)
enum class EntryPointStatus {
  kBeforeFreNotEligible = 0,
  kBeforeFreAndEligible = 1,
  kIncompleteFreNotEligible = 2,
  kIncompleteFreAndEligible = 3,
  kAfterFreBrowserOnly = 4,
  kAfterFreOsOnly = 5,
  kAfterFreBrowserAndOs = 6,
  kAfterFreThreeDotOnly = 7,
  kAfterFreNotEligible = 8,
  kAfterFreAnchoredButIneligible = 9,
  kMaxValue = kAfterFreAnchoredButIneligible,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicEntryPointStatus)

// Records profile-scoped glic metrics, such as FRE/onboarding, entry point
// and preference metrics. Per-instance metrics are recorded by
// `GlicInstanceMetrics`. Some stateless glic metrics are logged inline in the
// relevant code for convenience.
class GlicProfileMetrics {
 public:
  GlicProfileMetrics(Profile* profile, GlicEnabling* enabling);
  GlicProfileMetrics(const GlicProfileMetrics&) = delete;
  GlicProfileMetrics& operator=(const GlicProfileMetrics&) = delete;
  ~GlicProfileMetrics();

  // Stops `impression_timer_` and clears `subscriptions_` and
  // `pref_registrar_` during service shutdown.
  void Shutdown();

  // Called when the web client reports submitted user input. Forwards to
  // `onboarding_tracker_`.
  void OnUserInputSubmitted(ukm::SourceId source_id = ukm::kInvalidSourceId);

  // Called when an instance is invoked. Forwards to `onboarding_tracker_`.
  void OnInvoke(mojom::InvocationSource source, ukm::SourceId source_id);

  // Called when the FRE opt-in flow actually renders to the user. Forwards to
  // `onboarding_tracker_`.
  void OnFreOptInShown(ukm::SourceId source_id);

  // Called when the web client reports a response stopped, with its cause.
  // Forwards to `onboarding_tracker_`.
  void OnResponseStopped(mojom::ResponseStopCause cause);

  // ----Public API called by other glic classes-----
  // Called when the user accepts the consumer FRE. Forwards to
  // `onboarding_tracker_`.
  void OnFreAccepted();

  // Records user preferences for the profile. Called when the GlicKeyedService
  // for each profile is created.
  void RecordGlicProfilePreferences();

 private:
  // Called when `impression_timer_` fires.
  void OnImpressionTimerFired();

  // Called when consent or GlicEnabling::IsAllowed() changes.
  void OnMaybeEnabledAndConsentForProfileChanged();

  // Called when kGlicPinnedToTabstrip changes.
  void OnPinningPrefChanged();

  // Records the time from startup until Glic was enabled for the profile.
  void RecordStartupEnablement();

  // Used to record impressions of glic entry points.
  base::RepeatingTimer impression_timer_;

  raw_ptr<Profile> profile_;
  raw_ptr<GlicEnabling> enabling_;
  std::unique_ptr<GlicOnboardingTracker> onboarding_tracker_;

  // Whether Glic is enabled and FRE has been completed. Tracked to trigger
  // metric(s) on change.
  bool is_enabled_ = false;

  // Whether we have already recorded the metric that tracks how long it took
  // for Glic to be enabled since startup.
  bool recorded_startup_enablement_ = false;

  std::vector<base::CallbackListSubscription> subscriptions_;

  // Cache the last value of the kGlicPinnedToTabstrip pref so that we only emit
  // metrics for changes to the last value.
  bool is_pinned_ = false;
  PrefChangeRegistrar pref_registrar_;
};

// Records the hotkey cleared preference metric.
void RecordHotkeyCleared(prefs::DefaultHotkeyScope default_scope,
                         bool is_global,
                         bool launcher_enabled);

// Records the hotkey scope change preference metric.
void RecordHotkeyScopeChange(GlicHotkeyScopeChange scope_change);

}  // namespace glic
#endif  // CHROME_BROWSER_GLIC_GLIC_PROFILE_METRICS_H_
