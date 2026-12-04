// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/single_field_fillers/autocomplete/autocomplete_history_manager.h"

#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/synchronization/waitable_event.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "base/version_info/version_info.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/form_structure_test_api.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/heuristic_source.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/test_utils/autofill_testing_pref_service.h"
#include "components/autofill/core/browser/webdata/autocomplete/autocomplete_entry.h"
#include "components/autofill/core/browser/webdata/autocomplete/autocomplete_table_label_sensitive.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service.h"
#include "components/autofill/core/browser/webdata/mock_autofill_webdata_service.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/html_field_types.h"
#include "components/prefs/testing_pref_service.h"
#include "components/version_info/version_info.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"

namespace autofill {
namespace {
constexpr int kTestDbQueryId = 100;

using OnSuggestionsReturnedCallback =
    SingleFieldFillRouter::OnSuggestionsReturnedCallback;
using ::autofill::test::CreateTestFormField;
using ::base::test::RunOnceCallback;
using ::testing::_;
using ::testing::AllOf;
using ::testing::Each;
using ::testing::ElementsAre;
using ::testing::Eq;
using ::testing::Field;
using ::testing::InSequence;
using ::testing::IsEmpty;
using ::testing::IsTrue;
using ::testing::MockFunction;
using ::testing::Property;
using ::testing::Return;
using ::testing::SizeIs;
using ::testing::UnorderedElementsAre;

using MockSuggestionsReturnedCallback =
    base::MockCallback<OnSuggestionsReturnedCallback>;
using DbCallback = base::OnceCallback<void(WebDataServiceBase::Handle,
                                           std::unique_ptr<WDTypedResult>)>;

auto HasSingleSuggestionWithMainText(std::u16string text) {
  return ElementsAre(
      Field(&Suggestion::main_text,
            AllOf(Field(&Suggestion::Text::value, text),
                  Field(&Suggestion::Text::is_primary, IsTrue()))));
}

class MockAutofillClient : public TestAutofillClient {
 public:
  MOCK_METHOD(AutocompleteHistoryManager*,
              GetAutocompleteHistoryManager,
              (),
              (override));
};

}  // namespace
// The anonymous namespace needs to end here because of `friend`ships between
// the tests and the production code.

class AutocompleteHistoryManagerTest : public testing::Test {
 protected:
  AutocompleteHistoryManagerTest() = default;

  void SetUp() override {
    prefs_ = test::PrefServiceForTesting();

    // Mock such that we don't trigger the cleanup.
    prefs_->SetInteger(prefs::kAutocompleteLastVersionRetentionPolicy,
                       version_info::GetMajorVersionNumberAsInt());

    // Set time to some arbitrary date.
    task_environment_.AdvanceClock(
        base::Time::FromSecondsSinceUnixEpoch(1546889367) - base::Time::Now());
    web_data_service_ = base::MakeRefCounted<MockAutofillWebDataService>();
    autocomplete_manager_ = std::make_unique<AutocompleteHistoryManager>(
        web_data_service_, prefs_.get());
    ON_CALL(autofill_client_, GetAutocompleteHistoryManager())
        .WillByDefault(Return(autocomplete_manager_.get()));
    test_field_ =
        CreateTestFormField(/*label=*/"", "Some Field Name", "SomePrefix",
                            FormControlType::kInputText);
    test_form_data_.set_url(GURL("https://www.foo.com"));
    test_form_data_.set_fields({test_field_});
  }

  void TearDown() override {
    // Ensure there are no left-over entries in the map (leak check).
    EXPECT_TRUE(PendingQueryEmpty());

    autocomplete_manager_.reset();
  }

  bool PendingQueryEmpty() {
    return !autocomplete_manager_ ||
           !autocomplete_manager_->suggestion_generator_ ||
           !autocomplete_manager_->suggestion_generator_->HasPendingQuery();
  }

  std::unique_ptr<WDTypedResult> GetMockedDbResults(
      std::vector<AutocompleteEntry> values) {
    return std::make_unique<WDResult<std::vector<AutocompleteEntry>>>(
        AUTOFILL_VALUE_RESULT, values);
  }

  AutocompleteEntry GetAutocompleteEntry(
      const std::u16string& name,
      const std::u16string& value,
      base::Time date_created = base::Time::Now(),
      base::Time date_last_used = base::Time::Now()) {
    return AutocompleteEntry(AutocompleteKey(name, value), date_created,
                             date_last_used);
  }

  void SetBlockedPolicy(std::string_view url_pattern,
                        std::vector<std::string_view> blocked_types) {
    base::ListValue blocked_list;
    base::DictValue entry;
    entry.Set("url_pattern", url_pattern);
    base::ListValue types;
    for (std::string_view type : blocked_types) {
      types.Append(type);
    }
    entry.Set("blocked_types", std::move(types));
    blocked_list.Append(std::move(entry));
    prefs_->SetManagedPref(prefs::kAutofillTypesBlocked,
                           std::move(blocked_list));
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  test::AutofillUnitTestEnvironment autofill_test_environment_;
  MockAutofillClient autofill_client_;
  scoped_refptr<MockAutofillWebDataService> web_data_service_;
  std::unique_ptr<AutocompleteHistoryManager> autocomplete_manager_;
  std::unique_ptr<test::AutofillTestingPrefService> prefs_;
  FormFieldData test_field_;
  FormData test_form_data_;
};

// Tests that credit card numbers are not sent to the WebDatabase to be saved.
TEST_F(AutocompleteHistoryManagerTest, CreditCardNumberValue) {
  FormData form;
  form.set_name(u"MyForm");
  form.set_url(GURL("http://myform.com/form.html"));
  form.set_action(GURL("http://myform.com/submit.html"));

  // Valid Visa credit card numbers formatted with various separators (spaces,
  // hyphens, dots, and Unicode whitespace).
  for (std::u16string_view cc_val :
       {u"4012888888881881", u"4012 8888 8888 1881", u"4012-8888-8888-1881",
        u"4012.8888.8888.1881", u"4012\u00A08888\u202F8888\u00A01881"}) {
    FormFieldData valid_cc;
    valid_cc.set_label(u"Credit Card");
    valid_cc.set_name(u"ccnum");
    valid_cc.set_value(std::u16string(cc_val));
    valid_cc.set_properties_mask(valid_cc.properties_mask() | kUserTyped);
    valid_cc.set_form_control_type(FormControlType::kInputText);
    form.set_fields({valid_cc});

    EXPECT_CALL(*(web_data_service_.get()), AddFormFields(_)).Times(0);
    autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                      /*form=*/nullptr);
  }
}

// Contrary test to AutocompleteHistoryManagerTest.CreditCardNumberValue.  The
// value being submitted is not a valid credit card number, so it will be sent
// to the WebDatabase to be saved.
TEST_F(AutocompleteHistoryManagerTest, NonCreditCardNumberValue) {
  FormData form;
  form.set_name(u"MyForm");
  form.set_url(GURL("http://myform.com/form.html"));
  form.set_action(GURL("http://myform.com/submit.html"));

  // Invalid credit card number.
  FormFieldData invalid_cc;
  invalid_cc.set_label(u"Credit Card");
  invalid_cc.set_name(u"ccnum");
  invalid_cc.set_value(u"4580123456789012");
  invalid_cc.set_properties_mask(invalid_cc.properties_mask() | kUserTyped);
  invalid_cc.set_form_control_type(FormControlType::kInputText);
  form.set_fields({invalid_cc});

  EXPECT_CALL(*(web_data_service_.get()), AddFormFields(_));
  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    /*form=*/nullptr);
}

// Tests that IBANs are not sent to the WebDatabase to be saved.
TEST_F(AutocompleteHistoryManagerTest, IbanValue) {
  FormData form;
  form.set_name(u"MyForm");
  form.set_url(GURL("http://myform.com/form.html"));
  form.set_action(GURL("http://myform.com/submit.html"));

  // Valid IBANs formatted with spaces, hyphens, and dots.
  for (std::u16string_view iban_val :
       {u"DE75512108001245126199", u"DE75 5121 0800 1245 1261 99",
        u"DE75-5121-0800-1245-1261-99", u"DE75.5121.0800.1245.1261.99"}) {
    FormFieldData iban;
    iban.set_label(u"International Bank Account Number");
    iban.set_name(u"iban");
    iban.set_value(std::u16string(iban_val));
    iban.set_properties_mask(iban.properties_mask() | kUserTyped);
    iban.set_form_control_type(FormControlType::kInputText);
    form.set_fields({iban});

    EXPECT_CALL(*web_data_service_, AddFormFields(_)).Times(0);
    autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                      /*form=*/nullptr);
  }
}

// Tests that SSNs are not sent to the WebDatabase to be saved.
TEST_F(AutocompleteHistoryManagerTest, SSNValue) {
  FormData form;
  form.set_name(u"MyForm");
  form.set_url(GURL("http://myform.com/form.html"));
  form.set_action(GURL("http://myform.com/submit.html"));

  // Valid SSNs formatted with hyphens, spaces, dots, and Unicode whitespace.
  for (std::u16string_view ssn_val :
       {u"078051120", u"078-05-1120", u"078 05 1120", u"078.05.1120",
        u"078\u00A005\u202F1120"}) {
    FormFieldData ssn;
    ssn.set_label(u"Social Security Number");
    ssn.set_name(u"ssn");
    ssn.set_value(std::u16string(ssn_val));
    ssn.set_properties_mask(ssn.properties_mask() | kUserTyped);
    ssn.set_form_control_type(FormControlType::kInputText);
    form.set_fields({ssn});

    EXPECT_CALL(*web_data_service_, AddFormFields(_)).Times(0);
    autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                      /*form=*/nullptr);
  }
}

// Verify that autocomplete text is saved for search fields.
TEST_F(AutocompleteHistoryManagerTest, SearchField) {
  FormData form;
  form.set_name(u"MyForm");
  form.set_url(GURL("http://myform.com/form.html"));
  form.set_action(GURL("http://myform.com/submit.html"));

  // Search field.
  FormFieldData search_field;
  search_field.set_label(u"Search");
  search_field.set_name(u"search");
  search_field.set_value(u"my favorite query");
  search_field.set_properties_mask(search_field.properties_mask() | kUserTyped);
  search_field.set_form_control_type(FormControlType::kInputSearch);
  form.set_fields({search_field});

  EXPECT_CALL(*(web_data_service_.get()), AddFormFields(_));
  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    /*form=*/nullptr);
}

TEST_F(AutocompleteHistoryManagerTest, AutocompleteFeatureOff) {
  FormData form;
  form.set_name(u"MyForm");
  form.set_url(GURL("http://myform.com/form.html"));
  form.set_action(GURL("http://myform.com/submit.html"));

  // Search field.
  FormFieldData search_field;
  search_field.set_label(u"Search");
  search_field.set_name(u"search");
  search_field.set_value(u"my favorite query");
  search_field.set_properties_mask(search_field.properties_mask() | kUserTyped);
  search_field.set_form_control_type(FormControlType::kInputSearch);
  form.set_fields({search_field});

  EXPECT_CALL(*(web_data_service_.get()), AddFormFields(_)).Times(0);
  // Autocomplete saving is controlled by the address Autofill pref.
  prefs::SetAutofillProfileEnabled(prefs_.get(), false);
  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    /*form=*/nullptr);
}

