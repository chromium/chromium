// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/core/browser/client_side_detection/intelligent_scan_delegate/intelligent_scan_delegate_base.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/model_execution/optimization_guide_model_execution_error.h"
#include "components/optimization_guide/core/model_execution/test/mock_remote_model_executor.h"
#include "components/optimization_guide/core/model_quality/model_quality_log_entry.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/optimization_guide/proto/features/scam_detection.pb.h"
#include "components/prefs/testing_pref_service.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/proto/csd.pb.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace safe_browsing {

namespace {

using base::test::EqualsProto;
using ::testing::_;
using ::testing::NiceMock;
using IntelligentScanResult = IntelligentScanDelegate::IntelligentScanResult;
using ModelType = IntelligentScanDelegate::ModelType;
using RemoteModelExecutionCallback = base::OnceCallback<void(
    optimization_guide::OptimizationGuideModelExecutionResult,
    std::unique_ptr<optimization_guide::ModelQualityLogEntry>)>;

class TestIntelligentScanDelegate : public IntelligentScanDelegateBase {
 public:
  TestIntelligentScanDelegate(
      PrefService& pref,
      optimization_guide::RemoteModelExecutor* remote_model_executor,
      int model_version = IntelligentScanResult::kDefaultServerModelVersion)
      : IntelligentScanDelegateBase(pref, remote_model_executor),
        model_version_(model_version) {}
  ~TestIntelligentScanDelegate() override = default;

 protected:
  int GetServerModelVersion() const override { return model_version_; }
  bool ShouldRequestIntelligentScanForPlatformTrigger(
      const ClientPhishingRequest& verdict) const override {
    return false;
  }

 private:
  int model_version_;
};

class PlatformTriggerIntelligentScanDelegate
    : public TestIntelligentScanDelegate {
 public:
  using TestIntelligentScanDelegate::TestIntelligentScanDelegate;

 protected:
  bool ShouldRequestIntelligentScanForPlatformTrigger(
      const ClientPhishingRequest& verdict) const override {
    return verdict.client_side_detection_type() ==
           ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED;
  }
};

class IntelligentScanDelegateBaseTestBase : public testing::Test {
 public:
  IntelligentScanDelegateBaseTestBase() {
    RegisterProfilePrefs(pref_service_.registry());
  }

 protected:
  void CreateDelegate(
      bool is_enhanced_protection_enabled,
      int model_version = IntelligentScanResult::kDefaultServerModelVersion) {
    // Use STANDARD_PROTECTION rather than
    // SetEnhancedProtectionPrefForTests(..., false) (which clears
    // kSafeBrowsingEnabled too) so tests catch regressions that accidentally
    // check IsSafeBrowsingEnabled instead of IsEnhancedProtectionEnabled.
    SetSafeBrowsingState(&pref_service_,
                         is_enhanced_protection_enabled
                             ? SafeBrowsingState::ENHANCED_PROTECTION
                             : SafeBrowsingState::STANDARD_PROTECTION);
    delegate_ = std::make_unique<TestIntelligentScanDelegate>(
        pref_service_, &remote_model_executor_, model_version);
  }

  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TestingPrefServiceSimple pref_service_;
  NiceMock<optimization_guide::MockRemoteModelExecutor> remote_model_executor_;
  base::HistogramTester histogram_tester_;
  std::unique_ptr<TestIntelligentScanDelegate> delegate_;
};

class IntelligentScanDelegateBaseTest
    : public IntelligentScanDelegateBaseTestBase {
 protected:
  IntelligentScanDelegateBaseTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{kClientSideDetectionImageEmbeddingMatch,
          {{"CsdImageEmbeddingMatchWithIntelligentScan", "true"}}},
         {kClientSideDetectionScamDetectionRequestWithUrl, {}}},
        /*disabled_features=*/{kClientSideDetectionKillswitch});
  }
};

TEST_F(IntelligentScanDelegateBaseTest,
       ShouldRequestIntelligentScan_ForceRequest) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::FORCE_REQUEST);
  verdict.mutable_llama_forced_trigger_info()->set_intelligent_scan(true);
  EXPECT_TRUE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(IntelligentScanDelegateBaseTest,
       ShouldRequestIntelligentScan_ImageEmbeddingMatch) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::IMAGE_EMBEDDING_MATCH);
  verdict.set_is_phishing(true);
  EXPECT_TRUE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(IntelligentScanDelegateBaseTest,
       ShouldNotRequestIntelligentScan_ImageEmbeddingMatchNotPhishing) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::IMAGE_EMBEDDING_MATCH);
  verdict.set_is_phishing(false);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(IntelligentScanDelegateBaseTest,
       ShouldNotRequestIntelligentScan_ImageEmbeddingMatchParamDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      kClientSideDetectionImageEmbeddingMatch,
      {{"CsdImageEmbeddingMatchWithIntelligentScan", "false"}});
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::IMAGE_EMBEDDING_MATCH);
  verdict.set_is_phishing(true);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(IntelligentScanDelegateBaseTest,
       ShouldNotRequestIntelligentScan_NullVerdict) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(nullptr));
}

