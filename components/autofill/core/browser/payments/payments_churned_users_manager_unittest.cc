// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/payments_churned_users_manager.h"

#include "base/functional/callback.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "components/autofill/core/browser/data_manager/payments/test_payments_data_manager.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/foundations/autofill_manager_test_api.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/foundations/test_autofill_driver.h"
#include "components/autofill/core/browser/foundations/test_browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/with_test_autofill_client_driver_manager.h"
#include "components/autofill/core/browser/payments/payments_churned_users_metrics.h"
#include "components/autofill/core/browser/payments/test_payments_autofill_client.h"
#include "components/autofill/core/browser/strike_databases/payments/payments_churned_users_strike_database.h"
#include "components/autofill/core/browser/strike_databases/payments/test_strike_database.h"
#include "components/autofill/core/browser/test_utils/autofill_form_test_util.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/unique_ids.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/strike_database/strike_database.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace autofill::payments {
namespace {

class MockPaymentsAutofillClient : public TestPaymentsAutofillClient {
 public:
  using TestPaymentsAutofillClient::TestPaymentsAutofillClient;
  ~MockPaymentsAutofillClient() override = default;

  MOCK_METHOD(void,
              ShowPaymentsChurnedUsersUI,
              (AccountInfo, base::OnceCallback<void(PaymentsUiClosedReason)>),
              (override));
};

class MockAutofillClient : public TestAutofillClient {
 public:
  MockAutofillClient() {
    set_payments_autofill_client(
        std::make_unique<testing::NiceMock<MockPaymentsAutofillClient>>(this));
    set_test_strike_database(std::make_unique<TestStrikeDatabase>());
  }
};

class PaymentsChurnedUsersManagerTest
    : public testing::Test,
      public WithTestAutofillClientDriverManager<MockAutofillClient,
                                                 TestAutofillDriver,
                                                 TestBrowserAutofillManager> {
 public:
  void SetUp() override {
    InitAutofillClient();
    CreateAndActivateAutofillDriver();
    AccountInfo account_info =
        autofill_client()
            .identity_test_environment()
            .MakePrimaryAccountAvailable("test@example.com",
                                         signin::ConsentLevel::kSignin);
    static_cast<TestPaymentsDataManager&>(
        payments_client().GetPaymentsDataManager())
        .SetAccountInfoForPayments(account_info.GetCoreAccountInfo());
  }

  MockPaymentsAutofillClient& payments_client() {
    return *static_cast<MockPaymentsAutofillClient*>(
        autofill_client().GetPaymentsAutofillClient());
  }

  void SimulateOnFieldTypesDetermined(bool is_credit_card_form,
                                      bool is_visible = true,
                                      size_t driver_index = 0) {
    FormData form_data = test::GetFormData(
        is_credit_card_form
            ? std::vector<FieldType>{CREDIT_CARD_NAME_FULL, CREDIT_CARD_NUMBER,
                                     CREDIT_CARD_EXP_MONTH,
                                     CREDIT_CARD_EXP_DATE_2_DIGIT_YEAR,
                                     CREDIT_CARD_VERIFICATION_CODE}
            : std::vector<FieldType>{NAME_FIRST, NAME_LAST, ADDRESS_HOME_LINE1,
                                     ADDRESS_HOME_ZIP});

    std::vector<FormFieldData> fields = form_data.ExtractFields();
    for (FormFieldData& field : fields) {
      field.set_is_visible(is_visible);
    }
    form_data.set_fields(std::move(fields));

    autofill_manager(driver_index)
        .OnFormsSeen({form_data}, {}, AutofillManagerTestApi::pass_key());
    task_environment_.RunUntilIdle();
  }

 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  test::AutofillUnitTestEnvironment autofill_test_environment_;
  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<PaymentsChurnedUsersManager> manager_;
};

// Tests that the Payments Churned Users UI is shown when all conditions for
// showing are met.
TEST_F(PaymentsChurnedUsersManagerTest, ShowUiTriggered) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);

  EXPECT_CALL(payments_client(),
              ShowPaymentsChurnedUsersUI(
                  testing::Property(&AccountInfo::GetEmail, "test@example.com"),
                  testing::_));
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);
}

