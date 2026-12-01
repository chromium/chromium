// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/components/security_interstitials/lookalikes/lookalike_url_tab_helper.h"

#import <memory>

#import "base/memory/raw_ptr.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/values.h"
#import "components/lookalikes/core/lookalike_test_psl-reversed-inc.cc"
#import "components/lookalikes/core/lookalike_url_util.h"
#import "components/lookalikes/core/safety_tip_test_utils.h"
#import "components/lookalikes/core/safety_tips_config.h"
#import "components/prefs/pref_service.h"
#import "components/security_interstitials/core/pref_names.h"
#import "components/sync_preferences/pref_service_syncable.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/components/security_interstitials/lookalikes/lookalike_url_container.h"
#import "ios/components/security_interstitials/lookalikes/lookalike_url_tab_allow_list.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "net/base/apple/url_conversions.h"
#import "net/base/registry_controlled_domains/registry_controlled_domain.h"
#import "testing/platform_test.h"

namespace {
constexpr char kLookalikeDomain[] = "xn--googl-fsa.com";
constexpr char kLookalikeUrl[] = "https://xn--googl-fsa.com/";
constexpr char kLookalikeSubdomainUrl[] = "https://sub.xn--googl-fsa.com/";
constexpr char kLookalikeBlobUrl[] = "blob:https://xn--googl-fsa.com/1234-5678";
}  // namespace

class LookalikeUrlTabHelperTest : public PlatformTest {
 protected:
  LookalikeUrlTabHelperTest() {
    lookalikes::RegisterProfilePrefs(prefs_.registry());
    browser_state_.SetOffTheRecord(false);
    AttachHelpers(web_state_, &browser_state_, &prefs_);
    allow_list_ = LookalikeUrlTabAllowList::FromWebState(&web_state_);
  }

  void TearDown() override {
    lookalikes::SetSafetyTipsRemoteConfigProto(nullptr);
    PlatformTest::TearDown();
  }

  // Attaches `browser_state` and the lookalike tab helpers (configured with
  // `prefs`) to `web_state`.
  void AttachHelpers(web::FakeWebState& web_state,
                     web::BrowserState* browser_state,
                     const PrefService* prefs) {
    web_state.SetBrowserState(browser_state);
    LookalikeUrlTabHelper::CreateForWebState(&web_state, prefs);
    LookalikeUrlTabAllowList::CreateForWebState(&web_state);
    LookalikeUrlContainer::CreateForWebState(&web_state);
  }

  // Helper function that calls into `WebState::ShouldAllowResponse()` on
  // `web_state` with the given `url` and `for_main_frame`, waits for the
  // callback with the decision to be called, and returns the decision.
  web::WebStatePolicyDecider::PolicyDecision ShouldAllowResponseUrl(
      web::FakeWebState& web_state,
      const GURL& url,
      bool for_main_frame) {
    NSURLResponse* response =
        [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url)
                                  MIMEType:@"text/html"
                     expectedContentLength:0
                          textEncodingName:nil];
    __block bool callback_called = false;
    __block web::WebStatePolicyDecider::PolicyDecision policy_decision =
        web::WebStatePolicyDecider::PolicyDecision::Allow();
    auto callback =
        base::BindOnce(^(web::WebStatePolicyDecider::PolicyDecision decision) {
          policy_decision = decision;
          callback_called = true;
        });
    web::WebStatePolicyDecider::ResponseInfo response_info(for_main_frame);
    web_state.ShouldAllowResponse(response, response_info, std::move(callback));
    EXPECT_TRUE(callback_called);
    return policy_decision;
  }

  LookalikeUrlTabAllowList* allow_list() { return allow_list_; }

  base::HistogramTester histogram_tester_;
  sync_preferences::TestingPrefServiceSyncable prefs_;
  web::FakeBrowserState browser_state_;
  web::FakeWebState web_state_;

 private:
  // Frozen Public Suffix List; see
  // components/lookalikes/core/lookalike_test_psl.gperf.
  net::registry_controlled_domains::ScopedFindDomainGraphForTesting scoped_psl_{
      lookalikes::test_psl::kDafsa};
  raw_ptr<LookalikeUrlTabAllowList> allow_list_;
};

