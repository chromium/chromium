// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/paste_content_analysis_controller.h"

#import <memory>
#import <optional>
#import <utility>

#import "base/functional/bind.h"
#import "base/functional/callback_helpers.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/run_loop.h"
#import "base/task/sequenced_task_runner.h"
#import "base/test/bind.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/enterprise/browser/controller/fake_browser_dm_token_storage.h"
#import "components/enterprise/common/proto/connectors.pb.h"
#import "components/enterprise/connectors/core/cloud_content_scanning/clipboard_request_handler.h"
#import "components/enterprise/connectors/core/common.h"
#import "components/prefs/pref_service.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/paste_protection_metrics.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/pasteboard_content_handler_ios.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/test/cloud_content_scanning_test_utils.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/test/test_clipboard_request_handler_ios.h"
#import "ios/chrome/browser/enterprise/common/test/mock_reporting_event_router.h"
#import "ios/chrome/browser/enterprise/connectors/reporting/ios_reporting_event_router_factory.h"
#import "ios/chrome/browser/overlays/model/public/overlay_modality.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/java_script_alert_dialog_overlay.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/spinning_overlay_request_config.h"
#import "ios/chrome/browser/overlays/model/test/fake_overlay_presentation_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_manager_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/enterprise_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/test/fakes/fake_enterprise_commands_handler.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/components/enterprise/analysis/features.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"
#import "url/origin.h"

using ::testing::_;

namespace enterprise_connectors {

namespace {

constexpr char kTestUrl[] = "https://example.com/";
constexpr char kOtherUrl[] = "https://other.com/";
constexpr char kFakeDmToken[] = "fake-dm-token";
constexpr char kFakeClientId[] = "fake-client-id";

}  // namespace

class PasteContentAnalysisControllerTest : public PlatformTest {
 protected:
  explicit PasteContentAnalysisControllerTest(bool enable_feature = true)
      : feature_list_(enable_feature
                          ? base::test::ScopedFeatureList(
                                kEnableBulkDataEntryConnectorIOS)
                          : base::test::ScopedFeatureList(
                                {},
                                {kEnableBulkDataEntryConnectorIOS})) {}

  void SetUp() override {
    PlatformTest::SetUp();
    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    builder.AddTestingFactory(
        IOSReportingEventRouterFactory::GetInstance(),
        base::BindOnce(
            &MockReportingEventRouter::BuildMockReportingEventRouter));
    profile_ = profile_manager_.AddProfileWithBuilder(std::move(builder));
    reporting_router_ = static_cast<MockReportingEventRouter*>(
        IOSReportingEventRouterFactory::GetForProfile(profile_.get()));
    SetBulkDataEntryRule();

    web_state_ = std::make_unique<web::FakeWebState>();
    web_state_->SetBrowserState(profile_);
    web_state_->SetCurrentURL(GURL(kTestUrl));
    web_state_->WasShown();
    OverlayRequestQueue::CreateForWebState(web_state_.get());

    controller_.emplace(web_state_.get(), MakeGetPasteboardContentCallback());
  }

  void TearDown() override {
    ClipboardRequestHandler::ResetFactoryForTesting();
    controller_.reset();
    web_state_.reset();
    PlatformTest::TearDown();
  }

  PasteContentAnalysisController::GetPasteboardContentCallback
  MakeGetPasteboardContentCallback() {
    return base::BindRepeating(
        &PasteContentAnalysisControllerTest::GetPasteboardContent,
        base::Unretained(this));
  }

  void GetPasteboardContent(
      PasteContentAnalysisController::PasteboardContentCallback callback) {
    if (defer_pasteboard_read_) {
      pending_pasteboard_callback_ = std::move(callback);
      return;
    }
    std::move(callback).Run(pasteboard_info_);
  }

  void CompletePasteboardRead() {
    ASSERT_TRUE(pending_pasteboard_callback_);
    std::move(pending_pasteboard_callback_).Run(pasteboard_info_);
  }

  void SetBulkDataEntryRule(PrefService* prefs = nullptr,
                            bool block_until_verdict = true) {
    SetBulkDataEntryRuleForTesting(prefs ? prefs : profile_->GetPrefs(),
                                   block_until_verdict);
  }

  void SetUpAuditOnlyScanning() {
    fake_dm_token_storage_.emplace();
    fake_dm_token_storage_->SetClientId(kFakeClientId);
    fake_dm_token_storage_->SetDMToken(kFakeDmToken);

    SetBulkDataEntryRule(/*prefs=*/nullptr, /*block_until_verdict=*/false);
  }

