// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/autofill_section.h"

#include <memory>
#include <string>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/autofill/autofill_entity_data_manager_factory.h"
#include "chrome/browser/personal_context/personal_context_eligibility_service_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/search/settings_section_test_base.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/data_manager/autofill_ai/entity_data_manager.h"
#include "components/autofill/core/browser/webdata/autofill_ai/entity_table.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service_test_helper.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/personal_context/core/mock_personal_context_eligibility_service.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/strings/grit/components_strings.h"
#include "components/wallet/core/common/wallet_features.h"
#include "content/public/common/content_features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/login/users/fake_chrome_user_manager.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::ElementsAreArray;
using ::testing::IsEmpty;
using ::testing::NiceMock;
using ::testing::Not;
using ::testing::Return;
using ::testing::UnorderedElementsAreArray;

class IdentityTestProfile {
 public:
  IdentityTestProfile()
      : profile_(IdentityTestEnvironmentProfileAdaptor::
                     CreateProfileForIdentityTestEnvironment()),
        identity_adaptor_(profile_.get()) {}

  IdentityTestProfile(const IdentityTestProfile&) = delete;
  IdentityTestProfile& operator=(const IdentityTestProfile&) = delete;
  ~IdentityTestProfile() = default;

  TestingProfile* profile() { return profile_.get(); }
  signin::IdentityTestEnvironment* identity_test_env() {
    return identity_adaptor_.identity_test_env();
  }

 private:
  std::unique_ptr<TestingProfile> profile_;
  IdentityTestEnvironmentProfileAdaptor identity_adaptor_;
};

class PersonalContextTestProfile {
 public:
  PersonalContextTestProfile() {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        autofill::AutofillEntityDataManagerFactory::GetInstance(),
        base::BindRepeating(
            [](autofill::AutofillWebDataServiceTestHelper* helper,
               content::BrowserContext* context)
                -> std::unique_ptr<KeyedService> {
              return std::make_unique<autofill::EntityDataManager>(
                  Profile::FromBrowserContext(context)->GetPrefs(), nullptr,
                  nullptr, helper->autofill_webdata_service(), nullptr, nullptr,
                  nullptr, autofill::GeoIpCountryCode("US"));
            },
            base::Unretained(&webdata_helper_)));
    builder.AddTestingFactory(
        PersonalContextEligibilityServiceFactory::GetInstance(),
        base::BindRepeating(
            [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
              return std::make_unique<NiceMock<
                  personal_context::MockPersonalContextEligibilityService>>();
            }));
    profile_ = IdentityTestEnvironmentProfileAdaptor::
        CreateProfileForIdentityTestEnvironment(builder);
    identity_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(profile_.get());
    identity_adaptor_->identity_test_env()->MakePrimaryAccountAvailable(
        "user@gmail.com", signin::ConsentLevel::kSignin);
    mock_eligibility_service_ =
        static_cast<personal_context::MockPersonalContextEligibilityService*>(
            PersonalContextEligibilityServiceFactory::GetForProfile(
                profile_.get()));
    CHECK(mock_eligibility_service_);
    SetEligibilityState(
        personal_context::PersonalContextEligibilityState::kEligible);
  }

  PersonalContextTestProfile(const PersonalContextTestProfile&) = delete;
  PersonalContextTestProfile& operator=(const PersonalContextTestProfile&) =
      delete;

  ~PersonalContextTestProfile() {
    mock_eligibility_service_ = nullptr;
    identity_adaptor_.reset();
    webdata_helper_.WaitUntilIdle();
    profile_.reset();
  }

  TestingProfile* profile() { return profile_.get(); }

  void SetEligibilityState(
      personal_context::PersonalContextEligibilityState state) {
    ON_CALL(*mock_eligibility_service_, GetEligibilityState())
        .WillByDefault(Return(state));
  }

 private:
  autofill::AutofillWebDataServiceTestHelper webdata_helper_{
      std::make_unique<autofill::EntityTable>()};
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor> identity_adaptor_;
  raw_ptr<personal_context::MockPersonalContextEligibilityService>
      mock_eligibility_service_ = nullptr;
};

using AutofillSectionTest = SettingsSectionTestBase<AutofillSection>;

