// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/android_autofill/browser/android_autofill_provider.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/android/android_info.h"
#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/android_autofill/browser/android_autofill_bridge_factory.h"
#include "components/android_autofill/browser/android_autofill_features.h"
#include "components/android_autofill/browser/android_autofill_manager.h"
#include "components/android_autofill/browser/android_autofill_provider_bridge.h"
#include "components/android_autofill/browser/android_autofill_provider_test_api.h"
#include "components/android_autofill/browser/autofill_provider.h"
#include "components/android_autofill/browser/card_value_validation.h"
#include "components/android_autofill/browser/form_data_android.h"
#include "components/android_autofill/browser/form_data_android_test_api.h"
#include "components/android_autofill/browser/mock_form_field_data_android_bridge.h"
#include "components/autofill/android/touch_to_fill_keyboard_suppressor.h"
#include "components/autofill/content/browser/test_autofill_client_injector.h"
#include "components/autofill/content/browser/test_autofill_driver_injector.h"
#include "components/autofill/content/browser/test_autofill_manager_injector.h"
#include "components/autofill/content/browser/test_content_autofill_client.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/test_autofill_manager.h"
#include "components/autofill/core/browser/foundations/test_autofill_manager_waiter.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/common/aliases.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom.h"
#include "components/autofill/core/common/signatures.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/webauthn/android/mock_webauthn_cred_man_delegate.h"
#include "components/webauthn/android/stub_webauthn_client_android.h"
#include "components/webauthn/android/webauthn_cred_man_delegate_factory.h"
#include "components/webauthn/android/webauthn_cred_man_delegate_factory_test_api.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/text_input_test_utils.h"
#include "net/cert/cert_status_flags.h"
#include "net/ssl/ssl_info.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/ime/mojom/text_input_state.mojom.h"
#include "ui/base/ime/text_input_type.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill {
namespace {

using ::testing::_;
using ::testing::AllOf;
using ::testing::AnyOf;
using ::testing::AtLeast;
using ::testing::Contains;
using ::testing::DoAll;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::InSequence;
using ::testing::Mock;
using ::testing::MockFunction;
using ::testing::NiceMock;
using ::testing::Optional;
using ::testing::Pair;
using ::testing::Property;
using ::testing::ResultOf;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::Truly;
using ::testing::UnorderedElementsAre;
using ::testing::WithArg;
using FieldInfo = AndroidAutofillProviderBridge::FieldInfo;
using PrefillRequestState = AndroidAutofillProvider::PrefillRequestState;
using test::CreateFormDataForFrame;
using test::CreateTestCreditCardFormData;
using test::CreateTestFormField;
using test::CreateTestPasswordFormData;
using test::CreateTestPersonalInformationFormData;
using test::GetFormData;

auto EqualsFieldInfo(size_t index) {
  return Field("index", &AndroidAutofillProviderBridge::FieldInfo::index,
               Eq(index));
}

// Creates a matcher that compares a `FormDataAndroid::form()` to `expected`.
auto EqualsFormData(const FormData& expected) {
  return Property(&FormDataAndroid::form, expected);
}

auto EqualsFormDataWithFields(const FormData& form, auto fields_matcher) {
  return AllOf(
      EqualsFormData(form),
      ResultOf(
          [](FormDataAndroid& form_android)
              -> const std::vector<std::unique_ptr<FormFieldDataAndroid>>& {
            return test_api(form_android).fields();
          },
          fields_matcher));
}

// Creates a matcher that compares the results of a `FormDataAndroid`'s `form()`
// and `session_id()` methods to `form` and `session_id_matcher`.
auto EqualsFormDataWithSessionId(const FormData& form,
                                 auto session_id_matcher) {
  return AllOf(EqualsFormData(form),
               Property(&FormDataAndroid::session_id, session_id_matcher));
}

// Returns an action that writes the `SessionId` of a `FormDataAndroid` into the
// out parameter `session_id`. Note that `session_id` must be valid at least
// until the action is executed.
auto SaveSessionId(SessionId* session_id) {
  return [session_id](const FormDataAndroid& form_android) {
    *session_id = form_android.session_id();
  };
}

FormData CreateTestLoginForm() {
  FormData form;
  form.set_renderer_id(test::MakeFormRendererId());
  form.set_name(u"login_form");
  form.set_url(GURL("https://foo.com/form.html"));
  form.set_action(GURL("https://foo.com/submit.html"));
  form.set_main_frame_origin(url::Origin::Create(form.url()));
  form.set_fields(
      {CreateTestFormField(/*label=*/"Username", /*name=*/"username",
                           /*value=*/"", FormControlType::kInputText),
       CreateTestFormField(/*label=*/"Password", /*name=*/"password",
                           /*value=*/"", FormControlType::kInputPassword)});
  return form;
}

FormData CreateTestWebAuthnPasswordFormData() {
  std::vector<FormFieldData> fields;
  fields.push_back(CreateTestFormField(
      /*label=*/"Username:", /*name=*/"username",
      /*value=*/"", FormControlType::kInputText, /*autocomplete=*/"webauthn"));
  fields.push_back(
      CreateTestFormField(/*label=*/"Password:", /*name=*/"password",
                          /*value=*/"", FormControlType::kInputPassword));
  FormData form;
  form.set_renderer_id(test::MakeFormRendererId());
  form.set_url(GURL("https://foo.com/form.html"));
  form.set_action(GURL("https://foo.com/submit.html"));
  form.set_main_frame_origin(url::Origin::Create(form.url()));
  form.set_fields(std::move(fields));
  return form;
}

class TestAndroidAutofillManager
    : public TestAutofillManagerTemplate<AndroidAutofillManager> {
 public:
  using TestAutofillManagerTemplate<
      AndroidAutofillManager>::TestAutofillManagerTemplate;

  void SimulatePropagateAutofillPredictions(FormGlobalId form_id) {
    OnFieldTypesDeterminedImpl(base::span_from_ref(form_id),
                               FieldTypeSource::kAutofillServer,
                               /*triggered_by_forms_seen=*/true);
  }
};

class MockAndroidAutofillProviderBridge : public AndroidAutofillProviderBridge {
 public:
  explicit MockAndroidAutofillProviderBridge() = default;

  ~MockAndroidAutofillProviderBridge() override = default;

  MOCK_METHOD(void,
              AttachToJavaAutofillProvider,
              (JNIEnv*, const base::android::JavaRef<jobject>&),
              (override));
  MOCK_METHOD(void, SendPrefillRequest, (FormDataAndroid&), (override));
  MOCK_METHOD(void,
              StartAutofillSession,
              (FormDataAndroid&, const FieldInfo&, bool),
              (override));
  MOCK_METHOD(void, OnServerPredictionsAvailable, (), (override));
  MOCK_METHOD(void,
              ShowDatalistPopup,
              (base::span<const SelectOption>, const gfx::RectF&, bool),
              (override));
  MOCK_METHOD(void, HideDatalistPopup, (), (override));
  MOCK_METHOD(void,
              OnFocusChanged,
              (const std::optional<FieldInfo>&),
              (override));
  MOCK_METHOD(void, OnFormFieldDidChange, (const FieldInfo&), (override));
  MOCK_METHOD(void,
              OnFormFieldVisibilitiesDidChange,
              (base::span<const int>),
              (override));
  MOCK_METHOD(void, OnFormSubmitted, (mojom::SubmissionSource), (override));
  MOCK_METHOD(void, OnDidAutofillForm, (), (override));
  MOCK_METHOD(void, CancelSession, (), (override));
  MOCK_METHOD(void, Reset, (), (override));
  MOCK_METHOD(bool, IsAutofillDisabled, (), (const, override));
};

content::RenderFrameHost* NavigateAndCommitFrame(content::RenderFrameHost* rfh,
                                                 const GURL& url) {
  std::unique_ptr<content::NavigationSimulator> simulator =
      content::NavigationSimulator::CreateRendererInitiated(url, rfh);
  simulator->Commit();
  return simulator->GetFinalRenderFrameHost();
}

class AndroidAutofillProviderTestBase
    : public content::RenderViewHostTestHarness {
 public:
  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();

    // Set up mock bridges.
    AndroidAutofillBridgeFactory::GetInstance()
        .SetFormFieldDataAndroidTestingFactory(base::BindLambdaForTesting(
            []() -> std::unique_ptr<FormFieldDataAndroidBridge> {
              return std::make_unique<
                  NiceMock<MockFormFieldDataAndroidBridge>>();
            }));
    AndroidAutofillBridgeFactory::GetInstance()
        .SetAndroidAutofillProviderTestingFactory(base::BindLambdaForTesting(
            [&bridge_ptr = provider_bridge_](
                AndroidAutofillProviderBridge::Delegate* delegate)
                -> std::unique_ptr<AndroidAutofillProviderBridge> {
              auto bridge = std::make_unique<
                  NiceMock<MockAndroidAutofillProviderBridge>>();
              bridge_ptr = bridge.get();
              return bridge;
            }));

    // Create the provider.
    AndroidAutofillProvider::CreateForWebContents(web_contents());
  }

  void TearDown() override {
    provider_bridge_ = nullptr;
    content::RenderViewHostTestHarness::TearDown();
  }

  content::RenderFrameHost* main_frame() {
    return web_contents()->GetPrimaryMainFrame();
  }

  TestContentAutofillClient& autofill_client() {
    return *autofill_client_injector_[web_contents()];
  }

  ContentAutofillDriver& autofill_driver(
      content::RenderFrameHost* rfh = nullptr) {
    return static_cast<ContentAutofillDriver&>(
        android_autofill_manager(rfh).driver());
  }

  TestAndroidAutofillManager& android_autofill_manager(
      content::RenderFrameHost* rfh = nullptr) {
    return *autofill_manager_injector_[rfh ? rfh : main_frame()];
  }

  AndroidAutofillProvider& autofill_provider() {
    return *AndroidAutofillProvider::FromWebContents(web_contents());
  }

  AndroidAutofillProviderBridge::Delegate& provider_bridge_delegate() {
    return static_cast<AndroidAutofillProviderBridge::Delegate&>(
        autofill_provider());
  }

  // Returns the local frame token of the primary main frame.
  LocalFrameToken main_frame_token() {
    return LocalFrameToken(main_frame()->GetFrameToken().value());
  }

  // Simulates that a field of the main frame asks for the keyboard.
  void RequestKeyboard() {
    ui::mojom::TextInputStatePtr state = ui::mojom::TextInputState::New();
    state->type = ui::TEXT_INPUT_TYPE_TEXT;
    state->show_ime_if_needed = true;
    content::SendTextInputStateChangedToWidget(
        main_frame()->GetRenderWidgetHost(), std::move(state));
  }

  // Returns whether the last text input state hides the keyboard.
  bool IsKeyboardHidden() const {
    return content::GetTextInputStateFromWebContents(web_contents())
        ->always_hide_ime;
  }

  MockAndroidAutofillProviderBridge& provider_bridge() {
    return *provider_bridge_;
  }

  MockFormFieldDataAndroidBridge& field_bridge(size_t index) {
    FormDataAndroid* form = test_api(autofill_provider()).form();
    CHECK(form);
    return static_cast<MockFormFieldDataAndroidBridge&>(
        test_api(*form).field_bridge(index));
  }

 private:
  test::AutofillUnitTestEnvironment autofill_environment_;
  TestAutofillClientInjector<TestContentAutofillClient>
      autofill_client_injector_;
  TestAutofillManagerInjector<TestAndroidAutofillManager>
      autofill_manager_injector_;
  raw_ptr<MockAndroidAutofillProviderBridge> provider_bridge_ = nullptr;
};

class AndroidAutofillProviderTest : public AndroidAutofillProviderTestBase {
 public:
  void SetUp() override {
    AndroidAutofillProviderTestBase::SetUp();

    // Navigation forces the creation of an AndroidAutofillManager for the main
    // frame.
    NavigateAndCommit(GURL("about:blank"));
    FocusWebContentsOnMainFrame();
  }

  void Reset(ContentAutofillDriver& driver) {
    test_api(autofill_client().GetAutofillDriverFactory())
        .Reset(autofill_driver());
  }
};

// Tests that AndroidAutofillManager keeps track of the predictions it is
// informed about.
TEST_F(AndroidAutofillProviderTest, HasServerPrediction) {
  FormData form = CreateTestPersonalInformationFormData();
  EXPECT_FALSE(
      android_autofill_manager().has_server_prediction(form.global_id()));
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      form.global_id());
  EXPECT_TRUE(
      android_autofill_manager().has_server_prediction(form.global_id()));

  // Resetting removes prediction state.
  Reset(autofill_driver());
  EXPECT_FALSE(
      android_autofill_manager().has_server_prediction(form.global_id()));
}

// Tests that triggering `OnAskForValuesToFill` results in starting an Autofill
// session for the focused form and field.
TEST_F(AndroidAutofillProviderTest, OnAskForValuesToFillStartsSession) {
  base::HistogramTester histogram_tester;

  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  EXPECT_CALL(
      provider_bridge(),
      StartAutofillSession(EqualsFormData(form), EqualsFieldInfo(/*index=*/0),
                           /*has_server_predictions=*/false));
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());
}

// Fixture for tests where the main frame commits an HTTPS document with or
// without a certificate error.
class AndroidAutofillProviderCertificateErrorTest
    : public AndroidAutofillProviderTest {
 public:
  // Navigates the main frame to an HTTPS URL with the given `cert_status`.
  void NavigateWithCertStatus(net::CertStatus cert_status) {
    std::unique_ptr<content::NavigationSimulator> simulator =
        content::NavigationSimulator::CreateBrowserInitiated(
            GURL("https://foo.com/form.html"), web_contents());
    net::SSLInfo ssl_info;
    ssl_info.cert_status = cert_status;
    ssl_info.cert =
        net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
    simulator->SetSSLInfo(std::move(ssl_info));
    simulator->Commit();
  }
};

// Tests that an Autofill session is started on an HTTPS page without a
// certificate error (control for the test below).
TEST_F(AndroidAutofillProviderCertificateErrorTest,
       StartsSessionWithoutCertificateError) {
  base::HistogramTester histogram_tester;
  NavigateWithCertStatus(/*cert_status=*/0);
  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  EXPECT_CALL(provider_bridge(), StartAutofillSession);
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());
  histogram_tester.ExpectUniqueSample(
      AndroidAutofillProvider::kCertificateErrorOnSessionStartUma, false, 1);
}

// Tests that the certificate error metric is recorded only once per form, even
// if the session for that form is restarted.
TEST_F(AndroidAutofillProviderCertificateErrorTest,
       RecordsMetricOncePerFormWhenSessionRestarts) {
  base::HistogramTester histogram_tester;
  NavigateWithCertStatus(/*cert_status=*/0);
  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  EXPECT_CALL(provider_bridge(), StartAutofillSession).Times(2);
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());
  provider_bridge_delegate().OnSessionEndedByContextSwitch();
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());
  histogram_tester.ExpectUniqueSample(
      AndroidAutofillProvider::kCertificateErrorOnSessionStartUma, false, 1);
}

// Tests that no Autofill session is started on a page that was loaded with a
// certificate error, e.g. after the user proceeded through an SSL
// interstitial. The metric is recorded once per form, even though the blocked
// form never becomes the linked form.
TEST_F(AndroidAutofillProviderCertificateErrorTest,
       NoSessionWithCertificateError) {
  base::HistogramTester histogram_tester;
  NavigateWithCertStatus(net::CERT_STATUS_AUTHORITY_INVALID);
  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  FormData other_form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form, other_form},
                                         /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  EXPECT_CALL(provider_bridge(), StartAutofillSession).Times(0);
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().back().global_id());
  autofill_provider().OnSelectControlSelectionChanged(
      &android_autofill_manager(), form, form.fields().front());
  histogram_tester.ExpectUniqueSample(
      AndroidAutofillProvider::kCertificateErrorOnSessionStartUma, true, 1);

  android_autofill_manager().OnAskForValuesToFillTest(
      other_form, other_form.fields().front().global_id());
  histogram_tester.ExpectUniqueSample(
      AndroidAutofillProvider::kCertificateErrorOnSessionStartUma, true, 2);
}

// Tests that a session is started on a page with a certificate error if
// `kAndroidAutofillBlockOnCertificateError` is disabled, and that the metric
// is still recorded.
TEST_F(AndroidAutofillProviderCertificateErrorTest,
       StartsSessionWithCertificateErrorIfFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAndroidAutofillBlockOnCertificateError);
  base::HistogramTester histogram_tester;
  NavigateWithCertStatus(net::CERT_STATUS_AUTHORITY_INVALID);
  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  EXPECT_CALL(provider_bridge(), StartAutofillSession);
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());
  histogram_tester.ExpectUniqueSample(
      AndroidAutofillProvider::kCertificateErrorOnSessionStartUma, true, 1);
}

// Tests that no prefill request is sent on a page that was loaded with a
// certificate error.
TEST_F(AndroidAutofillProviderCertificateErrorTest,
       NoPrefillRequestWithCertificateError) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }
  NavigateWithCertStatus(net::CERT_STATUS_AUTHORITY_INVALID);
  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  ASSERT_TRUE(android_autofill_manager().FindCachedFormById(form.global_id()));

  EXPECT_CALL(provider_bridge(), SendPrefillRequest).Times(0);
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      form.global_id());
}

// Tests that a context switch cancels and resets an active session so a new
// session starts for the same form afterwards.
TEST_F(AndroidAutofillProviderTest,
       OnAskForValuesToFillStartsNewSessionAfterContextSwitch) {
  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  MockFunction<void(int)> check;
  {
    InSequence s;
    EXPECT_CALL(provider_bridge(), StartAutofillSession);
    EXPECT_CALL(check, Call(1));
    EXPECT_CALL(provider_bridge(), CancelSession());
    EXPECT_CALL(provider_bridge(), Reset());
    EXPECT_CALL(provider_bridge(), StartAutofillSession);
  }
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());
  check.Call(1);

  provider_bridge_delegate().OnSessionEndedByContextSwitch();
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());
}

// Tests that an idle context switch does not cancel an unrelated framework
// autofill session.
TEST_F(AndroidAutofillProviderTest,
       OnSessionEndedByContextSwitchWhenIdleDoesNotCancelSession) {
  EXPECT_CALL(provider_bridge(), CancelSession()).Times(0);
  EXPECT_CALL(provider_bridge(), Reset());
  provider_bridge_delegate().OnSessionEndedByContextSwitch();
}

// Tests that a focus change within the form of an ongoing autofill session
// results in a focus change event that is sent to Java.
TEST_F(AndroidAutofillProviderTest, OnFocusChangeInsideCurrentAutofillForm) {
  base::HistogramTester histogram_tester;

  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());

  MockFunction<void(int)> check;
  {
    InSequence s;
    EXPECT_CALL(provider_bridge(),
                OnFocusChanged(Optional(EqualsFieldInfo(/*index=*/1))));
    EXPECT_CALL(check, Call(1));
    EXPECT_CALL(provider_bridge(), OnFocusChanged(Eq(std::nullopt)));
    EXPECT_CALL(check, Call(2));
  }

  android_autofill_manager().OnFocusOnFormField(
      form, form.fields()[1].global_id(), AutofillManagerTestApi::pass_key());
  check.Call(1);
  android_autofill_manager().OnFocusOnNonFormField(
      AutofillManagerTestApi::pass_key());
  check.Call(2);
}

// Tests that triggering `OnAskForValuesToFill` with a field results in an
// update to last_focused_field_id. The update is important so that
// `AutofillProvider::RendererShouldAcceptDatalistSuggestion` is passed the
// correct field ID.
TEST_F(AndroidAutofillProviderTest, OnAskForValuesToFillFindsCorrectFieldId) {
  base::HistogramTester histogram_tester;

  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());

  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_id(),
            form.fields()[0].global_id());

  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[1].global_id());

  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_id(),
            form.fields()[1].global_id());
}

// Tests that the datalist popup is hidden when `UpdateCurrentField()` changes
// the active field (e.g. via `OnAskForValuesToFill()` or
// `OnSelectControlSelectionChanged()`), preventing a stale popup from staying
// open across field/frame changes (crbug.com/574635898).
TEST_F(AndroidAutofillProviderTest, HidesDatalistPopupWhenCurrentFieldChanges) {
  FormData form1 =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  test_api(form1).field(0).set_datalist_options(
      {SelectOption{.value = u"val1", .text = u"label1"}});
  FormData form2 = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form1, form2}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  EXPECT_CALL(provider_bridge(), HideDatalistPopup).Times(0);
  EXPECT_CALL(provider_bridge(), ShowDatalistPopup);
  android_autofill_manager().OnAskForValuesToFillTest(
      form1, form1.fields()[0].global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  // Querying the same field while it still has datalist options updates the
  // popup in place without hiding it first.
  EXPECT_CALL(provider_bridge(), HideDatalistPopup).Times(0);
  EXPECT_CALL(provider_bridge(), ShowDatalistPopup);
  android_autofill_manager().OnAskForValuesToFillTest(
      form1, form1.fields()[0].global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  // Switching to a different field via `OnAskForValuesToFill()` hides the
  // datalist popup.
  EXPECT_CALL(provider_bridge(), HideDatalistPopup);
  android_autofill_manager().OnAskForValuesToFillTest(
      form1, form1.fields()[1].global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  // Re-open the datalist popup on field 0, then switch fields via
  // `OnSelectControlSelectionChanged()` on an unlinked form.
  EXPECT_CALL(provider_bridge(), ShowDatalistPopup);
  android_autofill_manager().OnAskForValuesToFillTest(
      form1, form1.fields()[0].global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  EXPECT_CALL(provider_bridge(), HideDatalistPopup);
  autofill_provider().OnSelectControlSelectionChanged(
      &android_autofill_manager(), form2, form2.fields()[0]);
  Mock::VerifyAndClearExpectations(&provider_bridge());
}

// Tests that the datalist popup is hidden if the currently focused field is
// re-queried after its datalist options become empty.
TEST_F(AndroidAutofillProviderTest,
       HidesDatalistPopupWhenSameFieldLosesDatalistOptions) {
  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  test_api(form).field(0).set_datalist_options(
      {SelectOption{.value = u"val1", .text = u"label1"}});
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  EXPECT_CALL(provider_bridge(), ShowDatalistPopup);
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  test_api(form).field(0).set_datalist_options({});
  EXPECT_CALL(provider_bridge(), HideDatalistPopup);
  EXPECT_CALL(provider_bridge(), ShowDatalistPopup).Times(0);
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());
}

// Tests that `OnAskForValuesToFill()` forwards fresh `field.bounds()` to
// `ShowDatalistPopup()` even when `StartAutofillSession()` is skipped for an
// already-linked form.
TEST_F(AndroidAutofillProviderTest, ShowDatalistPopupPassesUpdatedFieldBounds) {
  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  constexpr gfx::RectF initial_bounds(10, 20, 100, 30);
  constexpr gfx::RectF updated_bounds(50, 80, 100, 30);
  test_api(form).field(0).set_bounds(initial_bounds);
  test_api(form).field(0).set_datalist_options(
      {SelectOption{.value = u"val1", .text = u"label1"}});
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  EXPECT_CALL(provider_bridge(), StartAutofillSession);
  EXPECT_CALL(provider_bridge(),
              ShowDatalistPopup(_, initial_bounds, /*is_rtl=*/false));
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  test_api(form).field(0).set_bounds(updated_bounds);
  EXPECT_CALL(provider_bridge(), StartAutofillSession).Times(0);
  EXPECT_CALL(provider_bridge(),
              ShowDatalistPopup(_, updated_bounds, /*is_rtl=*/false));
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());
}

// Tests that Java is informed about visibility changes of form fields connected
// to the current Autofill session if they are detected in focus change events.
TEST_F(AndroidAutofillProviderTest, NotifyAboutVisibilityChangeOnFocus) {
  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  // For Android Autofill, focusability is the same as visibility.
  test_api(form).field(0).set_is_focusable(false);
  test_api(form).field(2).set_is_focusable(false);

  // Start an Autofill session.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[1].global_id());

  test_api(form).field(0).set_is_focusable(true);
  test_api(form).field(2).set_is_focusable(true);

  EXPECT_CALL(provider_bridge(), OnFormFieldVisibilitiesDidChange(
                                     /*indices=*/UnorderedElementsAre(0, 2)));
  EXPECT_CALL(provider_bridge(),
              OnFocusChanged(Optional(EqualsFieldInfo(/*index=*/0))));
  android_autofill_manager().OnFocusOnFormField(
      form, form.fields()[0].global_id(), AutofillManagerTestApi::pass_key());
}

// Tests that asking for values to fill for a different form than that of the
// current Autofill session results in a restart of the session.
TEST_F(AndroidAutofillProviderTest, OnAskForValuesToFillOnOtherForm) {
  base::HistogramTester histogram_tester;

  FormData form1 = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  FormData form2 = CreateFormDataForFrame(
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/true),
      main_frame_token());
  android_autofill_manager().OnFormsSeen({form1, form2}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(provider_bridge(),
                StartAutofillSession(EqualsFormData(form1),
                                     EqualsFieldInfo(/*index=*/1),
                                     /*has_server_predictions=*/false));
    EXPECT_CALL(check, Call);
    EXPECT_CALL(provider_bridge(),
                StartAutofillSession(EqualsFormData(form2),
                                     EqualsFieldInfo(/*index=*/0),
                                     /*has_server_predictions=*/false));
    EXPECT_CALL(check, Call);
  }

  android_autofill_manager().OnAskForValuesToFillTest(
      form1, form1.fields()[1].global_id());
  check.Call();
  android_autofill_manager().OnAskForValuesToFillTest(
      form2, form2.fields()[0].global_id());
  check.Call();
}