  FakeEnterpriseCommandsHandler* SetUpWarnScanWithDialogHandler() {
    ClipboardRequestHandler::SetFactoryForTesting(base::BindRepeating(
        &CreateTestClipboardRequestHandlerIOS, TriggeredRule::WARN));
    FakeEnterpriseCommandsHandler* enterprise_handler =
        [[FakeEnterpriseCommandsHandler alloc] init];
    controller_->SetEnterpriseDialogHandler(enterprise_handler);
    return enterprise_handler;
  }

  id<SnackbarCommands> SetUpExpectedBlockedSnackbarHandler() {
    id<SnackbarCommands> snackbar_handler =
        OCMStrictProtocolMock(@protocol(SnackbarCommands));
    OCMExpect([snackbar_handler
        showSnackbarMessageAfterDismissingKeyboard:[OCMArg checkWithBlock:^BOOL(
                                                               SnackbarMessage*
                                                                   obj) {
          return [obj.title
              isEqualToString:
                  l10n_util::GetNSString(
                      IDS_ENTERPRISE_CONTENT_ANALYSIS_PASTE_BLOCKED_MESSAGE)];
        }]]);
    controller_->SetSnackbarHandler(snackbar_handler);
    return snackbar_handler;
  }

  // Starts a delayed blocking scan, fast-forwards until the spinner overlay is
  // queued, and returns the `OverlayRequestQueue`.
  OverlayRequestQueue* StartDelayedScanUntilSpinnerShown(
      base::OnceCallback<void(bool)> callback) {
    SetMockClipboardRequestHandlerWithDelayForTesting(
        PasteContentAnalysisController::kSpinnerOverlayDelay * 2);

    OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
        web_state_.get(), OverlayModality::kWebContentArea);
    EXPECT_EQ(queue->size(), 0UL);

    controller_->PasteIfAllowedByContentAnalysis(
        GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
        ContentMetaData::CopiedTextSource(), std::move(callback));

    task_environment_.FastForwardBy(
        PasteContentAnalysisController::kSpinnerOverlayDelay * 1.5);
    return queue;
  }

  base::test::ScopedFeatureList feature_list_;
  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::TimeSource::MOCK_TIME};
  base::HistogramTester histogram_tester_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::optional<policy::FakeBrowserDMTokenStorage> fake_dm_token_storage_;
  TestProfileManagerIOS profile_manager_;
  raw_ptr<TestProfileIOS> profile_;
  raw_ptr<MockReportingEventRouter> reporting_router_;
  std::unique_ptr<web::FakeWebState> web_state_;
  std::optional<PasteboardInfo> pasteboard_info_ =
      PasteboardInfo{.text = "copied text"};
  bool defer_pasteboard_read_ = false;
  PasteContentAnalysisController::PasteboardContentCallback
      pending_pasteboard_callback_;
  std::optional<PasteContentAnalysisController> controller_;
};

class PasteContentAnalysisControllerDisabledTest
    : public PasteContentAnalysisControllerTest {
 protected:
  PasteContentAnalysisControllerDisabledTest()
      : PasteContentAnalysisControllerTest(/*enable_feature=*/false) {}
};

// Tests that `IsEnabledForProfiles` reflects policy state when the feature flag
// is enabled.
TEST_F(PasteContentAnalysisControllerTest, IsEnabledForProfiles) {
  profile_->GetPrefs()->ClearPref(
      AnalysisConnectorPref(AnalysisConnector::BULK_DATA_ENTRY));
  EXPECT_FALSE(PasteContentAnalysisController::IsEnabledForProfiles(
      nullptr, profile_.get()));

  SetBulkDataEntryRule();
  EXPECT_TRUE(PasteContentAnalysisController::IsEnabledForProfiles(
      nullptr, profile_.get()));
  EXPECT_TRUE(PasteContentAnalysisController::IsEnabledForProfiles(
      profile_.get(), nullptr));
}

// Tests that `IsEnabledForProfiles` returns false when the feature flag is
// disabled even if a Bulk Data Entry policy rule is configured.
TEST_F(PasteContentAnalysisControllerDisabledTest,
       IsEnabledForProfiles_FeatureDisabled) {
  EXPECT_FALSE(PasteContentAnalysisController::IsEnabledForProfiles(
      nullptr, profile_.get()));
  EXPECT_FALSE(PasteContentAnalysisController::IsEnabledForProfiles(
      profile_.get(), nullptr));
}

// Tests that `PasteIfAllowedByContentAnalysis` allows immediately when the
// connector feature flag is disabled.
TEST_F(PasteContentAnalysisControllerDisabledTest,
       PasteIfAllowedByContentAnalysis_DisabledAllows) {
  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());
  EXPECT_TRUE(future.Get());
  EXPECT_FALSE(controller_->HasActiveBlockingPaste());
}

