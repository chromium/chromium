// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webid/ui_feedback_tracker.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/webid/proto/fedcm_clickthrough_rate_metadata.pb.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/optimization_guide/core/hints/mock_optimization_guide_decider.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/segmentation_platform/public/constants.h"
#include "components/segmentation_platform/public/features.h"
#include "components/segmentation_platform/public/result.h"
#include "components/segmentation_platform/public/testing/mock_segmentation_platform_service.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom-shared.h"
#include "url/gurl.h"

namespace webid {
namespace {

using ::testing::_;
using ::testing::An;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::Optional;
using ::testing::Pair;
using ::testing::StrictMock;

using DismissReason = UiFeedbackTracker::DismissReason;
using LoginState = content::IdentityRequestAccount::LoginState;
using PassiveDialogVolume = UiFeedbackTracker::PassiveDialogVolume;
using UserAction = UiFeedbackTracker::UserAction;

constexpr char kRpUrl[] = "https://rp.example.com/login";
constexpr float kPerPageLoadCtr = 0.1f;
constexpr float kPerClientCtr = 0.2f;
constexpr float kPerImpressionCtr = 0.3f;
constexpr float kLikelyToSignin = 0.4f;
constexpr float kLikelyInsufficientData = 0.5f;

std::vector<scoped_refptr<content::IdentityRequestAccount>> CreateAccounts(
    size_t count,
    std::optional<LoginState> idp_claimed_login_state = LoginState::kSignIn,
    LoginState browser_trusted_login_state = LoginState::kSignUp) {
  std::vector<scoped_refptr<content::IdentityRequestAccount>> accounts;
  accounts.reserve(count);
  for (size_t i = 1; i <= count; ++i) {
    accounts.push_back(base::MakeRefCounted<content::IdentityRequestAccount>(
        /*id=*/base::StrCat({"account_", base::NumberToString(i)}),
        /*display_identifier=*/"", /*display_name=*/"", /*email=*/"", "", "",
        /*picture=*/GURL(), /*phone=*/"", /*username=*/"",
        /*potentially_approved_origin_hashes=*/std::vector<std::string>(),
        /*login_hints=*/std::vector<std::string>(),
        /*domain_hints=*/std::vector<std::string>(),
        /*labels=*/std::vector<std::string>(), idp_claimed_login_state,
        browser_trusted_login_state));
  }
  return accounts;
}

class UiFeedbackTrackerTest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL(kRpUrl));
  }

  MockHatsService* SetUpMockHatsService() {
    return static_cast<MockHatsService*>(
        HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
            profile(), base::BindRepeating(&BuildMockHatsService)));
  }

  segmentation_platform::MockSegmentationPlatformService*
  CreateMockSegmentationService(segmentation_platform::PredictionStatus status,
                                std::vector<std::string> ordered_labels,
                                base::RunLoop& run_loop,
                                bool delay_callback = false) {
    segmentation_service_ = std::make_unique<
        segmentation_platform::MockSegmentationPlatformService>();
    ON_CALL(*segmentation_service_, GetClassificationResult)
        .WillByDefault(
            [this, status, ordered_labels = std::move(ordered_labels),
             &run_loop, delay_callback](
                auto, auto,
                scoped_refptr<segmentation_platform::InputContext>
                    input_context,
                segmentation_platform::ClassificationResultCallback callback) {
              captured_input_context_ = std::move(input_context);
              segmentation_platform::ClassificationResult result(status);
              result.request_id = segmentation_platform::TrainingRequestId(42);
              result.ordered_labels = ordered_labels;
              if (delay_callback) {
                delayed_segmentation_callback_ =
                    base::BindOnce(std::move(callback), std::move(result))
                        .Then(run_loop.QuitClosure());
                return;
              }
              base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
                  FROM_HERE,
                  base::BindOnce(std::move(callback), std::move(result))
                      .Then(run_loop.QuitClosure()));
            });
    return segmentation_service_.get();
  }

  std::unique_ptr<UiFeedbackTracker> CreateTrackerWithSegmentationResult(
      segmentation_platform::PredictionStatus status =
          segmentation_platform::PredictionStatus::kSucceeded,
      std::vector<std::string> ordered_labels = {"FedCmUserLoud"}) {
    base::RunLoop run_loop;
    auto tracker = std::make_unique<UiFeedbackTracker>(
        web_contents(),
        CreateMockSegmentationService(status, std::move(ordered_labels),
                                      run_loop),
        /*decider=*/nullptr);
    run_loop.Run();
    return tracker;
  }

  void ExpectCollectTrainingData(UserAction expected_action) {
    EXPECT_CALL(
        *segmentation_service_,
        CollectTrainingData(
            segmentation_platform::proto::SegmentId::
                OPTIMIZATION_TARGET_SEGMENTATION_FEDCM_USER,
            segmentation_platform::TrainingRequestId(42),
            web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId(),
            Field(&segmentation_platform::TrainingLabels::output_metric,
                  Optional(Pair("Blink.FedCm.SegmentationPlatform.UserAction",
                                static_cast<base::HistogramBase::Sample32>(
                                    expected_action)))),
            _))
        .Times(1);
  }

  optimization_guide::MockOptimizationGuideDecider*
  CreateMockOptimizationGuideDecider() {
    optimization_guide_decider_ =
        std::make_unique<optimization_guide::MockOptimizationGuideDecider>();
    EXPECT_CALL(*optimization_guide_decider_,
                RegisterOptimizationTypes(ElementsAre(
                    optimization_guide::proto::FEDCM_CLICKTHROUGH_RATE)));
    ON_CALL(
        *optimization_guide_decider_,
        CanApplyOptimization(_,
                             optimization_guide::proto::OptimizationType::
                                 FEDCM_CLICKTHROUGH_RATE,
                             An<optimization_guide::OptimizationMetadata*>()))
        .WillByDefault([](const GURL&,
                          optimization_guide::proto::OptimizationType,
                          optimization_guide::OptimizationMetadata* metadata) {
          *metadata = {};
          FedCmClickthroughRateMetadata fedcm_metadata;
          fedcm_metadata.set_per_page_load_clickthrough_rate(kPerPageLoadCtr);
          fedcm_metadata.set_per_client_clickthrough_rate(kPerClientCtr);
          fedcm_metadata.set_per_impression_clickthrough_rate(
              kPerImpressionCtr);
          fedcm_metadata.set_likely_to_signin(kLikelyToSignin);
          fedcm_metadata.set_likely_insufficient_data(kLikelyInsufficientData);
          metadata->set_any_metadata(
              optimization_guide::AnyWrapProto(fedcm_metadata));
          return optimization_guide::OptimizationGuideDecision::kTrue;
        });
    return optimization_guide_decider_.get();
  }

 protected:
  base::HistogramTester histogram_tester_;
  std::unique_ptr<segmentation_platform::MockSegmentationPlatformService>
      segmentation_service_;
  std::unique_ptr<optimization_guide::MockOptimizationGuideDecider>
      optimization_guide_decider_;
  scoped_refptr<segmentation_platform::InputContext> captured_input_context_;
  base::OnceClosure delayed_segmentation_callback_;
};

