// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BROWSER_ACTUATOR_PUBLIC_FEATURES_H_
#define COMPONENTS_BROWSER_ACTUATOR_PUBLIC_FEATURES_H_

#include <string>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "build/build_config.h"

class GURL;

namespace browser_actuator {

BASE_DECLARE_FEATURE(kBrowserActuator);
BASE_DECLARE_FEATURE(kBrowserActuatorInternals);
#if BUILDFLAG(IS_MAC)
BASE_DECLARE_FEATURE(kBrowserActuatorColocationProof);
BASE_DECLARE_FEATURE(kBrowserActuatorProfileRegistry);
BASE_DECLARE_FEATURE(kBrowserActuatorLocalActuationService);
#endif  // BUILDFLAG(IS_MAC)
BASE_DECLARE_FEATURE(kEnableBrowserActuatorForGlicExperimentalTriggering);

// Enables Chrome-initiated task ingress sessions.
BASE_DECLARE_FEATURE(kBrowserActuatorTaskIngress);

// Enables custom debug task ingress sessions for developer testing.
BASE_DECLARE_FEATURE(kBrowserActuatorTaskIngressDebug);

// Enables recording and uploading actuation flow logs.
BASE_DECLARE_FEATURE(kBrowserActuatorFlowLogging);
// The OAuth2 scope used by the Browser Actuator for authentication with
// Google APIs. This is configurable via Finch to support testing.
extern const base::FeatureParam<std::string> kBrowserActuatorOAuth2ScopeParam;

// Endpoints of the Browser Actuator backend API, configurable via Finch
// (`BrowserActuatorEndpointUrl` and the per-method path params) to support
// testing.

// Returns the full endpoint URL for `sendSessionMessage`.
GURL GetSendSessionMessageEndpoint();

// Returns the full endpoint URL for `watchSessions`.
GURL GetWatchSessionsEndPoint();

// Returns the full endpoint URL for `recordLogs`.
GURL GetRecordLogsEndpoint();

}  // namespace browser_actuator

#endif  // COMPONENTS_BROWSER_ACTUATOR_PUBLIC_FEATURES_H_
