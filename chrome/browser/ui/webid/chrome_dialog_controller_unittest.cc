// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webid/chrome_dialog_controller.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/containers/to_vector.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webid/account_selection_view.h"
#include "chrome/browser/webid/proto/fedcm_clickthrough_rate_metadata.pb.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/optimization_guide/core/hints/mock_optimization_guide_decider.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/core/optimization_guide_proto_util.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/test/mock_permission_prompt_factory.h"
#include "components/permissions/test/mock_permission_request.h"
#include "components/segmentation_platform/public/constants.h"
#include "components/segmentation_platform/public/features.h"
#include "components/segmentation_platform/public/result.h"
#include "components/segmentation_platform/public/segmentation_platform_service.h"
#include "components/segmentation_platform/public/testing/mock_segmentation_platform_service.h"
#include "content/public/browser/webid/dialog_controller.h"
#include "content/public/browser/webid/federated_embedder_login_request.h"
#include "content/public/browser/webid/identity_credential_source.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace webid {

using testing::_;
using testing::AllOf;
using testing::An;
using testing::DoAll;
using testing::ElementsAre;
using testing::Field;
using testing::NiceMock;
using testing::Optional;
using testing::Return;
using testing::SaveArg;
using testing::UnorderedElementsAreArray;

namespace {

class MockDialogControllerDelegate
    : public content::webid::DialogController::Delegate {
 public:
  MOCK_METHOD(void, OnAccountsDisplayed, (), (override));
  MOCK_METHOD(void,
              OnAccountSelected,
              (const GURL& idp_config_url,
               const std::string& account_id,
               bool is_sign_in),
              (override));
  MOCK_METHOD(void,
              OnLoginToIdP,
              (const GURL& idp_config_url,
               const GURL& login_url,
               bool can_append_hints),
              (override));
  MOCK_METHOD(void, OnErrorAcknowledged, (bool more_details), (override));
  MOCK_METHOD(void,
              OnDismissed,
              (content::webid::DialogController::DismissReason dismiss_reason),
              (override));
  MOCK_METHOD(void, OnPopupOpened, (content::WebContents * popup), (override));
  MOCK_METHOD(void,
              OnNativeAppResult,
              (content::webid::DialogController::NativeAppResult result),
              (override));
};

const std::vector<content::IdentityRequestDialogDisclosureField>
    kDefaultPermissions = {
        content::IdentityRequestDialogDisclosureField::kName,
        content::IdentityRequestDialogDisclosureField::kEmail,
        content::IdentityRequestDialogDisclosureField::kPicture};

}  // namespace

constexpr char kAccountId[] = "account_id1";
constexpr char16_t kTopFrameEtldPlusOne[] = u"top-frame-example.com";
constexpr char kIdpEtldPlusOne[] = "idp-example.com";
constexpr float kPerPageLoadClickthroughRate = 0.1;
constexpr float kPerClientClickthroughRate = 0.2;
constexpr float kPerImpressionClickthroughRate = 0.3;
constexpr float kLikelyToSignin = 0.4;
constexpr float kLikelyInsufficientData = 0.5;

// Mock version of AccountSelectionView for injection during tests.
class MockAccountSelectionView : public AccountSelectionView {
 public:
  MockAccountSelectionView() : AccountSelectionView(/*delegate=*/nullptr) {}
  ~MockAccountSelectionView() override = default;

  MockAccountSelectionView(const MockAccountSelectionView&) = delete;
  MockAccountSelectionView& operator=(const MockAccountSelectionView&) = delete;

  MOCK_METHOD(void, OnPageActionClicked, (), (override));

  MOCK_METHOD(
      bool,
      Show,
      (const content::RelyingPartyData& rp_data,
       const std::vector<IdentityProviderDataPtr>& identity_provider_data,
       const std::vector<IdentityRequestAccountPtr>& accounts,
       blink::mojom::RpMode rp_mode,
       const std::vector<IdentityRequestAccountPtr>& new_accounts),
      (override));

  MOCK_METHOD(bool,
              ShowFailureDialog,
              (const content::RelyingPartyData& rp_data,
               const std::string& idp_for_display,
               blink::mojom::RpContext rp_context,
               blink::mojom::RpMode rp_mode,
               const content::IdentityProviderMetadata& idp_metadata),
              (override));

  MOCK_METHOD(bool,
              ShowErrorDialog,
              (const content::RelyingPartyData& rp_data,
               const std::string& idp_for_display,
               blink::mojom::RpContext rp_context,
               blink::mojom::RpMode rp_mode,
               const content::IdentityProviderMetadata& idp_metadata,
               const std::optional<TokenError>& error),
              (override));

  MOCK_METHOD(bool,
              ShowLoadingDialog,
              (const content::RelyingPartyData& rp_data,
               const std::string& idp_for_display,
               blink::mojom::RpContext rp_context,
               blink::mojom::RpMode rp_mode),
              (override));

  MOCK_METHOD(bool,
              ShowVerifyingDialog,
              (const content::RelyingPartyData&,
               const IdentityProviderDataPtr&,
               const IdentityRequestAccountPtr&,
               Account::SignInMode sign_in_mode,
               blink::mojom::RpMode),
              (override));

  MOCK_METHOD(bool,
              ShowNativeAppUi,
              (const content::NativeAppRequestOptions&),
              (override));

  MOCK_METHOD(std::string, GetTitle, (), (const, override));

  MOCK_METHOD(std::optional<std::string>, GetSubtitle, (), (const, override));

  MOCK_METHOD(bool, IsAmbientBubbleUsed, (), (const, override));

  MOCK_METHOD(void, ShowUrl, (LinkType type, const GURL& url), (override));

  MOCK_METHOD(content::WebContents*,
              ShowModalDialog,
              (const GURL& url,
               blink::mojom::RpMode rp_mode,
               content::webid::DialogController::ShownModalAsyncCallback
                   on_shown_async),
              (override));

  MOCK_METHOD(void, CloseModalDialog, (), (override));

  MOCK_METHOD(content::WebContents*, GetRpWebContents, (), (override));

  MOCK_METHOD(void, SetCanShowUi, (bool), (override));
};

class ChromeDialogControllerTest : public ChromeRenderViewHostTestHarness {
 public:
  ChromeDialogControllerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  ~ChromeDialogControllerTest() override = default;
  ChromeDialogControllerTest(ChromeDialogControllerTest&) = delete;
  ChromeDialogControllerTest& operator=(ChromeDialogControllerTest&) = delete;

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    SetContents(CreateTestWebContents());
    NavigateAndCommit(GURL(permissions::MockPermissionRequest::kDefaultOrigin));
    permissions::PermissionRequestManager::CreateForWebContents(web_contents());
    histogram_tester_ = std::make_unique<base::HistogramTester>();
  }

  void TearDown() override { ChromeRenderViewHostTestHarness::TearDown(); }

  void WaitForBubbleToBeShown(permissions::PermissionRequestManager* manager) {
    manager->DocumentOnLoadCompletedInPrimaryMainFrame();
    task_environment()->RunUntilIdle();
  }

  void Accept(permissions::PermissionRequestManager* manager) {
    manager->Accept(/*prompt_options=*/std::monostate());
    task_environment()->RunUntilIdle();
  }

  void Deny(permissions::PermissionRequestManager* manager) {
    manager->Deny(/*prompt_options=*/std::monostate());
    task_environment()->RunUntilIdle();
  }

  void Dismiss(permissions::PermissionRequestManager* manager) {
    manager->Dismiss(/*prompt_options=*/std::monostate());
    task_environment()->RunUntilIdle();
  }

  std::vector<IdentityRequestAccountPtr> CreateAccounts(size_t count) {
    std::vector<IdentityRequestAccountPtr> accounts;
    accounts.reserve(count);
    for (size_t i = 1; i <= count; ++i) {
      accounts.push_back(base::MakeRefCounted<Account>(
          /*id=*/base::StrCat({"account_id", base::NumberToString(i)}),
          /*display_identifier=*/"", /*display_name=*/"", /*email=*/"", "", "",
          /*picture=*/GURL(), /*phone=*/"",
          /*username=*/"",
          /*potentially_approved_origin_hashes=*/std::vector<std::string>(),
          /*login_hints=*/std::vector<std::string>(),
          /*domain_hints=*/std::vector<std::string>(),
          /*labels=*/std::vector<std::string>(),
          /*idp_claimed_login_state=*/
          content::IdentityRequestAccount::LoginState::kSignIn,
          /*browser_trusted_login_state=*/
          content::IdentityRequestAccount::LoginState::kSignUp));
    }
    return accounts;
  }

  std::vector<IdentityRequestAccountPtr> CreateAccount() {
    return CreateAccounts(1);
  }

  IdentityProviderDataPtr CreateIdentityProviderData(
      std::vector<IdentityRequestAccountPtr>& accounts) {
    IdentityProviderDataPtr idp_data =
        base::MakeRefCounted<content::IdentityProviderData>(
            kIdpEtldPlusOne, content::IdentityProviderMetadata(),
            content::ClientMetadata(GURL(), GURL(), GURL(), gfx::Image()),
            blink::mojom::RpContext::kSignIn, /*format=*/std::nullopt,
            kDefaultPermissions,
            /*has_login_status_mismatch=*/false);
    for (auto& account : accounts) {
      account->identity_provider = idp_data;
    }
    return idp_data;
  }

  IdentityProviderDataPtr CreateIdentityProviderData() {
    std::vector<IdentityRequestAccountPtr> empty_accounts;
    return CreateIdentityProviderData(empty_accounts);
  }

  content::webid::IdpPopup CreateIdpPopup(
      std::string_view url = "https://idp.example/login",
      content::webid::IdpPopup::Type type =
          content::webid::IdpPopup::Type::kIdpLogin) {
    return content::webid::IdpPopup(
        type, GURL("https://idp.example/fedcm.json"), GURL(url));
  }

  void ShowAccountsDialog(ChromeDialogController* controller,
                          blink::mojom::RpMode rp_mode,
                          std::vector<IdentityRequestAccountPtr> accounts) {
    accounts_ = std::move(accounts);
    IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts_);
    controller->ShowAccounts(
        content::RelyingPartyData(kTopFrameEtldPlusOne,
                                  /*iframe_for_display=*/u""),
        {idp_data}, accounts_, /*filtered_accounts=*/{}, rp_mode,
        /*is_autofill_disclosure=*/false);
  }

  void ShowAccountsDialog(ChromeDialogController* controller,
                          blink::mojom::RpMode rp_mode) {
    ShowAccountsDialog(controller, rp_mode, CreateAccount());
  }

  segmentation_platform::MockSegmentationPlatformService*
  CreateMockSegmentationPlatformService(const std::string& result_label,
                                        base::RunLoop& run_loop,
                                        bool delay_callback = false) {
    segmentation_platform_service_ = std::make_unique<
        segmentation_platform::MockSegmentationPlatformService>();
    ON_CALL(*segmentation_platform_service_,
            GetClassificationResult(_, _, _, _))
        .WillByDefault([&run_loop, result_label, delay_callback, this](
                           auto, auto,
                           scoped_refptr<segmentation_platform::InputContext>
                               input_context,
                           segmentation_platform::ClassificationResultCallback
                               callback) {
          segmentation_platform::ClassificationResult result(
              segmentation_platform::PredictionStatus::kSucceeded);
          result.request_id = segmentation_platform::TrainingRequestId(1);
          result.ordered_labels = {result_label};
          if (this->optimization_guide_decider_) {
            ASSERT_EQ(segmentation_platform::processing::ProcessedValue(
                          web_contents()->GetLastCommittedURL().GetHost()),
                      input_context->GetMetadataArgument(
                          segmentation_platform::kFedCmHost));
            ASSERT_EQ(segmentation_platform::processing::ProcessedValue(
                          web_contents()->GetLastCommittedURL()),
                      input_context->GetMetadataArgument(
                          segmentation_platform::kFedCmUrl));
            ASSERT_EQ(
                segmentation_platform::processing::ProcessedValue(
                    kPerPageLoadClickthroughRate),
                input_context->GetMetadataArgument(
                    segmentation_platform::kFedCmPerPageLoadClickthroughRate));
            ASSERT_EQ(
                segmentation_platform::processing::ProcessedValue(
                    kPerClientClickthroughRate),
                input_context->GetMetadataArgument(
                    segmentation_platform::kFedCmPerClientClickthroughRate));
            ASSERT_EQ(segmentation_platform::processing::ProcessedValue(
                          kPerImpressionClickthroughRate),
                      input_context->GetMetadataArgument(
                          segmentation_platform::
                              kFedCmPerImpressionClickthroughRate));
            ASSERT_EQ(segmentation_platform::processing::ProcessedValue(
                          kLikelyToSignin),
                      input_context->GetMetadataArgument(
                          segmentation_platform::kFedCmLikelyToSignin));
            ASSERT_EQ(segmentation_platform::processing::ProcessedValue(
                          kLikelyInsufficientData),
                      input_context->GetMetadataArgument(
                          segmentation_platform::kFedCmLikelyInsufficientData));
          }
          if (delay_callback) {
            segmentation_platform_service_callback_ =
                base::BindOnce(std::move(callback), result)
                    .Then(run_loop.QuitClosure());
            return;
          }
          base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
              FROM_HERE, base::BindOnce(std::move(callback), result)
                             .Then(run_loop.QuitClosure()));
        });
    return segmentation_platform_service_.get();
  }

  optimization_guide::MockOptimizationGuideDecider*
  CreateMockOptimizationGuideDecider() {
    optimization_guide_decider_ =
        std::make_unique<optimization_guide::MockOptimizationGuideDecider>();
    EXPECT_CALL(*optimization_guide_decider_,
                RegisterOptimizationTypes(ElementsAre(
                    optimization_guide::proto::FEDCM_CLICKTHROUGH_RATE)))
        .Times(1);
    ON_CALL(
        *optimization_guide_decider_,
        CanApplyOptimization(_,
                             optimization_guide::proto::OptimizationType::
                                 FEDCM_CLICKTHROUGH_RATE,
                             An<optimization_guide::OptimizationMetadata*>()))
        .WillByDefault(
            [](const GURL& url,
               optimization_guide::proto::OptimizationType optimization_type,
               optimization_guide::OptimizationMetadata* metadata)
                -> optimization_guide::OptimizationGuideDecision {
              *metadata = {};
              webid::FedCmClickthroughRateMetadata fedcm_metadata;
              fedcm_metadata.set_per_page_load_clickthrough_rate(
                  kPerPageLoadClickthroughRate);
              fedcm_metadata.set_per_client_clickthrough_rate(
                  kPerClientClickthroughRate);
              fedcm_metadata.set_per_impression_clickthrough_rate(
                  kPerImpressionClickthroughRate);
              fedcm_metadata.set_likely_to_signin(kLikelyToSignin);
              fedcm_metadata.set_likely_insufficient_data(
                  kLikelyInsufficientData);
              metadata->set_any_metadata(
                  optimization_guide::AnyWrapProto(fedcm_metadata));
              return optimization_guide::OptimizationGuideDecision::kTrue;
            });
    return optimization_guide_decider_.get();
  }

 protected:
  std::vector<IdentityRequestAccountPtr> accounts_;
  std::unique_ptr<base::HistogramTester> histogram_tester_;
  std::unique_ptr<segmentation_platform::MockSegmentationPlatformService>
      segmentation_platform_service_;
  std::unique_ptr<optimization_guide::MockOptimizationGuideDecider>
      optimization_guide_decider_;
  base::OnceClosure segmentation_platform_service_callback_;
};