TEST_F(IntelligentScanDelegateBaseTest,
       ShouldNotRequestIntelligentScan_EnhancedProtectionDisabled) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/false);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::FORCE_REQUEST);
  verdict.mutable_llama_forced_trigger_info()->set_intelligent_scan(true);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(IntelligentScanDelegateBaseTest,
       ShouldNotRequestIntelligentScan_WrongTriggerType) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::POINTER_LOCK_REQUESTED);
  verdict.mutable_llama_forced_trigger_info()->set_intelligent_scan(true);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));

  verdict.set_client_side_detection_type(
      ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));

  // TRIGGER_MODELS is rejected even when llama_forced_trigger_info opts in.
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::TRIGGER_MODELS);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(IntelligentScanDelegateBaseTest,
       ShouldNotRequestIntelligentScan_EmptyLlamaForcedTriggerInfo) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::FORCE_REQUEST);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(IntelligentScanDelegateBaseTest,
       ShouldNotRequestIntelligentScan_IntelligentScanDisabled) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::FORCE_REQUEST);
  verdict.mutable_llama_forced_trigger_info()->set_intelligent_scan(false);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(IntelligentScanDelegateBaseTest,
       ShouldRequestIntelligentScan_PlatformTriggerOverride) {
  SetEnhancedProtectionPrefForTests(&pref_service_, true);
  PlatformTriggerIntelligentScanDelegate delegate(pref_service_,
                                                  &remote_model_executor_);

  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED);
  EXPECT_TRUE(delegate.ShouldRequestIntelligentScan(&verdict));

  verdict.set_client_side_detection_type(
      ClientSideDetectionType::POINTER_LOCK_REQUESTED);
  EXPECT_FALSE(delegate.ShouldRequestIntelligentScan(&verdict));
}

TEST_F(IntelligentScanDelegateBaseTest,
       ShouldNotRequestIntelligentScan_PlatformTriggerGatedByInvariants) {
  SetEnhancedProtectionPrefForTests(&pref_service_, true);
  PlatformTriggerIntelligentScanDelegate delegate(pref_service_,
                                                  &remote_model_executor_);

  EXPECT_FALSE(delegate.ShouldRequestIntelligentScan(nullptr));

  // Downgrade to STANDARD_PROTECTION (keeping kSafeBrowsingEnabled true) to
  // verify Enhanced Protection specifically gates platform triggers.
  SetSafeBrowsingState(&pref_service_, SafeBrowsingState::STANDARD_PROTECTION);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED);
  EXPECT_FALSE(delegate.ShouldRequestIntelligentScan(&verdict));
}

TEST_F(IntelligentScanDelegateBaseTest,
       ShouldShowScamWarning_BillingVerdictFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kClientSideDetectionTrickToBill);
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  EXPECT_FALSE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_BILLING));
}

TEST_F(IntelligentScanDelegateBaseTest,
       ShouldShowScamWarning_BillingVerdictFeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kClientSideDetectionTrickToBill);
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  EXPECT_TRUE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_BILLING));
}

TEST_F(IntelligentScanDelegateBaseTest, ShouldShowScamWarning) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  EXPECT_FALSE(delegate_->ShouldShowScamWarning(std::nullopt));
  EXPECT_FALSE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::INTELLIGENT_SCAN_VERDICT_SAFE));
  EXPECT_FALSE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::INTELLIGENT_SCAN_VERDICT_UNSPECIFIED));
  EXPECT_FALSE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::SCAM_EXPERIMENT_CATCH_ALL_TELEMETRY));
  EXPECT_TRUE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_1));
  EXPECT_TRUE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_2));
  EXPECT_TRUE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_3));
  EXPECT_TRUE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_4));
  EXPECT_TRUE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::SCAM_EXPERIMENT_CATCH_ALL_ENFORCEMENT));
  // Undefined/unknown verdicts do not show warning.
  EXPECT_FALSE(delegate_->ShouldShowScamWarning(
      static_cast<IntelligentScanVerdict>(99)));
  EXPECT_FALSE(delegate_->ShouldShowScamWarning(
      static_cast<IntelligentScanVerdict>(12345)));
}

