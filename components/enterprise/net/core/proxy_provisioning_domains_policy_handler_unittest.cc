// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/net/core/proxy_provisioning_domains_policy_handler.h"

#include <memory>
#include <string>
#include <tuple>

#include "base/json/json_reader.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/expected_macros.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/enterprise/net/core/features.h"
#include "components/enterprise/net/core/prefs.h"
#include "components/policy/core/browser/policy_error_map.h"
#include "components/policy/core/common/management/management_service.h"
#include "components/policy/core/common/management/platform_management_service.h"
#include "components/policy/core/common/management/scoped_management_service_override_for_testing.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/core/common/schema.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_value_map.h"
#include "components/strings/grit/components_strings.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace enterprise_net {
namespace {

constexpr char kSchema[] = R"(
{
  "type": "object",
  "properties": {
    "ProxyProvisioningDomains": {
      "type": "array",
      "items": {
        "type": "object",
        "properties": {
          "pvd_id": {
            "type": "string"
          },
          "auth_config": {
            "type": "object",
            "properties": {
              "type": {
                "type": "string",
                "enum": [
                  "none",
                  "profile_bearer_token"
                ]
              },
              "scope": {
                "type": "string"
              }
            }
          },
          "extra_headers": {
            "type": "array",
            "items": {
              "type": "object",
              "properties": {
                "key": {
                  "type": "string"
                },
                "value": {
                  "type": "string"
                }
              },
              "required": [
                "key",
                "value"
              ]
            }
          }
        },
        "required": [
          "pvd_id"
        ]
      }
    },
    "EnableProxyOverrideRulesForAllUsers": {
      "type": "integer"
    }
  }
})";

constexpr char kValidPolicyValue[] = R"([
  {
    "pvd_id": "api.prod.securegateway.goog:443",
    "auth_config": {
      "type": "profile_bearer_token",
      "scope": "cloud_secure_gateway"
    },
    "extra_headers": [
      {
        "key": "x-resource-key",
        "value": "arbitrary-resource-key-value"
      }
    ]
  }
])";

policy::Schema GetTestSchema() {
  ASSIGN_OR_RETURN(const auto validation_schema, policy::Schema::Parse(kSchema),
                   [](const auto& e) {
                     ADD_FAILURE() << e;
                     return policy::Schema();
                   });
  return validation_schema;
}

class ProxyProvisioningDomainsPolicyHandlerTest : public testing::Test {
 protected:
  policy::ScopedManagementServiceOverrideForTesting
      scoped_management_service_override_{
          policy::PlatformManagementService::GetInstance(),
          policy::EnterpriseManagementAuthority::NONE};
};

TEST_F(ProxyProvisioningDomainsPolicyHandlerTest, PolicyNotSet) {
  ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());
  policy::PolicyMap policy_map;
  policy::PolicyErrorMap errors;
  PrefValueMap prefs;

  EXPECT_TRUE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.empty());

  handler.ApplyPolicySettings(policy_map, &prefs);
  const base::Value* value = nullptr;
  EXPECT_FALSE(prefs.GetValue(kProxyProvisioningDomains, &value));
}

TEST_F(ProxyProvisioningDomainsPolicyHandlerTest, ValidPolicy) {
  ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD,
                 base::JSONReader::Read(kValidPolicyValue,
                                        base::JSON_ALLOW_TRAILING_COMMAS),
                 nullptr);

  policy::PolicyErrorMap errors;
  EXPECT_TRUE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.empty());

  PrefValueMap prefs;
  handler.ApplyPolicySettings(policy_map, &prefs);
  const base::Value* value = nullptr;
  ASSERT_TRUE(prefs.GetValue(kProxyProvisioningDomains, &value));
  ASSERT_TRUE(value->is_list());
  EXPECT_EQ(1u, value->GetList().size());
}

TEST_F(ProxyProvisioningDomainsPolicyHandlerTest, InvalidSchemaRejected) {
  ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());
  // Missing required "pvd_id" field.
  constexpr char kInvalidPolicyValue[] = R"([
    {
      "auth_config": {
        "type": "none"
      }
    }
  ])";

  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD,
                 base::JSONReader::Read(kInvalidPolicyValue,
                                        base::JSON_ALLOW_TRAILING_COMMAS),
                 nullptr);

  policy::PolicyErrorMap errors;
  EXPECT_FALSE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.HasError(policy::key::kProxyProvisioningDomains));

  PrefValueMap prefs;
  handler.ApplyPolicySettings(policy_map, &prefs);
  const base::Value* value = nullptr;
  EXPECT_FALSE(prefs.GetValue(kProxyProvisioningDomains, &value));
}

