// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/metrics/model/ios_supervised_user_session_metrics_provider.h"

#import "base/files/file_path.h"
#import "components/supervised_user/core/browser/supervised_user_session_metrics_helper.h"
#import "ios/chrome/browser/metrics/model/ios_profile_metrics_service_factory.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/profile_manager_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"

IOSSupervisedUserSessionMetricsProvider::
    IOSSupervisedUserSessionMetricsProvider() = default;

IOSSupervisedUserSessionMetricsProvider::
    ~IOSSupervisedUserSessionMetricsProvider() = default;

void IOSSupervisedUserSessionMetricsProvider::OnDidCreateMetricsLog() {
  emitted_profile_paths_.clear();
  EmitAccountSupervisionHistograms();
}

void IOSSupervisedUserSessionMetricsProvider::ProvideCurrentSessionData(
    metrics::ChromeUserMetricsExtension* uma_proto) {
  EmitAccountSupervisionHistograms();
  supervised_user::RecordDeviceSupervisionState(
      GetApplicationContext()->GetDeviceParentalControls());
}

void IOSSupervisedUserSessionMetricsProvider::
    EmitAccountSupervisionHistograms() {
  ProfileManagerIOS* profile_manager =
      GetApplicationContext()->GetProfileManager();
  if (!profile_manager) {
    return;
  }

  for (ProfileIOS* profile : profile_manager->GetLoadedProfiles()) {
    if (!profile || profile->IsOffTheRecord()) {
      continue;
    }
    if (emitted_profile_paths_.contains(profile->GetStatePath())) {
      continue;
    }
    if (supervised_user::RecordAccountSupervisionState(
            IdentityManagerFactory::GetForProfile(profile),
            IOSProfileMetricsServiceFactory::GetForProfile(profile))) {
      emitted_profile_paths_.insert(profile->GetStatePath());
    }
  }
}