// Tests that autocomplete history is not saved on form submission when the
// domain's contact_info policy category is blocked.
TEST_F(AutocompleteHistoryManagerTest,
       OnWillSubmitFormWithFields_BlockedByPolicy_Domain) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableAutofillSettingsEnterprisePolicy};
  FormData form_data = test::GetFormData({
      .fields = {{.role = NAME_FIRST, .value = u"John"}},
      .url = "https://blocked.com/form.html",
      .main_frame_origin = url::Origin::Create(GURL("https://blocked.com")),
  });
  FormStructure form_structure(form_data);
  test_api(form_structure).SetFieldTypes({NAME_FIRST});

  SetBlockedPolicy("blocked.com", {"contact_info"});

  // The database should receive zero AddFormFields calls since the site is
  // blocked for contact_info.
  EXPECT_CALL(*web_data_service_, AddFormFields).Times(0);
  autocomplete_manager_->OnWillSubmitFormWithFields(form_data.fields(),
                                                    &form_structure);
}

// Tests that autocomplete history saving is globally blocked when wildcard "*"
// is configured for the contact_info category in enterprise policy.
TEST_F(AutocompleteHistoryManagerTest,
       OnWillSubmitFormWithFields_BlockedByPolicy_Wildcard) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableAutofillSettingsEnterprisePolicy};
  FormData form_data = test::GetFormData({
      .fields = {{.role = NAME_FIRST, .value = u"John"}},
      .url = "https://example.com/form.html",
  });
  FormStructure form_structure(form_data);
  test_api(form_structure).SetFieldTypes({NAME_FIRST});

  SetBlockedPolicy("*", {"contact_info"});

  // Expect zero saves across any domain for contact_info fields.
  EXPECT_CALL(*web_data_service_, AddFormFields).Times(0);
  autocomplete_manager_->OnWillSubmitFormWithFields(form_data.fields(),
                                                    &form_structure);
}

// Tests that uncategorized fields (e.g. search fields) are not blocked when
// only contact_info is blocked by enterprise policy.
TEST_F(
    AutocompleteHistoryManagerTest,
    OnWillSubmitFormWithFields_AllowedForUncategorizedFieldsWhenContactInfoBlocked) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableAutofillSettingsEnterprisePolicy};
  FormData form_data = test::GetFormData({
      .fields = {{.role = UNKNOWN_TYPE,
                  .name = u"search",
                  .value = u"my query"}},
      .url = "https://blocked.com/form.html",
      .main_frame_origin = url::Origin::Create(GURL("https://blocked.com")),
  });
  FormStructure form_structure(form_data);
  test_api(form_structure).SetFieldTypes({UNKNOWN_TYPE});

  SetBlockedPolicy("blocked.com", {"contact_info"});

  // The search field is uncategorized (UNKNOWN_TYPE) and should be saved.
  EXPECT_CALL(
      *web_data_service_,
      AddFormFields(ElementsAre(Property(&FormFieldData::name, u"search"))));
  autocomplete_manager_->OnWillSubmitFormWithFields(form_data.fields(),
                                                    &form_structure);
}

// Tests that uncategorized unparsed form submissions (where `form` is null)
// are saved even when `contact_info` is blocked via wildcard.
TEST_F(AutocompleteHistoryManagerTest,
       OnWillSubmitFormWithFields_AllowedWhenFormIsNull) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableAutofillSettingsEnterprisePolicy};
  FormFieldData search_field = test::GetFormFieldData({
      .role = UNKNOWN_TYPE,
      .name = u"search",
      .value = u"my query",
  });

  SetBlockedPolicy("*", {"contact_info"});

  EXPECT_CALL(
      *web_data_service_,
      AddFormFields(ElementsAre(Property(&FormFieldData::name, u"search"))));
  autocomplete_manager_->OnWillSubmitFormWithFields({search_field},
                                                    /*form=*/nullptr);
}

// Tests that when submitting a form with multiple fields belonging to different
// categories (contact_info vs payments), only the fields corresponding to
// unblocked categories are saved into autocomplete history.
TEST_F(AutocompleteHistoryManagerTest,
       OnWillSubmitFormWithFields_BlockedByPolicy_PerFieldCategory) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableAutofillSettingsEnterprisePolicy};
  FormData form_data = test::GetFormData({
      .fields = {{.role = NAME_FIRST, .name = u"first_name", .value = u"John"},
                 {.role = CREDIT_CARD_NAME_FULL,
                  .name = u"card_name",
                  .value = u"John Doe"}},
      .url = "https://example.com/form.html",
      .main_frame_origin = url::Origin::Create(GURL("https://example.com")),
  });
  FormStructure form_structure(form_data);
  test_api(form_structure).SetFieldTypes({NAME_FIRST, CREDIT_CARD_NAME_FULL});

  SetBlockedPolicy("example.com", {"payments"});

  // Only the name_field (contact_info) should be saved; card_name_field
  // (payments) is blocked.
  EXPECT_CALL(*web_data_service_, AddFormFields(ElementsAre(Property(
                                      &FormFieldData::name, u"first_name"))));
  autocomplete_manager_->OnWillSubmitFormWithFields(form_data.fields(),
                                                    &form_structure);
}

// Tests that if a field maps to multiple categories (e.g. NAME_FIRST maps to
// both contact_info and identity_docs), autocomplete saving is blocked if ANY
// of those categories is blocked by policy (here, only identity_docs).
TEST_F(AutocompleteHistoryManagerTest,
       OnWillSubmitFormWithFields_BlockedByPolicy_MultiCategoryField) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableAutofillSettingsEnterprisePolicy};
  FormData form_data = test::GetFormData({
      .fields = {{.role = NAME_FIRST, .value = u"John"}},
      .url = "https://example.com/form.html",
      .main_frame_origin = url::Origin::Create(GURL("https://example.com")),
  });
  FormStructure form_structure(form_data);
  test_api(form_structure).SetFieldTypes({NAME_FIRST});

  // Block only identity_docs (contact_info remains unblocked).
  SetBlockedPolicy("example.com", {"identity_docs"});

  EXPECT_CALL(*web_data_service_, AddFormFields).Times(0);
  autocomplete_manager_->OnWillSubmitFormWithFields(form_data.fields(),
                                                    &form_structure);
}

// Tests that enterprise policy blocks categorized HTML autocomplete types even
// when the submitted form is not cached (`form` is null), using `field.origin`
// for domain matching while still allowing uncategorized fields and unblocked
// origins.
TEST_F(AutocompleteHistoryManagerTest,
       OnWillSubmitFormWithFields_BlockedByPolicy_WithoutFormStructure) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableAutofillSettingsEnterprisePolicy};
  const url::Origin blocked_origin =
      url::Origin::Create(GURL("https://blocked.com"));
  const url::Origin allowed_origin =
      url::Origin::Create(GURL("https://allowed.com"));

  FormData form_data = test::GetFormData({
      .fields = {{.name = u"first_name",
                  .value = u"John",
                  .autocomplete_attribute = "given-name",
                  .origin = blocked_origin},
                 {.name = u"card_name",
                  .value = u"John Doe",
                  .autocomplete_attribute = "cc-name",
                  .origin = blocked_origin},
                 {.name = u"search",
                  .value = u"my query",
                  .origin = blocked_origin},
                 {.name = u"allowed_first_name",
                  .value = u"Jane",
                  .autocomplete_attribute = "given-name",
                  .origin = allowed_origin}},
  });

  SetBlockedPolicy("blocked.com", {"contact_info", "payments"});

  EXPECT_CALL(*web_data_service_,
              AddFormFields(ElementsAre(
                  Property(&FormFieldData::name, u"search"),
                  Property(&FormFieldData::name, u"allowed_first_name"))));
  autocomplete_manager_->OnWillSubmitFormWithFields(form_data.fields(),
                                                    /*form=*/nullptr);
}

// Tests that enterprise policy blocks categorized fields when either the
// form's `main_frame_origin` or the field's own `origin` is blocked (e.g. a
// cross-origin iframe inside an allowed top-level page, or vice versa).
TEST_F(AutocompleteHistoryManagerTest,
       OnWillSubmitFormWithFields_BlockedByPolicy_CrossOriginIframe) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableAutofillSettingsEnterprisePolicy};
  const url::Origin blocked_origin =
      url::Origin::Create(GURL("https://blocked.com"));
  const url::Origin allowed_origin =
      url::Origin::Create(GURL("https://allowed.com"));

  SetBlockedPolicy("blocked.com", {"contact_info", "payments"});

  // Case 1: Allowed main frame containing a field from a blocked iframe.
  FormData allowed_main_form = test::GetFormData({
      .fields = {{.role = NAME_FIRST,
                  .name = u"main_first_name",
                  .value = u"John",
                  .origin = allowed_origin},
                 {.role = CREDIT_CARD_NAME_FULL,
                  .name = u"iframe_card_name",
                  .value = u"John Doe",
                  .origin = blocked_origin}},
      .url = "https://allowed.com/form.html",
      .main_frame_origin = allowed_origin,
  });
  FormStructure allowed_main_structure(allowed_main_form);
  test_api(allowed_main_structure)
      .SetFieldTypes({NAME_FIRST, CREDIT_CARD_NAME_FULL});

  EXPECT_CALL(*web_data_service_,
              AddFormFields(ElementsAre(
                  Property(&FormFieldData::name, u"main_first_name"))));
  autocomplete_manager_->OnWillSubmitFormWithFields(allowed_main_form.fields(),
                                                    &allowed_main_structure);

  // Case 2: Blocked main frame containing a field from an allowed iframe.
  FormData blocked_main_form = test::GetFormData({
      .fields = {{.role = NAME_FIRST,
                  .name = u"iframe_first_name",
                  .value = u"Jane",
                  .origin = allowed_origin}},
      .url = "https://blocked.com/form.html",
      .main_frame_origin = blocked_origin,
  });
  FormStructure blocked_main_structure(blocked_main_form);
  test_api(blocked_main_structure).SetFieldTypes({NAME_FIRST});

  EXPECT_CALL(*web_data_service_, AddFormFields).Times(0);
  autocomplete_manager_->OnWillSubmitFormWithFields(blocked_main_form.fields(),
                                                    &blocked_main_structure);
}

// Tests that enterprise policy blocks categorized HTML autocomplete types when
// a cached form contains a field rationalized to `UNKNOWN_TYPE` or a
// dynamically injected field (`autofill_field` is null).
TEST_F(
    AutocompleteHistoryManagerTest,
    OnWillSubmitFormWithFields_BlockedByPolicy_RationalizedAndUnmatchedFields) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableAutofillSettingsEnterprisePolicy};
  FormData form_data = test::GetFormData({
      .fields = {{.name = u"card_name",
                  .value = u"John Doe",
                  .autocomplete_attribute = "cc-name"},
                 {.name = u"search", .value = u"my query"}},
      .url = "https://blocked.com/form.html",
      .main_frame_origin = url::Origin::Create(GURL("https://blocked.com")),
  });
  FormStructure form_structure(form_data);
  // Simulate standalone `cc-name` being rationalized to `UNKNOWN_TYPE`.
  form_structure.field(0)->SetTypeTo(
      AutofillType(UNKNOWN_TYPE), AutofillPredictionSource::kRationalization);
  form_structure.field(1)->SetTypeTo(
      AutofillType(UNKNOWN_TYPE), AutofillPredictionSource::kRationalization);

  // Dynamically inject an unmatched `given-name` field right before submit.
  std::vector<FormFieldData> submitted_fields = form_data.fields();
  submitted_fields.push_back(test::GetFormFieldData({
      .name = u"injected_first_name",
      .value = u"John",
      .autocomplete_attribute = "given-name",
  }));

  SetBlockedPolicy("blocked.com", {"contact_info", "payments"});

  EXPECT_CALL(
      *web_data_service_,
      AddFormFields(ElementsAre(Property(&FormFieldData::name, u"search"))));
  autocomplete_manager_->OnWillSubmitFormWithFields(submitted_fields,
                                                    &form_structure);
}