TEST_F(ProxyProvisioningDomainsPolicyHandlerTest, ValidPvdIdFormats) {
  const char* const kValidPvdIds[] = {
      "api.prod.securegateway.goog",
      "api.prod.securegateway.goog:443",
      "api.prod.securegateway.goog:8080",
      "pvd.example.com.",
      "localhost:8443",
      "127.0.0.1:8443",
      "[::1]",
      "[::1]:8443",
  };

  for (const char* pvd_id : kValidPvdIds) {
    SCOPED_TRACE(pvd_id);
    ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());
    base::ListValue domains;
    domains.Append(base::DictValue().Set("pvd_id", pvd_id));

    policy::PolicyMap policy_map;
    policy_map.Set(policy::key::kProxyProvisioningDomains,
                   policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                   policy::POLICY_SOURCE_CLOUD, base::Value(std::move(domains)),
                   nullptr);

    policy::PolicyErrorMap errors;
    EXPECT_TRUE(handler.CheckPolicySettings(policy_map, &errors));
    EXPECT_TRUE(errors.empty());

    PrefValueMap prefs;
    handler.ApplyPolicySettings(policy_map, &prefs);
    const base::Value* value = nullptr;
    ASSERT_TRUE(prefs.GetValue(kProxyProvisioningDomains, &value));
    ASSERT_TRUE(value->is_list());
    EXPECT_EQ(1u, value->GetList().size());
  }
}

TEST_F(ProxyProvisioningDomainsPolicyHandlerTest, InvalidPvdIdFormatsRejected) {
  const char* const kInvalidPvdIds[] = {
      "",
      "https://api.prod.securegateway.goog:443",
      "http://api.prod.securegateway.goog",
      "api.prod.securegateway.goog/",
      "api.prod.securegateway.goog/.well-known/pvd",
      "api.prod.securegateway.goog/path",
      "api.prod.securegateway.goog?query=1",
      "api.prod.securegateway.goog#fragment",
      "user@api.prod.securegateway.goog",
      "user:pass@api.prod.securegateway.goog",
      " api.prod.securegateway.goog",
      "api.prod.securegateway.goog ",
      "api.prod.securegateway.goog\\path",
      "invalid:host:name",
      "api.prod.securegateway.goog:99999",
      "api.prod.securegateway.goog:abc",
      "api.prod.securegateway.goog:0",
      "api.prod.securegateway.goog:",
      ":443",
      "::1",
      "*.securegateway.goog",
      ".",
      "example..com",
      "foo!bar",
      "api.prod.securegateway.goog%20",
      "api%2eprod.securegateway.goog",
  };

  for (const char* pvd_id : kInvalidPvdIds) {
    SCOPED_TRACE(pvd_id);
    ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());
    base::ListValue domains;
    domains.Append(base::DictValue().Set("pvd_id", pvd_id));

    policy::PolicyMap policy_map;
    policy_map.Set(policy::key::kProxyProvisioningDomains,
                   policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                   policy::POLICY_SOURCE_CLOUD, base::Value(std::move(domains)),
                   nullptr);

    policy::PolicyErrorMap errors;
    EXPECT_FALSE(handler.CheckPolicySettings(policy_map, &errors));
    EXPECT_TRUE(errors.HasError(policy::key::kProxyProvisioningDomains));
    EXPECT_FALSE(handler.CheckPolicySettings(policy_map, nullptr));

    PrefValueMap prefs;
    handler.ApplyPolicySettings(policy_map, &prefs);
    const base::Value* value = nullptr;
    EXPECT_FALSE(prefs.GetValue(kProxyProvisioningDomains, &value));
  }
}

