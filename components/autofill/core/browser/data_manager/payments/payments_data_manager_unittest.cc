// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"

#include <stddef.h>

#include <algorithm>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/i18n/language_tag.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "base/values.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager_test_api.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager_test_base.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager_test_util.h"
#include "components/autofill/core/browser/data_model/payments/bank_account.h"
#include "components/autofill/core/browser/data_model/payments/bnpl_issuer.h"
#include "components/autofill/core/browser/data_model/payments/credit_card_benefit_test_api.h"
#include "components/autofill/core/browser/data_model/payments/ewallet.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/test_autofill_client.h"
#include "components/autofill/core/browser/integrators/optimization_guide/mock_autofill_optimization_guide_decider.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/metrics/payments/mandatory_reauth_metrics.h"
#include "components/autofill/core/browser/payments/constants.h"
#include "components/autofill/core/browser/studies/autofill_experiments.h"
#include "components/autofill/core/browser/suggestions/payments/payments_suggestion_generator_util.h"
#include "components/autofill/core/browser/suggestions/suggestion.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/test_utils/autofill_testing_pref_service.h"
#include "components/autofill/core/browser/ui/autofill_image_fetcher_base.h"
#include "components/autofill/core/browser/ui/mock_autofill_image_fetcher.h"
#include "components/autofill/core/common/autofill_clock.h"
#include "components/autofill/core/common/autofill_constants.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/autofill_switches.h"
#include "components/autofill/core/common/credit_card_network_identifiers.h"
#include "components/autofill/core/common/form_data.h"
#include "components/facilitated_payments/core/features/features.h"
#include "components/prefs/testing_pref_service.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/signin/public/identity_manager/account_managed_status_finder.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/protocol/autofill_specifics.pb.h"
#include "components/sync/test/test_sync_service.h"
#include "components/version_info/version_info.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#include "base/android/scoped_java_ref.h"
#endif

namespace autofill {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::Pointee;
using ::testing::Property;
using ::testing::UnorderedElementsAre;
using ::testing::UnorderedElementsAreArray;

constexpr auto kArbitraryTime =
    base::Time::FromSecondsSinceUnixEpoch(86400 * 365 * 2);
constexpr auto kSomeLaterTime = kArbitraryTime + base::Seconds(1000);

template <typename T>
bool CompareElements(T* a, T* b) {
  return a->Compare(*b) < 0;
}

template <typename T>
bool ElementsEqual(T* a, T* b) {
  return a->Compare(*b) == 0;
}

// Verifies that two vectors have the same elements (according to T::Compare)
// while ignoring order. This is useful because multiple profiles or credit
// cards that are added to the SQLite DB within the same second will be returned
// in GUID (aka random) order.
template <typename T>
void ExpectSameElements(const std::vector<T*>& expectations,
                        const std::vector<T*>& results) {
  ASSERT_EQ(expectations.size(), results.size());

  std::vector<T*> expectations_copy = expectations;
  std::sort(expectations_copy.begin(), expectations_copy.end(),
            CompareElements<T>);
  std::vector<T*> results_copy = results;
  std::sort(results_copy.begin(), results_copy.end(), CompareElements<T>);

  EXPECT_EQ(
      std::ranges::mismatch(results_copy, expectations_copy, ElementsEqual<T>)
          .in1,
      results_copy.end());
}

url::Origin MakeOrigin(std::string_view url) {
  return url::Origin::Create(GURL(url));
}

class MockPaymentsDataManagerObserver : public PaymentsDataManager::Observer {
 public:
  MOCK_METHOD(void, OnPaymentsDataChanged, (), (override));
};

class PaymentsDataManagerHelper : public PaymentsDataManagerTestBase {
 protected:
  PaymentsDataManagerHelper() = default;

  void ResetPaymentsDataManager(bool use_sync_transport_mode = false,
                                const base::i18n::LanguageTag& app_locale =
                                    base::i18n::GetKnownLanguageTag("en-US"),
                                std::string country_code = "US") {
    payments_data_manager_.reset();
    MakePrimaryAccountAvailable(use_sync_transport_mode, identity_test_env_,
                                sync_service_);
    payments_data_manager_ = std::make_unique<PaymentsDataManager>(
        profile_database_service_, account_database_service_,
        /*image_fetcher=*/nullptr, prefs_.get(), &sync_service_,
        identity_test_env_.identity_manager(), GeoIpCountryCode(country_code),
        app_locale, autofill_client()->GetAutofillOptimizationGuideDecider());
    payments_data_manager_->Refresh();
    WaitForOnPaymentsDataChanged();
  }

  void WaitForOnPaymentsDataChanged() {
    testing::NiceMock<MockPaymentsDataManagerObserver> observer;
    base::RunLoop run_loop;
    ON_CALL(observer, OnPaymentsDataChanged)
        .WillByDefault(base::test::RunClosure(run_loop.QuitClosure()));
    base::ScopedObservation<PaymentsDataManager, PaymentsDataManager::Observer>
        observation{&observer};
    observation.Observe(payments_data_manager_.get());
    run_loop.Run();
  }

  PaymentsDataManager& payments_data_manager() {
    return *payments_data_manager_;
  }

  TestAutofillClient* autofill_client() { return &autofill_client_; }

  // Adds three local cards to the `payments_data_manager_`. The three cards are
  // different: two are from different companies and the third doesn't have a
  // number. All three have different owners and credit card number. This allows
  // to test the suggestions based on name as well as on credit card number.
  void SetUpReferenceLocalCreditCards() {
    ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 0U);

    CreditCard credit_card0("287151C8-6AB1-487C-9095-28E80BE5DA15");
    test::SetCreditCardInfo(&credit_card0, "Clyde Barrow",
                            "378282246310005" /* American Express */, "04",
                            "2999", "1");
    credit_card0.usage_history().set_use_count(3);
    credit_card0.usage_history().set_use_date(AutofillClock::Now() -
                                              base::Days(1));
    payments_data_manager().AddCreditCard(credit_card0);

    CreditCard credit_card1("1141084B-72D7-4B73-90CF-3D6AC154673B");
    credit_card1.usage_history().set_use_count(300);
    credit_card1.usage_history().set_use_date(AutofillClock::Now() -
                                              base::Days(10));
    test::SetCreditCardInfo(&credit_card1, "John Dillinger",
                            "4234567890123456" /* Visa */, "01", "2999", "1");
    payments_data_manager().AddCreditCard(credit_card1);

    CreditCard credit_card2("002149C1-EE28-4213-A3B9-DA243FFF021B");
    credit_card2.usage_history().set_use_count(1);
    credit_card2.usage_history().set_use_date(AutofillClock::Now() -
                                              base::Days(1));
    test::SetCreditCardInfo(&credit_card2, "Bonnie Parker",
                            "5105105105105100" /* Mastercard */, "12", "2999",
                            "1");
    payments_data_manager().AddCreditCard(credit_card2);
    WaitForOnPaymentsDataChanged();
    ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 3U);
  }

  // Add 2 credit cards. One local, one masked.
  void SetUpTwoCardTypes() {
    EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 0U);
    CreditCard masked_server_card;
    test::SetCreditCardInfo(&masked_server_card, "Elvis Presley", "3456", "04",
                            "2999", "1");
    masked_server_card.set_guid("00000000-0000-0000-0000-000000000007");
    masked_server_card.set_record_type(
        CreditCard::RecordType::kMaskedServerCard);
    masked_server_card.set_server_id("masked_id");
    masked_server_card.SetNetworkForMaskedCard(kVisaCard);
    masked_server_card.usage_history().set_use_count(15);
    test_api(payments_data_manager()).AddServerCreditCard(masked_server_card);
    WaitForOnPaymentsDataChanged();
    ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 1U);

    CreditCard local_card;
    test::SetCreditCardInfo(&local_card, "Freddy Mercury",
                            "4234567890123463",  // Visa
                            "08", "2999", "1");
    local_card.set_guid("00000000-0000-0000-0000-000000000009");
    local_card.set_record_type(CreditCard::RecordType::kLocalCard);
    local_card.usage_history().set_use_count(5);
    payments_data_manager().AddCreditCard(local_card);
    WaitForOnPaymentsDataChanged();
    ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 2U);
  }

  PaymentsAutofillTable* GetServerDataTable() {
    return payments_data_manager()
                   .IsSyncFeatureEnabledForPaymentsServerMetrics()
               ? profile_autofill_table_.get()
               : account_autofill_table_.get();
  }

  void RemoveByGUIDFromPaymentsDataManager(const std::string& guid) {
    payments_data_manager().RemoveByGUID(guid);
    WaitForOnPaymentsDataChanged();
  }

  void SetServerCards(const std::vector<CreditCard>& server_cards) {
    test::SetServerCreditCards(GetServerDataTable(), server_cards);
  }

  void AddOfferDataForTest(AutofillOfferData offer_data) {
    test_api(payments_data_manager())
        .AddOfferData(std::make_unique<AutofillOfferData>(offer_data));
  }

  void AddLocalIban(Iban& iban) {
    // AddAsLocalIban() expects only newly extracted IBANs in Iban::kUnknown
    // state to be saved.
    iban.set_record_type(Iban::kUnknown);
    iban.set_identifier(
        Iban::Guid(payments_data_manager().AddAsLocalIban(iban)));
    WaitForOnPaymentsDataChanged();
    iban.set_record_type(Iban::kLocalIban);
  }

  // Populates payments autofill table with credit card benefits data.
  void SetCreditCardBenefits(
      const std::vector<CreditCardBenefit>& credit_card_benefits) {
    GetServerDataTable()->SetCreditCardBenefits(credit_card_benefits);
  }

 private:
  TestAutofillClient autofill_client_;
  std::unique_ptr<PaymentsDataManager> payments_data_manager_;
};

class PaymentsDataManagerTest : public PaymentsDataManagerHelper,
                                public testing::Test {
 public:
  PaymentsDataManagerTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kAutofillEnableBuyNowPayLaterSyncing,
                              features::kAutofillEnableAiBasedAmountExtraction},
        /*disabled_features=*/{});
  }

 protected:
  void SetUp() override {
    SetUpTest();
    ResetPaymentsDataManager();
  }
  void TearDown() override { TearDownTest(); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class PaymentsDataManagerSyncTransportModeTest
    : public PaymentsDataManagerHelper,
      public testing::Test {
 protected:
  void SetUp() override {
    SetUpTest();
    ResetPaymentsDataManager(
        /*use_sync_transport_mode=*/true);
  }
  void TearDown() override { TearDownTest(); }
};

class PaymentsDataManagerServerTest : public PaymentsDataManagerHelper,
                                      public testing::TestWithParam<bool> {
 public:
  PaymentsDataManagerServerTest() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kAutofillEnableBuyNowPayLaterSyncing,
                              features::kAutofillEnableAiBasedAmountExtraction},
        /*disabled_features=*/{});
  }

  bool UseSyncTransportMode() { return GetParam(); }

 protected:
  void SetUp() override {
    SetUpTest();
    ResetPaymentsDataManager(UseSyncTransportMode());
    if (UseSyncTransportMode()) {
      CoreAccountInfo active_info =
          identity_test_env_.identity_manager()->GetPrimaryAccountInfo(
              signin::ConsentLevel::kSignin);
      SetUserOptedInWalletSyncTransport(prefs_.get(), active_info.account_id,
                                        true);
      payments_data_manager().Refresh();
      WaitForOnPaymentsDataChanged();
    }
  }
  void TearDown() override { TearDownTest(); }

  // Sets the `AutofillSettings` policy to block the `blocked_type` category on
  // `https://[*.]example.com`.
  void SetAutofillTypeBlockedForExampleCom(std::string_view blocked_type) {
    base::ListValue blocked_types;
    blocked_types.Append(blocked_type);
    base::DictValue entry;
    entry.Set("url_pattern", "https://[*.]example.com");
    entry.Set("blocked_types", std::move(blocked_types));
    base::ListValue blocked_list;
    blocked_list.Append(std::move(entry));
    static_cast<test::AutofillTestingPrefService*>(prefs_.get())
        ->SetManagedPref(prefs::kAutofillTypesBlocked, std::move(blocked_list));
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

INSTANTIATE_TEST_SUITE_P(,
                         PaymentsDataManagerServerTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "SyncTransportMode"
                                             : "SyncFeatureEnabled";
                         });

#if BUILDFLAG(IS_IOS)
// Tests that IBANs are neither loaded, saved, nor logged on iOS.
TEST_P(PaymentsDataManagerServerTest, IbansNotSupportedOnIos) {
  payments_data_manager().SetSyncingForTest(true);

  Iban local_iban = test::GetLocalIban();
  ASSERT_TRUE(profile_autofill_table_->AddLocalIban(local_iban));
  GetServerDataTable()->SetServerIbansForTesting({test::GetServerIban()});

  Iban unsaved_iban;
  unsaved_iban.set_value(std::u16string(test::kIbanValue16));
  EXPECT_TRUE(payments_data_manager().AddAsLocalIban(unsaved_iban).empty());
  EXPECT_FALSE(payments_data_manager().IsAutofillHasSeenIbanPrefEnabled());

  base::HistogramTester histogram_tester;
  ResetPaymentsDataManager(UseSyncTransportMode());

  EXPECT_FALSE(test_api(payments_data_manager()).AreIbansSupported());
  EXPECT_TRUE(payments_data_manager().GetLocalIbans().empty());
  EXPECT_TRUE(payments_data_manager().GetServerIbans().empty());
  EXPECT_TRUE(payments_data_manager().GetIbans().empty());
  EXPECT_TRUE(payments_data_manager().GetOrderedIbansToSuggest().empty());
  histogram_tester.ExpectTotalCount("Autofill.StoredIbanCount", 0);
}
#else
// Test that server IBANs can be added and automatically loaded/cached.
TEST_P(PaymentsDataManagerServerTest, AddAndReloadServerIbans) {
  Iban server_iban1 = test::GetServerIban();
  Iban server_iban2 = test::GetServerIban2();

  GetServerDataTable()->SetServerIbansForTesting({server_iban1, server_iban2});
  std::vector<const Iban*> expected_ibans = {&server_iban1, &server_iban2};
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
  ExpectSameElements(expected_ibans, payments_data_manager().GetServerIbans());

  // Reset the PaymentsDataManager. This tests that the personal data was saved
  // to the web database, and that we can load the IBANs from the web database.
  base::HistogramTester histogram_tester;
  ResetPaymentsDataManager(UseSyncTransportMode());

  // Verify that we've reloaded the IBANs from the web database.
  EXPECT_TRUE(test_api(payments_data_manager()).AreIbansSupported());
  ExpectSameElements(expected_ibans, payments_data_manager().GetServerIbans());
  histogram_tester.ExpectUniqueSample("Autofill.StoredIbanCount", 2, 1);
}

// Test that all (local and server) IBANs can be returned.
TEST_P(PaymentsDataManagerServerTest, GetIbans) {
  payments_data_manager().SetSyncingForTest(true);

  Iban local_iban1;
  local_iban1.set_value(std::u16string(test::kIbanValue16));
  Iban local_iban2;
  local_iban2.set_value(base::UTF8ToUTF16(std::string(test::kIbanValue_1)));
  Iban server_iban1 = test::GetServerIban();
  Iban server_iban2 = test::GetServerIban2();

  AddLocalIban(local_iban1);
  AddLocalIban(local_iban2);

  GetServerDataTable()->SetServerIbansForTesting({server_iban1, server_iban2});
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  std::vector<const Iban*> all_ibans = {&local_iban1, &local_iban2,
                                        &server_iban1, &server_iban2};
  ExpectSameElements(all_ibans, payments_data_manager().GetIbans());
}
#endif  // BUILDFLAG(IS_IOS)

// Tests that OnPaymentsDataLoaded is called after syncing.
TEST_F(PaymentsDataManagerTest, OnPaymentsDataLoaded) {
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {test::CreatePaymentInstrumentWithEwalletAccount(1234L)}));

  EXPECT_CALL(*static_cast<MockAutofillOptimizationGuideDecider*>(
                  autofill_client()->GetAutofillOptimizationGuideDecider()),
              OnPaymentsDataLoaded);

  // We need to call `Refresh()` to ensure that the payment instruments
  // are loaded from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
}

// Verifies that `AddCallbackAfterRefreshCompleted` immediately triggers
// the callback if no `Refresh()` operation is pending.
TEST_F(PaymentsDataManagerTest, AddCallbackAfterRefreshCompleted_NoRefresh) {
  base::test::TestFuture<void> future;
  payments_data_manager().AddCallbackAfterRefreshCompleted(
      future.GetCallback());
  EXPECT_TRUE(future.IsReady());
}

// Verifies that `AddCallbackAfterRefreshCompleted` triggers the callback after
// a `Refresh()` operation concluded.
TEST_F(PaymentsDataManagerTest,
       AddCallbackAfterRefreshCompleted_DuringRefresh) {
  base::test::TestFuture<void> future;
  payments_data_manager().Refresh();
  payments_data_manager().AddCallbackAfterRefreshCompleted(
      future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  // Check that the callback is called eventually.
  EXPECT_TRUE(future.Wait());
}

// Verifies that a `syncer::AUTOFILL_VALUABLE` change triggers a `Refresh()`,
// which reloads the offers written by the `ValuableSyncBridge`. The bridge
// writes them into the profile database.
TEST_F(PaymentsDataManagerTest, OnAutofillChangedBySync_AutofillValuable) {
  ASSERT_TRUE(payments_data_manager().GetAutofillOffers().empty());
  profile_autofill_table_->SetAutofillOffers(
      {test::GetPromoCodeOfferData(GURL("https://www.example.com"))});

  payments_data_manager().OnAutofillChangedBySync(syncer::AUTOFILL_VALUABLE);
  WaitForOnPaymentsDataChanged();

  EXPECT_EQ(payments_data_manager().GetAutofillOffers().size(), 1u);
}

#if !BUILDFLAG(IS_IOS)
// Test that a local IBAN is removed from suggestions when it has a matching
// prefix and suffix (either equal or starting with) and the same length as a
// server IBAN.
TEST_P(PaymentsDataManagerServerTest,
       GetIbansToSuggestRemovesLocalIbanThatMatchesServerIban) {
  payments_data_manager().SetSyncingForTest(true);

  // `local_iban` and `server_iban` have the same prefix, suffix and length.
  Iban local_iban;
  local_iban.set_value(u"FR76 3000 6000 0112 3456 7890 189");
  local_iban.usage_history().set_use_date(AutofillClock::Now() - base::Days(4));

  Iban server_iban(Iban::InstrumentId(1234567));
  server_iban.set_prefix(u"FR76");
  server_iban.set_suffix(u"0189");
  server_iban.usage_history().set_use_date(AutofillClock::Now() -
                                           base::Days(2));

  AddLocalIban(local_iban);

  GetServerDataTable()->SetServerIbansForTesting({server_iban});
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_THAT(payments_data_manager().GetOrderedIbansToSuggest(),
              ElementsAre(server_iban));
}

// Test that IBANs are ordered according to the frecency rating. All of the
// IBANs in this test case have the use count = 1.
TEST_P(PaymentsDataManagerServerTest, GetIbansToSuggestOrdersByFrecency) {
  payments_data_manager().SetSyncingForTest(true);

  Iban local_iban1 = test::GetLocalIban();
  local_iban1.usage_history().set_use_date(AutofillClock::Now() -
                                           base::Days(4));
  AddLocalIban(local_iban1);

  Iban local_iban2 = test::GetLocalIban2();
  local_iban2.usage_history().set_use_date(AutofillClock::Now() -
                                           base::Days(3));
  AddLocalIban(local_iban2);

  Iban server_iban2 = test::GetServerIban2();
  server_iban2.usage_history().set_use_date(AutofillClock::Now() -
                                            base::Days(2));

  Iban server_iban3 = test::GetServerIban3();
  server_iban3.usage_history().set_use_date(AutofillClock::Now() -
                                            base::Days(1));

  GetServerDataTable()->SetServerIbansForTesting({server_iban2, server_iban3});
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_THAT(
      payments_data_manager().GetOrderedIbansToSuggest(),
      ElementsAre(server_iban3, server_iban2, local_iban2, local_iban1));
}

TEST_F(PaymentsDataManagerTest, AddLocalIbans) {
  Iban iban1;
  iban1.set_value(std::u16string(test::kIbanValue16));
  iban1.set_nickname(u"Nickname for Iban");

  Iban iban2;
  iban2.set_value(base::UTF8ToUTF16(std::string(test::kIbanValue_1)));
  iban2.set_nickname(u"Original nickname");

  Iban iban2_with_different_nickname = iban2;
  iban2_with_different_nickname.set_nickname(u"Different nickname");

  // Attempt to add all three IBANs to the database. The first two should add
  // successfully, but the third should get skipped because its value is
  // identical to `iban2`.
  AddLocalIban(iban1);
  AddLocalIban(iban2);
  // Do not add `WaitForOnPaymentsDataChanged()` for this
  // `AddAsLocalIban` operation, as it will be terminated prematurely for
  // `iban2_with_different_nickname` due to the presence of an IBAN with the
  // same value.
  payments_data_manager().AddAsLocalIban(iban2_with_different_nickname);

  std::vector<const Iban*> ibans = {&iban1, &iban2};
  ExpectSameElements(ibans, payments_data_manager().GetLocalIbans());
}

TEST_F(PaymentsDataManagerTest, NoIbansAddedIfDisabled) {
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);

  Iban iban;
  iban.set_value(std::u16string(test::kIbanValue16));
  Iban iban1;
  iban1.set_value(base::UTF8ToUTF16(std::string(test::kIbanValue_1)));

  payments_data_manager().AddAsLocalIban(iban);
  payments_data_manager().AddAsLocalIban(iban1);

  EXPECT_EQ(payments_data_manager().GetLocalIbans().size(), 0U);
}

TEST_F(PaymentsDataManagerTest, AddingIbanUpdatesPref) {
  // The pref should always start disabled.
  ASSERT_FALSE(payments_data_manager().IsAutofillHasSeenIbanPrefEnabled());
  Iban iban;
  iban.set_value(std::u16string(test::kIbanValue16));

  payments_data_manager().AddAsLocalIban(iban);
  WaitForOnPaymentsDataChanged();
  // Adding an IBAN permanently enables the pref.
  EXPECT_TRUE(payments_data_manager().IsAutofillHasSeenIbanPrefEnabled());
}

TEST_F(PaymentsDataManagerTest, UpdateLocalIbans) {
  Iban iban;
  iban.set_value(std::u16string(test::kIbanValue16));
  iban.set_nickname(u"Nickname for Iban");
  AddLocalIban(iban);

  // Verify the `iban` has been added successfully.
  std::vector<const Iban*> ibans = {&iban};
  ExpectSameElements(ibans, payments_data_manager().GetLocalIbans());

  // Update the `iban` with new value.
  iban.set_value(u"GB98 MIDL 0700 9312 3456 78");
  payments_data_manager().UpdateIban(iban);
  WaitForOnPaymentsDataChanged();

  ibans = {&iban};
  ExpectSameElements(ibans, payments_data_manager().GetLocalIbans());

  // Update the `iban` with new nickname.
  iban.set_nickname(u"Another nickname");
  payments_data_manager().UpdateIban(iban);
  WaitForOnPaymentsDataChanged();

  ibans = {&iban};
  ExpectSameElements(ibans, payments_data_manager().GetLocalIbans());
}

TEST_F(PaymentsDataManagerTest, RemoveLocalIbans) {
  Iban iban;
  iban.set_value(std::u16string(test::kIbanValue16));
  iban.set_nickname(u"Nickname for Iban");
  AddLocalIban(iban);

  // Verify the `iban` has been added successfully.
  std::vector<const Iban*> ibans = {&iban};
  ExpectSameElements(ibans, payments_data_manager().GetLocalIbans());

  RemoveByGUIDFromPaymentsDataManager(iban.guid());
  EXPECT_TRUE(payments_data_manager().GetLocalIbans().empty());

  // Verify that removal of a GUID that doesn't exist won't crash.
  // `RemoveByGUIDFromPaymentsDataManager()` can't be used, since it try
  // waiting for the removal to complete.
  payments_data_manager().RemoveByGUID(iban.guid());
}

TEST_F(PaymentsDataManagerTest, RecordIbanUsage_LocalIban) {
  base::HistogramTester histogram_tester;
  // Create the test clock and set the time to a specific value.
  AdvanceClock(kArbitraryTime - base::Time::Now());
  Iban local_iban;
  local_iban.set_value(u"FR76 3000 6000 0112 3456 7890 189");
  EXPECT_EQ(local_iban.usage_history().use_count(), 1u);
  EXPECT_EQ(local_iban.usage_history().use_date(), kArbitraryTime);
  EXPECT_EQ(local_iban.usage_history().modification_date(), kArbitraryTime);

  AddLocalIban(local_iban);

  // Set the current time to sometime later.
  AdvanceClock(kSomeLaterTime - base::Time::Now());

  // Use `local_iban`, then verify usage stats.
  EXPECT_EQ(payments_data_manager().GetLocalIbans().size(), 1u);
  payments_data_manager().RecordUseOfIban(local_iban);
  WaitForOnPaymentsDataChanged();
  histogram_tester.ExpectTotalCount(
      "Autofill.DaysSinceLastUse.StoredIban.Local", 1);
  EXPECT_EQ(local_iban.usage_history().use_count(), 2u);
  EXPECT_EQ(local_iban.usage_history().use_date(), kSomeLaterTime);
  EXPECT_EQ(local_iban.usage_history().modification_date(), kArbitraryTime);
}

TEST_P(PaymentsDataManagerServerTest, RecordIbanUsage_ServerIban) {
  base::HistogramTester histogram_tester;
  // Create the test clock and set the time to a specific value.
  AdvanceClock(kArbitraryTime - base::Time::Now());
  Iban server_iban = test::GetServerIban();
  EXPECT_EQ(server_iban.usage_history().use_count(), 1u);
  EXPECT_EQ(server_iban.usage_history().use_date(), kArbitraryTime);
  EXPECT_EQ(server_iban.usage_history().modification_date(), kArbitraryTime);
  GetServerDataTable()->SetServerIbansForTesting({server_iban});
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Set the current time to sometime later.
  AdvanceClock(kSomeLaterTime - base::Time::Now());

  // Use `server_iban`, then verify usage stats.
  EXPECT_EQ(payments_data_manager().GetServerIbans().size(), 1u);
  payments_data_manager().RecordUseOfIban(server_iban);
  WaitForOnPaymentsDataChanged();
  histogram_tester.ExpectTotalCount(
      "Autofill.DaysSinceLastUse.StoredIban.Server", 1);
  EXPECT_EQ(server_iban.usage_history().use_count(), 2u);
  EXPECT_EQ(server_iban.usage_history().use_date(), kSomeLaterTime);
  EXPECT_EQ(server_iban.usage_history().modification_date(), kArbitraryTime);
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_F(PaymentsDataManagerTest, AddUpdateRemoveCreditCards) {
  CreditCard credit_card0(base::Uuid::GenerateRandomV4().AsLowercaseString());
  test::SetCreditCardInfo(&credit_card0, "John Dillinger",
                          "4234567890123456" /* Visa */, "01", "2999", "1");
  credit_card0.SetNickname(u"card zero");

  CreditCard credit_card1(base::Uuid::GenerateRandomV4().AsLowercaseString());
  test::SetCreditCardInfo(&credit_card1, "Bonnie Parker",
                          "5105105105105100" /* Mastercard */, "12", "2999",
                          "1");

  CreditCard credit_card2(base::Uuid::GenerateRandomV4().AsLowercaseString());
  test::SetCreditCardInfo(&credit_card2, "Clyde Barrow",
                          "378282246310005" /* American Express */, "04",
                          "2999", "1");
  credit_card2.SetNickname(u"card two");

  // Add two test credit cards to the database.
  payments_data_manager().AddCreditCard(credit_card0);
  payments_data_manager().AddCreditCard(credit_card1);

  WaitForOnPaymentsDataChanged();

  EXPECT_THAT(
      payments_data_manager().GetCreditCards(),
      UnorderedElementsAre(Pointee(credit_card0), Pointee(credit_card1)));

  // Update, remove, and add.
  credit_card0.SetRawInfo(CREDIT_CARD_NAME_FULL, u"Joe");
  credit_card0.SetNickname(u"new card zero");
  payments_data_manager().UpdateCreditCard(credit_card0);
  RemoveByGUIDFromPaymentsDataManager(credit_card1.guid());
  payments_data_manager().AddCreditCard(credit_card2);

  WaitForOnPaymentsDataChanged();

  EXPECT_THAT(
      payments_data_manager().GetCreditCards(),
      UnorderedElementsAre(Pointee(credit_card0), Pointee(credit_card2)));

  // Reset the PaymentsDataManager.  This tests that the personal data was saved
  // to the web database, and that we can load the credit cards from the web
  // database.
  ResetPaymentsDataManager();

  // Verify that we've loaded the credit cards from the web database.
  EXPECT_THAT(
      payments_data_manager().GetCreditCards(),
      UnorderedElementsAre(Pointee(credit_card0), Pointee(credit_card2)));

  // Add a server card.
  CreditCard credit_card3(base::Uuid::GenerateRandomV4().AsLowercaseString());
  test::SetCreditCardInfo(&credit_card3, "Jane Doe", "1111", "04", "2999", "1");
  credit_card3.set_record_type(CreditCard::RecordType::kMaskedServerCard);
  credit_card3.set_server_id("server_id");
  credit_card3.SetNetworkForMaskedCard(kVisaCard);

  test_api(payments_data_manager()).AddServerCreditCard(credit_card3);
  WaitForOnPaymentsDataChanged();

  EXPECT_EQ(payments_data_manager().GetCreditCards()[2]->Compare(credit_card3),
            0);

  // Must not add a duplicate server card with same GUID.
  MockPaymentsDataManagerObserver observer;
  EXPECT_CALL(observer, OnPaymentsDataChanged).Times(0);
  base::ScopedObservation<PaymentsDataManager, PaymentsDataManager::Observer>
      observation{&observer};
  observation.Observe(&payments_data_manager());
  test_api(payments_data_manager()).AddServerCreditCard(credit_card3);
  ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 3U);
  EXPECT_EQ(payments_data_manager().GetCreditCards()[2]->Compare(credit_card3),
            0);

  // Must not add a duplicate card with same contents as another server card.
  CreditCard duplicate_server_card(credit_card3);
  duplicate_server_card.set_guid(
      base::Uuid::GenerateRandomV4().AsLowercaseString());
  test_api(payments_data_manager()).AddServerCreditCard(duplicate_server_card);
  ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 3U);
  EXPECT_EQ(payments_data_manager().GetCreditCards()[2]->Compare(credit_card3),
            0);
}