// Tests that accepting the Payments Churned Users UI turns on the autofill
// credit card enabled pref.
TEST_F(PaymentsChurnedUsersManagerTest, AcceptCallbackTurnsOnPref) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);

  base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback;
  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI)
      .WillOnce([&](AccountInfo,
                    base::OnceCallback<void(PaymentsUiClosedReason)> callback) {
        closed_callback = std::move(callback);
      });
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);

  ASSERT_FALSE(autofill_client().GetPrefs()->GetBoolean(
      prefs::kAutofillCreditCardEnabled));
  ASSERT_TRUE(closed_callback);
  std::move(closed_callback).Run(PaymentsUiClosedReason::kAccepted);
  EXPECT_TRUE(autofill_client().GetPrefs()->GetBoolean(
      prefs::kAutofillCreditCardEnabled));
}

// Tests that the Payments Churned Users UI is not shown if the user is off the
// record.
TEST_F(PaymentsChurnedUsersManagerTest, OffTheRecord_ShowUiNotTriggered) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);
  autofill_client().set_is_off_the_record(true);

  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI).Times(0);
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);
}

// Tests that the Payments Churned Users UI is not shown if the feature flag is
// off.
TEST_F(PaymentsChurnedUsersManagerTest, FeatureFlagOff_ShowUiNotTriggered) {
  feature_list_.InitAndDisableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);

  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI).Times(0);
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);
}

// Tests that the Payments Churned Users UI is not shown if the user did not
// turn off the credit card enabled pref (for example, if an extension turned it
// off instead).
TEST_F(PaymentsChurnedUsersManagerTest,
       PrefNotUserControlled_ShowUiNotTriggered) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->ClearPref(prefs::kAutofillCreditCardEnabled);

  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI).Times(0);
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);
}

// Tests that the Payments Churned Users UI is not shown if the parsed form is
// not a credit card form.
TEST_F(PaymentsChurnedUsersManagerTest, NotCreditCardForm_ShowUiNotTriggered) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);

  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI).Times(0);
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/false);
}

// Tests that the Payments Churned Users UI is not shown if the credit card form
// is not visible.
TEST_F(PaymentsChurnedUsersManagerTest,
       NotVisibleCreditCardForm_ShowUiNotTriggered) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);

  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI).Times(0);
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true,
                                 /*is_visible=*/false);
}

// Tests that the Payments Churned Users UI is not shown if the credit card
// enabled pref is already turned on.
TEST_F(PaymentsChurnedUsersManagerTest, PrefAlreadyEnabled_ShowUiNotTriggered) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           true);

  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI).Times(0);
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);
}

// Tests that the Payments Churned Users UI is not shown if the user has reached
// the maximum number of strikes.
TEST_F(PaymentsChurnedUsersManagerTest, ShowUiNotTriggered_MaxStrikesReached) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);

  PaymentsChurnedUsersStrikeDatabase strike_database(
      autofill_client().GetStrikeDatabase());
  strike_database.AddStrikes(strike_database.GetMaxStrikesLimit());

  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI).Times(0);
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);
}

TEST_F(PaymentsChurnedUsersManagerTest,
       ShowUiTriggered_MaxStrikesReached_IgnoreStrikesFlagEnabled) {
  feature_list_.InitWithFeatures(
      {features::kAutofillEnableResurrectingPaymentsUsers,
       features::kAutofillIgnorePaymentsChurnedUsersStrikesForTesting},
      {});
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);

  PaymentsChurnedUsersStrikeDatabase strike_database(
      autofill_client().GetStrikeDatabase());
  strike_database.AddStrikes(strike_database.GetMaxStrikesLimit());

  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI);
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);
}

// Tests that cancelling the UI adds the maximum number of strikes to the
// strike database, preventing it from showing again.
TEST_F(PaymentsChurnedUsersManagerTest, CancelCallbackAddsStrikes) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);

  base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback;
  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI)
      .WillOnce([&](AccountInfo,
                    base::OnceCallback<void(PaymentsUiClosedReason)> callback) {
        closed_callback = std::move(callback);
      });
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);

  PaymentsChurnedUsersStrikeDatabase strike_database(
      autofill_client().GetStrikeDatabase());
  EXPECT_EQ(strike_database.GetStrikes(), 0);

  ASSERT_TRUE(closed_callback);
  std::move(closed_callback).Run(PaymentsUiClosedReason::kCancelled);

  EXPECT_EQ(strike_database.GetStrikes(), strike_database.GetMaxStrikesLimit());
}