// Tests that ShouldAllowResponse properly blocks lookalike navigations and
// allows subframe navigations, non-HTTP/S navigations, and navigations
// to allowed domains. ShouldAllowRequest should always allow the navigation.
// Also tests that UMA records correctly.
TEST_F(LookalikeUrlTabHelperTest, ShouldAllowResponse) {
  GURL lookalike_url(kLookalikeUrl);
  lookalikes::InitializeSafetyTipConfig();

  // Lookalike IDNs should be blocked, including when wrapped in a blob: URL.
  EXPECT_FALSE(
      ShouldAllowResponseUrl(web_state_, lookalike_url, /*for_main_frame=*/true)
          .ShouldAllowNavigation());
  GURL blob_lookalike_url(kLookalikeBlobUrl);
  EXPECT_FALSE(ShouldAllowResponseUrl(web_state_, blob_lookalike_url,
                                      /*for_main_frame=*/true)
                   .ShouldAllowNavigation());
  std::unique_ptr<LookalikeUrlContainer::LookalikeUrlInfo> blob_info =
      LookalikeUrlContainer::FromWebState(&web_state_)
          ->ReleaseLookalikeUrlInfo();
  ASSERT_TRUE(blob_info);
  EXPECT_EQ(GURL("https://google.com/"), blob_info->safe_url);
  EXPECT_EQ(GURL(kLookalikeUrl), blob_info->request_url);
  histogram_tester_.ExpectUniqueSample(
      lookalikes::kInterstitialHistogramName,
      static_cast<base::HistogramBase::Sample32>(
          lookalikes::NavigationSuggestionEvent::kMatchSkeletonTop500),
      2);

  // Non-main frame navigations should be allowed.
  EXPECT_TRUE(ShouldAllowResponseUrl(web_state_, lookalike_url,
                                     /*for_main_frame=*/false)
                  .ShouldAllowNavigation());

  // Non-HTTP/S navigations (including opaque blob: URLs) should be allowed.
  GURL file_url("file://xn--googl-fsa.com/");
  EXPECT_TRUE(
      ShouldAllowResponseUrl(web_state_, file_url, /*for_main_frame=*/true)
          .ShouldAllowNavigation());
  GURL opaque_blob_url("blob:null/1234-5678");
  EXPECT_TRUE(ShouldAllowResponseUrl(web_state_, opaque_blob_url,
                                     /*for_main_frame=*/true)
                  .ShouldAllowNavigation());

  // Lookalike IDNs that have been allowlisted should not be blocked.
  allow_list()->AllowDomain(kLookalikeDomain);
  EXPECT_TRUE(
      ShouldAllowResponseUrl(web_state_, lookalike_url, /*for_main_frame=*/true)
          .ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowResponseUrl(web_state_, blob_lookalike_url,
                                     /*for_main_frame=*/true)
                  .ShouldAllowNavigation());

  histogram_tester_.ExpectTotalCount(lookalikes::kInterstitialHistogramName, 2);
}

// Tests that ShouldAllowResponse properly allows lookalike navigations
// when the domain has been allowlisted by the Safety Tips component.
TEST_F(LookalikeUrlTabHelperTest, ShouldAllowResponseForAllowlistedDomains) {
  GURL lookalike_url(kLookalikeUrl);
  lookalikes::InitializeSafetyTipConfig();
  lookalikes::SetSafetyTipAllowlistPatterns({"xn--googl-fsa.com/"}, {}, {});

  EXPECT_TRUE(
      ShouldAllowResponseUrl(web_state_, lookalike_url, /*for_main_frame=*/true)
          .ShouldAllowNavigation());
}

// Tests that ShouldAllowResponse properly blocks lookalike navigations
// to IDNs.
TEST_F(LookalikeUrlTabHelperTest, ShouldAllowResponseForPunycode) {
  GURL lookalike_url("https://ɴoτ-τoρ-ďoᛖaiɴ.com/");
  lookalikes::InitializeSafetyTipConfig();

  EXPECT_FALSE(
      ShouldAllowResponseUrl(web_state_, lookalike_url, /*for_main_frame=*/true)
          .ShouldAllowNavigation());
  std::unique_ptr<LookalikeUrlContainer::LookalikeUrlInfo> lookalike_url_info =
      LookalikeUrlContainer::FromWebState(&web_state_)
          ->ReleaseLookalikeUrlInfo();
  EXPECT_TRUE(lookalike_url_info.get());
}

// Tests that `ShouldAllowResponse()` allows exact, subdomain, and `blob:`
// lookalike navigations without recording interstitial metrics when the domain
// is listed in `LookalikeWarningAllowlistDomains`.
TEST_F(LookalikeUrlTabHelperTest, EnterpriseAllowlistAllowsListedDomain) {
  lookalikes::InitializeBlankLookalikeAllowlistForTesting();
  prefs_.SetManagedPref(prefs::kLookalikeWarningAllowlistDomains,
                        base::ListValue().Append(kLookalikeDomain));

  EXPECT_TRUE(ShouldAllowResponseUrl(web_state_, GURL(kLookalikeUrl),
                                     /*for_main_frame=*/true)
                  .ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowResponseUrl(web_state_, GURL(kLookalikeSubdomainUrl),
                                     /*for_main_frame=*/true)
                  .ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowResponseUrl(web_state_, GURL(kLookalikeBlobUrl),
                                     /*for_main_frame=*/true)
                  .ShouldAllowNavigation());
  EXPECT_FALSE(LookalikeUrlContainer::FromWebState(&web_state_)
                   ->ReleaseLookalikeUrlInfo());
  histogram_tester_.ExpectTotalCount(lookalikes::kInterstitialHistogramName, 0);
}

