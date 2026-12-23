// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/autofill/chrome_autofill_client.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/affiliations/affiliation_service_factory.h"
#include "chrome/browser/autofill/autofill_entity_data_manager_factory.h"
#include "chrome/browser/autofill/personal_data_manager_factory.h"
#include "chrome/browser/autofill/sms_otp_service_factory.h"
#include "chrome/browser/autofill/ui/ui_util.h"
#include "chrome/browser/personal_context/personal_context_eligibility_service_factory.h"
#include "chrome/browser/ssl/chrome_security_state_util.h"
#include "chrome/browser/ssl/stateful_ssl_host_state_delegate_factory.h"
#include "chrome/browser/ui/autofill/autofill_popup_controller_impl.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client_test_api.h"
#include "chrome/browser/ui/autofill/edit_address_profile_dialog_controller_impl.h"
#include "chrome/browser/ui/autofill/email_verifier/email_verification_controller_test_api.h"
#include "chrome/browser/ui/autofill/popup_controller_common.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/hats/hats_service.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/user_education/mock_browser_user_education_interface.h"
#include "components/autofill/content/browser/autofill_test_util.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/autofill/content/browser/test_autofill_client_injector.h"
#include "components/autofill/content/browser/test_autofill_driver_injector.h"
#include "components/autofill/content/browser/test_content_autofill_driver.h"
#include "components/autofill/core/browser/actor/actor_autofill_manager.h"
#include "components/autofill/core/browser/data_manager/autofill_ai/entity_data_manager.h"
#include "components/autofill/core/browser/data_manager/test_personal_data_manager.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile_test_api.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_instance.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type_names.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/foundations/test_autofill_manager_waiter.h"
#include "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#include "components/autofill/core/browser/integrators/one_time_tokens/gmail_otp_opt_in_result.h"
#include "components/autofill/core/browser/integrators/password_form_classification.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/test_utils/entity_data_test_util.h"
#include "components/autofill/core/browser/ui/mock_autofill_suggestion_delegate.h"
#include "components/autofill/core/browser/webdata/autofill_ai/entity_table.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service_test_helper.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/device_reauth/mock_device_auth_availability_checker.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/one_time_tokens/core/browser/fake_sms_otp_service.h"
#include "components/one_time_tokens/core/browser/one_time_token.h"
#include "components/one_time_tokens/core/browser/one_time_token_type.h"
#include "components/one_time_tokens/core/browser/util/expiring_subscription.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/personal_context/core/personal_context_eligibility_service.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/prefs/pref_service.h"
#include "components/security_interstitials/content/stateful_ssl_host_state_delegate.h"
#include "components/security_state/core/security_state.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/back_forward_cache.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/ssl_status.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/content_features.h"
#include "content/public/common/page_type.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "mojo/public/cpp/bindings/associated_receiver_set.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "net/base/net_errors.h"
#include "net/cert/cert_status_flags.h"
#include "net/cert/x509_certificate.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/android/autofill/autofill_ai_attribution_verification_sheet_bridge.h"
#include "chrome/browser/ui/android/autofill/autofill_cvc_save_message_delegate.h"
#include "chrome/browser/ui/android/autofill/autofill_save_card_bottom_sheet_bridge.h"
#include "chrome/browser/ui/android/autofill/autofill_save_card_delegate_android.h"
#include "chrome/browser/ui/android/autofill/autofill_snackbar_controller_impl.h"
#include "chrome/browser/ui/android/autofill/autofill_snackbar_type.h"
#include "chrome/browser/ui/android/autofill/email_verification_bottom_sheet_bridge.h"
#include "components/autofill/core/browser/payments/autofill_save_card_ui_info.h"
#include "components/autofill/core/browser/ui/autofill_ai/entity_attribute_update_details.h"
#include "components/autofill/core/browser/ui/autofill_tapjacking_protector.h"
#include "components/autofill/core/browser/ui/mock_autofill_tapjacking_protector.h"
#include "ui/android/test_view_android_delegate.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#else  // BUILDFLAG(IS_ANDROID)
#include "chrome/browser/account_settings/account_setting_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"  // nogncheck
#include "chrome/browser/glic/test_support/scoped_glic_provider_override.h"  // nogncheck
#include "chrome/browser/profiles/profile_attributes_init_params.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/autofill/autofill_field_promo_controller.h"
#include "chrome/browser/ui/autofill/mock_autofill_popup_controller.h"
#include "chrome/browser/ui/autofill/payments/save_card_bubble_controller_impl.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/mock_hats_service.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/task_source_info.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#endif  //   BUILDFLAG(IS_ANDROID)

namespace autofill {
namespace {

using ::autofill::test::CreateFormDataForRenderFrameHost;
using ::autofill::test::CreateTestFormField;
using ::testing::_;
using ::testing::A;
using ::testing::AllOf;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::Ge;
using ::testing::InSequence;
using ::testing::Le;
using ::testing::MockFunction;
using ::testing::NiceMock;
using ::testing::Pair;
using ::testing::Property;
using ::testing::Ref;
using ::testing::Return;
using ::testing::ReturnRef;

class MockPersonalContextEligibilityService
    : public personal_context::PersonalContextEligibilityService {
 public:
  MockPersonalContextEligibilityService() = default;
  ~MockPersonalContextEligibilityService() override = default;

  MOCK_METHOD(void, AddObserver, (Observer*), (override));
  MOCK_METHOD(void, RemoveObserver, (Observer*), (override));
  MOCK_METHOD(bool, IsInitialized, (), (const, override));
  MOCK_METHOD(personal_context::PersonalContextEligibilityState,
              GetEligibilityState,
              (),
              (override));
  MOCK_METHOD(bool, IsEligibleForEncryption, (), (const, override));
  MOCK_METHOD(
      std::optional<personal_context::PersonalContextNonEligibilityReason>,
      GetNonEligibilityReason,
      (),
      (const, override));
};

#if !BUILDFLAG(IS_ANDROID)
class MockSaveCardBubbleController : public SaveCardBubbleControllerImpl {
 public:
  explicit MockSaveCardBubbleController(content::WebContents* web_contents)
      : SaveCardBubbleControllerImpl(web_contents) {}
  ~MockSaveCardBubbleController() override = default;

  MOCK_METHOD(
      void,
      ShowConfirmationBubbleView,
      (bool,
       bool,
       std::optional<
           payments::PaymentsAutofillClient::OnConfirmationClosedCallback>),
      (override));
  MOCK_METHOD(void, HideSaveCardBubble, (), (override));
};
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
class MockAutofillFieldPromoController : public AutofillFieldPromoController {
 public:
  ~MockAutofillFieldPromoController() override = default;
  MOCK_METHOD(void, Show, (const gfx::RectF&), (override));
  MOCK_METHOD(void, Hide, (), (override));
  MOCK_METHOD(bool, IsMaybeShowing, (), (const, override));
  MOCK_METHOD(const base::Feature&, GetFeaturePromo, (), (const, override));
};
#endif  // !BUILDFLAG(IS_ANDROID)

// This test class is needed to make the constructor public.
class TestChromeAutofillClient : public ChromeAutofillClient {
 public:
  explicit TestChromeAutofillClient(content::WebContents* web_contents)
      : ChromeAutofillClient(web_contents) {}
  ~TestChromeAutofillClient() override = default;
};

class ChromeAutofillClientTest : public ChromeRenderViewHostTestHarness {
 public:
  ChromeAutofillClientTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    // Creates the AutofillDriver and AutofillManager.
    NavigateAndCommit(GURL("about:blank"));

#if !BUILDFLAG(IS_ANDROID)

    auto save_card_bubble_controller =
        std::make_unique<MockSaveCardBubbleController>(web_contents());
    const auto* user_data_key = save_card_bubble_controller->UserDataKey();
    web_contents()->SetUserData(user_data_key,
                                std::move(save_card_bubble_controller));
#endif  // !BUILDFLAG(IS_ANDROID)
  }

  void InitializePersonalContextEligibilityService() {
    personal_context_eligibility_service_ =
        static_cast<MockPersonalContextEligibilityService*>(
            PersonalContextEligibilityServiceFactory::GetInstance()
                ->SetTestingFactoryAndUse(
                    profile(),
                    base::BindRepeating([](content::BrowserContext* context)
                                            -> std::unique_ptr<KeyedService> {
                      return std::make_unique<
                          MockPersonalContextEligibilityService>();
                    })));
  }

#if !BUILDFLAG(IS_ANDROID)
  void SetUpIphForTesting(const base::Feature& feature_promo) {
    auto autofill_field_promo_controller =
        std::make_unique<MockAutofillFieldPromoController>();
    autofill_field_promo_controller_ = autofill_field_promo_controller.get();
    ON_CALL(*autofill_field_promo_controller_, IsMaybeShowing)
        .WillByDefault(Return(false));
    ON_CALL(*autofill_field_promo_controller_, GetFeaturePromo)
        .WillByDefault(ReturnRef(feature_promo));
    test_api(*client()).set_autofill_field_promo_controller(
        std::move(autofill_field_promo_controller));
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  void TearDown() override {
    // Avoid that the raw pointer becomes dangling.
#if !BUILDFLAG(IS_ANDROID)
    autofill_field_promo_controller_ = nullptr;
#endif  // !BUILDFLAG(IS_ANDROID)
    personal_context_eligibility_service_ = nullptr;
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  TestChromeAutofillClient* client() {
    return test_autofill_client_injector_[web_contents()];
  }

  TestChromeAutofillClient* client(content::WebContents* web_contents) {
    return test_autofill_client_injector_[web_contents];
  }

  ContentAutofillDriver* driver(content::RenderFrameHost* rfh) {
    return ContentAutofillDriver::GetForRenderFrameHost(rfh);
  }

  MockPersonalContextEligibilityService*
  personal_context_eligibility_service() {
    return personal_context_eligibility_service_;
  }

#if !BUILDFLAG(IS_ANDROID)
  MockAutofillFieldPromoController* autofill_field_promo_controller() {
    return autofill_field_promo_controller_;
  }
#endif  // !BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID)
  MockSaveCardBubbleController& save_card_bubble_controller() {
    return static_cast<MockSaveCardBubbleController&>(
        *SaveCardBubbleControllerImpl::FromWebContents(web_contents()));
  }
#endif  // !BUILDFLAG(IS_ANDROID)

 protected:
  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {TestingProfile::TestingFactory{
        PersonalDataManagerFactory::GetInstance(),
        base::BindRepeating(&CreateTestPersonalDataManager)}};
  }

 private:
  static std::unique_ptr<KeyedService> CreateTestPersonalDataManager(
      content::BrowserContext* context) {
    auto pdm = std::make_unique<TestPersonalDataManager>();
    pdm->test_address_data_manager().SetAutofillProfileEnabled(true);
    pdm->test_payments_data_manager().SetAutofillPaymentMethodsEnabled(true);
    pdm->test_payments_data_manager().SetAutofillWalletImportEnabled(false);
    return pdm;
  }

  test::AutofillUnitTestEnvironment autofill_environment_{
      {.disable_server_communication = true}};
#if !BUILDFLAG(IS_ANDROID)
  raw_ptr<MockAutofillFieldPromoController> autofill_field_promo_controller_;
#endif  // !BUILDFLAG(IS_ANDROID)
  raw_ptr<MockPersonalContextEligibilityService>
      personal_context_eligibility_service_;
  TestAutofillClientInjector<TestChromeAutofillClient>
      test_autofill_client_injector_;
  base::OnceCallback<void()> setup_flags_;
};

// Tests that `ClassifyAsPasswordForm()` correctly recognizes a login form on a
// single frame.
TEST_F(ChromeAutofillClientTest, ClassifiesLoginFormOnMainFrame) {
  constexpr char kUrl[] = "https://www.foo.com/login.html";

  NavigateAndCommit(GURL(kUrl));
  ContentAutofillDriver* autofill_driver = driver(main_rfh());
  ASSERT_TRUE(autofill_driver);

  FormData form = CreateFormDataForRenderFrameHost(
      *main_rfh(), {CreateTestFormField("Username", "username", "",
                                        FormControlType::kInputText),
                    CreateTestFormField("Password", "password", "",
                                        FormControlType::kInputPassword)});

  {
    TestAutofillManagerWaiter waiter(autofill_driver->GetAutofillManager(),
                                     {AutofillManagerEvent::kFormsSeen});
    autofill_driver->renderer_events().FormsSeen(/*updated_forms=*/{form},
                                                 /*removed_forms=*/{});
    ASSERT_TRUE(waiter.Wait(/*num_expected_relevant_events=*/1));
  }

  const auto expected = PasswordFormClassification{
      .type = PasswordFormClassification::Type::kLoginForm,
      .username_field = form.fields()[0].global_id(),
      .password_field = form.fields()[1].global_id()};
  EXPECT_EQ(client()->ClassifyAsPasswordForm(
                autofill_driver->GetAutofillManager(), form.global_id(),
                form.fields()[0].global_id()),
            expected);
}

// Tests that `ClassifyAsPasswordForm()` correctly recognizes a login form on
// a child frame.
TEST_F(ChromeAutofillClientTest, ClassifiesLoginFormOnChildFrame) {
  constexpr char kUrl1[] = "https://www.foo.com/login.html";
  constexpr char kUrl2[] = "https://www.foo.com/otp.html";

  NavigateAndCommit(GURL(kUrl1));
  content::RenderFrameHost* child_rfh =
      content::RenderFrameHostTester::For(main_rfh())
          ->AppendChild(std::string("child"));
  child_rfh = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL(kUrl2), child_rfh);
  ContentAutofillClient* autofill_client =
      ContentAutofillClient::FromWebContents(web_contents());
  ASSERT_TRUE(autofill_client);
  ContentAutofillDriver* main_driver = driver(main_rfh());
  ContentAutofillDriver* child_driver = driver(child_rfh);
  ASSERT_TRUE(main_driver);
  ASSERT_TRUE(child_driver);

