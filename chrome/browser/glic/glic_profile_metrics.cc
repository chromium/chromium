// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/glic_profile_metrics.h"

#include <cstddef>
#include <memory>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/service/glic_onboarding_tracker.h"
#include "chrome/browser/profiles/profile.h"
#include "components/prefs/pref_service.h"
#include "components/startup_metric_utils/browser/startup_metric_utils.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/public/glic_keyed_service.h"
#else
#include "chrome/browser/background/glic/glic_launcher_configuration.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "ui/base/accelerators/accelerator.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace glic {

GlicProfileMetrics::GlicProfileMetrics(Profile* profile, GlicEnabling* enabling)
    : profile_(profile),
      enabling_(enabling),
      onboarding_tracker_(
          std::make_unique<GlicOnboardingTracker>(profile, enabling)) {
  impression_timer_.Start(
      FROM_HERE, base::Minutes(15),
      base::BindRepeating(&GlicProfileMetrics::OnImpressionTimerFired,
                          base::Unretained(this)));

  subscriptions_.push_back(
      enabling_->RegisterAllowedChanged(base::BindRepeating(
          &GlicProfileMetrics::OnMaybeEnabledAndConsentForProfileChanged,
          base::Unretained(this))));

  if (enabling_->IsAllowed()) {
    RecordStartupEnablement();
  }

  is_enabled_ = enabling_->IsEnabledAndConsentForProfile(profile_);
  is_pinned_ = profile_->GetPrefs()->GetBoolean(prefs::kGlicPinnedToTabstrip);
  pref_registrar_.Init(profile_->GetPrefs());
  subscriptions_.push_back(
      enabling_->RegisterOnConsentChanged(base::BindRepeating(
          &GlicProfileMetrics::OnMaybeEnabledAndConsentForProfileChanged,
          base::Unretained(this))));
  pref_registrar_.Add(
      prefs::kGlicPinnedToTabstrip,
      base::BindRepeating(&GlicProfileMetrics::OnPinningPrefChanged,
                          base::Unretained(this)));
}

GlicProfileMetrics::~GlicProfileMetrics() = default;

void GlicProfileMetrics::Shutdown() {
  impression_timer_.Stop();
  subscriptions_.clear();
  pref_registrar_.RemoveAll();
  onboarding_tracker_->Shutdown();
}

void GlicProfileMetrics::RecordGlicProfilePreferences() {
  PrefService* profile_prefs = profile_->GetPrefs();
  PrefService* local_state = g_browser_process->local_state();

  // LINT.IfChange(GlicProfilePreferences)
  // Justification: Glic setting recorded once at profile initialization,
  // independent of the active provider.
  base::UmaHistogramBoolean(
      "Glic.Preferences.PinnedToTabstrip",
      profile_prefs->GetBoolean(prefs::kGlicPinnedToTabstrip));
  // Justification: Browser-level preference histogram, not split by provider.
  base::UmaHistogramBoolean(
      "Glic.Preferences.LauncherEnabled",
      local_state->GetBoolean(prefs::kGlicLauncherEnabled));
  // Justification: Glic setting recorded once at profile initialization,
  // independent of the active provider.
  base::UmaHistogramBoolean(
      "Glic.Preferences.KeepSidepanelOpenOnNewTabsEnabled",
      profile_prefs->GetBoolean(prefs::kGlicKeepSidepanelOpenOnNewTabsEnabled));
  // Justification: Glic setting recorded once at profile initialization,
  // independent of the active provider.
  base::UmaHistogramBoolean(
      "Glic.Preferences.GeolocationEnabled",
      profile_prefs->GetBoolean(prefs::kGlicGeolocationEnabled));
  // Justification: Glic setting recorded once at profile initialization,
  // independent of the active provider.
  base::UmaHistogramBoolean(
      "Glic.Preferences.MicrophoneEnabled",
      profile_prefs->GetBoolean(prefs::kGlicMicrophoneEnabled));
  // Justification: Glic setting recorded once at profile initialization,
  // independent of the active provider.
  base::UmaHistogramBoolean(
      "Glic.Preferences.DefaultTabContextEnabled",
      profile_prefs->GetBoolean(prefs::kGlicDefaultTabContextEnabled));
  // Justification: Glic setting recorded once at profile initialization,
  // independent of the active provider.
  base::UmaHistogramBoolean(
      "Glic.Preferences.ShakeTriggerEnabled",
      profile_prefs->GetBoolean(prefs::kGlicShakeTriggerEnabled));
  // Justification: Glic setting recorded once at profile initialization,
  // independent of the active provider.
  base::UmaHistogramBoolean("Glic.Preferences.ActuationOnWeb",
                            enabling_->GetUserEnabledActuationOnWeb());
  // LINT.ThenChange(//tools/metrics/histograms/metadata/glic/histograms.xml:GlicProfilePreferences)

#if !BUILDFLAG(IS_ANDROID)
  HostContentSettingsMap* settings_map =
      HostContentSettingsMapFactory::GetForProfile(profile_);
  if (settings_map) {
    // Justification: Inline cue setting, recorded for every profile; only the
    // consumer provider supports the inline cue.
    base::UmaHistogramBoolean("Glic.Selection.InlineCueMenuEnabled",
                              settings_map->GetDefaultContentSetting(
                                  ContentSettingsType::INLINE_CUE_MENU,
                                  nullptr) == CONTENT_SETTING_ALLOW);

    ContentSettingsForOneType exceptions = settings_map->GetSettingsForOneType(
        ContentSettingsType::INLINE_CUE_MENU);
    size_t site_exceptions_count = 0;
    size_t removed_default_blocked_sites_count = 0;

    for (const auto& exception : exceptions) {
      if (exception.primary_pattern.MatchesAllHosts()) {
        continue;
      }
      if (exception.GetContentSetting() == CONTENT_SETTING_BLOCK) {
        site_exceptions_count++;
      } else if (exception.GetContentSetting() == CONTENT_SETTING_ALLOW) {
        // Explicit ALLOW exceptions for the inline cue menu are only created
        // when a user unblocks a default-blocked site in Settings.
        removed_default_blocked_sites_count++;
      }
    }
    // Justification: Inline cue setting, recorded for every profile; only the
    // consumer provider supports the inline cue.
    base::UmaHistogramCounts100("Glic.Selection.SiteExceptionsCount",
                                site_exceptions_count);
    // Justification: Inline cue setting, recorded for every profile; only the
    // consumer provider supports the inline cue.
    base::UmaHistogramCounts100(
        "Glic.Selection.RemovedDefaultBlockedSitesCount",
        removed_default_blocked_sites_count);
  }
#endif  // !BUILDFLAG(IS_ANDROID)
}

