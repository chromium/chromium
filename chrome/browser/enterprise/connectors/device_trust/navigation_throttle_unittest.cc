// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/device_trust/navigation_throttle.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/connectors/device_trust/device_trust_service_factory.h"
#include "chrome/browser/enterprise/signals/user_permission_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/device_signals/core/browser/mock_user_permission_service.h"
#include "components/device_signals/core/browser/user_permission_service.h"
#include "components/enterprise/connectors/core/connectors_prefs.h"
#include "components/enterprise/device_trust/core/common_types.h"
#include "components/enterprise/device_trust/core/device_trust_connector_service.h"
#include "components/enterprise/device_trust/core/device_trust_constants.h"
#include "components/enterprise/device_trust/core/fake_device_trust_connector_service.h"
#include "components/enterprise/device_trust/core/metrics_utils.h"
#include "components/enterprise/device_trust/core/mock_device_trust_service.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_navigation_throttle_registry.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/enterprise/connectors/device_trust/device_trust_features.h"
#endif  // BUILDFLAG(IS_ANDROID)

using content::NavigationThrottle;
using ::testing::_;
using ::testing::Return;

namespace enterprise_connectors {

namespace {

// Add a couple of seconds to the exact timeout time.
const base::TimeDelta kTimeoutTime =
    timeouts::kHandshakeTimeout + base::Seconds(2);

constexpr char kTrustedUrl[] = "https://www.example.com/";
constexpr char kChallenge[] = R"({"challenge": "encrypted_challenge_string"})";
constexpr char kChallengeResponse[] =
    R"({"challengeResponse": "sample response"})";
constexpr char kLatencyHistogramName[] =
    "Enterprise.DeviceTrust.Attestation.ResponseLatency.%s";
constexpr char kFunnelHistogramName[] =
    "Enterprise.DeviceTrust.Attestation.Funnel";
constexpr char kHandshakeResultHistogram[] =
    "Enterprise.DeviceTrust.Handshake.Result";
constexpr char kPolicyLevelsHistogramName[] =
    "Enterprise.DeviceTrust.Attestation.PolicyLevel";
constexpr char kResponseHeaderSizeHistogram[] =
    "Enterprise.DeviceTrust.Attestation.ResponseHeaderSize";

const DTCPolicyLevelSet kUserPolicyLevel = {DTCPolicyLevel::kUser};

base::ListValue GetTrustedUrls() {
  base::ListValue trusted_urls;
  trusted_urls.Append(kTrustedUrl);
  trusted_urls.Append("example2.example.com");
  return trusted_urls;
}

scoped_refptr<net::HttpResponseHeaders> GetHeaderChallenge(
    const std::string& challenge) {
  std::string raw_response_headers =
      "HTTP/1.1 200 OK\r\n"
      "x-verified-access-challenge: " +
      challenge + "\r\n";
  return base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(raw_response_headers));
}

scoped_refptr<net::HttpResponseHeaders> GetRedirectedHeader() {
  std::string raw_response_headers =
      "HTTP/1.1 302\r\n"
      "content-type:text/html";
  return base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(raw_response_headers));
}

}  // namespace

class DeviceTrustNavigationThrottleTest : public testing::Test {
 protected:
  DeviceTrustNavigationThrottleTest() {
    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    test_prefs_ = profile_.GetTestingPrefService();
    fake_connector_ =
        std::make_unique<FakeDeviceTrustConnectorService>(test_prefs_);

    ON_CALL(mock_device_trust_service_, Watches(_))
        .WillByDefault(
            [this](const GURL& url) { return fake_connector_->Watches(url); });
  }

#if BUILDFLAG(IS_ANDROID)
  void SetUp() override {
    // `IsDeviceTrustConnectorAndroidEnabled()` also depends on
    // `kDeviceTrustConnectorDesktopFormFactors` on desktop form factors. Pin a
    // non-desktop form factor so that these tests behave the same on all
    // Android devices.
    base::android::device_info::set_is_desktop_for_testing(false);
  }

