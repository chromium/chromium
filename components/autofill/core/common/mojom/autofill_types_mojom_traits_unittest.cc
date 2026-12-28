// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gtest_util.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/common/autocomplete_parsing_util.h"
#include "components/autofill/core/common/autofill_clock.h"
#include "components/autofill/core/common/autofill_constants.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/email_verification_params.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/autofill/core/common/html_field_types.h"
#include "components/autofill/core/common/mojom/autofill_types.mojom.h"
#include "components/autofill/core/common/mojom/test_autofill_types.mojom.h"
#include "components/autofill/core/common/password_form_fill_data.h"
#include "components/autofill/core/common/password_generation_util.h"
#include "components/autofill/core/common/signatures.h"
#include "components/autofill/core/common/unique_ids.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace autofill {
namespace {

using ::autofill::test::FormDataEq;
using ::autofill::test::FormFieldDataEq;
using ::autofill::test::WithoutUnserializedData;

const std::vector<const char*> kOptions = {"Option1", "Option2", "Option3",
                                           "Option4"};

void CreateTestFieldDataPredictions(const std::string& signature,
                                    FormFieldDataPredictions* field_predict) {
  field_predict->host_form_signature = "TestHostFormSignature";
  field_predict->host_form_structural_signature =
      "TestHostFormStructuralSignature";
  field_predict->signature = signature;
  field_predict->heuristic_type = "TestHeuristicType";
  field_predict->server_type = "TestServerType";
  field_predict->html_type = "TestHtmlType";
  field_predict->overall_type = "TestOverallType";
  field_predict->format_string = "TestFormatString";
  field_predict->parseable_name = "TestParseableName";
  field_predict->section = "TestSection";
  field_predict->rank = 0;
  field_predict->rank_in_signature_group = 1;
  field_predict->rank_in_host_form = 2;
  field_predict->rank_in_host_form_signature_group = 3;
  field_predict->did_trigger_javascript_autofill = true;
}

void CreateTestPasswordFormFillData(PasswordFormFillData* fill_data) {
  fill_data->form_renderer_id = autofill::FormRendererId(1234);
  fill_data->url = GURL("https://foo.com/");
  fill_data->preferred_login.username_value = u"TestUsernameFieldValue";
  fill_data->username_element_renderer_id = test::MakeFieldRendererId();
  fill_data->preferred_login.password_value = u"TestPasswordFieldValue";
  fill_data->password_element_renderer_id = test::MakeFieldRendererId();
  fill_data->preferred_login.realm = "https://foo.com/";
  fill_data->preferred_login.uses_account_store = true;

  PasswordAndMetadata pr;
  pr.password_value = u"Tom_Password";
  pr.realm = "https://foo.com/";
  pr.uses_account_store = false;
  pr.username_value = u"Tom";
  fill_data->additional_logins.push_back(pr);
  pr.password_value = u"Jerry_Password";
  pr.realm = "https://bar.com/";
  pr.uses_account_store = true;
  pr.username_value = u"Jerry";
  fill_data->additional_logins.push_back(pr);

  fill_data->wait_for_username = true;
  fill_data->has_omitted_credentials = true;
}

void CreatePasswordGenerationUIData(
    password_generation::PasswordGenerationUIData* data) {
  data->bounds = gfx::RectF(1, 1, 200, 100);
  data->max_length = 20;
  data->generation_element = u"generation_element";
  data->text_direction = base::i18n::RIGHT_TO_LEFT;
  data->is_generation_element_password_type = false;
  data->form_data = test::CreateTestAddressFormData();
}

void CreateTriggeringField(TriggeringField* data) {
  data->element_id = {.frame_token = LocalFrameToken(),
                      .renderer_id = FieldRendererId(123)};
  data->trigger_source =
      AutofillSuggestionTriggerSource::kFormControlElementClicked;
  data->text_direction = base::i18n::RIGHT_TO_LEFT;
  data->typed_username = u"username";
  data->show_webauthn_credentials = true;
  data->show_identity_credentials = true;
}

void CreatePasswordSuggestionRequest(PasswordSuggestionRequest* data) {
  CreateTriggeringField(&data->field);
  data->form_data = test::CreateTestAddressFormData();
  data->username_field_id = data->form_data.fields()[0].global_id();
  data->password_field_id = data->form_data.fields()[1].global_id();
}

void CheckEqualPasswordFormFillData(const PasswordFormFillData& expected,
                                    const PasswordFormFillData& actual) {
  EXPECT_EQ(expected.form_renderer_id, actual.form_renderer_id);
  EXPECT_EQ(expected.username_element_renderer_id,
            actual.username_element_renderer_id);
  EXPECT_EQ(expected.password_element_renderer_id,
            actual.password_element_renderer_id);
  EXPECT_EQ(expected.preferred_login, actual.preferred_login);
  EXPECT_EQ(expected.additional_logins, actual.additional_logins);
  EXPECT_EQ(expected.wait_for_username, actual.wait_for_username);
  EXPECT_EQ(expected.has_omitted_credentials, actual.has_omitted_credentials);
}

void CheckEqualPassPasswordGenerationUIData(
    const password_generation::PasswordGenerationUIData& expected,
    const password_generation::PasswordGenerationUIData& actual) {
  EXPECT_EQ(expected.bounds, actual.bounds);
  EXPECT_EQ(expected.max_length, actual.max_length);
  EXPECT_EQ(expected.generation_element, actual.generation_element);
  EXPECT_EQ(expected.is_generation_element_password_type,
            actual.is_generation_element_password_type);
  EXPECT_EQ(expected.text_direction, actual.text_direction);
  EXPECT_THAT(WithoutUnserializedData(expected.form_data),
              FormDataEq(WithoutUnserializedData(actual.form_data)));
}

void CheckEqualTriggeringField(const TriggeringField& expected,
                               const TriggeringField& actual) {
  EXPECT_EQ(expected.element_id, actual.element_id);
  EXPECT_EQ(expected.trigger_source, actual.trigger_source);
  EXPECT_EQ(expected.text_direction, actual.text_direction);
  EXPECT_EQ(expected.typed_username, actual.typed_username);
  EXPECT_EQ(expected.show_webauthn_credentials,
            actual.show_webauthn_credentials);
  EXPECT_EQ(expected.show_identity_credentials,
            actual.show_identity_credentials);
  EXPECT_EQ(expected.bounds, actual.bounds);
}

void CheckEqualPasswordSuggestionRequest(
    const PasswordSuggestionRequest& expected,
    const PasswordSuggestionRequest& actual) {
  CheckEqualTriggeringField(expected.field, actual.field);
  EXPECT_THAT(WithoutUnserializedData(expected.form_data),
              FormDataEq(WithoutUnserializedData(actual.form_data)));
  EXPECT_TRUE(actual.username_field_id.frame_token.is_empty());
  EXPECT_TRUE(actual.password_field_id.frame_token.is_empty());
  EXPECT_EQ(expected.username_field_id.renderer_id,
            actual.username_field_id.renderer_id);
  EXPECT_EQ(expected.password_field_id.renderer_id,
            actual.password_field_id.renderer_id);
}

class AutofillTypeTraitsTestImpl : public testing::Test,
                                   public mojom::TypeTraitsTest {
 public:
  AutofillTypeTraitsTestImpl() = default;

  mojo::PendingRemote<mojom::TypeTraitsTest> GetTypeTraitsTestRemote() {
    mojo::PendingRemote<mojom::TypeTraitsTest> remote;
    receivers_.Add(this, remote.InitWithNewPipeAndPassReceiver());
    return remote;
  }

  // mojom::TypeTraitsTest:
  void PassFormData(const FormData& s, PassFormDataCallback callback) override {
    std::move(callback).Run(s);
  }

  void PassFormFieldData(const FormFieldData& s,
                         PassFormFieldDataCallback callback) override {
    std::move(callback).Run(s);
  }

  void PassFormDataPredictions(
      const FormDataPredictions& s,
      PassFormDataPredictionsCallback callback) override {
    std::move(callback).Run(s);
  }

  void PassFormFieldDataPredictions(
      const FormFieldDataPredictions& s,
      PassFormFieldDataPredictionsCallback callback) override {
    std::move(callback).Run(s);
  }

  void PassPasswordFormFillData(
      const PasswordFormFillData& s,
      PassPasswordFormFillDataCallback callback) override {
    std::move(callback).Run(s);
  }

  void PassPasswordFormGenerationData(
      const PasswordFormGenerationData& s,
      PassPasswordFormGenerationDataCallback callback) override {
    std::move(callback).Run(s);
  }

  void PassPasswordGenerationUIData(
      const password_generation::PasswordGenerationUIData& s,
      PassPasswordGenerationUIDataCallback callback) override {
    std::move(callback).Run(s);
  }

  void PassPasswordSuggestionRequest(
      const PasswordSuggestionRequest& s,
      PassPasswordSuggestionRequestCallback callback) override {
    std::move(callback).Run(s);
  }

 private:
  base::test::TaskEnvironment task_environment_;
  test::AutofillUnitTestEnvironment autofill_test_environment_;

  mojo::ReceiverSet<TypeTraitsTest> receivers_;
};

void ExpectFormFieldData(const FormFieldData& expected,
                         base::OnceClosure closure,
                         const FormFieldData& passed) {
  EXPECT_TRUE(passed.host_frame().is_empty());
  EXPECT_THAT(WithoutUnserializedData(expected),
              FormFieldDataEq(WithoutUnserializedData(passed)));
  std::move(closure).Run();
}

void ExpectFormData(const FormData& expected,
                    base::OnceClosure closure,
                    const FormData& passed) {
  EXPECT_TRUE(passed.host_frame().is_empty());
  EXPECT_THAT(WithoutUnserializedData(expected),
              FormDataEq(WithoutUnserializedData(passed)));
  std::move(closure).Run();
}

void ExpectFormFieldDataPredictions(const FormFieldDataPredictions& expected,
                                    base::OnceClosure closure,
                                    const FormFieldDataPredictions& passed) {
  EXPECT_EQ(expected, passed);
  std::move(closure).Run();
}

void ExpectFormDataPredictions(FormDataPredictions expected,
                               base::OnceClosure closure,
                               const FormDataPredictions& passed) {
  expected.data = WithoutUnserializedData(expected.data);
  EXPECT_EQ(expected, passed);
  std::move(closure).Run();
}

void ExpectPasswordFormFillData(const PasswordFormFillData& expected,
                                base::OnceClosure closure,
                                const PasswordFormFillData& passed) {
  CheckEqualPasswordFormFillData(expected, passed);
  std::move(closure).Run();
}

void ExpectPasswordFormGenerationData(
    const PasswordFormGenerationData& expected,
    base::OnceClosure closure,
    const PasswordFormGenerationData& passed) {
  EXPECT_EQ(expected.new_password_renderer_id, passed.new_password_renderer_id);
  EXPECT_EQ(expected.confirmation_password_renderer_id,
            passed.confirmation_password_renderer_id);
  std::move(closure).Run();
}

void ExpectPasswordGenerationUIData(
    const password_generation::PasswordGenerationUIData& expected,
    base::OnceClosure closure,
    const password_generation::PasswordGenerationUIData& passed) {
  CheckEqualPassPasswordGenerationUIData(expected, passed);
  std::move(closure).Run();
}

void ExpectPasswordSuggestionRequest(const PasswordSuggestionRequest& expected,
                                     base::OnceClosure closure,
                                     const PasswordSuggestionRequest& passed) {
  CheckEqualPasswordSuggestionRequest(expected, passed);
  std::move(closure).Run();
}

TEST_F(AutofillTypeTraitsTestImpl, PassFormFieldData) {
  FormFieldData input = test::CreateTestSelectField(
      "TestLabel", "TestName", "TestValue", kOptions, kOptions);
  // Set other attributes to check if they are passed correctly.
  input.set_host_frame(test::MakeLocalFrameToken());
  input.set_name(u"name");
  input.set_id_attribute(u"id");
  input.set_name_attribute(u"name");
  input.set_value(u"value");
  input.set_form_control_type(FormControlType::kInputText);
  input.set_autocomplete_attribute("on");
  input.set_parsed_autocomplete(
      AutocompleteParsingResult{.section = "autocomplete_section",
                                .mode = HtmlFieldMode::kShipping,
                                .field_type = HtmlFieldType::kAddressLine1});
  input.set_pattern(u"a pattern");
  input.set_placeholder(u"placeholder");
  input.set_css_classes(u"class1");
  input.set_aria_label(u"aria label");
  input.set_aria_description(u"aria description");
  input.set_renderer_id(FieldRendererId(1234));
  input.set_host_form_id(FormRendererId(123));
  input.set_max_length(12345);
  input.set_is_autofilled_according_to_renderer(true);
  input.set_should_autocomplete(true);
  input.set_role(FormFieldData::RoleAttribute::kPresentation);
  input.set_text_direction(base::i18n::RIGHT_TO_LEFT);
  input.set_properties_mask(FieldPropertiesFlags::kHadFocus);
  input.set_user_input(u"TestTypedValue");
  input.set_bounds(gfx::RectF(1, 2, 10, 100));

  EXPECT_FALSE(input.host_frame().is_empty());
  base::RunLoop loop;
  mojo::Remote<mojom::TypeTraitsTest> remote(GetTypeTraitsTestRemote());
  remote->PassFormFieldData(
      input, base::BindOnce(&ExpectFormFieldData, input, loop.QuitClosure()));
  loop.Run();
}

TEST_F(AutofillTypeTraitsTestImpl, PassDataListFormFieldData) {
  // Basically copied from PassFormFieldData and replaced Select with Datalist.
  FormFieldData input = test::CreateTestDatalistField(
      "DatalistLabel", "DatalistName", "DatalistValue", kOptions, kOptions);
  // Set other attributes to check if they are passed correctly.
  input.set_host_frame(test::MakeLocalFrameToken());
  input.set_renderer_id(FieldRendererId(1234));
  input.set_id_attribute(u"id");
  input.set_name_attribute(u"name");
  input.set_autocomplete_attribute("on");
  input.set_parsed_autocomplete(std::nullopt);
  input.set_pattern(u"a pattern");
  input.set_placeholder(u"placeholder");
  input.set_css_classes(u"class1");
  input.set_aria_label(u"aria label");
  input.set_aria_description(u"aria description");
  input.set_max_length(12345);
  input.set_is_autofilled_according_to_renderer(true);
  input.set_should_autocomplete(true);
  input.set_role(FormFieldData::RoleAttribute::kPresentation);
  input.set_text_direction(base::i18n::RIGHT_TO_LEFT);
  input.set_properties_mask(FieldPropertiesFlags::kHadFocus);
  input.set_user_input(u"TestTypedValue");
  input.set_bounds(gfx::RectF(1, 2, 10, 100));

  EXPECT_FALSE(input.host_frame().is_empty());
  base::RunLoop loop;
  mojo::Remote<mojom::TypeTraitsTest> remote(GetTypeTraitsTestRemote());
  remote->PassFormFieldData(
      input, base::BindOnce(&ExpectFormFieldData, input, loop.QuitClosure()));
  loop.Run();
}

TEST_F(AutofillTypeTraitsTestImpl, PassFormData) {
  FormData input = test::CreateTestAddressFormData();
  input.set_username_predictions({autofill::FieldRendererId(1),
                                  autofill::FieldRendererId(13),
                                  autofill::FieldRendererId(2)});
  std::vector<ButtonTitleInfo> button_titles = input.button_titles();
  button_titles.emplace_back(
      u"Sign-up", mojom::ButtonTitleType::BUTTON_ELEMENT_SUBMIT_TYPE);
  input.set_button_titles(std::move(button_titles));

  EXPECT_FALSE(input.host_frame().is_empty());
  base::RunLoop loop;
  mojo::Remote<mojom::TypeTraitsTest> remote(GetTypeTraitsTestRemote());
  remote->PassFormData(
      input, base::BindOnce(&ExpectFormData, input, loop.QuitClosure()));
  loop.Run();
}

TEST_F(AutofillTypeTraitsTestImpl, PassFormFieldDataPredictions) {
  FormFieldDataPredictions input;
  CreateTestFieldDataPredictions("TestSignature", &input);

  base::RunLoop loop;
  mojo::Remote<mojom::TypeTraitsTest> remote(GetTypeTraitsTestRemote());
  remote->PassFormFieldDataPredictions(
      input, base::BindOnce(&ExpectFormFieldDataPredictions, input,
                            loop.QuitClosure()));
  loop.Run();
}

TEST_F(AutofillTypeTraitsTestImpl, PassFormDataPredictions) {
  FormDataPredictions input;
  input.data = test::CreateTestAddressFormData();
  input.signature = "TestSignature";
  input.alternative_signature = "TestAlternativeSignature";
  input.structural_form_signature = "TestStructuralFormSignature";

  FormFieldDataPredictions field_predict;
  CreateTestFieldDataPredictions("Tom", &field_predict);
  input.fields.push_back(field_predict);
  CreateTestFieldDataPredictions("Jerry", &field_predict);
  input.fields.push_back(field_predict);
  CreateTestFieldDataPredictions("NoOne", &field_predict);
  input.fields.push_back(field_predict);

  base::RunLoop loop;
  mojo::Remote<mojom::TypeTraitsTest> remote(GetTypeTraitsTestRemote());
  remote->PassFormDataPredictions(
      input,
      base::BindOnce(&ExpectFormDataPredictions, input, loop.QuitClosure()));
  loop.Run();
}

TEST_F(AutofillTypeTraitsTestImpl, PassPasswordFormFillData) {
  PasswordFormFillData input;
  CreateTestPasswordFormFillData(&input);

  base::RunLoop loop;
  mojo::Remote<mojom::TypeTraitsTest> remote(GetTypeTraitsTestRemote());
  remote->PassPasswordFormFillData(
      input,
      base::BindOnce(&ExpectPasswordFormFillData, input, loop.QuitClosure()));
  loop.Run();
}

TEST_F(AutofillTypeTraitsTestImpl, PasswordFormGenerationData) {
  PasswordFormGenerationData input;
  input.new_password_renderer_id = autofill::FieldRendererId(1234u),
  input.confirmation_password_renderer_id = autofill::FieldRendererId(5789u);

  base::RunLoop loop;
  mojo::Remote<mojom::TypeTraitsTest> remote(GetTypeTraitsTestRemote());
  remote->PassPasswordFormGenerationData(
      input, base::BindOnce(&ExpectPasswordFormGenerationData, input,
                            loop.QuitClosure()));
  loop.Run();
}

TEST_F(AutofillTypeTraitsTestImpl, PassPasswordGenerationUIData) {
  password_generation::PasswordGenerationUIData input;
  CreatePasswordGenerationUIData(&input);

  base::RunLoop loop;
  mojo::Remote<mojom::TypeTraitsTest> remote(GetTypeTraitsTestRemote());
  remote->PassPasswordGenerationUIData(
      input, base::BindOnce(&ExpectPasswordGenerationUIData, input,
                            loop.QuitClosure()));
  loop.Run();
}

TEST_F(AutofillTypeTraitsTestImpl, PassPasswordSuggestionRequest) {
  PasswordSuggestionRequest input;
  CreatePasswordSuggestionRequest(&input);

  base::RunLoop loop;
  mojo::Remote<mojom::TypeTraitsTest> remote(GetTypeTraitsTestRemote());
  remote->PassPasswordSuggestionRequest(
      input, base::BindOnce(&ExpectPasswordSuggestionRequest, input,
                            loop.QuitClosure()));
  loop.Run();
}

TEST(AutofillTypesMojomTraitsTest, AutocompleteParsingResult) {
  // Simulate a parsed "section-test name webauthn webidentity" attribute.
  autofill::AutocompleteParsingResult original;
  original.section = "section-test";
  original.mode = HtmlFieldMode::kNone;
  original.field_type = HtmlFieldType::kName;
  original.webauthn = true;
  original.webidentity = true;
  original.email_verification_token = true;

  autofill::AutocompleteParsingResult copy;
  EXPECT_TRUE(mojo::test::SerializeAndDeserialize<
              autofill::mojom::AutocompleteParsingResult>(original, copy));
  EXPECT_EQ(original, copy);
}

TEST(AutofillTypesMojomTraitsTest,
     PasswordAndMetadataRejectsGroupedAffiliation) {
  PasswordAndMetadata grouped;
  grouped.username_value = u"grouped_user";
  grouped.realm = "https://grouped.example/";
  grouped.is_grouped_affiliation = true;

  PasswordAndMetadata copy;
  EXPECT_CHECK_DEATH((void)mojo::test::SerializeAndDeserialize<
                     autofill::mojom::PasswordAndMetadata>(grouped, copy));
}

TEST(AutofillTypesMojomTraitsTest, EmailVerificationParams) {
  const autofill::EmailVerificationParams kCases[] = {
      autofill::EmailVerificationParams("", std::nullopt),
      autofill::EmailVerificationParams("nonce1", std::nullopt),
      autofill::EmailVerificationParams("nonce2", std::vector<std::string>{}),
      autofill::EmailVerificationParams(
          "nonce3", std::vector<std::string>{"ML-DSA-44", "RS256"}),
  };

  for (const auto& original : kCases) {
    autofill::EmailVerificationParams copy;
    EXPECT_TRUE(mojo::test::SerializeAndDeserialize<
                autofill::mojom::EmailVerificationParams>(original, copy));
    EXPECT_EQ(original, copy);
  }
}

// Tests that EmailVerificationParams with an oversized nonce, too many accepted
// algorithms, or an oversized accepted algorithm are rejected.
TEST(AutofillTypesMojomTraitsTest, EmailVerificationParamsRejectsOversized) {
  const std::string kLongString(autofill::kMaxStringLength + 1, 'a');
  const autofill::EmailVerificationParams kCases[] = {
      autofill::EmailVerificationParams(kLongString, std::nullopt),
      autofill::EmailVerificationParams(
          "nonce", std::vector<std::string>(
                       autofill::kMaxEmailVerificationAcceptedAlgs + 1, "a")),
      autofill::EmailVerificationParams(
          "nonce", std::vector<std::string>{"ES256", kLongString}),
  };

  for (const auto& original : kCases) {
    autofill::EmailVerificationParams copy;
    EXPECT_FALSE(mojo::test::SerializeAndDeserialize<
                 autofill::mojom::EmailVerificationParams>(original, copy));
  }
}

TEST(AutofillTypesMojomTraitsTest, FormFieldDataFillData) {
  for (bool is_sensitive : {false, true}) {
    FormFieldData::FillData original;
    original.value = u"4111111111111111";
    original.selected_option_text = u"05";
    original.renderer_id = FieldRendererId(42);
    original.host_form_id = FormRendererId(7);
    original.is_autofilled = true;
    original.force_override = true;
    original.is_sensitive = is_sensitive;

    FormFieldData::FillData copy;
    EXPECT_TRUE(mojo::test::SerializeAndDeserialize<
                autofill::mojom::FormFieldData_FillData>(original, copy));
    EXPECT_EQ(copy.value, original.value);
    EXPECT_EQ(copy.selected_option_text, original.selected_option_text);
    EXPECT_EQ(copy.renderer_id, original.renderer_id);
    EXPECT_EQ(copy.host_form_id, original.host_form_id);
    EXPECT_EQ(copy.is_autofilled, original.is_autofilled);
    EXPECT_EQ(copy.force_override, original.force_override);
    EXPECT_EQ(copy.is_sensitive, original.is_sensitive);
  }
}

// Verifies that a valid UTF-8 string passes through `ValidatedString`.
TEST(AutofillTypesMojomTraitsTest, ValidatedString_ValidString) {
  base::test::ScopedFeatureList feature_list(
      features::kBetterValidationForStringsFromRenderer);
  std::string input = "hello";
  std::string output;
  EXPECT_TRUE(mojo::test::SerializeAndDeserialize<mojom::ValidatedString>(
      input, output));
  EXPECT_EQ(output, input);
}

// Verifies that a valid UTF-16 string passes through `ValidatedString16`.
TEST(AutofillTypesMojomTraitsTest, ValidatedString16_ValidString) {
  base::test::ScopedFeatureList feature_list(
      features::kBetterValidationForStringsFromRenderer);
  std::u16string input = u"hello";
  std::u16string output;
  EXPECT_TRUE(mojo::test::SerializeAndDeserialize<mojom::ValidatedString16>(
      input, output));
  EXPECT_EQ(output, input);
}

// Verifies that an oversized UTF-8 string is truncated on write.
TEST(AutofillTypesMojomTraitsTest, ValidatedString_TruncatesOversizedOnWrite) {
  base::test::ScopedFeatureList feature_list(
      features::kBetterValidationForStringsFromRenderer);
  std::string input(kMaxStringLength + 1, 'a');
  std::string output;
  EXPECT_TRUE(mojo::test::SerializeAndDeserialize<mojom::ValidatedString>(
      input, output));
  EXPECT_EQ(output, std::string(kMaxStringLength, 'a'));
}

// Verifies that an oversized UTF-16 string is truncated on write.
TEST(AutofillTypesMojomTraitsTest,
     ValidatedString16_TruncatesOversizedOnWrite) {
  base::test::ScopedFeatureList feature_list(
      features::kBetterValidationForStringsFromRenderer);
  std::u16string input(kMaxStringLength + 1, u'a');
  std::u16string output;
  EXPECT_TRUE(mojo::test::SerializeAndDeserialize<mojom::ValidatedString16>(
      input, output));
  EXPECT_EQ(output, std::u16string(kMaxStringLength, u'a'));
}

// Verifies that an oversized UTF-8 string is rejected on read.
TEST(AutofillTypesMojomTraitsTest, ValidatedString_RejectsOversizedOnRead) {
  base::test::ScopedFeatureList feature_list(
      features::kBetterValidationForStringsFromRenderer);
  mojom::ValidatedStringPtr input =
      mojom::ValidatedString::New(std::string(kMaxStringLength + 1, 'a'));
  std::string output;
  EXPECT_FALSE(mojo::test::SerializeAndDeserialize<mojom::ValidatedString>(
      input, output));
}

// Verifies that an oversized UTF-16 string is rejected on read.
TEST(AutofillTypesMojomTraitsTest, ValidatedString16_RejectsOversizedOnRead) {
  base::test::ScopedFeatureList feature_list(
      features::kBetterValidationForStringsFromRenderer);
  mojom::ValidatedString16Ptr input =
      mojom::ValidatedString16::New(std::u16string(kMaxStringLength + 1, u'a'));
  std::u16string output;
  EXPECT_FALSE(mojo::test::SerializeAndDeserialize<mojom::ValidatedString16>(
      input, output));
}

// Verifies that an invalid UTF-8 string is rejected on read.
TEST(AutofillTypesMojomTraitsTest,
     ValidatedString_RejectsInvalidEncodingOnRead) {
  base::test::ScopedFeatureList feature_list(
      features::kBetterValidationForStringsFromRenderer);
  mojom::ValidatedStringPtr input = mojom::ValidatedString::New("abc\xFF");
  std::string output;
  EXPECT_FALSE(mojo::test::SerializeAndDeserialize<mojom::ValidatedString>(
      input, output));
}

// Verifies that an invalid UTF-16 string is rejected on read.
TEST(AutofillTypesMojomTraitsTest,
     ValidatedString16_RejectsInvalidEncodingOnRead) {
  base::test::ScopedFeatureList feature_list(
      features::kBetterValidationForStringsFromRenderer);
  constexpr char16_t kLeadSurrogate = 0xD800;
  mojom::ValidatedString16Ptr input =
      mojom::ValidatedString16::New(std::u16string{kLeadSurrogate});
  std::u16string output;
  EXPECT_FALSE(mojo::test::SerializeAndDeserialize<mojom::ValidatedString16>(
      input, output));
}

// Verifies that oversized and invalid UTF-8 strings pass through unchanged when
// `kBetterValidationForStringsFromRenderer` is disabled.
TEST(AutofillTypesMojomTraitsTest, ValidatedString_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kBetterValidationForStringsFromRenderer);
  std::string input = std::string(kMaxStringLength + 1, 'a') + "\xFF";
  std::string output;
  EXPECT_TRUE(mojo::test::SerializeAndDeserialize<mojom::ValidatedString>(
      input, output));
  EXPECT_EQ(output, input);
}

// Verifies that oversized and invalid UTF-16 strings pass through unchanged
// when `kBetterValidationForStringsFromRenderer` is disabled.
TEST(AutofillTypesMojomTraitsTest, ValidatedString16_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kBetterValidationForStringsFromRenderer);
  constexpr char16_t kLeadSurrogate = 0xD800;
  std::u16string input =
      std::u16string(kMaxStringLength + 1, u'a') + kLeadSurrogate;
  std::u16string output;
  EXPECT_TRUE(mojo::test::SerializeAndDeserialize<mojom::ValidatedString16>(
      input, output));
  EXPECT_EQ(output, input);
}

}  // namespace
}  // namespace autofill
