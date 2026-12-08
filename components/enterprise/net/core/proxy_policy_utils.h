// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_NET_CORE_PROXY_POLICY_UTILS_H_
#define COMPONENTS_ENTERPRISE_NET_CORE_PROXY_POLICY_UTILS_H_

#include <string>

#include "build/build_config.h"

namespace policy {
class PolicyErrorMap;
class PolicyMap;
}  // namespace policy

namespace enterprise_net {

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
// Returns true if the device has trusted OS/platform management (such as
// EMM/MDM or Active Directory), independent of feature flags or CBCM
// enrollment.
bool IsDevicePlatformManaged();

// Represents how the device/browser is managed for enterprise proxy affiliation
// enforcement.
enum class DeviceManagementType {
  kNone,
  kCbcm,
  kPlatform,
  kCbcmAndPlatform,
  // Trusted OS/platform management (e.g. EMM/MDM/AD) is detected, but
  // `kEnforceProxyAffiliationOnPlatformManagedDevices` is disabled so it does
  // not enforce affiliation.
  kPlatformNotEnforced,
};

// Returns how the device/browser is managed for enterprise proxy affiliation
// enforcement.
DeviceManagementType GetDeviceManagementType(const policy::PolicyMap& policies);

// Returns true if the browser/device is managed (either via CBCM device
// affiliation IDs or trusted OS/platform management such as EMM/MDM/AD).
// Trusted OS/platform management only counts when the
// `kEnforceProxyAffiliationOnPlatformManagedDevices` feature is enabled.
bool IsDeviceManaged(const policy::PolicyMap& policies);

// Effective state of the EnableProxyOverrideRulesForAllUsers policy.
enum class EnableProxyOverrideRulesForAllUsersState {
  kNotSet,
  kDisabled,
  kEnabled,
  // Set at an invalid scope or level (must be machine-scoped and mandatory) or
  // with a non-integer or out-of-range value outside [0, 1].
  kIgnored,
};

// Returns the effective state of the EnableProxyOverrideRulesForAllUsers
// policy in `policies`.
EnableProxyOverrideRulesForAllUsersState
GetEnableProxyOverrideRulesForAllUsersState(const policy::PolicyMap& policies);

// Returns true if the machine-scoped, mandatory
// EnableProxyOverrideRulesForAllUsers policy is enabled (set to 1).
bool IsUnaffiliatedUserProxyPolicyAllowed(const policy::PolicyMap& policies);

// Validates that if the policy named `policy_name` is set at user scope on a
// managed browser, the user must be affiliated unless
// EnableProxyOverrideRulesForAllUsers is enabled.
// Also validates the value range of EnableProxyOverrideRulesForAllUsers.
// If validation fails and `errors` is non-null, adds the appropriate error
// to `errors`.
bool CheckUserAffiliatedProxyPolicy(const policy::PolicyMap& policies,
                                    const std::string& policy_name,
                                    policy::PolicyErrorMap* errors);
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

}  // namespace enterprise_net

#endif  // COMPONENTS_ENTERPRISE_NET_CORE_PROXY_POLICY_UTILS_H_
