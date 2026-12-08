// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/safe_browsing/client_side_detection/intelligent_scan_delegate/client_side_detection_intelligent_scan_delegate_desktop.h"

#include "base/test/gmock_callback_support.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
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
using ::testing::NiceMock;

namespace safe_browsing {

using IntelligentScanResult = IntelligentScanDelegate::IntelligentScanResult;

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
  base::test::ScopedFeatureList feature_list_;
  NiceMock<optimization_guide::MockRemoteModelExecutor> remote_model_executor_;
};

class ClientSideDetectionIntelligentScanDelegateDesktopTest
    : public ClientSideDetectionIntelligentScanDelegateDesktopTestBase {
 protected:
  ClientSideDetectionIntelligentScanDelegateDesktopTest() {
    feature_list_.InitWithFeatures(
        {kClientSideDetectionScamDetectionRequestWithUrl},
        /*disabled_features=*/{kClientSideDetectionKillswitch,
                               kClientSideDetectionServerModelRolloutDesktop});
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
       ShouldNotRequestIntelligentScan_EnhancedProtectionDisabled) {
  CreateDelegate(/*is_enhanced_protection_enabled=*/false);
  ClientPhishingRequest verdict;
  verdict.set_client_side_detection_type(
      ClientSideDetectionType::KEYBOARD_LOCK_REQUESTED);
  EXPECT_FALSE(delegate_->ShouldRequestIntelligentScan(&verdict));
}

TEST_F(ClientSideDetectionIntelligentScanDelegateDesktopTest,
       UsesDefaultModelVersionWhenRolloutFlagIsDisabled) {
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
  EXPECT_EQ(future.Get().model_version,
            IntelligentScanResult::kDefaultServerModelVersion);
}

class ClientSideDetectionIntelligentScanDelegateDesktopTestKillSwitchEnabled
    : public ClientSideDetectionIntelligentScanDelegateDesktopTestBase {
 public:
  ClientSideDetectionIntelligentScanDelegateDesktopTestKillSwitchEnabled() {
    feature_list_.InitWithFeatures({kClientSideDetectionKillswitch}, {});
  }
};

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