// Tests that `PasteIfAllowedByContentAnalysis` allows immediately when the
// feature flag is enabled but no Bulk Data Entry policy is configured.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_NoPolicyAllows) {
  profile_->GetPrefs()->ClearPref(
      AnalysisConnectorPref(AnalysisConnector::BULK_DATA_ENTRY));

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());
  EXPECT_TRUE(future.Get());
  EXPECT_FALSE(controller_->HasActiveBlockingPaste());
}

// Tests that `PasteIfAllowedByContentAnalysis` falls back to `source_profile`
// when only `source_profile` has a Bulk Data Entry rule, and prioritizes
// `destination_profile` when both profiles have rules configured.
TEST_F(
    PasteContentAnalysisControllerTest,
    PasteIfAllowedByContentAnalysis_SourceProfileOnlyAndDestinationPriority) {
  ClipboardRequestHandler::SetFactoryForTesting(base::BindRepeating(
      &CreateTestClipboardRequestHandlerIOS, TriggeredRule::BLOCK));

  TestProfileIOS::Builder source_builder;
  source_builder.AddTestingFactory(
      IdentityManagerFactory::GetInstance(),
      base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                         BuildIdentityManagerForTests));
  source_builder.AddTestingFactory(
      IOSReportingEventRouterFactory::GetInstance(),
      base::BindOnce(&MockReportingEventRouter::BuildMockReportingEventRouter));
  std::unique_ptr<TestProfileIOS> source_profile =
      std::move(source_builder).Build();
  auto* source_reporting_router = static_cast<MockReportingEventRouter*>(
      IOSReportingEventRouterFactory::GetForProfile(source_profile.get()));

  // Case 1: Only `source_profile` has the connector enabled.
  profile_->GetPrefs()->ClearPref(
      AnalysisConnectorPref(AnalysisConnector::BULK_DATA_ENTRY));
  SetBulkDataEntryRule(source_profile->GetPrefs());

  EXPECT_CALL(*source_reporting_router, OnSensitiveDataEvent(_)).Times(1);
  EXPECT_CALL(*reporting_router_, OnSensitiveDataEvent(_)).Times(0);

  base::test::TestFuture<bool> source_only_future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), source_profile.get(), profile_.get(),
      ContentMetaData::CopiedTextSource(), source_only_future.GetCallback());
  EXPECT_FALSE(source_only_future.Get());
  ::testing::Mock::VerifyAndClearExpectations(source_reporting_router);
  ::testing::Mock::VerifyAndClearExpectations(reporting_router_);

  // Case 2: Both profiles have the connector enabled; `destination_profile`
  // takes priority.
  SetBulkDataEntryRule();

  EXPECT_CALL(*source_reporting_router, OnSensitiveDataEvent(_)).Times(0);
  EXPECT_CALL(*reporting_router_, OnSensitiveDataEvent(_)).Times(1);

  base::test::TestFuture<bool> dual_profile_future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), source_profile.get(), profile_.get(),
      ContentMetaData::CopiedTextSource(), dual_profile_future.GetCallback());
  EXPECT_FALSE(dual_profile_future.Get());
}

// Tests that a blocking scan returning no blocking action allows the paste.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_Allow) {
  ClipboardRequestHandler::SetFactoryForTesting(
      base::BindRepeating(&CreateTestClipboardRequestHandlerIOS,
                          TriggeredRule::ACTION_UNSPECIFIED));

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  EXPECT_TRUE(future.Get());
  EXPECT_FALSE(controller_->HasActiveBlockingPaste());
}

// Tests that a blocking scan returning BLOCK denies the paste and shows the
// restrict snackbar.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_BlockShowsSnackbar) {
  ClipboardRequestHandler::SetFactoryForTesting(base::BindRepeating(
      &CreateTestClipboardRequestHandlerIOS, TriggeredRule::BLOCK));

  id<SnackbarCommands> snackbar_handler = SetUpExpectedBlockedSnackbarHandler();

  EXPECT_CALL(*reporting_router_, OnSensitiveDataEvent(_)).Times(1);

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  EXPECT_FALSE(future.Get());
  EXPECT_FALSE(controller_->HasActiveBlockingPaste());
  EXPECT_OCMOCK_VERIFY(static_cast<id>(snackbar_handler));
}

// Tests that a blocking scan returning WARN blocks the paste when the user
// does not bypass the warning dialog.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_WarnNotBypassed) {
  FakeEnterpriseCommandsHandler* enterprise_handler =
      SetUpWarnScanWithDialogHandler();

  // Only once for the initial warning.
  EXPECT_CALL(*reporting_router_, OnSensitiveDataEvent(_)).Times(1);

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  ASSERT_FALSE(enterprise_handler->_callback.is_null());
  EXPECT_EQ(enterprise_handler.dialogType,
            enterprise::DialogType::kPastedContentWarn);
  EXPECT_TRUE(controller_->HasActiveBlockingPaste());

  std::move(enterprise_handler->_callback).Run(false);
  EXPECT_FALSE(future.Get());
  EXPECT_FALSE(controller_->HasActiveBlockingPaste());
}