TEST_F(IntelligentScanDelegateBaseTest, GetIntelligentScanModelType) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  EXPECT_EQ(delegate_->GetIntelligentScanModelType(
                /*log_failed_eligibility_reason=*/false),
            ModelType::kServerSide);
  delegate_->Shutdown();
  EXPECT_EQ(delegate_->GetIntelligentScanModelType(
                /*log_failed_eligibility_reason=*/false),
            ModelType::kNotSupportedServerSide);
}

TEST_F(IntelligentScanDelegateBaseTest,
       StartIntelligentScan_ModelResponseSuccessful) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true,
                 /*model_version=*/1234);

  optimization_guide::proto::ScamDetectionRequest expected_request;
  *expected_request.mutable_rendered_text() = "test rendered text";
  *expected_request.mutable_url() = "https://example.com";
  optimization_guide::ModelExecutionOptions expected_options{};

  optimization_guide::proto::ScamDetectionResponse returned_response;
  returned_response.set_brand("test_brand");
  returned_response.set_intent("test_intent");
  returned_response.set_scam_score(0.75f);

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
  // Even when ExecuteModel runs the callback synchronously and removes the
  // completed inquiry, StartIntelligentScan returns the generated token.
  std::optional<base::UnguessableToken> token = delegate_->StartIntelligentScan(
      "test rendered text", "https://example.com", std::nullopt,
      future.GetCallback());
  EXPECT_TRUE(token.has_value());

  EXPECT_TRUE(future.Get().execution_success);
  EXPECT_EQ(future.Get().model_version, 1234);
  EXPECT_EQ(future.Get().brand, "test_brand");
  EXPECT_EQ(future.Get().intent, "test_intent");
  EXPECT_EQ(future.Get().scam_score, 0.75f);
  EXPECT_EQ(future.Get().model_type, ModelType::kServerSide);
  EXPECT_EQ(future.Get().no_info_reason,
            IntelligentScanInfo::NO_INFO_REASON_UNSPECIFIED);
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 0);

  histogram_tester_.ExpectUniqueSample(
      "SBClientPhishing.ServerSideModelExecutionSuccess", true, 1);
  histogram_tester_.ExpectTotalCount(
      "SBClientPhishing.ServerSideModelExecutionDuration", 1);
}

TEST_F(IntelligentScanDelegateBaseTest,
       StartIntelligentScan_TabScreenshotPropagatedToServerRequest) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  optimization_guide::proto::ScamDetectionRequest expected_request;
  *expected_request.mutable_rendered_text() = "test rendered text";
  *expected_request.mutable_url() = "https://example.com";
  expected_request.set_tab_screenshot("fake_screenshot_bytes");
  optimization_guide::ModelExecutionOptions expected_options{};

  optimization_guide::proto::ScamDetectionResponse returned_response;
  returned_response.set_brand("test_brand");
  returned_response.set_intent("test_intent");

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
      "test rendered text", "https://example.com",
      std::optional<std::string>("fake_screenshot_bytes"),
      future.GetCallback());
  EXPECT_TRUE(token.has_value());

  EXPECT_TRUE(future.Get().execution_success);
  // `returned_response` omits `scam_score`, so the optional must remain unset.
  EXPECT_FALSE(future.Get().scam_score.has_value());
}

TEST_F(IntelligentScanDelegateBaseTest,
       StartIntelligentScan_UrlOmittedWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kClientSideDetectionScamDetectionRequestWithUrl);
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  optimization_guide::proto::ScamDetectionRequest expected_request;
  *expected_request.mutable_rendered_text() = "test rendered text";
  optimization_guide::ModelExecutionOptions expected_options{};

  optimization_guide::proto::ScamDetectionResponse returned_response;
  returned_response.set_brand("test_brand");
  returned_response.set_intent("test_intent");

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
      "test rendered text", "https://example.com", std::nullopt,
      future.GetCallback());
  EXPECT_TRUE(token.has_value());

  EXPECT_TRUE(future.Get().execution_success);
}