TEST_F(AutofillSectionTest, RegistersStaticAutofillItems) {
  base::test::ScopedFeatureList feature_list(
      {autofill::features::kAutofillAiReauthRequired,
       autofill::features::kAutofillEnableOffersAndLoyaltyCardsSettings,
       autofill::features::kAutofillAmbientAutofill,
       autofill::features::kAutofillAiWalletShopping,
       features::kEmailVerificationProtocol});
  RegisterItems();

  // Keep in sync with `AutofillSection::RegisterSearchItems()`.
  std::vector<SettingId> expected = {
      SettingId::kAutofill,
      SettingId::kPasswordManager,
      SettingId::kPayments,
      SettingId::kContactInfo,
      SettingId::kIdentityDocs,
      SettingId::kTravel,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
      SettingId::kPasskeys,
#endif
      SettingId::kAutofillSettings,
      SettingId::kSmarterFormUnderstanding,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_CHROMEOS)
      SettingId::kAutofillSensitiveInfoReauth,
#endif
      SettingId::kGoogleWallet,
      SettingId::kSaveAndFillPaymentMethods,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_CHROMEOS)
      SettingId::kPaymentMethodsReauth,
#endif
      SettingId::kSaveSecurityCodes,
      SettingId::kCardBenefits,
      SettingId::kCanMakePayment,
      SettingId::kPaymentMethods,
      SettingId::kSaveAndFillAddresses,
      SettingId::kAddresses,
      SettingId::kEmailVerification,
      SettingId::kSaveAndFillIdentityDocs,
      SettingId::kSaveAndFillTravelInfo,
      SettingId::kDealsAndRewards,
      SettingId::kFillDealsAndRewards,
      SettingId::kLoyaltyCards,
      SettingId::kShopping,
      SettingId::kFillShoppingInfo,
  };
  EXPECT_THAT(GetIds(), UnorderedElementsAreArray(expected));
}

TEST_F(AutofillSectionTest, PageItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& page = GetItem(SettingId::kAutofill);
  EXPECT_EQ("/autofill", page.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_AUTOFILL_AND_PASSWORDS),
            page.GetTitle());
  EXPECT_THAT(page.breadcrumbs(), IsEmpty());
  EXPECT_THAT(page.GetSynonyms(), IsEmpty());
}

TEST_F(AutofillSectionTest, TopLevelControlsAndEntryRows) {
  RegisterItems();

  const std::u16string autofill_breadcrumb =
      l10n_util::GetStringUTF16(IDS_SETTINGS_AUTOFILL_AND_PASSWORDS);

  const SettingsSearchItem& password_manager =
      GetItem(SettingId::kPasswordManager);
  EXPECT_EQ("/autofill", password_manager.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_PASSWORD_MANAGER_BRAND_NAME),
            password_manager.GetTitle());
  EXPECT_THAT(password_manager.breadcrumbs(), ElementsAre(autofill_breadcrumb));
  EXPECT_THAT(password_manager.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_PASSWORD_MANAGER)));

  const SettingsSearchItem& google_wallet = GetItem(SettingId::kGoogleWallet);
  EXPECT_EQ("/autofill", google_wallet.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AUTOFILL_GOOGLE_WALLET_TITLE),
            google_wallet.GetTitle());
  EXPECT_THAT(google_wallet.breadcrumbs(), ElementsAre(autofill_breadcrumb));
  EXPECT_THAT(google_wallet.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_GOOGLE_WALLET)));

  const SettingsSearchItem& payments = GetItem(SettingId::kPayments);
  EXPECT_EQ("/payments", payments.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AUTOFILL_PAYMENTS_TITLE),
            payments.GetTitle());
  EXPECT_THAT(payments.breadcrumbs(), ElementsAre(autofill_breadcrumb));
  EXPECT_THAT(payments.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_PAYMENTS)));

  const SettingsSearchItem& contact_info = GetItem(SettingId::kContactInfo);
  EXPECT_EQ("/contactInfo", contact_info.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AUTOFILL_CONTACT_INFO_TITLE),
            contact_info.GetTitle());
  EXPECT_THAT(contact_info.breadcrumbs(), ElementsAre(autofill_breadcrumb));
  EXPECT_THAT(contact_info.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_CONTACT_INFO)));

  const SettingsSearchItem& identity_docs = GetItem(SettingId::kIdentityDocs);
  EXPECT_EQ("/identityDocs", identity_docs.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AUTOFILL_IDENTITY_DOCS_TITLE),
            identity_docs.GetTitle());
  EXPECT_THAT(identity_docs.breadcrumbs(), ElementsAre(autofill_breadcrumb));
  EXPECT_THAT(identity_docs.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_IDENTITY_DOCS)));

  const SettingsSearchItem& travel = GetItem(SettingId::kTravel);
  EXPECT_EQ("/travel", travel.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AUTOFILL_TRAVEL_TITLE),
            travel.GetTitle());
  EXPECT_THAT(travel.breadcrumbs(), ElementsAre(autofill_breadcrumb));
  EXPECT_THAT(travel.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_TRAVEL)));

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  const SettingsSearchItem& passkeys = GetItem(SettingId::kPasskeys);
  EXPECT_EQ("/passkeys", passkeys.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AUTOFILL_MANAGE_PASSKEYS_TITLE),
            passkeys.GetTitle());
  EXPECT_THAT(passkeys.breadcrumbs(), ElementsAre(autofill_breadcrumb));
  EXPECT_THAT(passkeys.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_PASSKEYS)));