// Tests that a blocking scan returning WARN shows the warning dialog and
// reports warning bypass when the user proceeds.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_WarnBypassed) {
  FakeEnterpriseCommandsHandler* enterprise_handler =
      SetUpWarnScanWithDialogHandler();

  // Once for the initial warning and once for the bypass.
  EXPECT_CALL(*reporting_router_, OnSensitiveDataEvent(_)).Times(2);

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  ASSERT_FALSE(enterprise_handler->_callback.is_null());
  EXPECT_EQ(enterprise_handler.dialogType,
            enterprise::DialogType::kPastedContentWarn);
  EXPECT_TRUE(controller_->HasActiveBlockingPaste());

  std::move(enterprise_handler->_callback).Run(true);
  EXPECT_TRUE(future.Get());
  EXPECT_FALSE(controller_->HasActiveBlockingPaste());
}

// Tests that a blocking scan returning WARN fails closed and blocks the paste
// when no `EnterpriseCommands` dialog handler is set.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_WarnWithoutHandlerBlocks) {
  ClipboardRequestHandler::SetFactoryForTesting(base::BindRepeating(
      &CreateTestClipboardRequestHandlerIOS, TriggeredRule::WARN));

  EXPECT_CALL(*reporting_router_, OnSensitiveDataEvent(_)).Times(1);

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  EXPECT_FALSE(future.Get());
  EXPECT_FALSE(controller_->HasActiveBlockingPaste());
}

// Tests that invalidating while a content analysis warning dialog is
// displayed dismisses the dialog, blocks the paste, clears blocking state,
// and does not record the scan-invalidation histogram.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_WarnInvalidatedDismissesDialog) {
  FakeEnterpriseCommandsHandler* enterprise_handler =
      SetUpWarnScanWithDialogHandler();

  // Only once for the initial warning; no bypass event should be reported.
  EXPECT_CALL(*reporting_router_, OnSensitiveDataEvent(_)).Times(1);

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  ASSERT_FALSE(enterprise_handler->_callback.is_null());
  EXPECT_EQ(enterprise_handler.dialogType,
            enterprise::DialogType::kPastedContentWarn);
  EXPECT_TRUE(controller_->HasActiveBlockingPaste());

  controller_->InvalidateCurrentPaste(
      EnterprisePasteProtectionInvalidatedType::kPasteboardChanged);

  EXPECT_TRUE(enterprise_handler->_callback.is_null());
  EXPECT_FALSE(future.Get());
  EXPECT_FALSE(controller_->HasActiveBlockingPaste());
  histogram_tester_.ExpectTotalCount(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram, 0);
}

// Tests that oversized pasteboard content (`std::nullopt`) blocks the paste
// without triggering a scan and shows the restrict snackbar.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_OversizedBlocks) {
  pasteboard_info_ = std::nullopt;

  id<SnackbarCommands> snackbar_handler = SetUpExpectedBlockedSnackbarHandler();

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  EXPECT_FALSE(future.Get());
  EXPECT_OCMOCK_VERIFY(static_cast<id>(snackbar_handler));
}

// Tests that destroying the profile while reading pasteboard content silently
// blocks the paste without showing a snackbar.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_ProfileDestroyedWhileReadingPasteboard) {
  defer_pasteboard_read_ = true;

  // Use a standalone `TestProfileIOS` because profiles owned by
  // `TestProfileManagerIOS` cannot be destroyed mid-test.
  TestProfileIOS::Builder builder;
  builder.AddTestingFactory(
      IdentityManagerFactory::GetInstance(),
      base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                         BuildIdentityManagerForTests));
  std::unique_ptr<TestProfileIOS> custom_profile = std::move(builder).Build();
  SetBulkDataEntryRule(custom_profile->GetPrefs());

  web::FakeWebState custom_web_state;
  custom_web_state.SetBrowserState(custom_profile.get());
  custom_web_state.SetCurrentURL(GURL(kTestUrl));
  custom_web_state.WasShown();
  OverlayRequestQueue::CreateForWebState(&custom_web_state);

  PasteContentAnalysisController custom_controller(
      &custom_web_state, MakeGetPasteboardContentCallback());
  id<SnackbarCommands> snackbar_handler =
      OCMStrictProtocolMock(@protocol(SnackbarCommands));
  custom_controller.SetSnackbarHandler(snackbar_handler);

  base::test::TestFuture<bool> future;
  custom_controller.PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, custom_profile.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  // Destroy the profile before the pasteboard read completes.
  custom_profile.reset();
  CompletePasteboardRead();

  EXPECT_FALSE(future.Get());
  EXPECT_OCMOCK_VERIFY(static_cast<id>(snackbar_handler));
}

