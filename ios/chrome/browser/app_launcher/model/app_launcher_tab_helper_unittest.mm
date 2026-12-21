// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/app_launcher/model/app_launcher_tab_helper.h"

#import <memory>
#import <optional>

#import "base/command_line.h"
#import "base/files/scoped_temp_dir.h"
#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/scoped_refptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "base/time/default_clock.h"
#import "components/policy/core/browser/url_list/policy_blocklist_service.h"
#import "components/policy/policy_constants.h"
#import "components/reading_list/core/reading_list_entry.h"
#import "components/reading_list/core/reading_list_model.h"
#import "ios/chrome/browser/app_launcher/model/app_launcher_tab_helper_browser_presentation_provider.h"
#import "ios/chrome/browser/app_launcher/model/app_launcher_tab_helper_delegate.h"
#import "ios/chrome/browser/app_launcher/model/fake_app_launcher_abuse_detector.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/policy/model/enterprise_policy_test_helper.h"
#import "ios/chrome/browser/policy_url_blocking/model/policy_url_blocking_service_factory.h"
#import "ios/chrome/browser/reading_list/model/reading_list_model_factory.h"
#import "ios/chrome/browser/reading_list/model/reading_list_test_utils.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/url/url_util.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/testing/scoped_block_swizzler.h"
#import "ios/web/common/features.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {
// An fake AppLauncherTabHelperDelegate for tests.
class FakeAppLauncherTabHelperDelegate : public AppLauncherTabHelperDelegate {
 public:
  GURL GetLastLaunchedAppUrl() { return last_launched_app_url_; }
  size_t GetAppLaunchCount() { return app_launch_count_; }
  size_t GetAlertShownCount() { return alert_shown_count_; }
  std::optional<AppLauncherAlertCause> GetLastAlertCause() const {
    return last_alert_cause_;
  }
  void SetShouldAcceptPrompt(bool should_accept_prompt) {
    should_accept_prompt_ = should_accept_prompt;
  }
  void SetAppLaunchShouldFail(bool app_launch_should_fail) {
    app_launch_should_fail_ = app_launch_should_fail;
  }
  bool ShouldAcceptPrompt() { return should_accept_prompt_; }
  void SetShouldCompleteAppLaunchImmediately(
      bool should_complete_app_launch_immediately) {
    should_complete_app_launch_immediately_ =
        should_complete_app_launch_immediately;
  }
  bool ShouldCompleteAppLaunchImmediately() {
    return should_complete_app_launch_immediately_;
  }
  void CompleteAppLaunch() {
    if (app_launch_completion_) {
      std::move(app_launch_completion_).Run();
    }
  }
  void CompleteBackToApp() {
    if (back_to_app_completion_) {
      std::move(back_to_app_completion_).Run();
    }
  }
  bool IsAppLaunchCompletionPending() const { return !!app_launch_completion_; }

  // AppLauncherTabHelperDelegate:
  void LaunchAppForTabHelper(
      AppLauncherTabHelper* tab_helper,
      const GURL& url,
      base::OnceCallback<void(bool)> completion,
      base::OnceClosure back_to_app_completion) override {
    const GURL app_url = url;
    void (^block_completion)(bool) =
        base::CallbackToBlock(std::move(completion));
    app_launch_completion_ = base::BindOnce(^{
      last_launched_app_url_ = app_url;
      if (!app_launch_should_fail_) {
        ++app_launch_count_;
      }
      block_completion(!app_launch_should_fail_);
    });

    back_to_app_completion_ = std::move(back_to_app_completion);

    if (should_complete_app_launch_immediately_) {
      CompleteAppLaunch();
      CompleteBackToApp();
    }
  }
  void ShowAppLaunchAlert(AppLauncherTabHelper* tab_helper,
                          AppLauncherAlertCause cause,
                          base::OnceCallback<void(bool)> completion) override {
    ++alert_shown_count_;
    last_alert_cause_ = cause;
    std::move(completion).Run(should_accept_prompt_);
  }

 private:
  // URL of the last launched application.
  GURL last_launched_app_url_;
  // Number of times an app was launched.
  size_t app_launch_count_ = 0;
  // Number of times the repeated launches alert has been shown.
  size_t alert_shown_count_ = 0;
  // Cause of the most recently shown app launch alert.
  std::optional<AppLauncherAlertCause> last_alert_cause_;
  // Simulates the user tapping the accept button when prompted via
  // `-appLauncherTabHelper:showAlertOfRepeatedLaunchesWithCompletionHandler`.
  bool should_accept_prompt_ = false;
  // Simulates the app launch failed.
  bool app_launch_should_fail_ = false;
  // Completion to be called once the app has been launched.
  base::OnceClosure app_launch_completion_;
  // Completion to be called after the scene is activated again.
  base::OnceClosure back_to_app_completion_;
  // Whether to call `complete_app_launch()` immediately at the end of
  // `LaunchAppForTabHelper()`.
  bool should_complete_app_launch_immediately_ = true;
};
// A fake NavigationManager to be used by the WebState object for the
// AppLauncher.
class FakeNavigationManager : public web::FakeNavigationManager {
 public:
  FakeNavigationManager() = default;

  FakeNavigationManager(const FakeNavigationManager&) = delete;
  FakeNavigationManager& operator=(const FakeNavigationManager&) = delete;

  // web::NavigationManager implementation.
  void DiscardNonCommittedItems() override {}
};

}  // namespace

// A fake AppLauncherTabHelperBrowserPresentationProvider to be used by the
// AppLaunchTabHelper with customizable presentingUI property.
@interface FakeAppLauncherTabHelperBrowserPresentationProvider
    : NSObject <AppLauncherTabHelperBrowserPresentationProvider>

@property(nonatomic, assign) BOOL presentingUI;

@end

@implementation FakeAppLauncherTabHelperBrowserPresentationProvider

- (BOOL)isBrowserPresentingUI {
  return _presentingUI;
}

@end