TEST_F(ProxyProvisioningDomainsPolicyHandlerTest,
       InvalidPvdIdEntryIsDroppedWhileValidEntriesApply) {
  ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());
  base::ListValue domains;
  domains.Append(
      base::DictValue().Set("pvd_id", "api.prod.securegateway.goog:443"));
  domains.Append(base::DictValue().Set(
      "pvd_id", "https://api.prod.securegateway.goog:443"));

  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(std::move(domains)),
                 nullptr);

  policy::PolicyErrorMap errors;
  EXPECT_TRUE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.HasError(policy::key::kProxyProvisioningDomains));
  EXPECT_NE(errors.GetErrorMessages(policy::key::kProxyProvisioningDomains)
                .find(l10n_util::GetStringUTF16(IDS_POLICY_VALUE_FORMAT_ERROR)),
            std::u16string::npos);

  PrefValueMap prefs;
  handler.ApplyPolicySettings(policy_map, &prefs);
  const base::Value* value = nullptr;
  ASSERT_TRUE(prefs.GetValue(kProxyProvisioningDomains, &value));
  ASSERT_TRUE(value->is_list());
  ASSERT_EQ(1u, value->GetList().size());
  ASSERT_TRUE(value->GetList()[0].is_dict());
  EXPECT_EQ("api.prod.securegateway.goog:443",
            value->GetList()[0].GetDict().FindStr("pvd_id"));
}

TEST_F(ProxyProvisioningDomainsPolicyHandlerTest, EmptyListAllowed) {
  ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());
  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(base::ListValue()),
                 nullptr);

  policy::PolicyErrorMap errors;
  EXPECT_TRUE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.empty());

  PrefValueMap prefs;
  handler.ApplyPolicySettings(policy_map, &prefs);
  const base::Value* value = nullptr;
  ASSERT_TRUE(prefs.GetValue(kProxyProvisioningDomains, &value));
  ASSERT_TRUE(value->is_list());
  EXPECT_TRUE(value->GetList().empty());
}

TEST_F(ProxyProvisioningDomainsPolicyHandlerTest,
       InvalidExtraHeadersAreDroppedWithErrors) {
  ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());

  base::ListValue extra_headers;
  extra_headers.Append(base::DictValue()
                           .Set("key", "x-valid-constant")
                           .Set("value", "valid-value"));
  extra_headers.Append(base::DictValue()
                           .Set("key", "x-valid-var")
                           .Set("value", "${profile_id}"));
  extra_headers.Append(
      base::DictValue().Set("key", "").Set("value", "empty-key"));
  extra_headers.Append(base::DictValue()
                           .Set("key", "Invalid Key")
                           .Set("value", "spaces-in-key"));
  extra_headers.Append(
      base::DictValue().Set("key", "X-Colon:Key").Set("value", "colon-in-key"));
  extra_headers.Append(base::DictValue()
                           .Set("key", "x-crlf-value")
                           .Set("value", "val\r\nX-Injected: 1"));
  extra_headers.Append(
      base::DictValue().Set("key", "x-lf-value").Set("value", "val\nline2"));
  extra_headers.Append(
      base::DictValue().Set("key", "x-cr-value").Set("value", "val\rline2"));
  extra_headers.Append(base::DictValue()
                           .Set("key", "x-nul-value")
                           .Set("value", std::string("val\0nul", 7)));

  base::ListValue domains;
  domains.Append(base::DictValue()
                     .Set("pvd_id", "api.prod.securegateway.goog:443")
                     .Set("extra_headers", std::move(extra_headers)));

  policy::PolicyMap policy_map;
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD, base::Value(std::move(domains)),
                 nullptr);

  policy::PolicyErrorMap errors;
  EXPECT_TRUE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.HasError(policy::key::kProxyProvisioningDomains));
  EXPECT_NE(errors.GetErrorMessages(policy::key::kProxyProvisioningDomains)
                .find(l10n_util::GetStringUTF16(IDS_POLICY_VALUE_FORMAT_ERROR)),
            std::u16string::npos);
  EXPECT_TRUE(handler.CheckPolicySettings(policy_map, nullptr));

  PrefValueMap prefs;
  handler.ApplyPolicySettings(policy_map, &prefs);
  const base::Value* value = nullptr;
  ASSERT_TRUE(prefs.GetValue(kProxyProvisioningDomains, &value));
  ASSERT_TRUE(value->is_list());
  ASSERT_EQ(1u, value->GetList().size());
  const base::DictValue* entry = value->GetList()[0].GetIfDict();
  ASSERT_NE(nullptr, entry);
  const base::ListValue* applied_headers = entry->FindList("extra_headers");
  ASSERT_NE(nullptr, applied_headers);
  ASSERT_EQ(2u, applied_headers->size());
  EXPECT_EQ("x-valid-constant", (*applied_headers)[0].GetDict().FindStr("key"));
  EXPECT_EQ("valid-value", (*applied_headers)[0].GetDict().FindStr("value"));
  EXPECT_EQ("x-valid-var", (*applied_headers)[1].GetDict().FindStr("key"));
  EXPECT_EQ("${profile_id}", (*applied_headers)[1].GetDict().FindStr("value"));
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
class ProxyProvisioningDomainsPolicyHandlerAffiliationTest
    : public testing::TestWithParam<std::tuple<bool /*affiliated*/,
                                               bool /*user_scope*/,
                                               bool /*browser_managed*/,
                                               bool /*enable_for_all_users*/>> {
 public:
  bool affiliated() const { return std::get<0>(GetParam()); }
  bool user_scope() const { return std::get<1>(GetParam()); }
  bool browser_managed() const { return std::get<2>(GetParam()); }
  bool enable_for_all_users() const { return std::get<3>(GetParam()); }

  bool policy_expected() const {
    return !browser_managed() || !user_scope() || affiliated() ||
           enable_for_all_users();
  }

 protected:
  policy::ScopedManagementServiceOverrideForTesting
      scoped_management_service_override_{
          policy::PlatformManagementService::GetInstance(),
          policy::EnterpriseManagementAuthority::NONE};
};