TEST_F(ChromeDialogControllerTest, Accept) {
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());

  base::MockCallback<base::OnceCallback<void(bool accepted)>> callback;
  EXPECT_CALL(callback, Run(true)).WillOnce(Return());
  controller->RequestIdPRegistrationPermision(
      url::Origin::Create(GURL("https://idp.example")), callback.Get());

  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents());

  auto prompt_factory =
      std::make_unique<permissions::MockPermissionPromptFactory>(manager);

  WaitForBubbleToBeShown(manager);

  EXPECT_TRUE(prompt_factory->is_visible());

  Accept(manager);

  EXPECT_FALSE(prompt_factory->is_visible());
}

TEST_F(ChromeDialogControllerTest, ActorTaskSuppressesUi) {
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* view_ptr = mock_view.get();

  // 1. Simulate an active actor task. This should call SetCanShowUi(false).
  EXPECT_CALL(*view_ptr, SetCanShowUi(false));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  controller->SetActingTaskIdForTesting(actor::TaskId::FromUnsafeValue(1));

  // 2. If there is an active task, ShowLoadingDialog should NOT be called.
  EXPECT_CALL(*view_ptr, ShowLoadingDialog).Times(0);

  EXPECT_TRUE(controller->ShowLoading(
      content::RelyingPartyData(kTopFrameEtldPlusOne, u""), kIdpEtldPlusOne,
      blink::mojom::RpContext::kSignIn, blink::mojom::RpMode::kActive));
}

TEST_F(ChromeDialogControllerTest, IsAmbientBubbleUsedForwardsToView) {
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  // There is no view yet.
  EXPECT_FALSE(controller->IsAmbientBubbleUsed());

  auto mock_view = std::make_unique<MockAccountSelectionView>();
  EXPECT_CALL(*mock_view, IsAmbientBubbleUsed()).WillOnce(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  EXPECT_TRUE(controller->IsAmbientBubbleUsed());
}

TEST_F(ChromeDialogControllerTest, Deny) {
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());

  base::MockCallback<base::OnceCallback<void(bool accepted)>> callback;
  EXPECT_CALL(callback, Run(false)).WillOnce(Return());
  controller->RequestIdPRegistrationPermision(
      url::Origin::Create(GURL("https://idp.example")), callback.Get());

  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents());

  auto prompt_factory =
      std::make_unique<permissions::MockPermissionPromptFactory>(manager);

  WaitForBubbleToBeShown(manager);

  EXPECT_TRUE(prompt_factory->is_visible());

  Deny(manager);

  EXPECT_FALSE(prompt_factory->is_visible());
}

TEST_F(ChromeDialogControllerTest, Dismiss) {
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());

  base::MockCallback<base::OnceCallback<void(bool accepted)>> callback;
  EXPECT_CALL(callback, Run(false)).WillOnce(Return());
  controller->RequestIdPRegistrationPermision(
      url::Origin::Create(GURL("https://idp.example")), callback.Get());

  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents());

  auto prompt_factory =
      std::make_unique<permissions::MockPermissionPromptFactory>(manager);

  WaitForBubbleToBeShown(manager);

  EXPECT_TRUE(prompt_factory->is_visible());

  Dismiss(manager);

  EXPECT_FALSE(prompt_factory->is_visible());
}

// Test that selecting an account in button mode, and then dismissing it should
// notify the delegate of dismissal.
TEST_F(ChromeDialogControllerTest, OnAccountSelectedButtonCallsDismiss) {
  NiceMock<MockDialogControllerDelegate> delegate;
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate);
  controller->SetAccountSelectionViewForTesting(
      std::make_unique<MockAccountSelectionView>());

  std::vector<IdentityRequestAccountPtr> accounts = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts);

  // Delegate should be notified of dismissal once.
  EXPECT_CALL(delegate, OnDismissed).Times(1);

  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kActive);

  // User selects an account, and then dismisses it. The expectation set for
  // OnDismissed should pass.
  controller->OnAccountSelected(GURL(kIdpEtldPlusOne), accounts[0]->id,
                                *accounts[0]->idp_claimed_login_state);
  controller->OnDismiss(ChromeDialogController::DismissReason::kOther);
}

// Test that selecting an account in widget, and then dismissing it should not
// notify the delegate of dismissal.
TEST_F(ChromeDialogControllerTest, OnAccountSelectedWidgetResetsDismiss) {
  NiceMock<MockDialogControllerDelegate> delegate;
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate);
  controller->SetAccountSelectionViewForTesting(
      std::make_unique<MockAccountSelectionView>());

  std::vector<IdentityRequestAccountPtr> accounts = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts);

  // Delegate should not be notified of dismissal.
  EXPECT_CALL(delegate, OnDismissed).Times(0);

  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive);

  // User selects an account, and then dismisses it. The expectation set for
  // OnDismissed should pass.
  controller->OnAccountSelected(GURL(kIdpEtldPlusOne), accounts[0]->id,
                                *accounts[0]->idp_claimed_login_state);
  controller->OnDismiss(ChromeDialogController::DismissReason::kOther);
}

// Crash test for crbug.com/358302105.
TEST_F(ChromeDialogControllerTest, NoTabDoesNotCrash) {
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  std::vector<IdentityRequestAccountPtr> accounts = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts);

  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kActive);
}

// Tests that the controller does not access its members when it gets destroyed
// while showing the accounts dialog, even if `Show()` returns true.
TEST_F(ChromeDialogControllerTest,
       ControllerDestroyedDuringShowAccountsDialog) {
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  ChromeDialogController* controller_ptr = controller.get();
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  accounts_ = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts_);

  // The view reports that the dialog was shown even though the controller was
  // destroyed. The controller should report that the dialog was not shown.
  EXPECT_CALL(*mock_view_ptr, Show).WillOnce([&controller]() {
    controller.reset();
    return true;
  });
  EXPECT_FALSE(controller_ptr->ShowAccounts(
      content::RelyingPartyData(kTopFrameEtldPlusOne,
                                /*iframe_for_display=*/u""),
      {idp_data}, accounts_, /*filtered_accounts=*/{},
      blink::mojom::RpMode::kPassive, /*is_autofill_disclosure=*/false));
  EXPECT_FALSE(controller);
}