TEST_F(UiFeedbackTrackerTest, DefaultsToDefaultVolumeWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);

  segmentation_platform::MockSegmentationPlatformService segmentation_service;
  EXPECT_CALL(segmentation_service, GetClassificationResult).Times(0);

  UiFeedbackTracker tracker(web_contents(), &segmentation_service,
                            /*decider=*/nullptr);
  EXPECT_EQ(tracker.GetPassiveDialogVolume(), PassiveDialogVolume::kDefault);

  StrictMock<
      base::MockCallback<UiFeedbackTracker::GetPassiveDialogVolumeCallback>>
      cb;
  EXPECT_CALL(cb, Run(PassiveDialogVolume::kDefault));
  tracker.GetPassiveDialogVolume(cb.Get());
}

TEST_F(UiFeedbackTrackerTest, DefaultsToDefaultVolumeInOffTheRecordProfile) {
  base::test::ScopedFeatureList feature_list(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);

  Profile* otr_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  std::unique_ptr<content::WebContents> otr_web_contents =
      content::WebContentsTester::CreateTestWebContents(otr_profile, nullptr);

  segmentation_platform::MockSegmentationPlatformService segmentation_service;
  EXPECT_CALL(segmentation_service, GetClassificationResult).Times(0);

  UiFeedbackTracker tracker(otr_web_contents.get(), &segmentation_service,
                            /*decider=*/nullptr);
  EXPECT_EQ(tracker.GetPassiveDialogVolume(), PassiveDialogVolume::kDefault);

  StrictMock<
      base::MockCallback<UiFeedbackTracker::GetPassiveDialogVolumeCallback>>
      cb;
  EXPECT_CALL(cb, Run(PassiveDialogVolume::kDefault));
  tracker.GetPassiveDialogVolume(cb.Get());
}