  FormData main_form = CreateFormDataForRenderFrameHost(
      *main_rfh(), {CreateTestFormField("Search", "search", "",
                                        FormControlType::kInputText)});
  FormData child_form = CreateFormDataForRenderFrameHost(
      *child_rfh, {CreateTestFormField("Username", "username", "",
                                       FormControlType::kInputText),
                   CreateTestFormField("Password", "password", "",
                                       FormControlType::kInputPassword)});

  // Ensure that the child frame is picked up as a child frame of `main_form`.
  {
    FrameTokenWithPredecessor child_frame_information;
    child_frame_information.token = child_form.host_frame();
    main_form.set_child_frames({child_frame_information});
  }

  {
    TestAutofillManagerWaiter waiter(main_driver->GetAutofillManager(),
                                     {AutofillManagerEvent::kFormsSeen});
    main_driver->renderer_events().FormsSeen(/*updated_forms=*/{main_form},
                                             /*removed_forms=*/{});
    child_driver->renderer_events().FormsSeen(/*updated_forms=*/{child_form},
                                              /*removed_forms=*/{});
    ASSERT_TRUE(waiter.Wait(/*num_expected_relevant_events=*/2));
  }

  // The form fields in the main frame do not form a valid password form.
  EXPECT_EQ(client()->ClassifyAsPasswordForm(main_driver->GetAutofillManager(),
                                             main_form.global_id(),
                                             main_form.fields()[0].global_id()),
            PasswordFormClassification());
  // The form fields in the child frame form a login form.
  const auto expected = PasswordFormClassification{
      .type = PasswordFormClassification::Type::kLoginForm,
      .username_field = child_form.fields()[0].global_id(),
      .password_field = child_form.fields()[1].global_id()};
  EXPECT_EQ(client()->ClassifyAsPasswordForm(
                main_driver->GetAutofillManager(), main_form.global_id(),
                child_form.fields()[0].global_id()),
            expected);
}

#if !BUILDFLAG(IS_ANDROID)

TEST_F(ChromeAutofillClientTest,
       CreditCardUploadCompleted_ShowConfirmationBubbleView_CardSaved) {
  EXPECT_CALL(save_card_bubble_controller(),
              ShowConfirmationBubbleView(
                  /*card_saved=*/true, /*is_for_save_and_fill=*/true,
                  A<std::optional<payments::PaymentsAutofillClient::
                                      OnConfirmationClosedCallback>>()));
  client()->GetPaymentsAutofillClient()->CreditCardUploadCompleted(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
      /*on_confirmation_closed_callback=*/std::nullopt);
}

TEST_F(ChromeAutofillClientTest,
       CreditCardUploadCompleted_ShowConfirmationBubbleView_CardNotSaved) {
  EXPECT_CALL(save_card_bubble_controller(),
              ShowConfirmationBubbleView(
                  /*card_saved=*/false, /*is_for_save_and_fill=*/false,
                  A<std::optional<payments::PaymentsAutofillClient::
                                      OnConfirmationClosedCallback>>()));
  client()->GetPaymentsAutofillClient()->CreditCardUploadCompleted(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kPermanentFailure,
      /*on_confirmation_closed_callback=*/std::nullopt);
}

// Test that on getting client-side timeout, save card dialog is dismissed and
// confirmation dialog is not shown.
TEST_F(ChromeAutofillClientTest,
       CreditCardUploadCompleted_NoConfirmationBubbleView_OnRequestTimeout) {
  EXPECT_CALL(save_card_bubble_controller(), HideSaveCardBubble());
  EXPECT_CALL(save_card_bubble_controller(),
              ShowConfirmationBubbleView(
                  /*card_saved=*/false, /*is_for_save_and_fill=*/false,
                  A<std::optional<payments::PaymentsAutofillClient::
                                      OnConfirmationClosedCallback>>()))
      .Times(0);
  client()->GetPaymentsAutofillClient()->CreditCardUploadCompleted(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kClientSideTimeout,
      /*on_confirmation_closed_callback=*/std::nullopt);
}

TEST_F(ChromeAutofillClientTest, AutofillFieldIPH_NotShownByPromoController) {
  SetUpIphForTesting(feature_engagement::kIPHAutofillAiValuablesFeature);

  EXPECT_CALL(*autofill_field_promo_controller(), IsMaybeShowing)
      .WillRepeatedly(Return(false));

  EXPECT_FALSE(client()->ShowAutofillFieldIphForFeature(
      FormFieldData{}, AutofillClient::IphFeature::kAutofillAi));
}

TEST_F(ChromeAutofillClientTest, AutofillFieldIPH_IsShown) {
  SetUpIphForTesting(feature_engagement::kIPHAutofillAiValuablesFeature);

  InSequence sequence;
  EXPECT_CALL(*autofill_field_promo_controller(), IsMaybeShowing)
      .WillOnce(Return(false));
  EXPECT_CALL(*autofill_field_promo_controller(), Show);
  EXPECT_CALL(*autofill_field_promo_controller(), IsMaybeShowing)
      .WillOnce(Return(true));

  EXPECT_TRUE(client()->ShowAutofillFieldIphForFeature(
      FormFieldData{}, AutofillClient::IphFeature::kAutofillAi));
}

TEST_F(ChromeAutofillClientTest, AutofillImprovedPredictionsIPH_IsShown) {
  SetUpIphForTesting(feature_engagement::kIPHAutofillAiValuablesFeature);

  InSequence sequence;
  EXPECT_CALL(*autofill_field_promo_controller(), IsMaybeShowing)
      .WillOnce(Return(false));
  EXPECT_CALL(*autofill_field_promo_controller(), Show);
  EXPECT_CALL(*autofill_field_promo_controller(), IsMaybeShowing)
      .WillOnce(Return(true));

  EXPECT_TRUE(client()->ShowAutofillFieldIphForFeature(
      FormFieldData{}, AutofillClient::IphFeature::kAutofillAi));
}

TEST_F(ChromeAutofillClientTest, AutofillWalletDirectOffersFieldIPH_IsShown) {
  SetUpIphForTesting(feature_engagement::kIPHAutofillWalletDirectOffersFeature);

  InSequence sequence;
  EXPECT_CALL(*autofill_field_promo_controller(), IsMaybeShowing)
      .WillOnce(Return(false));
  EXPECT_CALL(*autofill_field_promo_controller(), Show);
  EXPECT_CALL(*autofill_field_promo_controller(), IsMaybeShowing)
      .WillOnce(Return(true));

  EXPECT_TRUE(client()->ShowAutofillFieldIphForFeature(
      FormFieldData{}, AutofillClient::IphFeature::kWalletDirectOffers));
}

TEST_F(ChromeAutofillClientTest,
       AutofillFieldIPH_HideOnShowAutofillSuggestions) {
  SetUpIphForTesting(feature_engagement::kIPHAutofillAiValuablesFeature);
  auto delegate = std::make_unique<MockAutofillSuggestionDelegate>();

  EXPECT_CALL(*autofill_field_promo_controller(), Hide);
  client()->ShowAutofillSuggestions(AutofillClient::PopupOpenArgs(),
                                    delegate->GetWeakPtr());

  // Showing the Autofill Popup is an asynchronous task.
  task_environment()->RunUntilIdle();

  testing::Mock::VerifyAndClearExpectations(autofill_field_promo_controller());
}

TEST_F(ChromeAutofillClientTest,
       ShowAutofillSuggestions_AbortsIfQueriedFieldChanges) {
  testing::NiceMock<MockAutofillPopupController> mock_controller;
  ON_CALL(mock_controller, MayRecycle).WillByDefault(Return(true));
  test_api(*client()).set_suggestion_controller(mock_controller.GetWeakPtr());
  auto delegate = std::make_unique<MockAutofillSuggestionDelegate>();

  FieldGlobalId field1(LocalFrameToken(base::UnguessableToken::Create()),
                       FieldRendererId(1));
  FieldGlobalId field2(LocalFrameToken(base::UnguessableToken::Create()),
                       FieldRendererId(2));

  ON_CALL(*delegate, GetQueriedFieldId).WillByDefault(Return(field1));

  // Because ShowAutofillSuggestionsImpl() early-returns upon detecting a
  // queried field mismatch (field2 != field1), it aborts before creating or
  // showing an AutofillSuggestionController. Thus, no popup session is
  // created and mock_controller.Show() must not be called (0 times).
  EXPECT_CALL(mock_controller, Show).Times(0);

  client()->ShowAutofillSuggestions(AutofillClient::PopupOpenArgs(),
                                    delegate->GetWeakPtr());

  ON_CALL(*delegate, GetQueriedFieldId).WillByDefault(Return(field2));

  {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  testing::Mock::VerifyAndClearExpectations(&mock_controller);

  // When the queried field ID matches (field2 == field2),
  // ShowAutofillSuggestionsImpl() passes the guard check and proceeds to
  // reuse mock_controller and call Show().
  EXPECT_CALL(mock_controller, Show);

  client()->ShowAutofillSuggestions(AutofillClient::PopupOpenArgs(),
                                    delegate->GetWeakPtr());

  {
    base::RunLoop run_loop;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }
}

class MockContentAutofillDriver : public TestContentAutofillDriver {
 public:
  using TestContentAutofillDriver::TestContentAutofillDriver;
  ~MockContentAutofillDriver() override = default;

  MOCK_METHOD(void,
              TriggerFormExtractionInAllFrames,
              (bool, base::OnceCallback<void(bool)>),
              (override));
};

class ChromeAutofillClientTestWithMockWindow : public ChromeAutofillClientTest {
 public:
  ChromeAutofillClientTestWithMockWindow() {
    scoped_feature_list_.InitWithFeatures(
        {features::kAutofillActorMode,
         ::features::kLazyKeyedServiceInstantiation},
        {});
    driver_injector_ = std::make_unique<
        TestAutofillDriverInjector<MockContentAutofillDriver>>();
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    TestingProfile::TestingFactories factories =
        ChromeAutofillClientTest::GetTestingFactories();
    // Register the fake actor service before any tabs are added, so that
    // any TabFeatures created (including the first tab) use the fake service
    // instead of creating a real one that gets destroyed later.
    factories.push_back(
        {actor::ActorKeyedServiceFactory::GetInstance(),
         base::BindRepeating([](content::BrowserContext* context)
                                 -> std::unique_ptr<KeyedService> {
           return std::make_unique<actor::ActorKeyedServiceFake>(
               Profile::FromBrowserContext(context));
         })});
    return factories;
  }

  void SetUp() override {
    profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager_->SetUp());

    ChromeAutofillClientTest::SetUp();

    // Register the testing profile in the profile attributes storage.
    ProfileAttributesInitParams params;
    params.profile_path = profile()->GetPath();
    params.profile_name = u"Test Profile";
    profile_manager_->profile_attributes_storage()->AddProfile(
        std::move(params));

    SetUpMockTabAndWindow(
        base::BindRepeating(
            &ChromeAutofillClientTestWithMockWindow::web_contents,
            base::Unretained(this)),
        profile(), main_mocks_);
  }

  void TearDown() override {
    driver_injector_.reset();
    ChromeAutofillClientTest::TearDown();
    profile_manager_.reset();
  }

  tabs::MockTabInterface& mock_tab_interface() { return main_mocks_.mock_tab; }
  MockBrowserWindowInterface& mock_browser_window_interface() {
    return main_mocks_.mock_window;
  }
  ui::UnownedUserDataHost& unowned_user_data_host() {
    return main_mocks_.user_data_host;
  }

  glic::MockGlicKeyedService* SetUpMockGlicKeyedService() {
    scoped_glic_bypass_.emplace();
    glic::GlicKeyedServiceFactory::GetInstance()->SetTestingFactory(
        profile(),
        base::BindRepeating(
            [](glic::GlicProfileManager* glic_profile_manager,
               content::BrowserContext* context)
                -> std::unique_ptr<KeyedService> {
              Profile* profile = Profile::FromBrowserContext(context);
              return std::make_unique<glic::MockGlicKeyedService>(
                  context, IdentityManagerFactory::GetForProfile(profile),
                  TestingBrowserProcess::GetGlobal()->profile_manager(),
                  glic_profile_manager,
                  /*contextual_cueing_service=*/nullptr,
                  /*actor_keyed_service=*/nullptr);
            },
            &glic_profile_manager_));
    return static_cast<glic::MockGlicKeyedService*>(
        glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                           /*create=*/true));
  }

