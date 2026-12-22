// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safe_browsing/model/client_side_detection/intelligent_scan_delegate/client_side_detection_intelligent_scan_delegate_ios.h"

#import <memory>
#import <optional>
#import <string>
#import <string_view>

#import "base/test/gmock_callback_support.h"
#import "base/test/protobuf_matchers.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/task_environment.h"
#import "base/test/test_future.h"
#import "base/unguessable_token.h"
#import "components/optimization_guide/core/feature_registry/feature_keys.h"
#import "components/optimization_guide/core/model_execution/remote_model_executor.h"
#import "components/optimization_guide/core/model_execution/test/mock_remote_model_executor.h"
#import "components/optimization_guide/core/model_quality/model_quality_log_entry.h"
#import "components/optimization_guide/core/optimization_guide_proto_util.h"
#import "components/optimization_guide/proto/features/scam_detection.pb.h"
#import "components/prefs/testing_pref_service.h"
#import "components/safe_browsing/core/browser/client_side_detection/intelligent_scan_delegate/intelligent_scan_delegate.h"
#import "components/safe_browsing/core/common/features.h"
#import "components/safe_browsing/core/common/proto/csd.pb.h"
#import "components/safe_browsing/core/common/safe_browsing_prefs.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace safe_browsing {

namespace {

using ::base::test::EqualsProto;
using ::testing::NiceMock;
using IntelligentScanResult = IntelligentScanDelegate::IntelligentScanResult;
using RemoteModelExecutionCallback =
    optimization_guide::OptimizationGuideModelExecutionResultCallback;

constexpr std::string_view kTestRenderedText = "test rendered text";
constexpr std::string_view kTestUrl = "https://example.com";
constexpr std::string_view kTestBrand = "test_brand";
constexpr std::string_view kTestIntent = "test_intent";

}  // namespace

// Tests iOS-specific overrides on
// `ClientSideDetectionIntelligentScanDelegateIOS`. Shared inquiry, quota,
// pref-observation, and verdict behavior is covered by
// `IntelligentScanDelegateBaseTest`; gating on
// `kClientSideDetectionServerModelForScamDetectionIos` is covered by
// `ClientSideDetectionIntelligentScanDelegateFactoryTest`.
class ClientSideDetectionIntelligentScanDelegateIOSTestBase
    : public PlatformTest {
 protected:
  ClientSideDetectionIntelligentScanDelegateIOSTestBase() = default;
  ~ClientSideDetectionIntelligentScanDelegateIOSTestBase() override = default;

  void SetUp() override {
    PlatformTest::SetUp();
    RegisterProfilePrefs(pref_service_.registry());
  }

  void CreateDelegate() {
    SetSafeBrowsingState(&pref_service_,
                         SafeBrowsingState::ENHANCED_PROTECTION);
    delegate_ = std::make_unique<ClientSideDetectionIntelligentScanDelegateIOS>(
        pref_service_, &remote_model_executor_);
  }

  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple pref_service_;
  NiceMock<optimization_guide::MockRemoteModelExecutor> remote_model_executor_;
  std::unique_ptr<ClientSideDetectionIntelligentScanDelegateIOS> delegate_;
};

class ClientSideDetectionIntelligentScanDelegateIOSTest
    : public ClientSideDetectionIntelligentScanDelegateIOSTestBase {
 protected:
  ClientSideDetectionIntelligentScanDelegateIOSTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{kClientSideDetectionScamDetectionRequestWithUrl},
        /*disabled_features=*/{kClientSideDetectionKillswitch,
                               kClientSideDetectionServerModelRolloutIos});
  }
};

// Tests that iOS does not opt into Desktop-only platform triggers such as
// keyboard lock, even when `llama_forced_trigger_info().intelligent_scan()` is
// set.
TEST_F(ClientSideDetectionIntelligentScanDelegateIOSTest,
       ShouldNotRequestIntelligentScan_KeyboardLockRequested) {
  CreateDelegate();

  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED);
  verdict.mutable_llama_forced_trigger_info()->set_intelligent_scan(true);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

