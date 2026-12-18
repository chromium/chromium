// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safe_browsing/model/chrome_enterprise_url_lookup_service_factory.h"

#import <memory>
#import <optional>
#import <utility>
#import <vector>

#import "base/memory/scoped_refptr.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/bind.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/enterprise/browser/controller/fake_browser_dm_token_storage.h"
#import "components/enterprise/connectors/core/common.h"
#import "components/enterprise/connectors/core/connectors_prefs.h"
#import "components/policy/core/common/policy_types.h"
#import "components/prefs/pref_service.h"
#import "components/safe_browsing/core/browser/realtime/chrome_enterprise_url_lookup_service.h"
#import "components/safe_browsing/core/common/features.h"
#import "components/safe_browsing/core/common/proto/csd.pb.h"
#import "components/safe_browsing/core/common/proto/realtimeapi.pb.h"
#import "components/safe_browsing/core/common/safe_browsing_prefs.h"
#import "components/sessions/core/session_id.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/chrome/test/testing_application_context.h"
#import "ios/components/security_interstitials/safe_browsing/fake_safe_browsing_service.h"
#import "ios/web/public/test/web_task_environment.h"
#import "services/network/public/cpp/resource_request.h"
#import "services/network/test/test_url_loader_factory.h"
#import "services/network/test/test_utils.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace safe_browsing {

class ChromeEnterpriseRealTimeUrlLookupServiceFactoryTest
    : public PlatformTest {
 protected:
  ChromeEnterpriseRealTimeUrlLookupServiceFactoryTest()
      : fake_safe_browsing_service_(
            base::MakeRefCounted<FakeSafeBrowsingService>()) {
    TestingApplicationContext::GetGlobal()->SetSafeBrowsingService(
        fake_safe_browsing_service_.get());
  }

  ~ChromeEnterpriseRealTimeUrlLookupServiceFactoryTest() override {
    TestingApplicationContext::GetGlobal()->SetSafeBrowsingService(nullptr);
  }

  // Builds a test profile with `OptimizationGuideServiceFactory` explicitly
  // registered. `OptimizationGuideServiceFactory` disables service creation in
  // tests by default (`TestingCreation::kNoServiceForTests`), which would
  // otherwise cause `ClientSideDetectionIntelligentScanDelegateFactory` to
  // return nullptr even when CSD features are enabled.
  std::unique_ptr<TestProfileIOS> BuildProfileWithOptimizationGuide() {
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        OptimizationGuideServiceFactory::GetInstance(),
        OptimizationGuideServiceFactory::GetDefaultFactory());
    return std::move(builder).Build();
  }

  // Configures the enterprise real-time URL check prefs so
  // `ChromeEnterpriseRealTimeUrlLookupService::CanPerformFullURLLookup()`
  // returns true (alongside an active browser DM token).
  void EnableEnterpriseRealTimeUrlCheck(TestProfileIOS* profile) {
    profile->GetPrefs()->SetInteger(
        enterprise_connectors::kEnterpriseRealTimeUrlCheckMode,
        enterprise_connectors::REAL_TIME_CHECK_FOR_MAINFRAME_ENABLED);
    profile->GetPrefs()->SetInteger(
        enterprise_connectors::kEnterpriseRealTimeUrlCheckScope,
        policy::POLICY_SCOPE_MACHINE);
  }

  // Runs an enterprise real-time URL lookup and returns the outgoing
  // `RTLookupRequest` captured from `FakeSafeBrowsingService`'s
  // `TestURLLoaderFactory`, or `std::nullopt` (after recording a test failure)
  // if no request was intercepted.
  std::optional<RTLookupRequest> PerformLookupAndCaptureRequest(
      ChromeEnterpriseRealTimeUrlLookupService* service) {
    network::TestURLLoaderFactory* test_url_loader_factory =
        fake_safe_browsing_service_->GetTestURLLoaderFactory();
    base::test::TestFuture<RTLookupRequest> request_future;
    test_url_loader_factory->SetInterceptor(base::BindLambdaForTesting(
        [test_url_loader_factory,
         &request_future](const network::ResourceRequest& request) {
          RTLookupRequest request_proto;
          EXPECT_TRUE(
              request_proto.ParseFromString(network::GetUploadData(request)));
          if (!request_future.IsReady()) {
            request_future.SetValue(std::move(request_proto));
          }
          // Register an empty valid `RTLookupResponse` for the target URL
          // before `TestURLLoaderFactory` matches responses so the lookup
          // completes cleanly regardless of endpoint flag configuration.
          test_url_loader_factory->AddResponse(request.url.spec(), "");
        }));

    base::test::TestFuture<bool, bool, std::unique_ptr<RTLookupResponse>>
        response_future;
    service->StartLookup(GURL("https://example.test/"),
                         response_future.GetCallback(),
                         base::SequencedTaskRunner::GetCurrentDefault(),
                         SessionID::InvalidValue(),
                         /*referring_app_info=*/std::nullopt);
    EXPECT_TRUE(response_future.Get<0>());
    test_url_loader_factory->SetInterceptor(
        network::TestURLLoaderFactory::Interceptor());

    if (!request_future.IsReady()) {
      ADD_FAILURE() << "Expected RTLookupRequest to be intercepted.";
      return std::nullopt;
    }
    return request_future.Take();
  }

  // Configures features, enterprise lookup prefs, and Safe Browsing state, then
  // executes a lookup and returns the captured `RTLookupRequest`, or
  // `std::nullopt` if the lookup service is null or no request was intercepted.
  std::optional<RTLookupRequest> CaptureLlamaForcedTriggerCapability(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features,
      SafeBrowsingState safe_browsing_state) {
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);

    // Enterprise real-time URL lookups require a valid browser DM token.
    policy::FakeBrowserDMTokenStorage fake_browser_dm_token_storage;
    fake_browser_dm_token_storage.SetDMToken("dm_token");
    fake_browser_dm_token_storage.SetClientId("client_id");

    std::unique_ptr<TestProfileIOS> profile =
        BuildProfileWithOptimizationGuide();
    EnableEnterpriseRealTimeUrlCheck(profile.get());
    SetSafeBrowsingState(profile->GetPrefs(), safe_browsing_state);

    ChromeEnterpriseRealTimeUrlLookupService* service =
        ChromeEnterpriseRealTimeUrlLookupServiceFactory::GetForProfile(
            profile.get());
    EXPECT_TRUE(service);
    if (!service) {
      return std::nullopt;
    }

    return PerformLookupAndCaptureRequest(service);
  }

  // Declared before `task_environment_` so feature overrides are reset after
  // ThreadPool tasks finish.
  base::test::ScopedFeatureList scoped_feature_list_;
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  scoped_refptr<FakeSafeBrowsingService> fake_safe_browsing_service_;
};

