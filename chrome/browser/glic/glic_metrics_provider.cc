// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/glic_metrics_provider.h"

#include <algorithm>
#include <vector>

#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/service/glic_onboarding_status.h"
#include "chrome/browser/metrics/chrome_metrics_service_accessor.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/common/chrome_features.h"
#include "components/prefs/pref_service.h"
#include "components/variations/synthetic_trials.h"
#include "third_party/metrics_proto/chrome_user_metrics_extension.pb.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/notreached.h"
#include "chrome/browser/glic/android/glic_helper_android.h"
#else
#include "chrome/browser/glic/public/glic_feature.h"
#endif

namespace glic {

namespace {

constexpr char kGlicOnboardingStatusSyntheticTrialName[] =
    "GlicOnboardingStatus";

std::string_view GetOnboardingStatusGroupName(OnboardingStatus status) {
  switch (status) {
    case OnboardingStatus::kNoInteraction:
      return "NoInteraction";
    case OnboardingStatus::kOptedInButNotInvoked:
      return "OptedInButNotInvoked";
    case OnboardingStatus::kNotOptedInButInvoked:
      return "NotOptedInButInvoked";
    case OnboardingStatus::kOptedInAndInvoked:
      return "OptedInAndInvoked";
    case OnboardingStatus::kPromptWithNoOptIn:
      return "PromptWithNoOptIn";
    case OnboardingStatus::kPromptAndOptIn:
      return "PromptAndOptIn";
  }
}

bool IsRegularGlicProfile(Profile* profile) {
  if (!profile->IsRegularProfile()) {
    return false;
  }
#if BUILDFLAG(IS_CHROMEOS)
  if (!GlicEnabling::IsChromeOSProfileEligible(profile)) {
    return false;
  }
#endif
  return true;
}

EntryPointStatus2 ComputePostFreEntryPointStatus2(Profile* profile) {
#if BUILDFLAG(IS_ANDROID)
  switch (GetAndroidEntryPoint(*profile)) {
    case AndroidEntryPoint::kBottomBar:
      return EntryPointStatus2::kAfterFreAndroidBottomBar;
    case AndroidEntryPoint::kTabstrip:
      return EntryPointStatus2::kAfterFreAndroidTabstrip;
    case AndroidEntryPoint::kAdaptiveToolbar:
      return EntryPointStatus2::kAfterFreAndroidAdaptiveToolbar;
    case AndroidEntryPoint::kThreeDotOnly:
      return EntryPointStatus2::kAfterFreThreeDotOnly;
  }
  NOTREACHED();
#else
  const bool is_pinned =
      profile->GetPrefs()->GetBoolean(prefs::kGlicPinnedToTabstrip);
  const PrefService* local_state = g_browser_process->local_state();
  const bool is_os_entrypoint_enabled =
      local_state &&
      GetGlicProviderSpec(profile).SupportsFeature(
          GlicFeature::kOsEntryPoints) &&
      local_state->GetBoolean(prefs::kGlicLauncherEnabled);
  if (is_pinned && is_os_entrypoint_enabled) {
    return EntryPointStatus2::kAfterFreBrowserAndOs;
  }
  if (is_pinned) {
    return EntryPointStatus2::kAfterFreBrowserOnly;
  }
  if (is_os_entrypoint_enabled) {
    return EntryPointStatus2::kAfterFreOsOnly;
  }
  return EntryPointStatus2::kAfterFreThreeDotOnly;
#endif
}

EntryPointStatus2 ComputeEntryPointStatus2(
    Profile* profile,
    const GlicEnabling::ProfileEnablement& enablement) {
  const prefs::FreStatus fre_status = GlicEnabling::GetCompletedFre(profile);

#if !BUILDFLAG(IS_ANDROID)
  // Check anchoring before `!enablement.IsEnabled()`: on the
  // `!global_criteria_met` path `anchor_entrypoint_override_active` leaves
  // `feature_enabled` true, so `IsEnabled()` can still be true while anchored.
  if (enablement.ShouldShowAnchoredGlicButton()) {
    return EntryPointStatus2::kAfterFreAnchoredButIneligible;
  }
#endif

  if (!enablement.IsEnabled()) {
    switch (fre_status) {
      case prefs::FreStatus::kNotStarted:
        return EntryPointStatus2::kBeforeFreNotEligible;
      case prefs::FreStatus::kIncomplete:
        return EntryPointStatus2::kIncompleteFreNotEligible;
      case prefs::FreStatus::kCompleted:
        return EntryPointStatus2::kAfterFreNotEligible;
    }
    // Intentionally reachable: `FreStore::GetStatus()` casts the persisted
    // pref integer without range checks.
    return EntryPointStatus2::kBeforeFreNotEligible;
  }

  switch (fre_status) {
    case prefs::FreStatus::kNotStarted:
      return EntryPointStatus2::kBeforeFreAndEligible;
    case prefs::FreStatus::kIncomplete:
      return EntryPointStatus2::kIncompleteFreAndEligible;
    case prefs::FreStatus::kCompleted:
      return ComputePostFreEntryPointStatus2(profile);
  }
  // Intentionally reachable: `FreStore::GetStatus()` casts the persisted
  // pref integer without range checks.
  return EntryPointStatus2::kBeforeFreAndEligible;
}

}  // namespace

GlicMetricsProvider::GlicMetricsProvider() = default;
GlicMetricsProvider::~GlicMetricsProvider() = default;

void GlicMetricsProvider::ProvideCurrentSessionData(
    metrics::ChromeUserMetricsExtension* uma_proto) {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  if (!profile_manager) {
    return;
  }

  std::vector<Profile*> profile_list = profile_manager->GetLoadedProfiles();
  const bool glic_feature_enabled =
      base::FeatureList::IsEnabled(features::kGlic);
  int tiered_rollout_count = 0;
  int enabled_count = 0;
  OnboardingStatus onboarding_progression = OnboardingStatus::kNoInteraction;
  int invoked_count = 0;
  int opt_in_count = 0;
  int user_submit_count = 0;
  Profile* default_profile = nullptr;
  Profile* most_recent_glic_profile = nullptr;
  base::Time most_recent_invoked_time;
  for (auto* profile : profile_list) {
    if (profile->GetBaseName() == ProfileManager::GetInitialProfileDir()) {
      default_profile = profile;
    }
    base::Time last_invoked =
        profile->GetPrefs()->GetTime(prefs::kGlicLastInvokedTime);
    if (!last_invoked.is_null() && last_invoked > most_recent_invoked_time) {
      most_recent_invoked_time = last_invoked;
      most_recent_glic_profile = profile;
    }

    const GlicEnabling::ProfileEnablement enablement =
        GlicEnabling::EnablementForProfile(profile);
    GlicEnabling::RecordSteadyStateMetrics(profile, enablement);

    if (glic_feature_enabled && IsRegularGlicProfile(profile)) {
      GlicMetricReporter(profile).RecordEnumeration(
          "EntryPoint.Status2", ComputeEntryPointStatus2(profile, enablement));
    }

    if (GlicEnabling::HasConsentedForProfile(profile)) {
      base::UmaHistogramSparse(
          "Glic.ZoomLevel.SteadyState",
          profile->GetPrefs()->GetInteger(glic::prefs::kGlicZoomLevel));
    }

    if (enablement.IsEnabled()) {
      enabled_count++;
      if (GlicEnabling::IsEligibleForGlicTieredRollout(profile)) {
        tiered_rollout_count++;
      }

      GlicOnboardingStatus onboarding_status(profile->GetPrefs());
      OnboardingStatus status = onboarding_status.GetStatus();

      onboarding_progression = std::max(onboarding_progression, status);
      if (onboarding_status.IsInvoked()) {
        invoked_count++;
      }
      if (onboarding_status.IsOptedIn()) {
        opt_in_count++;
      }
      if (onboarding_status.HasPrompt()) {
        user_submit_count++;
      }
    }
  }

  if (Profile* provider_profile = most_recent_glic_profile
                                      ? most_recent_glic_profile
                                      : default_profile) {
    // Register a synthetic field trial to report which provider is used by the
    // most recently invoked glic profile (or the default profile if glic has
    // not been invoked). Warning, there are caveats to using this data:
    // * Only loaded profiles are considered. If glic has not been invoked on a
    //   loaded profile, the default profile is used, which may not be the
    //   profile where the user uses glic.
    // * A user can use glic on multiple profiles, but use is attributed to only
    //   one provider here.
    ChromeMetricsServiceAccessor::RegisterSyntheticFieldTrial(
        "GlicProvider",
        GetGlicProviderSpec(provider_profile).GetSyntheticTrialGroupName(),
        variations::SyntheticTrialAnnotationMode::kCurrentLog);
  }

  // No profiles enabled.
  if (enabled_count == 0) {
    return;
  }

  base::UmaHistogramEnumeration("Glic.Onboarding.Profiles.Status",
                                onboarding_progression);
  ChromeMetricsServiceAccessor::RegisterSyntheticFieldTrial(
      kGlicOnboardingStatusSyntheticTrialName,
      GetOnboardingStatusGroupName(onboarding_progression),
      variations::SyntheticTrialAnnotationMode::kCurrentLog);

  auto to_none_some_all = [enabled_count](int count) {
    if (count == 0) {
      return GlicProfilesAllSomeNone::kNone;
    }
    if (count == enabled_count) {
      return GlicProfilesAllSomeNone::kAll;
    }
    return GlicProfilesAllSomeNone::kSome;
  };

  base::UmaHistogramEnumeration("Glic.Onboarding.Profiles.Invoked",
                                to_none_some_all(invoked_count));
  base::UmaHistogramEnumeration("Glic.Onboarding.Profiles.OptIn",
                                to_none_some_all(opt_in_count));
  base::UmaHistogramEnumeration("Glic.Onboarding.Profiles.UserSubmit",
                                to_none_some_all(user_submit_count));
  base::UmaHistogramEnumeration("Glic.TieredRolloutEnablementStatus",
                                to_none_some_all(tiered_rollout_count));
}

}  // namespace glic