// Adds two local cards and one server cards with different modification dates.
// - `local_card1`'s modification date doesn't fall in the removal range, but
//   its CVC does. Expect that the CVC is cleared.
// - `local_card2`'s and `server_card`'s modification dates fall in the removal
//   range. Expect that only the local card is removed.
TEST_F(PaymentsDataManagerTest, RemoveLocalDataModifiedBetween) {
  AdvanceClock(kArbitraryTime - base::Time::Now());
  CreditCard local_card1 = test::GetCreditCard();
  // PaymentsAutofillTable sets modification dates when adding/updating.
  payments_data_manager().AddCreditCard(local_card1);
  WaitForOnPaymentsDataChanged();

  CreditCard local_card2 = test::GetCreditCard2();
  AdvanceClock(base::Minutes(2));
  payments_data_manager().AddCreditCard(local_card2);
  WaitForOnPaymentsDataChanged();

  payments_data_manager().UpdateLocalCvc(local_card1.guid(), u"234");
  WaitForOnPaymentsDataChanged();

  CreditCard server_card = test::GetMaskedServerCard();
  AdvanceClock(base::Minutes(3));
  test_api(payments_data_manager()).AddServerCreditCard(server_card);
  WaitForOnPaymentsDataChanged();

  payments_data_manager().RemoveLocalDataModifiedBetween(
      kArbitraryTime + base::Minutes(1), kArbitraryTime + base::Minutes(10));
  WaitForOnPaymentsDataChanged();
  local_card1.clear_cvc();
  EXPECT_THAT(payments_data_manager().GetLocalCreditCards(),
              UnorderedElementsAre(Pointee(local_card1)));
  // TODO(crbug.com/40276087): `CreditCard::operator==()` compares GUIDs even
  // for server cards, which change after every load from the database.
  std::vector<const CreditCard*> server_cards =
      payments_data_manager().GetServerCreditCards();
  ASSERT_EQ(server_cards.size(), 1u);
  EXPECT_EQ(server_cards[0]->Compare(server_card), 0);
}

TEST_F(PaymentsDataManagerTest, RecordUseOfCard) {
  AdvanceClock(kArbitraryTime - base::Time::Now());
  CreditCard card = test::GetCreditCard();
  ASSERT_EQ(card.usage_history().use_count(), 1u);
  ASSERT_EQ(card.usage_history().use_date(), kArbitraryTime);
  ASSERT_EQ(card.usage_history().modification_date(), kArbitraryTime);
  payments_data_manager().AddCreditCard(card);
  WaitForOnPaymentsDataChanged();

  AdvanceClock(kSomeLaterTime - base::Time::Now());
  payments_data_manager().RecordUseOfCard(card);
  WaitForOnPaymentsDataChanged();

  const CreditCard* pdm_card =
      payments_data_manager().GetCreditCardByGUID(card.guid());
  ASSERT_TRUE(pdm_card);
  EXPECT_EQ(pdm_card->usage_history().use_count(), 2u);
  EXPECT_EQ(pdm_card->usage_history().use_date(), kSomeLaterTime);
  EXPECT_EQ(pdm_card->usage_history().modification_date(), kArbitraryTime);
}

// Test that UpdateLocalCvc function working as expected.
TEST_F(PaymentsDataManagerTest, UpdateLocalCvc) {
  CreditCard credit_card = test::GetCreditCard();
  const std::u16string kCvc = u"111";
  credit_card.set_cvc(kCvc);
  payments_data_manager().AddCreditCard(credit_card);
  WaitForOnPaymentsDataChanged();
  ASSERT_EQ(payments_data_manager().GetLocalCreditCards().size(), 1U);
  EXPECT_EQ(payments_data_manager().GetLocalCreditCards()[0]->cvc(), kCvc);

  const std::u16string kNewCvc = u"222";
  payments_data_manager().UpdateLocalCvc(credit_card.guid(), kNewCvc);
  WaitForOnPaymentsDataChanged();
  ASSERT_EQ(payments_data_manager().GetLocalCreditCards().size(), 1U);
  EXPECT_EQ(payments_data_manager().GetLocalCreditCards()[0]->cvc(), kNewCvc);
}

// Test that verify add, update, remove server cvc function working as expected.
TEST_P(PaymentsDataManagerServerTest, ServerCvc) {
  const std::u16string kCvc = u"111";
  CreditCard credit_card = test::GetMaskedServerCard();
  SetServerCards({credit_card});

  // Add an empty cvc will fail a CHECK().
  EXPECT_DEATH_IF_SUPPORTED(payments_data_manager().AddServerCvc(1, u""), "");

  payments_data_manager().AddServerCvc(credit_card.instrument_id(), kCvc);
  WaitForOnPaymentsDataChanged();
  ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 1U);
  EXPECT_EQ(payments_data_manager().GetCreditCards()[0]->cvc(), kCvc);

  // Update an empty cvc will fail a CHECK().
  EXPECT_DEATH_IF_SUPPORTED(
      payments_data_manager().UpdateServerCvc(credit_card.instrument_id(), u""),
      "");
  // Update an non-exist card cvc will fail a CHECK().
  EXPECT_DEATH_IF_SUPPORTED(payments_data_manager().UpdateServerCvc(99999, u""),
                            "");

  const std::u16string kNewCvc = u"222";
  payments_data_manager().UpdateServerCvc(credit_card.instrument_id(), kNewCvc);
  WaitForOnPaymentsDataChanged();
  EXPECT_EQ(payments_data_manager().GetCreditCards()[0]->cvc(), kNewCvc);

  payments_data_manager().RemoveServerCvc(credit_card.instrument_id());
  WaitForOnPaymentsDataChanged();
  ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 1U);
  EXPECT_TRUE(payments_data_manager().GetCreditCards()[0]->cvc().empty());
}

// Test that verify clear server cvc function working as expected.
TEST_P(PaymentsDataManagerServerTest, ClearServerCvc) {
  // Add a server card cvc.
  const std::u16string kCvc = u"111";
  CreditCard credit_card = test::GetMaskedServerCard();
  SetServerCards({credit_card});
  payments_data_manager().AddServerCvc(credit_card.instrument_id(), kCvc);
  WaitForOnPaymentsDataChanged();
  ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 1U);
  EXPECT_EQ(payments_data_manager().GetCreditCards()[0]->cvc(), kCvc);

  // After we clear server cvcs we should expect empty cvc.
  payments_data_manager().ClearServerCvcs();
  WaitForOnPaymentsDataChanged();
  EXPECT_TRUE(payments_data_manager().GetCreditCards()[0]->cvc().empty());
}

// Test that a new credit card has its basic information set.
TEST_F(PaymentsDataManagerTest, AddCreditCard_BasicInformation) {
  // Create the test clock and set the time to a specific value.
  AdvanceClock(kArbitraryTime - base::Time::Now());

  // Add a credit card to the database.
  CreditCard credit_card(base::Uuid::GenerateRandomV4().AsLowercaseString());
  test::SetCreditCardInfo(&credit_card, "John Dillinger",
                          "4234567890123456" /* Visa */, "01", "2999", "1");
  payments_data_manager().AddCreditCard(credit_card);

  // Reload the database.
  ResetPaymentsDataManager();

  // Verify the addition.
  const std::vector<const CreditCard*>& results =
      payments_data_manager().GetCreditCards();
  ASSERT_EQ(results.size(), 1U);
  EXPECT_EQ(credit_card.Compare(*results[0]), 0);

  // Make sure the use count and use date were set.
  EXPECT_EQ(results[0]->usage_history().use_count(), 1U);
  EXPECT_EQ(results[0]->usage_history().use_date(), kArbitraryTime);
  EXPECT_EQ(results[0]->usage_history().modification_date(), kArbitraryTime);
}

// Test filling credit cards with unicode strings and crazy characters.
TEST_F(PaymentsDataManagerTest, AddCreditCard_CrazyCharacters) {
  std::vector<CreditCard> cards;
  CreditCard card1;
  card1.SetRawInfo(CREDIT_CARD_NAME_FULL,
                   u"\u751f\u6d3b\u5f88\u6709\u89c4\u5f8b "
                   u"\u4ee5\u73a9\u4e3a\u4e3b");
  card1.SetRawInfo(CREDIT_CARD_NUMBER, u"6011111111111117");
  card1.SetRawInfo(CREDIT_CARD_EXP_MONTH, u"12");
  card1.SetRawInfo(CREDIT_CARD_EXP_4_DIGIT_YEAR, u"2011");
  cards.push_back(card1);

  CreditCard card2;
  card2.SetRawInfo(CREDIT_CARD_NAME_FULL, u"John Williams");
  card2.SetRawInfo(CREDIT_CARD_NUMBER, u"WokoAwesome12345");
  card2.SetRawInfo(CREDIT_CARD_EXP_MONTH, u"10");
  card2.SetRawInfo(CREDIT_CARD_EXP_4_DIGIT_YEAR, u"2015");
  cards.push_back(card2);

  CreditCard card3;
  card3.SetRawInfo(CREDIT_CARD_NAME_FULL,
                   u"\u0623\u062d\u0645\u062f\u064a "
                   u"\u0646\u062c\u0627\u062f "
                   u"\u0644\u0645\u062d\u0627\u0648\u0644\u0647 "
                   u"\u0627\u063a\u062a\u064a\u0627\u0644 "
                   u"\u0641\u064a \u0645\u062f\u064a\u0646\u0629 "
                   u"\u0647\u0645\u062f\u0627\u0646 ");
  card3.SetRawInfo(CREDIT_CARD_NUMBER,
                   u"\u092a\u0941\u0928\u0930\u094d\u091c\u0940"
                   u"\u0935\u093f\u0924 \u0939\u094b\u0917\u093e "
                   u"\u0928\u093e\u0932\u0902\u0926\u093e");
  card3.SetRawInfo(CREDIT_CARD_EXP_MONTH, u"10");
  card3.SetRawInfo(CREDIT_CARD_EXP_4_DIGIT_YEAR, u"2015");
  cards.push_back(card3);

  CreditCard card4;
  card4.SetRawInfo(CREDIT_CARD_NAME_FULL,
                   u"\u039d\u03ad\u03b5\u03c2 "
                   u"\u03c3\u03c5\u03b3\u03c7\u03c9\u03bd\u03b5"
                   u"\u03cd\u03c3\u03b5\u03b9\u03c2 "
                   u"\u03ba\u03b1\u03b9 "
                   u"\u03ba\u03b1\u03c4\u03b1\u03c1\u03b3\u03ae"
                   u"\u03c3\u03b5\u03b9\u03c2");
  card4.SetRawInfo(CREDIT_CARD_NUMBER, u"00000000000000000000000");
  card4.SetRawInfo(CREDIT_CARD_EXP_MONTH, u"01");
  card4.SetRawInfo(CREDIT_CARD_EXP_4_DIGIT_YEAR, u"2016");
  cards.push_back(card4);

  for (const CreditCard& card : cards) {
    payments_data_manager().AddCreditCard(card);
  }

  WaitForOnPaymentsDataChanged();

  ASSERT_EQ(cards.size(), payments_data_manager().GetCreditCards().size());
  for (size_t i = 0; i < cards.size(); ++i) {
    EXPECT_TRUE(std::ranges::contains(
        cards, *payments_data_manager().GetCreditCards()[i]));
  }
}

// Test invalid credit card numbers typed in settings UI should be saved as-is.
TEST_F(PaymentsDataManagerTest, AddCreditCard_Invalid) {
  CreditCard card;
  card.SetRawInfo(CREDIT_CARD_NUMBER, u"Not_0123-5Checked");
  payments_data_manager().AddCreditCard(card);

  WaitForOnPaymentsDataChanged();

  ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 1u);
  ASSERT_EQ(card, *payments_data_manager().GetCreditCards()[0]);
}

TEST_P(PaymentsDataManagerServerTest, GetCreditCardByServerId) {
  CreditCard card = test::GetMaskedServerCardVisa();
  card.set_server_id("server id");
  test_api(payments_data_manager()).AddServerCreditCard(card);
  WaitForOnPaymentsDataChanged();

  ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 1u);
  EXPECT_TRUE(payments_data_manager().GetCreditCardByServerId("server id"));
  EXPECT_FALSE(
      payments_data_manager().GetCreditCardByServerId("non-existing id"));
}

TEST_F(PaymentsDataManagerTest, UpdateUnverifiedCreditCards) {
  // Start with unverified data.
  CreditCard credit_card = test::GetCreditCard();
  EXPECT_FALSE(credit_card.is_user_confirmed());

  // Add the data to the database.
  payments_data_manager().AddCreditCard(credit_card);
  WaitForOnPaymentsDataChanged();

  EXPECT_THAT(payments_data_manager().GetCreditCards(),
              UnorderedElementsAre(Pointee(credit_card)));

  // Try to update with just the origin changed.
  CreditCard original_credit_card(credit_card);
  credit_card.set_is_user_confirmed(true);
  EXPECT_TRUE(credit_card.is_user_confirmed());
  payments_data_manager().UpdateCreditCard(credit_card);

  // Credit Card origin should not be overwritten.
  EXPECT_THAT(payments_data_manager().GetCreditCards(),
              UnorderedElementsAre(Pointee(original_credit_card)));

  // Try to update with data changed as well.
  credit_card.SetRawInfo(CREDIT_CARD_NAME_FULL, u"Joe");
  payments_data_manager().UpdateCreditCard(credit_card);
  WaitForOnPaymentsDataChanged();

  EXPECT_THAT(payments_data_manager().GetCreditCards(),
              UnorderedElementsAre(Pointee(credit_card)));
}

TEST_F(PaymentsDataManagerTest, SetUniqueCreditCardLabels) {
  CreditCard credit_card0(base::Uuid::GenerateRandomV4().AsLowercaseString());
  credit_card0.SetRawInfo(CREDIT_CARD_NAME_FULL, u"John");
  CreditCard credit_card1(base::Uuid::GenerateRandomV4().AsLowercaseString());
  credit_card1.SetRawInfo(CREDIT_CARD_NAME_FULL, u"Paul");
  CreditCard credit_card2(base::Uuid::GenerateRandomV4().AsLowercaseString());
  credit_card2.SetRawInfo(CREDIT_CARD_NAME_FULL, u"Ringo");
  CreditCard credit_card3(base::Uuid::GenerateRandomV4().AsLowercaseString());
  credit_card3.SetRawInfo(CREDIT_CARD_NAME_FULL, u"Other");
  CreditCard credit_card4(base::Uuid::GenerateRandomV4().AsLowercaseString());
  credit_card4.SetRawInfo(CREDIT_CARD_NAME_FULL, u"Ozzy");
  CreditCard credit_card5(base::Uuid::GenerateRandomV4().AsLowercaseString());
  credit_card5.SetRawInfo(CREDIT_CARD_NAME_FULL, u"Dio");

  // Add the test credit cards to the database.
  payments_data_manager().AddCreditCard(credit_card0);
  payments_data_manager().AddCreditCard(credit_card1);
  payments_data_manager().AddCreditCard(credit_card2);
  payments_data_manager().AddCreditCard(credit_card3);
  payments_data_manager().AddCreditCard(credit_card4);
  payments_data_manager().AddCreditCard(credit_card5);

  // Reset the PaymentsDataManager.  This tests that the personal data was saved
  // to the web database, and that we can load the credit cards from the web
  // database.
  ResetPaymentsDataManager();

  EXPECT_THAT(
      payments_data_manager().GetCreditCards(),
      UnorderedElementsAre(Pointee(credit_card0), Pointee(credit_card1),
                           Pointee(credit_card2), Pointee(credit_card3),
                           Pointee(credit_card4), Pointee(credit_card5)));
}

TEST_F(PaymentsDataManagerTest, SetEmptyCreditCard) {
  CreditCard credit_card0(base::Uuid::GenerateRandomV4().AsLowercaseString());
  test::SetCreditCardInfo(&credit_card0, "", "", "", "", "");

  // Add the empty credit card to the database.
  payments_data_manager().AddCreditCard(credit_card0);

  // Note: no refresh here.

  // Reset the PaymentsDataManager.  This tests that the personal data was saved
  // to the web database, and that we can load the credit cards from the web
  // database.
  ResetPaymentsDataManager();

  // Verify that we've loaded the credit cards from the web database.
  ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 0U);
}

// Tests that GetAutofillOffers returns all available offers.
TEST_P(PaymentsDataManagerServerTest, GetAutofillOffers) {
  // Add three offers.
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      GURL("http://www.example1.com"), /*is_expired=*/false, "111"));
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      GURL("http://www.example2.com"), /*is_expired=*/false, "222"));
  AddOfferDataForTest(test::GetPromoCodeOfferData());

  // Should return all three.
  EXPECT_EQ(payments_data_manager().GetAutofillOffers().size(), 3U);
}

// Tests that offers are loaded from the profile database, which is where the
// `ValuableSyncBridge` persists them. This must hold in sync transport mode
// too, where the other server data lives in the ephemeral account database.
TEST_P(PaymentsDataManagerServerTest, OffersAreLoadedFromProfileDatabase) {
  ASSERT_TRUE(payments_data_manager().GetAutofillOffers().empty());
  profile_autofill_table_->SetAutofillOffers(
      {test::GetPromoCodeOfferData(GURL("https://www.example.com"))});

  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_EQ(payments_data_manager().GetAutofillOffers().size(), 1U);
}

// Tests that GetActiveAutofillPromoCodeOffersForOrigin returns only active and
// site-relevant promo code offers.
TEST_P(PaymentsDataManagerServerTest,
       GetActiveAutofillPromoCodeOffersForOrigin) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableWalletDirectOffers);

  // Expired promo code offers should not be returned.
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      /*origin=*/GURL("http://www.example.com"), /*is_expired=*/true));
  // Active promo code offers should be returned.
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      /*origin=*/GURL("http://www.example.com"), /*is_expired=*/false));
  // Active promo code offers for a different site should not be returned.
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      /*origin=*/GURL("http://www.some-other-merchant.com"),
      /*is_expired=*/false));

  // Only the active offer for example.com should be returned.
  EXPECT_EQ(payments_data_manager()
                .GetActiveAutofillPromoCodeOffersForOrigin(
                    MakeOrigin("http://www.example.com"))
                .size(),
            1U);
}

// Tests that GetActiveAutofillPromoCodeOffers returns active promo code offers
// for all origins, in the order they were added.
TEST_P(PaymentsDataManagerServerTest, GetActiveAutofillPromoCodeOffers) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableWalletDirectOffers);

  AddOfferDataForTest(test::GetPromoCodeOfferData(
      /*origin=*/GURL("http://www.example.com"), /*is_expired=*/false,
      /*offer_id=*/"active1"));
  // Expired promo code offers should not be returned.
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      /*origin=*/GURL("http://www.example.com"), /*is_expired=*/true,
      /*offer_id=*/"expired"));
  // Active promo code offers for other sites should be returned.
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      /*origin=*/GURL("http://www.some-other-merchant.com"),
      /*is_expired=*/false, /*offer_id=*/"active2"));
  // Offers without a promo code should not be returned.
  AutofillOfferData no_promo_code = test::GetPromoCodeOfferData(
      /*origin=*/GURL("http://www.example.com"), /*is_expired=*/false,
      /*offer_id=*/"no_promo_code");
  AddOfferDataForTest(AutofillOfferData(
      no_promo_code.offer_id(), no_promo_code.expiry(),
      no_promo_code.merchant_origins(), no_promo_code.offer_details_url(),
      no_promo_code.display_strings(), /*promo_code=*/"",
      no_promo_code.offer_short_title(), no_promo_code.issue_time(),
      no_promo_code.issuer_name()));

  std::vector<const AutofillOfferData*> offers =
      payments_data_manager().GetActiveAutofillPromoCodeOffers();
  ASSERT_EQ(offers.size(), 2U);
  EXPECT_EQ(offers[0]->offer_id(), "active1");
  EXPECT_EQ(offers[1]->offer_id(), "active2");
}

// Tests that GetActiveAutofillPromoCodeOffers does not return any offers if
// `kAutofillEnableWalletDirectOffers` is disabled.
TEST_P(PaymentsDataManagerServerTest,
       GetActiveAutofillPromoCodeOffers_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillEnableWalletDirectOffers);

  AddOfferDataForTest(test::GetPromoCodeOfferData());

  EXPECT_TRUE(
      payments_data_manager().GetActiveAutofillPromoCodeOffers().empty());
}

// Tests that GetActiveAutofillPromoCodeOffers does not return any offers if
// the locale and country are not supported.
TEST_P(PaymentsDataManagerServerTest,
       GetActiveAutofillPromoCodeOffers_LocaleAndCountryNotSupported) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableWalletDirectOffers);
  ResetPaymentsDataManager(UseSyncTransportMode(),
                           base::i18n::GetKnownLanguageTag("fr-FR"), "FR");

  AddOfferDataForTest(test::GetPromoCodeOfferData());

  EXPECT_TRUE(
      payments_data_manager().GetActiveAutofillPromoCodeOffers().empty());
}

// Tests that GetActiveAutofillPromoCodeOffers does not return any offers if
// `IsAutofillPaymentMethodsEnabled()` returns `false` and
// `kAutofillEnableOffersAndLoyaltyCardsSettings` is disabled.
TEST_P(PaymentsDataManagerServerTest,
       GetActiveAutofillPromoCodeOffers_AutofillCreditCardDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kAutofillEnableWalletDirectOffers},
      {features::kAutofillEnableOffersAndLoyaltyCardsSettings});

  AddOfferDataForTest(test::GetPromoCodeOfferData());
  ASSERT_EQ(payments_data_manager().GetActiveAutofillPromoCodeOffers().size(),
            1U);

  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);

  EXPECT_TRUE(
      payments_data_manager().GetActiveAutofillPromoCodeOffers().empty());
}

// Tests that `GetAutofillOffersForSettings()` returns promo code offers,
// including expired ones, even if `IsAutofillPaymentMethodsEnabled()` returns
// `false`, so that settings can show all offers stored on the client.
TEST_P(PaymentsDataManagerServerTest,
       GetAutofillOffersForSettings_AutofillOffersDisabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableWalletDirectOffers);

  AddOfferDataForTest(test::GetPromoCodeOfferData(
      GURL("http://www.example1.com"), /*is_expired=*/false, "active"));
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      GURL("http://www.example2.com"), /*is_expired=*/true, "expired"));
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);
  ASSERT_FALSE(payments_data_manager().IsAutofillPaymentMethodsEnabled());
  ASSERT_TRUE(
      payments_data_manager().GetActiveAutofillPromoCodeOffers().empty());

  std::vector<const AutofillOfferData*> offers =
      payments_data_manager().GetAutofillOffersForSettings();
  ASSERT_EQ(offers.size(), 2U);
  EXPECT_THAT(offers,
              UnorderedElementsAre(
                  Pointee(Property(&AutofillOfferData::offer_id, "active")),
                  Pointee(Property(&AutofillOfferData::offer_id, "expired"))));
}

// Tests that `GetAutofillOffersForSettings()` returns the stored offers even if
// the locale and country are not supported, so that settings can show all
// offers stored on the client.
TEST_P(PaymentsDataManagerServerTest,
       GetAutofillOffersForSettings_LocaleAndCountryNotSupported) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableWalletDirectOffers);
  ResetPaymentsDataManager(UseSyncTransportMode(),
                           base::i18n::GetKnownLanguageTag("fr-FR"), "FR");

  AddOfferDataForTest(test::GetPromoCodeOfferData());
  ASSERT_TRUE(
      payments_data_manager().GetActiveAutofillPromoCodeOffers().empty());

  EXPECT_EQ(payments_data_manager().GetAutofillOffersForSettings().size(), 1U);
}

// Tests that `GetAutofillOffersForSettings()` returns the stored offers even if
// `IsAutofillWalletImportEnabled()` returns `false`, so that settings can show
// all offers stored on the client.
TEST_P(PaymentsDataManagerServerTest,
       GetAutofillOffersForSettings_WalletImportDisabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableWalletDirectOffers);

  AddOfferDataForTest(test::GetPromoCodeOfferData());
  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, syncer::UserSelectableTypeSet());
  ASSERT_FALSE(payments_data_manager().IsAutofillWalletImportEnabled());

  EXPECT_EQ(payments_data_manager().GetAutofillOffersForSettings().size(), 1U);
}

// Tests that GetAutofillOffers does not return any offers if
// |IsAutofillWalletImportEnabled()| returns |false|.
TEST_P(PaymentsDataManagerServerTest, GetAutofillOffers_WalletImportDisabled) {
  // Add two offers.
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      GURL("http://www.example1.com"), /*is_expired=*/false, "111"));
  AddOfferDataForTest(test::GetPromoCodeOfferData());

  ASSERT_EQ(payments_data_manager().GetAutofillOffers().size(), 2U);

  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, syncer::UserSelectableTypeSet());

  // Should return neither of them as the wallet import pref is disabled.
  EXPECT_EQ(payments_data_manager().GetAutofillOffers().size(), 0U);
}

// Tests that GetAutofillOffers does not return any offers if
// `IsAutofillPaymentMethodsEnabled()` returns `false` and
// `kAutofillEnableOffersAndLoyaltyCardsSettings` is disabled.
TEST_P(PaymentsDataManagerServerTest,
       GetAutofillOffers_AutofillCreditCardDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillEnableOffersAndLoyaltyCardsSettings);
  // Add two offers.
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      GURL("http://www.example1.com"), /*is_expired=*/false, "111"));
  AddOfferDataForTest(test::GetPromoCodeOfferData());

  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);

  // Should return neither of the offers as the autofill credit card import pref
  // is disabled.
  EXPECT_EQ(payments_data_manager().GetAutofillOffers().size(), 0U);
}

// Tests that GetActiveAutofillPromoCodeOffersForOrigin does not return any
// promo code offers if |IsAutofillWalletImportEnabled()| returns |false|.
TEST_P(PaymentsDataManagerServerTest,
       GetActiveAutofillPromoCodeOffersForOrigin_WalletImportDisabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableWalletDirectOffers);

  // Add an active promo code offer.
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      /*origin=*/GURL("http://www.example.com")));

  const url::Origin example_origin = MakeOrigin("http://www.example.com");
  ASSERT_EQ(payments_data_manager()
                .GetActiveAutofillPromoCodeOffersForOrigin(example_origin)
                .size(),
            1U);

  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false, syncer::UserSelectableTypeSet());

  // Should not return the offer as the wallet import pref is disabled.
  EXPECT_EQ(payments_data_manager()
                .GetActiveAutofillPromoCodeOffersForOrigin(example_origin)
                .size(),
            0U);
}

