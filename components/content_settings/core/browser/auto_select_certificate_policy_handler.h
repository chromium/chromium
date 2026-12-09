// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CONTENT_SETTINGS_CORE_BROWSER_AUTO_SELECT_CERTIFICATE_POLICY_HANDLER_H_
#define COMPONENTS_CONTENT_SETTINGS_CORE_BROWSER_AUTO_SELECT_CERTIFICATE_POLICY_HANDLER_H_

#include "components/policy/core/browser/configuration_policy_handler.h"

class PrefValueMap;

namespace policy {
class Schema;
}  // namespace policy

namespace content_settings {

// Policy handler for `AutoSelectCertificateForUrls` (and
// `DeviceLoginScreenAutoSelectCertificateForUrls`, which is mapped onto it by
// `LoginProfilePolicyProvider`). Inherits JSON-string schema validation and
// error reporting from `SimpleJsonStringSchemaValidatingPolicyHandler`, and
// parses each valid JSON object rule into a structured `base::DictValue` before
// writing `prefs::kManagedAutoSelectCertificateForUrls`.
class AutoSelectCertificatePolicyHandler
    : public policy::SimpleJsonStringSchemaValidatingPolicyHandler {
 public:
  explicit AutoSelectCertificatePolicyHandler(
      const policy::Schema& chrome_schema);

  AutoSelectCertificatePolicyHandler(
      const AutoSelectCertificatePolicyHandler&) = delete;
  AutoSelectCertificatePolicyHandler& operator=(
      const AutoSelectCertificatePolicyHandler&) = delete;

  ~AutoSelectCertificatePolicyHandler() override;

  // policy::ConfigurationPolicyHandler:
  void ApplyPolicySettings(const policy::PolicyMap& policies,
                           PrefValueMap* prefs) override;
};

}  // namespace content_settings

#endif  // COMPONENTS_CONTENT_SETTINGS_CORE_BROWSER_AUTO_SELECT_CERTIFICATE_POLICY_HANDLER_H_
