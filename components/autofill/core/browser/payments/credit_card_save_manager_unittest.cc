// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/credit_card_save_manager.h"

#include <stddef.h>

#include <algorithm>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/i18n/language_tag.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/metrics_hashes.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/autofill/core/browser/autofill_field_test_api.h"
#include "components/autofill/core/browser/crowdsourcing/test_votes_uploader.h"
#include "components/autofill/core/browser/data_manager/addresses/address_data_manager.h"
#include "components/autofill/core/browser/data_manager/addresses/address_data_manager_test_api.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/payments/test_payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/data_manager/test_personal_data_manager.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_profile.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/form_import/form_data_importer.h"
#include "components/autofill/core/browser/form_import/form_data_importer_test_api.h"
#include "components/autofill/core/browser/form_import/payments/payments_form_data_importer.h"
#include "components/autofill/core/browser/form_import/payments/payments_form_data_importer_test_api.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/with_test_autofill_client_driver_manager.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/metrics/payments/cardholder_name_update_flow_metrics.h"
#include "components/autofill/core/browser/metrics/payments/credit_card_save_metrics.h"
#include "components/autofill/core/browser/metrics/payments/payments_rpc_metrics.h"
#include "components/autofill/core/browser/payments/client_behavior_constants.h"
#include "components/autofill/core/browser/payments/iban_save_manager.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/payments/payments_customer_data.h"
#include "components/autofill/core/browser/payments/payments_util.h"
#include "components/autofill/core/browser/payments/test/mock_multiple_request_payments_network_interface.h"
#include "components/autofill/core/browser/payments/test/mock_virtual_card_enrollment_manager.h"
#include "components/autofill/core/browser/payments/test_credit_card_save_manager.h"
#include "components/autofill/core/browser/payments/test_legal_message_line.h"
#include "components/autofill/core/browser/payments/test_payments_autofill_client.h"
#include "components/autofill/core/browser/payments/test_payments_network_interface.h"
#include "components/autofill/core/browser/payments/test_virtual_card_enrollment_manager.h"
#include "components/autofill/core/browser/payments/virtual_card_enrollment_manager_test_api.h"
#include "components/autofill/core/browser/payments/wallet_reminder_notice_manager.h"
#include "components/autofill/core/browser/strike_databases/payments/cardholder_name_fix_flow_strike_database.h"
#include "components/autofill/core/browser/strike_databases/payments/test_credit_card_save_strike_database.h"
#include "components/autofill/core/browser/strike_databases/payments/test_strike_database.h"
#include "components/autofill/core/browser/strike_databases/payments/virtual_card_enrollment_strike_database.h"
#include "components/autofill/core/browser/studies/autofill_experiments.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service.h"
#include "components/autofill/core/common/autocomplete_parsing_util.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/credit_card_network_identifiers.h"
#include "components/autofill/core/common/credit_card_number_validation.h"
#include "components/autofill/core/common/form_data.h"
#include "components/autofill/core/common/form_data_test_api.h"
#include "components/autofill/core/common/form_field_data.h"
#include "components/prefs/pref_service.h"
#include "components/sync/test/test_sync_service.h"
#include "components/ukm/test_ukm_recorder.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_source.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace autofill {
namespace {

using base::ASCIIToUTF16;
using ::base::test::RunOnceCallback;
using test::CreateTestAddressFormData;
using test::CreateTestFormField;
using ::testing::_;
using ::testing::A;
using ::testing::AtLeast;
using ::testing::DoAll;
using ::testing::ElementsAre;
using ::testing::Field;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::SaveArg;
using ::testing::UnorderedElementsAre;

using UkmCardUploadDecisionType = ukm::builders::Autofill_CardUploadDecision;
using SaveCardPromptResult = autofill_metrics::SaveCardPromptResult;
using SaveCardPromptResultPerSubmissionSource =
    autofill_metrics::SaveCardPromptResultPerSubmissionSource;
using SaveCreditCardOptions =
    payments::PaymentsAutofillClient::SaveCreditCardOptions;
using SaveCardOfferUserDecision =
    payments::PaymentsAutofillClient::SaveCardOfferUserDecision;
using UserProvidedCardDetails =
    payments::PaymentsAutofillClient::UserProvidedCardDetails;

constexpr bool is_mobile_build = BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS);

#if !BUILDFLAG(IS_IOS)
base::TimeDelta kVeryLargeDelta = base::Days(365) * 75;
#endif

std::string FiveMonthsFromNow() {
  base::Time::Exploded now;
  base::Time::Now().LocalExplode(&now);
  return base::StringPrintf("%02d", (now.month + 4) % 12 + 1);
}

std::string FiveYearsFromNow() {
  base::Time::Exploded now;
  base::Time::Now().LocalExplode(&now);
  return base::NumberToString(now.year + 5);
}

// Used to configure form for |CreateTestCreditCardFormData|.
struct CreditCardFormOptions {
  CreditCardFormOptions& with_is_https(bool b) {
    is_https = b;
    return *this;
  }

  CreditCardFormOptions& with_split_names(bool b) {
    split_names = b;
    return *this;
  }

  CreditCardFormOptions& with_is_from_non_focusable_form(bool b) {
    is_from_non_focusable_form = b;
    return *this;
  }

  CreditCardFormOptions& with_is_google_host(bool b) {
    is_google_host = b;
    return *this;
  }
  // True if the scheme of a form is https.
  bool is_https = true;
  // True if the form is using both first name and last name field.
  bool split_names = false;
  // True if the form is a non-focusable form, such as a form that is hidden
  // after information has been entered into it.
  bool is_from_non_focusable_form = false;
  // True if the form is from Google-hosted website, such as payments.google.com
  // or YouTube.
  bool is_google_host = false;
};

class MockPaymentsDataManager : public TestPaymentsDataManager {
 public:
  using TestPaymentsDataManager::TestPaymentsDataManager;
  MOCK_METHOD(void, OnUserAcceptedUpstreamOffer, (), (override));
  MOCK_METHOD(void,
              AddServerCvc,
              (int64_t instrument_id, const std::u16string& cvc),
              (override));
  MOCK_METHOD(bool, SaveCardLocallyIfNew, (const CreditCard& card), (override));
  MOCK_METHOD(void,
              UpdateLocalCvc,
              (const std::string& guid, const std::u16string& cvc),
              (override));
  MOCK_METHOD(void,
              UpdateServerCvc,
              (int64_t instrument_id, const std::u16string& cvc),
              (override));
};

class MockPaymentsAutofillClient : public payments::TestPaymentsAutofillClient {
 public:
  explicit MockPaymentsAutofillClient(AutofillClient* client)
      : payments::TestPaymentsAutofillClient(client) {}
  ~MockPaymentsAutofillClient() override = default;

  MOCK_METHOD(void,
              ShowSaveCreditCardLocally,
              (const CreditCard&,
               SaveCreditCardOptions,
               payments::PaymentsAutofillClient::LocalSaveCardPromptCallback),
              (override));
  MOCK_METHOD(void,
              ShowSaveCreditCardToCloud,
              (const CreditCard&,
               const LegalMessageLines&,
               SaveCreditCardOptions,
               payments::PaymentsAutofillClient::UploadSaveCardPromptCallback),
              (override));
  MOCK_METHOD(
      void,
      CreditCardUploadCompleted,
      (payments::PaymentsAutofillClient::PaymentsRpcResult result,
       std::optional<PaymentsAutofillClient::OnConfirmationClosedCallback>
           on_confirmation_closed_callback),
      (override));
  MOCK_METHOD(bool, LocalCardSaveIsSupported, (), (override));
  MOCK_METHOD(void, HideSaveCardPrompt, (), (override));

#if BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(void,
              ConfirmAccountNameFixFlow,
              (base::OnceCallback<void(const std::u16string&)> callback),
              (override));
  MOCK_METHOD(void,
              ConfirmExpirationDateFixFlow,
              (const CreditCard& card,
               base::OnceCallback<void(const std::u16string&,
                                       const std::u16string&)> callback),
              (override));
#endif  // BUILDFLAG(IS_ANDROID)

  // Used in tests to ensure that:
  // 1) ShowSaveCreditCardLocally() was called.
  // 2) The SaveCreditCardOptions::show_prompt matches the `prompt_shown` param.
  void ExpectLocalSaveWithPromptShown(bool prompt_shown) {
    EXPECT_CALL(*this, ShowSaveCreditCardLocally(
                           /*card=*/_,
                           /*options=*/
                           Field(&payments::PaymentsAutofillClient::
                                     SaveCreditCardOptions::show_prompt,
                                 prompt_shown),
                           /*callback=*/_));
  }

  // Used in tests to set what SaveCardOfferUserDecision the
  // ShowSaveCreditCardLocally() method should call the callback with.
  void SetLocalSaveCallbackOfferDecision(
      SaveCardOfferUserDecision offer_decision) {
    ON_CALL(*this, ShowSaveCreditCardLocally)
        .WillByDefault(
            [offer_decision](
                const CreditCard&, SaveCreditCardOptions,
                payments::PaymentsAutofillClient::LocalSaveCardPromptCallback
                    callback) { std::move(callback).Run(offer_decision); });
  }

  // Used in tests to ensure that:
  // 1) ShowSaveCreditCardToCloud() was called.
  // 2) The SaveCreditCardOptions::show_prompt matches the `prompt_shown` param.
  void ExpectCloudSaveWithPromptShown(bool prompt_shown) {
    EXPECT_CALL(*this, ShowSaveCreditCardToCloud(
                           _, _,
                           Field(&payments::PaymentsAutofillClient::
                                     SaveCreditCardOptions::show_prompt,
                                 prompt_shown),
                           _));
  }

  // Used in tests to set what SaveCardOfferUserDecision the
  // ShowSaveCreditCardToCloud() method should call the callback with.
  void SetCloudSaveCallbackOfferDecision(
      SaveCardOfferUserDecision offer_decision,
      UserProvidedCardDetails user_provided_details = {}) {
    ON_CALL(*this, ShowSaveCreditCardToCloud)
        .WillByDefault(
            [offer_decision, user_provided_details](
                const CreditCard&, const LegalMessageLines&,
                SaveCreditCardOptions,
                payments::PaymentsAutofillClient::UploadSaveCardPromptCallback
                    callback) {
              std::move(callback).Run(offer_decision, user_provided_details);
            });
  }

#if BUILDFLAG(IS_ANDROID)
  void ExpectAccountFixFlow(const std::u16string& cardholder_name) {
    EXPECT_CALL(*this, ConfirmAccountNameFixFlow)
        .WillOnce(RunOnceCallback<0>(cardholder_name));
  }

  void ExpectExpirationDateFixFlow(const std::u16string& month,
                                   const std::u16string& year) {
    EXPECT_CALL(*this, ConfirmExpirationDateFixFlow)
        .WillOnce(RunOnceCallback<1>(month, year));
  }
#endif  // BUILDFLAG(IS_ANDROID)
};

class MockWalletReminderNoticeManager
    : public payments::WalletReminderNoticeManager {
 public:
  explicit MockWalletReminderNoticeManager(AutofillClient* client)
      : WalletReminderNoticeManager(client) {}
  ~MockWalletReminderNoticeManager() override = default;

  MOCK_METHOD(void, ShowWalletReminderNotice, (FlowType), (override));
};

// A mock AutofillClient using the `MockPaymentsDataManager` and
// `MockPaymentsAutofillClient`.
class MockAutofillClient : public TestAutofillClient {
 public:
  MockAutofillClient() {
    TestPersonalDataManager& pdm = GetPersonalDataManager();
    pdm.set_payments_data_manager(
        std::make_unique<testing::NiceMock<MockPaymentsDataManager>>());
    pdm.test_payments_data_manager().SetPrefService(GetPrefs());
    set_payments_autofill_client(
        std::make_unique<testing::NiceMock<MockPaymentsAutofillClient>>(this));
  }
  ~MockAutofillClient() override = default;
};

}  // namespace
// The anonymous namespace needs to end here because of `friend`ships between
// the tests and the production code.

class CreditCardSaveManagerTest
    : public testing::Test,
      public WithTestAutofillClientDriverManager<
          MockAutofillClient,
          TestAutofillDriver,
          TestBrowserAutofillManager,
          testing::NiceMock<MockPaymentsAutofillClient>> {
 public:
  void SetUp() override {
    // Change the year to be 20XX.
    task_environment_.FastForwardBy(base::Days(365) * 31);
    InitAutofillClient();
    autofill_client().set_test_strike_database(
        std::make_unique<TestStrikeDatabase>());
    test_api(personal_data().address_data_manager())
        .set_auto_accept_address_imports(true);
    personal_data().SetSyncServiceForTest(&sync_service_);
    CreateAndActivateAutofillDriver();
    payments_autofill_client().set_payments_network_interface(
        std::make_unique<payments::TestPaymentsNetworkInterface>(
            autofill_client().GetURLLoaderFactory(),
            autofill_client().GetIdentityManager(), &personal_data()));
    payments_autofill_client().set_multiple_request_payments_network_interface(
        std::make_unique<payments::MockMultipleRequestPaymentsNetworkInterface>(
            autofill_client().GetURLLoaderFactory(),
            *autofill_client().GetIdentityManager()));
    payments_autofill_client().set_virtual_card_enrollment_manager(
        std::make_unique<MockVirtualCardEnrollmentManager>(
            &payments_data_manager(),
            &multiple_request_payments_network_interface(),
            &autofill_client()));
    payments_autofill_client().set_wallet_reminder_notice_manager(
        std::make_unique<testing::NiceMock<MockWalletReminderNoticeManager>>(
            &autofill_client()));
    payments_autofill_client().SetLocalSaveCallbackOfferDecision(
        SaveCardOfferUserDecision::kAccepted);
    payments_autofill_client().SetCloudSaveCallbackOfferDecision(
        SaveCardOfferUserDecision::kAccepted);
    auto credit_card_save_manager =
        std::make_unique<TestCreditCardSaveManager>(&autofill_client());
    credit_card_save_manager->SetCreditCardUploadEnabled(true);
    test_api(
        autofill_client().GetFormDataImporter()->GetPaymentsFormDataImporter())
        .set_credit_card_save_manager(std::move(credit_card_save_manager));
    autofill_client().GetStrikeDatabase();
    autofill_client().GetVotesUploader().set_expected_observed_submission(true);
    ON_CALL(payments_autofill_client(), LocalCardSaveIsSupported)
        .WillByDefault(Return(true));
  }

  void TearDown() override {
    DeleteAllAutofillDrivers();
    DestroyAutofillClient();
  }

  // TODO(crbug.com/40818490): Refactor to use the real CreditCardSaveManager.
  // Ends up getting owned (and destroyed) by TestFormDataImporter:
  TestCreditCardSaveManager& credit_card_save_manager() {
    return static_cast<TestCreditCardSaveManager&>(
        *autofill_client()
             .GetFormDataImporter()
             ->GetPaymentsFormDataImporter()
             .GetCreditCardSaveManager());
  }

  void FormsSeen(const std::vector<FormData>& forms) {
    autofill_manager().OnFormsSeen(/*updated_forms=*/forms,
                                   /*removed_forms=*/{},
                                   AutofillManagerTestApi::pass_key());
  }

  void FormSubmitted(const FormData& form) {
    autofill_manager().OnFormSubmitted(form,
                                       mojom::SubmissionSource::FORM_SUBMISSION,
                                       AutofillManagerTestApi::pass_key());
  }

  // Offers to save `test::GetCreditCard()` as a new card for a form submitted
  // from `submission_source`. Offers upload save if
  // `is_credit_card_upstream_enabled` is true, and local save otherwise.
  void OfferToSaveNewCard(mojom::SubmissionSource submission_source,
                          bool is_credit_card_upstream_enabled) {
    FormData form;
    FormStructure form_structure(form);
    form_structure.set_submission_source(submission_source);
    credit_card_save_manager().ProceedWithSavingIfApplicable(
        form_structure, test::GetCreditCard(),
        payments::PaymentsFormDataImporter::CreditCardImportType::kNewCard,
        is_credit_card_upstream_enabled,
        autofill_driver().GetPageUkmSourceId());
  }

  void UserHasAcceptedCardUpload(
      UserProvidedCardDetails user_provided_card_details) {
    credit_card_save_manager().OnUserDidDecideOnUploadSave(
        mojom::SubmissionSource::FORM_SUBMISSION,
        SaveCardOfferUserDecision::kAccepted, user_provided_card_details);
  }

  void UserDidDecideCvcLocalSave(SaveCardOfferUserDecision user_decision) {
    credit_card_save_manager().OnUserDidDecideOnCvcLocalSave(user_decision);
  }

  void UserHasAcceptedCvcUpload(
      UserProvidedCardDetails user_provided_card_details) {
    credit_card_save_manager().OnUserDidDecideOnCvcUploadSave(
        SaveCardOfferUserDecision::kAccepted, user_provided_card_details);
  }

  void SetCardDetailsForFixFlow(UserProvidedCardDetails user_provided_details) {
    // On Android, requesting expiration date or cardholder name has an
    // additional fix flow step. A combined fix flow is not supported.
#if BUILDFLAG(IS_ANDROID)
    if (!user_provided_details.cardholder_name.empty()) {
      ASSERT_TRUE(user_provided_details.expiration_date_month.empty());
      ASSERT_TRUE(user_provided_details.expiration_date_year.empty());

      payments_autofill_client().ExpectAccountFixFlow(
          user_provided_details.cardholder_name);
    } else {
      payments_autofill_client().ExpectExpirationDateFixFlow(
          user_provided_details.expiration_date_month,
          user_provided_details.expiration_date_year);
    }
#else
    payments_autofill_client().SetCloudSaveCallbackOfferDecision(
        SaveCardOfferUserDecision::kAccepted, user_provided_details);
#endif
  }

  // Returns a `FormData` with data corresponding to a simple credit card form.
  [[nodiscard]] FormData CreateTestCreditCardFormData(
      CreditCardFormOptions options = {}) {
    FormData form;
    form.set_name(u"MyForm");
    std::u16string scheme = options.is_https ? u"https://" : u"http://";
    std::u16string host =
        options.is_google_host ? u"pay.google.com" : u"myform.com";
    std::u16string root_host =
        options.is_google_host ? u"pay.google.com" : u"myform.root.com";
    std::u16string form_path = u"/form.html";
    std::u16string submit_path = u"/submit.html";
    form.set_url(GURL(scheme + host + form_path));
    form.set_action(GURL(scheme + host + submit_path));
    form.set_main_frame_origin(
        url::Origin::Create(GURL(scheme + root_host + form_path)));

    std::vector<FormFieldData> fields;
    if (options.split_names) {
      fields.push_back(
          CreateTestFormField("First Name on Card", "firstnameoncard", "",
                              FormControlType::kInputText, "cc-given-name"));
      fields.push_back(
          CreateTestFormField("Last Name on Card", "lastnameoncard", "",
                              FormControlType::kInputText, "cc-family-name"));
    } else {
      fields.push_back(CreateTestFormField("Name on Card", "nameoncard", "",
                                           FormControlType::kInputText));
    }
    fields.push_back(CreateTestFormField("Card Number", "cardnumber", "",
                                         FormControlType::kInputText, ""));
    fields.back().set_is_focusable(!options.is_from_non_focusable_form);
    fields.push_back(CreateTestFormField("Expiration Date", "ccmonth", "",
                                         FormControlType::kInputText));
    fields.push_back(
        CreateTestFormField("", "ccyear", "", FormControlType::kInputText));
    fields.push_back(
        CreateTestFormField("CVC", "cvc", "", FormControlType::kInputText));
    form.set_fields(std::move(fields));
    return form;
  }

  // Fills the fields in |form| with test data.
  void ManuallyFillAddressForm(const char* first_name,
                               const char* last_name,
                               const char* zip_code,
                               const char* country,
                               FormData* form) {
    for (FormFieldData& field : test_api(*form).fields()) {
      if (base::EqualsASCII(field.name(), "firstname")) {
        field.set_value(ASCIIToUTF16(first_name));
      } else if (base::EqualsASCII(field.name(), "lastname")) {
        field.set_value(ASCIIToUTF16(last_name));
      } else if (base::EqualsASCII(field.name(), "addr1")) {
        field.set_value(u"123 Maple");
      } else if (base::EqualsASCII(field.name(), "city")) {
        field.set_value(u"Dallas");
      } else if (base::EqualsASCII(field.name(), "state")) {
        field.set_value(u"Texas");
      } else if (base::EqualsASCII(field.name(), "zipcode")) {
        field.set_value(ASCIIToUTF16(zip_code));
      } else if (base::EqualsASCII(field.name(), "country")) {
        field.set_value(ASCIIToUTF16(country));
      }
    }
  }

  // Tests if credit card data gets saved.
  void TestSaveCreditCards(bool is_https) {
    // Set up our form data.
    FormData form = CreateTestCreditCardFormData(
        CreditCardFormOptions().with_is_https(is_https));
    std::vector<FormData> forms(1, form);
    FormsSeen(forms);

    // Edit the data, and submit.
    test_api(form).field(1).set_value(u"4111111111111111");
    test_api(form).field(2).set_value(ASCIIToUTF16(test::NextMonth()));
    test_api(form).field(3).set_value(ASCIIToUTF16(test::NextYear()));

    EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally);

    FormSubmitted(form);
  }

  void ExpectUniqueCardUploadDecision(
      const base::HistogramTester& histogram_tester,
      autofill_metrics::CardUploadDecision metric) {
    histogram_tester.ExpectUniqueSample("Autofill.CardUploadDecisionMetric",
                                        ToHistogramSample(metric), 1);
  }

  void ExpectCardUploadDecision(const base::HistogramTester& histogram_tester,
                                autofill_metrics::CardUploadDecision metric) {
    histogram_tester.ExpectBucketCount("Autofill.CardUploadDecisionMetric",
                                       ToHistogramSample(metric), 1);
  }

  void ExpectNoCardUploadDecision(const base::HistogramTester& histogram_tester,
                                  autofill_metrics::CardUploadDecision metric) {
    histogram_tester.ExpectBucketCount("Autofill.CardUploadDecisionMetric",
                                       ToHistogramSample(metric), 0);
  }

  void ExpectCardUploadDecisionUkm(int expected_metric_value) {
    ExpectMetric(UkmCardUploadDecisionType::kUploadDecisionName,
                 UkmCardUploadDecisionType::kEntryName, expected_metric_value,
                 1 /* expected_num_matching_entries */);
  }

  void ExpectMetric(const char* metric_name,
                    const char* entry_name,
                    int expected_metric_value,
                    size_t expected_num_matching_entries) {
    ukm::TestUkmRecorder* test_ukm_recorder =
        autofill_client().GetUkmRecorder();
    auto entries = test_ukm_recorder->GetEntriesByName(entry_name);
    EXPECT_EQ(expected_num_matching_entries, entries.size());
    for (const ukm::mojom::UkmEntry* const entry : entries) {
      test_ukm_recorder->ExpectEntryMetric(entry, metric_name,
                                           expected_metric_value);
    }
  }

 protected:
  TestPersonalDataManager& personal_data() {
    return autofill_client().GetPersonalDataManager();
  }
  MockPaymentsDataManager& payments_data_manager() {
    return static_cast<MockPaymentsDataManager&>(
        personal_data().payments_data_manager());
  }
  payments::TestPaymentsNetworkInterface& payments_network_interface() {
    return static_cast<payments::TestPaymentsNetworkInterface&>(
        *payments_autofill_client().GetPaymentsNetworkInterface());
  }
  payments::MockMultipleRequestPaymentsNetworkInterface&
  multiple_request_payments_network_interface() {
    return *payments_autofill_client()
                .GetMultipleRequestPaymentsNetworkInterface();
  }
  MockWalletReminderNoticeManager& wallet_reminder_notice_manager() {
    return *static_cast<MockWalletReminderNoticeManager*>(
        payments_autofill_client().GetWalletReminderNoticeManager());
  }
  TestStrikeDatabase& strike_database() {
    return *autofill_client().GetStrikeDatabase();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  test::AutofillUnitTestEnvironment autofill_test_environment_;
  syncer::TestSyncService sync_service_;

 private:
  int ToHistogramSample(autofill_metrics::CardUploadDecision metric) {
    for (int sample = 0; sample < metric + 1; ++sample)
      if (metric & (1 << sample))
        return sample;

    NOTREACHED();
  }
};

// Tests that credit card data are saved for forms on https
// TODO(crbug.com/40494359): Flaky on android_n5x_swarming_rel bot.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_ImportFormDataCreditCardHTTPS \
  DISABLED_ImportFormDataCreditCardHTTPS
#else
#define MAYBE_ImportFormDataCreditCardHTTPS ImportFormDataCreditCardHTTPS
#endif
TEST_F(CreditCardSaveManagerTest, MAYBE_ImportFormDataCreditCardHTTPS) {
  credit_card_save_manager().SetCreditCardUploadEnabled(false);
  TestSaveCreditCards(true);
}

// Tests that credit card data are saved for forms on http
// TODO(crbug.com/40494359): Flaky on android_n5x_swarming_rel bot.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_ImportFormDataCreditCardHTTP DISABLED_ImportFormDataCreditCardHTTP
#else
#define MAYBE_ImportFormDataCreditCardHTTP ImportFormDataCreditCardHTTP
#endif
TEST_F(CreditCardSaveManagerTest, MAYBE_ImportFormDataCreditCardHTTP) {
  credit_card_save_manager().SetCreditCardUploadEnabled(false);
  TestSaveCreditCards(false);
}

// Tests that credit card data are saved when autocomplete=off for CC field.
// TODO(crbug.com/40494359): Flaky on android_n5x_swarming_rel bot.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_CreditCardSavedWhenAutocompleteOff \
  DISABLED_CreditCardSavedWhenAutocompleteOff
#else
#define MAYBE_CreditCardSavedWhenAutocompleteOff \
  CreditCardSavedWhenAutocompleteOff
#endif
TEST_F(CreditCardSaveManagerTest, MAYBE_CreditCardSavedWhenAutocompleteOff) {
  credit_card_save_manager().SetCreditCardUploadEnabled(false);

  // Set up our form data.
  FormData form = CreateTestCreditCardFormData(
      CreditCardFormOptions().with_is_https(false));

  // Set "autocomplete=off" for cardnumber field.
  test_api(form).field(1).set_should_autocomplete(false);

  std::vector<FormData> forms(1, form);
  FormsSeen(forms);

  // Edit the data, and submit.
  test_api(form).field(1).set_value(u"4111111111111111");
  test_api(form).field(2).set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(form).field(3).set_value(ASCIIToUTF16(test::NextYear()));

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally);

  FormSubmitted(form);
}

// Tests that credit card data are not saved when CC number does not pass the
// Luhn test.
TEST_F(CreditCardSaveManagerTest, InvalidCreditCardNumberIsNotSaved) {
  // Set up our form data.
  FormData form = CreateTestCreditCardFormData();
  std::vector<FormData> forms(1, form);
  FormsSeen(forms);

  // Edit the data, and submit.
  std::string card("4408041234567890");
  ASSERT_FALSE(IsValidCreditCardNumber(ASCIIToUTF16(card)));
  test_api(form).field(1).set_value(ASCIIToUTF16(card));
  test_api(form).field(2).set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(form).field(3).set_value(ASCIIToUTF16(test::NextYear()));

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(form);
}

TEST_F(CreditCardSaveManagerTest, CreditCardDisabledDoesNotSave) {
  payments_autofill_client().SetAutofillPaymentMethodsEnabled(false);
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // The credit card should neither be saved locally or uploaded.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that no histogram entry was logged.
  histogram_tester.ExpectTotalCount("Autofill.CardUploadDecisionMetric", 0);
}

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_OnlyCountryInAddresses) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletBrandingV2};

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());
  EXPECT_THAT(payments_network_interface().client_behavior_signals_in_request(),
              UnorderedElementsAre(
                  ClientBehaviorConstants::kShowAccountEmailInLegalMessage,
                  ClientBehaviorConstants::kOfferingToSaveCvc));

  // Verify that even though the full address profile was saved, only the
  // country was included in the upload details request to payments.
  EXPECT_EQ(personal_data().address_data_manager().GetProfiles().size(), 1U);
  AutofillProfile only_country(AddressCountryCode("US"));
  EXPECT_EQ(payments_network_interface().addresses_in_upload_details().size(),
            1U);
  // AutofillProfile::Compare will ignore the difference in guid between our
  // actual profile being sent and the expected one constructed here.
  EXPECT_EQ(
      payments_network_interface().addresses_in_upload_details()[0].Compare(
          only_country),
      0);

  // Server did not send a server_id, expect copy of card is not stored.
  EXPECT_TRUE(personal_data().payments_data_manager().GetCreditCards().empty());

  // Verify that the correct histogram entry (and only that) was logged.
  ExpectUniqueCardUploadDecision(histogram_tester,
                                 autofill_metrics::UPLOAD_OFFERED);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(autofill_metrics::UPLOAD_OFFERED);

  // Simulate that the user has accepted the upload from the prompt.
  UserHasAcceptedCardUpload({});
  // We should find that full addresses are included in the UploadCard request,
  // even though only countries were included in GetUploadDetails.
  EXPECT_THAT(payments_network_interface().addresses_in_upload_card(),
              testing::UnorderedElementsAreArray(
                  {*personal_data().address_data_manager().GetProfiles()[0]}));
}
#endif

// Tests that local save is not called when expiration date is missing.
TEST_F(CreditCardSaveManagerTest, LocalCreditCard_ExpirationDateMissing) {
  credit_card_save_manager().SetCreditCardUploadEnabled(false);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, but don't include a expiration date, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(2).set_value(u"");
  test_api(credit_card_form).field(3).set_value(u"");
  test_api(credit_card_form).field(4).set_value(u"123");

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);
}

// Tests local card save will still work as usual when supporting unfocused card
// form feature is already on.
TEST_F(CreditCardSaveManagerTest, LocalCreditCard_WithNonFocusableField) {
  credit_card_save_manager().SetCreditCardUploadEnabled(false);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data with non_focusable form field.
  FormData credit_card_form =
      CreateTestCreditCardFormData(CreditCardFormOptions()
                                       .with_split_names(true)
                                       .with_is_from_non_focusable_form(true));
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane");
  test_api(credit_card_form).field(1).set_value(u"Doe");
  test_api(credit_card_form).field(2).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(3)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(4).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(5).set_value(u"123");

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());
}

