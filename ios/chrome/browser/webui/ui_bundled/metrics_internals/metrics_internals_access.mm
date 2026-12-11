// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/webui/ui_bundled/metrics_internals/metrics_internals_access.h"

#import "ios/chrome/browser/shared/model/profile/profile_ios.h"

#if defined(OFFICIAL_BUILD)
#import <string>

#import "components/signin/public/identity_manager/identity_manager.h"
#import "google_apis/gaia/gaia_auth_util.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#endif

// LINT.IfChange(metrics_internals_access)

bool CanModifyMetricsInternals(const ProfileIOS& profile) {
  // Disallow Incognito profiles from mutating app-wide state.
  return !profile.IsOffTheRecord();
}

bool ShouldShowMetricsInternalsTrialNames(ProfileIOS& profile) {
#if !defined(OFFICIAL_BUILD)
  return true;
#else
  // IdentityManager can be null for off-the-record profiles.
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

// LINT.ThenChange(//chrome/browser/ui/webui/metrics_internals/metrics_internals_access.cc)