// Tests that GetActiveAutofillPromoCodeOffersForOrigin does not return any
// promo code offers if `IsAutofillPaymentMethodsEnabled()` returns `false` and
// `kAutofillEnableOffersAndLoyaltyCardsSettings` is disabled.
TEST_P(PaymentsDataManagerServerTest,
       GetActiveAutofillPromoCodeOffersForOrigin_AutofillCreditCardDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kAutofillEnableWalletDirectOffers},
      {features::kAutofillEnableOffersAndLoyaltyCardsSettings});

  // Add an active promo code offer.
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      /*origin=*/GURL("http://www.example.com")));

  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);

  // Should not return the offer as the autofill credit card pref is disabled.
  EXPECT_THAT(payments_data_manager().GetActiveAutofillPromoCodeOffersForOrigin(
                  MakeOrigin("http://www.example.com")),
              testing::IsEmpty());
}

// Tests that `GetActiveAutofillPromoCodeOffersForOrigin()` returns promo code
// offers if payment methods are off but offers and loyalty cards are on, when
// `kAutofillEnableOffersAndLoyaltyCardsSettings` is enabled.
TEST_P(PaymentsDataManagerServerTest,
       GetActiveAutofillPromoCodeOffersForOrigin_OffersAndLoyaltyCardsOn) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kAutofillEnableWalletDirectOffers,
       features::kAutofillEnableOffersAndLoyaltyCardsSettings},
      {});
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      /*origin=*/GURL("http://www.example.com")));

  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);

  EXPECT_EQ(payments_data_manager()
                .GetActiveAutofillPromoCodeOffersForOrigin(
                    MakeOrigin("http://www.example.com"))
                .size(),
            1U);
}

// Tests that `GetActiveAutofillPromoCodeOffersForOrigin()` does not return any
// promo code offers if offers and loyalty cards are off, when
// `kAutofillEnableOffersAndLoyaltyCardsSettings` is enabled.
TEST_P(PaymentsDataManagerServerTest,
       GetActiveAutofillPromoCodeOffersForOrigin_OffersAndLoyaltyCardsOff) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kAutofillEnableWalletDirectOffers,
       features::kAutofillEnableOffersAndLoyaltyCardsSettings},
      {});
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      /*origin=*/GURL("http://www.example.com")));

  prefs_->SetBoolean(prefs::kAutofillOffersAndLoyaltyCardsEnabled, false);

  EXPECT_THAT(payments_data_manager().GetActiveAutofillPromoCodeOffersForOrigin(
                  MakeOrigin("http://www.example.com")),
              IsEmpty());
}

// Tests that `GetActiveAutofillPromoCodeOffersForOrigin()` does not return any
// promo code offers if `AutofillCreditCardEnabled` is set to false by policy,
// even when `kAutofillEnableOffersAndLoyaltyCardsSettings` is enabled.
TEST_P(PaymentsDataManagerServerTest,
       GetActiveAutofillPromoCodeOffersForOrigin_CreditCardDisabledByPolicy) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kAutofillEnableWalletDirectOffers,
       features::kAutofillEnableOffersAndLoyaltyCardsSettings},
      {});
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      /*origin=*/GURL("http://www.example.com")));

  static_cast<test::AutofillTestingPrefService*>(prefs_.get())
      ->SetManagedPref(prefs::kAutofillCreditCardEnabled, base::Value(false));

  EXPECT_THAT(payments_data_manager().GetActiveAutofillPromoCodeOffersForOrigin(
                  MakeOrigin("http://www.example.com")),
              IsEmpty());
}

// Tests that `GetActiveAutofillPromoCodeOffersForOrigin()` applies
// site-specific `AutofillSettings` rules for the `deals_and_rewards` category:
// offers are blocked for matching origins only.
TEST_P(PaymentsDataManagerServerTest,
       GetActiveAutofillPromoCodeOffersForOrigin_BlockedBySitePolicy) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kAutofillEnableWalletDirectOffers,
       features::kAutofillEnableAutofillSettingsEnterprisePolicy,
       features::kAutofillEnableOffersAndLoyaltyCardsSettings},
      {});
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      GURL("https://www.example.com"), /*is_expired=*/false, "1"));
  AddOfferDataForTest(test::GetPromoCodeOfferData(GURL("https://www.other.com"),
                                                  /*is_expired=*/false, "2"));

  SetAutofillTypeBlockedForExampleCom("deals_and_rewards");

  EXPECT_THAT(payments_data_manager().GetActiveAutofillPromoCodeOffersForOrigin(
                  MakeOrigin("https://www.example.com")),
              IsEmpty());
  EXPECT_EQ(payments_data_manager()
                .GetActiveAutofillPromoCodeOffersForOrigin(
                    MakeOrigin("https://www.other.com"))
                .size(),
            1U);
}

// Like `GetActiveAutofillPromoCodeOffersForOrigin_BlockedBySitePolicy`, but
// with `kAutofillEnableOffersAndLoyaltyCardsSettings` disabled, where the
// `payments` category applies.
TEST_P(PaymentsDataManagerServerTest,
       GetActiveAutofillPromoCodeOffersForOrigin_BlockedBySitePolicy_FlagOff) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kAutofillEnableWalletDirectOffers,
       features::kAutofillEnableAutofillSettingsEnterprisePolicy},
      {features::kAutofillEnableOffersAndLoyaltyCardsSettings});
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      GURL("https://www.example.com"), /*is_expired=*/false, "1"));
  AddOfferDataForTest(test::GetPromoCodeOfferData(GURL("https://www.other.com"),
                                                  /*is_expired=*/false, "2"));

  SetAutofillTypeBlockedForExampleCom("payments");

  EXPECT_THAT(payments_data_manager().GetActiveAutofillPromoCodeOffersForOrigin(
                  MakeOrigin("https://www.example.com")),
              IsEmpty());
  EXPECT_EQ(payments_data_manager()
                .GetActiveAutofillPromoCodeOffersForOrigin(
                    MakeOrigin("https://www.other.com"))
                .size(),
            1U);
}

// Tests that observers are notified when the offers and loyalty cards pref
// changes, since `GetAutofillOffers()` depends on it.
TEST_P(PaymentsDataManagerServerTest,
       OffersAndLoyaltyCardsPrefChange_NotifiesObservers) {
  MockPaymentsDataManagerObserver observer;
  base::ScopedObservation<PaymentsDataManager, PaymentsDataManager::Observer>
      observation{&observer};
  observation.Observe(&payments_data_manager());

  EXPECT_CALL(observer, OnPaymentsDataChanged);
  prefs_->SetBoolean(prefs::kAutofillOffersAndLoyaltyCardsEnabled, false);
  testing::Mock::VerifyAndClearExpectations(&observer);

  EXPECT_CALL(observer, OnPaymentsDataChanged);
  prefs_->SetBoolean(prefs::kAutofillOffersAndLoyaltyCardsEnabled, true);
}

// Tests that observers are notified when the `AutofillSettings` policy changes,
// since it can block payments data and offers.
TEST_P(PaymentsDataManagerServerTest,
       AutofillTypesBlockedChange_NotifiesObservers) {
  MockPaymentsDataManagerObserver observer;
  base::ScopedObservation<PaymentsDataManager, PaymentsDataManager::Observer>
      observation{&observer};
  observation.Observe(&payments_data_manager());

  EXPECT_CALL(observer, OnPaymentsDataChanged);
  SetAutofillTypeBlockedForExampleCom("payments");
}

// Tests that GetActiveAutofillPromoCodeOffersForOrigin does not return any
// promo code offers if the locale and country are not supported.
TEST_P(PaymentsDataManagerServerTest,
       GetActiveAutofillPromoCodeOffersForOrigin_LocaleAndCountryNotSupported) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableWalletDirectOffers);
  ResetPaymentsDataManager(UseSyncTransportMode(),
                           base::i18n::GetKnownLanguageTag("fr-FR"), "FR");

  AddOfferDataForTest(test::GetPromoCodeOfferData(
      /*origin=*/GURL("http://www.example.com")));

  EXPECT_THAT(payments_data_manager().GetActiveAutofillPromoCodeOffersForOrigin(
                  MakeOrigin("http://www.example.com")),
              testing::IsEmpty());
}

// Tests that GetActiveAutofillPromoCodeOffersForOrigin returns only active
// and site-relevant wallet direct offers.
TEST_P(PaymentsDataManagerServerTest,
       GetActiveAutofillPromoCodeOffersForOrigin_WalletDirectOffers) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kAutofillEnableWalletDirectOffers);


  DisplayStrings display_strings;
  display_strings.value_prop_text = "5% off on shoes";

  // Expired wallet direct offers should not be returned.
  AddOfferDataForTest(AutofillOfferData(
      /*offer_id=*/"111", AutofillClock::Now() - base::Days(1),
      {GURL("http://www.example.com")}, GURL("https://pay.google.com"),
      display_strings, "CODE111", /*offer_short_title=*/"",
      /*issue_time=*/base::Time(), /*issuer_name=*/"Merchant"));

  // Active wallet direct offers for a different site should not be returned.
  AddOfferDataForTest(AutofillOfferData(
      /*offer_id=*/"222", AutofillClock::Now() + base::Days(35),
      {GURL("http://www.some-other-merchant.com")},
      GURL("https://pay.google.com"), display_strings, "CODE222",
      /*offer_short_title=*/"",
      /*issue_time=*/base::Time(), /*issuer_name=*/"Merchant"));

  // Active wallet direct offers with empty value prop should still be returned.
  DisplayStrings empty_display_strings;
  AddOfferDataForTest(AutofillOfferData(
      /*offer_id=*/"333", AutofillClock::Now() + base::Days(35),
      {GURL("http://www.example.com")}, GURL("https://pay.google.com"),
      empty_display_strings, "CODE333", /*offer_short_title=*/"",
      /*issue_time=*/base::Time(), /*issuer_name=*/"Merchant"));

  // Invalid wallet direct offers (empty promo code) should not be returned.
  AddOfferDataForTest(AutofillOfferData(
      /*offer_id=*/"444", AutofillClock::Now() + base::Days(35),
      {GURL("http://www.example.com")}, GURL("https://pay.google.com"),
      display_strings, "", /*offer_short_title=*/"",
      /*issue_time=*/base::Time(), /*issuer_name=*/"Merchant"));

  // Active wallet direct offers for example.com should be returned.
  AddOfferDataForTest(AutofillOfferData(
      /*offer_id=*/"555", AutofillClock::Now() + base::Days(35),
      {GURL("http://www.example.com")}, GURL("https://pay.google.com"),
      display_strings, "CODE555", /*offer_short_title=*/"",
      /*issue_time=*/base::Time(), /*issuer_name=*/"Merchant"));

  // Active matching offers for example.com should be returned.
  auto offers =
      payments_data_manager().GetActiveAutofillPromoCodeOffersForOrigin(
          MakeOrigin("http://www.example.com"));
  ASSERT_EQ(offers.size(), 2U);
  EXPECT_EQ(offers[0]->offer_id(), "333");
  EXPECT_EQ(offers[1]->offer_id(), "555");
}

// Tests that GetActiveAutofillPromoCodeOffersForOrigin does not return any
// promo code offers if `kAutofillEnableWalletDirectOffers` is disabled.
TEST_P(PaymentsDataManagerServerTest,
       GetActiveAutofillPromoCodeOffersForOrigin_FeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillEnableWalletDirectOffers);

  // Add an active promo code offer.
  AddOfferDataForTest(test::GetPromoCodeOfferData(
      /*origin=*/GURL("http://www.example.com")));

  EXPECT_THAT(payments_data_manager().GetActiveAutofillPromoCodeOffersForOrigin(
                  MakeOrigin("http://www.example.com")),
              testing::IsEmpty());
}

// Test that local credit cards are ordered as expected.
TEST_F(PaymentsDataManagerTest, GetCreditCardsToSuggest_LocalCardsRanking) {
  SetUpReferenceLocalCreditCards();

  // Sublabel is card number when filling name (exact format depends on
  // the platform, but the last 4 digits should appear).
  std::vector<const CreditCard*> card_to_suggest =
      GetCreditCardsToSuggest(payments_data_manager());
  ASSERT_EQ(card_to_suggest.size(), 3U);

  // Ordered as expected.
  EXPECT_EQ(card_to_suggest[0]->GetRawInfo(CREDIT_CARD_NAME_FULL),
            u"John Dillinger");
  EXPECT_EQ(card_to_suggest[1]->GetRawInfo(CREDIT_CARD_NAME_FULL),
            u"Clyde Barrow");
  EXPECT_EQ(card_to_suggest[2]->GetRawInfo(CREDIT_CARD_NAME_FULL),
            u"Bonnie Parker");
}

// Test that local and server cards are ordered as expected.
TEST_F(PaymentsDataManagerTest,
       GetCreditCardsToSuggest_LocalAndServerCardsRanking) {
  SetUpReferenceLocalCreditCards();

  // Add some server cards.
  std::vector<CreditCard> server_cards;
  server_cards.emplace_back(CreditCard::RecordType::kMaskedServerCard, "b459");
  test::SetCreditCardInfo(&server_cards.back(), "Emmet Dalton", "2110", "12",
                          "2999", "1");
  server_cards.back().usage_history().set_use_count(2);
  server_cards.back().usage_history().set_use_date(AutofillClock::Now() -
                                                   base::Days(1));
  server_cards.back().SetNetworkForMaskedCard(kVisaCard);

  server_cards.emplace_back(CreditCard::RecordType::kMaskedServerCard, "b460");
  test::SetCreditCardInfo(&server_cards.back(), "Jesse James", "2109", "12",
                          "2999", "1");
  server_cards.back().usage_history().set_use_count(6);
  server_cards.back().usage_history().set_use_date(AutofillClock::Now() -
                                                   base::Days(1));
  server_cards.back().SetNetworkForMaskedCard(kMasterCard);

  SetServerCards(server_cards);

  // Make sure everything is set up correctly.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 5U);

  std::vector<const CreditCard*> card_to_suggest =
      GetCreditCardsToSuggest(payments_data_manager());
  ASSERT_EQ(card_to_suggest.size(), 5U);

  // All cards should be ordered as expected.
  EXPECT_EQ(card_to_suggest[0]->GetRawInfo(CREDIT_CARD_NAME_FULL),
            u"John Dillinger");
  EXPECT_EQ(card_to_suggest[1]->GetRawInfo(CREDIT_CARD_NAME_FULL),
            u"Jesse James");
  EXPECT_EQ(card_to_suggest[2]->GetRawInfo(CREDIT_CARD_NAME_FULL),
            u"Clyde Barrow");
  EXPECT_EQ(card_to_suggest[3]->GetRawInfo(CREDIT_CARD_NAME_FULL),
            u"Emmet Dalton");
  EXPECT_EQ(card_to_suggest[4]->GetRawInfo(CREDIT_CARD_NAME_FULL),
            u"Bonnie Parker");
}

// Test that local and server cards are not shown if
// |kAutofillCreditCardEnabled| is set to |false|.
TEST_F(PaymentsDataManagerTest,
       GetCreditCardsToSuggest_CreditCardAutofillDisabled) {
  SetUpReferenceLocalCreditCards();

  // Add some server cards.
  std::vector<CreditCard> server_cards;
  server_cards.emplace_back(CreditCard::RecordType::kMaskedServerCard, "b459");
  test::SetCreditCardInfo(&server_cards.back(), "Emmet Dalton", "2110", "12",
                          "2999", "1");
  server_cards.back().usage_history().set_use_count(2);
  server_cards.back().usage_history().set_use_date(AutofillClock::Now() -
                                                   base::Days(1));
  server_cards.back().SetNetworkForMaskedCard(kVisaCard);

  server_cards.emplace_back(CreditCard::RecordType::kMaskedServerCard, "b460");
  test::SetCreditCardInfo(&server_cards.back(), "Jesse James", "2109", "12",
                          "2999", "1");
  server_cards.back().usage_history().set_use_count(6);
  server_cards.back().usage_history().set_use_date(AutofillClock::Now() -
                                                   base::Days(1));
  server_cards.back().SetNetworkForMaskedCard(kMasterCard);

  SetServerCards(server_cards);
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Disable Credit card autofill.
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);
  WaitForOnPaymentsDataChanged();

  // Check that profiles were saved.
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 5U);
  // Expect no autofilled values or suggestions.
  EXPECT_EQ(GetCreditCardsToSuggest(payments_data_manager()).size(), 0U);

  std::vector<const CreditCard*> card_to_suggest =
      GetCreditCardsToSuggest(payments_data_manager());
  ASSERT_EQ(card_to_suggest.size(), 0U);
}

// Test that local and server cards are not loaded into memory on start-up if
// |kAutofillCreditCardEnabled| is set to |false|.
TEST_F(PaymentsDataManagerTest,
       GetCreditCardsToSuggest_NoCardsLoadedIfDisabled) {
  SetUpReferenceLocalCreditCards();

  // Add some server cards.
  std::vector<CreditCard> server_cards;
  server_cards.emplace_back(CreditCard::RecordType::kMaskedServerCard, "b459");
  test::SetCreditCardInfo(&server_cards.back(), "Emmet Dalton", "2110", "12",
                          "2999", "1");
  server_cards.back().usage_history().set_use_count(2);
  server_cards.back().usage_history().set_use_date(AutofillClock::Now() -
                                                   base::Days(1));
  server_cards.back().SetNetworkForMaskedCard(kVisaCard);

  server_cards.emplace_back(CreditCard::RecordType::kMaskedServerCard, "b460");
  test::SetCreditCardInfo(&server_cards.back(), "Jesse James", "2109", "12",
                          "2999", "1");
  server_cards.back().usage_history().set_use_count(6);
  server_cards.back().usage_history().set_use_date(AutofillClock::Now() -
                                                   base::Days(1));
  server_cards.back().SetNetworkForMaskedCard(kMasterCard);

  SetServerCards(server_cards);

  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Expect 5 autofilled values or suggestions.
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 5U);

  // Disable Credit card autofill.
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);
  // Reload the database.
  ResetPaymentsDataManager();

  // Expect no credit card values or suggestions were loaded.
  EXPECT_EQ(GetCreditCardsToSuggest(payments_data_manager()).size(), 0U);

  std::vector<const CreditCard*> card_to_suggest =
      GetCreditCardsToSuggest(payments_data_manager());
  ASSERT_EQ(card_to_suggest.size(), 0U);
}

// Test that local credit cards are not added if |kAutofillCreditCardEnabled| is
// set to |false|.
TEST_F(PaymentsDataManagerTest,
       GetCreditCardsToSuggest_NoCreditCardsAddedIfDisabled) {
  // Disable Profile autofill.
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);

  // Add a local credit card.
  CreditCard credit_card("002149C1-EE28-4213-A3B9-DA243FFF021B");
  test::SetCreditCardInfo(&credit_card, "Bonnie Parker",
                          "5105105105105100" /* Mastercard */, "04", "2999",
                          "1");
  payments_data_manager().AddCreditCard(credit_card);

  // Expect no credit card values or suggestions were added.
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 0U);
}

// Tests that only the masked card is kept when deduping with a local duplicate
// of it or vice-versa. This is checked based on the value assigned during the
// for loop.
TEST_P(PaymentsDataManagerServerTest,
       GetCreditCardsToSuggest_Deduplication_MaskedIsKept) {
  CreditCard local_card("1141084B-72D7-4B73-90CF-3D6AC154673B");
  test::SetCreditCardInfo(&local_card, "Homer Simpson",
                          "4234567890123456" /* Visa */, "01", "2999", "1");
  payments_data_manager().AddCreditCard(local_card);

  // Create a masked server card that is a duplicate of a local card.
  CreditCard masked_card(CreditCard::RecordType::kMaskedServerCard, "a123");
  test::SetCreditCardInfo(&masked_card, "Homer Simpson", "3456" /* Visa */,
                          "01", "2999", "1");
  masked_card.SetNetworkForMaskedCard(kVisaCard);
  test_api(payments_data_manager()).AddServerCreditCard(masked_card);
  WaitForOnPaymentsDataChanged();

  std::vector<const CreditCard*> credit_cards =
      GetCreditCardsToSuggest(payments_data_manager());
  ASSERT_EQ(credit_cards.size(), 1U);
  EXPECT_EQ(credit_cards.front()->Compare(masked_card), 0);
}

// Tests that different local and server credit cards are not deduped.
TEST_P(PaymentsDataManagerServerTest,
       GetCreditCardsToSuggest_Deduplication_DifferentCards) {
  CreditCard local_card("002149C1-EE28-4213-A3B9-DA243FFF021B");
  test::SetCreditCardInfo(&local_card, "Homer Simpson",
                          "5105105105105100" /* Mastercard */, "", "", "");
  payments_data_manager().AddCreditCard(local_card);

  // Create a masked server card that is different from the local card.
  CreditCard masked_card(CreditCard::RecordType::kMaskedServerCard, "b456");
  test::SetCreditCardInfo(&masked_card, "Homer Simpson", "0005", "12", "2999",
                          "1");
  test_api(payments_data_manager()).AddServerCreditCard(masked_card);
  WaitForOnPaymentsDataChanged();

  std::vector<const CreditCard*> credit_cards =
      GetCreditCardsToSuggest(payments_data_manager());
  EXPECT_EQ(credit_cards.size(), 2U);
}

// Tests case-insensitive deduping of the name field, i.e. the server card is
// kept for duplicate cards except different name casing.
TEST_P(PaymentsDataManagerServerTest,
       GetCreditCardsToSuggest_Deduplication_CaseInsensitiveName) {
  CreditCard local_card("1141084B-72D7-4B73-90CF-3D6AC154673B");
  test::SetCreditCardInfo(&local_card, "homer simpson",
                          "4234567890123456" /* Visa */, "01", "2999", "1");
  payments_data_manager().AddCreditCard(local_card);

  // Create a masked server card that is a duplicate of a local card except name
  // casing.
  CreditCard masked_card(CreditCard::RecordType::kMaskedServerCard, "a123");
  test::SetCreditCardInfo(&masked_card, "Homer Simpson", "3456" /* Visa */,
                          "01", "2999", "1");
  masked_card.SetNetworkForMaskedCard(kVisaCard);
  test_api(payments_data_manager()).AddServerCreditCard(masked_card);
  WaitForOnPaymentsDataChanged();

  std::vector<const CreditCard*> credit_cards =
      GetCreditCardsToSuggest(payments_data_manager());
  ASSERT_EQ(credit_cards.size(), 1U);

  // Verify `masked_card` is returned after deduping `credit_cards` list.
  EXPECT_EQ(credit_cards.front()->Compare(masked_card), 0);
}

TEST_F(PaymentsDataManagerTest, DeleteLocalCreditCards) {
  CreditCard credit_card1(base::Uuid::GenerateRandomV4().AsLowercaseString());
  test::SetCreditCardInfo(&credit_card1, "Alice",
                          "378282246310005" /* American Express */, "04",
                          "2020", "1");
  CreditCard credit_card2(base::Uuid::GenerateRandomV4().AsLowercaseString());
  test::SetCreditCardInfo(&credit_card2, "Ben",
                          "378282246310006" /* American Express */, "04",
                          "2021", "1");
  CreditCard credit_card3(base::Uuid::GenerateRandomV4().AsLowercaseString());
  test::SetCreditCardInfo(&credit_card3, "Clyde",
                          "5105105105105100" /* Mastercard */, "04", "2022",
                          "1");
  std::vector<CreditCard> cards;
  cards.push_back(credit_card1);
  cards.push_back(credit_card2);

  payments_data_manager().AddCreditCard(credit_card1);
  payments_data_manager().AddCreditCard(credit_card2);
  payments_data_manager().AddCreditCard(credit_card3);

  payments_data_manager().DeleteLocalCreditCards(cards);

  // Wait for the data to be refreshed.
  WaitForOnPaymentsDataChanged();

  EXPECT_THAT(base::ToVector(payments_data_manager().GetCreditCards(),
                             [](const CreditCard* card) {
                               return card->GetRawInfo(CREDIT_CARD_NAME_FULL);
                             }),
              ElementsAre(u"Clyde"));
}

TEST_F(PaymentsDataManagerTest, DeleteAllLocalCreditCards) {
  SetUpReferenceLocalCreditCards();

  // Expect 3 local credit cards.
  EXPECT_EQ(payments_data_manager().GetLocalCreditCards().size(), 3U);

  payments_data_manager().DeleteAllLocalCreditCards();

  // Wait for the data to be refreshed.
  WaitForOnPaymentsDataChanged();

  // Expect the local credit cards to have been deleted.
  EXPECT_EQ(payments_data_manager().GetLocalCreditCards().size(), 0U);
}

TEST_F(PaymentsDataManagerTest, HasAllLocalCreditCards_LocalCreditCardsOnly) {
  SetUpReferenceLocalCreditCards();

  EXPECT_TRUE(payments_data_manager().HasAllLocalCreditCards());
}

TEST_F(PaymentsDataManagerTest, HasAllLocalCreditCards_WithServerCard) {
  SetServerCards({test::GetMaskedServerCard()});
  ResetPaymentsDataManager();

  EXPECT_FALSE(payments_data_manager().HasAllLocalCreditCards());
}

TEST_F(PaymentsDataManagerTest, LogStoredCreditCardMetrics) {
  ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 0U);

  // Helper timestamps for setting up the test data.
  base::Time now = AutofillClock::Now();
  base::Time one_month_ago = now - base::Days(30);
  base::Time::Exploded one_month_ago_exploded;
  one_month_ago.LocalExplode(&one_month_ago_exploded);

  std::vector<CreditCard> server_cards;
  server_cards.reserve(10);

  // Create in-use and in-disuse cards of each record type.
  const std::vector<CreditCard::RecordType> record_types{
      CreditCard::RecordType::kLocalCard,
      CreditCard::RecordType::kMaskedServerCard};
  for (auto record_type : record_types) {
    // Create a card that's still in active use.
    CreditCard card_in_use = test::GetRandomCreditCard(record_type);
    card_in_use.usage_history().set_use_date(now - base::Days(30));
    card_in_use.usage_history().set_use_count(10);

    // Create a card that's not in active use.
    CreditCard card_in_disuse = test::GetRandomCreditCard(record_type);
    card_in_disuse.SetExpirationYear(one_month_ago_exploded.year);
    card_in_disuse.SetExpirationMonth(one_month_ago_exploded.month);
    card_in_disuse.usage_history().set_use_date(now - base::Days(200));
    card_in_disuse.usage_history().set_use_count(10);

    // Add the cards to the personal data manager in the appropriate way.
    if (record_type == CreditCard::RecordType::kLocalCard) {
      payments_data_manager().AddCreditCard(card_in_use);
      payments_data_manager().AddCreditCard(card_in_disuse);
    } else {
      server_cards.push_back(std::move(card_in_use));
      server_cards.push_back(std::move(card_in_disuse));
    }
  }

  // Sets the virtual card enrollment state for the first server card.
  server_cards[0].set_virtual_card_enrollment_state(
      CreditCard::VirtualCardEnrollmentState::kEnrolled);
  server_cards[0].set_card_art_url(GURL("https://www.example.com/image1"));

  SetServerCards(server_cards);

  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 4U);

  // Reload the database, which will log the stored profile counts.
  base::HistogramTester histogram_tester;
  ResetPaymentsDataManager();

  ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 4U);

  // Validate the basic count metrics for both local and server cards. Deep
  // validation of the metrics is done in:
  //    AutofillMetricsTest::LogStoredCreditCardMetrics
  histogram_tester.ExpectTotalCount("Autofill.StoredCreditCardCount", 1);
  histogram_tester.ExpectTotalCount("Autofill.StoredCreditCardCount.Local", 1);
  histogram_tester.ExpectTotalCount("Autofill.StoredCreditCardCount.Server", 1);
  histogram_tester.ExpectBucketCount("Autofill.StoredCreditCardCount", 4, 1);
  histogram_tester.ExpectBucketCount("Autofill.StoredCreditCardCount.Local", 2,
                                     1);
  histogram_tester.ExpectBucketCount("Autofill.StoredCreditCardCount.Server", 2,
                                     1);
  histogram_tester.ExpectTotalCount(
      "Autofill.StoredCreditCardCount.Server.WithVirtualCardMetadata", 1);
  histogram_tester.ExpectBucketCount(
      "Autofill.StoredCreditCardCount.Server.WithCardArtImage", 1, 1);
}