// Tests that disabling payment method Autofill prevents saving fields with
// payment HTML autocomplete attributes (e.g. `cc-name`, `cc-exp`), even when
// `form` is null, `Type()` was rationalized to `UNKNOWN_TYPE`, or JavaScript
// stripped the `autocomplete` attribute before submission.
TEST_F(
    AutocompleteHistoryManagerTest,
    OnWillSubmitFormWithFields_PaymentMethodsDisabled_BlocksHtmlPaymentTypes) {
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);

  // Case 1: Uncached submission (`form` is null).
  FormData uncached_form = test::GetFormData({
      .fields = {{.name = u"card_name",
                  .value = u"Jane Doe",
                  .autocomplete_attribute = "cc-name"},
                 {.name = u"card_expiry",
                  .value = u"12/29",
                  .autocomplete_attribute = "cc-exp"},
                 {.name = u"first_name",
                  .value = u"Jane",
                  .autocomplete_attribute = "given-name"}},
  });

  EXPECT_CALL(
      *web_data_service_,
      AddFormFields(ElementsAre(Property(&FormFieldData::value, u"Jane"))));
  autocomplete_manager_->OnWillSubmitFormWithFields(uncached_form.fields(),
                                                    /*form=*/nullptr);

  // Case 2: Cached submission where `cc-name` was rationalized to
  // `UNKNOWN_TYPE` and its `autocomplete` attribute was later cleared by JS.
  FormData cached_form = test::GetFormData({
      .fields = {{.name = u"card_name",
                  .value = u"Jane Doe",
                  .autocomplete_attribute = "cc-name"}},
  });
  FormStructure form_structure(cached_form);
  form_structure.field(0)->SetTypeTo(
      AutofillType(UNKNOWN_TYPE), AutofillPredictionSource::kRationalization);

  std::vector<FormFieldData> updated_fields = cached_form.ExtractFields();
  updated_fields[0].set_autocomplete_attribute("");
  updated_fields[0].set_parsed_autocomplete(std::nullopt);
  cached_form.set_fields(std::move(updated_fields));
  test_api(form_structure).UpdateFormData(cached_form);

  EXPECT_CALL(*web_data_service_, AddFormFields).Times(0);
  autocomplete_manager_->OnWillSubmitFormWithFields(cached_form.fields(),
                                                    &form_structure);
}

// Verify that we don't save invalid values in Autocomplete.
TEST_F(AutocompleteHistoryManagerTest, InvalidValues) {
  FormData form;
  form.set_name(u"MyForm");
  form.set_url(GURL("http://myform.com/form.html"));
  form.set_action(GURL("http://myform.com/submit.html"));

  auto make_field = [](std::u16string label, std::u16string name,
                       std::u16string value) {
    FormFieldData f;
    f.set_label(label);
    f.set_name(name);
    f.set_value(value);
    f.set_properties_mask(kUserTyped);
    f.set_form_control_type(FormControlType::kInputSearch);
    return f;
  };

  form.set_fields({make_field(u"Search", u"search", u""),
                   make_field(u"Search2", u"other search", u" "),
                   make_field(u"Search3", u"other search", u"      ")});

  EXPECT_CALL(*(web_data_service_.get()), AddFormFields(_)).Times(0);
  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    /*form=*/nullptr);
}

// Tests that text entered into fields specifying autocomplete="off" is not sent
// to the WebDatabase to be saved. Note this is also important as the mechanism
// for preventing CVCs from being saved.
// See BrowserAutofillManagerTest.DontSaveCvcInAutocompleteHistory
TEST_F(AutocompleteHistoryManagerTest, FieldWithAutocompleteOff) {
  FormData form;
  form.set_name(u"MyForm");
  form.set_url(GURL("http://myform.com/form.html"));
  form.set_action(GURL("http://myform.com/submit.html"));

  // Field specifying autocomplete="off".
  FormFieldData field;
  field.set_label(u"Something esoteric");
  field.set_name(u"esoterica");
  field.set_value(u"a truly esoteric value, I assure you");
  field.set_properties_mask(field.properties_mask() | kUserTyped);
  field.set_form_control_type(FormControlType::kInputText);
  field.set_should_autocomplete(false);
  form.set_fields({field});

  EXPECT_CALL(*web_data_service_, AddFormFields(_)).Times(0);
  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    /*form=*/nullptr);
}

#if !BUILDFLAG(IS_IOS)
// Tests that fields that are no longer focusable but still have user typed
// input are sent to the WebDatabase to be saved. Will not work for iOS
// because |properties_mask| is not set on iOS.
TEST_F(AutocompleteHistoryManagerTest, UserInputNotFocusable) {
  FormData form;
  form.set_name(u"MyForm");
  form.set_url(GURL("http://myform.com/form.html"));
  form.set_action(GURL("http://myform.com/submit.html"));

  // Search field.
  FormFieldData search_field;
  search_field.set_label(u"Search");
  search_field.set_name(u"search");
  search_field.set_value(u"my favorite query");
  search_field.set_form_control_type(FormControlType::kInputSearch);
  search_field.set_properties_mask(search_field.properties_mask() | kUserTyped);
  search_field.set_is_focusable(false);
  form.set_fields({search_field});

  EXPECT_CALL(*(web_data_service_.get()), AddFormFields(_));
  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    /*form=*/nullptr);
}
#endif

// Tests that text entered into presentation fields is not sent to the
// WebDatabase to be saved.
TEST_F(AutocompleteHistoryManagerTest, PresentationField) {
  FormData form;
  form.set_name(u"MyForm");
  form.set_url(GURL("http://myform.com/form.html"));
  form.set_action(GURL("http://myform.com/submit.html"));

  // Presentation field.
  FormFieldData field;
  field.set_label(u"Something esoteric");
  field.set_name(u"esoterica");
  field.set_value(u"a truly esoteric value, I assure you");
  field.set_properties_mask(field.properties_mask() | kUserTyped);
  field.set_form_control_type(FormControlType::kInputText);
  field.set_role(FormFieldData::RoleAttribute::kPresentation);
  form.set_fields({field});

  EXPECT_CALL(*web_data_service_, AddFormFields(_)).Times(0);
  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    /*form=*/nullptr);
}

// Tests that creating an AutocompleteHistoryManager will trigger the
// Autocomplete Retention Policy cleanup if it hadn't run in the current major
// version.
TEST_F(AutocompleteHistoryManagerTest, RetentionPolicy_TriggersCleanup) {
  // Set the retention policy cleanup to a past major version.
  prefs_->SetInteger(prefs::kAutocompleteLastVersionRetentionPolicy,
                     version_info::GetMajorVersionNumberAsInt() - 1);

  EXPECT_CALL(*web_data_service_, RemoveExpiredAutocompleteEntries).Times(1);
  AutocompleteHistoryManager manager(web_data_service_, prefs_.get());
}

// Tests that creating an AutocompleteHistoryManager will not crash even if we
// don't have a DB.
TEST_F(AutocompleteHistoryManagerTest, RetentionPolicy_NullDB_NoCrash) {
  // Set the retention policy cleanup to a past major version.
  prefs_->SetInteger(prefs::kAutocompleteLastVersionRetentionPolicy,
                     version_info::GetMajorVersionNumberAsInt() - 1);

  EXPECT_CALL(*web_data_service_, RemoveExpiredAutocompleteEntries).Times(0);
  AutocompleteHistoryManager manager(/*profile_database=*/nullptr,
                                     prefs_.get());
}

// Tests that creating an AutocompleteHistoryManager will not trigger the
// Autocomplete Retention Policy when running in a major version that was
// already cleaned.
TEST_F(AutocompleteHistoryManagerTest,
       RetentionPolicy_SameMajorVersion_Not_TriggersCleanup) {
  // Set the retention policy cleanup to the current major version.
  prefs_->SetInteger(prefs::kAutocompleteLastVersionRetentionPolicy,
                     version_info::GetMajorVersionNumberAsInt());

  EXPECT_CALL(*web_data_service_, RemoveExpiredAutocompleteEntries).Times(0);
  AutocompleteHistoryManager manager(web_data_service_, prefs_.get());
}

// Make sure suggestions are not returned if the field should not autocomplete.
TEST_F(AutocompleteHistoryManagerTest,
       OnGetSingleFieldSuggestions_FieldShouldNotAutocomplete) {
  test_field_.set_should_autocomplete(false);
  EXPECT_CALL(*web_data_service_,
              GetFormValuesForElementName(test_field_.name(),
                                          test_field_.value(), _, _))
      .Times(0);

  // Setting up mock to verify that call to the handler's OnSuggestionsReturned
  // is triggered with no suggestions.
  base::RunLoop run_loop;
  MockSuggestionsReturnedCallback mock_callback;
  EXPECT_CALL(mock_callback, Run(test_field_.global_id(), IsEmpty()))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  // Simulate request for suggestions.
  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());
  run_loop.Run();
}

// Make sure our handler is called at the right time.
TEST_F(AutocompleteHistoryManagerTest,
       SuggestionsReturned_InvokeHandler_Empty) {
  std::vector<AutocompleteEntry> expected_values;

  std::unique_ptr<WDTypedResult> mocked_results =
      GetMockedDbResults(expected_values);

  DbCallback db_callback;
  EXPECT_CALL(*web_data_service_,
              GetFormValuesForElementName(test_field_.name(),
                                          test_field_.value(), _, _))
      .WillOnce([&](auto, auto, int, DbCallback callback) {
        db_callback = std::move(callback);
        return kTestDbQueryId;
      });

  MockSuggestionsReturnedCallback mock_callback;
  base::RunLoop run_loop;
  EXPECT_CALL(mock_callback, Run(test_field_.global_id(), IsEmpty()))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());

  ASSERT_FALSE(db_callback.is_null());
  std::move(db_callback).Run(kTestDbQueryId, std::move(mocked_results));
  run_loop.Run();
}

// Tests that no suggestions are queried if the field name is filtered because
// it has a meaningless sub string that is allowed for sub string matches.
TEST_F(AutocompleteHistoryManagerTest,
       DoQuerySuggestionsForMeaninglessFieldNames_FilterSubStringName) {
  test_field_ = CreateTestFormField(/*label=*/"", "payment_cvv_info",
                                    /*value=*/"", FormControlType::kInputText);

  // Only expect a call when the name is not filtered out.
  EXPECT_CALL(*web_data_service_,
              GetFormValuesForElementName(test_field_.name(),
                                          test_field_.value(), _, _))
      .Times(0);

  MockSuggestionsReturnedCallback mock_callback;
  base::RunLoop run_loop;
  EXPECT_CALL(mock_callback, Run(test_field_.global_id(), IsEmpty()))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
  // Simulate request for suggestions.
  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());
  run_loop.Run();
}