// Tests that closing the UI adds a single strike to the strike database.
TEST_F(PaymentsChurnedUsersManagerTest, ClosedCallbackAddsStrike) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);

  base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback;
  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI)
      .WillOnce([&](AccountInfo,
                    base::OnceCallback<void(PaymentsUiClosedReason)> callback) {
        closed_callback = std::move(callback);
      });
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);

  PaymentsChurnedUsersStrikeDatabase strike_database(
      autofill_client().GetStrikeDatabase());
  EXPECT_EQ(strike_database.GetStrikes(), 0);

  ASSERT_TRUE(closed_callback);
  std::move(closed_callback).Run(PaymentsUiClosedReason::kClosed);

  EXPECT_EQ(strike_database.GetStrikes(), 1);
}

// Tests that the UI returning kUnknown adds zero strikes to the database.
TEST_F(PaymentsChurnedUsersManagerTest, UnknownCallbackAddsNoStrikes) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);

  base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback;
  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI)
      .WillOnce([&](AccountInfo,
                    base::OnceCallback<void(PaymentsUiClosedReason)> callback) {
        closed_callback = std::move(callback);
      });
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);

  PaymentsChurnedUsersStrikeDatabase strike_database(
      autofill_client().GetStrikeDatabase());
  EXPECT_EQ(strike_database.GetStrikes(), 0);

  ASSERT_TRUE(closed_callback);
  std::move(closed_callback).Run(PaymentsUiClosedReason::kUnknown);

  EXPECT_EQ(strike_database.GetStrikes(), 0);
}

// Tests that the UI returning kNotInteracted adds 1 strike to the database.
TEST_F(PaymentsChurnedUsersManagerTest, NotInteractedCallbackAddsStrike) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);

  base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback;
  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI)
      .WillOnce([&](AccountInfo,
                    base::OnceCallback<void(PaymentsUiClosedReason)> callback) {
        closed_callback = std::move(callback);
      });
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);

  PaymentsChurnedUsersStrikeDatabase strike_database(
      autofill_client().GetStrikeDatabase());
  EXPECT_EQ(strike_database.GetStrikes(), 0);

  ASSERT_TRUE(closed_callback);
  std::move(closed_callback).Run(PaymentsUiClosedReason::kNotInteracted);

  EXPECT_EQ(strike_database.GetStrikes(), 1);
}

// Tests that the UI returning kLostFocus adds 1 strike to the database.
TEST_F(PaymentsChurnedUsersManagerTest, LostFocusCallbackAddsStrike) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);

  base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback;
  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI)
      .WillOnce([&](AccountInfo,
                    base::OnceCallback<void(PaymentsUiClosedReason)> callback) {
        closed_callback = std::move(callback);
      });
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);

  PaymentsChurnedUsersStrikeDatabase strike_database(
      autofill_client().GetStrikeDatabase());
  EXPECT_EQ(strike_database.GetStrikes(), 0);

  ASSERT_TRUE(closed_callback);
  std::move(closed_callback).Run(PaymentsUiClosedReason::kLostFocus);

  EXPECT_EQ(strike_database.GetStrikes(), 1);
}

// Tests that accepting the UI adds max strikes to the strike database.
TEST_F(PaymentsChurnedUsersManagerTest, AcceptCallbackAddsMaxStrikes) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);

  PaymentsChurnedUsersStrikeDatabase strike_database(
      autofill_client().GetStrikeDatabase());
  base::OnceCallback<void(PaymentsUiClosedReason)> closed_callback;
  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI)
      .WillOnce([&](AccountInfo,
                    base::OnceCallback<void(PaymentsUiClosedReason)> callback) {
        closed_callback = std::move(callback);
      });
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);

  ASSERT_TRUE(closed_callback);
  std::move(closed_callback).Run(PaymentsUiClosedReason::kAccepted);

  EXPECT_EQ(strike_database.GetStrikes(), strike_database.GetMaxStrikesLimit());
}

// Tests that the NotShownReason metric is logged correctly for off the record.
TEST_F(PaymentsChurnedUsersManagerTest, Metrics_NotShownReason_OffTheRecord) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());
  autofill_client().set_is_off_the_record(true);

  base::HistogramTester histogram_tester;
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);

  histogram_tester.ExpectUniqueSample(
      "Autofill.PaymentsChurnedUsersUi.ShowResult",
      /*sample=*/
      autofill_metrics::PaymentsChurnedUsersUiShowResult::kOffTheRecord,
      /*expected_bucket_count=*/1);
}