// Test fixture for AppLauncherTabHelper class.
class AppLauncherTabHelperTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    // Ensure RequestToLaunchApp() treats the application as active on device
    // bots.
    application_state_swizzler_ = std::make_unique<ScopedBlockSwizzler>(
        [UIApplication class], @selector(applicationState), ^{
          return UIApplicationStateActive;
        });

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        ReadingListModelFactory::GetInstance(),
        ReadingListModelTestingFactoryWithFakeStorage({}));
    profile_ = std::move(builder).Build();
    abuse_detector_ = [[FakeAppLauncherAbuseDetector alloc] init];
    AppLauncherTabHelper::CreateForWebState(&web_state_, abuse_detector_,
                                            /*incognito*/ incognito_);
    // Allow is the default policy for this test.
    abuse_detector_.policy = ExternalAppLaunchPolicyAllow;
    auto navigation_manager = std::make_unique<FakeNavigationManager>();
    navigation_manager_ = navigation_manager.get();
    web_state_.SetNavigationManager(std::move(navigation_manager));
    web_state_.SetCurrentURL(GURL("https://chromium.org"));
    web_state_.SetBrowserState(profile_.get());
    web_state_.WasShown();
    browser_presentation_provider_ =
        [[FakeAppLauncherTabHelperBrowserPresentationProvider alloc] init];
    tab_helper_ = AppLauncherTabHelper::FromWebState(&web_state_);
    tab_helper_->SetDelegate(&delegate_);
    tab_helper_->SetBrowserPresentationProvider(browser_presentation_provider_);
  }

  void TearDown() override {
    application_state_swizzler_.reset();
    PlatformTest::TearDown();
  }

  // Runs `ShouldAllowRequest()` on `tab_helper_` and returns the resulting
  // `PolicyDecision`.
  [[nodiscard]] web::WebStatePolicyDecider::PolicyDecision
  GetShouldAllowRequestPolicyDecision(
      NSString* url_string,
      bool target_frame_is_main,
      bool target_frame_is_cross_origin,
      bool target_window_is_cross_origin,
      bool is_user_initiated,
      bool user_tapped_recently,
      ui::PageTransition transition_type =
          ui::PageTransition::PAGE_TRANSITION_LINK) {
    NSURL* url = [NSURL URLWithString:url_string];
    const web::WebStatePolicyDecider::RequestInfo request_info(
        transition_type, target_frame_is_main, target_frame_is_cross_origin,
        target_window_is_cross_origin, is_user_initiated, user_tapped_recently,
        /*source_frame_origin=*/std::nullopt);
    base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> future;
    tab_helper_->ShouldAllowRequest([NSURLRequest requestWithURL:url],
                                    request_info, future.GetCallback());
    return future.Get();
  }

  [[nodiscard]] bool TestShouldAllowRequest(
      NSString* url_string,
      bool target_frame_is_main,
      bool target_frame_is_cross_origin,
      bool target_window_is_cross_origin,
      bool is_user_initiated,
      bool user_tapped_recently,
      ui::PageTransition transition_type =
          ui::PageTransition::PAGE_TRANSITION_LINK) {
    NSURL* url = [NSURL URLWithString:url_string];
    const web::WebStatePolicyDecider::RequestInfo request_info(
        transition_type, target_frame_is_main, target_frame_is_cross_origin,
        target_window_is_cross_origin, is_user_initiated, user_tapped_recently,
        /*source_frame_origin=*/std::nullopt);
    __block bool callback_called = false;
    __block web::WebStatePolicyDecider::PolicyDecision policy_decision =
        web::WebStatePolicyDecider::PolicyDecision::Allow();
    auto callback =
        base::BindOnce(^(web::WebStatePolicyDecider::PolicyDecision decision) {
          policy_decision = decision;
          callback_called = true;
        });
    tab_helper_->ShouldAllowRequest([NSURLRequest requestWithURL:url],
                                    request_info, std::move(callback));
    base::RunLoop().RunUntilIdle();
    EXPECT_TRUE(callback_called);
    return policy_decision.ShouldAllowNavigation();
  }

  // Returns true if the `expected_read_status` matches the read status for any
  // non empty source URL based on the transition type and the app policy.
  bool TestReadingListUpdate(bool is_app_blocked,
                             bool is_link_transition,
                             bool expected_read_status) {
    web_state_.SetCurrentURL(GURL("https://chromium.org"));
    GURL pending_url("http://google.com");
    navigation_manager_->AddItem(pending_url, ui::PAGE_TRANSITION_LINK);
    web::NavigationItem* item = navigation_manager_->GetItemAtIndex(0);
    navigation_manager_->SetPendingItem(item);
    item->SetOriginalRequestURL(pending_url);

    ReadingListModel* model =
        ReadingListModelFactory::GetForProfile(profile_.get());
    EXPECT_TRUE(model->DeleteAllEntries(FROM_HERE));
    model->AddOrReplaceEntry(pending_url, "unread",
                             reading_list::ADDED_VIA_CURRENT_APP,
                             /*estimated_read_time=*/std::nullopt,
                             /*creation_time=*/std::nullopt);
    abuse_detector_.policy = is_app_blocked ? ExternalAppLaunchPolicyBlock
                                            : ExternalAppLaunchPolicyAllow;
    ui::PageTransition transition_type =
        is_link_transition ? ui::PageTransition::PAGE_TRANSITION_LINK
                           : ui::PageTransition::PAGE_TRANSITION_TYPED;

    NSURL* url = [NSURL URLWithString:@"valid://1234"];
    const web::WebStatePolicyDecider::RequestInfo request_info(
        transition_type,
        /*target_frame_is_main=*/true, /*target_frame_is_cross_origin=*/false,
        /*target_window_is_cross_origin=*/false,
        /*is_user_initiated=*/true, /*user_tapped_recently=*/true,
        /*source_frame_origin=*/std::nullopt);
    __block bool callback_called = false;
    __block web::WebStatePolicyDecider::PolicyDecision policy_decision =
        web::WebStatePolicyDecider::PolicyDecision::Allow();
    auto callback =
        base::BindOnce(^(web::WebStatePolicyDecider::PolicyDecision decision) {
          policy_decision = decision;
          callback_called = true;
        });
    tab_helper_->ShouldAllowRequest([NSURLRequest requestWithURL:url],
                                    request_info, std::move(callback));
    base::RunLoop().RunUntilIdle();
    EXPECT_TRUE(callback_called);
    EXPECT_TRUE(policy_decision.ShouldCancelNavigation());

    scoped_refptr<const ReadingListEntry> entry =
        model->GetEntryByURL(pending_url);
    return entry->IsRead() == expected_read_status;
  }

  web::WebTaskEnvironment task_environment;
  std::unique_ptr<ScopedBlockSwizzler> application_state_swizzler_;
  std::unique_ptr<TestProfileIOS> profile_;
  web::FakeWebState web_state_;
  bool incognito_ = false;
  raw_ptr<FakeNavigationManager> navigation_manager_ = nullptr;
  FakeAppLauncherAbuseDetector* abuse_detector_ = nil;
  FakeAppLauncherTabHelperDelegate delegate_;
  FakeAppLauncherTabHelperBrowserPresentationProvider*
      browser_presentation_provider_;
  raw_ptr<AppLauncherTabHelper> tab_helper_ = nullptr;
};