// Tests that asking for values to fill on the same form as that of the current
// Autofill session results in a restart of the session if the form has changed.
TEST_F(AndroidAutofillProviderTest, OnAskForValuesToFillOnChangedForm) {
  base::HistogramTester histogram_tester;

  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  form.set_name_attribute(u"old_name");
  FormData form_changed = form;
  form_changed.set_name_attribute(u"changed_name");
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(
        provider_bridge(),
        StartAutofillSession(EqualsFormData(form), EqualsFieldInfo(/*index=*/1),
                             /*has_server_predictions=*/false));
    EXPECT_CALL(check, Call);
    EXPECT_CALL(provider_bridge(),
                StartAutofillSession(EqualsFormData(form_changed),
                                     EqualsFieldInfo(/*index=*/1),
                                     /*has_server_predictions=*/false));
    EXPECT_CALL(check, Call);
  }

  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[1].global_id());
  check.Call();
  android_autofill_manager().OnFormsSeen({form_changed}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnAskForValuesToFillTest(
      form_changed, form_changed.fields()[1].global_id());
  check.Call();
}

// Tests that with `kAutofillAndroidUseGlobalIdForFormComparison` enabled,
// dynamic changes to form attributes, field labels, or field count on the same
// `FormGlobalId` do not restart the ongoing Autofill session.
TEST_F(AndroidAutofillProviderTest,
       OnAskForValuesToFillOnChangedFormWithGlobalIdComparisonKeepsSession) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAutofillAndroidUseGlobalIdForFormComparison};

  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  form.set_name_attribute(u"old_name");
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  EXPECT_CALL(
      provider_bridge(),
      StartAutofillSession(EqualsFormData(form), EqualsFieldInfo(/*index=*/1),
                           /*has_server_predictions=*/false));
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[1].global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  FormData form_changed = form;
  form_changed.set_name_attribute(u"changed_name");
  test_api(form_changed).field(0).set_label(u"Updated First Name");
  FormFieldData injected_field = CreateTestFormField(
      /*label=*/"Injected", /*name=*/"injected", /*value=*/"",
      FormControlType::kInputText);
  injected_field.set_host_frame(main_frame_token());
  injected_field.set_origin(form.fields()[0].origin());
  test_api(form_changed).Append(injected_field);

  android_autofill_manager().OnFormsSeen({form_changed}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  EXPECT_CALL(provider_bridge(), StartAutofillSession).Times(0);
  android_autofill_manager().OnAskForValuesToFillTest(
      form_changed, form_changed.fields()[0].global_id());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_id(),
            form_changed.fields()[0].global_id());
}

// Tests that with `kAutofillAndroidUseGlobalIdForFormComparison` enabled,
// prepending a dynamically injected field preserves event routing by
// `FieldGlobalId` (reporting original session indices for existing fields,
// ignoring events on the injected field without restarting the session, and
// committing on submission).
TEST_F(AndroidAutofillProviderTest,
       DynamicFormModificationWithGlobalIdComparisonPreservesSessionEvents) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAutofillAndroidUseGlobalIdForFormComparison};

  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  test_api(form).field(0).set_is_focusable(false);
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // Start session on field 1 while field 0 is hidden/unfocusable.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[1].global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  // Prepend a new field at index 0 and make original field 0 (now at index 1 in
  // `changed_form`, still at index 0 in the session form) focusable.
  FormData changed_form = form;
  changed_form.set_name_attribute(u"mutated_form");
  test_api(changed_form).field(0).set_is_focusable(true);
  FormFieldData injected_field = CreateTestFormField(
      /*label=*/"Injected", /*name=*/"injected", /*value=*/"x",
      FormControlType::kInputText);
  injected_field.set_host_frame(main_frame_token());
  injected_field.set_origin(form.fields()[0].origin());
  test_api(changed_form).Insert(0, injected_field);
  android_autofill_manager().OnFormsSeen({changed_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // Focusing original field 0 (`changed_form.fields()[1]`) reports visibility
  // and focus changes using its index (`0`) in the session's `FormDataAndroid`.
  EXPECT_CALL(provider_bridge(),
              OnFormFieldVisibilitiesDidChange(ElementsAre(0)));
  EXPECT_CALL(provider_bridge(),
              OnFocusChanged(Optional(EqualsFieldInfo(/*index=*/0))));
  android_autofill_manager().OnFocusOnFormField(
      changed_form, changed_form.fields()[1].global_id(),
      AutofillManagerTestApi::pass_key());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  // Editing original field 1 (`changed_form.fields()[2]`) reports index `1` in
  // the session's `FormDataAndroid` and updates the value of that field.
  test_api(changed_form).field(2).set_value(u"UpdatedValue");
  EXPECT_CALL(provider_bridge(),
              OnFormFieldDidChange(EqualsFieldInfo(/*index=*/1)));
  android_autofill_manager().OnTextFieldValueChanged(
      changed_form, changed_form.fields()[2].global_id(),
      base::TimeTicks::Now(), AutofillManagerTestApi::pass_key());
  Mock::VerifyAndClearExpectations(&provider_bridge());
  ASSERT_TRUE(test_api(autofill_provider()).form());
  EXPECT_EQ(test_api(autofill_provider()).form()->form().fields()[1].value(),
            u"UpdatedValue");

  // Fields injected mid-session (here `changed_form.fields()[0]`) are not part
  // of the session's `FormDataAndroid`, so events on them are ignored rather
  // than restarting the session.
  EXPECT_CALL(provider_bridge(), StartAutofillSession).Times(0);
  EXPECT_CALL(provider_bridge(), OnFocusChanged).Times(0);
  EXPECT_CALL(provider_bridge(), OnFormFieldDidChange).Times(0);
  android_autofill_manager().OnFocusOnFormField(
      changed_form, changed_form.fields()[0].global_id(),
      AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnAskForValuesToFillTest(
      changed_form, changed_form.fields()[0].global_id());
  android_autofill_manager().OnTextFieldValueChanged(
      changed_form, changed_form.fields()[0].global_id(),
      base::TimeTicks::Now(), AutofillManagerTestApi::pass_key());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  // Submitting the mutated form still commits the session.
  EXPECT_CALL(provider_bridge(),
              OnFormSubmitted(mojom::SubmissionSource::FORM_SUBMISSION));
  android_autofill_manager().OnFormSubmitted(
      changed_form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
}

// Tests that asking for values to fill on the same form as that of the current
// Autofill session does not result in a restart of the session if the form
// has not changed.
TEST_F(AndroidAutofillProviderTest, OnAskForValuesToFillOnSameForm) {
  base::HistogramTester histogram_tester;

  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(
        provider_bridge(),
        StartAutofillSession(EqualsFormData(form), EqualsFieldInfo(/*index=*/1),
                             /*has_server_predictions=*/false));
    EXPECT_CALL(check, Call);
  }

  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[1].global_id());
  check.Call();
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());
}

// Tests that value changes in the form of the Autofill session are propagated
// to Java and to the state that `AndroidAutofillProvider` keeps.
TEST_F(AndroidAutofillProviderTest, OnTextFieldValueChanged) {
  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // Start Autofill session.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[1].global_id());

  // Simulate a value change.
  EXPECT_CALL(provider_bridge(),
              OnFormFieldDidChange(EqualsFieldInfo(/*index=*/1)));
  test_api(form).field(1).set_value(form.fields()[1].value() + u"x");
  android_autofill_manager().OnTextFieldValueChanged(
      form, form.fields()[1].global_id(), base::TimeTicks::Now(),
      AutofillManagerTestApi::pass_key());
  // The `FormDataAndroid` object owned by the provider is also updated.
  ASSERT_TRUE(test_api(autofill_provider()).form());
  EXPECT_EQ(test_api(autofill_provider()).form()->form().fields()[1].value(),
            form.fields()[1].value());
}

// Tests that value changes in a form that is not part of the current Autofill
// session are ignored.
TEST_F(AndroidAutofillProviderTest, OnTextFieldValueChangedInUnrelatedForm) {
  FormData form1 = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  FormData form2 = CreateFormDataForFrame(
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/true),
      main_frame_token());
  android_autofill_manager().OnFormsSeen({form1, form2}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // Start the Autofill session.
  android_autofill_manager().OnAskForValuesToFillTest(
      form1, form1.fields()[1].global_id());

  // Simulate a value change in a different form.
  EXPECT_CALL(provider_bridge(), OnFormFieldDidChange).Times(0);
  test_api(form2).field(1).set_value(form2.fields()[1].value() + u"x");
  android_autofill_manager().OnTextFieldValueChanged(
      form2, form2.fields()[1].global_id(), base::TimeTicks::Now(),
      AutofillManagerTestApi::pass_key());
}

// Tests that a form submission of an ongoing Autofill session is propagated to
// Java.
TEST_F(AndroidAutofillProviderTest, OnFormSubmitted) {
  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // Start an Autofill session.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());

  EXPECT_CALL(provider_bridge(),
              OnFormSubmitted(mojom::SubmissionSource::FORM_SUBMISSION));
  android_autofill_manager().OnFormSubmitted(
      form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
}

// Tests that submitting a form only records submission metrics for loggers
// matching the submitted form's FormTypes, and does not falsely log
// FillingAssistance=false for other forms interacted with on the same page.
TEST_F(AndroidAutofillProviderTest,
       OnFormSubmittedOnlyLogsMetricsForSubmittedFormTypes) {
  base::HistogramTester histogram_tester;

  FormData address_form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  FormData credit_card_form = CreateFormDataForFrame(
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/true),
      main_frame_token());
  android_autofill_manager().OnFormsSeen({address_form, credit_card_form},
                                         /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // Interact with the credit card form first, then switch to the address form.
  android_autofill_manager().OnAskForValuesToFillTest(
      credit_card_form, credit_card_form.fields()[0].global_id());
  android_autofill_manager().OnAskForValuesToFillTest(
      address_form, address_form.fields()[0].global_id());

  // Autofill the address form and submit only the address form.
  FormData filled_address_form = address_form;
  test_api(filled_address_form)
      .field(0)
      .set_is_autofilled_according_to_renderer(true);
  test_api(filled_address_form).field(0).set_value(u"Jane");
  android_autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, filled_address_form,
      address_form.main_frame_origin());

  android_autofill_manager().OnFormSubmitted(
      address_form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.Address", true, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.CreditCard", 0);
}

