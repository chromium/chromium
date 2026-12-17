// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/content_analysis_info.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/enterprise/connectors/referrer_cache_utils.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/download/public/common/mock_download_item.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/enterprise/connectors/core/features.h"
#include "components/enterprise/connectors/core/reporting_test_utils.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/proto/csd.pb.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "google_apis/gaia/gaia_id.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace enterprise_connectors {
namespace {

constexpr char kFirstEmail[] = "first@example.com";
constexpr char kSecondEmail[] = "second@example.com";

// A Gmail URL whose account index selects the first signed-in account.
constexpr char kGmailFirstAccountUrl[] = "https://mail.google.com/mail/u/0/";
// A Docs URL without an account index.
constexpr char kDocsUrl[] = "https://docs.google.com/document/d/1";

// A Gmail URL whose account index selects the second signed-in account.
constexpr char kGmailSecondAccountUrl[] = "https://mail.google.com/mail/u/1/";

constexpr char kNonGoogleUrl[] = "https://example.com/";

// A policy value that scans every download.
constexpr char kScanDownloads[] = R"({
  "service_provider": "google",
  "enable": [{"url_list": ["*"], "tags": ["dlp"]}]
})";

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

  // Makes the profile's sign-in code use `test_url_loader_factory_`, which is
  // what lets the test put accounts in the Gaia cookie jar of the profile.
  TestingProfile::TestingFactories GetTestingFactories() const override {
    return IdentityTestEnvironmentProfileAdaptor::
        GetIdentityTestEnvironmentFactoriesWithAppendedFactories(
            {TestingProfile::TestingFactory{
                ChromeSigninClientFactory::GetInstance(),
                base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                                    &test_url_loader_factory_)}});
  }

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    identity_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile());
    identity_adaptor_->identity_test_env()->SetTestURLLoaderFactory(
        &test_url_loader_factory_);
    identity_adaptor_->identity_test_env()->SetCookieAccounts(
        {{kFirstEmail, GaiaId("1")}, {kSecondEmail, GaiaId("2")}});
  }

  void TearDown() override {
    identity_adaptor_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  std::string GetEmail(const std::string& tab_url) {
    return TestContentAnalysisInfo(identity_manager(), web_contents(),
                                   GURL(tab_url))
        .GetContentAreaAccountEmail();
  }

  signin::IdentityManager* identity_manager() {
    return identity_adaptor_->identity_test_env()->identity_manager();
  }

  // Swaps the order of the two accounts signed in on the web, which changes
  // the account an index in a URL refers to.
  void ReverseSignedInAccounts() {
    identity_adaptor_->identity_test_env()->SetCookieAccounts(
        {{kSecondEmail, GaiaId("2")}, {kFirstEmail, GaiaId("1")}});
  }

  // Makes the Gaia cookie hold no accounts.
  void SignOutOfTheWeb() {
    identity_adaptor_->identity_test_env()->SetCookieAccounts({});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  // Mutable so that `GetTestingFactories()`, which is const, can hand it out.
  mutable network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor> identity_adaptor_;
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

// Tests of `DownloadContentAreaUserProvider::CaptureAccount()` and of the
// provider reading what was captured. The download starts in a Gmail tab of
// the first account, in a profile that scans downloads.
class DownloadContentAreaAccountTest : public ContentAnalysisInfoAccountTest {
 public:
  using ContentAnalysisInfoAccountTest::ContentAnalysisInfoAccountTest;

  void SetUp() override {
    ContentAnalysisInfoAccountTest::SetUp();
    test::SetAnalysisConnector(profile()->GetPrefs(),
                               AnalysisConnector::FILE_DOWNLOADED,
                               kScanDownloads);
    NavigateAndCommit(GURL(kGmailFirstAccountUrl));

    item_ = std::make_unique<testing::NiceMock<download::MockDownloadItem>>();
    ON_CALL(*item_, GetURL()).WillByDefault(testing::ReturnRef(download_url_));
    ON_CALL(*item_, GetTabUrl()).WillByDefault(testing::ReturnRef(tab_url_));
    ON_CALL(*item_, GetUrlChain())
        .WillByDefault(testing::ReturnRef(url_chain_));
    ON_CALL(*item_, GetRequestInitiator())
        .WillByDefault(testing::ReturnRef(request_initiator_));
  }

  void TearDown() override {
    item_.reset();
    ContentAnalysisInfoAccountTest::TearDown();
  }

  // Makes the download belong to `tab`, which is null for a download whose
  // tab isn't known, such as one restored after a restart.
  void StartDownloadIn(content::WebContents* tab) {
    content::DownloadItemUtils::AttachInfoForTesting(item_.get(), profile(),
                                                     tab);
  }

  // Returns the account captured for the download, if any.
  std::optional<std::string> CapturedAccount() {
    return DownloadContentAreaAccountData::GetCapturedEmail(*item_);
  }

  // Returns the account an event reported about the download would name.
  std::string ReportedAccount() {
    return DownloadContentAreaUserProvider(*item_).GetContentAreaAccountEmail();
  }

  download::DownloadItem& item() { return *item_; }

  void set_tab_url(const std::string& url) { tab_url_ = GURL(url); }
  void set_download_url(const std::string& url) { download_url_ = GURL(url); }

 private:
  std::unique_ptr<testing::NiceMock<download::MockDownloadItem>> item_;
  GURL download_url_{"https://mail.google.com/attachment.pdf"};
  GURL tab_url_{kGmailFirstAccountUrl};
  std::vector<GURL> url_chain_;
  std::optional<url::Origin> request_initiator_;
};

class DownloadContentAreaAccountFeatureOffTest
    : public DownloadContentAreaAccountTest {
 public:
  DownloadContentAreaAccountFeatureOffTest()
      : DownloadContentAreaAccountTest(/*feature_enabled=*/false) {}
};

// Events about a download are reported after the accounts signed in on the
// web may have changed. They name the account captured at creation.
TEST_F(DownloadContentAreaAccountTest, CapturedAccountIsKept) {
  StartDownloadIn(web_contents());
  DownloadContentAreaUserProvider::CaptureAccount(item());
  ASSERT_EQ(kFirstEmail, CapturedAccount());

  ReverseSignedInAccounts();
  EXPECT_EQ(kFirstEmail, ReportedAccount());

  // Every event reported about the download names the same account.
  EXPECT_EQ(kFirstEmail, ReportedAccount());
}

// The account stays available to events reported after the tab is closed.
TEST_F(DownloadContentAreaAccountTest, CapturedAccountOutlivesTab) {
  StartDownloadIn(web_contents());
  DownloadContentAreaUserProvider::CaptureAccount(item());

  DeleteContents();
  ReverseSignedInAccounts();
  EXPECT_EQ(kFirstEmail, ReportedAccount());
}

// The tab has moved to another page by the time the account is captured. The
// account of that page isn't the one of the download, so nothing is captured.
TEST_F(DownloadContentAreaAccountTest, NotCapturedAfterTabNavigated) {
  StartDownloadIn(web_contents());
  NavigateAndCommit(GURL("https://mail.google.com/mail/u/1/"));

  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(std::nullopt, CapturedAccount());
}

// The tab moved to another page before the download was attached to it, so
// the tab the download belongs to doesn't show the page it started in.
TEST_F(DownloadContentAreaAccountTest, NotCapturedWhenTabShowsAnotherPage) {
  NavigateAndCommit(GURL("https://mail.google.com/mail/u/1/"));
  StartDownloadIn(web_contents());

  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(std::nullopt, CapturedAccount());
}

// The URL of the download can name the account when the URL of the tab
// doesn't.
TEST_F(DownloadContentAreaAccountTest, DownloadUrlSelectsAccount) {
  // Events about downloads only carry a referrer chain with this feature.
  base::test::ScopedFeatureList enhanced_fields(
      safe_browsing::kEnhancedFieldsForSecOps);
  set_tab_url(kDocsUrl);
  NavigateAndCommit(GURL(kDocsUrl));
  set_download_url("https://docs.google.com/export?authuser=1");
  StartDownloadIn(web_contents());
  // The referrer chain of a download starts with the URL of the download.
  safe_browsing::ReferrerChain referrer_chain;
  referrer_chain.Add()->set_url(item().GetURL().spec());
  SetReferrerChain(referrer_chain, item());

  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(kSecondEmail, CapturedAccount());
  EXPECT_EQ(kSecondEmail, ReportedAccount());
}

// Capturing again doesn't replace the account captured at creation.
TEST_F(DownloadContentAreaAccountTest, CapturedOnlyOnce) {
  StartDownloadIn(web_contents());
  DownloadContentAreaUserProvider::CaptureAccount(item());

  ReverseSignedInAccounts();
  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(kFirstEmail, CapturedAccount());
}

// A page can open a download in a new tab, which never loads a page. If that
// tab's URL isn't on a Google site, the download takes the account of the
// page that opened it.
TEST_F(DownloadContentAreaAccountTest, CapturedFromOpenerTab) {
  std::unique_ptr<content::WebContents> new_tab = CreateTestWebContents();
  content::WebContentsTester::For(new_tab.get())
      ->SetOriginalOpener(web_contents());
  set_tab_url(kNonGoogleUrl);

  StartDownloadIn(new_tab.get());
  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(kFirstEmail, CapturedAccount());
}

// The opener never replaces the account that the download's own tab URL
// points at.
TEST_F(DownloadContentAreaAccountTest, OpenerDoesNotOverrideOwnTabUrl) {
  std::unique_ptr<content::WebContents> new_tab = CreateTestWebContents();
  content::WebContentsTester::For(new_tab.get())
      ->SetOriginalOpener(web_contents());
  set_tab_url(kGmailSecondAccountUrl);

  StartDownloadIn(new_tab.get());
  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(kSecondEmail, CapturedAccount());
}

// The opener is not asked once the tab has loaded a page of its own.
TEST_F(DownloadContentAreaAccountTest, OpenerIgnoredForLoadedTab) {
  std::unique_ptr<content::WebContents> new_tab = CreateTestWebContents();
  content::WebContentsTester::For(new_tab.get())
      ->SetOriginalOpener(web_contents());
  content::WebContentsTester::For(new_tab.get())
      ->NavigateAndCommit(GURL(kNonGoogleUrl));
  set_tab_url(kNonGoogleUrl);

  StartDownloadIn(new_tab.get());
  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(std::nullopt, CapturedAccount());
}

// An opener that isn't on a Google site has no account to offer.
TEST_F(DownloadContentAreaAccountTest, OpenerOutsideGoogleIgnored) {
  NavigateAndCommit(GURL(kNonGoogleUrl));
  std::unique_ptr<content::WebContents> new_tab = CreateTestWebContents();
  content::WebContentsTester::For(new_tab.get())
      ->SetOriginalOpener(web_contents());
  set_tab_url(kNonGoogleUrl);

  StartDownloadIn(new_tab.get());
  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(std::nullopt, CapturedAccount());
}

// A download restored after a restart has no tab and nothing captured. Its
// account is computed from its tab URL each time it is read, as before.
TEST_F(DownloadContentAreaAccountTest, NotCapturedWithoutTab) {
  StartDownloadIn(nullptr);
  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(std::nullopt, CapturedAccount());

  EXPECT_EQ(kFirstEmail, ReportedAccount());
  ReverseSignedInAccounts();
  EXPECT_EQ(kSecondEmail, ReportedAccount());
}

TEST_F(DownloadContentAreaAccountTest, NotCapturedOutsideGoogle) {
  set_tab_url("https://example.com/");
  StartDownloadIn(web_contents());
  DownloadContentAreaUserProvider::CaptureAccount(item());

  EXPECT_EQ(std::nullopt, CapturedAccount());
  EXPECT_EQ("", ReportedAccount());
}

// A download that starts while no account is signed in on the web has an
// empty account captured. That is not the same as nothing captured: it is
// kept, and not computed again once accounts are signed in.
TEST_F(DownloadContentAreaAccountTest, CapturedEmptyAccountIsKept) {
  SignOutOfTheWeb();
  StartDownloadIn(web_contents());
  DownloadContentAreaUserProvider::CaptureAccount(item());
  ASSERT_EQ(std::optional<std::string>(""), CapturedAccount());

  ReverseSignedInAccounts();
  EXPECT_EQ("", ReportedAccount());
}

// A profile that reports events but doesn't scan downloads still uses the
// account, in the events it reports about downloads.
TEST_F(DownloadContentAreaAccountTest, CapturedWithReportingOnly) {
  test::ClearAnalysisConnector(profile()->GetPrefs(),
                               AnalysisConnector::FILE_DOWNLOADED);
  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken("dm_token"));
  base::ScopedClosureRunner reset_dm_token(base::BindOnce(
      &policy::SetDMTokenForTesting, policy::DMToken::CreateEmptyToken()));
  test::SetOnSecurityEventReporting(profile()->GetPrefs(), /*enabled=*/true);

  StartDownloadIn(web_contents());
  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(kFirstEmail, CapturedAccount());
}

// A profile that neither scans nor reports downloads has no use for the
// account.
TEST_F(DownloadContentAreaAccountTest, NotCapturedWithoutDownloadPolicies) {
  test::ClearAnalysisConnector(profile()->GetPrefs(),
                               AnalysisConnector::FILE_DOWNLOADED);
  StartDownloadIn(web_contents());
  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(std::nullopt, CapturedAccount());
}

TEST_F(DownloadContentAreaAccountFeatureOffTest, NotCaptured) {
  StartDownloadIn(web_contents());
  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(std::nullopt, CapturedAccount());

  // The account is computed when it is read, as before.
  EXPECT_EQ(kFirstEmail, ReportedAccount());
  ReverseSignedInAccounts();
  EXPECT_EQ(kSecondEmail, ReportedAccount());
}

}  // namespace
}  // namespace enterprise_connectors