 protected:
  struct TabAndWindowMocks {
    tabs::MockTabInterface mock_tab;
    MockBrowserWindowInterface mock_window;
    ui::UnownedUserDataHost user_data_host;
    base::WeakPtrFactory<tabs::MockTabInterface> mock_tab_weak_factory{
        &mock_tab};
  };

  void SetUpMockTabAndWindow(
      base::RepeatingCallback<content::WebContents*()> web_contents_callback,
      Profile* profile,
      TabAndWindowMocks& mocks) {
    ON_CALL(mocks.mock_tab, GetContents())
        .WillByDefault(
            [web_contents_callback]() { return web_contents_callback.Run(); });
    ON_CALL(mocks.mock_tab, GetProfile()).WillByDefault(Return(profile));
    ON_CALL(mocks.mock_tab, GetBrowserWindowInterface())
        .WillByDefault(Return(&mocks.mock_window));
    ON_CALL(mocks.mock_tab, GetTabHandle())
        .WillByDefault(Return(mocks.mock_tab.GetHandle().raw_value()));

    ON_CALL(mocks.mock_window, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(mocks.user_data_host));
    ON_CALL(mocks.mock_window, GetProfile()).WillByDefault(Return(profile));

    tabs::TabLookupFromWebContents::CreateForWebContents(
        web_contents_callback.Run(), &mocks.mock_tab);

    ON_CALL(mocks.mock_tab, GetWeakPtr())
        .WillByDefault(Return(mocks.mock_tab_weak_factory.GetWeakPtr()));
  }

  std::unique_ptr<TestAutofillDriverInjector<MockContentAutofillDriver>>
      driver_injector_;

 private:
  TabAndWindowMocks main_mocks_;
  glic::GlicProfileManager glic_profile_manager_;
  std::unique_ptr<TestingProfileManager> profile_manager_;
  std::optional<glic::GlicEnabling::ScopedBypassEnablementChecksForTesting>
      scoped_glic_bypass_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(ChromeAutofillClientTestWithMockWindow,
       AutofillFieldIPH_NotifyFeatureUsed) {
  MockBrowserUserEducationInterface mock_user_education(
      &mock_browser_window_interface());

  EXPECT_CALL(mock_user_education,
              NotifyFeaturePromoFeatureUsed(
                  Ref(feature_engagement::kIPHAutofillAiValuablesFeature),
                  FeaturePromoFeatureUsedAction::kClosePromoIfPresent));
  client()->NotifyIphFeatureUsed(AutofillClient::IphFeature::kAutofillAi);
}

TEST_F(ChromeAutofillClientTestWithMockWindow,
       AutofillWalletDirectOffersFieldIPH_NotifyFeatureUsed) {
  MockBrowserUserEducationInterface mock_user_education(
      &mock_browser_window_interface());

  EXPECT_CALL(
      mock_user_education,
      NotifyFeaturePromoFeatureUsed(
          Ref(feature_engagement::kIPHAutofillWalletDirectOffersFeature),
          FeaturePromoFeatureUsedAction::kClosePromoIfPresent));
  client()->NotifyIphFeatureUsed(
      AutofillClient::IphFeature::kWalletDirectOffers);
}

// Like `ChromeAutofillClientTestWithMockWindow`, but the profile is latched to
// Gemini Enterprise.
class ChromeAutofillClientGeminiEnterpriseTest
    : public ChromeAutofillClientTestWithMockWindow {
 private:
  glic::ScopedGlicProviderOverride provider_override_{
      glic::GlicProvider::kGeminiEnterprise};
};

// Gemini Enterprise consent isn't reported to Autofill as Gemini in Chrome
// consent.
TEST_F(ChromeAutofillClientGeminiEnterpriseTest, GlicConsentNotReported) {
  glic::MockGlicKeyedService* mock_glic_service = SetUpMockGlicKeyedService();
  ASSERT_TRUE(mock_glic_service);
  mock_glic_service->enabling().SetCompletedFre(
      glic::prefs::FreStatus::kCompleted);
  ASSERT_TRUE(glic::GlicEnabling::HasConsentedForProfile(profile()));

  EXPECT_FALSE(client()->IsGlicConsented());
}

// Tests that `OnActorTaskStateChange` calls `TriggerFormExtractionInAllFrames`
// when a new task gets assigned.
TEST_F(ChromeAutofillClientTestWithMockWindow,
       OnActorTaskStateChange_ReparseForms) {
  actor::ActorKeyedServiceFake* actor_service =
      static_cast<actor::ActorKeyedServiceFake*>(
          actor::ActorKeyedService::Get(profile()));
  ASSERT_TRUE(actor_service);

  MockContentAutofillDriver* mock_driver = (*driver_injector_)[web_contents()];
  ASSERT_TRUE(mock_driver);

  actor::TaskId task_id = actor_service->CreateTaskForTesting();
  actor::ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);

  // Associate the active tab with the task.
  actor_service->GetSurfaceRegistry().OnTabCreated(mock_tab_interface());
  task->AddActorSurface(
      actor::ActorSurfaceHandle::From(mock_tab_interface().GetHandle()),
      /*stop_task_on_detach=*/true, base::DoNothing());

  EXPECT_FALSE(client()->IsTabInActorMode());

  MockFunction<void()> check;
  {
    InSequence s;
    // First call (assignment) triggers `TriggerFormExtractionInAllFrames()`
    // with actor mode already enabled.
    EXPECT_CALL(*mock_driver,
                TriggerFormExtractionInAllFrames(/*force=*/true, _))
        .WillOnce([this]() { EXPECT_TRUE(client()->IsTabInActorMode()); });
    EXPECT_CALL(check, Call);
    // Second call (no new task) does not trigger
    // `TriggerFormExtractionInAllFrames()`.
    EXPECT_CALL(*mock_driver, TriggerFormExtractionInAllFrames).Times(0);
  }

  actor_service->NotifyTaskStateChanged(*task);
  EXPECT_TRUE(client()->IsTabInActorMode());
  check.Call();
  actor_service->NotifyTaskStateChanged(*task);
}

// Tests that `OnActorTaskStateChange()` tracks whether the user controls the
// task, so that user fills during a pause are not logged as critical actions.
TEST_F(ChromeAutofillClientTestWithMockWindow,
       OnActorTaskStateChange_TracksUserControl) {
  actor::ActorKeyedServiceFake* actor_service =
      static_cast<actor::ActorKeyedServiceFake*>(
          actor::ActorKeyedService::Get(profile()));
  ASSERT_TRUE(actor_service);

  MockContentAutofillDriver* mock_driver = (*driver_injector_)[web_contents()];
  ASSERT_TRUE(mock_driver);
  EXPECT_CALL(*mock_driver, TriggerFormExtractionInAllFrames)
      .Times(::testing::AnyNumber());

  actor::TaskId task_id = actor_service->CreateTaskForTesting();
  actor::ActorTask* task = actor_service->GetTask(task_id);
  ASSERT_TRUE(task);

  // Associate the active tab with the task.
  actor_service->GetSurfaceRegistry().OnTabCreated(mock_tab_interface());
  task->AddActorSurface(
      actor::ActorSurfaceHandle::From(mock_tab_interface().GetHandle()),
      /*stop_task_on_detach=*/true, base::DoNothing());

  actor_service->NotifyTaskStateChanged(*task);
  ASSERT_TRUE(client()->GetActorAutofillManager()->active_actor_task());
  EXPECT_FALSE(client()
                   ->GetActorAutofillManager()
                   ->active_actor_task()
                   ->is_under_user_control);

  // The user takes over.
  actor_service->PauseTaskForTesting(task_id, /*from_actor=*/false);
  actor_service->NotifyTaskStateChanged(*task);
  ASSERT_TRUE(client()->GetActorAutofillManager()->active_actor_task());
  EXPECT_TRUE(client()
                  ->GetActorAutofillManager()
                  ->active_actor_task()
                  ->is_under_user_control);
  EXPECT_TRUE(client()->IsTabInActorMode());
}

class ChromeAutofillClientActorCriticalActionLoggingTest
    : public ChromeAutofillClientTestWithMockWindow {
 protected:
  // Starts a task with `source_info` and `options`, adds it to the tab, and
  // notifies the client about the task state.
  void StartTaskOnTab(const actor::TaskSourceInfo& source_info,
                      actor::ActorTaskOptions options = {}) {
    auto* actor_service = static_cast<actor::ActorKeyedServiceFake*>(
        actor::ActorKeyedService::Get(profile()));
    ASSERT_TRUE(actor_service);

    MockContentAutofillDriver* mock_driver =
        (*driver_injector_)[web_contents()];
    ASSERT_TRUE(mock_driver);
    EXPECT_CALL(*mock_driver, TriggerFormExtractionInAllFrames)
        .Times(::testing::AnyNumber());

    actor::TaskId task_id =
        actor_service->CreateTaskForTesting(source_info, std::move(options));
    actor::ActorTask* task = actor_service->GetTask(task_id);
    ASSERT_TRUE(task);
    actor_service->GetSurfaceRegistry().OnTabCreated(mock_tab_interface());
    task->AddActorSurface(
        actor::ActorSurfaceHandle::From(mock_tab_interface().GetHandle()),
        /*stop_task_on_detach=*/true, base::DoNothing());

    actor_service->NotifyTaskStateChanged(*task);
  }

  std::optional<ActorAutofillManager::ActorTaskInfo> active_actor_task() {
    return client()->GetActorAutofillManager()->active_actor_task();
  }
};

// Tests that `OnActorTaskStateChange()` marks a Glic task as one whose fills
// are logged as critical actions.
TEST_F(ChromeAutofillClientActorCriticalActionLoggingTest,
       OnActorTaskStateChange_GlicTaskLogsCriticalActions) {
  StartTaskOnTab(actor::TaskSourceInfo(
      actor::TaskSourceInfo::Client::kGlic,
      actor::TaskSourceInfo::Conversation{
          actor::TaskSourceInfo::Conversation::Provider::kGemini,
          "conversation-123"}));

  ASSERT_TRUE(active_actor_task());
  EXPECT_TRUE(active_actor_task()->should_log_critical_actions);
}

// Tests that `OnActorTaskStateChange()` marks a task from an unsupported
// source (e.g. a non-Glic task) as one whose fills are not logged as critical
// actions, while the tab stays in actor mode.
TEST_F(ChromeAutofillClientActorCriticalActionLoggingTest,
       OnActorTaskStateChange_UnsupportedTaskSourceDoesNotLogCriticalActions) {
  StartTaskOnTab(
      actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kExperimentalActor));

  ASSERT_TRUE(active_actor_task());
  EXPECT_FALSE(active_actor_task()->should_log_critical_actions);
  EXPECT_TRUE(client()->IsTabInActorMode());
}