// Checks that ChromeEnterpriseRealTimeUrlLookupServiceFactory returns a null
// for an off-the-record profile, but returns a non-null instance for a regular
// profile.
TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceFactoryTest,
       OffTheRecordReturnsNull) {
  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();

  // The factory should return null for an off-the-record profile.
  EXPECT_FALSE(ChromeEnterpriseRealTimeUrlLookupServiceFactory::GetForProfile(
      profile->GetOffTheRecordProfile()));

  // There should be a non-null instance for a regular profile.
  EXPECT_TRUE(ChromeEnterpriseRealTimeUrlLookupServiceFactory::GetForProfile(
      profile.get()));
}

// Verifies that the wired `IntelligentScanDelegate` advertises
// `SERVER_SIDE_MODEL` in outgoing enterprise lookup requests when Enhanced Safe
// Browsing and both iOS CSD server-model flags are enabled.
TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceFactoryTest,
       LlamaForcedTriggerCapability_ServerSideModelWhenEligible) {
  std::optional<RTLookupRequest> request = CaptureLlamaForcedTriggerCapability(
      /*enabled_features=*/
      {kClientSideDetectionEnabledIos,
       kClientSideDetectionServerModelForScamDetectionIos},
      /*disabled_features=*/{kClientSideDetectionKillswitch},
      SafeBrowsingState::ENHANCED_PROTECTION);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->llama_forced_trigger_capability().supported_model_type(),
            IntelligentScanModelType::SERVER_SIDE_MODEL);
}

// Verifies that outgoing enterprise lookup requests advertise `NOT_SUPPORTED`
// when the iOS server-side scam detection model flag is disabled.
TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceFactoryTest,
       LlamaForcedTriggerCapability_NotSupportedWhenServerModelDisabled) {
  std::optional<RTLookupRequest> request = CaptureLlamaForcedTriggerCapability(
      /*enabled_features=*/{kClientSideDetectionEnabledIos},
      /*disabled_features=*/
      {kClientSideDetectionServerModelForScamDetectionIos,
       kClientSideDetectionKillswitch},
      SafeBrowsingState::ENHANCED_PROTECTION);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->llama_forced_trigger_capability().supported_model_type(),
            IntelligentScanModelType::NOT_SUPPORTED);
}

// Verifies that outgoing enterprise lookup requests advertise `NOT_SUPPORTED`
// when `kClientSideDetectionEnabledIos` is disabled (causing the delegate
// factory to return nullptr).
TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceFactoryTest,
       LlamaForcedTriggerCapability_NotSupportedWhenCsdDisabled) {
  std::optional<RTLookupRequest> request = CaptureLlamaForcedTriggerCapability(
      /*enabled_features=*/
      {kClientSideDetectionServerModelForScamDetectionIos},
      /*disabled_features=*/
      {kClientSideDetectionEnabledIos, kClientSideDetectionKillswitch},
      SafeBrowsingState::ENHANCED_PROTECTION);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->llama_forced_trigger_capability().supported_model_type(),
            IntelligentScanModelType::NOT_SUPPORTED);
}

// Verifies that outgoing enterprise lookup requests advertise `NOT_SUPPORTED`
// when Enhanced Safe Browsing is not enabled, even if all CSD server-model
// flags and enterprise real-time URL checks are enabled.
TEST_F(ChromeEnterpriseRealTimeUrlLookupServiceFactoryTest,
       LlamaForcedTriggerCapability_NotSupportedWithoutEnhancedProtection) {
  std::optional<RTLookupRequest> request = CaptureLlamaForcedTriggerCapability(
      /*enabled_features=*/
      {kClientSideDetectionEnabledIos,
       kClientSideDetectionServerModelForScamDetectionIos},
      /*disabled_features=*/{kClientSideDetectionKillswitch},
      SafeBrowsingState::STANDARD_PROTECTION);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->llama_forced_trigger_capability().supported_model_type(),
            IntelligentScanModelType::NOT_SUPPORTED);
}

}  // namespace safe_browsing