// Tests that on a login form whose username field is `<input type="email">`,
// interaction, filling, and submission are attributed to the Password logger
// rather than polluting the Address logger.
TEST_F(AndroidAutofillProviderTest,
       LoginFormEmailUsernameRoutesToPasswordLoggerOnly) {
  base::HistogramTester histogram_tester;

  FormData login_form;
  login_form.set_renderer_id(test::MakeFormRendererId());
  login_form.set_name(u"login_form");
  login_form.set_url(GURL("https://foo.com/form.html"));
  login_form.set_action(GURL("https://foo.com/submit.html"));
  login_form.set_main_frame_origin(url::Origin::Create(login_form.url()));
  login_form.set_fields(
      {CreateTestFormField(/*label=*/"Email", /*name=*/"email",
                           /*value=*/"", FormControlType::kInputEmail),
       CreateTestFormField(/*label=*/"Password", /*name=*/"password",
                           /*value=*/"", FormControlType::kInputPassword)});
  login_form = CreateFormDataForFrame(login_form, main_frame_token());

  android_autofill_manager().OnFormsSeen({login_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // User interacts with the email field only and accepts a credential fill
  // that populates both the email and password fields.
  android_autofill_manager().OnAskForValuesToFillTest(
      login_form, login_form.fields()[0].global_id());

  FormData filled_form = login_form;
  test_api(filled_form).field(0).set_is_autofilled_according_to_renderer(true);
  test_api(filled_form).field(0).set_value(u"user@example.com");
  test_api(filled_form).field(1).set_is_autofilled_according_to_renderer(true);
  test_api(filled_form).field(1).set_value(u"secret");
  android_autofill_manager().FillOrPreviewForm(mojom::ActionPersistence::kFill,
                                               filled_form,
                                               login_form.main_frame_origin());

  android_autofill_manager().OnFormSubmitted(
      login_form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.Address", 0);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.Password", true, 1);
}

// Tests that fields whose suggestions and filling are suppressed by default
// (here because of an unrecognized autocomplete attribute) don't make a form
// count as a form of their type.
TEST_F(AndroidAutofillProviderTest,
       UnrecognizedAutocompleteFieldsDoNotCountTowardsFormTypes) {
  base::HistogramTester histogram_tester;

  FormData form;
  form.set_renderer_id(test::MakeFormRendererId());
  form.set_name(u"form");
  form.set_url(GURL("https://foo.com/form.html"));
  form.set_action(GURL("https://foo.com/submit.html"));
  form.set_main_frame_origin(url::Origin::Create(form.url()));
  form.set_fields(
      {CreateTestFormField(/*label=*/"First Name", /*name=*/"firstname",
                           /*value=*/"", FormControlType::kInputText,
                           /*autocomplete=*/"garbage"),
       CreateTestFormField(/*label=*/"Middle Name", /*name=*/"middlename",
                           /*value=*/"", FormControlType::kInputText,
                           /*autocomplete=*/"garbage"),
       CreateTestFormField(/*label=*/"Last Name", /*name=*/"lastname",
                           /*value=*/"", FormControlType::kInputText,
                           /*autocomplete=*/"garbage"),
       CreateTestFormField(/*label=*/"Email", /*name=*/"email",
                           /*value=*/"", FormControlType::kInputEmail,
                           /*autocomplete=*/"garbage")});
  form = CreateFormDataForFrame(form, main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.Funnel.ParsedAsType2.Address", false, 1);

  // Without the autocomplete attribute, the same fields form an address form.
  FormData control_form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({control_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());
  histogram_tester.ExpectBucketCount(
      "Autofill.WebView.Funnel.ParsedAsType2.Address", true, 1);
}

// Tests that FillOrPreviewForm attributes the fill to all FieldTypeGroups
// present in the filled fields when a single form spans multiple groups.
TEST_F(AndroidAutofillProviderTest,
       FillOrPreviewFormAttributesAllFilledFieldTypeGroups) {
  base::HistogramTester histogram_tester;

  FormData combined_form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  FormData cc_form = CreateFormDataForFrame(
      CreateTestCreditCardFormData(/*is_https=*/true, /*use_month_type=*/true),
      main_frame_token());
  std::vector<FormFieldData> combined_fields = combined_form.fields();
  combined_fields.insert(combined_fields.end(), cc_form.fields().begin(),
                         cc_form.fields().end());
  combined_form.set_fields(std::move(combined_fields));

  android_autofill_manager().OnFormsSeen({combined_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // User triggers autofill from the first (Address) field and the autofill
  // service populates both an Address field and a CreditCard field.
  android_autofill_manager().OnAskForValuesToFillTest(
      combined_form, combined_form.fields()[0].global_id());

  FormData filled_form = combined_form;
  test_api(filled_form).field(0).set_is_autofilled_according_to_renderer(true);
  test_api(filled_form).field(0).set_value(u"Jane");
  const size_t cc_field_index =
      CreateTestPersonalInformationFormData().fields().size();
  test_api(filled_form)
      .field(cc_field_index)
      .set_is_autofilled_according_to_renderer(true);
  test_api(filled_form).field(cc_field_index).set_value(u"Jane Doe");
  android_autofill_manager().FillOrPreviewForm(
      mojom::ActionPersistence::kFill, filled_form,
      combined_form.main_frame_origin());

  android_autofill_manager().OnFormSubmitted(
      combined_form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.Address", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.CreditCard", true, 1);
}

// Tests that a postal address form emits both Address and PostalAddress
// variants for FillingAssistance, and does not emit EmailOnly.
TEST_F(AndroidAutofillProviderTest,
       PostalAddressFormEmitsAddressAndPostalAddressMetrics) {
  base::HistogramTester histogram_tester;

  FormData postal_form = CreateFormDataForFrame(
      GetFormData({NAME_FULL, ADDRESS_HOME_LINE1, ADDRESS_HOME_CITY,
                   ADDRESS_HOME_STATE, ADDRESS_HOME_ZIP}),
      main_frame_token());
  android_autofill_manager().OnFormsSeen({postal_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  android_autofill_manager().OnAskForValuesToFillTest(
      postal_form, postal_form.fields()[0].global_id());

  FormData filled_form = postal_form;
  test_api(filled_form).field(0).set_is_autofilled_according_to_renderer(true);
  test_api(filled_form).field(0).set_value(u"Jane Doe");
  android_autofill_manager().FillOrPreviewForm(mojom::ActionPersistence::kFill,
                                               filled_form,
                                               postal_form.main_frame_origin());

  android_autofill_manager().OnFormSubmitted(
      postal_form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.Address", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.PostalAddress", true, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.EmailOnly", 0);
}

// Tests that an email-only form emits both Address and EmailOnly variants for
// FillingAssistance, and does not emit PostalAddress.
TEST_F(AndroidAutofillProviderTest,
       EmailOnlyFormEmitsAddressAndEmailOnlyMetrics) {
  base::HistogramTester histogram_tester;

  FormData email_form =
      CreateFormDataForFrame(GetFormData({EMAIL_ADDRESS}), main_frame_token());
  android_autofill_manager().OnFormsSeen({email_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  android_autofill_manager().OnAskForValuesToFillTest(
      email_form, email_form.fields()[0].global_id());

  FormData filled_form = email_form;
  test_api(filled_form).field(0).set_is_autofilled_according_to_renderer(true);
  test_api(filled_form).field(0).set_value(u"jane@example.com");
  android_autofill_manager().FillOrPreviewForm(mojom::ActionPersistence::kFill,
                                               filled_form,
                                               email_form.main_frame_origin());

  android_autofill_manager().OnFormSubmitted(
      email_form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.Address", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.EmailOnly", true, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.PostalAddress", 0);
}

// Tests that FillingAcceptance is recorded as true when platform Autofill
// suggestions are displayed and accepted before form submission, and not
// recorded when suggestions were never displayed.
TEST_F(AndroidAutofillProviderTest,
       FillingAcceptanceRecordedOnSuggestionsShownAndFilled) {
  base::HistogramTester histogram_tester;

  FormData postal_form = CreateFormDataForFrame(
      GetFormData({NAME_FULL, ADDRESS_HOME_LINE1, ADDRESS_HOME_CITY,
                   ADDRESS_HOME_STATE, ADDRESS_HOME_ZIP}),
      main_frame_token());
  android_autofill_manager().OnFormsSeen({postal_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  android_autofill_manager().OnAskForValuesToFillTest(
      postal_form, postal_form.fields()[0].global_id());
  provider_bridge_delegate().OnDidShowSuggestions();

  FormData filled_form = postal_form;
  test_api(filled_form).field(0).set_is_autofilled_according_to_renderer(true);
  test_api(filled_form).field(0).set_value(u"Jane Doe");
  android_autofill_manager().FillOrPreviewForm(mojom::ActionPersistence::kFill,
                                               filled_form,
                                               postal_form.main_frame_origin());

  android_autofill_manager().OnFormSubmitted(
      postal_form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingAcceptance.Address", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingAcceptance.PostalAddress", true, 1);
}

// Tests that FillingAcceptance is recorded as false when platform Autofill
// suggestions (or the prefill bottom sheet) are shown and ignored before form
// submission.
TEST_F(AndroidAutofillProviderTest,
       FillingAcceptanceRecordedOnBottomSheetShownAndIgnored) {
  base::HistogramTester histogram_tester;

  FormData login_form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({login_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  android_autofill_manager().OnAskForValuesToFillTest(
      login_form, login_form.fields()[0].global_id());
  provider_bridge_delegate().OnShowBottomSheetResult(
      /*is_shown=*/true, /*provided_autofill_structure=*/true);

  android_autofill_manager().OnFormSubmitted(
      login_form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingAcceptance.Password", false, 1);
}

// Tests that filling via `OnAutofillAvailable()` caches `is_autofilled` in the
// provider's `FormDataAndroid`, forwards `OnDidAutofillForm()` only for the
// linked form, and records `FillingCorrectness2=true` when submitted unedited.
TEST_F(AndroidAutofillProviderTest,
       OnAutofillAvailableWithoutEditsRecordsFillingCorrectnessTrue) {
  base::HistogramTester histogram_tester;

  FormData postal_form = CreateFormDataForFrame(
      GetFormData({NAME_FULL, ADDRESS_HOME_LINE1, ADDRESS_HOME_CITY,
                   ADDRESS_HOME_STATE, ADDRESS_HOME_ZIP}),
      main_frame_token());
  FormData other_form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({postal_form, other_form},
                                         /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  android_autofill_manager().OnAskForValuesToFillTest(
      postal_form, postal_form.fields()[0].global_id());

  EXPECT_CALL(field_bridge(0), UpdateFieldFromJava)
      .WillOnce([](FormFieldData& field) {
        field.set_value(u"Jane Doe");
        field.set_is_autofilled_according_to_renderer(true);
      });
  provider_bridge_delegate().OnAutofillAvailable();

  EXPECT_TRUE(
      autofill_provider().GetCachedIsAutofilled(postal_form.fields()[0]));
  EXPECT_FALSE(
      autofill_provider().GetCachedIsAutofilled(postal_form.fields()[1]));

  // `OnDidAutofillForm()` is ignored for unlinked forms and forwarded to Java
  // for the linked session form.
  EXPECT_CALL(provider_bridge(), OnDidAutofillForm()).Times(0);
  android_autofill_manager().OnDidAutofillForm(
      other_form, AutofillManagerTestApi::pass_key());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  EXPECT_CALL(provider_bridge(), OnDidAutofillForm());
  android_autofill_manager().OnDidAutofillForm(
      postal_form, AutofillManagerTestApi::pass_key());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  android_autofill_manager().OnFormSubmitted(
      postal_form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingCorrectness2.Address", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingCorrectness2.PostalAddress", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FormSubmission.Autofilled2.Address", true,
      1);
  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.KeyMetrics.FormSubmission.NotAutofilled2.Address", 0);
}

// Tests that editing a field previously filled via `OnAutofillAvailable()`
// consults `GetCachedIsAutofilled()` (even after Blink clears
// `is_autofilled_according_to_renderer` on the incoming `FormData`), clears the
// cached autofilled flag, updates the Java field bridge, and records
// `FillingCorrectness2=false` upon submission.
TEST_F(AndroidAutofillProviderTest,
       EditingAutofilledFieldRecordsFillingCorrectnessFalse) {
  base::HistogramTester histogram_tester;

  FormData postal_form = CreateFormDataForFrame(
      GetFormData({NAME_FULL, ADDRESS_HOME_LINE1, ADDRESS_HOME_CITY,
                   ADDRESS_HOME_STATE, ADDRESS_HOME_ZIP}),
      main_frame_token());
  android_autofill_manager().OnFormsSeen({postal_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  android_autofill_manager().OnAskForValuesToFillTest(
      postal_form, postal_form.fields()[0].global_id());

  EXPECT_CALL(field_bridge(0), UpdateFieldFromJava)
      .WillOnce([](FormFieldData& field) {
        field.set_value(u"Jane Doe");
        field.set_is_autofilled_according_to_renderer(true);
      });
  provider_bridge_delegate().OnAutofillAvailable();
  ASSERT_TRUE(
      autofill_provider().GetCachedIsAutofilled(postal_form.fields()[0]));

  // Blink clears `is_autofilled_according_to_renderer` before sending the
  // value-changed notification.
  FormData edited_form = postal_form;
  test_api(edited_form).field(0).set_value(u"Jane Roe");
  test_api(edited_form).field(0).set_is_autofilled_according_to_renderer(false);

  EXPECT_CALL(field_bridge(0), UpdateValue(std::u16string_view(u"Jane Roe")));
  EXPECT_CALL(provider_bridge(),
              OnFormFieldDidChange(EqualsFieldInfo(/*index=*/0)));
  android_autofill_manager().OnTextFieldValueChanged(
      edited_form, edited_form.fields()[0].global_id(), base::TimeTicks::Now(),
      AutofillManagerTestApi::pass_key());
  EXPECT_FALSE(
      autofill_provider().GetCachedIsAutofilled(edited_form.fields()[0]));

  android_autofill_manager().OnFormSubmitted(
      edited_form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingCorrectness2.Address", false, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingCorrectness2.PostalAddress", false,
      1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FormSubmission.Autofilled2.Address", true,
      1);
  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.KeyMetrics.FormSubmission.NotAutofilled2.Address", 0);
}

// Tests that typing into an unfilled field of a partially autofilled form does
// not mark the autofilled fields as edited, keeping `FillingCorrectness2=true`.
TEST_F(AndroidAutofillProviderTest,
       TypingIntoUnfilledFieldOfAutofilledFormKeepsFillingCorrectnessTrue) {
  base::HistogramTester histogram_tester;

  FormData postal_form = CreateFormDataForFrame(
      GetFormData({NAME_FULL, ADDRESS_HOME_LINE1, ADDRESS_HOME_CITY,
                   ADDRESS_HOME_STATE, ADDRESS_HOME_ZIP}),
      main_frame_token());
  android_autofill_manager().OnFormsSeen({postal_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  android_autofill_manager().OnAskForValuesToFillTest(
      postal_form, postal_form.fields()[0].global_id());

  EXPECT_CALL(field_bridge(0), UpdateFieldFromJava)
      .WillOnce([](FormFieldData& field) {
        field.set_value(u"Jane Doe");
        field.set_is_autofilled_according_to_renderer(true);
      });
  provider_bridge_delegate().OnAutofillAvailable();

  // Type into unfilled field 1 (`ADDRESS_HOME_LINE1`).
  FormData typed_form = postal_form;
  test_api(typed_form).field(0).set_value(u"Jane Doe");
  test_api(typed_form).field(0).set_is_autofilled_according_to_renderer(true);
  test_api(typed_form).field(1).set_value(u"123 Main St");
  android_autofill_manager().OnTextFieldValueChanged(
      typed_form, typed_form.fields()[1].global_id(), base::TimeTicks::Now(),
      AutofillManagerTestApi::pass_key());

  android_autofill_manager().OnFormSubmitted(
      typed_form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingCorrectness2.Address", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingCorrectness2.PostalAddress", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FormSubmission.Autofilled2.Address", true,
      1);
  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.KeyMetrics.FormSubmission.NotAutofilled2.Address", 0);
}

// Tests that typing manually without autofill records
// `FormSubmission.NotAutofilled2` (`true` on submission, `false` on navigation
// without submission) and omits `FillingCorrectness2`.
TEST_F(AndroidAutofillProviderTest,
       TypingWithoutAutofillRecordsNotAutofilledSubmission) {
  base::HistogramTester histogram_tester;

  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());
  test_api(form).field(0).set_value(u"Jane");
  android_autofill_manager().OnTextFieldValueChanged(
      form, form.fields()[0].global_id(), base::TimeTicks::Now(),
      AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnFormSubmitted(
      form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FormSubmission.NotAutofilled2.Address", true,
      1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.Address", false, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.KeyMetrics.FillingCorrectness2.Address", 0);

  // Now type into a new form and navigate away without submitting.
  FormData abandoned_form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({abandoned_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnAskForValuesToFillTest(
      abandoned_form, abandoned_form.fields()[0].global_id());
  test_api(abandoned_form).field(0).set_value(u"John");
  android_autofill_manager().OnTextFieldValueChanged(
      abandoned_form, abandoned_form.fields()[0].global_id(),
      base::TimeTicks::Now(), AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectBucketCount(
      "Autofill.WebView.KeyMetrics.FormSubmission.NotAutofilled2.Address",
      false, 1);
}

// Tests that if Android Autofill is disabled in OS settings, no funnel or key
// metrics are logged by AndroidFormEventLogger.
TEST_F(AndroidAutofillProviderTest,
       DoNotLogFormEventMetricsWhenAutofillDisabled) {
  ON_CALL(provider_bridge(), IsAutofillDisabled).WillByDefault(Return(true));
  Reset(autofill_driver());

  base::HistogramTester histogram_tester;
  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());
  android_autofill_manager().OnTextFieldValueChanged(
      form, form.fields()[0].global_id(), base::TimeTicks::Now(),
      AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnFormSubmitted(
      form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.Funnel.ParsedAsType2.Address", 0);
  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.Funnel.InteractionAfterParsedAsType2.Address", 0);
  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.Funnel.FillAfterInteraction2.Address", 0);
  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.Address", 0);
  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.KeyMetrics.FormSubmission.NotAutofilled2.Address", 0);
}

// Tests that a form submission of an ongoing Autofill session with source
// DOM_MUTATION_AFTER_AUTOFILL is propagated to Java for password forms.
TEST_F(AndroidAutofillProviderTest,
       DomMutationAfterAutofillFormSubmission_PasswordForm) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAutofillAcceptDomMutationAfterAutofillSubmission};
  FormData form =
      CreateFormDataForFrame(CreateTestPasswordFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // Start an Autofill session.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());

  EXPECT_CALL(
      provider_bridge(),
      OnFormSubmitted(mojom::SubmissionSource::DOM_MUTATION_AFTER_AUTOFILL))
      .Times(1);
  android_autofill_manager().OnFormSubmitted(
      form, mojom::SubmissionSource::DOM_MUTATION_AFTER_AUTOFILL,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.Password", false, 1);
}

// Tests that a form submission of an ongoing Autofill session with source
// DOM_MUTATION_AFTER_AUTOFILL is not propagated to Java for non-password forms.
TEST_F(AndroidAutofillProviderTest,
       DomMutationAfterAutofillFormSubmission_NonPasswordForm) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAutofillAcceptDomMutationAfterAutofillSubmission};
  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // Start an Autofill session.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());

  EXPECT_CALL(
      provider_bridge(),
      OnFormSubmitted(mojom::SubmissionSource::DOM_MUTATION_AFTER_AUTOFILL))
      .Times(0);
  android_autofill_manager().OnFormSubmitted(
      form, mojom::SubmissionSource::DOM_MUTATION_AFTER_AUTOFILL,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.Address", 0);
}

// Tests that a form submission with source DOM_MUTATION_AFTER_AUTOFILL is
// neither propagated to Java nor recorded as a submission for password forms if
// `kAutofillAcceptDomMutationAfterAutofillSubmission` is disabled.
TEST_F(AndroidAutofillProviderTest,
       DomMutationAfterAutofillFormSubmission_PasswordFormFeatureDisabled) {
  base::HistogramTester histogram_tester;
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillAcceptDomMutationAfterAutofillSubmission);
  FormData form =
      CreateFormDataForFrame(CreateTestPasswordFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // Start an Autofill session.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());

  EXPECT_CALL(
      provider_bridge(),
      OnFormSubmitted(mojom::SubmissionSource::DOM_MUTATION_AFTER_AUTOFILL))
      .Times(0);
  android_autofill_manager().OnFormSubmitted(
      form, mojom::SubmissionSource::DOM_MUTATION_AFTER_AUTOFILL,
      AutofillManagerTestApi::pass_key());
  Reset(autofill_driver());

  histogram_tester.ExpectTotalCount(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.Password", 0);
}

// Tests that a form submission of an ongoing Autofill session is propagated to
// Java directly on submission, even if the form submission was not known to be
// a success.
TEST_F(AndroidAutofillProviderTest, FormSubmissionHappensDirectly) {
  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // Start an Autofill session.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());

  EXPECT_CALL(
      provider_bridge(),
      OnFormSubmitted(mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED));
  android_autofill_manager().OnFormSubmitted(
      form, mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED,
      AutofillManagerTestApi::pass_key());
}

// Tests the predictions from `password_manager::FormDataParser` are used to
// overwrite all type predictions of the respective `FormDataAndroidField`s.
TEST_F(AndroidAutofillProviderTest,
       UsePasswordManagerOverridesInPrefillRequest) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  ASSERT_TRUE(android_autofill_manager().FindCachedFormById(form.global_id()));

  auto has_field_type = [](FieldType field_type) {
    return Pointee(
        Property(&FormFieldDataAndroid::field_types, Eq(field_type)));
  };
  EXPECT_CALL(provider_bridge(),
              SendPrefillRequest(EqualsFormDataWithFields(
                  form, ElementsAre(has_field_type(FieldType::USERNAME),
                                    has_field_type(FieldType::PASSWORD)))));
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      form.global_id());
}

// Tests that the session id used in a prefill request is also used for starting
// the Autofill session even if the forms are not similar as long as their form
// signatures (and predictions) match.
TEST_F(AndroidAutofillProviderTest,
       SessionIdIsReusedForCachedFormsAsLongAsPredictionsAgree) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  ASSERT_TRUE(android_autofill_manager().FindCachedFormById(form.global_id()));
  FormData changed_form = form;
  changed_form.set_name_attribute(changed_form.name_attribute() +
                                  u"some-suffix");

  SessionId cache_session_id = SessionId(0);
  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(provider_bridge(), SendPrefillRequest(EqualsFormData(form)))
        .WillOnce(SaveSessionId(&cache_session_id));
    EXPECT_CALL(check, Call);
    // Pass a lambda to perform the check because passing `cache_session_id`
    // would match against the current value of cache_session_id (0).
    EXPECT_CALL(provider_bridge(),
                StartAutofillSession(
                    EqualsFormDataWithSessionId(
                        changed_form, Truly([&cache_session_id](SessionId id) {
                          return id == cache_session_id;
                        })),
                    EqualsFieldInfo(/*index=*/0),
                    /*has_server_predictions=*/true));
  }

  // Upon receiving server predictions a prefill request should be sent.
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      form.global_id());
  check.Call();

  // The changed form has the same signature as the cached form - therefore it
  // should have the session id of the cached form.
  ASSERT_EQ(CalculateFormSignature(form), CalculateFormSignature(changed_form));
  android_autofill_manager().OnFormsSeen({changed_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnAskForValuesToFillTest(
      changed_form, changed_form.fields().front().global_id());
}

// Tests that new document navigation (manager reset) cancels the ongoing
// autofill session
TEST_F(AndroidAutofillProviderTest, CancelSessionOnNavigation) {
  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  EXPECT_CALL(
      provider_bridge(),
      StartAutofillSession(EqualsFormData(form), EqualsFieldInfo(/*index=*/0),
                           /*has_server_predictions=*/false));
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());

  EXPECT_CALL(provider_bridge(), CancelSession());
  Reset(autofill_driver());
}

// Tests that wrapping the 16-bit SessionId counter cancels the ongoing Android
// Autofill session so that recycled session IDs cannot collide with responses
// cached by the framework for an earlier form (crbug.com/574587405).
TEST_F(AndroidAutofillProviderTest, CancelSessionOnSessionIdWraparound) {
  FormData form1 =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  FormData form2 = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form1, form2}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  EXPECT_CALL(provider_bridge(), CancelSession()).Times(0);
  EXPECT_CALL(
      provider_bridge(),
      StartAutofillSession(EqualsFormDataWithSessionId(form1, SessionId(1)),
                           EqualsFieldInfo(/*index=*/0),
                           /*has_server_predictions=*/false));
  android_autofill_manager().OnAskForValuesToFillTest(
      form1, form1.fields().front().global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  // Advance the session ID counter to the maximum 16-bit value.
  test_api(autofill_provider()).set_last_session_id(SessionId(0xffff));

  {
    InSequence s;
    EXPECT_CALL(provider_bridge(), CancelSession());
    EXPECT_CALL(
        provider_bridge(),
        StartAutofillSession(EqualsFormDataWithSessionId(form2, SessionId(1)),
                             EqualsFieldInfo(/*index=*/0),
                             /*has_server_predictions=*/false));
  }
  android_autofill_manager().OnAskForValuesToFillTest(
      form2, form2.fields().front().global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());
}

// Tests that OnSelectControlSelectionChanged updates the current field's origin
// when the feature flag is enabled.
TEST_F(AndroidAutofillProviderTest,
       OnSelectControlSelectionChangedUpdatesOrigin) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAndroidAutofillFieldsUpdatedOnSelect};

  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  FormFieldData field = form.fields()[0];
  url::Origin select_origin = url::Origin::Create(GURL("https://bar.com"));
  field.set_origin(select_origin);

  // Simulate OnSelectControlSelectionChanged on an unlinked form.
  autofill_provider().OnSelectControlSelectionChanged(
      &android_autofill_manager(), form, field);

  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            select_origin);
}

// Tests that OnSelectControlSelectionChanged updates the origin when the
// selection change occurs on the currently focused field.
TEST_F(AndroidAutofillProviderTest,
       OnSelectControlSelectionChangedUpdatesOriginForFocusedField) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAndroidAutofillFieldsUpdatedOnSelect};

  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // Start an Autofill session on field 0.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());

  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            form.fields()[0].origin());

  // Update selection on the same focused field.
  FormFieldData field = form.fields()[0];
  url::Origin new_origin = url::Origin::Create(GURL("https://bar.com"));
  field.set_origin(new_origin);

  autofill_provider().OnSelectControlSelectionChanged(
      &android_autofill_manager(), form, field);

  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            new_origin);
}

// Tests that an unfocused select control's value change in a multi-origin form
// does not overwrite the active session's focused field origin (b/552440317).
TEST_F(AndroidAutofillProviderTest,
       UnfocusedSelectDoesNotOverwriteFocusedFieldOrigin) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAndroidAutofillFieldsUpdatedOnSelect};

  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  url::Origin iframe_origin =
      url::Origin::Create(GURL("https://iframe-payment.example"));
  url::Origin parent_origin =
      url::Origin::Create(GURL("https://parent-attacker.example"));

  test_api(form).field(0).set_origin(iframe_origin);
  test_api(form).field(1).set_origin(parent_origin);

  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // 1. User taps and focuses field 0 inside the iframe.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());

  ASSERT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            iframe_origin);

  // 2. Parent page mutates unfocused select field 1.
  autofill_provider().OnSelectControlSelectionChanged(
      &android_autofill_manager(), form, form.fields()[1]);

  // The active session origin must remain iframe_origin.
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            iframe_origin);
}

// Tests that when kAndroidAutofillFieldsUpdatedOnSelect is disabled
// (killswitch), an unfocused select control does NOT overwrite the active
// session origin.
TEST_F(AndroidAutofillProviderTest,
       UnfocusedSelectWithFeatureDisabledPreservesFocusedFieldOrigin) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAndroidAutofillFieldsUpdatedOnSelect);

  FormData form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  url::Origin iframe_origin =
      url::Origin::Create(GURL("https://iframe-payment.example"));
  url::Origin parent_origin =
      url::Origin::Create(GURL("https://parent-attacker.example"));

  test_api(form).field(0).set_origin(iframe_origin);
  test_api(form).field(1).set_origin(parent_origin);

  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // 1. User taps and focuses field 0 inside the iframe.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());

  ASSERT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            iframe_origin);

  // 2. Parent page mutates unfocused select field 1.
  autofill_provider().OnSelectControlSelectionChanged(
      &android_autofill_manager(), form, form.fields()[1]);

  // With the feature disabled, the active session origin is preserved.
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            iframe_origin);
}

// Tests that a cross-origin `OnAskForValuesToFill()` call on a linked
// multi-origin form starts a new Autofill session with a new SessionId so that
// datasets from the previous origin's session are invalidated
// (crbug.com/578317115).
TEST_F(AndroidAutofillProviderTest,
       CrossOriginAskForValuesToFillOnLinkedFormStartsNewSession) {
  content::RenderFrameHost* cross_origin_frame =
      content::RenderFrameHostTester::For(main_frame())
          ->AppendChild(std::string("cross_origin"));
  cross_origin_frame = NavigateAndCommitFrame(
      cross_origin_frame, GURL("https://other-origin.example"));

  url::Origin main_origin = url::Origin::Create(GURL("https://main.example"));
  url::Origin other_origin =
      url::Origin::Create(GURL("https://other-origin.example"));

  FormData form = GetFormData({
      .fields = {{
                     .host_frame = main_frame_token(),
                     .origin = main_origin,
                 },
                 {
                     .host_frame = LocalFrameToken(
                         cross_origin_frame->GetFrameToken().value()),
                     .origin = other_origin,
                 }},
      .url = "https://main.example/form.html",
      .main_frame_origin = main_origin,
  });

  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // 1. User taps and focuses field 0 on main.example.
  SessionId first_session_id = SessionId(0);
  EXPECT_CALL(
      provider_bridge(),
      StartAutofillSession(EqualsFormData(form), EqualsFieldInfo(/*index=*/0),
                           /*has_server_predictions=*/false))
      .WillOnce(WithArg<0>(SaveSessionId(&first_session_id)));
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[0].global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  ASSERT_EQ(test_api(autofill_provider()).last_focused_field_id(),
            form.fields()[0].global_id());
  ASSERT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            main_origin);
  ASSERT_EQ(test_api(autofill_provider()).last_queried_field_rfh_id(),
            main_frame()->GetGlobalId());

  // 2. `OnAskForValuesToFill()` for cross-origin field 1 on the same linked
  // form must start a new session with a different SessionId.
  SessionId second_session_id = SessionId(0);
  EXPECT_CALL(
      provider_bridge(),
      StartAutofillSession(EqualsFormData(form), EqualsFieldInfo(/*index=*/1),
                           /*has_server_predictions=*/false))
      .WillOnce(WithArg<0>(SaveSessionId(&second_session_id)));
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields()[1].global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  EXPECT_NE(first_session_id, second_session_id);
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_id(),
            form.fields()[1].global_id());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            other_origin);
  EXPECT_EQ(test_api(autofill_provider()).last_queried_field_rfh_id(),
            cross_origin_frame->GetGlobalId());
}

class AndroidAutofillProviderWithCredManTest
    : public AndroidAutofillProviderTestBase {
 public:
  void SetUp() override {
    AndroidAutofillProviderTestBase::SetUp();

    autofill_provider().MaybeInitKeyboardSuppressor();
    webauthn::WebAuthnClientAndroid::SetClient(
        std::make_unique<webauthn::StubWebAuthnClientAndroid>());
    NavigateMainFrameTo(GURL("https://foo.com"));
  }

  void TearDown() override {
    webauthn::WebAuthnClientAndroid::ClearClientForTesting();
    AndroidAutofillProviderTestBase::TearDown();
  }

  void NavigateMainFrameTo(const GURL& url) {
    // Navigation creates the AndroidAutofillManager for the main frame.
    NavigateAndCommit(url);
    FocusWebContentsOnMainFrame();

    // Load a form with webuthn-annotated username and regular password fields.
    test_webauthn_form_ = CreateFormDataForFrame(
        CreateTestWebAuthnPasswordFormData(), main_frame_token());
    url::Origin origin = url::Origin::Create(url);
    test_api(test_webauthn_form_).field(0).set_origin(origin);
    test_api(test_webauthn_form_).field(1).set_origin(origin);

    InitializeWebAuthnFactoryWithMock();
  }

  void InitializeWebAuthnFactoryWithMock() {
    auto mock_cred_man_delegate =
        std::make_unique<NiceMock<webauthn::MockWebAuthnCredManDelegate>>();
    webauthn::test_api(web_authn_delegate_factory())
        .EmplaceDelegateForFrame(main_frame(),
                                 std::move(mock_cred_man_delegate));

    ON_CALL(cred_man_delegate(), HasPasskeys())
        .WillByDefault(
            Return(webauthn::WebAuthnCredManDelegate::State::kHasPasskeys));
  }

  webauthn::WebAuthnCredManDelegateFactory* web_authn_delegate_factory() {
    return webauthn::WebAuthnCredManDelegateFactory::GetFactory(web_contents());
  }

  const FormData& test_form() const { return test_webauthn_form_; }

  const FormFieldData& webauthn_email_field() const {
    return test_form().fields()[0];
  }

  const FormFieldData& non_webauthn_password_field() const {
    return test_form().fields()[1];
  }

  void FocusFormField(const FormFieldData& field) {
    // TODO(crbug.com/537704721): This is a hack to make the tests happy.
    // Otherwise, the tests rely on a particular, unrealistic order of events.
    // So either the tests or the production code are wrong.
    test_api(autofill_provider())
        .StartNewSession(&android_autofill_manager(), test_webauthn_form_,
                         field);

    android_autofill_manager().OnFocusOnFormField(
        test_webauthn_form_, field.global_id(),
        AutofillManagerTestApi::pass_key());
    android_autofill_manager().OnAskForValuesToFillTest(test_webauthn_form_,
                                                        field.global_id());
  }

  void StartSessionOnField(const FormData& form, const FormFieldData& field) {
    android_autofill_manager().OnAskForValuesToFillTest(form,
                                                        field.global_id());
  }

  base::RepeatingCallback<void(bool)> TriggerLongPressCredMan() {
    base::RepeatingCallback<void(bool)> completed_callback;
    EXPECT_CALL(cred_man_delegate(), SetRequestCompletionCallback)
        .WillOnce(SaveArg<0>(&completed_callback));
    EXPECT_CALL(
        cred_man_delegate(),
        TriggerCredManUi(
            Eq(webauthn::WebAuthnCredManDelegate::RequestPasswords(false))));
    test_api(autofill_provider()).OnTriggerPasskeyRequest();
    Mock::VerifyAndClearExpectations(&cred_man_delegate());
    return completed_callback;
  }

  void DismissCredManSheet(base::RepeatingCallback<void(bool)> callback,
                           bool success = false) {
    EXPECT_CALL(cred_man_delegate(), SetRequestCompletionCallback);
    callback.Run(success);
    Mock::VerifyAndClearExpectations(&cred_man_delegate());
  }

  webauthn::MockWebAuthnCredManDelegate& cred_man_delegate() {
    return *static_cast<webauthn::MockWebAuthnCredManDelegate*>(
        web_authn_delegate_factory()->GetRequestDelegate(main_frame()));
  }

  TouchToFillKeyboardSuppressor& keyboard_suppressor() {
    return test_api(autofill_provider()).keyboard_suppressor();
  }

 private:
  FormData test_webauthn_form_;
};

TEST_F(AndroidAutofillProviderWithCredManTest, CallsCredManOnlyOnce) {
  EXPECT_CALL(cred_man_delegate(),
              TriggerCredManUi(Eq(
                  webauthn::WebAuthnCredManDelegate::RequestPasswords(false))));
  FocusFormField(webauthn_email_field());

  // No further call!
  FocusFormField(non_webauthn_password_field());
  FocusFormField(webauthn_email_field());
}

TEST_F(AndroidAutofillProviderWithCredManTest,
       CallsCredManAgainAfterNavigation) {
  EXPECT_CALL(cred_man_delegate(),
              TriggerCredManUi(Eq(
                  webauthn::WebAuthnCredManDelegate::RequestPasswords(false))));
  FocusFormField(webauthn_email_field());

  // Navigate which allows CredMan to be shown again.
  NavigateMainFrameTo(GURL("https://foo.com/to-do-stuff"));
  EXPECT_CALL(cred_man_delegate(),
              TriggerCredManUi(Eq(
                  webauthn::WebAuthnCredManDelegate::RequestPasswords(false))));
  FocusFormField(webauthn_email_field());
}

TEST_F(AndroidAutofillProviderWithCredManTest,
       SuppressesKeyboardForCredManCall) {
  // Since CredMan handles this focus, stop the propagation of the focus event.
  EXPECT_CALL(provider_bridge(), OnFocusChanged).Times(0);
  EXPECT_CALL(cred_man_delegate(),
              TriggerCredManUi(Eq(
                  webauthn::WebAuthnCredManDelegate::RequestPasswords(false))));
  base::RepeatingCallback<void(bool)> completed_callback;
  EXPECT_CALL(cred_man_delegate(), SetRequestCompletionCallback)
      .WillOnce(SaveArg<0>(&completed_callback));
  FocusFormField(webauthn_email_field());

  // Keyboard is suppressed while CredMan is showing.
  EXPECT_TRUE(keyboard_suppressor().is_suppressing());
  Mock::VerifyAndClearExpectations(&cred_man_delegate());

  // After resetting CredMan, the keyboard suppressing stopped.
  completed_callback.Run(/*success=*/true);
  EXPECT_FALSE(keyboard_suppressor().is_suppressing());
}

// Tests that the keyboard is still suppressed for a field that intends to show
// CredMan when prefill keyboard suppression is disabled.
TEST_F(AndroidAutofillProviderWithCredManTest,
       SuppressesKeyboardBeforeCredManCallWhenPrefillSuppressionIsDisabled) {
  base::test::ScopedFeatureList feature_list(
      features::kAndroidAutofillDisablePrefillKeyboardSuppression);

  keyboard_suppressor().OnBeforeAskForValuesToFill(
      android_autofill_manager(), test_form().global_id(),
      webauthn_email_field().global_id(), test_form());

  EXPECT_TRUE(keyboard_suppressor().is_suppressing());
}

// Tests that the keyboard is still suppressed while CredMan is showing when
// prefill keyboard suppression is disabled.
TEST_F(AndroidAutofillProviderWithCredManTest,
       SuppressesKeyboardForCredManWhenPrefillSuppressionIsDisabled) {
  base::test::ScopedFeatureList feature_list(
      features::kAndroidAutofillDisablePrefillKeyboardSuppression);
  EXPECT_CALL(provider_bridge(), OnFocusChanged).Times(0);
  EXPECT_CALL(cred_man_delegate(),
              TriggerCredManUi(Eq(
                  webauthn::WebAuthnCredManDelegate::RequestPasswords(false))));
  base::RepeatingCallback<void(bool)> completed_callback;
  EXPECT_CALL(cred_man_delegate(), SetRequestCompletionCallback)
      .WillOnce(SaveArg<0>(&completed_callback));
  FocusFormField(webauthn_email_field());

  EXPECT_TRUE(keyboard_suppressor().is_suppressing());
  Mock::VerifyAndClearExpectations(&cred_man_delegate());

  completed_callback.Run(/*success=*/true);
  EXPECT_FALSE(keyboard_suppressor().is_suppressing());
}

TEST_F(AndroidAutofillProviderWithCredManTest,
       LogConditionalPasskeysFlowPasskeysAvailableMetricWithPasskeys) {
  base::HistogramTester histogram_tester;
  ON_CALL(cred_man_delegate(), HasPasskeys())
      .WillByDefault(
          Return(webauthn::WebAuthnCredManDelegate::State::kHasPasskeys));

  // Focus the form field.
  base::RepeatingCallback<void(bool)> completed_callback;
  EXPECT_CALL(cred_man_delegate(), SetRequestCompletionCallback)
      .WillOnce(SaveArg<0>(&completed_callback));
  FocusFormField(webauthn_email_field());

  // Keyboard is suppressed while CredMan is showing.
  EXPECT_TRUE(keyboard_suppressor().is_suppressing());
  Mock::VerifyAndClearExpectations(&cred_man_delegate());

  // Hide CredMan.
  completed_callback.Run(/*success=*/true);

  histogram_tester.ExpectUniqueSample(
      "Autofill.ConditionalPasskeysFlow.PasskeysState",
      webauthn::WebAuthnCredManDelegate::State::kHasPasskeys, 1);
}

TEST_F(AndroidAutofillProviderWithCredManTest,
       LogConditionalPasskeysFlowPasskeysAvailableOnLongPress) {
  base::HistogramTester histogram_tester;
  ON_CALL(cred_man_delegate(), HasPasskeys())
      .WillByDefault(
          Return(webauthn::WebAuthnCredManDelegate::State::kNoPasskeys));

  // Focus the form field which has no immediate passkey effect.
  FocusFormField(webauthn_email_field());
  EXPECT_FALSE(keyboard_suppressor().is_suppressing());

  // Trigger CredMan via long-press, then dismiss and verify callback cleanup,
  // no unexpected focus notification, and histogram emission.
  base::RepeatingCallback<void(bool)> completed_callback =
      TriggerLongPressCredMan();
  ASSERT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());

  EXPECT_CALL(provider_bridge(), OnFocusChanged).Times(0);
  DismissCredManSheet(completed_callback);
  EXPECT_FALSE(test_api(autofill_provider()).is_credman_sheet_showing());
  histogram_tester.ExpectUniqueSample(
      "Autofill.ConditionalPasskeysFlow.PasskeysState",
      webauthn::WebAuthnCredManDelegate::State::kNoPasskeys, 1);
}

TEST_F(AndroidAutofillProviderWithCredManTest,
       LogConditionalPasskeysFlowPasskeysUnavailableWithoutPasskeys) {
  base::HistogramTester histogram_tester;
  ON_CALL(cred_man_delegate(), HasPasskeys())
      .WillByDefault(
          Return(webauthn::WebAuthnCredManDelegate::State::kNoPasskeys));

  // Focus the form field.
  EXPECT_CALL(cred_man_delegate(), SetRequestCompletionCallback).Times(0);
  FocusFormField(webauthn_email_field());

  // Don't expect Keyboard without CredMan showing.
  EXPECT_FALSE(keyboard_suppressor().is_suppressing());
  Mock::VerifyAndClearExpectations(&cred_man_delegate());

  histogram_tester.ExpectUniqueSample(
      "Autofill.ConditionalPasskeysFlow.PasskeysState",
      webauthn::WebAuthnCredManDelegate::State::kNoPasskeys, 0);
}

TEST_F(AndroidAutofillProviderWithCredManTest, NoCredManWithoutAnnotation) {
  EXPECT_CALL(provider_bridge(), OnFocusChanged);
  EXPECT_CALL(cred_man_delegate(), TriggerCredManUi).Times(0);
  FocusFormField(non_webauthn_password_field());

  EXPECT_FALSE(keyboard_suppressor().is_suppressing());

  test_api(autofill_provider()).OnTriggerPasskeyRequest();
  EXPECT_FALSE(test_api(autofill_provider()).is_credman_sheet_showing());
}

TEST_F(AndroidAutofillProviderWithCredManTest, SkipsCredManCallBeforeReady) {
  ON_CALL(cred_man_delegate(), HasPasskeys())
      .WillByDefault(
          Return(webauthn::WebAuthnCredManDelegate::State::kNotReady));

  EXPECT_CALL(cred_man_delegate(), TriggerCredManUi).Times(0);
  FocusFormField(webauthn_email_field());
}

TEST_F(AndroidAutofillProviderWithCredManTest,
       SkipsLongPressCredManCallBeforeReady) {
  ON_CALL(cred_man_delegate(), HasPasskeys())
      .WillByDefault(
          Return(webauthn::WebAuthnCredManDelegate::State::kNotReady));
  StartSessionOnField(test_form(), webauthn_email_field());

  EXPECT_CALL(cred_man_delegate(), SetRequestCompletionCallback).Times(0);
  EXPECT_CALL(cred_man_delegate(), TriggerCredManUi).Times(0);
  test_api(autofill_provider()).OnTriggerPasskeyRequest();
  EXPECT_FALSE(test_api(autofill_provider()).is_credman_sheet_showing());
}

TEST_F(AndroidAutofillProviderWithCredManTest,
       IgnoresRepeatedLongPressWhileCredManShowing) {
  StartSessionOnField(test_form(), webauthn_email_field());
  TriggerLongPressCredMan();
  ASSERT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());

  EXPECT_CALL(cred_man_delegate(), SetRequestCompletionCallback).Times(0);
  EXPECT_CALL(cred_man_delegate(), TriggerCredManUi).Times(0);
  test_api(autofill_provider()).OnTriggerPasskeyRequest();
  EXPECT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());
  Mock::VerifyAndClearExpectations(&cred_man_delegate());
}

TEST_F(AndroidAutofillProviderWithCredManTest,
       LongPressReopensClosedCredManSheet) {
  base::RepeatingCallback<void(bool)> initial_callback;
  EXPECT_CALL(cred_man_delegate(), SetRequestCompletionCallback)
      .WillOnce(SaveArg<0>(&initial_callback));
  EXPECT_CALL(cred_man_delegate(), TriggerCredManUi);
  FocusFormField(webauthn_email_field());
  Mock::VerifyAndClearExpectations(&cred_man_delegate());
  ASSERT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());

  // Dismissing transitions to `kClosed`; focusing again does not auto-reopen.
  DismissCredManSheet(initial_callback);
  FocusFormField(webauthn_email_field());
  ASSERT_FALSE(test_api(autofill_provider()).is_credman_sheet_showing());

  // Long-press reopens the closed sheet (`kClosed -> kIsShowing`).
  base::RepeatingCallback<void(bool)> reopen_callback =
      TriggerLongPressCredMan();
  EXPECT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());

  DismissCredManSheet(reopen_callback);
  EXPECT_FALSE(test_api(autofill_provider()).is_credman_sheet_showing());
}