// Tests that `OnActorTaskStateChange()` marks a Glic task that skips history
// recording as one whose fills are not logged as critical actions.
TEST_F(
    ChromeAutofillClientActorCriticalActionLoggingTest,
    OnActorTaskStateChange_SkipHistoryRecordingDisablesCriticalActionLogging) {
  actor::ActorTaskOptions options;
  options.skip_history_recording = true;
  StartTaskOnTab(actor::TaskSourceInfo(
                     actor::TaskSourceInfo::Client::kGlic,
                     actor::TaskSourceInfo::Conversation{
                         actor::TaskSourceInfo::Conversation::Provider::kGemini,
                         "conversation-123"}),
                 std::move(options));

  ASSERT_TRUE(active_actor_task());
  EXPECT_FALSE(active_actor_task()->should_log_critical_actions);
}

TEST_F(ChromeAutofillClientActorCriticalActionLoggingTest,
       OnActorTaskStateChange_ReadsConversationIdFromTaskSourceInfo) {
  StartTaskOnTab(actor::TaskSourceInfo(
      actor::TaskSourceInfo::Client::kGlic,
      actor::TaskSourceInfo::Conversation{
          actor::TaskSourceInfo::Conversation::Provider::kGemini,
          "conversation-123"}));

  ASSERT_TRUE(active_actor_task());
  EXPECT_EQ(active_actor_task()->conversation_id, "conversation-123");
}

TEST_F(ChromeAutofillClientActorCriticalActionLoggingTest,
       OnActorTaskStateChange_LeavesConversationIdEmptyWhenUnset) {
  StartTaskOnTab(actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kGlic));

  ASSERT_TRUE(active_actor_task());
  EXPECT_TRUE(active_actor_task()->conversation_id.empty());
}

TEST_F(
    ChromeAutofillClientActorCriticalActionLoggingTest,
    OnActorTaskStateChange_BrowserActuatorTaskWithConversationLogsCriticalActions) {
  StartTaskOnTab(actor::TaskSourceInfo(
      actor::TaskSourceInfo::Client::kBrowserActuator,
      actor::TaskSourceInfo::Conversation{
          actor::TaskSourceInfo::Conversation::Provider::kGemini,
          "conversation-123"}));

  ASSERT_TRUE(active_actor_task());
  EXPECT_TRUE(active_actor_task()->should_log_critical_actions);
}

TEST_F(
    ChromeAutofillClientActorCriticalActionLoggingTest,
    OnActorTaskStateChange_BrowserActuatorTaskWithoutConversationDisablesCriticalActionLogging) {
  StartTaskOnTab(
      actor::TaskSourceInfo(actor::TaskSourceInfo::Client::kBrowserActuator));

  ASSERT_TRUE(active_actor_task());
  EXPECT_FALSE(active_actor_task()->should_log_critical_actions);
}

TEST_F(
    ChromeAutofillClientActorCriticalActionLoggingTest,
    OnActorTaskStateChange_BrowserActuatorSkipHistoryRecordingDisablesCriticalActionLogging) {
  actor::ActorTaskOptions options;
  options.skip_history_recording = true;
  StartTaskOnTab(actor::TaskSourceInfo(
                     actor::TaskSourceInfo::Client::kBrowserActuator,
                     actor::TaskSourceInfo::Conversation{
                         actor::TaskSourceInfo::Conversation::Provider::kGemini,
                         "conversation-123"}),
                 std::move(options));

  ASSERT_TRUE(active_actor_task());
  EXPECT_FALSE(active_actor_task()->should_log_critical_actions);
}

// Tests that `OnActorTaskStateChange()` on a page without a tab (a headless
// actor page) only picks up tasks that act on that page.
TEST_F(ChromeAutofillClientTestWithMockWindow,
       OnActorTaskStateChange_HeadlessPageIgnoresTasksOnOtherPages) {
  actor::ActorKeyedServiceFake* actor_service =
      static_cast<actor::ActorKeyedServiceFake*>(
          actor::ActorKeyedService::Get(profile()));
  ASSERT_TRUE(actor_service);

  actor::ScopedHeadlessActorSurface headless =
      actor_service->CreateHeadlessActorSurface();
  const actor::ActorSurfaceHandle headless_handle =
      headless.actor_surface_handle();
  content::WebContents* headless_contents =
      headless_handle.Get()->GetWebContents();
  TestChromeAutofillClient* headless_client = client(headless_contents);
  ASSERT_TRUE(headless_client);
  ASSERT_FALSE(tabs::TabInterface::MaybeGetFromContents(headless_contents));

  // A task acting on the tab must not put the headless page in actor mode.
  actor::TaskId tab_task_id = actor_service->CreateTaskForTesting();
  actor::ActorTask* tab_task = actor_service->GetTask(tab_task_id);
  ASSERT_TRUE(tab_task);
  actor_service->GetSurfaceRegistry().OnTabCreated(mock_tab_interface());
  tab_task->AddActorSurface(
      actor::ActorSurfaceHandle::From(mock_tab_interface().GetHandle()),
      /*stop_task_on_detach=*/true, base::DoNothing());
  actor_service->NotifyTaskStateChanged(*tab_task);

  EXPECT_TRUE(client()->IsTabInActorMode());
  EXPECT_FALSE(headless_client->IsTabInActorMode());

  // A task acting on the headless page puts it in actor mode.
  actor::TaskId headless_task_id = actor_service->CreateTaskForTesting();
  actor::ActorTask* headless_task = actor_service->GetTask(headless_task_id);
  ASSERT_TRUE(headless_task);
  headless_task->AddActorSurface(headless_handle,
                                 /*stop_task_on_detach=*/false,
                                 base::DoNothing());
  actor_service->NotifyTaskStateChanged(*headless_task);

  ASSERT_TRUE(headless_client->GetActorAutofillManager()->active_actor_task());
  EXPECT_EQ(
      headless_client->GetActorAutofillManager()->active_actor_task()->task_id,
      headless_task_id);
  EXPECT_EQ(client()->GetActorAutofillManager()->active_actor_task()->task_id,
            tab_task_id);
}

// Tests that `IsActorTaskActive()` is true only while an actor task controls
// the tab, unlike `IsTabInActorMode()`, which stays true during user control.
TEST_F(ChromeAutofillClientTestWithMockWindow,
       IsActorTaskActive_TracksActorControl) {
  auto* actor_service = static_cast<actor::ActorKeyedServiceFake*>(
      actor::ActorKeyedService::Get(profile()));
  ASSERT_TRUE(actor_service);
  EXPECT_CALL(*(*driver_injector_)[web_contents()],
              TriggerFormExtractionInAllFrames)
      .Times(::testing::AnyNumber());

  EXPECT_FALSE(client()->IsActorTaskActive());

  actor::ActorTask* task =
      actor_service->GetTask(actor_service->CreateTaskForTesting());
  ASSERT_TRUE(task);
  actor_service->GetSurfaceRegistry().OnTabCreated(mock_tab_interface());
  task->AddActorSurface(
      actor::ActorSurfaceHandle::From(mock_tab_interface().GetHandle()),
      /*stop_task_on_detach=*/true, base::DoNothing());
  EXPECT_TRUE(client()->IsActorTaskActive());

  // The actor keeps control while waiting on the user, e.g. for a side-panel
  // confirmation.
  task->Interrupt(/*retain_user_control=*/false);
  EXPECT_TRUE(client()->IsActorTaskActive());
  task->Uninterrupt(std::nullopt);

  task->Interrupt(/*retain_user_control=*/true);
  EXPECT_FALSE(client()->IsActorTaskActive());

  task->Pause(/*from_actor=*/false);
  EXPECT_FALSE(client()->IsActorTaskActive());
  EXPECT_TRUE(client()->IsTabInActorMode());

  task->Resume();
  EXPECT_TRUE(client()->IsActorTaskActive());

  task->Pause(/*from_actor=*/true);
  EXPECT_FALSE(client()->IsActorTaskActive());

  actor_service->StopTask(task->id(),
                          actor::ActorTask::StoppedReason::kTaskComplete);
  EXPECT_FALSE(client()->IsActorTaskActive());
}

#endif  //  !BUILDFLAG(IS_ANDROID)

// Tests that if there is no enablement service available to the profile, client
// defaults to kDisabledNotEligible state.
TEST_F(ChromeAutofillClientTest, GetPersonalContextEligibilityState_NoService) {
  EXPECT_EQ(
      client()->GetPersonalContextEligibilityState(),
      personal_context::PersonalContextEligibilityState::kDisabledNotEligible);
}

