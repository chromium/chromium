// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/content_analysis_info.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/enterprise/connectors/analysis/content_area_account_metrics.h"
#include "chrome/browser/enterprise/connectors/analysis/content_area_account_tab_helper.h"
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
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/web_contents_tester.h"
#include "google_apis/gaia/gaia_id.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content_metadata.mojom.h"
#include "third_party/blink/public/mojom/content_extraction/frame_metadata_observer_registry.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace enterprise_connectors {
namespace {

constexpr char kFirstEmail[] = "first@example.com";
constexpr char kSecondEmail[] = "second@example.com";
constexpr char kSignedOutEmail[] = "signedout@example.com";

// A Gmail URL whose account index selects `kFirstEmail`.
constexpr char kGmailFirstAccountUrl[] = "https://mail.google.com/mail/u/0/";
// A Docs URL without an account index.
constexpr char kDocsUrl[] = "https://docs.google.com/document/d/1";

constexpr char kResultGmail[] =
    "Enterprise.ContentAnalysis.ContentAreaAccount.Result.Mail";
constexpr char kResultDocs[] =
    "Enterprise.ContentAnalysis.ContentAreaAccount.Result.Docs";
constexpr char kFallbackReasonGmail[] =
    "Enterprise.ContentAnalysis.ContentAreaAccount.FallbackReason.Mail";
constexpr char kFallbackReasonDocs[] =
    "Enterprise.ContentAnalysis.ContentAreaAccount.FallbackReason.Docs";
constexpr char kStepOnMatch[] =
    "Enterprise.ContentAnalysis.ContentAreaAccount.UrlHeuristicStep.Match";
constexpr char kStepOnMismatch[] =
    "Enterprise.ContentAnalysis.ContentAreaAccount.UrlHeuristicStep.Mismatch";
constexpr char kStepOnFallback[] =
    "Enterprise.ContentAnalysis.ContentAreaAccount.UrlHeuristicStep.Fallback";
constexpr char kHistogramPrefix[] =
    "Enterprise.ContentAnalysis.ContentAreaAccount.";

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
        {{kFirstEmail, GaiaId("1")},
         {kSecondEmail, GaiaId("2")},
         {kSignedOutEmail, GaiaId("3"), /*signed_out=*/true}});
    // Make the test's WebContents the contents of a tab that has a helper.
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                         &mock_tab_);
    account_tab_helper_ = std::make_unique<ContentAreaAccountTabHelper>(
        mock_tab_, web_contents());
  }

  // Navigates the tab to `url` and makes its page report an account tag
  // holding `content`.
  void ShowPageWithTag(const std::string& url, const std::string& content) {
    ShowPage(url);
    ReportTag(content);
  }

  // Navigates the tab to `url`. The page reports no tags.
  void ShowPage(const std::string& url) {
    NavigateAndCommit(GURL(url));
    // This test has no renderer, so the helper's request to observe the page
    // goes nowhere. Wait for the helper to notice that, so that it doesn't
    // drop a tag reported afterwards.
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !ContentAreaAccountTabHelper::FromWebContents(web_contents())
                  ->is_observing_for_testing();
    }));
  }

  // Delivers a report to the helper the way the renderer of the page would,
  // saying that the page has an account tag holding `content`.
  void ReportTag(const std::string& content) {
    std::vector<blink::mojom::MetaTagPtr> tags;
    tags.push_back(blink::mojom::MetaTag::New(
        ContentAreaAccountTabHelper::kMetaTagName, content));
    blink::mojom::MetaTagsObserver* observer =
        ContentAreaAccountTabHelper::FromWebContents(web_contents());
    observer->OnMetaTagsChanged(std::move(tags));
  }

  void TearDown() override {
    account_tab_helper_.reset();
    identity_adaptor_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  // Makes the tab one that has no helper.
  void RemoveAccountTabHelper() { account_tab_helper_.reset(); }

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

  // Number of histograms recorded about the content area account.
  size_t RecordedHistogramCount() {
    return histograms_.GetTotalCountsForPrefix(kHistogramPrefix).size();
  }

  // Expects that the tag wasn't used on Gmail because of `reason`, and that
  // `step` of the URL heuristic supplied the account instead.
  void ExpectGmailFallback(ContentAreaAccountFallbackReason reason,
                           ContentAreaAccountUrlHeuristicStep step) {
    histograms_.ExpectUniqueSample(
        kResultGmail, ContentAreaAccountResult::kUrlHeuristicOnly, 1);
    histograms_.ExpectUniqueSample(kFallbackReasonGmail, reason, 1);
    histograms_.ExpectUniqueSample(kStepOnFallback, step, 1);
    EXPECT_EQ(3u, RecordedHistogramCount());
  }

  base::HistogramTester& histograms() { return histograms_; }

 private:
  base::test::ScopedFeatureList feature_list_;
  // Mutable so that `GetTestingFactories()`, which is const, can hand it out.
  mutable network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor> identity_adaptor_;
  base::HistogramTester histograms_;
  tabs::MockTabInterface mock_tab_;
  std::unique_ptr<ContentAreaAccountTabHelper> account_tab_helper_;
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

TEST_F(ContentAnalysisInfoAccountFeatureOffTest, TagIgnored) {
  ShowPageWithTag(kGmailFirstAccountUrl, kSecondEmail);

  EXPECT_EQ(kFirstEmail, GetEmail(kGmailFirstAccountUrl));
  EXPECT_EQ(0u, RecordedHistogramCount());
}

TEST_F(ContentAnalysisInfoAccountTest, NonGoogleSite) {
  ShowPageWithTag("https://example.com/u/0/", kFirstEmail);

  EXPECT_EQ("", GetEmail("https://example.com/u/0/"));
  EXPECT_EQ(0u, RecordedHistogramCount());
}

// Neither source can name an account if the Gaia cookie jar is empty.
TEST_F(ContentAnalysisInfoAccountTest, NoAccountSignedInOnTheWeb) {
  SignOutOfTheWeb();
  ShowPageWithTag(kGmailFirstAccountUrl, kFirstEmail);

  EXPECT_EQ("", GetEmail(kGmailFirstAccountUrl));
  EXPECT_EQ(0u, RecordedHistogramCount());
}

TEST_F(ContentAnalysisInfoAccountTest, TagMatchesUrlHeuristic) {
  ShowPageWithTag(kGmailFirstAccountUrl, kFirstEmail);

  EXPECT_EQ(kFirstEmail, GetEmail(kGmailFirstAccountUrl));

  histograms().ExpectUniqueSample(
      kResultGmail, ContentAreaAccountResult::kTagMatchesUrlHeuristic, 1);
  histograms().ExpectUniqueSample(
      kStepOnMatch, ContentAreaAccountUrlHeuristicStep::kUrlIndex, 1);
  EXPECT_EQ(2u, RecordedHistogramCount());
}

TEST_F(ContentAnalysisInfoAccountTest, TagOverridesUrlIndex) {
  ShowPageWithTag(kGmailFirstAccountUrl, kSecondEmail);

  EXPECT_EQ(kSecondEmail, GetEmail(kGmailFirstAccountUrl));

  histograms().ExpectUniqueSample(
      kResultGmail, ContentAreaAccountResult::kTagDiffersFromUrlHeuristic, 1);
  histograms().ExpectUniqueSample(
      kStepOnMismatch, ContentAreaAccountUrlHeuristicStep::kUrlIndex, 1);
  EXPECT_EQ(2u, RecordedHistogramCount());
}

// Without an index in the URL the URL heuristic guesses the first account,
// which is the case the tag is meant to fix. The guess is compared with the tag
// like any other step.
TEST_F(ContentAnalysisInfoAccountTest, TagOverridesDefaultAccount) {
  ShowPageWithTag(kDocsUrl, kSecondEmail);

  EXPECT_EQ(kSecondEmail, GetEmail(kDocsUrl));

  histograms().ExpectUniqueSample(
      kResultDocs, ContentAreaAccountResult::kTagDiffersFromUrlHeuristic, 1);
  histograms().ExpectUniqueSample(
      kStepOnMismatch, ContentAreaAccountUrlHeuristicStep::kDefaultAccount, 1);
  EXPECT_EQ(2u, RecordedHistogramCount());
}

TEST_F(ContentAnalysisInfoAccountTest, TagSameAsDefaultAccount) {
  ShowPageWithTag(kDocsUrl, kFirstEmail);

  EXPECT_EQ(kFirstEmail, GetEmail(kDocsUrl));

  histograms().ExpectUniqueSample(
      kResultDocs, ContentAreaAccountResult::kTagMatchesUrlHeuristic, 1);
  histograms().ExpectUniqueSample(
      kStepOnMatch, ContentAreaAccountUrlHeuristicStep::kDefaultAccount, 1);
  EXPECT_EQ(2u, RecordedHistogramCount());
}

TEST_F(ContentAnalysisInfoAccountTest, TagEmailUsesSignedInSpelling) {
  ShowPageWithTag(kGmailFirstAccountUrl, "SECOND@example.com");

  EXPECT_EQ(kSecondEmail, GetEmail(kGmailFirstAccountUrl));
  histograms().ExpectUniqueSample(
      kResultGmail, ContentAreaAccountResult::kTagDiffersFromUrlHeuristic, 1);
}

// A tag that can't be used, and why.
struct UnusableTagTestCase {
  const char* name;
  // What the account tag of the page holds, or `std::nullopt` if the page
  // reports no tag.
  std::optional<std::string> tag;
  ContentAreaAccountFallbackReason expected_reason;
};

class ContentAnalysisInfoAccountUnusableTagTest
    : public ContentAnalysisInfoAccountTest,
      public testing::WithParamInterface<UnusableTagTestCase> {};

// The account comes from the URL heuristic, here the index in the Gmail URL,
// and the reason the tag wasn't used is recorded.
TEST_P(ContentAnalysisInfoAccountUnusableTagTest, UrlHeuristicUsed) {
  if (GetParam().tag) {
    ShowPageWithTag(kGmailFirstAccountUrl, *GetParam().tag);
  } else {
    ShowPage(kGmailFirstAccountUrl);
  }

  EXPECT_EQ(kFirstEmail, GetEmail(kGmailFirstAccountUrl));
  ExpectGmailFallback(GetParam().expected_reason,
                      ContentAreaAccountUrlHeuristicStep::kUrlIndex);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    ContentAnalysisInfoAccountUnusableTagTest,
    testing::Values(
        UnusableTagTestCase{
            "TagAccountNotInCookieJar", "stranger@example.com",
            ContentAreaAccountFallbackReason::kTagNotInCookieJar},
        UnusableTagTestCase{
            "TagAccountSignedOut", kSignedOutEmail,
            ContentAreaAccountFallbackReason::kTagNotInCookieJar},
        // For example an obfuscated Gaia ID instead of an email.
        UnusableTagTestCase{"TagNotAnEmail", "123456789012345678901",
                            ContentAreaAccountFallbackReason::kTagNotAnEmail},
        UnusableTagTestCase{"TagEmpty", "",
                            ContentAreaAccountFallbackReason::kTagEmpty},
        UnusableTagTestCase{"TagTooLong",
                            std::string(300, 'a') + "@example.com",
                            ContentAreaAccountFallbackReason::kTagTooLong},
        UnusableTagTestCase{"TagMissing", std::nullopt,
                            ContentAreaAccountFallbackReason::kTagMissing}),
    [](const testing::TestParamInfo<UnusableTagTestCase>& info) {
      return info.param.name;
    });

// A fallback that only guesses is visible as such.
TEST_F(ContentAnalysisInfoAccountTest, TagMissingAndUrlHeuristicGuesses) {
  ShowPage(kDocsUrl);

  EXPECT_EQ(kFirstEmail, GetEmail(kDocsUrl));

  histograms().ExpectUniqueSample(
      kResultDocs, ContentAreaAccountResult::kUrlHeuristicOnly, 1);
  histograms().ExpectUniqueSample(
      kFallbackReasonDocs, ContentAreaAccountFallbackReason::kTagMissing, 1);
  histograms().ExpectUniqueSample(
      kStepOnFallback, ContentAreaAccountUrlHeuristicStep::kDefaultAccount, 1);
}

TEST_F(ContentAnalysisInfoAccountTest, NoWebContents) {
  EXPECT_EQ(kFirstEmail, TestContentAnalysisInfo(identity_manager(), nullptr,
                                                 GURL(kGmailFirstAccountUrl))
                             .GetContentAreaAccountEmail());
  ExpectGmailFallback(ContentAreaAccountFallbackReason::kNoLivePage,
                      ContentAreaAccountUrlHeuristicStep::kUrlIndex);
}

TEST_F(ContentAnalysisInfoAccountTest, NoHelper) {
  ShowPageWithTag(kGmailFirstAccountUrl, kSecondEmail);
  RemoveAccountTabHelper();

  EXPECT_EQ(kFirstEmail, GetEmail(kGmailFirstAccountUrl));
  ExpectGmailFallback(ContentAreaAccountFallbackReason::kNoLivePage,
                      ContentAreaAccountUrlHeuristicStep::kUrlIndex);
}

// The tag of a page on another site isn't used for the site of the action.
TEST_F(ContentAnalysisInfoAccountTest, TabShowsAnotherSite) {
  ShowPageWithTag(kDocsUrl, kSecondEmail);

  EXPECT_EQ(kFirstEmail, GetEmail(kGmailFirstAccountUrl));
  ExpectGmailFallback(ContentAreaAccountFallbackReason::kNoLivePage,
                      ContentAreaAccountUrlHeuristicStep::kUrlIndex);
}

TEST_F(ContentAnalysisInfoAccountTest, ComputedOncePerObject) {
  ShowPageWithTag(kGmailFirstAccountUrl, kSecondEmail);
  TestContentAnalysisInfo info(identity_manager(), web_contents(),
                               GURL(kGmailFirstAccountUrl));
  EXPECT_EQ(kSecondEmail, info.GetContentAreaAccountEmail());

  // The page switches account while the scan is in progress.
  ReportTag(kFirstEmail);
  EXPECT_EQ(kSecondEmail, info.GetContentAreaAccountEmail());
  histograms().ExpectUniqueSample(
      kResultGmail, ContentAreaAccountResult::kTagDiffersFromUrlHeuristic, 1);

  // A new action sees the new account.
  EXPECT_EQ(kFirstEmail, GetEmail(kGmailFirstAccountUrl));
  histograms().ExpectBucketCount(
      kResultGmail, ContentAreaAccountResult::kTagMatchesUrlHeuristic, 1);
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

// The captured account is the one of the page's tag, here not the one the URL
// points at.
TEST_F(DownloadContentAreaAccountTest, CapturesAccountOfTag) {
  ShowPageWithTag(kGmailFirstAccountUrl, kSecondEmail);
  StartDownloadIn(web_contents());
  DownloadContentAreaUserProvider::CaptureAccount(item());
  ASSERT_EQ(kSecondEmail, CapturedAccount());

  // The page then switches account. The download keeps the one it started
  // with.
  ReportTag(kFirstEmail);
  EXPECT_EQ(kSecondEmail, ReportedAccount());
}

// A download opened in a new tab takes the account of the tag of the page
// that opened it.
TEST_F(DownloadContentAreaAccountTest, CapturesTagOfOpenerTab) {
  ShowPageWithTag(kGmailFirstAccountUrl, kSecondEmail);
  std::unique_ptr<content::WebContents> new_tab = CreateTestWebContents();
  content::WebContentsTester::For(new_tab.get())
      ->SetOriginalOpener(web_contents());
  set_tab_url(kNonGoogleUrl);

  StartDownloadIn(new_tab.get());
  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(kSecondEmail, CapturedAccount());
}

// A new tab has no page and so no tag. The tag of the page that opened it
// wins over the account that the URL of the new tab points at.
TEST_F(DownloadContentAreaAccountTest, OpenerTagWinsOverOwnTabUrl) {
  ShowPageWithTag(kGmailFirstAccountUrl, kSecondEmail);
  std::unique_ptr<content::WebContents> new_tab = CreateTestWebContents();
  content::WebContentsTester::For(new_tab.get())
      ->SetOriginalOpener(web_contents());
  set_tab_url(kGmailFirstAccountUrl);

  StartDownloadIn(new_tab.get());
  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(kSecondEmail, CapturedAccount());
}

// A tag that doesn't name a signed-in account can't make the opener win.
TEST_F(DownloadContentAreaAccountTest, OpenerWithUnusableTagDoesNotOverride) {
  ShowPageWithTag(kGmailFirstAccountUrl, kSignedOutEmail);
  std::unique_ptr<content::WebContents> new_tab = CreateTestWebContents();
  content::WebContentsTester::For(new_tab.get())
      ->SetOriginalOpener(web_contents());
  set_tab_url(kGmailSecondAccountUrl);

  StartDownloadIn(new_tab.get());
  DownloadContentAreaUserProvider::CaptureAccount(item());
  EXPECT_EQ(kSecondEmail, CapturedAccount());
}

// The histograms of a download are recorded when its account is captured,
// which is when the download is created. Reading the captured account for a
// scan or an event records nothing.
TEST_F(DownloadContentAreaAccountTest, HistogramsRecordedAtCapture) {
  StartDownloadIn(web_contents());
  DownloadContentAreaUserProvider::CaptureAccount(item());
  histograms().ExpectTotalCount(kResultGmail, 1);

  EXPECT_EQ(kFirstEmail, ReportedAccount());
  EXPECT_EQ(kFirstEmail, ReportedAccount());
  histograms().ExpectTotalCount(kResultGmail, 1);
}

// A download restored after a restart has no page to read a tag from.
TEST_F(DownloadContentAreaAccountTest, RestoredDownloadHasNoLivePage) {
  StartDownloadIn(nullptr);
  DownloadContentAreaUserProvider::CaptureAccount(item());
  histograms().ExpectTotalCount(kResultGmail, 0);

  EXPECT_EQ(kFirstEmail, ReportedAccount());
  ExpectGmailFallback(ContentAreaAccountFallbackReason::kNoLivePage,
                      ContentAreaAccountUrlHeuristicStep::kUrlIndex);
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