// Tests ShowSaveCreditCardLocally is called with correct number of strikes on
// the card.
TEST_F(CreditCardSaveManagerTest, SaveCreditCardLocallyWithNumStrikes) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillUpstreamEnforceStrikeDelay};

  credit_card_save_manager().SetCreditCardUploadEnabled(false);
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Add a single strike for the card to be added and advance the required delay
  // time.
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 1);
  task_environment_.FastForwardBy(
      credit_card_save_strike_database.GetRequiredDelaySinceLastStrike()
          .value());

  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  EXPECT_CALL(payments_autofill_client(),
              ShowSaveCreditCardLocally(
                  /*card=*/_,
                  /*options=*/
                  AllOf(Field(&payments::PaymentsAutofillClient::
                                  SaveCreditCardOptions::show_prompt,
                              true),
                        Field(&payments::PaymentsAutofillClient::
                                  SaveCreditCardOptions::num_strikes,
                              1)),
                  /*callback=*/_));

  FormSubmitted(credit_card_form);
  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());
}

// Tests that local card save is offered as kCardSaveOnly when CVC is empty.
TEST_F(CreditCardSaveManagerTest, SaveCreditCardLocally_SaveTypeWithoutCvc) {
  credit_card_save_manager().SetCreditCardUploadEnabled(false);
  autofill_client().set_is_cvc_saving_supported(true);
  personal_data().test_payments_data_manager().SetIsPaymentCvcStorageEnabled(
      true);
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(), true);

  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // Empty CVC

  EXPECT_CALL(
      payments_autofill_client(),
      ShowSaveCreditCardLocally(
          /*card=*/_,
          /*options=*/
          Field(&payments::PaymentsAutofillClient::SaveCreditCardOptions::
                    card_save_type,
                payments::PaymentsAutofillClient::CardSaveType::kCardSaveOnly),
          /*callback=*/_))
      .WillOnce([](const CreditCard&, SaveCreditCardOptions,
                   payments::PaymentsAutofillClient::LocalSaveCardPromptCallback
                       callback) {
        std::move(callback).Run(payments::PaymentsAutofillClient::
                                    SaveCardOfferUserDecision::kAccepted);
      });

  FormSubmitted(credit_card_form);
}

// Tests that local card save is offered as kCardSaveWithCvc when CVC is
// present.
TEST_F(CreditCardSaveManagerTest, SaveCreditCardLocally_SaveTypeWithCvc) {
  credit_card_save_manager().SetCreditCardUploadEnabled(false);
  autofill_client().set_is_cvc_saving_supported(true);
  personal_data().test_payments_data_manager().SetIsPaymentCvcStorageEnabled(
      true);
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(), true);

  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");  // Present CVC

  EXPECT_CALL(
      payments_autofill_client(),
      ShowSaveCreditCardLocally(
          /*card=*/_,
          /*options=*/
          Field(
              &payments::PaymentsAutofillClient::SaveCreditCardOptions::
                  card_save_type,
              payments::PaymentsAutofillClient::CardSaveType::kCardSaveWithCvc),
          /*callback=*/_))
      .WillOnce([](const CreditCard&, SaveCreditCardOptions,
                   payments::PaymentsAutofillClient::LocalSaveCardPromptCallback
                       callback) {
        std::move(callback).Run(payments::PaymentsAutofillClient::
                                    SaveCardOfferUserDecision::kAccepted);
      });

  FormSubmitted(credit_card_form);
}

// TODO(crbug.com/40947875): Remove duplicate code present between server and
// local CVC test suites below. Tests that when triggering
// AttemptToOfferCvcLocalSave function, SaveCard dialog will be triggered with
// `kCvcSaveOnly` option.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCvcLocalSave_ShouldShowSaveCardLocallyWithCvcSaveOnly) {
  EXPECT_CALL(payments_autofill_client(),
              ShowSaveCreditCardLocally(
                  /*card=*/_,
                  /*options=*/
                  AllOf(Field(&payments::PaymentsAutofillClient::
                                  SaveCreditCardOptions::show_prompt,
                              true),
                        Field(&payments::PaymentsAutofillClient::
                                  SaveCreditCardOptions::card_save_type,
                              payments::PaymentsAutofillClient::CardSaveType::
                                  kCvcSaveOnly)),
                  /*callback=*/_));

  credit_card_save_manager().AttemptToOfferCvcLocalSave(test::GetCreditCard());
}

// Tests that when triggering AttemptToOfferCvcUploadSave function, SaveCard
// dialog will be triggered with `kCvcSaveOnly` option.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCvcUploadSave_ShouldShowSaveCardWithCvcSaveOnly) {
  CreditCard credit_card = test::WithCvc(test::GetMaskedServerCard());

  EXPECT_CALL(payments_autofill_client(),
              ShowSaveCreditCardToCloud(
                  _, _,
                  AllOf(Field(&payments::PaymentsAutofillClient::
                                  SaveCreditCardOptions::show_prompt,
                              true),
                        Field(&payments::PaymentsAutofillClient::
                                  SaveCreditCardOptions::card_save_type,
                              payments::PaymentsAutofillClient::CardSaveType::
                                  kCvcSaveOnly)),
                  _));

  credit_card_save_manager().AttemptToOfferCvcUploadSave(credit_card);
}

// Tests that when triggering AttemptToOfferCvcLocalSave function and user
// accept, UpdateCreditCard function will be triggered.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCvcLocalSave_ShouldUpdateCreditCardWhenUserAccept) {
  CreditCard local_card = test::GetCreditCard();
  const std::u16string kCvc = u"123";
  local_card.set_cvc(kCvc);

  payments_autofill_client().ExpectLocalSaveWithPromptShown(true);
  credit_card_save_manager().AttemptToOfferCvcLocalSave(local_card);

  EXPECT_CALL(payments_data_manager(), UpdateLocalCvc(local_card.guid(), kCvc));
  UserDidDecideCvcLocalSave(SaveCardOfferUserDecision::kAccepted);
}

// Tests that adding a CVC clears all strikes for that card.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCvcLocalSave_ClearStrikesOnAdd) {
  CreditCard local_card = test::GetCreditCard();

  // Add 2 strike for the card and advance the required delay time.
  CvcStorageStrikeDatabase cvc_storage_strike_database =
      CvcStorageStrikeDatabase(&strike_database());
  cvc_storage_strike_database.AddStrikes(2, local_card.guid());
  EXPECT_EQ(cvc_storage_strike_database.GetStrikes(local_card.guid()), 2);
  task_environment_.FastForwardBy(
      cvc_storage_strike_database.GetRequiredDelaySinceLastStrike().value());

  // Verify that the CVC prompt is offered and reset the strike count for that
  // CVC.
  payments_autofill_client().ExpectLocalSaveWithPromptShown(true);
  credit_card_save_manager().AttemptToOfferCvcLocalSave(local_card);
  EXPECT_EQ(cvc_storage_strike_database.GetStrikes(local_card.guid()), 0);
}

// Tests that a CVC with max strikes does not offer save at all.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCvcLocalSave_NotOfferSaveWithMaxStrikes) {
  CreditCard local_card = test::GetCreditCard();

  // Add the max strikes to reach StrikeDatabase limit.
  CvcStorageStrikeDatabase cvc_storage_strike_database =
      CvcStorageStrikeDatabase(&strike_database());
  cvc_storage_strike_database.AddStrikes(
      cvc_storage_strike_database.GetMaxStrikesLimit(), local_card.guid());
  EXPECT_EQ(cvc_storage_strike_database.GetMaxStrikesLimit(),
            cvc_storage_strike_database.GetStrikes(local_card.guid()));

  // Verify that CVC prompt is not offered.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);
#else
  payments_autofill_client().ExpectLocalSaveWithPromptShown(false);
#endif
  credit_card_save_manager().AttemptToOfferCvcLocalSave(local_card);
}

// Tests that max strikes will be added if user declines the save CVC
// offer.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCvcLocalSave_AddMaxStrikesIfDeclined) {
  CvcStorageStrikeDatabase cvc_storage_strike_database =
      CvcStorageStrikeDatabase(&strike_database());
  CreditCard local_card = test::GetCreditCard();
  payments_autofill_client().SetLocalSaveCallbackOfferDecision(
      SaveCardOfferUserDecision::kDeclined);

  credit_card_save_manager().AttemptToOfferCvcLocalSave(local_card);

  // Verify that the user declining an offer will count as the max strike.
  EXPECT_EQ(cvc_storage_strike_database.GetMaxStrikesLimit(),
            cvc_storage_strike_database.GetStrikes(local_card.guid()));
}

// Tests that 1 strike will be added every time, the user ignores the save CVC
// offer.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCvcLocalSave_AddStrikeIfIgnored) {
  CvcStorageStrikeDatabase cvc_storage_strike_database =
      CvcStorageStrikeDatabase(&strike_database());
  CreditCard local_card = test::GetCreditCard();
  // On mobile, the prompt is suppressed when the delay condition is not met,
  // resulting in 2 calls. On Desktop, the client is called even when
  // suppressed, resulting in 3 calls.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally)
      .Times(is_mobile_build ? 2 : 3)
      .WillRepeatedly(
          [](const CreditCard&, SaveCreditCardOptions,
             payments::PaymentsAutofillClient::LocalSaveCardPromptCallback
                 callback) {
            std::move(callback).Run(payments::PaymentsAutofillClient::
                                        SaveCardOfferUserDecision::kIgnored);
          });

  credit_card_save_manager().AttemptToOfferCvcLocalSave(local_card);

  // Verify that the user ignoring an offer will add a strike count for that
  // CVC.
  EXPECT_EQ(cvc_storage_strike_database.GetStrikes(local_card.guid()), 1);

  // Advance the required delay time by half and AttemptToOfferCvcLocalSave with
  // user decision of `kIgnored`.
  task_environment_.FastForwardBy(
      cvc_storage_strike_database.GetRequiredDelaySinceLastStrike().value() /
      2);
  credit_card_save_manager().AttemptToOfferCvcLocalSave(local_card);

  // Verify that user ignoring an offer will not add a strike count for that
  // CVC as the there hasn't been enough delay.
  EXPECT_EQ(cvc_storage_strike_database.GetStrikes(local_card.guid()), 1);

  // Advance the required delay time by half and AttemptToOfferCvcLocalSave with
  // user decision of `kIgnored`.
  task_environment_.FastForwardBy(
      cvc_storage_strike_database.GetRequiredDelaySinceLastStrike().value() /
      2);
  credit_card_save_manager().AttemptToOfferCvcLocalSave(local_card);

  // Verify that user ignoring an offer after sufficient delay time will add a
  // strike count for that CVC.
  EXPECT_EQ(cvc_storage_strike_database.GetStrikes(local_card.guid()), 2);
}

// Tests that 1 strike will be added if user ignores the save CVC offer and then
// max strikes for the next offer when the user declines it.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCvcLocalSave_AddCorrectStrikesForIgnoredAndDeclined) {
  CvcStorageStrikeDatabase cvc_storage_strike_database =
      CvcStorageStrikeDatabase(&strike_database());
  CreditCard local_card = test::GetCreditCard();
  payments_autofill_client().SetLocalSaveCallbackOfferDecision(
      SaveCardOfferUserDecision::kIgnored);
  credit_card_save_manager().AttemptToOfferCvcLocalSave(local_card);

  // Verify that the user ignoring an offer will add a strike count for that
  // CVC.
  EXPECT_EQ(cvc_storage_strike_database.GetStrikes(local_card.guid()), 1);

  // Advance the required delay time and AttemptToOfferCvcLocalSave with user
  // decision of `kDeclined`.
  task_environment_.FastForwardBy(
      cvc_storage_strike_database.GetRequiredDelaySinceLastStrike().value());
  payments_autofill_client().SetLocalSaveCallbackOfferDecision(
      SaveCardOfferUserDecision::kDeclined);
  credit_card_save_manager().AttemptToOfferCvcLocalSave(local_card);

  // Verify that the user declining an offer will count as the max strike.
  EXPECT_EQ(cvc_storage_strike_database.GetMaxStrikesLimit(),
            cvc_storage_strike_database.GetStrikes(local_card.guid()));
}

// Tests that adding a CVC clears all strikes for that card.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCvcUploadSave_ClearStrikesOnAdd) {
  CreditCard server_card = test::WithCvc(test::GetMaskedServerCard());

  // Add 2 strikes for the card and advance the required delay time.
  CvcStorageStrikeDatabase cvc_storage_strike_database =
      CvcStorageStrikeDatabase(&strike_database());
  cvc_storage_strike_database.AddStrikes(
      2, base::NumberToString(server_card.instrument_id()));
  EXPECT_EQ(cvc_storage_strike_database.GetStrikes(
                base::NumberToString(server_card.instrument_id())),
            2);
  task_environment_.FastForwardBy(
      cvc_storage_strike_database.GetRequiredDelaySinceLastStrike().value());

  // Verify that the CVC prompt is offered
  payments_autofill_client().ExpectCloudSaveWithPromptShown(true);
  credit_card_save_manager().AttemptToOfferCvcUploadSave(server_card);

  // Verify that the strike count was reset for that CVC.
  EXPECT_EQ(cvc_storage_strike_database.GetStrikes(
                base::NumberToString(server_card.instrument_id())),
            0);
}

// Tests that a CVC with max strikes does not offer save at all.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCvcUploadSave_NotOfferSaveWithMaxStrikes) {
  CreditCard server_card = test::WithCvc(test::GetMaskedServerCard());

  // Add 3 strikes to reach StrikeDatabase limit.
  CvcStorageStrikeDatabase cvc_storage_strike_database =
      CvcStorageStrikeDatabase(&strike_database());
  cvc_storage_strike_database.AddStrikes(
      cvc_storage_strike_database.GetMaxStrikesLimit(),
      base::NumberToString(server_card.instrument_id()));
  EXPECT_EQ(cvc_storage_strike_database.GetMaxStrikesLimit(),
            cvc_storage_strike_database.GetStrikes(
                base::NumberToString(server_card.instrument_id())));

  // Verify that CVC prompt is not offered.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardToCloud).Times(0);
#else
  payments_autofill_client().ExpectCloudSaveWithPromptShown(false);
#endif
  credit_card_save_manager().AttemptToOfferCvcUploadSave(server_card);
}

// Tests that if the required delay has not passed, CVC save will not be offered
// even if the strike limit has not yet been reached.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCvcUploadSave_NotOfferSaveWithoutRequiredDelay) {
  CreditCard server_card = test::WithCvc(test::GetMaskedServerCard());

  // Add 1 strike and not advance required delay.
  CvcStorageStrikeDatabase cvc_storage_strike_database =
      CvcStorageStrikeDatabase(&strike_database());
  cvc_storage_strike_database.AddStrikes(
      1, base::NumberToString(server_card.instrument_id()));

  // Verify that CVC prompt is not offered.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardToCloud).Times(0);
#else
  payments_autofill_client().ExpectCloudSaveWithPromptShown(false);
#endif
  credit_card_save_manager().AttemptToOfferCvcUploadSave(server_card);
}

// Tests that max strikes will be added if the user declines the save CVC
// offer.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCvcUploadSave_AddMaxStrikesIfDeclined) {
  CreditCard server_card = test::WithCvc(test::GetMaskedServerCard());

  // AttemptToOfferCvcUpload save and user declined.
  CvcStorageStrikeDatabase cvc_storage_strike_database =
      CvcStorageStrikeDatabase(&strike_database());
  payments_autofill_client().SetCloudSaveCallbackOfferDecision(
      SaveCardOfferUserDecision::kDeclined);
  credit_card_save_manager().AttemptToOfferCvcUploadSave(server_card);

  // Verify that the user declining an offer will count as the max strike.
  EXPECT_EQ(cvc_storage_strike_database.GetMaxStrikesLimit(),
            cvc_storage_strike_database.GetStrikes(
                base::NumberToString(server_card.instrument_id())));
}

// Tests that 1 strike will be added every time, the user ignores the save CVC
// offer.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCvcUploadSave_AddStrikeIfIgnored) {
  CreditCard server_card = test::WithCvc(test::GetMaskedServerCard());

  // AttemptToOfferCvcUpload save and user ignored.
  CvcStorageStrikeDatabase cvc_storage_strike_database =
      CvcStorageStrikeDatabase(&strike_database());
  payments_autofill_client().SetCloudSaveCallbackOfferDecision(
      SaveCardOfferUserDecision::kIgnored);
  credit_card_save_manager().AttemptToOfferCvcUploadSave(server_card);

  // Verify that the user ignoring an offer will add a strike count for that
  // CVC.
  EXPECT_EQ(cvc_storage_strike_database.GetStrikes(
                base::NumberToString(server_card.instrument_id())),
            1);

  // Advance the required delay time by half and AttemptToOfferCvcUpload user
  // decision of `kIgnored`.
  task_environment_.FastForwardBy(
      cvc_storage_strike_database.GetRequiredDelaySinceLastStrike().value() /
      2);
  payments_autofill_client().SetCloudSaveCallbackOfferDecision(
      SaveCardOfferUserDecision::kIgnored);
  credit_card_save_manager().AttemptToOfferCvcUploadSave(server_card);

  // Verify that user ignoring an offer will not add a strike count for that
  // CVC as the there hasn't been enough delay.
  EXPECT_EQ(cvc_storage_strike_database.GetStrikes(
                base::NumberToString(server_card.instrument_id())),
            1);

  // Advance the required delay time by half and AttemptToOfferCvcUpload user
  // decision of `kIgnored`.
  task_environment_.FastForwardBy(
      cvc_storage_strike_database.GetRequiredDelaySinceLastStrike().value() /
      2);
  payments_autofill_client().SetCloudSaveCallbackOfferDecision(
      SaveCardOfferUserDecision::kIgnored);
  credit_card_save_manager().AttemptToOfferCvcUploadSave(server_card);

  // Verify that user ignoring an offer after sufficient delay time will add a
  // strike count for that CVC.
  EXPECT_EQ(cvc_storage_strike_database.GetStrikes(
                base::NumberToString(server_card.instrument_id())),
            2);
}

// Tests that 1 strike will be added if user ignores the save CVC offer and then
// max strikes for the next offer when the user declines it.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCvcUploadSave_AddCorrectStrikesForIgnoredAndDeclined) {
  CreditCard server_card = test::WithCvc(test::GetMaskedServerCard());

  // AttemptToOfferCvcUpload save and user ignored.
  CvcStorageStrikeDatabase cvc_storage_strike_database =
      CvcStorageStrikeDatabase(&strike_database());
  payments_autofill_client().SetCloudSaveCallbackOfferDecision(
      SaveCardOfferUserDecision::kIgnored);
  credit_card_save_manager().AttemptToOfferCvcUploadSave(server_card);

  // Verify that the user ignoring an offer will add a strike count for that
  // CVC.
  EXPECT_EQ(cvc_storage_strike_database.GetStrikes(
                base::NumberToString(server_card.instrument_id())),
            1);

  // Advance the required delay time and AttemptToOfferCvcUploadSave with user
  // decision of `kDeclined`.
  task_environment_.FastForwardBy(
      cvc_storage_strike_database.GetRequiredDelaySinceLastStrike().value());
  payments_autofill_client().SetCloudSaveCallbackOfferDecision(
      SaveCardOfferUserDecision::kDeclined);
  credit_card_save_manager().AttemptToOfferCvcUploadSave(server_card);

  // Verify that the user declining an offer will count as the max strike.
  EXPECT_EQ(cvc_storage_strike_database.GetMaxStrikesLimit(),
            cvc_storage_strike_database.GetStrikes(
                base::NumberToString(server_card.instrument_id())));
}

// Tests that when triggering AttemptToOfferCvcUploadSave function and user
// accept, AddServerCvc function will be triggered with old empty CVC.
TEST_F(
    CreditCardSaveManagerTest,
    AttemptToOfferCvcUploadSave_UserAccept_ShouldAddServerCvcWithOldEmptyCvc) {
  CreditCard credit_card = test::GetMaskedServerCard();
  personal_data().test_payments_data_manager().AddServerCreditCard(credit_card);
  const std::u16string kCvc = u"555";
  credit_card.set_cvc(kCvc);

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardToCloud);

  credit_card_save_manager().AttemptToOfferCvcUploadSave(credit_card);

  EXPECT_CALL(payments_data_manager(),
              AddServerCvc(credit_card.instrument_id(), kCvc));

  UserHasAcceptedCvcUpload({});
}

// Tests that when triggering AttemptToOfferCvcUploadSave function and user
// accept, UpdateServerCvc function will be triggered with different non-empty
// CVC.
TEST_F(
    CreditCardSaveManagerTest,
    AttemptToOfferCvcUploadSave_UserAccept_ShouldUpdateServerCvcWithDifferentCvc) {
  CreditCard credit_card = test::WithCvc(test::GetMaskedServerCard(), u"123");
  personal_data().test_payments_data_manager().AddServerCreditCard(credit_card);
  const std::u16string kNewCvc = u"555";
  credit_card.set_cvc(kNewCvc);

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardToCloud);

  credit_card_save_manager().AttemptToOfferCvcUploadSave(credit_card);

  EXPECT_CALL(payments_data_manager(),
              UpdateServerCvc(credit_card.instrument_id(), kNewCvc));

  UserHasAcceptedCvcUpload({});
}

class CvcStorageMetricTest
    : public CreditCardSaveManagerTest,
      public testing::WithParamInterface<CreditCard::RecordType> {
 public:
  CreditCard GetCreditCardAndAddStrikeAndTriggerSave(
      CreditCard::RecordType record_type,
      int strike) {
    CvcStorageStrikeDatabase cvc_storage_strike_database =
        CvcStorageStrikeDatabase(&strike_database());
    CreditCard card;
    if (record_type == CreditCard::RecordType::kLocalCard) {
      card = test::GetCreditCard();
      cvc_storage_strike_database.AddStrikes(strike, card.guid());
      credit_card_save_manager().AttemptToOfferCvcLocalSave(card);
    } else if (record_type == CreditCard::RecordType::kMaskedServerCard) {
      card = test::GetMaskedServerCard();
      cvc_storage_strike_database.AddStrikes(
          strike, base::NumberToString(card.instrument_id()));
      credit_card_save_manager().AttemptToOfferCvcUploadSave(card);
    }
    return card;
  }
};

// Tests that CVC save is not offered if the max strikes limit is reached.
TEST_P(CvcStorageMetricTest, AttemptToOfferCvcSave_NotOfferSaveWithMaxStrikes) {
  base::HistogramTester histogram_tester;

  CvcStorageStrikeDatabase cvc_storage_strike_database =
      CvcStorageStrikeDatabase(&strike_database());
  CreditCard::RecordType record_type = GetParam();
  CreditCard card = GetCreditCardAndAddStrikeAndTriggerSave(
      record_type, cvc_storage_strike_database.GetMaxStrikesLimit());

  std::string save_destination =
      record_type == CreditCard::RecordType::kLocalCard ? ".Local" : ".Upload";
  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {"Autofill.SaveCvcPromptOffer", save_destination, ".FirstShow"}),
      autofill_metrics::SaveCardPromptOffer::kNotShownMaxStrikesReached, 1);
}

// Tests that if the required delay has not passed, CVC save will not be offered
// even if the strike limit has not yet been reached.
TEST_P(CvcStorageMetricTest,
       AttemptToOfferCvcSave_NotOfferSaveWithoutRequiredDelay) {
  base::HistogramTester histogram_tester;

  CvcStorageStrikeDatabase cvc_storage_strike_database =
      CvcStorageStrikeDatabase(&strike_database());
  CreditCard::RecordType record_type = GetParam();
  CreditCard card = GetCreditCardAndAddStrikeAndTriggerSave(record_type, 1);

  // Verify that adding a count to SaveCvcPromptOffer histogram with
  // kNotShownRequiredDelay.
  std::string save_destination =
      record_type == CreditCard::RecordType::kLocalCard ? ".Local" : ".Upload";
  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {"Autofill.SaveCvcPromptOffer", save_destination, ".FirstShow"}),
      autofill_metrics::SaveCardPromptOffer::kNotShownRequiredDelay, 1);

  // Advance the clock by the required delay time and check that CVC save is
  // offered.
  task_environment_.FastForwardBy(
      cvc_storage_strike_database.GetRequiredDelaySinceLastStrike().value());
  if (record_type == CreditCard::RecordType::kLocalCard) {
    credit_card_save_manager().AttemptToOfferCvcLocalSave(card);
  } else if (record_type == CreditCard::RecordType::kMaskedServerCard) {
    credit_card_save_manager().AttemptToOfferCvcUploadSave(card);
  }

  histogram_tester.ExpectUniqueSample(
      base::StrCat(
          {"Autofill.SaveCvcPromptOffer", save_destination, ".FirstShow"}),
      autofill_metrics::SaveCardPromptOffer::kNotShownRequiredDelay, 1);
}

INSTANTIATE_TEST_SUITE_P(
    CreditCardSaveManagerTest,
    CvcStorageMetricTest,
    testing::Values(CreditCard::RecordType::kLocalCard,
                    CreditCard::RecordType::kMaskedServerCard));

TEST_F(CreditCardSaveManagerTest, UploadCreditCard_NotSavedLocally) {
  personal_data().test_payments_data_manager().ClearCreditCards();
  personal_data().test_address_data_manager().ClearProfiles();

  credit_card_save_manager().SetCreditCardUploadEnabled(true);

  payments::UploadCardResponseDetails upload_card_response_details;
  payments_network_interface().SetUploadCardResponseDetailsForUploadCard(
      upload_card_response_details);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  const char* const card_number = "4111111111111111";
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(ASCIIToUTF16(card_number));
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  FormSubmitted(credit_card_form);
  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Don't keep a copy of the card on this device.
  EXPECT_TRUE(personal_data().payments_data_manager().GetCreditCards().empty());
}

TEST_F(CreditCardSaveManagerTest, UploadCreditCard_FeatureNotEnabled) {
  credit_card_save_manager().SetCreditCardUploadEnabled(false);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // The save prompt should be shown instead of doing an upload.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that no histogram entry was logged.
  histogram_tester.ExpectTotalCount("Autofill.CardUploadDecisionMetric", 0);
}

TEST_F(CreditCardSaveManagerTest, UploadCreditCard_CvcUnavailable) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // CVC MISSING

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing CVC value.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::CVC_VALUE_NOT_FOUND);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(autofill_metrics::UPLOAD_OFFERED |
                              autofill_metrics::CVC_VALUE_NOT_FOUND);
}

TEST_F(CreditCardSaveManagerTest, UploadCreditCard_CvcInvalidLength) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"1234");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the invalid CVC value.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::INVALID_CVC_VALUE);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(autofill_metrics::UPLOAD_OFFERED |
                              autofill_metrics::INVALID_CVC_VALUE);
}

TEST_F(CreditCardSaveManagerTest, UploadCreditCard_MultipleCvcFields) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form;
  credit_card_form.set_name(u"MyForm");
  credit_card_form.set_url(GURL("https://myform.com/form.html"));
  credit_card_form.set_action(GURL("https://myform.com/submit.html"));
  credit_card_form.set_main_frame_origin(
      url::Origin::Create(GURL("http://myform_root.com/form.html")));
  credit_card_form.set_fields(
      {CreateTestFormField("Card Name", "cardname", "",
                           FormControlType::kInputText),
       CreateTestFormField("Card Number", "cardnumber", "",
                           FormControlType::kInputText),
       CreateTestFormField("Expiration Month", "ccmonth", "",
                           FormControlType::kInputText),
       CreateTestFormField("Expiration Year", "ccyear", "",
                           FormControlType::kInputText),
       CreateTestFormField("CVC (hidden)", "cvc1", "",
                           FormControlType::kInputText),
       CreateTestFormField("CVC", "cvc2", "", FormControlType::kInputText)});

  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // CVC MISSING
  test_api(credit_card_form).field(5).set_value(u"123");

  base::HistogramTester histogram_tester;

  // A CVC value appeared in one of the two CVC fields, upload should happen.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entry (and only that) was logged.
  ExpectUniqueCardUploadDecision(histogram_tester,
                                 autofill_metrics::UPLOAD_OFFERED);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(autofill_metrics::UPLOAD_OFFERED);
}

TEST_F(CreditCardSaveManagerTest, UploadCreditCard_NoCvcFieldOnForm) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.  Note that CVC field is missing.
  FormData credit_card_form;
  credit_card_form.set_name(u"MyForm");
  credit_card_form.set_url(GURL("https://myform.com/form.html"));
  credit_card_form.set_action(GURL("https://myform.com/submit.html"));
  credit_card_form.set_main_frame_origin(
      url::Origin::Create(GURL("http://myform_root.com/form.html")));
  credit_card_form.set_fields(
      {CreateTestFormField("Card Name", "cardname", "",
                           FormControlType::kInputText),
       CreateTestFormField("Card Number", "cardnumber", "",
                           FormControlType::kInputText),
       CreateTestFormField("Expiration Month", "ccmonth", "",
                           FormControlType::kInputText),
       CreateTestFormField("Expiration Year", "ccyear", "",
                           FormControlType::kInputText)});

  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing CVC value.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::CVC_FIELD_NOT_FOUND);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(autofill_metrics::UPLOAD_OFFERED |
                              autofill_metrics::CVC_FIELD_NOT_FOUND);
}

TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_NoCvcFieldOnForm_InvalidCvcInNonCvcField) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen({address_form});
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data. Note that CVC field is missing.
  FormData credit_card_form;
  credit_card_form.set_name(u"MyForm");
  credit_card_form.set_url(GURL("https://myform.com/form.html"));
  credit_card_form.set_action(GURL("https://myform.com/submit.html"));
  credit_card_form.set_main_frame_origin(
      url::Origin::Create(GURL("http://myform_root.com/form.html")));
  credit_card_form.set_fields(
      {CreateTestFormField("Card Name", "cardname", "",
                           FormControlType::kInputText),
       CreateTestFormField("Card Number", "cardnumber", "",
                           FormControlType::kInputText),
       CreateTestFormField("Expiration Month", "ccmonth", "",
                           FormControlType::kInputText),
       CreateTestFormField("Expiration Year", "ccyear", "",
                           FormControlType::kInputText),
       CreateTestFormField("Random Field", "random", "",
                           FormControlType::kInputText)});

  FormsSeen({credit_card_form});

  // Enter an invalid cvc in "Random Field" and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"1234");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the invalid CVC value.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::CVC_FIELD_NOT_FOUND);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(autofill_metrics::UPLOAD_OFFERED |
                              autofill_metrics::CVC_FIELD_NOT_FOUND);
}

TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_NoCvcFieldOnForm_CvcInNonCvcField) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen({address_form});
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data. Note that CVC field is missing.
  FormData credit_card_form;
  credit_card_form.set_name(u"MyForm");
  credit_card_form.set_url(GURL("https://myform.com/form.html"));
  credit_card_form.set_action(GURL("https://myform.com/submit.html"));
  credit_card_form.set_main_frame_origin(
      url::Origin::Create(GURL("http://myform_root.com/form.html")));
  credit_card_form.set_fields(
      {CreateTestFormField("Card Name", "cardname", "",
                           FormControlType::kInputText),
       CreateTestFormField("Card Number", "cardnumber", "",
                           FormControlType::kInputText),
       CreateTestFormField("Expiration Month", "ccmonth", "",
                           FormControlType::kInputText),
       CreateTestFormField("Expiration Year", "ccyear", "",
                           FormControlType::kInputText),
       CreateTestFormField("Random Field", "random", "",
                           FormControlType::kInputText)});

  FormsSeen({credit_card_form});

  // Enter a valid cvc in "Random Field" and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing CVC value.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::FOUND_POSSIBLE_CVC_VALUE_IN_NON_CVC_FIELD);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(
      autofill_metrics::UPLOAD_OFFERED |
      autofill_metrics::FOUND_POSSIBLE_CVC_VALUE_IN_NON_CVC_FIELD);
}

TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_NoCvcFieldOnForm_CvcInAddressField) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen({address_form});
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data. Note that CVC field is missing.
  FormData credit_card_form;
  credit_card_form.set_name(u"MyForm");
  credit_card_form.set_url(GURL("https://myform.com/form.html"));
  credit_card_form.set_action(GURL("https://myform.com/submit.html"));
  credit_card_form.set_main_frame_origin(
      url::Origin::Create(GURL("http://myform_root.com/form.html")));
  credit_card_form.set_fields(
      {CreateTestFormField("Card Name", "cardname", "",
                           FormControlType::kInputText),
       CreateTestFormField("Card Number", "cardnumber", "",
                           FormControlType::kInputText),
       CreateTestFormField("Expiration Month", "ccmonth", "",
                           FormControlType::kInputText),
       CreateTestFormField("Expiration Year", "ccyear", "",
                           FormControlType::kInputText),
       CreateTestFormField("Address Line 1", "addr1", "",
                           FormControlType::kInputText)});

  FormsSeen({credit_card_form});

  // Enter a valid cvc in "Random Field" and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing CVC value.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::CVC_FIELD_NOT_FOUND);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(autofill_metrics::UPLOAD_OFFERED |
                              autofill_metrics::CVC_FIELD_NOT_FOUND);
}

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_NoProfileAvailable) {
  // Don't fill or submit an address form.

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing name/address.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_ADDRESS_PROFILE);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(
      autofill_metrics::UPLOAD_OFFERED |
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_ADDRESS_PROFILE);
}
#endif

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_NoRecentlyUsedProfile) {
  // Create, fill and submit an address form in order to establish a profile.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen({address_form});

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set the current time to another value.
  task_environment_.FastForwardBy(kVeryLargeDelta);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing name/address.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_RECENTLY_USED_ADDRESS);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(
      autofill_metrics::UPLOAD_OFFERED |
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_RECENTLY_USED_ADDRESS);
}
#endif

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_CvcUnavailableAndNoProfileAvailable) {
  // Don't fill or submit an address form.

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // CVC MISSING

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing CVC, name, and address.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::CVC_VALUE_NOT_FOUND);
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_ADDRESS_PROFILE);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(
      autofill_metrics::UPLOAD_OFFERED | autofill_metrics::CVC_VALUE_NOT_FOUND |
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_ADDRESS_PROFILE);
}
#endif

// Tests that if credit card form is submitted with a missing cardholder name,
// the cardholder name is requested and card is uploaded on providing the name.
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_NoNameAvailable) {
  // Add a profile without a name to the PersonalDataManager.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.SetRawInfo(ADDRESS_HOME_ZIP, u"77401");
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, but don't include a name, and submit.
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing name.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a cardholder name, to be used as an user provided name for cardholder
  // name fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.cardholder_name = u"Chrome User";

  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::UPLOAD_NOT_OFFERED_NO_NAME);
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(
      autofill_metrics::UPLOAD_OFFERED |
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_NAME |
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);

  // Verify the card details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_NAME_FULL, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.cardholder_name);
}

#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCardUploadSave_AutofillShowAccountEmailInLegalMessage) {
#if !BUILDFLAG(IS_ANDROID)
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletBrandingV2};
#endif

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Confirm that client_behavior_signals vector does contain the
  // kShowAccountEmailInLegalMessage signal.
  std::vector<ClientBehaviorConstants> client_behavior_signals_in_request =
      payments_network_interface().client_behavior_signals_in_request();
  EXPECT_THAT(client_behavior_signals_in_request,
              testing::Contains(
                  ClientBehaviorConstants::kShowAccountEmailInLegalMessage));
}
#endif  // !BUILDFLAG(IS_IOS)

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
TEST_F(
    CreditCardSaveManagerTest,
    AttemptToOfferCardUploadSave_AutofillDoNotShowAccountEmailInLegalMessage_FlagOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillEnableWalletBrandingV2);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Confirm that client_behavior_signals vector does NOT contain the
  // kShowAccountEmailInLegalMessage signal.
  std::vector<ClientBehaviorConstants> client_behavior_signals_in_request =
      payments_network_interface().client_behavior_signals_in_request();
  EXPECT_THAT(client_behavior_signals_in_request,
              testing::Not(testing::Contains(
                  ClientBehaviorConstants::kShowAccountEmailInLegalMessage)));
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCardUploadSave_SendSaveCvcSignalIfOfferingToSaveCvc) {
  // Set up the flags to enable the Tos for Save Card CVC UI.

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");
  FormSubmitted(credit_card_form);

  // Confirm that client_behavior_signals vector does contain the
  // OfferingToSaveCvc signal.
  std::vector<ClientBehaviorConstants> client_behavior_signals_in_request =
      payments_network_interface().client_behavior_signals_in_request();
  EXPECT_THAT(client_behavior_signals_in_request,
              testing::Contains(ClientBehaviorConstants::kOfferingToSaveCvc));
}

#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCardUploadSave_DoNotSendSaveCvcSignalIfCvcEmpty) {
  // Set up the flags to enable the Tos for Save Card CVC UI.

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data with empty CVC, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");
  FormSubmitted(credit_card_form);

  // Confirm that client_behavior_signals vector does not contain the
  // OfferingToSaveCvc signal.
  std::vector<ClientBehaviorConstants> client_behavior_signals_in_request =
      payments_network_interface().client_behavior_signals_in_request();
  EXPECT_THAT(client_behavior_signals_in_request,
              testing::Not(testing::Contains(
                  ClientBehaviorConstants::kOfferingToSaveCvc)));
}
#endif  // !BUILDFLAG(IS_IOS)


TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCardUploadSave_DoNotSendSaveCvcSignalIfSaveCvcPrefOff) {
  // Set up the flags to enable the Tos for Save Card CVC UI.

  // Disable the CVC storage pref, implying that the user has opted-out of the
  // feature.
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(), false);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");
  FormSubmitted(credit_card_form);

  // Confirm that client_behavior_signals vector does not contain the
  // OfferingToSaveCvc signal.
  std::vector<ClientBehaviorConstants> client_behavior_signals_in_request =
      payments_network_interface().client_behavior_signals_in_request();
  EXPECT_THAT(client_behavior_signals_in_request,
              testing::Not(testing::Contains(
                  ClientBehaviorConstants::kOfferingToSaveCvc)));
}

// Tests that if credit card form is submitted with a missing cardholder name,
// the cardholder name is requested and card is uploaded on providing the name.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_NoNameAvailableAndNoProfileAvailable) {
  // Don't fill or submit an address form.

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, but don't include a name, and submit.
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing names/address.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a cardholder name. Represents an user provided name for cardholder name
  // fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.cardholder_name = u"Chrome User";

  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_ADDRESS_PROFILE);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::UPLOAD_NOT_OFFERED_NO_NAME);
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(
      autofill_metrics::UPLOAD_OFFERED |
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_ADDRESS_PROFILE |
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_NAME |
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);

  // Verify the cardholder name in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_NAME_FULL, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.cardholder_name);
}

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_ZipCodesConflict) {
  // Create, fill and submit two address forms with different zip codes.
  FormData address_form1 = test::CreateTestAddressFormData("1");
  FormData address_form2 = test::CreateTestAddressFormData("2");

  std::vector<FormData> address_forms;
  address_forms.push_back(address_form1);
  address_forms.push_back(address_form2);
  FormsSeen(address_forms);

  ManuallyFillAddressForm("Jane", "Doe", "77401-8294", "US", &address_form1);
  FormSubmitted(address_form1);

  ManuallyFillAddressForm("Jane", "Doe", "77401-1234", "US", &address_form2);
  FormSubmitted(address_form2);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the conflicting zip codes.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(
      histogram_tester, autofill_metrics::UPLOAD_NOT_OFFERED_CONFLICTING_ZIPS);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(
      autofill_metrics::UPLOAD_OFFERED |
      autofill_metrics::UPLOAD_NOT_OFFERED_CONFLICTING_ZIPS);
}
#endif

#if BUILDFLAG(IS_IOS)
// Tests that for the iOS bottom sheet, the kOfferingToSaveCvc signal is NOT
// sent if the CVC is missing from the form.
TEST_F(
    CreditCardSaveManagerTest,
    IOS_BottomSheet_DoNotSendSaveCvcSignalIfCvcEmpty_WhenShowingBottomSheet) {
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(), true);

  // Set up form data with no strikes and no fix flows required.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen({credit_card_form});
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // CVC is empty.

  FormSubmitted(credit_card_form);

  // For the bottom sheet, the signal should NOT be sent if the CVC is empty.
  EXPECT_THAT(payments_network_interface().client_behavior_signals_in_request(),
              testing::Not(testing::Contains(
                  ClientBehaviorConstants::kOfferingToSaveCvc)));
}

// Tests that for the iOS infobar/detail page flow (triggered by strikes),
// the kOfferingToSaveCvc signal IS sent, even if the CVC is missing.
TEST_F(CreditCardSaveManagerTest,
       IOS_Infobar_SendSaveCvcSignalIfCvcEmpty_WithStrikes) {
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(), true);

  // Add one strike to the card to force the infobar flow.
  TestCreditCardSaveStrikeDatabase(&strike_database()).AddStrike("1111");

  // Set up form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen({credit_card_form});
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(4).set_value(u"");  // CVC is empty.

  FormSubmitted(credit_card_form);

  // For the infobar flow (due to strikes), the signal SHOULD be sent.
  EXPECT_THAT(payments_network_interface().client_behavior_signals_in_request(),
              testing::Contains(ClientBehaviorConstants::kOfferingToSaveCvc));
}

// Tests that for the iOS infobar/detail page flow (triggered by a name fix
// flow), the kOfferingToSaveCvc signal IS sent, even if the CVC is missing.
TEST_F(CreditCardSaveManagerTest,
       IOS_Infobar_SendSaveCvcSignalIfCvcEmpty_NameFixFlow) {
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(), true);

  // Set up form data to trigger a name fix flow (name is missing).
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen({credit_card_form});
  test_api(credit_card_form).field(0).set_value(u"");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(4).set_value(u"");  // CVC is empty.

  FormSubmitted(credit_card_form);

  // For the infobar flow (due to fix flow), the signal SHOULD be sent.
  EXPECT_THAT(payments_network_interface().client_behavior_signals_in_request(),
              testing::Contains(ClientBehaviorConstants::kOfferingToSaveCvc));
}
#endif  // BUILDFLAG(IS_IOS)

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_ZipCodesDoNotDiscardWhitespace) {
  // Create two separate profiles with different zip codes. Must directly add
  // instead of submitting a form, because they're deduped on form submit.
  AutofillProfile profile1(AddressCountryCode("US"));
  profile1.set_guid("00000000-0000-0000-0000-000000000001");
  profile1.SetInfo(NAME_FULL, u"Jane Doe",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile1.SetInfo(ADDRESS_HOME_ZIP, u"H3B2Y5",
                   base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile1);

  AutofillProfile profile2(AddressCountryCode("US"));
  profile2.set_guid("00000000-0000-0000-0000-000000000002");
  profile2.SetInfo(NAME_FULL, u"Jane Doe",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile2.SetInfo(ADDRESS_HOME_ZIP, u"h3b 2y5",
                   base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile2);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen({credit_card_form});

  // Edit the data and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the conflicting zip codes.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(
      histogram_tester, autofill_metrics::UPLOAD_NOT_OFFERED_CONFLICTING_ZIPS);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(
      autofill_metrics::UPLOAD_OFFERED |
      autofill_metrics::UPLOAD_NOT_OFFERED_CONFLICTING_ZIPS);
}
#endif

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_ZipCodesHavePrefixMatch) {
  // Create, fill and submit two address forms with different zip codes.
  FormData address_form1 = test::CreateTestAddressFormData("1");
  FormData address_form2 = test::CreateTestAddressFormData("2");

  std::vector<FormData> address_forms;
  address_forms.push_back(address_form1);
  address_forms.push_back(address_form2);
  FormsSeen(address_forms);

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form1);
  FormSubmitted(address_form1);

  ManuallyFillAddressForm("Jane", "Doe", "77401-8294", "US", &address_form2);
  FormSubmitted(address_form2);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // One zip is a prefix of the other, upload should happen.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entry (and only that) was logged.
  ExpectUniqueCardUploadDecision(histogram_tester,
                                 autofill_metrics::UPLOAD_OFFERED);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(autofill_metrics::UPLOAD_OFFERED);
}
#endif

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_NoZipCodeAvailable) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  // Autofill's validation requirements for Venezuela ("VE", see
  // src/components/autofill/core/browser/geo/country_data.cc) do not require
  // zip codes. We use Venezuela here because to use the US (or one of many
  // other countries which autofill requires a zip code for) would result in no
  // address being imported at all, and then we never reach the check for
  // missing zip code in the upload code.
  ManuallyFillAddressForm("Jane", "Doe", "" /* zip_code */, "Venezuela",
                          &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing zip code.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::UPLOAD_NOT_OFFERED_NO_ZIP_CODE);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(autofill_metrics::UPLOAD_OFFERED |
                              autofill_metrics::UPLOAD_NOT_OFFERED_NO_ZIP_CODE);
}
#endif

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_CCFormHasMiddleInitial) {
  // Create, fill and submit two address forms with different names.
  FormData address_form1 = test::CreateTestAddressFormData("1");
  FormData address_form2 = test::CreateTestAddressFormData("2");
  FormsSeen({address_form1, address_form2});

  // Names can be different case.
  ManuallyFillAddressForm("jane", "doe", "77401", "US", &address_form1);
  FormSubmitted(address_form1);

  // And they can have a middle initial even if the other names don't.
  ManuallyFillAddressForm("Jane W", "Doe", "77401", "US", &address_form2);
  FormSubmitted(address_form2);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen({credit_card_form});

  // Edit the data, but use the name with a middle initial *and* period, and
  // submit.
  test_api(credit_card_form).field(0).set_value(u"Jane W. Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // Names match loosely, upload should happen.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entry (and only that) was logged.
  ExpectUniqueCardUploadDecision(histogram_tester,
                                 autofill_metrics::UPLOAD_OFFERED);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(autofill_metrics::UPLOAD_OFFERED);
}
#endif

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_NoMiddleInitialInCCForm) {
  // Create, fill and submit two address forms with different names.
  FormData address_form1 = test::CreateTestAddressFormData("1");
  FormData address_form2 = test::CreateTestAddressFormData("2");
  FormsSeen({address_form1, address_form2});

  // Names can have different variations of middle initials.
  ManuallyFillAddressForm("jane w.", "doe", "77401", "US", &address_form1);
  FormSubmitted(address_form1);
  ManuallyFillAddressForm("Jane W", "Doe", "77401", "US", &address_form2);
  FormSubmitted(address_form2);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen({credit_card_form});

  // Edit the data, but do not use middle initial.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // Names match loosely, upload should happen.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entry (and only that) was logged.
  ExpectUniqueCardUploadDecision(histogram_tester,
                                 autofill_metrics::UPLOAD_OFFERED);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(autofill_metrics::UPLOAD_OFFERED);
}
#endif

// Tests that if credit card form is submitted with a conflicting cardholder
// name, the cardholder name is requested and card is uploaded on providing the
// name.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_CCFormHasCardholderMiddleNameNoAddressMiddleName) {
  // Create, fill and submit address form without middle name.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen({address_form});
  ManuallyFillAddressForm("John", "Adams", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen({credit_card_form});

  // Edit the name by adding a middle name.
  test_api(credit_card_form).field(0).set_value(u"John Quincy Adams");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the mismatching names.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a cardholder name, to be used as an user provided name for cardholder
  // name fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.cardholder_name = u"Chrome User";

  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(
      histogram_tester, autofill_metrics::UPLOAD_NOT_OFFERED_CONFLICTING_NAMES);
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(
      autofill_metrics::UPLOAD_OFFERED |
      autofill_metrics::UPLOAD_NOT_OFFERED_CONFLICTING_NAMES |
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);

  // Verify the card details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_NAME_FULL, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.cardholder_name);
}

// Tests that if credit card form is submitted with a conflicting cardholder
// name, the cardholder name is requested and card is uploaded on providing the
// name.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_CCFormHasAddressMiddleNameNoCardholderMiddleName) {
  // Create, fill and submit address form with middle name.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen({address_form});
  ManuallyFillAddressForm("John Quincy", "Adams", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen({credit_card_form});

  // Edit the name by removing middle name.
  test_api(credit_card_form).field(0).set_value(u"John Adams");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the mismatching names.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a cardholder name, to be used as an user provided name for cardholder
  // name fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.cardholder_name = u"Chrome User";

  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(
      histogram_tester, autofill_metrics::UPLOAD_NOT_OFFERED_CONFLICTING_NAMES);
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(
      autofill_metrics::UPLOAD_OFFERED |
      autofill_metrics::UPLOAD_NOT_OFFERED_CONFLICTING_NAMES |
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);

  // Verify the card details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_NAME_FULL, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.cardholder_name);
}

// Tests that if credit card form is submitted with a conflicting cardholder
// name, the cardholder name is requested and card is uploaded on providing the
// name.
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_NamesCanMismatch) {
  // Create, fill and submit two address forms with different names.
  FormData address_form1 = test::CreateTestAddressFormData("1");
  FormData address_form2 = test::CreateTestAddressFormData("2");

  std::vector<FormData> address_forms;
  address_forms.push_back(address_form1);
  address_forms.push_back(address_form2);
  FormsSeen(address_forms);

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form1);
  FormSubmitted(address_form1);

  ManuallyFillAddressForm("John", "Smith", "77401", "US", &address_form2);
  FormSubmitted(address_form2);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, but use yet another name, and submit.
  test_api(credit_card_form).field(0).set_value(u"Different Person");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the mismatching names.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a cardholder name, to be used as an user provided name for cardholder
  // name fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.cardholder_name = u"Chrome User";

  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(
      histogram_tester, autofill_metrics::UPLOAD_NOT_OFFERED_CONFLICTING_NAMES);
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(
      autofill_metrics::UPLOAD_OFFERED |
      autofill_metrics::UPLOAD_NOT_OFFERED_CONFLICTING_NAMES |
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);

  // Verify the card details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_NAME_FULL, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.cardholder_name);
}

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_IgnoreOldProfiles) {
  // Create, fill and submit two address forms with different names.
  FormData address_form1 = test::CreateTestAddressFormData("1");
  FormData address_form2 = test::CreateTestAddressFormData("2");
  FormsSeen({address_form1, address_form2});

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form1);
  FormSubmitted(address_form1);

  // Advance the current time. Since |address_form1| will not be a recently
  // used address profile, we will not include it in the candidate profiles.
  task_environment_.FastForwardBy(kVeryLargeDelta);

  ManuallyFillAddressForm("John", "Smith", "77401", "US", &address_form2);
  FormSubmitted(address_form2);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, but use yet another name, and submit.
  test_api(credit_card_form).field(0).set_value(u"John Smith");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // Name matches recently used profile, should offer upload.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entry (and only that) was logged.
  ExpectUniqueCardUploadDecision(histogram_tester,
                                 autofill_metrics::UPLOAD_OFFERED);
}
#endif

// Tests that if credit card form is submitted with a missing cardholder name by
// a non Payments Customer, the cardholder name is requested and card is
// uploaded on providing the name.
TEST_F(
    CreditCardSaveManagerTest,
    UploadCreditCard_RequestCardholderNameIfNameMissingAndNoPaymentsCustomer) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  // But omit the name:
  ManuallyFillAddressForm("", "", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, but don't include a name, and submit.
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing name.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a cardholder name. Represents user provided name during cardholder name
  // fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.cardholder_name = u"Chrome User";

  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entry and DetectedValue for "Cardholder
  // name explicitly requested" was logged.
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  EXPECT_TRUE(payments_network_interface().detected_values_in_upload_details() &
              CreditCardSaveManager::DetectedValue::USER_MUST_PROVIDE_NAME);
  EXPECT_TRUE(credit_card_save_manager().should_request_name_from_user());

  // Verify the cardholder name in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_NAME_FULL, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.cardholder_name);
}

// Tests that if credit card form is submitted with a conflicting cardholder
// name by a non Payments Customer, the cardholder name is requested and card is
// uploaded on providing the name.
TEST_F(
    CreditCardSaveManagerTest,
    UploadCreditCard_RequestCardholderNameIfNameConflictingAndNoPaymentsCustomer) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("John", "Smith", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, but include a conflicting name, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing name.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a cardholder name. Represents user provided name during cardholder name
  // fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.cardholder_name = u"Chrome User";

  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entry and DetectedValue for "Cardholder
  // name explicitly requested" was logged.
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  EXPECT_TRUE(payments_network_interface().detected_values_in_upload_details() &
              CreditCardSaveManager::DetectedValue::USER_MUST_PROVIDE_NAME);
  EXPECT_TRUE(credit_card_save_manager().should_request_name_from_user());

  // Verify the cardholder name in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_NAME_FULL, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.cardholder_name);
}

TEST_F(CreditCardSaveManagerTest,
       GoogleHostSite_ShouldNotOfferSaveIfUploadEnabled) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);
  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData(
      CreditCardFormOptions().with_is_google_host(true));
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // The credit card should neither be saved locally or uploaded.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that no histogram entry was logged.
  histogram_tester.ExpectTotalCount("Autofill.CardUploadDecisionMetric", 0);
}

TEST_F(CreditCardSaveManagerTest,
       GoogleHostSite_ShouldOfferSaveIfUploadDisabled) {
  credit_card_save_manager().SetCreditCardUploadEnabled(false);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);
  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData(
      CreditCardFormOptions().with_is_google_host(true));

  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // The credit card should be saved locally.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());
}

// Tests that if credit card form is submitted with a cardholder
// name by a non Payments Customer, the cardholder name is not requested and
// card is uploaded.
TEST_F(
    CreditCardSaveManagerTest,
    UploadCreditCard_DoNotRequestCardholderNameIfNameExistsAndNoPaymentsCustomer) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Because everything went smoothly, verify that there was no histogram entry
  // or DetectedValue for "Cardholder name explicitly requested" logged.
  ExpectNoCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  EXPECT_FALSE(
      payments_network_interface().detected_values_in_upload_details() &
      CreditCardSaveManager::DetectedValue::USER_MUST_PROVIDE_NAME);
  EXPECT_FALSE(credit_card_save_manager().should_request_name_from_user());
}

// On iOS, the cardholder name is required even if the user has a Google
// Payments account.
#if !BUILDFLAG(IS_IOS)
// Tests that if credit card form is submitted with a missing cardholder
// name by a Payments Customer, the cardholder name is not requested and card is
// uploaded.
TEST_F(
    CreditCardSaveManagerTest,
    UploadCreditCard_DoNotRequestCardholderNameIfNameMissingAndPaymentsCustomer) {
  // Set the billing_customer_number to designate existence of a Payments
  // account.
  personal_data().test_payments_data_manager().SetPaymentsCustomerData(
      std::make_unique<PaymentsCustomerData>(/*customer_id=*/"123456"));

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  // But omit the name:
  ManuallyFillAddressForm("", "", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, but don't include a name, and submit.
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing name.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that there was no histogram entry or DetectedValue for "Cardholder
  // name explicitly requested" logged.
  ExpectNoCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  EXPECT_FALSE(
      payments_network_interface().detected_values_in_upload_details() &
      CreditCardSaveManager::DetectedValue::USER_MUST_PROVIDE_NAME);
  EXPECT_FALSE(credit_card_save_manager().should_request_name_from_user());
}

// Tests that if credit card form is submitted with a conflicting cardholder
// name by a Payments Customer, the cardholder name is not requested and card is
// uploaded.
TEST_F(
    CreditCardSaveManagerTest,
    UploadCreditCard_DoNotRequestCardholderNameIfNameConflictingAndPaymentsCustomer) {
  // Set the billing_customer_number to designate existence of a Payments
  // account.
  personal_data().test_payments_data_manager().SetPaymentsCustomerData(
      std::make_unique<PaymentsCustomerData>(/*customer_id=*/"123456"));

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("John", "Smith", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, but include a conflicting name, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing name.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that there was no histogram entry or DetectedValue for "Cardholder
  // name explicitly requested" logged.
  ExpectNoCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  EXPECT_FALSE(
      payments_network_interface().detected_values_in_upload_details() &
      CreditCardSaveManager::DetectedValue::USER_MUST_PROVIDE_NAME);
  EXPECT_FALSE(credit_card_save_manager().should_request_name_from_user());
}

// Tests consecutive credit card form submissions to verify if
// `should_request_name_from_user_` is reset correctly. First submission with a
// missing cardholder name and no Payments account, cardholder name is
// requested. Second submission with a missing cardholder name and existing
// Payments account, cardholder name is not requested.
TEST_F(
    CreditCardSaveManagerTest,
    UploadCreditCard_ShouldRequestCardholderName_ResetBetweenConsecutiveSaves) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  // But omit the name:
  ManuallyFillAddressForm("", "", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, but don't include a name, and submit.
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing name.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a cardholder name. Represents user provided name for cardholder name
  // fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.cardholder_name = u"Chrome User";

  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify the `credit_card_save_manager_` is requesting cardholder name.
  EXPECT_TRUE(credit_card_save_manager().should_request_name_from_user());

  // Verify the card details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_NAME_FULL, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.cardholder_name);

  // Set the billing_customer_number to designate existence of a Payments
  // account.
  personal_data().test_payments_data_manager().SetPaymentsCustomerData(
      std::make_unique<PaymentsCustomerData>(/*customer_id=*/"123456"));

  // Run through the form submit in exactly the same way (but now Chrome knows
  // that the user is a Google Payments customer).
  personal_data().test_payments_data_manager().ClearCreditCards();
  personal_data().test_address_data_manager().ClearProfiles();

  payments_autofill_client().SetCloudSaveCallbackOfferDecision(
      SaveCardOfferUserDecision::kAccepted);

  FormSubmitted(credit_card_form);

  // Verify the `credit_card_save_manager_` is not requesting cardholder name.
  EXPECT_FALSE(credit_card_save_manager().should_request_name_from_user());
}
#endif  // !BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_IOS)
// Tests if credit card form is submitted with a missing cardholder
// name by a Payments Customer, the cardholder name is requested and card is
// uploaded on providing the name.
TEST_F(
    CreditCardSaveManagerTest,
    UploadCreditCard_RequestCardholderNameIfNameMissingForAPaymentsCustomerOnIOS) {
  // Set the billing_customer_number to designate existence of a Payments
  // account.
  personal_data().test_payments_data_manager().SetPaymentsCustomerData(
      std::make_unique<PaymentsCustomerData>(/*customer_id=*/"123456"));

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  // But omit the name:
  ManuallyFillAddressForm("", "", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, but don't include a name, and submit.
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // Set a cardholder name, to be used as an user provided name in the save card
  // dialog after form is submitted.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.cardholder_name = u"Chrome User";

  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify the correct histogram entry and DetectedValue for "Cardholder
  // name explicitly requested" logged.
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  EXPECT_TRUE(payments_network_interface().detected_values_in_upload_details() &
              CreditCardSaveManager::DetectedValue::USER_MUST_PROVIDE_NAME);
  EXPECT_TRUE(credit_card_save_manager().should_request_name_from_user());

  // Verify the card details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_NAME_FULL, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.cardholder_name);
}
#endif  // BUILDFLAG(IS_IOS)

// Tests consecutive credit card form submissions to verify if
// `should_request_expiration_date_from_user_` is reset correctly. First
// submission with a missing expiry date, it is requested. Second submission
// with a valid expiry date and it is not requested.
TEST_F(
    CreditCardSaveManagerTest,
    UploadCreditCard_ShouldRequestExpirationDate_ResetBetweenConsecutiveSaves) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, but don't include a expiration date, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(2).set_value(u"");
  test_api(credit_card_form).field(3).set_value(u"");
  test_api(credit_card_form).field(4).set_value(u"123");

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing expiration date.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a valid expiry date. Represents user provided expiry date for fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.expiration_date_month = ASCIIToUTF16(test::NextMonth());
  user_provided_details.expiration_date_year = ASCIIToUTF16(test::NextYear());
  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify the `credit_card_save_manager_` is requesting expiration date.
  EXPECT_TRUE(
      credit_card_save_manager().should_request_expiration_date_from_user());

  // Verify expiry details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_EXP_MONTH, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.expiration_date_month);
  EXPECT_EQ(credit_card_save_manager().upload_request()->card.GetInfo(
                CREDIT_CARD_EXP_4_DIGIT_YEAR,
                base::i18n::GetKnownLanguageTag("en-US")),
            user_provided_details.expiration_date_year);

  // Edit the data, include a expiration date, and submit this time.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(FiveMonthsFromNow()));
  test_api(credit_card_form)
      .field(3)
      .set_value(ASCIIToUTF16(FiveYearsFromNow()));
  test_api(credit_card_form).field(4).set_value(u"123");

  payments_autofill_client().SetCloudSaveCallbackOfferDecision(
      SaveCardOfferUserDecision::kAccepted);

  FormSubmitted(credit_card_form);

  // Verify the `credit_card_save_manager_` is NOT requesting expiration date.
  EXPECT_FALSE(
      credit_card_save_manager().should_request_expiration_date_from_user());

  // Verify expiry details in `UploadRequest` matches the one provided during
  // the second form submission.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_EXP_MONTH, base::i18n::GetKnownLanguageTag("en-US")),
      ASCIIToUTF16(FiveMonthsFromNow()));
  EXPECT_EQ(credit_card_save_manager().upload_request()->card.GetInfo(
                CREDIT_CARD_EXP_4_DIGIT_YEAR,
                base::i18n::GetKnownLanguageTag("en-US")),
            ASCIIToUTF16(FiveYearsFromNow()));
}

#if !BUILDFLAG(IS_IOS)
// On iOS, the expiration date fix flow doesn't depend on Wallet Sync Transport
// enabled or disabled.

// Tests that if credit card form is submitted with a missing expiry date and
// Wallet Sync Transport is enabled, `Save` is not offered and card is not
// uploaded.
TEST_F(CreditCardSaveManagerTest,
       DoNotUploadCreditCard_WalletSyncTransportEnabled_MissingExpirationDate) {
  // Wallet Sync Transport is enabled.
  personal_data()
      .test_payments_data_manager()
      .SetIsPaymentsWalletSyncTransportEnabled(true);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, but don't include a expiration date, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(2).set_value(u"");
  test_api(credit_card_form).field(3).set_value(u"");
  test_api(credit_card_form).field(4).set_value(u"123");

  // Save should not be offered because implicit Sync + Expiration date fix flow
  // aborts offering save
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());
  EXPECT_TRUE(
      credit_card_save_manager().should_request_expiration_date_from_user());
}

