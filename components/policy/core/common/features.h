// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_POLICY_CORE_COMMON_FEATURES_H_
#define COMPONENTS_POLICY_CORE_COMMON_FEATURES_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/policy/policy_export.h"

namespace policy::features {

// Enable the PolicyBlocklistThrottle optimization to hide the DEFER latency
// on WillStartRequest and WillRedirectRequest. See https://crbug.com/349964973.
// This is launched, but the feature flag will be kept in 2025 for monitoring.
POLICY_EXPORT BASE_DECLARE_FEATURE(kPolicyBlocklistProceedUntilResponse);

// Enables the fact that the ProfileSeparationDomainExceptionList retroactively
// signs out accounts that require a new profile. This is used as a kill switch.
POLICY_EXPORT BASE_DECLARE_FEATURE(
    kProfileSeparationDomainExceptionListRetroactive);

// Enables the addition of new security fields for SecOps.
POLICY_EXPORT BASE_DECLARE_FEATURE(kEnhancedSecurityEventFields);

// When enabled, `CloudPolicyClient::UploadSecurityEvent()` waits up to
// `kWaitForNetworkNameRefreshTimeout` for an in-flight `NetworkNameCache`
// refresh to finish before building the device payload. Used as a kill switch.
POLICY_EXPORT BASE_DECLARE_FEATURE(kWaitForNetworkNameRefreshOnUpload);
POLICY_EXPORT BASE_DECLARE_FEATURE_PARAM(base::TimeDelta,
                                         kWaitForNetworkNameRefreshTimeout);

// Controls if we can use the cec flag in PolicyData.
POLICY_EXPORT BASE_DECLARE_FEATURE(kUseCECFlagInPolicyData);

// Controls the maximum size of a user cloud policy cache that is read from
// disk. When enabled, the limit is `kUserPolicyCacheSizeLimitMb` MiB (20 by
// default, never less than 2). When disabled, user policy caches larger than
// 2 MiB fail to load. Machine level policy caches are read before the
// FeatureList is initialized, so they always use a 20 MiB limit.
POLICY_EXPORT BASE_DECLARE_FEATURE(kUserPolicyCacheSizeLimit);
POLICY_EXPORT extern const base::FeatureParam<int> kUserPolicyCacheSizeLimitMb;

// When enabled, user policy fetched while no policy cache is installed yet
// (e.g. the initial fetch after registration) is validated against the DM
// token and client ID of the registered `CloudPolicyClient`. Kill switch for
// crbug.com/585358690; when disabled, validation behaves as before.
POLICY_EXPORT BASE_DECLARE_FEATURE(kValidateRegistrationOnInitialPolicyFetch);

#if BUILDFLAG(IS_ANDROID)
// Enables policy initialization for signed-in users in new entry points.
POLICY_EXPORT BASE_DECLARE_FEATURE(
    kInitializePoliciesForSignedInUserInNewEntryPoints);

// When enabled, the CBCM enrollment token is read again right before the
// deferred initialization enrolls the browser.
POLICY_EXPORT BASE_DECLARE_FEATURE(
    kCbcmRefreshEnrollmentTokenBeforeDeferredInit);
#endif

// Enables a configurable delay for policy registration.
POLICY_EXPORT BASE_DECLARE_FEATURE(kCustomPolicyRegistrationDelay);
POLICY_EXPORT extern const base::FeatureParam<base::TimeDelta>
    kPolicyRegistrationDelay;

// A blocklist of policies supported on Desktop Android.
POLICY_EXPORT BASE_DECLARE_FEATURE(kDesktopAndroidPolicy);
POLICY_EXPORT extern const base::FeatureParam<std::string>
    kDesktopAndroidPolicyBlocklist;

// Used to add a captive portal check in SafeSitesNavigationThrottle.
POLICY_EXPORT BASE_DECLARE_FEATURE(kSafeSitesCaptivePortalCheck);

// Used to enable extension install policy support.
POLICY_EXPORT BASE_DECLARE_FEATURE(kEnableExtensionInstallPolicyFetching);

// When enabled, uses ManagementService to determine whether to honor sensitive
// policies. When disabled, falls back to the original ShouldHonorPolicies()
// behavior. This flag allows reverting if the new approach causes issues.
// Note: Only has an effect on Mac and Windows where ShouldHonorPolicies()
// performs platform-specific checks.
POLICY_EXPORT BASE_DECLARE_FEATURE(kUseManagementServiceForSensitivePolicies);

// Modifies behavior of policies utilizing URLBlocklistManager.
// When enabled, bypasses the wildcard "*" in the blocklist for internal
// chrome:// URLs such as chrome://ntp, chrome://bookmarks, etc.
// This feature serves as a killswitch to allow for immediate revert via Finch
// if regressions are detected.
POLICY_EXPORT BASE_DECLARE_FEATURE(
    kBypassURLBlocklistWildcardForInternalChromeUrls);

// Modifies behavior of policies utilizing URLBlocklistManager.
// When enabled, downgrades the match level to neutral if the URL is allowed by
// the wildcard '*' in the allowlist.
POLICY_EXPORT BASE_DECLARE_FEATURE(kDowngradeURLAllowlistWildcardToNeutral);

// Enables the mojo version of the page handler for chrome://policy.
POLICY_EXPORT BASE_DECLARE_FEATURE(kPolicyPageMojoMigration);

// If enabled, device signals collection disclaimer will be shown during signin
// for profiles created before the profile flow with disclaimer was released.
POLICY_EXPORT BASE_DECLARE_FEATURE(kDeviceSignalsBackfillDisclaimer);
POLICY_EXPORT extern const base::FeatureParam<bool>
    kClearDeviceSignalsPermissionOnStartup;

// When enabled, URLs in the general blocklist are still blocked in incognito
// even if they are in the incognito allowlist.
POLICY_EXPORT BASE_DECLARE_FEATURE(kURLBlocklistOverridesIncognitoAllowlist);

// Enables the export of platform policies as JSON on the chrome://policy page.
POLICY_EXPORT BASE_DECLARE_FEATURE(kExportPlatformPoliciesJson);

// When enabled, migrates user cloud management status and sign-in interception
// policy fetching from the legacy SecureConnect endpoint to Device Management
// Server.
POLICY_EXPORT BASE_DECLARE_FEATURE(kMigrateSecureConnectApiToDmServer);
POLICY_EXPORT extern const base::FeatureParam<base::TimeDelta>
    kMigrateSecureConnectApiToDmServerFetchTimeout;

// Returns true if `kMigrateSecureConnectApiToDmServer` is enabled.
POLICY_EXPORT bool IsMigrateSecureConnectApiToDmServerEnabled();

// When enabled, UserInfoFetcher will use
// CredentialsMode::kOmitBug_775438_Workaround instead of CredentialsMode::kOmit
// for user info requests.
POLICY_EXPORT BASE_DECLARE_FEATURE(kPolicyUserInfoFetcherUseOmitBugWorkaround);

// When enabled, CBCM unenrollment on HTTP 410 requires an explicit
// `DeviceManagementErrorDetail` in the response body.
POLICY_EXPORT BASE_DECLARE_FEATURE(kCbcmRequireErrorDetailForUnenrollment);

// When enabled, a secure remote command whose signature does not match the
// policy key does not make the client send an ignored result with command id
// -1 and fetch remote commands again right away. Instead, a policy refresh is
// requested when the client starts waiting for a change of the rejected policy
// key, and remote commands are fetched again once the policy key changes.
// Enabled by default; kept as a kill switch. When disabled, the client behaves
// as before.
// TODO(crbug.com/591898752): Remove once this has been enabled on Stable for a
// milestone without issues.
POLICY_EXPORT BASE_DECLARE_FEATURE(kRemoteCommandsRetryOnPolicyKeyChange);

// When enabled, `CloudPolicyCore::RefreshPolicy()` routes immediate refreshes
// through `CloudPolicyRefreshScheduler::RefreshNow()` when a scheduler is
// running so scheduled startup refreshes are deduplicated and refresh timers
// are updated. Enabled by default except on ChromeOS, where device and user
// policy refresh flows are scoped out of the initial rollout.
// TODO(crbug.com/429640825): Roll out on ChromeOS or remove this kill switch
// once enabled on Stable for a milestone without issues.
POLICY_EXPORT BASE_DECLARE_FEATURE(kCentralizeCloudPolicyRefreshes);

// When enabled, serializes scoped DMServer requests per browser or profile
// scope in `DeviceManagementService` using a priority queue with a bounded slot
// lease.
// TODO(crbug.com/590865466): Remove once launched and verified on Stable.
POLICY_EXPORT BASE_DECLARE_FEATURE(kQueueContendingDMServerRequests);
POLICY_EXPORT extern const base::FeatureParam<base::TimeDelta>
    kDMServerRequestQueueSlotTimeout;

// When enabled, reporting jobs accept their expected response MIME types
// ("application/json" for ReportingJobConfigurationBase and
// "application/x-protobuf" for RealtimeReportingJobConfiguration) when fetched
// via a proxy without triggering a proxy-bypass retry. Serves as a kill switch.
POLICY_EXPORT BASE_DECLARE_FEATURE(kReportingAcceptExpectedMimeTypeFromProxy);

}  // namespace policy::features

#endif  // COMPONENTS_POLICY_CORE_COMMON_FEATURES_H_
