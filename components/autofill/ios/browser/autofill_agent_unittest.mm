// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/autofill/ios/browser/autofill_agent.h"

#import <cstdint>
#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <variant>

#import "base/apple/bundle_locations.h"
#import "base/check_deref.h"
#import "base/functional/callback_helpers.h"
#import "base/json/json_writer.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/scoped_refptr.h"
#import "base/memory/weak_ptr.h"
#import "base/strings/strcat.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/test/gmock_callback_support.h"
#import "base/test/gtest_util.h"
#import "base/test/ios/wait_util.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "base/test/test_timeouts.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/autofill/core/browser/autofill_field.h"
#import "components/autofill/core/browser/data_model/payments/credit_card.h"
#import "components/autofill/core/browser/filling/filling_product.h"
#import "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#import "components/autofill/core/browser/foundations/test_autofill_client.h"
#import "components/autofill/core/browser/suggestions/suggestion.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/core/browser/test_utils/autofill_test_util.h"
#import "components/autofill/core/browser/ui/mock_autofill_suggestion_delegate.h"
#import "components/autofill/core/common/aliases.h"
#import "components/autofill/core/common/autofill_features.h"
#import "components/autofill/core/common/autofill_payments_features.h"
#import "components/autofill/core/common/autofill_prefs.h"
#import "components/autofill/core/common/field_data_manager.h"
#import "components/autofill/core/common/form_data.h"
#import "components/autofill/core/common/form_field_data.h"
#import "components/autofill/core/common/mojom/autofill_types.mojom-shared.h"
#import "components/autofill/core/common/unique_ids.h"
#import "components/autofill/ios/browser/autofill_driver_ios.h"
#import "components/autofill/ios/browser/autofill_driver_ios_factory.h"
#import "components/autofill/ios/browser/autofill_java_script_feature.h"
#import "components/autofill/ios/browser/autofill_util.h"
#import "components/autofill/ios/browser/mock_password_autofill_agent_delegate.h"
#import "components/autofill/ios/browser/password_autofill_agent.h"
#import "components/autofill/ios/browser/test_autofill_client_ios.h"
#import "components/autofill/ios/browser/test_autofill_manager_injector.h"
#import "components/autofill/ios/common/features.h"
#import "components/autofill/ios/common/field_data_manager_factory_ios.h"
#import "components/autofill/ios/form_util/form_activity_params.h"
#import "components/autofill/ios/form_util/form_handlers_java_script_feature.h"
#import "components/autofill/ios/form_util/test_form_activity_tab_helper.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/prefs/pref_service.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_web_frame.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/task_observer_util.h"
#import "ios/web/public/test/web_test.h"
#import "services/metrics/public/cpp/ukm_builders.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/resource/resource_bundle.h"
#import "ui/gfx/apple/owned_objc.h"
#import "ui/gfx/geometry/rect.h"
#import "ui/gfx/image/image_unittest_util.h"
#import "url/gurl.h"
#import "url/origin.h"

using autofill::AutofillJavaScriptFeature;
using autofill::FieldDataManager;
using autofill::FieldRendererId;
using autofill::FillingProduct;
using autofill::FormRendererId;
using autofill::Section;
using autofill::SuggestionType;
using ActivityType = autofill::FormActivityParams::ActivityType;
using FieldType = autofill::FormActivityParams::FieldType;
using base::test::ios::WaitUntilConditionOrTimeout;

namespace {

using autofill::AutofillDriverIOS;
using autofill::AutofillDriverIOSFactory;
using autofill::AutofillSuggestionTriggerSource;

class MockAutofillManager : public autofill::BrowserAutofillManager {
 public:
  explicit MockAutofillManager(AutofillDriverIOS* driver)
      : BrowserAutofillManager(driver) {}
  MOCK_METHOD(
      void,
      OnAskForValuesToFill,
      (const autofill::FormData& form,
       const autofill::FieldGlobalId& field_id,
       const gfx::Rect& caret_bounds,
       AutofillSuggestionTriggerSource trigger_source,
       std::optional<autofill::PasswordSuggestionRequest> password_request,
       autofill::AutofillManager::RendererEventPassKey pass_key),
      (override));
  MOCK_METHOD(void,
              OnTextFieldValueChanged,
              (const autofill::FormData& form,
               const autofill::FieldGlobalId& field_id,
               base::TimeTicks timestamp,
               autofill::AutofillManager::RendererEventPassKey pass_key),
              (override));
  MOCK_METHOD(void,
              OnSelectControlSelectionChanged,
              (const autofill::FormData& form,
               const autofill::FieldGlobalId& field_id,
               autofill::AutofillManager::RendererEventPassKey pass_key),
              (override));
  MOCK_METHOD(void,
              OnFormSubmitted,
              (const autofill::FormData& form,
               autofill::mojom::SubmissionSource source,
               autofill::AutofillManager::RendererEventPassKey pass_key),
              (override));
};

constexpr char kTestFrameId[] = "11111111111111111111111111111111";

// Name of the form queried by the suggestion availability tests.
constexpr char kTestFormName[] = "form";
// Origin of the fake main frame, which extracted forms must match.
constexpr char kTestFrameOrigin[] = "https://example.com";
// JavaScript function that extracts the forms of a frame.
constexpr char kExtractFormsFunction[] = "autofill.extractForms";
// Payload returned by `kExtractFormsFunction` that isn't valid JSON, which
// makes form extraction yield `std::nullopt`.
constexpr char kInvalidExtractedFormsJson[] = "not json";
// Renderer ID of the field of the form described by
// `ExtractedFormWithFieldJson()`.
constexpr uint32_t kTestFieldRendererId = 2;

// Returns the JSON payload `kExtractFormsFunction` returns when the main frame
// contains `form_count` field-less forms, all named `kTestFormName`.
std::string ExtractedFormsJson(size_t form_count) {
  base::ListValue forms;
  for (size_t i = 0; i < form_count; ++i) {
    base::DictValue form;
    form.Set("name", kTestFormName);
    form.Set("origin", kTestFrameOrigin);
    form.Set("host_frame", kTestFrameId);
    form.Set("renderer_id", base::NumberToString(i + 1));
    form.Set("fields", base::ListValue());
    forms.Append(std::move(form));
  }
  return base::WriteJson(forms).value_or("");
}

// Returns the JSON payload `kExtractFormsFunction` returns when the main frame
// contains a single form named `kTestFormName`, with a single focusable field
// of `form_control_type` whose renderer ID is `kTestFieldRendererId`.
std::string ExtractedFormWithFieldJson(std::string_view form_control_type) {
  base::DictValue field;
  field.Set("name", "field");
  field.Set("renderer_id", base::NumberToString(kTestFieldRendererId));
  field.Set("form_control_type", form_control_type);
  field.Set("is_focusable", true);
  base::DictValue form;
  form.Set("name", kTestFormName);
  form.Set("origin", kTestFrameOrigin);
  form.Set("host_frame", kTestFrameId);
  form.Set("renderer_id", "1");
  form.Set("fields", base::ListValue().Append(std::move(field)));
  return base::WriteJson(base::ListValue().Append(std::move(form)))
      .value_or("");
}

// The type of a field in a form activity, and the control type that form
// extraction reports for this field.
struct FieldTypeTestParam {
  FieldType field_type;
  std::string_view form_control_type;
};

// Names each test after the control type of its field, e.g. "tel".
std::string FieldTypeTestParamName(
    const testing::TestParamInfo<FieldTypeTestParam>& info) {
  return std::string(info.param.form_control_type);
}

// Returns the minimal FormData content for testing filling.
std::vector<autofill::FormFieldData::FillData>
MinimalFormFieldDataForFilling() {
  autofill::FormFieldData field;
  field.set_value(u"test-username");
  field.set_host_form_id(FormRendererId(1));
  field.set_renderer_id(FieldRendererId(2));
  field.set_is_autofilled_according_to_renderer(true);
  return {autofill::FormFieldData::FillData(std::move(field))};
}

// Returns a form suggestion with a custom `payload` and an optional bound
// `delegate`.
FormSuggestion* FormSuggestionWithPayload(
    std::u16string value,
    autofill::SuggestionType type,
    autofill::Suggestion::Payload payload,
    base::WeakPtr<autofill::AutofillSuggestionDelegate> delegate) {
  FormSuggestionMetadata metadata;
  metadata.suggestion_delegate = delegate;
  if (delegate) {
    const std::optional<base::UnguessableToken> token =
        autofill::DeserializeJavaScriptFrameId(kTestFrameId);
    CHECK(token.has_value());
    metadata.field_id = autofill::FieldGlobalId(
        autofill::LocalFrameToken(*token), autofill::FieldRendererId(2));
  }
  return [FormSuggestion suggestionWithValue:base::SysUTF16ToNSString(value)
                                  minorValue:nil
                          displayDescription:@""
                                        icon:nil
                                        type:type
                                     payload:std::move(payload)
                 fieldByFieldFillingTypeUsed:autofill::FieldType::EMPTY_TYPE
                              requiresReauth:NO
                  acceptanceA11yAnnouncement:nil
                                    metadata:metadata];
}

// Returns a simple form suggestion that only consists of a `value` and a `type`
FormSuggestion* SimpleFormSuggestion(
    std::u16string value,
    autofill::SuggestionType type,
    base::WeakPtr<autofill::AutofillSuggestionDelegate> delegate =
        base::WeakPtr<autofill::AutofillSuggestionDelegate>()) {
  return FormSuggestionWithPayload(value, type, autofill::Suggestion::Payload(),
                                   delegate);
}

}  // namespace

@interface AutofillAgent (Testing)
- (void)updateFieldManagerWithFillingResults:(NSString*)jsonString
                                     inFrame:(web::WebFrame*)frame;
- (void)onSuggestionsReady:(NSArray<FormSuggestion*>*)suggestions;
- (void)queryAutofillForForm:(const autofill::FormData&)form
             fieldIdentifier:(autofill::FieldRendererId)fieldIdentifier
                        type:(autofill::FormActivityParams::ActivityType)type
                  typedValue:(NSString*)typedValue
                       frame:(base::WeakPtr<web::WebFrame>)frame
                    webState:(base::WeakPtr<web::WebState>)webState
           completionHandler:(SuggestionsAvailableCompletion)completion;
@end

// Test fixture for AutofillAgent testing.
class AutofillAgentTest : public web::WebTest {
 public:
  AutofillAgentTest() = default;

  AutofillAgentTest(const AutofillAgentTest&) = delete;
  AutofillAgentTest& operator=(const AutofillAgentTest&) = delete;

  // This *should* be true so that the tests mimic production code behavior, but
  // one legacy test crashes if we pass a non-nil AutofillAgent.
  virtual bool should_set_autofill_driver_ios_bridge() const { return true; }

  void AddWebFrame(std::unique_ptr<web::WebFrame> frame) {
    fake_web_frames_manager_->AddWebFrame(std::move(frame));
  }

  void RemoveWebFrame(const std::string& frame_id) {
    fake_web_frames_manager_->RemoveWebFrame(frame_id);
  }

  void SetUp() override {
    web::WebTest::SetUp();

    OverrideJavaScriptFeatures(
        {autofill::AutofillJavaScriptFeature::GetInstance(),
         autofill::FormHandlersJavaScriptFeature::GetInstance()});

    fake_web_state_.SetBrowserState(GetBrowserState());
    fake_web_state_.SetContentIsHTML(true);

    for (auto content_world : {web::ContentWorld::kIsolatedWorld,
                               web::ContentWorld::kPageContentWorld}) {
      auto frames_manager = std::make_unique<web::FakeWebFramesManager>();
      fake_web_state_.SetWebFramesManager(content_world,
                                          std::move(frames_manager));
    }

    fake_web_frames_manager_ = static_cast<web::FakeWebFramesManager*>(
        fake_web_state_.GetWebFramesManager(
            AutofillJavaScriptFeature::GetInstance()
                ->GetSupportedContentWorld()));

    GURL url("https://example.com");
    fake_web_state_.SetCurrentURL(url);
    auto main_frame = web::FakeWebFrame::Create(kTestFrameId, true, url);
    main_frame->set_browser_state(GetBrowserState());
    fake_main_frame_ = main_frame.get();
    AddWebFrame(std::move(main_frame));

    autofill::PasswordAutofillAgent::CreateForWebState(&fake_web_state_,
                                                       &delegate_mock_);

    prefs_ = autofill::test::PrefServiceForTesting();
    autofill::prefs::SetAutofillProfileEnabled(prefs_.get(), true);
    autofill::prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), true);
    autofill_agent_ =
        [[AutofillAgent alloc] initWithPrefService:prefs_.get()
                                          webState:&fake_web_state_];

    client_ = std::make_unique<autofill::TestAutofillClientIOS>(
        &fake_web_state_,
        should_set_autofill_driver_ios_bridge() ? autofill_agent_ : nil);
  }

  std::unique_ptr<web::FakeWebFrame> CreateMainWebFrame() {
    std::unique_ptr<web::FakeWebFrame> frame =
        web::FakeWebFrame::CreateMainWebFrame();
    frame->set_browser_state(GetBrowserState());
    return frame;
  }

  std::unique_ptr<web::FakeWebFrame> CreateChildWebFrame() {
    std::unique_ptr<web::FakeWebFrame> frame =
        web::FakeWebFrame::CreateChildWebFrame();
    frame->set_browser_state(GetBrowserState());
    return frame;
  }

  web::FakeWebFrame* AddChildWebFrame(
      const GURL& url = GURL("https://pay.example.com"),
      const std::string& frame_id = web::kChildFakeFrameId) {
    auto child_frame =
        web::FakeWebFrame::Create(frame_id, /*is_main_frame=*/false, url);
    child_frame->set_browser_state(GetBrowserState());
    web::FakeWebFrame* raw_frame = child_frame.get();
    AddWebFrame(std::move(child_frame));
    return raw_frame;
  }

  autofill::LocalFrameToken FrameTokenForId(const std::string& frame_id) {
    std::optional<base::UnguessableToken> token =
        autofill::DeserializeJavaScriptFrameId(frame_id);
    CHECK(token.has_value());
    return autofill::LocalFrameToken(*token);
  }

  void ShowPopupWithSuggestion(
      AutofillAgent* agent,
      testing::StrictMock<autofill::MockAutofillSuggestionDelegate>& delegate,
      const autofill::FormGlobalId& form_id,
      const autofill::FieldGlobalId& field_id,
      autofill::SuggestionType type =
          autofill::SuggestionType::kCreditCardEntry,
      autofill::FillingProduct filling_product =
          autofill::FillingProduct::kCreditCard,
      const std::u16string& label = u"card") {
    EXPECT_CALL(delegate, OnSuggestionsShown).Times(1);
    EXPECT_CALL(delegate, GetMainFillingProduct)
        .WillRepeatedly(testing::Return(filling_product));
    std::vector<autofill::Suggestion> suggestions = {
        autofill::Suggestion(label, type)};
    [agent showAutofillPopup:suggestions
          suggestionDelegate:delegate.GetWeakPtr()
                      formId:form_id
                     fieldId:field_id];
  }

  bool SelectSuggestion(AutofillAgent* agent,
                        FormSuggestion* suggestion,
                        NSString* frame_id,
                        FormRendererId form_id = FormRendererId(1),
                        FieldRendererId field_id = FieldRendererId(2)) {
    __block BOOL completion_called = NO;
    [agent didSelectSuggestion:suggestion
                       atIndex:0
                          form:@"form"
                formRendererID:form_id
               fieldIdentifier:@"field"
               fieldRendererID:field_id
                       frameID:frame_id
             completionHandler:^{
               completion_called = YES;
             }];
    return completion_called;
  }

  FormSuggestion* BoundCreditCardSuggestion(
      const FormSuggestionMetadata& metadata) {
    return [FormSuggestion
                suggestionWithValue:@"Visa **** 1111"
                         minorValue:nil
                 displayDescription:@""
                               icon:nil
                               type:autofill::SuggestionType::kCreditCardEntry
                            payload:autofill::Suggestion::Guid("card-guid")
        fieldByFieldFillingTypeUsed:autofill::FieldType::EMPTY_TYPE
                     requiresReauth:NO
         acceptanceA11yAnnouncement:nil
                           metadata:metadata];
  }

  // Calls `checkIfSuggestionsAvailableForForm:` for a user-initiated focus on
  // a field of `kTestFormName` in the main frame, while form extraction in that
  // frame returns `extracted_forms_json`, which must outlive the query.
  // `completion_callback` receives the value the completion is invoked with.
  void CheckIfSuggestionsAvailableWithExtractedForms(
      base::Value* extracted_forms_json,
      base::OnceCallback<void(BOOL)> completion_callback) {
    fake_main_frame_->AddJsResultForFunctionCall(extracted_forms_json,
                                                 kExtractFormsFunction);

    FormSuggestionProviderQuery* form_query =
        [[FormSuggestionProviderQuery alloc]
            initWithFormName:base::SysUTF8ToNSString(kTestFormName)
              formRendererID:FormRendererId(1)
             fieldIdentifier:@"address"
             fieldRendererID:FieldRendererId(2)
                   fieldType:FieldType::kText
                        type:ActivityType::kFocus
                  typedValue:@""
                     frameID:base::SysUTF8ToNSString(kTestFrameId)
                onlyPassword:NO];
    [autofill_agent_
        checkIfSuggestionsAvailableForForm:form_query
                            hasUserGesture:YES
                                  webState:&fake_web_state_
                         completionHandler:base::CallbackToBlock(
                                               std::move(completion_callback))];
  }

  // The prefs_ must outlive the fake_web_state_ and the autofill_agent_,
  // the latter of which can be de-allocated as part of de-allocating the
  // fake_web_state_.
  std::unique_ptr<PrefService> prefs_;
  // The client_ needs to outlive the fake_web_state_, which owns the
  // frames.
  std::unique_ptr<autofill::TestAutofillClientIOS> client_;
  web::FakeWebState fake_web_state_;
  raw_ptr<web::FakeWebFrame> fake_main_frame_ = nullptr;
  raw_ptr<web::FakeWebFramesManager> fake_web_frames_manager_ = nullptr;
  AutofillAgent* autofill_agent_;
  autofill::MockPasswordAutofillAgentDelegate delegate_mock_;
};