TEST_F(UiFeedbackTrackerTest, ReturnsAmbientVolumeAndPassesCtrMetadata) {
  base::test::ScopedFeatureList feature_list(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);

  base::RunLoop run_loop;
  UiFeedbackTracker tracker(
      web_contents(),
      CreateMockSegmentationService(
          segmentation_platform::PredictionStatus::kSucceeded,
          {"FedCmUserQuiet"}, run_loop),
      CreateMockOptimizationGuideDecider());

  ASSERT_TRUE(captured_input_context_);
  EXPECT_EQ(segmentation_platform::processing::ProcessedValue(
                web_contents()->GetLastCommittedURL().GetHost()),
            captured_input_context_->GetMetadataArgument(
                segmentation_platform::kFedCmHost));
  EXPECT_EQ(segmentation_platform::processing::ProcessedValue(
                web_contents()->GetLastCommittedURL()),
            captured_input_context_->GetMetadataArgument(
                segmentation_platform::kFedCmUrl));
  EXPECT_EQ(segmentation_platform::processing::ProcessedValue(kPerPageLoadCtr),
            captured_input_context_->GetMetadataArgument(
                segmentation_platform::kFedCmPerPageLoadClickthroughRate));
  EXPECT_EQ(segmentation_platform::processing::ProcessedValue(kPerClientCtr),
            captured_input_context_->GetMetadataArgument(
                segmentation_platform::kFedCmPerClientClickthroughRate));
  EXPECT_EQ(
      segmentation_platform::processing::ProcessedValue(kPerImpressionCtr),
      captured_input_context_->GetMetadataArgument(
          segmentation_platform::kFedCmPerImpressionClickthroughRate));
  EXPECT_EQ(segmentation_platform::processing::ProcessedValue(kLikelyToSignin),
            captured_input_context_->GetMetadataArgument(
                segmentation_platform::kFedCmLikelyToSignin));
  EXPECT_EQ(segmentation_platform::processing::ProcessedValue(
                kLikelyInsufficientData),
            captured_input_context_->GetMetadataArgument(
                segmentation_platform::kFedCmLikelyInsufficientData));

  // While the prediction is in flight, synchronous reads return kDefault and
  // the async callback is queued until completion.
  EXPECT_EQ(tracker.GetPassiveDialogVolume(), PassiveDialogVolume::kDefault);

  StrictMock<
      base::MockCallback<UiFeedbackTracker::GetPassiveDialogVolumeCallback>>
      cb;
  EXPECT_CALL(cb, Run(PassiveDialogVolume::kAmbient));
  tracker.GetPassiveDialogVolume(cb.Get());
  run_loop.Run();

  EXPECT_EQ(tracker.GetPassiveDialogVolume(), PassiveDialogVolume::kAmbient);

  // Subsequent async requests complete immediately with the cached volume.
  StrictMock<
      base::MockCallback<UiFeedbackTracker::GetPassiveDialogVolumeCallback>>
      second_cb;
  EXPECT_CALL(second_cb, Run(PassiveDialogVolume::kAmbient));
  tracker.GetPassiveDialogVolume(second_cb.Get());
}

TEST_F(UiFeedbackTrackerTest, DefaultsToDefaultVolumeOnLoudLabel) {
  base::test::ScopedFeatureList feature_list(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);

  base::RunLoop run_loop;
  UiFeedbackTracker tracker(
      web_contents(),
      CreateMockSegmentationService(
          segmentation_platform::PredictionStatus::kSucceeded,
          {"FedCmUserLoud"}, run_loop),
      /*decider=*/nullptr);

  StrictMock<
      base::MockCallback<UiFeedbackTracker::GetPassiveDialogVolumeCallback>>
      cb;
  EXPECT_CALL(cb, Run(PassiveDialogVolume::kDefault));
  tracker.GetPassiveDialogVolume(cb.Get());
  run_loop.Run();

  EXPECT_EQ(tracker.GetPassiveDialogVolume(), PassiveDialogVolume::kDefault);
}

