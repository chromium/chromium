// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/security_interstitials/core/safe_browsing_loud_error_ui.h"

#include <memory>
#include <string>

#include "base/i18n/language_tag.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/security_interstitials/core/base_safe_browsing_error_ui.h"
#include "components/security_interstitials/core/controller_client.h"
#include "components/security_interstitials/core/metrics_helper.h"
#include "components/strings/grit/components_strings.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

namespace security_interstitials {
namespace {

class FakeControllerClient : public ControllerClient {
 public:
  FakeControllerClient()
      : ControllerClient(
            std::make_unique<MetricsHelper>(GURL("https://example.test/"),
                                            CreateReportDetails(),
                                            /*history_service=*/nullptr)) {}

  FakeControllerClient(const FakeControllerClient&) = delete;
  FakeControllerClient& operator=(const FakeControllerClient&) = delete;
  ~FakeControllerClient() override = default;

  bool CanLaunchDateAndTimeSettings() override { return false; }
  void LaunchDateAndTimeSettings() override {}
  void GoBack() override {}
  bool CanGoBack() override { return false; }
  bool CanGoBackBeforeNavigation() override { return false; }
  void GoBackAfterNavigationCommitted() override {}
  void Proceed() override {}
  void Reload() override {}
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
  void ShowCertificateViewer() override {}
#endif
  void OpenUrlInCurrentTab(const GURL& url) override {}
  void OpenUrlInNewForegroundTab(const GURL& url) override {}
  void OpenEnhancedProtectionSettings() override {}
#if BUILDFLAG(IS_ANDROID)
  void OpenAdvancedProtectionSettings() override {}
#endif
  PrefService* GetPrefService() override { return nullptr; }
  const base::i18n::LanguageTag& GetApplicationLocale() const override {
    return locale_;
  }

 protected:
  const std::string GetExtendedReportingPrefName() const override {
    return std::string();
  }

 private:
  static MetricsHelper::ReportDetails CreateReportDetails() {
    MetricsHelper::ReportDetails details;
    details.metric_prefix = "phishing";
    return details;
  }

  const base::i18n::LanguageTag locale_ =
      base::i18n::GetKnownLanguageTag("en-US");
};

BaseSafeBrowsingErrorUI::SBErrorDisplayOptions MakeDisplayOptions(
    bool use_webview_strings) {
  return BaseSafeBrowsingErrorUI::SBErrorDisplayOptions(
      /*is_main_frame_load_pending=*/true,
      /*is_extended_reporting_opt_in_allowed=*/false,
      /*is_off_the_record=*/false,
      /*is_extended_reporting_enabled=*/false,
      /*is_extended_reporting_policy_managed=*/false,
      /*is_enhanced_protection_enabled=*/false,
      /*is_proceed_anyway_disabled=*/false,
      /*should_open_links_in_new_tab=*/false,
      /*always_show_back_to_safety=*/true,
      /*is_enhanced_protection_message_enabled=*/false,
      /*is_safe_browsing_managed=*/false,
      /*help_center_article_link=*/"cpn_safe_browsing", use_webview_strings);
}

base::DictValue PopulateStrings(
    BaseSafeBrowsingErrorUI::SBInterstitialReason reason,
    const BaseSafeBrowsingErrorUI::SBErrorDisplayOptions& display_options) {
  FakeControllerClient controller;
  SafeBrowsingLoudErrorUI error_ui(GURL("https://example.test/"), reason,
                                   display_options, "en-US", base::Time::Now(),
                                   &controller,
                                   /*created_prior_to_navigation=*/true);
  base::DictValue load_time_data;
  error_ui.PopulateStringsForHtml(load_time_data);
  return load_time_data;
}

struct InterstitialStringsTestCase {
  const char* name;
  BaseSafeBrowsingErrorUI::SBInterstitialReason reason;
  bool use_webview_strings;
  int expected_primary_id;
  int expected_explanation_id;
};

class SafeBrowsingLoudErrorUITest
    : public testing::TestWithParam<InterstitialStringsTestCase> {};

TEST_P(SafeBrowsingLoudErrorUITest, PopulatesExpectedStrings) {
  const InterstitialStringsTestCase& test_case = GetParam();
  base::DictValue load_time_data = PopulateStrings(
      test_case.reason, MakeDisplayOptions(test_case.use_webview_strings));
  EXPECT_EQ(load_time_data.FindStr("primaryParagraph"),
            l10n_util::GetStringUTF8(test_case.expected_primary_id));
  EXPECT_EQ(load_time_data.FindStr("explanationParagraph"),
            l10n_util::GetStringUTF8(test_case.expected_explanation_id));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SafeBrowsingLoudErrorUITest,
    testing::Values(
        InterstitialStringsTestCase{
            "MalwareDefault",
            BaseSafeBrowsingErrorUI::SB_REASON_MALWARE,
            /*use_webview_strings=*/false,
            IDS_MALWARE_V3_PRIMARY_PARAGRAPH,
            IDS_MALWARE_V3_EXPLANATION_PARAGRAPH,
        },
        InterstitialStringsTestCase{
            "HarmfulDefault",
            BaseSafeBrowsingErrorUI::SB_REASON_HARMFUL,
            /*use_webview_strings=*/false,
            IDS_HARMFUL_V3_PRIMARY_PARAGRAPH,
            IDS_HARMFUL_V3_EXPLANATION_PARAGRAPH,
        },
        InterstitialStringsTestCase{
            "PhishingDefault",
            BaseSafeBrowsingErrorUI::SB_REASON_PHISHING,
            /*use_webview_strings=*/false,
            IDS_PHISHING_V4_PRIMARY_PARAGRAPH,
            IDS_PHISHING_V4_EXPLANATION_PARAGRAPH,
        }
#if BUILDFLAG(IS_ANDROID)
        ,
        InterstitialStringsTestCase{
            "MalwareWebView",
            BaseSafeBrowsingErrorUI::SB_REASON_MALWARE,
            /*use_webview_strings=*/true,
            IDS_MALWARE_V3_PRIMARY_PARAGRAPH_WEBVIEW,
            IDS_MALWARE_V3_EXPLANATION_PARAGRAPH_WEBVIEW,
        },
        InterstitialStringsTestCase{
            "HarmfulWebView",
            BaseSafeBrowsingErrorUI::SB_REASON_HARMFUL,
            /*use_webview_strings=*/true,
            IDS_HARMFUL_V3_PRIMARY_PARAGRAPH_WEBVIEW,
            IDS_HARMFUL_V3_EXPLANATION_PARAGRAPH_WEBVIEW,
        },
        InterstitialStringsTestCase{
            "PhishingWebView",
            BaseSafeBrowsingErrorUI::SB_REASON_PHISHING,
            /*use_webview_strings=*/true,
            IDS_PHISHING_V4_PRIMARY_PARAGRAPH_WEBVIEW,
            IDS_PHISHING_V4_EXPLANATION_PARAGRAPH_WEBVIEW,
        }
#endif  // BUILDFLAG(IS_ANDROID)
        ),
    [](const testing::TestParamInfo<InterstitialStringsTestCase>& info) {
      return info.param.name;
    });

}  // namespace
}  // namespace security_interstitials