// Tests that no suggestions are queried if the field name is filtered because
// it has a meaningless name.
TEST_F(AutocompleteHistoryManagerTest,
       DoQuerySuggestionsForMeaninglessFieldNames_FilterName) {
  test_field_ = CreateTestFormField(/*label=*/"", "input_123", /*value=*/"",
                                    FormControlType::kInputText);

  // Only expect a call when the name is not filtered out.
  EXPECT_CALL(*web_data_service_,
              GetFormValuesForElementName(test_field_.name(),
                                          test_field_.value(), _, _))
      .Times(0);

  MockSuggestionsReturnedCallback mock_callback;
  base::RunLoop run_loop;
  EXPECT_CALL(mock_callback, Run(test_field_.global_id(), IsEmpty()))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
  // Simulate request for suggestions.
  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());
  run_loop.Run();
}

// Tests that no suggestions are queried if the field name is 'mfa_text_box'.
TEST_F(AutocompleteHistoryManagerTest,
       DoQuerySuggestionsForMeaninglessFieldNames_FilterMfaTextBox) {
  test_field_ = CreateTestFormField(/*label=*/"", "mfa_text_box", /*value=*/"",
                                    FormControlType::kInputText);

  // Only expect a call when the name is not filtered out.
  EXPECT_CALL(*web_data_service_,
              GetFormValuesForElementName(test_field_.name(),
                                          test_field_.value(), _, _))
      .Times(0);

  MockSuggestionsReturnedCallback mock_callback;
  base::RunLoop run_loop;
  EXPECT_CALL(mock_callback, Run(test_field_.global_id(), IsEmpty()))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
  // Simulate request for suggestions.
  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());
  run_loop.Run();
}

// Tests that the suggestions are queried if the field has meaningless substring
// which is not allowed for substring matches.
TEST_F(AutocompleteHistoryManagerTest,
       DoQuerySuggestionsForMeaninglessFieldNames_PassNameWithSubstring) {
  test_field_ = CreateTestFormField(/*label=*/"", "foOTPace", /*value=*/"",
                                    FormControlType::kInputText);

  std::vector<AutocompleteEntry> expected_values = {
      GetAutocompleteEntry(test_field_.name(), u"SomePrefixOne")};
  std::unique_ptr<WDTypedResult> mocked_results =
      GetMockedDbResults(expected_values);

  // Expect a call because the name is not filtered.
  DbCallback db_callback;
  EXPECT_CALL(*web_data_service_,
              GetFormValuesForElementName(test_field_.name(),
                                          test_field_.value(), _, _))
      .WillOnce([&](auto, auto, int, DbCallback callback) {
        db_callback = std::move(callback);
        return kTestDbQueryId;
      });

  base::RunLoop run_loop;
  MockSuggestionsReturnedCallback mock_callback;
  EXPECT_CALL(mock_callback,
              Run(test_field_.global_id(),
                  HasSingleSuggestionWithMainText(u"SomePrefixOne")))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  // Simulate request for suggestions.
  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());

  ASSERT_FALSE(db_callback.is_null());
  std::move(db_callback).Run(kTestDbQueryId, std::move(mocked_results));
  run_loop.Run();
}

// Tests that the suggestions are queried if the field name is not filtered
// because the field's name is meaningful.
TEST_F(AutocompleteHistoryManagerTest,
       DoQuerySuggestionsForMeaninglessFieldNames_PassName) {
  test_field_ = CreateTestFormField(/*label=*/"", "addressline_1", /*value=*/"",
                                    FormControlType::kInputText);

  std::vector<AutocompleteEntry> expected_values = {
      GetAutocompleteEntry(test_field_.name(), u"SomePrefixOne")};
  std::unique_ptr<WDTypedResult> mocked_results =
      GetMockedDbResults(expected_values);

  // Expect a call because the name is not filtered.
  DbCallback db_callback;
  EXPECT_CALL(*web_data_service_,
              GetFormValuesForElementName(test_field_.name(),
                                          test_field_.value(), _, _))
      .WillOnce([&](auto, auto, int, DbCallback callback) {
        db_callback = std::move(callback);
        return kTestDbQueryId;
      });

  base::RunLoop run_loop;
  MockSuggestionsReturnedCallback mock_callback;
  EXPECT_CALL(mock_callback,
              Run(test_field_.global_id(),
                  HasSingleSuggestionWithMainText(u"SomePrefixOne")))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  // Simulate request for suggestions.
  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());

  ASSERT_FALSE(db_callback.is_null());
  std::move(db_callback).Run(kTestDbQueryId, std::move(mocked_results));
  run_loop.Run();
}

TEST_F(AutocompleteHistoryManagerTest,
       SuggestionsReturned_InvokeHandler_SingleValue) {
  std::vector<AutocompleteEntry> expected_values = {
      GetAutocompleteEntry(test_field_.name(), u"SomePrefixOne")};
  std::unique_ptr<WDTypedResult> mocked_results =
      GetMockedDbResults(expected_values);

  DbCallback db_callback;
  EXPECT_CALL(*web_data_service_,
              GetFormValuesForElementName(test_field_.name(),
                                          test_field_.value(), _, _))
      .WillOnce([&](auto, auto, int, DbCallback callback) {
        db_callback = std::move(callback);
        return kTestDbQueryId;
      });

  base::RunLoop run_loop;
  MockSuggestionsReturnedCallback mock_callback;
  EXPECT_CALL(mock_callback,
              Run(test_field_.global_id(),
                  HasSingleSuggestionWithMainText(u"SomePrefixOne")))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());

  ASSERT_FALSE(db_callback.is_null());
  std::move(db_callback).Run(kTestDbQueryId, std::move(mocked_results));
  run_loop.Run();
}

// Tests that we don't return any suggestion if we only have one suggestion that
// is case-sensitive equal to the given prefix.
TEST_F(AutocompleteHistoryManagerTest,
       SuggestionsReturned_InvokeHandler_SingleValue_EqualsPrefix) {
  std::vector<AutocompleteEntry> expected_values = {
      GetAutocompleteEntry(test_field_.name(), test_field_.value())};
  std::unique_ptr<WDTypedResult> mocked_results =
      GetMockedDbResults(expected_values);

  DbCallback db_callback;
  EXPECT_CALL(*web_data_service_,
              GetFormValuesForElementName(test_field_.name(),
                                          test_field_.value(), _, _))
      .WillOnce([&](auto, auto, int, DbCallback callback) {
        db_callback = std::move(callback);
        return kTestDbQueryId;
      });

  base::RunLoop run_loop;
  MockSuggestionsReturnedCallback mock_callback;
  EXPECT_CALL(mock_callback, Run(test_field_.global_id(), IsEmpty()))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());

  ASSERT_FALSE(db_callback.is_null());
  std::move(db_callback).Run(kTestDbQueryId, std::move(mocked_results));
  run_loop.Run();
}

// Tests the case sensitivity of the unique suggestion equal to the prefix
// filter.
TEST_F(AutocompleteHistoryManagerTest,
       SuggestionsReturned_InvokeHandler_SingleValue_EqualsPrefix_DiffCase) {
  std::vector<AutocompleteEntry> expected_values = {
      GetAutocompleteEntry(test_field_.name(), u"someprefix")};

  std::unique_ptr<WDTypedResult> mocked_results =
      GetMockedDbResults(expected_values);

  DbCallback db_callback;
  EXPECT_CALL(*web_data_service_,
              GetFormValuesForElementName(test_field_.name(),
                                          test_field_.value(), _, _))
      .WillOnce([&](auto, auto, int, DbCallback callback) {
        db_callback = std::move(callback);
        return kTestDbQueryId;
      });

  // Simulate request for suggestions.
  base::RunLoop run_loop;
  MockSuggestionsReturnedCallback mock_callback;
  EXPECT_CALL(mock_callback,
              Run(test_field_.global_id(),
                  HasSingleSuggestionWithMainText(u"someprefix")))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));

  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());

  ASSERT_FALSE(db_callback.is_null());
  std::move(db_callback).Run(kTestDbQueryId, std::move(mocked_results));
  run_loop.Run();
}

// Test that upon accepting an autocomplete suggestion, we correctly log the
// number of days since its last usage.
TEST_F(AutocompleteHistoryManagerTest,
       OnSingleFieldSuggestionSelected_ShouldLogDays) {
  Suggestion suggestion(u"TestValue", SuggestionType::kAutocompleteEntry);
  suggestion.payload = GetAutocompleteEntry(
      test_field_.name(), u"TestValue",
      /*date_created=*/base::Time::Now() - base::Days(20),
      /*date_last_used=*/base::Time::Now() - base::Days(10));

  base::HistogramTester histogram_tester;
  autocomplete_manager_->OnSingleFieldSuggestionSelected(suggestion);
  histogram_tester.ExpectBucketCount("Autocomplete.DaysSinceLastUse", 10, 1);
}

TEST_F(AutocompleteHistoryManagerTest,
       OnSingleFieldSuggestionSelected_UpdatesMetadata) {
  Suggestion suggestion(u"TestValue", SuggestionType::kAutocompleteEntry);
  suggestion.payload = GetAutocompleteEntry(
      test_field_.name(), u"TestValue",
      /*date_created=*/base::Time::Now() - base::Days(20),
      /*date_last_used=*/base::Time::Now() - base::Days(10));

  EXPECT_CALL(*(web_data_service_.get()),
              AddFormFields(ElementsAre(
                  AllOf(Property(&FormFieldData::name, test_field_.name()),
                        Property(&FormFieldData::value, u"TestValue")))));

  autocomplete_manager_->OnSingleFieldSuggestionSelected(suggestion);
}

// Test that upon accepting a label-sensitive autocomplete suggestion, we
// correctly log the number of days since its last usage.
TEST_F(AutocompleteHistoryManagerTest,
       OnSingleFieldSuggestionSelected_ShouldLogDays_LabelSensitive) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAutofillLabelSensitiveAutocomplete);

  Suggestion suggestion(u"TestValue", SuggestionType::kAutocompleteEntry);
  suggestion.payload = AutocompleteSearchResultLabelSensitive(
      u"TestValue", MatchingType::kNameAndLabel, test_field_.name(),
      test_field_.label(), /*count=*/1,
      /*date_last_used=*/base::Time::Now() - base::Days(10));

  base::HistogramTester histogram_tester;
  autocomplete_manager_->OnSingleFieldSuggestionSelected(suggestion);
  histogram_tester.ExpectBucketCount("Autocomplete.DaysSinceLastUse", 10, 1);
}

// Test that upon accepting a label-sensitive autocomplete suggestion, we
// correctly update the entry's metadata in the database.
TEST_F(AutocompleteHistoryManagerTest,
       OnSingleFieldSuggestionSelected_UpdatesMetadata_LabelSensitive) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAutofillLabelSensitiveAutocomplete);

  Suggestion suggestion(u"TestValue", SuggestionType::kAutocompleteEntry);
  suggestion.payload = AutocompleteSearchResultLabelSensitive(
      u"TestValue", MatchingType::kNameAndLabel, test_field_.name(),
      test_field_.label(), /*count=*/1,
      /*date_last_used=*/base::Time::Now() - base::Days(10));

  EXPECT_CALL(*(web_data_service_.get()),
              AddFormFields(ElementsAre(
                  AllOf(Property(&FormFieldData::name, test_field_.name()),
                        Property(&FormFieldData::label, test_field_.label()),
                        Property(&FormFieldData::value, u"TestValue")))));

  autocomplete_manager_->OnSingleFieldSuggestionSelected(suggestion);
}

