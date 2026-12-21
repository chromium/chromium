// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tabs/model/tab_helper_util.h"

#import <Foundation/Foundation.h>

#import <memory>
#import <optional>
#import <string>
#import <utility>

#import "base/functional/bind.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/enterprise/browser/reporting/reporting_features.h"
#import "components/enterprise/net/core/features.h"
#import "components/enterprise/net/core/mock_enterprise_proxy_service.h"
#import "components/keyed_service/core/keyed_service.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/cobrowse/model/cobrowse_tab_helper.h"
#import "ios/chrome/browser/enterprise/connectors/device_trust/features.h"
#import "ios/chrome/browser/enterprise/connectors/device_trust/model/device_trust_challenge_tab_helper.h"
#import "ios/chrome/browser/enterprise/data_protection/model/data_protection_tab_helper.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_error_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_service_factory_ios.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_startup_gate.h"
#import "ios/chrome/browser/enterprise/proxy/model/enterprise_proxy_tab_helper.h"
#import "ios/chrome/browser/enterprise/proxy/model/proxy_service_controller.h"
#import "ios/chrome/browser/enterprise/proxy/model/proxy_service_controller_factory.h"
#import "ios/chrome/browser/infobars/model/infobar_badge_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_dialog_dismissal_tab_helper.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/itunes_urls/model/itunes_urls_handler_tab_helper.h"
#import "ios/chrome/browser/lens/model/lens_tab_helper.h"
#import "ios/chrome/browser/location_bar/badge/model/location_bar_badge_tab_helper.h"
#import "ios/chrome/browser/overlays/model/public/overlay_modality.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/policy/model/reporting/saas_usage/saas_usage_tab_helper.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/browser/web/model/features.h"
#import "ios/chrome/browser/web/model/variations_header_redirect_tab_helper.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/navigation/web_state_policy_decider.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/proxy_resolution/proxy_config.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "ui/base/page_transition_types.h"

namespace {

// Returns a mock enterprise proxy service. If `has_pending_initial_rules`, it
// reports a startup refresh with domains still pending their initial rules, so
// that `ProxyServiceController` creates a closed startup gate.
std::unique_ptr<KeyedService> CreateMockEnterpriseProxyService(
    bool has_pending_initial_rules) {
  auto service = std::make_unique<
      testing::NiceMock<enterprise_net::MockEnterpriseProxyService>>();
  if (has_pending_initial_rules) {
    net::ProxyConfig::DynamicRoutingConfig in_progress_config;
    in_progress_config.is_update_in_progress = true;
    ON_CALL(*service, GetDynamicRoutingConfig())
        .WillByDefault(testing::Return(in_progress_config));
    ON_CALL(*service, HasDomainsPendingInitialRules())
        .WillByDefault(testing::Return(true));
  }
  return service;
}

}  // namespace

// Test fixture for AttachTabHelpers.
class TabHelperUtilTest : public PlatformTest,
                          public testing::WithParamInterface<TabHelperFilter> {
 public:
  // Returns the string version of the TabHelperFilter test parameter.
  static std::string TabHelperFilterToString(
      testing::TestParamInfo<TabHelperFilter> info) {
    switch (info.param) {
      case TabHelperFilter::kEmpty:
        return "Empty";
      case TabHelperFilter::kPrerender:
        return "Prerender";
      case TabHelperFilter::kReaderMode:
        return "ReaderMode";
      case TabHelperFilter::kLensOverlay:
        return "LensOverlay";
      case TabHelperFilter::kAssistantAim:
        return "AssistantAim";
      case TabHelperFilter::kGeminiWebModal:
        return "GeminiWebModal";
    }
  }

 protected:
  TabHelperUtilTest() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = std::move(builder).Build();

    web_state_.SetBrowserState(profile_.get());
    web_state_.SetWebFramesManager(
        web::ContentWorld::kPageContentWorld,
        std::make_unique<web::FakeWebFramesManager>());
    web_state_.SetWebFramesManager(
        web::ContentWorld::kIsolatedWorld,
        std::make_unique<web::FakeWebFramesManager>());
    web_state_.SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
  }

  TabHelperFilter tab_helper_filter() { return GetParam(); }

  // Replaces `profile_` with a profile that has the enterprise proxy services,
  // and points `web_state_` to it. Dynamic route fetching must be enabled
  // first, as the services are only built while it is. If
  // `has_pending_initial_rules`, the enterprise proxy service reports a startup
  // refresh with domains still pending their initial rules.
  void UseProfileWithEnterpriseProxyServices(
      bool has_pending_initial_rules = false) {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    builder.AddTestingFactory(EnterpriseProxyServiceFactoryIOS::GetInstance(),
                              base::BindOnce(&CreateMockEnterpriseProxyService,
                                             has_pending_initial_rules));
    builder.AddTestingFactory(
        EnterpriseProxyErrorServiceFactoryIOS::GetInstance(),
        EnterpriseProxyErrorServiceFactoryIOS::GetDefaultFactory());
    builder.AddTestingFactory(
        ProxyServiceControllerFactory::GetInstance(),
        ProxyServiceControllerFactory::GetDefaultFactory());
    std::unique_ptr<TestProfileIOS> profile = std::move(builder).Build();
    web_state_.SetBrowserState(profile.get());
    profile_ = std::move(profile);
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  web::FakeWebState web_state_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
};

