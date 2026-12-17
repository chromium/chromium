// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/autofill_section.h"

#include <string>
#include <vector>

#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_item.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/search/settings_section_test_base.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/testing_profile.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/strings/grit/components_strings.h"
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
using ::testing::Not;
using ::testing::UnorderedElementsAreArray;

using AutofillSectionTest = SettingsSectionTestBase<AutofillSection>;

TEST_F(AutofillSectionTest, RegistersCoreAutofillItems) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({autofill::features::kAutofillAiReauthRequired,
                                 features::kEmailVerificationProtocol},
                                {});
  RegisterItems();

  // Keep in sync with `AutofillSection::RegisterSearchItems()`.
  std::vector<SettingId> expected = {
      SettingId::kAutofill,
      SettingId::kPasswordManager,
      SettingId::kPayments,
      SettingId::kContactInfo,
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
      SettingId::kPasskeys,
#endif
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
      SettingId::kSaveAndFillAddresses,
      SettingId::kEmailVerification,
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

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  const SettingsSearchItem& passkeys = GetItem(SettingId::kPasskeys);
  EXPECT_EQ("/passkeys", passkeys.route_path());
  EXPECT_EQ(l10n_util::GetStringUTF16(IDS_AUTOFILL_MANAGE_PASSKEYS_TITLE),
            passkeys.GetTitle());
  EXPECT_THAT(passkeys.breadcrumbs(), ElementsAre(autofill_breadcrumb));
  EXPECT_THAT(passkeys.GetSynonyms(),
              ElementsAreArray(GetSynonyms(IDS_SETTINGS_TAG_PASSKEYS)));
#endif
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
}

TEST_F(AutofillSectionTest, ContactInfoSubpageItemMetadata) {
  RegisterItems();

  const SettingsSearchItem& addresses =
      GetItem(SettingId::kSaveAndFillAddresses);
  EXPECT_EQ("/contactInfo", addresses.route_path());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_AUTOFILL_ENABLE_PROFILES_TOGGLE_LABEL),
      addresses.GetTitle());
  EXPECT_THAT(
      addresses.breadcrumbs(),
      ElementsAre(
          l10n_util::GetStringUTF16(IDS_SETTINGS_AUTOFILL_AND_PASSWORDS),
          l10n_util::GetStringUTF16(IDS_AUTOFILL_CONTACT_INFO_TITLE)));
  EXPECT_THAT(addresses.GetSynonyms(), IsEmpty());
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

TEST_F(AutofillSectionTest, GuestRegistersNothing) {
#if BUILDFLAG(IS_CHROMEOS)
  user_manager()->LoginUser(user_manager()->AddGuestUser()->GetAccountId());
#else
  profile().SetGuestSession(true);
#endif
  RegisterItems();

  EXPECT_THAT(GetIds(), IsEmpty());
}

}  // namespace

}  // namespace settings_search