TEST_F(UiFeedbackTrackerTest, DefaultsToDefaultVolumeOnSegmentationFailure) {
  base::test::ScopedFeatureList feature_list(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);

  base::RunLoop run_loop;
  UiFeedbackTracker tracker(
      web_contents(),
      CreateMockSegmentationService(
          segmentation_platform::PredictionStatus::kFailed, {"FedCmUserQuiet"},
          run_loop),
      /*decider=*/nullptr);

  StrictMock<
      base::MockCallback<UiFeedbackTracker::GetPassiveDialogVolumeCallback>>
      cb;
  EXPECT_CALL(cb, Run(PassiveDialogVolume::kDefault));
  tracker.GetPassiveDialogVolume(cb.Get());
  run_loop.Run();
}

TEST_F(UiFeedbackTrackerTest, DefaultsToDefaultVolumeOnEmptyLabels) {
  base::test::ScopedFeatureList feature_list(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);

  base::RunLoop run_loop;
  UiFeedbackTracker tracker(
      web_contents(),
      CreateMockSegmentationService(
          segmentation_platform::PredictionStatus::kSucceeded, {}, run_loop),
      /*decider=*/nullptr);

  StrictMock<
      base::MockCallback<UiFeedbackTracker::GetPassiveDialogVolumeCallback>>
      cb;
  EXPECT_CALL(cb, Run(PassiveDialogVolume::kDefault));
  tracker.GetPassiveDialogVolume(cb.Get());
  run_loop.Run();
}

TEST_F(UiFeedbackTrackerTest, DestroyedBeforeSegmentationCallbackDoesNotCrash) {
  base::test::ScopedFeatureList feature_list(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);

  base::RunLoop run_loop;
  auto tracker = std::make_unique<UiFeedbackTracker>(
      web_contents(),
      CreateMockSegmentationService(
          segmentation_platform::PredictionStatus::kSucceeded,
          {"FedCmUserQuiet"}, run_loop, /*delay_callback=*/true),
      /*decider=*/nullptr);

  StrictMock<
      base::MockCallback<UiFeedbackTracker::GetPassiveDialogVolumeCallback>>
      cb;
  EXPECT_CALL(cb, Run).Times(0);
  tracker->GetPassiveDialogVolume(cb.Get());

  tracker.reset();
  std::move(delayed_segmentation_callback_).Run();
  run_loop.Run();
}

TEST_F(UiFeedbackTrackerTest, CollectsSuccessTrainingDataOnce) {
  base::test::ScopedFeatureList feature_list(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);

  auto tracker = CreateTrackerWithSegmentationResult();

  ExpectCollectTrainingData(UserAction::kSuccess);
  tracker->OnAccountsShown(CreateAccounts(1),
                           /*account_already_selected=*/false,
                           /*can_show_ui=*/true);
  tracker->OnAccountSelected(LoginState::kSignIn);
  // A subsequent dismissal must not record a second sample.
  tracker->OnDismissed(DismissReason::kCloseButton,
                       /*is_account_selection=*/false);

  histogram_tester_.ExpectUniqueSample(
      "Blink.FedCm.SegmentationPlatform.UserAction", UserAction::kSuccess, 1);
}

TEST_F(UiFeedbackTrackerTest, CollectsClosedTrainingDataOnSwipe) {
  base::test::ScopedFeatureList feature_list(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);

  auto tracker = CreateTrackerWithSegmentationResult();

  ExpectCollectTrainingData(UserAction::kClosed);
  tracker->OnUiInvoked(/*can_show_ui=*/true);
  tracker->OnDismissed(DismissReason::kSwipe, /*is_account_selection=*/false);

  histogram_tester_.ExpectUniqueSample(
      "Blink.FedCm.SegmentationPlatform.UserAction", UserAction::kClosed, 1);
}

TEST_F(UiFeedbackTrackerTest, CollectsIgnoredTrainingDataOnModalDismiss) {
  base::test::ScopedFeatureList feature_list(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);

  auto tracker = CreateTrackerWithSegmentationResult();

  ExpectCollectTrainingData(UserAction::kIgnored);
  tracker->OnModalDialogShown();
  tracker->OnDismissed(DismissReason::kOther, /*is_account_selection=*/false);

  histogram_tester_.ExpectUniqueSample(
      "Blink.FedCm.SegmentationPlatform.UserAction", UserAction::kIgnored, 1);
}