// Tests that form's name and fields' identifiers, values, and whether they are
// autofilled are sent to the JS.
TEST_F(AutofillAgentTest,
       OnFormDataFilledTestWithFrameMessagingUsingRendererIDs) {
  std::vector<autofill::FormFieldData::FillData> fill_data;
  autofill::FormFieldData field;
  field.set_form_control_type(autofill::FormControlType::kInputText);
  field.set_label(u"Card number");
  field.set_name(u"number");
  field.set_name_attribute(field.name());
  field.set_id_attribute(u"number");
  field.set_value(u"number_value");
  field.set_is_autofilled_according_to_renderer(true);
  field.set_renderer_id(FieldRendererId(2));
  fill_data.push_back(autofill::FormFieldData::FillData(field));
  field.set_label(u"Name on Card");
  field.set_name(u"name");
  field.set_name_attribute(field.name());
  field.set_id_attribute(u"name");
  field.set_value(u"name_value");
  field.set_is_autofilled_according_to_renderer(true);
  field.set_renderer_id(FieldRendererId(3));
  fill_data.push_back(autofill::FormFieldData::FillData(field));
  field.set_label(u"Expiry Month");
  field.set_name(u"expiry_month");
  field.set_name_attribute(field.name());
  field.set_id_attribute(u"expiry_month");
  field.set_value(u"01");
  field.set_is_autofilled_according_to_renderer(false);
  field.set_renderer_id(FieldRendererId(4));
  fill_data.push_back(autofill::FormFieldData::FillData(field));
  field.set_label(u"Unknown field");
  field.set_name(u"unknown");
  field.set_name_attribute(field.name());
  field.set_id_attribute(u"unknown");
  field.set_value(u"");
  field.set_is_autofilled_according_to_renderer(true);
  field.set_renderer_id(FieldRendererId(5));
  fill_data.push_back(autofill::FormFieldData::FillData(field));

  [autofill_agent_ fillData:fill_data
                    inFrame:fake_web_frames_manager_->GetMainWebFrame()
             withActionType:autofill::mojom::FormActionType::kFill];
  fake_web_state_.WasShown();

  EXPECT_EQ(u"__gCrWeb.callFunctionInGcrWeb('autofill', 'fillForm', "
            u"[{\"fields\":{\"2\":{\"hostFormId\":0,\"isAutofilled\":true,"
            u"\"value\":\"number_value\"},"
            u"\"3\":{\"hostFormId\":0,\"isAutofilled\":true,"
            u"\"value\":\"name_value\"},\"4\":{\"hostFormId\":0,"
            u"\"isAutofilled\":false,"
            u"\"value\":\"01\"},\"5\":{\"hostFormId\":0,\"isAutofilled\":true,"
            u"\"value\":\"\"}}}]);",
            fake_main_frame_->GetLastJavaScriptCall());
}

// Tests that `fillSpecificFormField` in `autofill_agent_` dispatches the
// correct javascript call to the autofill controller.
TEST_F(AutofillAgentTest, FillSpecificFormField) {
  autofill::FormFieldData field;
  field.set_form_control_type(autofill::FormControlType::kInputText);
  field.set_label(u"Card number");
  field.set_name(u"number");
  field.set_name_attribute(field.name());
  field.set_id_attribute(u"number");
  field.set_value(u"number_value");
  field.set_is_autofilled_according_to_renderer(true);
  field.set_renderer_id(FieldRendererId(2));

  [autofill_agent_
      fillSpecificFormField:field.renderer_id()
                  withValue:u"mattwashere"
                 actionType:autofill::mojom::FieldActionType::kReplaceAll
                    inFrame:fake_web_frames_manager_->GetMainWebFrame()];
  fake_web_state_.WasShown();
  EXPECT_EQ(
      u"__gCrWeb.callFunctionInGcrWeb('autofill', 'fillSpecificFormField', "
      u"[{\"renderer_id\":2,\"should_insert_at_cursor\":false,"
      u"\"value\":\"mattwashere\"}]);",
      fake_main_frame_->GetLastJavaScriptCall());
}

// Tests that `scrollFieldIntoView` in `autofill_agent_` dispatches the
// correct javascript call to the autofill controller.
TEST_F(AutofillAgentTest, ScrollFieldIntoView) {
  FieldRendererId field_id(42);

  [autofill_agent_
      scrollFieldIntoView:field_id
                  inFrame:fake_web_frames_manager_->GetMainWebFrame()];

  EXPECT_EQ(u"__gCrWeb.callFunctionInGcrWeb('autofill', 'scrollFieldIntoView', "
            u"[42]);",
            fake_main_frame_->GetLastJavaScriptCall());
}

// Test that the updates are applied when filling specific form field is done
// successfully.
TEST_F(AutofillAgentTest, FillSpecificFormField_UpdateWithResults_WhenSuccess) {
  std::vector<autofill::FormFieldData::FillData> fields =
      MinimalFormFieldDataForFilling();
  const std::u16string& field_value = fields[0].value;
  const FieldRendererId field_id = fields[0].renderer_id;

  // Set the result returned from filling.
  base::Value result(true);
  fake_main_frame_->AddJsResultForFunctionCall(
      &result, "autofill.fillSpecificFormField");

  EXPECT_CALL(delegate_mock_, DidFillField(fake_main_frame_.get(),
                                           std::optional<FormRendererId>(),
                                           field_id, field_value));

  // Declare the page as shown to allow filling.
  fake_web_state_.WasShown();

  // Fill form data.
  [autofill_agent_
      fillSpecificFormField:field_id
                  withValue:field_value
                 actionType:autofill::mojom::FieldActionType::kReplaceAll
                    inFrame:fake_main_frame_];

  // Run queues to yield the filling results.
  web::test::WaitForBackgroundTasks();

  // Check that the field value update was propagated to the FieldDataManager of
  // the web frame.
  FieldDataManager* fieldDataManager =
      autofill::FieldDataManagerFactoryIOS::FromWebFrame(fake_main_frame_);
  EXPECT_TRUE(fieldDataManager->WasAutofilledOnUserTrigger(field_id));
}

// Test that the updates aren't applied when filling specific form field has
// failed.
TEST_F(AutofillAgentTest, FillSpecificFormField_UpdateWithResults_WhenFailure) {
  std::vector<autofill::FormFieldData::FillData> fields =
      MinimalFormFieldDataForFilling();
  const std::u16string& field_value = fields[0].value;
  const FieldRendererId field_id = fields[0].renderer_id;

  // Set the result returned from filling.
  base::Value result(false);
  fake_main_frame_->AddJsResultForFunctionCall(
      &result, "autofill.fillSpecificFormField");

  EXPECT_CALL(delegate_mock_, DidFillField).Times(0);

  // Declare the page as shown to allow filling.
  fake_web_state_.WasShown();

  // Fill form data.
  [autofill_agent_
      fillSpecificFormField:field_id
                  withValue:field_value
                 actionType:autofill::mojom::FieldActionType::kReplaceAll
                    inFrame:fake_main_frame_];

  // Run queues to yield the filling results.
  web::test::WaitForBackgroundTasks();

  // Check that the field value update was not propagated to the
  // FieldDataManager.
  FieldDataManager* fieldDataManager =
      autofill::FieldDataManagerFactoryIOS::FromWebFrame(fake_main_frame_);
  EXPECT_FALSE(fieldDataManager->WasAutofilledOnUserTrigger(field_id));
}

// Tests that `ApplyFieldAction` in `AutofillDriverIOS` dispatches the
// correct javascript call to the autofill controller.
TEST_F(AutofillAgentTest, DriverFillSpecificFormField) {
  autofill::FormFieldData field;
  field.set_form_control_type(autofill::FormControlType::kInputText);
  field.set_label(u"Card number");
  field.set_name(u"number");
  field.set_name_attribute(field.name());
  field.set_id_attribute(u"number");
  field.set_value(u"number_value");
  field.set_is_autofilled_according_to_renderer(true);
  field.set_renderer_id(FieldRendererId(2));

  AutofillDriverIOS* main_frame_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(
          &fake_web_state_, fake_web_frames_manager_->GetMainWebFrame());
  field.set_host_frame(main_frame_driver->GetFrameToken());

  autofill::FormData form;
  form.set_host_frame(main_frame_driver->GetFrameToken());
  form.set_renderer_id(autofill::FormRendererId(1));
  field.set_host_form_id(form.renderer_id());
  form.set_fields({field});
  main_frame_driver->FormsSeen({form}, {});

  main_frame_driver->ApplyFieldAction(
      autofill::mojom::FieldActionType::kReplaceAll,
      autofill::mojom::ActionPersistence::kFill, field.global_id(),
      u"mattwashere", autofill::IsSensitiveValue(false));

  fake_web_state_.WasShown();
  EXPECT_EQ(
      u"__gCrWeb.callFunctionInGcrWeb('autofill', 'fillSpecificFormField', "
      u"[{\"renderer_id\":2,\"should_insert_at_cursor\":false,"
      u"\"value\":\"mattwashere\"}]);",
      fake_main_frame_->GetLastJavaScriptCall());
}

// Tests that `ApplyFieldAction` with `ActionPersistence::kPreview`in
// `AutofillDriverIOS` does not dispatch a JS call.
TEST_F(AutofillAgentTest, DriverPreviewSpecificFormField) {
  autofill::FormFieldData field;
  field.set_form_control_type(autofill::FormControlType::kInputText);
  field.set_label(u"Card number");
  field.set_name(u"number");
  field.set_name_attribute(field.name());
  field.set_id_attribute(u"number");
  field.set_value(u"number_value");
  field.set_is_autofilled_according_to_renderer(true);
  field.set_renderer_id(FieldRendererId(2));

  AutofillDriverIOS* main_frame_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(
          &fake_web_state_, fake_web_frames_manager_->GetMainWebFrame());
  field.set_host_frame(main_frame_driver->GetFrameToken());

  autofill::FormData form;
  form.set_host_frame(main_frame_driver->GetFrameToken());
  form.set_renderer_id(autofill::FormRendererId(1));
  field.set_host_form_id(form.renderer_id());
  form.set_fields({field});
  main_frame_driver->FormsSeen({form}, {});

  // Preview is not currently supported; no JS should be run.
  main_frame_driver->ApplyFieldAction(
      autofill::mojom::FieldActionType::kReplaceAll,
      autofill::mojom::ActionPersistence::kPreview, field.global_id(),
      u"mattwashere", autofill::IsSensitiveValue(false));

  fake_web_state_.WasShown();
  EXPECT_EQ(u"", fake_main_frame_->GetLastJavaScriptCall());
}

// Tests that when a non user initiated form activity is registered the
// completion callback passed to the call to check if suggestions are available
// is invoked with no suggestions.
TEST_F(AutofillAgentTest,
       CheckIfSuggestionsAvailable_NonUserInitiatedActivity) {
  __block BOOL completion_handler_success = NO;
  __block BOOL completion_handler_called = NO;

  FormSuggestionProviderQuery* form_query = [[FormSuggestionProviderQuery alloc]
      initWithFormName:@"form"
        formRendererID:FormRendererId(1)
       fieldIdentifier:@"address"
       fieldRendererID:FieldRendererId(2)
             fieldType:FieldType::kText
                  type:ActivityType::kFocus
            typedValue:@""
               frameID:base::SysUTF8ToNSString(kTestFrameId)
          onlyPassword:NO];
  [autofill_agent_ checkIfSuggestionsAvailableForForm:form_query
                                       hasUserGesture:NO
                                             webState:&fake_web_state_
                                    completionHandler:^(BOOL success) {
                                      completion_handler_success = success;
                                      completion_handler_called = YES;
                                    }];
  fake_web_state_.WasShown();

  // Wait until the expected handler is called.
  ASSERT_TRUE(
      WaitUntilConditionOrTimeout(TestTimeouts::action_timeout(), ^bool() {
        return completion_handler_called;
      }));
  EXPECT_FALSE(completion_handler_success);
}

// Tests that checkIfSuggestionsAvailableForForm synchronously returns NO when
// fieldType is kContentEditable and feature flag is enabled.
TEST_F(AutofillAgentTest, CheckIfSuggestionsAvailable_ContentEditableEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(kAutofillSupportContentEditableIos);

  __block BOOL completion_handler_success = NO;
  __block BOOL completion_handler_called = NO;

  FormSuggestionProviderQuery* form_query = [[FormSuggestionProviderQuery alloc]
      initWithFormName:@"form"
        formRendererID:FormRendererId(1)
       fieldIdentifier:@"address"
       fieldRendererID:FieldRendererId(2)
             fieldType:FieldType::kContentEditable
                  type:ActivityType::kFocus
            typedValue:@""
               frameID:base::SysUTF8ToNSString(kTestFrameId)
          onlyPassword:NO];
  [autofill_agent_ checkIfSuggestionsAvailableForForm:form_query
                                       hasUserGesture:YES
                                             webState:&fake_web_state_
                                    completionHandler:^(BOOL success) {
                                      completion_handler_success = success;
                                      completion_handler_called = YES;
                                    }];

  EXPECT_TRUE(completion_handler_called);
  EXPECT_FALSE(completion_handler_success);
}

// Tests that checkIfSuggestionsAvailableForForm falls through when fieldType
// is kContentEditable and feature flag is disabled.
TEST_F(AutofillAgentTest, CheckIfSuggestionsAvailable_ContentEditableDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(kAutofillSupportContentEditableIos);

  __block BOOL completion_handler_called = NO;

  FormSuggestionProviderQuery* form_query = [[FormSuggestionProviderQuery alloc]
      initWithFormName:@"form"
        formRendererID:FormRendererId(1)
       fieldIdentifier:@"address"
       fieldRendererID:FieldRendererId(2)
             fieldType:FieldType::kContentEditable
                  type:ActivityType::kFocus
            typedValue:@""
               frameID:base::SysUTF8ToNSString(kTestFrameId)
          onlyPassword:NO];
  [autofill_agent_ checkIfSuggestionsAvailableForForm:form_query
                                       hasUserGesture:YES
                                             webState:&fake_web_state_
                                    completionHandler:^(BOOL success) {
                                      completion_handler_called = YES;
                                    }];

  // Because feature is disabled, it does NOT return synchronously at step 2.
  // Instead, it falls through to frame lookup and async form fetching.
  EXPECT_FALSE(completion_handler_called);

  web::test::WaitForBackgroundTasks();
}

// Tests that `checkIfSuggestionsAvailableForForm:` invokes its completion with
// `NO` when no form named like the queried one is extracted, so that callers
// querying suggestion availability don't stall.
TEST_F(AutofillAgentTest, CheckIfSuggestionsAvailable_NoFormExtracted) {
  base::Value extracted_forms(ExtractedFormsJson(/*form_count=*/0));
  base::test::TestFuture<BOOL> future;

  CheckIfSuggestionsAvailableWithExtractedForms(&extracted_forms,
                                                future.GetCallback());

  ASSERT_TRUE(future.Wait()) << "The completion was never invoked.";
  EXPECT_FALSE(future.Get());
}

// Tests that `checkIfSuggestionsAvailableForForm:` invokes its completion with
// `NO` when several forms share the queried form name, so that callers querying
// suggestion availability don't stall.
TEST_F(AutofillAgentTest, CheckIfSuggestionsAvailable_MultipleFormsExtracted) {
  constexpr size_t kAmbiguousFormCount = 2;
  base::Value extracted_forms(ExtractedFormsJson(kAmbiguousFormCount));

  // Precondition: the payload yields several valid forms named like the
  // queried one, rather than being discarded as invalid.
  const GURL frame_url = fake_web_state_.GetLastCommittedURL();
  const url::Origin frame_origin = fake_main_frame_->GetSecurityOrigin();
  const std::u16string form_name =
      base::UTF8ToUTF16(std::string_view(kTestFormName));
  scoped_refptr<FieldDataManager> field_data_manager =
      base::MakeRefCounted<FieldDataManager>();
  std::optional<std::vector<autofill::FormData>> parsed_forms =
      autofill::ExtractFormsData(
          base::SysUTF8ToNSString(extracted_forms.GetString()), form_name,
          frame_url, frame_origin, frame_url, *field_data_manager,
          kTestFrameId);
  ASSERT_TRUE(parsed_forms);
  ASSERT_EQ(kAmbiguousFormCount, parsed_forms->size());

  base::test::TestFuture<BOOL> future;
  CheckIfSuggestionsAvailableWithExtractedForms(&extracted_forms,
                                                future.GetCallback());

  ASSERT_TRUE(future.Wait()) << "The completion was never invoked.";
  EXPECT_FALSE(future.Get());
}

// Tests that `checkIfSuggestionsAvailableForForm:` invokes its completion with
// `NO` when form extraction fails, so that callers querying suggestion
// availability don't stall.
TEST_F(AutofillAgentTest, CheckIfSuggestionsAvailable_FormExtractionFailed) {
  base::Value extracted_forms(kInvalidExtractedFormsJson);
  base::test::TestFuture<BOOL> future;

  CheckIfSuggestionsAvailableWithExtractedForms(&extracted_forms,
                                                future.GetCallback());

  ASSERT_TRUE(future.Wait()) << "The completion was never invoked.";
  EXPECT_FALSE(future.Get());
}

// Tests that an in-flight suggestions query is preserved and fulfilled when a
// subsequent query completes with `NO` through the fallback branch.
TEST_F(AutofillAgentTest,
       CheckIfSuggestionsAvailable_PriorInFlightQueryPreserved) {
  autofill::FormFieldData field;
  field.set_form_control_type(autofill::FormControlType::kInputText);
  field.set_name(u"address");
  field.set_renderer_id(FieldRendererId(2));
  field.set_is_focusable(true);

  web::WebFrame* main_frame = fake_web_frames_manager_->GetMainWebFrame();
  ASSERT_NE(nullptr, main_frame);
  AutofillDriverIOS* main_frame_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, main_frame);
  ASSERT_NE(nullptr, main_frame_driver);
  field.set_host_frame(main_frame_driver->GetFrameToken());

  autofill::FormData form;
  form.set_host_frame(main_frame_driver->GetFrameToken());
  form.set_renderer_id(autofill::FormRendererId(1));
  field.set_host_form_id(form.renderer_id());
  form.set_fields({field});
  main_frame_driver->FormsSeen({form}, {});

  __block BOOL first_completion_called = NO;
  __block BOOL first_completion_success = NO;

  // Issue first query via `queryAutofillForForm:`, which puts it in flight.
  [autofill_agent_
      queryAutofillForForm:form
           fieldIdentifier:field.renderer_id()
                      type:autofill::FormActivityParams::ActivityType::kFocus
                typedValue:@""
                     frame:fake_web_frames_manager_->GetMainWebFrame()
                               ->AsWeakPtr()
                  webState:fake_web_state_.GetWeakPtr()
         completionHandler:^(BOOL success) {
           first_completion_called = YES;
           first_completion_success = success;
         }];

  EXPECT_FALSE(first_completion_called);

  // Issue a second query that fails form extraction, invoking its completion
  // with `NO`.
  base::Value extracted_forms(ExtractedFormsJson(/*form_count=*/0));
  base::test::TestFuture<BOOL> second_future;
  CheckIfSuggestionsAvailableWithExtractedForms(&extracted_forms,
                                                second_future.GetCallback());

  ASSERT_TRUE(second_future.Wait()) << "The completion was never invoked.";
  EXPECT_FALSE(second_future.Get());

  // The first query must NOT have been cancelled by the second failed query.
  EXPECT_FALSE(first_completion_called);

  // When suggestions arrive, the first completion handler is fulfilled.
  [autofill_agent_ onSuggestionsReady:@[
    SimpleFormSuggestion(u"", autofill::SuggestionType::kAutocompleteEntry)
  ]];

  EXPECT_TRUE(first_completion_called);
  EXPECT_TRUE(first_completion_success);
}

