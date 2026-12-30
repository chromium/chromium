// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/metrics/model/ios_supervised_user_device_metrics_provider.h"

#import "components/supervised_user/core/browser/supervised_user_session_metrics_helper.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"

IOSSupervisedUserDeviceMetricsProvider::
    IOSSupervisedUserDeviceMetricsProvider() = default;

IOSSupervisedUserDeviceMetricsProvider::
    ~IOSSupervisedUserDeviceMetricsProvider() = default;

void IOSSupervisedUserDeviceMetricsProvider::ProvideCurrentSessionData(
    metrics::ChromeUserMetricsExtension* uma_proto) {
  if (!GetApplicationContext()) {
    return;
  }

  supervised_user::RecordDeviceSupervisionState(
      GetApplicationContext()->GetDeviceParentalControls());
}