TEST_F(UiFeedbackTrackerTest,
       TapScrimCountsAsClosedInPassiveModeWhenIdpLinksEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {segmentation_platform::features::kSegmentationPlatformFedCmUser,
       features::kFedCmIdpLinks},
      {});
  auto tracker = CreateTrackerWithSegmentationResult();

  ExpectCollectTrainingData(UserAction::kClosed);
  tracker->SetRpMode(blink::mojom::RpMode::kPassive);
  tracker->OnUiInvoked(/*can_show_ui=*/true);
  tracker->OnDismissed(DismissReason::kTapScrim,
                       /*is_account_selection=*/false);

  histogram_tester_.ExpectUniqueSample(
      "Blink.FedCm.SegmentationPlatform.UserAction", UserAction::kClosed, 1);
}

TEST_F(UiFeedbackTrackerTest,
       TapScrimCountsAsIgnoredInPassiveModeWhenIdpLinksDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {segmentation_platform::features::kSegmentationPlatformFedCmUser},
      {features::kFedCmIdpLinks});
  auto tracker = CreateTrackerWithSegmentationResult();

  ExpectCollectTrainingData(UserAction::kIgnored);
  tracker->SetRpMode(blink::mojom::RpMode::kPassive);
  tracker->OnUiInvoked(/*can_show_ui=*/true);
  tracker->OnDismissed(DismissReason::kTapScrim,
                       /*is_account_selection=*/false);

  histogram_tester_.ExpectUniqueSample(
      "Blink.FedCm.SegmentationPlatform.UserAction", UserAction::kIgnored, 1);
}

TEST_F(UiFeedbackTrackerTest, DoesNotCollectTrainingDataWhenUiNotShown) {
  base::test::ScopedFeatureList feature_list(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);

  auto tracker = CreateTrackerWithSegmentationResult();

  EXPECT_CALL(*segmentation_service_, CollectTrainingData(_, _, _, _, _))
      .Times(0);
  // Loading dialog, actor clearing before actionable UI is invoked, and
  // actor-suppressed invocations do not count as shown UI.
  tracker->OnLoadingShown();
  tracker->OnCanShowUiBecameTrue();
  tracker->OnUiInvoked(/*can_show_ui=*/false);
  tracker->OnDismissed(DismissReason::kCloseButton,
                       /*is_account_selection=*/false);

  histogram_tester_.ExpectTotalCount(
      "Blink.FedCm.SegmentationPlatform.UserAction", 0);
}

TEST_F(UiFeedbackTrackerTest, CollectsTrainingDataAfterActorSuppressionClears) {
  base::test::ScopedFeatureList feature_list(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);

  auto tracker = CreateTrackerWithSegmentationResult();

  ExpectCollectTrainingData(UserAction::kClosed);
  tracker->OnUiInvoked(/*can_show_ui=*/false);
  tracker->OnCanShowUiBecameTrue();
  tracker->OnDismissed(DismissReason::kCloseButton,
                       /*is_account_selection=*/false);

  histogram_tester_.ExpectUniqueSample(
      "Blink.FedCm.SegmentationPlatform.UserAction", UserAction::kClosed, 1);
}

TEST_F(UiFeedbackTrackerTest, LaunchesAcceptedHatsSurveyOnceOnSuccess) {
  MockHatsService* mock_hats_service = SetUpMockHatsService();
  UiFeedbackTracker tracker(web_contents(), /*service=*/nullptr,
                            /*decider=*/nullptr);

  tracker.SetRpMode(blink::mojom::RpMode::kActive);
  tracker.OnAccountsShown(CreateAccounts(2), /*account_already_selected=*/false,
                          /*can_show_ui=*/true);
  tracker.OnAccountSelected(LoginState::kSignUp);

  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmAccepted,
          web_contents(), 0, _,
          SurveyStringData{
              {"FedCM UI mode", "active"},
              {"FedCM interaction type", "sign-up"},
              {"Number of accounts shown", "2"},
              {"Origin of the website (eTLD+1)", "example.com"},
          },
          _, _, _, _, _))
      .Times(1);
  tracker.OnFedCmFederatedLogin(/*success=*/true);
  // Transient survey state was cleared, so a second notification does nothing.
  tracker.OnFedCmFederatedLogin(/*success=*/true);
}