TEST_F(AndroidAutofillProviderWithCredManTest, OfferLongPressOption) {
  FocusFormField(webauthn_email_field());
  EXPECT_TRUE(provider_bridge_delegate().HasPasskeyRequest());
}

TEST_F(AndroidAutofillProviderWithCredManTest,
       OfferNoLongPressOptionWithoutAnnotation) {
  FocusFormField(non_webauthn_password_field());
  EXPECT_FALSE(provider_bridge_delegate().HasPasskeyRequest());
}

TEST_F(AndroidAutofillProviderWithCredManTest,
       OfferNoLongPressOptionWithoutField) {
  EXPECT_FALSE(provider_bridge_delegate().HasPasskeyRequest());
}

TEST_F(AndroidAutofillProviderWithCredManTest, NotifyFocusOnCredManError) {
  EXPECT_CALL(cred_man_delegate(), TriggerCredManUi);
  base::RepeatingCallback<void(bool)> completed_callback;
  EXPECT_CALL(cred_man_delegate(), SetRequestCompletionCallback)
      .WillOnce(SaveArg<0>(&completed_callback));
  FocusFormField(webauthn_email_field());
  Mock::VerifyAndClearExpectations(&cred_man_delegate());

  // Since CredMan didn't handle this focus, inform the autofill bridge.
  EXPECT_CALL(provider_bridge(), OnFocusChanged);
  completed_callback.Run(/*success=*/false);
}

class AndroidAutofillProviderWithCredManMultiFrameTest
    : public AndroidAutofillProviderWithCredManTest {
 public:
  void SetUp() override {
    AndroidAutofillProviderWithCredManTest::SetUp();

    // Create a subframe, a form in the subframe and register it in the root
    // manager.
    sub_frame_ = content::RenderFrameHostTester::For(main_frame())
                     ->AppendChild(std::string("child"));
    sub_frame_ = NavigateAndCommitFrame(sub_frame_, GURL("https://bar.com"));
    sub_frame_webauthn_form_ = CreateFormDataForFrame(
        CreateTestWebAuthnPasswordFormData(),
        LocalFrameToken(sub_frame_->GetFrameToken().value()));
    url::Origin bar_origin = url::Origin::Create(GURL("https://bar.com"));
    test_api(sub_frame_webauthn_form_).field(0).set_origin(bar_origin);
    test_api(sub_frame_webauthn_form_).field(1).set_origin(bar_origin);
    android_autofill_manager().OnFormsSeen({sub_frame_webauthn_form_},
                                           /*removed_forms=*/{},
                                           AutofillManagerTestApi::pass_key());

    // Create a mock delegate for the subframe and mock passkeys to be
    // default-available.
    auto sub_frame_mock_delegate =
        std::make_unique<NiceMock<webauthn::MockWebAuthnCredManDelegate>>();
    sub_frame_mock_delegate_ = sub_frame_mock_delegate.get();
    webauthn::test_api(web_authn_delegate_factory())
        .EmplaceDelegateForFrame(sub_frame_,
                                 std::move(sub_frame_mock_delegate));
    ON_CALL(*sub_frame_mock_delegate_, HasPasskeys())
        .WillByDefault(
            Return(webauthn::WebAuthnCredManDelegate::State::kHasPasskeys));
  }

  void TearDown() override {
    sub_frame_mock_delegate_ = nullptr;
    sub_frame_ = nullptr;
    AndroidAutofillProviderWithCredManTest::TearDown();
  }

  void FocusSubFrameFormField(const FormFieldData& field) {
    // TODO(crbug.com/537704721): This is a hack to make the tests happy.
    // Otherwise, the tests rely on a particular, unrealistic order of events.
    // So either the tests or the production code are wrong.
    test_api(autofill_provider())
        .StartNewSession(&android_autofill_manager(), sub_frame_webauthn_form_,
                         field);

    android_autofill_manager().OnFocusOnFormField(
        sub_frame_webauthn_form_, field.global_id(),
        AutofillManagerTestApi::pass_key());
    keyboard_suppressor().OnBeforeAskForValuesToFill(
        android_autofill_manager(), sub_frame_webauthn_form_.global_id(),
        field.global_id(), sub_frame_webauthn_form_);
    android_autofill_manager().OnAskForValuesToFillTest(
        sub_frame_webauthn_form_, field.global_id());
  }

  const FormData& sub_frame_test_form() const {
    return sub_frame_webauthn_form_;
  }

  const FormFieldData& sub_frame_webauthn_email_field() const {
    return sub_frame_test_form().fields()[0];
  }

  FormData CreateMultiFrameForm() {
    const url::Origin foo_origin = url::Origin::Create(GURL("https://foo.com"));
    const url::Origin bar_origin = url::Origin::Create(GURL("https://bar.com"));
    FormData form = test::GetFormData({
        .fields = {{
                       .host_frame = LocalFrameToken(
                           main_frame()->GetFrameToken().value()),
                       .autocomplete_attribute = "username webauthn",
                       .origin = foo_origin,
                   },
                   {
                       .host_frame =
                           LocalFrameToken(sub_frame_->GetFrameToken().value()),
                       .autocomplete_attribute = "webauthn",
                       .origin = bar_origin,
                   }},
        .url = "https://foo.com/form.html",
        .main_frame_origin = foo_origin,
    });
    android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                           AutofillManagerTestApi::pass_key());
    return form;
  }

 protected:
  raw_ptr<content::RenderFrameHost> sub_frame_ = nullptr;
  raw_ptr<webauthn::MockWebAuthnCredManDelegate> sub_frame_mock_delegate_ =
      nullptr;
  FormData sub_frame_webauthn_form_;
};

// Tests that focus events are correctly routed to the delegate of the
// appropriate frame.
TEST_F(AndroidAutofillProviderWithCredManMultiFrameTest,
       CredentialManagerSheetTriggeredOnSubFrameDelegate) {
  // Expect CredMan UI to be triggered on the subframe's delegate
  EXPECT_CALL(*sub_frame_mock_delegate_, TriggerCredManUi);
  // Expect CredMan UI to NOT be triggered on the main frame's delegate
  EXPECT_CALL(cred_man_delegate(), TriggerCredManUi).Times(0);

  FocusSubFrameFormField(sub_frame_webauthn_email_field());
}

// Tests that when a subframe is showing the CredMan sheet and the main frame
// navigates away (e.g., placing the subframe into BFCache), the CredMan sheet
// status and completion callback are reset.
TEST_F(AndroidAutofillProviderWithCredManMultiFrameTest,
       MainFrameNavigationResetsSubFrameCredManSheet) {
  EXPECT_CALL(*sub_frame_mock_delegate_, TriggerCredManUi);
  FocusSubFrameFormField(sub_frame_webauthn_email_field());
  ASSERT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());
  Mock::VerifyAndClearExpectations(sub_frame_mock_delegate_);

  EXPECT_CALL(*sub_frame_mock_delegate_, SetRequestCompletionCallback);
  sub_frame_mock_delegate_ = nullptr;
  sub_frame_ = nullptr;
  NavigateAndCommitFrame(main_frame(), GURL("https://other.com/"));

  EXPECT_FALSE(test_api(autofill_provider()).is_credman_sheet_showing());
}

// Tests that when CredMan is triggered for a same-origin field in an unrelated
// form (different from the active session's form), the active session is
// preserved without cancelling it or overwriting its focused field.
TEST_F(AndroidAutofillProviderWithCredManMultiFrameTest,
       CredManTriggerForUnrelatedSameOriginFormPreservesSession) {
  const url::Origin foo_origin = url::Origin::Create(GURL("https://foo.com"));
  FormData other_form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  test_api(other_form).field(0).set_origin(foo_origin);
  test_api(other_form).field(1).set_origin(foo_origin);
  const FormFieldData& other_field = other_form.fields()[0];

  android_autofill_manager().OnFormsSeen({other_form, test_form()}, {},
                                         AutofillManagerTestApi::pass_key());

  // 1. Start session on `other_form` (origin https://foo.com).
  android_autofill_manager().OnFocusOnFormField(
      other_form, other_field.global_id(), AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnAskForValuesToFillTest(other_form,
                                                      other_field.global_id());
  ASSERT_NE(test_api(autofill_provider()).form(), nullptr);
  ASSERT_EQ(test_api(autofill_provider()).last_focused_field_id(),
            other_field.global_id());
  ASSERT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            foo_origin);

  // 2. Focus `webauthn_email_field()` on the unrelated same-origin
  // `test_form()`, triggering CredMan. The existing session must not be
  // cancelled and must retain `other_field` as its current field.
  EXPECT_CALL(cred_man_delegate(), TriggerCredManUi);
  EXPECT_CALL(provider_bridge(), CancelSession).Times(0);
  EXPECT_CALL(provider_bridge(), StartAutofillSession).Times(0);

  android_autofill_manager().OnFocusOnFormField(
      test_form(), webauthn_email_field().global_id(),
      AutofillManagerTestApi::pass_key());
  EXPECT_NE(test_api(autofill_provider()).form(), nullptr);
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_id(),
            other_field.global_id());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            foo_origin);

  // Paired `OnAskForValuesToFill()` returns early while CredMan is showing.
  android_autofill_manager().OnAskForValuesToFillTest(
      test_form(), webauthn_email_field().global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());
  EXPECT_NE(test_api(autofill_provider()).form(), nullptr);
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_id(),
            other_field.global_id());
}

