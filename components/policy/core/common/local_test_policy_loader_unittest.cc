// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/policy/core/common/local_test_policy_loader.h"

#include <string>

#include "base/json/json_writer.h"
#include "base/values.h"
#include "components/policy/core/common/policy_bundle.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/strings/grit/components_strings.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace policy {

class LocalTestPolicyLoaderTest : public ::testing::Test {
 public:
  void LoadAndVerifyPolicies(LocalTestPolicyLoader* loader,
                             const base::ListValue& expected_policies) {
    std::unique_ptr<PolicyBundle> bundle =
        std::make_unique<PolicyBundle>(loader->Load());
    PolicyMap& map =
        bundle->Get(PolicyNamespace(POLICY_DOMAIN_CHROME, std::string()));
    EXPECT_EQ(map.size(), expected_policies.size());
    for (auto& expected_policy : expected_policies) {
      const base::DictValue* policy_dict = &expected_policy.GetDict();
      const PolicyMap::Entry* actual_policy =
          map.Get(*policy_dict->FindString("name"));
      ASSERT_TRUE(actual_policy);

      EXPECT_EQ(static_cast<PolicyLevel>(*policy_dict->FindInt("level")),
                actual_policy->level);
      EXPECT_EQ(static_cast<PolicyScope>(*policy_dict->FindInt("scope")),
                actual_policy->scope);
      EXPECT_EQ(static_cast<PolicySource>(*policy_dict->FindInt("source")),
                actual_policy->source);

      ASSERT_TRUE(actual_policy->value_unsafe());
      EXPECT_EQ(*policy_dict->Find("value"), *actual_policy->value_unsafe());
    }
  }

  base::DictValue PolicyAsDict(PolicyLevel level,
                               PolicyScope scope,
                               PolicySource source,
                               const std::string& name,
                               base::Value value) {
    base::DictValue policy;
    policy.Set("level", level);
    policy.Set("scope", scope);
    policy.Set("source", source);
    policy.Set("name", name);
    policy.Set("value", std::move(value));

    return policy;
  }
};

TEST_F(LocalTestPolicyLoaderTest, LoadFromJson) {
  std::unique_ptr<LocalTestPolicyLoader> policy_loader =
      std::make_unique<LocalTestPolicyLoader>();
  policy_loader->SetPolicyListJson(R"(
  [
    {
      "level": 0,
      "scope": 0,
      "source": 0,
      "name": "a",
      "value": 3
    },
    {
      "level": 1,
      "scope": 1,
      "source": 2,
      "name": "b",
      "value": "test"
    }
  ])");
  base::ListValue expected_policies;
  expected_policies.Append(PolicyAsDict(
      POLICY_LEVEL_RECOMMENDED, POLICY_SCOPE_USER,
      POLICY_SOURCE_ENTERPRISE_DEFAULT, /*name=*/"a", base::Value(3)));
  expected_policies.Append(
      PolicyAsDict(POLICY_LEVEL_MANDATORY, POLICY_SCOPE_MACHINE,
                   POLICY_SOURCE_CLOUD, /*name=*/"b", base::Value("test")));

  LoadAndVerifyPolicies(policy_loader.get(), expected_policies);
}

