// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/features.h"

#include "base/feature.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"
#include "extensions/buildflags/buildflags.h"

namespace policy::features {

BASE_FEATURE(kPolicyBlocklistProceedUntilResponse,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kProfileSeparationDomainExceptionListRetroactive,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kEnhancedSecurityEventFields,
#if BUILDFLAG(IS_IOS) || BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kWaitForNetworkNameRefreshOnUpload,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kWaitForNetworkNameRefreshTimeout,
                   &kWaitForNetworkNameRefreshOnUpload,
                   base::Seconds(2));

BASE_FEATURE(kUseCECFlagInPolicyData, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kUserPolicyCacheSizeLimit, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<int> kUserPolicyCacheSizeLimitMb{
    &kUserPolicyCacheSizeLimit, "size_limit_mb", 20};

BASE_FEATURE(kValidateRegistrationOnInitialPolicyFetch,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kInitializePoliciesForSignedInUserInNewEntryPoints,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCbcmRefreshEnrollmentTokenBeforeDeferredInit,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

// Enables a configurable delay for policy registration.
BASE_FEATURE(kCustomPolicyRegistrationDelay, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<base::TimeDelta> kPolicyRegistrationDelay{
    &kCustomPolicyRegistrationDelay, "PolicyRegistrationDelay", base::Hours(6)};

// Used to add a captive portal check in SafeSitesNavigationThrottle.
BASE_FEATURE(kSafeSitesCaptivePortalCheck, base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_DESKTOP_ANDROID)
// A blocklist of policies to be blocked/ignored on Desktop Android.
BASE_FEATURE(kDesktopAndroidPolicy, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kDesktopAndroidPolicyBlocklist{
    &kDesktopAndroidPolicy, "blocklist", ""};
#endif  // BUILDFLAG(IS_DESKTOP_ANDROID)

// Used to enable extension install policy support.
BASE_FEATURE(kEnableExtensionInstallPolicyFetching,
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// When enabled, uses ManagementService to determine whether to honor sensitive
// policies. When disabled, falls back to the original ShouldHonorPolicies()
// behavior.
BASE_FEATURE(kUseManagementServiceForSensitivePolicies,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Modifies behavior of policies utilizing URLBlocklistManager.
// When enabled, bypasses the wildcard "*" in the blocklist for internal
// chrome:// URLs such as chrome://ntp, chrome://bookmarks, etc.
BASE_FEATURE(kBypassURLBlocklistWildcardForInternalChromeUrls,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Modifies behavior of policies utilizing URLBlocklistManager.
// When enabled, downgrades the match level to neutral if the URL is allowed by
// the wildcard '*' in the allowlist.
BASE_FEATURE(kDowngradeURLAllowlistWildcardToNeutral,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPolicyPageMojoMigration, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDeviceSignalsBackfillDisclaimer,
             base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<bool> kClearDeviceSignalsPermissionOnStartup{
    &kDeviceSignalsBackfillDisclaimer,
    "clear_device_signals_permission_on_startup", false};

BASE_FEATURE(kURLBlocklistOverridesIncognitoAllowlist,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExportPlatformPoliciesJson, base::FEATURE_DISABLED_BY_DEFAULT);

// When enabled, migrates user cloud management status and sign-in interception
// policy fetching from the legacy SecureConnect endpoint to Device Management
// Server.
BASE_FEATURE(kMigrateSecureConnectApiToDmServer,
             base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<base::TimeDelta>
    kMigrateSecureConnectApiToDmServerFetchTimeout{
        &kMigrateSecureConnectApiToDmServer, "fetch_timeout",
        base::Seconds(10)};

bool IsMigrateSecureConnectApiToDmServerEnabled() {
  return base::FeatureList::IsEnabled(kMigrateSecureConnectApiToDmServer);
}

BASE_FEATURE(kPolicyUserInfoFetcherUseOmitBugWorkaround,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kCbcmRequireErrorDetailForUnenrollment,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kRemoteCommandsRetryOnPolicyKeyChange,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCentralizeCloudPolicyRefreshes,
#if BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kQueueContendingDMServerRequests,
             base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<base::TimeDelta> kDMServerRequestQueueSlotTimeout{
    &kQueueContendingDMServerRequests, "slot_timeout", base::Seconds(15)};

BASE_FEATURE(kReportingAcceptExpectedMimeTypeFromProxy,
             base::FEATURE_ENABLED_BY_DEFAULT);
}  // namespace policy::features