// Tests that the client correctly pipes the state from the enablement service.
TEST_F(ChromeAutofillClientTest, GetPersonalContextEligibilityState_HappyPath) {
  InitializePersonalContextEligibilityService();

  EXPECT_CALL(*personal_context_eligibility_service(), GetEligibilityState())
      .WillRepeatedly(
          Return(personal_context::PersonalContextEligibilityState::kEligible));
  EXPECT_EQ(client()->GetPersonalContextEligibilityState(),
            personal_context::PersonalContextEligibilityState::kEligible);
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(ChromeAutofillClientTest, HideSuggestions_ProductFilter) {
  testing::NiceMock<MockAutofillPopupController> mock_controller;
  ON_CALL(mock_controller, GetMainFillingProduct)
      .WillByDefault(Return(FillingProduct::kAddress));
  test_api(*client()).set_suggestion_controller(mock_controller.GetWeakPtr());

  // Attempt to hide with a non-matching product filter should be ignored.
  EXPECT_CALL(mock_controller, Hide).Times(0);
  client()->HideSuggestions(SuggestionHidingReason::kAcceptSuggestion,
                            FillingProduct::kPassword);
  testing::Mock::VerifyAndClearExpectations(&mock_controller);

  // Attempt to hide with a matching product filter should succeed.
  EXPECT_CALL(mock_controller, Hide(SuggestionHidingReason::kAcceptSuggestion));
  client()->HideSuggestions(SuggestionHidingReason::kAcceptSuggestion,
                            FillingProduct::kAddress);
}

TEST_F(ChromeAutofillClientTest,
       UpdateAutofillDataListValues_FrameTokenFilter) {
  LocalFrameToken token1(base::UnguessableToken::Create());
  LocalFrameToken token2(base::UnguessableToken::Create());

  testing::NiceMock<MockAutofillPopupController> mock_controller;
  mock_controller.set_anchor_frame_token(token1);

  test_api(*client()).set_suggestion_controller(mock_controller.GetWeakPtr());

  std::vector<SelectOption> options = {{.value = u"val", .text = u"txt"}};

  // Attempt to update with a non-matching frame token should be ignored.
  EXPECT_CALL(mock_controller, UpdateDataListValues).Times(0);
  client()->UpdateAutofillDataListValues(token2, options);
  testing::Mock::VerifyAndClearExpectations(&mock_controller);

  // Attempt to update with a matching frame token should succeed.
  EXPECT_CALL(
      mock_controller,
      UpdateDataListValues(ElementsAre(Field(&SelectOption::value, u"val"))));
  client()->UpdateAutofillDataListValues(token1, options);
}

// Tests that no suggestions are shown if their delegate is destroyed before
// the asynchronous task that shows them runs.
TEST_F(ChromeAutofillClientTest,
       ShowAutofillSuggestions_AbortsIfDelegateIsDestroyed) {
  NiceMock<MockAutofillPopupController> previous_controller;
  test_api(*client()).set_suggestion_controller(
      previous_controller.GetWeakPtr());
  auto delegate = std::make_unique<MockAutofillSuggestionDelegate>();
  client()->ShowAutofillSuggestions(AutofillClient::PopupOpenArgs(),
                                    delegate->GetWeakPtr());
  delegate.reset();

  // The previous popup is neither recycled nor replaced.
  EXPECT_CALL(previous_controller, MayRecycle).Times(0);
  EXPECT_CALL(previous_controller, Hide).Times(0);
  task_environment()->RunUntilIdle();
  EXPECT_EQ(test_api(*client()).suggestion_controller().get(),
            &previous_controller);
}

// Tests that `Show()` is not called if recycling the previous controller
// re-entrantly hides and invalidates it.
TEST_F(ChromeAutofillClientTest,
       ShowAutofillSuggestions_AbortsIfRecyclingInvalidatesController) {
  NiceMock<MockAutofillPopupController> previous_controller;
  test_api(*client()).set_suggestion_controller(
      previous_controller.GetWeakPtr());
  NiceMock<MockAutofillSuggestionDelegate> delegate;

  EXPECT_CALL(previous_controller, MayRecycle).WillOnce(Return(true));
  EXPECT_CALL(previous_controller, Recycle).WillOnce([&] {
    previous_controller.InvalidateWeakPtrs();
  });
  EXPECT_CALL(previous_controller, Show).Times(0);

  client()->ShowAutofillSuggestions(AutofillClient::PopupOpenArgs(),
                                    delegate.GetWeakPtr());
  task_environment()->RunUntilIdle();
  EXPECT_FALSE(test_api(*client()).suggestion_controller());
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(ChromeAutofillClientTest, IsAutofillProfileEnabled_BlockedByPolicy) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillEnableAutofillSettingsEnterprisePolicy);
  NavigateAndCommit(GURL("https://example.com"));

  EXPECT_TRUE(client()->IsAutofillProfileEnabled());

  profile()->GetPrefs()->Set(
      prefs::kAutofillTypesBlocked,
      base::test::ParseJson(
          R"([{"url_pattern": "https://example.com", "blocked_types": ["contact_info"]}])"));

  EXPECT_FALSE(client()->IsAutofillProfileEnabled());
}
// Tests that IsAutofillEnabled correctly returns false when all active autofill
// types (including AI data types) are globally blocked by enterprise policy.
TEST_F(ChromeAutofillClientTest, IsAutofillEnabled_BlockedByPolicy) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillEnableAutofillSettingsEnterprisePolicy);
  NavigateAndCommit(GURL("https://example.com"));

  // Disable profile and payments so IsAutofillEnabled depends on the AI types.
  profile()->GetPrefs()->SetBoolean(prefs::kAutofillProfileEnabled, false);
  profile()->GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled, false);

  // Enable the AI types.
  profile()->GetPrefs()->SetBoolean(prefs::kAutofillAiIdentityEntitiesEnabled,
                                    true);
  profile()->GetPrefs()->SetBoolean(prefs::kAutofillAiTravelEntitiesEnabled,
                                    true);
  profile()->GetPrefs()->SetBoolean(prefs::kAutofillAiShoppingEntitiesEnabled,
                                    true);

  EXPECT_TRUE(client()->IsAutofillEnabled());

  // Block only identity docs.
  profile()->GetPrefs()->Set(
      prefs::kAutofillTypesBlocked,
      base::test::ParseJson(
          R"([{"url_pattern": "https://example.com", "blocked_types": ["identity_docs"]}])"));
  // Still true because travel and shopping are enabled.
  EXPECT_TRUE(client()->IsAutofillEnabled());

  // Block identity docs and travel.
  profile()->GetPrefs()->Set(
      prefs::kAutofillTypesBlocked,
      base::test::ParseJson(
          R"([{"url_pattern": "https://example.com", "blocked_types": ["identity_docs", "travel"]}])"));
  EXPECT_TRUE(client()->IsAutofillEnabled());

  // Block all three.
  profile()->GetPrefs()->Set(
      prefs::kAutofillTypesBlocked,
      base::test::ParseJson(
          R"([{"url_pattern": "https://example.com", "blocked_types": ["identity_docs", "travel", "shopping"]}])"));
  EXPECT_FALSE(client()->IsAutofillEnabled());
}

// Tests that IsAutofillEnabled does not consider AI data types when the
// enterprise policy feature flag is disabled, strictly adhering to the original
// behavior.
TEST_F(ChromeAutofillClientTest,
       IsAutofillEnabled_AiTypesGatedByEnterprisePolicyFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillEnableAutofillSettingsEnterprisePolicy);

  // Disable profile and payments so IsAutofillEnabled depends on the AI types.
  profile()->GetPrefs()->SetBoolean(prefs::kAutofillProfileEnabled, false);
  profile()->GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled, false);

  // Enable the AI types.
  profile()->GetPrefs()->SetBoolean(prefs::kAutofillAiIdentityEntitiesEnabled,
                                    true);
  profile()->GetPrefs()->SetBoolean(prefs::kAutofillAiTravelEntitiesEnabled,
                                    true);
  profile()->GetPrefs()->SetBoolean(prefs::kAutofillAiShoppingEntitiesEnabled,
                                    true);

  // If the enterprise policy flag is OFF, IsAutofillEnabled does not check AI
  // types.
  EXPECT_FALSE(client()->IsAutofillEnabled());
}

// Tests that IsAutofillEnabled returns true if only offers and loyalty cards
// are enabled, and false once they are blocked.
TEST_F(ChromeAutofillClientTest,
       IsAutofillEnabled_OnlyOffersAndLoyaltyCardsEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kAutofillEnableOffersAndLoyaltyCardsSettings},
      {features::kAutofillEnableAutofillSettingsEnterprisePolicy});
  NavigateAndCommit(GURL("https://example.com"));

  // Disable profile and payments so IsAutofillEnabled depends on offers and
  // loyalty cards.
  profile()->GetPrefs()->SetBoolean(prefs::kAutofillProfileEnabled, false);
  profile()->GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled, false);
  profile()->GetPrefs()->SetBoolean(
      prefs::kAutofillOffersAndLoyaltyCardsEnabled, true);
  EXPECT_TRUE(client()->IsAutofillEnabled());

  // The user turns off offers and loyalty cards.
  profile()->GetPrefs()->SetBoolean(
      prefs::kAutofillOffersAndLoyaltyCardsEnabled, false);
  EXPECT_FALSE(client()->IsAutofillEnabled());
}

// Tests that IsAutofillEnabled returns false if offers and loyalty cards are
// blocked by the legacy AutofillCreditCardEnabled policy.
TEST_F(ChromeAutofillClientTest,
       IsAutofillEnabled_OffersAndLoyaltyCardsBlockedByCreditCardPolicy) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kAutofillEnableOffersAndLoyaltyCardsSettings},
      {features::kAutofillEnableAutofillSettingsEnterprisePolicy});
  NavigateAndCommit(GURL("https://example.com"));

  profile()->GetPrefs()->SetBoolean(prefs::kAutofillProfileEnabled, false);
  profile()->GetPrefs()->SetBoolean(
      prefs::kAutofillOffersAndLoyaltyCardsEnabled, true);
  profile()->GetTestingPrefService()->SetManagedPref(
      prefs::kAutofillCreditCardEnabled, base::Value(false));

  EXPECT_FALSE(client()->IsAutofillEnabled());
}

// Tests that IsAutofillEnabled returns false if offers and loyalty cards are
// blocked by the AutofillSettings policy.
TEST_F(ChromeAutofillClientTest,
       IsAutofillEnabled_OffersAndLoyaltyCardsBlockedByAutofillSettingsPolicy) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {features::kAutofillEnableOffersAndLoyaltyCardsSettings,
       features::kAutofillEnableAutofillSettingsEnterprisePolicy},
      {});
  NavigateAndCommit(GURL("https://example.com"));

  profile()->GetPrefs()->SetBoolean(prefs::kAutofillProfileEnabled, false);
  profile()->GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled, false);
  profile()->GetPrefs()->SetBoolean(
      prefs::kAutofillOffersAndLoyaltyCardsEnabled, true);

  // Block the Autofill AI types, so that IsAutofillEnabled depends on offers
  // and loyalty cards.
  profile()->GetPrefs()->Set(prefs::kAutofillTypesBlocked,
                             base::test::ParseJson(
                                 R"([{"url_pattern": "https://example.com",
               "blocked_types": ["identity_docs", "travel", "shopping"]}])"));
  EXPECT_TRUE(client()->IsAutofillEnabled());

  profile()->GetPrefs()->Set(prefs::kAutofillTypesBlocked,
                             base::test::ParseJson(
                                 R"([{"url_pattern": "https://example.com",
               "blocked_types": ["identity_docs", "travel", "shopping",
                                 "deals_and_rewards"]}])"));
  EXPECT_FALSE(client()->IsAutofillEnabled());
}

// Tests that IsAutofillEnabled does not consider offers and loyalty cards when
// kAutofillEnableOffersAndLoyaltyCardsSettings is disabled, since they are
// controlled by the payments pref.
TEST_F(ChromeAutofillClientTest,
       IsAutofillEnabled_OffersAndLoyaltyCardsGatedBySettingsFeature) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {features::kAutofillEnableOffersAndLoyaltyCardsSettings,
           features::kAutofillEnableAutofillSettingsEnterprisePolicy});
  NavigateAndCommit(GURL("https://example.com"));

  profile()->GetPrefs()->SetBoolean(prefs::kAutofillProfileEnabled, false);
  profile()->GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled, false);
  profile()->GetPrefs()->SetBoolean(
      prefs::kAutofillOffersAndLoyaltyCardsEnabled, true);

  EXPECT_FALSE(client()->IsAutofillEnabled());
}

TEST_F(ChromeAutofillClientTest, GetAffiliationService) {
  EXPECT_EQ(AffiliationServiceFactory::GetForProfile(profile()),
            client()->GetAffiliationService());
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(ChromeAutofillClientTest,
       ShowAutofillAiSuggestionRemovedNotification_ActionCallbackTriggered) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillAmbientAutofillSuppression);

  base::MockCallback<base::OnceClosure> on_undo_clicked;
  EXPECT_CALL(on_undo_clicked, Run);

  client()->ShowAutofillAiSuggestionRemovedNotification(
      test::GetPassportEntityInstance(
          {.record_type = EntityInstance::RecordType::kPersonalContext}),
      on_undo_clicked.Get());

  AutofillSnackbarControllerImpl* snackbar_controller =
      client()->GetAutofillSnackbarController();
  ASSERT_TRUE(snackbar_controller);
  EXPECT_EQ(snackbar_controller->GetSnackbarType(),
            AutofillSnackbarType::kAutofillAiSuppressionUndo);

  // Triggering the action callback should invoke on_undo_clicked.
  snackbar_controller->OnActionClicked();
}

TEST_F(ChromeAutofillClientTest, ShowTapjackingProtector) {
  auto mock_protector = std::make_unique<MockAutofillTapjackingProtector>();
  EXPECT_CALL(
      *mock_protector,
      Show(AutofillTapjackingProtector::AuthorizationType::kPayments, _));

  test_api(*client()).set_autofill_tapjacking_protector(
      std::move(mock_protector));

  base::MockCallback<AutofillTapjackingProtector::AuthorizationCallback>
      callback;
  client()->ShowTapjackingProtector(
      AutofillTapjackingProtector::AuthorizationType::kPayments,
      callback.Get());
}

class MockEmailVerificationBottomSheetBridge
    : public EmailVerificationBottomSheetBridge {
 public:
  explicit MockEmailVerificationBottomSheetBridge(
      content::WebContents* web_contents)
      : EmailVerificationBottomSheetBridge(web_contents) {}
  ~MockEmailVerificationBottomSheetBridge() override = default;

  MOCK_METHOD(void,
              ShowJavaBottomSheet,
              (const std::u16string& title,
               const std::u16string& description,
               int link_start,
               int link_end),
              (override));
  MOCK_METHOD(void, HideJavaBottomSheet, (), (override));
};

TEST_F(ChromeAutofillClientTest,
       EmailVerification_DelegatesShowAndHidePopupToController) {
  auto window = ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(web_contents()->GetNativeView());

  auto mock_bridge =
      std::make_unique<MockEmailVerificationBottomSheetBridge>(web_contents());
  MockEmailVerificationBottomSheetBridge* bridge_ptr = mock_bridge.get();
  test_api(*test_api(*client()).email_verification_controller())
      .set_bottom_sheet_bridge(std::move(mock_bridge));

  EXPECT_CALL(*bridge_ptr, ShowJavaBottomSheet);
  client()->ShowEmailVerificationPopup(
      gfx::RectF(0, 0, 10, 10), url::Origin::Create(GURL("https://google.com")),
      gfx::Image(), u"user@example.com", base::DoNothing());

  EXPECT_CALL(*bridge_ptr, HideJavaBottomSheet);
  client()->HideEmailVerificationPopup();
}

