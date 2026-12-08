// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/policy/schema_registry_service.h"
#include "chrome/browser/policy/value_provider/chrome_policies_value_provider.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/policy/core/browser/policy_conversions.h"
#include "components/policy/core/common/features.h"
#include "components/policy/core/common/mock_policy_service.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_namespace.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/core/common/schema.h"
#include "components/policy/core/common/schema_map.h"
#include "components/policy/core/common/schema_registry.h"
#include "components/policy/policy_constants.h"
#include "components/policy/resources/webui/mojom/policy.mojom.h"
#include "components/prefs/pref_service.h"
#include "components/sync_preferences/pref_service_syncable.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "extensions/buildflags/buildflags.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "chrome/browser/extensions/extension_management_test_util.h"
#include "chrome/browser/policy/cloud/mock_extension_install_policy_service.h"
#include "chrome/browser/policy/value_provider/extension_install_policies_value_provider.h"
#include "chrome/browser/policy/value_provider/extension_policies_value_provider.h"
#include "components/policy/proto/device_management_backend.pb.h"
#include "components/strings/grit/components_strings.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/pref_names.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/manifest_constants.h"
#include "third_party/abseil-cpp/absl/strings/str_format.h"
#include "ui/base/l10n/l10n_util.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/device_api/managed_configuration_api.h"
#include "chrome/browser/device_api/managed_configuration_api_factory.h"
#include "chrome/browser/policy/value_provider/web_app_managed_configuration_value_provider.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/isolated_web_apps/test/isolated_web_app_builder.h"
#include "chrome/browser/web_applications/test/fake_web_app_provider.h"
#include "chrome/browser/web_applications/test/web_app_install_test_utils.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registry_update.h"
#include "chrome/browser/web_applications/web_app_sync_bridge.h"
#include "chrome/common/pref_names.h"
#include "services/data_decoder/public/cpp/test_support/in_process_data_decoder.h"
#endif

using testing::_;
using testing::Eq;
using testing::Pointee;
using testing::ReturnRef;

namespace policy {

namespace {

#if BUILDFLAG(ENABLE_EXTENSIONS)
namespace em = enterprise_management;
constexpr char kExtensionId[] = "abcdefghijklmnoabcdefghijklmnoab";
#endif

class PolicyValueProviderTestBase : public testing::Test {
 public:
  PolicyValueProviderTestBase()
      : profile_manager_(TestingBrowserProcess::GetGlobal()) {}
  ~PolicyValueProviderTestBase() override = default;

  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());

    auto policy_service =
        std::make_unique<testing::NiceMock<MockPolicyService>>();
    policy_service_ = policy_service.get();
    ON_CALL(*policy_service_, GetPolicies(_))
        .WillByDefault(ReturnRef(policy_map_));

    profile_ = profile_manager_.CreateTestingProfile(
        "test_profile", /*prefs=*/nullptr, u"test_profile", 0, {},
        /*is_supervised_profile=*/false, /*is_new_profile=*/std::nullopt,
        std::move(policy_service));
  }

  void TearDown() override {
    policy_service_ = nullptr;
    profile_ = nullptr;
    profile_manager_.DeleteAllTestingProfiles();
  }

 protected:
  void RegisterSchema(PolicyDomain domain,
                      const std::string& component_id,
                      const std::string& schema_json) {
    base::expected<Schema, std::string> schema = Schema::Parse(schema_json);
    ASSERT_TRUE(schema.has_value()) << schema.error();
    ComponentMap components;
    components[component_id] = schema.value();
    profile_->GetPolicySchemaRegistryService()->registry()->RegisterComponents(
        domain, components);
  }

  void SetPolicy(PolicyMap& map, const std::string& name, base::Value value) {
    map.Set(name, POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
            POLICY_SOURCE_CLOUD, std::move(value), nullptr);
  }

  const base::DictValue* GetPolicyDict(const base::DictValue& values,
                                       const std::string& provider_id,
                                       const std::string& policy_name) {
    const base::DictValue* provider_dict = values.FindDict(provider_id);
    if (!provider_dict) {
      return nullptr;
    }
    const base::DictValue* policies = provider_dict->FindDict(kPoliciesKey);
    if (!policies) {
      return nullptr;
    }
    return policies->FindDict(policy_name);
  }

  void VerifyPolicyValue(const base::DictValue& values,
                         const std::string& provider_id,
                         const std::string& policy_name,
                         const base::Value& expected_value) {
    const base::DictValue* policy_dict =
        GetPolicyDict(values, provider_id, policy_name);
    ASSERT_TRUE(policy_dict) << "Policy " << policy_name << " not found";
    const base::Value* value = policy_dict->Find("value");
    ASSERT_TRUE(value);
    EXPECT_EQ(*value, expected_value);
  }

  void VerifyProviderNames(
      const base::DictValue& names,
      const std::string& provider_id,
      const std::string& expected_name,
      const std::vector<std::string>& expected_policy_names) {
    const base::DictValue* provider_dict = names.FindDict(provider_id);
    ASSERT_TRUE(provider_dict) << "Provider " << provider_id << " not found";
    EXPECT_EQ(*provider_dict->FindString(kNameKey), expected_name);
    const base::ListValue* policy_names =
        provider_dict->FindList(kPolicyNamesKey);
    ASSERT_TRUE(policy_names);
    EXPECT_THAT(*policy_names,
                testing::UnorderedElementsAreArray(expected_policy_names));
  }

  TestingProfileManager profile_manager_;
  content::BrowserTaskEnvironment task_environment_;
  PolicyMap policy_map_;
  raw_ptr<MockPolicyService> policy_service_;
  raw_ptr<TestingProfile> profile_;
};

class ChromePoliciesValueProviderTest : public PolicyValueProviderTestBase {
 public:
  void SetUp() override {
    PolicyValueProviderTestBase::SetUp();

    // Set up a schema for Chrome policies.
    RegisterSchema(POLICY_DOMAIN_CHROME, "", R"(
        {
          "type": "object",
          "properties": {
            "ShowHomeButton": { "type": "boolean" }
          }
        }
    )");
  }
};

TEST_F(ChromePoliciesValueProviderTest, GetValues) {
  SetPolicy(policy_map_, key::kShowHomeButton, base::Value(true));

  ChromePoliciesValueProvider provider(profile_.get());
  VerifyPolicyValue(provider.GetValues(), kChromePoliciesId,
                    key::kShowHomeButton, base::Value(true));
}

