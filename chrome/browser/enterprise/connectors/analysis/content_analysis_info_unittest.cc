// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/content_analysis_info.h"

#include <string>

#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "content/public/browser/web_contents.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace enterprise_connectors {
namespace {

constexpr char kFirstEmail[] = "first@example.com";
constexpr char kSecondEmail[] = "second@example.com";

// A Gmail URL whose account index selects the first signed-in account.
constexpr char kGmailFirstAccountUrl[] = "https://mail.google.com/mail/u/0/";

class TestContentAnalysisInfo : public ContentAnalysisInfo {
 public:
  TestContentAnalysisInfo(signin::IdentityManager* identity_manager,
                          content::WebContents* web_contents,
                          const GURL& tab_url)
      : identity_manager_(identity_manager),
        web_contents_(web_contents),
        tab_url_(tab_url) {}

  signin::IdentityManager* identity_manager() const override {
    return identity_manager_;
  }
  const GURL& tab_url() const override { return tab_url_; }
  content::WebContents* web_contents() const override { return web_contents_; }
  google::protobuf::RepeatedPtrField<::safe_browsing::ReferrerChainEntry>
  referrer_chain() const override {
    return {};
  }

  const AnalysisSettings& settings() const override { NOTREACHED(); }
  int user_action_requests_count() const override { NOTREACHED(); }
  std::string tab_title() const override { NOTREACHED(); }
  std::string user_action_id() const override { NOTREACHED(); }
  std::string email() const override { NOTREACHED(); }
  const GURL& url() const override { NOTREACHED(); }
  ContentAnalysisRequest::Reason reason() const override { NOTREACHED(); }
  google::protobuf::RepeatedPtrField<std::string> frame_url_chain()
      const override {
    NOTREACHED();
  }

 private:
  raw_ptr<signin::IdentityManager> identity_manager_;
  raw_ptr<content::WebContents> web_contents_;
  GURL tab_url_;
};

class ContentAnalysisInfoAccountTest : public ChromeRenderViewHostTestHarness {
 public:
  explicit ContentAnalysisInfoAccountTest(bool feature_enabled = true) {
    feature_list_.InitWithFeatureState(kEnterpriseActiveAccountMetaTag,
                                       feature_enabled);
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    identity_test_env_.SetCookieAccounts(
        {{kFirstEmail, GaiaId("1")}, {kSecondEmail, GaiaId("2")}});
  }

  std::string GetEmail(const std::string& tab_url) {
    return TestContentAnalysisInfo(identity_manager(), web_contents(),
                                   GURL(tab_url))
        .GetContentAreaAccountEmail();
  }

  signin::IdentityManager* identity_manager() {
    return identity_test_env_.identity_manager();
  }

  // Swaps the order of the two accounts signed in on the web, which changes
  // the account an index in a URL refers to.
  void ReverseSignedInAccounts() {
    identity_test_env_.SetCookieAccounts(
        {{kSecondEmail, GaiaId("2")}, {kFirstEmail, GaiaId("1")}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  signin::IdentityTestEnvironment identity_test_env_;
};

class ContentAnalysisInfoAccountFeatureOffTest
    : public ContentAnalysisInfoAccountTest {
 public:
  ContentAnalysisInfoAccountFeatureOffTest()
      : ContentAnalysisInfoAccountTest(/*feature_enabled=*/false) {}
};

// A scan reads the account several times: for the request, for the verdict
// report and for a bypass report. All of them must name the same account.
TEST_F(ContentAnalysisInfoAccountTest, AccountComputedOncePerAction) {
  TestContentAnalysisInfo info(identity_manager(), web_contents(),
                               GURL(kGmailFirstAccountUrl));
  EXPECT_EQ(kFirstEmail, info.GetContentAreaAccountEmail());

  // The accounts signed in on the web change while the scan is in progress.
  ReverseSignedInAccounts();
  EXPECT_EQ(kFirstEmail, info.GetContentAreaAccountEmail());

  // A new action sees the new accounts.
  EXPECT_EQ(kSecondEmail, GetEmail(kGmailFirstAccountUrl));
}

TEST_F(ContentAnalysisInfoAccountFeatureOffTest, AccountComputedOnEveryCall) {
  TestContentAnalysisInfo info(identity_manager(), web_contents(),
                               GURL(kGmailFirstAccountUrl));
  EXPECT_EQ(kFirstEmail, info.GetContentAreaAccountEmail());

  ReverseSignedInAccounts();
  EXPECT_EQ(kSecondEmail, info.GetContentAreaAccountEmail());
}

}  // namespace
}  // namespace enterprise_connectors