// Validate that OverlayRequestQueue is created for all web states.
// This test case demonstrates the default tab helper creation state,
// which is to create and attach itself to all web states.
TEST_P(TabHelperUtilTest, OverlayRequestQueue) {
  AttachTabHelpers(&web_state_, tab_helper_filter());

  EXPECT_TRUE(OverlayRequestQueue::FromWebState(
      &web_state_, OverlayModality::kWebContentArea));
}

// Validate that LensTabHelper is created when there is no filter.
// This test case demonstrates the creation of a tab helper when one
// or more filters result in the suppression of the tab helper.
TEST_P(TabHelperUtilTest, LensTabHelper) {
  AttachTabHelpers(&web_state_, tab_helper_filter());

  switch (tab_helper_filter()) {
    case TabHelperFilter::kEmpty:
      ASSERT_TRUE(LensTabHelper::FromWebState(&web_state_));
      break;
    case TabHelperFilter::kPrerender:
    case TabHelperFilter::kReaderMode:
    case TabHelperFilter::kLensOverlay:
    case TabHelperFilter::kAssistantAim:
    case TabHelperFilter::kGeminiWebModal:
      ASSERT_FALSE(LensTabHelper::FromWebState(&web_state_));
      break;
  }
}

// Validate that CobrowseTabHelper is created when there is no filter, but
// suppressed for Assistant AIM filter.
TEST_P(TabHelperUtilTest, CobrowseTabHelper) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kAimCobrowse);

  AttachTabHelpers(&web_state_, tab_helper_filter());

  switch (tab_helper_filter()) {
    case TabHelperFilter::kEmpty:
      ASSERT_TRUE(CobrowseTabHelper::FromWebState(&web_state_));
      break;
    case TabHelperFilter::kPrerender:
    case TabHelperFilter::kReaderMode:
    case TabHelperFilter::kLensOverlay:
    case TabHelperFilter::kAssistantAim:
    case TabHelperFilter::kGeminiWebModal:
      ASSERT_FALSE(CobrowseTabHelper::FromWebState(&web_state_));
      break;
  }
}

// Validate that DeviceTrustChallengeTabHelper is created for WebStates that
// serve a standard navigation and suppressed for the embedded WebStates used
// by other features.
TEST_P(TabHelperUtilTest, DeviceTrustChallengeTabHelper) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_connectors::features::kEnableIOSDeviceTrustConnector);

  AttachTabHelpers(&web_state_, tab_helper_filter());

  switch (tab_helper_filter()) {
    case TabHelperFilter::kEmpty:
    case TabHelperFilter::kPrerender:
      ASSERT_TRUE(DeviceTrustChallengeTabHelper::FromWebState(&web_state_));
      break;
    case TabHelperFilter::kReaderMode:
    case TabHelperFilter::kLensOverlay:
    case TabHelperFilter::kAssistantAim:
    case TabHelperFilter::kGeminiWebModal:
      ASSERT_FALSE(DeviceTrustChallengeTabHelper::FromWebState(&web_state_));
      break;
  }
}