// Tests that if credit card form is submitted with a missing expiry date and
// Wallet Sync Transport disabled, `Save` is offered when valid expiry date is
// provided and card is uploaded.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_WalletSyncTransportNotEnabled_MissingExpirationDate) {
  // Wallet Sync Transport is not enabled.
  personal_data()
      .test_payments_data_manager()
      .SetIsPaymentsWalletSyncTransportEnabled(false);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, but don't include a expiration date, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(2).set_value(u"");
  test_api(credit_card_form).field(3).set_value(u"");
  test_api(credit_card_form).field(4).set_value(u"123");

  // With the offer-to-save decision deferred to Google Payments, Payments can
  // still decide to allow saving despite the missing expiration date.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a valid expiry date. Represents user provided expiry date for fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.expiration_date_month = ASCIIToUTF16(test::NextMonth());
  user_provided_details.expiration_date_year = ASCIIToUTF16(test::NextYear());
  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify the `credit_card_save_manager_` is requesting expiration date.
  EXPECT_TRUE(
      credit_card_save_manager().should_request_expiration_date_from_user());

  // Verify expiry details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_EXP_MONTH, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.expiration_date_month);
  EXPECT_EQ(credit_card_save_manager().upload_request()->card.GetInfo(
                CREDIT_CARD_EXP_4_DIGIT_YEAR,
                base::i18n::GetKnownLanguageTag("en-US")),
            user_provided_details.expiration_date_year);
}

// Tests that if credit card form is submitted without a cardholder name and
// expiry date, `Save` is not offered and card is not uploaded since combined
// fix flow is not supported. Does not apply on iOS, where the combined fix flow
// is supported.
TEST_F(CreditCardSaveManagerTest,
       DoNotUploadCreditCard_IfMissingNameAndExpirationDate) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  // But omit the name:
  ManuallyFillAddressForm("", "", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit without name and expiry date.
  test_api(credit_card_form).field(0).set_value(u"");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(2).set_value(u"");
  test_api(credit_card_form).field(3).set_value(u"");
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());
  EXPECT_TRUE(credit_card_save_manager().should_request_name_from_user());
  EXPECT_TRUE(
      credit_card_save_manager().should_request_expiration_date_from_user());
}

// Tests that a pending `GetCardUploadDetails()` response for an earlier form is
// dropped once a later form starts a new upload save attempt. The later attempt
// below returns before sending its own request because it is missing both the
// cardholder name and the expiration date, so running the earlier response
// would offer upload save requesting both of them.
TEST_F(CreditCardSaveManagerTest,
       DoNotOfferUploadSave_IfUploadDetailsResponseIsForEarlierForm) {
  FormData address_form = CreateTestAddressFormData();
  FormsSeen({address_form});
  ManuallyFillAddressForm("", "", "77401", "US", &address_form);
  FormSubmitted(address_form);

  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen({credit_card_form});
  payments_network_interface().ShouldReturnCardUploadDetailsImmediately(false);

  // Submit a complete card form; its upload details response is held.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");
  FormSubmitted(credit_card_form);
  base::OnceClosure earlier_upload_details_response =
      payments_network_interface().GetGetCardUploadDetailsCallback();
  ASSERT_TRUE(earlier_upload_details_response);

  // Submit the form again without the cardholder name and expiration date.
  test_api(credit_card_form).field(0).set_value(u"");
  test_api(credit_card_form).field(2).set_value(u"");
  test_api(credit_card_form).field(3).set_value(u"");
  FormSubmitted(credit_card_form);

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardToCloud).Times(0);
  std::move(earlier_upload_details_response).Run();
}
#endif  // !BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_IOS)
// Tests that if credit card form is submitted without a cardholder name and
// expiry date, both the missing details are requested. `Save` is offered and
// card is uploaded on providing the details.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_RequestMissingNameAndExpirationDateOnIOS) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  // But omit the name:
  ManuallyFillAddressForm("", "", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit without name and expiry date.
  test_api(credit_card_form).field(0).set_value(u"");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(2).set_value(u"");
  test_api(credit_card_form).field(3).set_value(u"");
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a valid cardholder name and expiry date. Represents user provided
  // cardholder name and expiry date in the save card dialog after form is
  // submitted.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.cardholder_name = u"Chrome User";
  user_provided_details.expiration_date_month = ASCIIToUTF16(test::NextMonth());
  user_provided_details.expiration_date_year = ASCIIToUTF16(test::NextYear());
  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify missing cardholder name and expiry date is requested.
  EXPECT_TRUE(credit_card_save_manager().should_request_name_from_user());
  EXPECT_TRUE(
      credit_card_save_manager().should_request_expiration_date_from_user());

  // Verify the details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_NAME_FULL, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.cardholder_name);
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_EXP_MONTH, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.expiration_date_month);
  EXPECT_EQ(credit_card_save_manager().upload_request()->card.GetInfo(
                CREDIT_CARD_EXP_4_DIGIT_YEAR,
                base::i18n::GetKnownLanguageTag("en-US")),
            user_provided_details.expiration_date_year);
}
#endif  // BUILDFLAG(IS_IOS)

// Tests that if credit card form is submitted without an expiry date, valid
// expiry date is requested and card is uploaded on providing a valid expiry
// date.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_RequestExpirationDateViaExpDateFixFlow) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("John", "Smith", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"John Smith");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(2).set_value(u"");
  test_api(credit_card_form).field(3).set_value(u"");
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a valid expiry date. Represents user provided expiry date for fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.expiration_date_month = ASCIIToUTF16(test::NextMonth());
  user_provided_details.expiration_date_year = ASCIIToUTF16(test::NextYear());
  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  // Verify that the correct histogram entry and DetectedValue for "Expiration
  // date explicitly requested" was logged.
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_EXPIRATION_DATE);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCardRequestExpirationDateReason",
      autofill_metrics::SaveCardRequestExpirationDateReason::
          kMonthAndYearMissing,
      1);
  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());
  EXPECT_TRUE(
      payments_network_interface().detected_values_in_upload_details() &
      CreditCardSaveManager::DetectedValue::USER_MUST_PROVIDE_EXPIRATION_DATE);
  EXPECT_TRUE(
      credit_card_save_manager().should_request_expiration_date_from_user());

  // Verify expiry details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_EXP_MONTH, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.expiration_date_month);
  EXPECT_EQ(credit_card_save_manager().upload_request()->card.GetInfo(
                CREDIT_CARD_EXP_4_DIGIT_YEAR,
                base::i18n::GetKnownLanguageTag("en-US")),
            user_provided_details.expiration_date_year);
}

// Tests that if credit card form is submitted without an expiry month, valid
// expiry date is requested and card is uploaded on providing a valid expiry
// month.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_RequestExpirationDateIfOnlyMonthMissing) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("John", "Smith", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"John Smith");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(2).set_value(u"");
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a valid expiry month. Represents user provided expiry date for fix
  // flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.expiration_date_month = ASCIIToUTF16(test::NextMonth());
  user_provided_details.expiration_date_year = ASCIIToUTF16(FiveYearsFromNow());
  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  // Verify that the correct histogram entry and DetectedValue for "Expiration
  // date explicitly requested" was logged.
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_EXPIRATION_DATE);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCardRequestExpirationDateReason",
      autofill_metrics::SaveCardRequestExpirationDateReason::kMonthMissingOnly,
      1);
  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());
  EXPECT_TRUE(
      payments_network_interface().detected_values_in_upload_details() &
      CreditCardSaveManager::DetectedValue::USER_MUST_PROVIDE_EXPIRATION_DATE);
  EXPECT_TRUE(
      credit_card_save_manager().should_request_expiration_date_from_user());

  // Verify expiry details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_EXP_MONTH, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.expiration_date_month);
  EXPECT_EQ(credit_card_save_manager().upload_request()->card.GetInfo(
                CREDIT_CARD_EXP_4_DIGIT_YEAR,
                base::i18n::GetKnownLanguageTag("en-US")),
            user_provided_details.expiration_date_year);
}

// Tests that if credit card form is submitted without an expiry year, valid
// expiry date is requested and card is uploaded on providing a valid expiry
// year.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_RequestExpirationDateIfOnlyYearMissing) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("John", "Smith", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"John Smith");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(u"");
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a valid expiry year. Represents user provided expiry year for fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.expiration_date_month =
      ASCIIToUTF16(FiveMonthsFromNow());
  user_provided_details.expiration_date_year = ASCIIToUTF16(test::NextYear());
  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  // Verify that the correct histogram entry and DetectedValue for "Expiration
  // date explicitly requested" was logged.
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_EXPIRATION_DATE);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCardRequestExpirationDateReason",
      autofill_metrics::SaveCardRequestExpirationDateReason::kYearMissingOnly,
      1);
  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());
  EXPECT_TRUE(
      payments_network_interface().detected_values_in_upload_details() &
      CreditCardSaveManager::DetectedValue::USER_MUST_PROVIDE_EXPIRATION_DATE);
  EXPECT_TRUE(
      credit_card_save_manager().should_request_expiration_date_from_user());

  // Verify expiry details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_EXP_MONTH, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.expiration_date_month);
  EXPECT_EQ(credit_card_save_manager().upload_request()->card.GetInfo(
                CREDIT_CARD_EXP_4_DIGIT_YEAR,
                base::i18n::GetKnownLanguageTag("en-US")),
            user_provided_details.expiration_date_year);
}

// Tests that if credit card form is submitted with an expired date, valid
// expiry date is requested and card is uploaded on providing a valid expiry
// date.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_RequestExpirationDateIfExpirationDateInputIsExpired) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("John", "Smith", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"John Smith");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(2).set_value(u"09");
  test_api(credit_card_form).field(3).set_value(u"2000");
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a valid expiry date. Represents user provided expiry date for fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.expiration_date_month = ASCIIToUTF16(test::NextMonth());
  user_provided_details.expiration_date_year = ASCIIToUTF16(test::NextYear());
  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  // Verify that the correct histogram entry and DetectedValue for "Expiration
  // date explicitly requested" was logged.
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_EXPIRATION_DATE);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCardRequestExpirationDateReason",
      autofill_metrics::SaveCardRequestExpirationDateReason::
          kExpirationDatePresentButExpired,
      1);
  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());
  EXPECT_TRUE(
      payments_network_interface().detected_values_in_upload_details() &
      CreditCardSaveManager::DetectedValue::USER_MUST_PROVIDE_EXPIRATION_DATE);
  EXPECT_TRUE(
      credit_card_save_manager().should_request_expiration_date_from_user());

  // Verify expiry details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_EXP_MONTH, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.expiration_date_month);
  EXPECT_EQ(credit_card_save_manager().upload_request()->card.GetInfo(
                CREDIT_CARD_EXP_4_DIGIT_YEAR,
                base::i18n::GetKnownLanguageTag("en-US")),
            user_provided_details.expiration_date_year);
}

// Tests that if credit card form is submitted with an invalid date, valid
// expiry date is requested and card is uploaded on providing a valid expiry
// date.
TEST_F(
    CreditCardSaveManagerTest,
    UploadCreditCard_RequestExpirationDateIfExpirationDateInputIsTwoDigitAndExpired) {
  // Make sure that the card will be expired.
  task_environment_.FastForwardBy(base::Days(365 * 15));

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("John", "Smith", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data with 2 digit year and submit.
  test_api(credit_card_form).field(0).set_value(u"John Smith");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(2).set_value(u"01");
  test_api(credit_card_form).field(3).set_value(u"10");
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a valid expiry date. Represents user provided expiry date for fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.expiration_date_month = ASCIIToUTF16(test::NextMonth());
  user_provided_details.expiration_date_year = ASCIIToUTF16(test::NextYear());
  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  // Verify that the correct histogram entry and DetectedValue for "Expiration
  // date explicitly requested" was logged.
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_EXPIRATION_DATE);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCardRequestExpirationDateReason",
      autofill_metrics::SaveCardRequestExpirationDateReason::
          kExpirationDatePresentButExpired,
      1);
  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());
  EXPECT_TRUE(
      payments_network_interface().detected_values_in_upload_details() &
      CreditCardSaveManager::DetectedValue::USER_MUST_PROVIDE_EXPIRATION_DATE);
  EXPECT_TRUE(
      credit_card_save_manager().should_request_expiration_date_from_user());

  // Verify expiry details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_EXP_MONTH, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.expiration_date_month);
  EXPECT_EQ(credit_card_save_manager().upload_request()->card.GetInfo(
                CREDIT_CARD_EXP_4_DIGIT_YEAR,
                base::i18n::GetKnownLanguageTag("en-US")),
            user_provided_details.expiration_date_year);
}

#if !BUILDFLAG(IS_IOS)
// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_UploadDetailsFails) {
  // Anything other than "en-US" will cause GetUploadDetails to return a failure
  // response.
  autofill_client().set_app_locale(base::i18n::GetKnownLanguageTag("pt-BR"));

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // The save prompt should be shown instead of doing an upload.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entry (and only that) was logged.
  ExpectUniqueCardUploadDecision(
      histogram_tester,
      autofill_metrics::UPLOAD_NOT_OFFERED_GET_UPLOAD_DETAILS_FAILED);
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(
      autofill_metrics::UPLOAD_NOT_OFFERED_GET_UPLOAD_DETAILS_FAILED);
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_F(CreditCardSaveManagerTest, DuplicateMaskedCreditCard_NoUpload) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableWalletReminderNotice};

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Add a masked credit card whose `TypeAndLastFourDigits` matches what we will
  // enter below.
  CreditCard credit_card(CreditCard::RecordType::kMaskedServerCard, "a123");
  test::SetCreditCardInfo(&credit_card, "Jane Doe", "1111",
                          test::NextMonth().c_str(), test::NextYear().c_str(),
                          "1", /*cvc=*/u"123");
  credit_card.SetNetworkForMaskedCard(kVisaCard);
  personal_data().test_payments_data_manager().AddServerCreditCard(credit_card);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  // Local save prompt should not be shown as there is already a masked card
  // with the same `TypeAndLastFourDigits`. Since no higher-priority flow is
  // offered for the matched server card, the Wallet reminder notice is shown.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);
  EXPECT_CALL(
      wallet_reminder_notice_manager(),
      ShowWalletReminderNotice(
          payments::WalletReminderNoticeManager::FlowType::kChromeDownstream));

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());
}

TEST_F(CreditCardSaveManagerTest,
       DuplicateMaskedCreditCard_NoUpload_WalletReminderNoticeFlagOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillEnableWalletReminderNotice);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Add a masked credit card whose `TypeAndLastFourDigits` matches what we will
  // enter below.
  CreditCard credit_card(CreditCard::RecordType::kMaskedServerCard, "a123");
  test::SetCreditCardInfo(&credit_card, "Jane Doe", "1111",
                          test::NextMonth().c_str(), test::NextYear().c_str(),
                          "1", /*cvc=*/u"123");
  credit_card.SetNetworkForMaskedCard(kVisaCard);
  personal_data().test_payments_data_manager().AddServerCreditCard(credit_card);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  // Local save prompt should not be shown as there is already a masked card
  // with the same `TypeAndLastFourDigits`, and the Wallet reminder notice
  // should not be shown when the flag is disabled.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);
  EXPECT_CALL(wallet_reminder_notice_manager(), ShowWalletReminderNotice)
      .Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());
}

TEST_F(CreditCardSaveManagerTest,
       OfferSaveForCardWithSameLastFour_CvcAvailable) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Add a masked credit card whose `TypeAndLastFourDigits` matches what we will
  // enter below, but with a different expiration date.
  CreditCard credit_card(CreditCard::RecordType::kMaskedServerCard, "a123");
  test::SetCreditCardInfo(&credit_card, "Jane Doe", "1111",
                          /*expiration_month=*/"5", test::NextYear().c_str(),
                          /*billing_address_id=*/"1", /*cvc=*/u"123");
  credit_card.SetNetworkForMaskedCard(kVisaCard);
  personal_data().test_payments_data_manager().AddServerCreditCard(credit_card);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, choosing a different expiration month, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(2).set_value(u"10");
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());
}

TEST_F(CreditCardSaveManagerTest,
       DoNotOfferSaveForCardWithSameLastFour_CvcMissing) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Add a masked credit card whose `TypeAndLastFourDigits` matches what we will
  // enter below, but with a different expiration date.
  CreditCard credit_card(CreditCard::RecordType::kMaskedServerCard, "a123");
  test::SetCreditCardInfo(&credit_card, "Jane Doe", "1111",
                          /*expiration_month=*/"5", test::NextYear().c_str(),
                          /*billing_address_id=*/"1", /*cvc=*/u"123");
  credit_card.SetNetworkForMaskedCard(kVisaCard);
  personal_data().test_payments_data_manager().AddServerCreditCard(credit_card);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, choosing a different expiration month, removing CVC, and
  // submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(2).set_value(u"10");
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");

  // Local save prompt should not be shown, and upload should not be offered.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  base::HistogramTester histogram_tester;
  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());
  // The flow aborting due to missing CVC should also be logged.

  // Verify that platform-agnostic save card metric for prompt not shown is
  // logged.
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Server",
      autofill_metrics::SaveCardPromptOffer::kCvcMissingForPotentialUpdate, 1);

#if BUILDFLAG(IS_ANDROID)
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Android.Server",
      autofill_metrics::SaveCardPromptOffer::kCvcMissingForPotentialUpdate, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Android.Server."
      "WithSameLastFourButDifferentExpiration",
      autofill_metrics::SaveCardPromptOffer::kCvcMissingForPotentialUpdate, 1);
#elif BUILDFLAG(IS_IOS)
  histogram_tester.ExpectBucketCount(
      "Autofill.SaveCreditCardPromptOffer.IOS.Server.BottomSheet",
      autofill_metrics::SaveCardPromptOffer::kCvcMissingForPotentialUpdate, 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.SaveCreditCardPromptOffer.IOS.Server.BottomSheet.NumStrikes.0."
      "NoFixFlow",
      autofill_metrics::SaveCardPromptOffer::kCvcMissingForPotentialUpdate, 1);
#else  // BUILDFLAG(IS_DESKTOP)
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Desktop.Server",
      autofill_metrics::SaveCardPromptOffer::kCvcMissingForPotentialUpdate, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Desktop.Server."
      "WithSameLastFourButDifferentExpiration",
      autofill_metrics::SaveCardPromptOffer::kCvcMissingForPotentialUpdate, 1);
#endif

  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Upload.FirstShow",
      autofill_metrics::SaveCardPromptOffer::kCvcMissingForPotentialUpdate, 1);
}

TEST_F(CreditCardSaveManagerTest,
       SaveCardPromptOfferMetric_UnionPay_CvcMissing) {
  // Set up our credit card form data with a UnionPay card without CVC.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"6247130048162403");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");

  // Local save prompt should not be shown, and upload should not be offered.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardToCloud).Times(0);

  base::HistogramTester histogram_tester;
  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that platform-agnostic save card metric for prompt not shown is
  // logged.
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Upload.FirstShow",
      autofill_metrics::SaveCardPromptOffer::kCvcMissingForUnionPayUpload, 1);

#if BUILDFLAG(IS_ANDROID)
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Android.Server",
      autofill_metrics::SaveCardPromptOffer::kCvcMissingForUnionPayUpload, 1);
#elif BUILDFLAG(IS_IOS)
  histogram_tester.ExpectBucketCount(
      "Autofill.SaveCreditCardPromptOffer.IOS.Server.BottomSheet",
      autofill_metrics::SaveCardPromptOffer::kCvcMissingForUnionPayUpload, 1);
#else  // BUILDFLAG(IS_DESKTOP)
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Desktop.Server",
      autofill_metrics::SaveCardPromptOffer::kCvcMissingForUnionPayUpload, 1);
#endif
}

TEST_F(CreditCardSaveManagerTest, NothingIfNothingFound) {
  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name set
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC set

  // Submit the form and check what detected_values for an upload save would be.
  FormSubmitted(credit_card_form);
  int detected_values =
      payments_network_interface().detected_values_in_upload_details();
  EXPECT_FALSE(detected_values & CreditCardSaveManager::DetectedValue::CVC);
  EXPECT_FALSE(detected_values &
               CreditCardSaveManager::DetectedValue::CARDHOLDER_NAME);
  EXPECT_FALSE(detected_values &
               CreditCardSaveManager::DetectedValue::ADDRESS_NAME);
  EXPECT_FALSE(detected_values &
               CreditCardSaveManager::DetectedValue::POSTAL_CODE);
  EXPECT_FALSE(detected_values &
               CreditCardSaveManager::DetectedValue::COUNTRY_CODE);
  EXPECT_FALSE(
      detected_values &
      CreditCardSaveManager::DetectedValue::HAS_GOOGLE_PAYMENTS_ACCOUNT);
}

TEST_F(CreditCardSaveManagerTest, DetectCvc) {
  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name set
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  // Submit the form and ensure the detected_values for an upload save contained
  // the expected bit.
  FormSubmitted(credit_card_form);
  int expected_detected_value = CreditCardSaveManager::DetectedValue::CVC;
  EXPECT_EQ(payments_network_interface().detected_values_in_upload_details() &
                expected_detected_value,
            expected_detected_value);
}

TEST_F(CreditCardSaveManagerTest, DetectCardholderName) {
  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"John Smith");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC set

  // Submit the form and ensure the detected_values for an upload save contained
  // the expected bit.
  FormSubmitted(credit_card_form);
  int expected_detected_value =
      CreditCardSaveManager::DetectedValue::CARDHOLDER_NAME;
  EXPECT_EQ(payments_network_interface().detected_values_in_upload_details() &
                expected_detected_value,
            expected_detected_value);
}

TEST_F(CreditCardSaveManagerTest, DetectAddressName) {
  // Set up a new address profile.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(NAME_FULL, u"John Smith",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name set
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC set

  // Submit the form and ensure the detected_values for an upload save contained
  // the expected bit.
  FormSubmitted(credit_card_form);
  int expected_detected_value =
      CreditCardSaveManager::DetectedValue::ADDRESS_NAME;
  EXPECT_EQ(payments_network_interface().detected_values_in_upload_details() &
                expected_detected_value,
            expected_detected_value);
}

TEST_F(CreditCardSaveManagerTest, DetectCardholderAndAddressNameIfMatching) {
  // Set up a new address profile.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(NAME_FULL, u"John Smith",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"John Smith");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC set

  // Submit the form and ensure the detected_values for an upload save contained
  // the expected bits.
  FormSubmitted(credit_card_form);
  int expected_detected_values =
      CreditCardSaveManager::DetectedValue::CARDHOLDER_NAME |
      CreditCardSaveManager::DetectedValue::ADDRESS_NAME;
  EXPECT_EQ(payments_network_interface().detected_values_in_upload_details() &
                expected_detected_values,
            expected_detected_values);
}

TEST_F(CreditCardSaveManagerTest, DetectNoUniqueNameIfNamesConflict) {
  // Set up a new address profile.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(NAME_FULL, u"John Smith",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Miles Prower");  // Conflict!
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC set

  // Submit the form and check what detected_values for an upload save would be.
  FormSubmitted(credit_card_form);
  int detected_values =
      payments_network_interface().detected_values_in_upload_details();
  EXPECT_FALSE(detected_values &
               CreditCardSaveManager::DetectedValue::CARDHOLDER_NAME);
  EXPECT_FALSE(detected_values &
               CreditCardSaveManager::DetectedValue::ADDRESS_NAME);
}

TEST_F(CreditCardSaveManagerTest, DetectPostalCode) {
  // Set up a new address profile.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(ADDRESS_HOME_ZIP, u"94043",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name set
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC set

  // Submit the form and ensure the detected_values for an upload save contained
  // the expected bit.
  FormSubmitted(credit_card_form);
  int expected_detected_value =
      CreditCardSaveManager::DetectedValue::POSTAL_CODE;
  EXPECT_EQ(payments_network_interface().detected_values_in_upload_details() &
                expected_detected_value,
            expected_detected_value);
}

TEST_F(CreditCardSaveManagerTest, DetectNoUniquePostalCodeIfZipsConflict) {
  // Set up two new address profiles with conflicting postal codes.
  AutofillProfile profile1(AddressCountryCode("US"));
  profile1.set_guid("00000000-0000-0000-0000-000000000200");
  profile1.SetInfo(ADDRESS_HOME_ZIP, u"94043",
                   base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile1);
  AutofillProfile profile2(AddressCountryCode("US"));
  profile2.set_guid("00000000-0000-0000-0000-000000000201");
  profile2.SetInfo(ADDRESS_HOME_ZIP, u"95051",
                   base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile2);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name set
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC set

  // Submit the form and check what detected_values for an upload save would be.
  FormSubmitted(credit_card_form);
  EXPECT_FALSE(
      payments_network_interface().detected_values_in_upload_details() &
      CreditCardSaveManager::DetectedValue::POSTAL_CODE);
}

TEST_F(CreditCardSaveManagerTest, DetectAddressLine) {
  // Set up a new address profile.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(ADDRESS_HOME_LINE1, u"123 Testing St.",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name set
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC set

  // Submit the form and ensure the detected_values for an upload save contained
  // the expected bit.
  FormSubmitted(credit_card_form);
  int expected_detected_value =
      CreditCardSaveManager::DetectedValue::ADDRESS_LINE;
  EXPECT_EQ(payments_network_interface().detected_values_in_upload_details() &
                expected_detected_value,
            expected_detected_value);
}

TEST_F(CreditCardSaveManagerTest, DetectLocality) {
  // Set up a new address profile.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(ADDRESS_HOME_CITY, u"Mountain View",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name set
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC set

  // Submit the form and ensure the detected_values for an upload save contained
  // the expected bit.
  FormSubmitted(credit_card_form);
  int expected_detected_value = CreditCardSaveManager::DetectedValue::LOCALITY;
  EXPECT_EQ(payments_network_interface().detected_values_in_upload_details() &
                expected_detected_value,
            expected_detected_value);
}

TEST_F(CreditCardSaveManagerTest, DetectAdministrativeArea) {
  // Set up a new address profile.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(ADDRESS_HOME_STATE, u"California",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name set
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC set

  // Submit the form and ensure the detected_values for an upload save contained
  // the expected bit.
  FormSubmitted(credit_card_form);
  int expected_detected_value =
      CreditCardSaveManager::DetectedValue::ADMINISTRATIVE_AREA;
  EXPECT_EQ(payments_network_interface().detected_values_in_upload_details() &
                expected_detected_value,
            expected_detected_value);
}

TEST_F(CreditCardSaveManagerTest, DetectCountryCode) {
  // Set up a new address profile.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(ADDRESS_HOME_COUNTRY, u"US",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name set
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC set

  // Submit the form and ensure the detected_values for an upload save contained
  // the expected bit.
  FormSubmitted(credit_card_form);
  int expected_detected_value =
      CreditCardSaveManager::DetectedValue::COUNTRY_CODE;
  EXPECT_EQ(payments_network_interface().detected_values_in_upload_details() &
                expected_detected_value,
            expected_detected_value);
}

TEST_F(CreditCardSaveManagerTest, DetectHasGooglePaymentAccount) {
  // Set the billing_customer_number to designate existence of a Payments
  // account.
  personal_data().test_payments_data_manager().SetPaymentsCustomerData(
      std::make_unique<PaymentsCustomerData>(/*customer_id=*/"123456"));

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name set
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC set

  // Submit the form and ensure the detected_values for an upload save contained
  // the expected bit.
  FormSubmitted(credit_card_form);
  int expected_detected_value =
      CreditCardSaveManager::DetectedValue::HAS_GOOGLE_PAYMENTS_ACCOUNT;
  EXPECT_EQ(payments_network_interface().detected_values_in_upload_details() &
                expected_detected_value,
            expected_detected_value);
}

