// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/content_settings/core/browser/auto_select_certificate_policy_handler.h"

#include <utility>

#include "base/values.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/policy/core/browser/policy_error_map.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/core/common/schema.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_value_map.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content_settings {
namespace {

class AutoSelectCertificatePolicyHandlerTest : public testing::Test {
 protected:
  AutoSelectCertificatePolicyHandlerTest()
      : handler_(policy::Schema::Wrap(policy::GetChromeSchemaData())) {}

  void SetPolicy(base::Value value) {
    policies_.Set(policy::key::kAutoSelectCertificateForUrls,
                  policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                  policy::POLICY_SOURCE_CLOUD, std::move(value), nullptr);
  }

  AutoSelectCertificatePolicyHandler handler_;
  policy::PolicyMap policies_;
  policy::PolicyErrorMap errors_;
  PrefValueMap prefs_;
};

TEST_F(AutoSelectCertificatePolicyHandlerTest, UnsetPolicyLeavesPrefUnset) {
  EXPECT_TRUE(handler_.CheckPolicySettings(policies_, &errors_));
  EXPECT_TRUE(errors_.empty());
  handler_.ApplyPolicySettings(policies_, &prefs_);

  base::Value* pref_value = nullptr;
  EXPECT_FALSE(prefs_.GetValue(prefs::kManagedAutoSelectCertificateForUrls,
                               &pref_value));
}

TEST_F(AutoSelectCertificatePolicyHandlerTest, ValidRulesParsedToDicts) {
  base::ListValue policy_list;
  policy_list.Append(
      R"({"pattern":"https://example.com","filter":{"ISSUER":{"CN":"CA 1"}}})");
  // Trailing commas remain accepted for backward compatibility.
  policy_list.Append(R"({"pattern":"https://other.test",)"
                     R"("filter":{"SUBJECT":{"CN":"User",}},})");
  SetPolicy(base::Value(std::move(policy_list)));

  EXPECT_TRUE(handler_.CheckPolicySettings(policies_, &errors_));
  EXPECT_TRUE(errors_.empty());
  handler_.ApplyPolicySettings(policies_, &prefs_);

  base::Value* pref_value = nullptr;
  ASSERT_TRUE(prefs_.GetValue(prefs::kManagedAutoSelectCertificateForUrls,
                              &pref_value));
  ASSERT_TRUE(pref_value->is_list());
  const base::ListValue& list = pref_value->GetList();
  ASSERT_EQ(2u, list.size());
  ASSERT_TRUE(list[0].is_dict());
  EXPECT_EQ("https://example.com", list[0].GetDict().FindStr("pattern"));
  EXPECT_EQ("CA 1", list[0].GetDict().FindStrByDottedPath("filter.ISSUER.CN"));
  ASSERT_TRUE(list[1].is_dict());
  EXPECT_EQ("https://other.test", list[1].GetDict().FindStr("pattern"));
  EXPECT_EQ("User", list[1].GetDict().FindStrByDottedPath("filter.SUBJECT.CN"));
}

TEST_F(AutoSelectCertificatePolicyHandlerTest, DropsInvalidAndNonDictEntries) {
  base::ListValue policy_list;
  policy_list.Append(R"({"pattern":"https://valid.example.com",)"
                     R"("filter":{"ISSUER":{"CN":"CA"}}})");
  policy_list.Append("not valid json");
  policy_list.Append(R"(["a","json","list"])");
  policy_list.Append(R"("a json string")");
  policy_list.Append(42);
  SetPolicy(base::Value(std::move(policy_list)));

  EXPECT_TRUE(handler_.CheckPolicySettings(policies_, &errors_));
  EXPECT_FALSE(errors_.empty());
  handler_.ApplyPolicySettings(policies_, &prefs_);

  base::Value* pref_value = nullptr;
  ASSERT_TRUE(prefs_.GetValue(prefs::kManagedAutoSelectCertificateForUrls,
                              &pref_value));
  ASSERT_TRUE(pref_value->is_list());
  const base::ListValue& list = pref_value->GetList();
  ASSERT_EQ(1u, list.size());
  ASSERT_TRUE(list[0].is_dict());
  EXPECT_EQ("https://valid.example.com", list[0].GetDict().FindStr("pattern"));
}

TEST_F(AutoSelectCertificatePolicyHandlerTest, AllInvalidEntriesSetsEmptyList) {
  base::ListValue policy_list;
  policy_list.Append("not valid json");
  policy_list.Append(R"(["not a dict"])");
  SetPolicy(base::Value(std::move(policy_list)));

  EXPECT_TRUE(handler_.CheckPolicySettings(policies_, &errors_));
  EXPECT_FALSE(errors_.empty());
  handler_.ApplyPolicySettings(policies_, &prefs_);

  base::Value* pref_value = nullptr;
  ASSERT_TRUE(prefs_.GetValue(prefs::kManagedAutoSelectCertificateForUrls,
                              &pref_value));
  ASSERT_TRUE(pref_value->is_list());
  EXPECT_TRUE(pref_value->GetList().empty());
}

TEST_F(AutoSelectCertificatePolicyHandlerTest, NonListRootRejected) {
  SetPolicy(base::Value("not a list"));

  EXPECT_FALSE(handler_.CheckPolicySettings(policies_, &errors_));
  EXPECT_FALSE(errors_.empty());
  handler_.ApplyPolicySettings(policies_, &prefs_);

  base::Value* pref_value = nullptr;
  EXPECT_FALSE(prefs_.GetValue(prefs::kManagedAutoSelectCertificateForUrls,
                               &pref_value));
}

}  // namespace
}  // namespace content_settings