// Tests that issuing a second suggestion query while one is already in-flight
// cleanly invokes the first completion handler with NO, and the second
// completion handler is fulfilled when suggestions are ready.
TEST_F(AutofillAgentTest, QueryAutofill_ConcurrentQueries) {
  autofill::FormFieldData field;
  field.set_form_control_type(autofill::FormControlType::kInputText);
  field.set_name(u"address");
  field.set_renderer_id(FieldRendererId(2));
  field.set_is_focusable(true);

  web::WebFrame* main_frame = fake_web_frames_manager_->GetMainWebFrame();
  ASSERT_NE(nullptr, main_frame);
  AutofillDriverIOS* main_frame_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, main_frame);
  ASSERT_NE(nullptr, main_frame_driver);
  field.set_host_frame(main_frame_driver->GetFrameToken());

  autofill::FormData form;
  form.set_host_frame(main_frame_driver->GetFrameToken());
  form.set_renderer_id(autofill::FormRendererId(1));
  field.set_host_form_id(form.renderer_id());
  form.set_fields({field});
  main_frame_driver->FormsSeen({form}, {});

  __block BOOL first_completion_called = NO;
  __block BOOL first_completion_success = YES;
  __block BOOL second_completion_called = NO;
  __block BOOL second_completion_success = NO;

  // Issue first query.
  [autofill_agent_
      queryAutofillForForm:form
           fieldIdentifier:field.renderer_id()
                      type:autofill::FormActivityParams::ActivityType::kFocus
                typedValue:@""
                     frame:fake_web_frames_manager_->GetMainWebFrame()
                               ->AsWeakPtr()
                  webState:fake_web_state_.GetWeakPtr()
         completionHandler:^(BOOL success) {
           first_completion_called = YES;
           first_completion_success = success;
         }];

  // First completion handler should not be called yet.
  EXPECT_FALSE(first_completion_called);

  // Issue second query while the first is in-flight.
  [autofill_agent_
      queryAutofillForForm:form
           fieldIdentifier:field.renderer_id()
                      type:autofill::FormActivityParams::ActivityType::kFocus
                typedValue:@""
                     frame:fake_web_frames_manager_->GetMainWebFrame()
                               ->AsWeakPtr()
                  webState:fake_web_state_.GetWeakPtr()
         completionHandler:^(BOOL success) {
           second_completion_called = YES;
           second_completion_success = success;
         }];

  // Issuing the second query must have cleanly invoked the first completion
  // handler with NO.
  EXPECT_TRUE(first_completion_called);
  EXPECT_FALSE(first_completion_success);
  EXPECT_FALSE(second_completion_called);

  // When suggestions arrive, the second completion handler is invoked with YES.
  [autofill_agent_ onSuggestionsReady:@[
    SimpleFormSuggestion(u"", autofill::SuggestionType::kAutocompleteEntry)
  ]];

  EXPECT_TRUE(second_completion_called);
  EXPECT_TRUE(second_completion_success);
}

// Tests that `queryAutofillForForm:` maps `ActivityType` and field control type
// to the corresponding `AutofillSuggestionTriggerSource`.
TEST_F(AutofillAgentTest, QueryAutofill_TriggerSource) {
  autofill::TestAutofillManagerInjectorIOS<
      testing::NiceMock<MockAutofillManager>>
      injector(&fake_web_state_);

  web::WebFrame* main_frame = fake_web_frames_manager_->GetMainWebFrame();
  ASSERT_NE(nullptr, main_frame);
  AutofillDriverIOS* main_frame_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, main_frame);
  ASSERT_NE(nullptr, main_frame_driver);

  autofill::FormFieldData text_field;
  text_field.set_form_control_type(autofill::FormControlType::kInputText);
  text_field.set_name(u"address");
  text_field.set_renderer_id(FieldRendererId(2));
  text_field.set_is_focusable(true);
  text_field.set_host_frame(main_frame_driver->GetFrameToken());
  text_field.set_host_form_id(FormRendererId(1));

  autofill::FormFieldData content_editable_field;
  content_editable_field.set_form_control_type(
      autofill::FormControlType::kContentEditable);
  content_editable_field.set_name(u"notes");
  content_editable_field.set_renderer_id(FieldRendererId(3));
  content_editable_field.set_is_focusable(true);
  content_editable_field.set_host_frame(main_frame_driver->GetFrameToken());
  content_editable_field.set_host_form_id(FormRendererId(1));

  autofill::FormData form;
  form.set_host_frame(main_frame_driver->GetFrameToken());
  form.set_renderer_id(FormRendererId(1));
  form.set_fields({text_field, content_editable_field});
  main_frame_driver->FormsSeen({form}, {});

  MockAutofillManager* mock_manager = injector.GetForMainFrame();
  ASSERT_NE(nullptr, mock_manager);

  struct TriggerCase {
    FieldRendererId field_id;
    ActivityType activity_type;
    AutofillSuggestionTriggerSource expected_source;
  };
  const TriggerCase kCases[] = {
      {text_field.renderer_id(), ActivityType::kFocus,
       AutofillSuggestionTriggerSource::kFormControlElementClicked},
      {content_editable_field.renderer_id(), ActivityType::kFocus,
       AutofillSuggestionTriggerSource::kContentEditableClicked},
      {text_field.renderer_id(), ActivityType::kInput,
       AutofillSuggestionTriggerSource::kTextFieldValueChanged},
      {text_field.renderer_id(), ActivityType::kKeyUp,
       AutofillSuggestionTriggerSource::kTextFieldValueChanged},
      {text_field.renderer_id(), ActivityType::kChange,
       AutofillSuggestionTriggerSource::kTextFieldValueChanged},
      {text_field.renderer_id(), ActivityType::kBlur,
       AutofillSuggestionTriggerSource::kiOS},
      {text_field.renderer_id(), ActivityType::kFormChanged,
       AutofillSuggestionTriggerSource::kiOS},
      {text_field.renderer_id(), ActivityType::kUnknown,
       AutofillSuggestionTriggerSource::kiOS},
  };

  for (const TriggerCase& test_case : kCases) {
    autofill::FieldGlobalId expected_field_id{
        main_frame_driver->GetFrameToken(), test_case.field_id};
    EXPECT_CALL(*mock_manager,
                OnAskForValuesToFill(testing::_, expected_field_id, testing::_,
                                     test_case.expected_source, testing::_,
                                     testing::_));
    [autofill_agent_ queryAutofillForForm:form
                          fieldIdentifier:test_case.field_id
                                     type:test_case.activity_type
                               typedValue:@""
                                    frame:main_frame->AsWeakPtr()
                                 webState:fake_web_state_.GetWeakPtr()
                        completionHandler:^(BOOL){
                        }];
    testing::Mock::VerifyAndClearExpectations(mock_manager);
  }
}

// Tests end-to-end that `checkIfSuggestionsAvailableForForm:` forwards the
// mapped `AutofillSuggestionTriggerSource` to `BrowserAutofillManager`.
TEST_F(AutofillAgentTest, CheckIfSuggestionsAvailable_ForwardsTriggerSource) {
  autofill::TestAutofillManagerInjectorIOS<
      testing::NiceMock<MockAutofillManager>>
      injector(&fake_web_state_);
  MockAutofillManager* mock_manager = injector.GetForMainFrame();
  ASSERT_NE(nullptr, mock_manager);

  // An input activity extracts the form and queries BAM with
  // `kTextFieldValueChanged`.
  base::DictValue field_dict;
  field_dict.Set("name", "address");
  field_dict.Set("renderer_id", "2");
  field_dict.Set("form_control_type", "text");
  field_dict.Set("is_focusable", true);
  base::ListValue fields_list;
  fields_list.Append(std::move(field_dict));
  base::DictValue form_dict;
  form_dict.Set("name", kTestFormName);
  form_dict.Set("origin", kTestFrameOrigin);
  form_dict.Set("host_frame", kTestFrameId);
  form_dict.Set("renderer_id", "1");
  form_dict.Set("fields", std::move(fields_list));
  base::ListValue forms_list;
  forms_list.Append(std::move(form_dict));
  base::Value extracted_forms(base::WriteJson(forms_list).value_or(""));
  fake_main_frame_->AddJsResultForFunctionCall(&extracted_forms,
                                               kExtractFormsFunction);

  base::test::TestFuture<AutofillSuggestionTriggerSource> trigger_source_future;
  EXPECT_CALL(*mock_manager, OnAskForValuesToFill)
      .WillOnce([&](const autofill::FormData&, const autofill::FieldGlobalId&,
                    const gfx::Rect&,
                    AutofillSuggestionTriggerSource trigger_source,
                    std::optional<autofill::PasswordSuggestionRequest>,
                    autofill::AutofillManager::RendererEventPassKey) {
        trigger_source_future.SetValue(trigger_source);
      });

  FormSuggestionProviderQuery* input_query =
      [[FormSuggestionProviderQuery alloc]
          initWithFormName:base::SysUTF8ToNSString(kTestFormName)
            formRendererID:FormRendererId(1)
           fieldIdentifier:@"address"
           fieldRendererID:FieldRendererId(2)
                 fieldType:FieldType::kText
                      type:ActivityType::kInput
                typedValue:@"123"
                   frameID:base::SysUTF8ToNSString(kTestFrameId)
              onlyPassword:NO];
  [autofill_agent_ checkIfSuggestionsAvailableForForm:input_query
                                       hasUserGesture:YES
                                             webState:&fake_web_state_
                                    completionHandler:^(BOOL){
                                    }];

  ASSERT_TRUE(trigger_source_future.Wait());
  EXPECT_EQ(AutofillSuggestionTriggerSource::kTextFieldValueChanged,
            trigger_source_future.Get());
}

// Tests that virtual cards are being served as suggestions with the
// wanted string values of (main_text, ' ', minor_text) where the main_text
// is the 'Virtual card' string and the minor_text is the card name + last 4 or
// the card holder's name
TEST_F(AutofillAgentTest, showAutofillPopup_ShowVirtualCards) {
  __block NSUInteger suggestion_array_size = 0;
  __block FormSuggestion* virtual_card_suggestion = nil;
  __block FormSuggestion* credit_card_suggestion = nil;
  UIImage* visa_icon =
      ui::ResourceBundle::GetSharedInstance()
          .GetNativeImageNamed(autofill::CreditCard::IconResourceId("visaCC"))
          .ToUIImage();
  NSString* expiration_date_display_description = base::SysUTF8ToNSString(
      autofill::test::NextMonth() + "/" + autofill::test::NextYear().substr(2));
  // Mock different popup types.
  testing::NiceMock<autofill::MockAutofillSuggestionDelegate> mock_delegate;
  EXPECT_CALL(mock_delegate, GetMainFillingProduct)
      .WillOnce(testing::Return(FillingProduct::kCreditCard))
      .WillOnce(testing::Return(FillingProduct::kCreditCard));

  const std::string expiration_date_label = base::StrCat(
      {autofill::test::NextMonth(), "/", autofill::test::NextYear().substr(2)});

  // Initialize suggestion.
  std::vector<std::u16string> minor_texts = {u"Quicksilver ••1111"};
  std::vector<autofill::Suggestion> autofillSuggestions = {
      autofill::Suggestion(u"Virtual card", minor_texts,
                           base::UTF8ToUTF16(expiration_date_label),
                           autofill::Suggestion::Icon::kCardVisa,
                           autofill::SuggestionType::kVirtualCreditCardEntry),
      autofill::Suggestion(u"Quicksilver ••1111",
                           base::UTF8ToUTF16(expiration_date_label),
                           autofill::Suggestion::Icon::kCardVisa,
                           autofill::SuggestionType::kCreditCardEntry),
  };

  // Completion handler to retrieve suggestions.
  auto completionHandler = ^(NSArray<FormSuggestion*>* suggestions,
                             id<FormSuggestionProvider> delegate) {
    suggestion_array_size = suggestions.count;
    virtual_card_suggestion = [FormSuggestion
                suggestionWithValue:[suggestions[0].value copy]
                         minorValue:[suggestions[0].minorValue copy]
                 displayDescription:[suggestions[0].displayDescription copy]
                               icon:[suggestions[0].icon copy]
                               type:suggestions[0].type
                            payload:suggestions[0].payload
        fieldByFieldFillingTypeUsed:autofill::EMPTY_TYPE
                     requiresReauth:suggestions[0].requiresReauth
         acceptanceA11yAnnouncement:[suggestions[0]
                                            .acceptanceA11yAnnouncement copy]];
    credit_card_suggestion = [FormSuggestion
                suggestionWithValue:[suggestions[1].value copy]
                         minorValue:[suggestions[1].minorValue copy]
                 displayDescription:[suggestions[1].displayDescription copy]
                               icon:[suggestions[1].icon copy]
                               type:suggestions[1].type
                            payload:suggestions[1].payload
        fieldByFieldFillingTypeUsed:autofill::EMPTY_TYPE
                     requiresReauth:suggestions[1].requiresReauth
         acceptanceA11yAnnouncement:[suggestions[1]
                                            .acceptanceA11yAnnouncement copy]];
  };

  // Make credit card suggestion.
  [autofill_agent_ showAutofillPopup:autofillSuggestions
                  suggestionDelegate:mock_delegate.GetWeakPtr()
                              formId:{}
                             fieldId:{}];
  [autofill_agent_ retrieveSuggestionsForForm:nil
                                     webState:&fake_web_state_
                            completionHandler:completionHandler];

  // Confirm both suggestions present
  ASSERT_EQ(2U, suggestion_array_size);

  // Confirm virtual card suggestion properties
  EXPECT_NSEQ(@"Virtual card", virtual_card_suggestion.value);
  EXPECT_NSEQ(@"Quicksilver ••1111", virtual_card_suggestion.minorValue);
  EXPECT_NSEQ(expiration_date_display_description,
              virtual_card_suggestion.displayDescription);
  EXPECT_TRUE(gfx::test::PlatformImagesEqual(
      ui::OwnedUIImage(virtual_card_suggestion.icon),
      ui::OwnedUIImage(visa_icon)));
  EXPECT_EQ(autofill::SuggestionType::kVirtualCreditCardEntry,
            virtual_card_suggestion.type);
  EXPECT_EQ(autofill::Suggestion::Payload(), virtual_card_suggestion.payload);
  EXPECT_EQ(false, virtual_card_suggestion.requiresReauth);
  EXPECT_NSEQ(nil, virtual_card_suggestion.acceptanceA11yAnnouncement);

  // Confirm credit card suggestion properties
  EXPECT_NSEQ(@"Quicksilver ••1111", credit_card_suggestion.value);
  EXPECT_NSEQ(nil, credit_card_suggestion.minorValue);
  EXPECT_NSEQ(expiration_date_display_description,
              credit_card_suggestion.displayDescription);
  EXPECT_TRUE(gfx::test::PlatformImagesEqual(
      ui::OwnedUIImage(credit_card_suggestion.icon),
      ui::OwnedUIImage(visa_icon)));
  EXPECT_EQ(autofill::SuggestionType::kCreditCardEntry,
            credit_card_suggestion.type);
  EXPECT_EQ(autofill::Suggestion::Payload(), credit_card_suggestion.payload);
  EXPECT_EQ(false, credit_card_suggestion.requiresReauth);
  EXPECT_NSEQ(nil, credit_card_suggestion.acceptanceA11yAnnouncement);
}

// Tests that an empty network icon in a credit card suggestion will not cause
// any problems. Regression test for crbug.com/1446933
TEST_F(AutofillAgentTest, showAutofillPopup_EmptyIconInCreditCardSuggestion) {
  // Deliberately initialize this as non-nil, as we are expecting it to be set
  // to nil by the test.
  __block UIImage* completion_handler_icon =
      gfx::test::CreatePlatformImage().Get();
  ASSERT_NE(nil, completion_handler_icon);

  testing::NiceMock<autofill::MockAutofillSuggestionDelegate> mock_delegate;
  EXPECT_CALL(mock_delegate, GetMainFillingProduct)
      .WillRepeatedly(testing::Return(FillingProduct::kCreditCard));

  std::vector<autofill::Suggestion> autofillSuggestions = {
      autofill::Suggestion(u"", u"", autofill::Suggestion::Icon::kNoIcon,
                           autofill::SuggestionType::kCreditCardEntry)};

  // Completion handler to retrieve suggestions.
  auto completionHandler = ^(NSArray<FormSuggestion*>* suggestions,
                             id<FormSuggestionProvider> delegate) {
    completion_handler_icon = [suggestions[0].icon copy];
  };

  // Make credit card suggestion.
  [autofill_agent_ showAutofillPopup:autofillSuggestions
                  suggestionDelegate:mock_delegate.GetWeakPtr()
                              formId:{}
                             fieldId:{}];
  [autofill_agent_ retrieveSuggestionsForForm:nil
                                     webState:&fake_web_state_
                            completionHandler:completionHandler];
  EXPECT_EQ(nil, completion_handler_icon);
}