class MockAutofillAiAttributionVerificationSheetBridge
    : public AutofillAiAttributionVerificationSheetBridge {
 public:
  explicit MockAutofillAiAttributionVerificationSheetBridge(
      content::WebContents* web_contents)
      : AutofillAiAttributionVerificationSheetBridge(web_contents) {}
  ~MockAutofillAiAttributionVerificationSheetBridge() override = default;

  MOCK_METHOD(void,
              RequestShowContent,
              (const std::u16string&,
               const std::u16string&,
               const std::vector<EntityAttributeUpdateDetails>&,
               AutofillClient::AutofillAiVerificationDecisionCallback),
              (override));
};

TEST_F(ChromeAutofillClientTest,
       ShowAutofillAiAttributionVerification_DelegatesToBridge) {
  auto mock_bridge =
      std::make_unique<MockAutofillAiAttributionVerificationSheetBridge>(
          web_contents());
  MockAutofillAiAttributionVerificationSheetBridge* bridge_ptr =
      mock_bridge.get();
  test_api(*client()).set_autofill_ai_attribution_verification_sheet_bridge(
      std::move(mock_bridge));

  const EntityInstance entity = test::GetPassportEntityInstance(
      {.record_type = EntityInstance::RecordType::kPersonalContext});
  const std::u16string expected_title = l10n_util::GetStringFUTF16(
      IDS_AUTOFILL_AI_ATTRIBUTION_VERIFICATION_SHEET_TITLE,
      entity.type().GetNameForI18n());
  const std::u16string expected_subtitle = l10n_util::GetStringUTF16(
      IDS_AUTOFILL_AI_ATTRIBUTION_VERIFICATION_SHEET_SUBTITLE);
  const std::vector<EntityAttributeUpdateDetails> expected_attributes =
      EntityAttributeUpdateDetails::GetUpdatedAttributesDetails(
          entity, /*old_entity=*/std::nullopt, client()->GetAppLocale());
  ASSERT_FALSE(expected_attributes.empty());

  EXPECT_CALL(*bridge_ptr, RequestShowContent(expected_title, expected_subtitle,
                                              expected_attributes, _))
      .WillOnce(base::test::RunOnceCallback<3>(
          AutofillClient::AutofillAiVerificationDecision::kConfirm));

  base::MockCallback<AutofillClient::AutofillAiVerificationDecisionCallback>
      decision_cb;
  EXPECT_CALL(decision_cb,
              Run(AutofillClient::AutofillAiVerificationDecision::kConfirm));

  client()->ShowAutofillAiAttributionVerification(
      entity, GURL("https://mail.google.com/mail/u/0/#inbox/1"),
      gfx::RectF(0, 0, 10, 10), decision_cb.Get());
}

TEST_F(ChromeAutofillClientTest,
       ShowAutofillAiAttributionVerification_UsesSourceSpecificSubtitle) {
  auto mock_bridge =
      std::make_unique<MockAutofillAiAttributionVerificationSheetBridge>(
          web_contents());
  MockAutofillAiAttributionVerificationSheetBridge* bridge_ptr =
      mock_bridge.get();
  test_api(*client()).set_autofill_ai_attribution_verification_sheet_bridge(
      std::move(mock_bridge));

  using Payload = EntityInstance::PersonalContextRecordTypePayload;
  const GURL photos_url("https://photos.google.com/photo/1");
  const GURL gmail_url("https://mail.google.com/mail/u/0/#inbox/1");
  const EntityInstance entity = test::GetPassportEntityInstance(
      {.record_type = Payload{
           .sources = {
               Payload::Source{GURL(), Payload::PhotosSourceMetadata{}},
               Payload::Source{photos_url, Payload::PhotosSourceMetadata{}},
               Payload::Source{gmail_url,
                               Payload::GmailSourceMetadata{"Passport email"}},
           }}});
  const std::u16string expected_title = l10n_util::GetStringFUTF16(
      IDS_AUTOFILL_AI_ATTRIBUTION_VERIFICATION_SHEET_TITLE,
      entity.type().GetNameForI18n());
  const std::vector<EntityAttributeUpdateDetails> expected_attributes =
      EntityAttributeUpdateDetails::GetUpdatedAttributesDetails(
          entity, /*old_entity=*/std::nullopt, client()->GetAppLocale());

  EXPECT_CALL(
      *bridge_ptr,
      RequestShowContent(
          expected_title,
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_AI_ATTRIBUTION_VERIFICATION_SHEET_SUBTITLE_PHOTOS),
          expected_attributes, _));
  client()->ShowAutofillAiAttributionVerification(
      entity, photos_url, gfx::RectF(0, 0, 10, 10), base::DoNothing());

  EXPECT_CALL(
      *bridge_ptr,
      RequestShowContent(
          expected_title,
          l10n_util::GetStringUTF16(
              IDS_AUTOFILL_AI_ATTRIBUTION_VERIFICATION_SHEET_SUBTITLE_GMAIL),
          expected_attributes, _));
  client()->ShowAutofillAiAttributionVerification(
      entity, gmail_url, gfx::RectF(0, 0, 10, 10), base::DoNothing());

  EXPECT_CALL(*bridge_ptr,
              RequestShowContent(
                  expected_title,
                  l10n_util::GetStringUTF16(
                      IDS_AUTOFILL_AI_ATTRIBUTION_VERIFICATION_SHEET_SUBTITLE),
                  expected_attributes, _));
  client()->ShowAutofillAiAttributionVerification(
      entity, GURL(), gfx::RectF(0, 0, 10, 10), base::DoNothing());
}

TEST_F(ChromeAutofillClientTest,
       ShowAutofillAiAttributionVerification_LazilyCreatesBridge) {
  base::MockCallback<AutofillClient::AutofillAiVerificationDecisionCallback>
      decision_cb;
  EXPECT_CALL(decision_cb,
              Run(AutofillClient::AutofillAiVerificationDecision::kDismiss));

  client()->ShowAutofillAiAttributionVerification(
      test::GetPassportEntityInstance(
          {.record_type = EntityInstance::RecordType::kPersonalContext}),
      GURL("https://mail.google.com/mail/u/0/#inbox/1"),
      gfx::RectF(0, 0, 10, 10), decision_cb.Get());
}
#endif  // BUILDFLAG(IS_ANDROID)

class OpenUrlTestWebContentsDelegate : public content::WebContentsDelegate {
 public:
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override {
    last_params_ = params;
    return source;
  }

  const std::optional<content::OpenURLParams>& last_params() const {
    return last_params_;
  }

 private:
  std::optional<content::OpenURLParams> last_params_;
};

TEST_F(ChromeAutofillClientTest, OpenGmailForOtps) {
  OpenUrlTestWebContentsDelegate delegate;
  content::WebContentsDelegate* original_delegate =
      web_contents()->GetDelegate();
  base::ScopedClosureRunner reset_delegate(
      base::BindOnce(&content::WebContents::SetDelegate,
                     base::Unretained(web_contents()), original_delegate));
  web_contents()->SetDelegate(&delegate);

  client()->OpenGmailForOtps();

  ASSERT_TRUE(delegate.last_params().has_value());
  EXPECT_EQ(delegate.last_params()->url, GURL("https://mail.google.com"));
  EXPECT_EQ(delegate.last_params()->disposition,
            ui::mojom::WindowOpenDisposition::kNewForegroundTab);
}

TEST_F(ChromeAutofillClientTest,
       ShowGmailOtpOptInBubble_WithoutTabInterface_RunsCallbackWithDiscarded) {
  base::test::TestFuture<GmailOtpOptInResult> future;
  base::OnceClosure cancel_callback = client()->ShowGmailOtpOptInBubble(
      u"user@gmail.com", future.GetCallback());
  EXPECT_TRUE(cancel_callback.is_null());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Get(), GmailOtpOptInResult::kDiscarded);
}

TEST_F(ChromeAutofillClientTest, GetOtpPhishGuardDelegate) {
  EXPECT_NE(client()->GetOtpPhishGuardDelegate(), nullptr);
}

TEST_F(ChromeAutofillClientTest, GetOtpCoordinator_FeatureEnabled) {
  base::test::ScopedFeatureList feature_list(features::kAutofillOtpCoordinator);
  EXPECT_NE(client()->GetOtpCoordinator(), nullptr);
}

TEST_F(ChromeAutofillClientTest, GetOtpCoordinator_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillOtpCoordinator);
  EXPECT_EQ(client()->GetOtpCoordinator(), nullptr);
}

// Tests that `IsSoftKeyboardVisible()` reflects the window's soft-keyboard
// visibility on Android when attached to a window with a container view
// (returning false when detached or without a container view), and returns
// false on non-Android platforms.
TEST_F(ChromeAutofillClientTest, IsSoftKeyboardVisible) {
#if BUILDFLAG(IS_ANDROID)
  ui::ViewAndroid* view = web_contents()->GetNativeView();
  ASSERT_TRUE(view);

  // Returns false when detached from a `WindowAndroid`.
  ASSERT_EQ(view->GetWindowAndroid(), nullptr);
  EXPECT_FALSE(client()->IsSoftKeyboardVisible());

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window =
      ui::WindowAndroid::CreateForTesting();
  window->get()->AddChild(view);
  window->SetSoftKeyboardVisible(true);

  // Returns false when attached to a window without a container view.
  EXPECT_FALSE(client()->IsSoftKeyboardVisible());

  // Reflects the window's soft-keyboard visibility once a container view is
  // attached.
  ui::TestViewAndroidDelegate delegate;
  delegate.SetupTestDelegate(view);
  EXPECT_TRUE(client()->IsSoftKeyboardVisible());

  window->SetSoftKeyboardVisible(false);
  EXPECT_FALSE(client()->IsSoftKeyboardVisible());

  window->SetSoftKeyboardVisible(true);
  EXPECT_TRUE(client()->IsSoftKeyboardVisible());

  // Detach the view, verify visibility reverts to false, and clear the test
  // delegate before local `delegate` and `window` are destroyed.
  view->RemoveFromParent();
  EXPECT_FALSE(client()->IsSoftKeyboardVisible());
  view->SetDelegate(nullptr);
#else
  EXPECT_FALSE(client()->IsSoftKeyboardVisible());
#endif  // BUILDFLAG(IS_ANDROID)
}

class CountingFakeSmsOtpService : public one_time_tokens::FakeSmsOtpService {
 public:
  // one_time_tokens::SmsOtpService:
  void GetRecentOneTimeTokens(Callback callback) override {
    ++get_recent_calls_;
    FakeSmsOtpService::GetRecentOneTimeTokens(std::move(callback));
  }

  one_time_tokens::ExpiringSubscription Subscribe(
      base::Time expiration,
      Callback callback,
      base::OnceClosure expiration_callback) override {
    ++subscribe_calls_;
    return FakeSmsOtpService::Subscribe(expiration, std::move(callback),
                                        std::move(expiration_callback));
  }

  size_t subscribe_calls() const { return subscribe_calls_; }
  size_t get_recent_calls() const { return get_recent_calls_; }

 private:
  size_t subscribe_calls_ = 0;
  size_t get_recent_calls_ = 0;
};