  void TearDown() override {
    base::android::device_info::reset_is_desktop_for_testing();
  }
#endif  // BUILDFLAG(IS_ANDROID)

  void EnableDTCPolicy() {
    fake_connector_->UpdateInlinePolicy(GetTrustedUrls(),
                                        DTCPolicyLevel::kUser);
    EXPECT_CALL(mock_device_trust_service_, IsEnabled())
        .WillRepeatedly(Return(true));
  }

  void EnableAndroidFeatureIfNeeded() {
#if BUILDFLAG(IS_ANDROID)
    scoped_feature_list_.InitAndEnableFeature(kDeviceTrustConnectorAndroid);
#endif  // BUILDFLAG(IS_ANDROID)
  }

  void EnableFactoryDeviceTrustService(bool is_enabled = true) {
    DeviceTrustServiceFactory::GetInstance()->SetTestingFactory(
        &profile_,
        base::BindRepeating(
            [](bool is_enabled, content::BrowserContext* context)
                -> std::unique_ptr<KeyedService> {
              auto service = std::make_unique<
                  testing::NiceMock<test::MockDeviceTrustService>>();
              ON_CALL(*service, IsEnabled()).WillByDefault(Return(is_enabled));
              return service;
            },
            is_enabled));
    enterprise_signals::UserPermissionServiceFactory::GetInstance()
        ->SetTestingFactory(
            &profile_,
            base::BindRepeating([](content::BrowserContext* context)
                                    -> std::unique_ptr<KeyedService> {
              return std::make_unique<testing::NiceMock<
                  device_signals::MockUserPermissionService>>();
            }));
  }

  void SetCanCollectSignals(bool can_collect = true) {
    EXPECT_CALL(mock_user_permission_service_, CanCollectSignals())
        .WillOnce(Return(
            can_collect ? device_signals::UserPermission::kGranted
                        : device_signals::UserPermission::kMissingConsent));
  }

  std::unique_ptr<DeviceTrustNavigationThrottle> CreateThrottle(
      content::MockNavigationThrottleRegistry& registry) {
    return std::make_unique<DeviceTrustNavigationThrottle>(
        mock_device_trust_service_, mock_user_permission_service_, registry);
  }

  content::WebContents* web_contents() const { return web_contents_.get(); }
  content::RenderFrameHost* main_frame() const {
    return web_contents()->GetPrimaryMainFrame();
  }