// Tests that when CredMan is triggered for a cross-origin field in an unrelated
// form (different from the active session's form), the active session is
// cancelled rather than overwritten with the unrelated form's origin
// (see crbug.com/523714535, crbug.com/518084475, crbug.com/581907790).
TEST_F(AndroidAutofillProviderWithCredManMultiFrameTest,
       CredManTriggerForUnrelatedCrossOriginFormCancelsSession) {
  // 1. Start session on main frame (origin https://foo.com).
  android_autofill_manager().OnFormsSeen({test_form()}, {},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnFocusOnFormField(
      test_form(), non_webauthn_password_field().global_id(),
      AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnAskForValuesToFillTest(
      test_form(), non_webauthn_password_field().global_id());
  ASSERT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            url::Origin::Create(GURL("https://foo.com")));

  // 2. Focus subframe field (origin https://bar.com) on an unrelated form,
  // which triggers CredMan. Expect CredMan to be triggered on subframe and the
  // active foo.com session to be cancelled.
  EXPECT_CALL(*sub_frame_mock_delegate_, TriggerCredManUi);
  EXPECT_CALL(provider_bridge(), CancelSession);
  EXPECT_CALL(provider_bridge(), StartAutofillSession).Times(0);

  android_autofill_manager().OnFocusOnFormField(
      sub_frame_test_form(), sub_frame_webauthn_email_field().global_id(),
      AutofillManagerTestApi::pass_key());
  EXPECT_EQ(test_api(autofill_provider()).form(), nullptr);
  EXPECT_TRUE(
      test_api(autofill_provider()).last_focused_field_origin().opaque());

  // Simulate `OnAskForValuesToFill()` second (which returns early because
  // CredMan is showing) and verify no session or origin is set to bar.com while
  // CredMan is active.
  android_autofill_manager().OnAskForValuesToFillTest(
      sub_frame_test_form(), sub_frame_webauthn_email_field().global_id());
  EXPECT_EQ(test_api(autofill_provider()).form(), nullptr);
  EXPECT_TRUE(
      test_api(autofill_provider()).last_focused_field_origin().opaque());
}

// Tests that when CredMan is triggered for a same-origin field that belongs to
// the active session's form (even in a different same-origin frame), the
// current field is proactively updated without cancelling the session, and
// dismissing CredMan notifies Java of the focus change.
TEST_F(AndroidAutofillProviderWithCredManMultiFrameTest,
       CredManTriggerForSameOriginSessionFormFieldUpdatesCurrentField) {
  const url::Origin foo_origin = url::Origin::Create(GURL("https://foo.com"));

  content::RenderFrameHost* same_origin_sub_frame =
      content::RenderFrameHostTester::For(main_frame())
          ->AppendChild(std::string("same_origin_child"));
  same_origin_sub_frame = NavigateAndCommitFrame(same_origin_sub_frame,
                                                 GURL("https://foo.com/sub"));
  auto same_origin_mock_delegate =
      std::make_unique<NiceMock<webauthn::MockWebAuthnCredManDelegate>>();
  auto* same_origin_delegate = same_origin_mock_delegate.get();
  ON_CALL(*same_origin_delegate, HasPasskeys())
      .WillByDefault(
          Return(webauthn::WebAuthnCredManDelegate::State::kHasPasskeys));
  webauthn::test_api(web_authn_delegate_factory())
      .EmplaceDelegateForFrame(same_origin_sub_frame,
                               std::move(same_origin_mock_delegate));

  FormData multi_frame_form = test::GetFormData({
      .fields = {{
                     .host_frame =
                         LocalFrameToken(main_frame()->GetFrameToken().value()),
                     .origin = foo_origin,
                 },
                 {
                     .host_frame = LocalFrameToken(
                         same_origin_sub_frame->GetFrameToken().value()),
                     .autocomplete_attribute = "webauthn",
                     .origin = foo_origin,
                 }},
      .url = "https://foo.com/form.html",
      .main_frame_origin = foo_origin,
  });

  const FormFieldData& first_field = multi_frame_form.fields()[0];
  const FormFieldData& second_field = multi_frame_form.fields()[1];

  android_autofill_manager().OnFormsSeen({multi_frame_form}, {},
                                         AutofillManagerTestApi::pass_key());

  // 1. Start session on `first_field` (origin https://foo.com).
  android_autofill_manager().OnFocusOnFormField(
      multi_frame_form, first_field.global_id(),
      AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnAskForValuesToFillTest(multi_frame_form,
                                                      first_field.global_id());
  ASSERT_EQ(test_api(autofill_provider()).last_focused_field_id(),
            first_field.global_id());
  ASSERT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            foo_origin);

  // 2. Focus `second_field` (same origin https://foo.com) in the same form,
  // triggering CredMan.
  base::RepeatingCallback<void(bool)> completed_callback;
  EXPECT_CALL(*same_origin_delegate, SetRequestCompletionCallback)
      .WillOnce(SaveArg<0>(&completed_callback));
  EXPECT_CALL(*same_origin_delegate, TriggerCredManUi);
  EXPECT_CALL(provider_bridge(), CancelSession).Times(0);

  android_autofill_manager().OnFocusOnFormField(
      multi_frame_form, second_field.global_id(),
      AutofillManagerTestApi::pass_key());
  Mock::VerifyAndClearExpectations(same_origin_delegate);
  Mock::VerifyAndClearExpectations(&provider_bridge());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_id(),
            second_field.global_id());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            foo_origin);

  // Paired `OnAskForValuesToFill()` returns early while CredMan is showing.
  android_autofill_manager().OnAskForValuesToFillTest(multi_frame_form,
                                                      second_field.global_id());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_id(),
            second_field.global_id());

  // 3. Dismissing CredMan completes the deferred focus change on the existing
  // session.
  EXPECT_CALL(provider_bridge(),
              OnFocusChanged(Optional(EqualsFieldInfo(/*index=*/1))));
  completed_callback.Run(/*success=*/false);
  Mock::VerifyAndClearExpectations(&provider_bridge());
}

// Tests that when CredMan is triggered for a cross-origin field in the active
// session's flattened form, the previous origin's session is cancelled rather
// than having its origin rewritten in place, preventing datasets from the
// previous origin's session from being re-anchored and filled under the new
// origin (crbug.com/581907790).
TEST_F(AndroidAutofillProviderWithCredManMultiFrameTest,
       CredManTriggerForCrossOriginSessionFormFieldCancelsSession) {
  const url::Origin foo_origin = url::Origin::Create(GURL("https://foo.com"));
  const url::Origin bar_origin = url::Origin::Create(GURL("https://bar.com"));

  FormData multi_frame_form = test::GetFormData({
      .fields = {{
                     .host_frame =
                         LocalFrameToken(main_frame()->GetFrameToken().value()),
                     .origin = foo_origin,
                 },
                 {
                     .host_frame =
                         LocalFrameToken(sub_frame_->GetFrameToken().value()),
                     .autocomplete_attribute = "webauthn",
                     .origin = bar_origin,
                 }},
      .url = "https://foo.com/form.html",
      .main_frame_origin = foo_origin,
  });

  const FormFieldData& foo_field = multi_frame_form.fields()[0];
  const FormFieldData& bar_field = multi_frame_form.fields()[1];

  android_autofill_manager().OnFormsSeen({multi_frame_form}, {},
                                         AutofillManagerTestApi::pass_key());

  // 1. Start session on `foo_field` (origin https://foo.com).
  EXPECT_CALL(provider_bridge(),
              StartAutofillSession(EqualsFormData(multi_frame_form),
                                   EqualsFieldInfo(/*index=*/0),
                                   /*has_server_predictions=*/false));
  android_autofill_manager().OnFocusOnFormField(
      multi_frame_form, foo_field.global_id(),
      AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnAskForValuesToFillTest(multi_frame_form,
                                                      foo_field.global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());
  ASSERT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            foo_origin);

  // 2. Focus `bar_field` (origin https://bar.com) in the same flattened form,
  // triggering CredMan. This must cancel the foo.com session without starting a
  // competing Autofill session while CredMan is opening.
  base::RepeatingCallback<void(bool)> completed_callback;
  EXPECT_CALL(*sub_frame_mock_delegate_, SetRequestCompletionCallback)
      .WillOnce(SaveArg<0>(&completed_callback));
  EXPECT_CALL(*sub_frame_mock_delegate_, TriggerCredManUi);
  EXPECT_CALL(provider_bridge(), CancelSession);
  EXPECT_CALL(provider_bridge(), StartAutofillSession).Times(0);

  android_autofill_manager().OnFocusOnFormField(
      multi_frame_form, bar_field.global_id(),
      AutofillManagerTestApi::pass_key());
  Mock::VerifyAndClearExpectations(sub_frame_mock_delegate_);
  Mock::VerifyAndClearExpectations(&provider_bridge());
  EXPECT_EQ(test_api(autofill_provider()).form(), nullptr);
  EXPECT_TRUE(
      test_api(autofill_provider()).last_focused_field_origin().opaque());

  // Paired `OnAskForValuesToFill()` while CredMan is showing is ignored.
  android_autofill_manager().OnAskForValuesToFillTest(multi_frame_form,
                                                      bar_field.global_id());
  EXPECT_EQ(test_api(autofill_provider()).form(), nullptr);

  // 3. Dismissing CredMan and programmatically re-focusing `bar_field` without
  // user activation must not re-anchor any session on `bar_field`.
  EXPECT_CALL(provider_bridge(), OnFocusChanged).Times(0);
  EXPECT_CALL(provider_bridge(), StartAutofillSession).Times(0);
  completed_callback.Run(/*success=*/false);
  android_autofill_manager().OnFocusOnFormField(
      multi_frame_form, bar_field.global_id(),
      AutofillManagerTestApi::pass_key());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  // 4. A subsequent `OnAskForValuesToFill()` on `bar_field` starts a fresh
  // session scoped to `bar_origin`.
  EXPECT_CALL(provider_bridge(),
              StartAutofillSession(EqualsFormData(multi_frame_form),
                                   EqualsFieldInfo(/*index=*/1),
                                   /*has_server_predictions=*/false));
  android_autofill_manager().OnAskForValuesToFillTest(multi_frame_form,
                                                      bar_field.global_id());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            bar_origin);
}

// Tests that a cross-origin `OnFocusOnFormField()` on a linked multi-origin
// form (without CredMan) does not notify Java of a focus change on the
// previous origin's session.
TEST_F(AndroidAutofillProviderWithCredManMultiFrameTest,
       CrossOriginFocusOnLinkedFormDoesNotChangeSessionFocus) {
  const url::Origin foo_origin = url::Origin::Create(GURL("https://foo.com"));
  const url::Origin bar_origin = url::Origin::Create(GURL("https://bar.com"));

  FormData multi_frame_form = test::GetFormData({
      .fields = {{
                     .host_frame =
                         LocalFrameToken(main_frame()->GetFrameToken().value()),
                     .origin = foo_origin,
                 },
                 {
                     .host_frame =
                         LocalFrameToken(sub_frame_->GetFrameToken().value()),
                     .origin = bar_origin,
                 }},
      .url = "https://foo.com/form.html",
      .main_frame_origin = foo_origin,
  });

  android_autofill_manager().OnFormsSeen({multi_frame_form}, {},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnAskForValuesToFillTest(
      multi_frame_form, multi_frame_form.fields()[0].global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  EXPECT_CALL(provider_bridge(), OnFocusChanged).Times(0);
  android_autofill_manager().OnFocusOnFormField(
      multi_frame_form, multi_frame_form.fields()[1].global_id(),
      AutofillManagerTestApi::pass_key());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            foo_origin);
}

// Tests that a compromised renderer cannot spoof the session origin by sending
// a malicious FocusOnFormField() IPC while a CredMan sheet is active.
// (see crbug.com/523714535).
TEST_F(AndroidAutofillProviderWithCredManMultiFrameTest,
       CredManActiveBlocksSpoofedFocusOnFormField) {
  // 1. Start session on main frame (origin https://foo.com) and trigger
  // CredMan.
  android_autofill_manager().OnFormsSeen({test_form()}, {},
                                         AutofillManagerTestApi::pass_key());
  EXPECT_CALL(cred_man_delegate(), TriggerCredManUi);
  android_autofill_manager().OnFocusOnFormField(
      test_form(), webauthn_email_field().global_id(),
      AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnAskForValuesToFillTest(
      test_form(), webauthn_email_field().global_id());
  // Because test_form() was not linked when CredMan opened on this fresh page,
  // UpdateCurrentField() is skipped to prevent cross-origin poisoning, so
  // last_focused_field_origin() remains uninitialized right while CredMan is
  // showing.
  ASSERT_TRUE(
      test_api(autofill_provider()).last_focused_field_origin().opaque());
  ASSERT_EQ(test_api(autofill_provider()).form(), nullptr);

  // 2. Spoof FocusOnFormField() from attacker.com: Attacker sends fake
  // FocusOnFormField() while CredMan is showing. Verify that origin remains
  // unchanged and that the spoof is blocked.
  android_autofill_manager().OnFocusOnFormField(
      sub_frame_test_form(), sub_frame_webauthn_email_field().global_id(),
      AutofillManagerTestApi::pass_key());
  EXPECT_TRUE(
      test_api(autofill_provider()).last_focused_field_origin().opaque());
  EXPECT_EQ(test_api(autofill_provider()).form(), nullptr);
}

// Tests that a compromised renderer cannot spoof the session origin by sending
// a malicious AskForValuesToFill IPC while a CredMan sheet is active.
// (see crbug.com/513237800).
TEST_F(AndroidAutofillProviderWithCredManMultiFrameTest,
       CredManActiveBlocksSpoofedAskForValuesToFill) {
  // 1. Start session on main frame (origin https://foo.com) and trigger
  // CredMan.
  android_autofill_manager().OnFormsSeen({test_form()}, {},
                                         AutofillManagerTestApi::pass_key());
  EXPECT_CALL(cred_man_delegate(), TriggerCredManUi);
  android_autofill_manager().OnFocusOnFormField(
      test_form(), webauthn_email_field().global_id(),
      AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnAskForValuesToFillTest(
      test_form(), webauthn_email_field().global_id());
  ASSERT_TRUE(
      test_api(autofill_provider()).last_focused_field_origin().opaque());
  ASSERT_EQ(test_api(autofill_provider()).form(), nullptr);

  // 2. Spoof AskForValuesToFill() from attacker.com: Attacker sends fake
  // AskForValuesToFill() while CredMan is showing. Verify that origin remains
  // unchanged and that the spoof is blocked.
  android_autofill_manager().OnAskForValuesToFillTest(
      sub_frame_test_form(), sub_frame_webauthn_email_field().global_id());
  EXPECT_TRUE(
      test_api(autofill_provider()).last_focused_field_origin().opaque());
  EXPECT_EQ(test_api(autofill_provider()).form(), nullptr);
}

// Tests that a compromised renderer cannot spoof the session origin by sending
// a malicious SelectControlSelectionChanged() IPC while a CredMan sheet is
// active (see crbug.com/518115316).
TEST_F(AndroidAutofillProviderWithCredManMultiFrameTest,
       CredManActiveBlocksSpoofedSelectControlSelectionChanged) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAndroidAutofillFieldsUpdatedOnSelect};

  // 1. Start session on main frame (origin https://foo.com) and trigger
  // CredMan.
  android_autofill_manager().OnFormsSeen({test_form()}, {},
                                         AutofillManagerTestApi::pass_key());
  EXPECT_CALL(cred_man_delegate(), TriggerCredManUi);
  android_autofill_manager().OnFocusOnFormField(
      test_form(), webauthn_email_field().global_id(),
      AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnAskForValuesToFillTest(
      test_form(), webauthn_email_field().global_id());
  ASSERT_TRUE(
      test_api(autofill_provider()).last_focused_field_origin().opaque());
  ASSERT_EQ(test_api(autofill_provider()).form(), nullptr);

  // 2. Spoof SelectControlSelectionChanged() from attacker.com: Attacker sends
  // fake SelectControlSelectionChanged() while CredMan is showing. Verify that
  // origin remains unchanged and that the spoof is blocked.
  autofill_provider().OnSelectControlSelectionChanged(
      &android_autofill_manager(), sub_frame_test_form(),
      sub_frame_webauthn_email_field());

  // Verify origin remains unchanged (spoof blocked!).
  EXPECT_TRUE(
      test_api(autofill_provider()).last_focused_field_origin().opaque());
  EXPECT_EQ(test_api(autofill_provider()).form(), nullptr);
}

// Tests that while a long-press CredMan sheet (`OnTriggerPasskeyRequest`) is
// showing, cross-origin form events and subframe navigations are ignored and
// preserve the session origin.
TEST_F(AndroidAutofillProviderWithCredManMultiFrameTest,
       LongPressCredManBlocksCrossOriginUpdates) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAndroidAutofillFieldsUpdatedOnSelect};
  FormData multi_frame_form = CreateMultiFrameForm();
  const FormFieldData& foo_field = multi_frame_form.fields()[0];
  const FormFieldData& bar_field = multi_frame_form.fields()[1];

  StartSessionOnField(multi_frame_form, foo_field);
  TriggerLongPressCredMan();
  ASSERT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  EXPECT_CALL(provider_bridge(), StartAutofillSession).Times(0);
  EXPECT_CALL(provider_bridge(), OnFocusChanged).Times(0);
  EXPECT_CALL(provider_bridge(), OnFormFieldDidChange).Times(0);
  EXPECT_CALL(provider_bridge(), OnFormSubmitted).Times(0);
  EXPECT_CALL(*sub_frame_mock_delegate_, TriggerCredManUi).Times(0);

  android_autofill_manager().OnAskForValuesToFillTest(multi_frame_form,
                                                      bar_field.global_id());
  android_autofill_manager().OnFocusOnFormField(
      multi_frame_form, bar_field.global_id(),
      AutofillManagerTestApi::pass_key());
  autofill_provider().OnSelectControlSelectionChanged(
      &android_autofill_manager(), multi_frame_form, bar_field);
  autofill_provider().OnSelectControlSelectionChanged(
      &android_autofill_manager(), sub_frame_test_form(),
      sub_frame_webauthn_email_field());
  android_autofill_manager().OnFormSubmitted(
      multi_frame_form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());
  sub_frame_mock_delegate_ = nullptr;
  sub_frame_ = NavigateAndCommitFrame(sub_frame_.ExtractAsDangling(),
                                      GURL("https://bar.com/other.html"));

  EXPECT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_id(),
            foo_field.global_id());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            foo_field.origin());
  Mock::VerifyAndClearExpectations(&provider_bridge());
}

// Tests that dismissing a long-press CredMan sheet restores normal cross-origin
// session startup.
TEST_F(AndroidAutofillProviderWithCredManMultiFrameTest,
       LongPressCredManDismissalRestoresCrossOriginUpdates) {
  FormData multi_frame_form = CreateMultiFrameForm();
  const FormFieldData& foo_field = multi_frame_form.fields()[0];
  const FormFieldData& bar_field = multi_frame_form.fields()[1];

  StartSessionOnField(multi_frame_form, foo_field);
  base::RepeatingCallback<void(bool)> completed_callback =
      TriggerLongPressCredMan();
  DismissCredManSheet(completed_callback);
  ASSERT_FALSE(test_api(autofill_provider()).is_credman_sheet_showing());

  EXPECT_CALL(provider_bridge(),
              StartAutofillSession(EqualsFormData(multi_frame_form),
                                   EqualsFieldInfo(/*index=*/1),
                                   /*has_server_predictions=*/false));
  StartSessionOnField(multi_frame_form, bar_field);
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_id(),
            bar_field.global_id());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            bar_field.origin());
}

class AndroidAutofillProviderCredManSpoofSheetStatusTest
    : public AndroidAutofillProviderWithCredManTest {
 public:
  static constexpr char kAttackerOrigin[] = "https://attacker.com";
  static constexpr char kVictimOrigin[] = "https://victim.com";

  void SetUp() override {
    AndroidAutofillProviderWithCredManTest::SetUp();

    // Navigate main frame to victim origin.
    // This will destroy the delegate emplaced by base class SetUp.
    NavigateAndCommit(GURL(kVictimOrigin));

    // Re-emplace mock delegate for main frame.
    auto mock_delegate =
        std::make_unique<NiceMock<webauthn::MockWebAuthnCredManDelegate>>();
    ON_CALL(*mock_delegate, HasPasskeys())
        .WillByDefault(
            Return(webauthn::WebAuthnCredManDelegate::State::kHasPasskeys));

    webauthn::test_api(web_authn_delegate_factory())
        .EmplaceDelegateForFrame(main_frame(), std::move(mock_delegate));

    // Create subframe (attacker).
    attacker_frame_ = content::RenderFrameHostTester::For(main_frame())
                          ->AppendChild(std::string("child"));
    attacker_frame_ = NavigateAndCommitFrame(
        attacker_frame_, GURL(std::string(kAttackerOrigin)));
  }

  void TearDown() override {
    attacker_frame_ = nullptr;
    AndroidAutofillProviderWithCredManTest::TearDown();
  }

  url::Origin attacker_origin() const {
    return url::Origin::Create(GURL(kAttackerOrigin));
  }

  url::Origin victim_origin() const {
    return url::Origin::Create(GURL(kVictimOrigin));
  }

  FormData CreateCrossFrameForm(bool attacker_is_webauthn = false) {
    FormData form = GetFormData({
        .fields = {{
                       .host_frame = LocalFrameToken(
                           attacker_frame_->GetFrameToken().value()),
                       .autocomplete_attribute =
                           attacker_is_webauthn ? "webauthn" : "",
                       .origin = attacker_origin(),
                   },
                   {
                       .host_frame = LocalFrameToken(
                           main_frame()->GetFrameToken().value()),
                       .autocomplete_attribute = "webauthn",
                       .origin = victim_origin(),
                   }},
        .url = std::string(kVictimOrigin) + "/form.html",
        .main_frame_origin = victim_origin(),
    });
    android_autofill_manager().OnFormsSeen({form}, {},
                                           AutofillManagerTestApi::pass_key());
    return form;
  }

  void TriggerVictimCredManSheet(const FormData& form,
                                 const FormFieldData& victim_field) {
    test_api(autofill_provider())
        .StartNewSession(&android_autofill_manager(), form, victim_field);
    android_autofill_manager().OnFocusOnFormField(
        form, victim_field.global_id(), AutofillManagerTestApi::pass_key());
    android_autofill_manager().OnAskForValuesToFillTest(
        form, victim_field.global_id());
  }

 protected:
  raw_ptr<content::RenderFrameHost> attacker_frame_ = nullptr;
};