TEST_F(IntelligentScanDelegateBaseTest,
       StartIntelligentScan_ModelResponseUnsuccessful) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  optimization_guide::proto::ScamDetectionRequest expected_request;
  *expected_request.mutable_rendered_text() = "test rendered text";
  *expected_request.mutable_url() = "https://example.com";
  optimization_guide::ModelExecutionOptions expected_options{};

  EXPECT_CALL(
      remote_model_executor_,
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kScamDetection,
                   EqualsProto(expected_request),
                   ::testing::Eq(expected_options),
                   ::testing::A<RemoteModelExecutionCallback>()))
      .WillOnce(base::test::RunOnceCallback<3>(
          optimization_guide::OptimizationGuideModelExecutionResult(
              base::unexpected(
                  optimization_guide::OptimizationGuideModelExecutionError::
                      FromModelExecutionError(
                          optimization_guide::
                              OptimizationGuideModelExecutionError::
                                  ModelExecutionError::kGenericFailure)),
              /*execution_info=*/nullptr),
          /*log_entry=*/nullptr));

  base::test::TestFuture<IntelligentScanResult> future;
  std::optional<base::UnguessableToken> token = delegate_->StartIntelligentScan(
      "test rendered text", "https://example.com", std::nullopt,
      future.GetCallback());
  EXPECT_TRUE(token.has_value());

  EXPECT_FALSE(future.Get().execution_success);
  EXPECT_EQ(future.Get().brand, "");
  EXPECT_EQ(future.Get().intent, "");
  EXPECT_EQ(future.Get().model_type, ModelType::kServerSide);
  EXPECT_EQ(future.Get().no_info_reason,
            IntelligentScanInfo::SERVER_SIDE_MODEL_OUTPUT_MISSING);
  EXPECT_FALSE(future.Get().scam_score.has_value());
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 0);
  histogram_tester_.ExpectUniqueSample(
      "SBClientPhishing.ServerSideModelExecutionSuccess", false, 1);
  histogram_tester_.ExpectUniqueSample(
      "SBClientPhishing.ServerSideModelExecutionError",
      optimization_guide::OptimizationGuideModelExecutionError::
          ModelExecutionError::kGenericFailure,
      1);
  histogram_tester_.ExpectTotalCount(
      "SBClientPhishing.ServerSideModelExecutionDuration", 1);
}

TEST_F(IntelligentScanDelegateBaseTest,
       StartIntelligentScan_ResponseParseFailure) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  optimization_guide::proto::Any invalid_response;
  invalid_response.set_type_url("type.googleapis.com/invalid.Type");
  // Include non-empty invalid payload bytes alongside the mismatched type URL.
  invalid_response.set_value("invalid_data");

  EXPECT_CALL(
      remote_model_executor_,
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kScamDetection,
                   _, _, ::testing::A<RemoteModelExecutionCallback>()))
      .WillOnce(base::test::RunOnceCallback<3>(
          optimization_guide::OptimizationGuideModelExecutionResult(
              invalid_response, /*execution_info=*/nullptr),
          /*log_entry=*/nullptr));

  base::test::TestFuture<IntelligentScanResult> future;
  std::optional<base::UnguessableToken> token = delegate_->StartIntelligentScan(
      "test rendered text", "https://example.com", std::nullopt,
      future.GetCallback());
  EXPECT_TRUE(token.has_value());

  EXPECT_FALSE(future.Get().execution_success);
  EXPECT_EQ(future.Get().model_type, ModelType::kServerSide);
  EXPECT_EQ(future.Get().no_info_reason,
            IntelligentScanInfo::SERVER_SIDE_MODEL_OUTPUT_MISSING);
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 0);
}

TEST_F(IntelligentScanDelegateBaseTest,
       StartIntelligentScan_ModelNotAvailable) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  delegate_->Shutdown();

  base::test::TestFuture<IntelligentScanResult> future;
  std::optional<base::UnguessableToken> token = delegate_->StartIntelligentScan(
      "test rendered text", "https://example.com", std::nullopt,
      future.GetCallback());

  EXPECT_FALSE(token.has_value());
  EXPECT_FALSE(future.Get().execution_success);
  EXPECT_EQ(future.Get().model_type, ModelType::kNotSupportedServerSide);
  EXPECT_EQ(future.Get().no_info_reason,
            IntelligentScanInfo::SERVER_SIDE_MODEL_UNAVAILABLE);
}

TEST_F(IntelligentScanDelegateBaseTest,
       StartIntelligentScan_MultipleInquiries) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  base::test::TestFuture<IntelligentScanResult> future1;
  delegate_->StartIntelligentScan("test rendered text", "https://example.com",
                                  std::nullopt, future1.GetCallback());
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 1);

  base::test::TestFuture<IntelligentScanResult> future2;
  delegate_->StartIntelligentScan("test rendered text", "https://example.com",
                                  std::nullopt, future2.GetCallback());
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 2);
}