class ChromeAutofillClientOtpListeningTestBase
    : public ChromeAutofillClientTest {
 protected:
  TestingProfile::TestingFactories GetTestingFactories() const override {
    TestingProfile::TestingFactories factories =
        ChromeAutofillClientTest::GetTestingFactories();
    factories.emplace_back(
        SmsOtpServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<CountingFakeSmsOtpService>();
        }));
    return factories;
  }

  CountingFakeSmsOtpService& sms_otp_service() {
    return *static_cast<CountingFakeSmsOtpService*>(
        SmsOtpServiceFactory::GetForProfile(profile()));
  }

  void AddOtpFormToMainFrame() {
    ContentAutofillDriver* main_driver = driver(main_rfh());
    ASSERT_TRUE(main_driver);
    FormData form = CreateFormDataForRenderFrameHost(
        *main_rfh(),
        {CreateTestFormField("OTP", "otp", "", FormControlType::kInputText,
                             "one-time-code")});
    TestAutofillManagerWaiter waiter(main_driver->GetAutofillManager(),
                                     {AutofillManagerEvent::kFormsSeen});
    main_driver->renderer_events().FormsSeen(/*updated_forms=*/{form},
                                             /*removed_forms=*/{});
    ASSERT_TRUE(waiter.Wait(/*num_expected_relevant_events=*/1));
  }

  void NavigateCrossOriginAndExpectPreviousInBFCache(
      const GURL& destination,
      content::GlobalRenderFrameHostId previous_rfh_id) {
    content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                               destination);
    content::RenderFrameHost* cached_rfh =
        content::RenderFrameHost::FromID(previous_rfh_id);
    ASSERT_TRUE(cached_rfh);
    ASSERT_EQ(cached_rfh->GetLifecycleState(),
              content::RenderFrameHost::LifecycleState::kInBackForwardCache);
  }

  void MakeCurrentEntryHaveActiveMixedContent() {
    content::NavigationEntry* const entry =
        web_contents()->GetController().GetLastCommittedEntry();
    ASSERT_NE(entry, nullptr);
    entry->GetSSL().certificate =
        net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
    ASSERT_NE(entry->GetSSL().certificate, nullptr);
    entry->GetSSL().content_status = content::SSLStatus::RAN_INSECURE_CONTENT;
  }

  void MakeCurrentEntryHaveCertError() {
    content::NavigationEntry* const entry =
        web_contents()->GetController().GetLastCommittedEntry();
    ASSERT_NE(entry, nullptr);
    entry->GetSSL().certificate =
        net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
    ASSERT_NE(entry->GetSSL().certificate, nullptr);
    entry->GetSSL().cert_status = net::CERT_STATUS_DATE_INVALID;
  }
};