// Tests that for credit cards, a custom icon is preferred over the default
// icon.
TEST_F(AutofillAgentTest,
       showAutofillPopup_PreferCustomIconForCreditCardSuggestions) {
  autofill::Suggestion::Icon suggestion_network_icon =
      autofill::Suggestion::Icon::kCardVisa;
  UIImage* network_icon_image =
      ui::ResourceBundle::GetSharedInstance()
          .GetNativeImageNamed(
              autofill::CreditCard::IconResourceId(suggestion_network_icon))
          .ToUIImage();
  gfx::Image custom_icon = gfx::test::CreateImage(5, 5);

  testing::NiceMock<autofill::MockAutofillSuggestionDelegate> mock_delegate;
  EXPECT_CALL(mock_delegate, GetMainFillingProduct)
      .WillRepeatedly(testing::Return(FillingProduct::kCreditCard));

  // Completion handler to retrieve suggestions.
  __block UIImage* completion_handler_icon = nil;
  auto completionHandler = ^(NSArray<FormSuggestion*>* suggestions,
                             id<FormSuggestionProvider> delegate) {
    completion_handler_icon = [suggestions[0].icon copy];
  };

  // Initialize suggestion, initially without a custom icon.
  std::vector<autofill::Suggestion> autofillSuggestions = {
      autofill::Suggestion(u"", u"", suggestion_network_icon,
                           autofill::SuggestionType::kCreditCardEntry)};
  ASSERT_TRUE(
      std::holds_alternative<gfx::Image>(autofillSuggestions[0].custom_icon));
  ASSERT_TRUE(
      std::get<gfx::Image>(autofillSuggestions[0].custom_icon).IsEmpty());

  // When the custom icon is not present, the default icon should be used.
  [autofill_agent_ showAutofillPopup:autofillSuggestions
                  suggestionDelegate:mock_delegate.GetWeakPtr()
                              formId:{}
                             fieldId:{}];
  [autofill_agent_ retrieveSuggestionsForForm:nil
                                     webState:&fake_web_state_
                            completionHandler:completionHandler];
  EXPECT_TRUE(
      gfx::test::PlatformImagesEqual(ui::OwnedUIImage(completion_handler_icon),
                                     ui::OwnedUIImage(network_icon_image)));

  // Now set a custom icon, which should override the default.
  autofillSuggestions[0].custom_icon = custom_icon;
  [autofill_agent_ showAutofillPopup:autofillSuggestions
                  suggestionDelegate:mock_delegate.GetWeakPtr()
                              formId:{}
                             fieldId:{}];
  [autofill_agent_ retrieveSuggestionsForForm:nil
                                     webState:&fake_web_state_
                            completionHandler:completionHandler];
  EXPECT_TRUE(gfx::test::PlatformImagesEqual(
      ui::OwnedUIImage(completion_handler_icon),
      ui::OwnedUIImage(custom_icon.ToUIImage())));
}

// Tests that, when Autofill suggestions are made available to AutofillAgent,
// the Undo suggestion is moved to the start of the list and the order of other
// suggestions remains unchanged.
TEST_F(AutofillAgentTest, onSuggestionsReady_Undo) {
  __block NSArray<FormSuggestion*>* completion_handler_suggestions = nil;
  __block BOOL completion_handler_called = NO;

  // Make the suggestions available to AutofillAgent.
  std::vector<autofill::Suggestion> autofillSuggestions;
  autofillSuggestions.push_back(
      autofill::Suggestion(u"", u"", autofill::Suggestion::Icon::kNoIcon,
                           autofill::SuggestionType::kAddressEntry));
  autofillSuggestions.push_back(
      autofill::Suggestion(u"", u"", autofill::Suggestion::Icon::kNoIcon,
                           autofill::SuggestionType::kAddressEntry));
  autofillSuggestions.push_back(autofill::Suggestion(
      u"", u"", autofill::Suggestion::Icon::kUndo, SuggestionType::kUndo));
  [autofill_agent_
       showAutofillPopup:autofillSuggestions
      suggestionDelegate:base::WeakPtr<autofill::AutofillSuggestionDelegate>()
                  formId:{}
                 fieldId:{}];

  // Retrieves the suggestions.
  auto completionHandler = ^(NSArray<FormSuggestion*>* suggestions,
                             id<FormSuggestionProvider> delegate) {
    completion_handler_suggestions = [suggestions copy];
    completion_handler_called = YES;
  };
  FormSuggestionProviderQuery* form_query = [[FormSuggestionProviderQuery alloc]
      initWithFormName:@"form"
        formRendererID:FormRendererId(1)
       fieldIdentifier:@"address"
       fieldRendererID:FieldRendererId(2)
             fieldType:FieldType::kText
                  type:ActivityType::kFocus
            typedValue:@""
               frameID:base::SysUTF8ToNSString(kTestFrameId)
          onlyPassword:NO];
  [autofill_agent_ retrieveSuggestionsForForm:form_query
                                     webState:&fake_web_state_
                            completionHandler:completionHandler];
  fake_web_state_.WasShown();

  // Wait until the expected handler is called.
  ASSERT_TRUE(
      WaitUntilConditionOrTimeout(TestTimeouts::action_timeout(), ^bool() {
        return completion_handler_called;
      }));

  // Undo should appear as the first suggestion. Otherwise, the order of
  // suggestions should not change.
  EXPECT_EQ(3U, completion_handler_suggestions.count);
  EXPECT_EQ(SuggestionType::kUndo, completion_handler_suggestions[0].type);
  EXPECT_EQ(autofill::SuggestionType::kAddressEntry,
            completion_handler_suggestions[1].type);
  EXPECT_EQ(autofill::SuggestionType::kAddressEntry,
            completion_handler_suggestions[2].type);
}

// Tests that when Autofill suggestions are made available to AutofillAgent
// GPay icon remains as the first suggestion.
TEST_F(AutofillAgentTest, onSuggestionsReady_UndoWithGPay) {
  __block NSArray<FormSuggestion*>* completion_handler_suggestions = nil;
  __block BOOL completion_handler_called = NO;

  // Make the suggestions available to AutofillAgent.
  std::vector<autofill::Suggestion> autofillSuggestions;
  autofillSuggestions.push_back(
      autofill::Suggestion(u"", u"", autofill::Suggestion::Icon::kNoIcon,
                           autofill::SuggestionType::kCreditCardEntry));
  autofillSuggestions.push_back(
      autofill::Suggestion(u"", u"", autofill::Suggestion::Icon::kNoIcon,
                           autofill::SuggestionType::kCreditCardEntry));
  autofillSuggestions.push_back(autofill::Suggestion(
      u"", u"", autofill::Suggestion::Icon::kUndo, SuggestionType::kUndo));
  [autofill_agent_
       showAutofillPopup:autofillSuggestions
      suggestionDelegate:base::WeakPtr<autofill::AutofillSuggestionDelegate>()
                  formId:{}
                 fieldId:{}];

  // Retrieves the suggestions.
  auto completionHandler = ^(NSArray<FormSuggestion*>* suggestions,
                             id<FormSuggestionProvider> delegate) {
    completion_handler_suggestions = [suggestions copy];
    completion_handler_called = YES;
  };
  FormSuggestionProviderQuery* form_query = [[FormSuggestionProviderQuery alloc]
      initWithFormName:@"form"
        formRendererID:FormRendererId(1)
       fieldIdentifier:@"address"
       fieldRendererID:FieldRendererId(2)
             fieldType:FieldType::kText
                  type:ActivityType::kFocus
            typedValue:@""
               frameID:base::SysUTF8ToNSString(kTestFrameId)
          onlyPassword:NO];
  [autofill_agent_ retrieveSuggestionsForForm:form_query
                                     webState:&fake_web_state_
                            completionHandler:completionHandler];
  fake_web_state_.WasShown();

  // Wait until the expected handler is called.
  ASSERT_TRUE(
      WaitUntilConditionOrTimeout(TestTimeouts::action_timeout(), ^bool() {
        return completion_handler_called;
      }));

  EXPECT_EQ(3U, completion_handler_suggestions.count);
  EXPECT_EQ(SuggestionType::kUndo, completion_handler_suggestions[0].type);
  EXPECT_EQ(autofill::SuggestionType::kCreditCardEntry,
            completion_handler_suggestions[1].type);
  EXPECT_EQ(autofill::SuggestionType::kCreditCardEntry,
            completion_handler_suggestions[2].type);
}

// Tests that `kIPH_AutofillAmbientAutofillSpiiDisclaimer` on an Autofill AI
// suggestion maps to
// `SuggestionFeatureForIPH::kAutofillAmbientAutofillSpiiDisclaimer`.
TEST_F(AutofillAgentTest,
       onSuggestionsReady_AutofillAmbientAutofillSpiiDisclaimerIPH) {
  __block NSArray<FormSuggestion*>* completion_handler_suggestions = nil;
  __block BOOL completion_handler_called = NO;

  autofill::Suggestion suggestion(u"1234", u"",
                                  autofill::Suggestion::Icon::kNoIcon,
                                  autofill::SuggestionType::kFillAutofillAi);
  suggestion.iph_metadata = autofill::Suggestion::IPHMetadata(
      &feature_engagement::kIPH_AutofillAmbientAutofillSpiiDisclaimer);

  [autofill_agent_
       showAutofillPopup:{suggestion}
      suggestionDelegate:base::WeakPtr<autofill::AutofillSuggestionDelegate>()
                  formId:{}
                 fieldId:{}];

  FormSuggestionProviderQuery* form_query = [[FormSuggestionProviderQuery alloc]
      initWithFormName:@"form"
        formRendererID:FormRendererId(1)
       fieldIdentifier:@"passport"
       fieldRendererID:FieldRendererId(2)
             fieldType:FieldType::kText
                  type:ActivityType::kFocus
            typedValue:@""
               frameID:base::SysUTF8ToNSString(kTestFrameId)
          onlyPassword:NO];
  [autofill_agent_
      retrieveSuggestionsForForm:form_query
                        webState:&fake_web_state_
               completionHandler:^(NSArray<FormSuggestion*>* suggestions,
                                   id<FormSuggestionProvider> delegate) {
                 completion_handler_suggestions = [suggestions copy];
                 completion_handler_called = YES;
               }];
  fake_web_state_.WasShown();

  ASSERT_TRUE(
      WaitUntilConditionOrTimeout(TestTimeouts::action_timeout(), ^bool() {
        return completion_handler_called;
      }));

  ASSERT_EQ(1U, completion_handler_suggestions.count);
  EXPECT_EQ(SuggestionFeatureForIPH::kAutofillAmbientAutofillSpiiDisclaimer,
            completion_handler_suggestions[0].featureForIPH);
}

// Test that every frames are processed whatever is the order of pageloading
// callbacks. The main frame should always be processed first.
class AutofillAgentTestFrameInitializationOrderFrames
    : public AutofillAgentTest {
 public:
  // If we do pass `autofill_agent_` to `client_` (which would then pass it on
  // to the AutofillDriverIOS objects), then the test fixture crashes during
  // destruction.
  //
  // TODO(crbug.com/40100455): Understand what happens at destruction and fix
  // this. Then eliminate should_set_autofill_driver_ios_bridge().
  bool should_set_autofill_driver_ios_bridge() const override { return false; }

  void SetUp() override {
    AutofillAgentTest::SetUp();
    std::string frame_id = fake_main_frame_->GetFrameId();
    fake_main_frame_ = nullptr;
    RemoveWebFrame(frame_id);
  }
};

// Both frames available, then page loaded.
TEST_F(AutofillAgentTestFrameInitializationOrderFrames,
       BothFramesAvailableThenPageLoaded) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kAutofillProcessFramesWhileLoadingIos);
  fake_web_state_.SetLoading(true);
  std::unique_ptr<web::FakeWebFrame> main_frame_unique = CreateMainWebFrame();
  web::FakeWebFrame* main_frame = main_frame_unique.get();
  AddWebFrame(std::move(main_frame_unique));
  AutofillDriverIOS* main_frame_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, main_frame);
  auto iframe_unique = CreateChildWebFrame();
  iframe_unique->SetJavaScriptFunctionCallback(
      "autofill.fillForm", base::BindRepeating(^{
        EXPECT_TRUE(main_frame_driver->is_processed());
      }));
  web::FakeWebFrame* iframe = iframe_unique.get();
  AddWebFrame(std::move(iframe_unique));
  AutofillDriverIOS* iframe_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, iframe);
  EXPECT_FALSE(main_frame_driver->is_processed());
  EXPECT_FALSE(iframe_driver->is_processed());
  fake_web_state_.SetLoading(false);
  fake_web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_TRUE(main_frame_driver->is_processed());
  EXPECT_TRUE(iframe_driver->is_processed());
  RemoveWebFrame(main_frame->GetFrameId());
  RemoveWebFrame(iframe->GetFrameId());
}

// Main frame available, then page loaded, then iframe available.
TEST_F(AutofillAgentTestFrameInitializationOrderFrames,
       MainFrameAvailableThenPageLoadedThenIframeAvailable) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kAutofillProcessFramesWhileLoadingIos);
  std::unique_ptr<web::FakeWebFrame> main_frame_unique = CreateMainWebFrame();
  web::FakeWebFrame* main_frame = main_frame_unique.get();
  auto* main_frame_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, main_frame);
  std::unique_ptr<web::FakeWebFrame> iframe_unique = CreateChildWebFrame();
  iframe_unique->SetJavaScriptFunctionCallback(
      "autofill.fillForm", base::BindRepeating(^{
        EXPECT_TRUE(main_frame_driver->is_processed());
      }));
  web::FakeWebFrame* iframe = iframe_unique.get();
  auto* iframe_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, iframe);
  fake_web_state_.SetLoading(true);
  AddWebFrame(std::move(main_frame_unique));
  EXPECT_FALSE(main_frame_driver->is_processed());
  EXPECT_FALSE(iframe_driver->is_processed());
  fake_web_state_.SetLoading(false);
  fake_web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_TRUE(main_frame_driver->is_processed());
  EXPECT_FALSE(iframe_driver->is_processed());
  AddWebFrame(std::move(iframe_unique));
  EXPECT_TRUE(main_frame_driver->is_processed());
  EXPECT_TRUE(iframe_driver->is_processed());
  RemoveWebFrame(main_frame->GetFrameId());
  RemoveWebFrame(iframe->GetFrameId());
}

// Page loaded, then main frame, then iframe.
TEST_F(AutofillAgentTestFrameInitializationOrderFrames,
       PageLoadedThenMainFrameThenIframe) {
  std::unique_ptr<web::FakeWebFrame> main_frame_unique = CreateMainWebFrame();
  web::FakeWebFrame* main_frame = main_frame_unique.get();
  auto* main_frame_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, main_frame);
  std::unique_ptr<web::FakeWebFrame> iframe_unique = CreateChildWebFrame();
  iframe_unique->SetJavaScriptFunctionCallback(
      "autofill.fillForm", base::BindRepeating(^{
        EXPECT_TRUE(main_frame_driver->is_processed());
      }));
  web::FakeWebFrame* iframe = iframe_unique.get();
  auto* iframe_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, iframe);
  fake_web_state_.SetLoading(true);
  fake_web_state_.SetLoading(false);
  fake_web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_FALSE(main_frame_driver->is_processed());
  EXPECT_FALSE(iframe_driver->is_processed());
  AddWebFrame(std::move(main_frame_unique));
  EXPECT_TRUE(main_frame_driver->is_processed());
  EXPECT_FALSE(iframe_driver->is_processed());
  AddWebFrame(std::move(iframe_unique));
  EXPECT_TRUE(main_frame_driver->is_processed());
  EXPECT_TRUE(iframe_driver->is_processed());
  RemoveWebFrame(main_frame->GetFrameId());
  RemoveWebFrame(iframe->GetFrameId());
}

// Page loaded, then iframe, then main frame.
TEST_F(AutofillAgentTestFrameInitializationOrderFrames,
       PageLoadedThenIframeThenMainFrame) {
  std::unique_ptr<web::FakeWebFrame> main_frame_unique = CreateMainWebFrame();
  web::FakeWebFrame* main_frame = main_frame_unique.get();
  auto* main_frame_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, main_frame);
  std::unique_ptr<web::FakeWebFrame> iframe_unique = CreateChildWebFrame();
  iframe_unique->SetJavaScriptFunctionCallback(
      "autofill.fillForm", base::BindRepeating(^{
        EXPECT_TRUE(main_frame_driver->is_processed());
      }));
  web::FakeWebFrame* iframe = iframe_unique.get();
  auto* iframe_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, iframe);
  fake_web_state_.SetLoading(true);
  fake_web_state_.SetLoading(false);
  fake_web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_FALSE(main_frame_driver->is_processed());
  EXPECT_FALSE(iframe_driver->is_processed());
  AddWebFrame(std::move(iframe_unique));
  EXPECT_FALSE(main_frame_driver->is_processed());
  EXPECT_FALSE(iframe_driver->is_processed());
  AddWebFrame(std::move(main_frame_unique));
  EXPECT_TRUE(main_frame_driver->is_processed());
  EXPECT_TRUE(iframe_driver->is_processed());
  RemoveWebFrame(main_frame->GetFrameId());
  RemoveWebFrame(iframe->GetFrameId());
}

// Tests that frames are processed as soon as they become available while the
// page is still loading.
TEST_F(AutofillAgentTestFrameInitializationOrderFrames,
       FramesAvailableWhileLoadingAreProcessed) {
  base::test::ScopedFeatureList scoped_feature_list(
      kAutofillProcessFramesWhileLoadingIos);
  std::unique_ptr<web::FakeWebFrame> main_frame_unique = CreateMainWebFrame();
  web::FakeWebFrame* main_frame = main_frame_unique.get();
  AutofillDriverIOS* main_frame_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, main_frame);
  std::unique_ptr<web::FakeWebFrame> iframe_unique = CreateChildWebFrame();
  web::FakeWebFrame* iframe = iframe_unique.get();
  AutofillDriverIOS* iframe_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, iframe);
  fake_web_state_.SetLoading(true);
  AddWebFrame(std::move(main_frame_unique));
  EXPECT_TRUE(main_frame_driver->is_processed());
  AddWebFrame(std::move(iframe_unique));
  EXPECT_TRUE(iframe_driver->is_processed());
  RemoveWebFrame(main_frame->GetFrameId());
  RemoveWebFrame(iframe->GetFrameId());
}

