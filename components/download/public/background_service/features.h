// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DOWNLOAD_PUBLIC_BACKGROUND_SERVICE_FEATURES_H_
#define COMPONENTS_DOWNLOAD_PUBLIC_BACKGROUND_SERVICE_FEATURES_H_

#include "base/component_export.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"

namespace download {

// Used to set configuration of download service through Finch. This is not used
// to turn on/off the feature.
COMPONENT_EXPORT(COMPONENTS_DOWNLOAD_PUBLIC_BACKGROUND_SERVICE)
BASE_DECLARE_FEATURE(kDownloadServiceFeature);

// Used as a kill switch for CORS enforcement in Background Fetch jobs.
COMPONENT_EXPORT(COMPONENTS_DOWNLOAD_PUBLIC_BACKGROUND_SERVICE)
BASE_DECLARE_FEATURE(kBackgroundFetchCorsEnforcement);

// Postpones starting opted-in high-priority downloads (such as prediction
// models) while a page navigation is in progress.
COMPONENT_EXPORT(COMPONENTS_DOWNLOAD_PUBLIC_BACKGROUND_SERVICE)
BASE_DECLARE_FEATURE(kPausePredictionModelDownloadsDuringNavigation);

// Settle delay after active navigations finish before starting downloads
// postponed by `kPausePredictionModelDownloadsDuringNavigation`.
COMPONENT_EXPORT(COMPONENTS_DOWNLOAD_PUBLIC_BACKGROUND_SERVICE)
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kNavigationPostponeResumeDelay);

// Maximum duration from `Entry::create_time` (including initial service startup
// delay such as `network_startup_delay`) that an individual download may be
// postponed by `kPausePredictionModelDownloadsDuringNavigation` during
// continuous browsing.
COMPONENT_EXPORT(COMPONENTS_DOWNLOAD_PUBLIC_BACKGROUND_SERVICE)
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kMaxNavigationPostponeDelay);

}  // namespace download

#endif  // COMPONENTS_DOWNLOAD_PUBLIC_BACKGROUND_SERVICE_FEATURES_H_
