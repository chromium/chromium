// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/supervised_user/core/browser/supervised_user_session_metrics_helper.h"

#include <optional>

#include "base/metrics/histogram_functions.h"
#include "base/types/expected_macros.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/tribool.h"
#include "components/supervised_user/core/browser/device_parental_controls.h"
#include "components/supervised_user/core/browser/family_link_user_capabilities.h"
#include "components/supervised_user/core/common/supervised_user_constants.h"

namespace supervised_user {
namespace {

std::optional<AccountSupervisionState> GetAccountSupervisionState(
    signin::IdentityManager* identity_manager) {
  if (!identity_manager) {
    return std::nullopt;
  }
  switch (IsPrimaryAccountSubjectToParentalControls(identity_manager)) {
    case signin::Tribool::kTrue:
      return AccountSupervisionState::kSupervised;
    case signin::Tribool::kFalse:
      return AccountSupervisionState::kUnsupervised;
    case signin::Tribool::kUnknown:
      return std::nullopt;
  }
}

}  // namespace

bool RecordAccountSupervisionState(
    signin::IdentityManager* identity_manager,
    const metrics::ProfileMetricsService* profile_metrics_service) {
  ASSIGN_OR_RETURN(AccountSupervisionState state,
                   GetAccountSupervisionState(identity_manager), false);
  if (profile_metrics_service) {
    profile_metrics_service->UmaHistogramEnumeration(
        kSupervisedByAccountHistogramName, state);
  } else {
    base::UmaHistogramEnumeration(kSupervisedByAccountHistogramName, state);
  }
  return true;
}

void RecordDeviceSupervisionState(
    const DeviceParentalControls& device_parental_controls) {
  base::UmaHistogramBoolean(kSupervisedByDeviceHistogramName,
                            device_parental_controls.IsEnabled());
}

}  // namespace supervised_user