// Validate that InfobarBadgeTabHelper is created for tab helper setup with
// standard navigation filter, which does not include special web states for
// Reader Mode or Lens features.
// This is a regression test for crbug.com/465908300.
TEST_P(TabHelperUtilTest, InfobarBadgeTabHelper) {
  AttachTabHelpers(&web_state_, tab_helper_filter());

  InfobarBadgeTabHelper* tab_helper = static_cast<InfobarBadgeTabHelper*>(
      web_state_.GetUserData(InfobarBadgeTabHelper::UserDataKey()));

  switch (tab_helper_filter()) {
    case TabHelperFilter::kEmpty:
    case TabHelperFilter::kPrerender: {
      ASSERT_TRUE(tab_helper);
    } break;
    case TabHelperFilter::kReaderMode:
    case TabHelperFilter::kLensOverlay:
    case TabHelperFilter::kAssistantAim:
    case TabHelperFilter::kGeminiWebModal: {
      ASSERT_FALSE(tab_helper);
    } break;
  }
}

// Tests that `ITunesUrlsHandlerTabHelper` is not created for Prerender, Lens
// Overlay, or Gemini Web Modal WebStates.
TEST_P(TabHelperUtilTest, ITunesUrlsHandlerTabHelper) {
  AttachTabHelpers(&web_state_, tab_helper_filter());

  switch (tab_helper_filter()) {
    case TabHelperFilter::kEmpty:
    case TabHelperFilter::kReaderMode:
    case TabHelperFilter::kAssistantAim:
      EXPECT_TRUE(ITunesUrlsHandlerTabHelper::FromWebState(&web_state_));
      break;
    case TabHelperFilter::kPrerender:
    case TabHelperFilter::kLensOverlay:
    case TabHelperFilter::kGeminiWebModal:
      EXPECT_FALSE(ITunesUrlsHandlerTabHelper::FromWebState(&web_state_));
      break;
  }
}

// Validate that SaasUsageTabHelper is created for WebStates that serve a
// standard navigation and suppressed for embedded WebStates.
TEST_P(TabHelperUtilTest, SaasUsageTabHelper) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_reporting::kSaasUsageReporting);

  AttachTabHelpers(&web_state_, tab_helper_filter());

  switch (tab_helper_filter()) {
    case TabHelperFilter::kEmpty:
    case TabHelperFilter::kPrerender:
      ASSERT_TRUE(
          enterprise_reporting::SaasUsageTabHelper::FromWebState(&web_state_));
      break;
    case TabHelperFilter::kReaderMode:
    case TabHelperFilter::kLensOverlay:
    case TabHelperFilter::kAssistantAim:
    case TabHelperFilter::kGeminiWebModal:
      ASSERT_FALSE(
          enterprise_reporting::SaasUsageTabHelper::FromWebState(&web_state_));
      break;
  }
}

// Tests that `EnterpriseProxyTabHelper` is not created without its service,
// which testing profiles don't have unless a testing factory is set, even with
// dynamic route fetching enabled.
TEST_P(TabHelperUtilTest, EnterpriseProxyTabHelperWithoutService) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_net::kEnableDynamicRouteFetching);

  AttachTabHelpers(&web_state_, tab_helper_filter());

  EXPECT_FALSE(EnterpriseProxyTabHelper::FromWebState(&web_state_));
}

// Tests that `EnterpriseProxyTabHelper` is created when its service exists,
// including for prerendered pages and link previews (`kPrerender`), and that it
// only records the results of page loads in tabs.
TEST_P(TabHelperUtilTest, EnterpriseProxyTabHelperWithService) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_net::kEnableDynamicRouteFetching);
  UseProfileWithEnterpriseProxyServices();

  AttachTabHelpers(&web_state_, tab_helper_filter());

  EnterpriseProxyTabHelper* tab_helper =
      EnterpriseProxyTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  switch (tab_helper_filter()) {
    case TabHelperFilter::kEmpty:
      EXPECT_TRUE(tab_helper->RecordsPageLoadResultsForTesting());
      break;
    case TabHelperFilter::kLensOverlay:
    case TabHelperFilter::kReaderMode:
    case TabHelperFilter::kAssistantAim:
    case TabHelperFilter::kGeminiWebModal:
    case TabHelperFilter::kPrerender:
      EXPECT_FALSE(tab_helper->RecordsPageLoadResultsForTesting());
      break;
  }
}