TEST_F(ChromeDialogControllerTest, SegmentationPlatformLoudUi) {
  base::test::ScopedFeatureList list;
  list.InitAndEnableFeature(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);
  // Mock the segmentation platform service to return "FedCmUserLoud" as the UI
  // volume recommendation.
  base::RunLoop run_loop;
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(
          web_contents(),
          CreateMockSegmentationPlatformService("FedCmUserLoud", run_loop),
          CreateMockOptimizationGuideDecider());

  base::MockCallback<ChromeDialogController::GetPassiveDialogVolumeCallback>
      callback;
  content::webid::DialogController::PassiveDialogVolume value;
  EXPECT_CALL(callback, Run).WillOnce(SaveArg<0>(&value));

  controller->GetPassiveDialogVolume(callback.Get());

  run_loop.Run();
  EXPECT_EQ(content::webid::DialogController::PassiveDialogVolume::kDefault,
            value);
}

TEST_F(ChromeDialogControllerTest, SegmentationPlatformAmbientUi) {
  base::test::ScopedFeatureList list;
  list.InitAndEnableFeature(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);
  // Mock the segmentation platform service to return "FedCmUserQuiet" as the UI
  // volume recommendation.
  base::RunLoop run_loop;
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(
          web_contents(),
          CreateMockSegmentationPlatformService("FedCmUserQuiet", run_loop),
          CreateMockOptimizationGuideDecider());

  base::MockCallback<ChromeDialogController::GetPassiveDialogVolumeCallback>
      callback;
  content::webid::DialogController::PassiveDialogVolume value;
  EXPECT_CALL(callback, Run).WillOnce(SaveArg<0>(&value));

  controller->GetPassiveDialogVolume(callback.Get());

  run_loop.Run();
  EXPECT_EQ(content::webid::DialogController::PassiveDialogVolume::kAmbient,
            value);
}

TEST_F(ChromeDialogControllerTest, SegmentationPlatformTrainingDataCollection) {
  base::test::ScopedFeatureList list;
  list.InitAndEnableFeature(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);

  auto CheckForSampleAndReset([&](ChromeDialogController::UserAction action) {
    histogram_tester_->ExpectUniqueSample(
        "Blink.FedCm.SegmentationPlatform.UserAction", static_cast<int>(action),
        1);
    histogram_tester_ = std::make_unique<base::HistogramTester>();
  });

  {
    // User proceeds with an account.
    base::RunLoop run_loop;
    std::unique_ptr<ChromeDialogController> controller =
        std::make_unique<ChromeDialogController>(
            web_contents(),
            CreateMockSegmentationPlatformService("FedCmUserLoud", run_loop),
            CreateMockOptimizationGuideDecider());

    auto mock_view = std::make_unique<MockAccountSelectionView>();
    EXPECT_CALL(*mock_view, Show).WillOnce(Return(true));
    controller->SetAccountSelectionViewForTesting(std::move(mock_view));

    EXPECT_CALL(*segmentation_platform_service_,
                CollectTrainingData(_, _, _, _, _))
        .Times(1);

    controller->GetPassiveDialogVolume(base::DoNothing());
    run_loop.Run();
    ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive);

    // User selects an account.
    controller->OnAccountSelected(GURL(kIdpEtldPlusOne), accounts_[0]->id,
                                  *accounts_[0]->idp_claimed_login_state);
  }
  CheckForSampleAndReset(ChromeDialogController::UserAction::kSuccess);

  {
    // User clicks on close button.
    base::RunLoop run_loop;
    std::unique_ptr<ChromeDialogController> controller =
        std::make_unique<ChromeDialogController>(
            web_contents(),
            CreateMockSegmentationPlatformService("FedCmUserLoud", run_loop),
            CreateMockOptimizationGuideDecider());

    auto mock_view = std::make_unique<MockAccountSelectionView>();
    EXPECT_CALL(*mock_view, Show).WillOnce(Return(true));
    controller->SetAccountSelectionViewForTesting(std::move(mock_view));

    EXPECT_CALL(*segmentation_platform_service_,
                CollectTrainingData(_, _, _, _, _))
        .Times(1);

    controller->GetPassiveDialogVolume(base::DoNothing());
    run_loop.Run();
    ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive);

    // User closes the dialog.
    controller->OnDismiss(ChromeDialogController::DismissReason::kCloseButton);
  }
  CheckForSampleAndReset(ChromeDialogController::UserAction::kClosed);

  {
    // User taps the scrim in passive mode with `kFedCmIdpLinks` enabled (after
    // switching to the active mode sheet on Android).
    base::test::ScopedFeatureList idp_links_feature_list;
    idp_links_feature_list.InitAndEnableFeature(features::kFedCmIdpLinks);

    base::RunLoop run_loop;
    auto controller = std::make_unique<ChromeDialogController>(
        web_contents(),
        CreateMockSegmentationPlatformService("FedCmUserLoud", run_loop),
        CreateMockOptimizationGuideDecider());

    auto mock_view = std::make_unique<MockAccountSelectionView>();
    EXPECT_CALL(*mock_view, Show).WillOnce(Return(true));
    controller->SetAccountSelectionViewForTesting(std::move(mock_view));

    EXPECT_CALL(*segmentation_platform_service_,
                CollectTrainingData(_, _, _, _, _))
        .Times(1);

    controller->GetPassiveDialogVolume(base::DoNothing());
    run_loop.Run();
    std::vector<IdentityRequestAccountPtr> accounts = CreateAccount();
    accounts[0]->idp_claimed_login_state =
        content::IdentityRequestAccount::LoginState::kSignUp;
    accounts[0]->fields = kDefaultPermissions;
    ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive,
                       accounts);

    controller->OnDismiss(ChromeDialogController::DismissReason::kTapScrim);
  }
  CheckForSampleAndReset(ChromeDialogController::UserAction::kClosed);

  {
    // Without `kFedCmIdpLinks`, passive `kTapScrim` is treated as ignored.
    base::RunLoop run_loop;
    auto controller = std::make_unique<ChromeDialogController>(
        web_contents(),
        CreateMockSegmentationPlatformService("FedCmUserLoud", run_loop),
        CreateMockOptimizationGuideDecider());

    auto mock_view = std::make_unique<MockAccountSelectionView>();
    EXPECT_CALL(*mock_view, Show).WillOnce(Return(true));
    controller->SetAccountSelectionViewForTesting(std::move(mock_view));

    EXPECT_CALL(*segmentation_platform_service_,
                CollectTrainingData(_, _, _, _, _))
        .Times(1);

    controller->GetPassiveDialogVolume(base::DoNothing());
    run_loop.Run();
    ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive);

    controller->OnDismiss(ChromeDialogController::DismissReason::kTapScrim);
  }
  CheckForSampleAndReset(ChromeDialogController::UserAction::kIgnored);

  {
    // In active mode, tapping the scrim is treated as ignored even with
    // `kFedCmIdpLinks` enabled.
    base::test::ScopedFeatureList idp_links_feature_list;
    idp_links_feature_list.InitAndEnableFeature(features::kFedCmIdpLinks);

    base::RunLoop run_loop;
    auto controller = std::make_unique<ChromeDialogController>(
        web_contents(),
        CreateMockSegmentationPlatformService("FedCmUserLoud", run_loop),
        CreateMockOptimizationGuideDecider());

    auto mock_view = std::make_unique<MockAccountSelectionView>();
    EXPECT_CALL(*mock_view, Show).WillOnce(Return(true));
    controller->SetAccountSelectionViewForTesting(std::move(mock_view));

    EXPECT_CALL(*segmentation_platform_service_,
                CollectTrainingData(_, _, _, _, _))
        .Times(1);

    run_loop.Run();
    ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kActive);

    controller->OnDismiss(ChromeDialogController::DismissReason::kTapScrim);
  }
  CheckForSampleAndReset(ChromeDialogController::UserAction::kIgnored);

  {
    // User ignores the UI.
    base::RunLoop run_loop;
    std::unique_ptr<ChromeDialogController> controller =
        std::make_unique<ChromeDialogController>(
            web_contents(),
            CreateMockSegmentationPlatformService("FedCmUserLoud", run_loop),
            CreateMockOptimizationGuideDecider());

    auto mock_view = std::make_unique<MockAccountSelectionView>();
    EXPECT_CALL(*mock_view, Show).WillOnce(Return(true));
    controller->SetAccountSelectionViewForTesting(std::move(mock_view));

    EXPECT_CALL(*segmentation_platform_service_,
                CollectTrainingData(_, _, _, _, _))
        .Times(1);

    controller->GetPassiveDialogVolume(base::DoNothing());
    run_loop.Run();
    ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive);

    // Dialog gets dismissed for other reasons.
    controller->OnDismiss(ChromeDialogController::DismissReason::kOther);
  }
  CheckForSampleAndReset(ChromeDialogController::UserAction::kIgnored);
}

TEST_F(ChromeDialogControllerTest,
       SegmentationPlatformTrainingDataNotCollectedWhenUiNotShown) {
  base::test::ScopedFeatureList list;
  list.InitAndEnableFeature(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);

  base::RunLoop run_loop;
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(
          web_contents(),
          CreateMockSegmentationPlatformService("FedCmUserLoud", run_loop),
          CreateMockOptimizationGuideDecider());
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  EXPECT_CALL(*mock_view, Show).WillOnce(Return(false));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  EXPECT_CALL(*segmentation_platform_service_,
              CollectTrainingData(_, _, _, _, _))
      .Times(0);

  controller->GetPassiveDialogVolume(base::DoNothing());
  run_loop.Run();
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive);

  controller->OnDismiss(ChromeDialogController::DismissReason::kCloseButton);
}

TEST_F(ChromeDialogControllerTest,
       ControllerDestroyedBeforeSegmentationPlatformCallback) {
  base::test::ScopedFeatureList list;
  list.InitAndEnableFeature(
      segmentation_platform::features::kSegmentationPlatformFedCmUser);
  // Mock the segmentation platform service to store its callback in
  // `segmentation_platform_service_callback_`.
  base::RunLoop run_loop;
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(
          web_contents(),
          CreateMockSegmentationPlatformService("FedCmUserLoud", run_loop,
                                                /*delay_callback=*/true),
          CreateMockOptimizationGuideDecider());
  controller->SetAccountSelectionViewForTesting(
      std::make_unique<MockAccountSelectionView>());

  controller->GetPassiveDialogVolume(base::DoNothing());

  // Reset the controller before running
  // `segmentation_platform_service_callback_`. This should not crash.
  controller.reset();
  std::move(segmentation_platform_service_callback_).Run();
  run_loop.Run();
}