// Tests that invalidating while reading the pasteboard prevents sending a
// scan request and records the invalidation histogram.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_InvalidatedWhileReadingPasteboard) {
  defer_pasteboard_read_ = true;

  base::test::TestFuture<void> scan_requested;
  SetMockClipboardRequestHandlerWithClosureAndNoResultForTesting(
      TriggeredRule::BLOCK, scan_requested.GetRepeatingCallback());

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());
  EXPECT_TRUE(controller_->HasActiveBlockingPaste());

  controller_->InvalidateCurrentPaste(
      EnterprisePasteProtectionInvalidatedType::kPasteboardChanged);
  CompletePasteboardRead();

  EXPECT_FALSE(future.Get());
  EXPECT_FALSE(scan_requested.IsReady());
  EXPECT_FALSE(controller_->HasActiveBlockingPaste());
  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kPasteboardChanged, 1);
}

// Tests that invalidating while a scan is in flight blocks the paste when the
// scan completes and records the invalidation histogram.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_InvalidatedDuringScan) {
  SetMockClipboardRequestHandlerWithClosureForTesting(
      TriggeredRule::ACTION_UNSPECIFIED, base::BindLambdaForTesting([&] {
        controller_->InvalidateCurrentPaste(
            EnterprisePasteProtectionInvalidatedType::kPasteboardChanged);
      }));

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  EXPECT_FALSE(future.Get());
  EXPECT_FALSE(controller_->HasActiveBlockingPaste());
  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kPasteboardChanged, 1);
}

// Tests that repeated invalidations on an already-stale paste only record the
// first invalidation reason once.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_RepeatedInvalidationRecordsOnce) {
  defer_pasteboard_read_ = true;

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  controller_->InvalidateCurrentPaste(
      EnterprisePasteProtectionInvalidatedType::kNavigatedAway);
  controller_->InvalidateCurrentPaste(
      EnterprisePasteProtectionInvalidatedType::kInvalidTabState);
  CompletePasteboardRead();

  EXPECT_FALSE(future.Get());
  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kNavigatedAway, 1);
}

// Tests that navigating away while reading the pasteboard silently blocks the
// paste without showing a snackbar.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_NavigatedAwayWhileReadingPasteboard) {
  defer_pasteboard_read_ = true;

  id<SnackbarCommands> snackbar_handler =
      OCMStrictProtocolMock(@protocol(SnackbarCommands));
  controller_->SetSnackbarHandler(snackbar_handler);

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  web_state_->SetCurrentURL(GURL(kOtherUrl));
  CompletePasteboardRead();

  EXPECT_FALSE(future.Get());
  EXPECT_OCMOCK_VERIFY(static_cast<id>(snackbar_handler));
}

// Tests that the paste spinner overlay is shown when a scan exceeds the delay
// and dismissed once the scan completes.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_SpinnerShownAndDismissed) {
  SetMockClipboardRequestHandlerWithDelayForTesting(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 2);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  ASSERT_EQ(queue->size(), 0UL);

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 1.5);
  ASSERT_EQ(queue->size(), 1UL);
  SpinningOverlayRequestConfig* config =
      queue->front_request()->GetConfig<SpinningOverlayRequestConfig>();
  ASSERT_TRUE(config);
  EXPECT_EQ(config->label_text(), nil);
  EXPECT_FALSE(config->is_cancellable());

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay);
  EXPECT_TRUE(future.Get());
  EXPECT_EQ(queue->size(), 0UL);
  histogram_tester_.ExpectBucketCount(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kSpinningOverlayInterrupted, 0);
}

// Tests that the paste spinner overlay is not shown if the scan completes
// before `kSpinnerOverlayDelay`.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_SpinnerNotShownIfLessThanDelay) {
  SetMockClipboardRequestHandlerWithDelayForTesting(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 0.5);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  ASSERT_EQ(queue->size(), 0UL);

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 0.2);
  EXPECT_EQ(queue->size(), 0UL);

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 0.4);
  EXPECT_TRUE(future.Get());
  EXPECT_EQ(queue->size(), 0UL);
}