TEST_F(LocalTestPolicyLoaderTest, SamePolicyCombination) {
  std::unique_ptr<LocalTestPolicyLoader> policy_loader =
      std::make_unique<LocalTestPolicyLoader>();

  // Set same policy with different source
  policy_loader->SetPolicyListJson(R"(
  [
    {
      "level": 1,
      "scope": 1,
      "source": 1,
      "name": "CloudReportingEnabled",
      "value": true
    },
    {
      "level": 1,
      "scope": 1,
      "source": 2,
      "name": "CloudReportingEnabled",
      "value": false
    }
  ])");

  std::unique_ptr<PolicyBundle> bundle =
      std::make_unique<PolicyBundle>(policy_loader->Load());
  const PolicyMap::Entry* entry =
      bundle->Get(PolicyNamespace(POLICY_DOMAIN_CHROME, std::string()))
          .Get(policy::key::kCloudReportingEnabled);

  PolicyMap::Entry expected_entry(POLICY_LEVEL_MANDATORY, POLICY_SCOPE_MACHINE,
                                  POLICY_SOURCE_CLOUD, base::Value(false),
                                  nullptr);
  expected_entry.AddConflictingPolicy(
      PolicyMap::Entry(POLICY_LEVEL_MANDATORY, POLICY_SCOPE_MACHINE,
                       POLICY_SOURCE_COMMAND_LINE, base::Value(true), nullptr));
  expected_entry.AddMessage(PolicyMap::MessageType::kWarning,
                            IDS_POLICY_CONFLICT_DIFF_VALUE);

  EXPECT_TRUE(entry->Equals(expected_entry));
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(LocalTestPolicyLoaderTest, PrecedencePolicy) {
  std::unique_ptr<LocalTestPolicyLoader> policy_loader =
      std::make_unique<LocalTestPolicyLoader>();
  policy_loader->SetUserAffiliated(true);

  // Set same policy with different source
  policy_loader->SetPolicyListJson(R"(
  [
    {
      "level": 1,
      "scope": 1,
      "source": 2,
      "name": "CloudUserPolicyOverridesCloudMachinePolicy",
      "value": true
    },
    {
      "level": 1,
      "scope": 1,
      "source": 2,
      "name": "CloudReportingEnabled",
      "value": true
    },
    {
      "level": 1,
      "scope": 0,
      "source": 2,
      "name": "CloudReportingEnabled",
      "value": false
    }
  ])");

  std::unique_ptr<PolicyBundle> bundle =
      std::make_unique<PolicyBundle>(policy_loader->Load());

  const PolicyMap::Entry* entry =
      bundle->Get(PolicyNamespace(POLICY_DOMAIN_CHROME, std::string()))
          .Get(policy::key::kCloudReportingEnabled);

  PolicyMap::Entry expected_entry(POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
                                  POLICY_SOURCE_CLOUD, base::Value(false),
                                  nullptr);
  expected_entry.AddConflictingPolicy(
      PolicyMap::Entry(POLICY_LEVEL_MANDATORY, POLICY_SCOPE_MACHINE,
                       POLICY_SOURCE_CLOUD, base::Value(true), nullptr));
  expected_entry.AddMessage(PolicyMap::MessageType::kWarning,
                            IDS_POLICY_CONFLICT_DIFF_VALUE);

  EXPECT_TRUE(entry->Equals(expected_entry));
}
#endif

TEST_F(LocalTestPolicyLoaderTest, InvalidInput_MissingScope) {
  std::unique_ptr<LocalTestPolicyLoader> policy_loader =
      std::make_unique<LocalTestPolicyLoader>();

  EXPECT_FALSE(policy_loader->SetPolicyListJson(R"(
    [
      {
        "level": 0,
        "source": 0,
        "name": "a",
        "value": 3
      },
      {
        "level": 1,
        "scope": 1,
        "source": 2,
        "name": "b",
        "value": "test"
      }
    ])"));
}

TEST_F(LocalTestPolicyLoaderTest, InvalidInput_MissingName) {
  std::unique_ptr<LocalTestPolicyLoader> policy_loader =
      std::make_unique<LocalTestPolicyLoader>();

  EXPECT_FALSE(policy_loader->SetPolicyListJson(R"(
    [
      {
        "level": 0,
        "scope": 0,
        "source": 0,
        "name": "a",
        "value": 3
      },
      {
        "level": 1,
        "scope": 1,
        "source": 2,
        "value": "test"
      }
    ])"));
}

TEST_F(LocalTestPolicyLoaderTest, InvalidInput_NotList) {
  std::unique_ptr<LocalTestPolicyLoader> policy_loader =
      std::make_unique<LocalTestPolicyLoader>();
  ASSERT_TRUE(policy_loader->SetPolicyListJson(R"(
    [
      {
        "level": 0,
        "scope": 0,
        "source": 0,
        "name": "a",
        "value": 3
      }
    ])"));
  const std::string previous = policy_loader->policies();

  // Persisted input that is not a list must not crash or replace policies.
  EXPECT_FALSE(policy_loader->SetPolicyListJson(R"({})"));
  EXPECT_FALSE(policy_loader->SetPolicyListJson("not-json"));
  EXPECT_EQ(previous, policy_loader->policies());
  base::ListValue expected_policies;
  expected_policies.Append(PolicyAsDict(
      POLICY_LEVEL_RECOMMENDED, POLICY_SCOPE_USER,
      POLICY_SOURCE_ENTERPRISE_DEFAULT, /*name=*/"a", base::Value(3)));
  LoadAndVerifyPolicies(policy_loader.get(), expected_policies);
}

TEST_F(LocalTestPolicyLoaderTest, InvalidInput_PolicyNotDict) {
  std::unique_ptr<LocalTestPolicyLoader> policy_loader =
      std::make_unique<LocalTestPolicyLoader>();

  // Entry not a dictionary
  EXPECT_FALSE(policy_loader->SetPolicyListJson(R"([[]])"));
  EXPECT_FALSE(policy_loader->SetPolicyListJson(R"([1])"));
  EXPECT_FALSE(policy_loader->SetPolicyListJson(R"([{}])"));
}

TEST_F(LocalTestPolicyLoaderTest, InvalidInput_PolicyLevel) {
  std::unique_ptr<LocalTestPolicyLoader> policy_loader =
      std::make_unique<LocalTestPolicyLoader>();

  // Invalid policy level
  EXPECT_FALSE(policy_loader->SetPolicyListJson(R"(
    [
      {
        "level": 4,
        "scope": 0,
        "source": 0,
        "name": "a",
        "value": 3
      }
    ])"));
}

TEST_F(LocalTestPolicyLoaderTest, InvalidInput_PolicyScope) {
  std::unique_ptr<LocalTestPolicyLoader> policy_loader =
      std::make_unique<LocalTestPolicyLoader>();

  // Invalid policy scope
  EXPECT_FALSE(policy_loader->SetPolicyListJson(R"(
    [
      {
        "level": 0,
        "scope": 5,
        "source": 0,
        "name": "a",
        "value": 3
      }
    ])"));
}

TEST_F(LocalTestPolicyLoaderTest, InvalidInput_PolicySource) {
  std::unique_ptr<LocalTestPolicyLoader> policy_loader =
      std::make_unique<LocalTestPolicyLoader>();

  // Invalid policy source
  EXPECT_FALSE(policy_loader->SetPolicyListJson(R"(
    [
      {
        "level": 0,
        "scope": 0,
        "source": 11,
        "name": "a",
        "value": 3
      }
    ])"));
}

TEST_F(LocalTestPolicyLoaderTest, InvalidEntriesPreservePolicies) {
  LocalTestPolicyLoader loader;
  base::ListValue expected_policies;
  expected_policies.Append(PolicyAsDict(
      POLICY_LEVEL_RECOMMENDED, POLICY_SCOPE_USER,
      POLICY_SOURCE_ENTERPRISE_DEFAULT, /*name=*/"a", base::Value(3)));
  const std::string valid_json = *base::WriteJson(expected_policies);
  ASSERT_TRUE(loader.SetPolicyListJson(valid_json));

  for (const base::Value& invalid_entry :
       {base::Value(1), base::Value(base::DictValue()),
        base::Value(base::ListValue())}) {
    base::ListValue policies = expected_policies.Clone();
    policies.Append(invalid_entry.Clone());
    EXPECT_FALSE(loader.SetPolicyListJson(*base::WriteJson(policies)));
    EXPECT_EQ(valid_json, loader.policies());
    LoadAndVerifyPolicies(&loader, expected_policies);
  }

  for (const char* field : {"level", "scope", "source"}) {
    SCOPED_TRACE(field);
    base::ListValue policies = expected_policies.Clone();
    policies.front().GetDict().Set(field, -1);
    EXPECT_FALSE(loader.SetPolicyListJson(*base::WriteJson(policies)));
    EXPECT_EQ(valid_json, loader.policies());
    LoadAndVerifyPolicies(&loader, expected_policies);
  }

  for (const char* field : {"namespace", "name", "value"}) {
    SCOPED_TRACE(field);
    base::ListValue policies = expected_policies.Clone();
    if (std::string(field) == "value") {
      policies.front().GetDict().Remove(field);
    } else {
      policies.front().GetDict().Set(field, 1);
    }
    EXPECT_FALSE(loader.SetPolicyListJson(*base::WriteJson(policies)));
    EXPECT_EQ(valid_json, loader.policies());
    LoadAndVerifyPolicies(&loader, expected_policies);
  }

  for (const char* field : {"namespace", "name"}) {
    SCOPED_TRACE(field);
    base::ListValue policies = expected_policies.Clone();
    base::DictValue invalid_policy =
        expected_policies.front().GetDict().Clone();
    invalid_policy.Set(field, "");
    policies.Append(std::move(invalid_policy));
    EXPECT_FALSE(loader.SetPolicyListJson(*base::WriteJson(policies)));
    EXPECT_EQ(valid_json, loader.policies());
    LoadAndVerifyPolicies(&loader, expected_policies);
  }
}

TEST_F(LocalTestPolicyLoaderTest, ExplicitChromeNamespace) {
  LocalTestPolicyLoader loader;
  base::ListValue expected_policies;
  expected_policies.Append(PolicyAsDict(
      POLICY_LEVEL_RECOMMENDED, POLICY_SCOPE_USER,
      POLICY_SOURCE_ENTERPRISE_DEFAULT, /*name=*/"a", base::Value(3)));
  base::ListValue policies = expected_policies.Clone();
  policies.front().GetDict().Set("namespace", "chrome");

  ASSERT_TRUE(loader.SetPolicyListJson(*base::WriteJson(policies)));
  LoadAndVerifyPolicies(&loader, expected_policies);
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(LocalTestPolicyLoaderTest, UnsupportedSourcesPreservePolicies) {
  LocalTestPolicyLoader loader;
  base::ListValue expected_policies;
  expected_policies.Append(PolicyAsDict(
      POLICY_LEVEL_RECOMMENDED, POLICY_SCOPE_USER,
      POLICY_SOURCE_ENTERPRISE_DEFAULT, /*name=*/"a", base::Value(3)));
  const std::string valid_json = *base::WriteJson(expected_policies);
  ASSERT_TRUE(loader.SetPolicyListJson(valid_json));

  for (PolicySource source :
       {POLICY_SOURCE_ACTIVE_DIRECTORY,
        POLICY_SOURCE_DEVICE_LOCAL_ACCOUNT_OVERRIDE_DEPRECATED,
        POLICY_SOURCE_PRIORITY_CLOUD_DEPRECATED, POLICY_SOURCE_CLOUD_FROM_ASH,
        POLICY_SOURCE_RESTRICTED_MANAGED_GUEST_SESSION_OVERRIDE}) {
    SCOPED_TRACE(source);
    base::ListValue policies;
    policies.Append(PolicyAsDict(POLICY_LEVEL_RECOMMENDED, POLICY_SCOPE_USER,
                                 source, /*name=*/"a", base::Value(1)));
    policies.Append(policies.front().Clone());

    EXPECT_FALSE(loader.SetPolicyListJson(*base::WriteJson(policies)));
    EXPECT_EQ(valid_json, loader.policies());
    LoadAndVerifyPolicies(&loader, expected_policies);
  }
}
#endif

TEST_F(LocalTestPolicyLoaderTest, EmptyListClearsPolicies) {
  LocalTestPolicyLoader loader;
  ASSERT_TRUE(loader.SetPolicyListJson(
      R"([{"level":0,"scope":0,"source":0,"name":"a","value":3},])"));
  ASSERT_TRUE(loader.SetPolicyListJson("[]"));
  LoadAndVerifyPolicies(&loader, base::ListValue());
}

}  // namespace policy
