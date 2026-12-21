// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/supervised_user/model/supervised_user_url_filter_tab_helper.h"

#import <optional>

#import "base/memory/scoped_refptr.h"
#import "base/run_loop.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/single_thread_task_runner.h"
#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_capabilities_test_mutator.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/supervised_user/core/browser/family_link_settings_service.h"
#import "components/supervised_user/core/browser/supervised_user_service.h"
#import "components/supervised_user/core/browser/supervised_user_test_environment.h"
#import "components/supervised_user/core/browser/supervised_user_utils.h"
#import "components/supervised_user/core/common/pref_names.h"
#import "components/supervised_user/core/common/supervised_user_constants.h"
#import "components/supervised_user/test_support/supervised_user_signin_test_utils.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/supervised_user/model/child_account_service_factory.h"
#import "ios/chrome/browser/supervised_user/model/family_link_settings_service_factory.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_capabilities.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_error.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_error_container.h"
#import "ios/chrome/browser/supervised_user/model/supervised_user_service_factory.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/components/security_interstitials/ios_blocking_page_tab_helper.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#import "services/network/test/test_url_loader_factory.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace supervised_user {
namespace {

const char kTestEmail[] = "test@gmail.com";
NSString* const kExampleURL = @"http://example.com";
NSString* const kBlockedMainFrameURL = @"http://blocked-main.example/";
NSString* const kBlockedSubframeURL = @"http://blocked-subframe.example/";

class SupervisedUserURLFilterTabHelperTest : public PlatformTest {
 protected:
  SupervisedUserURLFilterTabHelperTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    builder.AddTestingFactory(ChildAccountServiceFactory::GetInstance(),
                              ChildAccountServiceFactory::GetDefaultFactory());

    profile_ = std::move(builder).Build();
    web_state_.SetBrowserState(profile_.get());
    SupervisedUserURLFilterTabHelper::CreateForWebState(&web_state_);
    SupervisedUserErrorContainer::CreateForWebState(&web_state_);
    security_interstitials::IOSBlockingPageTabHelper::CreateForWebState(
        &web_state_);
  }

  // Signs the user into `email` as the primary Chrome account and sets the
  // given parental control capabilities on this account.
  void SignIn(const std::string& email, bool is_subject_to_parental_controls) {
    if (is_subject_to_parental_controls) {
      SupervisedUserTestEnvironment::EnableSupervisedAccount(
          IdentityManagerFactory::GetForProfile(profile_.get()));
    } else {
      SupervisedUserTestEnvironment::EnableRegularAccount(
          IdentityManagerFactory::GetForProfile(profile_.get()));
    }

    ASSERT_EQ(IsSubjectToParentalControls(profile_.get()),
              is_subject_to_parental_controls);
  }

  // Calls `ShouldAllowRequest()` for a request with the given `url_string` and
  // returns its policy decision.
  web::WebStatePolicyDecider::PolicyDecision ShouldAllowRequestForURL(
      NSString* url_string,
      bool target_frame_is_main = true,
      web::FakeWebState* target_web_state = nullptr) {
    web::FakeWebState* web_state =
        target_web_state ? target_web_state : &web_state_;
    const web::WebStatePolicyDecider::RequestInfo request_info(
        ui::PageTransition::PAGE_TRANSITION_LINK, target_frame_is_main,
        /*target_frame_is_cross_origin=*/false,
        /*target_window_is_cross_origin=*/false,
        /*is_user_initiated=*/false, /*user_tapped_recently=*/false,
        /*source_frame_origin=*/std::nullopt);
    bool callback_called = false;
    web::WebStatePolicyDecider::PolicyDecision request_policy =
        web::WebStatePolicyDecider::PolicyDecision::Allow();
    base::RunLoop run_loop;
    base::RepeatingClosure quit_closure = run_loop.QuitClosure();
    web::WebStatePolicyDecider::PolicyDecisionCallback callback =
        base::BindLambdaForTesting(
            [&](web::WebStatePolicyDecider::PolicyDecision decision) {
              request_policy = decision;
              callback_called = true;
              quit_closure.Run();
            });
    web_state->ShouldAllowRequest(
        [NSURLRequest requestWithURL:[NSURL URLWithString:url_string]],
        request_info, std::move(callback));
    run_loop.Run();
    EXPECT_TRUE(callback_called);

    return request_policy;
  }

  // Calls `ShouldAllowRequest()` for a request with the given `url_string`.
  // Returns true if the URL request is blocked.
  bool IsURLBlocked(NSString* url_string,
                    web::FakeWebState* target_web_state = nullptr) {
    return ShouldAllowRequestForURL(url_string, /*target_frame_is_main=*/true,
                                    target_web_state)
        .ShouldCancelNavigation();
  }