TEST_F(IntelligentScanDelegateBaseTest, StartIntelligentScan_QuotaChecks) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  constexpr int kMaxScansPerDay = 5;

  EXPECT_CALL(
      remote_model_executor_,
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kScamDetection,
                   _, _, _))
      .Times(kMaxScansPerDay + 1);

  for (int i = 0; i < kMaxScansPerDay; ++i) {
    delegate_->StartIntelligentScan("test", "https://example.com", std::nullopt,
                                    base::DoNothing());
    histogram_tester_.ExpectBucketCount(
        "SBClientPhishing.ServerSideModelQuotaCountOnLookup", i + 1, 1);
  }
  histogram_tester_.ExpectUniqueSample(
      "SBClientPhishing.ServerSideModelHitQuotaAfterExtraction", false,
      kMaxScansPerDay);
  histogram_tester_.ExpectBucketCount(
      "SBClientPhishing.ServerSideModelHitQuotaAfterExtraction", true, 0);

  // At quota, scan should fail.
  {
    base::test::TestFuture<IntelligentScanResult> future;
    std::optional<base::UnguessableToken> token =
        delegate_->StartIntelligentScan("test rendered text",
                                        "https://example.com", std::nullopt,
                                        future.GetCallback());
    EXPECT_FALSE(token.has_value());
    ASSERT_TRUE(future.IsReady());
    EXPECT_FALSE(future.Get().execution_success);
    EXPECT_EQ(future.Get().model_type, ModelType::kServerSide);
    EXPECT_EQ(future.Get().no_info_reason,
              IntelligentScanInfo::SERVER_SIDE_MODEL_EXCEED_QUOTA);
  }
  histogram_tester_.ExpectBucketCount(
      "SBClientPhishing.ServerSideModelHitQuotaAfterExtraction", true, 1);

  // Fast forward time by 2 days, the quota should be cleared.
  task_environment_.FastForwardBy(base::Days(2));

  // Scan should succeed now.
  {
    base::test::TestFuture<IntelligentScanResult> future;
    std::optional<base::UnguessableToken> token =
        delegate_->StartIntelligentScan("test rendered text",
                                        "https://example.com", std::nullopt,
                                        future.GetCallback());
    EXPECT_TRUE(token.has_value());
  }
  histogram_tester_.ExpectBucketCount(
      "SBClientPhishing.ServerSideModelHitQuotaAfterExtraction", false,
      kMaxScansPerDay + 1);
}

TEST_F(IntelligentScanDelegateBaseTest, IsAtIntelligentScanQuota) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  constexpr int kMaxScansPerDay = 5;

  // Before reaching the daily cap, IsAtIntelligentScanQuota() returns false and
  // does not emit any inquiry-time quota histograms on its own.
  EXPECT_FALSE(delegate_->IsAtIntelligentScanQuota());
  histogram_tester_.ExpectTotalCount(
      "SBClientPhishing.ServerSideModelHitQuotaAtInquiryTime", 0);
  histogram_tester_.ExpectTotalCount(
      "SBClientPhishing.ServerSideModelHitQuotaAfterExtraction", 0);
  histogram_tester_.ExpectTotalCount(
      "SBClientPhishing.ServerSideModelQuotaCountOnLookup", 0);

  for (int i = 0; i < kMaxScansPerDay - 1; ++i) {
    delegate_->StartIntelligentScan("test", "https://example.com", std::nullopt,
                                    base::DoNothing());
    EXPECT_FALSE(delegate_->IsAtIntelligentScanQuota());
  }

  // Consuming the final daily slot puts the delegate at quota.
  delegate_->StartIntelligentScan("test", "https://example.com", std::nullopt,
                                  base::DoNothing());
  EXPECT_TRUE(delegate_->IsAtIntelligentScanQuota());
  // Polling IsAtIntelligentScanQuota() directly must not log inquiry-time
  // quota samples or add HitQuotaAfterExtraction samples beyond the
  // kMaxScansPerDay scans started above.
  histogram_tester_.ExpectTotalCount(
      "SBClientPhishing.ServerSideModelHitQuotaAtInquiryTime", 0);
  histogram_tester_.ExpectUniqueSample(
      "SBClientPhishing.ServerSideModelHitQuotaAfterExtraction", false,
      kMaxScansPerDay);

  // Showing a scam warning refunds one slot, dropping below quota again.
  delegate_->OnScamWarningShown();
  EXPECT_FALSE(delegate_->IsAtIntelligentScanQuota());

  // Refill quota and advance past the 24-hour window;
  // IsAtIntelligentScanQuota() prunes expired timestamps and returns false.
  delegate_->StartIntelligentScan("test", "https://example.com", std::nullopt,
                                  base::DoNothing());
  EXPECT_TRUE(delegate_->IsAtIntelligentScanQuota());
  task_environment_.FastForwardBy(base::Days(2));
  EXPECT_FALSE(delegate_->IsAtIntelligentScanQuota());
}