TEST_F(CreditCardSaveManagerTest, DetectEverythingAtOnce) {
  // Set up a new address profile.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(NAME_FULL, u"John Smith",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_LINE1, u"123 Testing St.",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_CITY, u"Mountain View",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_STATE, u"California",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_ZIP, u"94043",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"John Smith");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  // Submit the form and ensure the detected_values for an upload save contained
  // the expected bits.
  FormSubmitted(credit_card_form);
  int expected_detected_values =
      CreditCardSaveManager::DetectedValue::CVC |
      CreditCardSaveManager::DetectedValue::CARDHOLDER_NAME |
      CreditCardSaveManager::DetectedValue::ADDRESS_NAME |
      CreditCardSaveManager::DetectedValue::ADDRESS_LINE |
      CreditCardSaveManager::DetectedValue::LOCALITY |
      CreditCardSaveManager::DetectedValue::ADMINISTRATIVE_AREA |
      CreditCardSaveManager::DetectedValue::POSTAL_CODE |
      CreditCardSaveManager::DetectedValue::COUNTRY_CODE;
  EXPECT_EQ(payments_network_interface().detected_values_in_upload_details() &
                expected_detected_values,
            expected_detected_values);
}

TEST_F(CreditCardSaveManagerTest, DetectSubsetOfPossibleFields) {
  // Set up a new address profile, taking out address line and state.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(NAME_FULL, u"John Smith",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_CITY, u"Mountain View",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_ZIP, u"94043",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Miles Prower");  // Conflict!
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  // Submit the form and ensure the detected_values for an upload save contained
  // the expected bits.
  FormSubmitted(credit_card_form);
  int expected_detected_values =
      CreditCardSaveManager::DetectedValue::CVC |
      CreditCardSaveManager::DetectedValue::LOCALITY |
      CreditCardSaveManager::DetectedValue::POSTAL_CODE |
      CreditCardSaveManager::DetectedValue::COUNTRY_CODE;
  EXPECT_EQ(payments_network_interface().detected_values_in_upload_details() &
                expected_detected_values,
            expected_detected_values);
}

// This test checks that ADDRESS_LINE, LOCALITY, ADMINISTRATIVE_AREA, and
// COUNTRY_CODE don't care about possible conflicts or consistency and are
// populated if even one address profile contains it.
TEST_F(CreditCardSaveManagerTest, DetectAddressComponentsAcrossProfiles) {
  // Set up four new address profiles, each with a different address component.
  AutofillProfile profile1(AddressCountryCode("US"));
  profile1.set_guid("00000000-0000-0000-0000-000000000200");
  profile1.SetInfo(ADDRESS_HOME_LINE1, u"123 Testing St.",
                   base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile1);
  AutofillProfile profile2(AddressCountryCode("US"));
  profile2.set_guid("00000000-0000-0000-0000-000000000201");
  profile2.SetInfo(ADDRESS_HOME_CITY, u"Mountain View",
                   base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile2);
  AutofillProfile profile3(AddressCountryCode("US"));
  profile3.set_guid("00000000-0000-0000-0000-000000000202");
  profile3.SetInfo(ADDRESS_HOME_STATE, u"California",
                   base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile3);
  AutofillProfile profile4(AddressCountryCode("US"));
  profile4.set_guid("00000000-0000-0000-0000-000000000203");
  profile4.SetInfo(ADDRESS_HOME_COUNTRY, u"US",
                   base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile4);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name set
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC set

  // Submit the form and ensure the detected_values for an upload save contained
  // the expected bits.
  FormSubmitted(credit_card_form);
  int expected_detected_values =
      CreditCardSaveManager::DetectedValue::ADDRESS_LINE |
      CreditCardSaveManager::DetectedValue::LOCALITY |
      CreditCardSaveManager::DetectedValue::ADMINISTRATIVE_AREA |
      CreditCardSaveManager::DetectedValue::COUNTRY_CODE;
  EXPECT_EQ(payments_network_interface().detected_values_in_upload_details() &
                expected_detected_values,
            expected_detected_values);
}

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_LogAdditionalErrorsWithUploadDetailsFailure) {
  // Anything other than "en-US" will cause GetUploadDetails to return a failure
  // response.
  autofill_client().set_app_locale(base::i18n::GetKnownLanguageTag("pt-BR"));

  // Set up a new address profile without a name or postal code.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(ADDRESS_HOME_LINE1, u"123 Testing St.",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_CITY, u"Mountain View",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_STATE, u"California",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name!
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC!

  base::HistogramTester histogram_tester;
  FormSubmitted(credit_card_form);

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::UPLOAD_NOT_OFFERED_GET_UPLOAD_DETAILS_FAILED);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::UPLOAD_NOT_OFFERED_NO_NAME);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::UPLOAD_NOT_OFFERED_NO_ZIP_CODE);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::CVC_VALUE_NOT_FOUND);
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  // Verify that the correct UKM was logged.
  int upload_decision =
      autofill_metrics::UPLOAD_NOT_OFFERED_GET_UPLOAD_DETAILS_FAILED |
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_NAME |
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_ZIP_CODE |
      autofill_metrics::CVC_VALUE_NOT_FOUND |
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME;
  ExpectMetric(UkmCardUploadDecisionType::kUploadDecisionName,
               UkmCardUploadDecisionType::kEntryName, upload_decision,
               1 /* expected_num_matching_entries */);
}
#endif

TEST_F(
    CreditCardSaveManagerTest,
    UploadCreditCard_ShouldOfferLocalSaveIfEverythingDetectedAndPaymentsDeclines) {
  // Anything other than "en-US" will cause GetUploadDetails to return a failure
  // response.
  autofill_client().set_app_locale(base::i18n::GetKnownLanguageTag("pt-BR"));

  // Set up a new address profile.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(NAME_FULL, u"John Smith",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_LINE1, u"123 Testing St.",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_CITY, u"Mountain View",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_STATE, u"California",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_ZIP, u"94043",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"John Smith");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // Because Payments rejects the offer to upload save but CVC + name + address
  // were all found, the local save prompt should be shown instead of the upload
  // prompt.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());
}

TEST_F(
    CreditCardSaveManagerTest,
    UploadCreditCard_ShouldNotOfferLocalSaveIfSomethingNotDetectedAndPaymentsDeclines) {
  // Anything other than "en-US" will cause GetUploadDetails to return a failure
  // response.
  autofill_client().set_app_locale(base::i18n::GetKnownLanguageTag("pt-BR"));

  // Set up a new address profile without a name or postal code.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(ADDRESS_HOME_LINE1, u"123 Testing St.",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_CITY, u"Mountain View",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_STATE, u"California",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name!
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC!

  base::HistogramTester histogram_tester;

  // Because Payments rejects the offer to upload save but not all of CVC + name
  // + address were detected, the local save prompt should not be shown either.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());
}

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_PaymentsDecidesOfferToSaveIfNoCvc) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC!

  base::HistogramTester histogram_tester;

  // Payments should be asked whether upload save can be offered.
  // (Unit tests assume they reply yes and save is successful.)
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::CVC_VALUE_NOT_FOUND);
  // Verify that the correct UKM was logged.
  ExpectMetric(
      UkmCardUploadDecisionType::kUploadDecisionName,
      UkmCardUploadDecisionType::kEntryName,
      autofill_metrics::UPLOAD_OFFERED | autofill_metrics::CVC_VALUE_NOT_FOUND,
      1 /* expected_num_matching_entries */);
}
#endif

// Tests that if credit card form is submitted with a missing cardholder name,
// `Save` is offered and the cardholder name is requested. The card is uploaded
// on providing the name.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_PaymentsDecidesOfferToSaveIfNoName) {
  // Add a profile without a name to the PersonalDataManager.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.SetRawInfo(ADDRESS_HOME_ZIP, u"77401");
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name!
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // Payments should be asked whether upload save can be offered.
  // (Unit tests assume they reply yes and save is successful.)
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a cardholder name, to be used as an user provided name for cardholder
  // name fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.cardholder_name = u"Chrome User";

  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::UPLOAD_NOT_OFFERED_NO_NAME);
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  // Verify that the correct UKM was logged.
  int upload_decision =
      autofill_metrics::UPLOAD_OFFERED |
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_NAME |
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME;
  ExpectMetric(UkmCardUploadDecisionType::kUploadDecisionName,
               UkmCardUploadDecisionType::kEntryName, upload_decision,
               1 /* expected_num_matching_entries */);

  // Verify the card details in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_NAME_FULL, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.cardholder_name);
}

// Tests that if credit card form is submitted with a conflicting cardholder
// name, `Save` is offered and the cardholder name is requested. The card is
// uploaded on providing the name.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_PaymentsDecidesOfferToSaveIfConflictingNames) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Miles Prower");  // Conflict!
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // Payments should be asked whether upload save can be offered.
  // (Unit tests assume they reply yes and save is successful.)
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a cardholder name. Represents an user provided name for cardholder name
  // fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.cardholder_name = u"Chrome User";

  SetCardDetailsForFixFlow(user_provided_details);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(
      histogram_tester, autofill_metrics::UPLOAD_NOT_OFFERED_CONFLICTING_NAMES);
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  // Verify that the correct UKM was logged.
  int upload_decision =
      autofill_metrics::UPLOAD_OFFERED |
      autofill_metrics::UPLOAD_NOT_OFFERED_CONFLICTING_NAMES |
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME;
  ExpectMetric(UkmCardUploadDecisionType::kUploadDecisionName,
               UkmCardUploadDecisionType::kEntryName, upload_decision,
               1 /* expected_num_matching_entries */);

  // Verify the cardholder name in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_NAME_FULL, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.cardholder_name);
}

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_PaymentsDecidesOfferToSaveIfNoZip) {
  // Set up a new address profile without a postal code.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(NAME_FULL, u"Jane Doe",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_LINE1, u"123 Testing St.",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_CITY, u"Mountain View",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_STATE, u"California",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // Payments should be asked whether upload save can be offered.
  // (Unit tests assume they reply yes and save is successful.)
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::UPLOAD_NOT_OFFERED_NO_ZIP_CODE);
  // Verify that the correct UKM was logged.
  ExpectMetric(UkmCardUploadDecisionType::kUploadDecisionName,
               UkmCardUploadDecisionType::kEntryName,
               autofill_metrics::UPLOAD_OFFERED |
                   autofill_metrics::UPLOAD_NOT_OFFERED_NO_ZIP_CODE,
               1 /* expected_num_matching_entries */);
}
#endif

// TODO(crbug.com/40710040): Create an equivalent test for iOS, or skip
// permanently if the test doesn't apply to iOS flow.
#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_PaymentsDecidesOfferToSaveIfConflictingZips) {
  // Set up two new address profiles with conflicting postal codes.
  AutofillProfile profile1(AddressCountryCode("US"));
  profile1.set_guid("00000000-0000-0000-0000-000000000200");
  profile1.SetInfo(NAME_FULL, u"Jane Doe",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile1.SetInfo(ADDRESS_HOME_LINE1, u"123 Testing St.",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile1.SetInfo(ADDRESS_HOME_CITY, u"Mountain View",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile1.SetInfo(ADDRESS_HOME_STATE, u"California",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile1.SetInfo(ADDRESS_HOME_ZIP, u"94043",
                   base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile1);
  AutofillProfile profile2(AddressCountryCode("US"));
  profile2.set_guid("00000000-0000-0000-0000-000000000201");
  profile2.SetInfo(NAME_FULL, u"Jane Doe",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile2.SetInfo(ADDRESS_HOME_LINE1, u"234 Other Place",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile2.SetInfo(ADDRESS_HOME_CITY, u"Fake City",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile2.SetInfo(ADDRESS_HOME_STATE, u"Stateland",
                   base::i18n::GetKnownLanguageTag("en-US"));
  profile2.SetInfo(ADDRESS_HOME_ZIP, u"12345",
                   base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile2);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // Payments should be asked whether upload save can be offered.
  // (Unit tests assume they reply yes and save is successful.)
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(
      histogram_tester, autofill_metrics::UPLOAD_NOT_OFFERED_CONFLICTING_ZIPS);
  // Verify that the correct UKM was logged.
  ExpectMetric(UkmCardUploadDecisionType::kUploadDecisionName,
               UkmCardUploadDecisionType::kEntryName,
               autofill_metrics::UPLOAD_OFFERED |
                   autofill_metrics::UPLOAD_NOT_OFFERED_CONFLICTING_ZIPS,
               1 /* expected_num_matching_entries */);
}
#endif

// Tests that if credit card form is submitted with a missing cardholder name,
// `Save` is offered and the cardholder name is requested. The card is uploaded
// on providing the name.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_PaymentsDecidesOfferToSaveIfNothingFound) {
  // Set up a new address profile without a name or postal code.
  AutofillProfile profile(AddressCountryCode("US"));
  profile.set_guid("00000000-0000-0000-0000-000000000200");
  profile.SetInfo(ADDRESS_HOME_LINE1, u"123 Testing St.",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_CITY, u"Mountain View",
                  base::i18n::GetKnownLanguageTag("en-US"));
  profile.SetInfo(ADDRESS_HOME_STATE, u"California",
                  base::i18n::GetKnownLanguageTag("en-US"));
  personal_data().address_data_manager().AddProfile(profile);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"");  // No name!
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"");  // No CVC!

  base::HistogramTester histogram_tester;

  // Payments should be asked whether upload save can be offered.
  // (Unit tests assume they reply yes and save is successful.)
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  // Set a cardholder name. Represents an user provided name for fix flow.
  UserProvidedCardDetails user_provided_details;
  user_provided_details.cardholder_name = u"Chrome User";

  SetCardDetailsForFixFlow(user_provided_details);
  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(histogram_tester, autofill_metrics::UPLOAD_OFFERED);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::CVC_VALUE_NOT_FOUND);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::UPLOAD_NOT_OFFERED_NO_NAME);
  ExpectCardUploadDecision(histogram_tester,
                           autofill_metrics::UPLOAD_NOT_OFFERED_NO_ZIP_CODE);
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME);
  // Verify that the correct UKM was logged.
  int upload_decision =
      autofill_metrics::UPLOAD_OFFERED | autofill_metrics::CVC_VALUE_NOT_FOUND |
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_NAME |
      autofill_metrics::UPLOAD_NOT_OFFERED_NO_ZIP_CODE |
      autofill_metrics::USER_REQUESTED_TO_PROVIDE_CARDHOLDER_NAME;
  ExpectMetric(UkmCardUploadDecisionType::kUploadDecisionName,
               UkmCardUploadDecisionType::kEntryName, upload_decision,
               1 /* expected_num_matching_entries */);

  // Verify the cardholder name in `UploadRequest` matches the one in
  // `UserProvidedCardDetails`.
  EXPECT_EQ(
      credit_card_save_manager().upload_request()->card.GetInfo(
          CREDIT_CARD_NAME_FULL, base::i18n::GetKnownLanguageTag("en-US")),
      user_provided_details.cardholder_name);
}

TEST_F(CreditCardSaveManagerTest, UploadCreditCard_UploadOfLocalCard) {
  // Add a local credit card whose |TypeAndLastFourDigits| matches what we will
  // enter below.
  CreditCard local_card;
  test::SetCreditCardInfo(&local_card, "Jane Doe", "4111111111111111",
                          test::NextMonth().c_str(), test::NextYear().c_str(),
                          "1");
  local_card.set_record_type(CreditCard::RecordType::kLocalCard);
  personal_data().payments_data_manager().AddCreditCard(local_card);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that metrics noted it was an existing local card for which credit
  // card upload was offered and accepted.
  histogram_tester.ExpectUniqueSample(
      "Autofill.UploadOfferedCardOrigin",
      AutofillMetrics::OFFERING_UPLOAD_OF_LOCAL_CARD, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.UploadAcceptedCardOrigin",
      AutofillMetrics::USER_ACCEPTED_UPLOAD_OF_LOCAL_CARD, 1);
}

TEST_F(CreditCardSaveManagerTest, UploadCreditCard_UploadOfNewCard) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that metrics noted it was a brand new card for which credit card
  // upload was offered and accepted.
  histogram_tester.ExpectUniqueSample(
      "Autofill.UploadOfferedCardOrigin",
      AutofillMetrics::OFFERING_UPLOAD_OF_NEW_CARD, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.UploadAcceptedCardOrigin",
      AutofillMetrics::USER_ACCEPTED_UPLOAD_OF_NEW_CARD, 1);
}

// This test ensures that if offer-to-upload is denied by Google Payments, local
// save is not offered if the card is already a local card.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_DenyingUploadOfLocalCardShouldNotOfferLocalSave) {
  // Anything other than "en-US" will cause GetUploadDetails to return a failure
  // response.
  autofill_client().set_app_locale(base::i18n::GetKnownLanguageTag("pt-BR"));

  // Add a local credit card whose |TypeAndLastFourDigits| matches what we will
  // enter below.
  CreditCard local_card;
  test::SetCreditCardInfo(&local_card, "Jane Doe", "4111111111111111",
                          test::NextMonth().c_str(), test::NextYear().c_str(),
                          "1");
  local_card.set_record_type(CreditCard::RecordType::kLocalCard);
  personal_data().payments_data_manager().AddCreditCard(local_card);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // Neither local or upload save should be offered in this case.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that metrics noted it was an existing local card for which credit
  // card upload was offered and accepted.
  histogram_tester.ExpectTotalCount("Autofill.UploadOfferedCardOrigin", 0);
  histogram_tester.ExpectTotalCount("Autofill.UploadAcceptedCardOrigin", 0);
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
// Android is skipped because the show email client behavior signal is always
// sent.
// CVC storage isn't launched on iOS, so this test is skipped.

TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_VerifyCvcStorageIsPresentInClientBehaviorSignals) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeature(features::kAutofillEnableWalletBrandingV2);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  // Confirm that upload happened and that no experiment flag state was sent in
  // the request.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());
  EXPECT_THAT(payments_network_interface().client_behavior_signals_in_request(),
              UnorderedElementsAre(
                  ClientBehaviorConstants::kShowAccountEmailInLegalMessage,
                  ClientBehaviorConstants::kOfferingToSaveCvc));
}

TEST_F(
    CreditCardSaveManagerTest,
    UploadCreditCard_VerifyCvcStorageIsPresentInClientBehaviorSignals_WalletBrandingV2Disabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillEnableWalletBrandingV2);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  // Confirm that upload happened and that no experiment flag state was sent in
  // the request.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());
  EXPECT_THAT(
      payments_network_interface().client_behavior_signals_in_request(),
      UnorderedElementsAre(ClientBehaviorConstants::kOfferingToSaveCvc));
}

#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_ShouldAddBillableServiceNumberInRequest) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  // Confirm that the preflight request contained
  // kUploadPaymentMethodBillableServiceNumber in the request.
  FormSubmitted(credit_card_form);
  EXPECT_EQ(payments_network_interface().billable_service_number_in_request(),
            payments::kUploadPaymentMethodBillableServiceNumber);
}

TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_ShouldAddBillingCustomerNumberInRequest) {
  // Set the billing_customer_number to designate existence of a Payments
  // account.
  personal_data().test_payments_data_manager().SetPaymentsCustomerData(
      std::make_unique<PaymentsCustomerData>(/*customer_id=*/"123456"));

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  // Confirm that the preflight request contained billing customer number in the
  // request.
  FormSubmitted(credit_card_form);
  EXPECT_EQ(payments_network_interface().billing_customer_number_in_request(),
            123456L);
}

TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_ShouldAddUploadCardSourceInRequest) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));
  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  // Confirm that the preflight request contained the correct UploadCardSource.
  FormSubmitted(credit_card_form);
  EXPECT_EQ(payments_network_interface().upload_card_source_in_request(),
            payments::UploadCardSource::kUpstreamCheckoutFlow);
}

// Tests that a card with some strikes (but not max strikes) should still show
// the save bubble/infobar.
TEST_F(CreditCardSaveManagerTest,
       LocallySaveCreditCard_NotEnoughStrikesStillShowsOfferToSave) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillUpstreamEnforceStrikeDelay};

  credit_card_save_manager().SetCreditCardUploadEnabled(false);
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Add a single strike for the card to be added and advance the required delay
  // time.
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 1);
  task_environment_.FastForwardBy(
      credit_card_save_strike_database.GetRequiredDelaySinceLastStrike()
          .value());

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;
  // Verify that the offer-to-save bubble was still shown because the card did
  // not have too many strikes.
  payments_autofill_client().ExpectLocalSaveWithPromptShown(true);
  FormSubmitted(credit_card_form);
  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that histogram for local save card prompt shown is logged.
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Local",
      autofill_metrics::SaveCardPromptOffer::kShown, 1);

  // Verify that histogram entry for card save not offered due to max strikes is
  // not logged.
  histogram_tester.ExpectTotalCount(
      "Autofill.StrikeDatabase.CreditCardSaveNotOfferedDueToMaxStrikes", 0);
}

// Tests that a card with some strikes (but not max strikes) should still show
// the save bubble/infobar.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_NotEnoughStrikesStillShowsOfferToSave) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillUpstreamEnforceStrikeDelay};

  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Add a single strike for the card to be added and advance the required delay
  // time.
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 1);
  task_environment_.FastForwardBy(
      credit_card_save_strike_database.GetRequiredDelaySinceLastStrike()
          .value());

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);
  // Verify that the offer-to-save bubble was still shown because the card did
  // not have too many strikes.
  payments_autofill_client().ExpectCloudSaveWithPromptShown(true);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that histogram for server save card prompt shown is logged.
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Server",
      autofill_metrics::SaveCardPromptOffer::kShown, 1);

  // Verify that histogram entry for card save not offered due to max strikes is
  // not logged.
  histogram_tester.ExpectTotalCount(
      "Autofill.StrikeDatabase.CreditCardSaveNotOfferedDueToMaxStrikes", 0);
}

// Tests that a card with some strikes (but not max strikes) should still show
// the save bubble/infobar, ignoring required delays when the flag is off.
TEST_F(
    CreditCardSaveManagerTest,
    LocallySaveCreditCard_NotEnoughStrikesStillShowsOfferToSave_DelayFlagOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillUpstreamEnforceStrikeDelay);

  credit_card_save_manager().SetCreditCardUploadEnabled(false);
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Add a single strike for the card to be added.
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 1);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;
  // Verify that the offer-to-save bubble was still shown because the card did
  // not have too many strikes.
  payments_autofill_client().ExpectLocalSaveWithPromptShown(true);
  FormSubmitted(credit_card_form);
  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that histogram for local save card prompt shown is logged.
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Local",
      autofill_metrics::SaveCardPromptOffer::kShown, 1);

  // Verify that histogram entry for card save not offered due to max strikes is
  // not logged.
  histogram_tester.ExpectTotalCount(
      "Autofill.StrikeDatabase.CreditCardSaveNotOfferedDueToMaxStrikes", 0);
}

// Tests that a card with some strikes (but not max strikes) should still show
// the save bubble/infobar, ignoring required delays when the flag is off.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_NotEnoughStrikesStillShowsOfferToSave_DelayFlagOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillUpstreamEnforceStrikeDelay);

  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Add a single strike for the card to be added.
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 1);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);
  // Verify that the offer-to-save bubble was still shown because the card did
  // not have too many strikes.
  payments_autofill_client().ExpectCloudSaveWithPromptShown(true);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that histogram for server save card prompt shown is logged.
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Server",
      autofill_metrics::SaveCardPromptOffer::kShown, 1);

  // Verify that histogram entry for card save not offered due to max strikes is
  // not logged.
  histogram_tester.ExpectTotalCount(
      "Autofill.StrikeDatabase.CreditCardSaveNotOfferedDueToMaxStrikes", 0);
}

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
// Tests that a card with max strikes does not offer save on mobile at all.
TEST_F(CreditCardSaveManagerTest,
       LocallySaveCreditCard_MaxStrikesDisallowsSave) {
  credit_card_save_manager().SetCreditCardUploadEnabled(false);
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Max out strikes for the card to be added.
  credit_card_save_strike_database.AddStrike("1111");
  credit_card_save_strike_database.AddStrike("1111");
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 3);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // No form of credit card save should be shown.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries for card save not offered due to
  // max strikes were logged.
  histogram_tester.ExpectBucketCount(
      "Autofill.StrikeDatabase.CreditCardSaveNotOfferedDueToMaxStrikes",
      AutofillMetrics::SaveTypeMetric::LOCAL, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Local",
      autofill_metrics::SaveCardPromptOffer::kNotShownMaxStrikesReached, 1);

#if BUILDFLAG(IS_ANDROID)
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Android.Local",
      autofill_metrics::SaveCardPromptOffer::kNotShownMaxStrikesReached, 1);
#else
  histogram_tester.ExpectBucketCount(
      "Autofill.SaveCreditCardPromptOffer.IOS.Local.Banner",
      autofill_metrics::SaveCardPromptOffer::kNotShownMaxStrikesReached, 1);
#endif
}

// Tests that a card with max strikes does not offer save on mobile at all.
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_MaxStrikesDisallowsSave) {
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Max out strikes for the card to be added.
  credit_card_save_strike_database.AddStrike("1111");
  credit_card_save_strike_database.AddStrike("1111");
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 3);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // No form of credit card save should be shown.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries for card save not offered due to
  // max strikes were logged.
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::UPLOAD_NOT_OFFERED_MAX_STRIKES_ON_MOBILE);
  histogram_tester.ExpectBucketCount(
      "Autofill.StrikeDatabase.CreditCardSaveNotOfferedDueToMaxStrikes",
      AutofillMetrics::SaveTypeMetric::SERVER, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Server",
      autofill_metrics::SaveCardPromptOffer::kNotShownMaxStrikesReached, 1);
#if BUILDFLAG(IS_ANDROID)
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Android.Server",
      autofill_metrics::SaveCardPromptOffer::kNotShownMaxStrikesReached, 1);
#else
  histogram_tester.ExpectBucketCount(
      "Autofill.SaveCreditCardPromptOffer.IOS.Server.Banner",
      autofill_metrics::SaveCardPromptOffer::kNotShownMaxStrikesReached, 1);
#endif
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(
      autofill_metrics::UPLOAD_NOT_OFFERED_MAX_STRIKES_ON_MOBILE);
}

// Tests that a card that gets a strike does not offer save on mobile at all as
// long as the required delay has not passed.
TEST_F(CreditCardSaveManagerTest,
       LocallySaveCreditCard_RequiredDelayNotPassedDoesNotOfferToSave) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillUpstreamEnforceStrikeDelay};

  credit_card_save_manager().SetCreditCardUploadEnabled(false);
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Add a single strike for the card to be added, but do not advance the clock.
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 1);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // No form of credit card save should be shown.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries for card save not offered due to
  // required delay not passed were logged.
  histogram_tester.ExpectBucketCount(
      "Autofill.StrikeDatabase.CreditCardSaveNotOfferedDueToMaxStrikes",
      AutofillMetrics::SaveTypeMetric::LOCAL, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Local",
      autofill_metrics::SaveCardPromptOffer::kNotShownRequiredDelay, 1);

#if BUILDFLAG(IS_ANDROID)
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Android.Local",
      autofill_metrics::SaveCardPromptOffer::kNotShownRequiredDelay, 1);
#else
  histogram_tester.ExpectBucketCount(
      "Autofill.SaveCreditCardPromptOffer.IOS.Local.Banner",
      autofill_metrics::SaveCardPromptOffer::kNotShownRequiredDelay, 1);
#endif
}

// Tests that a card that gets a strike does not show the save bubble/infobar as
// long as the required delay has not passed.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_RequiredDelayNotPassedDoesNotOfferToSave) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillUpstreamEnforceStrikeDelay};

  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Add a single strike for the card to be added, but do not advance the clock.
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 1);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  // No form of credit card save should be shown.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries for card save not offered due to
  // required delay not passed were logged.
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::UPLOAD_NOT_OFFERED_MAX_STRIKES_ON_MOBILE);
  histogram_tester.ExpectBucketCount(
      "Autofill.StrikeDatabase.CreditCardSaveNotOfferedDueToMaxStrikes",
      AutofillMetrics::SaveTypeMetric::SERVER, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Server",
      autofill_metrics::SaveCardPromptOffer::kNotShownRequiredDelay, 1);
#if BUILDFLAG(IS_ANDROID)
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Android.Server",
      autofill_metrics::SaveCardPromptOffer::kNotShownRequiredDelay, 1);
#else
  histogram_tester.ExpectBucketCount(
      "Autofill.SaveCreditCardPromptOffer.IOS.Server.Banner",
      autofill_metrics::SaveCardPromptOffer::kNotShownRequiredDelay, 1);
#endif
  // Verify that the correct UKM was logged.
  ExpectCardUploadDecisionUkm(
      autofill_metrics::UPLOAD_NOT_OFFERED_MAX_STRIKES_ON_MOBILE);
}

#if !BUILDFLAG(IS_IOS)
TEST_F(CreditCardSaveManagerTest,
       SaveCreditCard_RequestingMissingData_MaxStrikesDisallowsSave) {
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Max out strikes for the card to be added.
  credit_card_save_strike_database.AddStrike("1111");
  credit_card_save_strike_database.AddStrike("1111");
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 3);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the credit card data without expiration month, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(2).set_value(u"");
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries for card save not offered due to
  // max strikes were logged.
  histogram_tester.ExpectBucketCount(
      "Autofill.StrikeDatabase.CreditCardSaveNotOfferedDueToMaxStrikes",
      AutofillMetrics::SaveTypeMetric::SERVER, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Server",
      autofill_metrics::SaveCardPromptOffer::kNotShownMaxStrikesReached, 1);

  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Android.Server",
      autofill_metrics::SaveCardPromptOffer::kNotShownMaxStrikesReached, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Android.Server."
      "RequestingExpirationDate",
      autofill_metrics::SaveCardPromptOffer::kNotShownMaxStrikesReached, 1);
}
#endif

#else  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
// Tests that a card with max strikes should still offer to save on Desktop via
// the omnibox icon, but that the offer-to-save bubble itself is not shown.
TEST_F(CreditCardSaveManagerTest,
       LocallySaveCreditCard_MaxStrikesStillAllowsSave) {
  credit_card_save_manager().SetCreditCardUploadEnabled(false);
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Max out strikes for the card to be added.
  credit_card_save_strike_database.AddStrike("1111");
  credit_card_save_strike_database.AddStrike("1111");
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 3);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;
  // Verify that the offer-to-save bubble was not shown because the card had too
  // many strikes.
  payments_autofill_client().ExpectLocalSaveWithPromptShown(false);
  FormSubmitted(credit_card_form);
  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries for card save not offered due to
  // max strikes were logged.
  histogram_tester.ExpectBucketCount(
      "Autofill.StrikeDatabase.CreditCardSaveNotOfferedDueToMaxStrikes",
      AutofillMetrics::SaveTypeMetric::LOCAL, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Local",
      autofill_metrics::SaveCardPromptOffer::kNotShownMaxStrikesReached, 1);
}