// Tests that an iframe available before the main frame while the page is
// loading is processed once the main frame becomes available.
TEST_F(AutofillAgentTestFrameInitializationOrderFrames,
       IframeAvailableWhileLoadingIsProcessedWithMainFrame) {
  base::test::ScopedFeatureList scoped_feature_list(
      kAutofillProcessFramesWhileLoadingIos);
  std::unique_ptr<web::FakeWebFrame> main_frame_unique = CreateMainWebFrame();
  web::FakeWebFrame* main_frame = main_frame_unique.get();
  AutofillDriverIOS* main_frame_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, main_frame);
  std::unique_ptr<web::FakeWebFrame> iframe_unique = CreateChildWebFrame();
  web::FakeWebFrame* iframe = iframe_unique.get();
  AutofillDriverIOS* iframe_driver =
      AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_, iframe);
  fake_web_state_.SetLoading(true);
  AddWebFrame(std::move(iframe_unique));
  EXPECT_FALSE(iframe_driver->is_processed());
  AddWebFrame(std::move(main_frame_unique));
  EXPECT_TRUE(main_frame_driver->is_processed());
  EXPECT_TRUE(iframe_driver->is_processed());
  RemoveWebFrame(main_frame->GetFrameId());
  RemoveWebFrame(iframe->GetFrameId());
}

TEST_F(AutofillAgentTest, FillData_UpdateWithResults) {
  auto test_recorder = std::make_unique<ukm::TestAutoSetUkmRecorder>();

  std::vector<autofill::FormFieldData::FillData> fields =
      MinimalFormFieldDataForFilling();
  const std::u16string& field_value = fields[0].value;
  const FormRendererId form_id = fields[0].host_form_id;
  const FieldRendererId field_id = fields[0].renderer_id;

  // Set the result returned from filling.
  std::optional<std::string> serialized_result = base::WriteJson(
      base::DictValue().Set(base::NumberToString(field_id.value()),
                            base::UTF16ToUTF8(field_value)));
  ASSERT_TRUE(serialized_result.has_value());
  base::Value result(serialized_result.value());
  fake_main_frame_->AddJsResultForFunctionCall(&result, "autofill.fillForm");

  EXPECT_CALL(delegate_mock_,
              DidFillField(fake_main_frame_.get(),
                           std::make_optional<FormRendererId>(form_id),
                           field_id, field_value));

  // Declare the page as shown to allow filling.
  fake_web_state_.WasShown();

  // Fill form data.
  [autofill_agent_ fillData:fields
                    inFrame:fake_main_frame_
             withActionType:autofill::mojom::FormActionType::kFill];

  // Run queues to yield the filling results.
  web::test::WaitForBackgroundTasks();

  // Check that the field value update was propagated to the FieldDataManager of
  // the web frame.
  FieldDataManager* fieldDataManager =
      autofill::FieldDataManagerFactoryIOS::FromWebFrame(fake_main_frame_);
  EXPECT_TRUE(fieldDataManager->WasAutofilledOnUserTrigger(field_id));

  // Check recorded UKM.
  auto entries = test_recorder->GetEntriesByName(
      ukm::builders::Autofill_FormFillSuccessIOS::kEntryName);
  // Expect one recorded metric.
  ASSERT_EQ(1u, entries.size());
  test_recorder->ExpectEntryMetric(entries[0], "FormFillSuccess", true);
}

// Tests that if there is an unknown field id in the results, the agent isn't
// notified.
TEST_F(AutofillAgentTest, FillData_UnknowFieldIdInResults) {
  std::vector<autofill::FormFieldData::FillData> fields =
      MinimalFormFieldDataForFilling();
  const FieldRendererId unknown_field_id = FieldRendererId(101);

  // Set the result returned from filling.
  std::optional<std::string> serialized_result = base::WriteJson(
      base::DictValue().Set(base::NumberToString(unknown_field_id.value()),
                            base::UTF16ToUTF8(fields[0].value)));
  ASSERT_TRUE(serialized_result.has_value());
  base::Value result(serialized_result.value());
  fake_main_frame_->AddJsResultForFunctionCall(&result, "autofill.fillForm");

  EXPECT_CALL(delegate_mock_, DidFillField).Times(0);

  // Declare the page as shown to allow filling.
  fake_web_state_.WasShown();

  // Fill form data.
  [autofill_agent_ fillData:fields
                    inFrame:fake_main_frame_
             withActionType:autofill::mojom::FormActionType::kFill];

  // Run queues to yield the filling results.
  web::test::WaitForBackgroundTasks();
}

// Tests that deferred form data is not sent when the target frame's driver is
// deleted before the `WebState` becomes visible again.
TEST_F(AutofillAgentTest, FillData_SkipsDeferredFillAfterDriverDeleted) {
  ASSERT_FALSE(fake_web_state_.IsVisible());
  [autofill_agent_ fillData:MinimalFormFieldDataForFilling()
                    inFrame:fake_main_frame_
             withActionType:autofill::mojom::FormActionType::kFill];

  client_->GetAutofillDriverFactory().DeleteDriver(
      fake_main_frame_->GetFrameId());

  // Verify no fill JavaScript was dispatched to the frame after calling
  // `WasShown()`.
  fake_main_frame_->ClearJavaScriptCallHistory();
  fake_web_state_.WasShown();

  EXPECT_TRUE(fake_main_frame_->GetLastJavaScriptCall().empty());
}

// Tests selecting an autocomplete suggestion.
TEST_F(AutofillAgentTest, DidSelectSuggestion_AutocompleteEntry) {
  FormRendererId form_id(1);
  FieldRendererId field1_id(2);
  const std::u16string field1_value = u"test-value";

  AutofillDriverIOS* driver = AutofillDriverIOS::FromWebStateAndWebFrame(
      &fake_web_state_, fake_main_frame_);
  ASSERT_TRUE(driver);

  autofill::FormFieldData field;
  field.set_renderer_id(field1_id);
  field.set_host_frame(driver->GetFrameToken());
  field.set_host_form_id(form_id);

  autofill::FormData form;
  form.set_host_frame(driver->GetFrameToken());
  form.set_renderer_id(form_id);
  form.set_fields({field});
  driver->FormsSeen({form}, {});

  // Set the result returned from filling as a success.
  base::Value result(true);
  fake_main_frame_->AddJsResultForFunctionCall(
      &result, "autofill.fillSpecificFormField");

  // Declare the page as shown to allow field filling.
  fake_web_state_.WasShown();

  // Setup mock delegate.
  autofill::MockAutofillSuggestionDelegate mock_delegate;
  EXPECT_CALL(
      mock_delegate,
      DidAcceptSuggestion(
          ::testing::Field(&autofill::Suggestion::type,
                           autofill::SuggestionType::kAutocompleteEntry),
          ::testing::_, ::testing::_, ::testing::_))
      .WillOnce(
          [&](const autofill::Suggestion& suggestion,
              const autofill::AutofillSuggestionDelegate::SuggestionMetadata&
                  metadata,
              const autofill::FormGlobalId& form_id,
              const autofill::FieldGlobalId& field_id) {
            AutofillDriverIOS* driver =
                AutofillDriverIOS::FromWebStateAndWebFrame(&fake_web_state_,
                                                           fake_main_frame_);
            ASSERT_TRUE(driver);
            driver->ApplyFieldAction(
                autofill::mojom::FieldActionType::kReplaceAll,
                autofill::mojom::ActionPersistence::kFill,
                autofill::FieldGlobalId(driver->GetFrameToken(), field1_id),
                suggestion.main_text.value, autofill::IsSensitiveValue(false));
          });

  // Show the popup to set the delegate.
  std::vector<autofill::Suggestion> suggestions;
  suggestions.emplace_back(field1_value,
                           autofill::SuggestionType::kAutocompleteEntry);
  [autofill_agent_ showAutofillPopup:suggestions
                  suggestionDelegate:mock_delegate.GetWeakPtr()
                              formId:{}
                             fieldId:{}];

  // Select suggestion to trigger field filling.
  __block BOOL completion_handler_called = NO;
  FormSuggestion* form_suggestion = SimpleFormSuggestion(
      field1_value, autofill::SuggestionType::kAutocompleteEntry,
      mock_delegate.GetWeakPtr());
  [autofill_agent_ didSelectSuggestion:form_suggestion
                               atIndex:0
                                  form:@"single-username-form"
                        formRendererID:form_id
                       fieldIdentifier:@"username-field-1"
                       fieldRendererID:field1_id
                               frameID:base::SysUTF8ToNSString(kTestFrameId)
                     completionHandler:^() {
                       completion_handler_called = YES;
                     }];

  EXPECT_CALL(delegate_mock_, DidFillField(fake_main_frame_.get(),
                                           std::optional<FormRendererId>(),
                                           field1_id, field1_value));

  // Run queues to yield the field filling results from the JS call.
  web::test::WaitForBackgroundTasks();

  // Check that the field value update was propagated to the FieldDataManager of
  // the web frame.
  FieldDataManager* fieldDataManager =
      autofill::FieldDataManagerFactoryIOS::FromWebFrame(fake_main_frame_);
  EXPECT_TRUE(fieldDataManager->WasAutofilledOnUserTrigger(field1_id));

  // Check that the completion handler was called after handling the results
  // from the JS call.
  EXPECT_TRUE(completion_handler_called);
}

// Tests that a suggestion is correctly routed to its bound delegate, even
// if focus has shifted or multiple delegates were involved.
TEST_F(AutofillAgentTest, DidSelectSuggestion_RoutesToSuggestionBoundDelegate) {
  // Setup mock delegates for two different frames/managers.
  autofill::MockAutofillSuggestionDelegate mock_delegate_a;
  autofill::MockAutofillSuggestionDelegate mock_delegate_b;

  // Frame A provides a suggestion.
  FormSuggestion* suggestion_a =
      SimpleFormSuggestion(u"value_a", SuggestionType::kAutocompleteEntry,
                           mock_delegate_a.GetWeakPtr());

  // Frame B provides a suggestion later.
  FormSuggestion* suggestion_b =
      SimpleFormSuggestion(u"value_b", SuggestionType::kAutocompleteEntry,
                           mock_delegate_b.GetWeakPtr());

  // The agent's "most recent" state is updated to suggestions from Frame B.
  [autofill_agent_ onSuggestionsReady:@[ suggestion_b ]];

  // Verification: Selecting suggestion A should STILL route to delegate A,
  // despite the agent's global state having moved on to B.
  EXPECT_CALL(mock_delegate_a, DidAcceptSuggestion).Times(1);
  EXPECT_CALL(mock_delegate_b, DidAcceptSuggestion).Times(0);

  [autofill_agent_ didSelectSuggestion:suggestion_a
                               atIndex:0
                                  form:@"form_a"
                        formRendererID:FormRendererId(1)
                       fieldIdentifier:@"field_a"
                       fieldRendererID:FieldRendererId(2)
                               frameID:base::SysUTF8ToNSString(kTestFrameId)
                     completionHandler:^{
                     }];
}

// Tests selecting the Undo autofill suggestion.
TEST_F(AutofillAgentTest, DidSelectSuggestion_Undo) {
  // Mock the suggestion delegate that will be called by the "Undo" action
  autofill::MockAutofillSuggestionDelegate mock_delegate;
  EXPECT_CALL(
      mock_delegate,
      DidAcceptSuggestion(::testing::Field(&autofill::Suggestion::type,
                                           autofill::SuggestionType::kUndo),
                          ::testing::_, ::testing::_, ::testing::_));

  // Show the popup to set the delegate used by didSelectSuggestion.
  std::vector<autofill::Suggestion> suggestions;
  suggestions.emplace_back(u"", autofill::SuggestionType::kUndo);
  [autofill_agent_ showAutofillPopup:suggestions
                  suggestionDelegate:mock_delegate.GetWeakPtr()
                              formId:{}
                             fieldId:{}];

  // Select suggestion to trigger undo.
  FormRendererId form_id(1);
  FieldRendererId field1_id(2);
  FormSuggestion* form_suggestion = SimpleFormSuggestion(
      u"", autofill::SuggestionType::kUndo, mock_delegate.GetWeakPtr());
  [autofill_agent_ didSelectSuggestion:form_suggestion
                               atIndex:0
                                  form:@"single-username-form"
                        formRendererID:form_id
                       fieldIdentifier:@"username-field-1"
                       fieldRendererID:field1_id
                               frameID:base::SysUTF8ToNSString(kTestFrameId)
                     completionHandler:^(){
                     }];
}

// Tests selecting suggestion payload forwarding when the original payload
// feature is enabled.
TEST_F(AutofillAgentTest,
       DidSelectSuggestion_PayloadForwarding_OriginalPayloadEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      autofill::features::kAutofillUseOriginalPayloadIos);

  // 1. Default empty payload (variant initialized to `Guid("")`).
  {
    autofill::MockAutofillSuggestionDelegate mock_delegate;
    EXPECT_CALL(
        mock_delegate,
        DidAcceptSuggestion(testing::Field(&autofill::Suggestion::payload,
                                           autofill::Suggestion::Payload()),
                            testing::_, testing::_, testing::_));

    FormSuggestion* form_suggestion = FormSuggestionWithPayload(
        u"", autofill::SuggestionType::kCreditCardEntry,
        autofill::Suggestion::Payload(), mock_delegate.GetWeakPtr());
    [autofill_agent_ didSelectSuggestion:form_suggestion
                                 atIndex:0
                                    form:@"form"
                          formRendererID:FormRendererId(1)
                         fieldIdentifier:@"field"
                         fieldRendererID:FieldRendererId(2)
                                 frameID:base::SysUTF8ToNSString(kTestFrameId)
                       completionHandler:^{
                       }];
  }

  // 2. Guid payload
  {
    autofill::MockAutofillSuggestionDelegate mock_delegate;
    autofill::Suggestion::Payload expected_payload =
        autofill::Suggestion::Guid("some-guid");
    EXPECT_CALL(
        mock_delegate,
        DidAcceptSuggestion(
            testing::Field(&autofill::Suggestion::payload, expected_payload),
            testing::_, testing::_, testing::_));

    FormSuggestion* form_suggestion = FormSuggestionWithPayload(
        u"", autofill::SuggestionType::kCreditCardEntry, expected_payload,
        mock_delegate.GetWeakPtr());
    [autofill_agent_ didSelectSuggestion:form_suggestion
                                 atIndex:0
                                    form:@"form"
                          formRendererID:FormRendererId(1)
                         fieldIdentifier:@"field"
                         fieldRendererID:FieldRendererId(2)
                                 frameID:base::SysUTF8ToNSString(kTestFrameId)
                       completionHandler:^{
                       }];
  }

  // 3. InstrumentId payload (non-guid)
  {
    autofill::MockAutofillSuggestionDelegate mock_delegate;
    autofill::Suggestion::Payload expected_payload =
        autofill::Suggestion::InstrumentId(12345);
    EXPECT_CALL(
        mock_delegate,
        DidAcceptSuggestion(
            testing::Field(&autofill::Suggestion::payload, expected_payload),
            testing::_, testing::_, testing::_));

    FormSuggestion* form_suggestion = FormSuggestionWithPayload(
        u"", autofill::SuggestionType::kCreditCardEntry, expected_payload,
        mock_delegate.GetWeakPtr());
    [autofill_agent_ didSelectSuggestion:form_suggestion
                                 atIndex:0
                                    form:@"form"
                          formRendererID:FormRendererId(1)
                         fieldIdentifier:@"field"
                         fieldRendererID:FieldRendererId(2)
                                 frameID:base::SysUTF8ToNSString(kTestFrameId)
                       completionHandler:^{
                       }];
  }

  // 4. AutofillProfilePayload with a non-empty GUID
  {
    autofill::MockAutofillSuggestionDelegate mock_delegate;
    autofill::Suggestion::Payload expected_payload =
        autofill::Suggestion::AutofillProfilePayload(
            autofill::Suggestion::Guid("some-profile-guid"));
    EXPECT_CALL(
        mock_delegate,
        DidAcceptSuggestion(
            testing::Field(&autofill::Suggestion::payload, expected_payload),
            testing::_, testing::_, testing::_));

    FormSuggestion* form_suggestion = FormSuggestionWithPayload(
        u"", autofill::SuggestionType::kCreditCardEntry, expected_payload,
        mock_delegate.GetWeakPtr());
    [autofill_agent_ didSelectSuggestion:form_suggestion
                                 atIndex:0
                                    form:@"form"
                          formRendererID:FormRendererId(1)
                         fieldIdentifier:@"field"
                         fieldRendererID:FieldRendererId(2)
                                 frameID:base::SysUTF8ToNSString(kTestFrameId)
                       completionHandler:^{
                       }];
  }

  // 5. AutofillProfilePayload with an empty GUID
  {
    autofill::MockAutofillSuggestionDelegate mock_delegate;
    autofill::Suggestion::Payload expected_payload =
        autofill::Suggestion::AutofillProfilePayload(
            autofill::Suggestion::Guid(""));
    EXPECT_CALL(
        mock_delegate,
        DidAcceptSuggestion(
            testing::Field(&autofill::Suggestion::payload, expected_payload),
            testing::_, testing::_, testing::_));

    FormSuggestion* form_suggestion = FormSuggestionWithPayload(
        u"", autofill::SuggestionType::kCreditCardEntry, expected_payload,
        mock_delegate.GetWeakPtr());
    [autofill_agent_ didSelectSuggestion:form_suggestion
                                 atIndex:0
                                    form:@"form"
                          formRendererID:FormRendererId(1)
                         fieldIdentifier:@"field"
                         fieldRendererID:FieldRendererId(2)
                                 frameID:base::SysUTF8ToNSString(kTestFrameId)
                       completionHandler:^{
                       }];
  }

  // 6. Empty GUID string
  {
    autofill::MockAutofillSuggestionDelegate mock_delegate;
    autofill::Suggestion::Payload expected_payload =
        autofill::Suggestion::Guid("");
    EXPECT_CALL(
        mock_delegate,
        DidAcceptSuggestion(
            testing::Field(&autofill::Suggestion::payload, expected_payload),
            testing::_, testing::_, testing::_));

    FormSuggestion* form_suggestion = FormSuggestionWithPayload(
        u"", autofill::SuggestionType::kCreditCardEntry, expected_payload,
        mock_delegate.GetWeakPtr());
    [autofill_agent_ didSelectSuggestion:form_suggestion
                                 atIndex:0
                                    form:@"form"
                          formRendererID:FormRendererId(1)
                         fieldIdentifier:@"field"
                         fieldRendererID:FieldRendererId(2)
                                 frameID:base::SysUTF8ToNSString(kTestFrameId)
                       completionHandler:^{
                       }];
  }
}