// Tests that a valid URL launches app.
TEST_F(AppLauncherTabHelperTest, AbuseDetectorPolicyAllowedForValidUrl) {
  abuse_detector_.policy = ExternalAppLaunchPolicyAllow;
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());
  EXPECT_EQ(GURL("valid://1234"), delegate_.GetLastLaunchedAppUrl());
}

// Tests that AppLauncherTabHelper waits for any pending app launch completion
// and scene activation before calling policy decision callbacks for
// subsequent navigation requests.
TEST_F(AppLauncherTabHelperTest, ShouldAllowRequestWhileAppLaunchPending) {
  delegate_.SetShouldCompleteAppLaunchImmediately(false);

  // Should not allow navigation request with App-URL.
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  // App launch should not be completed yet.
  EXPECT_TRUE(delegate_.IsAppLaunchCompletionPending());
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  // Start another non-App URL request while app launch is still pending.
  NSURL* url =
      [NSURL URLWithString:@"http://itunes.apple.com/us/app/appname/id123"];
  const web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransition::PAGE_TRANSITION_CLIENT_REDIRECT,
      /*target_frame_is_main=*/true, /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/true, /*user_tapped_recently=*/true,
      /*source_frame_origin=*/std::nullopt);
  __block bool callback_called = false;
  __block web::WebStatePolicyDecider::PolicyDecision policy_decision =
      web::WebStatePolicyDecider::PolicyDecision::Cancel();
  auto callback =
      base::BindOnce(^(web::WebStatePolicyDecider::PolicyDecision decision) {
        policy_decision = decision;
        callback_called = true;
      });
  tab_helper_->ShouldAllowRequest([NSURLRequest requestWithURL:url],
                                  request_info, std::move(callback));
  base::RunLoop().RunUntilIdle();

  // Policy decision should wait for app launch completion.
  EXPECT_FALSE(callback_called);
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  // After app launch completion, policy decision should not be received with
  // navigation allowed before CompleteBackToApp.
  delegate_.CompleteAppLaunch();

  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());
  EXPECT_EQ(GURL("valid://1234"), delegate_.GetLastLaunchedAppUrl());

  base::RunLoop().RunUntilIdle();
  // Application should be launched, but navigation should still be pending.
  EXPECT_FALSE(callback_called);

  delegate_.CompleteBackToApp();
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(callback_called);
  EXPECT_TRUE(policy_decision.ShouldAllowNavigation());
}

// Tests that AppLauncherTabHelper waits for any pending app launch completion
// but not scene activation before calling policy decision callbacks for
// subsequent navigation requests if kill switch is on.
TEST_F(AppLauncherTabHelperTest, ShouldAllowRequestWhileAppLaunchPendingKS) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      kInactiveNavigationAfterAppLaunchKillSwitch);

  delegate_.SetShouldCompleteAppLaunchImmediately(false);

  // Should not allow navigation request with App-URL.
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  // App launch should not be completed yet.
  EXPECT_TRUE(delegate_.IsAppLaunchCompletionPending());
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  // Start another non-App URL request while app launch is still pending.
  NSURL* url =
      [NSURL URLWithString:@"http://itunes.apple.com/us/app/appname/id123"];
  const web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransition::PAGE_TRANSITION_CLIENT_REDIRECT,
      /*target_frame_is_main=*/true, /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/true, /*user_tapped_recently=*/true,
      /*source_frame_origin=*/std::nullopt);
  __block bool callback_called = false;
  __block web::WebStatePolicyDecider::PolicyDecision policy_decision =
      web::WebStatePolicyDecider::PolicyDecision::Cancel();
  auto callback =
      base::BindOnce(^(web::WebStatePolicyDecider::PolicyDecision decision) {
        policy_decision = decision;
        callback_called = true;
      });
  tab_helper_->ShouldAllowRequest([NSURLRequest requestWithURL:url],
                                  request_info, std::move(callback));
  base::RunLoop().RunUntilIdle();

  // Policy decision should wait for app launch completion.
  EXPECT_FALSE(callback_called);
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  // After app launch completion, policy decision should be received with
  // navigation allowed.
  delegate_.CompleteAppLaunch();
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());
  EXPECT_EQ(GURL("valid://1234"), delegate_.GetLastLaunchedAppUrl());
  EXPECT_TRUE(callback_called);
  EXPECT_TRUE(policy_decision.ShouldAllowNavigation());
}