// Tests that the NotShownReason metric is logged correctly for no cached form.
TEST_F(PaymentsChurnedUsersManagerTest, Metrics_NotShownReason_NoCachedForm) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  base::HistogramTester histogram_tester;
  // Trigger OnFieldTypesDetermined with an invalid form id that doesn't exist.
  manager_->OnFieldTypesDetermined(
      autofill_manager(), FormGlobalId(),
      AutofillManager::Observer::FieldTypeSource::kAutofillServer);

  histogram_tester.ExpectUniqueSample(
      "Autofill.PaymentsChurnedUsersUi.ShowResult",
      /*sample=*/
      autofill_metrics::PaymentsChurnedUsersUiShowResult::kNoCachedForm,
      /*expected_bucket_count=*/1);
}

// Tests that the NotShownReason metric is logged correctly for strike database.
TEST_F(PaymentsChurnedUsersManagerTest,
       Metrics_NotShownReason_StrikeDatabaseBlocked) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  // Add max strikes.
  PaymentsChurnedUsersStrikeDatabase* strike_database =
      manager_->GetStrikeDatabaseForTesting();
  if (strike_database) {
    while (!strike_database->ShouldBlockFeature()) {
      strike_database->AddStrike();
    }
  }

  base::HistogramTester histogram_tester;
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);

  histogram_tester.ExpectUniqueSample(
      "Autofill.PaymentsChurnedUsersUi.ShowResult",
      /*sample=*/
      autofill_metrics::PaymentsChurnedUsersUiShowResult::
          kStrikeDatabaseBlocked,
      /*expected_bucket_count=*/1);
}

// Tests that the NotShownReason metric is logged correctly for no visible form.
TEST_F(PaymentsChurnedUsersManagerTest, Metrics_NotShownReason_FormNotVisible) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  base::HistogramTester histogram_tester;
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true,
                                 /*is_visible=*/false);

  histogram_tester.ExpectUniqueSample(
      "Autofill.PaymentsChurnedUsersUi.ShowResult",
      /*sample=*/
      autofill_metrics::PaymentsChurnedUsersUiShowResult::
          kNoVisibleCreditCardForm,
      /*expected_bucket_count=*/1);
}

// Tests that the NotShownReason metric is logged correctly when the form is not
// a credit card form.
TEST_F(PaymentsChurnedUsersManagerTest,
       Metrics_NotShownReason_NotCreditCardForm) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  base::HistogramTester histogram_tester;
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/false);

  histogram_tester.ExpectUniqueSample(
      "Autofill.PaymentsChurnedUsersUi.ShowResult",
      /*sample=*/
      autofill_metrics::PaymentsChurnedUsersUiShowResult::
          kNoVisibleCreditCardForm,
      /*expected_bucket_count=*/1);
}

// Tests that the NotShownReason metric is logged correctly when pref is turned
// on.
TEST_F(PaymentsChurnedUsersManagerTest,
       Metrics_NotShownReason_PrefAlreadyTurnedOn) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           true);

  base::HistogramTester histogram_tester;
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);

  histogram_tester.ExpectUniqueSample(
      "Autofill.PaymentsChurnedUsersUi.ShowResult",
      /*sample=*/
      autofill_metrics::PaymentsChurnedUsersUiShowResult::kPrefAlreadyTurnedOn,
      /*expected_bucket_count=*/1);
}

// Tests that the NotShownReason metric is logged correctly when pref is not
// user controlled.
TEST_F(PaymentsChurnedUsersManagerTest,
       Metrics_NotShownReason_PrefNotUserControlled) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);
  autofill_client().GetPrefs()->SetManagedPref(
      prefs::kAutofillCreditCardEnabled, base::Value(false));

  base::HistogramTester histogram_tester;
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);

  histogram_tester.ExpectUniqueSample(
      "Autofill.PaymentsChurnedUsersUi.ShowResult",
      /*sample=*/
      autofill_metrics::PaymentsChurnedUsersUiShowResult::
          kPrefNotUserControlled,
      /*expected_bucket_count=*/1);
}