// Tests that the number of stored promo codes, in total and split by valid and
// expired, is logged when payments data is loaded and Wallet direct offers are
// enabled.
TEST_F(PaymentsDataManagerTest,
       LogStoredPaymentsDataMetrics_PromoCodes_WalletDirectOffersEnabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableWalletDirectOffers);
  profile_autofill_table_->SetAutofillOffers(
      {test::GetPromoCodeOfferData(GURL("https://www.example.com"),
                                   /*is_expired=*/false, /*offer_id=*/"333"),
       test::GetPromoCodeOfferData(GURL("https://www.example.com"),
                                   /*is_expired=*/true, /*offer_id=*/"444")});

  // Reload the database, which will log the stored promo code counts.
  base::HistogramTester histogram_tester;
  ResetPaymentsDataManager();

  ASSERT_EQ(payments_data_manager().GetAutofillOffers().size(), 2U);
  histogram_tester.ExpectUniqueSample("Autofill.StoredPromoCodeCount", 2, 1);
  histogram_tester.ExpectUniqueSample("Autofill.StoredPromoCodeCount.ValidCode",
                                      1, 1);
  histogram_tester.ExpectUniqueSample(
      "Autofill.StoredPromoCodeCount.ExpiredCode", 1, 1);
}

// Tests that the number of stored promo codes is not logged when Wallet direct
// offers are disabled.
TEST_F(PaymentsDataManagerTest,
       LogStoredPaymentsDataMetrics_PromoCodes_WalletDirectOffersDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillEnableWalletDirectOffers);
  profile_autofill_table_->SetAutofillOffers(
      {test::GetPromoCodeOfferData(GURL("https://www.example.com"))});

  // Reload the database, which would log the stored promo code counts if Wallet
  // direct offers were enabled.
  base::HistogramTester histogram_tester;
  ResetPaymentsDataManager();

  ASSERT_EQ(payments_data_manager().GetAutofillOffers().size(), 1U);
  histogram_tester.ExpectTotalCount("Autofill.StoredPromoCodeCount", 0);
  histogram_tester.ExpectTotalCount("Autofill.StoredPromoCodeCount.ValidCode",
                                    0);
  histogram_tester.ExpectTotalCount("Autofill.StoredPromoCodeCount.ExpiredCode",
                                    0);
}

// Test that setting a null sync service returns only local credit cards.
TEST_F(PaymentsDataManagerTest, GetCreditCards_NoSyncService) {
  SetUpTwoCardTypes();

  // Set no sync service.
  payments_data_manager().SetSyncServiceForTest(nullptr);
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // No sync service is the same as payments integration being disabled, i.e.
  // IsAutofillWalletImportEnabled() returning false. Only local credit
  // cards are shown.
  EXPECT_EQ(payments_data_manager().GetServerCreditCards().size(), 0U);
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 1U);
}

// Sanity check that the mode where we use the regular, persistent storage for
// cards still works.
TEST_F(PaymentsDataManagerTest, UsePersistentServerStorage) {
  ASSERT_TRUE(identity_test_env_.identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSync));
  ASSERT_TRUE(sync_service_.HasSyncConsent());
  SetUpTwoCardTypes();

  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 2U);
  EXPECT_EQ(GetCreditCardsToSuggest(payments_data_manager()).size(), 2U);
  EXPECT_EQ(payments_data_manager().GetLocalCreditCards().size(), 1U);
  EXPECT_EQ(payments_data_manager().GetServerCreditCards().size(), 1U);
}

// Verify that PDM can switch at runtime between the different storages.
TEST_F(PaymentsDataManagerSyncTransportModeTest, SwitchServerStorages) {
  // Start with account storage.
  SetUpTwoCardTypes();

  // Check that we do have a server card, as expected.
  ASSERT_EQ(payments_data_manager().GetServerCreditCards().size(), 1U);

  // Switch to persistent storage.
  sync_service_.SetSignedIn(signin::ConsentLevel::kSync);
  payments_data_manager().OnStateChanged(&sync_service_);
  WaitForOnPaymentsDataChanged();

  EXPECT_EQ(payments_data_manager().GetServerCreditCards().size(), 0U);

  // Add a new card to the persistent storage.
  CreditCard server_card;
  test::SetCreditCardInfo(&server_card, "Server Card", "3456", "04", "2999",
                          "1");
  server_card.set_guid("00000000-0000-0000-0000-000000000007");
  server_card.set_record_type(CreditCard::RecordType::kMaskedServerCard);
  server_card.set_server_id("server_id");
  server_card.SetNetworkForMaskedCard(kVisaCard);
  test_api(payments_data_manager()).AddServerCreditCard(server_card);
  WaitForOnPaymentsDataChanged();

  EXPECT_EQ(payments_data_manager().GetServerCreditCards().size(), 1U);

  // Switch back to the account storage, and verify that we are back to the
  // original card.
  sync_service_.SetSignedIn(signin::ConsentLevel::kSignin);
  payments_data_manager().OnStateChanged(&sync_service_);
  WaitForOnPaymentsDataChanged();

  ASSERT_EQ(payments_data_manager().GetServerCreditCards().size(), 1U);
  EXPECT_EQ(payments_data_manager().GetServerCreditCards()[0]->number(),
            u"3456");
}

TEST_F(PaymentsDataManagerSyncTransportModeTest, TransitionToTransportMode) {
  // Start with full sync.
  sync_service_.SetSignedIn(signin::ConsentLevel::kSync);
  payments_data_manager().OnStateChanged(&sync_service_);
  WaitForOnPaymentsDataChanged();

  ASSERT_TRUE(
      payments_data_manager().IsSyncFeatureEnabledForPaymentsServerMetrics());

  // Add a server card to the profile storage.
  CreditCard server_card;
  test::SetCreditCardInfo(&server_card, "Server Card", "3456", "04", "2999",
                          "1");
  server_card.set_guid("00000000-0000-0000-0000-000000000007");
  server_card.set_record_type(CreditCard::RecordType::kMaskedServerCard);
  server_card.set_server_id("server_id");
  server_card.SetNetworkForMaskedCard(kVisaCard);
  test_api(payments_data_manager()).AddServerCreditCard(server_card);
  WaitForOnPaymentsDataChanged();

  // Transition to Transport Mode (kSignin).
  sync_service_.SetSignedIn(signin::ConsentLevel::kSignin);
  payments_data_manager().OnStateChanged(&sync_service_);
  WaitForOnPaymentsDataChanged();

  // Verify sync feature is disabled for metrics.
  EXPECT_FALSE(
      payments_data_manager().IsSyncFeatureEnabledForPaymentsServerMetrics());

  // Opt-in to Wallet Sync Transport to see server cards.
  CoreAccountInfo active_info =
      identity_test_env_.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);
  SetUserOptedInWalletSyncTransport(prefs_.get(), active_info.account_id, true);
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Since we switched storage, the profile server card is gone, and account
  // storage is empty (unless we migrated, which this test implies we didn't).
  EXPECT_EQ(payments_data_manager().GetServerCreditCards().size(), 0U);
}

// Sanity check that the mode where we use the regular, persistent storage for
// cards still works.
TEST_F(PaymentsDataManagerSyncTransportModeTest,
       UseCorrectStorageForDifferentCards) {
  // Add a server card.
  CreditCard server_card;
  test::SetCreditCardInfo(&server_card, "Server Card", "3456", "04", "2999",
                          "1");
  server_card.set_guid("00000000-0000-0000-0000-000000000007");
  server_card.set_record_type(CreditCard::RecordType::kMaskedServerCard);
  server_card.set_server_id("server_id");
  server_card.SetNetworkForMaskedCard(kVisaCard);
  test_api(payments_data_manager()).AddServerCreditCard(server_card);

  // Set server card metadata.
  server_card.usage_history().set_use_count(15);
  payments_data_manager().UpdateServerCardsMetadata({server_card});

  WaitForOnPaymentsDataChanged();

  // Expect that the server card is stored in the account autofill table.
  std::vector<std::unique_ptr<CreditCard>> cards;
  account_autofill_table_->GetServerCreditCards(cards);
  EXPECT_EQ(cards.size(), 1U);
  EXPECT_EQ(server_card.LastFourDigits(), cards[0]->LastFourDigits());

  // Add a local card.
  CreditCard local_card;
  test::SetCreditCardInfo(&local_card, "Freddy Mercury",
                          "4234567890123463",  // Visa
                          "08", "2999", "1");
  local_card.set_guid("00000000-0000-0000-0000-000000000009");
  local_card.set_record_type(CreditCard::RecordType::kLocalCard);
  local_card.usage_history().set_use_date(AutofillClock::Now() - base::Days(5));
  payments_data_manager().AddCreditCard(local_card);

  WaitForOnPaymentsDataChanged();

  // Expect that the local card is stored in the profile autofill table.
  profile_autofill_table_->GetCreditCards(&cards);
  EXPECT_EQ(cards.size(), 1U);
  EXPECT_EQ(local_card.LastFourDigits(), cards[0]->LastFourDigits());
}

// Sync Transport mode is only for Win, Mac, and Linux.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
TEST_F(PaymentsDataManagerSyncTransportModeTest,
       ServerCardsShowInTransportMode) {
  SetUpTwoCardTypes();

  CoreAccountInfo active_info =
      identity_test_env_.identity_manager()->GetPrimaryAccountInfo(
          signin::ConsentLevel::kSignin);

  // Check that the server card is available for suggestion.
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 2U);
  EXPECT_EQ(GetCreditCardsToSuggest(payments_data_manager()).size(), 2U);
  EXPECT_EQ(payments_data_manager().GetLocalCreditCards().size(), 1U);
  EXPECT_EQ(payments_data_manager().GetServerCreditCards().size(), 1U);

  // Stop Wallet sync.
  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false,
      /*types=*/syncer::UserSelectableTypeSet());

  // Check that server cards are unavailable.
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 1U);
  EXPECT_EQ(GetCreditCardsToSuggest(payments_data_manager()).size(), 1U);
  EXPECT_EQ(payments_data_manager().GetLocalCreditCards().size(), 1U);
  EXPECT_EQ(payments_data_manager().GetServerCreditCards().size(), 0U);
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

// Test that ensure local data is not lost on sign-in.
// Clearing/changing the primary account is not supported on CrOS.
#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(PaymentsDataManagerTest, KeepExistingLocalDataOnSignIn) {
  // Sign out.
  identity_test_env_.ClearPrimaryAccount();
  sync_service_.SetSignedOut();
  EXPECT_TRUE(sync_service_.GetAccountInfo().IsEmpty());
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 0U);

  // Add local card.
  CreditCard local_card;
  test::SetCreditCardInfo(&local_card, "Freddy Mercury",
                          "4234567890123463",  // Visa
                          "08", "2999", "1");
  local_card.set_guid("00000000-0000-0000-0000-000000000009");
  local_card.set_record_type(CreditCard::RecordType::kLocalCard);
  local_card.usage_history().set_use_count(5);
  payments_data_manager().AddCreditCard(local_card);
  WaitForOnPaymentsDataChanged();
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 1U);

  // Sign in.
  AccountInfo account = identity_test_env_.MakePrimaryAccountAvailable(
      "test@gmail.com", signin::ConsentLevel::kSync);
  sync_service_.SetSignedIn(signin::ConsentLevel::kSync,
                            account.GetCoreAccountInfo());
  EXPECT_TRUE(
      sync_service_.IsSyncFeatureEnabled() &&
      sync_service_.GetActiveDataTypes().Has(syncer::AUTOFILL_WALLET_DATA));
  payments_data_manager().OnStateChanged(&sync_service_);
  ASSERT_TRUE(
      payments_data_manager().IsSyncFeatureEnabledForPaymentsServerMetrics());

  // Check saved local card should be not lost.
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 1U);
  EXPECT_EQ(local_card.Compare(*payments_data_manager().GetCreditCards()[0]),
            0);
}
#endif

// Tests that all the non settings origins of autofill credit cards are cleared
// even if sync is disabled.
TEST_F(
    PaymentsDataManagerTest,
    SyncServiceInitializedWithAutofillDisabled_ClearCreditCardNonSettingsOrigins) {
  // Create a card with a non-settings, non-empty origin.
  CreditCard credit_card(base::Uuid::GenerateRandomV4().AsLowercaseString());
  test::SetCreditCardInfo(&credit_card, "Bob0",
                          "5105105105105100" /* Mastercard */, "04", "1999",
                          "1");
  payments_data_manager().AddCreditCard(credit_card);
  WaitForOnPaymentsDataChanged();

  // Turn off payments sync.
  syncer::UserSelectableTypeSet user_selectable_type_set =
      sync_service_.GetUserSettings()->GetSelectedTypes();
  user_selectable_type_set.Remove(syncer::UserSelectableType::kPayments);
  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false,
      /*types=*/user_selectable_type_set);

  // The credit card should still exist.
  ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 1U);

  // Reload the personal data manager.
  ResetPaymentsDataManager();

  // The credit card should still exist.
  ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 1U);

  // The card's origin should be cleared
  EXPECT_FALSE(
      payments_data_manager().GetCreditCards()[0]->is_user_confirmed());
}

TEST_F(PaymentsDataManagerTest, ClearAllCvcs) {
  // Add a server card and its CVC.
  CreditCard server_card = test::GetMaskedServerCard();
  const std::u16string server_cvc = u"111";
  SetServerCards({server_card});
  payments_data_manager().AddServerCvc(server_card.instrument_id(), server_cvc);
  WaitForOnPaymentsDataChanged();

  // Add a local card and its CVC.
  CreditCard local_card = test::GetCreditCard();
  const std::u16string local_cvc = u"999";
  local_card.set_cvc(local_cvc);
  payments_data_manager().AddCreditCard(local_card);
  WaitForOnPaymentsDataChanged();

  ASSERT_EQ(payments_data_manager().GetLocalCreditCards().size(), 1U);
  ASSERT_EQ(payments_data_manager().GetServerCreditCards().size(), 1U);
  EXPECT_EQ(payments_data_manager().GetServerCreditCards()[0]->cvc(),
            server_cvc);
  EXPECT_EQ(payments_data_manager().GetLocalCreditCards()[0]->cvc(), local_cvc);

  // Clear out all the CVCs (local + server).
  payments_data_manager().ClearLocalCvcs();
  payments_data_manager().ClearServerCvcs();
  WaitForOnPaymentsDataChanged();
  EXPECT_TRUE(payments_data_manager().GetServerCreditCards()[0]->cvc().empty());
  EXPECT_TRUE(payments_data_manager().GetLocalCreditCards()[0]->cvc().empty());
}

// Tests that benefit getters return expected result for active benefits.
TEST_P(PaymentsDataManagerServerTest, GetActiveCreditCardBenefits) {
  // Add active benefits.
  CreditCardFlatRateBenefit flat_rate_benefit =
      test::GetActiveCreditCardFlatRateBenefit();
  const CreditCardBenefitBase::LinkedCardInstrumentId
      instrument_id_for_flat_rate_benefit =
          flat_rate_benefit.linked_card_instrument_id();
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(flat_rate_benefit));

  CreditCardCategoryBenefit category_benefit =
      test::GetActiveCreditCardCategoryBenefit();
  const CreditCardBenefitBase::LinkedCardInstrumentId
      instrument_id_for_category_benefit =
          category_benefit.linked_card_instrument_id();
  const CreditCardCategoryBenefit::BenefitCategory
      benefit_category_for_category_benefit =
          category_benefit.benefit_category();
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(category_benefit));

  CreditCardMerchantBenefit merchant_benefit =
      test::GetActiveCreditCardMerchantBenefit();
  const CreditCardBenefitBase::LinkedCardInstrumentId
      instrument_id_for_merchant_benefit =
          merchant_benefit.linked_card_instrument_id();
  url::Origin merchant_origin_for_merchant_benefit =
      *merchant_benefit.merchant_domains().begin();
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(merchant_benefit));

  // Match getter results with the search criteria.
  EXPECT_TRUE(payments_data_manager().IsAutofillPaymentMethodsEnabled());
  EXPECT_EQ(
      payments_data_manager()
          .GetFlatRateBenefitByInstrumentId(instrument_id_for_flat_rate_benefit)
          ->linked_card_instrument_id(),
      instrument_id_for_flat_rate_benefit);

  std::optional<CreditCardCategoryBenefit> category_benefit_result =
      payments_data_manager().GetCategoryBenefitByInstrumentIdAndCategory(
          instrument_id_for_category_benefit,
          benefit_category_for_category_benefit);
  EXPECT_EQ(category_benefit_result->linked_card_instrument_id(),
            instrument_id_for_category_benefit);
  EXPECT_EQ(category_benefit_result->benefit_category(),
            benefit_category_for_category_benefit);

  std::optional<CreditCardMerchantBenefit> merchant_benefit_result =
      payments_data_manager().GetMerchantBenefitByInstrumentIdAndOrigin(
          instrument_id_for_merchant_benefit,
          merchant_origin_for_merchant_benefit);
  EXPECT_EQ(merchant_benefit_result->linked_card_instrument_id(),
            instrument_id_for_merchant_benefit);
  EXPECT_TRUE(merchant_benefit_result->merchant_domains().contains(
      merchant_origin_for_merchant_benefit));

  // Disable autofill credit card pref. Check that no benefits are returned.
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);
  EXPECT_FALSE(payments_data_manager().GetFlatRateBenefitByInstrumentId(
      instrument_id_for_flat_rate_benefit));
  EXPECT_FALSE(
      payments_data_manager().GetCategoryBenefitByInstrumentIdAndCategory(
          instrument_id_for_category_benefit,
          benefit_category_for_category_benefit));
  EXPECT_FALSE(
      payments_data_manager().GetMerchantBenefitByInstrumentIdAndOrigin(
          instrument_id_for_merchant_benefit,
          merchant_origin_for_merchant_benefit));
}

// Tests benefit getters will not return inactive benefits.
TEST_P(PaymentsDataManagerServerTest, GetInactiveCreditCardBenefits) {
  // Add inactive benefits.
  base::Time future_time = AutofillClock::Now() + base::Days(5);

  CreditCardFlatRateBenefit flat_rate_benefit =
      test::GetActiveCreditCardFlatRateBenefit();
  test_api(flat_rate_benefit).SetStartTime(future_time);
  const CreditCardBenefitBase::LinkedCardInstrumentId
      instrument_id_for_flat_rate_benefit =
          flat_rate_benefit.linked_card_instrument_id();
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(flat_rate_benefit));

  CreditCardCategoryBenefit category_benefit =
      test::GetActiveCreditCardCategoryBenefit();
  test_api(category_benefit).SetStartTime(future_time);
  const CreditCardBenefitBase::LinkedCardInstrumentId
      instrument_id_for_category_benefit =
          category_benefit.linked_card_instrument_id();
  const CreditCardCategoryBenefit::BenefitCategory
      benefit_category_for_category_benefit =
          category_benefit.benefit_category();
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(category_benefit));

  CreditCardMerchantBenefit merchant_benefit =
      test::GetActiveCreditCardMerchantBenefit();
  test_api(merchant_benefit).SetStartTime(future_time);
  const CreditCardBenefitBase::LinkedCardInstrumentId
      instrument_id_for_merchant_benefit =
          merchant_benefit.linked_card_instrument_id();
  url::Origin merchant_origin_for_merchant_benefit =
      *merchant_benefit.merchant_domains().begin();
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(merchant_benefit));

  // Should not return any benefits as no benefit is currently active.
  EXPECT_FALSE(payments_data_manager().GetFlatRateBenefitByInstrumentId(
      instrument_id_for_flat_rate_benefit));
  EXPECT_FALSE(
      payments_data_manager().GetCategoryBenefitByInstrumentIdAndCategory(
          instrument_id_for_category_benefit,
          benefit_category_for_category_benefit));
  EXPECT_FALSE(
      payments_data_manager().GetMerchantBenefitByInstrumentIdAndOrigin(
          instrument_id_for_merchant_benefit,
          merchant_origin_for_merchant_benefit));
}

// Tests benefit getters will not return expired benefits.
TEST_P(PaymentsDataManagerServerTest, GetExpiredCreditCardBenefits) {
  // Add Expired benefits.
  base::Time expired_time = AutofillClock::Now() - base::Days(5);

  CreditCardFlatRateBenefit flat_rate_benefit =
      test::GetActiveCreditCardFlatRateBenefit();
  test_api(flat_rate_benefit).SetExpiryTime(expired_time);
  const CreditCardBenefitBase::LinkedCardInstrumentId
      instrument_id_for_flat_rate_benefit =
          flat_rate_benefit.linked_card_instrument_id();
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(flat_rate_benefit));

  CreditCardCategoryBenefit category_benefit =
      test::GetActiveCreditCardCategoryBenefit();
  test_api(category_benefit).SetExpiryTime(expired_time);
  const CreditCardBenefitBase::LinkedCardInstrumentId
      instrument_id_for_category_benefit =
          category_benefit.linked_card_instrument_id();
  const CreditCardCategoryBenefit::BenefitCategory
      benefit_category_for_category_benefit =
          category_benefit.benefit_category();
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(category_benefit));

  CreditCardMerchantBenefit merchant_benefit =
      test::GetActiveCreditCardMerchantBenefit();
  test_api(merchant_benefit).SetExpiryTime(expired_time);
  const CreditCardBenefitBase::LinkedCardInstrumentId
      instrument_id_for_merchant_benefit =
          merchant_benefit.linked_card_instrument_id();
  url::Origin merchant_origin_for_merchant_benefit =
      *merchant_benefit.merchant_domains().begin();
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(merchant_benefit));

  // Should not return any benefits as all of the benefits are expired.
  EXPECT_FALSE(payments_data_manager().GetFlatRateBenefitByInstrumentId(
      instrument_id_for_flat_rate_benefit));
  EXPECT_FALSE(
      payments_data_manager().GetCategoryBenefitByInstrumentIdAndCategory(
          instrument_id_for_category_benefit,
          benefit_category_for_category_benefit));
  EXPECT_FALSE(
      payments_data_manager().GetMerchantBenefitByInstrumentIdAndOrigin(
          instrument_id_for_merchant_benefit,
          merchant_origin_for_merchant_benefit));
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(PaymentsDataManagerTest, HasMaskedBankAccounts_PaymentMethodsDisabled) {
  BankAccount bank_account1 = test::CreatePixBankAccount(1234L);
  BankAccount bank_account2 = test::CreatePixBankAccount(5678L);
  ASSERT_TRUE(GetServerDataTable()->SetMaskedBankAccounts(
      {bank_account1, bank_account2}));
  // We need to call `Refresh()` to ensure that the BankAccounts are loaded
  // again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Disable payment methods prefs.
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);

  // Verify that no bank accounts are loaded into PaymentsDataManager because
  // the AutofillPaymentMethodsEnabled pref is set to false.
  EXPECT_FALSE(payments_data_manager().HasMaskedBankAccounts());
}

TEST_F(PaymentsDataManagerTest, HasMaskedBankAccounts_NoMaskedBankAccounts) {
  // If the user doesn't have any masked bank accounts, or if the masked bank
  // accounts are not synced to PaymentsDatamanager, HasMaskedBankAccounts
  // should return false.
  EXPECT_FALSE(payments_data_manager().HasMaskedBankAccounts());
}

TEST_F(PaymentsDataManagerTest, HasMaskedBankAccounts_MaskedBankAccountsExist) {
  BankAccount bank_account1 = test::CreatePixBankAccount(1234L);
  BankAccount bank_account2 = test::CreatePixBankAccount(5678L);
  ASSERT_TRUE(GetServerDataTable()->SetMaskedBankAccounts(
      {bank_account1, bank_account2}));

  // We need to call `Refresh()` to ensure that the BankAccounts are loaded
  // again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_TRUE(payments_data_manager().HasMaskedBankAccounts());
}

TEST_F(PaymentsDataManagerTest, GetMaskedBankAccounts_PaymentMethodsDisabled) {
  BankAccount bank_account1 = test::CreatePixBankAccount(1234L);
  BankAccount bank_account2 = test::CreatePixBankAccount(5678L);
  ASSERT_TRUE(GetServerDataTable()->SetMaskedBankAccounts(
      {bank_account1, bank_account2}));
  // We need to call `Refresh()` to ensure that the BankAccounts are loaded
  // again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Disable payment methods prefs.
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);

  // Verify that no bank accounts are loaded into PaymentsDataManager because
  // the AutofillPaymentMethodsEnabled pref is set to false.
  EXPECT_THAT(payments_data_manager().GetMaskedBankAccounts(),
              testing::IsEmpty());
}

TEST_F(PaymentsDataManagerTest, GetMaskedBankAccounts_DatabaseUpdated) {
  BankAccount bank_account1 = test::CreatePixBankAccount(1234L);
  BankAccount bank_account2 = test::CreatePixBankAccount(5678L);
  ASSERT_TRUE(GetServerDataTable()->SetMaskedBankAccounts(
      {bank_account1, bank_account2}));

  // Since the PaymentsDataManager was initialized before adding the masked
  // bank accounts to the WebDatabase, we expect GetMaskedBankAccounts to return
  // an empty list.
  base::span<const BankAccount> bank_accounts =
      payments_data_manager().GetMaskedBankAccounts();
  EXPECT_EQ(bank_accounts.size(), 0u);

  // We need to call `Refresh()` to ensure that the BankAccounts are loaded
  // again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  bank_accounts = payments_data_manager().GetMaskedBankAccounts();
  EXPECT_EQ(bank_accounts.size(), 2u);
}

TEST_F(PaymentsDataManagerTest,
       MaskedBankAccountsIconsFetched_DatabaseUpdated) {
  MockAutofillImageFetcher mock_image_fetcher;
  test_api(payments_data_manager()).SetImageFetcher(&mock_image_fetcher);

  BankAccount bank_account1(1234L, u"nickname", GURL("http://www.example1.com"),
                            u"bank_name", u"account_number",
                            BankAccount::AccountType::kChecking);
  BankAccount bank_account2(5678L, u"nickname", GURL("http://www.example2.com"),
                            u"bank_name", u"account_number",
                            BankAccount::AccountType::kChecking);
  ASSERT_TRUE(GetServerDataTable()->SetMaskedBankAccounts(
      {bank_account1, bank_account2}));

  EXPECT_CALL(mock_image_fetcher, FetchPixAccountImagesForURLs);

  // We need to call `Refresh()` to ensure that the BankAccounts are loaded
  // again from the WebDatabase which triggers the call to fetch icons from
  // image fetcher.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
}

TEST_F(PaymentsDataManagerTest, HasEwalletAccounts_ExpOff) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillSyncEwalletAccounts);
  sync_pb::PaymentInstrument payment_instrument_1 =
      test::CreatePaymentInstrumentWithEwalletAccount(1234L);
  sync_pb::PaymentInstrument payment_instrument_2 =
      test::CreatePaymentInstrumentWithEwalletAccount(2345L);
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {payment_instrument_1, payment_instrument_2}));

  // Refresh the PaymentsDataManager. Under normal circumstances with the flag
  // on, this step would load the eWallet payment instruments from the
  // WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Verify that no eWallet accounts are loaded into PaymentsDataManager because
  // the experiment is turned off.
  EXPECT_FALSE(payments_data_manager().HasEwalletAccounts());
}

TEST_F(PaymentsDataManagerTest, HasEwalletAccounts_PaymentMethodsDisabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillSyncEwalletAccounts);
  sync_pb::PaymentInstrument payment_instrument_1 =
      test::CreatePaymentInstrumentWithEwalletAccount(1234L);
  sync_pb::PaymentInstrument payment_instrument_2 =
      test::CreatePaymentInstrumentWithEwalletAccount(2345L);
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {payment_instrument_1, payment_instrument_2}));

  // Refresh the PaymentsDataManager. Under normal circumstances with the flag
  // on, this step would load the bank accounts from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Disable payment methods prefs.
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);

  // Verify that no eWallet accounts are loaded into PaymentsDataManager because
  // the AutofillPaymentMethodsEnabled pref is set to false.
  EXPECT_FALSE(payments_data_manager().HasEwalletAccounts());
}

TEST_F(PaymentsDataManagerTest, HasEwalletAccounts_NoEwalletAccounts) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillSyncEwalletAccounts);

  // If the user doesn't have any eWallet accounts, or if the eWallet accounts
  // are not synced to PaymentsDatamanager, HasEwalletAccounts should return
  // false.
  EXPECT_FALSE(payments_data_manager().HasEwalletAccounts());
}

TEST_F(PaymentsDataManagerTest, HasEwalletAccounts_EwalletAccountsExist) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillSyncEwalletAccounts);
  sync_pb::PaymentInstrument payment_instrument_1 =
      test::CreatePaymentInstrumentWithEwalletAccount(1234L);
  sync_pb::PaymentInstrument payment_instrument_2 =
      test::CreatePaymentInstrumentWithEwalletAccount(2345L);
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {payment_instrument_1, payment_instrument_2}));

  // Refresh the PaymentsDataManager. Under normal circumstances with the flag
  // on, this step would load the bank accounts from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_TRUE(payments_data_manager().HasEwalletAccounts());
}