INSTANTIATE_TEST_SUITE_P(All,
                         ProxyProvisioningDomainsPolicyHandlerAffiliationTest,
                         testing::Combine(testing::Bool(),
                                          testing::Bool(),
                                          testing::Bool(),
                                          testing::Bool()));

TEST_P(ProxyProvisioningDomainsPolicyHandlerAffiliationTest,
       AffiliationEnforcement) {
  ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());
  policy::PolicyMap policy_map;

  if (browser_managed()) {
    policy_map.SetDeviceAffiliationIds({"device_id"});
  }
  if (affiliated()) {
    policy_map.SetUserAffiliationIds({"device_id"});
  } else {
    policy_map.SetUserAffiliationIds({"other_user_id"});
  }

  if (enable_for_all_users()) {
    policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                   policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                   policy::POLICY_SOURCE_CLOUD, base::Value(1), nullptr);
  }

  policy_map.Set(
      policy::key::kProxyProvisioningDomains, policy::POLICY_LEVEL_MANDATORY,
      user_scope() ? policy::POLICY_SCOPE_USER : policy::POLICY_SCOPE_MACHINE,
      policy::POLICY_SOURCE_CLOUD,
      base::JSONReader::Read(kValidPolicyValue,
                             base::JSON_ALLOW_TRAILING_COMMAS),
      nullptr);

  policy::PolicyErrorMap errors;
  EXPECT_EQ(policy_expected(),
            handler.CheckPolicySettings(policy_map, &errors));

  PrefValueMap prefs;
  if (policy_expected()) {
    EXPECT_TRUE(errors.empty());
    handler.ApplyPolicySettings(policy_map, &prefs);
    const base::Value* value = nullptr;
    EXPECT_TRUE(prefs.GetValue(kProxyProvisioningDomains, &value));
  } else {
    EXPECT_TRUE(errors.HasError(policy::key::kProxyProvisioningDomains));
    EXPECT_EQ(errors.GetErrorMessages(policy::key::kProxyProvisioningDomains),
              l10n_util::GetStringUTF16(IDS_POLICY_UNAFFILIATED_USER_ERROR));
  }
}

struct EnableForAllUsersTestCase {
  const char* json_value;
  bool valid_enable_policy;
  bool unaffiliated_policy_allowed;
};

class ProxyProvisioningDomainsPolicyHandlerEnableForAllUsersTest
    : public testing::TestWithParam<EnableForAllUsersTestCase> {
 protected:
  policy::ScopedManagementServiceOverrideForTesting
      scoped_management_service_override_{
          policy::PlatformManagementService::GetInstance(),
          policy::EnterpriseManagementAuthority::NONE};
};

