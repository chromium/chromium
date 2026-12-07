// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/autofill_private/autofill_util.h"

#include <memory>

#include "base/i18n/time_formatting.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/common/url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/autofill/core/browser/data_manager/payments/test_payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/test_personal_data_manager.h"
#include "components/autofill/core/browser/data_manager/valuables/test_valuables_data_manager.h"
#include "components/autofill/core/browser/data_manager/valuables/valuables_data_manager_test_api.h"
#include "components/autofill/core/browser/data_model/payments/autofill_offer_data.h"
#include "components/autofill/core/browser/test_utils/autofill_test_util.h"
#include "components/autofill/core/browser/test_utils/valuables_data_test_util.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_test_util.h"
#include "components/autofill/core/common/dense_set.h"
#include "components/device_reauth/mock_device_authenticator.h"
#include "content/public/test/browser_test.h"

namespace extensions::autofill_util {

namespace {

using ::testing::_;
using ::testing::Return;
using ::testing::UnorderedElementsAre;
using MockCallbackAfterSuccessfulUserAuth =
    base::MockCallback<CallbackAfterSuccessfulUserAuth>;

MATCHER_P(MatchesIbanType, iban, "") {
  bool is_local = iban.record_type() == autofill::Iban::RecordType::kLocalIban;
  return arg.metadata->is_local == is_local;
}

MATCHER_P(MatchesBnplIssuer, bnpl_issuer, "") {
  return arg.issuer_id ==
         autofill::ConvertToBnplIssuerIdString(bnpl_issuer.issuer_id());
}

class AutofillUtilTest : public InProcessBrowserTest {
 public:
  AutofillUtilTest() = default;

  AutofillUtilTest(const AutofillUtilTest&) = delete;
  AutofillUtilTest& operator=(const AutofillUtilTest&) = delete;

  void SetUpOnMainThread() override {
    mock_device_authenticator_ =
        std::make_unique<device_reauth::MockDeviceAuthenticator>();
  }

 protected:
  autofill::test::AutofillBrowserTestEnvironment autofill_test_environment_;
  std::unique_ptr<device_reauth::MockDeviceAuthenticator>
      mock_device_authenticator_;
};

class AutofillUtilTestForBnpl : public AutofillUtilTest {
 public:
  AutofillUtilTestForBnpl() {
    scoped_feature_list_.InitWithFeatures(
        /*enabled_features=*/
        {autofill::features::kAutofillEnableBuyNowPayLater,
         autofill::features::kAutofillEnableBuyNowPayLaterSyncing,
         autofill::features::kAutofillEnableBuyNowPayLaterForKlarna},
        /*disabled_features=*/{});
  }

