// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/mini_map/model/mini_map_tab_helper.h"

#import <memory>
#import <optional>

#import "base/functional/bind.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/ios/wait_util.h"
#import "base/test/scoped_feature_list.h"
#import "components/search_engines/template_url_service.h"
#import "components/signin/public/identity_manager/identity_test_environment.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/sync_preferences/testing_pref_service_syncable.h"
#import "ios/chrome/browser/download/model/external_app_util.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/mini_map/model/mini_map_service_factory.h"
#import "ios/chrome/browser/search_engines/model/template_url_service_factory.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/mini_map_commands.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_variations_service.h"
#import "ios/chrome/test/providers/mini_map/test_mini_map.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/apple/url_conversions.h"
#import "net/base/url_util.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

namespace {

// A link to Google SRP.
NSString* const kGoogleSRPPage = @"https://www.google.com/search?q=foo";

// A UL to Maps.
NSString* const kMapsLink = @"https://maps.google.com/maps/foo";

// A valid query parameter to mark URL valid for
// MiniMapTabHelperTestMiniMapControllerFactory.
NSString* const kValidQuery = @"valid=true";

// A valid Google Maps link handled by `MiniMapTabHelper` and its expected
// campaign-decorated URL.
NSString* const kValidGoogleMapsLink =
    @"https://www.google.com/maps/foo?valid=true";
NSString* const kExpectedDecoratedGoogleMapsLink =
    @"https://www.google.com/maps/foo?valid=true&utm_campaign=as-npt-bling";

// A webstate that records its last open url.
class TestFakeWebState : public web::FakeWebState {
 public:
  void OpenURL(const web::WebState::OpenURLParams& params) override {
    last_open_url_params_ =
        std::make_unique<web::WebState::OpenURLParams>(params);
  }
  web::WebState::OpenURLParams* last_open_url_params() {
    return last_open_url_params_.get();
  }

 private:
  std::unique_ptr<web::WebState::OpenURLParams> last_open_url_params_;
};

}  // namespace

// A Mini map factory that filters out some handled URLs based on their queries.
@interface MiniMapTabHelperTestMiniMapControllerFactory
    : NSObject <MiniMapControllerFactory>
@property(nonatomic, copy) NSString* customCampaignToken;
@property(nonatomic, assign) BOOL bypassNativePreview;
@end

@implementation MiniMapTabHelperTestMiniMapControllerFactory

- (id<MiniMapController>)createMiniMapController {
  return nil;
}

- (BOOL)canHandleURL:(NSURL*)url {
  return [url.query containsString:kValidQuery];
}

- (GURL)URLByAppendingCampaignTokenIfNeeded:(const GURL&)url {
  if (self.customCampaignToken) {
    return net::AppendQueryParameter(
        url, "utm_campaign", base::SysNSStringToUTF8(self.customCampaignToken));
  }
  return url;
}

- (BOOL)URLHasCampaignToken:(const GURL&)url {
  if (self.customCampaignToken) {
    std::string value;
    if (net::GetValueForKeyInQuery(url, "utm_campaign", &value) &&
        value == base::SysNSStringToUTF8(self.customCampaignToken)) {
      return YES;
    }
  }
  return NO;
}

- (BOOL)isMapsNativePreviewBypassEnabled {
  return self.bypassNativePreview;
}

@end

class MiniMapTabHelperTest : public PlatformTest {
 public:
  MiniMapTabHelperTest() : application_(OCMClassMock([UIApplication class])) {}

  // Whether the Native Preview bypass experiment is enabled for this
  // fixture. Must be known before the MiniMapService is created in SetUp().
  virtual bool IsBypassNativePreviewEnabled() { return false; }