#endif

  const SettingsSearchItem& autofill_settings =
      GetItem(SettingId::kAutofillSettings);
  EXPECT_EQ("/autofill", autofill_settings.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_YOUR_SAVED_INFO_AUTOFILL_SETTINGS_LABEL),
            autofill_settings.GetTitle());
  EXPECT_THAT(autofill_settings.breadcrumbs(),
              ElementsAre(autofill_breadcrumb));
  EXPECT_THAT(
      autofill_settings.GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_AUTOFILL_SETTINGS)));
}

TEST_F(AutofillSectionTest, SmarterFormUnderstandingTitle) {
  base::test::ScopedFeatureList feature_list{
      autofill::features::kAutofillAiOnlineModelToggleNewTitle};
  RegisterItems();

  const SettingsSearchItem& enabled_item =
      GetItem(SettingId::kSmarterFormUnderstanding);
  EXPECT_EQ("/autofill", enabled_item.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_AUTOFILL_AI_PAGE_TITLE_V2),
            enabled_item.GetTitle());
  EXPECT_THAT(enabled_item.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(
                  IDS_SETTINGS_AUTOFILL_AND_PASSWORDS)));
  EXPECT_THAT(enabled_item.GetSynonyms(), IsEmpty());

  feature_list.Reset();
  feature_list.InitAndDisableFeature(
      autofill::features::kAutofillAiOnlineModelToggleNewTitle);
  RegisterItems();

  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_SETTINGS_AUTOFILL_AI_PAGE_TITLE),
            GetItem(SettingId::kSmarterFormUnderstanding).GetTitle());
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_CHROMEOS)
TEST_F(AutofillSectionTest, SensitiveInfoReauthGatedByFeature) {
  base::test::ScopedFeatureList feature_list{
      autofill::features::kAutofillAiReauthRequired};
  RegisterItems();

  ASSERT_THAT(GetIds(), Contains(SettingId::kAutofillSensitiveInfoReauth));
  const SettingsSearchItem& reauth =
      GetItem(SettingId::kAutofillSensitiveInfoReauth);
  EXPECT_EQ("/autofill", reauth.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_AUTOFILL_AI_AUTHENTICATION_TOGGLE_TITLE),
            reauth.GetTitle());
  EXPECT_THAT(reauth.breadcrumbs(), ElementsAre(l10n_util::GetStringUTF16(
                                        IDS_SETTINGS_AUTOFILL_AND_PASSWORDS)));
  EXPECT_THAT(reauth.GetSynonyms(), IsEmpty());

  feature_list.Reset();
  feature_list.InitAndDisableFeature(
      autofill::features::kAutofillAiReauthRequired);
  RegisterItems();

  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kAutofillSensitiveInfoReauth)));
}
#endif