// Tests that the paste spinner overlay is not shown and paste is blocked if
// invalidated before `kSpinnerOverlayDelay` expires.
TEST_F(
    PasteContentAnalysisControllerTest,
    PasteIfAllowedByContentAnalysis_SpinnerNotShownIfInvalidatedBeforeDelay) {
  SetMockClipboardRequestHandlerWithDelayForTesting(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 2);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  ASSERT_EQ(queue->size(), 0UL);

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  controller_->InvalidateCurrentPaste(
      EnterprisePasteProtectionInvalidatedType::kInvalidTabState);

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 1.5);
  EXPECT_EQ(queue->size(), 0UL);

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay);
  EXPECT_FALSE(future.Get());
  EXPECT_EQ(queue->size(), 0UL);
  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kInvalidTabState, 1);
}

// Tests that the paste spinner overlay is shown and dismissed when a slow
// scan returns a BLOCK verdict.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_SpinnerDismissedOnBlock) {
  SetMockClipboardRequestHandlerWithDelayForTesting(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 2,
      TriggeredRule::BLOCK);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  ASSERT_EQ(queue->size(), 0UL);

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 1.5);
  EXPECT_EQ(queue->size(), 1UL);

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay);
  EXPECT_FALSE(future.Get());
  EXPECT_EQ(queue->size(), 0UL);
  histogram_tester_.ExpectBucketCount(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kSpinningOverlayInterrupted, 0);
}

// Tests that invalidating while the paste spinner overlay is displayed
// immediately dismisses the spinner and blocks the paste when the scan ends.
TEST_F(
    PasteContentAnalysisControllerTest,
    PasteIfAllowedByContentAnalysis_SpinnerDismissedOnInvalidationWhileDisplayed) {
  SetMockClipboardRequestHandlerWithDelayForTesting(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 2);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  ASSERT_EQ(queue->size(), 0UL);

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 1.5);
  EXPECT_EQ(queue->size(), 1UL);

  controller_->InvalidateCurrentPaste(
      EnterprisePasteProtectionInvalidatedType::kPasteboardChanged);
  EXPECT_EQ(queue->size(), 0UL);

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay);
  EXPECT_FALSE(future.Get());
  EXPECT_EQ(queue->size(), 0UL);
  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kPasteboardChanged, 1);
  histogram_tester_.ExpectBucketCount(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kSpinningOverlayInterrupted, 0);
}

// Tests that `OnWebStateDestroyed()` during an active scan dismisses the
// spinner overlay, blocks the paste, and records `kInvalidTabState`.
TEST_F(
    PasteContentAnalysisControllerTest,
    PasteIfAllowedByContentAnalysis_OnWebStateDestroyedDismissesSpinnerAndRecordsMetric) {
  base::test::TestFuture<bool> future;
  OverlayRequestQueue* queue =
      StartDelayedScanUntilSpinnerShown(future.GetCallback());
  ASSERT_EQ(queue->size(), 1UL);

  controller_->OnWebStateDestroyed();
  EXPECT_EQ(queue->size(), 0UL);

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay);
  EXPECT_FALSE(future.Get());
  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kInvalidTabState, 1);
}

// Tests that destroying the controller while a spinner overlay is presented
// cancels the spinner without recording an external interruption.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_DestructorDismissesActiveSpinner) {
  base::test::TestFuture<bool> future;
  OverlayRequestQueue* queue =
      StartDelayedScanUntilSpinnerShown(future.GetCallback());
  ASSERT_EQ(queue->size(), 1UL);

  controller_.reset();
  EXPECT_EQ(queue->size(), 0UL);
  histogram_tester_.ExpectTotalCount(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram, 0);
}

// Tests that the spinner overlay is shown when a scan exceeds the delay and
// that external overlay interruption invalidates the paste.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_SpinnerInterruptedInvalidatesPaste) {
  SetMockClipboardRequestHandlerWithDelayForTesting(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 2);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  ASSERT_EQ(queue->size(), 0UL);

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 1.5);
  ASSERT_EQ(queue->size(), 1UL);
  EXPECT_TRUE(
      queue->front_request()->GetConfig<SpinningOverlayRequestConfig>());

  queue->CancelAllRequests();
  EXPECT_EQ(queue->size(), 0UL);

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay);
  EXPECT_FALSE(future.Get());
  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kSpinningOverlayInterrupted, 1);
}

