// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webapps/browser/features.h"

#include "base/feature_list.h"
#include "build/android_buildflags.h"

namespace webapps {
namespace features {

#if BUILDFLAG(IS_ANDROID)
// Enables WebAPK Install Failure Notification.
BASE_FEATURE(kWebApkInstallFailureNotification,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAndroidAutoMintedTWA, base::FEATURE_DISABLED_BY_DEFAULT);

// If enabled, the install/create shortcut disambiguation dialog is
// always shown if both options are allowed for the site. In certain
// cases in the past, the "Install or Create Shortcut" flow would
// directly trigger the install dialog, but it no longer does so.
BASE_FEATURE(kAlwaysShowInstallDisambiguationDialog,
             base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, Android will install any eligible page as a DIY WebAPK
// instead of downgrading to a shortcut.
BASE_FEATURE(kAndroidInstallAnyPageAsDiyAppStopgap,
#if BUILDFLAG(IS_DESKTOP_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);
#endif  // BUILDFLAG(IS_ANDROID)

// If enabled, InstallableIconFetcher attempts to fetch <origin>/favicon.ico as
// a fallback when all candidate icons are rejected.
BASE_FEATURE(kInstallableRootFaviconFallback, base::FEATURE_ENABLED_BY_DEFAULT);

// Do not remove this feature flag, since it serves as a kill-switch for the ML
// promotion model. Kill switches are required for all ML model-backed features.
BASE_FEATURE(kWebAppsEnableMLModelForPromotion,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)
extern const base::FeatureParam<double> kWebAppsMLGuardrailResultReportProb(
    &kWebAppsEnableMLModelForPromotion,
    "guardrail_report_prob",
    0);
extern const base::FeatureParam<double> kWebAppsMLModelUserDeclineReportProb(
    &kWebAppsEnableMLModelForPromotion,
    "model_and_user_decline_report_prob",
    0);
extern const base::FeatureParam<int> kMaxDaysForMLPromotionGuardrailStorage(
    &kWebAppsEnableMLModelForPromotion,
    "max_days_to_store_guardrails",
    kTotalDaysToStoreMLGuardrails);

// Checking if a web app is installed in Chrome Android ultimately leads to a
// long, UI-thread Binder call. Enabling this flag makes the web app
// installation check on Clank async.
BASE_FEATURE(kCheckWebAppExistenceAsync, base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for granting transient user activation on focus-existing launch.
BASE_FEATURE(kWebAppLaunchHandlerUserActivation,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Kill switch for enforcing persistent navigation policy on shared WebContents
// managed by WebAppCommandManager.
BASE_FEATURE(kWebAppSharedWebContentsNavigationThrottle,
             base::FEATURE_ENABLED_BY_DEFAULT);

}  // namespace features
}  // namespace webapps