INSTANTIATE_TEST_SUITE_P(
    All,
    ProxyProvisioningDomainsPolicyHandlerEnableForAllUsersTest,
    testing::Values(
        EnableForAllUsersTestCase{"0",
                                  /*valid_enable_policy=*/true,
                                  /*unaffiliated_policy_allowed=*/false},
        EnableForAllUsersTestCase{"1",
                                  /*valid_enable_policy=*/true,
                                  /*unaffiliated_policy_allowed=*/true},
        EnableForAllUsersTestCase{"-1",
                                  /*valid_enable_policy=*/false,
                                  /*unaffiliated_policy_allowed=*/false},
        EnableForAllUsersTestCase{"2",
                                  /*valid_enable_policy=*/false,
                                  /*unaffiliated_policy_allowed=*/false},
        EnableForAllUsersTestCase{"\"invalid\"",
                                  /*valid_enable_policy=*/false,
                                  /*unaffiliated_policy_allowed=*/false},
        EnableForAllUsersTestCase{"true",
                                  /*valid_enable_policy=*/false,
                                  /*unaffiliated_policy_allowed=*/false}));

TEST_P(ProxyProvisioningDomainsPolicyHandlerEnableForAllUsersTest,
       ValidatesEnableForAllUsersValue) {
  ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());
  policy::PolicyMap policy_map;
  policy_map.SetDeviceAffiliationIds({"device_id"});
  policy_map.SetUserAffiliationIds({"other_user_id"});

  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD,
                 base::JSONReader::Read(GetParam().json_value,
                                        base::JSON_ALLOW_TRAILING_COMMAS),
                 nullptr);
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD,
                 base::JSONReader::Read(kValidPolicyValue,
                                        base::JSON_ALLOW_TRAILING_COMMAS),
                 nullptr);

  policy::PolicyErrorMap errors;
  EXPECT_EQ(GetParam().unaffiliated_policy_allowed,
            handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_EQ(!GetParam().valid_enable_policy,
            errors.HasError(policy::key::kEnableProxyOverrideRulesForAllUsers));
  EXPECT_EQ(!GetParam().unaffiliated_policy_allowed,
            errors.HasError(policy::key::kProxyProvisioningDomains));
}

TEST_F(ProxyProvisioningDomainsPolicyHandlerTest,
       EnableForAllUsersUserScopeIgnored) {
  ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());
  policy::PolicyMap policy_map;
  policy_map.SetDeviceAffiliationIds({"device_id"});
  policy_map.SetUserAffiliationIds({"other_user_id"});

  // EnableProxyOverrideRulesForAllUsers set at user scope must NOT be honored.
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(1), nullptr);
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD,
                 base::JSONReader::Read(kValidPolicyValue,
                                        base::JSON_ALLOW_TRAILING_COMMAS),
                 nullptr);

  policy::PolicyErrorMap errors;
  EXPECT_FALSE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.HasError(policy::key::kProxyProvisioningDomains));
  EXPECT_EQ(errors.GetErrorMessages(policy::key::kProxyProvisioningDomains),
            l10n_util::GetStringUTF16(IDS_POLICY_UNAFFILIATED_USER_ERROR));

  // Also verify that passing nullptr for errors works safely.
  EXPECT_FALSE(handler.CheckPolicySettings(policy_map, nullptr));
}

TEST_F(ProxyProvisioningDomainsPolicyHandlerTest,
       PlatformManagedDeviceWithoutCbcm) {
  base::test::ScopedFeatureList feature_list(
      kEnforceProxyAffiliationOnPlatformManagedDevices);
  policy::ScopedManagementServiceOverrideForTesting platform_managed(
      policy::PlatformManagementService::GetInstance(),
      policy::EnterpriseManagementAuthority::CLOUD);

  ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());

  // Device has no CBCM affiliation IDs, but is EMM/platform-managed.
  policy::PolicyMap policy_map;
  policy_map.SetUserAffiliationIds({"user_id"});
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD,
                 base::JSONReader::Read(kValidPolicyValue,
                                        base::JSON_ALLOW_TRAILING_COMMAS),
                 nullptr);

  policy::PolicyErrorMap errors;
  EXPECT_FALSE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.HasError(policy::key::kProxyProvisioningDomains));
  EXPECT_EQ(errors.GetErrorMessages(policy::key::kProxyProvisioningDomains),
            l10n_util::GetStringUTF16(IDS_POLICY_UNAFFILIATED_USER_ERROR));

  // Allowed when `EnableProxyOverrideRulesForAllUsers` is set to 1 at machine
  // scope.
  errors.Clear();
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::PolicySource::POLICY_SOURCE_PLATFORM, base::Value(1),
                 nullptr);
  EXPECT_TRUE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.empty());

  PrefValueMap prefs;
  handler.ApplyPolicySettings(policy_map, &prefs);
  const base::Value* value = nullptr;
  EXPECT_TRUE(prefs.GetValue(kProxyProvisioningDomains, &value));

  // Machine-scoped policy on the same device is allowed even when
  // `EnableProxyOverrideRulesForAllUsers` is 0.
  errors.Clear();
  policy_map.Set(policy::key::kEnableProxyOverrideRulesForAllUsers,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::PolicySource::POLICY_SOURCE_PLATFORM, base::Value(0),
                 nullptr);
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_CLOUD,
                 base::JSONReader::Read(kValidPolicyValue,
                                        base::JSON_ALLOW_TRAILING_COMMAS),
                 nullptr);
  EXPECT_TRUE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.empty());
}