  void TestReplyChallengeResponseAndResume(DeviceTrustResponse response,
                                           std::string expected_json,
                                           DTHandshakeResult expected_result) {
    content::MockNavigationHandle test_handle(GURL("https://www.example.com/"),
                                              main_frame());
    test_handle.set_response_headers(GetHeaderChallenge(kChallenge));
    content::MockNavigationThrottleRegistry test_registry(
        &test_handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    auto throttle = CreateThrottle(test_registry);
    base::RunLoop run_loop;
    throttle->set_resume_callback_for_testing(run_loop.QuitClosure());
    EXPECT_CALL(mock_device_trust_service_,
                BuildChallengeResponse(kChallenge, kUserPolicyLevel, _))
        .WillOnce(
            [&response](
                const std::string& serialized_challenge,
                DTCPolicyLevelSet levels,
                test::MockDeviceTrustService::DeviceTrustCallback callback) {
              std::move(callback).Run(response);
            });
    EXPECT_CALL(test_handle, RemoveRequestHeader("X-Device-Trust"));
    EXPECT_CALL(test_handle,
                SetRequestHeader("X-Verified-Access-Challenge-Response",
                                 expected_json));
    EXPECT_EQ(NavigationThrottle::DEFER, throttle->WillStartRequest().action());
    histogram_tester_.ExpectUniqueSample(
        kFunnelHistogramName, DTAttestationFunnelStep::kChallengeReceived, 1);
    histogram_tester_.ExpectUniqueSample(kPolicyLevelsHistogramName,
                                         DTAttestationPolicyLevel::kUser, 1);
    run_loop.Run();
    histogram_tester_.ExpectTotalCount(
        base::StringPrintf(kLatencyHistogramName,
                           (response.error || response.challenge_response == "")
                               ? "Failure"
                               : "Success"),
        1);
    histogram_tester_.ExpectUniqueSample(kHandshakeResultHistogram,
                                         expected_result, 1);
    // Recorded only on success.
    if (response.error || response.challenge_response.empty()) {
      histogram_tester_.ExpectTotalCount(kResponseHeaderSizeHistogram, 0);
    } else {
      histogram_tester_.ExpectUniqueSample(
          kResponseHeaderSizeHistogram, response.challenge_response.size(), 1);
    }
  }

  size_t CountCreatedThrottles() {
    content::MockNavigationHandle test_handle(GURL(kTrustedUrl), main_frame());
    content::MockNavigationThrottleRegistry test_registry(
        &test_handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    DeviceTrustNavigationThrottle::MaybeCreateAndAdd(test_registry);
    return test_registry.throttles().size();
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler rvh_test_enabler_;
#if BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList scoped_feature_list_;
#endif  // BUILDFLAG(IS_ANDROID)
  TestingProfile profile_;
  raw_ptr<sync_preferences::TestingPrefServiceSyncable> test_prefs_;
  std::unique_ptr<content::WebContents> web_contents_;
  test::MockDeviceTrustService mock_device_trust_service_;
  testing::StrictMock<device_signals::MockUserPermissionService>
      mock_user_permission_service_;
  std::unique_ptr<FakeDeviceTrustConnectorService> fake_connector_;
  base::HistogramTester histogram_tester_;
};

TEST_F(DeviceTrustNavigationThrottleTest, ExpectHeaderDeviceTrustOnRequest) {
  EnableDTCPolicy();
  SetCanCollectSignals();

  content::MockNavigationHandle test_handle(GURL(kTrustedUrl), main_frame());
  EXPECT_CALL(test_handle,
              SetRequestHeader("X-Device-Trust", "VerifiedAccess"));
  content::MockNavigationThrottleRegistry test_registry(
      &test_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  auto throttle = CreateThrottle(test_registry);
  EXPECT_EQ(NavigationThrottle::PROCEED, throttle->WillStartRequest().action());
  histogram_tester_.ExpectUniqueSample(
      kFunnelHistogramName, DTAttestationFunnelStep::kAttestationFlowStarted,
      1);
}

TEST_F(DeviceTrustNavigationThrottleTest,
       ExpectHeaderDeviceTrustOnRedirectedRequest) {
  EnableDTCPolicy();
  SetCanCollectSignals();

  content::MockNavigationHandle test_handle(GURL(kTrustedUrl), main_frame());

  // A redirected request will have non-empty response headers.
  test_handle.set_response_headers(GetRedirectedHeader());

  EXPECT_CALL(test_handle,
              SetRequestHeader("X-Device-Trust", "VerifiedAccess"));
  content::MockNavigationThrottleRegistry test_registry(
      &test_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  auto throttle = CreateThrottle(test_registry);
  EXPECT_EQ(NavigationThrottle::PROCEED, throttle->WillStartRequest().action());
  histogram_tester_.ExpectUniqueSample(
      kFunnelHistogramName, DTAttestationFunnelStep::kAttestationFlowStarted,
      1);
}

TEST_F(DeviceTrustNavigationThrottleTest, DTCPolicyDisabled) {
  content::MockNavigationHandle test_handle(GURL(kTrustedUrl), main_frame());
  EXPECT_CALL(test_handle, SetRequestHeader("X-Device-Trust", "VerifiedAccess"))
      .Times(0);
  content::MockNavigationThrottleRegistry test_registry(
      &test_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  auto throttle = CreateThrottle(test_registry);

  EXPECT_EQ(NavigationThrottle::PROCEED, throttle->WillStartRequest().action());
  histogram_tester_.ExpectTotalCount(kFunnelHistogramName, 0);
}

TEST_F(DeviceTrustNavigationThrottleTest,
       DTCPolicyEnabled_CannotCollectSignals) {
  EnableDTCPolicy();
  SetCanCollectSignals(/*can_collect=*/false);

  content::MockNavigationHandle test_handle(GURL(kTrustedUrl), main_frame());
  EXPECT_CALL(test_handle, SetRequestHeader("X-Device-Trust", "VerifiedAccess"))
      .Times(0);
  content::MockNavigationThrottleRegistry test_registry(
      &test_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  auto throttle = CreateThrottle(test_registry);

  EXPECT_EQ(NavigationThrottle::PROCEED, throttle->WillStartRequest().action());
  histogram_tester_.ExpectTotalCount(kFunnelHistogramName, 0);
}

TEST_F(DeviceTrustNavigationThrottleTest, NoHeaderDeviceTrustOnRequest) {
  EnableDTCPolicy();
  SetCanCollectSignals();

  content::MockNavigationHandle test_handle(GURL("https://www.no-example.com/"),
                                            main_frame());
  EXPECT_CALL(test_handle, SetRequestHeader("X-Device-Trust", "VerifiedAccess"))
      .Times(0);
  content::MockNavigationThrottleRegistry test_registry(
      &test_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  auto throttle = CreateThrottle(test_registry);
  EXPECT_EQ(NavigationThrottle::PROCEED, throttle->WillStartRequest().action());
  histogram_tester_.ExpectTotalCount(kFunnelHistogramName, 0);
}

TEST_F(DeviceTrustNavigationThrottleTest, InvalidURL) {
  EnableDTCPolicy();

  GURL invalid_url =
      GURL(std::string("https://www.invalid.com/"), url::Parsed(), false);
  content::MockNavigationHandle test_handle(invalid_url, main_frame());
  EXPECT_CALL(test_handle, SetRequestHeader("X-Device-Trust", "VerifiedAccess"))
      .Times(0);
  content::MockNavigationThrottleRegistry test_registry(
      &test_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  auto throttle = CreateThrottle(test_registry);
  EXPECT_EQ(NavigationThrottle::PROCEED, throttle->WillStartRequest().action());
  histogram_tester_.ExpectTotalCount(kFunnelHistogramName, 0);
}

TEST_F(DeviceTrustNavigationThrottleTest, BuildChallengeResponseFromHeader) {
  EnableDTCPolicy();
  SetCanCollectSignals();

  content::MockNavigationHandle test_handle(GURL(kTrustedUrl), main_frame());

  test_handle.set_response_headers(GetHeaderChallenge(kChallenge));
  content::MockNavigationThrottleRegistry test_registry(
      &test_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  auto throttle = CreateThrottle(test_registry);

  EXPECT_CALL(test_handle, RemoveRequestHeader("X-Device-Trust"));
  EXPECT_CALL(mock_device_trust_service_,
              BuildChallengeResponse(kChallenge, _, _));

  EXPECT_EQ(NavigationThrottle::DEFER, throttle->WillStartRequest().action());

  base::RunLoop().RunUntilIdle();

  histogram_tester_.ExpectUniqueSample(
      kFunnelHistogramName, DTAttestationFunnelStep::kChallengeReceived, 1);
}

TEST_F(DeviceTrustNavigationThrottleTest, TestReplyValidChallengeResponse) {
  EnableDTCPolicy();
  SetCanCollectSignals();

  DeviceTrustResponse test_response_valid = {kChallengeResponse, std::nullopt,
                                             std::nullopt};
  std::string valid_challenge_json = kChallengeResponse;
  TestReplyChallengeResponseAndResume(test_response_valid, valid_challenge_json,
                                      DTHandshakeResult::kSuccess);

  // Advance time and make sure that the timeout code doesn't get triggered.
  task_environment_.FastForwardBy(kTimeoutTime);
  histogram_tester_.ExpectTotalCount(
      base::StringPrintf(kLatencyHistogramName, "Failure"), 0);
}

TEST_F(DeviceTrustNavigationThrottleTest,
       TestReplyEmptyChallengeResponseUnknownError) {
  EnableDTCPolicy();
  SetCanCollectSignals();

  DeviceTrustResponse test_response_unknown = {"", std::nullopt, std::nullopt};
  std::string unknown_error_json = "{\"error\":\"unknown\"}";
  TestReplyChallengeResponseAndResume(test_response_unknown, unknown_error_json,
                                      DTHandshakeResult::kUnknown);
}

TEST_F(DeviceTrustNavigationThrottleTest,
       TestReplyChallengeResponseAttestationFailure) {
  EnableDTCPolicy();
  SetCanCollectSignals();

  DeviceTrustResponse test_response_timeout = {
      kChallengeResponse, DeviceTrustError::kTimeout,
      DTAttestationResult::kMissingSigningKey};
  std::string timeout_json =
      "{\"code\":\"missing_signing_key\",\"error\":\"timeout\"}";
  TestReplyChallengeResponseAndResume(test_response_timeout, timeout_json,
                                      DTHandshakeResult::kTimeout);
}

TEST_F(DeviceTrustNavigationThrottleTest, TestChallengeNotFromIdp) {
  EnableDTCPolicy();
  SetCanCollectSignals();

  content::MockNavigationHandle test_handle(GURL(kTrustedUrl), main_frame());

  std::string raw_response_headers =
      "HTTP/1.1 200 OK\r\n non-idp-challenge: some challenge \r\n";
  test_handle.set_response_headers(
      base::MakeRefCounted<net::HttpResponseHeaders>(
          net::HttpUtil::AssembleRawHeaders(raw_response_headers)));
  content::MockNavigationThrottleRegistry test_registry(
      &test_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  auto throttle = CreateThrottle(test_registry);

  EXPECT_CALL(test_handle, RemoveRequestHeader(_)).Times(0);
  EXPECT_CALL(mock_device_trust_service_, BuildChallengeResponse(_, _, _))
      .Times(0);

  EXPECT_EQ(NavigationThrottle::PROCEED, throttle->WillStartRequest().action());

  base::RunLoop().RunUntilIdle();
}

TEST_F(DeviceTrustNavigationThrottleTest, TestTimeout) {
  EnableDTCPolicy();
  SetCanCollectSignals();

  content::MockNavigationHandle test_handle(GURL(kTrustedUrl), main_frame());
  test_handle.set_response_headers(GetHeaderChallenge(kChallenge));
  content::MockNavigationThrottleRegistry test_registry(
      &test_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);

  auto throttle = CreateThrottle(test_registry);

  base::RunLoop run_loop;
  throttle->set_resume_callback_for_testing(run_loop.QuitClosure());

  test::MockDeviceTrustService::DeviceTrustCallback captured_callback;
  EXPECT_CALL(mock_device_trust_service_,
              BuildChallengeResponse(kChallenge, kUserPolicyLevel, _))
      .WillOnce(
          [&captured_callback](
              const std::string& serialized_challenge, DTCPolicyLevelSet levels,
              test::MockDeviceTrustService::DeviceTrustCallback callback) {
            captured_callback = std::move(callback);
          });

  std::string timeout_json = "{\"error\":\"timeout\"}";
  EXPECT_CALL(test_handle, RemoveRequestHeader("X-Device-Trust"));
  EXPECT_CALL(
      test_handle,
      SetRequestHeader("X-Verified-Access-Challenge-Response", timeout_json));

  EXPECT_EQ(NavigationThrottle::DEFER, throttle->WillStartRequest().action());
  histogram_tester_.ExpectUniqueSample(
      kFunnelHistogramName, DTAttestationFunnelStep::kChallengeReceived, 1);
  histogram_tester_.ExpectUniqueSample(kPolicyLevelsHistogramName,
                                       DTAttestationPolicyLevel::kUser, 1);
  task_environment_.FastForwardBy(kTimeoutTime);

  run_loop.Run();

  // Mimic as if the challenge response generation succeeded after the
  // timeout.
  ASSERT_TRUE(captured_callback);
  std::move(captured_callback)
      .Run({kChallengeResponse, std::nullopt, std::nullopt});

  histogram_tester_.ExpectTotalCount(
      base::StringPrintf(kLatencyHistogramName, "Failure"), 1);
  histogram_tester_.ExpectTotalCount(
      base::StringPrintf(kLatencyHistogramName, "Success"), 0);

  histogram_tester_.ExpectUniqueSample(kHandshakeResultHistogram,
                                       DTHandshakeResult::kTimeout, 1);
  // Neither the timeout error nor the late successful response is recorded.
  histogram_tester_.ExpectTotalCount(kResponseHeaderSizeHistogram, 0);
}

TEST_F(DeviceTrustNavigationThrottleTest, ThrottleCreatedWhenEnabled) {
  EnableAndroidFeatureIfNeeded();
  EnableFactoryDeviceTrustService(/*is_enabled=*/true);
  EXPECT_EQ(1u, CountCreatedThrottles());
}

TEST_F(DeviceTrustNavigationThrottleTest, NoThrottleWhenNotEnabled) {
  EnableAndroidFeatureIfNeeded();
  EnableFactoryDeviceTrustService(/*is_enabled=*/false);
  EXPECT_EQ(0u, CountCreatedThrottles());
}

TEST_F(DeviceTrustNavigationThrottleTest,
       NoThrottleWhenDeviceTrustServiceMissing) {
  EnableAndroidFeatureIfNeeded();
  EnableFactoryDeviceTrustService(/*is_enabled=*/true);
  DeviceTrustServiceFactory::GetInstance()->SetTestingFactory(
      &profile_, base::BindRepeating(
                     [](content::BrowserContext* context)
                         -> std::unique_ptr<KeyedService> { return nullptr; }));
  EXPECT_EQ(0u, CountCreatedThrottles());
}

TEST_F(DeviceTrustNavigationThrottleTest,
       NoThrottleWhenUserPermissionServiceMissing) {
  EnableAndroidFeatureIfNeeded();
  EnableFactoryDeviceTrustService(/*is_enabled=*/true);
  enterprise_signals::UserPermissionServiceFactory::GetInstance()
      ->SetTestingFactory(
          &profile_, base::BindRepeating([](content::BrowserContext* context)
                                             -> std::unique_ptr<KeyedService> {
            return nullptr;
          }));
  EXPECT_EQ(0u, CountCreatedThrottles());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(DeviceTrustNavigationThrottleTest, NoThrottleWhenFeatureDisabled) {
  scoped_feature_list_.InitAndDisableFeature(kDeviceTrustConnectorAndroid);
  EnableFactoryDeviceTrustService(/*is_enabled=*/true);

  EXPECT_EQ(0u, CountCreatedThrottles());
}

TEST_F(DeviceTrustNavigationThrottleTest, NoThrottleOnDesktopFormFactor) {
  scoped_feature_list_.InitWithFeatures(
      {kDeviceTrustConnectorAndroid},
      {kDeviceTrustConnectorDesktopFormFactors});
  EnableFactoryDeviceTrustService(/*is_enabled=*/true);
  base::android::device_info::set_is_desktop_for_testing(true);

  EXPECT_EQ(0u, CountCreatedThrottles());
}

TEST_F(DeviceTrustNavigationThrottleTest,
       ThrottleCreatedOnDesktopFormFactorWithDesktopFeature) {
  scoped_feature_list_.InitWithFeatures(
      {kDeviceTrustConnectorAndroid, kDeviceTrustConnectorDesktopFormFactors},
      {});
  EnableFactoryDeviceTrustService(/*is_enabled=*/true);
  base::android::device_info::set_is_desktop_for_testing(true);

  EXPECT_EQ(1u, CountCreatedThrottles());
}

TEST_F(DeviceTrustNavigationThrottleTest,
       NoThrottleOnDesktopFormFactorWithOnlyDesktopFeature) {
  scoped_feature_list_.InitWithFeatures(
      {kDeviceTrustConnectorDesktopFormFactors},
      {kDeviceTrustConnectorAndroid});
  EnableFactoryDeviceTrustService(/*is_enabled=*/true);
  base::android::device_info::set_is_desktop_for_testing(true);

  EXPECT_EQ(0u, CountCreatedThrottles());
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace enterprise_connectors