  // Calls `ShouldAllowResponse()` for `url_string` and returns its policy
  // decision.
  web::WebStatePolicyDecider::PolicyDecision ShouldAllowResponseForURL(
      NSString* url_string,
      bool for_main_frame = true,
      web::FakeWebState* target_web_state = nullptr) {
    web::FakeWebState* web_state =
        target_web_state ? target_web_state : &web_state_;
    NSURLResponse* response =
        [[NSURLResponse alloc] initWithURL:[NSURL URLWithString:url_string]
                                  MIMEType:@"text/html"
                     expectedContentLength:0
                          textEncodingName:nil];
    bool callback_called = false;
    web::WebStatePolicyDecider::PolicyDecision response_policy =
        web::WebStatePolicyDecider::PolicyDecision::Allow();
    base::RunLoop run_loop;
    base::RepeatingClosure quit_closure = run_loop.QuitClosure();
    web::WebStatePolicyDecider::PolicyDecisionCallback callback =
        base::BindLambdaForTesting(
            [&](web::WebStatePolicyDecider::PolicyDecision decision) {
              response_policy = decision;
              callback_called = true;
              quit_closure.Run();
            });
    web_state->ShouldAllowResponse(
        response, web::WebStatePolicyDecider::ResponseInfo(for_main_frame),
        std::move(callback));
    run_loop.Run();
    EXPECT_TRUE(callback_called);
    return response_policy;
  }

  FamilyLinkSettingsService* family_link_settings_service() {
    return FamilyLinkSettingsServiceFactory::GetForProfile(profile_.get());
  }

  TestProfileIOS& profile() { return *profile_; }
  web::FakeWebState& web_state() { return web_state_; }

 private:
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestProfileIOS> profile_;
  web::FakeWebState web_state_;
};

TEST_F(SupervisedUserURLFilterTabHelperTest,
       BlockCertainSitesForSupervisedUser) {
  base::HistogramTester histogram_tester;
  SignIn(kTestEmail,
         /*is_subject_to_parental_controls=*/true);

  // Restricts all sites for the supervised user.
  SupervisedUserTestEnvironment::SetWebFilterType(
      WebFilterType::kCertainSites, *family_link_settings_service());
  EXPECT_TRUE(IsURLBlocked(kExampleURL));
  histogram_tester.ExpectTotalCount(
      kSupervisedUserURLFilteringResultHistogramName, 1);

  // Adds singular exception to allow "example.com".
  SupervisedUserTestEnvironment::SetManualFilterForHost(
      "example.com", /*allowlist=*/true, *family_link_settings_service());
  EXPECT_FALSE(IsURLBlocked(kExampleURL));
  histogram_tester.ExpectTotalCount(
      kSupervisedUserURLFilteringResultHistogramName, 2);
}

TEST_F(SupervisedUserURLFilterTabHelperTest,
       NonSupervisedUserHasUnblockedExperienceByDefault) {
  base::HistogramTester histogram_tester;
  SignIn(kTestEmail,
         /*is_subject_to_parental_controls=*/false);
  // That's the default behavior of unsupervised user, and it can't be changed.
  EXPECT_FALSE(IsURLBlocked(kExampleURL));
}

TEST_F(SupervisedUserURLFilterTabHelperTest, AllowsAllSitesWhenOffTheRecord) {
  // In an off the record profile:
  // a) Restrict/allow calls are impossible: there is no prod code path that
  // allows for that b) However, the supervised user infrastructure exists, and
  // it correctly allows for arbitrary navigation.
  web::FakeWebState otr_web_state;
  otr_web_state.SetBrowserState(profile().GetOffTheRecordProfile());
  SupervisedUserURLFilterTabHelper::CreateForWebState(&otr_web_state);

  EXPECT_FALSE(IsURLBlocked(kExampleURL, &otr_web_state));
  EXPECT_TRUE(ShouldAllowResponseForURL(kExampleURL, /*for_main_frame=*/true,
                                        &otr_web_state)
                  .ShouldAllowNavigation());
}

TEST_F(SupervisedUserURLFilterTabHelperTest,
       MatchingMainFrameResponseDoesNotRecheck) {
  base::HistogramTester histogram_tester;
  SignIn(kTestEmail, /*is_subject_to_parental_controls=*/true);
  SupervisedUserTestEnvironment::SetWebFilterType(
      WebFilterType::kCertainSites, *family_link_settings_service());
  SupervisedUserTestEnvironment::SetManualFilterForHost(
      "example.com", /*allowlist=*/true, *family_link_settings_service());

  constexpr char kNavigationThrottleHistogram[] =
      "ManagedUsers.TopLevelFilteringResult2.NavigationThrottle";

  EXPECT_FALSE(IsURLBlocked(@"http://example.com/page#section"));
  histogram_tester.ExpectTotalCount(kNavigationThrottleHistogram, 1);

  EXPECT_TRUE(ShouldAllowResponseForURL(@"http://example.com/page")
                  .ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowResponseForURL(@"http://blocked.example/sub",
                                        /*for_main_frame=*/false)
                  .ShouldAllowNavigation());
  histogram_tester.ExpectTotalCount(kNavigationThrottleHistogram, 1);
}

