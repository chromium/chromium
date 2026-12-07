// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_ISOLATED_MODE_ISOLATED_MODE_FEATURES_H_
#define COMPONENTS_ENTERPRISE_ISOLATED_MODE_ISOLATED_MODE_FEATURES_H_

#include "base/feature_list.h"

namespace enterprise_isolated_mode {

// Enables Enterprise Isolated Mode.
BASE_DECLARE_FEATURE(kEnableEnterpriseIsolatedMode);

// Enables Milestone 2 of Enterprise Isolated Mode.
BASE_DECLARE_FEATURE(kEnterpriseIsolatedModeMilestone2);

// Kill switch for extension telemetry reporting from Enterprise Isolated Mode
// profiles. Enabled by default; it has no effect outside Isolated Mode.
BASE_DECLARE_FEATURE(kEnterpriseIsolatedModeExtensionTelemetry);

// Returns whether CAA is enabled in Isolated Mode.
bool IsCaaEnabledInIsolatedMode();

// Returns whether extension telemetry reporting is enabled in Isolated Mode,
// i.e. whether Isolated Mode profiles collect and upload their own extension
// telemetry. It follows `kEnterpriseIsolatedModeExtensionTelemetry`.
bool IsExtensionTelemetryEnabledInIsolatedMode();

// Returns whether reporting event uploads from Isolated Mode profiles are
// marked with the `chrome::cros::reporting::proto::Profile::ISOLATED` profile
// type, so that they can be told apart from the ones of regular profiles. It
// follows `kEnterpriseIsolatedModeMilestone2`.
bool IsProfileTypeReportingEnabledInIsolatedMode();

namespace switches {
inline constexpr char kForceEnterpriseIsolatedModeReplacesIncognito[] =
    "force-enterprise-isolated-mode";
}  // namespace switches

}  // namespace enterprise_isolated_mode

#endif  // COMPONENTS_ENTERPRISE_ISOLATED_MODE_ISOLATED_MODE_FEATURES_H_
