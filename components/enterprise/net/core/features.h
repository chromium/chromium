// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_NET_CORE_FEATURES_H_
#define COMPONENTS_ENTERPRISE_NET_CORE_FEATURES_H_

#include <cstddef>

#include "components/enterprise/buildflags/buildflags.h"

#if BUILDFLAG(ENTERPRISE_PROXY)

#include <optional>
#include <string>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"

namespace enterprise_net {

// Feature flag controlling dynamic route fetching.
BASE_DECLARE_FEATURE(kEnableDynamicRouteFetching);

// Feature flag controlling enterprise proxy error handling.
BASE_DECLARE_FEATURE(kEnterpriseProxyErrorHandling);

// Feature flag controlling whether trusted OS/platform management (e.g. AD, MDM
// or EMM) counts as device management for the user affiliation check of
// user-scoped ProxyOverrideRules and ProxyProvisioningDomains policies and of
// extension-set proxy override rules. When disabled, only CBCM device
// affiliation IDs mark the device as managed.
BASE_DECLARE_FEATURE(kEnforceProxyAffiliationOnPlatformManagedDevices);

// Feature param for the maximum size limit (in bytes) for Provisioning Domain
// configuration downloads. Defaults to 3 MiB.
extern const base::FeatureParam<int> kPvdConfigMaxSizeBytesParam;

BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kPvdFetchTimeout);

BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kAccountManagedStatusTimeout);

BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kAccessTokenFetchTimeout);

inline constexpr char kAllowedAuthDomainsParamName[] = "allowed_auth_domains";

// Feature param to expand the list of allowed domains for PvD and proxies for
// all OAuth token scopes. Expects a comma-separated list of domain patterns
// (e.g. "https://*.example.com,*.custom.org"). Only applied on local/unknown,
// canary, and dev channels (ignored on Beta and Stable).
extern const base::FeatureParam<std::string> kAllowedAuthDomainsParam;

inline constexpr char kForcedDisguisedErrorCodeParamName[] =
    "forced_disguised_error_code";

// Feature param to force a specific disguised HTTP error code (e.g. 403, 500,
// 502, 503, 504). Defaults to 0 (disabled).
extern const base::FeatureParam<int> kForcedDisguisedErrorCodeParam;

inline constexpr char kForceSignInRequiredParamName[] =
    "force_sign_in_required";

// Feature param to force a sign-in required error. Defaults to false.
extern const base::FeatureParam<bool> kForceSignInRequiredParam;

inline constexpr char kEnableStaticErrorPageRedirectParamName[] =
    "enable_static_error_page_redirect";

// Feature param controlling whether primary main-frame navigations redirect to
// static HTTPS partner error pages advertised via `url=` on disguised 407
// challenges. Defaults to true on non-iOS platforms (acting as an independent
// Finch kill-switch without disabling built-in Secure Gateway error pages) and
// false on iOS until iOS tab-helper redirection lands.
extern const base::FeatureParam<bool> kEnableStaticErrorPageRedirectParam;

// Return true if dynamic route fetching is enabled.
bool IsDynamicRouteFetchingEnabled();

// Return true if enterprise proxy error handling is enabled.
bool IsEnterpriseProxyErrorHandlingEnabled();

// Returns true if enterprise proxy error handling and static `url=` error page
// redirection are both enabled.
bool IsStaticErrorPageRedirectEnabled();

// Returns the forced disguised error code if configured (> 0) and error
// handling is enabled, or std::nullopt.
std::optional<int> GetForcedDisguisedErrorCode();

// Returns true if enterprise proxy error handling is enabled and forcing
// sign-in required is enabled.
bool ShouldForceSignInRequired();

// Returns the maximum allowed size in bytes for Provisioning Domain
// configuration downloads.
size_t GetPvdConfigMaxSizeBytes();

// Returns the total timeout duration for a Provisioning Domain configuration
// HTTP fetch (including any retries).
base::TimeDelta GetPvdFetchTimeout();

// Returns the timeout duration for resolving account managed status before
// fetching an OAuth access token.
base::TimeDelta GetAccountManagedStatusTimeout();

// Returns the timeout duration for minting an OAuth access token after account
// managed status has been verified.
base::TimeDelta GetAccessTokenFetchTimeout();

}  // namespace enterprise_net

#endif  // BUILDFLAG(ENTERPRISE_PROXY)

#endif  // COMPONENTS_ENTERPRISE_NET_CORE_FEATURES_H_