TEST_F(ChromeDialogControllerTest,
       AccountSelectionInvokedWhenShouldShowFedCmUiIsFalse) {
  NiceMock<MockDialogControllerDelegate> delegate;
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  controller->SetAccountSelectionViewForTesting(
      std::make_unique<MockAccountSelectionView>());

  // Set up ActorLoginRequest to make ShouldShowFedCmUi returns false.
  GURL idp_url("https://idp.example");
  url::Origin idp_origin = url::Origin::Create(idp_url);
  content::webid::FederatedEmbedderLoginRequest::Set(
      web_contents(), idp_origin, kAccountId, base::DoNothing());

  std::vector<IdentityRequestAccountPtr> accounts = CreateAccount();
  accounts[0]->idp_claimed_login_state =
      content::IdentityRequestAccount::LoginState::kSignIn;
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts);
  idp_data->idp_metadata.config_url = idp_url;

  controller->SetDelegate(&delegate);
  EXPECT_CALL(delegate, OnAccountSelected(idp_url, kAccountId, true)).Times(1);

  // ShowAccounts should return true and notify the delegate immediately without
  // showing UI.
  EXPECT_TRUE(controller->ShowAccounts(
      content::RelyingPartyData(kTopFrameEtldPlusOne,
                                /*iframe_for_display=*/u""),
      {idp_data}, accounts, /*filtered_accounts=*/{},
      blink::mojom::RpMode::kActive, /*is_autofill_disclosure=*/false));
}

TEST_F(ChromeDialogControllerTest,
       TokenReceivedCallbackInvokedWhenAccountNotSignedInOrMissing) {
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  controller->SetAccountSelectionViewForTesting(
      std::make_unique<MockAccountSelectionView>());

  GURL idp_url("https://idp.example");
  url::Origin idp_origin = url::Origin::Create(idp_url);
  std::string account_id = "account_id123";

  // Case 1: Account is missing.
  {
    base::MockCallback<
        base::RepeatingCallback<void(content::webid::FederatedLoginResult)>>
        result_callback;
    EXPECT_CALL(result_callback,
                Run(content::webid::FederatedLoginResult::kAccountNotLoggedIn))
        .Times(1);

    content::webid::FederatedEmbedderLoginRequest::Set(
        web_contents(), idp_origin, account_id, result_callback.Get());

    // Create an account with different ID.
    std::vector<IdentityRequestAccountPtr> accounts = CreateAccount();
    accounts[0]->id = "other_account";
    IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts);
    idp_data->idp_metadata.config_url = idp_url;

    EXPECT_FALSE(controller->ShowAccounts(
        content::RelyingPartyData(kTopFrameEtldPlusOne,
                                  /*iframe_for_display=*/u""),
        {idp_data}, accounts, /*filtered_accounts=*/{},
        blink::mojom::RpMode::kActive, /*is_autofill_disclosure=*/false));
  }

  // Case 2: Account exists but is not signed in.
  {
    base::MockCallback<
        base::RepeatingCallback<void(content::webid::FederatedLoginResult)>>
        result_callback;
    EXPECT_CALL(result_callback,
                Run(content::webid::FederatedLoginResult::kAccountIsSignUp))
        .Times(1);

    content::webid::FederatedEmbedderLoginRequest::Set(
        web_contents(), idp_origin, account_id, result_callback.Get());

    std::vector<IdentityRequestAccountPtr> accounts = CreateAccount();
    // Ensure account matches.
    accounts[0]->id = account_id;
    // Ensure not signed in.
    accounts[0]->idp_claimed_login_state =
        content::IdentityRequestAccount::LoginState::kSignUp;
    accounts[0]->browser_trusted_login_state =
        content::IdentityRequestAccount::LoginState::kSignUp;

    IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts);
    idp_data->idp_metadata.config_url = idp_url;

    EXPECT_FALSE(controller->ShowAccounts(
        content::RelyingPartyData(kTopFrameEtldPlusOne,
                                  /*iframe_for_display=*/u""),
        {idp_data}, accounts, /*filtered_accounts=*/{},
        blink::mojom::RpMode::kActive, /*is_autofill_disclosure=*/false));
  }

  // Case 3: Account is filtered out.
  {
    base::MockCallback<
        base::RepeatingCallback<void(content::webid::FederatedLoginResult)>>
        result_callback;
    EXPECT_CALL(result_callback,
                Run(content::webid::FederatedLoginResult::kAccountNotAvailable))
        .Times(1);

    content::webid::FederatedEmbedderLoginRequest::Set(
        web_contents(), idp_origin, account_id, result_callback.Get());

    // Create an account with matching ID but in filtered_accounts list.
    std::vector<IdentityRequestAccountPtr> filtered_accounts = CreateAccount();
    filtered_accounts[0]->id = account_id;
    filtered_accounts[0]->idp_claimed_login_state =
        content::IdentityRequestAccount::LoginState::kSignIn;
    filtered_accounts[0]->browser_trusted_login_state =
        content::IdentityRequestAccount::LoginState::kSignIn;

    IdentityProviderDataPtr idp_data =
        CreateIdentityProviderData(filtered_accounts);
    idp_data->idp_metadata.config_url = idp_url;

    EXPECT_FALSE(controller->ShowAccounts(
        content::RelyingPartyData(kTopFrameEtldPlusOne,
                                  /*iframe_for_display=*/u""),
        {idp_data}, /*accounts=*/{}, filtered_accounts,
        blink::mojom::RpMode::kActive, /*is_autofill_disclosure=*/false));
  }

  // Case 4: ShowIdpLoginPrompt with filtered_accounts.
  {
    base::MockCallback<
        base::RepeatingCallback<void(content::webid::FederatedLoginResult)>>
        result_callback;
    EXPECT_CALL(result_callback,
                Run(content::webid::FederatedLoginResult::kAccountNotAvailable))
        .Times(1);

    content::webid::FederatedEmbedderLoginRequest::Set(
        web_contents(), idp_origin, account_id, result_callback.Get());

    // Create an account with matching ID but in filtered_accounts list.
    std::vector<IdentityRequestAccountPtr> filtered_accounts = CreateAccount();
    filtered_accounts[0]->id = account_id;
    filtered_accounts[0]->idp_claimed_login_state =
        content::IdentityRequestAccount::LoginState::kSignIn;
    filtered_accounts[0]->browser_trusted_login_state =
        content::IdentityRequestAccount::LoginState::kSignIn;

    IdentityProviderDataPtr idp_data =
        CreateIdentityProviderData(filtered_accounts);
    idp_data->idp_metadata.config_url = idp_url;

    EXPECT_FALSE(controller->ShowIdpLoginPrompt(
        content::RelyingPartyData(kTopFrameEtldPlusOne,
                                  /*iframe_for_display=*/u""),
        idp_data, filtered_accounts, blink::mojom::RpMode::kActive));
  }
}

// Tests that the controller does not access its members or notify the embedder
// when it gets destroyed while showing the failure dialog, even if
// `ShowFailureDialog()` returns true.
TEST_F(ChromeDialogControllerTest, ControllerDestroyedDuringShowFailureDialog) {
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  ChromeDialogController* controller_ptr = controller.get();
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  base::MockCallback<
      base::OnceCallback<void(content::webid::FederatedLoginResult)>>
      embedder_callback;
  content::webid::FederatedEmbedderLoginRequest::Set(
      web_contents(), url::Origin::Create(GURL("https://idp.example")),
      kAccountId, embedder_callback.Get());
  base::ScopedClosureRunner remove_embedder_request(
      base::BindOnce(&content::webid::FederatedEmbedderLoginRequest::Remove,
                     base::Unretained(web_contents())));

  // The view reports that the dialog was shown even though the controller was
  // destroyed. The controller should report that the dialog was not shown and
  // must not notify the embedder afterwards.
  EXPECT_CALL(*mock_view_ptr, ShowFailureDialog).WillOnce([&controller]() {
    controller.reset();
    return true;
  });
  EXPECT_CALL(embedder_callback, Run).Times(0);
  EXPECT_FALSE(controller_ptr->ShowIdpLoginPrompt(
      content::RelyingPartyData(kTopFrameEtldPlusOne,
                                /*iframe_for_display=*/u""),
      CreateIdentityProviderData(), /*filtered_accounts=*/{},
      blink::mojom::RpMode::kPassive));
  EXPECT_FALSE(controller);
}

TEST_F(ChromeDialogControllerTest, EmbedderNotifiedOfContinuation) {
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();

  // 1. Set task ID. Should call SetCanShowUi(false).
  EXPECT_CALL(*mock_view_ptr, SetCanShowUi(false));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  controller->SetActingTaskIdForTesting(actor::TaskId::FromUnsafeValue(1));

  GURL idp_url("https://idp.example");
  url::Origin idp_origin = url::Origin::Create(idp_url);
  std::string account_id = "account_id123";

  accounts_ = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts_);

  // 2. ShowIdpLoginPrompt notifies kAccountNotLoggedIn.
  {
    base::MockCallback<
        base::RepeatingCallback<void(content::webid::FederatedLoginResult)>>
        callback;
    EXPECT_CALL(callback,
                Run(content::webid::FederatedLoginResult::kAccountNotLoggedIn))
        .Times(1);
    content::webid::FederatedEmbedderLoginRequest::Set(
        web_contents(), idp_origin, account_id, callback.Get());

    EXPECT_CALL(*mock_view_ptr, ShowFailureDialog).WillOnce(Return(true));
    controller->ShowIdpLoginPrompt(
        content::RelyingPartyData(kTopFrameEtldPlusOne, u""), idp_data,
        /*filtered_accounts=*/{}, blink::mojom::RpMode::kActive);
  }

  // 3. ShowError notifies kIdpReturnedError.
  {
    base::MockCallback<
        base::RepeatingCallback<void(content::webid::FederatedLoginResult)>>
        callback;
    EXPECT_CALL(callback,
                Run(content::webid::FederatedLoginResult::kIdpReturnedError))
        .Times(1);
    content::webid::FederatedEmbedderLoginRequest::Set(
        web_contents(), idp_origin, account_id, callback.Get());

    // ShowErrorDialog not triggered in active mode when there is an embedder
    // login request.
    EXPECT_CALL(*mock_view_ptr, ShowErrorDialog).Times(0);
    controller->ShowError(content::RelyingPartyData(kTopFrameEtldPlusOne, u""),
                          idp_data, std::nullopt,
                          blink::mojom::RpMode::kActive);
  }

  // 4. ShowLoading does NOT notify on success.
  {
    base::MockCallback<
        base::RepeatingCallback<void(content::webid::FederatedLoginResult)>>
        callback;
    EXPECT_CALL(callback, Run).Times(0);
    content::webid::FederatedEmbedderLoginRequest::Set(
        web_contents(), idp_origin, account_id, callback.Get());

    // ShowLoadingDialog not triggered in active mode when there is an embedder
    // login request.
    EXPECT_CALL(*mock_view_ptr, ShowLoadingDialog).Times(0);
    controller->ShowLoading(
        content::RelyingPartyData(kTopFrameEtldPlusOne, u""), kIdpEtldPlusOne,
        blink::mojom::RpContext::kSignIn, blink::mojom::RpMode::kActive);
  }

  // 5. ShowAutoReauthn does NOT notify on success.
  {
    base::MockCallback<
        base::RepeatingCallback<void(content::webid::FederatedLoginResult)>>
        callback;
    EXPECT_CALL(callback, Run).Times(0);
    content::webid::FederatedEmbedderLoginRequest::Set(
        web_contents(), idp_origin, account_id, callback.Get());

    // ShowVerifyingDialog not triggered in active mode when there is an
    // embedder login request.
    EXPECT_CALL(*mock_view_ptr, ShowVerifyingDialog).Times(0);
    controller->ShowAutoReauthn(
        content::RelyingPartyData(kTopFrameEtldPlusOne, u""), idp_data,
        accounts_[0], blink::mojom::RpMode::kActive);
  }
}