// Tests selecting suggestion payload forwarding when the original payload
// feature is disabled.
TEST_F(AutofillAgentTest,
       DidSelectSuggestion_PayloadForwarding_OriginalPayloadDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      autofill::features::kAutofillUseOriginalPayloadIos);

  // 1. Default empty payload (variant initialized to `Guid("")`).
  // This does not have a valid GUID, so it should be cleared (remain empty).
  {
    autofill::MockAutofillSuggestionDelegate mock_delegate;
    EXPECT_CALL(
        mock_delegate,
        DidAcceptSuggestion(testing::Field(&autofill::Suggestion::payload,
                                           autofill::Suggestion::Payload()),
                            testing::_, testing::_, testing::_));

    FormSuggestion* form_suggestion = FormSuggestionWithPayload(
        u"", autofill::SuggestionType::kCreditCardEntry,
        autofill::Suggestion::Payload(), mock_delegate.GetWeakPtr());
    [autofill_agent_ didSelectSuggestion:form_suggestion
                                 atIndex:0
                                    form:@"form"
                          formRendererID:FormRendererId(1)
                         fieldIdentifier:@"field"
                         fieldRendererID:FieldRendererId(2)
                                 frameID:base::SysUTF8ToNSString(kTestFrameId)
                       completionHandler:^{
                       }];
  }

  // 2. Guid payload (has Guid, so it should be forwarded).
  {
    autofill::MockAutofillSuggestionDelegate mock_delegate;
    autofill::Suggestion::Payload expected_payload =
        autofill::Suggestion::Guid("some-guid");
    EXPECT_CALL(
        mock_delegate,
        DidAcceptSuggestion(
            testing::Field(&autofill::Suggestion::payload, expected_payload),
            testing::_, testing::_, testing::_));

    FormSuggestion* form_suggestion = FormSuggestionWithPayload(
        u"", autofill::SuggestionType::kCreditCardEntry, expected_payload,
        mock_delegate.GetWeakPtr());
    [autofill_agent_ didSelectSuggestion:form_suggestion
                                 atIndex:0
                                    form:@"form"
                          formRendererID:FormRendererId(1)
                         fieldIdentifier:@"field"
                         fieldRendererID:FieldRendererId(2)
                                 frameID:base::SysUTF8ToNSString(kTestFrameId)
                       completionHandler:^{
                       }];
  }

  // 3. InstrumentId payload (non-guid, so it should be cleared to default
  // empty).
  {
    autofill::MockAutofillSuggestionDelegate mock_delegate;
    autofill::Suggestion::Payload input_payload =
        autofill::Suggestion::InstrumentId(12345);
    EXPECT_CALL(
        mock_delegate,
        DidAcceptSuggestion(testing::Field(&autofill::Suggestion::payload,
                                           autofill::Suggestion::Payload()),
                            testing::_, testing::_, testing::_));

    FormSuggestion* form_suggestion = FormSuggestionWithPayload(
        u"", autofill::SuggestionType::kCreditCardEntry, input_payload,
        mock_delegate.GetWeakPtr());
    [autofill_agent_ didSelectSuggestion:form_suggestion
                                 atIndex:0
                                    form:@"form"
                          formRendererID:FormRendererId(1)
                         fieldIdentifier:@"field"
                         fieldRendererID:FieldRendererId(2)
                                 frameID:base::SysUTF8ToNSString(kTestFrameId)
                       completionHandler:^{
                       }];
  }

  // 4. AutofillProfilePayload with a non-empty GUID (preserved)
  {
    autofill::MockAutofillSuggestionDelegate mock_delegate;
    autofill::Suggestion::Payload expected_payload =
        autofill::Suggestion::AutofillProfilePayload(
            autofill::Suggestion::Guid("some-profile-guid"));
    EXPECT_CALL(
        mock_delegate,
        DidAcceptSuggestion(
            testing::Field(&autofill::Suggestion::payload, expected_payload),
            testing::_, testing::_, testing::_));

    FormSuggestion* form_suggestion = FormSuggestionWithPayload(
        u"", autofill::SuggestionType::kCreditCardEntry, expected_payload,
        mock_delegate.GetWeakPtr());
    [autofill_agent_ didSelectSuggestion:form_suggestion
                                 atIndex:0
                                    form:@"form"
                          formRendererID:FormRendererId(1)
                         fieldIdentifier:@"field"
                         fieldRendererID:FieldRendererId(2)
                                 frameID:base::SysUTF8ToNSString(kTestFrameId)
                       completionHandler:^{
                       }];
  }

  // 5. AutofillProfilePayload with an empty GUID (cleared)
  {
    autofill::MockAutofillSuggestionDelegate mock_delegate;
    autofill::Suggestion::Payload input_payload =
        autofill::Suggestion::AutofillProfilePayload(
            autofill::Suggestion::Guid(""));
    EXPECT_CALL(
        mock_delegate,
        DidAcceptSuggestion(testing::Field(&autofill::Suggestion::payload,
                                           autofill::Suggestion::Payload()),
                            testing::_, testing::_, testing::_));

    FormSuggestion* form_suggestion = FormSuggestionWithPayload(
        u"", autofill::SuggestionType::kCreditCardEntry, input_payload,
        mock_delegate.GetWeakPtr());
    [autofill_agent_ didSelectSuggestion:form_suggestion
                                 atIndex:0
                                    form:@"form"
                          formRendererID:FormRendererId(1)
                         fieldIdentifier:@"field"
                         fieldRendererID:FieldRendererId(2)
                                 frameID:base::SysUTF8ToNSString(kTestFrameId)
                       completionHandler:^{
                       }];
  }

  // 6. Empty GUID string (cleared)
  {
    autofill::MockAutofillSuggestionDelegate mock_delegate;
    autofill::Suggestion::Payload input_payload =
        autofill::Suggestion::Guid("");
    EXPECT_CALL(
        mock_delegate,
        DidAcceptSuggestion(testing::Field(&autofill::Suggestion::payload,
                                           autofill::Suggestion::Payload()),
                            testing::_, testing::_, testing::_));

    FormSuggestion* form_suggestion = FormSuggestionWithPayload(
        u"", autofill::SuggestionType::kCreditCardEntry, input_payload,
        mock_delegate.GetWeakPtr());
    [autofill_agent_ didSelectSuggestion:form_suggestion
                                 atIndex:0
                                    form:@"form"
                          formRendererID:FormRendererId(1)
                         fieldIdentifier:@"field"
                         fieldRendererID:FieldRendererId(2)
                                 frameID:base::SysUTF8ToNSString(kTestFrameId)
                       completionHandler:^{
                       }];
  }
}

// Tests that form_id, field_id, and popup_suggestion_index passed to
// showAutofillPopup: are stored in FormSuggestionMetadata and forwarded to
// DidAcceptSuggestion.
TEST_F(AutofillAgentTest, ShowAutofillPopup_AttachesFormAndFieldIdToMetadata) {
  std::vector<autofill::Suggestion> suggestions = {
      autofill::Suggestion(u"test", autofill::SuggestionType::kAddressEntry)};
  const autofill::LocalFrameToken frame_token = FrameTokenForId(kTestFrameId);
  autofill::FormGlobalId form_id(frame_token, autofill::FormRendererId(123));
  autofill::FieldGlobalId field_id(frame_token, autofill::FieldRendererId(456));

  __block std::vector<FormSuggestion*> received_suggestions;
  auto completionHandler = ^(NSArray<FormSuggestion*>* form_suggestions,
                             id<FormSuggestionProvider> delegate) {
    for (FormSuggestion* suggestion in form_suggestions) {
      received_suggestions.push_back(suggestion);
    }
  };

  testing::NiceMock<autofill::MockAutofillSuggestionDelegate> mock_delegate;
  [autofill_agent_ showAutofillPopup:suggestions
                  suggestionDelegate:mock_delegate.GetWeakPtr()
                              formId:form_id
                             fieldId:field_id];
  [autofill_agent_ retrieveSuggestionsForForm:nil
                                     webState:&fake_web_state_
                            completionHandler:completionHandler];

  ASSERT_EQ(1U, received_suggestions.size());
  EXPECT_EQ(form_id, received_suggestions[0].metadata.form_id);
  EXPECT_EQ(field_id, received_suggestions[0].metadata.field_id);
  EXPECT_EQ(0U, received_suggestions[0].metadata.popup_suggestion_index);

  EXPECT_CALL(
      mock_delegate,
      DidAcceptSuggestion(testing::_,
                          testing::Field(&autofill::AutofillSuggestionDelegate::
                                             SuggestionMetadata::multi_index,
                                         testing::ElementsAre(0)),
                          form_id, field_id));
  [autofill_agent_ didSelectSuggestion:received_suggestions[0]
                               atIndex:0
                                  form:@"form"
                        formRendererID:FormRendererId(1)
                       fieldIdentifier:@"field"
                       fieldRendererID:FieldRendererId(2)
                               frameID:base::SysUTF8ToNSString(kTestFrameId)
                     completionHandler:^{
                     }];
}

// Tests that reordering suggestions (e.g. prepending Undo to index 0) preserves
// each suggestion's original BrowserAutofillManager popup vector index in
// FormSuggestionMetadata and forwards the correct index to DidAcceptSuggestion.
TEST_F(AutofillAgentTest,
       ShowAutofillPopup_ReorderedUndoSuggestionPreservesBAMIndex) {
  std::vector<autofill::Suggestion> suggestions = {
      autofill::Suggestion(u"Address", autofill::SuggestionType::kAddressEntry),
      autofill::Suggestion(u"", u"", autofill::Suggestion::Icon::kUndo,
                           autofill::SuggestionType::kUndo)};
  const std::optional<base::UnguessableToken> frame_token_raw =
      autofill::DeserializeJavaScriptFrameId(kTestFrameId);
  ASSERT_TRUE(frame_token_raw.has_value());
  const autofill::LocalFrameToken frame_token(*frame_token_raw);
  autofill::FormGlobalId form_id(frame_token, autofill::FormRendererId(123));
  autofill::FieldGlobalId field_id(frame_token, autofill::FieldRendererId(456));

  __block std::vector<FormSuggestion*> received_suggestions;
  auto completionHandler = ^(NSArray<FormSuggestion*>* form_suggestions,
                             id<FormSuggestionProvider> delegate) {
    for (FormSuggestion* suggestion in form_suggestions) {
      received_suggestions.push_back(suggestion);
    }
  };

  testing::NiceMock<autofill::MockAutofillSuggestionDelegate> mock_delegate;
  [autofill_agent_ showAutofillPopup:suggestions
                  suggestionDelegate:mock_delegate.GetWeakPtr()
                              formId:form_id
                             fieldId:field_id];
  [autofill_agent_ retrieveSuggestionsForForm:nil
                                     webState:&fake_web_state_
                            completionHandler:completionHandler];

  // Undo is prepended to the UI list at index 0, while Address is at index 1.
  ASSERT_EQ(2U, received_suggestions.size());
  EXPECT_EQ(autofill::SuggestionType::kUndo, received_suggestions[0].type);
  EXPECT_EQ(1U, received_suggestions[0].metadata.popup_suggestion_index);
  EXPECT_EQ(autofill::SuggestionType::kAddressEntry,
            received_suggestions[1].type);
  EXPECT_EQ(0U, received_suggestions[1].metadata.popup_suggestion_index);

  // Selecting Undo at UI index 0 must pass original BAM index 1 to
  // DidAcceptSuggestion.
  EXPECT_CALL(
      mock_delegate,
      DidAcceptSuggestion(testing::Field(&autofill::Suggestion::type,
                                         autofill::SuggestionType::kUndo),
                          testing::Field(&autofill::AutofillSuggestionDelegate::
                                             SuggestionMetadata::multi_index,
                                         testing::ElementsAre(1)),
                          form_id, field_id));
  [autofill_agent_ didSelectSuggestion:received_suggestions[0]
                               atIndex:0
                                  form:@"form"
                        formRendererID:FormRendererId(1)
                       fieldIdentifier:@"field"
                       fieldRendererID:FieldRendererId(2)
                               frameID:base::SysUTF8ToNSString(kTestFrameId)
                     completionHandler:^{
                     }];

  // Selecting Address at UI index 1 must pass original BAM index 0 to
  // DidAcceptSuggestion.
  EXPECT_CALL(mock_delegate,
              DidAcceptSuggestion(
                  testing::Field(&autofill::Suggestion::type,
                                 autofill::SuggestionType::kAddressEntry),
                  testing::Field(&autofill::AutofillSuggestionDelegate::
                                     SuggestionMetadata::multi_index,
                                 testing::ElementsAre(0)),
                  form_id, field_id));
  [autofill_agent_ didSelectSuggestion:received_suggestions[1]
                               atIndex:1
                                  form:@"form"
                        formRendererID:FormRendererId(1)
                       fieldIdentifier:@"field"
                       fieldRendererID:FieldRendererId(2)
                               frameID:base::SysUTF8ToNSString(kTestFrameId)
                     completionHandler:^{
                     }];
}

// Tests that selecting an unbound suggestion (e.g. from the bottom sheet or
// manual fill) falls back to the last received delegate, form_id, and field_id,
// and uses the UI array index when popup_suggestion_index is std::nullopt.
TEST_F(AutofillAgentTest,
       DidSelectSuggestion_UnboundSuggestionFallsBackToLastReceivedIds) {
  std::vector<autofill::Suggestion> suggestions = {autofill::Suggestion(
      u"test", autofill::SuggestionType::kCreditCardEntry)};
  const autofill::LocalFrameToken frame_token = FrameTokenForId(kTestFrameId);
  autofill::FormGlobalId form_id(frame_token, autofill::FormRendererId(123));
  autofill::FieldGlobalId field_id(frame_token, autofill::FieldRendererId(456));

  testing::NiceMock<autofill::MockAutofillSuggestionDelegate> mock_delegate;
  [autofill_agent_ showAutofillPopup:suggestions
                  suggestionDelegate:mock_delegate.GetWeakPtr()
                              formId:form_id
                             fieldId:field_id];

  FormSuggestion* unbound_suggestion =
      SimpleFormSuggestion(u"test", autofill::SuggestionType::kCreditCardEntry);
  EXPECT_FALSE(unbound_suggestion.metadata.popup_suggestion_index.has_value());
  EXPECT_CALL(
      mock_delegate,
      DidAcceptSuggestion(testing::_,
                          testing::Field(&autofill::AutofillSuggestionDelegate::
                                             SuggestionMetadata::multi_index,
                                         testing::ElementsAre(0)),
                          form_id, field_id));
  [autofill_agent_ didSelectSuggestion:unbound_suggestion
                               atIndex:0
                                  form:@"form"
                        formRendererID:FormRendererId(1)
                       fieldIdentifier:@"field"
                       fieldRendererID:FieldRendererId(2)
                               frameID:base::SysUTF8ToNSString(kTestFrameId)
                     completionHandler:^{
                     }];
}

// Tests that removing a child frame clears `_lastReceived*` fallback state so
// subsequent unbound suggestions targeting that frame fail closed.
TEST_F(AutofillAgentTest, FrameBecameUnavailableClearsChildFrameFallbackState) {
  AddChildWebFrame();
  const autofill::LocalFrameToken child_token =
      FrameTokenForId(web::kChildFakeFrameId);
  const autofill::FormGlobalId child_form(child_token, FormRendererId(10));
  const autofill::FieldGlobalId child_field(child_token, FieldRendererId(20));

  testing::StrictMock<autofill::MockAutofillSuggestionDelegate> mock_delegate;
  EXPECT_CALL(mock_delegate, DidAcceptSuggestion).Times(0);
  ShowPopupWithSuggestion(autofill_agent_, mock_delegate, child_form,
                          child_field);
  EXPECT_EQ([autofill_agent_ mainFillingProduct],
            autofill::FillingProduct::kCreditCard);

  RemoveWebFrame(web::kChildFakeFrameId);

  // Verify `_lastReceivedDelegate` and `_mostRecentSuggestions` were actually
  // cleared by `webFramesManager:frameBecameUnavailable:`, independently of
  // `didSelectSuggestion:` checking `GetFrameWithId`.
  EXPECT_EQ([autofill_agent_ mainFillingProduct],
            autofill::FillingProduct::kNone);

  FormSuggestion* unbound_suggestion =
      SimpleFormSuggestion(u"card", autofill::SuggestionType::kCreditCardEntry);
  EXPECT_TRUE(SelectSuggestion(autofill_agent_, unbound_suggestion,
                               base::SysUTF8ToNSString(web::kChildFakeFrameId),
                               child_form.renderer_id,
                               child_field.renderer_id));
}

// Tests that `webStateDestroyed:` clears `_lastReceived*` and cached suggestion
// fallback state so subsequent unbound suggestions fail closed.
TEST_F(AutofillAgentTest,
       DidSelectSuggestion_FailsClosedAfterWebStateDestroyed) {
  base::HistogramTester histogram_tester;
  auto local_web_state = std::make_unique<web::FakeWebState>();
  local_web_state->SetBrowserState(GetBrowserState());
  local_web_state->SetContentIsHTML(true);
  for (auto content_world : {web::ContentWorld::kIsolatedWorld,
                             web::ContentWorld::kPageContentWorld}) {
    local_web_state->SetWebFramesManager(
        content_world, std::make_unique<web::FakeWebFramesManager>());
  }
  AutofillAgent* local_agent =
      [[AutofillAgent alloc] initWithPrefService:prefs_.get()
                                        webState:local_web_state.get()];

  const autofill::LocalFrameToken main_token = FrameTokenForId(kTestFrameId);
  const autofill::FormGlobalId main_form(main_token, FormRendererId(10));
  const autofill::FieldGlobalId main_field(main_token, FieldRendererId(20));

  testing::StrictMock<autofill::MockAutofillSuggestionDelegate> mock_delegate;
  EXPECT_CALL(mock_delegate, DidAcceptSuggestion).Times(0);
  ShowPopupWithSuggestion(local_agent, mock_delegate, main_form, main_field);
  EXPECT_EQ([local_agent mainFillingProduct],
            autofill::FillingProduct::kCreditCard);

  // Destroying the WebState triggers `webStateDestroyed:`, which resets
  // `_lastReceived*` and cached fallback state.
  local_web_state.reset();
  EXPECT_EQ([local_agent mainFillingProduct], autofill::FillingProduct::kNone);

  FormSuggestion* unbound_suggestion =
      SimpleFormSuggestion(u"card", autofill::SuggestionType::kCreditCardEntry);
  EXPECT_TRUE(SelectSuggestion(local_agent, unbound_suggestion,
                               base::SysUTF8ToNSString(kTestFrameId),
                               main_form.renderer_id, main_field.renderer_id));
  histogram_tester.ExpectUniqueSample(
      "Autofill.SuggestionAcceptedFailureReasonIOS",
      autofill::SuggestionAcceptedFailureReason::kNoFallbackState, 1);
}