// Tests that a card with max strikes should still offer to save on Desktop via
// the omnibox icon, but that the offer-to-save bubble itself is not shown.
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_MaxStrikesStillAllowsSave) {
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Max out strikes for the card to be added.
  credit_card_save_strike_database.AddStrike("1111");
  credit_card_save_strike_database.AddStrike("1111");
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 3);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);
  // Verify that the offer-to-save bubble was not shown because the card had too
  // many strikes.
  payments_autofill_client().ExpectCloudSaveWithPromptShown(false);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries for card save not offered due to
  // max strikes were logged.
  histogram_tester.ExpectBucketCount(
      "Autofill.StrikeDatabase.CreditCardSaveNotOfferedDueToMaxStrikes",
      AutofillMetrics::SaveTypeMetric::SERVER, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Server",
      autofill_metrics::SaveCardPromptOffer::kNotShownMaxStrikesReached, 1);
}

// Tests that a card that hasn't met the required delay should still offer to
// save on Desktop via the omnibox icon, but that the offer-to-save bubble
// itself is not shown.
TEST_F(CreditCardSaveManagerTest,
       LocallySaveCreditCard_RequiredDelayNotPassedStillAllowsSave) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillUpstreamEnforceStrikeDelay};

  credit_card_save_manager().SetCreditCardUploadEnabled(false);
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Add a single strike for the card to be added, but do not advance the clock.
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 1);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;
  // Verify that the offer-to-save bubble was not shown because the card had too
  // many strikes.
  payments_autofill_client().ExpectLocalSaveWithPromptShown(false);
  FormSubmitted(credit_card_form);
  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries for card save not offered due to
  // required delay not passed were logged.
  histogram_tester.ExpectBucketCount(
      "Autofill.StrikeDatabase.CreditCardSaveNotOfferedDueToMaxStrikes",
      AutofillMetrics::SaveTypeMetric::LOCAL, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Local",
      autofill_metrics::SaveCardPromptOffer::kNotShownRequiredDelay, 1);
}

// Tests that a card that hasn't met the required delay should still offer to
// save on Desktop via the omnibox icon, but that the offer-to-save bubble
// itself is not shown.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_RequiredDelayNotPassedStillAllowsSave) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillUpstreamEnforceStrikeDelay};

  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Add a single strike for the card to be added, but do not advance the clock.
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 1);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);
  // Verify that the offer-to-save bubble was not shown because the card had too
  // many strikes.
  payments_autofill_client().ExpectCloudSaveWithPromptShown(false);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that the correct histogram entries for card save not offered due to
  // required delay not passed were logged.
  histogram_tester.ExpectBucketCount(
      "Autofill.StrikeDatabase.CreditCardSaveNotOfferedDueToMaxStrikes",
      AutofillMetrics::SaveTypeMetric::SERVER, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptOffer.Server",
      autofill_metrics::SaveCardPromptOffer::kNotShownRequiredDelay, 1);
}
#endif

class UpstreamStrikeDelayTest : public CreditCardSaveManagerTest,
                                public testing::WithParamInterface<int> {
 public:
  void SetUp() override {
    CreditCardSaveManagerTest::SetUp();
    feature_list_.InitAndEnableFeatureWithParameters(
        features::kAutofillUpstreamEnforceStrikeDelay,
        {{"autofill_upstream_enforce_strike_delay_days",
          base::NumberToString(GetParam())}});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(UpstreamStrikeDelayTest, StrikeDelay) {
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());
  EXPECT_EQ(base::Days(GetParam()),
            credit_card_save_strike_database.GetRequiredDelaySinceLastStrike()
                .value());
}

INSTANTIATE_TEST_SUITE_P(CreditCardSaveManagerTest,
                         UpstreamStrikeDelayTest,
                         testing::Values(1, 3, 7));

// Tests that adding a card clears all strikes for that card.
TEST_F(CreditCardSaveManagerTest, LocallySaveCreditCard_ClearStrikesOnAdd) {
  credit_card_save_manager().SetCreditCardUploadEnabled(false);
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Add two strikes for the card to be added.
  credit_card_save_strike_database.AddStrike("1111");
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 2);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that adding the card reset the strike count for that card.
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 0);
}

TEST_F(CreditCardSaveManagerTest, LocallySaveCreditCard_WithCvc_PrefOn) {
  // On iOS WebView, save with cvc is not enabled.
  autofill_client().set_is_cvc_saving_supported(true);
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(), true);
  credit_card_save_manager().SetCreditCardUploadEnabled(false);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());
  EXPECT_EQ(
      personal_data().payments_data_manager().GetLocalCreditCards().size(), 1u);
  EXPECT_EQ(personal_data()
                .payments_data_manager()
                .GetLocalCreditCards()
                .front()
                ->cvc(),
            u"123");
}

TEST_F(CreditCardSaveManagerTest, LocallySaveCreditCard_WithCvc_PrefOff) {
  // On iOS WebView, save with cvc is not enabled.
  autofill_client().set_is_cvc_saving_supported(true);
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(), false);
  credit_card_save_manager().SetCreditCardUploadEnabled(false);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());
  EXPECT_EQ(
      personal_data().payments_data_manager().GetLocalCreditCards().size(), 1u);
  EXPECT_EQ(personal_data()
                .payments_data_manager()
                .GetLocalCreditCards()
                .front()
                ->cvc(),
            u"");
}

#if BUILDFLAG(IS_IOS)
// Verify CVC is not saved in iOS WebView, even when the pref is on.
TEST_F(CreditCardSaveManagerTest,
       LocallySaveCreditCard_WithCvc_PrefOn_UnsupportedClient) {
  // Simulate the iOS WebView context.
  autofill_client().set_is_cvc_saving_supported(false);
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(), true);
  credit_card_save_manager().SetCreditCardUploadEnabled(false);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());
  EXPECT_EQ(
      personal_data().payments_data_manager().GetLocalCreditCards().size(), 1u);
  // CVC should be empty because it should have been cleared for iOS WebView.
  EXPECT_EQ(personal_data()
                .payments_data_manager()
                .GetLocalCreditCards()
                .front()
                ->cvc(),
            u"");
}
#endif

// Tests that adding a card clears all strikes for that card.
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_ClearStrikesOnAdd) {
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Add two strikes for the card to be added.
  credit_card_save_strike_database.AddStrike("1111");
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 2);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that adding the card reset the strike count for that card.
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 0);
}

// Tests that adding a card clears all strikes for that card.
TEST_F(CreditCardSaveManagerTest, LocallySaveCreditCard_NumStrikesLoggedOnAdd) {
  credit_card_save_manager().SetCreditCardUploadEnabled(false);

  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Add two strikes for the card to be added.
  credit_card_save_strike_database.AddStrike("1111");
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 2);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that adding the card logged the number of strikes it had previously.
  histogram_tester.ExpectUniqueSample(
      "Autofill.StrikeDatabase.StrikesPresentWhenLocalCardSaved",
      /*sample=*/2, /*expected_bucket_count=*/1);
}

// Tests that adding a card clears all strikes for that card.
TEST_F(CreditCardSaveManagerTest, UploadCreditCard_NumStrikesLoggedOnAdd) {
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());

  // Add two strikes for the card to be added.
  credit_card_save_strike_database.AddStrike("1111");
  credit_card_save_strike_database.AddStrike("1111");
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 2);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());

  // Verify that adding the card logged the number of strikes it had previously.
  histogram_tester.ExpectUniqueSample(
      "Autofill.StrikeDatabase.StrikesPresentWhenServerCardSaved",
      /*sample=*/2, /*expected_bucket_count=*/1);
}

// Tests that one strike is added when upload failed and
// bubble is shown.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_NumStrikesLoggedOnUploadNotSuccess) {
  payments::UploadCardResponseDetails upload_card_response_details;
  payments_network_interface().SetUploadCardResponseDetailsForUploadCard(
      upload_card_response_details);
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 0);

  // If upload failed and the bubble was shown, strike count should increase
  // by 1.
  credit_card_save_manager().set_show_save_prompt(true);
  credit_card_save_manager().set_upload_request_card_number(
      u"4111111111111111");
  credit_card_save_manager().OnDidUploadCard(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kTryAgainFailure,
      upload_card_response_details);
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 1);
}

// Tests that one strike is added when upload times out on client-side and
// bubble is shown.
TEST_F(CreditCardSaveManagerTest,
       UploadCreditCard_NumStrikesLoggedOnUploadClientSideTimeout) {
  payments::UploadCardResponseDetails upload_card_response_details;
  payments_network_interface().SetUploadCardResponseDetailsForUploadCard(
      upload_card_response_details);
  TestCreditCardSaveStrikeDatabase credit_card_save_strike_database =
      TestCreditCardSaveStrikeDatabase(&strike_database());
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 0);

  // If upload timed out on the client side and the bubble was shown, strike
  // count should increase by 1.
  credit_card_save_manager().set_show_save_prompt(true);
  credit_card_save_manager().set_upload_request_card_number(
      u"4111111111111111");
  credit_card_save_manager().OnDidUploadCard(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kClientSideTimeout,
      upload_card_response_details);
  EXPECT_EQ(credit_card_save_strike_database.GetStrikes("1111"), 1);
}

// Make sure that the PersonalDataManager gets notified when the user accepts
// an upload offer.
TEST_F(CreditCardSaveManagerTest, OnUserDidAcceptUpload_NotifiesPDM) {
  EXPECT_CALL(payments_data_manager(), OnUserAcceptedUpstreamOffer);

  // Simulate that the user has accepted the upload from the prompt.
  UserHasAcceptedCardUpload({});
}

// Tests that if a card doesn't fall in any of the supported bin ranges, local
// save is offered rather than upload save.
TEST_F(CreditCardSaveManagerTest, UploadSaveNotOfferedForUnsupportedCard) {
  std::vector<std::pair<int, int>> supported_card_bin_ranges{
      std::make_pair(4111, 4113), std::make_pair(34, 34),
      std::make_pair(300, 305)};
  payments_network_interface().SetSupportedBINRanges(supported_card_bin_ranges);
  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"5454545454545454");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  // Since card isn't in any of the supported ranges, local save should be
  // offered and upload save should not.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally);

  FormSubmitted(credit_card_form);

  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());
}

// Tests that if a card doesn't fall in any of the supported bin ranges, but is
// already saved, then local save is not offered.
TEST_F(CreditCardSaveManagerTest, LocalSaveNotOfferedForSavedUnsupportedCard) {
  std::vector<std::pair<int, int>> supported_card_bin_ranges{
      std::make_pair(4111, 4113), std::make_pair(34, 34),
      std::make_pair(300, 305)};
  payments_network_interface().SetSupportedBINRanges(supported_card_bin_ranges);
  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Add a local credit card whose number matches what we will
  // enter below.
  CreditCard local_card;
  test::SetCreditCardInfo(&local_card, "Jane Doe", "5454545454545454",
                          test::NextMonth().c_str(), test::NextYear().c_str(),
                          "1");
  local_card.set_record_type(CreditCard::RecordType::kLocalCard);
  personal_data().payments_data_manager().AddCreditCard(local_card);

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"5454545454545454");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  // Since card is already saved, local save should not be offered.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);
}

// Tests that if a card falls in one of the supported bin ranges, upload save
// is offered.
TEST_F(CreditCardSaveManagerTest, UploadSaveOfferedForSupportedCard) {
  // Set supported BIN ranges.
  std::vector<std::pair<int, int>> supported_card_bin_ranges{
      std::make_pair(4111, 4113)};
  payments_network_interface().SetSupportedBINRanges(supported_card_bin_ranges);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  // Since card is in one of the supported ranges(4111-4113), upload save should
  // be offered.
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally).Times(0);

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());
}

// Tests that if the PaymentsNetworkInterface returns an invalid legal message,
// upload should not be offered.
TEST_F(CreditCardSaveManagerTest, InvalidLegalMessageInOnDidGetUploadDetails) {
  payments_network_interface().SetUseInvalidLegalMessageInGetUploadDetails(
      true);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  const char* const card_number = "4111111111111111";
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(ASCIIToUTF16(card_number));
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(),
              ShowSaveCreditCardLocally(
                  /*card=*/_,
                  /*options=*/
                  Field(&payments::PaymentsAutofillClient::
                            SaveCreditCardOptions::has_multiple_legal_lines,
                        false),
                  /*callback=*/_));

  FormSubmitted(credit_card_form);
  // Verify that the correct histogram entries were logged.
  ExpectCardUploadDecision(
      histogram_tester,
      autofill_metrics::UPLOAD_NOT_OFFERED_INVALID_LEGAL_MESSAGE);
}

// Tests that has_multiple_legal_lines is set correctly in
// SaveCreditCardOptions.
TEST_F(CreditCardSaveManagerTest, LegalMessageInOnDidGetUploadDetails) {
  payments_network_interface()
      .SetUseLegalMessageWithMultipleLinesInGetUploadDetails(true);

  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  const char* const card_number = "4111111111111111";
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(ASCIIToUTF16(card_number));
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  EXPECT_CALL(payments_autofill_client(),
              ShowSaveCreditCardToCloud(
                  _, _,
                  Field(&payments::PaymentsAutofillClient::
                            SaveCreditCardOptions::has_multiple_legal_lines,
                        true),
                  _));

  FormSubmitted(credit_card_form);
}

// Tests that `has_same_last_four_as_server_card_but_different_expiration_date`
// is set correctly in SaveCreditCardOptions.
TEST_F(CreditCardSaveManagerTest, ExistingServerCard_DifferentExpiration) {
  // Create, fill and submit an address form in order to establish a recent
  // profile which can be selected for the upload request.
  FormData address_form = CreateTestAddressFormData();
  FormsSeen(std::vector<FormData>(1, address_form));

  ManuallyFillAddressForm("Jane", "Doe", "77401", "US", &address_form);
  FormSubmitted(address_form);

  CreditCard card(CreditCard::RecordType::kMaskedServerCard, "a123");
  test::SetCreditCardInfo(&card, "John Dillinger", "1111" /* Visa */, "01",
                          "2999", "");
  card.SetNetworkForMaskedCard(kVisaCard);
  personal_data().test_payments_data_manager().AddServerCreditCard(card);

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen(std::vector<FormData>(1, credit_card_form));

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form).field(2).set_value(u"03");
  test_api(credit_card_form).field(3).set_value(u"2999");
  test_api(credit_card_form).field(4).set_value(u"123");

  EXPECT_CALL(
      payments_autofill_client(),
      ShowSaveCreditCardToCloud(
          _, _,
          Field(
              &SaveCreditCardOptions::
                  has_same_last_four_as_server_card_but_different_expiration_date,
              true),
          _));

  FormSubmitted(credit_card_form);

  EXPECT_TRUE(credit_card_save_manager().CreditCardWasUploaded());
}

class SaveCvcTest
    : public CreditCardSaveManagerTest,
      public testing::WithParamInterface<
          std::tuple<bool,
                     payments::PaymentsFormDataImporter::CreditCardImportType,
                     bool,
                     bool>> {
 public:
  void SetUp() override {
    CreditCardSaveManagerTest::SetUp();
    prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(),
                                IsSaveCvcPrefEnabled());
    autofill_client().set_is_cvc_saving_supported(IsCvcSavingSupported());
  }

  // This bool indicates if user has opted-in to the features on the settings
  // page.
  bool IsSaveCvcPrefEnabled() const { return std::get<0>(GetParam()); }

  // Returns the credit card import type.
  payments::PaymentsFormDataImporter::CreditCardImportType
  CreditCardImportType() const {
    return std::get<1>(GetParam());
  }

  // This bool indicates whether the user has credit card upload enabled.
  bool IsCreditCardUpstreamEnabled() const { return std::get<2>(GetParam()); }

  // This bool indicates whether the client supports saving CVC.
  bool IsCvcSavingSupported() const { return std::get<3>(GetParam()); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that server CVC is added to PaymentsAutofillTable during credit card
// upload save.
TEST_P(SaveCvcTest, OnDidUploadCard_SaveServerCvc) {
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(),
                              IsSaveCvcPrefEnabled());
  // Set up upload_request card.
  CreditCard card = test::GetCreditCard();
  const std::u16string kCvc = u"111";
  card.set_cvc(kCvc);
  credit_card_save_manager().set_upload_request_card(card);

  // Set up upload card response and upload.
  const int64_t kInstrumentId = 12345L;
  payments::UploadCardResponseDetails upload_card_response_details;
  upload_card_response_details.instrument_id = kInstrumentId;

  // Confirm CVC is added to PaymentsAutofillTable only if CVC storage feature
  // and pref were enabled.
  if (IsSaveCvcPrefEnabled() && IsCvcSavingSupported()) {
    EXPECT_CALL(payments_data_manager(), AddServerCvc(kInstrumentId, kCvc));
  } else {
    EXPECT_CALL(payments_data_manager(), AddServerCvc).Times(0);
  }
  credit_card_save_manager().OnDidUploadCard(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
      upload_card_response_details);
}

// Tests that we should not offer CVC Save if the user entered empty CVC
// during checkout.
TEST_P(SaveCvcTest, ShouldNotOfferCvcSaveWithEmptyCvc) {
  CreditCard card = test::WithCvc(test::GetCreditCard());
  personal_data().payments_data_manager().AddCreditCard(card);

  // We should not offer CVC save if the user entered empty CVC during
  // checkout.
  card.set_cvc(u"");
  EXPECT_FALSE(credit_card_save_manager().ShouldOfferCvcSave(
      card, CreditCardImportType(), IsCreditCardUpstreamEnabled()));
}

// Tests that we should only offer CVC Save if we have an existing
// card that matches the card in the form.
TEST_P(SaveCvcTest, ShouldNotOfferCvcSaveWithoutExistingCard) {
  personal_data().payments_data_manager().ClearAllServerDataForTesting();
  personal_data().test_payments_data_manager().ClearAllLocalData();
  CreditCard card = test::WithCvc(CreditCardImportType() ==
                                          payments::PaymentsFormDataImporter::
                                              CreditCardImportType::kLocalCard
                                      ? test::GetCreditCard()
                                      : test::GetMaskedServerCard());

  // We should not offer CVC save if we don't have an existing card
  // that matches the card in the form.
  EXPECT_FALSE(credit_card_save_manager().ShouldOfferCvcSave(
      card, CreditCardImportType(), IsCreditCardUpstreamEnabled()));
}

// Tests that we should not offer CVC save with same CVC.
TEST_P(SaveCvcTest, ShouldNotOfferCvcSaveWithSameCvc) {
  CreditCard local_card = test::WithCvc(test::GetCreditCard(), u"123");
  personal_data().payments_data_manager().AddCreditCard(local_card);
  CreditCard server_card = test::WithCvc(test::GetMaskedServerCard(), u"123");
  personal_data().test_payments_data_manager().AddServerCreditCard(server_card);
  CreditCard card = CreditCardImportType() ==
                            payments::PaymentsFormDataImporter::
                                CreditCardImportType::kLocalCard
                        ? local_card
                        : server_card;

  // We should not offer CVC save with same CVC.
  EXPECT_FALSE(credit_card_save_manager().ShouldOfferCvcSave(
      card, CreditCardImportType(), IsCreditCardUpstreamEnabled()));
}

// Tests that we should not offer CVC save for card info retrieval enrolled
// cards.
TEST_P(SaveCvcTest, ShouldNotOfferCvcSaveForCardInfoRetrievalEnrolled) {
  if (CreditCardImportType() ==
      payments::PaymentsFormDataImporter::CreditCardImportType::kLocalCard) {
    GTEST_SKIP() << "This test should not run on local cards.";
  }
  CreditCard server_card = test::WithCvc(test::GetMaskedServerCard(), u"123");
  server_card.set_card_info_retrieval_enrollment_state(
      CreditCard::CardInfoRetrievalEnrollmentState::kRetrievalEnrolled);
  personal_data().test_payments_data_manager().AddServerCreditCard(server_card);

  // We should not offer CVC save for card info retrieval enrolled cards.
  EXPECT_FALSE(credit_card_save_manager().ShouldOfferCvcSave(
      server_card, CreditCardImportType(), IsCreditCardUpstreamEnabled()));
}

// Tests that we should OfferCvcLocalSave with expected input.
TEST_P(SaveCvcTest, ShouldOfferCvcLocalSave) {
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(),
                              IsSaveCvcPrefEnabled());
  CreditCard card = test::WithCvc(test::GetCreditCard(), u"123");
  personal_data().payments_data_manager().AddCreditCard(card);
  card.set_cvc(u"234");
  if (IsSaveCvcPrefEnabled() && IsCvcSavingSupported()) {
    EXPECT_TRUE(credit_card_save_manager().ShouldOfferCvcSave(
        card,
        payments::PaymentsFormDataImporter::CreditCardImportType::kLocalCard,
        IsCreditCardUpstreamEnabled()));
  } else {
    EXPECT_FALSE(credit_card_save_manager().ShouldOfferCvcSave(
        card,
        payments::PaymentsFormDataImporter::CreditCardImportType::kLocalCard,
        IsCreditCardUpstreamEnabled()));
  }
}

// Tests that we should OfferCvcUploadSave with expected input.
TEST_P(SaveCvcTest, ShouldOfferCvcUploadSave) {
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(),
                              IsSaveCvcPrefEnabled());
  CreditCard card = test::WithCvc(test::GetMaskedServerCard(), u"123");
  personal_data().test_payments_data_manager().AddServerCreditCard(card);
  card.set_cvc(u"234");
  if (IsSaveCvcPrefEnabled() && IsCreditCardUpstreamEnabled() &&
      IsCvcSavingSupported()) {
    EXPECT_TRUE(credit_card_save_manager().ShouldOfferCvcSave(
        card,
        payments::PaymentsFormDataImporter::CreditCardImportType::kServerCard,
        IsCreditCardUpstreamEnabled()));
    EXPECT_TRUE(credit_card_save_manager().ShouldOfferCvcSave(
        card,
        payments::PaymentsFormDataImporter::CreditCardImportType::
            kDuplicateLocalServerCard,
        IsCreditCardUpstreamEnabled()));
  } else {
    EXPECT_FALSE(credit_card_save_manager().ShouldOfferCvcSave(
        card,
        payments::PaymentsFormDataImporter::CreditCardImportType::kServerCard,
        IsCreditCardUpstreamEnabled()));
    EXPECT_FALSE(credit_card_save_manager().ShouldOfferCvcSave(
        card,
        payments::PaymentsFormDataImporter::CreditCardImportType::
            kDuplicateLocalServerCard,
        IsCreditCardUpstreamEnabled()));
  }
}

INSTANTIATE_TEST_SUITE_P(
    CreditCardSaveManagerTest,
    SaveCvcTest,
    testing::Combine(
        testing::Bool(),
        testing::Values(payments::PaymentsFormDataImporter::
                            CreditCardImportType::kServerCard,
                        payments::PaymentsFormDataImporter::
                            CreditCardImportType::kLocalCard,
                        payments::PaymentsFormDataImporter::
                            CreditCardImportType::kDuplicateLocalServerCard),
        testing::Bool(),
#if BUILDFLAG(IS_IOS)
        testing::Bool()
#else
        testing::Values(false)
#endif
            ));

class ProceedWithSavingIfApplicableTest
    : public CreditCardSaveManagerTest,
      public testing::WithParamInterface<
          std::tuple<bool,
                     payments::PaymentsFormDataImporter::CreditCardImportType,
                     bool,
                     bool>> {
 public:
  ProceedWithSavingIfApplicableTest() {
  }

  void SetUp() override {
    CreditCardSaveManagerTest::SetUp();
    prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(),
                                IsSaveCvcPrefEnabled());
    autofill_client().set_is_cvc_saving_supported(IsCvcSavingSupported());
  }

  // This bool indicates if user has opted-in to the features on the settings
  // page.
  bool IsSaveCvcPrefEnabled() const { return std::get<0>(GetParam()); }

  // Returns the credit card import type.
  payments::PaymentsFormDataImporter::CreditCardImportType
  CreditCardImportType() const {
    return std::get<1>(GetParam());
  }

  // This bool indicates whether the user has credit card upload enabled.
  bool IsCreditCardUpstreamEnabled() const { return std::get<2>(GetParam()); }

  // This bool indicates whether the client supports saving CVC.
  bool IsCvcSavingSupported() const { return std::get<3>(GetParam()); }

  ukm::SourceId ukm_source_id() {
    return autofill_driver().GetPageUkmSourceId();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that the correct SaveCardOption is passed.
TEST_P(ProceedWithSavingIfApplicableTest, CardWithCorrectSaveCardOption) {
  autofill_client().set_is_cvc_saving_supported(IsCvcSavingSupported());
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(),
                              IsSaveCvcPrefEnabled());
  credit_card_save_manager().SetCreditCardUploadEnabled(
      IsCreditCardUpstreamEnabled());

  // Set up our credit card form data.
  FormData credit_card_form = CreateTestCreditCardFormData();
  FormsSeen({credit_card_form});

  // Edit the data, and submit.
  test_api(credit_card_form).field(0).set_value(u"Jane Doe");
  test_api(credit_card_form).field(1).set_value(u"4111111111111111");
  test_api(credit_card_form)
      .field(2)
      .set_value(ASCIIToUTF16(test::NextMonth()));
  test_api(credit_card_form).field(3).set_value(ASCIIToUTF16(test::NextYear()));
  test_api(credit_card_form).field(4).set_value(u"123");

  auto card_save_type =
      (IsSaveCvcPrefEnabled() && IsCvcSavingSupported())
          ? payments::PaymentsAutofillClient::CardSaveType::kCardSaveWithCvc
          : payments::PaymentsAutofillClient::CardSaveType::kCardSaveOnly;

  if (IsCreditCardUpstreamEnabled()) {
    EXPECT_CALL(payments_autofill_client(),
                ShowSaveCreditCardToCloud(
                    _, _,
                    Field(&payments::PaymentsAutofillClient::
                              SaveCreditCardOptions::card_save_type,
                          card_save_type),
                    _));
  } else {
    EXPECT_CALL(payments_autofill_client(),
                ShowSaveCreditCardLocally(
                    /*card=*/_,
                    /*options=*/
                    Field(&payments::PaymentsAutofillClient::
                              SaveCreditCardOptions::card_save_type,
                          card_save_type),
                    /*callback=*/_));
  }

  FormSubmitted(credit_card_form);
}

// Tests that ProceedWithSavingIfApplicable should initiate card save or upload
// flow with expected input.
TEST_P(ProceedWithSavingIfApplicableTest, ProceedWithSavingIfApplicable_Card) {
  FormData form;
  FormStructure form_structure(form);
  CreditCard card = test::WithCvc(test::GetCreditCard(), u"123");
  credit_card_save_manager().ProceedWithSavingIfApplicable(
      form_structure, card, CreditCardImportType(),
      IsCreditCardUpstreamEnabled(), ukm_source_id());
  EXPECT_EQ(
      credit_card_save_manager().CreditCardWasUploaded(),
      IsCreditCardUpstreamEnabled() &&
          (CreditCardImportType() == payments::PaymentsFormDataImporter::
                                         CreditCardImportType::kNewCard ||
           CreditCardImportType() == payments::PaymentsFormDataImporter::
                                         CreditCardImportType::kLocalCard));
  EXPECT_EQ(credit_card_save_manager().CardLocalSaveStarted(),
            CreditCardImportType() == payments::PaymentsFormDataImporter::
                                          CreditCardImportType::kNewCard &&
                !IsCreditCardUpstreamEnabled());
}

// Tests that for a UnionPay card without CVC, upload save is never offered.
// If the card was eligible for upload save, save is dropped completely.
// If card upload prerequisites are not met, local save is still offered for
// new cards.
TEST_P(ProceedWithSavingIfApplicableTest,
       ProceedWithSavingIfApplicable_UnionPayCard_WithoutCvc) {
  FormData form;
  FormStructure form_structure(form);
  CreditCard card = test::CreateCreditCardWithInfo(
      "Test User", "6247130048162403", test::NextMonth().c_str(),
      test::NextYear().c_str(), "1");
  ASSERT_EQ(card.network(), kUnionPay);
  ASSERT_TRUE(card.cvc().empty());

  bool save_initiated =
      credit_card_save_manager().ProceedWithSavingIfApplicable(
          form_structure, card, CreditCardImportType(),
          IsCreditCardUpstreamEnabled(), ukm_source_id());

  // Upload save is never offered for UnionPay cards without CVC.
  EXPECT_FALSE(credit_card_save_manager().CreditCardWasUploaded());

  // If card upload prerequisites are not met, local save is still offered for
  // new cards. If upload prerequisites were met, save is dropped completely.
  const bool expected_local_save =
      !IsCreditCardUpstreamEnabled() &&
      CreditCardImportType() ==
          payments::PaymentsFormDataImporter::CreditCardImportType::kNewCard;
  const bool expected_save_initiated =
      (IsCreditCardUpstreamEnabled() &&
       (CreditCardImportType() == payments::PaymentsFormDataImporter::
                                      CreditCardImportType::kNewCard ||
        CreditCardImportType() == payments::PaymentsFormDataImporter::
                                      CreditCardImportType::kLocalCard)) ||
      expected_local_save;
  EXPECT_EQ(save_initiated, expected_save_initiated);
  EXPECT_EQ(credit_card_save_manager().CardLocalSaveStarted(),
            expected_local_save);
}