TEST_F(AutofillSectionTest, PaymentsSubpageItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& save_and_fill =
      GetItem(SettingId::kSaveAndFillPaymentMethods);
  EXPECT_EQ("/payments", save_and_fill.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_AUTOFILL_ENABLE_CREDIT_CARDS_TOGGLE_LABEL),
      save_and_fill.GetTitle());
  EXPECT_THAT(
      save_and_fill.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AUTOFILL_AND_PASSWORDS),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_PAYMENTS_TITLE)));
  EXPECT_THAT(save_and_fill.GetSynonyms(), IsEmpty());

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_CHROMEOS)
  const SettingsSearchItem& reauth = GetItem(SettingId::kPaymentMethodsReauth);
  EXPECT_EQ("/payments", reauth.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(
          IDS_AUTOFILL_SETTINGS_PAGE_ENABLE_PAYMENT_METHOD_MANDATORY_REAUTH_LABEL),
      reauth.GetTitle());
  EXPECT_EQ(save_and_fill.breadcrumbs(), reauth.breadcrumbs());
  EXPECT_THAT(reauth.GetSynonyms(), IsEmpty());
#endif

  const SettingsSearchItem& cvc = GetItem(SettingId::kSaveSecurityCodes);
  EXPECT_EQ("/payments", cvc.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_AUTOFILL_SETTINGS_PAGE_ENABLE_CVC_STORAGE_LABEL),
            cvc.GetTitle());
  EXPECT_EQ(save_and_fill.breadcrumbs(), cvc.breadcrumbs());
  EXPECT_THAT(cvc.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& benefits = GetItem(SettingId::kCardBenefits);
  EXPECT_EQ("/payments", benefits.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_AUTOFILL_SETTINGS_PAGE_CARD_BENEFITS_LABEL),
      benefits.GetTitle());
  EXPECT_EQ(save_and_fill.breadcrumbs(), benefits.breadcrumbs());
  EXPECT_THAT(benefits.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& can_make_payment =
      GetItem(SettingId::kCanMakePayment);
  EXPECT_EQ("/payments", can_make_payment.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_SETTINGS_CAN_MAKE_PAYMENT_TOGGLE_LABEL),
      can_make_payment.GetTitle());
  EXPECT_EQ(save_and_fill.breadcrumbs(), can_make_payment.breadcrumbs());
  EXPECT_THAT(can_make_payment.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& payment_methods =
      GetItem(SettingId::kPaymentMethods);
  EXPECT_EQ("/payments", payment_methods.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AUTOFILL_PAYMENT_METHODS),
            payment_methods.GetTitle());
  EXPECT_EQ(save_and_fill.breadcrumbs(), payment_methods.breadcrumbs());
  EXPECT_THAT(payment_methods.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_PAYMENT_METHODS)));
}

TEST_F(AutofillSectionTest, ContactInfoSubpageItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& save_and_fill =
      GetItem(SettingId::kSaveAndFillAddresses);
  EXPECT_EQ("/contactInfo", save_and_fill.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_AUTOFILL_ENABLE_PROFILES_TOGGLE_LABEL),
      save_and_fill.GetTitle());
  EXPECT_THAT(
      save_and_fill.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AUTOFILL_AND_PASSWORDS),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_CONTACT_INFO_TITLE)));
  EXPECT_THAT(save_and_fill.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& addresses = GetItem(SettingId::kAddresses);
  EXPECT_EQ("/contactInfo", addresses.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AUTOFILL_ADDRESSES),
            addresses.GetTitle());
  EXPECT_EQ(save_and_fill.breadcrumbs(), addresses.breadcrumbs());
  EXPECT_THAT(addresses.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_ADDRESSES)));
}

TEST_F(AutofillSectionTest, EmailVerificationGatedByFeature) {
  base::test::ScopedFeatureList feature_list{
      features::kEmailVerificationProtocol};
  RegisterItems();

  ASSERT_THAT(GetIds(), Contains(SettingId::kEmailVerification));
  const SettingsSearchItem& email_verification =
      GetItem(SettingId::kEmailVerification);
  EXPECT_EQ("/contactInfo", email_verification.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_AUTOFILL_SETTINGS_EMAIL_VERIFICATION_LABEL),
      email_verification.GetTitle());
  EXPECT_THAT(
      email_verification.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AUTOFILL_AND_PASSWORDS),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_CONTACT_INFO_TITLE)));
  EXPECT_THAT(email_verification.GetSynonyms(), IsEmpty());

  feature_list.Reset();
  feature_list.InitAndDisableFeature(features::kEmailVerificationProtocol);
  RegisterItems();

  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kEmailVerification)));
}

