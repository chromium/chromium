// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/policy/alternative_browser_policy_handler.h"

#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/with_feature_override.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_switcher/browser_switcher_prefs.h"
#include "components/policy/core/browser/policy_error_map.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/strings/grit/components_strings.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

namespace policy {

namespace {

std::u16string FormatPathError(const std::u16string& path,
                               const std::u16string& msg) {
  return l10n_util::GetStringFUTF16(
      IDS_POLICY_ERROR_WITH_PATH,
      base::ASCIIToUTF16(key::kAlternativeBrowserParameters) + path, msg);
}

}  // namespace

class AlternativeBrowserPolicyHandlerTest
    : public base::test::WithFeatureOverride,
      public testing::Test {
 protected:
  AlternativeBrowserPolicyHandlerTest()
      : base::test::WithFeatureOverride(kRestrictLbsCloudPolicies) {}

  void ExpectAllowed(SimplePolicyHandler& handler,
                     PolicyScope scope,
                     PolicySource source,
                     base::Value value) {
    policies_.Set(handler.policy_name(), POLICY_LEVEL_MANDATORY, scope, source,
                  std::move(value), nullptr);
    PolicyErrorMap errors;
    EXPECT_TRUE(handler.CheckPolicySettings(policies_, &errors));
    EXPECT_TRUE(errors.empty());
  }

  void ExpectRestricted(SimplePolicyHandler& handler,
                        base::Value value,
                        const std::u16string& expected_error) {
    policies_.Set(handler.policy_name(), POLICY_LEVEL_MANDATORY,
                  POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD, std::move(value),
                  nullptr);
    PolicyErrorMap errors;
    EXPECT_EQ(handler.CheckPolicySettings(policies_, &errors),
              !IsParamFeatureEnabled());
    EXPECT_EQ(errors.GetErrorMessages(handler.policy_name()),
              IsParamFeatureEnabled() ? expected_error : std::u16string());
  }

  PolicyMap policies_;
  AlternativeBrowserPathPolicyHandler path_handler_{
      key::kAlternativeBrowserPath,
      browser_switcher::prefs::kAlternativeBrowserPath};
  AlternativeBrowserParametersPolicyHandler params_handler_{
      key::kAlternativeBrowserParameters,
      browser_switcher::prefs::kAlternativeBrowserParameters};
};

TEST_P(AlternativeBrowserPolicyHandlerTest, CloudUserBrowserPaths) {
  for (const char* preset :
       {"", "${chrome}", "${firefox}", "${opera}",
#if BUILDFLAG(IS_WIN)
        "${ie}", "${edge}", "${safari}",
        "C:\\Program Files\\Internet Explorer\\iexplore.exe"
#elif BUILDFLAG(IS_MAC)
        "${edge}", "${safari}"
#endif
       }) {
    ExpectAllowed(path_handler_, POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD,
                  base::Value(preset));
  }

  const auto format_err =
      l10n_util::GetStringUTF16(IDS_POLICY_VALUE_FORMAT_ERROR);
  for (const char* bad : {"${EDGE}", "C:\\Program Files\\evil.exe",
#if !BUILDFLAG(IS_WIN)
                          "${ie}"
#endif
       }) {
    ExpectRestricted(path_handler_, base::Value(bad), format_err);
  }
}

TEST_P(AlternativeBrowserPolicyHandlerTest, CloudUserParameters) {
  ExpectAllowed(params_handler_, POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD,
                base::Value(base::ListValue()
                                .Append("--no-first-run")
                                .Append("--no-default-browser-check")
                                .Append("${url}")));

  const auto format_err =
      l10n_util::GetStringUTF16(IDS_POLICY_VALUE_FORMAT_ERROR);
  ExpectRestricted(
      params_handler_,
      base::Value(base::ListValue().Append("--renderer-cmd-prefix=evil")),
      FormatPathError(u"[0]", format_err));

  if (IsParamFeatureEnabled()) {
    ExpectRestricted(
        params_handler_,
        base::Value(base::ListValue()
                        .Append("--no-first-run")
                        .Append(123)
                        .Append("--evil")),
        FormatPathError(u"[1]", l10n_util::GetStringFUTF16(
                                    IDS_POLICY_TYPE_ERROR, u"string")) +
            u"\n" + FormatPathError(u"[2]", format_err));
  }
}

TEST_P(AlternativeBrowserPolicyHandlerTest, UnrestrictedSourcesAndAffiliation) {
  for (auto [scope, source] :
       {std::pair{POLICY_SCOPE_USER, POLICY_SOURCE_PLATFORM},
        std::pair{POLICY_SCOPE_MACHINE, POLICY_SOURCE_CLOUD}}) {
    ExpectAllowed(path_handler_, scope, source,
                  base::Value("/usr/bin/custom-browser"));
    ExpectAllowed(params_handler_, scope, source,
                  base::Value(base::ListValue().Append("--custom-flag=1")));
  }

  policies_.SetUserAffiliationIds({"org-a"});
  policies_.SetDeviceAffiliationIds({"org-a"});
  ExpectAllowed(path_handler_, POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD,
                base::Value("/usr/bin/custom-browser"));
  ExpectAllowed(params_handler_, POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD,
                base::Value(base::ListValue().Append("--custom-flag=1")));

  policies_.SetDeviceAffiliationIds({"org-b"});
  ExpectRestricted(path_handler_, base::Value("/usr/bin/custom-browser"),
                   l10n_util::GetStringUTF16(IDS_POLICY_VALUE_FORMAT_ERROR));
  ExpectRestricted(
      params_handler_, base::Value(base::ListValue().Append("--custom-flag=1")),
      FormatPathError(
          u"[0]", l10n_util::GetStringUTF16(IDS_POLICY_VALUE_FORMAT_ERROR)));
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(AlternativeBrowserPolicyHandlerTest);

TEST(AlternativeBrowserPolicyHandlerNoFeatureListTest,
     FailsClosedWithoutCrash) {
  auto feature_list = base::FeatureList::ClearInstanceForTesting();
  AlternativeBrowserPathPolicyHandler path_handler(
      key::kAlternativeBrowserPath,
      browser_switcher::prefs::kAlternativeBrowserPath);

  PolicyMap policies;
  policies.Set(key::kAlternativeBrowserPath, POLICY_LEVEL_MANDATORY,
               POLICY_SCOPE_MACHINE, POLICY_SOURCE_CLOUD,
               base::Value("/usr/bin/custom-browser"), nullptr);
  PolicyErrorMap errors;
  EXPECT_TRUE(path_handler.CheckPolicySettings(policies, &errors));
  EXPECT_TRUE(errors.empty());

  policies.Set(key::kAlternativeBrowserPath, POLICY_LEVEL_MANDATORY,
               POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD,
               base::Value("/usr/bin/custom-browser"), nullptr);
  EXPECT_FALSE(path_handler.CheckPolicySettings(policies, &errors));
  EXPECT_EQ(errors.GetErrorMessages(key::kAlternativeBrowserPath),
            l10n_util::GetStringUTF16(IDS_POLICY_VALUE_FORMAT_ERROR));

  base::FeatureList::RestoreInstanceForTesting(std::move(feature_list));
}

}  // namespace policy