// Tests that the default server model version is reported when the iOS rollout
// flag is disabled.
TEST_F(ClientSideDetectionIntelligentScanDelegateIOSTest,
       UsesDefaultModelVersionWhenRolloutFlagIsDisabled) {
  CreateDelegate();

  optimization_guide::proto::ScamDetectionRequest expected_request;
  expected_request.set_rendered_text(kTestRenderedText);
  expected_request.set_url(kTestUrl);
  optimization_guide::ModelExecutionOptions expected_options{};

  optimization_guide::proto::ScamDetectionResponse returned_response;
  returned_response.set_brand(kTestBrand);
  returned_response.set_intent(kTestIntent);

  EXPECT_CALL(
      remote_model_executor_,
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kScamDetection,
                   EqualsProto(expected_request),
                   ::testing::Eq(expected_options),
                   ::testing::A<RemoteModelExecutionCallback>()))
      .WillOnce(base::test::RunOnceCallback<3>(
          optimization_guide::OptimizationGuideModelExecutionResult(
              optimization_guide::AnyWrapProto(returned_response),
              /*execution_info=*/nullptr),
          /*log_entry=*/nullptr));

  base::test::TestFuture<IntelligentScanResult> future;
  std::optional<base::UnguessableToken> token = delegate_->StartIntelligentScan(
      std::string(kTestRenderedText), std::string(kTestUrl), std::nullopt,
      future.GetCallback());
  ASSERT_TRUE(token.has_value());

  IntelligentScanResult result = future.Get();
  EXPECT_TRUE(result.execution_success);
  EXPECT_EQ(result.model_version,
            IntelligentScanResult::kDefaultServerModelVersion);
}

class ClientSideDetectionIntelligentScanDelegateIOSRolloutTest
    : public ClientSideDetectionIntelligentScanDelegateIOSTestBase {
 protected:
  ClientSideDetectionIntelligentScanDelegateIOSRolloutTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{kClientSideDetectionServerModelRolloutIos,
          {{"ModelVersion", "2000"}}},
         {kClientSideDetectionScamDetectionRequestWithUrl, {}}},
        /*disabled_features=*/{kClientSideDetectionKillswitch});
  }
};

// Tests that the iOS server model rollout version flag overrides the default
// model version.
TEST_F(ClientSideDetectionIntelligentScanDelegateIOSRolloutTest,
       UsesRolloutVersionWhenFlagIsEnabled) {
  CreateDelegate();

  optimization_guide::proto::ScamDetectionRequest expected_request;
  expected_request.set_rendered_text(kTestRenderedText);
  expected_request.set_url(kTestUrl);
  optimization_guide::ModelExecutionOptions expected_options{};

  optimization_guide::proto::ScamDetectionResponse returned_response;
  returned_response.set_brand(kTestBrand);
  returned_response.set_intent(kTestIntent);

  EXPECT_CALL(
      remote_model_executor_,
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kScamDetection,
                   EqualsProto(expected_request),
                   ::testing::Eq(expected_options),
                   ::testing::A<RemoteModelExecutionCallback>()))
      .WillOnce(base::test::RunOnceCallback<3>(
          optimization_guide::OptimizationGuideModelExecutionResult(
              optimization_guide::AnyWrapProto(returned_response),
              /*execution_info=*/nullptr),
          /*log_entry=*/nullptr));

  base::test::TestFuture<IntelligentScanResult> future;
  std::optional<base::UnguessableToken> token = delegate_->StartIntelligentScan(
      std::string(kTestRenderedText), std::string(kTestUrl), std::nullopt,
      future.GetCallback());
  ASSERT_TRUE(token.has_value());

  IntelligentScanResult result = future.Get();
  EXPECT_TRUE(result.execution_success);
  EXPECT_EQ(result.model_version, 2000);
}

}  // namespace safe_browsing