TEST_F(ChromePoliciesValueProviderTest, GetNames) {
  ChromePoliciesValueProvider provider(profile_.get());
  base::DictValue names = provider.GetNames();

  VerifyProviderNames(names, kChromePoliciesId, kChromePoliciesName,
                      {key::kShowHomeButton});

#if !BUILDFLAG(IS_CHROMEOS)
  VerifyProviderNames(
      names, kPrecedencePoliciesId, kPrecedencePoliciesName,
      std::vector<std::string>(std::begin(metapolicy::kPrecedence),
                               std::end(metapolicy::kPrecedence)));
#endif
}

#if BUILDFLAG(ENABLE_EXTENSIONS)
class ExtensionInstallPoliciesValueProviderTest
    : public PolicyValueProviderTestBase {
 public:
  void SetUp() override {
    PolicyValueProviderTestBase::SetUp();

    profile_->GetPrefs()->SetBoolean(
        extensions::pref_names::kExtensionInstallCloudPolicyChecksEnabled,
        true);
  }

  void TearDown() override {
#if !BUILDFLAG(IS_CHROMEOS)
    if (PrefService* local_state =
            TestingBrowserProcess::GetGlobal()->local_state()) {
      local_state->SetBoolean(
          extensions::pref_names::kExtensionInstallCloudPolicyChecksEnabled,
          false);
    }
#endif
    PolicyValueProviderTestBase::TearDown();
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_{
      features::kEnableExtensionInstallPolicyFetching};
  testing::NiceMock<MockExtensionInstallPolicyService> mock_service_;
};

TEST_F(ExtensionInstallPoliciesValueProviderTest, GetValues) {
  SetPolicy(
      policy_map_, "extension_id",
      base::Value(base::DictValue().Set(
          "1.2.3",
          base::DictValue()
              .Set("action", em::ExtensionInstallPolicy::ACTION_BLOCK)
              .Set("reasons",
                   base::ListValue().Append(
                       em::ExtensionInstallPolicy::REASON_BLOCKED_CATEGORY)))));

  EXPECT_CALL(*policy_service_,
              GetPolicies(PolicyNamespace(POLICY_DOMAIN_EXTENSION_INSTALL,
                                          std::string())))
      .WillOnce(ReturnRef(policy_map_));

  ExtensionInstallPoliciesValueProvider provider(profile_.get(),
                                                 &mock_service_);
  base::DictValue values = provider.GetValues();
  const base::DictValue* policy =
      GetPolicyDict(values, kExtensionInstallPoliciesId, "extension_id@1.2.3");
  ASSERT_TRUE(policy);
  EXPECT_EQ(*policy,
            base::DictValue()
                .Set("level", "mandatory")
                .Set("scope", "user")
                .Set("source", "cloud")
                .Set("value", base::DictValue()
                                  .Set("action", "block")
                                  .Set("reasons",
                                       base::ListValue().Append("category"))));
}

TEST_F(ExtensionInstallPoliciesValueProviderTest, GetNames) {
  ExtensionInstallPoliciesValueProvider provider(profile_.get(),
                                                 &mock_service_);
  VerifyProviderNames(provider.GetNames(), kExtensionInstallPoliciesId,
                      kExtensionInstallPoliciesName, {});
}

TEST_F(ExtensionInstallPoliciesValueProviderTest,
       GetValues_IgnoredByInstallationMode) {
  SetPolicy(policy_map_, kExtensionId,
            base::Value(base::DictValue().Set(
                "1.2.3",
                base::DictValue()
                    .Set("action", em::ExtensionInstallPolicy::ACTION_BLOCK)
                    .Set("reasons",
                         base::ListValue().Append(
                             em::ExtensionInstallPolicy::REASON_RISK_SCORE)))));

  EXPECT_CALL(*policy_service_,
              GetPolicies(PolicyNamespace(POLICY_DOMAIN_EXTENSION_INSTALL,
                                          std::string())))
      .WillRepeatedly(ReturnRef(policy_map_));

  // Explicitly allow the extension.
  {
    extensions::ExtensionManagementPrefUpdater<
        sync_preferences::TestingPrefServiceSyncable>
        pref_updater(profile_->GetTestingPrefService());
    pref_updater.SetIndividualExtensionInstallationAllowed(kExtensionId, true);
  }

  ExtensionInstallPoliciesValueProvider provider(profile_.get(),
                                                 &mock_service_);
  base::DictValue values = provider.GetValues();
  const base::DictValue* policy =
      GetPolicyDict(values, kExtensionInstallPoliciesId,
                    absl::StrFormat("%s@1.2.3", kExtensionId));
  ASSERT_TRUE(policy);
  EXPECT_TRUE(policy->FindBool("ignored").value_or(false));
  EXPECT_EQ(base::UTF8ToUTF16(*policy->FindString("info")),
            l10n_util::GetStringUTF16(
                IDS_POLICY_EXTENSION_INSTALL_IGNORED_BY_INSTALLATION_MODE));
}

TEST_F(ExtensionInstallPoliciesValueProviderTest, GetValuesMojo) {
  SetPolicy(
      policy_map_, "extension_id",
      base::Value(base::DictValue().Set(
          "1.2.3",
          base::DictValue()
              .Set("action", em::ExtensionInstallPolicy::ACTION_BLOCK)
              .Set("reasons",
                   base::ListValue().Append(
                       em::ExtensionInstallPolicy::REASON_BLOCKED_CATEGORY)))));

  EXPECT_CALL(*policy_service_,
              GetPolicies(PolicyNamespace(POLICY_DOMAIN_EXTENSION_INSTALL,
                                          std::string())))
      .WillOnce(ReturnRef(policy_map_));

  ExtensionInstallPoliciesValueProvider provider(profile_.get(),
                                                 &mock_service_);
  PolicyGroupMojoMap values = provider.GetValuesMojo();
  ASSERT_TRUE(values.contains(kExtensionInstallPoliciesId));
  const mojom::PolicyGroupPtr& group = values.at(kExtensionInstallPoliciesId);
  EXPECT_EQ(group->name, kExtensionInstallPoliciesName);
  EXPECT_FALSE(group->is_extension);
  EXPECT_FALSE(group->is_web_app);

  ASSERT_TRUE(group->policies.contains("extension_id@1.2.3"));
  const mojom::PolicyPtr& policy = group->policies.at("extension_id@1.2.3");
  EXPECT_EQ(policy->name, "extension_id@1.2.3");
  EXPECT_EQ(policy->level, mojom::PolicyLevel::kMandatory);
  EXPECT_EQ(policy->scope, mojom::PolicyScope::kUser);
  EXPECT_EQ(policy->source, "cloud");
  EXPECT_EQ(
      policy->value,
      base::Value(base::DictValue()
                      .Set("action", "block")
                      .Set("reasons", base::ListValue().Append("category"))));
  EXPECT_FALSE(policy->ignored);
  EXPECT_TRUE(policy->conflicts.empty());
  EXPECT_TRUE(policy->superseded.empty());
}

TEST_F(ExtensionInstallPoliciesValueProviderTest,
       GetValuesMojo_ConflictsAndSuperseded) {
  // A mandatory user policy that blocks the extension, conflicting with a
  // machine policy that allows it, and superseded by a recommended user policy
  // with the same value.
  base::Value block_value(base::DictValue().Set(
      "1.2.3",
      base::DictValue()
          .Set("action", em::ExtensionInstallPolicy::ACTION_BLOCK)
          .Set("reasons", base::ListValue().Append(
                              em::ExtensionInstallPolicy::REASON_RISK_SCORE))));
  base::Value allow_value(base::DictValue().Set(
      "1.2.3", base::DictValue().Set(
                   "action", em::ExtensionInstallPolicy::ACTION_ALLOW)));

  PolicyMap::Entry entry(POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
                         POLICY_SOURCE_CLOUD, block_value.Clone(), nullptr);
  entry.AddConflictingPolicy(
      PolicyMap::Entry(POLICY_LEVEL_MANDATORY, POLICY_SCOPE_MACHINE,
                       POLICY_SOURCE_CLOUD, allow_value.Clone(), nullptr));
  entry.AddConflictingPolicy(
      PolicyMap::Entry(POLICY_LEVEL_RECOMMENDED, POLICY_SCOPE_USER,
                       POLICY_SOURCE_CLOUD, block_value.Clone(), nullptr));
  policy_map_.Set("extension_id", std::move(entry));

  EXPECT_CALL(*policy_service_,
              GetPolicies(PolicyNamespace(POLICY_DOMAIN_EXTENSION_INSTALL,
                                          std::string())))
      .WillOnce(ReturnRef(policy_map_));

  ExtensionInstallPoliciesValueProvider provider(profile_.get(),
                                                 &mock_service_);
  PolicyGroupMojoMap values = provider.GetValuesMojo();
  ASSERT_TRUE(values.contains(kExtensionInstallPoliciesId));
  const mojom::PolicyGroupPtr& group = values.at(kExtensionInstallPoliciesId);
  ASSERT_TRUE(group->policies.contains("extension_id@1.2.3"));
  const mojom::PolicyPtr& policy = group->policies.at("extension_id@1.2.3");

  // The blocking mandatory user policy wins.
  EXPECT_EQ(policy->level, mojom::PolicyLevel::kMandatory);
  EXPECT_EQ(policy->scope, mojom::PolicyScope::kUser);
  EXPECT_EQ(policy->value.GetDict().FindStr("action"), "block");

  ASSERT_EQ(policy->conflicts.size(), 1u);
  EXPECT_EQ(policy->conflicts[0]->scope, mojom::PolicyScope::kMachine);
  EXPECT_EQ(policy->conflicts[0]->source, "cloud");
  ASSERT_TRUE(policy->conflicts[0]->value.has_value());
  EXPECT_EQ(policy->conflicts[0]->value->GetDict().FindStr("action"), "allow");

  ASSERT_EQ(policy->superseded.size(), 1u);
  EXPECT_EQ(policy->superseded[0]->level, mojom::PolicyLevel::kRecommended);
  ASSERT_TRUE(policy->superseded[0]->value.has_value());
  EXPECT_EQ(policy->superseded[0]->value->GetDict().FindStr("action"), "block");
}

TEST_F(ExtensionInstallPoliciesValueProviderTest, GetNamesMojo) {
  ExtensionInstallPoliciesValueProvider provider(profile_.get(),
                                                 &mock_service_);
  PolicyGroupNamesMojoMap names = provider.GetNamesMojo();
  ASSERT_TRUE(names.contains(kExtensionInstallPoliciesId));
  EXPECT_EQ(names.at(kExtensionInstallPoliciesId)->name,
            kExtensionInstallPoliciesName);
  EXPECT_TRUE(names.at(kExtensionInstallPoliciesId)->policy_names.empty());
}

TEST_F(ExtensionInstallPoliciesValueProviderTest,
       GetValuesMojo_IgnoredByInstallationMode) {
  SetPolicy(policy_map_, kExtensionId,
            base::Value(base::DictValue().Set(
                "1.2.3",
                base::DictValue()
                    .Set("action", em::ExtensionInstallPolicy::ACTION_BLOCK)
                    .Set("reasons",
                         base::ListValue().Append(
                             em::ExtensionInstallPolicy::REASON_RISK_SCORE)))));

  EXPECT_CALL(*policy_service_,
              GetPolicies(PolicyNamespace(POLICY_DOMAIN_EXTENSION_INSTALL,
                                          std::string())))
      .WillRepeatedly(ReturnRef(policy_map_));

  // Explicitly allow the extension.
  {
    extensions::ExtensionManagementPrefUpdater<
        sync_preferences::TestingPrefServiceSyncable>
        pref_updater(profile_->GetTestingPrefService());
    pref_updater.SetIndividualExtensionInstallationAllowed(kExtensionId, true);
  }

  ExtensionInstallPoliciesValueProvider provider(profile_.get(),
                                                 &mock_service_);
  PolicyGroupMojoMap values = provider.GetValuesMojo();
  ASSERT_TRUE(values.contains(kExtensionInstallPoliciesId));
  const std::string policy_name = absl::StrFormat("%s@1.2.3", kExtensionId);
  const mojom::PolicyGroupPtr& group = values.at(kExtensionInstallPoliciesId);
  ASSERT_TRUE(group->policies.contains(policy_name));
  const mojom::PolicyPtr& policy = group->policies.at(policy_name);
  EXPECT_TRUE(policy->ignored);
  EXPECT_EQ(base::UTF8ToUTF16(policy->info),
            l10n_util::GetStringUTF16(
                IDS_POLICY_EXTENSION_INSTALL_IGNORED_BY_INSTALLATION_MODE));
}

TEST_F(ExtensionInstallPoliciesValueProviderTest, EvaluatedRiskLevels) {
  SetPolicy(
      policy_map_, "extension_id",
      base::Value(base::DictValue().Set(
          "1.2.3",
          base::DictValue()
              .Set("action", em::ExtensionInstallPolicy::ACTION_BLOCK)
              .Set("reasons",
                   base::ListValue().Append(
                       em::ExtensionInstallPolicy::REASON_RISK_SCORE))
              .Set(
                  "evaluated_risk_levels",
                  base::DictValue()
                      .Set("low_provider", em::RiskLevel::RISK_LEVEL_LOW)
                      .Set("medium_provider", em::RiskLevel::RISK_LEVEL_MEDIUM)
                      .Set("high_provider", em::RiskLevel::RISK_LEVEL_HIGH)))));

  EXPECT_CALL(*policy_service_,
              GetPolicies(PolicyNamespace(POLICY_DOMAIN_EXTENSION_INSTALL,
                                          std::string())))
      .WillRepeatedly(ReturnRef(policy_map_));

  const base::Value expected_value(
      base::DictValue()
          .Set("action", "block")
          .Set("reasons", base::ListValue().Append("risk_score"))
          .Set("evaluated_risk_levels", base::DictValue()
                                            .Set("low_provider", "low")
                                            .Set("medium_provider", "medium")
                                            .Set("high_provider", "high")));

  ExtensionInstallPoliciesValueProvider provider(profile_.get(),
                                                 &mock_service_);
  VerifyPolicyValue(provider.GetValues(), kExtensionInstallPoliciesId,
                    "extension_id@1.2.3", expected_value);

  PolicyGroupMojoMap mojo_values = provider.GetValuesMojo();
  ASSERT_TRUE(mojo_values.contains(kExtensionInstallPoliciesId));
  const mojom::PolicyGroupPtr& group =
      mojo_values.at(kExtensionInstallPoliciesId);
  ASSERT_TRUE(group->policies.contains("extension_id@1.2.3"));
  EXPECT_EQ(group->policies.at("extension_id@1.2.3")->value, expected_value);
}

TEST_F(ExtensionInstallPoliciesValueProviderTest,
       MismatchedAndConflictOnlyVersions) {
  // Primary machine entry covers 1.0.0 and 2.0.0 (plus a malformed non-dict
  // version entry). Conflicting user entry covers 2.0.0 and 3.0.0. A second
  // malformed non-dict conflict entry is also attached.
  base::Value machine_value(
      base::DictValue()
          .Set("1.0.0", base::DictValue().Set(
                            "action", em::ExtensionInstallPolicy::ACTION_ALLOW))
          .Set("2.0.0", base::DictValue().Set(
                            "action", em::ExtensionInstallPolicy::ACTION_ALLOW))
          .Set("invalid", "not_a_dict"));
  base::Value user_value(
      base::DictValue()
          .Set("2.0.0",
               base::DictValue()
                   .Set("action", em::ExtensionInstallPolicy::ACTION_BLOCK)
                   .Set("reasons",
                        base::ListValue().Append(
                            em::ExtensionInstallPolicy::REASON_RISK_SCORE)))
          .Set("3.0.0",
               base::DictValue()
                   .Set("action", em::ExtensionInstallPolicy::ACTION_BLOCK)
                   .Set("reasons", base::ListValue().Append(
                                       em::ExtensionInstallPolicy::
                                           REASON_BLOCKED_CATEGORY))));

  PolicyMap::Entry entry(POLICY_LEVEL_MANDATORY, POLICY_SCOPE_MACHINE,
                         POLICY_SOURCE_CLOUD, std::move(machine_value),
                         nullptr);
  entry.AddConflictingPolicy(
      PolicyMap::Entry(POLICY_LEVEL_MANDATORY, POLICY_SCOPE_USER,
                       POLICY_SOURCE_CLOUD, std::move(user_value), nullptr));
  entry.AddConflictingPolicy(PolicyMap::Entry(
      POLICY_LEVEL_RECOMMENDED, POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD,
      base::Value("malformed_conflict"), nullptr));
  policy_map_.Set("extension_id", std::move(entry));

  EXPECT_CALL(*policy_service_,
              GetPolicies(PolicyNamespace(POLICY_DOMAIN_EXTENSION_INSTALL,
                                          std::string())))
      .WillRepeatedly(ReturnRef(policy_map_));

  ExtensionInstallPoliciesValueProvider provider(profile_.get(),
                                                 &mock_service_);

  // Verify base::Value output.
  base::DictValue values = provider.GetValues();
  EXPECT_FALSE(GetPolicyDict(values, kExtensionInstallPoliciesId,
                             "extension_id@invalid"));

  const base::DictValue* v1 =
      GetPolicyDict(values, kExtensionInstallPoliciesId, "extension_id@1.0.0");
  ASSERT_TRUE(v1);
  EXPECT_EQ(v1->FindStr("scope"), "machine");
  EXPECT_EQ(v1->FindDict("value")->FindStr("action"), "allow");
  EXPECT_FALSE(v1->Find("conflicts"));
  EXPECT_FALSE(v1->Find("superseded"));

  const base::DictValue* v2 =
      GetPolicyDict(values, kExtensionInstallPoliciesId, "extension_id@2.0.0");
  ASSERT_TRUE(v2);
  EXPECT_EQ(v2->FindStr("scope"), "user");
  EXPECT_EQ(v2->FindDict("value")->FindStr("action"), "block");
  const base::ListValue* v2_conflicts = v2->FindList("conflicts");
  ASSERT_TRUE(v2_conflicts);
  ASSERT_EQ(v2_conflicts->size(), 1u);
  EXPECT_EQ((*v2_conflicts)[0].GetDict().FindStr("scope"), "machine");
  EXPECT_FALSE(v2->Find("superseded"));

  const base::DictValue* v3 =
      GetPolicyDict(values, kExtensionInstallPoliciesId, "extension_id@3.0.0");
  ASSERT_TRUE(v3);
  EXPECT_EQ(v3->FindStr("scope"), "user");
  EXPECT_EQ(v3->FindDict("value")->FindStr("action"), "block");
  EXPECT_FALSE(v3->Find("conflicts"));
  EXPECT_FALSE(v3->Find("superseded"));

  // Verify Mojo output.
  PolicyGroupMojoMap mojo_values = provider.GetValuesMojo();
  ASSERT_TRUE(mojo_values.contains(kExtensionInstallPoliciesId));
  const mojom::PolicyGroupPtr& group =
      mojo_values.at(kExtensionInstallPoliciesId);
  EXPECT_FALSE(group->policies.contains("extension_id@invalid"));

  ASSERT_TRUE(group->policies.contains("extension_id@1.0.0"));
  const mojom::PolicyPtr& mojo_v1 = group->policies.at("extension_id@1.0.0");
  EXPECT_EQ(mojo_v1->scope, mojom::PolicyScope::kMachine);
  EXPECT_EQ(mojo_v1->value.GetDict().FindStr("action"), "allow");
  EXPECT_TRUE(mojo_v1->conflicts.empty());
  EXPECT_TRUE(mojo_v1->superseded.empty());

  ASSERT_TRUE(group->policies.contains("extension_id@2.0.0"));
  const mojom::PolicyPtr& mojo_v2 = group->policies.at("extension_id@2.0.0");
  EXPECT_EQ(mojo_v2->scope, mojom::PolicyScope::kUser);
  EXPECT_EQ(mojo_v2->value.GetDict().FindStr("action"), "block");
  ASSERT_EQ(mojo_v2->conflicts.size(), 1u);
  EXPECT_EQ(mojo_v2->conflicts[0]->scope, mojom::PolicyScope::kMachine);
  EXPECT_TRUE(mojo_v2->superseded.empty());

  ASSERT_TRUE(group->policies.contains("extension_id@3.0.0"));
  const mojom::PolicyPtr& mojo_v3 = group->policies.at("extension_id@3.0.0");
  EXPECT_EQ(mojo_v3->scope, mojom::PolicyScope::kUser);
  EXPECT_EQ(mojo_v3->value.GetDict().FindStr("action"), "block");
  EXPECT_TRUE(mojo_v3->conflicts.empty());
  EXPECT_TRUE(mojo_v3->superseded.empty());
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(ExtensionInstallPoliciesValueProviderTest, EnabledViaLocalStatePref) {
  SetPolicy(
      policy_map_, "extension_id",
      base::Value(base::DictValue().Set(
          "1.2.3",
          base::DictValue()
              .Set("action", em::ExtensionInstallPolicy::ACTION_BLOCK)
              .Set("reasons",
                   base::ListValue().Append(
                       em::ExtensionInstallPolicy::REASON_BLOCKED_CATEGORY)))));

  EXPECT_CALL(*policy_service_,
              GetPolicies(PolicyNamespace(POLICY_DOMAIN_EXTENSION_INSTALL,
                                          std::string())))
      .WillRepeatedly(ReturnRef(policy_map_));

  profile_->GetPrefs()->SetBoolean(
      extensions::pref_names::kExtensionInstallCloudPolicyChecksEnabled, false);

  ExtensionInstallPoliciesValueProvider provider(profile_.get(),
                                                 &mock_service_);

  // With both profile and machine-level prefs disabled, no policies are
  // returned.
  EXPECT_FALSE(GetPolicyDict(provider.GetValues(), kExtensionInstallPoliciesId,
                             "extension_id@1.2.3"));
  EXPECT_TRUE(provider.GetValuesMojo()
                  .at(kExtensionInstallPoliciesId)
                  ->policies.empty());

  // Enabling the machine-level pref in local_state surfaces policies even when
  // the profile pref remains false.
  TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
      extensions::pref_names::kExtensionInstallCloudPolicyChecksEnabled, true);

  EXPECT_TRUE(GetPolicyDict(provider.GetValues(), kExtensionInstallPoliciesId,
                            "extension_id@1.2.3"));
  EXPECT_TRUE(provider.GetValuesMojo()
                  .at(kExtensionInstallPoliciesId)
                  ->policies.contains("extension_id@1.2.3"));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)
#endif  // BUIDLFLAG(ENABLE_EXTENSIONS) && !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_EXTENSIONS)
class ExtensionPoliciesValueProviderTest : public PolicyValueProviderTestBase {
 public:
  void SetUp() override {
    PolicyValueProviderTestBase::SetUp();

    // Use a separate map for extension policies to match original test.
    ON_CALL(*policy_service_, GetPolicies(_))
        .WillByDefault(ReturnRef(empty_policy_map_));

    extensions::ExtensionRegistry* extension_registry =
        extensions::ExtensionRegistry::Get(profile_.get());
    extension_registry->AddEnabled(
        extensions::ExtensionBuilder("extension_name")
            .SetID(kExtensionId)
            .SetManifestPath(extensions::manifest_keys::kStorageManagedSchema,
                             "schema.json")
            .Build());

    // Set up a schema for the extension.
    RegisterSchema(POLICY_DOMAIN_EXTENSIONS, kExtensionId, R"(
        {
          "type": "object",
          "properties": {
            "policy_a": { "type": "integer" }
          }
        }
    )");
  }

 protected:
  PolicyMap empty_policy_map_;
  PolicyMap extension_policy_map_;
};

TEST_F(ExtensionPoliciesValueProviderTest, GetValues) {
  SetPolicy(extension_policy_map_, "policy_a", base::Value(123));

  EXPECT_CALL(*policy_service_, GetPolicies(PolicyNamespace(
                                    POLICY_DOMAIN_EXTENSIONS, kExtensionId)))
      .WillRepeatedly(ReturnRef(extension_policy_map_));

  ExtensionPoliciesValueProvider provider(profile_.get());
  VerifyPolicyValue(provider.GetValues(), kExtensionId, "policy_a",
                    base::Value(123));
}

TEST_F(ExtensionPoliciesValueProviderTest, GetNames) {
  ExtensionPoliciesValueProvider provider(profile_.get());
  VerifyProviderNames(provider.GetNames(), kExtensionId, "extension_name",
                      {"policy_a"});
}

TEST_F(ExtensionPoliciesValueProviderTest, GetValuesMojo) {
  SetPolicy(extension_policy_map_, "policy_a", base::Value(123));

  EXPECT_CALL(*policy_service_, GetPolicies(PolicyNamespace(
                                    POLICY_DOMAIN_EXTENSIONS, kExtensionId)))
      .WillRepeatedly(ReturnRef(extension_policy_map_));

  ExtensionPoliciesValueProvider provider(profile_.get());
  PolicyGroupMojoMap values = provider.GetValuesMojo();
  ASSERT_TRUE(values.contains(kExtensionId));
  const mojom::PolicyGroupPtr& group = values.at(kExtensionId);
  EXPECT_EQ(group->name, "extension_name");
  EXPECT_TRUE(group->is_extension);
  EXPECT_FALSE(group->is_web_app);
  EXPECT_FALSE(group->for_signin_screen);
  ASSERT_TRUE(group->policies.contains("policy_a"));
  EXPECT_EQ(group->policies.at("policy_a")->value, base::Value(123));
}

TEST_F(ExtensionPoliciesValueProviderTest, GetNamesMojo) {
  ExtensionPoliciesValueProvider provider(profile_.get());
  PolicyGroupNamesMojoMap names = provider.GetNamesMojo();
  ASSERT_TRUE(names.contains(kExtensionId));
  EXPECT_EQ(names.at(kExtensionId)->name, "extension_name");
  EXPECT_THAT(names.at(kExtensionId)->policy_names,
              testing::UnorderedElementsAre("policy_a"));
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

#if !BUILDFLAG(IS_ANDROID)
constexpr char kTestIwaAppName[] = "Test Isolated Web App";

class TestPolicyValueProviderObserver : public PolicyValueProvider::Observer {
 public:
  void OnPolicyValueChanged() override { policy_values_changed_count_++; }

  int policy_values_changed_count() const {
    return policy_values_changed_count_;
  }

 private:
  int policy_values_changed_count_ = 0;
};

class WebAppManagedConfigurationValueProviderTest
    : public PolicyValueProviderTestBase {
 public:
  void SetUp() override {
    PolicyValueProviderTestBase::SetUp();

    web_app::test::AwaitStartWebAppProviderAndSubsystems(profile_.get());
  }

 protected:
  ManagedConfigurationAPI* managed_config_api() {
    return ManagedConfigurationAPIFactory::GetForProfile(profile_.get());
  }

  web_app::IsolatedWebAppUrlInfo InstallTestIwa(
      const std::string& app_name = kTestIwaAppName) {
    std::unique_ptr<web_app::ScopedBundledIsolatedWebApp> app =
        web_app::IsolatedWebAppBuilder(
            web_app::ManifestBuilder().SetName(app_name).SetVersion("1.0.0"))
            .BuildBundle();
    return app->InstallChecked(profile_.get());
  }

  void SetManagedConfigurationPref(const url::Origin& origin) {
    base::ListValue configs = base::ListValue().Append(base::DictValue().Set(
        ManagedConfigurationAPI::kOriginKey, origin.GetURL().spec()));

    profile_->GetPrefs()->SetList(prefs::kManagedConfigurationPerOrigin,
                                  std::move(configs));
  }

  data_decoder::test::InProcessDataDecoder in_process_data_decoder_;
};

TEST_F(WebAppManagedConfigurationValueProviderTest,
       GetValues_EmptyWhenNoManagedConfigurations) {
  auto provider =
      WebAppManagedConfigurationValueProvider::Create(profile_.get());
  ASSERT_TRUE(provider);

  EXPECT_TRUE(provider->GetValues().empty());
  EXPECT_TRUE(provider->GetNames().empty());
}

TEST_F(WebAppManagedConfigurationValueProviderTest,
       GetValues_ReturnsIwaManagedConfiguration) {
  web_app::IsolatedWebAppUrlInfo url_info = InstallTestIwa();
  const std::string serialized_origin = url_info.origin().Serialize();
  const std::string scope_key = url_info.origin().GetURL().spec();
  SetManagedConfigurationPref(url_info.origin());

  SetPolicy(policy_map_, key::kManagedConfigurationPerOrigin,
            base::Value(base::ListValue()));

  auto provider =
      WebAppManagedConfigurationValueProvider::Create(profile_.get());
  ASSERT_TRUE(provider);

  base::DictValue config;
  config.Set("config_str", "test_value");
  config.Set("config_int", 42);
  managed_config_api()->SetConfigurationForTesting(url_info.origin(),
                                                   std::move(config));
  task_environment_.RunUntilIdle();

  base::DictValue values = provider->GetValues();
  const base::DictValue* iwa_table = values.FindDict(scope_key);
  ASSERT_TRUE(iwa_table);
  EXPECT_THAT(iwa_table->FindString(kNameKey), Pointee(Eq(kTestIwaAppName)));
  EXPECT_THAT(iwa_table->FindString(kIdKey), Pointee(Eq(serialized_origin)));
  EXPECT_EQ(iwa_table->FindBool("isExtension"), false);
  EXPECT_EQ(iwa_table->FindBool("isWebApp"), true);

  const base::DictValue* config_entries = iwa_table->FindDict(kPoliciesKey);
  ASSERT_TRUE(config_entries);

  const base::DictValue* config_str = config_entries->FindDict("config_str");
  ASSERT_TRUE(config_str);
  EXPECT_THAT(config_str->FindString("value"), Pointee(Eq("test_value")));
  EXPECT_THAT(config_str->FindString("level"), Pointee(Eq("mandatory")));
  EXPECT_THAT(config_str->FindString("scope"), Pointee(Eq("user")));
  EXPECT_THAT(config_str->FindString("source"), Pointee(Eq("cloud")));

  const base::DictValue* config_int = config_entries->FindDict("config_int");
  ASSERT_TRUE(config_int);
  EXPECT_EQ(config_int->FindInt("value"), 42);

  base::DictValue names = provider->GetNames();
  VerifyProviderNames(names, scope_key, kTestIwaAppName,
                      {"config_str", "config_int"});
}

TEST_F(WebAppManagedConfigurationValueProviderTest,
       GetValuesMojo_EmptyWhenNoManagedConfigurations) {
  auto provider =
      WebAppManagedConfigurationValueProvider::Create(profile_.get());
  ASSERT_TRUE(provider);

  EXPECT_TRUE(provider->GetValuesMojo().empty());
  EXPECT_TRUE(provider->GetNamesMojo().empty());
}

TEST_F(WebAppManagedConfigurationValueProviderTest,
       GetValuesMojo_ReturnsIwaManagedConfiguration) {
  web_app::IsolatedWebAppUrlInfo url_info = InstallTestIwa();
  const std::string serialized_origin = url_info.origin().Serialize();
  const std::string scope_key = url_info.origin().GetURL().spec();
  SetManagedConfigurationPref(url_info.origin());

  SetPolicy(policy_map_, key::kManagedConfigurationPerOrigin,
            base::Value(base::ListValue()));

  auto provider =
      WebAppManagedConfigurationValueProvider::Create(profile_.get());
  ASSERT_TRUE(provider);

  base::DictValue config;
  config.Set("config_str", "test_value");
  config.Set("config_int", 42);
  managed_config_api()->SetConfigurationForTesting(url_info.origin(),
                                                   std::move(config));
  task_environment_.RunUntilIdle();

  PolicyGroupMojoMap values = provider->GetValuesMojo();
  ASSERT_TRUE(values.contains(scope_key));
  const mojom::PolicyGroupPtr& iwa_table = values.at(scope_key);
  EXPECT_EQ(iwa_table->name, kTestIwaAppName);
  EXPECT_EQ(iwa_table->id, serialized_origin);
  EXPECT_FALSE(iwa_table->is_extension);
  EXPECT_TRUE(iwa_table->is_web_app);
  EXPECT_FALSE(iwa_table->for_signin_screen);

  ASSERT_TRUE(iwa_table->policies.contains("config_str"));
  const mojom::PolicyPtr& config_str = iwa_table->policies.at("config_str");
  EXPECT_EQ(config_str->name, "config_str");
  EXPECT_EQ(config_str->value, base::Value("test_value"));
  EXPECT_EQ(config_str->level, mojom::PolicyLevel::kMandatory);
  EXPECT_EQ(config_str->scope, mojom::PolicyScope::kUser);
  EXPECT_EQ(config_str->source, "cloud");

  ASSERT_TRUE(iwa_table->policies.contains("config_int"));
  EXPECT_EQ(iwa_table->policies.at("config_int")->value, base::Value(42));

  PolicyGroupNamesMojoMap names = provider->GetNamesMojo();
  ASSERT_TRUE(names.contains(scope_key));
  EXPECT_EQ(names.at(scope_key)->name, kTestIwaAppName);
  EXPECT_THAT(names.at(scope_key)->policy_names,
              testing::UnorderedElementsAre("config_str", "config_int"));
}

TEST_F(WebAppManagedConfigurationValueProviderTest,
       GetValuesMojo_ReturnsMultipleSectionsForMultiplePwasOnSameOrigin) {
  const GURL docs_url("https://docs.example.com/document/index.html");
  const GURL sheets_url("https://docs.example.com/spreadsheets/index.html");
  const std::string docs_scope = "https://docs.example.com/document/";
  const std::string sheets_scope = "https://docs.example.com/spreadsheets/";
  const url::Origin shared_origin = url::Origin::Create(docs_url);
  const std::string serialized_origin = shared_origin.Serialize();

  web_app::test::InstallDummyWebApp(profile_.get(), "Docs App", docs_url);
  web_app::test::InstallDummyWebApp(profile_.get(), "Sheets App", sheets_url);
  SetManagedConfigurationPref(shared_origin);

  auto provider =
      WebAppManagedConfigurationValueProvider::Create(profile_.get());
  ASSERT_TRUE(provider);

  base::DictValue config;
  config.Set("shared_config_key", "shared_config_val");
  managed_config_api()->SetConfigurationForTesting(shared_origin,
                                                   std::move(config));
  task_environment_.RunUntilIdle();

  PolicyGroupMojoMap values = provider->GetValuesMojo();
  ASSERT_TRUE(values.contains(docs_scope));
  EXPECT_EQ(values.at(docs_scope)->name, "Docs App");
  EXPECT_EQ(values.at(docs_scope)->id, serialized_origin);
  ASSERT_TRUE(values.contains(sheets_scope));
  EXPECT_EQ(values.at(sheets_scope)->name, "Sheets App");
  EXPECT_EQ(values.at(sheets_scope)->id, serialized_origin);

  // Both sections carry their own copy of the shared configuration.
  for (const std::string& scope : {docs_scope, sheets_scope}) {
    ASSERT_TRUE(values.at(scope)->policies.contains("shared_config_key"));
    EXPECT_EQ(values.at(scope)->policies.at("shared_config_key")->value,
              base::Value("shared_config_val"));
  }

  PolicyGroupNamesMojoMap names = provider->GetNamesMojo();
  ASSERT_TRUE(names.contains(docs_scope));
  EXPECT_EQ(names.at(docs_scope)->name, "Docs App");
  ASSERT_TRUE(names.contains(sheets_scope));
  EXPECT_EQ(names.at(sheets_scope)->name, "Sheets App");
}

TEST_F(WebAppManagedConfigurationValueProviderTest,
       GetValuesMojo_ReturnsUninstalledOriginManagedConfiguration) {
  const url::Origin uninstalled_origin =
      url::Origin::Create(GURL("https://uninstalled-app.example.com"));
  const std::string serialized_origin = uninstalled_origin.Serialize();

  SetManagedConfigurationPref(uninstalled_origin);

  auto provider =
      WebAppManagedConfigurationValueProvider::Create(profile_.get());
  ASSERT_TRUE(provider);

  base::DictValue config;
  config.Set("uninstalled_config_key", true);
  managed_config_api()->SetConfigurationForTesting(uninstalled_origin,
                                                   std::move(config));
  task_environment_.RunUntilIdle();

  PolicyGroupMojoMap values = provider->GetValuesMojo();
  ASSERT_TRUE(values.contains(serialized_origin));
  const mojom::PolicyGroupPtr& origin_table = values.at(serialized_origin);
  EXPECT_EQ(origin_table->name, "");
  EXPECT_EQ(origin_table->id, serialized_origin);
  EXPECT_TRUE(origin_table->is_web_app);

  // Without a ManagedConfigurationPerOrigin policy entry, the entries fall back
  // to the defaults the UI assumes for legacy entries.
  ASSERT_TRUE(origin_table->policies.contains("uninstalled_config_key"));
  const mojom::PolicyPtr& entry =
      origin_table->policies.at("uninstalled_config_key");
  EXPECT_EQ(entry->value, base::Value(true));
  EXPECT_EQ(entry->level, mojom::PolicyLevel::kMandatory);
  EXPECT_EQ(entry->scope, mojom::PolicyScope::kMachine);
  EXPECT_EQ(entry->source, "");
}

TEST_F(WebAppManagedConfigurationValueProviderTest,
       GetValues_ReturnsPwaManagedConfiguration) {
  constexpr char kTestPwaAppName[] = "Test Progressive Web App";
  const GURL pwa_url("https://example.com/app/index.html");
  const std::string pwa_scope = "https://example.com/app/";
  const url::Origin pwa_origin = url::Origin::Create(pwa_url);
  const std::string serialized_origin = pwa_origin.Serialize();

  web_app::test::InstallDummyWebApp(profile_.get(), kTestPwaAppName, pwa_url);
  SetManagedConfigurationPref(pwa_origin);

  auto provider =
      WebAppManagedConfigurationValueProvider::Create(profile_.get());
  ASSERT_TRUE(provider);

  base::DictValue config;
  config.Set("pwa_config_key", "pwa_config_val");
  managed_config_api()->SetConfigurationForTesting(pwa_origin,
                                                   std::move(config));
  task_environment_.RunUntilIdle();

  base::DictValue values = provider->GetValues();
  const base::DictValue* pwa_table = values.FindDict(pwa_scope);
  ASSERT_TRUE(pwa_table);
  EXPECT_THAT(pwa_table->FindString(kNameKey), Pointee(Eq(kTestPwaAppName)));
  EXPECT_THAT(pwa_table->FindString(kIdKey), Pointee(Eq(serialized_origin)));
  EXPECT_EQ(pwa_table->FindBool("isExtension"), false);
  EXPECT_EQ(pwa_table->FindBool("isWebApp"), true);

  const base::DictValue* config_entries = pwa_table->FindDict(kPoliciesKey);
  ASSERT_TRUE(config_entries);
  const base::DictValue* pwa_config =
      config_entries->FindDict("pwa_config_key");
  ASSERT_TRUE(pwa_config);
  EXPECT_THAT(pwa_config->FindString("value"), Pointee(Eq("pwa_config_val")));

  VerifyProviderNames(provider->GetNames(), pwa_scope, kTestPwaAppName,
                      {"pwa_config_key"});
}

TEST_F(WebAppManagedConfigurationValueProviderTest,
       GetValues_ReturnsMultipleSectionsForMultiplePwasOnSameOrigin) {
  const GURL docs_url("https://docs.example.com/document/index.html");
  const GURL sheets_url("https://docs.example.com/spreadsheets/index.html");
  const std::string docs_scope = "https://docs.example.com/document/";
  const std::string sheets_scope = "https://docs.example.com/spreadsheets/";
  const url::Origin shared_origin = url::Origin::Create(docs_url);
  const std::string serialized_origin = shared_origin.Serialize();

  web_app::test::InstallDummyWebApp(profile_.get(), "Docs App", docs_url);
  web_app::test::InstallDummyWebApp(profile_.get(), "Sheets App", sheets_url);
  SetManagedConfigurationPref(shared_origin);

  auto provider =
      WebAppManagedConfigurationValueProvider::Create(profile_.get());
  ASSERT_TRUE(provider);

  base::DictValue config;
  config.Set("shared_config_key", "shared_config_val");
  managed_config_api()->SetConfigurationForTesting(shared_origin,
                                                   std::move(config));
  task_environment_.RunUntilIdle();

  base::DictValue values = provider->GetValues();

  const base::DictValue* docs_table = values.FindDict(docs_scope);
  ASSERT_TRUE(docs_table);
  EXPECT_THAT(docs_table->FindString(kNameKey), Pointee(Eq("Docs App")));
  EXPECT_THAT(docs_table->FindString(kIdKey), Pointee(Eq(serialized_origin)));

  const base::DictValue* sheets_table = values.FindDict(sheets_scope);
  ASSERT_TRUE(sheets_table);
  EXPECT_THAT(sheets_table->FindString(kNameKey), Pointee(Eq("Sheets App")));
  EXPECT_THAT(sheets_table->FindString(kIdKey), Pointee(Eq(serialized_origin)));

  base::DictValue names = provider->GetNames();
  VerifyProviderNames(names, docs_scope, "Docs App", {"shared_config_key"});
  VerifyProviderNames(names, sheets_scope, "Sheets App", {"shared_config_key"});
}

TEST_F(WebAppManagedConfigurationValueProviderTest,
       GetValues_ReturnsUninstalledOriginManagedConfiguration) {
  const url::Origin uninstalled_origin =
      url::Origin::Create(GURL("https://uninstalled-app.example.com"));
  const std::string serialized_origin = uninstalled_origin.Serialize();

  SetManagedConfigurationPref(uninstalled_origin);

  auto provider =
      WebAppManagedConfigurationValueProvider::Create(profile_.get());
  ASSERT_TRUE(provider);

  base::DictValue config;
  config.Set("uninstalled_config_key", true);
  managed_config_api()->SetConfigurationForTesting(uninstalled_origin,
                                                   std::move(config));
  task_environment_.RunUntilIdle();

  base::DictValue values = provider->GetValues();
  const base::DictValue* origin_table = values.FindDict(serialized_origin);
  ASSERT_TRUE(origin_table);
  EXPECT_THAT(origin_table->FindString(kNameKey), Pointee(Eq("")));
  EXPECT_THAT(origin_table->FindString(kIdKey), Pointee(Eq(serialized_origin)));
  EXPECT_EQ(origin_table->FindBool("isExtension"), false);
  EXPECT_EQ(origin_table->FindBool("isWebApp"), true);

  VerifyProviderNames(provider->GetNames(), serialized_origin, "",
                      {"uninstalled_config_key"});
}

TEST_F(WebAppManagedConfigurationValueProviderTest,
       GetValues_DynamicallyUpdatedOnUninstall) {
  web_app::IsolatedWebAppUrlInfo url_info = InstallTestIwa();
  const std::string origin_id = url_info.origin().Serialize();
  const std::string scope_key = url_info.origin().GetURL().spec();
  SetManagedConfigurationPref(url_info.origin());

  auto provider =
      WebAppManagedConfigurationValueProvider::Create(profile_.get());
  ASSERT_TRUE(provider);

  base::DictValue config;
  config.Set("config_key1", "config_val1");
  managed_config_api()->SetConfigurationForTesting(url_info.origin(),
                                                   std::move(config));
  task_environment_.RunUntilIdle();

  ASSERT_TRUE(provider->GetValues().FindDict(scope_key));
  EXPECT_THAT(provider->GetValues().FindDict(scope_key)->FindString(kNameKey),
              Pointee(Eq(kTestIwaAppName)));

  auto* web_app_provider = web_app::WebAppProvider::GetForTest(profile_.get());
  {
    web_app::ScopedRegistryUpdate update =
        web_app_provider->sync_bridge_unsafe().BeginUpdate();
    update->DeleteApp(url_info.app_id());
  }
  web_app_provider->install_manager().NotifyWebAppUninstalled(
      url_info.app_id(), webapps::WebappUninstallSource::kAppMenu);
  task_environment_.RunUntilIdle();

  base::DictValue values = provider->GetValues();
  const base::DictValue* uninstalled_table = values.FindDict(origin_id);
  ASSERT_TRUE(uninstalled_table);
  EXPECT_THAT(uninstalled_table->FindString(kNameKey), Pointee(Eq("")));
  VerifyProviderNames(provider->GetNames(), origin_id, "", {"config_key1"});
}

TEST_F(WebAppManagedConfigurationValueProviderTest,
       ObserverNotifiedOnManagedConfigurationChange) {
  web_app::IsolatedWebAppUrlInfo url_info = InstallTestIwa();
  SetManagedConfigurationPref(url_info.origin());

  auto provider =
      WebAppManagedConfigurationValueProvider::Create(profile_.get());
  ASSERT_TRUE(provider);

  TestPolicyValueProviderObserver observer;
  provider->AddObserver(&observer);

  base::DictValue config;
  config.Set("config_key1", "config_val1");
  managed_config_api()->SetConfigurationForTesting(url_info.origin(),
                                                   std::move(config));
  task_environment_.RunUntilIdle();

  EXPECT_GE(observer.policy_values_changed_count(), 1);

  provider->RemoveObserver(&observer);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace

}  // namespace policy