TEST_F(IntelligentScanDelegateBaseTest,
       StartIntelligentScan_QuotaConsumedOnModelFailure) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  constexpr int kMaxScansPerDay = 5;

  for (int i = 0; i < kMaxScansPerDay; ++i) {
    EXPECT_CALL(remote_model_executor_,
                ExecuteModel(
                    optimization_guide::ModelBasedCapabilityKey::kScamDetection,
                    _, _, _))
        .WillOnce(base::test::RunOnceCallback<3>(
            optimization_guide::OptimizationGuideModelExecutionResult(
                base::unexpected(
                    optimization_guide::OptimizationGuideModelExecutionError::
                        FromModelExecutionError(
                            optimization_guide::
                                OptimizationGuideModelExecutionError::
                                    ModelExecutionError::kGenericFailure)),
                /*execution_info=*/nullptr),
            /*log_entry=*/nullptr));
    base::test::TestFuture<IntelligentScanResult> future;
    std::optional<base::UnguessableToken> token =
        delegate_->StartIntelligentScan("test", "https://example.com",
                                        std::nullopt, future.GetCallback());
    EXPECT_TRUE(token.has_value());
    EXPECT_FALSE(future.Get().execution_success);
    EXPECT_EQ(future.Get().model_type, ModelType::kServerSide);
    EXPECT_EQ(future.Get().no_info_reason,
              IntelligentScanInfo::SERVER_SIDE_MODEL_OUTPUT_MISSING);
    EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 0);
  }

  // Next scan should fail due to quota.
  {
    base::test::TestFuture<IntelligentScanResult> future;
    std::optional<base::UnguessableToken> token =
        delegate_->StartIntelligentScan("test rendered text",
                                        "https://example.com", std::nullopt,
                                        future.GetCallback());
    EXPECT_FALSE(token.has_value());
    ASSERT_TRUE(future.IsReady());
    EXPECT_FALSE(future.Get().execution_success);
    EXPECT_EQ(future.Get().model_type, ModelType::kServerSide);
    EXPECT_EQ(future.Get().no_info_reason,
              IntelligentScanInfo::SERVER_SIDE_MODEL_EXCEED_QUOTA);
  }
}

TEST_F(IntelligentScanDelegateBaseTest, OnScamWarningShown_RefundsQuota) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  constexpr int kMaxScansPerDay = 5;

  EXPECT_CALL(
      remote_model_executor_,
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kScamDetection,
                   _, _, _))
      .Times(kMaxScansPerDay + 1);

  // Fill up the quota.
  for (int i = 0; i < kMaxScansPerDay; ++i) {
    delegate_->StartIntelligentScan("test", "https://example.com", std::nullopt,
                                    base::DoNothing());
    histogram_tester_.ExpectBucketCount(
        "SBClientPhishing.ServerSideModelQuotaCountOnLookup", i + 1, 1);
  }

  // Confirm quota is exhausted before refunding. Rejected scans fail
  // synchronously without calling ExecuteModel or recording a quota lookup.
  std::optional<base::UnguessableToken> rejected_token =
      delegate_->StartIntelligentScan("test rendered text",
                                      "https://example.com", std::nullopt,
                                      base::DoNothing());
  EXPECT_FALSE(rejected_token.has_value());

  // A scam warning should refund one quota.
  delegate_->OnScamWarningShown();
  histogram_tester_.ExpectUniqueSample(
      "SBClientPhishing.ServerSideModelQuotaCountOnScamWarningShown",
      kMaxScansPerDay, 1);
  histogram_tester_.ExpectUniqueSample(
      "SBClientPhishing.ServerSideModelPrefEmptyWhenRemovingQuota", false, 1);

  // Now a scan should succeed.
  std::optional<base::UnguessableToken> token = delegate_->StartIntelligentScan(
      "test rendered text", "https://example.com", std::nullopt,
      base::DoNothing());
  EXPECT_TRUE(token.has_value());
  histogram_tester_.ExpectBucketCount(
      "SBClientPhishing.ServerSideModelQuotaCountOnLookup", kMaxScansPerDay, 2);
}