TEST_F(PaymentsDataManagerTest, GetEwalletAccounts_ExpOff) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillSyncEwalletAccounts);
  sync_pb::PaymentInstrument payment_instrument_1 =
      test::CreatePaymentInstrumentWithEwalletAccount(1234L);
  sync_pb::PaymentInstrument payment_instrument_2 =
      test::CreatePaymentInstrumentWithEwalletAccount(2345L);
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {payment_instrument_1, payment_instrument_2}));

  base::span<const Ewallet> ewallet_accounts =
      payments_data_manager().GetEwalletAccounts();
  // Since the PaymentsDataManager was initialized before adding the eWallet
  // payment instruments to the WebDatabase, we expect GetEwalletAccounts to
  // return an empty list.
  EXPECT_EQ(ewallet_accounts.size(), 0u);

  // Refresh the PaymentsDataManager. Under normal circumstances with the flag
  // on, this step would load the bank accounts from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Verify that no eWallet accounts are loaded into PaymentsDataManager because
  // the experiment is turned off.
  ewallet_accounts = payments_data_manager().GetEwalletAccounts();
  EXPECT_EQ(ewallet_accounts.size(), 0u);
}

TEST_F(PaymentsDataManagerTest, GetEwalletAccounts_PaymentMethodsDisabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillSyncEwalletAccounts);
  sync_pb::PaymentInstrument payment_instrument_1 =
      test::CreatePaymentInstrumentWithEwalletAccount(1234L);
  sync_pb::PaymentInstrument payment_instrument_2 =
      test::CreatePaymentInstrumentWithEwalletAccount(2345L);
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {payment_instrument_1, payment_instrument_2}));

  // We need to call `Refresh()` to ensure that the eWallet payment instruments
  // are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Disable payment methods prefs.
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);

  // Verify that no eWallet accounts are loaded into PaymentsDataManager because
  // the AutofillPaymentMethodsEnabled pref is set to false.
  EXPECT_THAT(payments_data_manager().GetEwalletAccounts(), testing::IsEmpty());
}

TEST_F(PaymentsDataManagerTest, GetEwalletAccounts_DatabaseUpdated) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillSyncEwalletAccounts);
  sync_pb::PaymentInstrument payment_instrument_1 =
      test::CreatePaymentInstrumentWithEwalletAccount(1234L);
  sync_pb::PaymentInstrument payment_instrument_2 =
      test::CreatePaymentInstrumentWithEwalletAccount(2345L);
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {payment_instrument_1, payment_instrument_2}));

  // Since the PaymentsDataManager was initialized before adding the eWallet
  // payment instruments to the WebDatabase, we expect GetEwalletAccounts to
  // return an empty list.
  base::span<const Ewallet> ewallet_accounts =
      payments_data_manager().GetEwalletAccounts();
  EXPECT_EQ(ewallet_accounts.size(), 0u);

  // We need to call `Refresh()` to ensure that the eWallet payment instruments
  // are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  ewallet_accounts = payments_data_manager().GetEwalletAccounts();
  EXPECT_EQ(ewallet_accounts.size(), 2u);
}

TEST_F(PaymentsDataManagerTest, GetEwalletAccounts_VerifyFields) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillSyncEwalletAccounts);
  sync_pb::PaymentInstrument payment_instrument =
      test::CreatePaymentInstrumentWithEwalletAccount(1234L);
  payment_instrument.mutable_ewallet_details()->add_supported_payment_link_uris(
      "supported_payment_link_uri_2");
  ASSERT_TRUE(
      GetServerDataTable()->SetPaymentInstruments({payment_instrument}));

  // Since the PaymentsDataManager was initialized before adding the eWallet
  // payment instruments to the WebDatabase, we expect GetEwalletAccounts to
  // return an empty list.
  base::span<const Ewallet> ewallet_accounts =
      payments_data_manager().GetEwalletAccounts();
  EXPECT_EQ(ewallet_accounts.size(), 0u);

  // We need to call `Refresh()` to ensure that the eWallet payment instruments
  // are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  ewallet_accounts = payments_data_manager().GetEwalletAccounts();
  EXPECT_EQ(ewallet_accounts.size(), 1u);

  const Ewallet ewallet_account = ewallet_accounts.front();
  EXPECT_EQ(ewallet_account.payment_instrument().instrument_id(),
            payment_instrument.instrument_id());
  EXPECT_EQ(ewallet_account.payment_instrument().instrument_id(),
            payment_instrument.instrument_id());
  EXPECT_EQ(ewallet_account.payment_instrument().nickname(),
            base::UTF8ToUTF16(payment_instrument.nickname()));
  EXPECT_EQ(ewallet_account.payment_instrument().display_icon_url().spec(),
            payment_instrument.display_icon_url());
  EXPECT_EQ(ewallet_account.payment_instrument().is_fido_enrolled(),
            payment_instrument.device_details().is_fido_enrolled());
  EXPECT_EQ(
      ewallet_account.ewallet_name(),
      base::UTF8ToUTF16(payment_instrument.ewallet_details().ewallet_name()));
  EXPECT_EQ(ewallet_account.account_display_name(),
            base::UTF8ToUTF16(
                payment_instrument.ewallet_details().account_display_name()));
  EXPECT_EQ(ewallet_account.supported_payment_link_uris().size(),
            static_cast<size_t>(payment_instrument.ewallet_details()
                                    .supported_payment_link_uris()
                                    .size()));
}

TEST_F(PaymentsDataManagerTest, EwalletAccountsIconsFetched_DatabaseUpdated) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillSyncEwalletAccounts);
  MockAutofillImageFetcher mock_image_fetcher;
  test_api(payments_data_manager()).SetImageFetcher(&mock_image_fetcher);

  sync_pb::PaymentInstrument payment_instrument;
  payment_instrument.set_instrument_id(1234L);
  payment_instrument.set_display_icon_url("http://www.example1.com");
  payment_instrument.mutable_ewallet_details();
  ASSERT_TRUE(
      GetServerDataTable()->SetPaymentInstruments({payment_instrument}));

  EXPECT_CALL(mock_image_fetcher, FetchCreditCardArtImagesForURLs);

  // We need to call `Refresh()` to ensure that the eWallet payment instruments
  // are loaded again from the WebDatabase which triggers the call to fetch
  // icons from image fetcher.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
}

TEST_F(
    PaymentsDataManagerTest,
    GetEwalletAccounts_PaymentsDataManagerRefreshedTwice_NoDuplicatedEwalletAccounts) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillSyncEwalletAccounts);
  sync_pb::PaymentInstrument payment_instrument_1 =
      test::CreatePaymentInstrumentWithEwalletAccount(1234L);
  sync_pb::PaymentInstrument payment_instrument_2 =
      test::CreatePaymentInstrumentWithEwalletAccount(2345L);
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {payment_instrument_1, payment_instrument_2}));

  // Since the PaymentsDataManager was initialized before adding the eWallet
  // payment instruments to the WebDatabase, we expect GetEwalletAccounts to
  // return an empty list.
  base::span<const Ewallet> ewallet_accounts =
      payments_data_manager().GetEwalletAccounts();
  EXPECT_EQ(ewallet_accounts.size(), 0u);

  // We need to call `Refresh()` to ensure that the eWallet payment instruments
  // are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  ewallet_accounts = payments_data_manager().GetEwalletAccounts();
  EXPECT_EQ(ewallet_accounts.size(), 2u);

  // Invoke `Refresh()` again.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  ewallet_accounts = payments_data_manager().GetEwalletAccounts();
  EXPECT_EQ(ewallet_accounts.size(), 2u);
}

// Tests that eWallet data is unchanged when the `kAutofillBnplEnabled` pref
// is turned on/off.
TEST_F(
    PaymentsDataManagerTest,
    OnPaymentInstrumentEnabledPrefChange_BnplEnabledPrefChanged_EwalletsUnchanged) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {features::kAutofillSyncEwalletAccounts,
       features::kAutofillEnableBuyNowPayLaterSyncing},
      {});
  sync_pb::PaymentInstrument ewallet_1 =
      test::CreatePaymentInstrumentWithEwalletAccount(1234L);
  sync_pb::PaymentInstrument ewallet_2 =
      test::CreatePaymentInstrumentWithEwalletAccount(2345L);
  sync_pb::PaymentInstrument linked_issuer =
      test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          3456L, std::string(kBnplAffirmIssuerId), "USD",
          /*min_price_in_micros=*/0,
          /*max_price_in_micros=*/35'000'000);
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {ewallet_1, ewallet_2, linked_issuer}));
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {test::CreatePaymentInstrumentCreationOptionWithBnplIssuer("5678")}));

  // Since the PaymentsDataManager was initialized before adding the
  // payment instruments to the WebDatabase, we expect `GetEwalletAccounts()`
  // and `GetBnplIssuers()` to return an empty list.
  EXPECT_EQ(payments_data_manager().GetEwalletAccounts().size(), 0U);
  EXPECT_EQ(payments_data_manager().GetBnplIssuers().size(), 0U);

  // We need to call `Refresh()` to ensure that the payment instruments
  // are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_EQ(payments_data_manager().GetBnplIssuers().size(), 2U);
  EXPECT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 1U);
  EXPECT_EQ(payments_data_manager().GetLinkedBnplIssuers().size(), 1U);
  EXPECT_EQ(payments_data_manager().GetEwalletAccounts().size(), 2U);

  ASSERT_TRUE(prefs::IsAutofillBnplEnabled(prefs_.get()));
  prefs::SetAutofillBnplEnabled(prefs_.get(), false);
  WaitForOnPaymentsDataChanged();

  EXPECT_TRUE(payments_data_manager().GetBnplIssuers().empty());
  EXPECT_TRUE(payments_data_manager().GetUnlinkedBnplIssuers().empty());
  EXPECT_TRUE(payments_data_manager().GetLinkedBnplIssuers().empty());
  EXPECT_EQ(payments_data_manager().GetEwalletAccounts().size(), 2U);

  prefs::SetAutofillBnplEnabled(prefs_.get(), true);
  WaitForOnPaymentsDataChanged();

  EXPECT_EQ(payments_data_manager().GetBnplIssuers().size(), 2U);
  EXPECT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 1U);
  EXPECT_EQ(payments_data_manager().GetLinkedBnplIssuers().size(), 1U);
  EXPECT_EQ(payments_data_manager().GetEwalletAccounts().size(), 2U);
}
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
// Tests that no linked BNPL issuers are returned if the BNPL sync flag is off.
TEST_P(PaymentsDataManagerServerTest, GetLinkedBnplIssuers_FlagOff) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillEnableBuyNowPayLaterSyncing);
  sync_pb::PaymentInstrument payment_instrument =
      test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          1234L, std::string(kBnplAffirmIssuerId), "USD",
          /*min_price_in_micros=*/0,
          /*max_price_in_micros=*/35'000'000);
  ASSERT_TRUE(
      GetServerDataTable()->SetPaymentInstruments({payment_instrument}));

  base::span<const BnplIssuer> linked_bnpl_issuers =
      payments_data_manager().GetLinkedBnplIssuers();
  // Since the PaymentsDataManager was initialized before adding the linked BNPL
  // issuer payment instruments to the WebDatabase, `GetLinkedBnplIssuers()` is
  // expected to return an empty list.
  EXPECT_TRUE(linked_bnpl_issuers.empty());

  // Refresh the PaymentsDataManager. Under normal circumstances with the flag
  // on, this step would load the linked BNPL issuers from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Verify that no linked BNPL issuers are loaded into PaymentsDataManager
  // because the experiment is turned off.
  EXPECT_TRUE(payments_data_manager().GetLinkedBnplIssuers().empty());
}

// Tests that no linked BNPL issuers are returned if the "Save and fill payment
// methods" toggle is off.
TEST_P(PaymentsDataManagerServerTest,
       GetLinkedBnplIssuers_PaymentMethodsDisabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableBuyNowPayLaterSyncing);
  sync_pb::PaymentInstrument payment_instrument_1 =
      test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          1234L, std::string(kBnplAffirmIssuerId), "USD",
          /*min_price_in_micros=*/0,
          /*max_price_in_micros=*/35'000'000);
  sync_pb::PaymentInstrument payment_instrument_2 =
      test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          2345L, std::string(kBnplZipIssuerId), "USD",
          /*min_price_in_micros=*/0,
          /*max_price_in_micros=*/35'000'000);
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {payment_instrument_1, payment_instrument_2}));

  // `Refresh()` must be called to ensure that the linked BNPL issuer payment
  // instruments are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Disable payment methods prefs.
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);

  // Verify that no linked BNPL issuers are loaded into PaymentsDataManager
  // because the AutofillPaymentMethodsEnabled pref is set to false.
  EXPECT_TRUE(payments_data_manager().GetLinkedBnplIssuers().empty());
}

// Tests that no linked BNPL issuers are cached if the only issuer synced is
// unsupported.
TEST_P(PaymentsDataManagerServerTest, GetLinkedBnplIssuers_UnsupportedIssuer) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableBuyNowPayLaterSyncing);
  sync_pb::PaymentInstrument payment_instrument_1 =
      test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          1234L, "unsupported_issuer_id", "USD",
          /*min_price_in_micros=*/0,
          /*max_price_in_micros=*/35'000'000);
  ASSERT_TRUE(
      GetServerDataTable()->SetPaymentInstruments({payment_instrument_1}));

  // `Refresh()` must be called to ensure that the linked BNPL issuer payment
  // instruments are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Verify that no linked BNPL issuers are cached into PaymentsDataManager
  // because the only issuer synced was unsupported.
  EXPECT_TRUE(payments_data_manager().GetLinkedBnplIssuers().empty());
}

// If the conditions are met to return a linked BNPL issuer, this test ensures
// it is returned and verifies that they had the expected values upon returning.
TEST_P(PaymentsDataManagerServerTest, GetLinkedBnplIssuers) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableBuyNowPayLaterSyncing);
  int64_t instrument_id = 1234L;
  std::string issuer_id = std::string(kBnplAffirmIssuerId);
  std::string currency = "USD";
  uint64_t min_price_in_micros = 5'000'000;
  uint64_t max_price_in_micros = 35'000'000;
  sync_pb::PaymentInstrument payment_instrument =
      test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          instrument_id, issuer_id, currency, min_price_in_micros,
          max_price_in_micros);
  ASSERT_TRUE(
      GetServerDataTable()->SetPaymentInstruments({payment_instrument}));

  // Since the PaymentsDataManager was initialized before adding the linked BNPL
  // issuer payment instruments to the WebDatabase, `GetLinkedBnplIssuers()` is
  // expected to return an empty list.
  base::span<const BnplIssuer> linked_bnpl_issuers =
      payments_data_manager().GetLinkedBnplIssuers();
  EXPECT_TRUE(linked_bnpl_issuers.empty());

  // `Refresh()` must be called to ensure that the linked BNPL issuer payment
  // instruments are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  linked_bnpl_issuers = payments_data_manager().GetLinkedBnplIssuers();

  ASSERT_EQ(linked_bnpl_issuers.size(), 1U);
  EXPECT_EQ(linked_bnpl_issuers[0],
            BnplIssuer(instrument_id, ConvertToBnplIssuerIdEnum(issuer_id),
                       /*eligible_price_ranges=*/
                       {BnplIssuer::EligiblePriceRange(
                           currency, /*price_lower_bound=*/min_price_in_micros,
                           /*price_upper_bound=*/max_price_in_micros)}));
}

// This test ensures that if the server accidentally returns duplicate linked
// BNPL issuers it is handled gracefully in Chrome.
TEST_P(PaymentsDataManagerServerTest, GetLinkedBnplIssuers_DuplicateIssuers) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableBuyNowPayLaterSyncing);
  int64_t instrument_id = 1234L;
  std::string issuer_id = std::string(kBnplAffirmIssuerId);
  std::string currency = "USD";
  uint64_t min_price_in_micros = 5'000'000;
  uint64_t max_price_in_micros = 35'000'000;
  sync_pb::PaymentInstrument payment_instrument =
      test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          instrument_id, issuer_id, currency, min_price_in_micros,
          max_price_in_micros);
  sync_pb::PaymentInstrument payment_instrument_2 = payment_instrument;
  payment_instrument_2.set_instrument_id(5678L);
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {payment_instrument, payment_instrument_2}));

  // Since the PaymentsDataManager was initialized before adding the linked BNPL
  // issuer payment instruments to the WebDatabase, `GetLinkedBnplIssuers()` is
  // expected to return an empty list.
  base::span<const BnplIssuer> linked_bnpl_issuers =
      payments_data_manager().GetLinkedBnplIssuers();
  EXPECT_TRUE(linked_bnpl_issuers.empty());

  // `Refresh()` must be called to ensure that the linked BNPL issuer payment
  // instruments are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  linked_bnpl_issuers = payments_data_manager().GetLinkedBnplIssuers();

  ASSERT_EQ(linked_bnpl_issuers.size(), 1U);
  EXPECT_EQ(linked_bnpl_issuers[0],
            BnplIssuer(instrument_id, ConvertToBnplIssuerIdEnum(issuer_id),
                       /*eligible_price_ranges=*/
                       {BnplIssuer::EligiblePriceRange(
                           currency, /*price_lower_bound=*/min_price_in_micros,
                           /*price_upper_bound=*/max_price_in_micros)}));
}

// If the conditions are met to return a linked BNPL issuer, but it does not
// have an eligible price range this test ensures it is not returned.
TEST_P(PaymentsDataManagerServerTest,
       GetLinkedBnplIssuers_NoEligiblePriceRange) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableBuyNowPayLaterSyncing);
  int64_t instrument_id = 1234L;
  std::string issuer_id = std::string(kBnplAffirmIssuerId);
  std::string currency = "USD";
  uint64_t min_price_in_micros = 50'000'000;
  uint64_t max_price_in_micros = 35'000'000;
  sync_pb::PaymentInstrument payment_instrument =
      test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          instrument_id, issuer_id, currency, min_price_in_micros,
          max_price_in_micros);
  sync_pb::BnplIssuerDetails* bnpl_issuer_details =
      payment_instrument.mutable_bnpl_issuer_details();
  bnpl_issuer_details->clear_eligible_price_range();
  ASSERT_TRUE(
      GetServerDataTable()->SetPaymentInstruments({payment_instrument}));

  // Since the PaymentsDataManager was initialized before adding the linked BNPL
  // issuer payment instruments to the WebDatabase, `GetLinkedBnplIssuers()` is
  // expected to return an empty list.
  base::span<const BnplIssuer> linked_bnpl_issuers =
      payments_data_manager().GetLinkedBnplIssuers();
  EXPECT_TRUE(linked_bnpl_issuers.empty());

  // `Refresh()` must be called to ensure that the linked BNPL issuer payment
  // instruments are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  linked_bnpl_issuers = payments_data_manager().GetLinkedBnplIssuers();

  EXPECT_TRUE(linked_bnpl_issuers.empty());
}

// This test verifies that a linked BNPL issuer is not returned when it meets
// initial criteria but lacks an eligible price range specifying 'USD' currency.
TEST_P(PaymentsDataManagerServerTest,
       GetLinkedBnplIssuers_NonUsdPriceRangeRejected) {
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableBuyNowPayLaterSyncing);
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          /*instrument_id=*/1234L,
          /*issuer_id=*/std::string(kBnplAffirmIssuerId), /*currency=*/"CAD",
          /*min_price_in_micros=*/5'000'000,
          /*max_price_in_micros=*/35'000'000)}));

  // `Refresh()` must be called to ensure that the linked BNPL issuer payment
  // instruments are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // No linked BNPL issuers should be cached as there is no eligible price
  // range present.
  EXPECT_TRUE(payments_data_manager().GetLinkedBnplIssuers().empty());
}

// Tests that externally linked BNPL issuer will not be added  if flag
// `AutofillEnableBuyNowPayLaterForExternallyLinked` is disabled.
TEST_P(PaymentsDataManagerServerTest,
       GetLinkedBnplIssuers_IssuerLinkedExternally_FlagDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kAutofillEnableBuyNowPayLaterSyncing,
                            features::kAutofillEnableBuyNowPayLaterForKlarna},
      /*disabled_features=*/{
          features::kAutofillEnableBuyNowPayLaterForExternallyLinked});
  sync_pb::PaymentInstrument payment_instrument =
      test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          /*instrument_id=*/1234L, std::string(kBnplKlarnaIssuerId), "USD",
          /*min_price_in_micros=*/0,
          /*max_price_in_micros=*/35'000'000,
          /*actions_required=*/
          {sync_pb::PaymentInstrument_ActionRequired_ACCEPT_TOS});
  ASSERT_TRUE(
      GetServerDataTable()->SetPaymentInstruments({payment_instrument}));
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  base::span<const BnplIssuer> linked_bnpl_issuers =
      payments_data_manager().GetLinkedBnplIssuers();

  ASSERT_EQ(linked_bnpl_issuers.size(), 0U);
}

// Tests that `action_required` is set for BNPL issuers if flag
// `AutofillEnableBuyNowPayLaterForExternallyLinked` is enabled.
TEST_P(PaymentsDataManagerServerTest,
       GetLinkedBnplIssuers_IssuerLinkedExternally) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kAutofillEnableBuyNowPayLaterSyncing,
       features::kAutofillEnableBuyNowPayLaterForKlarna,
       features::kAutofillEnableBuyNowPayLaterForExternallyLinked},
      /*disabled_features=*/{});
  sync_pb::PaymentInstrument payment_instrument =
      test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          /*instrument_id=*/1234L, std::string(kBnplKlarnaIssuerId), "USD",
          /*min_price_in_micros=*/0,
          /*max_price_in_micros=*/35'000'000,
          /*actions_required=*/
          {sync_pb::PaymentInstrument_ActionRequired_ACCEPT_TOS});
  ASSERT_TRUE(
      GetServerDataTable()->SetPaymentInstruments({payment_instrument}));
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  base::span<const BnplIssuer> linked_bnpl_issuers =
      payments_data_manager().GetLinkedBnplIssuers();

  ASSERT_EQ(linked_bnpl_issuers.size(), 1U);
  EXPECT_EQ(
      linked_bnpl_issuers[0],
      BnplIssuer(
          /*instrument_id=*/1234L, BnplIssuer::IssuerId::kBnplKlarna,
          /*eligible_price_ranges=*/
          {BnplIssuer::EligiblePriceRange("USD", /*price_lower_bound=*/0,
                                          /*price_upper_bound=*/35'000'000)},
          /*action_required=*/
          DenseSet({PaymentInstrument::ActionRequired::kAcceptTos})));
}

// Tests that a linked BNPL issuer is not returned if the app locale is not
// supported by the BNPL issuer.
TEST_P(PaymentsDataManagerServerTest,
       GetLinkedBnplIssuers_AppLocaleNotSupportedRejected) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kAutofillEnableBuyNowPayLaterSyncing,
       features::kAutofillEnableBnplAffirmInternationalization,
       features::kAutofillEnableBnplKlarnaInternationalization},
      /*disabled_features=*/{});

  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          /*instrument_id=*/1234L,
          /*issuer_id=*/std::string(kBnplAffirmIssuerId), /*currency=*/"USD",
          /*min_price_in_micros=*/5'000'000,
          /*max_price_in_micros=*/35'000'000)}));

  ResetPaymentsDataManager(UseSyncTransportMode(),
                           base::i18n::GetKnownLanguageTag("es-US"), "US");
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_TRUE(payments_data_manager().GetLinkedBnplIssuers().empty());
}

#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

TEST_F(PaymentsDataManagerTest,
       OnBenefitsPrefChange_PrefIsOn_LoadsCardBenefits) {
  // Add the card benefits to the web database.
  std::vector<CreditCardBenefit> card_benefits;
  card_benefits.push_back(test::GetActiveCreditCardFlatRateBenefit());
  card_benefits.push_back(test::GetActiveCreditCardCategoryBenefit());
  card_benefits.push_back(test::GetActiveCreditCardMerchantBenefit());
  SetCreditCardBenefits(card_benefits);

  // Verify that the card benefits are not loaded from the web database.
  ASSERT_EQ(test_api(payments_data_manager()).GetCreditCardBenefitsCount(), 0U);

  prefs::SetPaymentCardBenefits(prefs_.get(), true);
  WaitForOnPaymentsDataChanged();

  // Verify that the card benefits are loaded from the web database.
  ASSERT_EQ(card_benefits.size(),
            test_api(payments_data_manager()).GetCreditCardBenefitsCount());
}

TEST_F(PaymentsDataManagerTest,
       OnAutofillPaymentsCardBenefitsPrefChange_PrefIsOff_ClearsCardBenefits) {
  // Enable card benefits sync flag.
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableCardBenefitsSync);
  // Add the card benefits to the web database.
  std::vector<CreditCardBenefit> card_benefits;
  card_benefits.push_back(test::GetActiveCreditCardFlatRateBenefit());
  card_benefits.push_back(test::GetActiveCreditCardCategoryBenefit());
  card_benefits.push_back(test::GetActiveCreditCardMerchantBenefit());
  SetCreditCardBenefits(card_benefits);
  // Refresh to load the card benefits from the web database. It requires
  // enabling card benefits sync flag.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  ASSERT_EQ(card_benefits.size(),
            test_api(payments_data_manager()).GetCreditCardBenefitsCount());

  // Disable autofill payment card benefits pref and check that no benefits
  // are returned.
  prefs::SetPaymentCardBenefits(prefs_.get(), false);
  ASSERT_EQ(test_api(payments_data_manager()).GetCreditCardBenefitsCount(), 0U);
}

// Tests that card benefits are not saved in PaymentsDataManager if the card
// benefits pref is disabled.
TEST_F(PaymentsDataManagerTest,
       OnAutofillPaymentsCardBenefits_PrefIsOff_BenefitsAreNotReturned) {
  // Enable card benefits sync flag.
  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableCardBenefitsSync);
  prefs::SetPaymentCardBenefits(prefs_.get(), false);

  // Add the card benefits to the web database.
  std::vector<CreditCardBenefit> card_benefits;
  CreditCardFlatRateBenefit flat_rate_benefit =
      test::GetActiveCreditCardFlatRateBenefit();
  CreditCardCategoryBenefit category_benefit =
      test::GetActiveCreditCardCategoryBenefit();
  CreditCardMerchantBenefit merchant_benefit =
      test::GetActiveCreditCardMerchantBenefit();
  card_benefits.push_back(flat_rate_benefit);
  card_benefits.push_back(category_benefit);
  card_benefits.push_back(merchant_benefit);
  SetCreditCardBenefits(card_benefits);

  // Refresh to load the card benefits from the web database. Make sure no card
  // benefits are saved to PaymentsDataManager.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
  ASSERT_EQ(test_api(payments_data_manager()).GetCreditCardBenefitsCount(), 0u);

  // Ensure no card benefits are returned.
  EXPECT_EQ(std::nullopt,
            payments_data_manager().GetFlatRateBenefitByInstrumentId(
                flat_rate_benefit.linked_card_instrument_id()));
  EXPECT_EQ(std::nullopt,
            payments_data_manager().GetMerchantBenefitByInstrumentIdAndOrigin(
                merchant_benefit.linked_card_instrument_id(),
                *merchant_benefit.merchant_domains().begin()));
  EXPECT_EQ(std::nullopt,
            payments_data_manager().GetCategoryBenefitByInstrumentIdAndCategory(
                category_benefit.linked_card_instrument_id(),
                category_benefit.benefit_category()));
}

