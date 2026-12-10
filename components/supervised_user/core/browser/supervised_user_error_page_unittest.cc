// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/supervised_user/core/browser/supervised_user_error_page.h"

#include <optional>
#include <vector>

#include "base/i18n/language_tag.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "components/grit/components_resources.h"
#include "components/strings/grit/components_strings.h"
#include "components/supervised_user/core/browser/custodian.h"
#include "components/supervised_user/core/browser/supervised_user_utils.h"
#include "components/supervised_user/core/common/features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest-param-test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/resource/resource_bundle.h"

namespace supervised_user {
namespace {

struct InterstitialMessageIDTestParameter {
  FilteringBehaviorReason reason;
  int expected_result;
};

class SupervisedUserErrorPageTest_GetInterstitialMessageID
    : public ::testing::TestWithParam<InterstitialMessageIDTestParameter> {};

TEST_P(SupervisedUserErrorPageTest_GetInterstitialMessageID,
       GetInterstitialMessageID) {
  InterstitialMessageIDTestParameter param = GetParam();
  EXPECT_EQ(param.expected_result, GetInterstitialMessageID(param.reason))
      << "reason = " << int(param.reason);
}

InterstitialMessageIDTestParameter interstitial_message_id_test_params[] = {
    {FilteringBehaviorReason::DEFAULT,
     IDS_SUPERVISED_USER_INTERSTITIAL_MESSAGE_BLOCK_ALL},
    {FilteringBehaviorReason::ASYNC_CHECKER,
     IDS_SUPERVISED_USER_INTERSTITIAL_MESSAGE_SAFE_SITES},
    {FilteringBehaviorReason::MANUAL,
     IDS_SUPERVISED_USER_INTERSTITIAL_MESSAGE_MANUAL},
};

INSTANTIATE_TEST_SUITE_P(
    GetInterstitialMessageIDParameterized,
    SupervisedUserErrorPageTest_GetInterstitialMessageID,
    ::testing::ValuesIn(interstitial_message_id_test_params));

struct BuildHtmlTestParameter {
  bool allow_access_requests;
  std::optional<Custodian> custodian;
  std::optional<Custodian> second_custodian;
  FilteringBehaviorReason reason;
};

class SupervisedUserErrorPageTest_BuildHtml
    : public ::testing::TestWithParam<BuildHtmlTestParameter> {
 protected:
  void VerifyCustodianInfo() {
    // The custodian info will also be available for the V3 interstitial
    // page but it will not be immediately visible.
    EXPECT_THAT(html_error_page_,
                testing::HasSubstr(GetParam().custodian->profile_image_url()));
    EXPECT_THAT(html_error_page_,
                testing::HasSubstr(GetParam().custodian->name()));
    EXPECT_THAT(html_error_page_,
                testing::HasSubstr(GetParam().custodian->email_address()));
    if (GetParam().second_custodian.has_value()) {
      EXPECT_THAT(
          html_error_page_,
          testing::HasSubstr(GetParam().second_custodian->profile_image_url()));
      EXPECT_THAT(html_error_page_,
                  testing::HasSubstr(GetParam().second_custodian->name()));
      EXPECT_THAT(
          html_error_page_,
          testing::HasSubstr(GetParam().second_custodian->email_address()));
    }
  }

  void VerifyInterstitialButtons() {
    // These strings are used for button always present in the DOM, but only
    // visible when local web approvals is enabled or when the request is
    // sent.
    EXPECT_THAT(html_error_page_,
                testing::HasSubstr(l10n_util::GetStringUTF8(
                    IDS_BLOCK_INTERSTITIAL_ASK_IN_PERSON_BUTTON)));
    EXPECT_THAT(html_error_page_,
                testing::HasSubstr(l10n_util::GetStringUTF8(
                    IDS_BLOCK_INTERSTITIAL_ASK_IN_A_MESSAGE_BUTTON)));
    EXPECT_THAT(
        html_error_page_,
        testing::HasSubstr(l10n_util::GetStringUTF8(IDS_REQUEST_SENT_OK)));
  }

  std::string html_error_page_;
};

TEST_P(SupervisedUserErrorPageTest_BuildHtml, BuildHtml) {
  BuildHtmlTestParameter param = GetParam();
  base::test::ScopedFeatureList scoped_feature_list_;

  std::vector<base::test::FeatureRef> enabled_features = {
      supervised_user::kLocalWebApprovals};
  scoped_feature_list_.InitWithFeatures(enabled_features, {});

  // BuildErrorPageHtml should returns the original HTML (with $i18n{}
  // replacements) plus scripts that plug values into it. The test can't
  // easily check that the scripts are correct, but can check that the output
  // contains the expected values.
  html_error_page_ = BuildErrorPageHtmlWithApprovals(
      AllowAccessRequests(param.allow_access_requests), param.custodian,
      param.second_custodian, base::i18n::GetKnownLanguageTag("en-US"),
      {.reason = param.reason});

  VerifyCustodianInfo();

  VerifyInterstitialButtons();

  // Messages containing parameters aren't tested since they get modified
  // before they are added to the result.
  if (param.allow_access_requests) {
    EXPECT_THAT(html_error_page_, testing::HasSubstr(l10n_util::GetStringUTF8(
                                      IDS_CHILD_BLOCK_INTERSTITIAL_HEADER)));
    EXPECT_THAT(html_error_page_, testing::HasSubstr(l10n_util::GetStringUTF8(
                                      GetInterstitialMessageID(param.reason))));
    EXPECT_THAT(html_error_page_,
                testing::Not(testing::HasSubstr(l10n_util::GetStringUTF8(
                    IDS_BLOCK_INTERSTITIAL_HEADER_ACCESS_REQUESTS_DISABLED))));
  } else {
    EXPECT_THAT(html_error_page_,
                testing::Not(testing::HasSubstr(l10n_util::GetStringUTF8(
                    IDS_CHILD_BLOCK_INTERSTITIAL_HEADER))));
    EXPECT_THAT(html_error_page_,
                testing::HasSubstr(l10n_util::GetStringUTF8(
                    IDS_BLOCK_INTERSTITIAL_HEADER_ACCESS_REQUESTS_DISABLED)));
  }

  EXPECT_THAT(html_error_page_,
              testing::HasSubstr(l10n_util::GetStringUTF8(
                  IDS_CHILD_BLOCK_INTERSTITIAL_WAITING_APPROVAL_MESSAGE)));
  if (param.second_custodian.has_value()) {
    EXPECT_THAT(
        html_error_page_,
        testing::HasSubstr(l10n_util::GetStringUTF8(
            IDS_CHILD_BLOCK_INTERSTITIAL_WAITING_APPROVAL_DESCRIPTION_MULTI_PARENT)));
  } else {
    EXPECT_THAT(
        html_error_page_,
        testing::HasSubstr(l10n_util::GetStringUTF8(
            IDS_CHILD_BLOCK_INTERSTITIAL_WAITING_APPROVAL_DESCRIPTION_SINGLE_PARENT)));
  }
}

std::vector<BuildHtmlTestParameter> GetBuildHtmlTestParameters() {
  return {
      {true, Custodian("custodian", "custodian_email", "url1"), std::nullopt,
       FilteringBehaviorReason::DEFAULT},
      {true, Custodian("custodian", "custodian_email", "url1"),
       Custodian("custodian2", "custodian2_email", "url2"),
       FilteringBehaviorReason::DEFAULT},
      {false, Custodian("custodian", "custodian_email", "url1"),
       Custodian("custodian2", "custodian2_email", "url2"),
       FilteringBehaviorReason::DEFAULT},
      {false, Custodian("custodian", "custodian_email", "url1"),
       Custodian("custodian2", "custodian2_email", "url2"),
       FilteringBehaviorReason::DEFAULT},
      {true, Custodian("custodian", "custodian_email", "url1"),
       Custodian("custodian2", "custodian2_email", "url2"),
       FilteringBehaviorReason::DEFAULT},
      {true, Custodian("custodian", "custodian_email", "url1"),
       Custodian("custodian2", "custodian2_email", "url2"),
       FilteringBehaviorReason::ASYNC_CHECKER},
      {true, Custodian("custodian", "custodian_email", "url1"),
       Custodian("custodian2", "custodian2_email", "url2"),
       FilteringBehaviorReason::MANUAL},
  };
}

INSTANTIATE_TEST_SUITE_P(BuildHtmlParameterized,
                         SupervisedUserErrorPageTest_BuildHtml,
                         ::testing::ValuesIn(GetBuildHtmlTestParameters()));

TEST(SupervisedUserErrorPageTest, LocalWebApprovalsDisabledWhenUnsupported) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {supervised_user::kLocalWebApprovals,
       supervised_user::kAllowSubframeLocalWebApprovals},
      {});

