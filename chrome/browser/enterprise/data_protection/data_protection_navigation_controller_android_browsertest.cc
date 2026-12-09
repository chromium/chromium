// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/data_protection/data_protection_navigation_controller.h"

#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/enterprise/data_protection/network_request_toast.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/android/android_browser_test.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_data_protection {

namespace {

constexpr char kTabDomainNetworkRequestPolicy[] = R"({
  "audit": {
    "tab_domain": ["foo.com"],
    "request_domain": ["bar.org"]
  },
  "tags": ["dlp"]
})";

}  // namespace

class DataProtectionNavigationControllerAndroidBrowserTest
    : public AndroidBrowserTest {
 public:
  DataProtectionNavigationControllerAndroidBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(
        enterprise_connectors::kEnableAuditOnlyNetworkRequestConnector);
  }

  void SetUp() override {
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
    // Mark the browser as managed so Android TabFeatures attaches
    // DataProtectionNavigationController to tabs.
    policy::PolicyMap policies;
    policies.Set("test-policy", policy::POLICY_LEVEL_MANDATORY,
                 policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_PLATFORM,
                 base::Value("value"), nullptr);
    policy_provider_.UpdateChromePolicy(policies);
    AndroidBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    AndroidBrowserTest::SetUpOnMainThread();
    ASSERT_TRUE(content::WaitForLoadStop(web_contents()));
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
    ASSERT_TRUE(
        DataProtectionNavigationController::FromWebContents(web_contents()));
  }

  void TearDownOnMainThread() override {
    policy::SetDMTokenForTesting(policy::DMToken::CreateEmptyToken());
    AndroidBrowserTest::TearDownOnMainThread();
  }

  content::WebContents* web_contents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  Profile* profile() {
    return Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  }

  void SetNetworkRequestPolicy(const char* policy) {
    enterprise_connectors::test::SetAnalysisConnector(
        profile()->GetPrefs(),
        enterprise_connectors::AnalysisConnector::NETWORK_REQUEST, policy);
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
};

IN_PROC_BROWSER_TEST_F(DataProtectionNavigationControllerAndroidBrowserTest,
                       ShowsToastOnceOnFirstMatchingPage) {
  SetNetworkRequestPolicy(kTabDomainNetworkRequestPolicy);

  EXPECT_FALSE(HasShownNetworkRequestToast(profile()));

  // Non-matching domain should not trigger the toast.
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_test_server()->GetURL("other.com", "/title1.html")));
  EXPECT_FALSE(HasShownNetworkRequestToast(profile()));

  // First matching page should trigger the toast.
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_test_server()->GetURL("foo.com", "/title1.html")));
  EXPECT_TRUE(HasShownNetworkRequestToast(profile()));

  // Subsequent navigation to a matching page should remain a no-op.
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_test_server()->GetURL("foo.com", "/title2.html")));
  EXPECT_TRUE(HasShownNetworkRequestToast(profile()));
}

IN_PROC_BROWSER_TEST_F(DataProtectionNavigationControllerAndroidBrowserTest,
                       RequestDomainOnlyPolicySkipsExemptAndErrorPages) {
  SetNetworkRequestPolicy(R"({
    "audit": {
      "request_domain": ["bar.org"]
    },
    "tags": ["dlp"]
  })");

  // Exempt chrome://, chrome-native://, and error pages should not show the
  // toast.
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL("chrome://version")));
  EXPECT_FALSE(HasShownNetworkRequestToast(profile()));

  ASSERT_TRUE(
      content::NavigateToURL(web_contents(), GURL("chrome-native://newtab/")));
  EXPECT_FALSE(HasShownNetworkRequestToast(profile()));

  EXPECT_FALSE(content::NavigateToURL(
      web_contents(),
      embedded_test_server()->GetURL("foo.com", "/close-socket")));
  EXPECT_FALSE(HasShownNetworkRequestToast(profile()));

  // The first regular web page can trigger the policy and shows the toast.
  ASSERT_TRUE(content::NavigateToURL(
      web_contents(),
      embedded_test_server()->GetURL("other.com", "/title1.html")));
  EXPECT_TRUE(HasShownNetworkRequestToast(profile()));
}

}  // namespace enterprise_data_protection