// Tests that card benefits are not saved in PaymentsDataManager if the card
// benefits sync flag is disabled.
TEST_F(PaymentsDataManagerTest,
       OnAutofillPaymentsCardBenefits_SyncFlagIsOff_BenefitsAreNotReturned) {
  // Disable card benefits sync flag.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillEnableCardBenefitsSync);
  // Set card benefits preference to true. This will immediately trigger
  // an attempt to load Benefits due to the listener, so wait for PayDM.
  prefs::SetPaymentCardBenefits(prefs_.get(), true);
  WaitForOnPaymentsDataChanged();
  // Add the card benefits to the web database.
  std::vector<CreditCardBenefit> card_benefits;
  CreditCardFlatRateBenefit flat_rate_benefit =
      test::GetActiveCreditCardFlatRateBenefit();
  CreditCardCategoryBenefit category_benefit =
      test::GetActiveCreditCardCategoryBenefit();
  CreditCardMerchantBenefit merchant_benefit =
      test::GetActiveCreditCardMerchantBenefit();
  card_benefits.push_back(flat_rate_benefit);
  card_benefits.push_back(category_benefit);
  card_benefits.push_back(merchant_benefit);
  SetCreditCardBenefits(card_benefits);

  // Refresh to load the card benefits from the web database. Make sure no card
  // benefits are saved to PaymentsDataManager.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
  ASSERT_EQ(test_api(payments_data_manager()).GetCreditCardBenefitsCount(), 0u);

  // Ensure no card benefits are returned.
  EXPECT_EQ(std::nullopt,
            payments_data_manager().GetFlatRateBenefitByInstrumentId(
                flat_rate_benefit.linked_card_instrument_id()));
  EXPECT_EQ(std::nullopt,
            payments_data_manager().GetMerchantBenefitByInstrumentIdAndOrigin(
                merchant_benefit.linked_card_instrument_id(),
                *merchant_benefit.merchant_domains().begin()));
  EXPECT_EQ(std::nullopt,
            payments_data_manager().GetCategoryBenefitByInstrumentIdAndCategory(
                category_benefit.linked_card_instrument_id(),
                category_benefit.benefit_category()));
}

#if !BUILDFLAG(IS_IOS)
TEST_F(PaymentsDataManagerTest,
       TestNoImageFetchingAttemptForCardsWithInvalidCardArtUrls) {
  base::HistogramTester histogram_tester;

  const gfx::Image* actual_image =
      payments_data_manager().GetCreditCardArtImageForUrl(GURL());
  EXPECT_FALSE(actual_image);
  EXPECT_EQ(histogram_tester.GetTotalSum("Autofill.ImageFetcher.Result"), 0);
}

TEST_F(PaymentsDataManagerTest, ProcessCardArtUrlChanges) {
  MockAutofillImageFetcher mock_image_fetcher;
  test_api(payments_data_manager()).SetImageFetcher(&mock_image_fetcher);
  auto wait_for_fetch_images_for_url = [&] {
    base::RunLoop run_loop;
    EXPECT_CALL(mock_image_fetcher, FetchCreditCardArtImagesForURLs)
        .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
    run_loop.Run();
  };

  CreditCard card = test::GetMaskedServerCardVisa();
  card.set_server_id("card_server_id");
  test_api(payments_data_manager()).AddServerCreditCard(card);
  WaitForOnPaymentsDataChanged();

  card.set_server_id("card_server_id");
  card.set_card_art_url(GURL("https://www.example.com/card1"));
  std::vector<GURL> updated_urls;
  updated_urls.emplace_back("https://www.example.com/card1");

  test_api(payments_data_manager()).AddServerCreditCard(card);
  wait_for_fetch_images_for_url();

  card.set_card_art_url(GURL("https://www.example.com/card2"));
  updated_urls.clear();
  updated_urls.emplace_back("https://www.example.com/card2");

  test_api(payments_data_manager()).AddServerCreditCard(card);
  wait_for_fetch_images_for_url();
}

// Verifies that `ProcessCardArtUrlChanges()` deduplicates card art URLs shared
// across multiple server credit cards before requesting fetches.
TEST_F(PaymentsDataManagerTest, ProcessCardArtUrlChanges_DeduplicatesUrls) {
  MockAutofillImageFetcher mock_image_fetcher;
  test_api(payments_data_manager()).SetImageFetcher(&mock_image_fetcher);

  const GURL shared_url("https://www.example.com/shared_art");
  CreditCard card1 = test::GetMaskedServerCardVisa();
  card1.set_server_id("card_server_id_1");
  card1.set_card_art_url(shared_url);
  CreditCard card2 = test::GetMaskedServerCardAmex();
  card2.set_server_id("card_server_id_2");
  card2.set_card_art_url(shared_url);

  GetServerDataTable()->SetServerCreditCards({card1, card2});

  EXPECT_CALL(mock_image_fetcher,
              FetchCreditCardArtImagesForURLs(testing::ElementsAre(shared_url),
                                              testing::_));
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
  test_api(payments_data_manager()).SetImageFetcher(nullptr);
}

// Params:
// 1. Whether the benefits toggle is turned on or off.
class PaymentsDataManagerStartupBenefitsTest
    : public PaymentsDataManagerHelper,
      public testing::Test,
      public testing::WithParamInterface<bool> {
 public:
  PaymentsDataManagerStartupBenefitsTest() { SetUpTest(); }

  ~PaymentsDataManagerStartupBenefitsTest() override = default;

  bool IsBenefitsPrefTurnedOn() const { return GetParam(); }
};

INSTANTIATE_TEST_SUITE_P(,
                         PaymentsDataManagerStartupBenefitsTest,
                         testing::Bool());

// Tests that on startup we log the value of the card benefits pref.
TEST_P(PaymentsDataManagerStartupBenefitsTest,
       LogIsCreditCardBenefitsEnabledAtStartup) {
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), true);
  prefs::SetPaymentCardBenefits(prefs_.get(), IsBenefitsPrefTurnedOn());
  base::HistogramTester histogram_tester;
  ResetPaymentsDataManager();
  histogram_tester.ExpectUniqueSample(
      "Autofill.PaymentMethods.CardBenefitsIsEnabled.Startup",
      IsBenefitsPrefTurnedOn(), 1);
}
#endif  // !BUILDFLAG(IS_IOS)

// Tests that on startup if payment methods are disabled we don't log if
// benefits are enabled/disabled.
TEST_F(PaymentsDataManagerTest,
       LogIsCreditCardBenefitsEnabledAtStartup_PaymentMethodsDisabled) {
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);
  base::HistogramTester histogram_tester;
  ResetPaymentsDataManager();
  histogram_tester.ExpectTotalCount(
      "Autofill.PaymentMethods.CardBenefitsIsEnabled.Startup", 0);
}

// Tests that on startup if there is no pref service for the PaymentsDataManager
// we don't log if benefits are enabled/disabled.
TEST_F(PaymentsDataManagerTest,
       LogIsCreditCardBenefitsEnabledAtStartup_NullPrefService) {
  base::HistogramTester histogram_tester;
  PaymentsDataManager payments_data_manager = PaymentsDataManager(
      /*profile_database=*/nullptr,
      /*account_database=*/nullptr,
      /*image_fetcher=*/nullptr,
      /*pref_service=*/nullptr,
      /*sync_service=*/nullptr,
      /*identity_manager=*/nullptr,
      /*variations_country_code=*/GeoIpCountryCode("US"),
      /*app_locale=*/base::i18n::GetKnownLanguageTag("en-US"),
      /*autofill_optimization_guide_decider=*/nullptr);

  histogram_tester.ExpectTotalCount(
      "Autofill.PaymentMethods.CardBenefitsIsEnabled.Startup", 0);
}

// Params:
// 1. Benefit source.
// 2. Whether the travel category and merchant benefits experiment is enabled.
class PaymentsDataManagerIsCardEligibleForBenefitsTest
    : public PaymentsDataManagerHelper,
      public testing::Test {
 public:
  void SetUp() override {
    SetUpTest();
    ResetPaymentsDataManager();
  }
  void TearDown() override { TearDownTest(); }
};

#if BUILDFLAG(IS_IOS)

// Tests that `IsCardEligibleForBenefits` returns `false` for iOS platforms.
TEST_F(PaymentsDataManagerIsCardEligibleForBenefitsTest, UnsupportedPlatform) {
  CreditCard card = test::GetMaskedServerCard();
  card.set_benefit_source(kAmexCardBenefitSource);
  EXPECT_FALSE(payments_data_manager().IsCardEligibleForBenefits(card));
}

#endif  // BUILDFLAG(IS_IOS)

#if !BUILDFLAG(IS_IOS)

// Tests that `IsCardEligibleForBenefits` returns `false` when the benefit
// source is invalid.
TEST_F(PaymentsDataManagerIsCardEligibleForBenefitsTest, InvalidBenefitSource) {
  CreditCard card = test::GetMaskedServerCard();
  card.set_benefit_source("invalid");
  EXPECT_FALSE(payments_data_manager().IsCardEligibleForBenefits(card));
}

// Tests that `IsCardEligibleForBenefits` returns `true` when the benefit
// source is `kAmexCardBenefitSource`.
TEST_F(PaymentsDataManagerIsCardEligibleForBenefitsTest, AmexBenefitSource) {
  CreditCard card = test::GetMaskedServerCard();
  card.set_benefit_source(std::string(kAmexCardBenefitSource));
  EXPECT_TRUE(payments_data_manager().IsCardEligibleForBenefits(card));
}

// Tests that `IsCardEligibleForBenefits` returns `true` when the benefit
// source is `kBmoCardBenefitSource`.
TEST_F(PaymentsDataManagerIsCardEligibleForBenefitsTest, BmoBenefitSource) {
  CreditCard card = test::GetMaskedServerCard();
  card.set_benefit_source(std::string(kBmoCardBenefitSource));
  EXPECT_TRUE(payments_data_manager().IsCardEligibleForBenefits(card));
}

// Tests that `IsCardEligibleForBenefits` returns `true` for flat rate benefits
// sourced from `kCurinosCardBenefitSource`.
TEST_F(PaymentsDataManagerIsCardEligibleForBenefitsTest,
       CurinosBenefitSource_FlatRateBenefit) {
  CreditCard card = test::GetMaskedServerCard();
  card.set_benefit_source(std::string(kCurinosCardBenefitSource));

  // Add a flat rate benefit to the card.
  CreditCardFlatRateBenefit flat_rate_benefit =
      test::GetActiveCreditCardFlatRateBenefit();
  card.set_instrument_id(*flat_rate_benefit.linked_card_instrument_id());
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(flat_rate_benefit));

  EXPECT_TRUE(payments_data_manager().IsCardEligibleForBenefits(card));
}

// Tests that `IsCardEligibleForBenefits` returns `true` for merchant benefits
// sourced from `kCurinosCardBenefitSource`.
TEST_F(PaymentsDataManagerIsCardEligibleForBenefitsTest,
       CurinosBenefitSource_MerchantBenefit) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillEnableTravelCategoryAndMerchantBenefitsFromCurinos);

  CreditCard card = test::GetMaskedServerCard();
  card.set_benefit_source(std::string(kCurinosCardBenefitSource));

  // Add a merchant benefit to the card.
  CreditCardMerchantBenefit merchant_benefit =
      test::GetActiveCreditCardMerchantBenefit();
  card.set_instrument_id(*merchant_benefit.linked_card_instrument_id());
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(merchant_benefit));

  EXPECT_TRUE(payments_data_manager().IsCardEligibleForBenefits(card));
}

// Tests that `IsCardEligibleForBenefits` returns `false` for merchant benefits
// sourced from `kCurinosCardBenefitSource` when the flag is disabled.
TEST_F(PaymentsDataManagerIsCardEligibleForBenefitsTest,
       CurinosBenefitSource_MerchantBenefit_FlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillEnableTravelCategoryAndMerchantBenefitsFromCurinos);

  CreditCard card = test::GetMaskedServerCard();
  card.set_benefit_source(std::string(kCurinosCardBenefitSource));

  // Add a merchant benefit to the card.
  CreditCardMerchantBenefit merchant_benefit =
      test::GetActiveCreditCardMerchantBenefit();
  card.set_instrument_id(*merchant_benefit.linked_card_instrument_id());
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(merchant_benefit));

  EXPECT_FALSE(payments_data_manager().IsCardEligibleForBenefits(card));
}

// Tests that `IsCardEligibleForBenefits` returns `true` for travel category
// benefits sourced from `kCurinosCardBenefitSource`.
TEST_F(PaymentsDataManagerIsCardEligibleForBenefitsTest,
       CurinosBenefitSource_TravelCategoryBenefit) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillEnableTravelCategoryAndMerchantBenefitsFromCurinos);

  CreditCard card = test::GetMaskedServerCard();
  card.set_benefit_source(std::string(kCurinosCardBenefitSource));

  // Add a travel category benefit to the card.
  CreditCardCategoryBenefit category_benefit =
      test::GetActiveCreditCardCategoryBenefit();
  test_api(category_benefit)
      .SetLinkedCardInstrumentId(
          CreditCardBenefitBase::LinkedCardInstrumentId(card.instrument_id()));
  test_api(category_benefit)
      .SetBenefitCategory(CreditCardCategoryBenefit::BenefitCategory::kTravel);
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(category_benefit));

  EXPECT_TRUE(payments_data_manager().IsCardEligibleForBenefits(card));
}

// Tests that `IsCardEligibleForBenefits` returns `false` for travel category
// benefits sourced from `kCurinosCardBenefitSource` when the flag is disabled.
TEST_F(PaymentsDataManagerIsCardEligibleForBenefitsTest,
       CurinosBenefitSource_TravelCategoryBenefit_FlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillEnableTravelCategoryAndMerchantBenefitsFromCurinos);

  CreditCard card = test::GetMaskedServerCard();
  card.set_benefit_source(std::string(kCurinosCardBenefitSource));

  // Add a travel category benefit to the card.
  CreditCardCategoryBenefit category_benefit =
      test::GetActiveCreditCardCategoryBenefit();
  test_api(category_benefit)
      .SetLinkedCardInstrumentId(
          CreditCardBenefitBase::LinkedCardInstrumentId(card.instrument_id()));
  test_api(category_benefit)
      .SetBenefitCategory(CreditCardCategoryBenefit::BenefitCategory::kTravel);
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(category_benefit));

  EXPECT_FALSE(payments_data_manager().IsCardEligibleForBenefits(card));
}

// Tests that `IsCardEligibleForBenefits` returns `false` for non-travel
// category benefits sourced from `kCurinosCardBenefitSource`.
TEST_F(PaymentsDataManagerIsCardEligibleForBenefitsTest,
       CurinosBenefitSource_NonTravelCategoryBenefit) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillEnableTravelCategoryAndMerchantBenefitsFromCurinos);

  CreditCard card = test::GetMaskedServerCard();
  card.set_benefit_source(std::string(kCurinosCardBenefitSource));

  // Add a non-travel category benefit to the card.
  CreditCardCategoryBenefit category_benefit =
      test::GetActiveCreditCardCategoryBenefit();
  test_api(category_benefit)
      .SetLinkedCardInstrumentId(
          CreditCardBenefitBase::LinkedCardInstrumentId(card.instrument_id()));
  test_api(category_benefit)
      .SetBenefitCategory(
          CreditCardCategoryBenefit::BenefitCategory::kOfficeSupplies);
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(category_benefit));

  EXPECT_FALSE(payments_data_manager().IsCardEligibleForBenefits(card));
}

// Tests that `IsCardEligibleForBenefits` returns `true` for travel subcategory
// benefits sourced from `kCurinosCardBenefitSource`.
TEST_F(PaymentsDataManagerIsCardEligibleForBenefitsTest,
       CurinosBenefitSource_TravelSubcategoryBenefit) {
  base::test::ScopedFeatureList feature_list(
      features::kAutofillEnableTravelCategoryAndMerchantBenefitsFromCurinos);

  CreditCard card = test::GetMaskedServerCard();
  card.set_benefit_source(std::string(kCurinosCardBenefitSource));

  // Add travel subcategory benefit to the card.
  CreditCardCategoryBenefit category_benefit =
      test::GetActiveCreditCardCategoryBenefit();
  test_api(category_benefit)
      .SetLinkedCardInstrumentId(
          CreditCardBenefitBase::LinkedCardInstrumentId(card.instrument_id()));
  test_api(category_benefit)
      .SetBenefitCategory(CreditCardCategoryBenefit::BenefitCategory::kFlights);
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(category_benefit));

  EXPECT_TRUE(payments_data_manager().IsCardEligibleForBenefits(card));
}

// Tests that `IsCardEligibleForBenefits` returns `false` for travel subcategory
// benefits sourced from `kCurinosCardBenefitSource` when the flag is disabled.
TEST_F(PaymentsDataManagerIsCardEligibleForBenefitsTest,
       CurinosBenefitSource_TravelSubcategoryBenefit_FlagDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kAutofillEnableTravelCategoryAndMerchantBenefitsFromCurinos);

  CreditCard card = test::GetMaskedServerCard();
  card.set_benefit_source(std::string(kCurinosCardBenefitSource));

  // Add travel subcategory benefit to the card.
  CreditCardCategoryBenefit category_benefit =
      test::GetActiveCreditCardCategoryBenefit();
  test_api(category_benefit)
      .SetLinkedCardInstrumentId(
          CreditCardBenefitBase::LinkedCardInstrumentId(card.instrument_id()));
  test_api(category_benefit)
      .SetBenefitCategory(CreditCardCategoryBenefit::BenefitCategory::kFlights);
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(category_benefit));

  EXPECT_FALSE(payments_data_manager().IsCardEligibleForBenefits(card));
}

#endif  // !BUILDFLAG(IS_IOS)

// Params:
// 1. App Locale.
class PaymentsDataManagerShouldBlockBenefitsTest
    : public PaymentsDataManagerHelper,
      public testing::Test,
      public testing::WithParamInterface<base::i18n::LanguageTag> {
 public:
  PaymentsDataManagerShouldBlockBenefitsTest() {
    SetUpTest();
    ResetPaymentsDataManager(false, app_locale());
  }
  const base::i18n::LanguageTag& app_locale() { return GetParam(); }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      features::kAutofillEnableFlatRateCardBenefitsBlocklist};
};

// Tests that card benefits should be blocked if the app locale is not en-US or
// en-GB.
TEST_P(PaymentsDataManagerShouldBlockBenefitsTest, NonSupportedAppLocale) {
  EXPECT_NE(test_api(payments_data_manager())
                .ShouldBlockCardBenefitSuggestionLabels(),
            app_locale() == base::i18n::GetKnownLanguageTag("en-US") ||
                app_locale() == base::i18n::GetKnownLanguageTag("en-GB"));
}

// Tests that card flat rate benefits should be blocked when benefit suggestions
// are disabled for the given url.
TEST_P(PaymentsDataManagerShouldBlockBenefitsTest,
       BlockedUrlForFlatRateBenefit) {
  if (app_locale() != base::i18n::GetKnownLanguageTag("en-US") &&
      app_locale() != base::i18n::GetKnownLanguageTag("en-GB")) {
    GTEST_SKIP() << "This test should not run for unsupported app locales.";
  }

  const url::Origin origin =
      url::Origin::Create(GURL("https://example-blocked-url.com/"));
  ON_CALL(*static_cast<MockAutofillOptimizationGuideDecider*>(
              autofill_client()->GetAutofillOptimizationGuideDecider()),
          ShouldBlockFlatRateBenefitSuggestionLabelsForUrl)
      .WillByDefault(testing::Return(true));

  // Add flat rate benefits and linked card.
  CreditCardFlatRateBenefit flat_rate_benefit =
      test::GetActiveCreditCardFlatRateBenefit();
  CreditCard card = test::GetMaskedServerCard();
  test_api(flat_rate_benefit)
      .SetLinkedCardInstrumentId(
          CreditCardBenefitBase::LinkedCardInstrumentId(card.instrument_id()));
  test_api(payments_data_manager()).AddServerCreditCard(card);
  payments_data_manager().AddCreditCardBenefitForTest(
      std::move(flat_rate_benefit));

  EXPECT_FALSE(payments_data_manager()
                   .GetApplicableBenefitForCardAndOrigin(
                       test::GetMaskedServerCard(), origin,
                       autofill_client()->GetAutofillOptimizationGuideDecider())
                   .has_value());

  // Add other benefit.
  CreditCardMerchantBenefit merchant_benefit =
      test::GetActiveCreditCardMerchantBenefit();
  test_api(merchant_benefit)
      .SetLinkedCardInstrumentId(
          CreditCardBenefitBase::LinkedCardInstrumentId(card.instrument_id()));
  test_api(merchant_benefit).SetMerchantDomains({origin});
  payments_data_manager().AddCreditCardBenefitForTest(merchant_benefit);

  std::optional<CreditCardBenefit> benefit =
      payments_data_manager().GetApplicableBenefitForCardAndOrigin(
          card, origin,
          autofill_client()->GetAutofillOptimizationGuideDecider());
  ASSERT_TRUE(benefit.has_value());
  EXPECT_EQ(std::get<CreditCardMerchantBenefit>(benefit.value())
                .benefit_description(),
            merchant_benefit.benefit_description());
}

// Tests that card flat rate benefits should not be blocked if the given url is
// on the flat rate benefit blocklist, but the blocklist feature flag is
// disabled.
TEST_P(PaymentsDataManagerShouldBlockBenefitsTest,
       BlockedUrlForFlatRateBenefit_BlocklistDisabled) {
  if (app_locale() != base::i18n::GetKnownLanguageTag("en-US") &&
      app_locale() != base::i18n::GetKnownLanguageTag("en-GB")) {
    GTEST_SKIP() << "This test should not run for unsupported app locales.";
  }

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillEnableFlatRateCardBenefitsBlocklist);

  const url::Origin origin =
      url::Origin::Create(GURL("https://example-blocked-url.com/"));
  ON_CALL(*static_cast<MockAutofillOptimizationGuideDecider*>(
              autofill_client()->GetAutofillOptimizationGuideDecider()),
          ShouldBlockFlatRateBenefitSuggestionLabelsForUrl)
      .WillByDefault(testing::Return(true));

  // Add flat rate benefits and linked card.
  CreditCardFlatRateBenefit flat_rate_benefit =
      test::GetActiveCreditCardFlatRateBenefit();
  CreditCard card = test::GetMaskedServerCard();
  test_api(flat_rate_benefit)
      .SetLinkedCardInstrumentId(
          CreditCardBenefitBase::LinkedCardInstrumentId(card.instrument_id()));
  test_api(payments_data_manager()).AddServerCreditCard(card);
  payments_data_manager().AddCreditCardBenefitForTest(flat_rate_benefit);

  std::optional<CreditCardBenefit> benefit =
      payments_data_manager().GetApplicableBenefitForCardAndOrigin(
          card, origin,
          autofill_client()->GetAutofillOptimizationGuideDecider());
  ASSERT_TRUE(benefit.has_value());
  EXPECT_EQ(std::get<CreditCardFlatRateBenefit>(benefit.value())
                .benefit_description(),
            flat_rate_benefit.benefit_description());
}

// Tests that parent category travel benefit is returned when optimization guide
// suggests a travel subcategory (e.g. flights) but no direct subcategory
// benefit is available. Also verifies that direct subcategory benefits take
// precedence if both are available.
TEST_P(PaymentsDataManagerShouldBlockBenefitsTest,
       ApplicableBenefitDescriptionForTravelSubcategoryFallback) {
  if (app_locale() != base::i18n::GetKnownLanguageTag("en-US") &&
      app_locale() != base::i18n::GetKnownLanguageTag("en-GB")) {
    GTEST_SKIP() << "This test should not run for unsupported app locales.";
  }

  base::test::ScopedFeatureList scoped_feature_list(
      features::kAutofillEnableTravelCategoryAndMerchantBenefitsFromCurinos);

  const url::Origin origin =
      url::Origin::Create(GURL("https://example-travel.com/"));
  ON_CALL(*static_cast<MockAutofillOptimizationGuideDecider*>(
              autofill_client()->GetAutofillOptimizationGuideDecider()),
          AttemptToGetEligibleCreditCardBenefitCategory)
      .WillByDefault(testing::Return(
          CreditCardCategoryBenefit::BenefitCategory::kFlights));

  // Create a card and a generic travel category benefit.
  CreditCard card = test::GetMaskedServerCard();
  test_api(payments_data_manager()).AddServerCreditCard(card);

  CreditCardCategoryBenefit travel_benefit =
      test::GetActiveCreditCardCategoryBenefit();
  test_api(travel_benefit)
      .SetLinkedCardInstrumentId(
          CreditCardBenefitBase::LinkedCardInstrumentId(card.instrument_id()));
  test_api(travel_benefit)
      .SetBenefitCategory(CreditCardCategoryBenefit::BenefitCategory::kTravel);
  std::u16string travel_description = u"5% back on Travel";
  test_api(travel_benefit).SetBenefitDescription(travel_description);

  payments_data_manager().AddCreditCardBenefitForTest(travel_benefit);

  // Fallback path: returns broad travel benefit description when flight benefit
  // is missing.
  std::optional<CreditCardBenefit> benefit =
      payments_data_manager().GetApplicableBenefitForCardAndOrigin(
          card, origin,
          autofill_client()->GetAutofillOptimizationGuideDecider());
  ASSERT_TRUE(benefit.has_value());
  EXPECT_EQ(std::get<CreditCardCategoryBenefit>(benefit.value())
                .benefit_description(),
            travel_description);

  // Now add a specific flight benefit to the same card.
  CreditCardCategoryBenefit flight_benefit =
      test::GetActiveCreditCardCategoryBenefit();
  test_api(flight_benefit)
      .SetLinkedCardInstrumentId(
          CreditCardBenefitBase::LinkedCardInstrumentId(card.instrument_id()));
  test_api(flight_benefit)
      .SetBenefitCategory(CreditCardCategoryBenefit::BenefitCategory::kFlights);
  std::u16string flight_description = u"10% back on Flights";
  test_api(flight_benefit).SetBenefitDescription(flight_description);
  // Ensure unique benefit id to avoid overwriting or map collisions.
  test_api(flight_benefit)
      .SetBenefitId(CreditCardBenefitBase::BenefitId("flight_benefit_id"));

  payments_data_manager().AddCreditCardBenefitForTest(flight_benefit);

  // Direct path precedence: returns specific flight benefit description.
  benefit = payments_data_manager().GetApplicableBenefitForCardAndOrigin(
      card, origin, autofill_client()->GetAutofillOptimizationGuideDecider());
  ASSERT_TRUE(benefit.has_value());
  EXPECT_EQ(std::get<CreditCardCategoryBenefit>(benefit.value())
                .benefit_description(),
            flight_description);
}

// Tests that no category benefit is returned when optimization guide
// suggests a travel subcategory (e.g. flights) but no direct subcategory
// benefit is available when the Curinos category and merchant benefit flag is
// disabled.
TEST_P(
    PaymentsDataManagerShouldBlockBenefitsTest,
    ApplicableBenefitDescriptionForTravelSubcategoryFallback_CurinosCategoryBenefitDisabled) {
  if (app_locale() != base::i18n::GetKnownLanguageTag("en-US") &&
      app_locale() != base::i18n::GetKnownLanguageTag("en-GB")) {
    GTEST_SKIP() << "This test should not run for unsupported app locales.";
  }

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillEnableTravelCategoryAndMerchantBenefitsFromCurinos);

  const url::Origin origin =
      url::Origin::Create(GURL("https://example-travel.com/"));
  ON_CALL(*static_cast<MockAutofillOptimizationGuideDecider*>(
              autofill_client()->GetAutofillOptimizationGuideDecider()),
          AttemptToGetEligibleCreditCardBenefitCategory)
      .WillByDefault(testing::Return(
          CreditCardCategoryBenefit::BenefitCategory::kFlights));

  // Create a card and a generic travel category benefit.
  CreditCard card = test::GetMaskedServerCard();
  test_api(payments_data_manager()).AddServerCreditCard(card);

  CreditCardCategoryBenefit travel_benefit =
      test::GetActiveCreditCardCategoryBenefit();
  test_api(travel_benefit)
      .SetLinkedCardInstrumentId(
          CreditCardBenefitBase::LinkedCardInstrumentId(card.instrument_id()));
  test_api(travel_benefit)
      .SetBenefitCategory(CreditCardCategoryBenefit::BenefitCategory::kTravel);
  std::u16string travel_description = u"5% back on Travel";
  test_api(travel_benefit).SetBenefitDescription(travel_description);

  payments_data_manager().AddCreditCardBenefitForTest(travel_benefit);

  // Fallback path: returns std::nullopt when flight benefit is missing and
  // Curinos travel benefits are disabled.
  std::optional<CreditCardBenefit> benefit =
      payments_data_manager().GetApplicableBenefitForCardAndOrigin(
          card, origin,
          autofill_client()->GetAutofillOptimizationGuideDecider());
  EXPECT_FALSE(benefit.has_value());
}

INSTANTIATE_TEST_SUITE_P(
    ,
    PaymentsDataManagerShouldBlockBenefitsTest,
    testing::Values(base::i18n::GetKnownLanguageTag("en-US"),
                    base::i18n::GetKnownLanguageTag("en-GB"),
                    base::i18n::GetKnownLanguageTag("en-CA"),
                    base::i18n::GetKnownLanguageTag("en-AU"),
                    base::i18n::GetKnownLanguageTag("fr-CA"),
                    base::i18n::GetKnownLanguageTag("de-DE")));