  void SetUp() override {
    PlatformTest::SetUp();
    scoped_variations_service_.Get()->OverrideStoredPermanentCountry("us");

    factory_ = [[MiniMapTabHelperTestMiniMapControllerFactory alloc] init];
    factory_.bypassNativePreview = IsBypassNativePreviewEnabled();
    ios::provider::test::SetMiniMapControllerFactory(factory_);

    OCMStub([application_ sharedApplication]).andReturn(application_);
    OCMStub([application_ canOpenURL:GetGoogleMapsAppURL()])
        .andDo(^(NSInvocation* invocation) {
          [invocation setReturnValue:&google_maps_installed_];
        });

    MiniMapServiceFactory::GetInstance();
    TestProfileIOS::Builder test_profile_builder;

    test_profile_builder.AddTestingFactory(
        ios::TemplateURLServiceFactory::GetInstance(),
        ios::TemplateURLServiceFactory::GetDefaultFactory());

    profile_ = std::move(test_profile_builder).Build();

    web::WebState::CreateParams params(profile_.get());

    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    navigation_manager_ = navigation_manager.get();
    web_state_.SetNavigationManager(std::move(navigation_manager));
    web_state_.SetBrowserState(profile_.get());
    web_state_.WasShown();

    MiniMapTabHelper::CreateForWebState(&web_state_);
    tab_helper_ = MiniMapTabHelper::FromWebState(&web_state_);
    template_url_service_ =
        ios::TemplateURLServiceFactory::GetForProfile(profile_.get());
    template_url_service_->Load();
    ASSERT_TRUE(base::test::ios::WaitUntilConditionOrTimeout(
        base::test::ios::kWaitForActionTimeout, ^{
          return template_url_service_->loaded();
        }));
    mini_map_commands_handler_ =
        OCMStrictProtocolMock(@protocol(MiniMapCommands));
    tab_helper_->SetMiniMapCommands(mini_map_commands_handler_);
  }

  void TearDown() override {
    google_maps_installed_ = false;
    [[NSNotificationCenter defaultCenter]
        postNotificationName:UIApplicationDidBecomeActiveNotification
                      object:nil];
    [application_ stopMocking];
    ios::provider::test::SetMiniMapControllerFactory(nil);
    PlatformTest::TearDown();
  }

  [[nodiscard]] bool TestShouldAllowRequest(
      NSString* web_state_url_string,
      NSString* url_string,
      bool feature_enabled,
      bool google_maps_installed,
      ui::PageTransition transition_type) {
    NSURL* web_state_url = [NSURL URLWithString:web_state_url_string];
    NSURL* url = [NSURL URLWithString:url_string];
    web_state_.SetCurrentURL(net::GURLWithNSURL(web_state_url));
    web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
    profile_->GetSyncablePrefs()->SetBoolean(prefs::kIosMiniMapShowNativeMap,
                                             feature_enabled);

    google_maps_installed_ = google_maps_installed;
    [[NSNotificationCenter defaultCenter]
        postNotificationName:UIApplicationDidBecomeActiveNotification
                      object:nil];

    const web::WebStatePolicyDecider::RequestInfo request_info(
        transition_type, /*target_frame_is_main*/ true,
        /*target_frame_is_cross_origin*/ false,
        /*target_window_is_cross_origin*/ false, /*user_initiated*/ true,
        /*user_tapped_recently=*/true, /*source_frame_origin=*/std::nullopt);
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
    EXPECT_TRUE(callback_called);

    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, task_environment_.QuitClosure());
    task_environment_.RunUntilQuit();
    return policy_decision.ShouldAllowNavigation();
  }

  base::test::ScopedFeatureList feature_list_;
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  IOSChromeScopedTestingVariationsService scoped_variations_service_;
  MiniMapTabHelperTestMiniMapControllerFactory* factory_;
  std::unique_ptr<TestProfileIOS> profile_;
  id application_;
  TestFakeWebState web_state_;
  raw_ptr<web::FakeNavigationManager> navigation_manager_ = nullptr;
  raw_ptr<MiniMapTabHelper> tab_helper_ = nullptr;
  raw_ptr<TemplateURLService> template_url_service_ = nullptr;
  id mini_map_commands_handler_;
  bool google_maps_installed_;
};