// Tests that navigation in an attacker subframe does not reset the CredMan
// sheet status if the CredMan UI was triggered by a different frame.
// (See crbug.com/519485704)
TEST_F(AndroidAutofillProviderCredManSpoofSheetStatusTest,
       AttackerSubframeNavDoesNotResetCredManSheetStatus) {
  FormData form = CreateCrossFrameForm();
  const FormFieldData& attacker_field = form.fields()[0];
  const FormFieldData& victim_field = form.fields()[1];

  // Attacker frame queries autofill.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, attacker_field.global_id());
  ASSERT_EQ(test_api(autofill_provider()).last_queried_field_rfh_id(),
            attacker_frame_->GetGlobalId());

  // Victim frame focuses, triggering CredMan sheet.
  android_autofill_manager().OnFocusOnFormField(
      form, victim_field.global_id(), AutofillManagerTestApi::pass_key());
  ASSERT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());

  // Navigate attacker frame. This should keep `credman_sheet_status_ ==
  // kIsShowing` because the navigated frame is not the one hosting the CredMan
  // sheet.
  NavigateAndCommitFrame(
      attacker_frame_, GURL(std::string(kAttackerOrigin) + "/navigated.html"));
  EXPECT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());
}

// Tests that a compromised renderer cannot reset the session state or CredMan
// sheet status by sending a malicious FormSubmitted IPC while a CredMan sheet
// is active. (See crbug.com/534856303)
TEST_F(AndroidAutofillProviderCredManSpoofSheetStatusTest,
       FormSubmittedWhileCredManShowingDoesNotResetSession) {
  FormData form = CreateCrossFrameForm();
  const FormFieldData& attacker_field = form.fields()[0];
  const FormFieldData& victim_field = form.fields()[1];

  // Victim frame queries and focuses, starting session and triggering CredMan
  // sheet.
  TriggerVictimCredManSheet(form, victim_field);
  ASSERT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());
  ASSERT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            victim_origin());

  // Attacker subframe attempts to submit form while CredMan is active.
  EXPECT_CALL(provider_bridge(), OnFormSubmitted).Times(0);
  android_autofill_manager().OnFormSubmitted(
      form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());

  // Verify sheet status is still showing and session was not reset.
  EXPECT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            victim_origin());

  // Subsequent AskForValuesToFill from attacker frame should be ignored while
  // CredMan is showing, preventing origin poisoning.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, attacker_field.global_id());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            victim_origin());
}

// Tests that an uncommitted navigation in the frame hosting the CredMan sheet
// does not reset the CredMan sheet status or allow origin spoofing.
// (See crbug.com/573266324)
TEST_F(AndroidAutofillProviderCredManSpoofSheetStatusTest,
       UncommittedNavDoesNotResetCredManSheetStatus) {
  FormData form = CreateCrossFrameForm();
  const FormFieldData& attacker_field = form.fields()[0];
  const FormFieldData& victim_field = form.fields()[1];

  // Victim frame queries and focuses, starting session and triggering CredMan
  // sheet.
  TriggerVictimCredManSheet(form, victim_field);
  ASSERT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());
  ASSERT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            victim_origin());

  // Start and abort a navigation on the main frame (which hosts the CredMan
  // sheet) so that DidFinishNavigation() runs with HasCommitted() == false.
  std::unique_ptr<content::NavigationSimulator> simulator =
      content::NavigationSimulator::CreateRendererInitiated(
          GURL(std::string(kAttackerOrigin) + "/204"), main_frame());
  simulator->Start();
  simulator->AbortCommit();

  // Verify sheet status is still showing and session origin is preserved.
  EXPECT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            victim_origin());

  // Subsequent AskForValuesToFill from attacker frame should be ignored while
  // CredMan is showing, preventing origin poisoning.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, attacker_field.global_id());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            victim_origin());
}

// Tests that a stale completion callback from another frame (that previously
// opened and closed a CredMan sheet) cannot reset the CredMan sheet status
// while the victim frame's CredMan sheet is showing (see crbug.com/578671631).
TEST_F(AndroidAutofillProviderCredManSpoofSheetStatusTest,
       StaleCredManCallbackFromOtherFrameDoesNotResetCredManSheetStatus) {
  auto attacker_mock_delegate =
      std::make_unique<NiceMock<webauthn::MockWebAuthnCredManDelegate>>();
  auto* attacker_delegate = attacker_mock_delegate.get();
  ON_CALL(*attacker_delegate, HasPasskeys())
      .WillByDefault(
          Return(webauthn::WebAuthnCredManDelegate::State::kHasPasskeys));
  webauthn::test_api(web_authn_delegate_factory())
      .EmplaceDelegateForFrame(attacker_frame_,
                               std::move(attacker_mock_delegate));

  FormData form = CreateCrossFrameForm(/*attacker_is_webauthn=*/true);
  const FormFieldData& attacker_field = form.fields()[0];
  const FormFieldData& victim_field = form.fields()[1];

  // 1. Attacker frame focuses its webauthn field, opening and then closing its
  // own CredMan sheet.
  base::RepeatingCallback<void(bool)> attacker_completion_callback;
  EXPECT_CALL(*attacker_delegate, SetRequestCompletionCallback)
      .WillOnce(SaveArg<0>(&attacker_completion_callback));
  android_autofill_manager().OnFocusOnFormField(
      form, attacker_field.global_id(), AutofillManagerTestApi::pass_key());
  ASSERT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());
  Mock::VerifyAndClearExpectations(attacker_delegate);

  // Closing the sheet must scrub the completion callback on the attacker's
  // delegate.
  base::RepeatingCallback<void(bool)> scrubbed_callback;
  EXPECT_CALL(*attacker_delegate, SetRequestCompletionCallback)
      .WillOnce(SaveArg<0>(&scrubbed_callback));
  attacker_completion_callback.Run(/*success=*/false);
  ASSERT_FALSE(test_api(autofill_provider()).is_credman_sheet_showing());
  EXPECT_NE(scrubbed_callback, attacker_completion_callback);
  Mock::VerifyAndClearExpectations(attacker_delegate);

  // 2. Reset the provider (e.g. via form submission) so `credman_sheet_status_`
  // returns to `kNotShown`.
  test_api(autofill_provider())
      .StartNewSession(&android_autofill_manager(), form, attacker_field);
  android_autofill_manager().OnFormSubmitted(
      form, mojom::SubmissionSource::FORM_SUBMISSION,
      AutofillManagerTestApi::pass_key());

  // 3. Victim frame starts a session and triggers its own CredMan sheet.
  TriggerVictimCredManSheet(form, victim_field);
  ASSERT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());
  ASSERT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            victim_origin());

  // 4. Invoking the stale completion callback from the attacker frame must be
  // ignored while the victim frame owns the active CredMan sheet.
  attacker_completion_callback.Run(/*success=*/false);
  EXPECT_TRUE(test_api(autofill_provider()).is_credman_sheet_showing());

  // Subsequent AskForValuesToFill from the attacker frame must still be blocked
  // while CredMan is showing, preventing origin poisoning.
  android_autofill_manager().OnAskForValuesToFillTest(
      form, attacker_field.global_id());
  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            victim_origin());
}

using AndroidAutofillProviderPrefillRequestTest = AndroidAutofillProviderTest;

// Tests that we can send another prefill request after navigation.
TEST_F(AndroidAutofillProviderPrefillRequestTest,
       MultiplePrefillRequestsOnNavigation) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  FormData form = test::GetFormData(
      {.fields = {{.autocomplete_attribute = "username"},
                  {.autocomplete_attribute = "current-password",
                   .form_control_type = FormControlType::kInputPassword}}});

  EXPECT_CALL(provider_bridge(), SendPrefillRequest).Times(2);
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      form.global_id());
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());
  Reset(autofill_driver());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      form.global_id());
}

// Tests that a metric is emitted if prefill requests are supported and there
// was not enough time to send a prefill request.
TEST_F(AndroidAutofillProviderPrefillRequestTest,
       OnAskForValuesToFillRecordsPrefillRequestStateUmaMetric) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());
  histogram_tester.ExpectUniqueSample(
      AndroidAutofillProvider::kPrefillRequestStateUma,
      PrefillRequestState::kRequestNotSentNoTime, 1);
}

// Tests that no prefill requests are sent on Android versions prior to U even
// if all other requirements are satisfied.
TEST_F(AndroidAutofillProviderPrefillRequestTest,
       NoPrefillRequestOnVersionsPriorToU) {
  // This test only makes sense on Android versions smaller than U.
  if (base::android::android_info::sdk_int() >=
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  ASSERT_TRUE(android_autofill_manager().FindCachedFormById(form.global_id()));

  // No prefill request is ever sent.
  EXPECT_CALL(provider_bridge(), SendPrefillRequest).Times(0);
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      form.global_id());
}

// Tests that a prefill request is sent if all requirements for it are
// satisfied.
TEST_F(AndroidAutofillProviderPrefillRequestTest, SendPrefillRequest) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  ASSERT_TRUE(android_autofill_manager().FindCachedFormById(form.global_id()));

  // Upon receiving server predictions a prefill request should be sent.
  EXPECT_CALL(provider_bridge(), SendPrefillRequest(EqualsFormData(form)));
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      form.global_id());
}

// Tests that no prefill request is sent if there is already an ongoing Autofill
// session.
TEST_F(AndroidAutofillProviderPrefillRequestTest,
       NoPrefillRequestIfOngoingSession) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  FormData login_form1 =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({login_form1}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  EXPECT_CALL(provider_bridge(), StartAutofillSession);
  android_autofill_manager().OnAskForValuesToFillTest(
      login_form1, login_form1.fields().front().global_id());
  histogram_tester.ExpectUniqueSample(
      AndroidAutofillProvider::kPrefillRequestStateUma,
      PrefillRequestState::kRequestNotSentNoTime, 1);

  FormData login_form2 =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({login_form2}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  ASSERT_TRUE(
      android_autofill_manager().FindCachedFormById(login_form2.global_id()));

  // No prefill request is ever sent.
  EXPECT_CALL(provider_bridge(), SendPrefillRequest).Times(0);
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      login_form2.global_id());
}

// Tests that no prefill request is sent if there has already been another
// prefill request.
TEST_F(AndroidAutofillProviderPrefillRequestTest, NoSecondPrefillRequest) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  FormData login_form1 =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({login_form1}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  ASSERT_TRUE(
      android_autofill_manager().FindCachedFormById(login_form1.global_id()));

  FormData login_form2 =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({login_form2}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  ASSERT_TRUE(
      android_autofill_manager().FindCachedFormById(login_form2.global_id()));
  // The helper method should generate different ids every time it is called.
  ASSERT_FALSE(
      FormData::IdenticalAndEquivalentDomElements(login_form1, login_form2));

  EXPECT_CALL(provider_bridge(),
              SendPrefillRequest(EqualsFormData(login_form1)));
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      login_form1.global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  EXPECT_CALL(provider_bridge(), SendPrefillRequest).Times(0);
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      login_form2.global_id());

  android_autofill_manager().OnAskForValuesToFillTest(
      login_form2, login_form2.fields().front().global_id());
  histogram_tester.ExpectUniqueSample(
      AndroidAutofillProvider::kPrefillRequestStateUma,
      PrefillRequestState::kRequestNotSentMaxNumberReached, 1);
}

// Tests that the session id used in a prefill request is also used for starting
// the Autofill session for that form.
TEST_F(AndroidAutofillProviderPrefillRequestTest,
       SessionIdIsReusedForCachedForms) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  ASSERT_TRUE(android_autofill_manager().FindCachedFormById(form.global_id()));

  // Upon receiving server predictions a prefill request should be sent.
  SessionId cache_session_id = SessionId(0);
  EXPECT_CALL(provider_bridge(), SendPrefillRequest(EqualsFormData(form)))
      .WillOnce(SaveSessionId(&cache_session_id));
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      form.global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  EXPECT_CALL(
      provider_bridge(),
      StartAutofillSession(EqualsFormDataWithSessionId(form, cache_session_id),
                           EqualsFieldInfo(/*index=*/0),
                           /*has_server_predictions=*/true));
  android_autofill_manager().OnAskForValuesToFillTest(
      form, form.fields().front().global_id());
}

// Tests that the session id used in a prefill request is not reused when
// starting a session on a form with the same id, but changed field content.
TEST_F(AndroidAutofillProviderPrefillRequestTest,
       SessionIdIsNotReusedForCachedFormsIfContentHasChanged) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // Upon receiving server predictions a prefill request should be sent.
  SessionId cache_session_id = SessionId(0);
  EXPECT_CALL(provider_bridge(), SendPrefillRequest(EqualsFormData(form)))
      .WillOnce(SaveSessionId(&cache_session_id));
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      form.global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  FormData changed_form = form;
  test_api(changed_form).Remove(-1);
  android_autofill_manager().OnFormsSeen({changed_form},
                                         /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  SessionId autofill_session_id = SessionId(0);
  EXPECT_CALL(provider_bridge(),
              StartAutofillSession(EqualsFormData(changed_form),
                                   EqualsFieldInfo(/*index=*/0),
                                   /*has_server_predictions=*/true))
      .WillOnce(WithArg<0>(SaveSessionId(&autofill_session_id)));
  android_autofill_manager().OnAskForValuesToFillTest(
      changed_form, changed_form.fields().front().global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  // A new session id is used to start the Autofill session.
  EXPECT_NE(cache_session_id, autofill_session_id);
  histogram_tester.ExpectUniqueSample(
      AndroidAutofillProvider::kPrefillRequestStateUma,
      PrefillRequestState::kRequestSentFormChanged, 1);
}

// Tests that the session id used in a prefill request is not reused when
// the form structure changes by inserting fields before the cached login
// fields, even if the login fields themselves are still present in the form.
TEST_F(AndroidAutofillProviderPrefillRequestTest,
       SessionIdIsNotReusedWhenFieldsAreInserted) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // Upon receiving server predictions a prefill request should be sent.
  SessionId cache_session_id = SessionId(0);
  EXPECT_CALL(provider_bridge(), SendPrefillRequest(EqualsFormData(form)))
      .WillOnce(SaveSessionId(&cache_session_id));
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      form.global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  // Insert a new field at the beginning of the form (e.g. from an iframe or
  // dynamic DOM insertion).
  FormData changed_form = form;
  FormFieldData new_field = CreateTestFormField(
      /*label=*/"Injected", /*name=*/"injected", /*value=*/"",
      FormControlType::kInputText);
  new_field.set_host_frame(main_frame_token());
  test_api(changed_form).Insert(0, new_field);

  android_autofill_manager().OnFormsSeen({changed_form},
                                         /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  SessionId autofill_session_id = SessionId(0);
  EXPECT_CALL(provider_bridge(),
              StartAutofillSession(EqualsFormData(changed_form),
                                   EqualsFieldInfo(/*index=*/0),
                                   /*has_server_predictions=*/true))
      .WillOnce(WithArg<0>(SaveSessionId(&autofill_session_id)));
  android_autofill_manager().OnAskForValuesToFillTest(
      changed_form, changed_form.fields().front().global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  // A new session id must be used because field indices no longer match the
  // prefill request.
  EXPECT_NE(cache_session_id, autofill_session_id);
  histogram_tester.ExpectUniqueSample(
      AndroidAutofillProvider::kPrefillRequestStateUma,
      PrefillRequestState::kRequestSentFormChanged, 1);
}

// Tests that the session id used in a prefill request is only used once to
// start an Autofill session. If the user then focuses on a different form
// before returning to the (formerly) cached form, a new session is started.
TEST_F(AndroidAutofillProviderPrefillRequestTest,
       SessionIdIsNotReusedMultipleAutofillSessions) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  FormData pw_form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  FormData pi_form = CreateFormDataForFrame(
      CreateTestPersonalInformationFormData(), main_frame_token());
  android_autofill_manager().OnFormsSeen({pw_form, pi_form},
                                         /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  // Upon receiving server predictions a prefill request should be sent.
  SessionId cache_session_id = SessionId(0);
  EXPECT_CALL(provider_bridge(), SendPrefillRequest(EqualsFormData(pw_form)))
      .WillOnce(SaveSessionId(&cache_session_id));
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      pw_form.global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  EXPECT_CALL(provider_bridge(),
              StartAutofillSession(
                  EqualsFormDataWithSessionId(pw_form, cache_session_id),
                  EqualsFieldInfo(/*index=*/0),
                  /*has_server_predictions=*/true));
  android_autofill_manager().OnAskForValuesToFillTest(
      pw_form, pw_form.fields().front().global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  // Now focus on a different form.
  SessionId pi_form_session_id = SessionId(0);
  EXPECT_CALL(provider_bridge(),
              StartAutofillSession(EqualsFormData(pi_form),
                                   EqualsFieldInfo(/*index=*/0),
                                   /*has_server_predictions=*/false))
      .WillOnce(WithArg<0>(SaveSessionId(&pi_form_session_id)));
  android_autofill_manager().OnAskForValuesToFillTest(
      pi_form, pi_form.fields().front().global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  // Unrelated forms should have different session ids.
  EXPECT_NE(cache_session_id, pi_form_session_id);

  // Focus back on the original password form.
  SessionId pw_form_second_session_id = SessionId(0);
  EXPECT_CALL(provider_bridge(),
              StartAutofillSession(EqualsFormData(pw_form),
                                   EqualsFieldInfo(/*index=*/0),
                                   /*has_server_predictions=*/true))
      .WillOnce(WithArg<0>(SaveSessionId(&pw_form_second_session_id)));
  android_autofill_manager().OnAskForValuesToFillTest(
      pw_form, pw_form.fields().front().global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());
  // The session id used when focusing back should be different from both those
  // before.
  EXPECT_NE(cache_session_id, pw_form_second_session_id);
  EXPECT_NE(pi_form_session_id, pw_form_second_session_id);
}

// Tests that wrapping the SessionId counter while a prefill request is cached
// safely cancels the session and clears `cached_data_` without dereferencing a
// dangling pointer in `StartNewSession()`.
TEST_F(AndroidAutofillProviderPrefillRequestTest,
       CancelSessionOnSessionIdWraparoundWithCachedPrefillForm) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  EXPECT_CALL(provider_bridge(), SendPrefillRequest(EqualsFormDataWithSessionId(
                                     form, SessionId(1))));
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      form.global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  // Modify the form so `use_cached_form` is false and `CreateSessionId()` is
  // called while `cached_data_` is still populated.
  FormData changed_form = form;
  test_api(changed_form).Remove(-1);
  android_autofill_manager().OnFormsSeen({changed_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  test_api(autofill_provider()).set_last_session_id(SessionId(0xffff));

  {
    InSequence s;
    EXPECT_CALL(provider_bridge(), CancelSession());
    EXPECT_CALL(provider_bridge(),
                StartAutofillSession(
                    EqualsFormDataWithSessionId(changed_form, SessionId(1)),
                    EqualsFieldInfo(/*index=*/0),
                    /*has_server_predictions=*/true));
  }
  android_autofill_manager().OnAskForValuesToFillTest(
      changed_form, changed_form.fields().front().global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());
}

// Tests that a context switch cancels and clears a cached prefill request.
TEST_F(AndroidAutofillProviderPrefillRequestTest,
       OnSessionEndedByContextSwitchCancelsAndClearsCachedPrefillRequest) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  FormData form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());

  EXPECT_CALL(provider_bridge(), SendPrefillRequest(EqualsFormDataWithSessionId(
                                     form, SessionId(1))));
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      form.global_id());
  Mock::VerifyAndClearExpectations(&provider_bridge());

  EXPECT_CALL(provider_bridge(), CancelSession());
  EXPECT_CALL(provider_bridge(), Reset());
  provider_bridge_delegate().OnSessionEndedByContextSwitch();
  Mock::VerifyAndClearExpectations(&provider_bridge());

  EXPECT_CALL(provider_bridge(), SendPrefillRequest(EqualsFormDataWithSessionId(
                                     form, SessionId(1))));
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      form.global_id());
}

// Tests that metrics are emitted when the bottom sheet is shown.
TEST_F(AndroidAutofillProviderPrefillRequestTest,
       PrefillRequestStateEmittedOnShowingBottomSheet) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;

  FormData login_form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({login_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      login_form.global_id());

  EXPECT_CALL(provider_bridge(), StartAutofillSession);
  android_autofill_manager().OnAskForValuesToFillTest(
      login_form, login_form.fields().front().global_id());

  // Simulate a successfully shown bottom sheet.
  provider_bridge_delegate().OnShowBottomSheetResult(
      /*is_shown=*/true, /*provided_autofill_structure=*/true);
  histogram_tester.ExpectUniqueSample(
      AndroidAutofillProvider::kPrefillRequestStateUma,
      PrefillRequestState::kRequestSentStructureProvidedBottomSheetShown, 1);
}

// Tests that the correct metrics are emitted when the bottom sheet is not shown
// and no view structure was provided to the Android framework.
TEST_F(AndroidAutofillProviderPrefillRequestTest,
       PrefillRequestStateEmittedOnNotShowingBottomSheetWithoutViewStructure) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  FormData login_form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({login_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      login_form.global_id());
  android_autofill_manager().OnAskForValuesToFillTest(
      login_form, login_form.fields().front().global_id());

  // Simulate a successfully shown bottom sheet.
  provider_bridge_delegate().OnShowBottomSheetResult(
      /*is_shown=*/false, /*provided_autofill_structure=*/false);
  histogram_tester.ExpectUniqueSample(
      AndroidAutofillProvider::kPrefillRequestStateUma,
      PrefillRequestState::kRequestSentStructureNotProvided, 1);
}

// Tests that the correct metrics are emitted when the bottom sheet is not shown
// and a view structure was provided to the Android framework.
TEST_F(AndroidAutofillProviderPrefillRequestTest,
       PrefillRequestStateEmittedOnNotShowingBottomSheetWithViewStructure) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }

  base::HistogramTester histogram_tester;
  FormData login_form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({login_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      login_form.global_id());
  android_autofill_manager().OnAskForValuesToFillTest(
      login_form, login_form.fields().front().global_id());

  // Simulate a successfully shown bottom sheet.
  provider_bridge_delegate().OnShowBottomSheetResult(
      /*is_shown=*/false, /*provided_autofill_structure=*/true);
  histogram_tester.ExpectUniqueSample(
      AndroidAutofillProvider::kPrefillRequestStateUma,
      PrefillRequestState::kRequestSentStructureProvidedBottomSheetNotShown, 1);
}