// Tests that AppLauncherTabHelper waits for any pending app launch completion
// before calling policy decision callbacks for subsequent navigation requests
// when app launching failed.
TEST_F(AppLauncherTabHelperTest,
       ShouldAllowRequestWhileFailingAppLaunchPending) {
  delegate_.SetShouldCompleteAppLaunchImmediately(false);
  delegate_.SetAppLaunchShouldFail(true);

  // Should not allow navigation request with App-URL.
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  // App launch should not be completed yet.
  EXPECT_TRUE(delegate_.IsAppLaunchCompletionPending());
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  // Start another non-App URL request while app launch is still pending.
  NSURL* url =
      [NSURL URLWithString:@"http://itunes.apple.com/us/app/appname/id123"];
  const web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransition::PAGE_TRANSITION_CLIENT_REDIRECT,
      /*target_frame_is_main=*/true, /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/true, /*user_tapped_recently=*/true,
      /*source_frame_origin=*/std::nullopt);
  __block bool callback_called = false;
  __block web::WebStatePolicyDecider::PolicyDecision policy_decision =
      web::WebStatePolicyDecider::PolicyDecision::Cancel();
  auto callback =
      base::BindOnce(^(web::WebStatePolicyDecider::PolicyDecision decision) {
        policy_decision = decision;
        callback_called = true;
      });
  tab_helper_->ShouldAllowRequest([NSURLRequest requestWithURL:url],
                                  request_info, std::move(callback));
  base::RunLoop().RunUntilIdle();

  // Policy decision should wait for app launch completion.
  EXPECT_FALSE(callback_called);
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
  EXPECT_TRUE(delegate_.IsAppLaunchCompletionPending());

  // After app launch completion, policy decision should be received with
  // navigation allowed.
  delegate_.CompleteAppLaunch();
  base::RunLoop().RunUntilIdle();

  // Application should not be launched, and navigation should trigger be
  // pending.
  EXPECT_FALSE(delegate_.IsAppLaunchCompletionPending());
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
  EXPECT_TRUE(callback_called);
  EXPECT_TRUE(policy_decision.ShouldAllowNavigation());
}

// Test that IsCallPromptLaunchPending() returns true only while a call-prompt
// URL launch (e.g. facetime-audio:) is pending completion.
TEST_F(AppLauncherTabHelperTest, IsCallPromptLaunchPending) {
  delegate_.SetShouldCompleteAppLaunchImmediately(false);
  EXPECT_FALSE(tab_helper_->IsCallPromptLaunchPending());

  // Non-call app schemes do not set IsCallPromptLaunchPending().
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_FALSE(tab_helper_->IsCallPromptLaunchPending());
  delegate_.CompleteAppLaunch();
  delegate_.CompleteBackToApp();

  // Call schemes (such as facetime-audio:) set IsCallPromptLaunchPending()
  // until the scene becomes active again.
  EXPECT_FALSE(TestShouldAllowRequest(@"facetime-audio://+12345551212",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_TRUE(tab_helper_->IsCallPromptLaunchPending());

  delegate_.CompleteAppLaunch();
  EXPECT_TRUE(tab_helper_->IsCallPromptLaunchPending());

  delegate_.CompleteBackToApp();
  EXPECT_FALSE(tab_helper_->IsCallPromptLaunchPending());
}

// Test that ShouldAllowResponse() allows navigation response immediately when
// no app launch is pending.
TEST_F(AppLauncherTabHelperTest, ShouldAllowResponseWhenNoAppLaunchPending) {
  NSURL* url = [NSURL URLWithString:@"https://example.com"];
  NSURLResponse* response = [[NSURLResponse alloc] initWithURL:url
                                                      MIMEType:@"text/html"
                                         expectedContentLength:0
                                              textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> future;
  tab_helper_->ShouldAllowResponse(
      response,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      future.GetCallback());
  EXPECT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get().ShouldAllowNavigation());
}

// Test that ShouldAllowResponse() waits for any pending app launch and scene
// activation before allowing a navigation response to commit.
TEST_F(AppLauncherTabHelperTest, ShouldAllowResponseWhileAppLaunchPending) {
  delegate_.SetShouldCompleteAppLaunchImmediately(false);

  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  ASSERT_TRUE(delegate_.IsAppLaunchCompletionPending());

  NSURL* url = [NSURL URLWithString:@"https://example.com"];
  NSURLResponse* response = [[NSURLResponse alloc] initWithURL:url
                                                      MIMEType:@"text/html"
                                         expectedContentLength:0
                                              textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> future;
  tab_helper_->ShouldAllowResponse(
      response,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  delegate_.CompleteAppLaunch();
  EXPECT_FALSE(future.IsReady());

  delegate_.CompleteBackToApp();
  ASSERT_TRUE(future.Wait());
  EXPECT_TRUE(future.Get().ShouldAllowNavigation());
}

// Tests that a valid URL does not launch app when launch policy is to block.
TEST_F(AppLauncherTabHelperTest, AbuseDetectorPolicyBlockedForValidUrl) {
  abuse_detector_.policy = ExternalAppLaunchPolicyBlock;
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(0U, delegate_.GetAlertShownCount());
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
}

// Tests that no alert is shown on app launch failure on valid scheme.
TEST_F(AppLauncherTabHelperTest, AppLaunchingFails) {
  delegate_.SetAppLaunchShouldFail(true);
  delegate_.SetShouldAcceptPrompt(true);

  // Should not allow navigation request with App-URL.
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  // App launch should not be completed yet.
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
  EXPECT_EQ(0U, delegate_.GetAlertShownCount());
}

// Tests that an extra alert is shown on app launch failure without user
// gesture.
TEST_F(AppLauncherTabHelperTest, AppLaunchingFailsWithoutUserGesture) {
  delegate_.SetAppLaunchShouldFail(true);
  delegate_.SetShouldAcceptPrompt(true);

  // Should not allow navigation request with App-URL.
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/false,
                                      /*user_tapped_recently=*/false));
  // App launch should not be completed yet.
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
  // Two alerts (no user gesture + app launch failed).
  EXPECT_EQ(2U, delegate_.GetAlertShownCount());
  // Should not allow navigation request with App-URL.
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/false,
                                      /*user_tapped_recently=*/true));
  // App launch should not be completed yet.
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
  // Two more alerts (no user gesture + app launch failed).
  EXPECT_EQ(4U, delegate_.GetAlertShownCount());
}

// Tests that a valid URL shows an alert and launches app when launch policy is
// to prompt and user accepts.
TEST_F(AppLauncherTabHelperTest, ValidUrlPromptUserAccepts) {
  abuse_detector_.policy = ExternalAppLaunchPolicyPrompt;
  delegate_.SetShouldAcceptPrompt(true);
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));

  EXPECT_EQ(1U, delegate_.GetAlertShownCount());
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());
  EXPECT_EQ(GURL("valid://1234"), delegate_.GetLastLaunchedAppUrl());
}