// Test all the combinations of conditions for ShouldAllowRequest.
TEST_F(MiniMapTabHelperTest, TestNavigations) {
  const int google_srp_index = 1 << 0;
  const int link_to_maps_index = 1 << 1;
  const int feature_enabled_index = 1 << 2;
  const int google_maps_not_installed_index = 1 << 3;
  const int transition_type_index = 1 << 4;
  const int handled_url_index = 1 << 5;
  const int total = 1 << 6;

  for (int scenario = 0; scenario < total; scenario++) {
    NSString* web_state_url =
        (scenario & google_srp_index) ? kGoogleSRPPage : kMapsLink;
    NSString* url =
        (scenario & link_to_maps_index) ? kMapsLink : kGoogleSRPPage;
    bool feature_enabled = scenario & feature_enabled_index;
    bool google_maps_not_installed = scenario & google_maps_not_installed_index;
    if (scenario & handled_url_index) {
      url = [url stringByAppendingFormat:@"?%@", kValidQuery];
    }
    ui::PageTransition transition_type =
        (scenario & transition_type_index)
            ? ui::PageTransition::PAGE_TRANSITION_LINK
            : ui::PageTransition::PAGE_TRANSITION_AUTO_BOOKMARK;
    if (scenario == total - 1) {
      NSString* expected_url_string =
          [url stringByAppendingString:@"&utm_campaign=as-npt-bling"];
      OCMExpect([mini_map_commands_handler_
          presentMiniMapNativePreviewForURL:
              [NSURL URLWithString:expected_url_string]]);
    }
    bool res =
        TestShouldAllowRequest(web_state_url, url, feature_enabled,
                               !google_maps_not_installed, transition_type);
    EXPECT_OCMOCK_VERIFY(mini_map_commands_handler_);
    // Navigation should be blocked if all conditions are true, regardless of
    // whether the mini map feature is enabled in the treatment arm.
    bool expected_allow = (scenario | feature_enabled_index) != total - 1;
    EXPECT_EQ(expected_allow, res);
  }
}

// Test that when the feature is disabled in the treatment arm, the URL is
// modified and opened with utm_campaign=as-npt-bling.
TEST_F(MiniMapTabHelperTest, TestTreatmentLoggingWhenDisabled) {
  NSString* const kGoogleMapsLink =
      @"https://www.google.com/maps/foo?valid=true";

  bool res = TestShouldAllowRequest(kGoogleSRPPage, kGoogleMapsLink,
                                    /*feature_enabled=*/false,
                                    /*google_maps_installed=*/false,
                                    ui::PageTransition::PAGE_TRANSITION_LINK);

  // Navigation should be blocked (returns false).
  EXPECT_FALSE(res);

  // Check that a new URL was opened with the utm_campaign parameter.
  web::WebState::OpenURLParams* params = web_state_.last_open_url_params();
  ASSERT_TRUE(params);
  EXPECT_EQ(
      params->url.spec(),
      "https://www.google.com/maps/foo?valid=true&utm_campaign=as-npt-bling");
}

// Test that a URL with google.com/maps/... is intercepted when all conditions
// are met.
TEST_F(MiniMapTabHelperTest, TestGoogleMapsURL) {
  NSString* const kGoogleMapsLink =
      @"https://www.google.com/maps/foo?valid=true";
  NSString* const kExpectedLink =
      @"https://www.google.com/maps/foo?valid=true&utm_campaign=as-npt-bling";

  OCMExpect([mini_map_commands_handler_
      presentMiniMapNativePreviewForURL:[NSURL URLWithString:kExpectedLink]]);
  bool res = TestShouldAllowRequest(kGoogleSRPPage, kGoogleMapsLink,
                                    /*feature_enabled=*/true,
                                    /*google_maps_installed=*/false,
                                    ui::PageTransition::PAGE_TRANSITION_LINK);

  // Navigation should be blocked (returns false).
  EXPECT_FALSE(res);
  EXPECT_OCMOCK_VERIFY(mini_map_commands_handler_);
}

