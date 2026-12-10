// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/proxy_provisioning_domains_policy_handler.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "base/numerics/safe_conversions.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/enterprise/net/core/prefs.h"
#include "components/enterprise/net/core/proxy_policy_utils.h"
#include "components/enterprise/net/core/utils.h"
#include "components/policy/core/browser/policy_error_map.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_value_map.h"
#include "components/strings/grit/components_strings.h"
#include "net/http/http_util.h"

namespace enterprise_net {

namespace {

constexpr char kPvdIdKey[] = "pvd_id";

}  // namespace

ProxyProvisioningDomainsPolicyHandler::ProxyProvisioningDomainsPolicyHandler(
    policy::Schema schema)
    : policy::SchemaValidatingPolicyHandler(
          policy::key::kProxyProvisioningDomains,
          schema.GetKnownProperty(policy::key::kProxyProvisioningDomains),
          policy::SchemaOnErrorStrategy::SCHEMA_ALLOW_UNKNOWN) {}

ProxyProvisioningDomainsPolicyHandler::
    ~ProxyProvisioningDomainsPolicyHandler() = default;

bool ProxyProvisioningDomainsPolicyHandler::CheckPolicySettings(
    const policy::PolicyMap& policies,
    policy::PolicyErrorMap* errors) {
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  if (!CheckUserAffiliatedProxyPolicy(policies, policy_name(), errors)) {
    return false;
  }
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

  std::unique_ptr<base::Value> value;
  return CheckAndGetValidatedValue(policies, errors, &value);
}

void ProxyProvisioningDomainsPolicyHandler::ApplyPolicySettings(
    const policy::PolicyMap& policies,
    PrefValueMap* prefs) {
  std::unique_ptr<base::Value> value;
  if (CheckAndGetValidatedValue(policies, nullptr, &value) && value) {
    prefs->SetValue(kProxyProvisioningDomains,
                    base::Value::FromUniquePtrValue(std::move(value)));
  }
}

bool ProxyProvisioningDomainsPolicyHandler::CheckAndGetValidatedValue(
    const policy::PolicyMap& policies,
    policy::PolicyErrorMap* errors,
    std::unique_ptr<base::Value>* value) {
  if (!CheckAndGetValue(policies, errors, value)) {
    return false;
  }
  if (!*value) {
    return true;
  }

  base::ListValue& list = (*value)->GetList();
  if (list.empty()) {
    return true;
  }

  base::ListValue valid_entries;
  for (size_t i = 0; i < list.size(); ++i) {
    base::Value& entry = list[i];
    const std::optional<std::string_view> pvd_id =
        entry.is_dict() ? entry.GetDict().FindStr(kPvdIdKey) : std::nullopt;
    if (!pvd_id || !IsValidProvisioningDomainId(*pvd_id)) {
      if (errors) {
        errors->AddError(
            policy_name(), IDS_POLICY_VALUE_FORMAT_ERROR,
            policy::PolicyErrorPath{base::saturated_cast<int>(i), kPvdIdKey});
      }
      continue;
    }

    static constexpr char kExtraHeadersKey[] = "extra_headers";
    if (base::ListValue* extra_headers =
            entry.GetDict().FindList(kExtraHeadersKey)) {
      static constexpr char kKeyKey[] = "key";
      static constexpr char kValueKey[] = "value";
      base::ListValue valid_headers;
      for (size_t j = 0; j < extra_headers->size(); ++j) {
        base::Value& header = (*extra_headers)[j];
        const base::DictValue* header_dict = header.GetIfDict();
        const std::optional<std::string_view> key =
            header_dict ? header_dict->FindStr(kKeyKey) : std::nullopt;
        const std::optional<std::string_view> val =
            header_dict ? header_dict->FindStr(kValueKey) : std::nullopt;

        bool header_valid = true;
        if (!key || !net::HttpUtil::IsValidHeaderName(*key)) {
          header_valid = false;
          if (errors) {
            errors->AddError(policy_name(), IDS_POLICY_VALUE_FORMAT_ERROR,
                             policy::PolicyErrorPath{
                                 base::saturated_cast<int>(i), kExtraHeadersKey,
                                 base::saturated_cast<int>(j), kKeyKey});
          }
        }
        if (!val || !net::HttpUtil::IsValidHeaderValue(*val)) {
          header_valid = false;
          if (errors) {
            errors->AddError(policy_name(), IDS_POLICY_VALUE_FORMAT_ERROR,
                             policy::PolicyErrorPath{
                                 base::saturated_cast<int>(i), kExtraHeadersKey,
                                 base::saturated_cast<int>(j), kValueKey});
          }
        }

        if (header_valid) {
          valid_headers.Append(std::move(header));
        }
      }
      *extra_headers = std::move(valid_headers);
    }

    valid_entries.Append(std::move(entry));
  }

  if (valid_entries.empty()) {
    value->reset();
    return false;
  }

  list = std::move(valid_entries);
  return true;
}

}  // namespace enterprise_net
