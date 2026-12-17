// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_PERMISSIONS_AUTOFILL_POLICY_HANDLER_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_PERMISSIONS_AUTOFILL_POLICY_HANDLER_H_

#include "build/build_config.h"
#include "components/policy/core/browser/configuration_policy_handler.h"

namespace autofill {

#if !BUILDFLAG(IS_IOS)
// ConfigurationPolicyHandler for the AutofillEnabled policy. The policy is not
// supported on iOS.
class AutofillPolicyHandler : public policy::TypeCheckingPolicyHandler {
 public:
  AutofillPolicyHandler();

  AutofillPolicyHandler(const AutofillPolicyHandler&) = delete;
  AutofillPolicyHandler& operator=(const AutofillPolicyHandler&) = delete;

  ~AutofillPolicyHandler() override;

  // ConfigurationPolicyHandler methods:
  void ApplyPolicySettings(const policy::PolicyMap& policies,
                           PrefValueMap* prefs) override;
};
#endif  // !BUILDFLAG(IS_IOS)

// ConfigurationPolicyHandler to reconcile AutofillAddressEnabled and
// AutofillCreditCardEnabled boolean policies with unified AutofillSettings
// dictionary list rules. If legacy booleans are disabled, global wildcard block
// rules ('*') are merged into autofill::prefs::kAutofillTypesBlocked.
class AutofillSettingsPolicyHandler
    : public policy::SimpleSchemaValidatingPolicyHandler {
 public:
  explicit AutofillSettingsPolicyHandler(policy::Schema schema);
  AutofillSettingsPolicyHandler(const AutofillSettingsPolicyHandler&) = delete;
  AutofillSettingsPolicyHandler& operator=(
      const AutofillSettingsPolicyHandler&) = delete;
  ~AutofillSettingsPolicyHandler() override;

  // ConfigurationPolicyHandler:
  bool CheckPolicySettings(const policy::PolicyMap& policies,
                           policy::PolicyErrorMap* errors) override;
  void ApplyPolicySettings(const policy::PolicyMap& policies,
                           PrefValueMap* prefs) override;
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_PERMISSIONS_AUTOFILL_POLICY_HANDLER_H_