// Test that a URL with google.com/maps?... is intercepted when all conditions
// are met.
TEST_F(MiniMapTabHelperTest, TestGoogleMapsURLWithoutTrailingSlash) {
  NSString* const kGoogleMapsLink =
      @"https://www.google.com/"
      @"maps?sca_esv=189c82b39954af99&output=search&q=restaurants&valid=true";
  NSString* const kExpectedLink =
      @"https://www.google.com/"
      @"maps?sca_esv=189c82b39954af99&output=search&q=restaurants&valid=true"
      @"&utm_campaign=as-npt-bling";

  OCMExpect([mini_map_commands_handler_
      presentMiniMapNativePreviewForURL:[NSURL URLWithString:kExpectedLink]]);
  bool res = TestShouldAllowRequest(kGoogleSRPPage, kGoogleMapsLink,
                                    /*feature_enabled=*/true,
                                    /*google_maps_installed=*/false,
                                    ui::PageTransition::PAGE_TRANSITION_LINK);

  // Navigation should be blocked (returns false).
  EXPECT_FALSE(res);
  EXPECT_OCMOCK_VERIFY(mini_map_commands_handler_);
}

// Test that URLs not meeting all interception criteria are not intercepted.
TEST_F(MiniMapTabHelperTest, TestURLsNotIntercepted) {
  // A list of URLs that should not be intercepted.
  NSArray<NSString*>* non_intercepted_urls = @[
    // Not handleable by MiniMapController (does not contain kValidQuery).
    @"https://www.google.com/maps",
    // Path does not start with /maps/ or equal to /maps.
    @"https://www.google.com/mapsbutnotreallymaps?valid=true",
    // Path is completely different.
    @"https://www.google.com/search?q=maps&valid=true",
    // Host is not google.com or maps.google.*.
    @"https://www.example.com/maps?valid=true",
  ];

  for (NSString* url in non_intercepted_urls) {
    bool res = TestShouldAllowRequest(kGoogleSRPPage, url,
                                      /*feature_enabled=*/true,
                                      /*google_maps_installed=*/false,
                                      ui::PageTransition::PAGE_TRANSITION_LINK);
    // Navigation should be allowed (returns true).
    EXPECT_TRUE(res) << "URL should not be intercepted: "
                     << base::SysNSStringToUTF8(url);
  }
}

// Tests that multiple consecutive intercepted requests are both canceled and
// presented.
TEST_F(MiniMapTabHelperTest, TestReentrancy) {
  NSString* const kGoogleMapsLink1 =
      @"https://www.google.com/maps/foo?valid=true";
  NSString* const kGoogleMapsLink2 =
      @"https://www.google.com/maps/bar?valid=true";
  NSString* const kExpectedLink1 =
      @"https://www.google.com/maps/foo?valid=true&utm_campaign=as-npt-bling";
  NSString* const kExpectedLink2 =
      @"https://www.google.com/maps/bar?valid=true&utm_campaign=as-npt-bling";

  OCMExpect([mini_map_commands_handler_
      presentMiniMapNativePreviewForURL:[NSURL URLWithString:kExpectedLink1]]);
  OCMExpect([mini_map_commands_handler_
      presentMiniMapNativePreviewForURL:[NSURL URLWithString:kExpectedLink2]]);

  web_state_.SetCurrentURL(
      net::GURLWithNSURL([NSURL URLWithString:kGoogleSRPPage]));
  web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  profile_->GetSyncablePrefs()->SetBoolean(prefs::kIosMiniMapShowNativeMap,
                                           true);
  google_maps_installed_ = false;
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidBecomeActiveNotification
                    object:nil];

  const web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransition::PAGE_TRANSITION_LINK, /*target_frame_is_main*/ true,
      /*target_frame_is_cross_origin*/ false,
      /*target_window_is_cross_origin*/ false, /*user_initiated*/ true,
      /*user_tapped_recently=*/true, /*source_frame_origin=*/std::nullopt);

  __block bool callback1_called = false;
  __block web::WebStatePolicyDecider::PolicyDecision decision1 =
      web::WebStatePolicyDecider::PolicyDecision::Allow();
  auto callback1 =
      base::BindOnce(^(web::WebStatePolicyDecider::PolicyDecision decision) {
        decision1 = decision;
        callback1_called = true;
      });

  tab_helper_->ShouldAllowRequest(
      [NSURLRequest requestWithURL:[NSURL URLWithString:kGoogleMapsLink1]],
      request_info, std::move(callback1));

  EXPECT_TRUE(callback1_called);
  EXPECT_FALSE(decision1.ShouldAllowNavigation());

  __block bool callback2_called = false;
  __block web::WebStatePolicyDecider::PolicyDecision decision2 =
      web::WebStatePolicyDecider::PolicyDecision::Allow();
  auto callback2 =
      base::BindOnce(^(web::WebStatePolicyDecider::PolicyDecision decision) {
        decision2 = decision;
        callback2_called = true;
      });

  tab_helper_->ShouldAllowRequest(
      [NSURLRequest requestWithURL:[NSURL URLWithString:kGoogleMapsLink2]],
      request_info, std::move(callback2));

  EXPECT_TRUE(callback2_called);
  EXPECT_FALSE(decision2.ShouldAllowNavigation());

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, task_environment_.QuitClosure());
  task_environment_.RunUntilQuit();

  EXPECT_OCMOCK_VERIFY(mini_map_commands_handler_);
}

