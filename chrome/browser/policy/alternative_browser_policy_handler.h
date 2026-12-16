// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_POLICY_ALTERNATIVE_BROWSER_POLICY_HANDLER_H_
#define CHROME_BROWSER_POLICY_ALTERNATIVE_BROWSER_POLICY_HANDLER_H_

#include "base/feature_list.h"
#include "components/policy/core/browser/configuration_policy_handler.h"

namespace policy {

class PolicyErrorMap;
class PolicyMap;

// Restricts unaffiliated user cloud-sourced `AlternativeBrowserPath`,
// `AlternativeBrowserParameters`, `BrowserSwitcherChromePath`, and
// `BrowserSwitcherChromeParameters` policies to safe preset values and flags.
BASE_DECLARE_FEATURE(kRestrictLbsCloudPolicies);

// Restricts unaffiliated user cloud-sourced `AlternativeBrowserPath` and
// `BrowserSwitcherChromePath` policies to allowlisted values.
class AlternativeBrowserPathPolicyHandler : public SimplePolicyHandler {
 public:
  AlternativeBrowserPathPolicyHandler(const char* policy_name,
                                      const char* pref_path);
  AlternativeBrowserPathPolicyHandler(
      const AlternativeBrowserPathPolicyHandler&) = delete;
  AlternativeBrowserPathPolicyHandler& operator=(
      const AlternativeBrowserPathPolicyHandler&) = delete;
  ~AlternativeBrowserPathPolicyHandler() override;

  // ConfigurationPolicyHandler:
  bool CheckPolicySettings(const PolicyMap& policies,
                           PolicyErrorMap* errors) override;
};

// Restricts unaffiliated user cloud-sourced `AlternativeBrowserParameters` and
// `BrowserSwitcherChromeParameters` policies to allowlisted flags.
class AlternativeBrowserParametersPolicyHandler : public SimplePolicyHandler {
 public:
  AlternativeBrowserParametersPolicyHandler(const char* policy_name,
                                            const char* pref_path);
  AlternativeBrowserParametersPolicyHandler(
      const AlternativeBrowserParametersPolicyHandler&) = delete;
  AlternativeBrowserParametersPolicyHandler& operator=(
      const AlternativeBrowserParametersPolicyHandler&) = delete;
  ~AlternativeBrowserParametersPolicyHandler() override;

  // ConfigurationPolicyHandler:
  bool CheckPolicySettings(const PolicyMap& policies,
                           PolicyErrorMap* errors) override;
};

}  // namespace policy

#endif  // CHROME_BROWSER_POLICY_ALTERNATIVE_BROWSER_POLICY_HANDLER_H_