TEST_F(ChromeDialogControllerTest, ActorLoginContinuation) {
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  controller->SetAccountSelectionViewForTesting(
      std::make_unique<MockAccountSelectionView>());

  GURL idp_url("https://idp.example");
  url::Origin idp_origin = url::Origin::Create(idp_url);
  std::string account_id = "account_id123";

  // Test that showing modal dialog results in kContinuation.
  base::MockCallback<
      base::RepeatingCallback<void(content::webid::FederatedLoginResult)>>
      result_callback;
  EXPECT_CALL(result_callback,
              Run(content::webid::FederatedLoginResult::kContinuation))
      .Times(1);

  content::webid::FederatedEmbedderLoginRequest::Set(
      web_contents(), idp_origin, account_id, result_callback.Get());

  controller->OpenPopup(
      CreateIdpPopup("https://idp.example/login",
                     content::webid::IdpPopup::Type::kContinuation),
      blink::mojom::RpMode::kActive);
}

class ChromeDialogControllerTestWithOptimizationDisabled
    : public ChromeDialogControllerTest {
 public:
  ChromeDialogControllerTestWithOptimizationDisabled() {
    list.InitWithFeatures(
        /*enabled_features=*/{segmentation_platform::features::
                                  kSegmentationPlatformFedCmUser},
        /*disabled_features=*/{
            optimization_guide::features::kOptimizationHints});
  }

 private:
  base::test::ScopedFeatureList list;
};

// Tests that there is no crash if kSegmentationPlatformFedCmUser is enabled but
// kOptimizationHints is disabled. See crbug.com/435613236.
TEST_F(ChromeDialogControllerTestWithOptimizationDisabled, NoCrash) {
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());

  base::MockCallback<base::OnceCallback<void(bool accepted)>> callback;
  EXPECT_CALL(callback, Run(true)).WillOnce(Return());
  controller->RequestIdPRegistrationPermision(
      url::Origin::Create(GURL("https://idp.example")), callback.Get());

  auto* manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents());

  auto prompt_factory =
      std::make_unique<permissions::MockPermissionPromptFactory>(manager);

  WaitForBubbleToBeShown(manager);

  EXPECT_TRUE(prompt_factory->is_visible());

  Accept(manager);

  EXPECT_FALSE(prompt_factory->is_visible());
}

TEST_F(ChromeDialogControllerTest,
       PassiveAccountSelectionWithEmbedderLoginRequest) {
  NiceMock<MockDialogControllerDelegate> delegate;
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  GURL idp_url("https://idp.example");
  url::Origin idp_origin = url::Origin::Create(idp_url);
  content::webid::FederatedEmbedderLoginRequest::Set(
      web_contents(), idp_origin, kAccountId, base::DoNothing());

  accounts_ = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts_);
  idp_data->idp_metadata.config_url = idp_url;

  // Should auto select and not show UI.
  EXPECT_CALL(*mock_view_ptr, Show).Times(0);

  controller->SetDelegate(&delegate);
  EXPECT_CALL(delegate, OnAccountSelected(idp_url, kAccountId, true)).Times(1);

  EXPECT_TRUE(controller->ShowAccounts(
      content::RelyingPartyData(kTopFrameEtldPlusOne,
                                /*iframe_for_display=*/u""),
      {idp_data}, accounts_, /*filtered_accounts=*/{},
      blink::mojom::RpMode::kPassive, /*is_autofill_disclosure=*/false));
}

TEST_F(ChromeDialogControllerTest, ActiveModeGuardedByActorTask) {
  NiceMock<MockDialogControllerDelegate> delegate;
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();

  // 1. Set task ID. Should call SetCanShowUi(false).
  EXPECT_CALL(*mock_view_ptr, SetCanShowUi(false));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  controller->SetActingTaskIdForTesting(actor::TaskId::FromUnsafeValue(1));

  accounts_ = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts_);

  // 2. ShowAccounts should NOT show UI and return false in active mode.
  controller->SetDelegate(&delegate);
  EXPECT_CALL(*mock_view_ptr, Show).Times(0);
  EXPECT_CALL(delegate, OnAccountSelected).Times(0);

  EXPECT_FALSE(controller->ShowAccounts(
      content::RelyingPartyData(kTopFrameEtldPlusOne, u""), {idp_data},
      accounts_, {}, blink::mojom::RpMode::kActive,
      /*is_autofill_disclosure=*/false));

  // 3. ShowAutoReauthn should NOT show UI and return true in active mode.
  EXPECT_CALL(*mock_view_ptr, ShowVerifyingDialog).Times(0);
  EXPECT_TRUE(controller->ShowAutoReauthn(
      content::RelyingPartyData(kTopFrameEtldPlusOne, u""), idp_data,
      accounts_[0], blink::mojom::RpMode::kActive));
}

TEST_F(ChromeDialogControllerTest, ShowModalDialogNotGuardedByActorTask) {
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();

  // 1. Set task ID. Should call SetCanShowUi(false).
  EXPECT_CALL(*mock_view_ptr, SetCanShowUi(false));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  controller->SetActingTaskIdForTesting(actor::TaskId::FromUnsafeValue(1));

  // 2. Should STILL show modal UI.
  EXPECT_CALL(*mock_view_ptr, ShowModalDialog).WillOnce(Return(nullptr));

  controller->OpenPopup(CreateIdpPopup(), blink::mojom::RpMode::kActive);
}

TEST_F(ChromeDialogControllerTest, PassiveModeNotGuardedByActorTask) {
  NiceMock<MockDialogControllerDelegate> delegate;
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();

  // 1. Set task ID. Should call SetCanShowUi(false).
  EXPECT_CALL(*mock_view_ptr, SetCanShowUi(false));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  controller->SetActingTaskIdForTesting(actor::TaskId::FromUnsafeValue(1));

  accounts_ = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts_);

  // 2. ShowAccounts should STILL show UI in passive mode.
  controller->SetDelegate(&delegate);
  EXPECT_CALL(*mock_view_ptr, Show).WillOnce(Return(true));
  EXPECT_CALL(delegate, OnAccountSelected).Times(0);

  EXPECT_TRUE(controller->ShowAccounts(
      content::RelyingPartyData(kTopFrameEtldPlusOne, u""), {idp_data},
      accounts_, {}, blink::mojom::RpMode::kPassive,
      /*is_autofill_disclosure=*/false));

  // 3. ShowAutoReauthn should STILL show UI in passive mode.
  EXPECT_CALL(*mock_view_ptr,
              ShowVerifyingDialog(
                  _, _, _, content::IdentityRequestAccount::SignInMode::kAuto,
                  blink::mojom::RpMode::kPassive))
      .WillOnce(Return(true));
  EXPECT_TRUE(controller->ShowAutoReauthn(
      content::RelyingPartyData(kTopFrameEtldPlusOne, u""), idp_data,
      accounts_[0], blink::mojom::RpMode::kPassive));
}

TEST_F(ChromeDialogControllerTest, ActiveModeDismissedWhenActorStopsActing) {
  NiceMock<MockDialogControllerDelegate> delegate;
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();

  // 1. Simulate an active actor task.
  EXPECT_CALL(*mock_view_ptr, SetCanShowUi(false));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  controller->SetActingTaskIdForTesting(actor::TaskId::FromUnsafeValue(1));

  accounts_ = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts_);

  controller->SetDelegate(&delegate);
  // 2. Call ShowAccounts in active mode while task is active.
  // It should return false and not show any UI.
  EXPECT_CALL(*mock_view_ptr, Show).Times(0);
  EXPECT_FALSE(controller->ShowAccounts(
      content::RelyingPartyData(kTopFrameEtldPlusOne, u""), {idp_data},
      accounts_, {}, blink::mojom::RpMode::kActive,
      /*is_autofill_disclosure=*/false));

  // 3. Simulate the actor task finishing.
  // This should notify the delegate of dismissal because we are in active mode
  // and we previously suppressed the UI.
  EXPECT_CALL(*mock_view_ptr, SetCanShowUi(true));
  EXPECT_CALL(delegate,
              OnDismissed(ChromeDialogController::DismissReason::kOther))
      .Times(1);
  controller->SetActingTaskIdForTesting(actor::TaskId());
}

// Tests that the controller does not access its members when it gets destroyed
// while showing the loading dialog, even if `ShowLoadingDialog()` returns true.
TEST_F(ChromeDialogControllerTest, ControllerDestroyedDuringShowLoadingDialog) {
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  ChromeDialogController* controller_ptr = controller.get();
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  // The view reports that the dialog was shown even though the controller was
  // destroyed. The controller should report that the dialog was not shown.
  EXPECT_CALL(*mock_view_ptr, ShowLoadingDialog).WillOnce([&controller]() {
    controller.reset();
    return true;
  });
  EXPECT_FALSE(controller_ptr->ShowLoading(
      content::RelyingPartyData(kTopFrameEtldPlusOne,
                                /*iframe_for_display=*/u""),
      kIdpEtldPlusOne, blink::mojom::RpContext::kSignIn,
      blink::mojom::RpMode::kActive));
  EXPECT_FALSE(controller);
}

TEST_F(ChromeDialogControllerTest, ShowNativeAppUiSuccess) {
  NiceMock<MockDialogControllerDelegate> delegate;
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate);
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  EXPECT_CALL(*mock_view_ptr, ShowNativeAppUi).WillOnce(Return(true));
  EXPECT_TRUE(controller->ShowNativeAppUi(content::NativeAppRequestOptions()));

  EXPECT_CALL(
      delegate,
      OnNativeAppResult(Field(
          &content::webid::DialogController::NativeAppResult::type,
          content::webid::DialogController::NativeAppResult::Type::kToken)))
      .Times(1);
  EXPECT_CALL(delegate, OnDismissed).Times(0);
  controller->OnNativeAppResult("token123");

  controller->OnDismiss(ChromeDialogController::DismissReason::kOther);
}

// Launching a native application is a UI surface, so it must be suppressed for
// the same reason the active mode dialog is: an actor task driving the tab
// means there is no user present to interact with the application.
TEST_F(ChromeDialogControllerTest, ShowNativeAppUiGuardedByActorTask) {
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  controller->SetActingTaskIdForTesting(actor::TaskId::FromUnsafeValue(1));

  EXPECT_CALL(*mock_view_ptr, ShowNativeAppUi).Times(0);
  EXPECT_FALSE(controller->ShowNativeAppUi(content::NativeAppRequestOptions()));
}