// Test that when in an excluded country, the request is not intercepted at all.
TEST_F(MiniMapTabHelperTest, TestFeatureDisabledInExcludedCountry) {
  scoped_variations_service_.Get()->OverrideStoredPermanentCountry("fr");

  NSString* const kGoogleMapsLink =
      @"https://www.google.com/maps/foo?valid=true";

  bool res = TestShouldAllowRequest(kGoogleSRPPage, kGoogleMapsLink,
                                    /*feature_enabled=*/true,
                                    /*google_maps_installed=*/false,
                                    ui::PageTransition::PAGE_TRANSITION_LINK);

  // Navigation should be allowed (returns true).
  EXPECT_TRUE(res);
}

// Test that dynamic campaign tokens configured by the provider are appended
// to the URL presented to Native Preview in the treatment arm.
TEST_F(MiniMapTabHelperTest, TestDynamicMendelCampaignTokenTreatment) {
  factory_.customCampaignToken = @"as-npt-dynamic-123";
  NSString* const kGoogleMapsLink =
      @"https://www.google.com/maps/foo?valid=true";
  NSString* const kExpectedURL =
      @"https://www.google.com/maps/"
      @"foo?valid=true&utm_campaign=as-npt-dynamic-123";

  OCMExpect([mini_map_commands_handler_
      presentMiniMapNativePreviewForURL:[NSURL URLWithString:kExpectedURL]]);

  bool res = TestShouldAllowRequest(kGoogleSRPPage, kGoogleMapsLink,
                                    /*feature_enabled=*/true,
                                    /*google_maps_installed=*/false,
                                    ui::PageTransition::PAGE_TRANSITION_LINK);

  EXPECT_OCMOCK_VERIFY(mini_map_commands_handler_);
  EXPECT_FALSE(res);
}

// Test that when a URL already contains the dynamic campaign token, it is
// allowed immediately to prevent navigation loops.
TEST_F(MiniMapTabHelperTest, TestDynamicCampaignTokenLoopPrevention) {
  factory_.customCampaignToken = @"as-npt-dynamic-123";
  NSString* const kDecoratedGoogleMapsLink =
      @"https://www.google.com/maps/"
      @"foo?valid=true&utm_campaign=as-npt-dynamic-123";

  bool res = TestShouldAllowRequest(kGoogleSRPPage, kDecoratedGoogleMapsLink,
                                    /*feature_enabled=*/true,
                                    /*google_maps_installed=*/false,
                                    ui::PageTransition::PAGE_TRANSITION_LINK);

  EXPECT_TRUE(res);
}