// Tests that the NotShownReason metric is logged correctly when no account info
// is present.
TEST_F(PaymentsChurnedUsersManagerTest,
       Metrics_NotShownReason_NoAccountInfoPresent) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);
  static_cast<TestPaymentsDataManager&>(
      payments_client().GetPaymentsDataManager())
      .SetAccountInfoForPayments(CoreAccountInfo());

  base::HistogramTester histogram_tester;
  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI).Times(0);
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);

  histogram_tester.ExpectUniqueSample(
      "Autofill.PaymentsChurnedUsersUi.ShowResult",
      /*sample=*/
      autofill_metrics::PaymentsChurnedUsersUiShowResult::kNoAccountInfoPresent,
      /*expected_bucket_count=*/1);
}

// Tests that the Payments Churned Users UI is not shown when notified by a
// subframe driver.
TEST_F(PaymentsChurnedUsersManagerTest, SubframeDriver_ShowUiNotTriggered) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);
  CreateAndActivateAutofillDriver({.parent = &autofill_driver(0)});

  base::HistogramTester histogram_tester;
  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI).Times(0);
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true,
                                 /*is_visible=*/true,
                                 /*driver_index=*/1);

  histogram_tester.ExpectTotalCount(
      "Autofill.PaymentsChurnedUsersUi.ShowResult", 0);
}

// Tests that the Payments Churned Users UI is not shown when notified by an
// embedded frame driver.
TEST_F(PaymentsChurnedUsersManagerTest, EmbeddedDriver_ShowUiNotTriggered) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);
  CreateAndActivateAutofillDriver({.is_embedded = true});

  base::HistogramTester histogram_tester;
  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI).Times(0);
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true,
                                 /*is_visible=*/true,
                                 /*driver_index=*/1);

  histogram_tester.ExpectTotalCount(
      "Autofill.PaymentsChurnedUsersUi.ShowResult", 0);
}

// Tests that the Payments Churned Users UI is not shown when notified by an
// inactive frame driver.
TEST_F(PaymentsChurnedUsersManagerTest, InactiveDriver_ShowUiNotTriggered) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);
  autofill_client().GetAutofillDriverFactory().RequirePrimaryMainFrame(false);
  DeactivateAutofillDriver(autofill_driver());

  base::HistogramTester histogram_tester;
  EXPECT_CALL(payments_client(), ShowPaymentsChurnedUsersUI).Times(0);
  SimulateOnFieldTypesDetermined(/*is_credit_card_form=*/true);

  histogram_tester.ExpectTotalCount(
      "Autofill.PaymentsChurnedUsersUi.ShowResult", 0);
}

// Tests that the Payments Churned Users UI is shown if the credit card fields
// of a form in the primary main frame are hosted in a child frame (e.g., a
// payment iframe that FormForest flattened into the main frame's form).
TEST_F(PaymentsChurnedUsersManagerTest,
       SubframeCreditCardFieldsInMainFrameForm_ShowUiTriggered) {
  feature_list_.InitAndEnableFeature(
      features::kAutofillEnableResurrectingPaymentsUsers);
  manager_ = std::make_unique<PaymentsChurnedUsersManager>(&autofill_client());

  autofill_client().GetPrefs()->SetBoolean(prefs::kAutofillCreditCardEnabled,
                                           false);

  FormData form_data = test::GetFormData(
      {CREDIT_CARD_NAME_FULL, CREDIT_CARD_NUMBER, CREDIT_CARD_EXP_MONTH,
       CREDIT_CARD_EXP_DATE_2_DIGIT_YEAR, CREDIT_CARD_VERIFICATION_CODE});
  // Simulate fields hosted in a cross-origin child frame.
  const LocalFrameToken subframe_token = test::MakeLocalFrameToken();
  const url::Origin subframe_origin =
      url::Origin::Create(GURL("https://payments.example"));
  std::vector<FormFieldData> fields = form_data.ExtractFields();
  for (FormFieldData& field : fields) {
    field.set_is_visible(true);
    field.set_host_frame(subframe_token);
    field.set_origin(subframe_origin);
  }
  form_data.set_fields(std::move(fields));

  base::HistogramTester histogram_tester;
  EXPECT_CALL(payments_client(),
              ShowPaymentsChurnedUsersUI(
                  testing::Property(&AccountInfo::GetEmail, "test@example.com"),
                  testing::_));
  autofill_manager().OnFormsSeen({form_data}, {},
                                 AutofillManagerTestApi::pass_key());

  // No failure reason (e.g., kNoVisibleCreditCardForm) is logged.
  histogram_tester.ExpectTotalCount(
      "Autofill.PaymentsChurnedUsersUi.ShowResult", 0);
}

}  // namespace
}  // namespace autofill::payments
