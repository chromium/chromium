// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/supervised_user_device_metrics_provider.h"

#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "components/supervised_user/core/browser/supervised_user_session_metrics_helper.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/profiles/profiles_state.h"
#include "chromeos/components/kiosk/kiosk_utils.h"
#include "chromeos/components/mgs/managed_guest_session_utils.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

SupervisedUserDeviceMetricsProvider::SupervisedUserDeviceMetricsProvider() =
    default;

SupervisedUserDeviceMetricsProvider::~SupervisedUserDeviceMetricsProvider() =
    default;

void SupervisedUserDeviceMetricsProvider::ProvideCurrentSessionData(
    metrics::ChromeUserMetricsExtension* uma_proto) {
  if (!g_browser_process) {
    return;
  }

#if BUILDFLAG(IS_CHROMEOS)
  // Demo, Managed Guest, and Kiosk sessions run as non-personal managed or
  // ephemeral device modes where family device parental controls do not apply.
  // Skip emission rather than recording them in the Disabled bucket.
  if (profiles::IsDemoSession() || chromeos::IsManagedGuestSession() ||
      chromeos::IsKioskSession()) {
    return;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

  supervised_user::RecordDeviceSupervisionState(
      g_browser_process->device_parental_controls());
}
