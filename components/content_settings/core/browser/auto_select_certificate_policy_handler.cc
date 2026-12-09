// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/content_settings/core/browser/auto_select_certificate_policy_handler.h"

#include <optional>
#include <utility>

#include "base/json/json_reader.h"
#include "base/values.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/schema.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_value_map.h"

namespace content_settings {

AutoSelectCertificatePolicyHandler::AutoSelectCertificatePolicyHandler(
    const policy::Schema& chrome_schema)
    : policy::SimpleJsonStringSchemaValidatingPolicyHandler(
          policy::key::kAutoSelectCertificateForUrls,
          prefs::kManagedAutoSelectCertificateForUrls,
          chrome_schema.GetValidationSchema(),
          policy::SimpleSchemaValidatingPolicyHandler::RECOMMENDED_ALLOWED,
          policy::SimpleSchemaValidatingPolicyHandler::MANDATORY_ALLOWED) {}

AutoSelectCertificatePolicyHandler::~AutoSelectCertificatePolicyHandler() =
    default;

void AutoSelectCertificatePolicyHandler::ApplyPolicySettings(
    const policy::PolicyMap& policies,
    PrefValueMap* prefs) {
  const base::Value* value =
      policies.GetValue(policy_name(), base::Value::Type::LIST);
  if (!value) {
    return;
  }

  base::ListValue parsed_rules;
  for (const base::Value& entry : value->GetList()) {
    if (!entry.is_string()) {
      continue;
    }
    std::optional<base::DictValue> parsed = base::JSONReader::ReadDict(
        entry.GetString(), base::JSON_ALLOW_TRAILING_COMMAS);
    if (!parsed) {
      continue;
    }
    parsed_rules.Append(std::move(*parsed));
  }
  prefs->SetValue(prefs::kManagedAutoSelectCertificateForUrls,
                  base::Value(std::move(parsed_rules)));
}

}  // namespace content_settings