void GlicProfileMetrics::OnFreAccepted() {
  onboarding_tracker_->OnFreAccepted();
}

void GlicProfileMetrics::OnUserInputSubmitted(ukm::SourceId source_id) {
  onboarding_tracker_->OnPrompt(source_id);
}

void GlicProfileMetrics::OnInvoke(mojom::InvocationSource source,
                                  ukm::SourceId source_id) {
  onboarding_tracker_->OnInvoke(source, source_id);
}

void GlicProfileMetrics::OnFreOptInShown(ukm::SourceId source_id) {
  onboarding_tracker_->OnFreOptInShown(source_id);
}

void GlicProfileMetrics::OnResponseStopped(mojom::ResponseStopCause cause) {
  onboarding_tracker_->OnResponseStopped(cause);
}

void GlicProfileMetrics::OnImpressionTimerFired() {
  const prefs::FreStatus fre_status = enabling_->GetCompletedFre();
  const GlicEnabling::ProfileEnablement enablement =
      GlicEnabling::EnablementForProfile(profile_);
#if !BUILDFLAG(IS_ANDROID)
  if (enablement.ShouldShowAnchoredGlicButton()) {
    // Justification: Not split by provider: the OS buckets come from a
    // browser-wide pref, so a per-provider histogram would report OS entry
    // points for Gemini Enterprise profiles, which do not support them.
    base::UmaHistogramEnumeration(
        "Glic.EntryPoint.Status",
        EntryPointStatus::kAfterFreAnchoredButIneligible);
    return;
  }
#endif

  if (!enablement.IsEnabled()) {
    EntryPointStatus impression;
    if (fre_status == prefs::FreStatus::kNotStarted) {
      // Profile not eligible, and not started FRE
      impression = EntryPointStatus::kBeforeFreNotEligible;
    } else if (fre_status == prefs::FreStatus::kIncomplete) {
      // Profile not eligible, started but not completed FRE
      impression = EntryPointStatus::kIncompleteFreNotEligible;
    } else {
      // Profile not eligible, completed FRE
      impression = EntryPointStatus::kAfterFreNotEligible;
    }
    // Justification: Not split by provider: the OS buckets come from a
    // browser-wide pref, so a per-provider histogram would report OS entry
    // points for Gemini Enterprise profiles, which do not support them.
    base::UmaHistogramEnumeration("Glic.EntryPoint.Status", impression);
    return;
  }

  // Profile eligible, has not started FRE
  if (fre_status == prefs::FreStatus::kNotStarted) {
    // Justification: See the first Glic.EntryPoint.Status call above.
    base::UmaHistogramEnumeration("Glic.EntryPoint.Status",
                                  EntryPointStatus::kBeforeFreAndEligible);
    return;
  }

  // Profile eligible, started but not completed FRE
  if (fre_status == prefs::FreStatus::kIncomplete) {
    // Justification: See the first Glic.EntryPoint.Status call above.
    base::UmaHistogramEnumeration("Glic.EntryPoint.Status",
                                  EntryPointStatus::kIncompleteFreAndEligible);
    return;
  }

  // Profile eligible and completed FRE
  EntryPointStatus impression;
#if BUILDFLAG(IS_ANDROID)
  bool is_bottom_bar_enabled = false;
  bool is_mtb_enabled = false;
  GlicKeyedService* service = GlicKeyedService::Get(profile_);
  if (service) {
    is_bottom_bar_enabled = service->IsBottomBarEnabled();
    if (!is_bottom_bar_enabled) {
      is_mtb_enabled = service->IsGlicShortcutActive();
    }
  }
  if (is_mtb_enabled || is_bottom_bar_enabled) {
    impression = EntryPointStatus::kAfterFreBrowserOnly;
  } else {
    impression = EntryPointStatus::kAfterFreThreeDotOnly;
  }
#else
  bool is_os_entrypoint_enabled =
      g_browser_process->local_state()->GetBoolean(prefs::kGlicLauncherEnabled);
  if (is_pinned_ && is_os_entrypoint_enabled) {
    impression = EntryPointStatus::kAfterFreBrowserAndOs;
  } else if (is_pinned_) {
    impression = EntryPointStatus::kAfterFreBrowserOnly;
  } else if (is_os_entrypoint_enabled) {
    impression = EntryPointStatus::kAfterFreOsOnly;
  } else {
    impression = EntryPointStatus::kAfterFreThreeDotOnly;
  }
#endif
  // TODO(b/520136927): Remove V1 (along with its only Android callers,
  // GlicKeyedService::IsGlicShortcutActive and IsBottomBarEnabled) once
  // consumers migrate to Glic{GlicProvider}.EntryPoint.Status2 in
  // glic_metrics_provider.cc.
  // Justification: See the first Glic.EntryPoint.Status call above.
  base::UmaHistogramEnumeration("Glic.EntryPoint.Status", impression);

#if !BUILDFLAG(IS_ANDROID)
  ui::Accelerator saved_hotkey =
      glic::GlicLauncherConfiguration::GetToggleHotkey();
  // Justification: Browser-level hotkey setting (local state), not
  // split by provider.
  base::UmaHistogramBoolean("Glic.OsEntrypoint.Settings.ShortcutStatus",
                            saved_hotkey != ui::Accelerator());
#endif
}