// Tests that for a UnionPay card with CVC, upload save is offered as normal
// when upstream is enabled.
TEST_P(ProceedWithSavingIfApplicableTest,
       ProceedWithSavingIfApplicable_UnionPayCard_WithCvc) {
  FormData form = CreateTestCreditCardFormData();
  test_api(form).field(4).set_value(u"123");
  FormStructure form_structure(form);
  form_structure.field(4)->SetTypeTo(
      AutofillType(FieldType::CREDIT_CARD_VERIFICATION_CODE),
      AutofillPredictionSource::kHeuristics);
  test_api(*form_structure.field(4)).set_initial_value(u"");
  CreditCard card = test::CreateCreditCardWithInfo(
      "Test User", "6247130048162403", test::NextMonth().c_str(),
      test::NextYear().c_str(), "1", u"123");
  ASSERT_EQ(card.network(), kUnionPay);
  ASSERT_FALSE(card.cvc().empty());

  bool save_initiated =
      credit_card_save_manager().ProceedWithSavingIfApplicable(
          form_structure, card, CreditCardImportType(),
          IsCreditCardUpstreamEnabled(), ukm_source_id());

  const bool expected_upload =
      IsCreditCardUpstreamEnabled() &&
      (CreditCardImportType() ==
           payments::PaymentsFormDataImporter::CreditCardImportType::kNewCard ||
       CreditCardImportType() == payments::PaymentsFormDataImporter::
                                     CreditCardImportType::kLocalCard);
  const bool expected_local_save =
      CreditCardImportType() ==
          payments::PaymentsFormDataImporter::CreditCardImportType::kNewCard &&
      !IsCreditCardUpstreamEnabled();

  EXPECT_EQ(save_initiated, expected_upload || expected_local_save);
  EXPECT_EQ(credit_card_save_manager().CreditCardWasUploaded(),
            expected_upload);
  EXPECT_EQ(credit_card_save_manager().CardLocalSaveStarted(),
            expected_local_save);
}

// Tests that ProceedWithSavingIfApplicable should initiate CVC save or upload
// flow with expected input.
TEST_P(ProceedWithSavingIfApplicableTest, ProceedWithSavingIfApplicable_Cvc) {
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(),
                              IsSaveCvcPrefEnabled());
  FormData form;
  FormStructure form_structure(form);
  CreditCard local_card = test::WithCvc(test::GetCreditCard(), u"123");
  personal_data().payments_data_manager().AddCreditCard(local_card);
  local_card.set_cvc(u"234");
  credit_card_save_manager().ProceedWithSavingIfApplicable(
      form_structure, local_card,
      payments::PaymentsFormDataImporter::CreditCardImportType::kLocalCard,
      IsCreditCardUpstreamEnabled(), ukm_source_id());
  EXPECT_EQ(credit_card_save_manager().CvcLocalSaveStarted(),
            IsSaveCvcPrefEnabled() && !IsCreditCardUpstreamEnabled() &&
                IsCvcSavingSupported());

  CreditCard server_card = test::WithCvc(test::GetMaskedServerCard(), u"123");
  personal_data().test_payments_data_manager().AddServerCreditCard(server_card);
  server_card.set_cvc(u"234");
  credit_card_save_manager().ProceedWithSavingIfApplicable(
      form_structure, server_card,
      payments::PaymentsFormDataImporter::CreditCardImportType::kServerCard,
      IsCreditCardUpstreamEnabled(), ukm_source_id());
  EXPECT_EQ(credit_card_save_manager().CvcUploadSaveStarted(),
            IsSaveCvcPrefEnabled() && IsCreditCardUpstreamEnabled() &&
                IsCvcSavingSupported());
}

// Tests that ProceedWithSavingIfApplicable should initiate CVC save flow with
// expected input with duplicate case.
TEST_P(ProceedWithSavingIfApplicableTest,
       ProceedWithSavingIfApplicable_Cvc_Duplicate_Local) {
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(),
                              IsSaveCvcPrefEnabled());
  FormStructure form_structure(CreateTestCreditCardFormData());
  CreditCard local_card = test::WithCvc(test::GetCreditCard(), u"123");
  personal_data().payments_data_manager().AddCreditCard(local_card);
  CreditCard server_card = test::WithCvc(test::GetMaskedServerCard(), u"123");
  personal_data().test_payments_data_manager().AddServerCreditCard(server_card);
  local_card.set_cvc(u"234");

  // Save local card CVC to local even if duplicate local and server card
  // detected.
  credit_card_save_manager().ProceedWithSavingIfApplicable(
      form_structure, local_card,
      payments::PaymentsFormDataImporter::CreditCardImportType::
          kDuplicateLocalServerCard,
      /*is_credit_card_upstream_enabled=*/true, ukm_source_id());
  EXPECT_EQ(credit_card_save_manager().CvcLocalSaveStarted(),
            IsSaveCvcPrefEnabled() && IsCvcSavingSupported());
  EXPECT_FALSE(credit_card_save_manager().CvcUploadSaveStarted());
}

// Tests that ProceedWithSavingIfApplicable should initiate CVC upload flow with
// expected input with duplicate case.
TEST_P(ProceedWithSavingIfApplicableTest,
       ProceedWithSavingIfApplicable_Cvc_Duplicate_Server) {
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(),
                              IsSaveCvcPrefEnabled());
  FormStructure form_structure(CreateTestCreditCardFormData());
  CreditCard local_card = test::WithCvc(test::GetCreditCard(), u"123");
  personal_data().payments_data_manager().AddCreditCard(local_card);
  CreditCard server_card = test::WithCvc(test::GetMaskedServerCard(), u"123");
  personal_data().test_payments_data_manager().AddServerCreditCard(server_card);
  server_card.set_cvc(u"234");

  // Save server card CVC to server even if duplicate local and server card
  // detected.
  credit_card_save_manager().ProceedWithSavingIfApplicable(
      form_structure, server_card,
      payments::PaymentsFormDataImporter::CreditCardImportType::
          kDuplicateLocalServerCard,
      IsCreditCardUpstreamEnabled(), ukm_source_id());
  EXPECT_EQ(credit_card_save_manager().CvcUploadSaveStarted(),
            IsSaveCvcPrefEnabled() && IsCreditCardUpstreamEnabled() &&
                IsCvcSavingSupported());
  EXPECT_FALSE(credit_card_save_manager().CvcLocalSaveStarted());
}

INSTANTIATE_TEST_SUITE_P(
    CreditCardSaveManagerTest,
    ProceedWithSavingIfApplicableTest,
    testing::Combine(
        testing::Bool(),
        testing::Values(
            payments::PaymentsFormDataImporter::CreditCardImportType::
                kServerCard,
            payments::PaymentsFormDataImporter::CreditCardImportType::
                kLocalCard,
            payments::PaymentsFormDataImporter::CreditCardImportType::kNewCard,
            payments::PaymentsFormDataImporter::CreditCardImportType::
                kDuplicateLocalServerCard),
        testing::Bool(),
#if BUILDFLAG(IS_IOS)
        testing::Bool()
#else
        testing::Values(false)
#endif
            ));

// Tests that server CVC is not added to PaymentsAutofillTable during credit
// card upload save if CVC was empty.
TEST_F(CreditCardSaveManagerTest,
       OnDidUploadCard_DoNotAddServerCvcIfCvcIsEmpty) {
  // Set up the flags and prefs.
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(), true);

  // Set up upload_request card with empty CVC.
  CreditCard card = test::GetCreditCard();
  card.set_cvc(u"");
  credit_card_save_manager().set_upload_request_card(card);

  // Set up upload card response and upload.
  payments::UploadCardResponseDetails upload_card_response_details;
  upload_card_response_details.instrument_id = 12345L;

  // Confirm CVC is not added to PaymentsAutofillTable if CVC was empty.
  EXPECT_CALL(payments_data_manager(), AddServerCvc).Times(0);

  credit_card_save_manager().OnDidUploadCard(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
      upload_card_response_details);
}

// Tests that server CVC is not added to PaymentsAutofillTable during credit
// card upload save if instrument_id was empty.
TEST_F(CreditCardSaveManagerTest,
       OnDidUploadCard_DoNotAddServerCvcIfInstrumentIdIsEmpty) {
  // Set up the flags and prefs.
  prefs::SetPaymentCvcStorage(autofill_client().GetPrefs(), true);

  // Set up upload_request card.
  CreditCard card = test::WithCvc(test::GetCreditCard());
  credit_card_save_manager().set_upload_request_card(card);

  // Set up upload card response without instrument_id and upload.
  payments::UploadCardResponseDetails
      upload_card_response_details_without_instrument_id;

  // Confirm CVC is not added to PaymentsAutofillTable if instrument_id was
  // empty.
  EXPECT_CALL(payments_data_manager(), AddServerCvc).Times(0);

  credit_card_save_manager().OnDidUploadCard(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
      upload_card_response_details_without_instrument_id);
}

// Tests that `InitVirtualCardEnroll` hides the save card prompt before calling
// `VirtualCardEnrollmentManager::InitVirtualCardEnroll`.
TEST_F(CreditCardSaveManagerTest, InitVirtualCardEnroll) {
  payments::GetDetailsForEnrollmentResponseDetails
      get_details_for_enrollment_response_details;
  EXPECT_CALL(payments_autofill_client(), HideSaveCardPrompt);
  EXPECT_CALL(*static_cast<MockVirtualCardEnrollmentManager*>(
                  payments_autofill_client().GetVirtualCardEnrollmentManager()),
              InitVirtualCardEnroll);

  credit_card_save_manager().InitVirtualCardEnroll(
      test::GetCreditCard(),
      std::move(get_details_for_enrollment_response_details));
}

// Test fixture for verifying that upstream virtual card enrollment respects the
// virtual card enrollment strike database. The test parameter controls whether
// `kAutofillFixVcnStrikeDatabaseFallback` is enabled.
class CreditCardSaveManagerVcnStrikeDatabaseFallbackTest
    : public CreditCardSaveManagerTest,
      public testing::WithParamInterface<bool> {
 public:
  CreditCardSaveManagerVcnStrikeDatabaseFallbackTest() {
    feature_list_.InitWithFeatureState(
        features::kAutofillFixVcnStrikeDatabaseFallback, IsFixEnabled());
  }

  bool IsFixEnabled() const { return GetParam(); }

 protected:
  MockVirtualCardEnrollmentManager& virtual_card_enrollment_manager() {
    return *static_cast<MockVirtualCardEnrollmentManager*>(
        payments_autofill_client().GetVirtualCardEnrollmentManager());
  }

  void AddVirtualCardEnrollmentStrikes(int num_strikes) {
    for (int i = 0; i < num_strikes; ++i) {
      virtual_card_enrollment_manager()
          .AddStrikeToBlockOfferingVirtualCardEnrollment(
              base::NumberToString(kInstrumentId));
    }
  }

  int GetVirtualCardEnrollmentMaxStrikesLimit() {
    return test_api(virtual_card_enrollment_manager())
        .GetVirtualCardEnrollmentStrikeDatabase()
        ->GetMaxStrikesLimit();
  }

  // Simulates a successful card upload where the card is eligible for virtual
  // card enrollment, followed by the save card confirmation closing, which
  // triggers `CreditCardSaveManager::InitVirtualCardEnroll()`.
  void UploadEligibleCardAndCloseConfirmation() {
    payments::GetDetailsForEnrollmentResponseDetails
        get_details_for_enrollment_response_details;
    get_details_for_enrollment_response_details.vcn_context_token =
        "test_context_token";
    payments::UploadCardResponseDetails upload_card_response_details;
    upload_card_response_details.instrument_id = kInstrumentId;
    upload_card_response_details.virtual_card_enrollment_state =
        CreditCard::VirtualCardEnrollmentState::kUnenrolledAndEligible;
    upload_card_response_details.get_details_for_enrollment_response_details =
        get_details_for_enrollment_response_details;

    credit_card_save_manager().set_upload_request_card(test::GetCreditCard());
    credit_card_save_manager().OnDidUploadCard(
        payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
        upload_card_response_details);

    // `InitVirtualCardEnroll()` is passed as a closure to the save card
    // confirmation, which runs it once closed. Since there is no actual
    // confirmation, call it directly.
    credit_card_save_manager().InitVirtualCardEnroll(
        credit_card_save_manager().upload_request()->card,
        std::move(get_details_for_enrollment_response_details));
  }

  static constexpr int64_t kInstrumentId = 123456789;

 private:
  base::test::ScopedFeatureList feature_list_;
};

INSTANTIATE_TEST_SUITE_P(,
                         CreditCardSaveManagerVcnStrikeDatabaseFallbackTest,
                         testing::Bool());

// Tests that upstream virtual card enrollment is started for an eligible card
// with no strikes, regardless of whether the fix is enabled.
TEST_P(CreditCardSaveManagerVcnStrikeDatabaseFallbackTest,
       NoStrikes_InitsEnrollment) {
  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), HideSaveCardPrompt);
  EXPECT_CALL(virtual_card_enrollment_manager(),
              InitVirtualCardEnroll(
                  testing::Property(&CreditCard::instrument_id, kInstrumentId),
                  VirtualCardEnrollmentSource::kUpstream, _, _, _, _));

  UploadEligibleCardAndCloseConfirmation();
  histogram_tester.ExpectTotalCount(
      "Autofill.StrikeDatabase.VirtualCardEnrollmentNotOfferedDueToMaxStrikes",
      0);
  histogram_tester.ExpectTotalCount(
      "Autofill.StrikeDatabase."
      "VirtualCardEnrollmentNotOfferedDueToRequiredDelay",
      0);
}

// Tests that upstream virtual card enrollment is not started for a card that
// has reached the max strike limit, only if the fix is enabled, and that the
// metrics are logged under the upstream source.
TEST_P(CreditCardSaveManagerVcnStrikeDatabaseFallbackTest,
       MaxStrikesReached_DoesNotInitEnrollmentOnlyIfFixEnabled) {
  AddVirtualCardEnrollmentStrikes(GetVirtualCardEnrollmentMaxStrikesLimit());
  base::HistogramTester histogram_tester;

  // The save card prompt is hidden regardless of whether enrollment is
  // offered.
  EXPECT_CALL(payments_autofill_client(), HideSaveCardPrompt);
  EXPECT_CALL(virtual_card_enrollment_manager(), InitVirtualCardEnroll)
      .Times(IsFixEnabled() ? 0 : 1);

  UploadEligibleCardAndCloseConfirmation();
  const int expected_count = IsFixEnabled() ? 1 : 0;
  histogram_tester.ExpectUniqueSample(
      "Autofill.StrikeDatabase.VirtualCardEnrollmentNotOfferedDueToMaxStrikes",
      VirtualCardEnrollmentSource::kUpstream, expected_count);
  histogram_tester.ExpectUniqueSample(
      "Autofill.VirtualCardEnrollBubble.MaxStrikesLimitReached",
      VirtualCardEnrollmentSource::kUpstream, expected_count);
}

// Tests that upstream virtual card enrollment is not started for a card whose
// required delay since the last strike has not passed, only if the fix is
// enabled, and that the metric is logged under the upstream source.
TEST_P(CreditCardSaveManagerVcnStrikeDatabaseFallbackTest,
       RequiredDelayNotPassed_DoesNotInitEnrollmentOnlyIfFixEnabled) {
  AddVirtualCardEnrollmentStrikes(1);
  base::HistogramTester histogram_tester;

  EXPECT_CALL(payments_autofill_client(), HideSaveCardPrompt);
  EXPECT_CALL(virtual_card_enrollment_manager(), InitVirtualCardEnroll)
      .Times(IsFixEnabled() ? 0 : 1);

  UploadEligibleCardAndCloseConfirmation();
  histogram_tester.ExpectUniqueSample(
      "Autofill.StrikeDatabase."
      "VirtualCardEnrollmentNotOfferedDueToRequiredDelay",
      VirtualCardEnrollmentSource::kUpstream, IsFixEnabled() ? 1 : 0);
}

// Tests that if server card upload fails, we fallback to a local card save.
TEST_F(CreditCardSaveManagerTest,
       OnDidUploadCard_FallbackToLocalSaveOnServerUploadFailure) {
  credit_card_save_manager().set_upload_request_card(test::GetCreditCard());

  EXPECT_CALL(payments_data_manager(), SaveCardLocallyIfNew);

  credit_card_save_manager().OnDidUploadCard(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kPermanentFailure,
      payments::UploadCardResponseDetails());
}

// Test that if server card upload fails, fallback local card save is not
// offered if it's not supported by the client.
TEST_F(
    CreditCardSaveManagerTest,
    OnDidUploadCard_NotFallbackToLocalSaveOnServerUploadFailureIfNotSupported) {
  ON_CALL(payments_autofill_client(), LocalCardSaveIsSupported)
      .WillByDefault(Return(false));
  credit_card_save_manager().set_upload_request_card(test::GetCreditCard());

  EXPECT_CALL(payments_data_manager(), SaveCardLocallyIfNew).Times(0);

  credit_card_save_manager().OnDidUploadCard(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kPermanentFailure,
      payments::UploadCardResponseDetails());
}

// Tests that the local card save is skipped if the card is missing the
// expiration date.
TEST_F(CreditCardSaveManagerTest,
       OnDidUploadCard_SkipLocalSaveIfMissingExpirationDate) {
  auto card = test::GetCreditCard();
  card.SetExpirationMonth(0);
  credit_card_save_manager().set_upload_request_card(card);

  EXPECT_CALL(payments_data_manager(), SaveCardLocallyIfNew).Times(0);

  credit_card_save_manager().OnDidUploadCard(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kPermanentFailure,
      payments::UploadCardResponseDetails());
}

// Tests that the `RanLocalSaveFallback` metric records that a new local card
// was saved when a new local card is added during the local card save fallback
// for a server upload failure.
TEST_F(CreditCardSaveManagerTest,
       Metrics_OnDidUploadCard_FallbackToLocalSave_CardAdded) {
  base::HistogramTester histogram_tester;

  ON_CALL(payments_data_manager(), SaveCardLocallyIfNew)
      .WillByDefault(Return(true));

  credit_card_save_manager().set_upload_request_card(test::GetCreditCard());
  credit_card_save_manager().OnDidUploadCard(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kPermanentFailure,
      payments::UploadCardResponseDetails());

  histogram_tester.ExpectUniqueSample(
      "Autofill.CreditCardUpload.RanLocalSaveFallback", true, 1);
}

// Tests that the `RanLocalSaveFallback` metric records that a new local card
// was not saved when the local card already exists during the local card save
// fallback for a server upload failure.
TEST_F(CreditCardSaveManagerTest,
       Metrics_OnDidUploadCard_FallbackToLocalSave_CardExists) {
  base::HistogramTester histogram_tester;

  ON_CALL(payments_data_manager(), SaveCardLocallyIfNew)
      .WillByDefault(Return(false));

  credit_card_save_manager().set_upload_request_card(test::GetCreditCard());
  credit_card_save_manager().OnDidUploadCard(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kPermanentFailure,
      payments::UploadCardResponseDetails());

  histogram_tester.ExpectUniqueSample(
      "Autofill.CreditCardUpload.RanLocalSaveFallback", false, 1);
}

class CreditCardSaveManagerWithVirtualCardEnrollTestParameterized
    : public CreditCardSaveManagerTest,
      public testing::WithParamInterface<
          std::tuple<CreditCard::VirtualCardEnrollmentState>> {
 public:
  CreditCardSaveManagerWithVirtualCardEnrollTestParameterized() = default;

  CreditCard::VirtualCardEnrollmentState GetEnrollmentState() const {
    return std::get<0>(GetParam());
  }
};

// Tests that the fields in the card to be enrolled as virtual card are set
// correctly only when a card becomes eligible after upload.
TEST_P(CreditCardSaveManagerWithVirtualCardEnrollTestParameterized,
       PrepareUploadedCardForVirtualCardEnrollment) {
  payments::UploadCardResponseDetails upload_card_response_details;
  upload_card_response_details.card_art_url = GURL("https://www.example.com/");
  upload_card_response_details.instrument_id = 9223372036854775807;
  upload_card_response_details.virtual_card_enrollment_state =
      GetEnrollmentState();

  payments::GetDetailsForEnrollmentResponseDetails
      get_details_for_enrollment_response_details;
  get_details_for_enrollment_response_details.vcn_context_token =
      "test_context_token";
  get_details_for_enrollment_response_details.google_legal_message = {
      TestLegalMessageLine("test_google_legal_message")};
  get_details_for_enrollment_response_details.issuer_legal_message = {
      TestLegalMessageLine("test_issuer_legal_message")};
  upload_card_response_details.get_details_for_enrollment_response_details =
      get_details_for_enrollment_response_details;

  CreditCard arg_credit_card;
  VirtualCardEnrollmentSource arg_virtual_card_enrollment_source;
  std::optional<payments::GetDetailsForEnrollmentResponseDetails>
      arg_get_details_for_enrollment_response_details;

  EXPECT_CALL(payments_autofill_client(),
              CreditCardUploadCompleted(
                  payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
                  A<std::optional<payments::PaymentsAutofillClient::
                                      OnConfirmationClosedCallback>>()));

  if (GetEnrollmentState() ==
      CreditCard::VirtualCardEnrollmentState::kUnenrolledAndEligible) {
    EXPECT_CALL(
        *static_cast<MockVirtualCardEnrollmentManager*>(
            payments_autofill_client().GetVirtualCardEnrollmentManager()),
        InitVirtualCardEnroll)
        .WillOnce(DoAll(
            SaveArg<0>(&arg_credit_card),
            SaveArg<1>(&arg_virtual_card_enrollment_source),
            SaveArg<3>(&arg_get_details_for_enrollment_response_details)));
  }
  credit_card_save_manager().set_upload_request_card(test::GetCreditCard());
  credit_card_save_manager().OnDidUploadCard(
      payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
      upload_card_response_details);

  // `InitVirtualCardEnroll` is passed as a closure to save card bubble
  // controller that executes it after bubble is closed. Since there is no
  // actual bubble, calling `InitVirtualCardEnroll` from here.
  credit_card_save_manager().InitVirtualCardEnroll(
      credit_card_save_manager().upload_request()->card,
      std::move(upload_card_response_details
                    .get_details_for_enrollment_response_details));

  // The condition inside of this if-statement is true if virtual card
  // enrollment should be offered.
  if (GetEnrollmentState() ==
      CreditCard::VirtualCardEnrollmentState::kUnenrolledAndEligible) {
    EXPECT_EQ(arg_credit_card.card_art_url(),
              upload_card_response_details.card_art_url);
    EXPECT_EQ(arg_credit_card.instrument_id(),
              upload_card_response_details.instrument_id);
    EXPECT_EQ(arg_credit_card.virtual_card_enrollment_state(),
              upload_card_response_details.virtual_card_enrollment_state);
    EXPECT_EQ(arg_virtual_card_enrollment_source,
              VirtualCardEnrollmentSource::kUpstream);
    EXPECT_EQ(arg_get_details_for_enrollment_response_details.value()
                  .vcn_context_token,
              get_details_for_enrollment_response_details.vcn_context_token);
    EXPECT_EQ(
        arg_get_details_for_enrollment_response_details.value()
            .google_legal_message[0]
            .text(),
        get_details_for_enrollment_response_details.google_legal_message[0]
            .text());
    EXPECT_EQ(
        arg_get_details_for_enrollment_response_details.value()
            .issuer_legal_message[0]
            .text(),
        get_details_for_enrollment_response_details.issuer_legal_message[0]
            .text());
  } else {
    EXPECT_TRUE(arg_credit_card.card_art_url().is_empty());
    EXPECT_EQ(arg_credit_card.instrument_id(), 0);
    EXPECT_EQ(arg_credit_card.virtual_card_enrollment_state(),
              CreditCard::VirtualCardEnrollmentState::kUnspecified);
    EXPECT_FALSE(arg_get_details_for_enrollment_response_details.has_value());
  }
}

INSTANTIATE_TEST_SUITE_P(
    CreditCardSaveManagerTest,
    CreditCardSaveManagerWithVirtualCardEnrollTestParameterized,
    testing::Combine(
        /*enrollment_state*/ testing::Values(
            CreditCard::VirtualCardEnrollmentState::kUnenrolled,
            CreditCard::VirtualCardEnrollmentState::kUnenrolledAndEligible,
            CreditCard::VirtualCardEnrollmentState::kEnrolled)));

class CreditCardSaveManagerWithSaveCardUserDecisionParameterized
    : public CreditCardSaveManagerTest,
      public testing::WithParamInterface<
          std::tuple<SaveCardOfferUserDecision>> {
 public:
  SaveCardPromptResult GetExpectedSaveCardPromptResult() const {
    switch (GetSaveCardOfferUserDecision()) {
      case SaveCardOfferUserDecision::kAccepted:
        return SaveCardPromptResult::kAccepted;
      case SaveCardOfferUserDecision::kDeclined:
      case SaveCardOfferUserDecision::kIgnored:
        return SaveCardPromptResult::kClosed;
    }
  }

  SaveCardOfferUserDecision GetSaveCardOfferUserDecision() const {
    return std::get<0>(GetParam());
  }
};

INSTANTIATE_TEST_SUITE_P(
    CreditCardSaveManagerTest,
    CreditCardSaveManagerWithSaveCardUserDecisionParameterized,
    testing::Combine(
        /*user_decision*/ testing::Values(
            SaveCardOfferUserDecision::kAccepted,
            SaveCardOfferUserDecision::kDeclined,
            SaveCardOfferUserDecision::kIgnored)));

TEST_P(CreditCardSaveManagerWithSaveCardUserDecisionParameterized,
       LogUploadSaveUserDecision) {
  base::HistogramTester histogram_tester;
  FormData form;
  FormStructure form_structure(form);
  CreditCard server_card = test::GetCreditCard();

  payments_autofill_client().SetCloudSaveCallbackOfferDecision(
      GetSaveCardOfferUserDecision());
  credit_card_save_manager().AttemptToOfferCardUploadSave(
      form_structure, server_card, /*uploading_local_card=*/false,
      autofill_driver().GetPageUkmSourceId());

  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptResult.Server",
      GetExpectedSaveCardPromptResult(), 1);
}

TEST_P(CreditCardSaveManagerWithSaveCardUserDecisionParameterized,
       LogLocalSaveUserDecision) {
  base::HistogramTester histogram_tester;
  CreditCard local_card = test::GetCreditCard();

  payments_autofill_client().SetLocalSaveCallbackOfferDecision(
      GetSaveCardOfferUserDecision());
  credit_card_save_manager().AttemptToOfferCardLocalSave(
      local_card, mojom::SubmissionSource::FORM_SUBMISSION);

  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptResult.Local",
      GetExpectedSaveCardPromptResult(), 1);
}

namespace {

// A decision on a save card prompt triggered by a form submitted from
// `submission_source`, and the bucket that the decision is logged to.
struct DecisionPerSubmissionSourceTestCase {
  mojom::SubmissionSource submission_source;
  SaveCardOfferUserDecision user_decision;
  SaveCardPromptResultPerSubmissionSource expected_bucket;
};

}  // namespace

class CreditCardSaveManagerDecisionPerSubmissionSourceTest
    : public CreditCardSaveManagerTest,
      public testing::WithParamInterface<DecisionPerSubmissionSourceTestCase> {
};

// Tests that the decision on a local save prompt is logged to the bucket of the
// submission source that triggered the prompt.
TEST_P(CreditCardSaveManagerDecisionPerSubmissionSourceTest, LocalSave) {
  base::HistogramTester histogram_tester;
  payments_autofill_client().SetLocalSaveCallbackOfferDecision(
      GetParam().user_decision);

  OfferToSaveNewCard(GetParam().submission_source,
                     /*is_credit_card_upstream_enabled=*/false);

  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptResultPerSubmissionSource.Local",
      GetParam().expected_bucket, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.SaveCreditCardPromptResultPerSubmissionSource.Server", 0);
}

// Tests that the decision on an upload save prompt is logged to the bucket of
// the submission source that triggered the prompt.
TEST_P(CreditCardSaveManagerDecisionPerSubmissionSourceTest, UploadSave) {
  base::HistogramTester histogram_tester;
  payments_autofill_client().SetCloudSaveCallbackOfferDecision(
      GetParam().user_decision);

  OfferToSaveNewCard(GetParam().submission_source,
                     /*is_credit_card_upstream_enabled=*/true);

  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptResultPerSubmissionSource.Server",
      GetParam().expected_bucket, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.SaveCreditCardPromptResultPerSubmissionSource.Local", 0);
}

INSTANTIATE_TEST_SUITE_P(
    CreditCardSaveManagerTest,
    CreditCardSaveManagerDecisionPerSubmissionSourceTest,
    testing::Values(
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::SAME_DOCUMENT_NAVIGATION,
            SaveCardOfferUserDecision::kAccepted,
            SaveCardPromptResultPerSubmissionSource::
                kSameDocumentNavigationAccepted},
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::SAME_DOCUMENT_NAVIGATION,
            SaveCardOfferUserDecision::kDeclined,
            SaveCardPromptResultPerSubmissionSource::
                kSameDocumentNavigationDeclined},
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::SAME_DOCUMENT_NAVIGATION,
            SaveCardOfferUserDecision::kIgnored,
            SaveCardPromptResultPerSubmissionSource::
                kSameDocumentNavigationIgnored},
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::XHR_SUCCEEDED,
            SaveCardOfferUserDecision::kAccepted,
            SaveCardPromptResultPerSubmissionSource::kXhrSucceededAccepted},
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::XHR_SUCCEEDED,
            SaveCardOfferUserDecision::kDeclined,
            SaveCardPromptResultPerSubmissionSource::kXhrSucceededDeclined},
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::XHR_SUCCEEDED,
            SaveCardOfferUserDecision::kIgnored,
            SaveCardPromptResultPerSubmissionSource::kXhrSucceededIgnored},
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::FRAME_DETACHED,
            SaveCardOfferUserDecision::kAccepted,
            SaveCardPromptResultPerSubmissionSource::kFrameDetachedAccepted},
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::FRAME_DETACHED,
            SaveCardOfferUserDecision::kDeclined,
            SaveCardPromptResultPerSubmissionSource::kFrameDetachedDeclined},
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::FRAME_DETACHED,
            SaveCardOfferUserDecision::kIgnored,
            SaveCardPromptResultPerSubmissionSource::kFrameDetachedIgnored},
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED,
            SaveCardOfferUserDecision::kAccepted,
            SaveCardPromptResultPerSubmissionSource::
                kProbablyFormSubmittedAccepted},
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED,
            SaveCardOfferUserDecision::kDeclined,
            SaveCardPromptResultPerSubmissionSource::
                kProbablyFormSubmittedDeclined},
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::PROBABLY_FORM_SUBMITTED,
            SaveCardOfferUserDecision::kIgnored,
            SaveCardPromptResultPerSubmissionSource::
                kProbablyFormSubmittedIgnored},
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::FORM_SUBMISSION,
            SaveCardOfferUserDecision::kAccepted,
            SaveCardPromptResultPerSubmissionSource::kFormSubmissionAccepted},
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::FORM_SUBMISSION,
            SaveCardOfferUserDecision::kDeclined,
            SaveCardPromptResultPerSubmissionSource::kFormSubmissionDeclined},
        DecisionPerSubmissionSourceTestCase{
            mojom::SubmissionSource::FORM_SUBMISSION,
            SaveCardOfferUserDecision::kIgnored,
            SaveCardPromptResultPerSubmissionSource::kFormSubmissionIgnored}));