// Tests that an unbound credit-card suggestion fails closed (invoking
// completion and never calling `DidAcceptSuggestion`) when `frameID` mismatches
// `_lastReceivedFieldId.frame_token`.
TEST_F(AutofillAgentTest,
       DidSelectSuggestion_UnboundCreditCardFailsClosedOnFrameMismatch) {
  AddChildWebFrame(GURL("https://evil.example.com"));
  const autofill::LocalFrameToken child_token =
      FrameTokenForId(web::kChildFakeFrameId);
  const autofill::FormGlobalId child_form(child_token, FormRendererId(30));
  const autofill::FieldGlobalId child_field(child_token, FieldRendererId(40));

  testing::StrictMock<autofill::MockAutofillSuggestionDelegate> mock_delegate;
  EXPECT_CALL(mock_delegate, DidAcceptSuggestion).Times(0);
  ShowPopupWithSuggestion(autofill_agent_, mock_delegate, child_form,
                          child_field);

  // Mismatched `frameID` (main frame vs. child frame in `_lastReceived*`).
  FormSuggestion* unbound_suggestion =
      SimpleFormSuggestion(u"card", autofill::SuggestionType::kCreditCardEntry);
  EXPECT_TRUE(SelectSuggestion(autofill_agent_, unbound_suggestion,
                               base::SysUTF8ToNSString(kTestFrameId)));

  RemoveWebFrame(web::kChildFakeFrameId);
}

// Tests that unbound payment suggestions (`kCreditCardEntry`,
// `kVirtualCreditCardEntry`, and `kSaveAndFillCreditCardEntry`) fail closed
// when `frameID` is empty.
TEST_F(AutofillAgentTest,
       DidSelectSuggestion_UnboundPaymentTypesFailClosedOnEmptyFrameId) {
  base::test::ScopedFeatureList scoped_feature_list(
      autofill::features::kAutofillEnableBottomSheetScanCardAndFill);

  AddChildWebFrame(GURL("https://evil.example.com"));
  const autofill::LocalFrameToken child_token =
      FrameTokenForId(web::kChildFakeFrameId);
  const autofill::FormGlobalId child_form(child_token, FormRendererId(30));
  const autofill::FieldGlobalId child_field(child_token, FieldRendererId(40));

  testing::StrictMock<autofill::MockAutofillSuggestionDelegate> mock_delegate;
  EXPECT_CALL(mock_delegate, DidAcceptSuggestion).Times(0);
  ShowPopupWithSuggestion(autofill_agent_, mock_delegate, child_form,
                          child_field);

  const autofill::SuggestionType kPaymentTypes[] = {
      autofill::SuggestionType::kCreditCardEntry,
      autofill::SuggestionType::kVirtualCreditCardEntry,
      autofill::SuggestionType::kSaveAndFillCreditCardEntry,
  };
  for (autofill::SuggestionType type : kPaymentTypes) {
    SCOPED_TRACE(static_cast<int>(type));
    EXPECT_TRUE(SelectSuggestion(autofill_agent_,
                                 SimpleFormSuggestion(u"card", type), @""));
  }

  RemoveWebFrame(web::kChildFakeFrameId);
}

// Tests that a bound suggestion whose `suggestion_delegate` has died fails
// closed instead of falling back to `_lastReceivedDelegate`.
TEST_F(AutofillAgentTest,
       DidSelectSuggestion_BoundSuggestionWithDeadDelegateFailsClosed) {
  const autofill::LocalFrameToken main_token = FrameTokenForId(kTestFrameId);
  const autofill::FormGlobalId main_form(main_token, FormRendererId(10));
  const autofill::FieldGlobalId main_field(main_token, FieldRendererId(20));

  // Populate `_lastReceived*` with a live delegate on the same frame.
  testing::StrictMock<autofill::MockAutofillSuggestionDelegate> live_delegate;
  EXPECT_CALL(live_delegate, DidAcceptSuggestion).Times(0);
  ShowPopupWithSuggestion(autofill_agent_, live_delegate, main_form,
                          main_field);

  // Create a bound suggestion whose own `suggestion_delegate` dies before
  // selection.
  FormSuggestionMetadata stale_metadata;
  {
    testing::StrictMock<autofill::MockAutofillSuggestionDelegate> dead_delegate;
    stale_metadata.suggestion_delegate = dead_delegate.GetWeakPtr();
    stale_metadata.form_id = main_form;
    stale_metadata.field_id = main_field;
  }
  ASSERT_FALSE(stale_metadata.suggestion_delegate);

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(SelectSuggestion(autofill_agent_,
                               BoundCreditCardSuggestion(stale_metadata),
                               base::SysUTF8ToNSString(kTestFrameId),
                               main_form.renderer_id, main_field.renderer_id));
  histogram_tester.ExpectUniqueSample(
      "Autofill.SuggestionAcceptedFailureReasonIOS",
      autofill::SuggestionAcceptedFailureReason::kDeadDelegate, 1);
}

// Tests that for a FormForest-flattened form (where `suggestion_delegate` and
// `form_id` belong to the live main frame, while `field_id` belongs to a child
// iframe), removing the child iframe causes `didSelectSuggestion:` to fail
// closed even though `suggestion_delegate` is still alive.
TEST_F(AutofillAgentTest,
       DidSelectSuggestion_FlattenedChildFrameDeathFailsClosed) {
  AddChildWebFrame();
  const autofill::FormGlobalId main_form(FrameTokenForId(kTestFrameId),
                                         FormRendererId(10));
  const autofill::FieldGlobalId child_field(
      FrameTokenForId(web::kChildFakeFrameId), FieldRendererId(20));

  testing::StrictMock<autofill::MockAutofillSuggestionDelegate> main_delegate;
  EXPECT_CALL(main_delegate, DidAcceptSuggestion).Times(0);

  FormSuggestionMetadata flattened_metadata;
  flattened_metadata.suggestion_delegate = main_delegate.GetWeakPtr();
  flattened_metadata.form_id = main_form;
  flattened_metadata.field_id = child_field;

  // Remove the child iframe while the main frame and `main_delegate` stay live.
  RemoveWebFrame(web::kChildFakeFrameId);

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(SelectSuggestion(autofill_agent_,
                               BoundCreditCardSuggestion(flattened_metadata),
                               base::SysUTF8ToNSString(web::kChildFakeFrameId),
                               main_form.renderer_id, child_field.renderer_id));
  histogram_tester.ExpectUniqueSample(
      "Autofill.SuggestionAcceptedFailureReasonIOS",
      autofill::SuggestionAcceptedFailureReason::kDeadFrame, 1);
}

// Tests that a non-payment suggestion with a non-empty `frameID` that
// mismatches `field_id.frame_token` fails closed and records `kFrameMismatch`.
TEST_F(AutofillAgentTest,
       DidSelectSuggestion_NonPaymentMismatchedFrameIdFailsClosed) {
  AddChildWebFrame(GURL("https://other.example.com"));
  const autofill::LocalFrameToken child_token =
      FrameTokenForId(web::kChildFakeFrameId);
  const autofill::FormGlobalId child_form(child_token, FormRendererId(30));
  const autofill::FieldGlobalId child_field(child_token, FieldRendererId(40));

  testing::StrictMock<autofill::MockAutofillSuggestionDelegate> mock_delegate;
  EXPECT_CALL(mock_delegate, DidAcceptSuggestion).Times(0);
  ShowPopupWithSuggestion(autofill_agent_, mock_delegate, child_form,
                          child_field, autofill::SuggestionType::kAddressEntry,
                          autofill::FillingProduct::kAddress, u"123 Main St");

  base::HistogramTester histogram_tester;
  FormSuggestion* unbound_suggestion = SimpleFormSuggestion(
      u"123 Main St", autofill::SuggestionType::kAddressEntry);
  EXPECT_TRUE(SelectSuggestion(autofill_agent_, unbound_suggestion,
                               base::SysUTF8ToNSString(kTestFrameId),
                               child_form.renderer_id,
                               child_field.renderer_id));
  histogram_tester.ExpectUniqueSample(
      "Autofill.SuggestionAcceptedFailureReasonIOS",
      autofill::SuggestionAcceptedFailureReason::kFrameMismatch, 1);
}

// Tests that removing an unrelated frame leaves `_lastReceived*` intact so
// selecting a suggestion for the still-live frame succeeds.
TEST_F(AutofillAgentTest,
       FrameBecameUnavailable_UnrelatedFrameKeepsLastReceivedState) {
  AddChildWebFrame(GURL("https://unrelated.example.com"));
  const autofill::LocalFrameToken main_token = FrameTokenForId(kTestFrameId);
  const autofill::FormGlobalId main_form(main_token, FormRendererId(10));
  const autofill::FieldGlobalId main_field(main_token, FieldRendererId(20));

  testing::StrictMock<autofill::MockAutofillSuggestionDelegate> mock_delegate;
  EXPECT_CALL(mock_delegate, DidAcceptSuggestion(testing::_, testing::_,
                                                 main_form, main_field))
      .Times(1);
  ShowPopupWithSuggestion(autofill_agent_, mock_delegate, main_form,
                          main_field);

  // Removing an unrelated child frame must not clear main-frame fallback state.
  RemoveWebFrame(web::kChildFakeFrameId);

  FormSuggestion* unbound_suggestion =
      SimpleFormSuggestion(u"card", autofill::SuggestionType::kCreditCardEntry);
  SelectSuggestion(autofill_agent_, unbound_suggestion,
                   base::SysUTF8ToNSString(kTestFrameId), main_form.renderer_id,
                   main_field.renderer_id);
}

// Tests that `frameBecameUnavailable:` clears `_pendingFormData` queued for
// that frame while the WebState is hidden, so `WasShown()` does not attempt to
// send fill data to the removed frame.
TEST_F(AutofillAgentTest, FrameBecameUnavailable_ClearsPendingFormData) {
  web::FakeWebFrame* raw_child_frame = AddChildWebFrame();

  std::vector<autofill::FormFieldData::FillData> fill_data;
  autofill::FormFieldData field;
  field.set_form_control_type(autofill::FormControlType::kInputText);
  field.set_name(u"number");
  field.set_value(u"4242");
  field.set_renderer_id(FieldRendererId(2));
  fill_data.push_back(autofill::FormFieldData::FillData(field));

  // WebState is hidden by default, so `fillData:inFrame:` queues
  // `_pendingFormData` for `raw_child_frame`.
  [autofill_agent_ fillData:fill_data
                    inFrame:raw_child_frame
             withActionType:autofill::mojom::FormActionType::kFill];

  // Removing the child frame must clear `_pendingFormData` so a newly added
  // frame with the same ID does not receive stale fill data on `WasShown`.
  RemoveWebFrame(web::kChildFakeFrameId);
  web::FakeWebFrame* raw_replacement_frame =
      AddChildWebFrame(GURL("https://other.example.com"));

  fake_web_state_.WasShown();

  EXPECT_TRUE(raw_replacement_frame->GetLastJavaScriptCall().empty());
}

// Tests that `frameBecameUnavailable:` resets `_lastQueriedFieldID` and invokes
// any pending `_suggestionsAvailableCompletion` with `NO` so callers do not
// stall.
TEST_F(AutofillAgentTest,
       FrameBecameUnavailable_ResetsLastQueriedFieldAndCompletesPendingQuery) {
  web::FakeWebFrame* raw_child_frame = AddChildWebFrame();

  AutofillDriverIOS* child_driver = AutofillDriverIOS::FromWebStateAndWebFrame(
      &fake_web_state_, raw_child_frame);
  ASSERT_NE(nullptr, child_driver);

  autofill::FormFieldData field;
  field.set_form_control_type(autofill::FormControlType::kInputText);
  field.set_name(u"card");
  field.set_renderer_id(FieldRendererId(7));
  field.set_is_focusable(true);
  field.set_host_frame(child_driver->GetFrameToken());

  autofill::FormData form;
  form.set_host_frame(child_driver->GetFrameToken());
  form.set_renderer_id(autofill::FormRendererId(3));
  field.set_host_form_id(form.renderer_id());
  form.set_fields({field});
  child_driver->FormsSeen({form}, {});

  const autofill::FieldGlobalId queried_field(child_driver->GetFrameToken(),
                                              field.renderer_id());

  __block BOOL completion_called = NO;
  __block BOOL completion_success = YES;
  [autofill_agent_
      queryAutofillForForm:form
           fieldIdentifier:field.renderer_id()
                      type:autofill::FormActivityParams::ActivityType::kFocus
                typedValue:@""
                     frame:raw_child_frame->AsWeakPtr()
                  webState:fake_web_state_.GetWeakPtr()
         completionHandler:^(BOOL success) {
           completion_called = YES;
           completion_success = success;
         }];

  EXPECT_TRUE([autofill_agent_ isLastQueriedField:queried_field]);
  EXPECT_FALSE(completion_called);

  RemoveWebFrame(web::kChildFakeFrameId);

  EXPECT_FALSE([autofill_agent_ isLastQueriedField:queried_field]);
  EXPECT_TRUE(completion_called);
  EXPECT_FALSE(completion_success);
}

// Tests that removing an unrelated frame leaves `_lastQueriedFieldID` intact
// and does not complete the in-flight query.
TEST_F(AutofillAgentTest,
       FrameBecameUnavailable_UnrelatedFrameKeepsLastQueriedField) {
  web::FakeWebFrame* raw_child_frame = AddChildWebFrame();
  AddChildWebFrame(GURL("https://unrelated.example.com"),
                   web::kChildFakeFrameId2);

  AutofillDriverIOS* child_driver = AutofillDriverIOS::FromWebStateAndWebFrame(
      &fake_web_state_, raw_child_frame);
  ASSERT_NE(nullptr, child_driver);

  autofill::FormFieldData field;
  field.set_form_control_type(autofill::FormControlType::kInputText);
  field.set_name(u"card");
  field.set_renderer_id(FieldRendererId(7));
  field.set_is_focusable(true);
  field.set_host_frame(child_driver->GetFrameToken());

  autofill::FormData form;
  form.set_host_frame(child_driver->GetFrameToken());
  form.set_renderer_id(autofill::FormRendererId(3));
  field.set_host_form_id(form.renderer_id());
  form.set_fields({field});
  child_driver->FormsSeen({form}, {});

  const autofill::FieldGlobalId queried_field(child_driver->GetFrameToken(),
                                              field.renderer_id());

  __block BOOL completion_called = NO;
  [autofill_agent_
      queryAutofillForForm:form
           fieldIdentifier:field.renderer_id()
                      type:autofill::FormActivityParams::ActivityType::kFocus
                typedValue:@""
                     frame:raw_child_frame->AsWeakPtr()
                  webState:fake_web_state_.GetWeakPtr()
         completionHandler:^(BOOL success) {
           completion_called = YES;
         }];

  EXPECT_TRUE([autofill_agent_ isLastQueriedField:queried_field]);
  EXPECT_FALSE(completion_called);

  RemoveWebFrame(web::kChildFakeFrameId2);

  EXPECT_TRUE([autofill_agent_ isLastQueriedField:queried_field]);
  EXPECT_FALSE(completion_called);
}

// Tests that a completion armed via `setPendingSuggestionHandledCompletion:`
// runs once JS form filling finishes, and is consumed after one fill.
TEST_F(AutofillAgentTest, SetPendingSuggestionHandledCompletion_RunsAfterFill) {
  base::Value result("{\"2\":\"test-username\"}");
  fake_main_frame_->AddJsResultForFunctionCall(&result, "autofill.fillForm");
  fake_web_state_.WasShown();

  __block int completion_count = 0;
  [autofill_agent_ setPendingSuggestionHandledCompletion:^{
    ++completion_count;
  }];

  [autofill_agent_ fillData:MinimalFormFieldDataForFilling()
                    inFrame:fake_main_frame_
             withActionType:autofill::mojom::FormActionType::kFill];
  web::test::WaitForBackgroundTasks();
  EXPECT_EQ(1, completion_count);

  // A subsequent fill must not re-invoke the already-consumed completion.
  [autofill_agent_ fillData:MinimalFormFieldDataForFilling()
                    inFrame:fake_main_frame_
             withActionType:autofill::mojom::FormActionType::kFill];
  web::test::WaitForBackgroundTasks();
  EXPECT_EQ(1, completion_count);
}

// Tests that a completion armed via `setPendingSuggestionHandledCompletion:`
// runs once JS single-field filling finishes.
TEST_F(AutofillAgentTest,
       SetPendingSuggestionHandledCompletion_RunsAfterFillSpecificFormField) {
  base::Value result(true);
  fake_main_frame_->AddJsResultForFunctionCall(
      &result, "autofill.fillSpecificFormField");
  fake_web_state_.WasShown();

  __block BOOL completion_called = NO;
  [autofill_agent_ setPendingSuggestionHandledCompletion:^{
    completion_called = YES;
  }];

  [autofill_agent_
      fillSpecificFormField:FieldRendererId(2)
                  withValue:u"test-username"
                 actionType:autofill::mojom::FieldActionType::kReplaceAll
                    inFrame:fake_main_frame_];
  web::test::WaitForBackgroundTasks();
  EXPECT_TRUE(completion_called);
}

// Tests that passing `nil` to `setPendingSuggestionHandledCompletion:` clears a
// previously armed completion so subsequent fills do not invoke it.
TEST_F(AutofillAgentTest,
       SetPendingSuggestionHandledCompletion_ClearedWithNilDoesNotRun) {
  base::Value result("{\"2\":\"test-username\"}");
  fake_main_frame_->AddJsResultForFunctionCall(&result, "autofill.fillForm");
  fake_web_state_.WasShown();

  __block BOOL completion_called = NO;
  [autofill_agent_ setPendingSuggestionHandledCompletion:^{
    completion_called = YES;
  }];
  [autofill_agent_ setPendingSuggestionHandledCompletion:nil];

  [autofill_agent_ fillData:MinimalFormFieldDataForFilling()
                    inFrame:fake_main_frame_
             withActionType:autofill::mojom::FormActionType::kFill];
  web::test::WaitForBackgroundTasks();
  EXPECT_FALSE(completion_called);
}

