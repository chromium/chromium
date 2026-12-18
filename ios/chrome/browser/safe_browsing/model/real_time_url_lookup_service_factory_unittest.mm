// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safe_browsing/model/real_time_url_lookup_service_factory.h"

#import <memory>
#import <optional>
#import <utility>
#import <vector>

#import "base/memory/scoped_refptr.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/bind.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/prefs/pref_service.h"
#import "components/safe_browsing/core/browser/realtime/url_lookup_service.h"
#import "components/safe_browsing/core/common/features.h"
#import "components/safe_browsing/core/common/proto/csd.pb.h"
#import "components/safe_browsing/core/common/proto/realtimeapi.pb.h"
#import "components/safe_browsing/core/common/safe_browsing_prefs.h"
#import "components/sessions/core/session_id.h"
#import "components/unified_consent/pref_names.h"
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

class RealTimeUrlLookupServiceFactoryTest : public PlatformTest {
 protected:
  RealTimeUrlLookupServiceFactoryTest()
      : fake_safe_browsing_service_(
            base::MakeRefCounted<FakeSafeBrowsingService>()) {
    TestingApplicationContext::GetGlobal()->SetSafeBrowsingService(
        fake_safe_browsing_service_.get());
  }

  ~RealTimeUrlLookupServiceFactoryTest() override {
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

  // Runs a real-time URL lookup and returns the outgoing `RTLookupRequest`
  // captured from `FakeSafeBrowsingService`'s `TestURLLoaderFactory`, or
  // `std::nullopt` (after recording a test failure) if no request was
  // intercepted.
  std::optional<safe_browsing::RTLookupRequest> PerformLookupAndCaptureRequest(
      safe_browsing::RealTimeUrlLookupService* service) {
    network::TestURLLoaderFactory* test_url_loader_factory =
        fake_safe_browsing_service_->GetTestURLLoaderFactory();
    base::test::TestFuture<safe_browsing::RTLookupRequest> request_future;
    test_url_loader_factory->SetInterceptor(base::BindLambdaForTesting(
        [test_url_loader_factory,
         &request_future](const network::ResourceRequest& request) {
          safe_browsing::RTLookupRequest request_proto;
          EXPECT_TRUE(
              request_proto.ParseFromString(network::GetUploadData(request)));
          if (!request_future.IsReady()) {
            request_future.SetValue(std::move(request_proto));
          }
          // Register an empty valid `RTLookupResponse` for the target URL
          // before `TestURLLoaderFactory` matches responses so the lookup
          // completes cleanly without leaving pending loaders.
          test_url_loader_factory->AddResponse(request.url.spec(), "");
        }));

    base::test::TestFuture<bool, bool,
                           std::unique_ptr<safe_browsing::RTLookupResponse>>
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

  // Configures features, Safe Browsing state, and optional MSBB consent
  // (`enable_msbb` defaults to `false`), then executes a lookup and returns the
  // captured `RTLookupRequest`, or `std::nullopt` if the lookup service is null
  // or no request was intercepted.
  std::optional<safe_browsing::RTLookupRequest>
  CaptureLlamaForcedTriggerCapability(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features,
      safe_browsing::SafeBrowsingState safe_browsing_state,
      bool enable_msbb = false) {
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);

    std::unique_ptr<TestProfileIOS> profile =
        BuildProfileWithOptimizationGuide();
    safe_browsing::SetSafeBrowsingState(profile->GetPrefs(),
                                        safe_browsing_state);
    if (enable_msbb) {
      // Consumer real-time URL lookups require either Enhanced Protection or
      // anonymized URL data collection (MSBB) to issue a network request.
      profile->GetPrefs()->SetBoolean(
          unified_consent::prefs::kUrlKeyedAnonymizedDataCollectionEnabled,
          true);
    }

    safe_browsing::RealTimeUrlLookupService* service =
        RealTimeUrlLookupServiceFactory::GetForProfile(profile.get());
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

// Checks that RealTimeUrlLookupServiceFactory returns a null for an
// off-the-record profile, but returns a non-null instance for a regular
// profile.
TEST_F(RealTimeUrlLookupServiceFactoryTest, OffTheRecordReturnsNull) {
  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();

  // The factory should return null for an off-the-record profile.
  EXPECT_FALSE(RealTimeUrlLookupServiceFactory::GetForProfile(
      profile->GetOffTheRecordProfile()));

  // There should be a non-null instance for a regular profile.
  EXPECT_TRUE(RealTimeUrlLookupServiceFactory::GetForProfile(profile.get()));
}

// Verifies that the wired `IntelligentScanDelegate` advertises
// `SERVER_SIDE_MODEL` in outgoing lookup requests when Enhanced Safe Browsing
// and both iOS CSD server-model flags are enabled.
TEST_F(RealTimeUrlLookupServiceFactoryTest,
       LlamaForcedTriggerCapability_ServerSideModelWhenEligible) {
  std::optional<safe_browsing::RTLookupRequest> request =
      CaptureLlamaForcedTriggerCapability(
          /*enabled_features=*/
          {safe_browsing::kClientSideDetectionEnabledIos,
           safe_browsing::kClientSideDetectionServerModelForScamDetectionIos},
          /*disabled_features=*/{safe_browsing::kClientSideDetectionKillswitch},
          safe_browsing::SafeBrowsingState::ENHANCED_PROTECTION);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->llama_forced_trigger_capability().supported_model_type(),
            safe_browsing::IntelligentScanModelType::SERVER_SIDE_MODEL);
}

// Verifies that outgoing lookup requests advertise `NOT_SUPPORTED` when the iOS
// server-side scam detection model flag is disabled.
TEST_F(RealTimeUrlLookupServiceFactoryTest,
       LlamaForcedTriggerCapability_NotSupportedWhenServerModelDisabled) {
  std::optional<safe_browsing::RTLookupRequest> request =
      CaptureLlamaForcedTriggerCapability(
          /*enabled_features=*/{safe_browsing::kClientSideDetectionEnabledIos},
          /*disabled_features=*/
          {safe_browsing::kClientSideDetectionServerModelForScamDetectionIos,
           safe_browsing::kClientSideDetectionKillswitch},
          safe_browsing::SafeBrowsingState::ENHANCED_PROTECTION);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->llama_forced_trigger_capability().supported_model_type(),
            safe_browsing::IntelligentScanModelType::NOT_SUPPORTED);
}

// Verifies that outgoing lookup requests advertise `NOT_SUPPORTED` when
// `kClientSideDetectionEnabledIos` is disabled (causing the delegate factory to
// return nullptr).
TEST_F(RealTimeUrlLookupServiceFactoryTest,
       LlamaForcedTriggerCapability_NotSupportedWhenCsdDisabled) {
  std::optional<safe_browsing::RTLookupRequest> request =
      CaptureLlamaForcedTriggerCapability(
          /*enabled_features=*/
          {safe_browsing::kClientSideDetectionServerModelForScamDetectionIos},
          /*disabled_features=*/
          {safe_browsing::kClientSideDetectionEnabledIos,
           safe_browsing::kClientSideDetectionKillswitch},
          safe_browsing::SafeBrowsingState::ENHANCED_PROTECTION);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->llama_forced_trigger_capability().supported_model_type(),
            safe_browsing::IntelligentScanModelType::NOT_SUPPORTED);
}

// Verifies that outgoing lookup requests advertise `NOT_SUPPORTED` when
// Enhanced Safe Browsing is not enabled, even if all CSD server-model flags are
// enabled.
TEST_F(RealTimeUrlLookupServiceFactoryTest,
       LlamaForcedTriggerCapability_NotSupportedWithoutEnhancedProtection) {
  std::optional<safe_browsing::RTLookupRequest> request =
      CaptureLlamaForcedTriggerCapability(
          /*enabled_features=*/
          {safe_browsing::kClientSideDetectionEnabledIos,
           safe_browsing::kClientSideDetectionServerModelForScamDetectionIos},
          /*disabled_features=*/{safe_browsing::kClientSideDetectionKillswitch},
          safe_browsing::SafeBrowsingState::STANDARD_PROTECTION,
          /*enable_msbb=*/true);
  ASSERT_TRUE(request.has_value());
  EXPECT_EQ(request->llama_forced_trigger_capability().supported_model_type(),
            safe_browsing::IntelligentScanModelType::NOT_SUPPORTED);
}