// Tests that migration is triggered when the Finch migration generation is
// greater than the stored migration generation pref.
TEST_F(AutocompleteHistoryManagerTest,
       Migration_TriggersWhenGenerationIncreases) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillLabelSensitiveAutocomplete,
      {{"autocomplete_label_sensitive_migration_generation", "2"}});
  prefs_->SetInteger(
      prefs::kAutofillAutocompleteLabelSensitiveMigrationGeneration, 1);

  EXPECT_CALL(*web_data_service_, MigrateDataFromLegacyTable);
  AutocompleteHistoryManager manager(web_data_service_, prefs_.get());
}

// Tests that migration is not triggered when the stored migration generation
// pref is already equal to or greater than the Finch migration generation.
TEST_F(AutocompleteHistoryManagerTest,
       Migration_DoesNotTriggerWhenGenerationMatchesOrLess) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillLabelSensitiveAutocomplete,
      {{"autocomplete_label_sensitive_migration_generation", "2"}});
  prefs_->SetInteger(
      prefs::kAutofillAutocompleteLabelSensitiveMigrationGeneration, 2);

  EXPECT_CALL(*web_data_service_, MigrateDataFromLegacyTable).Times(0);
  AutocompleteHistoryManager manager(web_data_service_, prefs_.get());
}

// Tests that migration is not triggered when the label-sensitive autocomplete
// feature is disabled.
TEST_F(AutocompleteHistoryManagerTest,
       Migration_DoesNotTriggerWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillLabelSensitiveAutocomplete);
  prefs_->SetInteger(
      prefs::kAutofillAutocompleteLabelSensitiveMigrationGeneration, 0);

  EXPECT_CALL(*web_data_service_, MigrateDataFromLegacyTable).Times(0);
  AutocompleteHistoryManager manager(web_data_service_, prefs_.get());
}

// Tests that the migration generation pref is updated upon successful
// migration.
TEST_F(AutocompleteHistoryManagerTest, Migration_PrefUpdatedOnSuccess) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillLabelSensitiveAutocomplete,
      {{"autocomplete_label_sensitive_migration_generation", "2"}});
  prefs_->SetInteger(
      prefs::kAutofillAutocompleteLabelSensitiveMigrationGeneration, 1);

  EXPECT_CALL(*web_data_service_, MigrateDataFromLegacyTable)
      .WillOnce(RunOnceCallback<0>(
          kTestDbQueryId, std::make_unique<WDResult<bool>>(BOOL_RESULT, true)));
  AutocompleteHistoryManager manager(web_data_service_, prefs_.get());

  EXPECT_EQ(prefs_->GetInteger(
                prefs::kAutofillAutocompleteLabelSensitiveMigrationGeneration),
            2);
}

// Tests that the migration generation pref is not updated if migration fails.
TEST_F(AutocompleteHistoryManagerTest, Migration_PrefNotUpdatedOnFailure) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillLabelSensitiveAutocomplete,
      {{"autocomplete_label_sensitive_migration_generation", "2"}});
  prefs_->SetInteger(
      prefs::kAutofillAutocompleteLabelSensitiveMigrationGeneration, 1);

  EXPECT_CALL(*web_data_service_, MigrateDataFromLegacyTable)
      .WillOnce(RunOnceCallback<0>(
          kTestDbQueryId,
          std::make_unique<WDResult<bool>>(BOOL_RESULT, false)));
  AutocompleteHistoryManager manager(web_data_service_, prefs_.get());

  EXPECT_EQ(prefs_->GetInteger(
                prefs::kAutofillAutocompleteLabelSensitiveMigrationGeneration),
            1);
}

// Tests that a null result from `MigrateDataFromLegacyTable` (e.g., on
// database failure) does not crash or update the migration generation pref.
TEST_F(AutocompleteHistoryManagerTest, Migration_NullResultDoesNotUpdatePref) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kAutofillLabelSensitiveAutocomplete,
      {{"autocomplete_label_sensitive_migration_generation", "2"}});
  prefs_->SetInteger(
      prefs::kAutofillAutocompleteLabelSensitiveMigrationGeneration, 1);

  EXPECT_CALL(*web_data_service_, MigrateDataFromLegacyTable)
      .WillOnce(RunOnceCallback<0>(kTestDbQueryId, nullptr));
  AutocompleteHistoryManager manager(web_data_service_, prefs_.get());

  EXPECT_EQ(prefs_->GetInteger(
                prefs::kAutofillAutocompleteLabelSensitiveMigrationGeneration),
            1);
}

// Tests that autocomplete table stats are queried and logged with a delay after
// profile startup when kAutofillRecordAutocompleteTableStats is enabled.
TEST_F(AutocompleteHistoryManagerTest, TableStats_QueriesAndLogsOnStartup) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillRecordAutocompleteTableStats};

  AutocompleteTableStats stats{
      .total_entries = 100,
      .entries_with_label = 25,
      .entries_reused = 40,
  };
  MockFunction<void()> check;
  {
    InSequence s;
    EXPECT_CALL(check, Call);
    EXPECT_CALL(*web_data_service_, GetAutocompleteTableStats)
        .WillOnce([&](WebDataServiceRequestCallback cb) {
          std::move(cb).Run(kTestDbQueryId,
                            std::make_unique<WDResult<AutocompleteTableStats>>(
                                AUTOCOMPLETE_TABLE_STATS, stats));
          return kTestDbQueryId;
        });
  }

  base::HistogramTester histogram_tester;
  AutocompleteHistoryManager manager(web_data_service_, prefs_.get());

  // The stats are not queried before the delay has passed.
  task_environment_.FastForwardBy(
      AutocompleteHistoryManager::kTableStatsRecordingDelay -
      base::Milliseconds(1));
  check.Call();
  task_environment_.FastForwardBy(base::Milliseconds(1));

  histogram_tester.ExpectUniqueSample(
      "Autofill.Autocomplete.Table.EntriesCount", 100, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Autocomplete.Table.EntriesCount.NameOnly", 75, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Autocomplete.Table.EntriesCount.NameAndLabel", 25, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Autocomplete.Table.LabelSaturation", 25, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.Autocomplete.Table.ReusedEntriesPercentage", 40, 1);
}

// Tests that no metrics are logged if GetAutocompleteTableStats returns a null
// result (e.g., on database failure).
TEST_F(AutocompleteHistoryManagerTest, TableStats_NullResultDoesNotLog) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillRecordAutocompleteTableStats};

  EXPECT_CALL(*web_data_service_, GetAutocompleteTableStats)
      .WillOnce([](WebDataServiceRequestCallback cb) {
        std::move(cb).Run(kTestDbQueryId, nullptr);
        return kTestDbQueryId;
      });

  base::HistogramTester histogram_tester;
  AutocompleteHistoryManager manager(web_data_service_, prefs_.get());
  task_environment_.FastForwardBy(
      AutocompleteHistoryManager::kTableStatsRecordingDelay);

  histogram_tester.ExpectTotalCount("Autofill.Autocomplete.Table.EntriesCount",
                                    0);
  histogram_tester.ExpectTotalCount(
      "Autofill.Autocomplete.Table.EntriesCount.NameOnly", 0);
  histogram_tester.ExpectTotalCount(
      "Autofill.Autocomplete.Table.EntriesCount.NameAndLabel", 0);
  histogram_tester.ExpectTotalCount(
      "Autofill.Autocomplete.Table.LabelSaturation", 0);
  histogram_tester.ExpectTotalCount(
      "Autofill.Autocomplete.Table.ReusedEntriesPercentage", 0);
}

// Tests that table stats are not queried when
// kAutofillRecordAutocompleteTableStats is disabled.
TEST_F(AutocompleteHistoryManagerTest,
       TableStats_NotQueriedWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillRecordAutocompleteTableStats);

  EXPECT_CALL(*web_data_service_, GetAutocompleteTableStats).Times(0);
  AutocompleteHistoryManager manager(web_data_service_, prefs_.get());
  task_environment_.FastForwardBy(
      AutocompleteHistoryManager::kTableStatsRecordingDelay);
}

// Tests that table stats are not queried if the manager is destroyed before
// the delay has passed.
TEST_F(AutocompleteHistoryManagerTest,
       TableStats_NotQueriedWhenDestroyedBeforeDelay) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillRecordAutocompleteTableStats};

  EXPECT_CALL(*web_data_service_, GetAutocompleteTableStats).Times(0);
  {
    AutocompleteHistoryManager manager(web_data_service_, prefs_.get());
  }
  task_environment_.FastForwardBy(
      AutocompleteHistoryManager::kTableStatsRecordingDelay);
}

TEST_F(AutocompleteHistoryManagerTest,
       SuggestionsReturned_InvokeHandler_TwoRequests_OneHandler_Cancels) {
  int kTestDbQueryId_first = 100;
  int kTestDbQueryId_second = 101;

  std::vector<AutocompleteEntry> expected_values_first = {
      GetAutocompleteEntry(test_field_.name(), u"SomePrefixOne")};

  std::vector<AutocompleteEntry> expected_values_second = {
      GetAutocompleteEntry(test_field_.name(), u"SomePrefixTwo")};

  std::unique_ptr<WDTypedResult> mocked_results_first =
      GetMockedDbResults(expected_values_first);

  std::unique_ptr<WDTypedResult> mocked_results_second =
      GetMockedDbResults(expected_values_second);

  DbCallback db_callback_first;
  DbCallback db_callback_second;
  EXPECT_CALL(*web_data_service_,
              GetFormValuesForElementName(test_field_.name(),
                                          test_field_.value(), _, _))
      .WillOnce([&](auto, auto, int, DbCallback callback) {
        // Correctly move the move-only callback.
        db_callback_first = std::move(callback);
        // The function must return a handle.
        return kTestDbQueryId_first;
      })
      .WillOnce([&](auto, auto, int, DbCallback callback) {
        // Correctly move the move-only callback.
        db_callback_second = std::move(callback);
        // The function must return a handle.
        return kTestDbQueryId_second;
      });

  base::RunLoop run_loop;
  MockSuggestionsReturnedCallback mock_callback;
  EXPECT_CALL(mock_callback, Run).Times(0);
  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());

  EXPECT_CALL(*web_data_service_, CancelRequest(kTestDbQueryId_first)).Times(1);
  EXPECT_CALL(mock_callback,
              Run(test_field_.global_id(),
                  HasSingleSuggestionWithMainText(u"SomePrefixTwo")))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());

  ASSERT_FALSE(db_callback_second.is_null());
  std::move(db_callback_second)
      .Run(kTestDbQueryId_second, std::move(mocked_results_second));
  run_loop.Run();
}