// Tests that dismissing the paste spinner when the scan completes only
// cancels the spinner and preserves unrelated overlays queued behind it.
TEST_F(
    PasteContentAnalysisControllerTest,
    PasteIfAllowedByContentAnalysis_DismissingSpinnerPreservesOtherQueuedOverlays) {
  SetMockClipboardRequestHandlerWithDelayForTesting(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 2);

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state_.get(), OverlayModality::kWebContentArea);
  ASSERT_EQ(queue->size(), 0UL);

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 1.5);
  ASSERT_EQ(queue->size(), 1UL);

  GURL url(kTestUrl);
  std::unique_ptr<OverlayRequest> alert_request =
      OverlayRequest::CreateWithConfig<JavaScriptAlertDialogRequest>(
          web_state_.get(), url, url::Origin::Create(url), @"alert");
  OverlayRequest* alert_request_ptr = alert_request.get();
  queue->AddRequest(std::move(alert_request));
  ASSERT_EQ(queue->size(), 2UL);

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay);
  EXPECT_TRUE(future.Get());
  EXPECT_EQ(queue->size(), 1UL);
  EXPECT_EQ(queue->front_request(), alert_request_ptr);
  histogram_tester_.ExpectBucketCount(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kSpinningOverlayInterrupted, 0);
}

// Tests that when another overlay cancels the paste spinner overlay and
// queues itself while the spinner is dismissing, `OnPasteSpinnerRemoved()`
// invalidates the paste without canceling the interrupting overlay.
TEST_F(
    PasteContentAnalysisControllerTest,
    PasteIfAllowedByContentAnalysis_InterruptingOverlayNotCanceledBySpinnerDismissal) {
  // Attach an `OverlayPresenter` with a `FakeOverlayPresentationContext` so the
  // spinner request stays alive until its dismissal completes, matching real
  // overlay interruption timing.
  TestBrowser browser(profile_.get());
  web::WebState* raw_web_state = web_state_.get();
  browser.GetWebStateList()->InsertWebState(
      std::move(web_state_),
      WebStateList::InsertionParams::Automatic().Activate());
  // Detach `controller_` before `browser` destroys `raw_web_state`, even on
  // early assertion failure.
  base::ScopedClosureRunner detach_controller(
      base::BindOnce(&PasteContentAnalysisController::OnWebStateDestroyed,
                     base::Unretained(&controller_.value())));
  FakeOverlayPresentationContext presentation_context;
  OverlayPresenter* presenter =
      OverlayPresenter::FromBrowser(&browser, OverlayModality::kWebContentArea);
  presenter->SetPresentationContext(&presentation_context);
  // Reset the presentation context before `presenter` is destroyed (even on
  // early assertion failure) to satisfy `~OverlayPresenterImpl()`'s DCHECK.
  base::ScopedClosureRunner reset_presentation_context(
      base::BindOnce(&OverlayPresenter::SetPresentationContext,
                     base::Unretained(presenter), nullptr));

  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      raw_web_state, OverlayModality::kWebContentArea);
  ASSERT_EQ(queue->size(), 0UL);

  SetMockClipboardRequestHandlerWithDelayForTesting(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 2);

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay * 1.5);
  ASSERT_EQ(queue->size(), 1UL);
  OverlayRequest* spinner_request = queue->front_request();
  EXPECT_EQ(presentation_context.GetPresentationState(spinner_request),
            FakeOverlayPresentationContext::PresentationState::kPresented);

  // Hold dismissal callbacks so the interrupting overlay is queued before the
  // spinner's UI finishes dismissing.
  presentation_context.SetDismissalCallbacksEnabled(false);
  queue->CancelAllRequests();
  GURL url(kTestUrl);
  std::unique_ptr<OverlayRequest> interrupting_request =
      OverlayRequest::CreateWithConfig<JavaScriptAlertDialogRequest>(
          raw_web_state, url, url::Origin::Create(url), @"alert");
  OverlayRequest* interrupting_request_ptr = interrupting_request.get();
  queue->AddRequest(std::move(interrupting_request));

  presentation_context.SetDismissalCallbacksEnabled(true);

  EXPECT_EQ(queue->size(), 1UL);
  EXPECT_EQ(queue->front_request(), interrupting_request_ptr);
  EXPECT_EQ(presentation_context.GetPresentationState(interrupting_request_ptr),
            FakeOverlayPresentationContext::PresentationState::kPresented);

  task_environment_.FastForwardBy(
      PasteContentAnalysisController::kSpinnerOverlayDelay);
  EXPECT_FALSE(future.Get());
  EXPECT_EQ(queue->size(), 1UL);
  EXPECT_EQ(queue->front_request(), interrupting_request_ptr);
  histogram_tester_.ExpectUniqueSample(
      kIOSPasteProtectionScanTriggeredPasteInvalidatedHistogram,
      EnterprisePasteProtectionInvalidatedType::kSpinningOverlayInterrupted, 1);
}