// Tests that the `EnterpriseProxyTabHelper` of a prerendered page or link
// preview starts recording the results of page loads once it becomes a tab,
// which attaches the tab helpers again without a filter, and that attaching
// them again to a tab keeps recording.
TEST_P(TabHelperUtilTest, EnterpriseProxyTabHelperRecordsOnceInTab) {
  switch (tab_helper_filter()) {
    case TabHelperFilter::kEmpty:
    case TabHelperFilter::kPrerender:
      break;
    case TabHelperFilter::kLensOverlay:
    case TabHelperFilter::kReaderMode:
    case TabHelperFilter::kAssistantAim:
    case TabHelperFilter::kGeminiWebModal:
      GTEST_SKIP() << "Only prerendered pages and link previews become tabs.";
  }
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_net::kEnableDynamicRouteFetching);
  UseProfileWithEnterpriseProxyServices();
  AttachTabHelpers(&web_state_, tab_helper_filter());
  EnterpriseProxyTabHelper* tab_helper =
      EnterpriseProxyTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  AttachTabHelpers(&web_state_);

  EXPECT_EQ(EnterpriseProxyTabHelper::FromWebState(&web_state_), tab_helper);
  EXPECT_TRUE(tab_helper->RecordsPageLoadResultsForTesting());
}

// Tests that `AttachTabHelpers` wires `ProxyServiceController`'s startup gate
// to `EnterpriseProxyTabHelper` when the controller exists and has an active
// startup gate.
TEST_P(TabHelperUtilTest, EnterpriseProxyTabHelperWiresStartupGate) {
  if (!@available(iOS 18.1, *)) {
    GTEST_SKIP() << "Enterprise proxy startup gate requires iOS 18.1+.";
  }

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_net::kEnableDynamicRouteFetching);
  UseProfileWithEnterpriseProxyServices(/*has_pending_initial_rules=*/true);

  ProxyServiceController* controller =
      ProxyServiceControllerFactory::GetForProfile(profile_.get());
  ASSERT_NE(controller, nullptr);
  EnterpriseProxyStartupGate* gate = controller->GetStartupGate();
  ASSERT_NE(gate, nullptr);
  ASSERT_FALSE(gate->IsOpen());

  AttachTabHelpers(&web_state_, tab_helper_filter());
  EnterpriseProxyTabHelper* tab_helper =
      EnterpriseProxyTabHelper::FromWebState(&web_state_);
  ASSERT_NE(tab_helper, nullptr);

  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;
  tab_helper->ShouldAllowRequest(
      [NSURLRequest
          requestWithURL:[NSURL URLWithString:@"https://corp.example.com/"]],
      web::WebStatePolicyDecider::RequestInfo(
          ui::PAGE_TRANSITION_TYPED, /*target_frame_is_main=*/true,
          /*target_frame_is_cross_origin=*/false,
          /*target_window_is_cross_origin=*/false,
          /*is_user_initiated=*/true, /*user_tapped_recently=*/false,
          /*source_frame_origin=*/std::nullopt),
      decision_future.GetCallback());
  EXPECT_FALSE(decision_future.IsReady());

  if (tab_helper_filter() == TabHelperFilter::kPrerender) {
    // Promoting a prerender `WebState` to a regular tab re-runs
    // `AttachTabHelpers` with `kEmpty`; the existing helper and its held
    // decision must remain intact.
    AttachTabHelpers(&web_state_);
    EXPECT_EQ(EnterpriseProxyTabHelper::FromWebState(&web_state_), tab_helper);
    EXPECT_FALSE(decision_future.IsReady());
  }

  gate->OnRulesApplied();
  EXPECT_TRUE(decision_future.Get().ShouldAllowNavigation());
}

// Tests that `EnterpriseProxyTabHelper` is not created in Incognito, even when
// the original profile has its service.
TEST_P(TabHelperUtilTest, EnterpriseProxyTabHelperOffTheRecord) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      enterprise_net::kEnableDynamicRouteFetching);
  UseProfileWithEnterpriseProxyServices();
  web_state_.SetBrowserState(profile_->GetOffTheRecordProfile());

  AttachTabHelpers(&web_state_, tab_helper_filter());

  EXPECT_FALSE(EnterpriseProxyTabHelper::FromWebState(&web_state_));
}