TEST_F(AutocompleteHistoryManagerTest, SuggestionsReturned_CancelPendingQuery) {
  std::vector<AutocompleteEntry> expected_values_one = {
      GetAutocompleteEntry(test_field_.name(), u"SomePrefixOne")};
  std::unique_ptr<WDTypedResult> mocked_results_one =
      GetMockedDbResults(expected_values_one);

  // Simulate a request for autocomplete suggestions.
  DbCallback db_callback;
  EXPECT_CALL(*web_data_service_,
              GetFormValuesForElementName(test_field_.name(),
                                          test_field_.value(), _, _))
      .WillOnce([&](auto, auto, int, DbCallback callback) {
        db_callback = std::move(callback);
        return kTestDbQueryId;
      });

  base::RunLoop run_loop;
  MockSuggestionsReturnedCallback mock_callback;
  EXPECT_CALL(mock_callback, Run(test_field_.global_id(), IsEmpty()))
      .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());

  // Simulate cancelling the request.
  EXPECT_CALL(*web_data_service_, CancelRequest(kTestDbQueryId));
  autocomplete_manager_->CancelPendingQuery();

  ASSERT_FALSE(db_callback.is_null());
  std::move(db_callback).Run(kTestDbQueryId, std::move(mocked_results_one));
  run_loop.Run();
}

// Verify that no autocomplete suggestion is returned for a textarea.
TEST_F(AutocompleteHistoryManagerTest, NoAutocompleteSuggestionsForTextarea) {
  FormData form;
  form.set_name(u"MyForm");
  form.set_url(GURL("http://myform.com/form.html"));
  form.set_action(GURL("http://myform.com/submit.html"));

  FormFieldData field =
      CreateTestFormField("Address", "address", "", FormControlType::kTextArea);

  std::vector<AutocompleteEntry> expected_values = {
      GetAutocompleteEntry(test_field_.name(), u"SomePrefixOne")};
  std::unique_ptr<WDTypedResult> mocked_results =
      GetMockedDbResults(expected_values);

  DbCallback db_callback;
  EXPECT_CALL(*web_data_service_,
              GetFormValuesForElementName(test_field_.name(),
                                          test_field_.value(), _, _))
      .WillOnce([&](auto, auto, int, DbCallback callback) {
        db_callback = std::move(callback);
        return kTestDbQueryId;
      });

  MockSuggestionsReturnedCallback mock_callback;
  EXPECT_CALL(mock_callback, Run(test_field_.global_id(), SizeIs(1)));

  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());

  ASSERT_FALSE(db_callback.is_null());
  std::move(db_callback).Run(kTestDbQueryId, std::move(mocked_results));
}

TEST_F(AutocompleteHistoryManagerTest, DestructorCancelsRequests) {
  base::RunLoop run_loop;
  MockSuggestionsReturnedCallback mock_callback;

  EXPECT_CALL(*web_data_service_,
              GetFormValuesForElementName(test_field_.name(),
                                          test_field_.value(), _, _))
      .WillOnce([&run_loop]() {
        run_loop.Quit();
        return kTestDbQueryId;
      });

  // Simulate request for suggestions.
  autocomplete_manager_->OnGetSingleFieldSuggestions(
      test_form_data_, /*form=*/nullptr, test_field_,
      /*trigger_autofill_field=*/nullptr, autofill_client_,
      mock_callback.Get());
  run_loop.Run();

  // Expect a cancel call.
  EXPECT_CALL(*web_data_service_, CancelRequest(kTestDbQueryId));

  autocomplete_manager_.reset();

  EXPECT_TRUE(PendingQueryEmpty());
}

// Tests that a successful Autocomplete Retention Policy cleanup will
// overwrite the last cleaned major version preference.
TEST_F(AutocompleteHistoryManagerTest, EntriesCleanup_Success) {
  // Set Pref major version to some impossible number.
  prefs_->SetInteger(prefs::kAutocompleteLastVersionRetentionPolicy, -1);

  EXPECT_EQ(-1,
            prefs_->GetInteger(prefs::kAutocompleteLastVersionRetentionPolicy));

  bool cleanup_result = true;
  base::HistogramTester histogram_tester;
  MockSuggestionsReturnedCallback mock_callback;

  autocomplete_manager_->OnAutofillCleanupReturned(
      1, std::make_unique<WDResult<bool>>(AUTOFILL_CLEANUP_RESULT,
                                          cleanup_result));

  EXPECT_EQ(version_info::GetMajorVersionNumberAsInt(),
            prefs_->GetInteger(prefs::kAutocompleteLastVersionRetentionPolicy));
}

// Tests that a null result from `RemoveExpiredAutocompleteEntries` (e.g., on
// database failure) does not crash or update the last cleaned major version
// preference.
TEST_F(AutocompleteHistoryManagerTest,
       EntriesCleanup_NullResultDoesNotUpdatePref) {
  prefs_->SetInteger(prefs::kAutocompleteLastVersionRetentionPolicy, -1);

  EXPECT_CALL(*web_data_service_, RemoveExpiredAutocompleteEntries)
      .WillOnce([](WebDataServiceRequestCallback cb) {
        std::move(cb).Run(kTestDbQueryId, nullptr);
        return kTestDbQueryId;
      });
  AutocompleteHistoryManager manager(web_data_service_, prefs_.get());

  EXPECT_EQ(-1,
            prefs_->GetInteger(prefs::kAutocompleteLastVersionRetentionPolicy));
}

// Tests that `IsFieldNameMeaningfulForAutocomplete` correctly filters out
// field names that are not meaningful for autocomplete.
TEST_F(AutocompleteHistoryManagerTest, IsFieldNameMeaningfulForAutocomplete) {
  auto IsMeaningful =
      &AutocompleteHistoryManager::IsFieldNameMeaningfulForAutocomplete;

  // Meaningful names.
  EXPECT_TRUE(IsMeaningful(u"first_name"));
  EXPECT_TRUE(IsMeaningful(u"address_line_1"));
  EXPECT_TRUE(IsMeaningful(u"city"));
  EXPECT_TRUE(IsMeaningful(u"search"));
  EXPECT_TRUE(IsMeaningful(u"payment_info"));
  EXPECT_TRUE(IsMeaningful(u"email_verification"));
  EXPECT_TRUE(IsMeaningful(u"verification"));
  EXPECT_TRUE(IsMeaningful(u"verify"));
  EXPECT_TRUE(IsMeaningful(u"security"));

  // Names that are not meaningful.
  EXPECT_FALSE(IsMeaningful(u"field1"));
  EXPECT_FALSE(IsMeaningful(u"field-2"));
  EXPECT_FALSE(IsMeaningful(u"field_3"));
  EXPECT_FALSE(IsMeaningful(u"input4"));
  EXPECT_FALSE(IsMeaningful(u"input-5"));
  EXPECT_FALSE(IsMeaningful(u"input_6"));
  EXPECT_FALSE(IsMeaningful(u"mat-input7"));
  EXPECT_FALSE(IsMeaningful(u"mat-input-8"));
  EXPECT_FALSE(IsMeaningful(u"mat-input_9"));
  EXPECT_FALSE(IsMeaningful(u"title"));
  EXPECT_FALSE(IsMeaningful(u"tan"));
  EXPECT_FALSE(IsMeaningful(u"mfa_text_box"));
  EXPECT_FALSE(IsMeaningful(u"pw"));
  EXPECT_FALSE(IsMeaningful(u"pin"));
  EXPECT_FALSE(IsMeaningful(u"otp"));
  EXPECT_FALSE(IsMeaningful(u"otp_value"));
  EXPECT_FALSE(IsMeaningful(u"inline.otp.value"));
  EXPECT_FALSE(IsMeaningful(u"value_otp"));
  EXPECT_FALSE(IsMeaningful(u"cc_cvc"));
  EXPECT_FALSE(IsMeaningful(u"cvn_number"));
  EXPECT_FALSE(IsMeaningful(u"cvv"));
  EXPECT_FALSE(IsMeaningful(u"csc"));
  EXPECT_FALSE(IsMeaningful(u"my_csc_value"));
  EXPECT_FALSE(IsMeaningful(u"cvd"));
  EXPECT_FALSE(IsMeaningful(u"my_cvd_value"));
  EXPECT_FALSE(IsMeaningful(u"ccv"));
  EXPECT_FALSE(IsMeaningful(u"my_ccv_value"));
  EXPECT_FALSE(IsMeaningful(u"cvn"));
  EXPECT_FALSE(IsMeaningful(u"my_cvn_value"));
  EXPECT_FALSE(IsMeaningful(u"captcha_input"));
  EXPECT_FALSE(IsMeaningful(u"password"));
  EXPECT_FALSE(IsMeaningful(u"pass2"));
  EXPECT_FALSE(IsMeaningful(u"my_pass2_value"));
  EXPECT_FALSE(IsMeaningful(u"passcode123"));
  EXPECT_FALSE(IsMeaningful(u"pwd"));
  EXPECT_FALSE(IsMeaningful(u"my_pwd_value"));
  EXPECT_FALSE(IsMeaningful(u"senha"));
  EXPECT_FALSE(IsMeaningful(u"my_senha_value"));
  EXPECT_FALSE(IsMeaningful(u"pincode"));
  EXPECT_FALSE(IsMeaningful(u"my_pincode_value"));
  EXPECT_FALSE(IsMeaningful(u"flight_verification"));
  EXPECT_FALSE(IsMeaningful(u"card_verification"));
  EXPECT_FALSE(IsMeaningful(u"verification_code"));
  EXPECT_FALSE(IsMeaningful(u"verify_card"));
  EXPECT_FALSE(IsMeaningful(u"verify_code"));
  EXPECT_FALSE(IsMeaningful(u"security_code"));
  EXPECT_FALSE(IsMeaningful(u"card_security_code"));
  EXPECT_FALSE(IsMeaningful(u"verifycard"));
  EXPECT_FALSE(IsMeaningful(u"verify-card"));
  EXPECT_FALSE(IsMeaningful(u"verifycode"));
  EXPECT_FALSE(IsMeaningful(u"verify-code"));
  EXPECT_FALSE(IsMeaningful(u"security-code"));
  EXPECT_FALSE(IsMeaningful(u"securitycode"));
  EXPECT_FALSE(IsMeaningful(u"security_value"));
  EXPECT_FALSE(IsMeaningful(u"security-value"));
  EXPECT_FALSE(IsMeaningful(u"securityvalue"));
  EXPECT_FALSE(IsMeaningful(u"security_number"));
  EXPECT_FALSE(IsMeaningful(u"security-number"));
  EXPECT_FALSE(IsMeaningful(u"securitynumber"));
}

