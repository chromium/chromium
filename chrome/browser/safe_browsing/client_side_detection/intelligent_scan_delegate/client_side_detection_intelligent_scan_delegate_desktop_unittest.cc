// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/safe_browsing/client_side_detection/intelligent_scan_delegate/client_side_detection_intelligent_scan_delegate_desktop.h"

#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "components/optimization_guide/core/model_execution/optimization_guide_model_execution_error.h"
#include "components/optimization_guide/core/model_execution/test/mock_remote_model_executor.h"
#include "components/optimization_guide/core/model_quality/model_quality_log_entry.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/safe_browsing/core/browser/client_side_detection/intelligent_scan_delegate/intelligent_scan_delegate.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/proto/csd.pb.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using base::test::EqualsProto;
using RemoteModelExecutionCallback = base::OnceCallback<void(
    optimization_guide::OptimizationGuideModelExecutionResult,
    std::unique_ptr<optimization_guide::ModelQualityLogEntry>)>;
using ::testing::_;
using ::testing::NiceMock;

namespace safe_browsing {

using IntelligentScanResult = IntelligentScanDelegate::IntelligentScanResult;
using ModelType = IntelligentScanDelegate::ModelType;

class ClientSideDetectionIntelligentScanDelegateDesktopTestBase
    : public testing::Test {
 public:
  ClientSideDetectionIntelligentScanDelegateDesktopTestBase() {
    RegisterProfilePrefs(pref_service_.registry());
  }

 protected:
  void CreateDelegate(bool is_enhanced_protection_enabled) {
    SetEnhancedProtectionPrefForTests(&pref_service_,
                                      is_enhanced_protection_enabled);
    delegate_ =
        std::make_unique<ClientSideDetectionIntelligentScanDelegateDesktop>(
            pref_service_, &remote_model_executor_);
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  sync_preferences::TestingPrefServiceSyncable pref_service_;
  std::unique_ptr<ClientSideDetectionIntelligentScanDelegateDesktop> delegate_;
  base::HistogramTester histogram_tester_;
  base::test::ScopedFeatureList feature_list_;
  NiceMock<optimization_guide::MockRemoteModelExecutor> remote_model_executor_;
};

class ClientSideDetectionIntelligentScanDelegateDesktopTest
    : public ClientSideDetectionIntelligentScanDelegateDesktopTestBase {
 protected:
  ClientSideDetectionIntelligentScanDelegateDesktopTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{kClientSideDetectionImageEmbeddingMatch,
          {{"CsdImageEmbeddingMatchWithIntelligentScan", "true"}}},
         {kClientSideDetectionScamDetectionRequestWithUrl, {}}},
        /*disabled_features=*/{kClientSideDetectionKillswitch});
  }
};

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       ShouldRequestIntelligentScan_KeyboardLockRequested) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED);
  EXPECT_TRUE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       ShouldRequestIntelligentScan_IntelligentScanRequested) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::FORCE_REQUEST);
  verdict.mutable_llama_forced_trigger_info()->set_intelligent_scan(true);
  EXPECT_TRUE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       ShouldRequestIntelligentScan_ImageEmbeddingMatch) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::IMAGE_EMBEDDING_MATCH);
  verdict.set_is_phishing(true);
  EXPECT_TRUE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       ShouldNotRequestIntelligentScan_ImageEmbeddingMatchNotPhishing) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::IMAGE_EMBEDDING_MATCH);
  verdict.set_is_phishing(false);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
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

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       ShouldNotRequestIntelligentScan_PointerLockRequested) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::POINTER_LOCK_REQUESTED);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       ShouldNotRequestIntelligentScan_EnhancedProtectionDisabled) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/false);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       ShouldNotRequestIntelligentScan_EmptyLlamaForcedTriggerInfo) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::FORCE_REQUEST);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       ShouldNotRequestIntelligentScan_IntelligentScanDisabled) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::FORCE_REQUEST);
  verdict.mutable_llama_forced_trigger_info()->set_intelligent_scan(false);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       ShouldShowScamWarning_BillingVerdictFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kClientSideDetectionTrickToBill);
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  EXPECT_FALSE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_BILLING));
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       ShouldShowScamWarning_BillingVerdictFeatureEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kClientSideDetectionTrickToBill);
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  EXPECT_TRUE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::SCAM_EXPERIMENT_VERDICT_BILLING));
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       ShouldShowScamWarning) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  EXPECT_FALSE(delegate_->ShouldShowScamWarning(std::nullopt));
  EXPECT_FALSE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::INTELLIGENT_SCAN_VERDICT_SAFE));
  EXPECT_FALSE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::INTELLIGENT_SCAN_VERDICT_UNSPECIFIED));
  EXPECT_FALSE(delegate_->ShouldShowScamWarning(
      IntelligentScanVerdict::SCAM_EXPERIMENT_CATCH_ALL_TELEMETRY));
  // Undefined verdict doesn't show warning.
  EXPECT_FALSE(delegate_->ShouldShowScamWarning(
      static_cast<IntelligentScanVerdict>(99)));
  // Do not show warnings if the enum value is unknown.
  EXPECT_FALSE(delegate_->ShouldShowScamWarning(
      static_cast<IntelligentScanVerdict>(12345)));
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
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       GetIntelligentScanModelType) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  EXPECT_EQ(delegate_->GetIntelligentScanModelType(
                /*log_failed_eligibility_reason=*/false),
            ModelType::kServerSide);
  // Shutdown delegate to make remote model executor unavailable.
  delegate_->Shutdown();
  EXPECT_EQ(delegate_->GetIntelligentScanModelType(
                /*log_failed_eligibility_reason=*/false),
            ModelType::kNotSupportedServerSide);
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       StartIntelligentScan_ModelResponseSuccessful) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  optimization_guide::proto::ScamDetectionRequest expected_request;
  *expected_request.mutable_rendered_text() = "test rendered text";
  *expected_request.mutable_url() = "https://example.com";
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
  delegate_->StartIntelligentScan("test rendered text", "https://example.com",
                                  std::nullopt, future.GetCallback());

  EXPECT_TRUE(future.Get().execution_success);
  EXPECT_EQ(future.Get().model_version, 1000);
  EXPECT_EQ(future.Get().brand, "test_brand");
  EXPECT_EQ(future.Get().intent, "test_intent");
  EXPECT_EQ(future.Get().model_type, ModelType::kServerSide);
  EXPECT_EQ(future.Get().no_info_reason,
            IntelligentScanInfo::NO_INFO_REASON_UNSPECIFIED);
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 0);

  histogram_tester_.ExpectUniqueSample(
      "SBClientPhishing.ServerSideModelExecutionSuccess", true, 1);
  histogram_tester_.ExpectTotalCount(
      "SBClientPhishing.ServerSideModelExecutionDuration", 1);
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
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
  delegate_->StartIntelligentScan(
      "test rendered text", "https://example.com",
      std::optional<std::string>("fake_screenshot_bytes"),
      future.GetCallback());

  EXPECT_TRUE(future.Get().execution_success);
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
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
  delegate_->StartIntelligentScan("test rendered text", "https://example.com",
                                  std::nullopt, future.GetCallback());

  EXPECT_TRUE(future.Get().execution_success);
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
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
  delegate_->StartIntelligentScan("test rendered text", "https://example.com",
                                  std::nullopt, future.GetCallback());

  EXPECT_FALSE(future.Get().execution_success);
  EXPECT_EQ(future.Get().brand, "");
  EXPECT_EQ(future.Get().intent, "");
  EXPECT_EQ(future.Get().model_type, ModelType::kServerSide);
  EXPECT_EQ(future.Get().no_info_reason,
            IntelligentScanInfo::SERVER_SIDE_MODEL_OUTPUT_MISSING);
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

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       StartIntelligentScan_ModelNotAvailable) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  delegate_->Shutdown();

  base::test::TestFuture<IntelligentScanResult> future;
  delegate_->StartIntelligentScan("test rendered text", "https://example.com",
                                  std::nullopt, future.GetCallback());

  EXPECT_FALSE(future.Get().execution_success);
  EXPECT_EQ(future.Get().model_type, ModelType::kNotSupportedServerSide);
  EXPECT_EQ(future.Get().no_info_reason,
            IntelligentScanInfo::SERVER_SIDE_MODEL_UNAVAILABLE);
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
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

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       StartIntelligentScan_QuotaChecks) {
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
      "SBClientPhishing.ServerSideModelHitQuotaAtInquiryTime", false,
      kMaxScansPerDay);
  histogram_tester_.ExpectBucketCount(
      "SBClientPhishing.ServerSideModelHitQuotaAtInquiryTime", true, 0);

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
      "SBClientPhishing.ServerSideModelHitQuotaAtInquiryTime", true, 1);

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
      "SBClientPhishing.ServerSideModelHitQuotaAtInquiryTime", false,
      kMaxScansPerDay + 1);
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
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
    delegate_->StartIntelligentScan("test", "https://example.com", std::nullopt,
                                    future.GetCallback());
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

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       OnScamWarningShown_RefundsQuota) {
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

  // A scam warning should refund one quota.
  delegate_->OnScamWarningShown();
  histogram_tester_.ExpectUniqueSample(
      "SBClientPhishing.ServerSideModelQuotaCountOnScamWarningShown",
      kMaxScansPerDay, 1);

  // Now a scan should succeed.
  std::optional<base::UnguessableToken> token = delegate_->StartIntelligentScan(
      "test rendered text", "https://example.com", std::nullopt,
      base::DoNothing());
  EXPECT_TRUE(token.has_value());
  histogram_tester_.ExpectBucketCount(
      "SBClientPhishing.ServerSideModelQuotaCountOnLookup", kMaxScansPerDay, 2);
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       CancelIntelligentScan_MultipleInquiries) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  std::optional<base::UnguessableToken> scan_id1 =
      delegate_->StartIntelligentScan("test rendered text",
                                      "https://example.com", std::nullopt,
                                      base::DoNothing());
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 1);
  std::optional<base::UnguessableToken> scan_id2 =
      delegate_->StartIntelligentScan("test rendered text",
                                      "https://example.com", std::nullopt,
                                      base::DoNothing());
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 2);

  // Cancel the inquiry after inquiry is created.
  EXPECT_TRUE(delegate_->CancelIntelligentScan(*scan_id1));
  // CancelIntelligentScan should return false if the scan ID is already
  // cancelled.
  EXPECT_FALSE(delegate_->CancelIntelligentScan(*scan_id1));
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 1);
  EXPECT_TRUE(delegate_->CancelIntelligentScan(*scan_id2));
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 0);
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       ResetInquiry_EnhancedProtectionDisabled) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  delegate_->StartIntelligentScan("test rendered text", "https://example.com",
                                  std::nullopt, base::DoNothing());
  delegate_->StartIntelligentScan("test rendered text", "https://example.com",
                                  std::nullopt, base::DoNothing());
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 2);

  SetEnhancedProtectionPrefForTests(&pref_service_, false);
  // Inquiries should be reset after the enhanced protection is disabled.
  EXPECT_EQ(delegate_->GetAliveInquiryCountForTesting(), 0);
}