class CreditCardSaveManagerUnloggedSubmissionSourceTest
    : public CreditCardSaveManagerTest,
      public testing::WithParamInterface<mojom::SubmissionSource> {};

// Tests that the decision on a local save prompt is not logged per submission
// source if the prompt's submission source has no bucket. Autofill never shows
// a prompt for these sources in production, so the test forces one by calling
// `CreditCardSaveManager` directly.
TEST_P(CreditCardSaveManagerUnloggedSubmissionSourceTest, LocalSave) {
  base::HistogramTester histogram_tester;

  OfferToSaveNewCard(GetParam(), /*is_credit_card_upstream_enabled=*/false);

  // The prompt was still shown and decided on.
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptResult.Local",
      SaveCardPromptResult::kAccepted, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.SaveCreditCardPromptResultPerSubmissionSource.Local", 0);
}

// Tests that the decision on an upload save prompt is not logged per submission
// source if the prompt's submission source has no bucket. Autofill never shows
// a prompt for these sources in production, so the test forces one by calling
// `CreditCardSaveManager` directly.
TEST_P(CreditCardSaveManagerUnloggedSubmissionSourceTest, UploadSave) {
  base::HistogramTester histogram_tester;

  OfferToSaveNewCard(GetParam(), /*is_credit_card_upstream_enabled=*/true);

  // The prompt was still shown and decided on.
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptResult.Server",
      SaveCardPromptResult::kAccepted, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.SaveCreditCardPromptResultPerSubmissionSource.Server", 0);
}

INSTANTIATE_TEST_SUITE_P(
    CreditCardSaveManagerTest,
    CreditCardSaveManagerUnloggedSubmissionSourceTest,
    testing::Values(mojom::SubmissionSource::NONE,
                    mojom::SubmissionSource::DOM_MUTATION_AFTER_AUTOFILL));

// Tests that each save prompt logs its decision under its own submission
// source, even if a submission from another source shows a second prompt
// before the user decides on the first one.
TEST_F(CreditCardSaveManagerTest,
       DecisionPerSubmissionSourceUsesSourceOfDecidedPrompt) {
  base::HistogramTester histogram_tester;
  payments::PaymentsAutofillClient::LocalSaveCardPromptCallback
      first_prompt_callback;
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardLocally)
      .WillOnce(MoveArg<2>(&first_prompt_callback))
      .WillOnce(RunOnceCallback<2>(SaveCardOfferUserDecision::kAccepted));

  OfferToSaveNewCard(mojom::SubmissionSource::XHR_SUCCEEDED,
                     /*is_credit_card_upstream_enabled=*/false);
  OfferToSaveNewCard(mojom::SubmissionSource::FRAME_DETACHED,
                     /*is_credit_card_upstream_enabled=*/false);
  ASSERT_TRUE(first_prompt_callback);
  std::move(first_prompt_callback).Run(SaveCardOfferUserDecision::kIgnored);

  // Each prompt logs once, under its own source.
  EXPECT_THAT(
      histogram_tester.GetAllSamples(
          "Autofill.SaveCreditCardPromptResultPerSubmissionSource.Local"),
      base::BucketsAre(
          base::Bucket(
              SaveCardPromptResultPerSubmissionSource::kXhrSucceededIgnored, 1),
          base::Bucket(
              SaveCardPromptResultPerSubmissionSource::kFrameDetachedAccepted,
              1)));
}

// Tests that the decision on a local save prompt offered as a fallback from
// upload save is logged to the bucket of the submission source that started the
// upload attempt.
TEST_F(CreditCardSaveManagerTest,
       DecisionPerSubmissionSourceKeepsSourceOnFallbackToLocalSave) {
  base::HistogramTester histogram_tester;
  payments_network_interface().SetUseInvalidLegalMessageInGetUploadDetails(
      true);

  OfferToSaveNewCard(mojom::SubmissionSource::XHR_SUCCEEDED,
                     /*is_credit_card_upstream_enabled=*/true);

  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptResultPerSubmissionSource.Local",
      SaveCardPromptResultPerSubmissionSource::kXhrSucceededAccepted, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.SaveCreditCardPromptResultPerSubmissionSource.Server", 0);
}

// Tests that an upload save prompt logs its decision under the submission
// source that requested upload details, even if a local save prompt from
// another source is shown while the request is in flight.
TEST_F(CreditCardSaveManagerTest,
       DecisionPerSubmissionSourceKeepsSourceOfPendingUploadDetailsRequest) {
  base::HistogramTester histogram_tester;
  payments_network_interface().ShouldReturnCardUploadDetailsImmediately(false);
  OfferToSaveNewCard(mojom::SubmissionSource::XHR_SUCCEEDED,
                     /*is_credit_card_upstream_enabled=*/true);
  base::OnceClosure upload_details_response =
      payments_network_interface().GetGetCardUploadDetailsCallback();
  ASSERT_TRUE(upload_details_response);

  OfferToSaveNewCard(mojom::SubmissionSource::FRAME_DETACHED,
                     /*is_credit_card_upstream_enabled=*/false);
  std::move(upload_details_response).Run();

  // Each prompt logs once, under its own source.
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptResultPerSubmissionSource.Server",
      SaveCardPromptResultPerSubmissionSource::kXhrSucceededAccepted, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.SaveCreditCardPromptResultPerSubmissionSource.Local",
      SaveCardPromptResultPerSubmissionSource::kFrameDetachedAccepted, 1);
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
// Tests that `AttemptToOfferCardholderNameUpdate` sends a
// `GetDetailsForUpdateCard` request with the expected details when the card is
// below the max strike limit and the required delay since the last strike has
// passed.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCardholderNameUpdate_SendsGetDetailsForUpdateCardRequest) {
  personal_data().test_payments_data_manager().SetPaymentsCustomerData(
      std::make_unique<PaymentsCustomerData>(/*customer_id=*/"123456"));
  CreditCard server_card = test::GetMaskedServerCard();
  CardholderNameFixFlowStrikeDatabase strike_db(&strike_database());
  strike_db.AddStrikes(strike_db.GetMaxStrikesLimit() - 1,
                       base::NumberToString(server_card.instrument_id()));
  task_environment_.FastForwardBy(
      strike_db.GetRequiredDelaySinceLastStrike().value());

  EXPECT_CALL(
      multiple_request_payments_network_interface(),
      GetDetailsForUpdateCard(
          AllOf(
              Field(
                  &payments::GetDetailsForUpdateCardRequestDetails::app_locale,
                  base::i18n::GetKnownLanguageTag("en-US")),
              Field(&payments::GetDetailsForUpdateCardRequestDetails::
                        billing_customer_number,
                    123456L),
              Field(&payments::GetDetailsForUpdateCardRequestDetails::
                        instrument_id,
                    server_card.instrument_id())),
          _));

  EXPECT_TRUE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      server_card));
}

// Tests that `AttemptToOfferCardholderNameUpdate` returns false and does not
// send `GetDetailsForUpdateCard` for a local card or for a server card without
// an instrument ID.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCardholderNameUpdate_NotOfferedForIneligibleCards) {
  CreditCard server_card_without_instrument_id = test::GetMaskedServerCard();
  server_card_without_instrument_id.set_instrument_id(0);

  EXPECT_CALL(multiple_request_payments_network_interface(),
              GetDetailsForUpdateCard)
      .Times(0);

  EXPECT_FALSE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      test::GetCreditCard()));
  EXPECT_FALSE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      server_card_without_instrument_id));
}

// Tests that `AttemptToOfferCardholderNameUpdate` returns false and does not
// send `GetDetailsForUpdateCard` when max strikes have been reached.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCardholderNameUpdate_NotOfferedWithMaxStrikes) {
  CreditCard server_card = test::GetMaskedServerCard();
  CardholderNameFixFlowStrikeDatabase strike_db(&strike_database());
  strike_db.AddStrikes(strike_db.GetMaxStrikesLimit(),
                       base::NumberToString(server_card.instrument_id()));
  task_environment_.FastForwardBy(
      strike_db.GetRequiredDelaySinceLastStrike().value());

  EXPECT_CALL(multiple_request_payments_network_interface(),
              GetDetailsForUpdateCard)
      .Times(0);
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardToCloud).Times(0);

  EXPECT_FALSE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      server_card));
}

// Tests that `AttemptToOfferCardholderNameUpdate` returns false and does not
// send `GetDetailsForUpdateCard` when the required strike delay has not passed.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCardholderNameUpdate_NotOfferedWithoutRequiredDelay) {
  CreditCard server_card = test::GetMaskedServerCard();
  CardholderNameFixFlowStrikeDatabase strike_db(&strike_database());
  strike_db.AddStrike(base::NumberToString(server_card.instrument_id()));

  EXPECT_CALL(multiple_request_payments_network_interface(),
              GetDetailsForUpdateCard)
      .Times(0);
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardToCloud).Times(0);

  EXPECT_FALSE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      server_card));
}

// Tests that `OnDidGetDetailsForUpdateCard` stores the context token and calls
// `ShowSaveCreditCardToCloud` with `kCardholderNameUpdateOnly` when the
// preflight request succeeds.
TEST_F(CreditCardSaveManagerTest,
       OnDidGetDetailsForUpdateCard_SuccessShowsPrompt) {
  CreditCard server_card = test::GetMaskedServerCard();

  EXPECT_CALL(multiple_request_payments_network_interface(),
              GetDetailsForUpdateCard)
      .WillOnce([](const payments::GetDetailsForUpdateCardRequestDetails&,
                   base::OnceCallback<void(
                       payments::PaymentsAutofillClient::PaymentsRpcResult,
                       const std::string&)> callback) {
        std::move(callback).Run(
            payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
            "test_context_token");
        return payments::RequestId("11223344");
      });
  EXPECT_CALL(payments_autofill_client(),
              ShowSaveCreditCardToCloud(
                  server_card, testing::IsEmpty(),
                  AllOf(Field(&SaveCreditCardOptions::show_prompt, true),
                        Field(&SaveCreditCardOptions::card_save_type,
                              payments::PaymentsAutofillClient::CardSaveType::
                                  kCardholderNameUpdateOnly)),
                  _));

  EXPECT_TRUE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      server_card));
  EXPECT_EQ(
      credit_card_save_manager().update_card_request_details()->context_token,
      "test_context_token");
}

// Tests that `OnDidGetDetailsForUpdateCard` shows the prompt for the card that
// the preflight request was sent for, even if another save flow runs while the
// request is pending.
TEST_F(CreditCardSaveManagerTest,
       OnDidGetDetailsForUpdateCard_ShowsPromptForCardFromPreflight) {
  CreditCard server_card = test::GetMaskedServerCard();
  base::OnceCallback<void(payments::PaymentsAutofillClient::PaymentsRpcResult,
                          const std::string&)>
      preflight_callback;
  EXPECT_CALL(multiple_request_payments_network_interface(),
              GetDetailsForUpdateCard)
      .WillOnce([&preflight_callback](
                    const payments::GetDetailsForUpdateCardRequestDetails&,
                    base::OnceCallback<void(
                        payments::PaymentsAutofillClient::PaymentsRpcResult,
                        const std::string&)> callback) {
        preflight_callback = std::move(callback);
        return payments::RequestId("11223344");
      });
  ASSERT_TRUE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      server_card));

  // Offer local CVC save for a different card while the preflight request is
  // pending.
  credit_card_save_manager().AttemptToOfferCvcLocalSave(
      test::WithCvc(test::GetCreditCard()));

  EXPECT_CALL(payments_autofill_client(),
              ShowSaveCreditCardToCloud(server_card, _, _, _));
  std::move(preflight_callback)
      .Run(payments::PaymentsAutofillClient::PaymentsRpcResult::kSuccess,
           "test_context_token");
}

// Test fixture for the cardholder name update flow after the
// GetDetailsForUpdateCard preflight request is sent.
class CreditCardSaveManagerCardholderNameUpdateTest
    : public CreditCardSaveManagerTest {
 protected:
  using PaymentsRpcResult = payments::PaymentsAutofillClient::PaymentsRpcResult;

  static constexpr char kContextToken[] = "test_context_token";

  // Expects the GetDetailsForUpdateCard preflight request to be sent, and
  // completes it with `result`.
  void ExpectPreflightResult(PaymentsRpcResult result) {
    EXPECT_CALL(multiple_request_payments_network_interface(),
                GetDetailsForUpdateCard)
        .WillOnce(
            [result](
                const payments::GetDetailsForUpdateCardRequestDetails&,
                base::OnceCallback<void(PaymentsRpcResult, const std::string&)>
                    callback) {
              std::move(callback).Run(result, kContextToken);
              return payments::RequestId("11223344");
            });
  }

  // Expects the UpdateCard request to be sent, and completes it with `result`.
  void ExpectUpdateCardResult(PaymentsRpcResult result) {
    EXPECT_CALL(multiple_request_payments_network_interface(), UpdateCard)
        .WillOnce(
            [result](const payments::UpdateCardRequestDetails&,
                     base::OnceCallback<void(PaymentsRpcResult)> callback) {
              std::move(callback).Run(result);
              return payments::RequestId("11223344");
            });
  }

  // Makes the offer prompt immediately report `user_decision`, with
  // `cardholder_name` as the name entered by the user.
  void SetPromptDecision(SaveCardOfferUserDecision user_decision,
                         const std::u16string& cardholder_name = u"Jane Doe") {
    UserProvidedCardDetails user_provided_card_details;
    user_provided_card_details.cardholder_name = cardholder_name;
    payments_autofill_client().SetCloudSaveCallbackOfferDecision(
        user_decision, user_provided_card_details);
  }

  int GetStrikes(const CreditCard& card) {
    return CardholderNameFixFlowStrikeDatabase(&strike_database())
        .GetStrikes(base::NumberToString(card.instrument_id()));
  }

  int GetMaxStrikesLimit() {
    return CardholderNameFixFlowStrikeDatabase(&strike_database())
        .GetMaxStrikesLimit();
  }
};

// Tests that the prompt is not shown and no strike is added for the card when
// the preflight request fails.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       PreflightFailed_DoesNotShowPromptOrAddStrike) {
  CreditCard server_card = test::GetMaskedServerCard();
  ExpectPreflightResult(PaymentsRpcResult::kTryAgainFailure);
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardToCloud).Times(0);

  EXPECT_TRUE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      server_card));
  EXPECT_EQ(GetStrikes(server_card), 0);
}

// Tests that accepting the prompt after the risk data is loaded sends an
// UpdateCard request with the expected details for the card the prompt was
// shown for, and clears the card's strikes.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       Accepted_SendsUpdateCardRequestForCardFromPrompt) {
  personal_data().test_payments_data_manager().SetPaymentsCustomerData(
      std::make_unique<PaymentsCustomerData>(/*customer_id=*/"123456"));
  CreditCard server_card = test::WithCvc(test::GetMaskedServerCard(), u"123");
  CardholderNameFixFlowStrikeDatabase strike_db(&strike_database());
  strike_db.AddStrikes(strike_db.GetMaxStrikesLimit() - 1,
                       base::NumberToString(server_card.instrument_id()));
  task_environment_.FastForwardBy(
      strike_db.GetRequiredDelaySinceLastStrike().value());

  ExpectPreflightResult(PaymentsRpcResult::kSuccess);
  payments::PaymentsAutofillClient::UploadSaveCardPromptCallback
      prompt_callback;
  EXPECT_CALL(payments_autofill_client(), ShowSaveCreditCardToCloud)
      .WillOnce(
          [&prompt_callback](
              const CreditCard&, const LegalMessageLines&,
              SaveCreditCardOptions,
              payments::PaymentsAutofillClient::UploadSaveCardPromptCallback
                  callback) { prompt_callback = std::move(callback); });
  ASSERT_TRUE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      server_card));

  // Offer local CVC save for a different card while the prompt is shown.
  credit_card_save_manager().AttemptToOfferCvcLocalSave(
      test::WithCvc(test::GetCreditCard(), u"456"));

  EXPECT_CALL(
      multiple_request_payments_network_interface(),
      UpdateCard(
          AllOf(
              Field(&payments::UpdateCardRequestDetails::app_locale,
                    base::i18n::GetKnownLanguageTag("en-US")),
              Field(
                  &payments::UpdateCardRequestDetails::billing_customer_number,
                  123456L),
              Field(&payments::UpdateCardRequestDetails::instrument_id,
                    server_card.instrument_id()),
              Field(&payments::UpdateCardRequestDetails::cardholder_name,
                    u"John Smith"),
              Field(&payments::UpdateCardRequestDetails::cvc, u"123"),
              Field(&payments::UpdateCardRequestDetails::context_token,
                    kContextToken),
              Field(&payments::UpdateCardRequestDetails::risk_data,
                    "some risk data")),
          _));
  UserProvidedCardDetails user_provided_card_details;
  user_provided_card_details.cardholder_name = u"John Smith";
  std::move(prompt_callback)
      .Run(SaveCardOfferUserDecision::kAccepted, user_provided_card_details);

  EXPECT_EQ(GetStrikes(server_card), 0);
}

// Tests that if the prompt is accepted before the risk data is loaded, the
// UpdateCard request is sent once the risk data is loaded.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       Accepted_SendsUpdateCardRequestAfterRiskDataIsLoaded) {
  payments_autofill_client().set_defer_load_risk_data_responses(true);
  ExpectPreflightResult(PaymentsRpcResult::kSuccess);
  SetPromptDecision(SaveCardOfferUserDecision::kAccepted);
  EXPECT_CALL(multiple_request_payments_network_interface(), UpdateCard)
      .Times(0);

  ASSERT_TRUE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      test::WithCvc(test::GetMaskedServerCard())));
  testing::Mock::VerifyAndClearExpectations(
      &multiple_request_payments_network_interface());

  EXPECT_CALL(multiple_request_payments_network_interface(),
              UpdateCard(Field(&payments::UpdateCardRequestDetails::risk_data,
                               "some risk data"),
                         _));
  ASSERT_EQ(payments_autofill_client().load_risk_data_callbacks().size(), 1u);
  std::move(payments_autofill_client().load_risk_data_callbacks().front())
      .Run("some risk data");
}

// Tests that declining the prompt adds the max number of strikes for the card
// and does not send an UpdateCard request.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest, Declined_AddsMaxStrikes) {
  CreditCard server_card = test::GetMaskedServerCard();
  ExpectPreflightResult(PaymentsRpcResult::kSuccess);
  SetPromptDecision(SaveCardOfferUserDecision::kDeclined);
  EXPECT_CALL(multiple_request_payments_network_interface(), UpdateCard)
      .Times(0);

  ASSERT_TRUE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      server_card));

  EXPECT_EQ(GetStrikes(server_card), GetMaxStrikesLimit());
}

// Tests that closing the prompt without accepting or declining adds a strike
// for the card and does not send an UpdateCard request.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest, Ignored_AddsStrike) {
  CreditCard server_card = test::GetMaskedServerCard();
  ExpectPreflightResult(PaymentsRpcResult::kSuccess);
  SetPromptDecision(SaveCardOfferUserDecision::kIgnored);
  EXPECT_CALL(multiple_request_payments_network_interface(), UpdateCard)
      .Times(0);

  ASSERT_TRUE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      server_card));

  EXPECT_EQ(GetStrikes(server_card), 1);
}

// Tests that a successful UpdateCard request shows the success confirmation
// and does not add a strike.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       UpdateCardSucceeded_ShowsSuccessConfirmation) {
  CreditCard server_card = test::WithCvc(test::GetMaskedServerCard());
  ExpectPreflightResult(PaymentsRpcResult::kSuccess);
  SetPromptDecision(SaveCardOfferUserDecision::kAccepted);
  ExpectUpdateCardResult(PaymentsRpcResult::kSuccess);
  EXPECT_CALL(payments_autofill_client(),
              CreditCardUploadCompleted(PaymentsRpcResult::kSuccess, _));

  ASSERT_TRUE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      server_card));

  // A strike is added upon failure, but not for a success.
  EXPECT_EQ(GetStrikes(server_card), 0);
}

// Tests that a failed UpdateCard request shows the failure confirmation and
// adds a strike for the card.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       UpdateCardFailed_ShowsFailureConfirmationAndAddsStrike) {
  CreditCard server_card = test::WithCvc(test::GetMaskedServerCard());
  ExpectPreflightResult(PaymentsRpcResult::kSuccess);
  SetPromptDecision(SaveCardOfferUserDecision::kAccepted);
  ExpectUpdateCardResult(PaymentsRpcResult::kPermanentFailure);
  EXPECT_CALL(
      payments_autofill_client(),
      CreditCardUploadCompleted(PaymentsRpcResult::kPermanentFailure, _));

  ASSERT_TRUE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      server_card));

  EXPECT_EQ(GetStrikes(server_card), 1);
}

// Tests that the prompt offer metric is logged when the prompt isn't offered
// because the card has reached the max number of strikes.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       Metrics_PromptOffer_MaxStrikesReached) {
  CreditCard server_card = test::GetMaskedServerCard();
  CardholderNameFixFlowStrikeDatabase strike_db(&strike_database());
  strike_db.AddStrikes(strike_db.GetMaxStrikesLimit(),
                       base::NumberToString(server_card.instrument_id()));
  task_environment_.FastForwardBy(
      strike_db.GetRequiredDelaySinceLastStrike().value());

  base::HistogramTester histogram_tester;
  credit_card_save_manager().AttemptToOfferCardholderNameUpdate(server_card);

  histogram_tester.ExpectUniqueSample(
      "Autofill.CardholderNameUpdateFlow.PromptOffer",
      autofill_metrics::SaveCardPromptOffer::kNotShownMaxStrikesReached, 1);
}

// Tests that the prompt offer metric is logged when the prompt isn't offered
// because the required delay since the last strike hasn't passed.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       Metrics_PromptOffer_RequiredDelayNotPassed) {
  CreditCard server_card = test::GetMaskedServerCard();
  CardholderNameFixFlowStrikeDatabase(&strike_database())
      .AddStrike(base::NumberToString(server_card.instrument_id()));

  base::HistogramTester histogram_tester;
  credit_card_save_manager().AttemptToOfferCardholderNameUpdate(server_card);

  histogram_tester.ExpectUniqueSample(
      "Autofill.CardholderNameUpdateFlow.PromptOffer",
      autofill_metrics::SaveCardPromptOffer::kNotShownRequiredDelay, 1);
}

// Tests that the preflight request result and latency are logged when the
// request succeeds.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       Metrics_GetDetailsForUpdateCardRequest_Success) {
  ExpectPreflightResult(PaymentsRpcResult::kSuccess);

  base::HistogramTester histogram_tester;
  credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      test::GetMaskedServerCard());

  histogram_tester.ExpectUniqueSample(
      "Autofill.CardholderNameUpdateFlow.GetDetailsForUpdateCardRequest.Result",
      autofill_metrics::PaymentsRpcResultMetric::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.CardholderNameUpdateFlow.GetDetailsForUpdateCardRequest."
      "Latency.Success",
      1);
}

// Tests that the preflight request result and latency are logged when the
// request fails.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       Metrics_GetDetailsForUpdateCardRequest_Failure) {
  ExpectPreflightResult(PaymentsRpcResult::kTryAgainFailure);

  base::HistogramTester histogram_tester;
  credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      test::GetMaskedServerCard());

  histogram_tester.ExpectUniqueSample(
      "Autofill.CardholderNameUpdateFlow.GetDetailsForUpdateCardRequest.Result",
      autofill_metrics::PaymentsRpcResultMetric::kFailure, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.CardholderNameUpdateFlow.GetDetailsForUpdateCardRequest."
      "Latency.Failure",
      1);
}

// Tests that the preflight request result and latency are logged when the
// request times out.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       Metrics_GetDetailsForUpdateCardRequest_Timeout) {
  ExpectPreflightResult(PaymentsRpcResult::kClientSideTimeout);

  base::HistogramTester histogram_tester;
  credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      test::GetMaskedServerCard());

  histogram_tester.ExpectUniqueSample(
      "Autofill.CardholderNameUpdateFlow.GetDetailsForUpdateCardRequest.Result",
      autofill_metrics::PaymentsRpcResultMetric::kTimeout, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.CardholderNameUpdateFlow.GetDetailsForUpdateCardRequest."
      "Latency.ClientSideTimeout",
      1);
}

// Tests that the UpdateCard request result and latency are logged when the
// request succeeds.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       Metrics_UpdateCardRequest_Success) {
  ExpectPreflightResult(PaymentsRpcResult::kSuccess);
  SetPromptDecision(SaveCardOfferUserDecision::kAccepted);
  ExpectUpdateCardResult(PaymentsRpcResult::kSuccess);

  base::HistogramTester histogram_tester;
  credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      test::GetMaskedServerCard());

  histogram_tester.ExpectUniqueSample(
      "Autofill.CardholderNameUpdateFlow.UpdateCardRequest.Result",
      autofill_metrics::PaymentsRpcResultMetric::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.CardholderNameUpdateFlow.UpdateCardRequest.Latency.Success", 1);
}

// Tests that the UpdateCard request result and latency are logged when the
// request fails.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       Metrics_UpdateCardRequest_Failure) {
  ExpectPreflightResult(PaymentsRpcResult::kSuccess);
  SetPromptDecision(SaveCardOfferUserDecision::kAccepted);
  ExpectUpdateCardResult(PaymentsRpcResult::kTryAgainFailure);

  base::HistogramTester histogram_tester;
  credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      test::GetMaskedServerCard());

  histogram_tester.ExpectUniqueSample(
      "Autofill.CardholderNameUpdateFlow.UpdateCardRequest.Result",
      autofill_metrics::PaymentsRpcResultMetric::kFailure, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.CardholderNameUpdateFlow.UpdateCardRequest.Latency.Failure", 1);
}

// Tests that the UpdateCard request result and latency are logged when the
// request times out.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       Metrics_UpdateCardRequest_Timeout) {
  ExpectPreflightResult(PaymentsRpcResult::kSuccess);
  SetPromptDecision(SaveCardOfferUserDecision::kAccepted);
  ExpectUpdateCardResult(PaymentsRpcResult::kClientSideTimeout);

  base::HistogramTester histogram_tester;
  credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      test::GetMaskedServerCard());

  histogram_tester.ExpectUniqueSample(
      "Autofill.CardholderNameUpdateFlow.UpdateCardRequest.Result",
      autofill_metrics::PaymentsRpcResultMetric::kTimeout, 1);
  histogram_tester.ExpectTotalCount(
      "Autofill.CardholderNameUpdateFlow.UpdateCardRequest."
      "Latency.ClientSideTimeout",
      1);
}

// Tests that `kEligible` is logged when the preflight request succeeds.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       Metrics_Eligibility_Eligible) {
  ExpectPreflightResult(PaymentsRpcResult::kSuccess);

  base::HistogramTester histogram_tester;
  credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      test::GetMaskedServerCard());

  histogram_tester.ExpectUniqueSample(
      "Autofill.CardholderNameUpdateFlow.Eligibility",
      autofill_metrics::CardholderNameUpdateFlowEligibility::kEligible, 1);
}

// Tests that `kPreflightFailed` is logged when the preflight request fails.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       Metrics_Eligibility_PreflightFailed) {
  ExpectPreflightResult(PaymentsRpcResult::kTryAgainFailure);

  base::HistogramTester histogram_tester;
  credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      test::GetMaskedServerCard());

  histogram_tester.ExpectUniqueSample(
      "Autofill.CardholderNameUpdateFlow.Eligibility",
      autofill_metrics::CardholderNameUpdateFlowEligibility::kPreflightFailed,
      1);
}

// Tests that `kBlockedByStrikeDatabaseMaxStrikes` is logged when the card has
// reached the max number of strikes.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       Metrics_Eligibility_BlockedByStrikeDatabaseMaxStrikes) {
  CreditCard server_card = test::GetMaskedServerCard();
  CardholderNameFixFlowStrikeDatabase strike_db(&strike_database());
  strike_db.AddStrikes(strike_db.GetMaxStrikesLimit(),
                       base::NumberToString(server_card.instrument_id()));
  task_environment_.FastForwardBy(
      strike_db.GetRequiredDelaySinceLastStrike().value());

  base::HistogramTester histogram_tester;
  credit_card_save_manager().AttemptToOfferCardholderNameUpdate(server_card);

  histogram_tester.ExpectUniqueSample(
      "Autofill.CardholderNameUpdateFlow.Eligibility",
      autofill_metrics::CardholderNameUpdateFlowEligibility::
          kBlockedByStrikeDatabaseMaxStrikes,
      1);
}

// Tests that `kBlockedByStrikeDatabaseRequiredDelayNotPassed` is logged when
// the required delay since the last strike hasn't passed.
TEST_F(CreditCardSaveManagerCardholderNameUpdateTest,
       Metrics_Eligibility_BlockedByStrikeDatabaseRequiredDelayNotPassed) {
  CreditCard server_card = test::GetMaskedServerCard();
  CardholderNameFixFlowStrikeDatabase(&strike_database())
      .AddStrike(base::NumberToString(server_card.instrument_id()));

  base::HistogramTester histogram_tester;
  credit_card_save_manager().AttemptToOfferCardholderNameUpdate(server_card);

  histogram_tester.ExpectUniqueSample(
      "Autofill.CardholderNameUpdateFlow.Eligibility",
      autofill_metrics::CardholderNameUpdateFlowEligibility::
          kBlockedByStrikeDatabaseRequiredDelayNotPassed,
      1);
}

#else  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

// Tests that `AttemptToOfferCardholderNameUpdate` returns false and does not
// send `GetDetailsForUpdateCard` on mobile, where the offer prompt is not
// available.
TEST_F(CreditCardSaveManagerTest,
       AttemptToOfferCardholderNameUpdate_NotOfferedOnMobile) {
  EXPECT_CALL(multiple_request_payments_network_interface(),
              GetDetailsForUpdateCard)
      .Times(0);

  EXPECT_FALSE(credit_card_save_manager().AttemptToOfferCardholderNameUpdate(
      test::GetMaskedServerCard()));
}

#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

}  // namespace autofill