  Custodian custodian("custodian", "custodian_email", "url1");

  for (bool is_main_frame : {true, false}) {
    SCOPED_TRACE(is_main_frame ? "main frame" : "subframe");
    // On unbranded Android builds, `IsLocalWebApprovalsEnabled()` returns false
    // even when `kLocalWebApprovals` is enabled, while subframe support only
    // depends on `kAllowSubframeLocalWebApprovals`.
    const bool expected_when_supported =
        is_main_frame ? IsLocalWebApprovalsEnabled()
                      : IsLocalWebApprovalsEnabledForSubframes();
#if BUILDFLAG(IS_ANDROID)
    if (!is_main_frame) {
      ASSERT_TRUE(expected_when_supported);
    }
#else
    ASSERT_TRUE(expected_when_supported);
#endif

    // Omitting `is_local_web_approvals_supported` defaults to true.
    const base::i18n::LanguageTag kLocale =
        base::i18n::GetKnownLanguageTag("en-US");
    std::string default_html = BuildErrorPageHtmlWithApprovals(
        AllowAccessRequests(true), custodian, std::nullopt, kLocale,
        {.reason = FilteringBehaviorReason::DEFAULT,
         .is_main_frame = is_main_frame});
    EXPECT_THAT(
        default_html,
        testing::HasSubstr(expected_when_supported
                               ? "\"isLocalWebApprovalsEnabled\":true"
                               : "\"isLocalWebApprovalsEnabled\":false"));

    std::string supported_html = BuildErrorPageHtmlWithApprovals(
        AllowAccessRequests(true), custodian, std::nullopt, kLocale,
        {.reason = FilteringBehaviorReason::DEFAULT,
         .is_main_frame = is_main_frame,
         .is_local_web_approvals_supported = true});
    EXPECT_THAT(
        supported_html,
        testing::HasSubstr(expected_when_supported
                               ? "\"isLocalWebApprovalsEnabled\":true"
                               : "\"isLocalWebApprovalsEnabled\":false"));

    std::string unsupported_html = BuildErrorPageHtmlWithApprovals(
        AllowAccessRequests(true), custodian, std::nullopt, kLocale,
        {.reason = FilteringBehaviorReason::DEFAULT,
         .is_main_frame = is_main_frame,
         .is_local_web_approvals_supported = false});
    EXPECT_THAT(unsupported_html,
                testing::HasSubstr("\"isLocalWebApprovalsEnabled\":false"));
  }
}

}  // namespace
}  // namespace supervised_user