// Tests that a valid URL does not launch app when launch policy is to prompt
// and user rejects.
TEST_F(AppLauncherTabHelperTest, ValidUrlPromptUserRejects) {
  abuse_detector_.policy = ExternalAppLaunchPolicyPrompt;
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
}

// Tests that a valid URL triggers a prompt if transition is not link.
TEST_F(AppLauncherTabHelperTest, ValidUrlNotLinkTransition) {
  delegate_.SetShouldAcceptPrompt(true);
  EXPECT_FALSE(TestShouldAllowRequest(
      @"valid://1234",
      /*target_frame_is_main=*/true,
      /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/true, /*user_tapped_recently=*/true,
      /*transition_type=*/ui::PageTransition::PAGE_TRANSITION_TYPED));
  EXPECT_EQ(1U, delegate_.GetAlertShownCount());
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());
}

// Tests that iTunes Urls are blocked with a prompt.
TEST_F(AppLauncherTabHelperTest, iTunesURL) {
  NSString* url_string = @"itms-apps://itunes.apple.com/us/app/appname/id123";
  delegate_.SetShouldAcceptPrompt(true);
  EXPECT_FALSE(TestShouldAllowRequest(/*url_string=*/url_string,
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(1U, delegate_.GetAlertShownCount());
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());
}

// Tests that all Shortcuts app URL schemes require a confirmation prompt even
// on user-initiated link taps.
TEST_F(AppLauncherTabHelperTest, ShortcutsURLSchemesPrompt) {
  NSArray<NSString*>* shortcuts_urls = @[
    @"shortcuts://x-callback-url/run-shortcut?name=test",
    @"shortcuts-production://x-callback-url/run-shortcut?name=test",
    @"SHORTCUTS-PRODUCTION://x-callback-url/run-shortcut?name=test",
    @"shortcuts-staging://1234",
    @"workflow://1234",
    @"workflow-production://1234",
    @"workflow000000://1234",
    @"workflow1B9AF7://1234",
    @"workflow7B72E9://1234",
    @"workflow49E845://1234",
    @"workflow55DAE1://1234",
    @"workflow3871DE://1234",
    @"workflow19BD03://1234",
    @"workflowA9A9A9://1234",
    @"workflowDB49D8://1234",
    @"workflowED4694://1234",
    @"workflowFD6631://1234",
    @"workflowFE9949://1234",
    @"workflowFEC418://1234",
    @"workflowFF4351://1234",
    @"workflowFFD426://1234",
  ];

  // When the user rejects the prompt, the Shortcuts app is not launched.
  delegate_.SetShouldAcceptPrompt(false);
  size_t expected_alert_count = 0U;
  for (NSString* url_string in shortcuts_urls) {
    SCOPED_TRACE(base::SysNSStringToUTF8(url_string));
    EXPECT_FALSE(TestShouldAllowRequest(url_string,
                                        /*target_frame_is_main=*/true,
                                        /*target_frame_is_cross_origin=*/false,
                                        /*target_window_is_cross_origin=*/false,
                                        /*is_user_initiated=*/true,
                                        /*user_tapped_recently=*/true));
    ++expected_alert_count;
    EXPECT_EQ(expected_alert_count, delegate_.GetAlertShownCount());
    EXPECT_EQ(AppLauncherAlertCause::kShortcutsURL,
              delegate_.GetLastAlertCause());
    EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
  }

  // When the user accepts the prompt, the app is launched after prompting.
  delegate_.SetShouldAcceptPrompt(true);
  EXPECT_FALSE(TestShouldAllowRequest(
      @"shortcuts-production://x-callback-url/run-shortcut?name=test",
      /*target_frame_is_main=*/true,
      /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/true,
      /*user_tapped_recently=*/true));
  EXPECT_EQ(expected_alert_count + 1U, delegate_.GetAlertShownCount());
  EXPECT_EQ(AppLauncherAlertCause::kShortcutsURL,
            delegate_.GetLastAlertCause());
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());
}

// Tests that unrelated schemes with similar prefixes do not trigger the
// Shortcuts confirmation prompt.
TEST_F(AppLauncherTabHelperTest, NonShortcutsSimilarSchemesDoNotPrompt) {
  NSArray<NSString*>* non_shortcuts_urls = @[
    @"workflowy://1234",
    @"myshortcuts://1234",
    @"shortcuts123://1234",
    @"workflow12345://1234",
    @"workflow1234567://1234",
    @"workflowzzzzzz://1234",
  ];

  size_t expected_launch_count = 0U;
  for (NSString* url_string in non_shortcuts_urls) {
    SCOPED_TRACE(base::SysNSStringToUTF8(url_string));
    EXPECT_FALSE(TestShouldAllowRequest(url_string,
                                        /*target_frame_is_main=*/true,
                                        /*target_frame_is_cross_origin=*/false,
                                        /*target_window_is_cross_origin=*/false,
                                        /*is_user_initiated=*/true,
                                        /*user_tapped_recently=*/true));
    ++expected_launch_count;
    EXPECT_EQ(0U, delegate_.GetAlertShownCount());
    EXPECT_EQ(expected_launch_count, delegate_.GetAppLaunchCount());
  }
}