// Tests that fields with ineligible autocomplete types (e.g., credit card info,
// promo codes, IBANs, and autofilled loyalty cards) are filtered out and not
// saved.
TEST_F(AutocompleteHistoryManagerTest, ClassificationBasedFiltering) {
  FormData form = test::GetFormData(
      {.fields = {
           {.role = CREDIT_CARD_NUMBER, .value = u"1234567890123456"},
           {.role = CREDIT_CARD_VERIFICATION_CODE, .value = u"123"},
           {.role = CREDIT_CARD_STANDALONE_VERIFICATION_CODE, .value = u"456"},
           {.role = LOYALTY_MEMBERSHIP_ID, .value = u"999"},
           {.role = MERCHANT_PROMO_CODE, .value = u"PROMO123"},
           {.role = IBAN_VALUE, .value = u"DE75512108001245126199"},
           {.role = NAME_FIRST, .value = u"John"}}});

  FormStructure form_structure{form};
  ASSERT_EQ(7u, form_structure.field_count());

  test_api(form_structure)
      .SetFieldTypes({CREDIT_CARD_NUMBER, CREDIT_CARD_VERIFICATION_CODE,
                      CREDIT_CARD_STANDALONE_VERIFICATION_CODE,
                      LOYALTY_MEMBERSHIP_ID, MERCHANT_PROMO_CODE, IBAN_VALUE,
                      NAME_FIRST});

  // Mark the loyalty card field as autofilled.
  form_structure.field(3)->AddFieldModifier(FieldModifier::kAutofill);

  // Only the last field (NAME_FIRST) is saveable in Autocomplete.
  // Credit card numbers, CVC, Loyalty card (autofilled), Merchant Promo, and
  // IBAN fields are skipped.
  EXPECT_CALL(
      *(web_data_service_.get()),
      AddFormFields(ElementsAre(Property(&FormFieldData::value, u"John"))));

  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    &form_structure);
}

// Tests that CVC fields tagged through autocomplete attribute are not saved in
// history even when the type wasn't predicted or when JavaScript dynamically
// removes the `autocomplete` attribute before submission.
TEST_F(AutocompleteHistoryManagerTest,
       AutocompleteAttributeBasedFiltering_CvcWithoutTypePrediction) {
  FormData form =
      test::GetFormData({.fields = {{.role = CREDIT_CARD_VERIFICATION_CODE,
                                     .name = u"Name not matching CC regex",
                                     .value = u"000",
                                     .autocomplete_attribute = "cc-csc"},
                                    {.role = CREDIT_CARD_VERIFICATION_CODE,
                                     .name = u"Name not matching CC regex",
                                     .value = u"111"},
                                    {.role = CREDIT_CARD_VERIFICATION_CODE,
                                     .name = u"Name not matching CC regex",
                                     .value = u"222",
                                     .autocomplete_attribute = "cc-csc"}}});
  FormStructure form_structure{form};
  // Simulate rationalizing the types to UNKNOWN_TYPE.
  for (size_t i = 0; i < form_structure.field_count(); ++i) {
    form_structure.field(i)->SetTypeTo(
        AutofillType(UNKNOWN_TYPE), AutofillPredictionSource::kRationalization);
  }
  // Simulate JavaScript removing `autocomplete="cc-csc"` from field(2) before
  // submission; `FormStructure::UpdateFormData` preserves its cached
  // `html_type()`.
  std::vector<FormFieldData> updated_fields = form.ExtractFields();
  updated_fields[2].set_autocomplete_attribute("");
  updated_fields[2].set_parsed_autocomplete(std::nullopt);
  form.set_fields(std::move(updated_fields));
  test_api(form_structure).UpdateFormData(form);

  EXPECT_CALL(
      *(web_data_service_.get()),
      AddFormFields(ElementsAre(Property(&FormFieldData::value, u"111"))));

  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    &form_structure);
}

// Tests that fields with ineligible HTML autocomplete attributes (including
// multi-token attributes) are not saved in history even when the submitted form
// is not cached (i.e. `form` is null).
TEST_F(AutocompleteHistoryManagerTest,
       AutocompleteAttributeBasedFiltering_WithoutFormStructure) {
  FormData form = test::GetFormData(
      {.fields = {{.name = u"Name not matching CC regex",
                   .value = u"000",
                   .autocomplete_attribute = "cc-csc"},
                  {.name = u"Name not matching CC regex",
                   .value = u"111",
                   .autocomplete_attribute = "cc-number"},
                  {.name = u"Name not matching CC regex",
                   .value = u"222",
                   .autocomplete_attribute = "iban"},
                  {.name = u"Name not matching CC regex",
                   .value = u"333",
                   .autocomplete_attribute = "promo-code"},
                  {.name = u"Name not matching CC regex",
                   .value = u"pass123",
                   .autocomplete_attribute = "current-password"},
                  {.name = u"Name not matching CC regex",
                   .value = u"newpass123",
                   .autocomplete_attribute = "new-password"},
                  {.name = u"Name not matching CC regex",
                   .value = u"webauthnpass123",
                   .autocomplete_attribute =
                       "section-login current-password webauthn"},
                  {.name = u"Name not matching CC regex",
                   .value = u"mixedcasepass123",
                   .autocomplete_attribute = "Current-Password"},
                  {.name = u"Name not matching CC regex",
                   .value = u"uppercasepass123",
                   .autocomplete_attribute = "section-login NEW-PASSWORD"},
                  {.name = u"Name not matching CC regex",
                   .value = u"123456",
                   .autocomplete_attribute = "one-time-code"},
                  {.name = u"Name not matching CC regex",
                   .value = u"350",
                   .autocomplete_attribute = "section-pay billing cc-csc"},
                  {.name = u"Name not matching CC regex",
                   .value = u"444",
                   .autocomplete_attribute = "given-name"},
                  {.name = u"Name not matching CC regex",
                   .value = u"450",
                   .autocomplete_attribute = "unrecognized"},
                  {.name = u"Name not matching CC regex", .value = u"555"}}});

  EXPECT_CALL(
      *(web_data_service_.get()),
      AddFormFields(ElementsAre(Property(&FormFieldData::value, u"444"),
                                Property(&FormFieldData::value, u"450"),
                                Property(&FormFieldData::value, u"555"))));

  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    /*form=*/nullptr);
}

// Tests that fields with sensitive HTML autocomplete attributes (passwords,
// one-time codes, payment tokens) are not saved in autocomplete history even
// when their predicted type is UNKNOWN_TYPE.
TEST_F(AutocompleteHistoryManagerTest,
       AutocompleteAttributeBasedFiltering_PasswordAndSensitiveFields) {
  FormData form = test::GetFormData(
      {.fields = {
           {.name = u"f0",
            .value = u"pass123",
            .autocomplete_attribute = "current-password"},
           {.name = u"f1",
            .value = u"newpass123",
            .autocomplete_attribute = "new-password"},
           {.name = u"f1b",
            .value = u"mixedpass123",
            .autocomplete_attribute = "Current-Password"},
           {.name = u"f1c",
            .value = u"uppernewpass123",
            .autocomplete_attribute = "NEW-PASSWORD"},
           {.name = u"f2",
            .value = u"123456",
            .autocomplete_attribute = "one-time-code"},
           {.name = u"f3", .value = u"999", .autocomplete_attribute = "cc-csc"},
           {.name = u"f4",
            .value = u"1234123412341234",
            .autocomplete_attribute = "cc-number"},
           {.name = u"f5",
            .value = u"DE89370400440532013000",
            .autocomplete_attribute = "iban"},
           {.name = u"f6",
            .value = u"PROMO2026",
            .autocomplete_attribute = "promo-code"},
           {.name = u"f7",
            .value = u"John",
            .autocomplete_attribute = "given-name"}}});
  FormStructure form_structure{form};
  for (size_t i = 0; i < form_structure.field_count(); ++i) {
    form_structure.field(i)->SetTypeTo(
        AutofillType(UNKNOWN_TYPE), AutofillPredictionSource::kRationalization);
  }

  EXPECT_CALL(
      *(web_data_service_.get()),
      AddFormFields(ElementsAre(Property(&FormFieldData::value, u"John"))));

  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    &form_structure);
}

// Tests that values from malformed HTML `autocomplete` attributes containing a
// sensitive token are not saved into autocomplete history.
TEST_F(AutocompleteHistoryManagerTest,
       AutocompleteAttributeBasedFiltering_MalformedSensitiveTokens) {
  FormData form = test::GetFormData(
      {.fields = {{.name = u"f0",
                   .value = u"pass123",
                   .autocomplete_attribute = "current-password bogus"},
                  {.name = u"f1",
                   .value = u"newpass123",
                   .autocomplete_attribute = "bogus NEW-PASSWORD"},
                  {.name = u"f2",
                   .value = u"123456",
                   .autocomplete_attribute = "one-time-code bogus"},
                  {.name = u"f3",
                   .value = u"731",
                   .autocomplete_attribute = "bogus Cc-CsC"},
                  {.name = u"f4",
                   .value = u"1234",
                   .autocomplete_attribute = "cc-number bogus"},
                  {.name = u"f5",
                   .value = u"9876",
                   .autocomplete_attribute = "bogus IBAN bogus"},
                  {.name = u"f6",
                   .value = u"PROMO2026",
                   .autocomplete_attribute = "bogus promo-code"},
                  {.name = u"f7",
                   .value = u"John",
                   .autocomplete_attribute = "bogus given-name"}}});

  ASSERT_THAT(form.fields(), Each(Property(&FormFieldData::parsed_autocomplete,
                                           std::nullopt)));
  EXPECT_CALL(
      *web_data_service_,
      AddFormFields(ElementsAre(Property(&FormFieldData::value, u"John"))));

  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    /*form=*/nullptr);
}

// Tests that values from non-sensitive HTML `autocomplete` attributes
// containing a sensitive token name only as a substring (such as "iban" inside
// "citibank") are saved into autocomplete history.
TEST_F(AutocompleteHistoryManagerTest,
       AutocompleteAttributeBasedFiltering_SensitiveSubstringInOtherToken) {
  FormData form = test::GetFormData(
      {.fields = {{.name = u"f0",
                   .value = u"bank_val",
                   .autocomplete_attribute = "citibank"},
                  {.name = u"f1",
                   .value = u"John",
                   .autocomplete_attribute = "section-citibank given-name"}}});

  EXPECT_CALL(
      *web_data_service_,
      AddFormFields(ElementsAre(Property(&FormFieldData::value, u"bank_val"),
                                Property(&FormFieldData::value, u"John"))));

  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    /*form=*/nullptr);
}

// Tests that fields with predicted password or sensitive types are not saved
// in autocomplete history even when submitted with text form control types.
TEST_F(AutocompleteHistoryManagerTest,
       PredictedTypeBasedFiltering_PasswordAndSensitiveFields) {
  FormData form = test::GetFormData(
      {.fields = {{.name = u"f0", .value = u"secret_pwd"},
                  {.name = u"f1", .value = u"new_secret_pwd"},
                  {.name = u"f2", .value = u"probably_new_pwd"},
                  {.name = u"f3", .value = u"account_creation_pwd"},
                  {.name = u"f4", .value = u"confirm_pwd"},
                  {.name = u"f5", .value = u"654321"},
                  {.name = u"f6", .value = u"Jane Doe"}}});
  FormStructure form_structure{form};
  ASSERT_EQ(7u, form_structure.field_count());
  test_api(form_structure)
      .SetFieldTypes({PASSWORD, NEW_PASSWORD, PROBABLY_NEW_PASSWORD,
                      ACCOUNT_CREATION_PASSWORD, CONFIRMATION_PASSWORD,
                      ONE_TIME_CODE, NAME_FULL});

  EXPECT_CALL(
      *(web_data_service_.get()),
      AddFormFields(ElementsAre(Property(&FormFieldData::value, u"Jane Doe"))));

  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    &form_structure);
}