  AutofillUtilTestForBnpl(const AutofillUtilTestForBnpl&) = delete;
  AutofillUtilTestForBnpl& operator=(const AutofillUtilTestForBnpl&) = delete;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class AutofillUtilTestForWalletDirectOffers : public AutofillUtilTest {
 public:
  AutofillUtilTestForWalletDirectOffers() {
    scoped_feature_list_.InitAndEnableFeature(
        autofill::features::kAutofillEnableWalletDirectOffers);
  }

  AutofillUtilTestForWalletDirectOffers(
      const AutofillUtilTestForWalletDirectOffers&) = delete;
  AutofillUtilTestForWalletDirectOffers& operator=(
      const AutofillUtilTestForWalletDirectOffers&) = delete;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(AutofillUtilTest, GenerateIbanList) {
  autofill::TestPaymentsDataManager paydm;
  paydm.SetAutofillWalletImportEnabled(true);

  autofill::Iban local_iban = autofill::test::GetLocalIban();
  paydm.AddIbanForTest(std::make_unique<autofill::Iban>(local_iban));
  autofill::Iban server_iban = autofill::test::GetServerIban();
  paydm.AddServerIban(server_iban);

  IbanEntryList iban_list = GenerateIbanList(paydm);
  EXPECT_THAT(iban_list, UnorderedElementsAre(MatchesIbanType(local_iban),
                                              MatchesIbanType(server_iban)));
}

IN_PROC_BROWSER_TEST_F(AutofillUtilTest, AuthenticateUser_SuccessfulAuth) {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  base::MockCallback<base::OnceCallback<void(bool)>> mock_result_callback;
  const std::u16string mock_prompt_message = u"This is a mock message";

  ON_CALL(*mock_device_authenticator_, AuthenticateWithMessage)
      .WillByDefault(
          testing::WithArg<1>([](base::OnceCallback<void(bool)> callback) {
            std::move(callback).Run(true);
          }));
  EXPECT_CALL(mock_result_callback, Run(true));
  EXPECT_CALL(*mock_device_authenticator_,
              AuthenticateWithMessage(mock_prompt_message, _));

  mock_device_authenticator_->AuthenticateWithMessage(
      mock_prompt_message, mock_result_callback.Get());
#endif
}

IN_PROC_BROWSER_TEST_F(AutofillUtilTest, AuthenticateUser_UnSuccessfulAuth) {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  base::MockCallback<base::OnceCallback<void(bool)>> mock_result_callback;
  const std::u16string mock_prompt_message = u"This is a mock message";

  ON_CALL(*mock_device_authenticator_, AuthenticateWithMessage)
      .WillByDefault(
          testing::WithArg<1>([](base::OnceCallback<void(bool)> callback) {
            std::move(callback).Run(false);
          }));
  EXPECT_CALL(mock_result_callback, Run(false));
  EXPECT_CALL(*mock_device_authenticator_,
              AuthenticateWithMessage(mock_prompt_message, _));

  mock_device_authenticator_->AuthenticateWithMessage(
      mock_prompt_message, mock_result_callback.Get());
#endif
}

IN_PROC_BROWSER_TEST_F(AutofillUtilTestForBnpl,
                       GeneratePayOverTimeIssuerList_IssuerLinkedExternally) {
  autofill::TestPaymentsDataManager paydm;
  paydm.SetAutofillWalletImportEnabled(true);
  paydm.SetAutofillPaymentMethodsEnabled(true);
  paydm.SetIsAutofillBnplPrefEnabled(true);
  autofill::BnplIssuer issuer_affirm = autofill::test::GetTestLinkedBnplIssuer(
      autofill::BnplIssuer::IssuerId::kBnplAffirm);
  autofill::BnplIssuer issuer_klarna = autofill::test::GetTestLinkedBnplIssuer(
      autofill::BnplIssuer::IssuerId::kBnplKlarna,
      /*action_required=*/autofill::DenseSet(
          {autofill::PaymentInstrument::ActionRequired::kAcceptTos}));
  paydm.AddBnplIssuer(issuer_affirm);
  paydm.AddBnplIssuer(issuer_klarna);

  PayOverTimeIssuerEntryList bnpl_issuer_list =
      GeneratePayOverTimeIssuerList(paydm);
  EXPECT_THAT(bnpl_issuer_list,
              UnorderedElementsAre(MatchesBnplIssuer(issuer_affirm)));
}

IN_PROC_BROWSER_TEST_F(AutofillUtilTestForBnpl,
                       GeneratePayOverTimeIssuerList_IssuerTosAccepted) {
  autofill::TestPaymentsDataManager paydm;
  paydm.SetAutofillWalletImportEnabled(true);
  paydm.SetAutofillPaymentMethodsEnabled(true);
  paydm.SetIsAutofillBnplPrefEnabled(true);
  autofill::BnplIssuer issuer_affirm = autofill::test::GetTestLinkedBnplIssuer(
      autofill::BnplIssuer::IssuerId::kBnplAffirm);
  autofill::BnplIssuer issuer_klarna = autofill::test::GetTestLinkedBnplIssuer(
      autofill::BnplIssuer::IssuerId::kBnplKlarna);
  paydm.AddBnplIssuer(issuer_affirm);
  paydm.AddBnplIssuer(issuer_klarna);

  PayOverTimeIssuerEntryList bnpl_issuer_list =
      GeneratePayOverTimeIssuerList(paydm);
  EXPECT_THAT(bnpl_issuer_list,
              UnorderedElementsAre(MatchesBnplIssuer(issuer_affirm),
                                   MatchesBnplIssuer(issuer_klarna)));
}

IN_PROC_BROWSER_TEST_F(AutofillUtilTest, GenerateLoyaltyCardList) {
  autofill::TestValuablesDataManager vdm;
  autofill::LoyaltyCard loyalty_card_1 = autofill::test::CreateLoyaltyCard();
  autofill::LoyaltyCard loyalty_card_2 = autofill::test::CreateLoyaltyCard2();
  autofill::test_api(vdm).SetLoyaltyCards({loyalty_card_1, loyalty_card_2});

  LoyaltyCardEntryList loyalty_card_list = GenerateLoyaltyCardList(vdm);

  ASSERT_EQ(2u, loyalty_card_list.size());
  const std::vector<autofill::LoyaltyCard> expected_cards = {loyalty_card_1,
                                                             loyalty_card_2};
  for (size_t i = 0; i < expected_cards.size(); ++i) {
    const auto& entry = loyalty_card_list[i];
    EXPECT_EQ(expected_cards[i].id().value(), entry.id);
    EXPECT_EQ(expected_cards[i].merchant_name(), entry.merchant_name);
    EXPECT_EQ(expected_cards[i].loyalty_card_number(),
              entry.loyalty_card_number);
    EXPECT_EQ(entry.wallet_url, chrome::kWalletPassesPageURL);
  }
}

// Tests that Wallet direct offers are converted to `WalletDirectOfferEntry`s.
IN_PROC_BROWSER_TEST_F(AutofillUtilTestForWalletDirectOffers,
                       GenerateWalletDirectOfferList) {
  autofill::TestPaymentsDataManager paydm;
  paydm.SetAutofillWalletImportEnabled(true);
  paydm.SetAutofillPaymentMethodsEnabled(true);
  autofill::AutofillOfferData offer = autofill::test::GetPromoCodeOfferData(
      GURL("https://www.example.com"), /*is_expired=*/false,
      /*offer_id=*/"1");
  paydm.AddAutofillOfferData(offer);

  WalletDirectOfferEntryList offer_list = GenerateWalletDirectOfferList(paydm);

  ASSERT_EQ(offer_list.size(), 1u);
  const api::autofill_private::WalletDirectOfferEntry& entry = offer_list[0];
  EXPECT_EQ(entry.offer_id, "1");
  EXPECT_EQ(entry.issuer_name, offer.issuer_name());
  EXPECT_EQ(entry.short_title, offer.GetOfferShortTitle());
  EXPECT_EQ(entry.promo_code, offer.GetPromoCode());
  EXPECT_EQ(entry.expiration_date,
            base::UTF16ToUTF8(base::TimeFormatShortDate(offer.GetExpiry())));
  EXPECT_EQ(entry.offer_details_url, chrome::kWalletPassesPageURL);
}

// Tests that expired offers are included, so that users can see all offers
// stored on the client, and that the order of the offers is kept.
IN_PROC_BROWSER_TEST_F(AutofillUtilTestForWalletDirectOffers,
                       GenerateWalletDirectOfferList_IncludesExpiredOffers) {
  autofill::TestPaymentsDataManager paydm;
  paydm.SetAutofillWalletImportEnabled(true);
  paydm.SetAutofillPaymentMethodsEnabled(true);
  paydm.AddAutofillOfferData(autofill::test::GetPromoCodeOfferData(
      GURL("https://www.example.com"), /*is_expired=*/false,
      /*offer_id=*/"active1"));
  paydm.AddAutofillOfferData(autofill::test::GetPromoCodeOfferData(
      GURL("https://www.example.com"), /*is_expired=*/true,
      /*offer_id=*/"expired"));
  paydm.AddAutofillOfferData(autofill::test::GetPromoCodeOfferData(
      GURL("https://www.other-example.com"), /*is_expired=*/false,
      /*offer_id=*/"active2"));

  WalletDirectOfferEntryList offer_list = GenerateWalletDirectOfferList(paydm);

  ASSERT_EQ(offer_list.size(), 3u);
  EXPECT_EQ(offer_list[0].offer_id, "active1");
  EXPECT_EQ(offer_list[1].offer_id, "expired");
  EXPECT_EQ(offer_list[2].offer_id, "active2");
}

// Tests that offers are still listed if filling offers is disabled, so that
// settings show the same list either way.
IN_PROC_BROWSER_TEST_F(AutofillUtilTestForWalletDirectOffers,
                       GenerateWalletDirectOfferList_OffersFillingDisabled) {
  autofill::TestPaymentsDataManager paydm;
  paydm.SetAutofillWalletImportEnabled(true);
  paydm.SetAutofillPaymentMethodsEnabled(false);
  ASSERT_FALSE(paydm.IsAutofillPaymentMethodsEnabled());
  paydm.AddAutofillOfferData(autofill::test::GetPromoCodeOfferData(
      GURL("https://www.example.com"), /*is_expired=*/false,
      /*offer_id=*/"active"));

  WalletDirectOfferEntryList offer_list = GenerateWalletDirectOfferList(paydm);

  ASSERT_EQ(offer_list.size(), 1u);
  EXPECT_EQ(offer_list[0].offer_id, "active");
}

class AutofillUtilTestForWalletDirectOffersDisabled : public AutofillUtilTest {
 public:
  AutofillUtilTestForWalletDirectOffersDisabled() {
    scoped_feature_list_.InitAndDisableFeature(
        autofill::features::kAutofillEnableWalletDirectOffers);
  }

  AutofillUtilTestForWalletDirectOffersDisabled(
      const AutofillUtilTestForWalletDirectOffersDisabled&) = delete;
  AutofillUtilTestForWalletDirectOffersDisabled& operator=(
      const AutofillUtilTestForWalletDirectOffersDisabled&) = delete;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Tests that no offers are returned if Wallet direct offers are disabled.
IN_PROC_BROWSER_TEST_F(AutofillUtilTestForWalletDirectOffersDisabled,
                       GenerateWalletDirectOfferList) {
  autofill::TestPaymentsDataManager paydm;
  paydm.SetAutofillWalletImportEnabled(true);
  paydm.SetAutofillPaymentMethodsEnabled(true);
  paydm.AddAutofillOfferData(autofill::test::GetPromoCodeOfferData(
      GURL("https://www.example.com"), /*is_expired=*/false,
      /*offer_id=*/"active"));

  EXPECT_TRUE(GenerateWalletDirectOfferList(paydm).empty());
}

}  // namespace

}  // namespace extensions::autofill_util
