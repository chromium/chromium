// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/download/download_auto_open_policy_handler.h"

#include <string>
#include <utility>

#include "base/values.h"
#include "chrome/common/pref_names.h"
#include "components/policy/core/browser/policy_error_map.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/core/common/schema.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_value_map.h"
#include "components/strings/grit/components_strings.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace {

policy::Schema GetChromeSchema() {
  return policy::Schema::Wrap(policy::GetChromeSchemaData());
}

void SetAutoOpenFileTypesPolicy(policy::PolicyMap* policies,
                                base::Value value) {
  policies->Set(policy::key::kAutoOpenFileTypes, policy::POLICY_LEVEL_MANDATORY,
                policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
                std::move(value), nullptr);
}

TEST(DownloadAutoOpenPolicyHandlerTest, ValidExtensions) {
  DownloadAutoOpenPolicyHandler handler(GetChromeSchema());
  policy::PolicyMap policies;
  SetAutoOpenFileTypesPolicy(
      &policies, base::Value(base::ListValue().Append("txt").Append("pdf")));

  policy::PolicyErrorMap errors;
  EXPECT_TRUE(handler.CheckPolicySettings(policies, &errors));
  EXPECT_TRUE(errors.empty());

  PrefValueMap prefs;
  handler.ApplyPolicySettings(policies, &prefs);
  const base::Value* pref_value = nullptr;
  ASSERT_TRUE(
      prefs.GetValue(prefs::kDownloadExtensionsToOpenByPolicy, &pref_value));
  ASSERT_TRUE(pref_value->is_list());
  EXPECT_EQ(pref_value->GetList(),
            base::ListValue().Append("txt").Append("pdf"));
}

TEST(DownloadAutoOpenPolicyHandlerTest, InvalidExtensionsFilteredAndReported) {
  DownloadAutoOpenPolicyHandler handler(GetChromeSchema());
  policy::PolicyMap policies;
  SetAutoOpenFileTypesPolicy(
      &policies,
      base::Value(base::ListValue().Append("").Append(".exe").Append("txt")));

  policy::PolicyErrorMap errors;
  EXPECT_TRUE(handler.CheckPolicySettings(policies, &errors));
  EXPECT_EQ(errors.GetErrors(policy::key::kAutoOpenFileTypes).size(), 2u);
  const std::u16string expected_error =
      l10n_util::GetStringUTF16(IDS_POLICY_INVALID_FILE_EXTENSION_ERROR);
  EXPECT_EQ(
      errors.GetErrorMessages(policy::key::kAutoOpenFileTypes),
      l10n_util::GetStringFUTF16(IDS_POLICY_ERROR_WITH_PATH,
                                 u"AutoOpenFileTypes[0]", expected_error) +
          u"\n" +
          l10n_util::GetStringFUTF16(IDS_POLICY_ERROR_WITH_PATH,
                                     u"AutoOpenFileTypes[1]", expected_error));

  PrefValueMap prefs;
  handler.ApplyPolicySettings(policies, &prefs);
  const base::Value* pref_value = nullptr;
  ASSERT_TRUE(
      prefs.GetValue(prefs::kDownloadExtensionsToOpenByPolicy, &pref_value));
  ASSERT_TRUE(pref_value->is_list());
  EXPECT_EQ(pref_value->GetList(), base::ListValue().Append("txt"));
}

TEST(DownloadAutoOpenPolicyHandlerTest, NonListValueRejected) {
  DownloadAutoOpenPolicyHandler handler(GetChromeSchema());
  policy::PolicyMap policies;
  SetAutoOpenFileTypesPolicy(&policies, base::Value("txt"));

  policy::PolicyErrorMap errors;
  EXPECT_FALSE(handler.CheckPolicySettings(policies, &errors));

  PrefValueMap prefs;
  handler.ApplyPolicySettings(policies, &prefs);
  EXPECT_FALSE(
      prefs.GetValue(prefs::kDownloadExtensionsToOpenByPolicy, nullptr));
}

TEST(DownloadAutoOpenPolicyHandlerTest, UnsetPolicy) {
  DownloadAutoOpenPolicyHandler handler(GetChromeSchema());
  policy::PolicyMap policies;

  policy::PolicyErrorMap errors;
  EXPECT_FALSE(handler.CheckPolicySettings(policies, &errors));
  EXPECT_TRUE(errors.empty());

  PrefValueMap prefs;
  handler.ApplyPolicySettings(policies, &prefs);
  EXPECT_FALSE(
      prefs.GetValue(prefs::kDownloadExtensionsToOpenByPolicy, nullptr));
}

TEST(DownloadAutoOpenPolicyHandlerTest, MixedNonStringEntryRejected) {
  DownloadAutoOpenPolicyHandler handler(GetChromeSchema());
  policy::PolicyMap policies;
  SetAutoOpenFileTypesPolicy(
      &policies, base::Value(base::ListValue().Append(123).Append("txt")));

  policy::PolicyErrorMap errors;
  EXPECT_FALSE(handler.CheckPolicySettings(policies, &errors));
  EXPECT_TRUE(errors.empty());

  PrefValueMap prefs;
  handler.ApplyPolicySettings(policies, &prefs);
  EXPECT_FALSE(
      prefs.GetValue(prefs::kDownloadExtensionsToOpenByPolicy, nullptr));
}

TEST(DownloadAutoOpenPolicyHandlerTest, AllInvalidExtensionsWriteEmptyList) {
  DownloadAutoOpenPolicyHandler handler(GetChromeSchema());
  policy::PolicyMap policies;
  SetAutoOpenFileTypesPolicy(
      &policies, base::Value(base::ListValue().Append("").Append(".exe")));

  policy::PolicyErrorMap errors;
  EXPECT_TRUE(handler.CheckPolicySettings(policies, &errors));
  EXPECT_EQ(errors.GetErrors(policy::key::kAutoOpenFileTypes).size(), 2u);

  PrefValueMap prefs;
  handler.ApplyPolicySettings(policies, &prefs);
  const base::Value* pref_value = nullptr;
  ASSERT_TRUE(
      prefs.GetValue(prefs::kDownloadExtensionsToOpenByPolicy, &pref_value));
  ASSERT_TRUE(pref_value->is_list());
  EXPECT_TRUE(pref_value->GetList().empty());
}

}  // namespace