// Ensure that verified credit cards can be saved via
// OnAcceptedLocalCreditCardSave.
TEST_F(PaymentsDataManagerTest, OnAcceptedLocalCreditCardSaveWithVerifiedData) {
  // Start with a verified credit card.
  CreditCard credit_card(base::Uuid::GenerateRandomV4().AsLowercaseString());
  credit_card.set_is_user_confirmed(true);
  test::SetCreditCardInfo(&credit_card, "Biggie Smalls",
                          "4111 1111 1111 1111" /* Visa */, "01", "2999", "");
  EXPECT_TRUE(credit_card.is_user_confirmed());

  // Add the credit card to the database.
  payments_data_manager().AddCreditCard(credit_card);

  // Make sure everything is set up correctly.
  WaitForOnPaymentsDataChanged();
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 1U);

  CreditCard new_verified_card = credit_card;
  new_verified_card.set_guid(
      base::Uuid::GenerateRandomV4().AsLowercaseString());
  new_verified_card.SetRawInfo(CREDIT_CARD_NAME_FULL, u"B. Small");
  EXPECT_TRUE(new_verified_card.is_user_confirmed());

  payments_data_manager().OnAcceptedLocalCreditCardSave(new_verified_card);

  WaitForOnPaymentsDataChanged();

  // Expect that the saved credit card is updated.
  const std::vector<const CreditCard*>& results =
      payments_data_manager().GetCreditCards();
  ASSERT_EQ(results.size(), 1U);
  EXPECT_EQ(results[0]->GetRawInfo(CREDIT_CARD_NAME_FULL), u"B. Small");
}

#if !BUILDFLAG(IS_IOS)
// Ensure that new IBANs can be updated and saved via
// `OnAcceptedLocalIbanSave()`.
TEST_F(PaymentsDataManagerTest, OnAcceptedLocalIbanSave) {
  // Start with a new IBAN.
  Iban iban0;
  iban0.set_value(std::u16string(test::kIbanValue16));
  // Add the IBAN to the database.
  std::string guid = payments_data_manager().OnAcceptedLocalIbanSave(iban0);
  iban0.set_identifier(Iban::Guid(guid));
  iban0.set_record_type(Iban::kLocalIban);

  // Make sure everything is set up correctly.
  WaitForOnPaymentsDataChanged();
  EXPECT_EQ(payments_data_manager().GetLocalIbans().size(), 1U);

  // Creates a new IBAN and call `OnAcceptedLocalIbanSave()` and verify that
  // the new IBAN is saved.
  Iban iban1;
  iban1.set_value(base::UTF8ToUTF16(std::string(test::kIbanValue_1)));
  guid = payments_data_manager().OnAcceptedLocalIbanSave(iban1);
  WaitForOnPaymentsDataChanged();
  iban1.set_identifier(Iban::Guid(guid));
  iban1.set_record_type(Iban::kLocalIban);

  // Expect that the new IBAN is added.
  ASSERT_EQ(payments_data_manager().GetLocalIbans().size(), 2U);

  std::vector<const Iban*> ibans;
  ibans.push_back(&iban0);
  ibans.push_back(&iban1);
  // Verify that we've loaded the IBAN from the web database.
  ExpectSameElements(ibans, payments_data_manager().GetLocalIbans());

  // Creates a new `iban2` which has the same value as `iban0` but with
  // different nickname and call `OnAcceptedLocalIbanSave()`.
  Iban iban2 = iban0;
  iban2.set_nickname(u"Nickname 2");
  payments_data_manager().OnAcceptedLocalIbanSave(iban2);
  WaitForOnPaymentsDataChanged();
  // Updates the nickname for `iban1` and call `OnAcceptedLocalIbanSave()`.
  iban1.set_nickname(u"Nickname 1 updated");
  payments_data_manager().OnAcceptedLocalIbanSave(iban1);
  WaitForOnPaymentsDataChanged();

  ibans.clear();
  ibans.push_back(&iban1);
  ibans.push_back(&iban2);
  // Expect that the existing IBANs are updated.
  ASSERT_EQ(payments_data_manager().GetLocalIbans().size(), 2U);

  // Verify that we've loaded the IBANs from the web database.
  ExpectSameElements(ibans, payments_data_manager().GetLocalIbans());

  // Call `OnAcceptedLocalIbanSave()` with the same iban1, verify that nothing
  // changes.
  payments_data_manager().OnAcceptedLocalIbanSave(iban1);
  ExpectSameElements(ibans, payments_data_manager().GetLocalIbans());

  // Reset the PaymentsDataManager. This tests that the IBANs are persisted
  // in the local web database even if the browser is re-loaded, ensuring that
  // the user can load the IBANs from the local web database on browser startup.
  ResetPaymentsDataManager();
  ExpectSameElements(ibans, payments_data_manager().GetLocalIbans());
}
#endif  // !BUILDFLAG(IS_IOS)

TEST_F(PaymentsDataManagerTest, IsKnownCard_MatchesMaskedServerCard) {
  // Add a masked server card.
  std::vector<CreditCard> server_cards;
  server_cards.emplace_back(CreditCard::RecordType::kMaskedServerCard, "b459");
  test::SetCreditCardInfo(&server_cards.back(), "Emmet Dalton",
                          "2110" /* last 4 digits */, "12", "2999", "1");
  server_cards.back().SetNetworkForMaskedCard(kVisaCard);

  SetServerCards(server_cards);

  // Make sure everything is set up correctly.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 1U);

  CreditCard card_to_compare;
  card_to_compare.SetNumber(u"4234 5678 9012 2110" /* Visa */);
  ASSERT_TRUE(payments_data_manager().IsKnownCard(card_to_compare));
}

TEST_F(PaymentsDataManagerTest, IsKnownCard_MatchesLocalCard) {
  // Add a local card.
  CreditCard credit_card0("287151C8-6AB1-487C-9095-28E80BE5DA15");
  test::SetCreditCardInfo(&credit_card0, "Clyde Barrow",
                          "4234 5678 9012 2110" /* Visa */, "04", "2999", "1");
  payments_data_manager().AddCreditCard(credit_card0);

  // Make sure everything is set up correctly.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 1U);

  CreditCard card_to_compare;
  card_to_compare.SetNumber(u"4234567890122110" /* Visa */);
  ASSERT_TRUE(payments_data_manager().IsKnownCard(card_to_compare));
}

TEST_F(PaymentsDataManagerTest, IsKnownCard_TypeDoesNotMatch) {
  // Add a local card.
  CreditCard credit_card0("287151C8-6AB1-487C-9095-28E80BE5DA15");
  test::SetCreditCardInfo(&credit_card0, "Clyde Barrow",
                          "4234 5678 9012 2110" /* Visa */, "04", "2999", "1");
  payments_data_manager().AddCreditCard(credit_card0);

  // Make sure everything is set up correctly.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 1U);

  CreditCard card_to_compare;
  card_to_compare.SetNumber(u"5105 1051 0510 2110" /* American Express */);
  ASSERT_FALSE(payments_data_manager().IsKnownCard(card_to_compare));
}

TEST_F(PaymentsDataManagerTest, IsKnownCard_LastFourDoesNotMatch) {
  // Add a local card.
  CreditCard credit_card0("287151C8-6AB1-487C-9095-28E80BE5DA15");
  test::SetCreditCardInfo(&credit_card0, "Clyde Barrow",
                          "4234 5678 9012 2110" /* Visa */, "04", "2999", "1");
  payments_data_manager().AddCreditCard(credit_card0);

  // Make sure everything is set up correctly.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 1U);

  CreditCard card_to_compare;
  card_to_compare.SetNumber(u"4234 5678 9012 0000" /* Visa */);
  ASSERT_FALSE(payments_data_manager().IsKnownCard(card_to_compare));
}

TEST_F(PaymentsDataManagerTest, IsServerCard_DuplicateOfMaskedServerCard) {
  // Add a masked server card.
  std::vector<CreditCard> server_cards;
  server_cards.emplace_back(CreditCard::RecordType::kMaskedServerCard, "b459");
  test::SetCreditCardInfo(&server_cards.back(), "Emmet Dalton",
                          "2110" /* last 4 digits */, "12", "2999", "1");
  server_cards.back().SetNetworkForMaskedCard(kVisaCard);

  SetServerCards(server_cards);

  // Add a dupe local card of the masked server card.
  CreditCard local_card("287151C8-6AB1-487C-9095-28E80BE5DA15");
  test::SetCreditCardInfo(&local_card, "Emmet Dalton",
                          "4234 5678 9012 2110" /* Visa */, "12", "2999", "1");
  payments_data_manager().AddCreditCard(local_card);

  // Make sure everything is set up correctly.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 2U);

  CreditCard card_to_compare;
  card_to_compare.SetNumber(u"4234 5678 9012 2110" /* Visa */);
  ASSERT_TRUE(payments_data_manager().IsServerCard(&card_to_compare));
  ASSERT_TRUE(payments_data_manager().IsServerCard(&local_card));
}

TEST_F(PaymentsDataManagerTest, IsServerCard_AlreadyServerCard) {
  std::vector<CreditCard> server_cards;
  // Create a masked server card.
  CreditCard masked_card(CreditCard::RecordType::kMaskedServerCard, "a123");
  test::SetCreditCardInfo(&masked_card, "Homer Simpson", "2110" /* Visa */,
                          "01", "2999", "1");
  masked_card.SetNetworkForMaskedCard(kVisaCard);
  server_cards.push_back(masked_card);

  SetServerCards(server_cards);

  // Make sure everything is set up correctly.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 1U);

  ASSERT_TRUE(payments_data_manager().IsServerCard(&masked_card));
}

TEST_F(PaymentsDataManagerTest, IsServerCard_UniqueLocalCard) {
  // Add a unique local card.
  CreditCard local_card("1141084B-72D7-4B73-90CF-3D6AC154673B");
  test::SetCreditCardInfo(&local_card, "Homer Simpson",
                          "4234567890123456" /* Visa */, "01", "2999", "1");
  payments_data_manager().AddCreditCard(local_card);

  // Make sure everything is set up correctly.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 1U);

  ASSERT_FALSE(payments_data_manager().IsServerCard(&local_card));
}

TEST_F(PaymentsDataManagerSyncTransportModeTest,
       ShouldSuggestServerPaymentMethods) {
  // Set up a new, non-sync-consented account in transport mode.
  ASSERT_TRUE(identity_test_env_.identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));
  ASSERT_FALSE(sync_service_.HasSyncConsent());
  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false,
      /*types=*/{syncer::UserSelectableType::kAutofill,
                 syncer::UserSelectableType::kPayments});

  // Server payment methods should be suggested.
  EXPECT_TRUE(
      test_api(payments_data_manager()).ShouldSuggestServerPaymentMethods());
}

TEST_F(PaymentsDataManagerSyncTransportModeTest,
       GetPaymentsSigninStateForMetrics) {
  // Make sure a non-sync-consented account is available for the first tests.
  ASSERT_TRUE(identity_test_env_.identity_manager()->HasPrimaryAccount(
      signin::ConsentLevel::kSignin));
  ASSERT_FALSE(sync_service_.HasSyncConsent());
  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false,
      /*types=*/{syncer::UserSelectableType::kAutofill,
                 syncer::UserSelectableType::kPayments});

  EXPECT_EQ(AutofillMetrics::PaymentsSigninState::
                kSignedInAndWalletSyncTransportEnabled,
            payments_data_manager().GetPaymentsSigninStateForMetrics());

  // Check that the sync state is |SignedIn| if the sync service does not have
  // wallet data active.
  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false,
      /*types=*/syncer::UserSelectableTypeSet(
          {syncer::UserSelectableType::kAutofill}));
  EXPECT_EQ(payments_data_manager().GetPaymentsSigninStateForMetrics(),
            AutofillMetrics::PaymentsSigninState::kSignedIn);

  // Nothing should change if |kAutofill| is also removed.
  sync_service_.GetUserSettings()->SetSelectedTypes(
      /*sync_everything=*/false,
      /*types=*/syncer::UserSelectableTypeSet());
  EXPECT_EQ(payments_data_manager().GetPaymentsSigninStateForMetrics(),
            AutofillMetrics::PaymentsSigninState::kSignedIn);

// ClearPrimaryAccount is not supported on CrOS.
#if !BUILDFLAG(IS_CHROMEOS)
  // Check that the sync state is |SignedOut| when the account info is empty.
  {
    identity_test_env_.ClearPrimaryAccount();
    sync_service_.SetSignedOut();
    EXPECT_EQ(payments_data_manager().GetPaymentsSigninStateForMetrics(),
              AutofillMetrics::PaymentsSigninState::kSignedOut);
  }
#endif

  // Simulate that the user has enabled the sync feature.
#if BUILDFLAG(IS_CHROMEOS)
  // MakePrimaryAccountAvailable is not supported on CrOS.
  sync_service_.SetSignedIn(signin::ConsentLevel::kSync);
#else
  AccountInfo account_info = identity_test_env_.MakePrimaryAccountAvailable(
      "syncuser@example.com", signin::ConsentLevel::kSync);
  sync_service_.SetSignedIn(signin::ConsentLevel::kSync,
                            account_info.GetCoreAccountInfo());
#endif

  // Check that the sync state is |SignedInAndSyncFeature| if the sync feature
  // is enabled.
  EXPECT_EQ(
      payments_data_manager().GetPaymentsSigninStateForMetrics(),
      AutofillMetrics::PaymentsSigninState::kSignedInAndSyncFeatureEnabled);
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(PaymentsDataManagerTest,
       AutofillPaymentMethodsMandatoryReauthAlwaysEnabledOnAutomotive) {
  if (!base::android::device_info::is_automotive()) {
    GTEST_SKIP() << "This test should only run on automotive.";
  }

  EXPECT_TRUE(payments_data_manager().IsPaymentMethodsMandatoryReauthEnabled());

  EXPECT_CHECK_DEATH_WITH(
      {
        payments_data_manager().SetPaymentMethodsMandatoryReauthEnabled(false);
      },
      "This feature should not be able to be turned off on automotive "
      "devices.");

  EXPECT_TRUE(payments_data_manager().IsPaymentMethodsMandatoryReauthEnabled());
}
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
// Test that setting the `kAutofillEnablePaymentsMandatoryReauth` pref works
// correctly.
TEST_F(PaymentsDataManagerTest, AutofillPaymentMethodsMandatoryReauthEnabled) {
#if BUILDFLAG(IS_ANDROID)
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP() << "This test should not run on automotive.";
  }
#endif  // BUILDFLAG(IS_ANDROID)

  EXPECT_FALSE(
      payments_data_manager().IsPaymentMethodsMandatoryReauthEnabled());
  payments_data_manager().SetPaymentMethodsMandatoryReauthEnabled(true);
  EXPECT_TRUE(payments_data_manager().IsPaymentMethodsMandatoryReauthEnabled());
  payments_data_manager().SetPaymentMethodsMandatoryReauthEnabled(false);
  EXPECT_FALSE(
      payments_data_manager().IsPaymentMethodsMandatoryReauthEnabled());
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) || \
    BUILDFLAG(IS_CHROMEOS)
// Test that
// `PaymentsDataManager::ShouldShowPaymentMethodsMandatoryReauthPromo()`
// only returns that we should show the promo when we are below the max counter
// limit for showing the promo.
TEST_F(
    PaymentsDataManagerTest,
    ShouldShowPaymentMethodsMandatoryReauthPromo_MaxValueForPromoShownCounterReached) {
#if BUILDFLAG(IS_ANDROID)
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP() << "This test should not run on automotive.";
  }
#endif  // BUILDFLAG(IS_ANDROID)

  base::HistogramTester histogram_tester;
  for (int i = 0; i < prefs::kMaxValueForMandatoryReauthPromoShownCounter;
       ++i) {
    // This also verifies that ShouldShowPaymentMethodsMandatoryReauthPromo()
    // works as expected when below the max cap.
    EXPECT_TRUE(
        payments_data_manager().ShouldShowPaymentMethodsMandatoryReauthPromo());
    payments_data_manager()
        .IncrementPaymentMethodsMandatoryReauthPromoShownCounter();
  }

  EXPECT_FALSE(
      payments_data_manager().ShouldShowPaymentMethodsMandatoryReauthPromo());
  histogram_tester.ExpectUniqueSample(
      "Autofill.PaymentMethods.MandatoryReauth.CheckoutFlow."
      "ReauthOfferOptInDecision2",
      autofill_metrics::MandatoryReauthOfferOptInDecision::
          kBlockedByStrikeDatabase,
      1);
}

// Test that
// `PaymentsDataManager::ShouldShowPaymentMethodsMandatoryReauthPromo()`
// returns that we should not show the promo if the user already opted in.
TEST_F(PaymentsDataManagerTest,
       ShouldShowPaymentMethodsMandatoryReauthPromo_UserOptedInAlready) {
#if BUILDFLAG(IS_ANDROID)
  // Opt-in prompts are not shown on automotive as mandatory reauth is always
  // enabled.
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP() << "This test should not run on automotive.";
  }
#endif  // BUILDFLAG(IS_ANDROID)

  base::HistogramTester histogram_tester;

  // Simulate user is already opted in.
  payments_data_manager().SetPaymentMethodsMandatoryReauthEnabled(true);

  EXPECT_FALSE(
      payments_data_manager().ShouldShowPaymentMethodsMandatoryReauthPromo());
  histogram_tester.ExpectUniqueSample(
      "Autofill.PaymentMethods.MandatoryReauth.CheckoutFlow."
      "ReauthOfferOptInDecision2",
      autofill_metrics::MandatoryReauthOfferOptInDecision::kAlreadyOptedIn, 1);
}

// Test that
// `PaymentsDataManager::ShouldShowPaymentMethodsMandatoryReauthPromo()`
// returns that we should not show the promo if the user has already opted out.
TEST_F(PaymentsDataManagerTest,
       ShouldShowPaymentMethodsMandatoryReauthPromo_UserOptedOut) {
#if BUILDFLAG(IS_ANDROID)
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP() << "This test should not run on automotive.";
  }
#endif  // BUILDFLAG(IS_ANDROID)

  base::HistogramTester histogram_tester;
  // Simulate user is already opted out.
  payments_data_manager().SetPaymentMethodsMandatoryReauthEnabled(false);

  EXPECT_FALSE(
      payments_data_manager().ShouldShowPaymentMethodsMandatoryReauthPromo());
  histogram_tester.ExpectUniqueSample(
      "Autofill.PaymentMethods.MandatoryReauth.CheckoutFlow."
      "ReauthOfferOptInDecision2",
      autofill_metrics::MandatoryReauthOfferOptInDecision::kAlreadyOptedOut, 1);
}
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) ||
        // BUILDFLAG(IS_CHROMEOS)

TEST_F(PaymentsDataManagerTest, SaveCardLocallyIfNewWithNewCard) {
  CreditCard credit_card(base::Uuid::GenerateRandomV4().AsLowercaseString());
  credit_card.set_is_user_confirmed(true);
  test::SetCreditCardInfo(&credit_card, "Sunraku Emul",
                          "4111 1111 1111 1111" /* Visa */, "01", "2999", "");

  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 0U);

  // Add the credit card to the database.
  bool is_saved = payments_data_manager().SaveCardLocallyIfNew(credit_card);
  WaitForOnPaymentsDataChanged();

  // Expect that the credit card was saved.
  EXPECT_TRUE(is_saved);
  std::vector<CreditCard> saved_credit_cards;
  for (auto* result : payments_data_manager().GetCreditCards()) {
    saved_credit_cards.push_back(*result);
  }

  EXPECT_THAT(saved_credit_cards, ElementsAre(credit_card));
}

TEST_F(PaymentsDataManagerTest, SaveCardLocallyIfNewWithExistingCard) {
  const char* credit_card_number = "4111 1111 1111 1111" /* Visa */;
  CreditCard credit_card(base::Uuid::GenerateRandomV4().AsLowercaseString());
  credit_card.set_is_user_confirmed(true);
  test::SetCreditCardInfo(&credit_card, "Sunraku Emul", credit_card_number,
                          "01", "2999", "");

  // Add the credit card to the database.
  payments_data_manager().AddCreditCard(credit_card);
  WaitForOnPaymentsDataChanged();
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 1U);

  // Create a new credit card with the same card number but different detailed
  // information.
  CreditCard similar_credit_card(
      base::Uuid::GenerateRandomV4().AsLowercaseString());
  similar_credit_card.set_is_user_confirmed(true);
  test::SetCreditCardInfo(&similar_credit_card, "Sunraku Emul",
                          credit_card_number, "02", "3999",
                          "Different billing address");
  // Try to add the similar credit card to the database.
  bool is_saved =
      payments_data_manager().SaveCardLocallyIfNew(similar_credit_card);

  // Expect that the saved credit card was not updated.
  EXPECT_FALSE(is_saved);
  std::vector<CreditCard> saved_credit_cards;
  for (auto* result : payments_data_manager().GetCreditCards()) {
    saved_credit_cards.push_back(*result);
  }

  EXPECT_THAT(saved_credit_cards, ElementsAre(credit_card));
}

TEST_F(PaymentsDataManagerTest, SaveCardLocallyIfNewWithDisallowedCvcStripped) {
  CreditCard credit_card(base::Uuid::GenerateRandomV4().AsLowercaseString());
  credit_card.set_is_user_confirmed(true);
  test::SetCreditCardInfo(&credit_card, "Sunraku Emul",
                          /*card_number=*/"4111 1111 1111 1111" /* Visa */,
                          /*expiration_month=*/"01", /*expiration_year=*/"2999",
                          /*billing_address_id=*/"", /*cvc=*/u"123");
  prefs::SetPaymentCvcStorage(prefs_.get(), false);
  ResetPaymentsDataManager();

  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 0U);

  // Add the credit card to the database.
  bool is_saved = payments_data_manager().SaveCardLocallyIfNew(credit_card);
  WaitForOnPaymentsDataChanged();

  // Expect that the credit card was saved.
  EXPECT_TRUE(is_saved);
  ASSERT_EQ(payments_data_manager().GetCreditCards().size(), 1U);
  EXPECT_TRUE(payments_data_manager().GetCreditCards()[0]->cvc().empty());
}

TEST_F(PaymentsDataManagerTest, GetAccountInfoForPaymentsServer) {
  // Make the IdentityManager return a non-empty AccountInfo when
  // GetPrimaryAccountInfo() is called.
  std::string sync_account_email =
      identity_test_env_.identity_manager()
          ->GetPrimaryAccountInfo(signin::ConsentLevel::kSync)
          .email;
  ASSERT_FALSE(sync_account_email.empty());

  // Make the sync service returns consistent AccountInfo when GetAccountInfo()
  // is called.
  ASSERT_EQ(sync_service_.GetAccountInfo().email, sync_account_email);

  // The Active Sync AccountInfo should be returned.
  EXPECT_EQ(sync_account_email,
            payments_data_manager().GetAccountInfoForPaymentsServer().email);
}

TEST_F(PaymentsDataManagerTest, OnAccountsCookieDeletedByUserAction) {
  // Set up some sync transport opt-ins in the prefs.
  SetUserOptedInWalletSyncTransport(
      prefs_.get(), CoreAccountId::FromGaiaId(GaiaId("account1")), true);
  EXPECT_FALSE(prefs_->GetDict(prefs::kAutofillSyncTransportOptIn).empty());

  // Simulate that the cookies get cleared by the user.
  payments_data_manager().OnAccountsCookieDeletedByUserAction();

  // Make sure the pref is now empty.
  EXPECT_TRUE(prefs_->GetDict(prefs::kAutofillSyncTransportOptIn).empty());
}

TEST_F(PaymentsDataManagerTest, RecordLocalCardAdded) {
  base::HistogramTester histogram_tester;
  // Add a local card.
  CreditCard credit_card0("287151C8-6AB1-487C-9095-28E80BE5DA15");
  test::SetCreditCardInfo(&credit_card0, "Clyde Barrow",
                          "4234 5678 9012 2110" /* Visa */, "04", "2999", "1");
  payments_data_manager().AddCreditCard(credit_card0);

  // Make sure everything is set up correctly.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();
  EXPECT_EQ(payments_data_manager().GetCreditCards().size(), 1U);

  histogram_tester.ExpectUniqueSample(
      "Autofill.PaymentsDataManager.LocalCardAdded", true, 1);
}

#if BUILDFLAG(IS_ANDROID)
// Tests that unlinked eWallet creation options are successfully loaded from the
// WebDatabase and cached in the PaymentsDataManager when Refresh() is called.
TEST_P(PaymentsDataManagerServerTest,
       GetEwalletCreationOptions_EwalletCreationOptionsCacheUpdated) {
  base::test::ScopedFeatureList scoped_feature_list(
      ::payments::facilitated::kEnableEwalletNewAccountLinking);

  // Create an eWallet payment creation option.
  sync_pb::PaymentInstrumentCreationOption creation_option;
  creation_option.set_id("1234");

  sync_pb::EwalletCreationOption* ewallet_option =
      creation_option.mutable_ewallet_creation_option();
  ewallet_option->set_issuer_id("shopeepay");
  ewallet_option->set_issuer_display_name("ShopeePay");
  ewallet_option->add_supported_payment_link_uris("shopeepay://.*");

  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {creation_option}));

  EXPECT_THAT(payments_data_manager().GetEwalletCreationOptions(),
              testing::IsEmpty());

  // We need to call `Refresh()` to ensure that the eWallet creation options
  // are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_THAT(payments_data_manager().GetEwalletCreationOptions(),
              testing::UnorderedElementsAre(Ewallet(
                  /*instrument_id=*/0, /*nickname=*/u"",
                  /*display_icon_url=*/GURL(), /*ewallet_name=*/u"shopeepay",
                  /*account_display_name=*/u"ShopeePay",
                  /*supported_payment_link_uris=*/{u"shopeepay://.*"},
                  /*is_fido_enrolled=*/false)));
}

// Tests that no unlinked eWallet creation options are cached in the
// PaymentsDataManager if the eWallet sync/caching feature is disabled.
TEST_P(PaymentsDataManagerServerTest,
       GetEwalletCreationOptions_FlagDisabled_EwalletCreationOptionsNotCached) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      ::payments::facilitated::kEnableEwalletNewAccountLinking);

  sync_pb::PaymentInstrumentCreationOption creation_option;
  creation_option.set_id("1234");
  creation_option.mutable_ewallet_creation_option()->set_issuer_display_name(
      "ShopeePay");

  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {creation_option}));

  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_THAT(payments_data_manager().GetEwalletCreationOptions(),
              testing::IsEmpty());
}

// Tests that calling ClearAllServerDataForTesting() clears all cached unlinked
// eWallet creation options.
TEST_P(PaymentsDataManagerServerTest,
       ClearAllServerData_ClearsEwalletCreationOptions) {
  base::test::ScopedFeatureList scoped_feature_list(
      ::payments::facilitated::kEnableEwalletNewAccountLinking);

  sync_pb::PaymentInstrumentCreationOption creation_option;
  creation_option.set_id("1234");
  creation_option.mutable_ewallet_creation_option()->set_issuer_display_name(
      "ShopeePay");

  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {creation_option}));

  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  ASSERT_THAT(payments_data_manager().GetEwalletCreationOptions(),
              testing::Not(testing::IsEmpty()));

  payments_data_manager().ClearAllServerDataForTesting();

  EXPECT_THAT(payments_data_manager().GetEwalletCreationOptions(),
              testing::IsEmpty());
}

// This test ensures that if the server accidentally returns duplicate unlinked
// eWallet issuers it is handled gracefully in Chrome.
TEST_P(PaymentsDataManagerServerTest,
       GetEwalletCreationOptions_DuplicateIssuers) {
  base::test::ScopedFeatureList scoped_feature_list(
      ::payments::facilitated::kEnableEwalletNewAccountLinking);

  // Create an eWallet payment creation option.
  sync_pb::PaymentInstrumentCreationOption creation_option;
  creation_option.set_id("1234");

  sync_pb::EwalletCreationOption* ewallet_option =
      creation_option.mutable_ewallet_creation_option();
  ewallet_option->set_issuer_id("shopeepay");
  ewallet_option->set_issuer_display_name("ShopeePay");
  ewallet_option->add_supported_payment_link_uris("shopeepay://.*");

  sync_pb::PaymentInstrumentCreationOption creation_option_2 = creation_option;
  creation_option_2.set_id("5678");

  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {creation_option, creation_option_2}));

  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_THAT(payments_data_manager().GetEwalletCreationOptions(),
              testing::UnorderedElementsAre(Ewallet(
                  /*instrument_id=*/0, /*nickname=*/u"",
                  /*display_icon_url=*/GURL(), /*ewallet_name=*/u"shopeepay",
                  /*account_display_name=*/u"ShopeePay",
                  /*supported_payment_link_uris=*/{u"shopeepay://.*"},
                  /*is_fido_enrolled=*/false)));
}