TEST_F(ChromeDialogControllerTest, ShowNativeAppUiErrorResult) {
  NiceMock<MockDialogControllerDelegate> delegate;
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate);
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  EXPECT_CALL(*mock_view_ptr, ShowNativeAppUi).WillOnce(Return(true));
  EXPECT_TRUE(controller->ShowNativeAppUi(content::NativeAppRequestOptions()));

  EXPECT_CALL(
      delegate,
      OnNativeAppResult(Field(
          &content::webid::DialogController::NativeAppResult::type,
          content::webid::DialogController::NativeAppResult::Type::kError)))
      .Times(1);
  EXPECT_CALL(delegate, OnDismissed).Times(0);
  controller->OnNativeAppError(content::IdentityCredentialTokenError{
      "error_code", GURL("https://idp.example/error")});
}

TEST_F(ChromeDialogControllerTest, ShowNativeAppUiDismissed) {
  NiceMock<MockDialogControllerDelegate> delegate;
  std::unique_ptr<ChromeDialogController> controller =
      std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate);
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  EXPECT_CALL(*mock_view_ptr, ShowNativeAppUi).WillOnce(Return(true));
  EXPECT_TRUE(controller->ShowNativeAppUi(content::NativeAppRequestOptions()));

  EXPECT_CALL(delegate,
              OnDismissed(ChromeDialogController::DismissReason::kOther))
      .Times(1);
  EXPECT_CALL(delegate, OnNativeAppResult).Times(0);
  controller->OnDismiss(ChromeDialogController::DismissReason::kOther);
}

// Tests that the controller does not access its members when it gets destroyed
// while initiating the native app UI, even if `ShowNativeAppUi()` returns true.
TEST_F(ChromeDialogControllerTest, ControllerDestroyedDuringShowNativeAppUi) {
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  ChromeDialogController* controller_ptr = controller.get();
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  // The view reports that the native app UI was initiated even though the
  // controller was destroyed. The controller should report that the UI was not
  // initiated.
  EXPECT_CALL(*mock_view_ptr, ShowNativeAppUi).WillOnce([&controller]() {
    controller.reset();
    return true;
  });
  EXPECT_FALSE(
      controller_ptr->ShowNativeAppUi(content::NativeAppRequestOptions()));
  EXPECT_FALSE(controller);
}

// Tests that a HaT survey about personalization and trust is launched when the
// user accepts an account in FedCM and login succeeds.
TEST_F(ChromeDialogControllerTest, PersonalizationAndTrustSurvey_Accept) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive);

  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmAccepted,
          web_contents(), 0, _,
          SurveyStringData{
              {"FedCM UI mode", "passive"},
              {"FedCM interaction type", "sign-in"},
              {"Number of accounts shown", "1"},
              {"Origin of the website (eTLD+1)", "google.com"},
          },
          _, _, _, _, _));
  controller->OnAccountSelected(
      GURL(kIdpEtldPlusOne), kAccountId,
      content::IdentityRequestAccount::LoginState::kSignIn);
  controller->OnFedCmFederatedLoginForTesting(/*success=*/true);
}

// Tests that no HaT survey is launched when login fails after account
// selection.
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_DoNotTrigger_AcceptFailed) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive);

  EXPECT_CALL(*mock_hats_service, LaunchDelayedSurveyForWebContents).Times(0);
  controller->OnAccountSelected(
      GURL(kIdpEtldPlusOne), kAccountId,
      content::IdentityRequestAccount::LoginState::kSignIn);
  controller->OnFedCmFederatedLoginForTesting(/*success=*/false);
}

// Tests that the survey PSD specifies "active" mode and "sign-up" when FedCM
// runs in active mode with a sign-up account.
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_Accept_ActiveMode) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kActive);

  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmAccepted,
          web_contents(), 0, _,
          SurveyStringData{
              {"FedCM UI mode", "active"},
              {"FedCM interaction type", "sign-up"},
              {"Number of accounts shown", "1"},
              {"Origin of the website (eTLD+1)", "google.com"},
          },
          _, _, _, _, _));
  controller->OnAccountSelected(
      GURL(kIdpEtldPlusOne), kAccountId,
      content::IdentityRequestAccount::LoginState::kSignUp);
  controller->OnFedCmFederatedLoginForTesting(/*success=*/true);
}

// Tests that a HaT survey for auto-reauthn is launched when the verifying
// dialog is shown in auto sign-in mode and login succeeds.
TEST_F(ChromeDialogControllerTest, PersonalizationAndTrustSurvey_AutoReauthn) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, ShowVerifyingDialog).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  std::vector<IdentityRequestAccountPtr> accounts = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts);
  controller->ShowAutoReauthn(
      content::RelyingPartyData(kTopFrameEtldPlusOne,
                                /*iframe_for_display=*/u""),
      idp_data, accounts[0], blink::mojom::RpMode::kPassive);

  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmAutoReauthn,
          web_contents(), 0, _,
          SurveyStringData{
              {"FedCM UI mode", "passive"},
              {"FedCM interaction type", "sign-in"},
              {"Number of accounts shown", "1"},
              {"Origin of the website (eTLD+1)", "google.com"},
          },
          _, _, _, _, _));
  controller->OnFedCmFederatedLoginForTesting(/*success=*/true);
}

// Tests that a HaT survey for auto-reauthn is launched in active mode when
// auto sign-in succeeds even if the desktop view does not update the loading
// dialog.
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_AutoReauthn_ActiveMode) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, ShowLoadingDialog).WillByDefault(Return(true));
  // On desktop in active mode, `ShowVerifyingDialog()` returns false because
  // the modal loading dialog is already showing and is not updated.
  ON_CALL(*mock_view, ShowVerifyingDialog).WillByDefault(Return(false));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  EXPECT_TRUE(controller->ShowLoading(
      content::RelyingPartyData(kTopFrameEtldPlusOne, u""), kIdpEtldPlusOne,
      blink::mojom::RpContext::kSignIn, blink::mojom::RpMode::kActive));

  std::vector<IdentityRequestAccountPtr> accounts = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts);
  EXPECT_FALSE(controller->ShowAutoReauthn(
      content::RelyingPartyData(kTopFrameEtldPlusOne,
                                /*iframe_for_display=*/u""),
      idp_data, accounts[0], blink::mojom::RpMode::kActive));

  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmAutoReauthn,
          web_contents(), 0, _,
          SurveyStringData{
              {"FedCM UI mode", "active"},
              {"FedCM interaction type", "sign-in"},
              {"Number of accounts shown", "1"},
              {"Origin of the website (eTLD+1)", "google.com"},
          },
          _, _, _, _, _));
  controller->OnFedCmFederatedLoginForTesting(/*success=*/true);
}

// Tests that a HaT survey about personalization and trust is launched when the
// user dismisses a FedCM dialog. If both sign-up and sign-in accounts are
// present, the interaction type is estimated as sign-in.
TEST_F(ChromeDialogControllerTest, PersonalizationAndTrustSurvey_Dismiss) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  std::vector<IdentityRequestAccountPtr> accounts = CreateAccounts(2);
  accounts[0]->idp_claimed_login_state =
      content::IdentityRequestAccount::LoginState::kSignUp;
  accounts[1]->idp_claimed_login_state =
      content::IdentityRequestAccount::LoginState::kSignIn;
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive,
                     accounts);

  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmDismissed,
          web_contents(), 0, _,
          SurveyStringData{
              {"FedCM UI mode", "passive"},
              {"FedCM interaction type", "sign-in"},
              {"Number of accounts shown", "2"},
              {"Origin of the website (eTLD+1)", "google.com"},
          },
          _, _, _, _, _));
  controller->OnDismiss(ChromeDialogController::DismissReason::kCloseButton);
}

// Tests that the survey PSD specifies "sign-in" when the user dismisses an
// accounts dialog where only the browser-trusted state is sign-in.
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_Dismiss_BrowserTrustedSignIn) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  std::vector<IdentityRequestAccountPtr> accounts = CreateAccount();
  accounts[0]->idp_claimed_login_state = std::nullopt;
  accounts[0]->browser_trusted_login_state =
      content::IdentityRequestAccount::LoginState::kSignIn;
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive,
                     accounts);

  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmDismissed,
          web_contents(), 0, _,
          SurveyStringData{
              {"FedCM UI mode", "passive"},
              {"FedCM interaction type", "sign-in"},
              {"Number of accounts shown", "1"},
              {"Origin of the website (eTLD+1)", "google.com"},
          },
          _, _, _, _, _));
  controller->OnDismiss(ChromeDialogController::DismissReason::kCloseButton);
}

// Tests that the survey PSD specifies "sign-up" when the user dismisses an
// accounts dialog with sign-up accounts.
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_Dismiss_SignUp) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  std::vector<IdentityRequestAccountPtr> accounts = CreateAccount();
  accounts[0]->idp_claimed_login_state =
      content::IdentityRequestAccount::LoginState::kSignUp;
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive,
                     accounts);

  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmDismissed,
          web_contents(), 0, _,
          SurveyStringData{
              {"FedCM UI mode", "passive"},
              {"FedCM interaction type", "sign-up"},
              {"Number of accounts shown", "1"},
              {"Origin of the website (eTLD+1)", "google.com"},
          },
          _, _, _, _, _));
  controller->OnDismiss(ChromeDialogController::DismissReason::kCloseButton);
}

// Tests that the HaT survey PSDs cap the number of accounts shown at "5+".
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_Dismiss_AccountsCountCap) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive,
                     CreateAccounts(6));

  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmDismissed,
          web_contents(), 0, _,
          SurveyStringData{
              {"FedCM UI mode", "passive"},
              {"FedCM interaction type", "sign-in"},
              {"Number of accounts shown", "5+"},
              {"Origin of the website (eTLD+1)", "google.com"},
          },
          _, _, _, _, _));
  controller->OnDismiss(ChromeDialogController::DismissReason::kCloseButton);
}

// Tests that the survey PSD specifies "0" when no accounts are shown.
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_Dismiss_NoAccounts) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive,
                     /*accounts=*/std::vector<IdentityRequestAccountPtr>{});

  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmDismissed,
          web_contents(), 0, _,
          SurveyStringData{
              {"FedCM UI mode", "passive"},
              {"FedCM interaction type", "sign-up"},
              {"Number of accounts shown", "0"},
              {"Origin of the website (eTLD+1)", "google.com"},
          },
          _, _, _, _, _));
  controller->OnDismiss(ChromeDialogController::DismissReason::kCloseButton);
}

// Tests that no HaT survey is launched when the dialog is dismissed for reasons
// other than explicit user dismissal (such as being ignored).
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_DoNotTrigger_DismissIgnored) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive);

  EXPECT_CALL(*mock_hats_service, LaunchDelayedSurveyForWebContents).Times(0);
  controller->OnDismiss(ChromeDialogController::DismissReason::kOther);
}