TEST_F(AutofillSectionTest, IdentityDocsAndTravelSubpageItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& identity_docs =
      GetItem(SettingId::kSaveAndFillIdentityDocs);
  EXPECT_EQ("/identityDocs", identity_docs.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_AUTOFILL_IDENTITY_DOCS_OPT_IN_TOGGLE_LABEL),
      identity_docs.GetTitle());
  EXPECT_THAT(
      identity_docs.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AUTOFILL_AND_PASSWORDS),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_IDENTITY_DOCS_TITLE)));
  EXPECT_THAT(identity_docs.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& travel = GetItem(SettingId::kSaveAndFillTravelInfo);
  EXPECT_EQ("/travel", travel.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AUTOFILL_TRAVEL_OPT_IN_TOGGLE_LABEL),
            travel.GetTitle());
  EXPECT_THAT(
      travel.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AUTOFILL_AND_PASSWORDS),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_TRAVEL_TITLE)));
  EXPECT_THAT(travel.GetSynonyms(), IsEmpty());
}

TEST_F(AutofillSectionTest, DealsAndRewardsGatedByFeature) {
  base::test::ScopedFeatureList feature_list{
      autofill::features::kAutofillEnableOffersAndLoyaltyCardsSettings};
  RegisterItems();

  ASSERT_THAT(GetIds(), Contains(SettingId::kDealsAndRewards));
  ASSERT_THAT(GetIds(), Contains(SettingId::kFillDealsAndRewards));
  ASSERT_THAT(GetIds(), Contains(SettingId::kLoyaltyCards));

  const SettingsSearchItem& deals_and_rewards =
      GetItem(SettingId::kDealsAndRewards);
  EXPECT_EQ("/dealsAndRewards", deals_and_rewards.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AUTOFILL_DEALS_AND_REWARDS_TITLE),
            deals_and_rewards.GetTitle());
  EXPECT_THAT(deals_and_rewards.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(
                  IDS_SETTINGS_AUTOFILL_AND_PASSWORDS)));
  EXPECT_THAT(deals_and_rewards.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& fill_deals_and_rewards =
      GetItem(SettingId::kFillDealsAndRewards);
  EXPECT_EQ("/dealsAndRewards", fill_deals_and_rewards.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_AUTOFILL_DEALS_AND_REWARDS_OPT_IN_TOGGLE_LABEL),
            fill_deals_and_rewards.GetTitle());
  EXPECT_THAT(
      fill_deals_and_rewards.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AUTOFILL_AND_PASSWORDS),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_DEALS_AND_REWARDS_TITLE)));
  EXPECT_THAT(fill_deals_and_rewards.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& loyalty_cards = GetItem(SettingId::kLoyaltyCards);
  EXPECT_EQ("/dealsAndRewards", loyalty_cards.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AUTOFILL_LOYALTY_CARDS_SUBMENU_TITLE),
            loyalty_cards.GetTitle());
  EXPECT_EQ(fill_deals_and_rewards.breadcrumbs(), loyalty_cards.breadcrumbs());
  EXPECT_THAT(loyalty_cards.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_LOYALTY_CARDS)));

  feature_list.Reset();
  feature_list.InitAndDisableFeature(
      autofill::features::kAutofillEnableOffersAndLoyaltyCardsSettings);
  RegisterItems();

  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kDealsAndRewards)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kFillDealsAndRewards)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kLoyaltyCards)));
}

