// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_actuator/internal/features.h"

#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "components/browser_actuator/public/features.h"

namespace browser_actuator {

BASE_FEATURE_PARAM(base::TimeDelta,
                   kFlowLoggingUploadTimeout,
                   &kBrowserActuatorFlowLogging,
                   base::Seconds(30));

BASE_FEATURE_PARAM(int,
                   kFlowLoggingMaxPendingRequests,
                   &kBrowserActuatorFlowLogging,
                   8);

}  // namespace browser_actuator