// Test that dynamic campaign tokens configured by the provider are appended
// to the URL when the feature is disabled by the user (opt-out).
TEST_F(MiniMapTabHelperTest, TestDynamicCampaignTokenOptOut) {
  factory_.customCampaignToken = @"as-npt-dynamic-789";

  NSString* const kGoogleMapsLink =
      @"https://www.google.com/maps/foo?valid=true";

  bool res = TestShouldAllowRequest(kGoogleSRPPage, kGoogleMapsLink,
                                    /*feature_enabled=*/false,
                                    /*google_maps_installed=*/false,
                                    ui::PageTransition::PAGE_TRANSITION_LINK);

  // Navigation should be blocked (returns false).
  EXPECT_FALSE(res);

  // Check that a new URL was opened with the dynamic campaign parameter.
  web::WebState::OpenURLParams* params = web_state_.last_open_url_params();
  ASSERT_TRUE(params);
  EXPECT_EQ(params->url.spec(),
            "https://www.google.com/maps/"
            "foo?valid=true&utm_campaign=as-npt-dynamic-789");
}

// Tests that when Google Maps is installed and the bypass flag is disabled,
// standard behavior is preserved: interception is skipped (returns true).
TEST_F(MiniMapTabHelperTest, NoBypassWhenGoogleMapsInstalledAndFlagDisabled) {
  NSString* const kGoogleMapsLink =
      @"https://www.google.com/maps/foo?valid=true";

  // Verify Native Preview is NOT presented.
  OCMReject([mini_map_commands_handler_
      presentMiniMapNativePreviewForURL:[OCMArg any]]);

  bool res = TestShouldAllowRequest(kGoogleSRPPage, kGoogleMapsLink,
                                    /*feature_enabled=*/true,
                                    /*google_maps_installed=*/true,
                                    ui::PageTransition::PAGE_TRANSITION_LINK);

  // Interception is skipped when Google Maps is installed and flag is off.
  EXPECT_TRUE(res);
  EXPECT_OCMOCK_VERIFY(mini_map_commands_handler_);
}

// Tests that synchronously destroying the WebState inside the policy decision
// callback does not cause a use-after-free in the opt-out or treatment arms.
TEST_F(MiniMapTabHelperTest, WebStateDestroyedInPolicyCallback) {
  NSString* const kGoogleMapsLink =
      @"https://www.google.com/maps/foo?valid=true";
  const web::WebStatePolicyDecider::RequestInfo request_info(
      ui::PageTransition::PAGE_TRANSITION_LINK, /*target_frame_is_main=*/true,
      /*target_frame_is_cross_origin=*/false,
      /*target_window_is_cross_origin=*/false, /*user_initiated=*/true,
      /*user_tapped_recently=*/true, /*source_frame_origin=*/std::nullopt);

  auto create_web_state = [&]() {
    auto web_state = std::make_unique<TestFakeWebState>();
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    web_state->SetBrowserState(profile_.get());
    web_state->WasShown();
    MiniMapTabHelper::CreateForWebState(web_state.get());
    web_state->SetCurrentURL(
        net::GURLWithNSURL([NSURL URLWithString:kGoogleSRPPage]));
    web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
    return web_state;
  };

  google_maps_installed_ = false;
  [[NSNotificationCenter defaultCenter]
      postNotificationName:UIApplicationDidBecomeActiveNotification
                    object:nil];

  // Case 1: Opt-out arm destroys WebState inside `PolicyDecision::Cancel()`.
  {
    profile_->GetSyncablePrefs()->SetBoolean(prefs::kIosMiniMapShowNativeMap,
                                             false);
    std::unique_ptr<TestFakeWebState> local_web_state = create_web_state();
    MiniMapTabHelper* helper =
        MiniMapTabHelper::FromWebState(local_web_state.get());
    helper->SetMiniMapCommands(mini_map_commands_handler_);

    bool callback_called = false;
    auto callback = base::BindOnce(
        [](std::unique_ptr<TestFakeWebState>* ws_slot, bool* called,
           web::WebStatePolicyDecider::PolicyDecision decision) {
          *called = true;
          EXPECT_FALSE(decision.ShouldAllowNavigation());
          ws_slot->reset();
        },
        &local_web_state, &callback_called);

    helper->ShouldAllowRequest(
        [NSURLRequest requestWithURL:[NSURL URLWithString:kGoogleMapsLink]],
        request_info, std::move(callback));
    EXPECT_TRUE(callback_called);
    EXPECT_FALSE(local_web_state);
  }

  // Case 2: Treatment arm destroys WebState inside `PolicyDecision::Cancel()`,
  // which cancels the posted preview presentation task via `weak_ptr_factory_`.
  {
    profile_->GetSyncablePrefs()->SetBoolean(prefs::kIosMiniMapShowNativeMap,
                                             true);
    std::unique_ptr<TestFakeWebState> local_web_state = create_web_state();
    MiniMapTabHelper* helper =
        MiniMapTabHelper::FromWebState(local_web_state.get());
    helper->SetMiniMapCommands(mini_map_commands_handler_);

    OCMReject([mini_map_commands_handler_
        presentMiniMapNativePreviewForURL:[OCMArg any]]);

    bool callback_called = false;
    auto callback = base::BindOnce(
        [](std::unique_ptr<TestFakeWebState>* ws_slot, bool* called,
           web::WebStatePolicyDecider::PolicyDecision decision) {
          *called = true;
          EXPECT_FALSE(decision.ShouldAllowNavigation());
          ws_slot->reset();
        },
        &local_web_state, &callback_called);

    helper->ShouldAllowRequest(
        [NSURLRequest requestWithURL:[NSURL URLWithString:kGoogleMapsLink]],
        request_info, std::move(callback));
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, task_environment_.QuitClosure());
    task_environment_.RunUntilQuit();
    EXPECT_TRUE(callback_called);
    EXPECT_FALSE(local_web_state);
    EXPECT_OCMOCK_VERIFY(mini_map_commands_handler_);
  }
}

