// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/features.h"

#include "base/time/time.h"
#include "build/build_config.h"

#if BUILDFLAG(ENTERPRISE_PROXY)

namespace enterprise_net {

BASE_FEATURE(kEnableDynamicRouteFetching,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kEnterpriseProxyErrorHandling,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

// Enabled by default on Android and iOS, where user-scoped enterprise proxy
// policies have not launched yet. Disabled by default elsewhere because
// enabling it stops applying user-scoped and extension-set proxy override rules
// on existing AD- or MDM-managed devices that are not enrolled in CBCM.
BASE_FEATURE(kEnforceProxyAffiliationOnPlatformManagedDevices,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

constexpr size_t kDefaultPvdConfigMaxSizeBytes = 3 * 1024 * 1024;

const base::FeatureParam<int> kPvdConfigMaxSizeBytesParam{
    &kEnableDynamicRouteFetching, "pvd_config_max_size_bytes",
    static_cast<int>(kDefaultPvdConfigMaxSizeBytes)};

namespace {

constexpr base::TimeDelta kDefaultPvdFetchTimeout = base::Seconds(15);

constexpr base::TimeDelta kDefaultAccountManagedStatusTimeout =
    base::Seconds(10);

constexpr base::TimeDelta kDefaultAccessTokenFetchTimeout = base::Seconds(15);

}  // namespace

// Total timeout for a Provisioning Domain HTTP configuration fetch (including
// any retries).
BASE_FEATURE_PARAM(base::TimeDelta,
                   kPvdFetchTimeout,
                   &kEnableDynamicRouteFetching,
                   "pvd_fetch_timeout",
                   kDefaultPvdFetchTimeout);

// Timeout for resolving account managed status before fetching an OAuth access
// token.
BASE_FEATURE_PARAM(base::TimeDelta,
                   kAccountManagedStatusTimeout,
                   &kEnableDynamicRouteFetching,
                   "account_managed_status_timeout",
                   kDefaultAccountManagedStatusTimeout);

// Timeout for minting an OAuth access token after account managed status has
// been verified.
BASE_FEATURE_PARAM(base::TimeDelta,
                   kAccessTokenFetchTimeout,
                   &kEnableDynamicRouteFetching,
                   "access_token_fetch_timeout",
                   kDefaultAccessTokenFetchTimeout);

const base::FeatureParam<std::string> kAllowedAuthDomainsParam{
    &kEnableDynamicRouteFetching, kAllowedAuthDomainsParamName, ""};

const base::FeatureParam<int> kForcedDisguisedErrorCodeParam{
    &kEnterpriseProxyErrorHandling, kForcedDisguisedErrorCodeParamName, 0};

const base::FeatureParam<bool> kForceSignInRequiredParam{
    &kEnterpriseProxyErrorHandling, kForceSignInRequiredParamName, false};

const base::FeatureParam<bool> kEnableStaticErrorPageRedirectParam{
    &kEnterpriseProxyErrorHandling, kEnableStaticErrorPageRedirectParamName,
#if BUILDFLAG(IS_IOS)
    false
#else
    true
#endif
};

bool IsDynamicRouteFetchingEnabled() {
  return base::FeatureList::IsEnabled(kEnableDynamicRouteFetching);
}

bool IsEnterpriseProxyErrorHandlingEnabled() {
  return base::FeatureList::IsEnabled(kEnterpriseProxyErrorHandling);
}

bool IsStaticErrorPageRedirectEnabled() {
  return IsEnterpriseProxyErrorHandlingEnabled() &&
         kEnableStaticErrorPageRedirectParam.Get();
}

std::optional<int> GetForcedDisguisedErrorCode() {
  if (!IsEnterpriseProxyErrorHandlingEnabled()) {
    return std::nullopt;
  }
  int code = kForcedDisguisedErrorCodeParam.Get();
  if (code > 0) {
    return code;
  }
  return std::nullopt;
}

bool ShouldForceSignInRequired() {
  if (!IsEnterpriseProxyErrorHandlingEnabled()) {
    return false;
  }
  return kForceSignInRequiredParam.Get();
}

size_t GetPvdConfigMaxSizeBytes() {
  int size = kPvdConfigMaxSizeBytesParam.Get();
  return size > 0 ? static_cast<size_t>(size) : kDefaultPvdConfigMaxSizeBytes;
}

base::TimeDelta GetPvdFetchTimeout() {
  base::TimeDelta timeout = kPvdFetchTimeout.Get();
  return timeout.is_positive() ? timeout : kDefaultPvdFetchTimeout;
}

base::TimeDelta GetAccountManagedStatusTimeout() {
  base::TimeDelta timeout = kAccountManagedStatusTimeout.Get();
  return timeout.is_positive() ? timeout : kDefaultAccountManagedStatusTimeout;
}

base::TimeDelta GetAccessTokenFetchTimeout() {
  base::TimeDelta timeout = kAccessTokenFetchTimeout.Get();
  return timeout.is_positive() ? timeout : kDefaultAccessTokenFetchTimeout;
}

}  // namespace enterprise_net

#endif  // BUILDFLAG(ENTERPRISE_PROXY)