TEST_F(AutofillSectionTest, ShoppingGatedByEitherFeature) {
  base::test::ScopedFeatureList feature_list(
      {autofill::features::kAutofillAmbientAutofill},
      {autofill::features::kAutofillAiWalletShopping});
  RegisterItems();

  ASSERT_THAT(GetIds(), Contains(SettingId::kShopping));
  ASSERT_THAT(GetIds(), Contains(SettingId::kFillShoppingInfo));

  const SettingsSearchItem& shopping = GetItem(SettingId::kShopping);
  EXPECT_EQ("/shopping", shopping.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AUTOFILL_SHOPPING_TITLE),
            shopping.GetTitle());
  EXPECT_THAT(shopping.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(
                  IDS_SETTINGS_AUTOFILL_AND_PASSWORDS)));
  EXPECT_THAT(shopping.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_SHOPPING)));

  const SettingsSearchItem& fill_shopping_info =
      GetItem(SettingId::kFillShoppingInfo);
  EXPECT_EQ("/shopping", fill_shopping_info.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_AUTOFILL_SHOPPING_OPT_IN_TOGGLE_LABEL),
      fill_shopping_info.GetTitle());
  EXPECT_THAT(
      fill_shopping_info.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AUTOFILL_AND_PASSWORDS),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_SHOPPING_TITLE)));
  EXPECT_THAT(fill_shopping_info.GetSynonyms(), IsEmpty());

  feature_list.Reset();
  feature_list.InitWithFeatures({autofill::features::kAutofillAiWalletShopping},
                                {autofill::features::kAutofillAmbientAutofill});
  RegisterItems();

  EXPECT_THAT(GetIds(), Contains(SettingId::kShopping));
  EXPECT_THAT(GetIds(), Contains(SettingId::kFillShoppingInfo));

  feature_list.Reset();
  feature_list.InitWithFeatures(
      {}, {autofill::features::kAutofillAmbientAutofill,
           autofill::features::kAutofillAiWalletShopping});
  RegisterItems();

  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kShopping)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kFillShoppingInfo)));
}

TEST_F(AutofillSectionTest, WalletablePassDetectionGatedByEligibility) {
  base::test::ScopedFeatureList feature_list(
      wallet::features::kWalletablePassDetection);
  IdentityTestProfile signed_in_profile;

  RegisterItems(signed_in_profile.profile());
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kWalletablePassDetection)));

  signed_in_profile.identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  RegisterItems(signed_in_profile.profile());

  ASSERT_THAT(GetIds(), Contains(SettingId::kWalletablePassDetection));
  const SettingsSearchItem& walletable =
      GetItem(SettingId::kWalletablePassDetection);
  EXPECT_EQ("/autofill", walletable.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_SETTINGS_WALLETABLE_PASS_DETECTION_TOGGLE_LABEL),
            walletable.GetTitle());
  EXPECT_THAT(walletable.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(
                  IDS_SETTINGS_AUTOFILL_AND_PASSWORDS)));
  EXPECT_THAT(walletable.GetSynonyms(), IsEmpty());
}

TEST_F(AutofillSectionTest, WalletablePassDetectionDisabledWithoutFeature) {
  base::test::ScopedFeatureList feature_list(
      {}, {wallet::features::kWalletablePassDetection});
  IdentityTestProfile signed_in_profile;
  signed_in_profile.identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);

  RegisterItems(signed_in_profile.profile());
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kWalletablePassDetection)));
}

TEST_F(AutofillSectionTest, PayLaterGatedByEligibility) {
  base::test::ScopedFeatureList feature_list(
      autofill::features::kAutofillEnableBuyNowPayLater);
  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kPayLater)));

  profile().GetPrefs()->SetBoolean(autofill::prefs::kAutofillHasSeenBnpl, true);
  RegisterItems();

  ASSERT_THAT(GetIds(), Contains(SettingId::kPayLater));
  const SettingsSearchItem& pay_later = GetItem(SettingId::kPayLater);
  EXPECT_EQ("/payments", pay_later.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AUTOFILL_BNPL_SETTINGS_LABEL),
            pay_later.GetTitle());
  EXPECT_THAT(
      pay_later.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AUTOFILL_AND_PASSWORDS),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_PAYMENTS_TITLE)));
  EXPECT_THAT(pay_later.GetSynonyms(), IsEmpty());
}

TEST_F(AutofillSectionTest, PayLaterDisabledWithoutFeature) {
  base::test::ScopedFeatureList feature_list(
      {}, {autofill::features::kAutofillEnableBuyNowPayLater});
  profile().GetPrefs()->SetBoolean(autofill::prefs::kAutofillHasSeenBnpl, true);
  RegisterItems();

  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kPayLater)));
}