// Tests that Google Maps navigations are not intercepted while the tab is
// actively controlled by the actor (neither presenting the native preview sheet
// nor rewriting the URL in the opt-out arm), and resume normal interception
// once paused or inactive.
TEST_F(MiniMapTabHelperTest, DoesNotInterceptWhileActorControlled) {
  ActorTabHelper::CreateForWebState(&web_state_);
  ActorTabHelper* actor_tab_helper = ActorTabHelper::FromWebState(&web_state_);
  ASSERT_NE(nullptr, actor_tab_helper);

  actor_tab_helper->SetControlState(actor::ActorControlState::kActorControlled);

  // Treatment arm: allowed in-browser without presenting the native preview.
  EXPECT_TRUE(TestShouldAllowRequest(kGoogleSRPPage, kValidGoogleMapsLink,
                                     /*feature_enabled=*/true,
                                     /*google_maps_installed=*/false,
                                     ui::PageTransition::PAGE_TRANSITION_LINK));
  EXPECT_OCMOCK_VERIFY(mini_map_commands_handler_);
  EXPECT_EQ(nullptr, web_state_.last_open_url_params());

  // Opt-out arm: allowed in-browser without cancelling and reopening with a
  // campaign token.
  EXPECT_TRUE(TestShouldAllowRequest(kGoogleSRPPage, kValidGoogleMapsLink,
                                     /*feature_enabled=*/false,
                                     /*google_maps_installed=*/false,
                                     ui::PageTransition::PAGE_TRANSITION_LINK));
  EXPECT_OCMOCK_VERIFY(mini_map_commands_handler_);
  EXPECT_EQ(nullptr, web_state_.last_open_url_params());

  // Pausing (user takeover) restores normal interception.
  actor_tab_helper->SetControlState(actor::ActorControlState::kUserControlled);
  OCMExpect([mini_map_commands_handler_
      presentMiniMapNativePreviewForURL:
          [NSURL URLWithString:kExpectedDecoratedGoogleMapsLink]]);
  EXPECT_FALSE(TestShouldAllowRequest(
      kGoogleSRPPage, kValidGoogleMapsLink, /*feature_enabled=*/true,
      /*google_maps_installed=*/false,
      ui::PageTransition::PAGE_TRANSITION_LINK));
  EXPECT_OCMOCK_VERIFY(mini_map_commands_handler_);

  // Stopping the actor restores normal interception.
  actor_tab_helper->SetControlState(actor::ActorControlState::kInactive);
  OCMExpect([mini_map_commands_handler_
      presentMiniMapNativePreviewForURL:
          [NSURL URLWithString:kExpectedDecoratedGoogleMapsLink]]);
  EXPECT_FALSE(TestShouldAllowRequest(
      kGoogleSRPPage, kValidGoogleMapsLink, /*feature_enabled=*/true,
      /*google_maps_installed=*/false,
      ui::PageTransition::PAGE_TRANSITION_LINK));
  EXPECT_OCMOCK_VERIFY(mini_map_commands_handler_);
}