void GlicProfileMetrics::OnMaybeEnabledAndConsentForProfileChanged() {
  if (!recorded_startup_enablement_ && enabling_->IsAllowed()) {
    RecordStartupEnablement();
  }

  bool is_enabled = enabling_->IsEnabledAndConsentForProfile(profile_);
  if (is_enabled == is_enabled_) {
    // No change, early exit.
    return;
  }
  is_enabled_ = is_enabled;
  if (!is_enabled_) {
    base::RecordAction(base::UserMetricsAction("Glic.Disabled"));
  }
}

void GlicProfileMetrics::OnPinningPrefChanged() {
  bool is_pinned =
      profile_->GetPrefs()->GetBoolean(prefs::kGlicPinnedToTabstrip);
  if (is_pinned == is_pinned_) {
    // No change, early exit.
    return;
  }
  is_pinned_ = is_pinned;
  if (is_pinned_) {
    base::RecordAction(base::UserMetricsAction("Glic.Pinned"));
  } else {
    base::RecordAction(base::UserMetricsAction("Glic.Unpinned"));
  }
}

void GlicProfileMetrics::RecordStartupEnablement() {
  if (!GetGlicProviderSpec(profile_).RequiresGeminiAccountEligibility()) {
    return;
  }

  base::TimeTicks startup_time =
      startup_metric_utils::GetBrowser().GetApplicationStartTicksForStartup();
  if (startup_time.is_null()) {
    return;
  }

  base::TimeDelta delta = base::TimeTicks::Now() - startup_time;
  // Justification: Intentionally left unsplit; gated above to consumer
  // profiles that run async capability checks (not Gemini Enterprise).
  base::UmaHistogramLongTimes("Glic.ProfileEnablement.TimeToEnabledFromStartup",
                              delta);
  recorded_startup_enablement_ = true;
}

}  // namespace glic