TEST_F(SupervisedUserURLFilterTabHelperTest,
       RedirectWithMissingShouldAllowRequest) {
  base::HistogramTester histogram_tester;
  SignIn(kTestEmail, /*is_subject_to_parental_controls=*/true);
  SupervisedUserTestEnvironment::SetWebFilterType(
      WebFilterType::kCertainSites, *family_link_settings_service());
  SupervisedUserTestEnvironment::SetManualFilterForHost(
      "allowed.example", /*allowlist=*/true, *family_link_settings_service());

  // Simulate `WKWebView` delivering `ShouldAllowRequest()` only for the
  // redirect source and skipping it for the redirect target.
  EXPECT_FALSE(IsURLBlocked(@"http://allowed.example/redirect"));
  web::WebStatePolicyDecider::PolicyDecision blocked_decision =
      ShouldAllowResponseForURL(@"http://blocked.example/target");
  EXPECT_TRUE(blocked_decision.ShouldCancelNavigation());
  EXPECT_TRUE(blocked_decision.ShouldDisplayError());
  EXPECT_NSEQ(kSupervisedUserInterstitialErrorDomain,
              blocked_decision.GetDisplayError().domain);
  histogram_tester.ExpectBucketCount(
      kSupervisedUserTopLevelURLFilteringResult2HistogramName,
      static_cast<int>(
          SupervisedUserFilterTopLevelResult::kBlockNotInAllowlist),
      1);

  SupervisedUserTestEnvironment::SetManualFilterForHost(
      "approved.example", /*allowlist=*/true, *family_link_settings_service());
  EXPECT_FALSE(IsURLBlocked(@"http://allowed.example/redirect"));
  EXPECT_TRUE(ShouldAllowResponseForURL(@"http://approved.example/target")
                  .ShouldAllowNavigation());
}

// Tests that a blocked subframe cancels directly without overwriting pending
// main-frame interstitial state in `SupervisedUserErrorContainer`.
TEST_F(SupervisedUserURLFilterTabHelperTest,
       BlockedSubframePreservesMainFrameErrorInfo) {
  SignIn(kTestEmail, /*is_subject_to_parental_controls=*/true);
  SupervisedUserTestEnvironment::SetWebFilterType(
      WebFilterType::kCertainSites, *family_link_settings_service());

  web::WebStatePolicyDecider::PolicyDecision main_frame_decision =
      ShouldAllowRequestForURL(kBlockedMainFrameURL,
                               /*target_frame_is_main=*/true);
  EXPECT_TRUE(main_frame_decision.ShouldCancelNavigation());
  EXPECT_TRUE(main_frame_decision.ShouldDisplayError());
  EXPECT_NSEQ(main_frame_decision.GetDisplayError().domain,
              kSupervisedUserInterstitialErrorDomain);

  web::WebStatePolicyDecider::PolicyDecision subframe_decision =
      ShouldAllowRequestForURL(kBlockedSubframeURL,
                               /*target_frame_is_main=*/false);
  EXPECT_TRUE(subframe_decision.ShouldCancelNavigation());
  EXPECT_FALSE(subframe_decision.ShouldDisplayError());

  SupervisedUserErrorContainer* container =
      SupervisedUserErrorContainer::FromWebState(&web_state());
  ASSERT_TRUE(container);
  const SupervisedUserErrorContainer::SupervisedUserErrorInfo* pending_info =
      container->supervised_user_error_info();
  ASSERT_TRUE(pending_info);
  EXPECT_EQ(pending_info->filtering_result().url,
            GURL(base::SysNSStringToUTF8(kBlockedMainFrameURL)));
}

// Tests that a blocked subframe cancels directly without populating
// `SupervisedUserErrorContainer` when no main-frame block is pending.
TEST_F(SupervisedUserURLFilterTabHelperTest,
       BlockedSubframeDoesNotPopulateErrorContainer) {
  SignIn(kTestEmail, /*is_subject_to_parental_controls=*/true);
  SupervisedUserTestEnvironment::SetWebFilterType(
      WebFilterType::kCertainSites, *family_link_settings_service());

  web::WebStatePolicyDecider::PolicyDecision subframe_decision =
      ShouldAllowRequestForURL(kBlockedSubframeURL,
                               /*target_frame_is_main=*/false);
  EXPECT_TRUE(subframe_decision.ShouldCancelNavigation());
  EXPECT_FALSE(subframe_decision.ShouldDisplayError());

  SupervisedUserErrorContainer* container =
      SupervisedUserErrorContainer::FromWebState(&web_state());
  ASSERT_TRUE(container);
  EXPECT_EQ(container->supervised_user_error_info(), nullptr);
}

}  // namespace
}  // namespace supervised_user