#pragma mark - MiniMapTabHelperBypassEnabledTest

// Fixture with the Native Preview bypass experiment enabled. The flag is
// read once when MiniMapService is created in SetUp(), so it must be
// configured by the fixture rather than set from the test body.
class MiniMapTabHelperBypassEnabledTest : public MiniMapTabHelperTest {
 public:
  bool IsBypassNativePreviewEnabled() override { return true; }
};

// Tests that when Google Maps is installed and the bypass flag is enabled,
// the URL is intercepted and forwarded to the MiniMap handler (which delegates
// to ExperienceKit to open Google Maps directly instead of showing the preview
// sheet).
TEST_F(MiniMapTabHelperBypassEnabledTest,
       BypassNativePreviewWhenGoogleMapsInstalled) {
  NSString* const kGoogleMapsLink =
      @"https://www.google.com/maps/foo?valid=true";
  NSString* const kExpectedLink =
      @"https://www.google.com/maps/foo?valid=true&utm_campaign=as-npt-bling";

  // Verify the URL is intercepted and passed to the handler.
  OCMExpect([mini_map_commands_handler_
      presentMiniMapNativePreviewForURL:[NSURL URLWithString:kExpectedLink]]);

  bool res = TestShouldAllowRequest(kGoogleSRPPage, kGoogleMapsLink,
                                    /*feature_enabled=*/true,
                                    /*google_maps_installed=*/true,
                                    ui::PageTransition::PAGE_TRANSITION_LINK);

  // Interception is active, so standard web navigation is blocked.
  EXPECT_FALSE(res);
  EXPECT_OCMOCK_VERIFY(mini_map_commands_handler_);
}

// Tests that when Google Maps is installed and the bypass flag is enabled,
// navigations are not intercepted to launch Google Maps while the tab is
// actively controlled by the actor, and resume bypass once user-controlled.
TEST_F(MiniMapTabHelperBypassEnabledTest, DoesNotBypassWhileActorControlled) {
  ActorTabHelper::CreateForWebState(&web_state_);
  ActorTabHelper* actor_tab_helper = ActorTabHelper::FromWebState(&web_state_);
  ASSERT_NE(nullptr, actor_tab_helper);

  actor_tab_helper->SetControlState(actor::ActorControlState::kActorControlled);
  EXPECT_TRUE(TestShouldAllowRequest(kGoogleSRPPage, kValidGoogleMapsLink,
                                     /*feature_enabled=*/true,
                                     /*google_maps_installed=*/true,
                                     ui::PageTransition::PAGE_TRANSITION_LINK));
  EXPECT_OCMOCK_VERIFY(mini_map_commands_handler_);

  actor_tab_helper->SetControlState(actor::ActorControlState::kUserControlled);
  OCMExpect([mini_map_commands_handler_
      presentMiniMapNativePreviewForURL:
          [NSURL URLWithString:kExpectedDecoratedGoogleMapsLink]]);
  EXPECT_FALSE(TestShouldAllowRequest(
      kGoogleSRPPage, kValidGoogleMapsLink, /*feature_enabled=*/true,
      /*google_maps_installed=*/true,
      ui::PageTransition::PAGE_TRANSITION_LINK));
  EXPECT_OCMOCK_VERIFY(mini_map_commands_handler_);
}