class ChromeAutofillClientOtpListeningTest
    : public ChromeAutofillClientOtpListeningTestBase {
 public:
  ChromeAutofillClientOtpListeningTest() {
    feature_list_.InitWithFeaturesAndParameters(
        content::GetDefaultEnabledBackForwardCacheFeaturesForTesting(
            {{features::kAutofillOtpCoordinator, {}}}),
        content::GetDefaultDisabledBackForwardCacheFeaturesForTesting());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

class ChromeAutofillClientOtpSameRfhNavigationTest
    : public ChromeAutofillClientOtpListeningTestBase {
 public:
  ChromeAutofillClientOtpSameRfhNavigationTest() {
    feature_list_.InitWithFeatures(
        {features::kAutofillOtpCoordinator},
        {::features::kBackForwardCache, ::features::kRenderDocument});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that restoring an HTTPS OTP page from BFCache after visiting an HTTP
// page resumes SMS OTP listening once `DidFinishNavigation()` commits the
// restored page and updates `IsContextSecure()`.
TEST_F(ChromeAutofillClientOtpListeningTest,
       ResumesOtpListeningAfterBFCacheRestoreFromHttp) {
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP() << "BackForwardCache is disabled.";
  }

  NavigateAndCommit(GURL("https://a.test/otp.html"));
  ASSERT_TRUE(client()->IsContextSecure());

  const content::GlobalRenderFrameHostId https_rfh_id =
      main_rfh()->GetGlobalId();
  ASSERT_NO_FATAL_FAILURE(AddOtpFormToMainFrame());
  ASSERT_EQ(sms_otp_service().num_subscribers(), 1u);

  // Navigate cross-origin to a plaintext HTTP page so the HTTPS frame enters
  // BFCache and `IsContextSecure()` becomes false.
  ASSERT_NO_FATAL_FAILURE(NavigateCrossOriginAndExpectPreviousInBFCache(
      GURL("http://b.test/other.html"), https_rfh_id));
  ASSERT_FALSE(client()->IsContextSecure());
  EXPECT_EQ(sms_otp_service().num_subscribers(), 0u);

  // Navigating back restores the HTTPS frame from BFCache;
  // `DidFinishNavigation()` reconciles listening after commit.
  content::NavigationSimulator::GoBack(web_contents());
  ASSERT_EQ(main_rfh()->GetGlobalId(), https_rfh_id);
  ASSERT_TRUE(client()->IsContextSecure());
  EXPECT_EQ(sms_otp_service().num_subscribers(), 1u);
}

// Tests that restoring an insecure HTTPS OTP page from BFCache after visiting a
// secure HTTPS page does not create any transient SMS OTP subscription or
// fetch cached tokens during `kInactive -> kActive` before
// `DidFinishNavigation()` commits.
TEST_F(ChromeAutofillClientOtpListeningTest,
       BFCacheRestoreToInsecureHttpsDoesNotTransientlySubscribe) {
  if (!content::BackForwardCache::IsBackForwardCacheFeatureEnabled()) {
    GTEST_SKIP() << "BackForwardCache is disabled.";
  }

  NavigateAndCommit(GURL("https://a.test/otp.html"));
  ASSERT_NO_FATAL_FAILURE(MakeCurrentEntryHaveCertError());
  ASSERT_FALSE(client()->IsContextSecure());

  const content::GlobalRenderFrameHostId insecure_https_rfh_id =
      main_rfh()->GetGlobalId();
  ASSERT_NO_FATAL_FAILURE(AddOtpFormToMainFrame());
  ASSERT_EQ(sms_otp_service().num_subscribers(), 0u);

  // Navigate cross-origin to a secure HTTPS page so the insecure HTTPS frame
  // enters BFCache while `IsContextSecure()` becomes true, and populate a
  // cached SMS OTP in the service.
  ASSERT_NO_FATAL_FAILURE(NavigateCrossOriginAndExpectPreviousInBFCache(
      GURL("https://b.test/other.html"), insecure_https_rfh_id));
  ASSERT_TRUE(client()->IsContextSecure());
  sms_otp_service().SimulateOtpArrived(
      one_time_tokens::OneTimeToken(one_time_tokens::OneTimeTokenType::kSmsOtp,
                                    "654321", base::TimeTicks::Now()));

  const size_t subscribe_calls_before = sms_otp_service().subscribe_calls();
  const size_t get_recent_calls_before = sms_otp_service().get_recent_calls();

  // Navigating back restores the insecure HTTPS frame while the committed entry
  // still reflects `https://b.test/` during `kInactive -> kActive`, then
  // commits and fires `DidFinishNavigation()`. Neither step should subscribe or
  // query recent tokens.
  content::NavigationSimulator::GoBack(web_contents());
  ASSERT_EQ(main_rfh()->GetGlobalId(), insecure_https_rfh_id);
  ASSERT_FALSE(client()->IsContextSecure());
  EXPECT_EQ(sms_otp_service().num_subscribers(), 0u);
  EXPECT_EQ(sms_otp_service().subscribe_calls(), subscribe_calls_before);
  EXPECT_EQ(sms_otp_service().get_recent_calls(), get_recent_calls_before);
}

// Tests that `DidChangeVisibleSecurityState()` tears down active SMS OTP
// listening when a committed HTTPS page becomes insecure mid-page without a
// navigation, and does not renew or query existing subscriptions while still
// secure.
TEST_F(
    ChromeAutofillClientOtpListeningTest,
    DidChangeVisibleSecurityStateDropsOtpListeningWhenContextBecomesInsecure) {
  NavigateAndCommit(GURL("https://a.test/otp.html"));
  ASSERT_TRUE(client()->IsContextSecure());
  ASSERT_NO_FATAL_FAILURE(AddOtpFormToMainFrame());
  ASSERT_EQ(sms_otp_service().num_subscribers(), 1u);

  // Repeated notifications on a still-secure page neither re-subscribe nor
  // re-query recent tokens.
  const size_t subscribe_calls_before = sms_otp_service().subscribe_calls();
  const size_t get_recent_calls_before = sms_otp_service().get_recent_calls();
  web_contents()->DidChangeVisibleSecurityState();
  EXPECT_EQ(sms_otp_service().num_subscribers(), 1u);
  EXPECT_EQ(sms_otp_service().subscribe_calls(), subscribe_calls_before);
  EXPECT_EQ(sms_otp_service().get_recent_calls(), get_recent_calls_before);

  // Downgrading the committed entry mid-page drops active OTP listening.
  ASSERT_NO_FATAL_FAILURE(MakeCurrentEntryHaveActiveMixedContent());
  ASSERT_FALSE(client()->IsContextSecure());
  web_contents()->DidChangeVisibleSecurityState();
  EXPECT_EQ(sms_otp_service().num_subscribers(), 0u);
}

// Tests that a same-RFH cross-document navigation from an insecure HTTPS OTP
// page to a secure page does not transiently start OTP subscriptions for the
// outgoing document's stale cached form before driver reset.
TEST_F(ChromeAutofillClientOtpSameRfhNavigationTest,
       SameRfhNavigationFromInsecureOtpPageToSecurePageDoesNotSubscribe) {
  NavigateAndCommit(GURL("https://a.test/otp.html"));
  ASSERT_NO_FATAL_FAILURE(MakeCurrentEntryHaveActiveMixedContent());
  ASSERT_FALSE(client()->IsContextSecure());

  const content::GlobalRenderFrameHostId initial_rfh_id =
      main_rfh()->GetGlobalId();
  ASSERT_NO_FATAL_FAILURE(AddOtpFormToMainFrame());
  ASSERT_EQ(sms_otp_service().num_subscribers(), 0u);

  const size_t subscribe_calls_before = sms_otp_service().subscribe_calls();
  const size_t get_recent_calls_before = sms_otp_service().get_recent_calls();

  // Navigate cross-document within the same origin so the RFH is reused while
  // the new committed entry becomes secure.
  NavigateAndCommit(GURL("https://a.test/other.html"));
  ASSERT_EQ(main_rfh()->GetGlobalId(), initial_rfh_id);
  ASSERT_TRUE(client()->IsContextSecure());
  EXPECT_EQ(sms_otp_service().num_subscribers(), 0u);
  EXPECT_EQ(sms_otp_service().subscribe_calls(), subscribe_calls_before);
  EXPECT_EQ(sms_otp_service().get_recent_calls(), get_recent_calls_before);
}

class ChromeAutofillClientReauthAvailabilityTest : public testing::Test {
 protected:
  using CheckerFactory =
      ChromeAutofillClientTestApi::DeviceAuthAvailabilityCheckerFactory;

  std::unique_ptr<TestingProfile> BuildProfileWithEntityDataManager() {
    return TestingProfile::Builder()
        .AddTestingFactory(
            AutofillEntityDataManagerFactory::GetInstance(),
            base::BindRepeating(
                [](AutofillWebDataServiceTestHelper* helper,
                   content::BrowserContext* context)
                    -> std::unique_ptr<KeyedService> {
                  return std::make_unique<EntityDataManager>(
                      Profile::FromBrowserContext(context)->GetPrefs(), nullptr,
                      nullptr, helper->autofill_webdata_service(), nullptr,
                      nullptr, nullptr, GeoIpCountryCode("US"));
                },
                base::Unretained(&webdata_helper_)))
        .Build();
  }

  void SetCanAuthenticate(bool can_authenticate) {
    ON_CALL(checker_factory_, Run).WillByDefault([can_authenticate]() {
      auto checker = std::make_unique<
          NiceMock<device_reauth::MockDeviceAuthAvailabilityChecker>>();
      ON_CALL(*checker, CanAuthenticateWithBiometricOrScreenLock)
          .WillByDefault(Return(can_authenticate));
      return checker;
    });
  }

  std::unique_ptr<content::WebContents> CreateWebContentsAndVerifyReauth(
      Profile* profile,
      int expected_queries,
      bool expected_reauth) {
    EXPECT_CALL(checker_factory_, Run).Times(expected_queries);
    auto web_contents =
        content::WebContentsTester::CreateTestWebContents(profile, nullptr);
    EXPECT_EQ(AutofillEntityDataManagerFactory::GetForProfile(profile)
                  ->GetReauthAvailability(),
              expected_reauth);
    testing::Mock::VerifyAndClearExpectations(&checker_factory_);
    return web_contents;
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  content::RenderViewHostTestEnabler test_render_host_factories_;
  test::AutofillUnitTestEnvironment autofill_environment_{
      {.disable_server_communication = true}};
  AutofillWebDataServiceTestHelper webdata_helper_{
      std::make_unique<EntityTable>()};
  TestAutofillClientInjector<TestChromeAutofillClient>
      test_autofill_client_injector_;
  base::test::ScopedFeatureList scoped_feature_list_{
      {features::kAutofillAiWalletPrivatePasses,
       password_manager::features::kDeviceReauthRefactor},
      {}};
  base::MockCallback<CheckerFactory> checker_factory_;
  ChromeAutofillClientTestApi::ScopedDeviceAuthAvailabilityCheckerFactory
      scoped_checker_factory_{checker_factory_.Get()};
};

TEST_F(ChromeAutofillClientReauthAvailabilityTest,
       QueriesReauthAvailabilityOncePerProfileWithinCacheDuration) {
  auto profile1 = BuildProfileWithEntityDataManager();
  auto profile2 = BuildProfileWithEntityDataManager();
  EntityDataManager* edm1 =
      AutofillEntityDataManagerFactory::GetForProfile(profile1.get());
  EntityDataManager* edm2 =
      AutofillEntityDataManagerFactory::GetForProfile(profile2.get());
  ASSERT_TRUE(edm1);
  ASSERT_TRUE(edm2);
  ASSERT_NE(edm1, edm2);
  EXPECT_EQ(edm1->GetReauthAvailability(), std::nullopt);
  EXPECT_EQ(edm2->GetReauthAvailability(), std::nullopt);

  SetCanAuthenticate(true);
  auto wc1 = CreateWebContentsAndVerifyReauth(profile1.get(), 1, true);
  auto wc2 = CreateWebContentsAndVerifyReauth(profile1.get(), 0, true);
  // Incognito profiles share the original profile's `EntityDataManager`.
  auto incognito_wc = CreateWebContentsAndVerifyReauth(
      profile1->GetPrimaryOTRProfile(/*create_if_needed=*/true), 0, true);

  SetCanAuthenticate(false);
  auto p2_wc1 = CreateWebContentsAndVerifyReauth(profile2.get(), 1, false);
  auto p2_wc2 = CreateWebContentsAndVerifyReauth(profile2.get(), 0, false);
}

TEST_F(ChromeAutofillClientReauthAvailabilityTest,
       RequeriesReauthAvailabilityAfterCacheDurationExpires) {
  auto profile = BuildProfileWithEntityDataManager();

  SetCanAuthenticate(true);
  auto wc1 = CreateWebContentsAndVerifyReauth(profile.get(), 1, true);

  // Throttled before `kReauthAvailabilityCacheDuration` elapses.
  SetCanAuthenticate(false);
  task_environment_.FastForwardBy(
      EntityDataManager::kReauthAvailabilityCacheDuration / 2);
  auto wc2 = CreateWebContentsAndVerifyReauth(profile.get(), 0, true);

  // Refreshed once the cache duration expires.
  task_environment_.FastForwardBy(
      EntityDataManager::kReauthAvailabilityCacheDuration / 2);
  auto wc3 = CreateWebContentsAndVerifyReauth(profile.get(), 1, false);
}

TEST_F(ChromeAutofillClientReauthAvailabilityTest,
       QueriesReauthAvailabilityWithAmbientAutofillEnabled) {
  scoped_feature_list_.Reset();
  scoped_feature_list_.InitWithFeatures(
      {features::kAutofillAmbientAutofill,
       password_manager::features::kDeviceReauthRefactor},
      {features::kAutofillAiWalletPrivatePasses});

  auto profile = BuildProfileWithEntityDataManager();
  EXPECT_EQ(AutofillEntityDataManagerFactory::GetForProfile(profile.get())
                ->GetReauthAvailability(),
            std::nullopt);

  SetCanAuthenticate(true);
  auto wc1 = CreateWebContentsAndVerifyReauth(profile.get(), 1, true);
  auto wc2 = CreateWebContentsAndVerifyReauth(profile.get(), 0, true);
}

// Tests that a pending HTTPS navigation does not make an HTTP context secure.
TEST_F(ChromeAutofillClientTest,
       IsContextSecure_HttpWithPendingHttpsNavigation) {
  const GURL http_url("http://example.test/form.html");
  const GURL https_url("https://secure.example.test/");

  NavigateAndCommit(http_url);
  EXPECT_FALSE(client()->IsContextSecure());

  std::unique_ptr<content::NavigationSimulator> pending_nav =
      content::NavigationSimulator::CreateBrowserInitiated(https_url,
                                                           web_contents());
  pending_nav->Start();

  ASSERT_NE(web_contents()->GetController().GetVisibleEntry(), nullptr);
  EXPECT_EQ(web_contents()->GetController().GetVisibleEntry()->GetURL(),
            https_url);
  EXPECT_EQ(web_contents()->GetLastCommittedURL(), http_url);
  EXPECT_FALSE(client()->IsContextSecure());
}

// Tests that a pending navigation does not mask a DANGEROUS HTTPS state.
TEST_F(ChromeAutofillClientTest,
       IsContextSecure_DangerousHttpsWithPendingNavigation) {
  const GURL https_url("https://broken.example.test/form.html");

  NavigateAndCommit(https_url);
  content::NavigationEntry* const entry =
      web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_NE(entry, nullptr);
  entry->GetSSL().certificate =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  ASSERT_NE(entry->GetSSL().certificate, nullptr);
  entry->GetSSL().cert_status = net::CERT_STATUS_DATE_INVALID;
  entry->GetSSL().content_status = content::SSLStatus::RAN_INSECURE_CONTENT;

  EXPECT_FALSE(client()->IsContextSecure());
  EXPECT_EQ(client()->GetSecurityLevelForUmaHistograms(),
            security_state::DANGEROUS);

  std::unique_ptr<content::NavigationSimulator> pending_nav =
      content::NavigationSimulator::CreateBrowserInitiated(
          GURL("https://other.example.test/"), web_contents());
  pending_nav->Start();

  // While the visible entry is the uncommitted pending navigation (whose
  // security level is NONE), Autofill must continue evaluating the committed
  // document's DANGEROUS security state.
  ASSERT_EQ(chrome_security_state::GetSecurityLevel(web_contents()),
            security_state::NONE);
  EXPECT_FALSE(client()->IsContextSecure());
  EXPECT_EQ(client()->GetSecurityLevelForUmaHistograms(),
            security_state::DANGEROUS);
}

// Tests that an HTTPS error page is not considered a secure context.
TEST_F(ChromeAutofillClientTest, IsContextSecure_HttpsErrorPage) {
  content::NavigationSimulator::NavigateAndFailFromBrowser(
      web_contents(), GURL("https://unreachable.example.test/"),
      net::ERR_CONNECTION_TIMED_OUT);

  content::NavigationEntry* const entry =
      web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_NE(entry, nullptr);
  EXPECT_EQ(entry->GetPageType(), content::PAGE_TYPE_ERROR);
  EXPECT_TRUE(web_contents()->GetLastCommittedURL().SchemeIsCryptographic());
  EXPECT_FALSE(client()->IsContextSecure());
}

// Tests that a pending HTTP navigation does not degrade a SECURE HTTPS state.
TEST_F(ChromeAutofillClientTest,
       IsContextSecure_ValidHttpsWithPendingHttpNavigation) {
  const GURL https_url("https://secure.example.test/form.html");

  NavigateAndCommit(https_url);
  content::NavigationEntry* const entry =
      web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_NE(entry, nullptr);
  entry->GetSSL().certificate =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  ASSERT_NE(entry->GetSSL().certificate, nullptr);

  EXPECT_TRUE(client()->IsContextSecure());
  EXPECT_EQ(client()->GetSecurityLevelForUmaHistograms(),
            security_state::SECURE);

  std::unique_ptr<content::NavigationSimulator> pending_nav =
      content::NavigationSimulator::CreateBrowserInitiated(
          GURL("http://insecure.example.test/"), web_contents());
  pending_nav->Start();

  ASSERT_EQ(chrome_security_state::GetSecurityLevel(web_contents()),
            security_state::NONE);
  EXPECT_TRUE(client()->IsContextSecure());
  EXPECT_EQ(client()->GetSecurityLevelForUmaHistograms(),
            security_state::SECURE);
}

class ChromeAutofillClientCertErrorExceptionTest
    : public ChromeAutofillClientTest {
 protected:
  void SetUp() override {
    ChromeAutofillClientTest::SetUp();
    cert_ =
        net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
    ASSERT_TRUE(cert_);
  }

  StatefulSSLHostStateDelegate& ssl_delegate() {
    return *StatefulSSLHostStateDelegateFactory::GetForProfile(profile());
  }

  content::StoragePartition* storage_partition() {
    return main_rfh()->GetStoragePartition();
  }

  void AllowCertErrorForHost(const std::string& host) {
    ssl_delegate().AllowCert(host, *cert_, net::ERR_CERT_DATE_INVALID,
                             storage_partition());
  }

  // Commits `url` with a valid certificate, so that its security level is
  // SECURE.
  void NavigateWithValidCert(const GURL& url) {
    NavigateAndCommit(url);
    content::NavigationEntry* const entry =
        web_contents()->GetController().GetLastCommittedEntry();
    ASSERT_NE(entry, nullptr);
    entry->GetSSL().certificate = cert_;
    ASSERT_EQ(chrome_security_state::GetCommittedSecurityLevel(web_contents()),
              security_state::SECURE);
  }

  scoped_refptr<net::X509Certificate> cert_;
};

// Tests that a host with an active or revoked same-session certificate allow
// exception is not a secure context, even if the committed entry carries a
// valid certificate, while unrelated hosts remain unaffected.
TEST_F(ChromeAutofillClientCertErrorExceptionTest, ActiveAndRevokedException) {
  const GURL affected_url("https://bad.example.test/form.html");
  NavigateWithValidCert(affected_url);
  EXPECT_TRUE(client()->IsContextSecure());

  AllowCertErrorForHost(affected_url.GetHost());
  EXPECT_FALSE(client()->IsContextSecure());

  // Revoking the stored exception (e.g. after a valid-TLS subresource load)
  // must not re-enable payments filling for this session.
  ssl_delegate().RevokeUserAllowExceptions(affected_url.GetHost());
  ASSERT_FALSE(ssl_delegate().HasCertAllowException(affected_url.GetHost(),
                                                    storage_partition()));
  EXPECT_FALSE(client()->IsContextSecure());

  NavigateWithValidCert(GURL("https://other.example.test/form.html"));
  EXPECT_TRUE(client()->IsContextSecure());
}

// Tests that HTTPS-First Mode HTTP allowlist entries do not count as
// certificate exceptions.
TEST_F(ChromeAutofillClientCertErrorExceptionTest, HttpAllowlistIgnored) {
  const GURL url("https://http-allowed.example.test/form.html");
  NavigateWithValidCert(url);
  ssl_delegate().AllowHttpForHost(url.GetHost(), storage_partition());
  EXPECT_TRUE(client()->IsContextSecure());
}

// Tests the scenario of crbug.com/596289882: An opener-written `about:blank`
// popup inherits the origin of a host with a certificate exception and has
// its URL rewritten to HTTPS via the History API. Its entry has an empty
// `SSLStatus`, so its security level is NONE rather than DANGEROUS.
TEST_F(ChromeAutofillClientCertErrorExceptionTest, InheritedPopup) {
  const GURL affected_url("https://bad.example.test/form.html");
  NavigateAndCommit(affected_url);
  content::NavigationEntry* const entry =
      web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_NE(entry, nullptr);
  entry->GetSSL() = content::SSLStatus();
  ASSERT_EQ(chrome_security_state::GetCommittedSecurityLevel(web_contents()),
            security_state::NONE);
  EXPECT_TRUE(client()->IsContextSecure());

  AllowCertErrorForHost(affected_url.GetHost());
  EXPECT_FALSE(client()->IsContextSecure());
}

// Tests that disabling `kAutofillBlockCertErrorExceptions` restores the
// previous behavior.
TEST_F(ChromeAutofillClientCertErrorExceptionTest, KillSwitch) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillBlockCertErrorExceptions);
  const GURL affected_url("https://bad.example.test/form.html");
  NavigateWithValidCert(affected_url);
  AllowCertErrorForHost(affected_url.GetHost());
  EXPECT_TRUE(client()->IsContextSecure());
}

#if !BUILDFLAG(IS_ANDROID)
// Tests that running the EVP settings opener callback is a safe no-op when the
// tab is not attached to a browser window or has already been destroyed.
TEST_F(ChromeAutofillClientTest, EmailVerification_OpenSettingsNoBrowserNoOp) {
  base::RepeatingClosure open_settings =
      test_api(*test_api(*client()).email_verification_controller())
          .open_settings_callback();
  open_settings.Run();

  DeleteContents();
  open_settings.Run();
}
#endif
}  // namespace
}  // namespace autofill