// Tests that removing the target frame of a pending hidden-WebState fill runs
// the armed completion under the BAM suggestion flow so callers do not stall.
TEST_F(AutofillAgentTest,
       SetPendingSuggestionHandledCompletion_RunsWhenPendingFrameRemoved) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kAutofillSuggestionPipelineIOS,
      {{kAutofillSuggestionPipelineStageParamName, "1"}});

  web::FakeWebFrame* raw_child_frame = AddChildWebFrame();

  __block BOOL completion_called = NO;
  [autofill_agent_ setPendingSuggestionHandledCompletion:^{
    completion_called = YES;
  }];

  // WebState is hidden by default, so `fillData:` queues `_pendingFormData`.
  [autofill_agent_ fillData:MinimalFormFieldDataForFilling()
                    inFrame:raw_child_frame
             withActionType:autofill::mojom::FormActionType::kFill];
  EXPECT_FALSE(completion_called);

  RemoveWebFrame(web::kChildFakeFrameId);
  EXPECT_TRUE(completion_called);
}

// Tests that destroying the WebState invokes an armed completion under the BAM
// suggestion flow so callers do not stall.
TEST_F(AutofillAgentTest,
       PendingSuggestionHandledCompletionRunsOnWebStateDestroyed) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kAutofillSuggestionPipelineIOS,
      {{kAutofillSuggestionPipelineStageParamName, "1"}});

  auto local_web_state = std::make_unique<web::FakeWebState>();
  local_web_state->SetBrowserState(GetBrowserState());
  for (auto content_world : {web::ContentWorld::kIsolatedWorld,
                             web::ContentWorld::kPageContentWorld}) {
    local_web_state->SetWebFramesManager(
        content_world, std::make_unique<web::FakeWebFramesManager>());
  }
  AutofillAgent* local_agent =
      [[AutofillAgent alloc] initWithPrefService:prefs_.get()
                                        webState:local_web_state.get()];

  __block BOOL completion_called = NO;
  [local_agent setPendingSuggestionHandledCompletion:^{
    completion_called = YES;
  }];
  EXPECT_FALSE(completion_called);

  local_web_state.reset();
  EXPECT_TRUE(completion_called);
}

// Tests that showing the WebState runs and clears an armed completion under the
// BAM suggestion flow when the pending fill's frame driver has been deleted.
TEST_F(AutofillAgentTest,
       SetPendingSuggestionHandledCompletion_RunsOnWasShownWhenDriverMissing) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kAutofillSuggestionPipelineIOS,
      {{kAutofillSuggestionPipelineStageParamName, "1"}});

  ASSERT_FALSE(fake_web_state_.IsVisible());

  __block int completion_count = 0;
  [autofill_agent_ setPendingSuggestionHandledCompletion:^{
    ++completion_count;
  }];

  [autofill_agent_ fillData:MinimalFormFieldDataForFilling()
                    inFrame:fake_main_frame_
             withActionType:autofill::mojom::FormActionType::kFill];
  client_->GetAutofillDriverFactory().DeleteDriver(
      fake_main_frame_->GetFrameId());
  ASSERT_EQ(nullptr, AutofillDriverIOS::FromWebStateAndWebFrame(
                         &fake_web_state_, fake_main_frame_));
  EXPECT_EQ(0, completion_count);

  fake_main_frame_->ClearJavaScriptCallHistory();
  fake_web_state_.WasShown();
  EXPECT_EQ(1, completion_count);
  EXPECT_TRUE(fake_main_frame_->GetLastJavaScriptCall().empty());

  // Showing again must not re-invoke the already-cleared completion.
  fake_web_state_.WasHidden();
  fake_web_state_.WasShown();
  EXPECT_EQ(1, completion_count);
}

// Tests that pending-frame removal, missing-driver WasShown, and WebState
// destruction do not flush an armed completion when the BAM suggestion flow is
// disabled.
TEST_F(AutofillAgentTest,
       SetPendingSuggestionHandledCompletion_DoesNotFlushWhenBAMFlowDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kAutofillSuggestionPipelineIOS);

  __block int completion_count = 0;
  web::FakeWebFrame* raw_child_frame = AddChildWebFrame();
  [autofill_agent_ setPendingSuggestionHandledCompletion:^{
    ++completion_count;
  }];
  [autofill_agent_ fillData:MinimalFormFieldDataForFilling()
                    inFrame:raw_child_frame
             withActionType:autofill::mojom::FormActionType::kFill];
  RemoveWebFrame(web::kChildFakeFrameId);
  EXPECT_EQ(0, completion_count);

  // Queue on main frame, delete its driver, and show the WebState.
  [autofill_agent_ fillData:MinimalFormFieldDataForFilling()
                    inFrame:fake_main_frame_
             withActionType:autofill::mojom::FormActionType::kFill];
  client_->GetAutofillDriverFactory().DeleteDriver(
      fake_main_frame_->GetFrameId());
  ASSERT_EQ(nullptr, AutofillDriverIOS::FromWebStateAndWebFrame(
                         &fake_web_state_, fake_main_frame_));
  fake_web_state_.WasShown();
  EXPECT_EQ(0, completion_count);

  // Destroy a separate WebState with an armed completion.
  auto local_web_state = std::make_unique<web::FakeWebState>();
  local_web_state->SetBrowserState(GetBrowserState());
  for (auto content_world : {web::ContentWorld::kIsolatedWorld,
                             web::ContentWorld::kPageContentWorld}) {
    local_web_state->SetWebFramesManager(
        content_world, std::make_unique<web::FakeWebFramesManager>());
  }
  AutofillAgent* local_agent =
      [[AutofillAgent alloc] initWithPrefService:prefs_.get()
                                        webState:local_web_state.get()];
  [local_agent setPendingSuggestionHandledCompletion:^{
    ++completion_count;
  }];
  local_web_state.reset();
  EXPECT_EQ(0, completion_count);
}

// Tests that main-frame processing resets pending fill data and clears an armed
// completion without running it.
TEST_F(
    AutofillAgentTest,
    SetPendingSuggestionHandledCompletion_ClearsWithoutRunningOnMainFrameProcessFrame) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      kAutofillSuggestionPipelineIOS,
      {{kAutofillSuggestionPipelineStageParamName, "1"}});

  ASSERT_FALSE(fake_web_state_.IsVisible());
  AutofillDriverIOS* main_driver = AutofillDriverIOS::FromWebStateAndWebFrame(
      &fake_web_state_, fake_main_frame_);
  ASSERT_NE(nullptr, main_driver);
  ASSERT_FALSE(main_driver->is_processed());

  __block int completion_count = 0;
  [autofill_agent_ setPendingSuggestionHandledCompletion:^{
    ++completion_count;
  }];

  [autofill_agent_ fillData:MinimalFormFieldDataForFilling()
                    inFrame:fake_main_frame_
             withActionType:autofill::mojom::FormActionType::kFill];
  EXPECT_EQ(0, completion_count);

  fake_web_state_.OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_TRUE(main_driver->is_processed());
  EXPECT_EQ(0, completion_count);

  // Both `_pendingFormData` and `_suggestionHandledCompletion` were cleared, so
  // showing the WebState and performing a subsequent fill must not invoke the
  // completion.
  fake_main_frame_->ClearJavaScriptCallHistory();
  fake_web_state_.WasShown();
  EXPECT_TRUE(fake_main_frame_->GetLastJavaScriptCall().empty());
  EXPECT_EQ(0, completion_count);

  base::Value result("{\"2\":\"test-username\"}");
  fake_main_frame_->AddJsResultForFunctionCall(&result, "autofill.fillForm");
  [autofill_agent_ fillData:MinimalFormFieldDataForFilling()
                    inFrame:fake_main_frame_
             withActionType:autofill::mojom::FormActionType::kFill];
  web::test::WaitForBackgroundTasks();
  EXPECT_EQ(0, completion_count);
}

// Test fixture for the form activity that `AutofillAgent` reports to
// `BrowserAutofillManager`.
class AutofillAgentFormActivityTest : public AutofillAgentTest {
 public:
  void SetUp() override {
    AutofillAgentTest::SetUp();
    // The injector needs the `AutofillClientIOS` and the main frame, which
    // `AutofillAgentTest::SetUp()` creates.
    injector_.emplace(&fake_web_state_);
    // `AutofillAgent` ignores form activity in frames that it hasn't processed.
    main_frame_driver().set_processed(true);
  }

  AutofillDriverIOS& main_frame_driver() {
    return CHECK_DEREF(AutofillDriverIOS::FromWebStateAndWebFrame(
        &fake_web_state_, fake_main_frame_));
  }

  MockAutofillManager& main_frame_manager() {
    return CHECK_DEREF(injector_->GetForMainFrame());
  }

  // Returns the global ID of the field described by
  // `ExtractedFormWithFieldJson()`.
  autofill::FieldGlobalId field_id() {
    return {main_frame_driver().GetFrameToken(),
            FieldRendererId(kTestFieldRendererId)};
  }

  // Registers a form activity of `type` in the main frame, in the field of
  // `field_type` described by `ExtractedFormWithFieldJson(form_control_type)`,
  // which form extraction in the main frame then returns.
  void RegisterFormActivity(ActivityType type,
                            FieldType field_type,
                            std::string_view form_control_type,
                            bool has_user_gesture) {
    extracted_forms_ =
        base::Value(ExtractedFormWithFieldJson(form_control_type));
    fake_main_frame_->AddJsResultForFunctionCall(&extracted_forms_,
                                                 kExtractFormsFunction);

    autofill::FormActivityParams params;
    params.frame_id = kTestFrameId;
    params.form_name = kTestFormName;
    params.form_renderer_id = FormRendererId(1);
    params.field_identifier = "field";
    params.field_renderer_id = FieldRendererId(kTestFieldRendererId);
    params.field_type = field_type;
    params.type = type;
    params.has_user_gesture = has_user_gesture;
    autofill::TestFormActivityTabHelper(&fake_web_state_)
        .FormActivityRegistered(fake_main_frame_, params);
  }

 private:
  // Result of form extraction in the main frame, which `FakeWebFrame` points
  // to.
  base::Value extracted_forms_;
  std::optional<autofill::TestAutofillManagerInjectorIOS<
      testing::NiceMock<MockAutofillManager>>>
      injector_;
};

// Tests that 'change' events in text fields are not reported to
// `BrowserAutofillManager`, which already got the 'input' events before them.
TEST_F(AutofillAgentFormActivityTest, ChangeInTextFieldNotReported) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionIframesIos);
  EXPECT_CALL(main_frame_manager(), OnTextFieldValueChanged).Times(0);

  RegisterFormActivity(ActivityType::kChange, FieldType::kText, "text",
                       /*has_user_gesture=*/true);
  web::test::WaitForBackgroundTasks();
}

// Tests that 'input' events in fields that aren't text fields, such as date
// fields, are not reported to `BrowserAutofillManager`.
TEST_F(AutofillAgentFormActivityTest, InputInDateFieldNotReported) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionIframesIos);
  EXPECT_CALL(main_frame_manager(), OnTextFieldValueChanged).Times(0);

  RegisterFormActivity(ActivityType::kInput, FieldType::kDate, "date",
                       /*has_user_gesture=*/true);
  web::test::WaitForBackgroundTasks();
}

// Tests that 'input' events in <select> fields are not reported.
TEST_F(AutofillAgentFormActivityTest, InputInSelectFieldNotReported) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionIframesIos);
  EXPECT_CALL(main_frame_manager(), OnTextFieldValueChanged).Times(0);
  EXPECT_CALL(main_frame_manager(), OnSelectControlSelectionChanged).Times(0);

  RegisterFormActivity(ActivityType::kInput, FieldType::kSelectOne,
                       "select-one", /*has_user_gesture=*/true);
  web::test::WaitForBackgroundTasks();
}

// Tests that <select> changes are reported if the feature is enabled.
TEST_F(AutofillAgentFormActivityTest,
       SelectionChangeReportedWithFeatureEnabled) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionIframesIos);
  base::test::TestFuture<void> selection_changed;
  EXPECT_CALL(main_frame_manager(), OnSelectControlSelectionChanged(
                                        testing::_, field_id(), testing::_))
      .WillOnce(base::test::RunOnceClosure(selection_changed.GetCallback()));
  EXPECT_CALL(main_frame_manager(), OnTextFieldValueChanged).Times(0);

  RegisterFormActivity(ActivityType::kChange, FieldType::kSelectOne,
                       "select-one", /*has_user_gesture=*/true);

  EXPECT_TRUE(selection_changed.Wait());
}

// Tests that <select> changes are not reported if the feature is disabled.
TEST_F(AutofillAgentFormActivityTest,
       SelectionChangeNotReportedWithFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kAutofillSubmissionDetectionIframesIos);
  EXPECT_CALL(main_frame_manager(), OnTextFieldValueChanged).Times(0);
  EXPECT_CALL(main_frame_manager(), OnSelectControlSelectionChanged).Times(0);

  RegisterFormActivity(ActivityType::kChange, FieldType::kSelectOne,
                       "select-one", /*has_user_gesture=*/true);
  web::test::WaitForBackgroundTasks();
}

// Tests that <select> changes without a user gesture are not reported.
TEST_F(AutofillAgentFormActivityTest,
       SelectionChangeWithoutUserGestureNotReported) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionIframesIos);
  EXPECT_CALL(main_frame_manager(), OnTextFieldValueChanged).Times(0);
  EXPECT_CALL(main_frame_manager(), OnSelectControlSelectionChanged).Times(0);

  RegisterFormActivity(ActivityType::kChange, FieldType::kSelectOne,
                       "select-one", /*has_user_gesture=*/false);
  web::test::WaitForBackgroundTasks();
}

// Tests that a `form.removal` message only reporting the last interacted form
// as hidden triggers a submission detection.
TEST_F(AutofillAgentFormActivityTest, HiddenLastInteractedFormSubmitted) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionHiddenFormsIos);
  base::test::TestFuture<void> text_field_value_changed;
  EXPECT_CALL(main_frame_manager(), OnTextFieldValueChanged)
      .WillOnce(
          base::test::RunOnceClosure(text_field_value_changed.GetCallback()));
  RegisterFormActivity(ActivityType::kInput, FieldType::kText, "text",
                       /*has_user_gesture=*/true);
  ASSERT_TRUE(text_field_value_changed.Wait());

  base::test::TestFuture<void> form_submitted;
  EXPECT_CALL(main_frame_manager(),
              OnFormSubmitted(testing::_,
                              autofill::mojom::SubmissionSource::XHR_SUCCEEDED,
                              testing::_))
      .WillOnce(base::test::RunOnceClosure(form_submitted.GetCallback()));
  autofill::FormRemovalParams params;
  params.frame_id = kTestFrameId;
  params.hidden_forms = {FormRendererId(1)};
  autofill::TestFormActivityTabHelper(&fake_web_state_)
      .FormRemovalRegistered(fake_main_frame_, params);

  EXPECT_TRUE(form_submitted.Wait());
}

// Test fixture for 'input' events in "text" and "password" fields.
class AutofillAgentTextFieldInputTest
    : public AutofillAgentFormActivityTest,
      public testing::WithParamInterface<FieldTypeTestParam> {};

// Tests that 'input' events in "text" and "password" fields are reported to
// `BrowserAutofillManager`, even if `kAutofillSubmissionDetectionIframesIos` is
// disabled.
TEST_P(AutofillAgentTextFieldInputTest, ReportedWithFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kAutofillSubmissionDetectionIframesIos);
  base::test::TestFuture<void> text_field_value_changed;
  EXPECT_CALL(
      main_frame_manager(),
      OnTextFieldValueChanged(testing::_, field_id(), testing::_, testing::_))
      .WillOnce(
          base::test::RunOnceClosure(text_field_value_changed.GetCallback()));

  RegisterFormActivity(ActivityType::kInput, GetParam().field_type,
                       GetParam().form_control_type,
                       /*has_user_gesture=*/true);

  EXPECT_TRUE(text_field_value_changed.Wait());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    AutofillAgentTextFieldInputTest,
    testing::Values(FieldTypeTestParam{FieldType::kText, "text"},
                    FieldTypeTestParam{FieldType::kObfuscated, "password"}),
    FieldTypeTestParamName);

// Test fixture for 'input' events in text fields other than "text" and
// "password" fields.
class AutofillAgentOtherTextFieldInputTest
    : public AutofillAgentFormActivityTest,
      public testing::WithParamInterface<FieldTypeTestParam> {};

// Tests that 'input' events in tel, number, email, search and url fields are
// reported to `BrowserAutofillManager` if
// `kAutofillSubmissionDetectionIframesIos` is enabled.
TEST_P(AutofillAgentOtherTextFieldInputTest, ReportedWithFeatureEnabled) {
  base::test::ScopedFeatureList feature_list(
      kAutofillSubmissionDetectionIframesIos);
  base::test::TestFuture<void> text_field_value_changed;
  EXPECT_CALL(
      main_frame_manager(),
      OnTextFieldValueChanged(testing::_, field_id(), testing::_, testing::_))
      .WillOnce(
          base::test::RunOnceClosure(text_field_value_changed.GetCallback()));

  RegisterFormActivity(ActivityType::kInput, GetParam().field_type,
                       GetParam().form_control_type,
                       /*has_user_gesture=*/true);

  EXPECT_TRUE(text_field_value_changed.Wait());
}

// Tests that 'input' events in tel, number, email, search and url fields are
// not reported to `BrowserAutofillManager` if
// `kAutofillSubmissionDetectionIframesIos` is disabled.
TEST_P(AutofillAgentOtherTextFieldInputTest, NotReportedWithFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kAutofillSubmissionDetectionIframesIos);
  EXPECT_CALL(main_frame_manager(), OnTextFieldValueChanged).Times(0);

  RegisterFormActivity(ActivityType::kInput, GetParam().field_type,
                       GetParam().form_control_type,
                       /*has_user_gesture=*/true);
  web::test::WaitForBackgroundTasks();
}

INSTANTIATE_TEST_SUITE_P(
    All,
    AutofillAgentOtherTextFieldInputTest,
    testing::Values(FieldTypeTestParam{FieldType::kEmail, "email"},
                    FieldTypeTestParam{FieldType::kNumber, "number"},
                    FieldTypeTestParam{FieldType::kSearch, "search"},
                    FieldTypeTestParam{FieldType::kTel, "tel"},
                    FieldTypeTestParam{FieldType::kUrl, "url"}),
    FieldTypeTestParamName);
