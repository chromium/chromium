// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/public/background_service/features.h"

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"

namespace download {

BASE_FEATURE(kDownloadServiceFeature,
             "DownloadService",
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kBackgroundFetchCorsEnforcement, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPausePredictionModelDownloadsDuringNavigation,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kNavigationPostponeResumeDelay,
                   &kPausePredictionModelDownloadsDuringNavigation,
                   base::Milliseconds(500));

BASE_FEATURE_PARAM(base::TimeDelta,
                   kMaxNavigationPostponeDelay,
                   &kPausePredictionModelDownloadsDuringNavigation,
                   base::Seconds(6));

}  // namespace download
