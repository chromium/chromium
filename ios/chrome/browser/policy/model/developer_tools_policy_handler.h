// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_POLICY_MODEL_DEVELOPER_TOOLS_POLICY_HANDLER_H_
#define IOS_CHROME_BROWSER_POLICY_MODEL_DEVELOPER_TOOLS_POLICY_HANDLER_H_

#include "components/policy/core/browser/configuration_policy_handler.h"

class PrefValueMap;

namespace policy {
class PolicyMap;
}  // namespace policy

// Policy handler for the `DeveloperToolsAvailability` policy on iOS.
// When set to `DeveloperToolsDisallowed` (2), forces
// `prefs::kWebInspectorEnabled` to `false` in the managed pref store. For `0`
// and `1` (or unset), leaves `prefs::kWebInspectorEnabled` under user control.
class DeveloperToolsPolicyHandler : public policy::IntRangePolicyHandlerBase {
 public:
  DeveloperToolsPolicyHandler();
  DeveloperToolsPolicyHandler(const DeveloperToolsPolicyHandler&) = delete;
  DeveloperToolsPolicyHandler& operator=(const DeveloperToolsPolicyHandler&) =
      delete;
  ~DeveloperToolsPolicyHandler() override;

  // policy::IntRangePolicyHandlerBase:
  void ApplyPolicySettings(const policy::PolicyMap& policies,
                           PrefValueMap* prefs) override;
};

#endif  // IOS_CHROME_BROWSER_POLICY_MODEL_DEVELOPER_TOOLS_POLICY_HANDLER_H_