class ClientSideDetectionIntelligentScanDelegateDesktopTestKillSwitchEnabled
    : public ClientSideDetectionIntelligentScanDelegateDesktopTestBase {
 public:
  ClientSideDetectionIntelligentScanDelegateDesktopTestKillSwitchEnabled() {
    feature_list_.InitWithFeatures({kClientSideDetectionKillswitch}, {});
  }
};

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTestKillSwitchEnabled,
       GetIntelligentScanModelType) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  EXPECT_EQ(delegate_->GetIntelligentScanModelType(
                /*log_failed_eligibility_reason=*/false),
            ModelType::kNotSupportedServerSide);
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTestKillSwitchEnabled,
       ShouldNotRequestIntelligentScan) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

class ClientSideDetectionIntelligentScanDelegateDesktopServerModelRolloutTest
    : public ClientSideDetectionIntelligentScanDelegateDesktopTestBase {
 protected:
  ClientSideDetectionIntelligentScanDelegateDesktopServerModelRolloutTest() {
    feature_list_.InitWithFeaturesAndParameters(
        {{kClientSideDetectionServerModelRolloutDesktop,
          {{"ModelVersion", "2000"}}},
         {kClientSideDetectionScamDetectionRequestWithUrl, {}}},
        /*disabled_features=*/{kClientSideDetectionKillswitch});
  }
};

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopServerModelRolloutTest,
       UsesRolloutVersionWhenFlagIsEnabled) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/true);

  optimization_guide::proto::ScamDetectionRequest expected_request;
  *expected_request.mutable_rendered_text() = "test rendered text";
  *expected_request.mutable_url() = "https://example.com";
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
  delegate_->StartIntelligentScan("test rendered text", "https://example.com",
                                  std::nullopt, future.GetCallback());

  EXPECT_TRUE(future.Get().execution_success);
  EXPECT_EQ(future.Get().model_version, 2000);
}

}  // namespace safe_browsing