// Tests that fields with a password type in a secondary `server_predictions()`
// slot (beyond index 0, which Password Manager still inspects) are not saved in
// autocomplete history even when the primary server prediction is saveable.
TEST_F(AutocompleteHistoryManagerTest,
       PredictedTypeBasedFiltering_SecondaryServerPasswordPrediction) {
  FormData form = test::GetFormData(
      {.fields = {{.name = u"f0", .value = u"secret_pwd"},
                  {.name = u"f1", .value = u"account_creation_pwd"},
                  {.name = u"f2", .value = u"confirm_pwd"},
                  {.name = u"f3", .value = u"Jane Doe"}}});
  FormStructure form_structure{form};
  ASSERT_EQ(4u, form_structure.field_count());

  auto make_prediction = [](FieldType type) {
    FieldPrediction prediction;
    prediction.set_type(type);
    prediction.set_source(FieldPrediction::SOURCE_AUTOFILL_DEFAULT);
    return prediction;
  };
  form_structure.field(0)->set_server_predictions(
      {make_prediction(UNKNOWN_TYPE), make_prediction(PASSWORD)});
  form_structure.field(1)->set_server_predictions(
      {make_prediction(USERNAME), make_prediction(ACCOUNT_CREATION_PASSWORD)});
  form_structure.field(2)->set_server_predictions(
      {make_prediction(NAME_FIRST), make_prediction(CONFIRMATION_PASSWORD)});
  form_structure.field(3)->set_server_predictions(
      {make_prediction(NAME_FULL), make_prediction(USERNAME)});

  EXPECT_CALL(
      *(web_data_service_.get()),
      AddFormFields(ElementsAre(Property(&FormFieldData::value, u"Jane Doe"))));

  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    &form_structure);
}

// Tests that fields classified as passwords by the on-device Password Manager
// ML model are not saved in autocomplete history even when
// `AutofillField::Type()` remains `UNKNOWN_TYPE`.
TEST_F(AutocompleteHistoryManagerTest,
       PredictedTypeBasedFiltering_PasswordManagerMlPrediction) {
  FormData form = test::GetFormData(
      {.fields = {{.name = u"f0", .value = u"ml_pwd"},
                  {.name = u"f1", .value = u"ml_account_creation_pwd"},
                  {.name = u"f2", .value = u"ml_new_pwd"},
                  {.name = u"f3", .value = u"ml_probably_new_pwd"},
                  {.name = u"f4", .value = u"ml_confirm_pwd"},
                  {.name = u"f5", .value = u"ml_otp"},
                  {.name = u"f6", .value = u"alice"}}});
  FormStructure form_structure{form};
  ASSERT_EQ(7u, form_structure.field_count());

  form_structure.field(0)->set_heuristic_type(
      HeuristicSource::kPasswordManagerMachineLearning, PASSWORD);
  form_structure.field(1)->set_heuristic_type(
      HeuristicSource::kPasswordManagerMachineLearning,
      ACCOUNT_CREATION_PASSWORD);
  form_structure.field(2)->set_heuristic_type(
      HeuristicSource::kPasswordManagerMachineLearning, NEW_PASSWORD);
  form_structure.field(3)->set_heuristic_type(
      HeuristicSource::kPasswordManagerMachineLearning, PROBABLY_NEW_PASSWORD);
  form_structure.field(4)->set_heuristic_type(
      HeuristicSource::kPasswordManagerMachineLearning, CONFIRMATION_PASSWORD);
  form_structure.field(5)->set_heuristic_type(
      HeuristicSource::kPasswordManagerMachineLearning, ONE_TIME_CODE);
  form_structure.field(6)->set_heuristic_type(
      HeuristicSource::kPasswordManagerMachineLearning, USERNAME);

  EXPECT_CALL(
      *(web_data_service_.get()),
      AddFormFields(ElementsAre(Property(&FormFieldData::value, u"alice"))));

  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    &form_structure);
}

// Tests that fields dynamically injected into an already cached form right
// before submission (`form` is non-null, `autofill_field` is null) still have
// their HTML `autocomplete` attribute validated.
TEST_F(AutocompleteHistoryManagerTest,
       AutocompleteAttributeBasedFiltering_UnmatchedFieldInCachedForm) {
  FormData form =
      test::GetFormData({.fields = {{.role = NAME_FIRST, .value = u"John"}}});
  FormStructure form_structure{form};
  test_api(form_structure).SetFieldTypes({NAME_FIRST});

  std::vector<FormFieldData> submitted_fields = form.fields();
  submitted_fields.push_back(
      test::GetFormFieldData({.name = u"Name not matching CC regex",
                              .value = u"999",
                              .autocomplete_attribute = "cc-csc"}));
  submitted_fields.push_back(
      test::GetFormFieldData({.name = u"Name not matching CC regex",
                              .value = u"Doe",
                              .autocomplete_attribute = "family-name"}));

  EXPECT_CALL(
      *web_data_service_,
      AddFormFields(ElementsAre(Property(&FormFieldData::value, u"John"),
                                Property(&FormFieldData::value, u"Doe"))));

  autocomplete_manager_->OnWillSubmitFormWithFields(submitted_fields,
                                                    &form_structure);
}

// Tests that loyalty card fields are saved in autocomplete history if they
// were entered manually (i.e., not autofilled).
TEST_F(AutocompleteHistoryManagerTest, LoyaltyCardManualEntryIsSaved) {
  FormData form = test::GetFormData(
      {.fields = {{.role = LOYALTY_MEMBERSHIP_ID, .value = u"999"}}});

  FormStructure form_structure{form};
  ASSERT_EQ(1u, form_structure.field_count());

  test_api(form_structure).SetFieldTypes({LOYALTY_MEMBERSHIP_ID});

  // Since last_modifier is NOT kAutofill, it should be saved.
  EXPECT_CALL(
      *(web_data_service_.get()),
      AddFormFields(ElementsAre(Property(&FormFieldData::value, u"999"))));

  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    &form_structure);
}

// Tests that fields autofilled by standard Autofill or Autocomplete are not
// saved to the Autocomplete database during form submission.
TEST_F(AutocompleteHistoryManagerTest, PreventSavingAutofilledFields) {
  FormData form = test::GetFormData(
      {.fields = {
           {.role = NAME_FIRST, .value = u"John"},
           {.role = NAME_LAST, .value = u"Doe"},
           {.role = EMAIL_ADDRESS, .value = u"john.doe@example.com"},
       }});

  FormStructure form_structure{form};
  ASSERT_EQ(3u, form_structure.field_count());

  test_api(form_structure)
      .SetFieldTypes({NAME_FIRST, NAME_LAST, EMAIL_ADDRESS});

  // field(0) (NAME_FIRST) is autofilled by address Autofill.
  form_structure.field(0)->AddFieldModifier(FieldModifier::kAutofill);
  form_structure.field(0)->set_filling_product(FillingProduct::kAddress);

  // field(1) (NAME_LAST) is autocompleted (filled by single field
  // autocomplete).
  form_structure.field(1)->AddFieldModifier(FieldModifier::kAutofill);
  form_structure.field(1)->set_filling_product(FillingProduct::kAutocomplete);

  // field(2) (EMAIL_ADDRESS) is not autofilled.

  // Only field(2) (EMAIL_ADDRESS) is saveable in Autocomplete.
  // Field(0) is skipped because it was autofilled by address Autofill.
  // Field(1) is skipped because it was autocompleted (and not edited).
  EXPECT_CALL(*(web_data_service_.get()),
              AddFormFields(ElementsAre(
                  Property(&FormFieldData::value, u"john.doe@example.com"))));

  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    &form_structure);
}

// Tests that if a field was autocompleted (filled by Autocomplete) and then
// edited by the user, the user-edited value is allowed to be saved to the
// Autocomplete database. However, if a field was filled by a structured
// Autofill product and then edited, it is still prevented from being saved.
TEST_F(AutocompleteHistoryManagerTest,
       PreventSavingAutofilledFields_AllowEditedAutocomplete) {
  FormData form =
      test::GetFormData({.fields = {
                             {.role = NAME_FIRST, .value = u"JohnEdited"},
                             {.role = NAME_LAST, .value = u"DoeEdited"},
                         }});

  FormStructure form_structure{form};
  ASSERT_EQ(2u, form_structure.field_count());

  test_api(form_structure).SetFieldTypes({NAME_FIRST, NAME_LAST});

  // field(0) (NAME_FIRST) is autofilled by address Autofill and then edited.
  form_structure.field(0)->AddFieldModifier(FieldModifier::kAutofill);
  form_structure.field(0)->set_filling_product(FillingProduct::kAddress);
  form_structure.field(0)->AddFieldModifier(FieldModifier::kUser);

  // field(1) (NAME_LAST) is autocompleted and then edited.
  form_structure.field(1)->AddFieldModifier(FieldModifier::kAutofill);
  form_structure.field(1)->set_filling_product(FillingProduct::kAutocomplete);
  form_structure.field(1)->AddFieldModifier(FieldModifier::kUser);

  // Only field(1) is saveable because it was autocompleted and then edited.
  // Field(0) is skipped because it was autofilled by address Autofill and
  // edited.
  EXPECT_CALL(*(web_data_service_.get()),
              AddFormFields(
                  ElementsAre(Property(&FormFieldData::value, u"DoeEdited"))));

  autocomplete_manager_->OnWillSubmitFormWithFields(form.fields(),
                                                    &form_structure);
}

// Tests that fields marked as autofilled by the renderer
// (`is_autofilled_according_to_renderer`) are not saved to Autocomplete
// history even when `form` is null, `autofill_field` is null, or
// `FormStructure` lost its `FieldModifier::kAutofill` history.
TEST_F(AutocompleteHistoryManagerTest,
       PreventSavingAutofilledFields_RendererAutofilledFallback) {
  // Case 1: Uncached submission (`form` is null) where Autofill filled a value
  // (e.g. CVC into a field named "verification") before re-rooting/eviction.
  FormData uncached_form = test::GetFormData({
      .fields = {{.name = u"verification",
                  .value = u"123",
                  .is_autofilled_according_to_renderer = true},
                 {.name = u"search",
                  .value = u"manual query",
                  .is_autofilled_according_to_renderer = false}},
  });

  EXPECT_CALL(*web_data_service_,
              AddFormFields(ElementsAre(
                  Property(&FormFieldData::value, u"manual query"))));
  autocomplete_manager_->OnWillSubmitFormWithFields(uncached_form.fields(),
                                                    /*form=*/nullptr);

  // Case 2: Cached submission where field(0) was re-parsed without
  // `FieldModifier::kAutofill` and an unmatched autofilled field was injected.
  FormData cached_form = test::GetFormData({
      .fields = {{.name = u"verification",
                  .value = u"456",
                  .is_autofilled_according_to_renderer = true},
                 {.name = u"city",
                  .value = u"Munich",
                  .is_autofilled_according_to_renderer = false}},
  });
  FormStructure form_structure{cached_form};

  std::vector<FormFieldData> submitted_fields = cached_form.fields();
  submitted_fields.push_back(test::GetFormFieldData({
      .name = u"security",
      .value = u"789",
      .is_autofilled_according_to_renderer = true,
  }));

  EXPECT_CALL(
      *web_data_service_,
      AddFormFields(ElementsAre(Property(&FormFieldData::value, u"Munich"))));
  autocomplete_manager_->OnWillSubmitFormWithFields(submitted_fields,
                                                    &form_structure);
}

}  // namespace autofill