// Tests that `ShouldAllowResponse()` blocks lookalike navigations when
// `LookalikeWarningAllowlistDomains` only lists an unrelated domain.
TEST_F(LookalikeUrlTabHelperTest,
       EnterpriseAllowlistDoesNotAllowUnlistedDomain) {
  static constexpr char kOtherDomain[] = "example.com";
  lookalikes::InitializeBlankLookalikeAllowlistForTesting();
  prefs_.SetManagedPref(prefs::kLookalikeWarningAllowlistDomains,
                        base::ListValue().Append(kOtherDomain));

  EXPECT_FALSE(ShouldAllowResponseUrl(web_state_, GURL(kLookalikeUrl),
                                      /*for_main_frame=*/true)
                   .ShouldAllowNavigation());
  EXPECT_FALSE(ShouldAllowResponseUrl(web_state_, GURL(kLookalikeSubdomainUrl),
                                      /*for_main_frame=*/true)
                   .ShouldAllowNavigation());
}

// Tests that `ShouldAllowResponse()` blocks lookalike navigations when
// `LookalikeWarningAllowlistDomains` is set to an empty list.
TEST_F(LookalikeUrlTabHelperTest, EmptyEnterpriseAllowlistStillBlocks) {
  lookalikes::InitializeBlankLookalikeAllowlistForTesting();
  prefs_.SetManagedPref(prefs::kLookalikeWarningAllowlistDomains,
                        base::ListValue());

  EXPECT_FALSE(ShouldAllowResponseUrl(web_state_, GURL(kLookalikeUrl),
                                      /*for_main_frame=*/true)
                   .ShouldAllowNavigation());
}

// Tests that `ShouldAllowResponse()` reads `LookalikeWarningAllowlistDomains`
// at decision time so dynamic policy updates take effect immediately.
TEST_F(LookalikeUrlTabHelperTest, EnterpriseAllowlistIsReadAtDecisionTime) {
  lookalikes::InitializeBlankLookalikeAllowlistForTesting();

  EXPECT_FALSE(ShouldAllowResponseUrl(web_state_, GURL(kLookalikeUrl),
                                      /*for_main_frame=*/true)
                   .ShouldAllowNavigation());

  prefs_.SetManagedPref(prefs::kLookalikeWarningAllowlistDomains,
                        base::ListValue().Append(kLookalikeDomain));
  EXPECT_TRUE(ShouldAllowResponseUrl(web_state_, GURL(kLookalikeUrl),
                                     /*for_main_frame=*/true)
                  .ShouldAllowNavigation());

  prefs_.RemoveManagedPref(prefs::kLookalikeWarningAllowlistDomains);
  EXPECT_FALSE(ShouldAllowResponseUrl(web_state_, GURL(kLookalikeUrl),
                                      /*for_main_frame=*/true)
                   .ShouldAllowNavigation());
}

// Tests that `ShouldAllowResponse()` still blocks lookalike navigations
// without crashing when `LookalikeUrlTabHelper` is created with a null
// `PrefService` (such as in ChromeWebView).
TEST_F(LookalikeUrlTabHelperTest, NullPrefServiceStillBlocks) {
  lookalikes::InitializeBlankLookalikeAllowlistForTesting();
  web::FakeBrowserState browser_state;
  browser_state.SetOffTheRecord(false);
  web::FakeWebState web_state;
  AttachHelpers(web_state, &browser_state, /*prefs=*/nullptr);

  EXPECT_FALSE(ShouldAllowResponseUrl(web_state, GURL(kLookalikeUrl),
                                      /*for_main_frame=*/true)
                   .ShouldAllowNavigation());
}

// Tests that `ShouldAllowResponse()` honors
// `LookalikeWarningAllowlistDomains` in off-the-record (Incognito) tabs via
// the shared managed `PrefStore`.
TEST_F(LookalikeUrlTabHelperTest, EnterpriseAllowlistAppliesInIncognito) {
  lookalikes::InitializeBlankLookalikeAllowlistForTesting();
  std::unique_ptr<PrefService> otr_prefs = prefs_.CreateIncognitoPrefService(
      /*incognito_extension_pref_store=*/nullptr, {});
  web::FakeBrowserState otr_browser_state;
  otr_browser_state.SetOffTheRecord(true);
  web::FakeWebState otr_web_state;
  AttachHelpers(otr_web_state, &otr_browser_state, otr_prefs.get());

  EXPECT_FALSE(ShouldAllowResponseUrl(otr_web_state, GURL(kLookalikeUrl),
                                      /*for_main_frame=*/true)
                   .ShouldAllowNavigation());

  prefs_.SetManagedPref(prefs::kLookalikeWarningAllowlistDomains,
                        base::ListValue().Append(kLookalikeDomain));
  EXPECT_TRUE(ShouldAllowResponseUrl(otr_web_state, GURL(kLookalikeUrl),
                                     /*for_main_frame=*/true)
                  .ShouldAllowNavigation());
}
