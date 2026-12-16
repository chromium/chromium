// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/policy_utils.h"

#include <string>
#include <utility>
#include <vector>

#include "base/notreached.h"
#include "build/build_config.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/policy/core/common/policy_service.h"
#include "components/policy/core/common/schema.h"
#include "components/policy/policy_constants.h"
#include "components/policy/resources/webui/mojom/policy.mojom.h"
#include "components/prefs/pref_service.h"

namespace policy::utils {

namespace {

policy::mojom::PolicyValueType ToMojoPolicyValueType(
    base::Value::Type type,
    std::string_view policy_name) {
  switch (type) {
    case base::Value::Type::BOOLEAN:
      return policy::mojom::PolicyValueType::kBoolean;
    case base::Value::Type::DICT:
      return policy::mojom::PolicyValueType::kDictionary;
    case base::Value::Type::INTEGER:
      return policy::mojom::PolicyValueType::kInteger;
    case base::Value::Type::DOUBLE:
      return policy::mojom::PolicyValueType::kNumber;
    case base::Value::Type::LIST:
      return policy::mojom::PolicyValueType::kList;
    case base::Value::Type::STRING:
      return policy::mojom::PolicyValueType::kString;
    case base::Value::Type::NONE:
    case base::Value::Type::BINARY:
      break;
  }
  NOTREACHED() << "Unrecognized policy type " << static_cast<int>(type) << " ("
               << policy_name << ")";
}

}  // namespace

bool IsPolicyTestingEnabled(PrefService* pref_service,
                            version_info::Channel channel) {
  if (pref_service &&
      !pref_service->GetBoolean(policy_prefs::kPolicyTestPageEnabled)) {
    return false;
  }

  if (channel == version_info::Channel::CANARY ||
      channel == version_info::Channel::DEV ||
      channel == version_info::Channel::DEFAULT) {
    return true;
  }

// Enable on iOS Beta because Canary and Dev are not easily accessible.
#if BUILDFLAG(IS_IOS)
  if (channel == version_info::Channel::BETA) {
    return true;
  }
#endif

  return false;
}

bool IsPolicyTestPageDisabledByPolicy(const PolicyService& policy_service) {
  const PolicyMap& chrome_policies = policy_service.GetPolicies(
      PolicyNamespace(POLICY_DOMAIN_CHROME, std::string()));
  const base::Value* policy_test_page_enabled = chrome_policies.GetValue(
      key::kPolicyTestPageEnabled, base::Value::Type::BOOLEAN);
  return policy_test_page_enabled && !policy_test_page_enabled->GetBool();
}

base::DictValue GetPolicyNameToTypeMapping(const base::ListValue& policy_names,
                                           const policy::Schema& schema) {
  base::DictValue result;
  for (auto& policy_name : policy_names) {
    base::Value::Type policy_type =
        schema.GetKnownProperty(policy_name.GetString()).type();
    switch (policy_type) {
      case base::Value::Type::BOOLEAN:
        result.Set(policy_name.GetString(), "boolean");
        break;
      case base::Value::Type::DICT:
        result.Set(policy_name.GetString(), "dictionary");
        break;
      case base::Value::Type::INTEGER:
        result.Set(policy_name.GetString(), "integer");
        break;
      case base::Value::Type::DOUBLE:
        result.Set(policy_name.GetString(), "number");
        break;
      case base::Value::Type::LIST:
        result.Set(policy_name.GetString(), "list");
        break;
      case base::Value::Type::STRING:
        result.Set(policy_name.GetString(), "string");
        break;
      default:
        NOTREACHED() << "Unrecognized policy type "
                     << static_cast<int>(policy_type) << " (" << policy_name
                     << ")";
    }
  }
  return result;
}

PolicyNameToTypeMap GetPolicyNameToTypeMappingMojo(
    const std::vector<std::string>& policy_names,
    const policy::Schema& schema) {
  std::vector<PolicyNameToTypeMap::value_type> entries;
  entries.reserve(policy_names.size());
  for (const auto& policy_name : policy_names) {
    entries.emplace_back(
        policy_name,
        ToMojoPolicyValueType(schema.GetKnownProperty(policy_name).type(),
                              policy_name));
  }
  return PolicyNameToTypeMap(std::move(entries));
}

}  // namespace policy::utils