// Tests that `LocationBarBadgeTabHelper` is created only for standard
// navigation tabs when location bar badge migration is enabled.
TEST_P(TabHelperUtilTest,
       LocationBarBadgeTabHelperCreatedForStandardNavigationWhenEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kLocationBarBadgeMigration);

  AttachTabHelpers(&web_state_, tab_helper_filter());

  switch (tab_helper_filter()) {
    case TabHelperFilter::kEmpty:
    case TabHelperFilter::kPrerender:
      EXPECT_TRUE(LocationBarBadgeTabHelper::FromWebState(&web_state_));
      break;
    case TabHelperFilter::kReaderMode:
    case TabHelperFilter::kLensOverlay:
    case TabHelperFilter::kAssistantAim:
    case TabHelperFilter::kGeminiWebModal:
      EXPECT_FALSE(LocationBarBadgeTabHelper::FromWebState(&web_state_));
      break;
  }
}

// Tests that `LocationBarBadgeTabHelper` is not created when location bar badge
// migration is disabled.
TEST_P(TabHelperUtilTest, LocationBarBadgeTabHelperNotCreatedWhenDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kLocationBarBadgeMigration);

  AttachTabHelpers(&web_state_, tab_helper_filter());

  EXPECT_FALSE(LocationBarBadgeTabHelper::FromWebState(&web_state_));
}

// Tests that `VariationsHeaderRedirectTabHelper` is created for all web states
// by default.
TEST_P(TabHelperUtilTest, VariationsHeaderRedirectTabHelper) {
  AttachTabHelpers(&web_state_, tab_helper_filter());

  EXPECT_TRUE(VariationsHeaderRedirectTabHelper::FromWebState(&web_state_));
}

// Tests that `VariationsHeaderRedirectTabHelper` is not created when its
// killswitch is disabled.
TEST_P(TabHelperUtilTest,
       VariationsHeaderRedirectTabHelperNotCreatedWhenDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kStripVariationsHeaderOnRedirect);

  AttachTabHelpers(&web_state_, tab_helper_filter());

  EXPECT_FALSE(VariationsHeaderRedirectTabHelper::FromWebState(&web_state_));
}

// Tests that `ActorDialogDismissalTabHelper` is created for non-prerender
// WebStates when actor tools are enabled.
TEST_P(TabHelperUtilTest,
       ActorDialogDismissalTabHelperCreatedForNonPrerenderWhenActorEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kActorTools);

  AttachTabHelpers(&web_state_, tab_helper_filter());

  switch (tab_helper_filter()) {
    case TabHelperFilter::kPrerender:
      EXPECT_FALSE(ActorDialogDismissalTabHelper::FromWebState(&web_state_));
      break;
    case TabHelperFilter::kEmpty:
    case TabHelperFilter::kReaderMode:
    case TabHelperFilter::kLensOverlay:
    case TabHelperFilter::kAssistantAim:
    case TabHelperFilter::kGeminiWebModal:
      EXPECT_TRUE(ActorDialogDismissalTabHelper::FromWebState(&web_state_));
      break;
  }
}

// Tests that `ActorDialogDismissalTabHelper` is not created when actor tools
// are disabled.
TEST_P(TabHelperUtilTest,
       ActorDialogDismissalTabHelperNotCreatedWhenActorDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kActorTools);

  AttachTabHelpers(&web_state_, tab_helper_filter());

  EXPECT_FALSE(ActorDialogDismissalTabHelper::FromWebState(&web_state_));
}

// Validates that `DataProtectionTabHelper` is created for WebStates that serve
// a standard navigation and suppressed for the embedded WebStates used by other
// features.
TEST_P(TabHelperUtilTest, DataProtectionTabHelper) {
  AttachTabHelpers(&web_state_, tab_helper_filter());

  switch (tab_helper_filter()) {
    case TabHelperFilter::kEmpty:
    case TabHelperFilter::kPrerender:
      EXPECT_TRUE(DataProtectionTabHelper::FromWebState(&web_state_));
      break;
    case TabHelperFilter::kReaderMode:
    case TabHelperFilter::kLensOverlay:
    case TabHelperFilter::kAssistantAim:
    case TabHelperFilter::kGeminiWebModal:
      EXPECT_FALSE(DataProtectionTabHelper::FromWebState(&web_state_));
      break;
  }
}

INSTANTIATE_TEST_SUITE_P(,
                         TabHelperUtilTest,
                         testing::Values(TabHelperFilter::kEmpty,
                                         TabHelperFilter::kPrerender,
                                         TabHelperFilter::kLensOverlay,
                                         TabHelperFilter::kReaderMode,
                                         TabHelperFilter::kAssistantAim,
                                         TabHelperFilter::kGeminiWebModal),
                         TabHelperUtilTest::TabHelperFilterToString);