TEST_F(IntelligentScanDelegateBaseTest, OnScamWarningShown_EmptyQuotaPref) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  delegate_->OnScamWarningShown();
  histogram_tester_.ExpectUniqueSample(
      "SBClientPhishing.ServerSideModelQuotaCountOnScamWarningShown", 0, 1);
  histogram_tester_.ExpectUniqueSample(
      "SBClientPhishing.ServerSideModelPrefEmptyWhenRemovingQuota", true, 1);
}

TEST_F(IntelligentScanDelegateBaseTest,
       RefundIntelligentScanQuota_RefundsWithoutLoggingWarningShownMetric) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  constexpr int kMaxScansPerDay = 5;

  EXPECT_CALL(
      remote_model_executor_,
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kScamDetection,
                   _, _, _))
      .Times(kMaxScansPerDay + 1);

  for (int i = 0; i < kMaxScansPerDay; ++i) {
    delegate_->StartIntelligentScan("test", "https://example.com", std::nullopt,
                                    base::DoNothing());
  }

  // Confirm quota is exhausted before refunding. Rejected scans fail
  // synchronously without calling ExecuteModel.
  std::optional<base::UnguessableToken> rejected_token =
      delegate_->StartIntelligentScan("test rendered text",
                                      "https://example.com", std::nullopt,
                                      base::DoNothing());
  EXPECT_FALSE(rejected_token.has_value());

  // Refund directly without logging warning-shown metrics.
  delegate_->RefundIntelligentScanQuota();
  histogram_tester_.ExpectTotalCount(
      "SBClientPhishing.ServerSideModelQuotaCountOnScamWarningShown", 0);
  histogram_tester_.ExpectUniqueSample(
      "SBClientPhishing.ServerSideModelPrefEmptyWhenRemovingQuota", false, 1);

  // Now a scan should succeed because one quota entry was refunded.
  std::optional<base::UnguessableToken> token = delegate_->StartIntelligentScan(
      "test rendered text", "https://example.com", std::nullopt,
      base::DoNothing());
  EXPECT_TRUE(token.has_value());
}

TEST_F(IntelligentScanDelegateBaseTest,
       RefundIntelligentScanQuota_EmptyQuotaPref) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  delegate_->RefundIntelligentScanQuota();
  histogram_tester_.ExpectTotalCount(
      "SBClientPhishing.ServerSideModelQuotaCountOnScamWarningShown", 0);
  histogram_tester_.ExpectUniqueSample(
      "SBClientPhishing.ServerSideModelPrefEmptyWhenRemovingQuota", true, 1);
}

TEST_F(IntelligentScanDelegateBaseTest,
       CancelIntelligentScan_MultipleInquiries) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  std::optional<base::UnguessableToken> scan_id1 =
      delegate_->StartIntelligentScan("test rendered text",
                                      "https://example.com", std::nullopt,
                                      base::DoNothing());
  ASSERT_TRUE(scan_id1.has_value());
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 1);
  std::optional<base::UnguessableToken> scan_id2 =
      delegate_->StartIntelligentScan("test rendered text",
                                      "https://example.com", std::nullopt,
                                      base::DoNothing());
  ASSERT_TRUE(scan_id2.has_value());
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 2);

  // Cancel the inquiry after inquiry is created.
  EXPECT_TRUE(delegate_->CancelIntelligentScan(*scan_id1));
  // CancelIntelligentScan should return false if the scan ID is already
  // cancelled.
  EXPECT_FALSE(delegate_->CancelIntelligentScan(*scan_id1));
  // Cancelling a never-created token should also return false without affecting
  // other active inquiries.
  EXPECT_FALSE(
      delegate_->CancelIntelligentScan(base::UnguessableToken::Create()));
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 1);
  EXPECT_TRUE(delegate_->CancelIntelligentScan(*scan_id2));
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 0);
}