TEST_F(AutofillSectionTest, EnhancedAutofillGatedByEligibility) {
  base::test::ScopedFeatureList feature_list(
      autofill::features::kAutofillAmbientAutofill);
  RegisterItems();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kEnhancedAutofill)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kFindAndFillWithGemini)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kManageConnectedApps)));

  PersonalContextTestProfile eligible_profile;
  RegisterItems(eligible_profile.profile());
  ASSERT_THAT(GetIds(), Contains(SettingId::kEnhancedAutofill));
  ASSERT_THAT(GetIds(), Contains(SettingId::kFindAndFillWithGemini));
  ASSERT_THAT(GetIds(), Contains(SettingId::kManageConnectedApps));

  const SettingsSearchItem& enhanced = GetItem(SettingId::kEnhancedAutofill);
  EXPECT_EQ("/enhancedAutofill", enhanced.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_AUTOFILL_PERSONAL_CONTEXT_SETTINGS_TITLE),
      enhanced.GetTitle());
  EXPECT_THAT(enhanced.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(
                  IDS_SETTINGS_AUTOFILL_AND_PASSWORDS)));
  EXPECT_THAT(
      enhanced.GetSynonyms(),
      ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_SUGGESTIONS_FROM_GEMINI)));

  const SettingsSearchItem& find_and_fill =
      GetItem(SettingId::kFindAndFillWithGemini);
  EXPECT_EQ("/enhancedAutofill", find_and_fill.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(
                IDS_AUTOFILL_PERSONAL_CONTEXT_SETTINGS_TOGGLE_TITLE),
            find_and_fill.GetTitle());
  EXPECT_THAT(find_and_fill.breadcrumbs(),
              ElementsAre(l10n_util::GetStringUTF16(
                              IDS_SETTINGS_AUTOFILL_AND_PASSWORDS),
                          l10n_util::GetStringUTF16(
                              IDS_AUTOFILL_PERSONAL_CONTEXT_SETTINGS_TITLE)));
  EXPECT_THAT(find_and_fill.GetSynonyms(), IsEmpty());

  const SettingsSearchItem& connected_apps =
      GetItem(SettingId::kManageConnectedApps);
  EXPECT_EQ("/enhancedAutofill", connected_apps.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(
          IDS_AUTOFILL_PERSONAL_CONTEXT_SETTINGS_MANAGE_CONNECTED_APPS_TITLE),
      connected_apps.GetTitle());
  EXPECT_EQ(find_and_fill.breadcrumbs(), connected_apps.breadcrumbs());
  EXPECT_THAT(connected_apps.GetSynonyms(), IsEmpty());

  eligible_profile.SetEligibilityState(
      personal_context::PersonalContextEligibilityState::kDisabledNotEligible);
  RegisterItems(eligible_profile.profile());
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kEnhancedAutofill)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kFindAndFillWithGemini)));
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kManageConnectedApps)));
}

TEST_F(AutofillSectionTest, GmailOtpFillingDisabledWithoutFeatures) {
  base::test::ScopedFeatureList feature_list(
      {}, {features::kGlicActorAutofillOneTimePassword,
           autofill::features::kAutofillShowGmailOtpSuggestions});
  IdentityTestProfile identity_profile;

  RegisterItems(identity_profile.profile());
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGmailOtpFilling)));

  // Signing in after construction must not register the item either, proving
  // IdentityManager is not observed when both features are off.
  identity_profile.identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGmailOtpFilling)));

  // Re-registering while already signed in still omits the item.
  RegisterItems(identity_profile.profile());
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGmailOtpFilling)));
}

// Guards against skipping initial registration when already signed in.
TEST_F(AutofillSectionTest, GmailOtpFillingRegisteredWhenAlreadySignedIn) {
  base::test::ScopedFeatureList feature_list(
      {features::kGlicActorAutofillOneTimePassword},
      {autofill::features::kAutofillShowGmailOtpSuggestions});
  IdentityTestProfile signed_in_profile;
  signed_in_profile.identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);

  RegisterItems(signed_in_profile.profile());
  EXPECT_THAT(GetIds(), Contains(SettingId::kGmailOtpFilling));
}

