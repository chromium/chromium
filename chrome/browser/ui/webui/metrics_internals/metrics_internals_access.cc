// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/metrics_internals/metrics_internals_access.h"

#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profiles_state.h"

#if defined(OFFICIAL_BUILD)
#include <string>

#include "chrome/browser/signin/identity_manager_factory.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "google_apis/gaia/gaia_auth_util.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/profiles/profile_helper.h"
#include "chromeos/ash/components/install_attributes/install_attributes.h"
#endif

// LINT.IfChange(metrics_internals_access)

bool CanModifyMetricsInternals(Profile& profile) {
  // Disallow ephemeral and non-user profiles (e.g. Incognito, Guest, System,
  // Ash internal) from mutating browser-wide state or restarting the browser.
  if (!profiles::IsRegularUserProfile(&profile)) {
    return false;
  }
#if BUILDFLAG(IS_CHROMEOS)
  // On ChromeOS, different OS users are distinct security boundaries, while
  // variations state and Local State are device-wide. Only allow the primary
  // user who is the device owner on an unmanaged device to modify them or
  // trigger a restart:
  // - Reject enterprise-managed devices (where no user is the owner).
  // - Reject secondary users in multi-sign-in sessions.
  // - Require ProfileHelper::IsOwnerProfile() (synchronous AccountId check,
  //   avoiding async TPM/NSS key-loading races on session restore).
  if (!ash::InstallAttributes::IsInitialized() ||
      ash::InstallAttributes::Get()->IsEnterpriseManaged()) {
    return false;
  }
  if (!ash::ProfileHelper::IsPrimaryProfile(&profile) ||
      !ash::ProfileHelper::IsOwnerProfile(&profile)) {
    return false;
  }
#endif
  return true;
}

bool ShouldShowMetricsInternalsTrialNames(Profile& profile) {
#if !defined(OFFICIAL_BUILD)
  return true;
#else
  // IdentityManager can be null for non-regular profiles (e.g. OTR/Guest).
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(&profile);
  if (!identity_manager) {
    return false;
  }
  const std::string email =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
          .email;
  return gaia::IsGoogleInternalAccountEmail(email);
#endif
}

// LINT.ThenChange(//ios/chrome/browser/webui/ui_bundled/metrics_internals/metrics_internals_access.mm)