// Tests that eWallet creation options are not returned if the
// overall payment methods preference is disabled.
TEST_P(PaymentsDataManagerServerTest,
       GetEwalletCreationOptions_PaymentMethodsDisabled) {
  base::test::ScopedFeatureList scoped_feature_list(
      ::payments::facilitated::kEnableEwalletNewAccountLinking);

  sync_pb::PaymentInstrumentCreationOption creation_option;
  creation_option.set_id("1234");
  creation_option.mutable_ewallet_creation_option()->set_issuer_display_name(
      "ShopeePay");

  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {creation_option}));

  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  ASSERT_THAT(payments_data_manager().GetEwalletCreationOptions(),
              testing::Not(testing::IsEmpty()));

  // Disable overall payment methods pref.
  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);

  EXPECT_THAT(payments_data_manager().GetEwalletCreationOptions(),
              testing::IsEmpty());
}
#endif  // BUILDFLAG(IS_ANDROID)
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
TEST_P(
    PaymentsDataManagerServerTest,
    GetUnlinkedBnplIssuersWhenBnplSyncFeatureDisabled_UnlinkedBnplIssuersNotCached) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillEnableBuyNowPayLaterSyncing);

  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {test::CreatePaymentInstrumentCreationOptionWithBnplIssuer("1234")}));

  // Since the PaymentsDataManager was initialized before adding the unlinked
  // BNPL issuer payment instrument creation options to the WebDatabase, we
  // expect GetUnlinkedBnplIssuers to return an empty list.
  EXPECT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 0u);

  // Refresh the PaymentsDataManager. Under normal circumstances with the
  // feature enabled, this step would load the unlinked BNPL issuer payment
  // instrument creation options from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Verify that no unlinked BNPL issuers are loaded into PaymentsDataManager
  // because the feature is disabled.
  EXPECT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 0u);
}

TEST_P(PaymentsDataManagerServerTest,
       GetUnlinkedBnplIssuers_UnlinkedBnplIssuersCacheUpdated) {
  // Create a BNPL payment creation option.
  sync_pb::PaymentInstrumentCreationOption creation_option;
  creation_option.set_id("1234");

  sync_pb::BnplCreationOption* bnpl_option =
      creation_option.mutable_buy_now_pay_later_option();
  bnpl_option->set_issuer_id(kBnplAffirmIssuerId);

  sync_pb::EligiblePriceRange eligible_price_range;
  eligible_price_range.set_currency("USD");
  eligible_price_range.set_min_price_in_micros(50);
  eligible_price_range.set_max_price_in_micros(200);
  *bnpl_option->add_eligible_price_range() = eligible_price_range;

  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {creation_option}));

  // Since the PaymentsDataManager was initialized before adding the unlinked
  // BNPL issuer payment instrument creation options to the WebDatabase, we
  // expect GetUnlinkedBnplIssuers to return an empty list.
  EXPECT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 0u);

  // We need to call `Refresh()` to ensure that the BNPL issuer payment
  // instrument creation options are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Must match the BnplCreationOption in the payment instrument creation
  // option.
  std::vector<BnplIssuer> want_bnpl_issuers = {BnplIssuer(
      /*instrument_id=*/std::nullopt, BnplIssuer::IssuerId::kBnplAffirm,
      {BnplIssuer::EligiblePriceRange(/*currency= */ "USD",
                                      /*price_lower_bound=*/50,
                                      /*price_upper_bound=*/200)})};

  EXPECT_THAT(payments_data_manager().GetUnlinkedBnplIssuers(),
              UnorderedElementsAreArray(want_bnpl_issuers));
}

// This test ensures that if the server accidentally returns duplicate unlinked
// BNPL issuers it is handled gracefully in Chrome.
TEST_P(PaymentsDataManagerServerTest, GetUnlinkedBnplIssuers_DuplicateIssuers) {
  // Create a BNPL payment creation option.
  sync_pb::PaymentInstrumentCreationOption creation_option;
  creation_option.set_id("1234");

  sync_pb::BnplCreationOption* bnpl_option =
      creation_option.mutable_buy_now_pay_later_option();
  bnpl_option->set_issuer_id(kBnplAffirmIssuerId);

  sync_pb::EligiblePriceRange eligible_price_range;
  eligible_price_range.set_currency("USD");
  eligible_price_range.set_min_price_in_micros(50);
  eligible_price_range.set_max_price_in_micros(200);
  *bnpl_option->add_eligible_price_range() = eligible_price_range;

  sync_pb::PaymentInstrumentCreationOption creation_option_2 = creation_option;
  creation_option_2.set_id("5678");

  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {creation_option, creation_option_2}));

  // Since the PaymentsDataManager was initialized before adding the unlinked
  // BNPL issuer payment instrument creation options to the WebDatabase, we
  // expect GetUnlinkedBnplIssuers to return an empty list.
  EXPECT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 0u);

  // We need to call `Refresh()` to ensure that the BNPL issuer payment
  // instrument creation options are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // Must match the BnplCreationOption in the payment instrument creation
  // option.
  std::vector<BnplIssuer> want_bnpl_issuers = {BnplIssuer(
      /*instrument_id=*/std::nullopt, BnplIssuer::IssuerId::kBnplAffirm,
      {BnplIssuer::EligiblePriceRange(/*currency= */ "USD",
                                      /*price_lower_bound=*/50,
                                      /*price_upper_bound=*/200)})};

  EXPECT_THAT(payments_data_manager().GetUnlinkedBnplIssuers(),
              UnorderedElementsAreArray(want_bnpl_issuers));
}

// Tests that no unlinked BNPL issuers are cached if the only synced unlinked
// issuer is not supported.
TEST_P(PaymentsDataManagerServerTest,
       GetUnlinkedBnplIssuers_UnsupportedIssuerId) {
  // Create a BNPL payment creation option.
  sync_pb::PaymentInstrumentCreationOption creation_option;
  creation_option.set_id("1234");

  sync_pb::BnplCreationOption* bnpl_option =
      creation_option.mutable_buy_now_pay_later_option();
  bnpl_option->set_issuer_id("unsupported_issuer_id");

  sync_pb::EligiblePriceRange eligible_price_range;
  eligible_price_range.set_currency("USD");
  eligible_price_range.set_min_price_in_micros(50);
  eligible_price_range.set_max_price_in_micros(200);
  *bnpl_option->add_eligible_price_range() = eligible_price_range;

  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {creation_option}));

  // Since the PaymentsDataManager was initialized before adding the unlinked
  // BNPL issuer payment instrument creation options to the WebDatabase, we
  // expect GetUnlinkedBnplIssuers to return an empty list.
  EXPECT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 0u);

  // We need to call `Refresh()` to ensure that the BNPL issuer payment
  // instrument creation options are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // The only Issuer ID present is for an unsupported issuer, so no BNPL issuers
  // should be cached.
  EXPECT_TRUE(payments_data_manager().GetUnlinkedBnplIssuers().empty());
}

// Tests that no unlinked BNPL issuers are cached if the only synced unlinked
// issuer does not have an eligible price range.
TEST_P(PaymentsDataManagerServerTest,
       GetUnlinkedBnplIssuers_NoEligiblePriceRange) {
  // Create a BNPL payment creation option.
  sync_pb::PaymentInstrumentCreationOption creation_option;
  creation_option.set_id("1234");

  sync_pb::BnplCreationOption* bnpl_option =
      creation_option.mutable_buy_now_pay_later_option();
  bnpl_option->set_issuer_id(kBnplAffirmIssuerId);

  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {creation_option}));

  // Since the PaymentsDataManager was initialized before adding the unlinked
  // BNPL issuer payment instrument creation options to the WebDatabase, we
  // expect GetUnlinkedBnplIssuers to return an empty list.
  EXPECT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 0u);

  // We need to call `Refresh()` to ensure that the BNPL issuer payment
  // instrument creation options are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // No unlinked BNPL issuers should be cached as there is no eligible price
  // range present.
  EXPECT_TRUE(payments_data_manager().GetUnlinkedBnplIssuers().empty());
}

TEST_P(
    PaymentsDataManagerServerTest,
    GetUnlinkedBnplIssuers_PaymentsDataManagerRefreshedTwice_NoDuplicatedUnlinkedBnplIssuers) {
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {test::CreatePaymentInstrumentCreationOptionWithBnplIssuer("1234")}));

  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 1u);

  // Invoke `Refresh()` again.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // The number of unlinked BNPL issuers should remain the same.
  EXPECT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 1u);
}

// This test verifies that an unlinked BNPL issuer is not returned when it meets
// initial criteria but lacks an eligible price range specifying 'USD' currency.
TEST_P(PaymentsDataManagerServerTest,
       GetUnlinkedBnplIssuers_NonUsdPriceRangeRejected) {
  // Create a BNPL payment creation option.
  sync_pb::PaymentInstrumentCreationOption creation_option;
  creation_option.set_id("1234");

  sync_pb::BnplCreationOption* bnpl_option =
      creation_option.mutable_buy_now_pay_later_option();
  bnpl_option->set_issuer_id(kBnplAffirmIssuerId);

  sync_pb::EligiblePriceRange eligible_price_range;
  eligible_price_range.set_currency("CAD");
  eligible_price_range.set_min_price_in_micros(50);
  eligible_price_range.set_max_price_in_micros(200);
  *bnpl_option->add_eligible_price_range() = eligible_price_range;

  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {creation_option}));

  // We need to call `Refresh()` to ensure that the BNPL issuer payment
  // instrument creation options are loaded again from the WebDatabase.
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  // No unlinked BNPL issuers should be cached as there is no eligible price
  // range present.
  EXPECT_TRUE(payments_data_manager().GetUnlinkedBnplIssuers().empty());
}

// Tests that an unlinked BNPL issuer is not returned if the app locale is not
// supported by the BNPL issuer.
TEST_P(PaymentsDataManagerServerTest,
       GetUnlinkedBnplIssuers_AppLocaleNotSupportedRejected) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kAutofillEnableBuyNowPayLaterSyncing,
       features::kAutofillEnableBnplAffirmInternationalization,
       features::kAutofillEnableBnplKlarnaInternationalization},
      /*disabled_features=*/{});

  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {test::CreatePaymentInstrumentCreationOptionWithBnplIssuer(
          /*id=*/"test_id")}));

  ResetPaymentsDataManager(UseSyncTransportMode(),
                           base::i18n::GetKnownLanguageTag("es-US"), "US");
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_TRUE(payments_data_manager().GetUnlinkedBnplIssuers().empty());
}

// Tests that `GetBnplIssuers` returns all linked and unlinked buy-now-pay-later
// issuers.
TEST_P(PaymentsDataManagerServerTest, GetBnplIssuers) {
  // Add one linked issuer and one unlinked issuer to payments data manager.
  BnplIssuer linked_issuer = test::GetTestLinkedBnplIssuer();
  BnplIssuer unlinked_issuer = test::GetTestUnlinkedBnplIssuer();
  test_api(payments_data_manager()).AddBnplIssuer(linked_issuer);
  test_api(payments_data_manager()).AddBnplIssuer(unlinked_issuer);

  EXPECT_THAT(payments_data_manager().GetBnplIssuers(),
              UnorderedElementsAreArray({linked_issuer, unlinked_issuer}));
}

// Tests that `GetBnplIssuers` returns all linked and unlinked buy-now-pay-later
// issuers with supported app locale when internationalization flags are
// enabled.
TEST_P(PaymentsDataManagerServerTest,
       GetBnplIssuers_InternationalizationEnabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kAutofillEnableBuyNowPayLaterSyncing,
       features::kAutofillEnableBnplAffirmInternationalization,
       features::kAutofillEnableBnplKlarnaInternationalization},
      /*disabled_features=*/{});

  // Add one linked issuer and one unlinked issuer.
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          /*instrument_id=*/1234L,
          /*issuer_id=*/std::string(kBnplAffirmIssuerId), /*currency=*/"USD",
          /*min_price_in_micros=*/5'000'000,
          /*max_price_in_micros=*/35'000'000)}));
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {test::CreatePaymentInstrumentCreationOptionWithBnplIssuer(
          /*id=*/"test_id")}));

  ResetPaymentsDataManager(UseSyncTransportMode(),
                           base::i18n::GetKnownLanguageTag("en-GB"), "US");
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_EQ(payments_data_manager().GetBnplIssuers().size(), 2U);
}

// Tests that `GetBnplIssuers` enforces the `en-US` app locale fallback and
// rejects unsupported locales when the internationalization feature flags are
// disabled.
TEST_P(PaymentsDataManagerServerTest,
       GetBnplIssuers_InternationalizationDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kAutofillEnableBuyNowPayLaterSyncing},
      /*disabled_features=*/
      {features::kAutofillEnableBnplAffirmInternationalization,
       features::kAutofillEnableBnplKlarnaInternationalization});

  // Add one linked issuer and one unlinked issuer.
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstruments(
      {test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          /*instrument_id=*/1234L,
          /*issuer_id=*/std::string(kBnplAffirmIssuerId), /*currency=*/"USD",
          /*min_price_in_micros=*/5'000'000,
          /*max_price_in_micros=*/35'000'000)}));
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {test::CreatePaymentInstrumentCreationOptionWithBnplIssuer(
          /*id=*/"test_id")}));

  // Verify that non-'en-US' locales (e.g. 'en-GB') are rejected when
  // internationalization flags are disabled.
  ResetPaymentsDataManager(UseSyncTransportMode(),
                           base::i18n::GetKnownLanguageTag("en-GB"), "US");
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_TRUE(payments_data_manager().GetBnplIssuers().empty());
  EXPECT_TRUE(payments_data_manager().GetLinkedBnplIssuers().empty());
  EXPECT_TRUE(payments_data_manager().GetUnlinkedBnplIssuers().empty());

  // Verify that the fallback 'en-US' locale is accepted.
  ResetPaymentsDataManager(UseSyncTransportMode(),
                           base::i18n::GetKnownLanguageTag("en-US"), "US");
  payments_data_manager().Refresh();
  WaitForOnPaymentsDataChanged();

  EXPECT_EQ(payments_data_manager().GetBnplIssuers().size(), 2U);
}

// Tests that Buy-now-pay-later issuer getters does not return any issuers if
// `IsAutofillPaymentMethodsEnabled()` returns `false`.
TEST_P(PaymentsDataManagerServerTest,
       BnplIssuerGetters_AutofillPaymentMethodsDisabled) {
  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestLinkedBnplIssuer());
  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestUnlinkedBnplIssuer());

  ASSERT_EQ(payments_data_manager().GetBnplIssuers().size(), 2U);
  ASSERT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 1U);
  ASSERT_EQ(payments_data_manager().GetLinkedBnplIssuers().size(), 1U);

  prefs::SetAutofillPaymentMethodsEnabled(prefs_.get(), false);

  EXPECT_TRUE(payments_data_manager().GetBnplIssuers().empty());
  EXPECT_TRUE(payments_data_manager().GetUnlinkedBnplIssuers().empty());
  EXPECT_TRUE(payments_data_manager().GetLinkedBnplIssuers().empty());
}

// Tests that Buy-now-pay-later issuer getters does not return any issuers if
// `IsAutofillBnplPrefEnabled()` returns `false`.
TEST_P(PaymentsDataManagerServerTest,
       BnplIssuerGetters_AutofillBnplPrefDisabled) {
  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestLinkedBnplIssuer());
  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestUnlinkedBnplIssuer());

  ASSERT_EQ(payments_data_manager().GetBnplIssuers().size(), 2U);
  ASSERT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 1U);
  ASSERT_EQ(payments_data_manager().GetLinkedBnplIssuers().size(), 1U);

  prefs::SetAutofillBnplEnabled(prefs_.get(), false);

  EXPECT_TRUE(payments_data_manager().GetBnplIssuers().empty());
  EXPECT_TRUE(payments_data_manager().GetUnlinkedBnplIssuers().empty());
  EXPECT_TRUE(payments_data_manager().GetLinkedBnplIssuers().empty());
}

// Tests that Buy-now-pay-later issuer getters does not return any issuers if
// `kAutofillEnableBuyNowPayLaterSyncing` feature is disabled.
TEST_P(PaymentsDataManagerServerTest,
       BnplIssuerGetters_AutofillBnplFeatureDisabled) {
  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestLinkedBnplIssuer());
  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestUnlinkedBnplIssuer());

  ASSERT_EQ(payments_data_manager().GetBnplIssuers().size(), 2U);
  ASSERT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 1U);
  ASSERT_EQ(payments_data_manager().GetLinkedBnplIssuers().size(), 1U);

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      features::kAutofillEnableBuyNowPayLaterSyncing);

  EXPECT_TRUE(payments_data_manager().GetBnplIssuers().empty());
  EXPECT_TRUE(payments_data_manager().GetUnlinkedBnplIssuers().empty());
  EXPECT_TRUE(payments_data_manager().GetLinkedBnplIssuers().empty());
}

// Tests that BNPL issuers are supported for "en-US" app locales.
TEST_P(PaymentsDataManagerServerTest, AreBnplIssuersSupported_LocaleIsEnUS) {
  ResetPaymentsDataManager(UseSyncTransportMode(),
                           base::i18n::GetKnownLanguageTag("en-US"), "US");
  EXPECT_TRUE(test_api(payments_data_manager()).AreBnplIssuersSupported());
}

// Tests that BNPL issuers are not supported for "es-US" app locales when
// internationalization flags are all disabled.
TEST_P(PaymentsDataManagerServerTest,
       AreBnplIssuersSupported_InternationalizationDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kAutofillEnableBuyNowPayLaterSyncing},
      /*disabled_features=*/{
          features::kAutofillEnableBnplAffirmInternationalization,
          features::kAutofillEnableBnplKlarnaInternationalization});
  ResetPaymentsDataManager(UseSyncTransportMode(),
                           base::i18n::GetKnownLanguageTag("es-US"), "US");
  EXPECT_FALSE(test_api(payments_data_manager()).AreBnplIssuersSupported());
}

// Tests that app locale and country checks in `AreBnplIssuersSupported` are
// skipped when internationalization flags are enabled.
TEST_P(
    PaymentsDataManagerServerTest,
    AreBnplIssuersSupported_LocaleIsEsUS_CountryIsCa_WithInternationalization) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kAutofillEnableBuyNowPayLaterSyncing,
       features::kAutofillEnableBnplAffirmInternationalization,
       features::kAutofillEnableBnplKlarnaInternationalization},
      /*disabled_features=*/{});
  ResetPaymentsDataManager(UseSyncTransportMode(),
                           base::i18n::GetKnownLanguageTag("es-US"), "CA");
  EXPECT_TRUE(test_api(payments_data_manager()).AreBnplIssuersSupported());
}

// Tests that Buy-now-pay-later issuer getters does not return any issuers if
// `experiment_country_code` is not "US" when internationalization flags are all
// disabled.
TEST_P(PaymentsDataManagerServerTest,
       BnplIssuerGetters_AutofillBnplCountryNotSupported) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      /*enabled_features=*/
      {features::kAutofillEnableBuyNowPayLaterSyncing},
      /*disabled_features=*/{
          features::kAutofillEnableBnplAffirmInternationalization,
          features::kAutofillEnableBnplKlarnaInternationalization});

  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestLinkedBnplIssuer());
  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestUnlinkedBnplIssuer());

  ASSERT_EQ(payments_data_manager().GetBnplIssuers().size(), 2U);
  ASSERT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 1U);
  ASSERT_EQ(payments_data_manager().GetLinkedBnplIssuers().size(), 1U);

  ResetPaymentsDataManager(UseSyncTransportMode(),
                           base::i18n::GetKnownLanguageTag("en-US"), "CA");

  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestLinkedBnplIssuer());
  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestUnlinkedBnplIssuer());

  EXPECT_TRUE(payments_data_manager().GetBnplIssuers().empty());
  EXPECT_TRUE(payments_data_manager().GetUnlinkedBnplIssuers().empty());
  EXPECT_TRUE(payments_data_manager().GetLinkedBnplIssuers().empty());
}

// Tests that Buy-now-pay-later issuer getters returns issuers if
// `experiment_country_code` is not "US", and the disable country check flag is
// enabled.
TEST_P(
    PaymentsDataManagerServerTest,
    BnplIssuerGetters_AutofillBnplCountryNotSupported_DisableCountryCheckFlagTurnedOn) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAutofillDisableBnplCountryCheckForTesting};

  ResetPaymentsDataManager(UseSyncTransportMode(),
                           base::i18n::GetKnownLanguageTag("en-US"), "CA");

  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestLinkedBnplIssuer());
  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestUnlinkedBnplIssuer());

  EXPECT_FALSE(payments_data_manager().GetBnplIssuers().empty());
  EXPECT_FALSE(payments_data_manager().GetUnlinkedBnplIssuers().empty());
  EXPECT_FALSE(payments_data_manager().GetLinkedBnplIssuers().empty());
}

// Tests that `SetAutofillHasSeenBnpl()` sets the pref to `true` regardless of
// its current value.
TEST_P(PaymentsDataManagerServerTest, SetAutofillHasSeenBnpl) {
  // The pref should always start disabled.
  ASSERT_FALSE(payments_data_manager().IsAutofillHasSeenBnplPrefEnabled());

  // Calling `SetAutofillHasSeenBnpl()` permanently enables the pref.
  payments_data_manager().SetAutofillHasSeenBnpl();
  ASSERT_TRUE(payments_data_manager().IsAutofillHasSeenBnplPrefEnabled());

  // The pref remains enabled after subsequent calls.
  payments_data_manager().SetAutofillHasSeenBnpl();
  ASSERT_TRUE(payments_data_manager().IsAutofillHasSeenBnplPrefEnabled());
}

// Tests that `SetAutofillAmountExtractionAiTermsSeen()` sets the pref to
// `true` regardless of its current value.
TEST_P(PaymentsDataManagerServerTest, SetAutofillAmountExtractionAiTermsSeen) {
  // The pref should always start disabled.
  EXPECT_FALSE(payments_data_manager()
                   .IsAutofillAmountExtractionAiTermsSeenPrefEnabled());

  // Calling `SetAutofillAmountExtractionAiTermsSeen()` permanently enables
  // the pref.
  payments_data_manager().SetAutofillAmountExtractionAiTermsSeen();

  EXPECT_TRUE(payments_data_manager()
                  .IsAutofillAmountExtractionAiTermsSeenPrefEnabled());
}

TEST_P(PaymentsDataManagerServerTest,
       AutofillAmountExtractionAiTermsNotSeen_WhenTestFlagEnabled) {
  base::test::ScopedFeatureList scoped_feature_list{
      features::kAutofillAiBasedAmountExtractionIgnoreSeenTermsForTesting};
  EXPECT_FALSE(payments_data_manager()
                   .IsAutofillAmountExtractionAiTermsSeenPrefEnabled());

  payments_data_manager().SetAutofillAmountExtractionAiTermsSeen();

  EXPECT_FALSE(payments_data_manager()
                   .IsAutofillAmountExtractionAiTermsSeenPrefEnabled());
}

// Tests that Buy-now-pay-later issuers are loaded when the
// `kAutofillBnplEnabled` pref is turned on.
TEST_P(
    PaymentsDataManagerServerTest,
    OnPaymentInstrumentEnabledPrefChange_BnplEnabledPrefIsOn_LoadsBnplIssuers) {
  prefs::SetAutofillBnplEnabled(prefs_.get(), false);

  sync_pb::PaymentInstrument payment_instrument_1 =
      test::CreatePaymentInstrumentWithLinkedBnplIssuer(
          1234L, std::string(kBnplAffirmIssuerId), "USD",
          /*min_price_in_micros=*/0,
          /*max_price_in_micros=*/35'000'000);
  ASSERT_TRUE(
      GetServerDataTable()->SetPaymentInstruments({payment_instrument_1}));
  ASSERT_TRUE(GetServerDataTable()->SetPaymentInstrumentCreationOptions(
      {test::CreatePaymentInstrumentCreationOptionWithBnplIssuer("5678")}));

  ASSERT_TRUE(payments_data_manager().GetBnplIssuers().empty());
  ASSERT_TRUE(payments_data_manager().GetUnlinkedBnplIssuers().empty());
  ASSERT_TRUE(payments_data_manager().GetLinkedBnplIssuers().empty());

  prefs::SetAutofillBnplEnabled(prefs_.get(), true);
  WaitForOnPaymentsDataChanged();

  EXPECT_EQ(payments_data_manager().GetBnplIssuers().size(), 2U);
  EXPECT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 1U);
  EXPECT_EQ(payments_data_manager().GetLinkedBnplIssuers().size(), 1U);
}

// Tests that Buy-now-pay-later issuers are cleared when the
// `kAutofillBnplEnabled` pref is turned off.
TEST_P(
    PaymentsDataManagerServerTest,
    OnPaymentInstrumentEnabledPrefChange_BnplEnabledPrefIsOff_ClearsBnplIssuers) {
  ASSERT_TRUE(prefs::IsAutofillBnplEnabled(prefs_.get()));

  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestLinkedBnplIssuer());
  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestUnlinkedBnplIssuer());

  ASSERT_EQ(payments_data_manager().GetBnplIssuers().size(), 2U);
  ASSERT_EQ(payments_data_manager().GetUnlinkedBnplIssuers().size(), 1U);
  ASSERT_EQ(payments_data_manager().GetLinkedBnplIssuers().size(), 1U);

  prefs::SetAutofillBnplEnabled(prefs_.get(), false);
  WaitForOnPaymentsDataChanged();

  EXPECT_TRUE(payments_data_manager().GetBnplIssuers().empty());
  EXPECT_TRUE(payments_data_manager().GetUnlinkedBnplIssuers().empty());
  EXPECT_TRUE(payments_data_manager().GetLinkedBnplIssuers().empty());
}

TEST_P(PaymentsDataManagerServerTest, ShouldShowBnplSettings) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableBuyNowPayLater};
  prefs_.get()->SetBoolean(prefs::kAutofillHasSeenBnpl, true);
  EXPECT_TRUE(payments_data_manager().ShouldShowBnplSettings());

  prefs_.get()->SetBoolean(prefs::kAutofillHasSeenBnpl, false);
  EXPECT_FALSE(payments_data_manager().ShouldShowBnplSettings());
}

TEST_P(PaymentsDataManagerServerTest,
       ShouldShowBnplSettings_BnplNotSeenButLinkedIssuerPresent) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableBuyNowPayLater};
  prefs_.get()->SetBoolean(prefs::kAutofillHasSeenBnpl, false);
  test_api(payments_data_manager())
      .AddBnplIssuer(test::GetTestLinkedBnplIssuer());

  EXPECT_TRUE(payments_data_manager().ShouldShowBnplSettings());
}

TEST_P(PaymentsDataManagerServerTest, ShouldShowBnplSettings_FlagOff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kAutofillEnableBuyNowPayLater);
  prefs_.get()->SetBoolean(prefs::kAutofillHasSeenBnpl, true);
  EXPECT_FALSE(payments_data_manager().ShouldShowBnplSettings());

  prefs_.get()->SetBoolean(prefs::kAutofillHasSeenBnpl, false);
  EXPECT_FALSE(payments_data_manager().ShouldShowBnplSettings());
}

#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

TEST_F(PaymentsDataManagerTest, GetWeakPtr_InvalidatedAfterManagerDestroyed) {
  base::WeakPtr<const PaymentsDataManager> weak_ptr_local =
      payments_data_manager().GetWeakPtr();
  EXPECT_TRUE(weak_ptr_local);

  ResetPaymentsDataManager();
  EXPECT_FALSE(weak_ptr_local);
}

TEST_F(PaymentsDataManagerTest,
       IsAutofillPaymentMethodsEnabled_EnterprisePolicy) {
  base::test::ScopedFeatureList feature_list{
      features::kAutofillEnableAutofillSettingsEnterprisePolicy};

  EXPECT_TRUE(payments_data_manager().IsAutofillPaymentMethodsEnabled());

  base::ListValue blocked_list;
  base::DictValue entry;
  entry.Set("url_pattern", "*");
  base::ListValue blocked_types;
  blocked_types.Append("payments");
  entry.Set("blocked_types", std::move(blocked_types));
  blocked_list.Append(std::move(entry));
  static_cast<test::AutofillTestingPrefService*>(prefs_.get())
      ->SetManagedPref(prefs::kAutofillTypesBlocked, std::move(blocked_list));

  EXPECT_FALSE(payments_data_manager().IsAutofillPaymentMethodsEnabled());
}

}  // namespace
}  // namespace autofill
