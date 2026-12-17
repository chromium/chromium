// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/webapk/webapk_features.h"

#include "base/metrics/field_trial_params.h"

BASE_FEATURE(kWebApkShellUpdate, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<int> kWebApkTargetShellVersion{
    &kWebApkShellUpdate, "version", REQUEST_UPDATE_FOR_SHELL_APK_VERSION_VALUE};

BASE_FEATURE(kWebApkMinShellVersion, base::FEATURE_ENABLED_BY_DEFAULT);

// WebAPKs with a lower shell APK version are not launched, and a deprecation
// warning is shown instead.
BASE_FEATURE_PARAM(int,
                   kWebApkMinShellApkVersionValue,
                   &kWebApkMinShellVersion,
                   "version",
                   146);

BASE_FEATURE(kShareTargetWaitForServiceWorker,
             base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<base::TimeDelta>
    kShareTargetWaitForServiceWorkerTimeout{&kShareTargetWaitForServiceWorker,
                                            "timeout", base::Seconds(5)};

const base::FeatureParam<base::TimeDelta>
    kShareTargetWaitForServiceWorkerMaxWait{&kShareTargetWaitForServiceWorker,
                                            "max_wait", base::Minutes(10)};