// Tests that with `kFedCmIdpLinks` enabled, tapping the scrim in passive mode
// (after switching to the active mode sheet on Android) launches the dismissed
// HaTS survey.
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_Dismiss_TapScrim) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kFedCmIdpLinks);

  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  std::vector<IdentityRequestAccountPtr> accounts = CreateAccount();
  accounts[0]->idp_claimed_login_state =
      content::IdentityRequestAccount::LoginState::kSignUp;
  accounts[0]->fields = kDefaultPermissions;
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive,
                     accounts);

  EXPECT_CALL(
      *mock_hats_service,
      LaunchDelayedSurveyForWebContents(
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmDismissed,
          web_contents(), 0, _,
          SurveyStringData{
              {"FedCM UI mode", "passive"},
              {"FedCM interaction type", "sign-up"},
              {"Number of accounts shown", "1"},
              {"Origin of the website (eTLD+1)", "google.com"},
          },
          _, _, _, _, _));
  controller->OnDismiss(ChromeDialogController::DismissReason::kTapScrim);
}

// Tests that passive `kTapScrim` does not launch the dismissed HaTS survey when
// `kFedCmIdpLinks` is disabled.
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_DoNotTrigger_PassiveTapScrimFlagDisabled) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive);

  EXPECT_CALL(*mock_hats_service, LaunchDelayedSurveyForWebContents).Times(0);
  controller->OnDismiss(ChromeDialogController::DismissReason::kTapScrim);
}

// Tests that tapping the scrim in active mode does not launch the dismissed
// HaTS survey even with `kFedCmIdpLinks` enabled.
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_DoNotTrigger_ActiveModeTapScrim) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kFedCmIdpLinks);

  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kActive);

  EXPECT_CALL(*mock_hats_service, LaunchDelayedSurveyForWebContents).Times(0);
  controller->OnDismiss(ChromeDialogController::DismissReason::kTapScrim);
}

// Tests that no HaT survey is launched when the user closes FedCM error
// dialogs.
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_DoNotTrigger_DismissError) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, ShowErrorDialog).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  controller->ShowError(content::RelyingPartyData(kTopFrameEtldPlusOne,
                                                  /*iframe_for_display=*/u""),
                        CreateIdentityProviderData(), /*error=*/std::nullopt,
                        blink::mojom::RpMode::kPassive);

  EXPECT_CALL(*mock_hats_service, LaunchDelayedSurveyForWebContents).Times(0);
  controller->OnDismiss(ChromeDialogController::DismissReason::kCloseButton);
}

// Tests that no HaT survey is launched when auto-reauthn login fails.
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_DoNotTrigger_AutoReauthnFailed) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, ShowVerifyingDialog).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  std::vector<IdentityRequestAccountPtr> accounts = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts);
  controller->ShowAutoReauthn(
      content::RelyingPartyData(kTopFrameEtldPlusOne,
                                /*iframe_for_display=*/u""),
      idp_data, accounts[0], blink::mojom::RpMode::kPassive);

  EXPECT_CALL(*mock_hats_service, LaunchDelayedSurveyForWebContents).Times(0);
  controller->OnFedCmFederatedLoginForTesting(/*success=*/false);
}

// Tests that no HaT survey is launched for auto-reauthn when an actor task
// suppresses the UI.
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_DoNotTrigger_AutoReauthn_ActorTask) {
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, ShowVerifyingDialog).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  controller->SetActingTaskIdForTesting(actor::TaskId::FromUnsafeValue(1));

  std::vector<IdentityRequestAccountPtr> accounts = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts);
  controller->ShowAutoReauthn(
      content::RelyingPartyData(kTopFrameEtldPlusOne,
                                /*iframe_for_display=*/u""),
      idp_data, accounts[0], blink::mojom::RpMode::kPassive);

  EXPECT_CALL(*mock_hats_service, LaunchDelayedSurveyForWebContents).Times(0);
  controller->OnFedCmFederatedLoginForTesting(/*success=*/true);
}

// Tests that the product-specific string data keys supplied to HaTS match the
// fields configured in the survey configs.
TEST_F(ChromeDialogControllerTest,
       PersonalizationAndTrustSurvey_PsdKeysMatchSurveyConfig) {
  base::test::ScopedFeatureList feature_list(
      {autofill::features::kAutofillPersonalizationAndTrustFedCmAcceptedSurvey,
       autofill::features::
           kAutofillPersonalizationAndTrustFedCmAutoReauthnSurvey,
       autofill::features::
           kAutofillPersonalizationAndTrustFedCmDismissedSurvey});
  MockHatsService* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
          profile(), base::BindRepeating(&BuildMockHatsService)));

  SurveyStringData psd;
  EXPECT_CALL(*mock_hats_service, LaunchDelayedSurveyForWebContents)
      .WillOnce(
          DoAll(SaveArg<4>(&psd), Return(HatsService::LaunchError::kNone)));

  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive);
  controller->OnDismiss(ChromeDialogController::DismissReason::kCloseButton);

  hats::SurveyConfigs survey_configs;
  hats::GetActiveSurveyConfigs(survey_configs);
  const std::vector<std::string>& accepted_keys =
      survey_configs
          [kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmAccepted]
              .product_specific_string_data_fields;
  const std::vector<std::string>& auto_reauthn_keys =
      survey_configs
          [kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmAutoReauthn]
              .product_specific_string_data_fields;
  const std::vector<std::string>& dismissed_keys =
      survey_configs
          [kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmDismissed]
              .product_specific_string_data_fields;

  // Confirm all survey triggers require the same PSD schema.
  EXPECT_EQ(accepted_keys, auto_reauthn_keys);
  EXPECT_EQ(accepted_keys, dismissed_keys);

  const std::vector<std::string> actual_keys =
      base::ToVector(psd, &std::pair<const std::string, std::string>::first);
  EXPECT_THAT(actual_keys, UnorderedElementsAreArray(accepted_keys));
}

// Tests that the controller does not access its members when it gets destroyed
// while showing the verifying dialog, e.g. because the view dismissed the
// dialog synchronously and the request completed.
TEST_F(ChromeDialogControllerTest,
       ControllerDestroyedDuringShowVerifyingDialog) {
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  ChromeDialogController* controller_ptr = controller.get();
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  accounts_ = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts_);

  // The view reports that the dialog was shown even though the controller was
  // destroyed. The controller should report that the dialog was not shown.
  EXPECT_CALL(*mock_view_ptr, ShowVerifyingDialog).WillOnce([&controller]() {
    controller.reset();
    return true;
  });
  EXPECT_FALSE(controller_ptr->ShowAutoReauthn(
      content::RelyingPartyData(kTopFrameEtldPlusOne,
                                /*iframe_for_display=*/u""),
      idp_data, accounts_[0], blink::mojom::RpMode::kPassive));
  EXPECT_FALSE(controller);
}

// Tests that the controller does not access its members when it gets destroyed
// while letting the view show UI again after an actor task stops acting.
TEST_F(ChromeDialogControllerTest, ControllerDestroyedDuringSetCanShowUi) {
  NiceMock<MockDialogControllerDelegate> delegate;
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  ChromeDialogController* controller_ptr = controller.get();
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();

  // Simulate an active actor task.
  EXPECT_CALL(*mock_view_ptr, SetCanShowUi(false));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));
  controller->SetActingTaskIdForTesting(actor::TaskId::FromUnsafeValue(1));

  accounts_ = CreateAccount();
  IdentityProviderDataPtr idp_data = CreateIdentityProviderData(accounts_);

  // Trigger an active mode request while the UI is suppressed.
  controller->SetDelegate(&delegate);
  EXPECT_CALL(*mock_view_ptr, Show).Times(0);
  EXPECT_FALSE(controller->ShowAccounts(
      content::RelyingPartyData(kTopFrameEtldPlusOne, u""), {idp_data},
      accounts_, {}, blink::mojom::RpMode::kActive,
      /*is_autofill_disclosure=*/false));

  // The actor task stops acting. Letting the view show UI again destroys the
  // controller, so the controller must not notify the delegate afterwards.
  EXPECT_CALL(*mock_view_ptr, SetCanShowUi(true)).WillOnce([&controller]() {
    controller.reset();
  });
  EXPECT_CALL(delegate, OnDismissed).Times(0);
  controller_ptr->SetActingTaskIdForTesting(actor::TaskId());
  EXPECT_FALSE(controller);
}

// Tests that the controller does not access its members or notify the embedder
// when it gets destroyed while showing the error dialog, e.g. because the view
// dismissed the dialog synchronously and the request completed.
TEST_F(ChromeDialogControllerTest, ControllerDestroyedDuringShowErrorDialog) {
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  ChromeDialogController* controller_ptr = controller.get();
  auto mock_view = std::make_unique<MockAccountSelectionView>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  base::MockCallback<
      base::OnceCallback<void(content::webid::FederatedLoginResult)>>
      embedder_callback;
  content::webid::FederatedEmbedderLoginRequest::Set(
      web_contents(), url::Origin::Create(GURL("https://idp.example")),
      kAccountId, embedder_callback.Get());
  base::ScopedClosureRunner remove_embedder_request(
      base::BindOnce(&content::webid::FederatedEmbedderLoginRequest::Remove,
                     base::Unretained(web_contents())));

  // The view reports that the dialog was shown even though the controller was
  // destroyed. The controller should report that the dialog was not shown and
  // must not notify the embedder afterwards.
  EXPECT_CALL(*mock_view_ptr, ShowErrorDialog).WillOnce([&controller]() {
    controller.reset();
    return true;
  });
  EXPECT_CALL(embedder_callback, Run).Times(0);
  EXPECT_FALSE(controller_ptr->ShowError(
      content::RelyingPartyData(kTopFrameEtldPlusOne,
                                /*iframe_for_display=*/u""),
      CreateIdentityProviderData(), /*error=*/std::nullopt,
      blink::mojom::RpMode::kActive));
  EXPECT_FALSE(controller);
}

TEST_F(ChromeDialogControllerTest,
       ErrorDialogGotItRoutesToOnErrorAcknowledged) {
  NiceMock<MockDialogControllerDelegate> delegate;
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate);
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, ShowErrorDialog).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  controller->ShowError(content::RelyingPartyData(kTopFrameEtldPlusOne, u""),
                        CreateIdentityProviderData(), /*error=*/std::nullopt,
                        blink::mojom::RpMode::kPassive);
  EXPECT_CALL(delegate, OnErrorAcknowledged(/*more_details=*/false)).Times(1);
  EXPECT_CALL(delegate, OnDismissed).Times(0);
  controller->OnDismiss(ChromeDialogController::DismissReason::kGotItButton);
}