TEST_F(IntelligentScanDelegateBaseTest,
       CancelIntelligentScan_PendingRemoteExecutionDoesNotInvokeCallback) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  RemoteModelExecutionCallback saved_callback;
  EXPECT_CALL(
      remote_model_executor_,
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kScamDetection,
                   _, _, ::testing::A<RemoteModelExecutionCallback>()))
      .WillOnce(::testing::WithArg<3>(
          [&saved_callback](RemoteModelExecutionCallback callback) {
            saved_callback = std::move(callback);
          }));

  base::test::TestFuture<IntelligentScanResult> future;
  std::optional<base::UnguessableToken> token = delegate_->StartIntelligentScan(
      "test rendered text", "https://example.com", std::nullopt,
      future.GetCallback());
  ASSERT_TRUE(token.has_value());
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 1);
  ASSERT_TRUE(saved_callback);

  EXPECT_TRUE(delegate_->CancelIntelligentScan(*token));
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 0);

  optimization_guide::proto::ScamDetectionResponse returned_response;
  returned_response.set_brand("test_brand");
  returned_response.set_intent("test_intent");

  // Cancelling destroys the underlying Inquiry and invalidates its weak
  // pointer, so a late remote-execution callback must be dropped silently.
  std::move(saved_callback)
      .Run(optimization_guide::OptimizationGuideModelExecutionResult(
               optimization_guide::AnyWrapProto(returned_response),
               /*execution_info=*/nullptr),
           /*log_entry=*/nullptr);

  EXPECT_FALSE(future.IsReady());
  histogram_tester_.ExpectTotalCount(
      "SBClientPhishing.ServerSideModelExecutionSuccess", 0);
}

TEST_F(IntelligentScanDelegateBaseTest,
       ResetInquiry_EnhancedProtectionDisabled) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  EXPECT_TRUE(delegate_
                  ->StartIntelligentScan("test rendered text",
                                         "https://example.com", std::nullopt,
                                         base::DoNothing())
                  .has_value());
  EXPECT_TRUE(delegate_
                  ->StartIntelligentScan("test rendered text",
                                         "https://example.com", std::nullopt,
                                         base::DoNothing())
                  .has_value());
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 2);

  // Downgrade to STANDARD_PROTECTION (keeping kSafeBrowsingEnabled true) to
  // verify Enhanced Protection specifically controls inquiry lifetime.
  SetSafeBrowsingState(&pref_service_, SafeBrowsingState::STANDARD_PROTECTION);
  // Inquiries should be reset after enhanced protection is disabled.
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 0);
}

TEST_F(IntelligentScanDelegateBaseTest,
       StartIntelligentScan_CallbackDestroysDelegateSafely) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  optimization_guide::proto::ScamDetectionResponse returned_response;
  returned_response.set_brand("test_brand");
  returned_response.set_intent("test_intent");

  EXPECT_CALL(
      remote_model_executor_,
      ExecuteModel(optimization_guide::ModelBasedCapabilityKey::kScamDetection,
                   _, _, ::testing::A<RemoteModelExecutionCallback>()))
      .WillOnce(base::test::RunOnceCallback<3>(
          optimization_guide::OptimizationGuideModelExecutionResult(
              optimization_guide::AnyWrapProto(returned_response),
              /*execution_info=*/nullptr),
          /*log_entry=*/nullptr));

  bool callback_invoked = false;
  delegate_->StartIntelligentScan(
      "test rendered text", "https://example.com", std::nullopt,
      base::BindLambdaForTesting([&](IntelligentScanResult result) {
        callback_invoked = true;
        EXPECT_TRUE(result.execution_success);
        // Destroying the delegate synchronously inside the callback must not
        // trigger a use-after-free in RemoteExecutionCallback.
        delegate_.reset();
      }));

  EXPECT_TRUE(callback_invoked);
  EXPECT_EQ(delegate_, nullptr);
}

class IntelligentScanDelegateBaseKillSwitchTest
    : public IntelligentScanDelegateBaseTestBase {
 protected:
  IntelligentScanDelegateBaseKillSwitchTest() {
    feature_list_.InitAndEnableFeature(kClientSideDetectionKillswitch);
  }
};

TEST_F(IntelligentScanDelegateBaseKillSwitchTest, GetIntelligentScanModelType) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  EXPECT_EQ(delegate_->GetIntelligentScanModelType(
                /*log_failed_eligibility_reason=*/false),
            ModelType::kNotSupportedServerSide);
}

TEST_F(IntelligentScanDelegateBaseKillSwitchTest,
       ShouldNotRequestIntelligentScan) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::FORCE_REQUEST);
  verdict.mutable_llama_forced_trigger_info()->set_intelligent_scan(true);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(IntelligentScanDelegateBaseKillSwitchTest,
       ShouldNotRequestIntelligentScan_PlatformTriggerOverride) {
  SetEnhancedProtectionPrefForTests(&pref_service_, true);
  PlatformTriggerIntelligentScanDelegate delegate(pref_service_,
                                                  &remote_model_executor_);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED);
  EXPECT_FALSE(delegate.ShouldRequestIntelligentScan(&verdict));
}

}  // namespace

}  // namespace safe_browsing