// Tests that non-blocking audit-only scans allow immediately before the
// pasteboard read completes and then run the background scan regardless of the
// verdict.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_AuditOnly_AllowsImmediatelyAndRunsScan) {
  SetUpAuditOnlyScanning();
  defer_pasteboard_read_ = true;

  base::test::TestFuture<bool> content_analysis_task;
  SetMockClipboardRequestHandlerWithClosureForTesting(
      TriggeredRule::BLOCK,
      base::BindRepeating(content_analysis_task.GetRepeatingCallback(), true));

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  ASSERT_TRUE(future.IsReady());
  EXPECT_TRUE(future.Get());
  EXPECT_FALSE(content_analysis_task.IsReady());

  CompletePasteboardRead();
  EXPECT_TRUE(content_analysis_task.Get());
}

// Tests that non-blocking audit-only scans allow immediately and skip
// scanning when pasteboard content exceeds the size limit (`std::nullopt`).
TEST_F(
    PasteContentAnalysisControllerTest,
    PasteIfAllowedByContentAnalysis_AuditOnly_OversizedAllowsWithoutScanning) {
  SetUpAuditOnlyScanning();
  pasteboard_info_ = std::nullopt;

  base::test::TestFuture<bool> content_analysis_task;
  SetMockClipboardRequestHandlerWithClosureForTesting(
      TriggeredRule::BLOCK,
      base::BindRepeating(content_analysis_task.GetRepeatingCallback(), true));

  base::test::TestFuture<bool> future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), future.GetCallback());

  EXPECT_TRUE(future.Get());
  EXPECT_FALSE(content_analysis_task.IsReady());
}

// Tests that non-blocking audit-only scans allow immediately until
// `kMaxAuditPasteEvents` is reached, at which point further pastes are
// blocked.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_AuditOnly_BlocksWhenLimitReached) {
  SetUpAuditOnlyScanning();

  SetMockClipboardRequestHandlerWithClosureAndNoResultForTesting(
      TriggeredRule::BLOCK, base::DoNothing());

  for (size_t i = 0; i < PasteContentAnalysisController::kMaxAuditPasteEvents;
       ++i) {
    base::test::TestFuture<bool> allowed_future;
    controller_->PasteIfAllowedByContentAnalysis(
        GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
        ContentMetaData::CopiedTextSource(), allowed_future.GetCallback());
    EXPECT_TRUE(allowed_future.Get());
  }

  base::test::TestFuture<bool> blocked_future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), blocked_future.GetCallback());
  EXPECT_FALSE(blocked_future.Get());
}

// Tests that completed non-blocking audit-only scans free their slots in
// `audit_paste_events_` once the cleanup task runs, so subsequent pastes
// continue to be allowed after `kMaxAuditPasteEvents` completed scans.
TEST_F(
    PasteContentAnalysisControllerTest,
    PasteIfAllowedByContentAnalysis_AuditOnly_AllowsPasteAfterCompletedScans) {
  SetUpAuditOnlyScanning();

  ClipboardRequestHandler::SetFactoryForTesting(
      base::BindRepeating(&CreateTestClipboardRequestHandlerIOS,
                          TriggeredRule::ACTION_UNSPECIFIED));

  for (size_t i = 0; i < PasteContentAnalysisController::kMaxAuditPasteEvents;
       ++i) {
    base::test::TestFuture<bool> allowed_future;
    controller_->PasteIfAllowedByContentAnalysis(
        GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
        ContentMetaData::CopiedTextSource(), allowed_future.GetCallback());
    EXPECT_TRUE(allowed_future.Get());
  }

  // Before the posted cleanup tasks run, all `kMaxAuditPasteEvents` slots are
  // still occupied and the next paste is blocked.
  base::test::TestFuture<bool> blocked_future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), blocked_future.GetCallback());
  EXPECT_FALSE(blocked_future.Get());

  // Flush the FIFO cleanup tasks posted to the current sequence.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();

  base::test::TestFuture<bool> next_future;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(), next_future.GetCallback());
  EXPECT_TRUE(next_future.Get());
}

// Tests that destroying the controller synchronously inside a non-blocking
// audit-only paste callback does not cause a use-after-free.
TEST_F(PasteContentAnalysisControllerTest,
       PasteIfAllowedByContentAnalysis_AuditOnlyCallbackDestroysController) {
  SetUpAuditOnlyScanning();
  defer_pasteboard_read_ = true;

  std::optional<bool> allowed_result;
  controller_->PasteIfAllowedByContentAnalysis(
      GURL(kTestUrl), /*source_profile=*/nullptr, profile_.get(),
      ContentMetaData::CopiedTextSource(),
      base::BindLambdaForTesting([&](bool allowed) {
        allowed_result = allowed;
        controller_.reset();
      }));

  ASSERT_TRUE(allowed_result.has_value());
  EXPECT_TRUE(*allowed_result);
  EXPECT_FALSE(controller_.has_value());

  // Completing the deferred read after controller destruction must be a no-op.
  CompletePasteboardRead();
}

}  // namespace enterprise_connectors
