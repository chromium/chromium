// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BROWSER_ACTUATOR_INTERNAL_FEATURES_H_
#define COMPONENTS_BROWSER_ACTUATOR_INTERNAL_FEATURES_H_

#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"

namespace browser_actuator {

// Timeout for a `RecordLogs` HTTP POST request.
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kFlowLoggingUploadTimeout);

// Maximum number of concurrent in-flight `RecordLogs` HTTP POST requests.
BASE_DECLARE_FEATURE_PARAM(int, kFlowLoggingMaxPendingRequests);

}  // namespace browser_actuator

#endif  // COMPONENTS_BROWSER_ACTUATOR_INTERNAL_FEATURES_H_
