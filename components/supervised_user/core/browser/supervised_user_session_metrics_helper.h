// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SUPERVISED_USER_CORE_BROWSER_SUPERVISED_USER_SESSION_METRICS_HELPER_H_
#define COMPONENTS_SUPERVISED_USER_CORE_BROWSER_SUPERVISED_USER_SESSION_METRICS_HELPER_H_

namespace metrics {
class ProfileMetricsService;
}  // namespace metrics

namespace signin {
class IdentityManager;
}  // namespace signin

namespace supervised_user {

class DeviceParentalControls;

// Evaluates `identity_manager` for an open regular profile and emits
// `SupervisedUsers.SupervisedByAccount{Profile}` via `profile_metrics_service`
// when non-null, or directly to the unsuffixed base histogram otherwise (for
// example on ChromeOS). Returns true if a sample was emitted, or false when
// `identity_manager` is null or parental supervision capabilities are not yet
// known.
bool RecordAccountSupervisionState(
    signin::IdentityManager* identity_manager,
    const metrics::ProfileMetricsService* profile_metrics_service);

// Emits the client-global device parental controls state to
// `SupervisedUsers.SupervisedByDevice`.
void RecordDeviceSupervisionState(
    const DeviceParentalControls& device_parental_controls);

}  // namespace supervised_user

#endif  // COMPONENTS_SUPERVISED_USER_CORE_BROWSER_SUPERVISED_USER_SESSION_METRICS_HELPER_H_