// Tests that ShouldAllowRequest only launches apps for App Urls in main frame,
// or iframe when there was a recent user interaction.
TEST_F(AppLauncherTabHelperTest, ShouldAllowRequestWithAppUrl) {
  NSString* url_string = @"valid://1234";
  EXPECT_FALSE(TestShouldAllowRequest(url_string, /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/false,
                                      /*user_tapped_recently=*/false));
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  EXPECT_FALSE(TestShouldAllowRequest(url_string, /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());

  EXPECT_FALSE(TestShouldAllowRequest(url_string,
                                      /*target_frame_is_main=*/false,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/false,
                                      /*user_tapped_recently=*/false));
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());

  EXPECT_FALSE(TestShouldAllowRequest(url_string,
                                      /*target_frame_is_main=*/false,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(2U, delegate_.GetAppLaunchCount());
}

// Tests that ShouldAllowRequest always allows requests and does not launch
// apps for non App Urls.
TEST_F(AppLauncherTabHelperTest, ShouldAllowRequestWithNonAppUrl) {
  EXPECT_TRUE(TestShouldAllowRequest(
      @"http://itunes.apple.com/us/app/appname/id123",
      /*target_frame_is_main=*/true, /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false,
      /*is_user_initiated=*/true, /*user_tapped_recently=*/true));
  EXPECT_TRUE(TestShouldAllowRequest(@"file://a/b/c",
                                     /*target_frame_is_main=*/true,
                                     /*target_frame_is_cross_origin=*/false,
                                     /*target_window_is_cross_origin=*/false,
                                     /*is_user_initiated=*/true,
                                     /*user_tapped_recently=*/true));
  EXPECT_TRUE(TestShouldAllowRequest(@"about://test",
                                     /*target_frame_is_main=*/false,
                                     /*target_frame_is_cross_origin=*/false,
                                     /*target_window_is_cross_origin=*/false,
                                     /*is_user_initiated=*/true,
                                     /*user_tapped_recently=*/true));
  EXPECT_TRUE(TestShouldAllowRequest(@"data://test",
                                     /*target_frame_is_main=*/false,
                                     /*target_frame_is_cross_origin=*/false,
                                     /*target_window_is_cross_origin=*/false,
                                     /*is_user_initiated=*/true,
                                     /*user_tapped_recently=*/true));
  EXPECT_TRUE(TestShouldAllowRequest(@"blob://test",
                                     /*target_frame_is_main=*/false,
                                     /*target_frame_is_cross_origin=*/false,
                                     /*target_window_is_cross_origin=*/false,
                                     /*is_user_initiated=*/true,
                                     /*user_tapped_recently=*/true));
  EXPECT_TRUE(TestShouldAllowRequest(@"marketplace-kit://test",
                                     /*target_frame_is_main=*/false,
                                     /*target_frame_is_cross_origin=*/false,
                                     /*target_window_is_cross_origin=*/false,
                                     /*is_user_initiated=*/true,
                                     /*user_tapped_recently=*/true));
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
}

// Tests that invalid Urls are completely blocked.
TEST_F(AppLauncherTabHelperTest, InvalidUrls) {
  EXPECT_FALSE(TestShouldAllowRequest(/*url_string=*/@"",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_FALSE(TestShouldAllowRequest(@"invalid",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
}

// Tests that if web_state is not shown or if there is a UI on top of it, no
// request is triggered.
TEST_F(AppLauncherTabHelperTest, WebStateNotShown) {
  // Base case.
  NSString* url_string = @"valid://1234";
  EXPECT_FALSE(TestShouldAllowRequest(url_string, /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());

  // WebState hidden.
  web_state_.WasHidden();
  EXPECT_FALSE(TestShouldAllowRequest(url_string, /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());

  // Browser not visible.
  web_state_.WasShown();
  browser_presentation_provider_.presentingUI = YES;
  EXPECT_FALSE(TestShouldAllowRequest(url_string, /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());

  // Base case to check.
  browser_presentation_provider_.presentingUI = NO;
  EXPECT_FALSE(TestShouldAllowRequest(url_string, /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(2U, delegate_.GetAppLaunchCount());
}

// Tests that when the last committed URL is invalid, the URL is only opened
// when the last committed item is nil.
TEST_F(AppLauncherTabHelperTest, ValidUrlInvalidCommittedURL) {
  NSString* url_string = @"valid://1234";
  web_state_.SetCurrentURL(GURL());

  std::unique_ptr<web::NavigationItem> item = web::NavigationItem::Create();
  item->SetURL(GURL());

  navigation_manager_->SetLastCommittedItem(item.get());
  EXPECT_FALSE(TestShouldAllowRequest(url_string,
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  navigation_manager_->SetLastCommittedItem(nullptr);
  EXPECT_FALSE(TestShouldAllowRequest(url_string,
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());
}

// Tests that URLs with schemes that might be a security risk are blocked.
TEST_F(AppLauncherTabHelperTest, InsecureUrls) {
  EXPECT_FALSE(TestShouldAllowRequest(@"app-settings://",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
}

// Tests that tel: URLs are blocked when the target frame is cross-origin
// with respect to the source origin.
TEST_F(AppLauncherTabHelperTest, TelUrls) {
  EXPECT_FALSE(TestShouldAllowRequest(@"tel:+12345551212",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/true,
                                      /*target_window_is_cross_origin=*/true,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  EXPECT_FALSE(TestShouldAllowRequest(@"tel:+12345551212",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/true,
                                      /*target_window_is_cross_origin=*/true,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  EXPECT_FALSE(TestShouldAllowRequest(@"tel:+12345551212",
                                      /*target_frame_is_main=*/false,
                                      /*target_frame_is_cross_origin=*/true,
                                      /*target_window_is_cross_origin=*/true,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  EXPECT_FALSE(TestShouldAllowRequest(@"tel:+12345551212",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());

  EXPECT_FALSE(TestShouldAllowRequest(@"tel:+12345551212",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/false,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(2U, delegate_.GetAppLaunchCount());
}

// Tests that tel:, facetime:, facetime-prompt:, facetime-audio:,
// facetime-audio-prompt: and telprompt: URLs are blocked when the target frame
// is cross-origin with respect to the source origin, and allowed when
// same-origin.
TEST_F(AppLauncherTabHelperTest, CallWithPromptUrls) {
  NSArray<NSString*>* url_strings = @[
    @"tel:+12345551212",
    @"facetime://+12345551212",
    @"facetime-prompt://+12345551212",
    @"facetime-audio://+12345551212",
    @"telprompt:+12345551212",
    @"facetime-audio-prompt://+12345551212",
  ];
  for (NSString* url_string in url_strings) {
    EXPECT_FALSE(TestShouldAllowRequest(url_string,
                                        /*target_frame_is_main=*/true,
                                        /*target_frame_is_cross_origin=*/true,
                                        /*target_window_is_cross_origin=*/false,
                                        /*is_user_initiated=*/true,
                                        /*user_tapped_recently=*/true));
    EXPECT_EQ(0U, delegate_.GetAppLaunchCount())
        << base::SysNSStringToUTF8(url_string);

    EXPECT_FALSE(TestShouldAllowRequest(url_string,
                                        /*target_frame_is_main=*/false,
                                        /*target_frame_is_cross_origin=*/true,
                                        /*target_window_is_cross_origin=*/false,
                                        /*is_user_initiated=*/true,
                                        /*user_tapped_recently=*/true));
    EXPECT_EQ(0U, delegate_.GetAppLaunchCount())
        << base::SysNSStringToUTF8(url_string);
  }

  size_t expected_launch_count = 0U;
  for (NSString* url_string in url_strings) {
    EXPECT_FALSE(TestShouldAllowRequest(url_string,
                                        /*target_frame_is_main=*/true,
                                        /*target_frame_is_cross_origin=*/false,
                                        /*target_window_is_cross_origin=*/false,
                                        /*is_user_initiated=*/true,
                                        /*user_tapped_recently=*/true));
    ++expected_launch_count;
    EXPECT_EQ(expected_launch_count, delegate_.GetAppLaunchCount())
        << base::SysNSStringToUTF8(url_string);
  }
}

// Tests that URLs with Chrome Bundle schemes are blocked on main frames and
// iframes.
TEST_F(AppLauncherTabHelperTest, ChromeBundleUrlScheme) {
  // Get the test bundle URL Scheme.
  NSString* scheme = [[ChromeAppConstants sharedInstance] bundleURLScheme];
  NSString* url = [NSString stringWithFormat:@"%@://www.google.com", scheme];

  // Verify that the URL is blocked on iframes.
  EXPECT_FALSE(TestShouldAllowRequest(url,
                                      /*target_frame_is_main=*/false,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  EXPECT_FALSE(TestShouldAllowRequest(url,
                                      /*target_frame_is_main=*/false,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  // Verify that the URL is blocked on main frames.
  EXPECT_FALSE(TestShouldAllowRequest(url,
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
}

// Tests that ShouldAllowRequest updates the reading list correctly for non-link
// transitions regardless of the app launching success when AppLauncherRefresh
// flag is enabled.
TEST_F(AppLauncherTabHelperTest, UpdatingTheReadingList) {
  delegate_.SetShouldAcceptPrompt(false);
  // Update reading list if the transition is not a link transition.
  EXPECT_TRUE(TestReadingListUpdate(/*is_app_blocked=*/true,
                                    /*is_link_transition*/ false,
                                    /*expected_read_status*/ true));
  EXPECT_EQ(1U, delegate_.GetAlertShownCount());
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  EXPECT_TRUE(TestReadingListUpdate(/*is_app_blocked=*/false,
                                    /*is_link_transition*/ false,
                                    /*expected_read_status*/ true));
  EXPECT_EQ(2U, delegate_.GetAlertShownCount());
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  // Don't update reading list if the transition is a link transition.
  EXPECT_TRUE(TestReadingListUpdate(/*is_app_blocked=*/true,
                                    /*is_link_transition*/ true,
                                    /*expected_read_status*/ false));
  EXPECT_EQ(2U, delegate_.GetAlertShownCount());
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());

  EXPECT_TRUE(TestReadingListUpdate(/*is_app_blocked=*/false,
                                    /*is_link_transition*/ true,
                                    /*expected_read_status*/ false));
  EXPECT_EQ(2U, delegate_.GetAlertShownCount());
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());
}

// Tests that launching a SMS URL via a JavaScript redirect in the main frame
// is allowed. Covers the scenario for crbug.com/1058388
TEST_F(AppLauncherTabHelperTest, LaunchSmsApp_JavaScriptRedirect) {
  NSString* sms_url_string = @"sms:?&body=Hello%20World";
  ui::PageTransition page_transition = ui::PageTransitionFromInt(
      ui::PageTransition::PAGE_TRANSITION_LINK |
      ui::PageTransition::PAGE_TRANSITION_CLIENT_REDIRECT);
  EXPECT_FALSE(
      TestShouldAllowRequest(sms_url_string, /*target_frame_is_main=*/true,
                             /*target_frame_is_cross_origin=*/false,
                             /*target_window_is_cross_origin=*/false,
                             /*is_user_initiated=*/true,
                             /*user_tapped_recently=*/true, page_transition));
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());
}

// Test fixture for testing the app launcher interaction with enterprise policy
// URLBlocklist.
class BlockedUrlPolicyAppLauncherTabHelperTest
    : public AppLauncherTabHelperTest {
 protected:
  void SetUp() override {
    AppLauncherTabHelperTest::SetUp();

    ASSERT_TRUE(state_directory_.CreateUniqueTempDir());
    enterprise_policy_helper_ = std::make_unique<EnterprisePolicyTestHelper>(
        state_directory_.GetPath());
    ASSERT_TRUE(enterprise_policy_helper_->GetProfile());

    web_state_.SetBrowserState(enterprise_policy_helper_->GetProfile());

    policy::PolicyMap policy_map;
    base::ListValue value;
    value.Append("itms-apps://*");
    policy_map.Set(policy::key::kURLBlocklist, policy::POLICY_LEVEL_MANDATORY,
                   policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
                   base::Value(std::move(value)), nullptr);
    enterprise_policy_helper_->GetPolicyProvider()->UpdateChromePolicy(
        policy_map);

    policy_blocklist_service_ = static_cast<PolicyBlocklistService*>(
        PolicyBlocklistServiceFactory::GetForProfile(
            enterprise_policy_helper_->GetProfile()));
  }

  // Temporary directory to hold preference files.
  base::ScopedTempDir state_directory_;

  // Enterprise policy boilerplate configuration.
  std::unique_ptr<EnterprisePolicyTestHelper> enterprise_policy_helper_;
  raw_ptr<PolicyBlocklistService> policy_blocklist_service_;
};

// Tests that URLs to blocked domains do not open native apps.
TEST_F(BlockedUrlPolicyAppLauncherTabHelperTest, BlockedUrl) {
  NSString* url_string = @"itms-apps://itunes.apple.com/us/app/appname/id123";
  EXPECT_FALSE(TestShouldAllowRequest(url_string, /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
}

// Tests that URLs to non-blocked domains are able to open native apps when
// policy is blocking other domains.
TEST_F(BlockedUrlPolicyAppLauncherTabHelperTest, AllowedUrl) {
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());
  EXPECT_EQ(GURL("valid://1234"), delegate_.GetLastLaunchedAppUrl());
}

// Tests that enterprise-blocklisted custom-scheme URLs still display the
// blocked-URL error while the tab is controlled by the actor, without launching
// external apps.
TEST_F(BlockedUrlPolicyAppLauncherTabHelperTest,
       BlockedUrlStillDisplaysErrorWhileActorControlled) {
  constexpr char kBlockedAppUrl[] =
      "itms-apps://itunes.apple.com/us/app/appname/id123";
  // Wait for the async policy update and `URLBlocklistManager` rebuild so the
  // `itms-apps://*` rule configured in `SetUp()` is active.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return policy_blocklist_service_->GetURLBlocklistState(
               GURL(kBlockedAppUrl)) ==
           policy::URLBlocklist::URLBlocklistState::URL_IN_BLOCKLIST;
  }));

  ActorTabHelper::CreateForWebState(&web_state_);
  ActorTabHelper* actor_tab_helper = ActorTabHelper::FromWebState(&web_state_);
  ASSERT_NE(nullptr, actor_tab_helper);
  actor_tab_helper->SetControlState(actor::ActorControlState::kActorControlled);

  const web::WebStatePolicyDecider::PolicyDecision decision =
      GetShouldAllowRequestPolicyDecision(
          base::SysUTF8ToNSString(kBlockedAppUrl),
          /*target_frame_is_main=*/true,
          /*target_frame_is_cross_origin=*/false,
          /*target_window_is_cross_origin=*/false,
          /*is_user_initiated=*/true,
          /*user_tapped_recently=*/true);
  EXPECT_TRUE(decision.ShouldCancelNavigation());
  EXPECT_TRUE(decision.ShouldDisplayError());
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
  EXPECT_EQ(0U, delegate_.GetAlertShownCount());
}

// Test fixture for incognito AppLauncherTabHelper class.
class IncognitoAppLauncherTabHelperTest : public AppLauncherTabHelperTest {
 protected:
  void SetUp() override {
    incognito_ = true;
    AppLauncherTabHelperTest::SetUp();
  }
};

// Tests that opening an external App from incognito tab always triggers a
// prompt.
TEST_F(IncognitoAppLauncherTabHelperTest, ValidUrlPromptUserAccepts) {
  delegate_.SetShouldAcceptPrompt(true);
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(1U, delegate_.GetAlertShownCount());
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());
  EXPECT_EQ(GURL("valid://1234"), delegate_.GetLastLaunchedAppUrl());
}

// Tests that a second prompt is triggered when failing to open an external app
// from incognito.
TEST_F(IncognitoAppLauncherTabHelperTest, AppLaunchFails) {
  delegate_.SetShouldAcceptPrompt(true);
  delegate_.SetAppLaunchShouldFail(true);
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(2U, delegate_.GetAlertShownCount());
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
}

// Tests that custom-scheme app URLs are silently cancelled without launching
// external apps or showing confirmation alerts while the tab is controlled by
// the actor, and resume normal behavior once paused or inactive.
TEST_F(AppLauncherTabHelperTest, SuppressAppLaunchWhileActorControlled) {
  ActorTabHelper::CreateForWebState(&web_state_);
  ActorTabHelper* actor_tab_helper = ActorTabHelper::FromWebState(&web_state_);
  ASSERT_NE(nullptr, actor_tab_helper);

  actor_tab_helper->SetControlState(actor::ActorControlState::kActorControlled);

  // Regular HTTP(S) navigations are still allowed while actor-controlled.
  EXPECT_TRUE(TestShouldAllowRequest(@"https://www.linkedin.com/in/example",
                                     /*target_frame_is_main=*/true,
                                     /*target_frame_is_cross_origin=*/false,
                                     /*target_window_is_cross_origin=*/false,
                                     /*is_user_initiated=*/false,
                                     /*user_tapped_recently=*/false));

  // User-initiated and non-user-initiated custom-scheme requests should cancel
  // silently without displaying an error, launching the app, or showing an
  // alert.
  const web::WebStatePolicyDecider::PolicyDecision decision =
      GetShouldAllowRequestPolicyDecision(
          @"valid://1234",
          /*target_frame_is_main=*/true,
          /*target_frame_is_cross_origin=*/false,
          /*target_window_is_cross_origin=*/false,
          /*is_user_initiated=*/true,
          /*user_tapped_recently=*/true);
  EXPECT_TRUE(decision.ShouldCancelNavigation());
  EXPECT_FALSE(decision.ShouldDisplayError());

  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/false,
                                      /*user_tapped_recently=*/false));
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
  EXPECT_EQ(0U, delegate_.GetAlertShownCount());

  // Direct `RequestToLaunchApp()` calls are also suppressed while controlled.
  tab_helper_->RequestToLaunchApp(GURL("valid://1234"),
                                  GURL("https://chromium.org"),
                                  /*link_transition=*/true,
                                  /*is_user_initiated=*/true,
                                  /*user_tapped_recently=*/true);
  EXPECT_EQ(0U, delegate_.GetAppLaunchCount());
  EXPECT_EQ(0U, delegate_.GetAlertShownCount());

  // Pausing (user takeover) restores normal app launching.
  actor_tab_helper->SetControlState(actor::ActorControlState::kUserControlled);
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://1234",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(1U, delegate_.GetAppLaunchCount());
  EXPECT_EQ(GURL("valid://1234"), delegate_.GetLastLaunchedAppUrl());

  // Returning to inactive also permits normal app launching.
  actor_tab_helper->SetControlState(actor::ActorControlState::kInactive);
  EXPECT_FALSE(TestShouldAllowRequest(@"valid://5678",
                                      /*target_frame_is_main=*/true,
                                      /*target_frame_is_cross_origin=*/false,
                                      /*target_window_is_cross_origin=*/false,
                                      /*is_user_initiated=*/true,
                                      /*user_tapped_recently=*/true));
  EXPECT_EQ(2U, delegate_.GetAppLaunchCount());
  EXPECT_EQ(GURL("valid://5678"), delegate_.GetLastLaunchedAppUrl());
}