// Fixture for the keyboard suppression around the bottom sheet of prefill
// requests.
class AndroidAutofillProviderKeyboardSuppressionTest
    : public AndroidAutofillProviderTestBase {
 public:
  void SetUp() override {
    AndroidAutofillProviderTestBase::SetUp();

    // The keyboard suppressor must exist before the first AutofillManager.
    autofill_provider().MaybeInitKeyboardSuppressor();
    NavigateAndCommit(GURL("https://foo.com"));
    FocusWebContentsOnMainFrame();
  }

  // Sends a prefill request for a login form, and then asks for values to fill
  // for its first field. Before the session starts, the field requests the
  // keyboard and the bridge reports whether it has shown the bottom sheet.
  void FocusLoginFormAfterPrefillRequest(bool is_bottom_sheet_shown) {
    FormData login_form =
        CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
    android_autofill_manager().OnFormsSeen({login_form}, /*removed_forms=*/{},
                                           AutofillManagerTestApi::pass_key());
    android_autofill_manager().SimulatePropagateAutofillPredictions(
        login_form.global_id());

    EXPECT_CALL(provider_bridge(), StartAutofillSession).WillOnce([&] {
      EXPECT_TRUE(keyboard_suppressor().is_suppressing());
      RequestKeyboard();
      EXPECT_TRUE(IsKeyboardHidden());
      provider_bridge_delegate().OnShowBottomSheetResult(
          is_bottom_sheet_shown, /*provided_autofill_structure=*/true);
    });
    android_autofill_manager().OnAskForValuesToFillTest(
        login_form, login_form.fields().front().global_id());
  }

  bool ShouldSuppressForPrefillByDefault() const {
    const int sdk_int = base::android::android_info::sdk_int();
    return sdk_int >= base::android::android_info::SDK_VERSION_U &&
           sdk_int < base::android::android_info::SDK_VERSION_BAKLAVA;
  }

  TouchToFillKeyboardSuppressor& keyboard_suppressor() {
    return test_api(autofill_provider()).keyboard_suppressor();
  }
};

// Tests that the keyboard is not suppressed for a prefill request on Android
// 16+, where `AutofillManager.showAutofillDialog()` always returns false.
TEST_F(AndroidAutofillProviderKeyboardSuppressionTest,
       DoesNotSuppressForPrefillOnBaklavaAndAbove) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_BAKLAVA) {
    GTEST_SKIP();
  }

  FormData login_form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({login_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      login_form.global_id());

  EXPECT_CALL(provider_bridge(), StartAutofillSession).WillOnce([&] {
    EXPECT_FALSE(keyboard_suppressor().is_suppressing());
    RequestKeyboard();
    EXPECT_FALSE(IsKeyboardHidden());
    provider_bridge_delegate().OnShowBottomSheetResult(
        /*is_shown=*/false, /*provided_autofill_structure=*/true);
  });
  android_autofill_manager().OnAskForValuesToFillTest(
      login_form, login_form.fields().front().global_id());

  EXPECT_FALSE(keyboard_suppressor().is_suppressing());
  EXPECT_FALSE(IsKeyboardHidden());
}

// Tests that the keyboard is not suppressed if the form's field IDs changed
// after the prefill request was sent, so the cached form will not be used.
TEST_F(AndroidAutofillProviderKeyboardSuppressionTest,
       DoesNotSuppressForChangedPrefillForm) {
  if (!ShouldSuppressForPrefillByDefault()) {
    GTEST_SKIP();
  }
  base::HistogramTester histogram_tester;

  FormData login_form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({login_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      login_form.global_id());

  FormData changed_form = login_form;
  test_api(changed_form)
      .Append(CreateTestFormField(/*label=*/"Extra", /*name=*/"extra",
                                  /*value=*/"", FormControlType::kInputText));

  EXPECT_CALL(provider_bridge(),
              StartAutofillSession(
                  EqualsFormDataWithSessionId(changed_form, SessionId(2)),
                  EqualsFieldInfo(/*index=*/0),
                  /*has_server_predictions=*/true))
      .WillOnce([&] {
        EXPECT_FALSE(keyboard_suppressor().is_suppressing());
        RequestKeyboard();
        EXPECT_FALSE(IsKeyboardHidden());
      });
  android_autofill_manager().OnAskForValuesToFillTest(
      changed_form, changed_form.fields().front().global_id());

  EXPECT_FALSE(keyboard_suppressor().is_suppressing());
  EXPECT_FALSE(IsKeyboardHidden());
  histogram_tester.ExpectUniqueSample(
      AndroidAutofillProvider::kPrefillRequestStateUma,
      PrefillRequestState::kRequestSentFormChanged, 1);
}

// Tests that the keyboard stays hidden if the bottom sheet is shown.
TEST_F(AndroidAutofillProviderKeyboardSuppressionTest,
       KeepsKeyboardHiddenIfBottomSheetIsShown) {
  if (!ShouldSuppressForPrefillByDefault()) {
    GTEST_SKIP();
  }

  FocusLoginFormAfterPrefillRequest(/*is_bottom_sheet_shown=*/true);

  EXPECT_TRUE(keyboard_suppressor().is_suppressing());
  EXPECT_TRUE(IsKeyboardHidden());
}

// Tests that the keyboard is still suppressed for a changed prefill form (and
// on Android 16+) if the kill switch is off.
TEST_F(AndroidAutofillProviderKeyboardSuppressionTest,
       SuppressesForPrefillIfFeatureIsDisabled) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAndroidAutofillSkipPrefillKeyboardSuppression);

  FormData login_form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({login_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      login_form.global_id());

  FormData changed_form = login_form;
  test_api(changed_form)
      .Append(CreateTestFormField(/*label=*/"Extra", /*name=*/"extra",
                                  /*value=*/"", FormControlType::kInputText));

  EXPECT_CALL(provider_bridge(), StartAutofillSession).WillOnce([&] {
    EXPECT_TRUE(keyboard_suppressor().is_suppressing());
    RequestKeyboard();
    EXPECT_TRUE(IsKeyboardHidden());
  });
  android_autofill_manager().OnAskForValuesToFillTest(
      changed_form, changed_form.fields().front().global_id());

  EXPECT_FALSE(keyboard_suppressor().is_suppressing());
  EXPECT_TRUE(IsKeyboardHidden());
}

// Tests that the keyboard is not suppressed for a prefill request when prefill
// keyboard suppression is disabled.
TEST_F(AndroidAutofillProviderKeyboardSuppressionTest,
       DoesNotSuppressForPrefillWhenPrefillSuppressionIsDisabled) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }
  // Disable the Baklava+ skip switch too so this test exercises the
  // prefill-suppression disable flag on both Android 14/15 and Android 16+.
  base::test::ScopedFeatureList feature_list(
      /*enabled_features=*/
      {features::kAndroidAutofillDisablePrefillKeyboardSuppression},
      /*disabled_features=*/
      {features::kAndroidAutofillSkipPrefillKeyboardSuppression});

  FormData login_form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  android_autofill_manager().OnFormsSeen({login_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      login_form.global_id());

  EXPECT_CALL(provider_bridge(), StartAutofillSession).WillOnce([&] {
    EXPECT_FALSE(keyboard_suppressor().is_suppressing());
    RequestKeyboard();
    EXPECT_FALSE(IsKeyboardHidden());
    provider_bridge_delegate().OnShowBottomSheetResult(
        /*is_shown=*/false, /*provided_autofill_structure=*/true);
  });
  android_autofill_manager().OnAskForValuesToFillTest(
      login_form, login_form.fields().front().global_id());

  EXPECT_FALSE(keyboard_suppressor().is_suppressing());
  EXPECT_FALSE(IsKeyboardHidden());
}

// Tests that the keyboard is not suppressed after the bottom sheet is shown
// either when prefill keyboard suppression is disabled.
TEST_F(AndroidAutofillProviderKeyboardSuppressionTest,
       DoesNotSuppressIfBottomSheetIsShownWhenPrefillSuppressionIsDisabled) {
  if (base::android::android_info::sdk_int() <
      base::android::android_info::SDK_VERSION_U) {
    GTEST_SKIP();
  }
  base::test::ScopedFeatureList feature_list(
      features::kAndroidAutofillDisablePrefillKeyboardSuppression);

  FormData login_form =
      CreateFormDataForFrame(CreateTestLoginForm(), main_frame_token());
  const FieldGlobalId field_id = login_form.fields().front().global_id();
  android_autofill_manager().OnFormsSeen({login_form}, /*removed_forms=*/{},
                                         AutofillManagerTestApi::pass_key());
  android_autofill_manager().SimulatePropagateAutofillPredictions(
      login_form.global_id());

  EXPECT_CALL(provider_bridge(), StartAutofillSession).WillOnce([&] {
    provider_bridge_delegate().OnShowBottomSheetResult(
        /*is_shown=*/true, /*provided_autofill_structure=*/true);
  });
  android_autofill_manager().OnAskForValuesToFillTest(login_form, field_id);
  EXPECT_FALSE(keyboard_suppressor().is_suppressing());

  // A second request right after the bottom sheet was shown does not suppress
  // the keyboard either.
  android_autofill_manager().OnAskForValuesToFillTest(login_form, field_id);
  EXPECT_FALSE(keyboard_suppressor().is_suppressing());
  RequestKeyboard();
  EXPECT_FALSE(IsKeyboardHidden());
}

class AndroidAutofillProviderTestHidingLogic
    : public AndroidAutofillProviderTest {
 public:
  void SetUp() override {
    AndroidAutofillProviderTest::SetUp();
    NavigateAndCommit(GURL("https://foo.com"));
    sub_frame_ = content::RenderFrameHostTester::For(main_frame())
                     ->AppendChild(std::string("child"));
    sub_frame_ = NavigateAndCommitFrame(sub_frame_, GURL("https://bar.com"));
  }

  void TearDown() override {
    sub_frame_ = nullptr;
    AndroidAutofillProviderTest::TearDown();
  }

  void AskForValuesToFill(content::RenderFrameHost* rfh) {
    FocusWebContentsOnFrame(rfh);
    FormData form =
        CreateFormDataForFrame(CreateTestPersonalInformationFormData(),
                               LocalFrameToken(rfh->GetFrameToken().value()));
    android_autofill_manager(rfh).OnFormsSeen(
        {form}, /*removed_forms=*/{}, AutofillManagerTestApi::pass_key());
    // Start an Autofill session.
    android_autofill_manager(rfh).OnAskForValuesToFillTest(
        form, form.fields()[0].global_id());
  }

 protected:
  raw_ptr<content::RenderFrameHost> sub_frame_ = nullptr;
};

// Tests that if the popup is shown in the *main frame*, destruction of the
// *sub frame* does not hide the popup.
TEST_F(AndroidAutofillProviderTestHidingLogic,
       KeepOpenInMainFrameOnSubFrameDestruction) {
  AskForValuesToFill(main_frame());
  EXPECT_CALL(provider_bridge(), HideDatalistPopup).Times(0);
  content::RenderFrameHostTester::For(sub_frame_)->Detach();
  // Verify and clear before TearDown() closes the popup.
  Mock::VerifyAndClearExpectations(&provider_bridge());
}

// Tests that if the popup is shown in the *main frame*, a navigation in the
// *sub frame* does not hide the popup.
TEST_F(AndroidAutofillProviderTestHidingLogic,
       KeepOpenInMainFrameOnSubFrameNavigation) {
  AskForValuesToFill(main_frame());
  EXPECT_CALL(provider_bridge(), HideDatalistPopup).Times(0);
  NavigateAndCommitFrame(sub_frame_, GURL("https://bar.com/"));
  // Verify and clear before TearDown() closes the popup.
  Mock::VerifyAndClearExpectations(&provider_bridge());
}

// Tests that if the popup is shown in the *main frame*, destruction of the
// *main frame* resets the java instance which hides the popup.
TEST_F(AndroidAutofillProviderTestHidingLogic, HideInMainFrameOnDestruction) {
  AskForValuesToFill(main_frame());
  EXPECT_CALL(provider_bridge(), Reset);
  // TearDown() destructs the main frame.
}

// Tests that if the popup is shown in the *sub frame*, destruction of the
// *sub frame* hides the popup.
TEST_F(AndroidAutofillProviderTestHidingLogic, HideInSubFrameOnDestruction) {
  AskForValuesToFill(sub_frame_);
  EXPECT_CALL(provider_bridge(), Reset);
  NavigateAndCommitFrame(sub_frame_, GURL("https://bar.com/"));
  // Verify and clear before TearDown() closes the popup.
  Mock::VerifyAndClearExpectations(&provider_bridge());
}

// Tests that if the popup is shown in the *main frame*, a navigation in the
// *main frame* hides the popup.
TEST_F(AndroidAutofillProviderTestHidingLogic,
       HideInMainFrameOnMainFrameNavigation) {
  AskForValuesToFill(main_frame());
  EXPECT_CALL(provider_bridge(), HideDatalistPopup).Times(AtLeast(1));
  NavigateAndCommitFrame(main_frame(), GURL("https://bar.com/"));
}

// Tests that if the popup is shown in the *sub frame*, a navigation in the
// *sub frame* hides the popup.
//
// TODO(crbug.com/40283554): Disabled because AndroidAutofillProvider::Reset()
// resets AndroidAutofillProvider::field_rfh_ before RenderFrameDeleted(), which
// prevents OnPopupHidden().
TEST_F(AndroidAutofillProviderTestHidingLogic,
       DISABLED_HideInSubFrameOnSubFrameNavigation) {
  AskForValuesToFill(sub_frame_);
  EXPECT_CALL(provider_bridge(), HideDatalistPopup).Times(AtLeast(1));
  NavigateAndCommitFrame(sub_frame_, GURL("https://bar.com/"));
}

// Tests that if the popup is shown in the *sub frame*, a navigation in the
// *main frame* hides the popup.
TEST_F(AndroidAutofillProviderTestHidingLogic,
       HideInSubFrameOnMainFrameNavigation) {
  AskForValuesToFill(sub_frame_);
  EXPECT_CALL(provider_bridge(), HideDatalistPopup).Times(AtLeast(1));
  NavigateAndCommitFrame(main_frame(), GURL("https://bar.com/"));
}

// Tests that AndroidAutofillProvider::last_queried_field_rfh_id_ is updated
// when different frames are queried.
TEST_F(AndroidAutofillProviderTestHidingLogic,
       FollowAskForValuesInDifferentFrames) {
  AskForValuesToFill(main_frame());
  AskForValuesToFill(sub_frame_);
  EXPECT_CALL(provider_bridge(), Reset);
  NavigateAndCommitFrame(sub_frame_, GURL("https://bar.com/"));
}

// Tests cross-frame form flattening, session start, and subframe submission
// routing through the real `ContentAutofillDriver` and `AutofillDriverRouter`.
class AndroidAutofillProviderCrossFrameRouterTest
    : public AndroidAutofillProviderTest {
 public:
  void SetUp() override {
    AndroidAutofillProviderTest::SetUp();
    NavigateAndCommit(GURL("https://merchant.test/checkout.html"));
    payment_frame_ = content::RenderFrameHostTester::For(main_frame())
                         ->AppendChild(std::string("payment"));
    payment_frame_ = NavigateAndCommitFrame(payment_frame_,
                                            GURL("https://psp.test/card.html"));

    iframe_form_.set_renderer_id(test::MakeFormRendererId());
    iframe_form_.set_fields(
        {CreateTestFormField("Card number", "number", "",
                             FormControlType::kInputText, "cc-number"),
         CreateTestFormField("CVC", "cvc", "", FormControlType::kInputText,
                             "cc-csc")});

    main_form_.set_renderer_id(test::MakeFormRendererId());
    main_form_.set_fields(
        {CreateTestFormField("Name on card", "name", "",
                             FormControlType::kInputText, "cc-name"),
         CreateTestFormField("Expiration month", "month", "",
                             FormControlType::kInputText, "cc-exp-month"),
         CreateTestFormField("Expiration year", "year", "",
                             FormControlType::kInputText, "cc-exp-year")});
    FrameTokenWithPredecessor child_frame;
    child_frame.token =
        LocalFrameToken(payment_frame_->GetFrameToken().value());
    child_frame.predecessor = 0;
    main_form_.set_child_frames({child_frame});

    autofill_driver(payment_frame_)
        .renderer_events()
        .FormsSeen({iframe_form_}, /*removed_forms=*/{});
    autofill_driver(main_frame())
        .renderer_events()
        .FormsSeen({main_form_}, /*removed_forms=*/{});

    const FormStructure* form_structure =
        android_autofill_manager(main_frame())
            .FindCachedFormById(
                FormGlobalId(main_frame_token(), main_form_.renderer_id()));
    ASSERT_TRUE(form_structure);
    browser_form_ = form_structure->ToFormData();
    ASSERT_EQ(browser_form_.fields().size(), 5u);
  }

  void TearDown() override {
    payment_frame_ = nullptr;
    AndroidAutofillProviderTest::TearDown();
  }

 protected:
  raw_ptr<content::RenderFrameHost> payment_frame_ = nullptr;
  FormData main_form_;
  FormData iframe_form_;
  FormData browser_form_;
};

// Tests that submitting the child-frame form of a flattened cross-frame
// checkout form commits the ongoing `AndroidAutofillProvider` session and
// records CreditCard submission metrics on the root manager.
TEST_F(AndroidAutofillProviderCrossFrameRouterTest,
       SubframeSubmissionCommitsCrossFrameSession) {
  base::HistogramTester histogram_tester;

  EXPECT_CALL(provider_bridge(),
              StartAutofillSession(EqualsFormData(browser_form_),
                                   EqualsFieldInfo(/*index=*/1),
                                   /*has_server_predictions=*/false));
  autofill_driver(payment_frame_)
      .renderer_events()
      .AskForValuesToFill(
          iframe_form_, iframe_form_.fields()[0].renderer_id(),
          gfx::Rect(10, 10),
          AutofillSuggestionTriggerSource::kTextFieldValueChanged,
          /*password_request=*/std::nullopt);
  Mock::VerifyAndClearExpectations(&provider_bridge());

  EXPECT_EQ(test_api(autofill_provider()).last_focused_field_origin(),
            url::Origin::Create(GURL("https://psp.test")));
  EXPECT_EQ(test_api(autofill_provider()).last_queried_field_rfh_id(),
            payment_frame_->GetGlobalId());

  EXPECT_CALL(field_bridge(1), UpdateFieldFromJava)
      .WillOnce([](FormFieldData& field) {
        field.set_value(u"4111111111111111");
        field.set_is_autofilled_according_to_renderer(true);
      });
  provider_bridge_delegate().OnAutofillAvailable();

  EXPECT_CALL(provider_bridge(),
              OnFormSubmitted(mojom::SubmissionSource::FORM_SUBMISSION));
  autofill_driver(payment_frame_)
      .renderer_events()
      .FormSubmitted(iframe_form_, mojom::SubmissionSource::FORM_SUBMISSION);
  EXPECT_EQ(test_api(autofill_provider()).form(), nullptr);

  Reset(autofill_driver());

  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingAssistance2.CreditCard", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FillingCorrectness2.CreditCard", true, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.WebView.KeyMetrics.FormSubmission.Autofilled2.CreditCard", true,
      1);
}

// Tests that a `FormSubmitted()` event from an unlinked subframe does not
// commit or reset an ongoing cross-frame Autofill session.
TEST_F(AndroidAutofillProviderCrossFrameRouterTest,
       SubframeSubmissionOfUnlinkedFormIsIgnored) {
  autofill_driver(payment_frame_)
      .renderer_events()
      .AskForValuesToFill(
          iframe_form_, iframe_form_.fields()[0].renderer_id(),
          gfx::Rect(10, 10),
          AutofillSuggestionTriggerSource::kTextFieldValueChanged,
          /*password_request=*/std::nullopt);
  ASSERT_NE(test_api(autofill_provider()).form(), nullptr);

  content::RenderFrameHost* unlinked_frame =
      content::RenderFrameHostTester::For(main_frame())
          ->AppendChild(std::string("unlinked"));
  unlinked_frame = NavigateAndCommitFrame(
      unlinked_frame, GURL("https://other.test/widget.html"));

  FormData unlinked_form;
  unlinked_form.set_renderer_id(test::MakeFormRendererId());
  unlinked_form.set_fields({CreateTestFormField("Search", "q", "query",
                                                FormControlType::kInputText)});
  autofill_driver(unlinked_frame)
      .renderer_events()
      .FormsSeen({unlinked_form}, /*removed_forms=*/{});

  EXPECT_CALL(provider_bridge(), OnFormSubmitted).Times(0);
  autofill_driver(unlinked_frame)
      .renderer_events()
      .FormSubmitted(unlinked_form, mojom::SubmissionSource::FORM_SUBMISSION);
  EXPECT_NE(test_api(autofill_provider()).form(), nullptr);
}

class MockContentAutofillDriver : public ContentAutofillDriver {
 public:
  using ContentAutofillDriver::ContentAutofillDriver;

  MOCK_METHOD(
      base::flat_set<FieldGlobalId>,
      ApplyFormAction,
      (mojom::FormActionType action_type,
       mojom::ActionPersistence action_persistence,
       base::span<const FormFieldData> data,
       const FillId& fill_id,
       bool supports_refill,
       const url::Origin& triggered_origin,
       (const absl::flat_hash_map<FieldGlobalId, FieldType>& field_type_map)),
      (override));
};