TEST_F(ChromeDialogControllerTest,
       ErrorDialogMoreDetailsRoutesToOnErrorAcknowledgedAndSuppressesDismiss) {
  NiceMock<MockDialogControllerDelegate> delegate;
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate);
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, ShowErrorDialog).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  controller->ShowError(content::RelyingPartyData(kTopFrameEtldPlusOne, u""),
                        CreateIdentityProviderData(), /*error=*/std::nullopt,
                        blink::mojom::RpMode::kPassive);
  EXPECT_CALL(delegate, OnErrorAcknowledged(/*more_details=*/true)).Times(1);
  EXPECT_CALL(delegate, OnDismissed).Times(0);
  controller->OnMoreDetails();
  controller->OnDismiss(
      ChromeDialogController::DismissReason::kMoreDetailsButton);
}

TEST_F(ChromeDialogControllerTest, ErrorDialogCloseButtonRoutesToOnDismissed) {
  NiceMock<MockDialogControllerDelegate> delegate;
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate);
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, ShowErrorDialog).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  controller->ShowError(content::RelyingPartyData(kTopFrameEtldPlusOne, u""),
                        CreateIdentityProviderData(), /*error=*/std::nullopt,
                        blink::mojom::RpMode::kPassive);
  EXPECT_CALL(delegate, OnErrorAcknowledged).Times(0);
  EXPECT_CALL(delegate,
              OnDismissed(ChromeDialogController::DismissReason::kCloseButton))
      .Times(1);
  controller->OnDismiss(ChromeDialogController::DismissReason::kCloseButton);
}

TEST_F(ChromeDialogControllerTest, OnLoginToIdPFromFailureDialogEnablesHints) {
  NiceMock<MockDialogControllerDelegate> delegate;
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate);
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, ShowFailureDialog).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  const GURL idp_config_url("https://idp.example/fedcm.json");
  const GURL login_url("https://idp.example/login");
  controller->ShowIdpLoginPrompt(
      content::RelyingPartyData(kTopFrameEtldPlusOne, u""),
      CreateIdentityProviderData(), /*filtered_accounts=*/{},
      blink::mojom::RpMode::kPassive);
  EXPECT_CALL(delegate, OnLoginToIdP(idp_config_url, login_url,
                                     /*can_append_hints=*/true))
      .Times(1);
  controller->OnLoginToIdP(idp_config_url, login_url);
}

TEST_F(ChromeDialogControllerTest,
       OnLoginToIdPFromAccountsDialogAfterFailureDialogDisablesHints) {
  NiceMock<MockDialogControllerDelegate> delegate;
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate);
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, ShowFailureDialog).WillByDefault(Return(true));
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  const GURL idp_config_url("https://idp.example/fedcm.json");
  const GURL login_url("https://idp.example/login");
  controller->ShowIdpLoginPrompt(
      content::RelyingPartyData(kTopFrameEtldPlusOne, u""),
      CreateIdentityProviderData(), /*filtered_accounts=*/{},
      blink::mojom::RpMode::kPassive);
  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kPassive);
  EXPECT_CALL(delegate, OnLoginToIdP(idp_config_url, login_url,
                                     /*can_append_hints=*/false))
      .Times(1);
  controller->OnLoginToIdP(idp_config_url, login_url);
}

TEST_F(ChromeDialogControllerTest, ShowModalDialogAsyncPopupNotifiesDelegate) {
  NiceMock<MockDialogControllerDelegate> delegate;
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate);

  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  content::webid::DialogController::ShownModalAsyncCallback on_shown_cb;
  EXPECT_CALL(*mock_view_ptr, ShowModalDialog)
      .WillOnce(MoveArgAndReturn<2>(&on_shown_cb, nullptr));

  controller->OpenPopup(CreateIdpPopup(), blink::mojom::RpMode::kActive);
  // Re-setting the same delegate preserves the pending popup callback.
  controller->SetDelegate(&delegate);
  std::unique_ptr<content::WebContents> popup(CreateTestWebContents());
  EXPECT_CALL(delegate, OnPopupOpened(popup.get())).Times(1);
  std::move(on_shown_cb).Run(popup.get());
}

TEST_F(ChromeDialogControllerTest,
       ShowModalDialogAsyncPopupInvalidatedOnReopen) {
  NiceMock<MockDialogControllerDelegate> delegate;
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate);

  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  content::webid::DialogController::ShownModalAsyncCallback first_cb;
  content::webid::DialogController::ShownModalAsyncCallback second_cb;
  EXPECT_CALL(*mock_view_ptr, ShowModalDialog)
      .WillOnce(MoveArgAndReturn<2>(&first_cb, nullptr))
      .WillOnce(MoveArgAndReturn<2>(&second_cb, nullptr));

  controller->OpenPopup(CreateIdpPopup("https://idp.example/login1"),
                        blink::mojom::RpMode::kActive);
  controller->OpenPopup(CreateIdpPopup("https://idp.example/login2"),
                        blink::mojom::RpMode::kActive);
  std::unique_ptr<content::WebContents> popup(CreateTestWebContents());
  EXPECT_CALL(delegate, OnPopupOpened).Times(0);
  std::move(first_cb).Run(popup.get());
}

TEST_F(ChromeDialogControllerTest,
       ShowModalDialogAsyncPopupInvalidatedOnDelegateChange) {
  NiceMock<MockDialogControllerDelegate> delegate1;
  NiceMock<MockDialogControllerDelegate> delegate2;
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate1);

  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  content::webid::DialogController::ShownModalAsyncCallback on_shown_cb;
  EXPECT_CALL(*mock_view_ptr, ShowModalDialog)
      .WillOnce(MoveArgAndReturn<2>(&on_shown_cb, nullptr));

  controller->OpenPopup(CreateIdpPopup(), blink::mojom::RpMode::kActive);
  controller->SetDelegate(&delegate2);
  std::unique_ptr<content::WebContents> popup(CreateTestWebContents());
  EXPECT_CALL(delegate1, OnPopupOpened).Times(0);
  EXPECT_CALL(delegate2, OnPopupOpened).Times(0);
  std::move(on_shown_cb).Run(popup.get());
}

TEST_F(ChromeDialogControllerTest,
       SetDelegateChangeSuppressesStaleDismissAndNativeResult) {
  NiceMock<MockDialogControllerDelegate> delegate1;
  NiceMock<MockDialogControllerDelegate> delegate2;
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate1);

  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, ShowNativeAppUi).WillByDefault(Return(true));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  EXPECT_TRUE(controller->ShowNativeAppUi(content::NativeAppRequestOptions()));
  controller->SetDelegate(&delegate2);

  EXPECT_CALL(delegate1, OnDismissed).Times(0);
  EXPECT_CALL(delegate2, OnDismissed).Times(0);
  EXPECT_CALL(delegate1, OnNativeAppResult).Times(0);
  EXPECT_CALL(delegate2, OnNativeAppResult).Times(0);
  controller->OnDismiss(ChromeDialogController::DismissReason::kOther);
  controller->OnNativeAppResult("stale-token");
}

TEST_F(ChromeDialogControllerTest, OpenPopupPreservesAwaitingAccountSelection) {
  NiceMock<MockDialogControllerDelegate> delegate;
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  controller->SetDelegate(&delegate);

  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  ON_CALL(*mock_view, Show).WillByDefault(Return(true));
  ON_CALL(*mock_view, ShowModalDialog).WillByDefault(Return(nullptr));
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  ShowAccountsDialog(controller.get(), blink::mojom::RpMode::kActive);
  controller->OpenPopup(CreateIdpPopup("https://idp.example/login"),
                        blink::mojom::RpMode::kActive);

  // Closing the login popup returns to the chooser without another
  // ShowAccounts() call, so selecting an account must still succeed.
  const GURL idp_config_url("https://idp.example/fedcm.json");
  EXPECT_CALL(delegate,
              OnAccountSelected(idp_config_url, accounts_[0]->id, true))
      .Times(1);
  controller->OnAccountSelected(
      idp_config_url, accounts_[0]->id,
      content::IdentityRequestAccount::LoginState::kSignIn);
}

TEST_F(ChromeDialogControllerTest, ShowIdpLoginPromptForwardsIdpFieldsToView) {
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  IdentityProviderDataPtr idp_data = CreateIdentityProviderData();
  idp_data->idp_for_display = "custom-idp.example";
  idp_data->rp_context = blink::mojom::RpContext::kSignUp;
  idp_data->idp_metadata.config_url = GURL("https://custom-idp.example/fedcm");

  EXPECT_CALL(*mock_view_ptr,
              ShowFailureDialog(
                  _, "custom-idp.example", blink::mojom::RpContext::kSignUp,
                  blink::mojom::RpMode::kPassive,
                  Field(&content::IdentityProviderMetadata::config_url,
                        GURL("https://custom-idp.example/fedcm"))))
      .WillOnce(Return(true));
  EXPECT_TRUE(controller->ShowIdpLoginPrompt(
      content::RelyingPartyData(kTopFrameEtldPlusOne, u""), idp_data,
      /*filtered_accounts=*/{}, blink::mojom::RpMode::kPassive));
}

TEST_F(ChromeDialogControllerTest, ShowErrorForwardsIdpFieldsToView) {
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  IdentityProviderDataPtr idp_data = CreateIdentityProviderData();
  idp_data->idp_for_display = "custom-idp.example";
  idp_data->rp_context = blink::mojom::RpContext::kSignUp;
  idp_data->idp_metadata.config_url = GURL("https://custom-idp.example/fedcm");
  const GURL error_url("https://custom-idp.example/error");

  EXPECT_CALL(
      *mock_view_ptr,
      ShowErrorDialog(
          _, "custom-idp.example", blink::mojom::RpContext::kSignUp,
          blink::mojom::RpMode::kActive,
          Field(&content::IdentityProviderMetadata::config_url,
                GURL("https://custom-idp.example/fedcm")),
          Optional(AllOf(
              Field(&content::IdentityCredentialTokenError::code,
                    "invalid_request"),
              Field(&content::IdentityCredentialTokenError::url, error_url)))))
      .WillOnce(Return(true));
  EXPECT_TRUE(controller->ShowError(
      content::RelyingPartyData(kTopFrameEtldPlusOne, u""), idp_data,
      content::IdentityCredentialTokenError{"invalid_request", error_url},
      blink::mojom::RpMode::kActive));
}

TEST_F(ChromeDialogControllerTest, OpenAndClosePopupForwardToView) {
  auto controller = std::make_unique<ChromeDialogController>(web_contents());
  auto mock_view = std::make_unique<NiceMock<MockAccountSelectionView>>();
  MockAccountSelectionView* mock_view_ptr = mock_view.get();
  controller->SetAccountSelectionViewForTesting(std::move(mock_view));

  const GURL popup_url("https://custom-idp.example/login");
  EXPECT_CALL(*mock_view_ptr,
              ShowModalDialog(popup_url, blink::mojom::RpMode::kActive, _))
      .WillOnce(Return(nullptr));
  controller->OpenPopup(CreateIdpPopup(popup_url.spec()),
                        blink::mojom::RpMode::kActive);

  EXPECT_CALL(*mock_view_ptr, CloseModalDialog()).Times(1);
  controller->ClosePopup();
}

}  // namespace webid