TEST_F(UiFeedbackTrackerTest,
       PreservesSelectedLoginStateWhenSelectedSynchronouslyDuringShow) {
  MockHatsService* mock_hats_service = SetUpMockHatsService();
  UiFeedbackTracker tracker(web_contents(), /*service=*/nullptr,
                            /*decider=*/nullptr);

  // Simulates OnAccountSelected running synchronously before OnAccountsShown.
  tracker.SetRpMode(blink::mojom::RpMode::kPassive);
  tracker.OnAccountSelected(LoginState::kSignUp);
  tracker.OnAccountsShown(CreateAccounts(3, LoginState::kSignIn),
                          /*account_already_selected=*/true,
                          /*can_show_ui=*/true);

  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmAccepted,
          web_contents(), 0, _,
          SurveyStringData{
              {"FedCM UI mode", "passive"},
              {"FedCM interaction type", "sign-up"},
              {"Number of accounts shown", "3"},
              {"Origin of the website (eTLD+1)", "example.com"},
          },
          _, _, _, _, _));
  tracker.OnFedCmFederatedLogin(/*success=*/true);
}

TEST_F(UiFeedbackTrackerTest, LaunchesAutoReauthnHatsSurveyForActiveLoading) {
  MockHatsService* mock_hats_service = SetUpMockHatsService();
  UiFeedbackTracker tracker(web_contents(), /*service=*/nullptr,
                            /*decider=*/nullptr);

  tracker.SetRpMode(blink::mojom::RpMode::kActive);
  tracker.OnLoadingShown();
  tracker.OnVerifyingDialogStarted(/*is_auto_reauthn=*/true);

  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmAutoReauthn,
          web_contents(), 0, _,
          SurveyStringData{
              {"FedCM UI mode", "active"},
              {"FedCM interaction type", "sign-in"},
              {"Number of accounts shown", "1"},
              {"Origin of the website (eTLD+1)", "example.com"},
          },
          _, _, _, _, _));
  tracker.OnFedCmFederatedLogin(/*success=*/true);
}

TEST_F(UiFeedbackTrackerTest, DoesNotLaunchAutoReauthnSurveyOnFailure) {
  MockHatsService* mock_hats_service = SetUpMockHatsService();
  UiFeedbackTracker tracker(web_contents(), /*service=*/nullptr,
                            /*decider=*/nullptr);

  tracker.OnVerifyingDialogStarted(/*is_auto_reauthn=*/true);
  tracker.OnUiInvoked(/*can_show_ui=*/true);

  EXPECT_CALL(*mock_hats_service, LaunchDelayedSurveyForWebContents).Times(0);
  tracker.OnFedCmFederatedLogin(/*success=*/false);
}

TEST_F(UiFeedbackTrackerTest, LaunchesDismissedSurveyWithAccountCountCap) {
  MockHatsService* mock_hats_service = SetUpMockHatsService();
  UiFeedbackTracker tracker(web_contents(), /*service=*/nullptr,
                            /*decider=*/nullptr);

  tracker.SetRpMode(blink::mojom::RpMode::kPassive);
  tracker.OnAccountsShown(CreateAccounts(6, std::nullopt, LoginState::kSignUp),
                          /*account_already_selected=*/false,
                          /*can_show_ui=*/true);

  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmDismissed,
          web_contents(), 0, _,
          SurveyStringData{
              {"FedCM UI mode", "passive"},
              {"FedCM interaction type", "sign-up"},
              {"Number of accounts shown", "5+"},
              {"Origin of the website (eTLD+1)", "example.com"},
          },
          _, _, _, _, _));
  tracker.OnDismissed(DismissReason::kCloseButton,
                      /*is_account_selection=*/true);
}

TEST_F(UiFeedbackTrackerTest, DoesNotLaunchDismissedSurveyForNonAccountDialog) {
  MockHatsService* mock_hats_service = SetUpMockHatsService();
  UiFeedbackTracker tracker(web_contents(), /*service=*/nullptr,
                            /*decider=*/nullptr);

  tracker.OnAccountsShown(CreateAccounts(1), /*account_already_selected=*/false,
                          /*can_show_ui=*/true);

  EXPECT_CALL(*mock_hats_service, LaunchDelayedSurveyForWebContents).Times(0);
  tracker.OnDismissed(DismissReason::kCloseButton,
                      /*is_account_selection=*/false);
}

}  // namespace
}  // namespace webid