TEST_F(AutofillSectionTest,
       GmailOtpFillingFollowsPrimaryAccountWithActorFeature) {
  base::test::ScopedFeatureList feature_list(
      {features::kGlicActorAutofillOneTimePassword},
      {autofill::features::kAutofillShowGmailOtpSuggestions});
  IdentityTestProfile identity_profile;

  RegisterItems(identity_profile.profile());
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGmailOtpFilling)));

  identity_profile.identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  ASSERT_THAT(GetIds(), Contains(SettingId::kGmailOtpFilling));

  const SettingsSearchItem& gmail_otp = GetItem(SettingId::kGmailOtpFilling);
  EXPECT_EQ("/contactInfo", gmail_otp.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_AUTOFILL_GMAIL_OTP_FILLING_TOGGLE_TITLE),
      gmail_otp.GetTitle());
  EXPECT_THAT(
      gmail_otp.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AUTOFILL_AND_PASSWORDS),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_CONTACT_INFO_TITLE)));
  EXPECT_THAT(gmail_otp.GetSynonyms(), IsEmpty());

// IdentityTestEnvironment::ClearPrimaryAccount() is NOTREACHED() on ChromeOS.
#if !BUILDFLAG(IS_CHROMEOS)
  identity_profile.identity_test_env()->ClearPrimaryAccount();
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGmailOtpFilling)));

  identity_profile.identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  EXPECT_THAT(GetIds(), Contains(SettingId::kGmailOtpFilling));
#endif
}

TEST_F(AutofillSectionTest,
       GmailOtpFillingFollowsPrimaryAccountWithAutofillFeature) {
  base::test::ScopedFeatureList feature_list(
      {autofill::features::kAutofillShowGmailOtpSuggestions},
      {features::kGlicActorAutofillOneTimePassword});
  IdentityTestProfile identity_profile;

  RegisterItems(identity_profile.profile());
  EXPECT_THAT(GetIds(), Not(Contains(SettingId::kGmailOtpFilling)));

  identity_profile.identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);
  EXPECT_THAT(GetIds(), Contains(SettingId::kGmailOtpFilling));
}

// Guards against dangling IdentityManager observations if the profile shuts
// down while AutofillSection is still alive.
TEST_F(AutofillSectionTest, IdentityManagerShutdownStopsObserving) {
  base::test::ScopedFeatureList feature_list(
      {features::kGlicActorAutofillOneTimePassword},
      {autofill::features::kAutofillShowGmailOtpSuggestions});
  auto identity_profile = std::make_unique<IdentityTestProfile>();
  identity_profile->identity_test_env()->MakePrimaryAccountAvailable(
      "user@gmail.com", signin::ConsentLevel::kSignin);

  RegisterItems(identity_profile->profile());
  ASSERT_THAT(GetIds(), Contains(SettingId::kGmailOtpFilling));

  // Shutting down the profile triggers OnIdentityManagerShutdown() while the
  // section is still alive; subsequent fixture teardown must then succeed.
  identity_profile.reset();
}

// Enable all static and eligibility conditions to guard against registering
// items before the IsGuest() short-circuit.
TEST_F(AutofillSectionTest, GuestRegistersNothing) {
  base::test::ScopedFeatureList feature_list(
      {autofill::features::kAutofillAiReauthRequired,
       autofill::features::kAutofillEnableOffersAndLoyaltyCardsSettings,
       autofill::features::kAutofillAmbientAutofill,
       autofill::features::kAutofillAiWalletShopping,
       autofill::features::kAutofillEnableBuyNowPayLater,
       autofill::features::kAutofillShowGmailOtpSuggestions,
       features::kEmailVerificationProtocol,
       features::kGlicActorAutofillOneTimePassword,
       wallet::features::kWalletablePassDetection});
  PersonalContextTestProfile guest_profile;
  guest_profile.profile()->GetPrefs()->SetBoolean(
      autofill::prefs::kAutofillHasSeenBnpl, true);
#if BUILDFLAG(IS_CHROMEOS)
  user_manager()->LoginUser(user_manager()->AddGuestUser()->GetAccountId());
#else
  guest_profile.profile()->SetGuestSession(true);
#endif
  RegisterItems(guest_profile.profile());

  EXPECT_THAT(GetIds(), IsEmpty());
}

}  // namespace

}  // namespace settings_search