TEST_F(ProxyProvisioningDomainsPolicyHandlerTest,
       PlatformManagedDeviceWithoutCbcmNotEnforcedWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      kEnforceProxyAffiliationOnPlatformManagedDevices);
  policy::ScopedManagementServiceOverrideForTesting platform_managed(
      policy::PlatformManagementService::GetInstance(),
      policy::EnterpriseManagementAuthority::CLOUD);

  ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());

  // Without the feature, platform management alone does not make the device
  // managed, so user-scoped policy is allowed.
  policy::PolicyMap policy_map;
  policy_map.SetUserAffiliationIds({"user_id"});
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD,
                 base::JSONReader::Read(kValidPolicyValue,
                                        base::JSON_ALLOW_TRAILING_COMMAS),
                 nullptr);

  policy::PolicyErrorMap errors;
  EXPECT_TRUE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.empty());

  // CBCM device affiliation IDs still require an affiliated user.
  policy_map.SetDeviceAffiliationIds({"device_id"});
  EXPECT_FALSE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.HasError(policy::key::kProxyProvisioningDomains));
}

TEST_F(ProxyProvisioningDomainsPolicyHandlerTest,
       PlatformManagedDeviceWithoutCbcmDefaultFeatureState) {
  policy::ScopedManagementServiceOverrideForTesting platform_managed(
      policy::PlatformManagementService::GetInstance(),
      policy::EnterpriseManagementAuthority::CLOUD);

  ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());

  policy::PolicyMap policy_map;
  policy_map.SetUserAffiliationIds({"user_id"});
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD,
                 base::JSONReader::Read(kValidPolicyValue,
                                        base::JSON_ALLOW_TRAILING_COMMAS),
                 nullptr);

  policy::PolicyErrorMap errors;
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  EXPECT_FALSE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.HasError(policy::key::kProxyProvisioningDomains));
#else
  EXPECT_TRUE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.empty());
#endif
}

TEST_F(ProxyProvisioningDomainsPolicyHandlerTest,
       LowTrustPlatformManagementAllowsUserScopeWhenNoAffiliationIds) {
  base::test::ScopedFeatureList feature_list(
      kEnforceProxyAffiliationOnPlatformManagedDevices);
  policy::ScopedManagementServiceOverrideForTesting computer_local(
      policy::PlatformManagementService::GetInstance(),
      policy::EnterpriseManagementAuthority::COMPUTER_LOCAL);

  ProxyProvisioningDomainsPolicyHandler handler(GetTestSchema());

  // Device has no CBCM affiliation IDs and only `COMPUTER_LOCAL` (`LOW`
  // trustworthiness) management, so user-scoped policy should be allowed.
  policy::PolicyMap policy_map;
  policy_map.SetUserAffiliationIds({"user_id"});
  policy_map.Set(policy::key::kProxyProvisioningDomains,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD,
                 base::JSONReader::Read(kValidPolicyValue,
                                        base::JSON_ALLOW_TRAILING_COMMAS),
                 nullptr);

  policy::PolicyErrorMap errors;
  EXPECT_TRUE(handler.CheckPolicySettings(policy_map, &errors));
  EXPECT_TRUE(errors.empty());
}
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)

}  // namespace
}  // namespace enterprise_net