// Tests the types that FillOrPreviewForm passes to the iframe security policy
// for a card form whose card number and CVC are in a payment service
// provider's origin and whose cardholder name and expiration date are in the
// merchant's main frame origin, when the user fills from the card number.
//
// Unlike `AndroidAutofillProviderTest`, this fixture injects a mock driver,
// which requires the driver injector to be created before the manager
// injector (`WithTestAutofillClientDriverManager` cannot be used because
// `AndroidAutofillManager` casts `driver()` to `ContentAutofillDriver`).
class AndroidAutofillManagerSecurityPolicyTypesTest
    : public content::RenderViewHostTestHarness {
 public:
  static constexpr int kName = 0;
  static constexpr int kNumber = 1;
  static constexpr int kMonth = 2;
  static constexpr int kYear = 3;
  static constexpr int kCvc = 4;

  AndroidAutofillManagerSecurityPolicyTypesTest()
      : content::RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL("https://merchant.test"));
    // Pins the current year to 2026, so that the expiration year "30" is
    // plausible.
    base::Time now;
    ASSERT_TRUE(base::Time::FromLocalExploded(
        {.year = 2026, .month = 6, .day_of_month = 15, .hour = 12}, &now));
    task_environment()->AdvanceClock(now - base::Time::Now());

    FormData form;
    form.set_renderer_id(test::MakeFormRendererId());
    form.set_url(GURL("https://merchant.test/checkout.html"));
    form.set_main_frame_origin(main_origin_);
    form.set_fields(
        {CreateTestFormField("Name on card", "name", "",
                             FormControlType::kInputText, "cc-name"),
         CreateTestFormField("Card number", "number", "",
                             FormControlType::kInputText, "cc-number"),
         CreateTestFormField("Expiration month", "month", "",
                             FormControlType::kInputText, "cc-exp-month"),
         CreateTestFormField("Expiration year", "year", "",
                             FormControlType::kInputText, "cc-exp-year"),
         CreateTestFormField("CVC", "cvc", "", FormControlType::kInputText,
                             "cc-csc")});
    form_ = CreateFormDataForFrame(
        std::move(form), LocalFrameToken(main_rfh()->GetFrameToken().value()));
    for (int i : {kName, kMonth, kYear}) {
      test_api(form_).field(i).set_origin(main_origin_);
    }
    for (int i : {kNumber, kCvc}) {
      test_api(form_).field(i).set_origin(iframe_origin_);
    }
    manager().OnFormsSeen({form_}, /*removed_forms=*/{},
                          AutofillManagerTestApi::pass_key());
  }

  // Fills all fields with card values, with `name` as the cardholder name, as
  // if by the Autofill service, and returns the types that FillOrPreviewForm
  // passes to the security policy.
  absl::flat_hash_map<FieldGlobalId, FieldType> FillAndGetTypes(
      std::u16string_view name = u"Jane Doe",
      std::optional<url::Origin> triggered_origin = std::nullopt) {
    FormData filled_form = form_;
    FillAllFields(filled_form, name);
    return ApplyFillAndGetTypes(filled_form,
                                triggered_origin.value_or(iframe_origin_));
  }

  void FillAllFields(FormData& filled_form,
                     std::u16string_view name = u"Jane Doe") {
    auto fill = [&](int i, std::u16string_view value) {
      test_api(filled_form).field(i).set_value(std::u16string(value));
      test_api(filled_form)
          .field(i)
          .set_is_autofilled_according_to_renderer(true);
    };
    fill(kName, name);
    fill(kNumber, u"4111111111111111");
    fill(kMonth, u"12");
    fill(kYear, u"30");
    fill(kCvc, u"123");
  }

  absl::flat_hash_map<FieldGlobalId, FieldType> ApplyFillAndGetTypes(
      const FormData& filled_form,
      const url::Origin& triggered_origin) {
    absl::flat_hash_map<FieldGlobalId, FieldType> types;
    EXPECT_CALL(driver(), ApplyFormAction)
        .WillOnce(
            DoAll(SaveArg<6>(&types), Return(base::flat_set<FieldGlobalId>())));
    manager().FillOrPreviewForm(mojom::ActionPersistence::kFill, filled_form,
                                triggered_origin);
    return types;
  }

  FieldGlobalId field_id(int i) const { return form_.fields()[i].global_id(); }
  const FormData& form() const { return form_; }
  const url::Origin& main_origin() const { return main_origin_; }
  const url::Origin& iframe_origin() const { return iframe_origin_; }
  TestAndroidAutofillManager& manager() {
    return *autofill_manager_injector_[main_rfh()];
  }

 protected:
  MockContentAutofillDriver& driver() {
    return *autofill_driver_injector_[main_rfh()];
  }

 private:
  test::AutofillUnitTestEnvironment autofill_environment_;
  TestAutofillClientInjector<TestContentAutofillClient>
      autofill_client_injector_;
  TestAutofillDriverInjector<NiceMock<MockContentAutofillDriver>>
      autofill_driver_injector_;
  TestAutofillManagerInjector<TestAndroidAutofillManager>
      autofill_manager_injector_;
  const url::Origin main_origin_ =
      url::Origin::Create(GURL("https://merchant.test"));
  const url::Origin iframe_origin_ =
      url::Origin::Create(GURL("https://psp.test"));
  FormData form_;
};

constexpr char kCrossOriginMainFrameValidationHistogram[] =
    "Autofill.WebView.CrossOriginMainFrameCreditCardFieldValidation";

// Tests that without kAndroidAutofillFillNonSensitiveCardFieldsInMainFrame, the
// security policy gets UNKNOWN_TYPE for all fields.
TEST_F(AndroidAutofillManagerSecurityPolicyTypesTest,
       UnknownTypesWithoutFeature) {
  base::HistogramTester histogram_tester;
  EXPECT_THAT(FillAndGetTypes(),
              UnorderedElementsAre(Pair(field_id(kName), UNKNOWN_TYPE),
                                   Pair(field_id(kNumber), UNKNOWN_TYPE),
                                   Pair(field_id(kMonth), UNKNOWN_TYPE),
                                   Pair(field_id(kYear), UNKNOWN_TYPE),
                                   Pair(field_id(kCvc), UNKNOWN_TYPE)));
  histogram_tester.ExpectTotalCount(kCrossOriginMainFrameValidationHistogram,
                                    0);
}

// Tests that with kAndroidAutofillFillNonSensitiveCardFieldsInMainFrame, the
// security policy gets the predicted types of the cardholder name and
// expiration date in the main frame, and UNKNOWN_TYPE for the other fields.
TEST_F(AndroidAutofillManagerSecurityPolicyTypesTest,
       PredictedTypesForMainFrameNameAndExpiryWithFeature) {
  base::test::ScopedFeatureList feature_list(
      features::kAndroidAutofillFillNonSensitiveCardFieldsInMainFrame);
  base::HistogramTester histogram_tester;
  EXPECT_THAT(FillAndGetTypes(),
              UnorderedElementsAre(
                  Pair(field_id(kName), CREDIT_CARD_NAME_FULL),
                  Pair(field_id(kNumber), UNKNOWN_TYPE),
                  Pair(field_id(kMonth), CREDIT_CARD_EXP_MONTH),
                  Pair(field_id(kYear), AnyOf(CREDIT_CARD_EXP_2_DIGIT_YEAR,
                                              CREDIT_CARD_EXP_4_DIGIT_YEAR)),
                  Pair(field_id(kCvc), UNKNOWN_TYPE)));
  histogram_tester.ExpectUniqueSample(
      kCrossOriginMainFrameValidationHistogram,
      MainFrameCreditCardFieldValidationResult::kAllowed, 3);
}

// Tests that with kAndroidAutofillFillNonSensitiveCardFieldsInMainFrame, a
// value that doesn't look like a cardholder name, e.g. a card number, still
// gets UNKNOWN_TYPE.
TEST_F(AndroidAutofillManagerSecurityPolicyTypesTest,
       UnknownTypeForImplausibleNameWithFeature) {
  base::test::ScopedFeatureList feature_list(
      features::kAndroidAutofillFillNonSensitiveCardFieldsInMainFrame);
  base::HistogramTester histogram_tester;
  EXPECT_THAT(FillAndGetTypes(/*name=*/u"4111111111111111"),
              Contains(Pair(field_id(kName), UNKNOWN_TYPE)));
  EXPECT_THAT(
      histogram_tester.GetAllSamples(kCrossOriginMainFrameValidationHistogram),
      base::BucketsAre(
          base::Bucket(MainFrameCreditCardFieldValidationResult::kAllowed, 2),
          base::Bucket(
              MainFrameCreditCardFieldValidationResult::kImplausibleValue, 1)));
}

// Tests that FillOrPreviewForm drops unfocusable non-<select> fields before
// passing them to the driver, while keeping unfocusable <select> elements.
TEST_F(AndroidAutofillManagerSecurityPolicyTypesTest,
       DropsUnfocusableNonSelectFields) {
  base::test::ScopedFeatureList feature_list(
      features::kAndroidAutofillFillNonSensitiveCardFieldsInMainFrame);
  base::HistogramTester histogram_tester;
  FormData filled_form = form();
  FillAllFields(filled_form);
  test_api(filled_form).field(kName).set_is_focusable(false);
  test_api(filled_form).field(kMonth).set_is_focusable(false);
  test_api(filled_form)
      .field(kMonth)
      .set_form_control_type(FormControlType::kSelectOne);
  test_api(filled_form)
      .field(kMonth)
      .set_options({{.value = u"12", .text = u"12"}});

  EXPECT_THAT(ApplyFillAndGetTypes(filled_form, iframe_origin()),
              UnorderedElementsAre(
                  Pair(field_id(kNumber), UNKNOWN_TYPE),
                  Pair(field_id(kMonth), CREDIT_CARD_EXP_MONTH),
                  Pair(field_id(kYear), AnyOf(CREDIT_CARD_EXP_2_DIGIT_YEAR,
                                              CREDIT_CARD_EXP_4_DIGIT_YEAR)),
                  Pair(field_id(kCvc), UNKNOWN_TYPE)));
  histogram_tester.ExpectUniqueSample(
      kCrossOriginMainFrameValidationHistogram,
      MainFrameCreditCardFieldValidationResult::kAllowed, 2);
}

// Tests that a fill triggered from the main frame itself leaves all field types
// as UNKNOWN_TYPE and does not record the cross-origin validation histogram.
TEST_F(AndroidAutofillManagerSecurityPolicyTypesTest,
       SameOriginFillLeavesUnknownTypes) {
  base::test::ScopedFeatureList feature_list(
      features::kAndroidAutofillFillNonSensitiveCardFieldsInMainFrame);
  base::HistogramTester histogram_tester;
  EXPECT_THAT(FillAndGetTypes(/*name=*/u"Jane Doe", main_origin()),
              Contains(Pair(field_id(kName), UNKNOWN_TYPE)));
  histogram_tester.ExpectTotalCount(kCrossOriginMainFrameValidationHistogram,
                                    0);
}

// Tests that a cross-origin fill from a frame without credit card fields leaves
// all field types as UNKNOWN_TYPE, even when the main frame declares
// `autocomplete="cc-name"` and `autocomplete="cc-number"`.
TEST_F(AndroidAutofillManagerSecurityPolicyTypesTest,
       NonCardIframeLeavesUnknownTypes) {
  base::test::ScopedFeatureList feature_list(
      features::kAndroidAutofillFillNonSensitiveCardFieldsInMainFrame);
  base::HistogramTester histogram_tester;
  const url::Origin login_origin =
      url::Origin::Create(GURL("https://login.test"));

  FormData mixed_form;
  mixed_form.set_renderer_id(test::MakeFormRendererId());
  mixed_form.set_url(GURL("https://merchant.test/page.html"));
  mixed_form.set_main_frame_origin(main_origin());
  mixed_form.set_fields(
      {CreateTestFormField("Name", "ccname", "", FormControlType::kInputText,
                           "cc-name"),
       CreateTestFormField("Card", "ccnum", "", FormControlType::kInputText,
                           "cc-number"),
       CreateTestFormField("Username", "user", "", FormControlType::kInputText,
                           "username"),
       CreateTestFormField("Password", "pass", "",
                           FormControlType::kInputPassword,
                           "current-password")});
  mixed_form = CreateFormDataForFrame(
      std::move(mixed_form),
      LocalFrameToken(main_rfh()->GetFrameToken().value()));
  test_api(mixed_form).field(0).set_origin(main_origin());
  test_api(mixed_form).field(1).set_origin(main_origin());
  test_api(mixed_form).field(2).set_origin(login_origin);
  test_api(mixed_form).field(3).set_origin(login_origin);
  manager().OnFormsSeen({mixed_form}, /*removed_forms=*/{},
                        AutofillManagerTestApi::pass_key());

  FormData filled_form = mixed_form;
  for (int i : {0, 2, 3}) {
    test_api(filled_form)
        .field(i)
        .set_is_autofilled_according_to_renderer(true);
  }
  test_api(filled_form).field(0).set_value(u"SecretPassphrase");
  test_api(filled_form).field(2).set_value(u"JaneDoe");
  test_api(filled_form).field(3).set_value(u"SecretPassphrase");

  EXPECT_THAT(ApplyFillAndGetTypes(filled_form, login_origin),
              UnorderedElementsAre(
                  Pair(mixed_form.fields()[0].global_id(), UNKNOWN_TYPE),
                  Pair(mixed_form.fields()[2].global_id(), UNKNOWN_TYPE),
                  Pair(mixed_form.fields()[3].global_id(), UNKNOWN_TYPE)));
  histogram_tester.ExpectTotalCount(kCrossOriginMainFrameValidationHistogram,
                                    0);
}

// Tests that a cross-origin fill leaves all field types as UNKNOWN_TYPE if
// main-frame fields made Autofill classify a field of the triggering frame as a
// card number, but the fill doesn't put a valid card number into it.
TEST_F(AndroidAutofillManagerSecurityPolicyTypesTest,
       MisclassifiedIframeFieldWithoutCardNumberLeavesUnknownTypes) {
  base::test::ScopedFeatureList feature_list(
      features::kAndroidAutofillFillNonSensitiveCardFieldsInMainFrame);
  base::HistogramTester histogram_tester;
  const url::Origin login_origin =
      url::Origin::Create(GURL("https://login.test"));

  FormData mixed_form;
  mixed_form.set_renderer_id(test::MakeFormRendererId());
  mixed_form.set_url(GURL("https://merchant.test/page.html"));
  mixed_form.set_main_frame_origin(main_origin());
  mixed_form.set_fields({CreateTestFormField("Name on card", "ccname", "",
                                             FormControlType::kInputText),
                         CreateTestFormField("Acct #", "acct_number", "",
                                             FormControlType::kInputText),
                         CreateTestFormField("Expiration date", "exp", "",
                                             FormControlType::kInputText)});
  mixed_form = CreateFormDataForFrame(
      std::move(mixed_form),
      LocalFrameToken(main_rfh()->GetFrameToken().value()));
  test_api(mixed_form).field(0).set_origin(main_origin());
  test_api(mixed_form).field(1).set_origin(login_origin);
  test_api(mixed_form).field(2).set_origin(main_origin());
  manager().OnFormsSeen({mixed_form}, /*removed_forms=*/{},
                        AutofillManagerTestApi::pass_key());
  // The main frame's cardholder name and expiration date fields make the login
  // frame's username field look like a card number field.
  const FormStructure* form_structure =
      manager().FindCachedFormById(mixed_form.global_id());
  ASSERT_TRUE(form_structure);
  ASSERT_EQ(form_structure->field(1)->Type().GetCreditCardType(),
            CREDIT_CARD_NUMBER);

  FormData filled_form = mixed_form;
  for (int i : {0, 1}) {
    test_api(filled_form)
        .field(i)
        .set_is_autofilled_according_to_renderer(true);
    test_api(filled_form).field(i).set_value(u"JaneDoe");
  }

  EXPECT_THAT(ApplyFillAndGetTypes(filled_form, login_origin),
              UnorderedElementsAre(
                  Pair(mixed_form.fields()[0].global_id(), UNKNOWN_TYPE),
                  Pair(mixed_form.fields()[1].global_id(), UNKNOWN_TYPE)));
  histogram_tester.ExpectTotalCount(kCrossOriginMainFrameValidationHistogram,
                                    0);
}

// Tests that a main-frame password control with `autocomplete="cc-name"` stays
// UNKNOWN_TYPE, while a payment iframe CVC masked with `kInputPassword` still
// allows non-password main-frame card fields to receive their predicted types.
TEST_F(AndroidAutofillManagerSecurityPolicyTypesTest,
       MainFramePasswordControlGetsUnknownTypeWhileMaskedIframeCvcWorks) {
  base::test::ScopedFeatureList feature_list(
      features::kAndroidAutofillFillNonSensitiveCardFieldsInMainFrame);
  base::HistogramTester histogram_tester;

  FormData card_form;
  card_form.set_renderer_id(test::MakeFormRendererId());
  card_form.set_url(GURL("https://merchant.test/checkout.html"));
  card_form.set_main_frame_origin(main_origin());
  card_form.set_fields(
      {CreateTestFormField("Name on card", "name", "",
                           FormControlType::kInputPassword, "cc-name"),
       CreateTestFormField("Card number", "number", "",
                           FormControlType::kInputText, "cc-number"),
       CreateTestFormField("Expiration month", "month", "",
                           FormControlType::kInputText, "cc-exp-month"),
       CreateTestFormField("Expiration year", "year", "",
                           FormControlType::kInputText, "cc-exp-year"),
       CreateTestFormField("CVC", "cvc", "", FormControlType::kInputPassword,
                           "cc-csc")});
  card_form = CreateFormDataForFrame(
      std::move(card_form),
      LocalFrameToken(main_rfh()->GetFrameToken().value()));
  for (int i : {kName, kMonth, kYear}) {
    test_api(card_form).field(i).set_origin(main_origin());
  }
  for (int i : {kNumber, kCvc}) {
    test_api(card_form).field(i).set_origin(iframe_origin());
  }
  manager().OnFormsSeen({card_form}, /*removed_forms=*/{},
                        AutofillManagerTestApi::pass_key());

  FormData filled_form = card_form;
  FillAllFields(filled_form, /*name=*/u"SecretPassphrase");

  EXPECT_THAT(
      ApplyFillAndGetTypes(filled_form, iframe_origin()),
      UnorderedElementsAre(
          Pair(card_form.fields()[kName].global_id(), UNKNOWN_TYPE),
          Pair(card_form.fields()[kNumber].global_id(), UNKNOWN_TYPE),
          Pair(card_form.fields()[kMonth].global_id(), CREDIT_CARD_EXP_MONTH),
          Pair(card_form.fields()[kYear].global_id(),
               AnyOf(CREDIT_CARD_EXP_2_DIGIT_YEAR,
                     CREDIT_CARD_EXP_4_DIGIT_YEAR)),
          Pair(card_form.fields()[kCvc].global_id(), UNKNOWN_TYPE)));
  histogram_tester.ExpectUniqueSample(
      kCrossOriginMainFrameValidationHistogram,
      MainFrameCreditCardFieldValidationResult::kAllowed, 2);
}

// Tests `AndroidAutofillProvider::OnAutofillAvailable()` end-to-end on a
// cross-origin form, verifying the autofilled fields and `triggered_origin`
// forwarded to `ContentAutofillDriver::ApplyFormAction()`.
class AndroidAutofillProviderCrossFrameFillTest
    : public AndroidAutofillManagerSecurityPolicyTypesTest {
 public:
  void SetUp() override {
    AndroidAutofillBridgeFactory::GetInstance()
        .SetFormFieldDataAndroidTestingFactory(base::BindLambdaForTesting(
            []() -> std::unique_ptr<FormFieldDataAndroidBridge> {
              return std::make_unique<
                  NiceMock<MockFormFieldDataAndroidBridge>>();
            }));
    AndroidAutofillBridgeFactory::GetInstance()
        .SetAndroidAutofillProviderTestingFactory(base::BindLambdaForTesting(
            [&bridge_ptr = provider_bridge_](
                AndroidAutofillProviderBridge::Delegate* delegate)
                -> std::unique_ptr<AndroidAutofillProviderBridge> {
              auto bridge = std::make_unique<
                  NiceMock<MockAndroidAutofillProviderBridge>>();
              bridge_ptr = bridge.get();
              return bridge;
            }));
    AndroidAutofillManagerSecurityPolicyTypesTest::SetUp();
    AndroidAutofillProvider::CreateForWebContents(web_contents());
  }

  void TearDown() override {
    provider_bridge_ = nullptr;
    AndroidAutofillManagerSecurityPolicyTypesTest::TearDown();
    AndroidAutofillBridgeFactory::GetInstance()
        .SetFormFieldDataAndroidTestingFactory({});
    AndroidAutofillBridgeFactory::GetInstance()
        .SetAndroidAutofillProviderTestingFactory({});
  }

  AndroidAutofillProvider& autofill_provider() {
    return *AndroidAutofillProvider::FromWebContents(web_contents());
  }

  AndroidAutofillProviderBridge::Delegate& provider_bridge_delegate() {
    return static_cast<AndroidAutofillProviderBridge::Delegate&>(
        autofill_provider());
  }

  MockFormFieldDataAndroidBridge& field_bridge(size_t index) {
    FormDataAndroid* session_form = test_api(autofill_provider()).form();
    CHECK(session_form);
    return static_cast<MockFormFieldDataAndroidBridge&>(
        test_api(*session_form).field_bridge(index));
  }

 private:
  raw_ptr<MockAndroidAutofillProviderBridge> provider_bridge_ = nullptr;
};

// Tests that when autofill is triggered from a main-frame field,
// `OnAutofillAvailable()` passes only the autofilled fields across both frames
// and uses the main frame's origin as `triggered_origin`.
TEST_F(AndroidAutofillProviderCrossFrameFillTest,
       CrossFrameAutofillFromMainFramePassesFilledFieldsAndMainOrigin) {
  manager().OnAskForValuesToFillTest(form(), field_id(kName));

  EXPECT_CALL(field_bridge(kName), UpdateFieldFromJava)
      .WillOnce([](FormFieldData& field) {
        field.set_value(u"Jane Doe");
        field.set_is_autofilled_according_to_renderer(true);
      });
  EXPECT_CALL(field_bridge(kNumber), UpdateFieldFromJava)
      .WillOnce([](FormFieldData& field) {
        field.set_value(u"4111111111111111");
        field.set_is_autofilled_according_to_renderer(true);
      });

  EXPECT_CALL(
      driver(),
      ApplyFormAction(
          mojom::FormActionType::kFill, mojom::ActionPersistence::kFill,
          ElementsAre(
              AllOf(Property(&FormFieldData::global_id, field_id(kName)),
                    Property(&FormFieldData::value, u"Jane Doe")),
              AllOf(Property(&FormFieldData::global_id, field_id(kNumber)),
                    Property(&FormFieldData::value, u"4111111111111111"))),
          _, /*supports_refill=*/false, main_origin(),
          UnorderedElementsAre(Pair(field_id(kName), UNKNOWN_TYPE),
                               Pair(field_id(kNumber), UNKNOWN_TYPE))))
      .WillOnce(Return(base::flat_set<FieldGlobalId>()));

  provider_bridge_delegate().OnAutofillAvailable();
}

// Tests that when autofill is triggered from an iframe field,
// `OnAutofillAvailable()` passes the autofilled fields across both frames and
// uses the iframe field's origin as `triggered_origin`.
TEST_F(AndroidAutofillProviderCrossFrameFillTest,
       CrossFrameAutofillFromIframePassesFilledFieldsAndIframeOrigin) {
  base::test::ScopedFeatureList feature_list(
      features::kAndroidAutofillFillNonSensitiveCardFieldsInMainFrame);

  manager().OnAskForValuesToFillTest(form(), field_id(kNumber));

  EXPECT_CALL(field_bridge(kName), UpdateFieldFromJava)
      .WillOnce([](FormFieldData& field) {
        field.set_value(u"Jane Doe");
        field.set_is_autofilled_according_to_renderer(true);
      });
  EXPECT_CALL(field_bridge(kNumber), UpdateFieldFromJava)
      .WillOnce([](FormFieldData& field) {
        field.set_value(u"4111111111111111");
        field.set_is_autofilled_according_to_renderer(true);
      });

  EXPECT_CALL(
      driver(),
      ApplyFormAction(
          mojom::FormActionType::kFill, mojom::ActionPersistence::kFill,
          ElementsAre(
              AllOf(Property(&FormFieldData::global_id, field_id(kName)),
                    Property(&FormFieldData::value, u"Jane Doe")),
              AllOf(Property(&FormFieldData::global_id, field_id(kNumber)),
                    Property(&FormFieldData::value, u"4111111111111111"))),
          _, /*supports_refill=*/false, iframe_origin(),
          UnorderedElementsAre(Pair(field_id(kName), CREDIT_CARD_NAME_FULL),
                               Pair(field_id(kNumber), UNKNOWN_TYPE))))
      .WillOnce(Return(base::flat_set<FieldGlobalId>()));

  provider_bridge_delegate().OnAutofillAvailable();
}

}  // namespace
}  // namespace autofill
