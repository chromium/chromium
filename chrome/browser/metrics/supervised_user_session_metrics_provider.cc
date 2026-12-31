// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/supervised_user_session_metrics_provider.h"

#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "components/supervised_user/core/browser/supervised_user_session_metrics_helper.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/components/kiosk/kiosk_utils.h"
#include "chromeos/components/mgs/managed_guest_session_utils.h"
#else
#include "base/check.h"
#include "chrome/browser/metrics/profile_metrics_service_factory.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)

namespace {

bool ShouldSkipSupervisionMetrics() {
  if (!g_browser_process) {
    return true;
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Demo, Managed Guest, and Kiosk sessions run as non-personal managed or
  // ephemeral device modes where family supervision does not apply, even
  // though `profiles::IsRegularUserProfile()` returns true for their profiles.
  if (profiles::IsDemoSession() || chromeos::IsManagedGuestSession() ||
      chromeos::IsKioskSession()) {
    return true;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  return false;
}

}  // namespace

SupervisedUserSessionMetricsProvider::SupervisedUserSessionMetricsProvider() =
    default;

SupervisedUserSessionMetricsProvider::~SupervisedUserSessionMetricsProvider() =
    default;

void SupervisedUserSessionMetricsProvider::OnDidCreateMetricsLog() {
  emitted_profile_paths_.clear();
  if (ShouldSkipSupervisionMetrics()) {
    return;
  }

  EmitAccountSupervisionHistograms();
}

void SupervisedUserSessionMetricsProvider::ProvideCurrentSessionData(
    metrics::ChromeUserMetricsExtension* uma_proto) {
  if (ShouldSkipSupervisionMetrics()) {
    return;
  }

  EmitAccountSupervisionHistograms();
  supervised_user::RecordDeviceSupervisionState(
      g_browser_process->device_parental_controls());
}

void SupervisedUserSessionMetricsProvider::EmitAccountSupervisionHistograms() {
  ProfileManager* profile_manager = g_browser_process->profile_manager();
  if (!profile_manager) {
    return;
  }

  for (Profile* profile : profile_manager->GetLoadedProfiles()) {
    if (!profile || !profiles::IsRegularUserProfile(profile)) {
      continue;
    }
    if (emitted_profile_paths_.contains(profile->GetPath())) {
      continue;
    }
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
    ProfileBrowserCollection* browser_collection =
        ProfileBrowserCollection::GetForProfile(profile);
    if (!browser_collection || browser_collection->IsEmpty()) {
      // Loaded Desktop profiles without an open browser window (for example
      // when only the Profile Picker is open, or before browser windows open at
      // startup) are skipped.
      continue;
    }
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)

    const metrics::ProfileMetricsService* profile_metrics_service = nullptr;
#if BUILDFLAG(IS_CHROMEOS)
    // ChromeOS intentionally leaves `profile_metrics_service` null so only the
    // unsuffixed base histogram is recorded.
#else
    profile_metrics_service =
        ProfileMetricsServiceFactory::GetForProfile(profile);
    CHECK(profile_metrics_service);
#endif  // BUILDFLAG(IS_CHROMEOS)

    if (supervised_user::RecordAccountSupervisionState(
            IdentityManagerFactory::GetForProfile(profile),
            profile_metrics_service)) {
      emitted_profile_paths_.insert(profile->GetPath());
    }
  }
}
