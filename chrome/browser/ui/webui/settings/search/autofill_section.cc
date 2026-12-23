// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/autofill_section.h"

#include "base/check.h"
#include "base/feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/autofill/autofill_client_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/signin/public/base/consent_level.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/common/content_features.h"

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kAutofillBreadcrumbs[] = {IDS_SETTINGS_AUTOFILL_AND_PASSWORDS};
constexpr int kPaymentsBreadcrumbs[] = {IDS_SETTINGS_AUTOFILL_AND_PASSWORDS,
                                        IDS_AUTOFILL_PAYMENTS_TITLE};
constexpr int kContactInfoBreadcrumbs[] = {IDS_SETTINGS_AUTOFILL_AND_PASSWORDS,
                                           IDS_AUTOFILL_CONTACT_INFO_TITLE};
constexpr int kIdentityDocsBreadcrumbs[] = {IDS_SETTINGS_AUTOFILL_AND_PASSWORDS,
                                            IDS_AUTOFILL_IDENTITY_DOCS_TITLE};
constexpr int kTravelBreadcrumbs[] = {IDS_SETTINGS_AUTOFILL_AND_PASSWORDS,
                                      IDS_AUTOFILL_TRAVEL_TITLE};
constexpr int kDealsAndRewardsBreadcrumbs[] = {
    IDS_SETTINGS_AUTOFILL_AND_PASSWORDS, IDS_AUTOFILL_DEALS_AND_REWARDS_TITLE};
constexpr int kShoppingBreadcrumbs[] = {IDS_SETTINGS_AUTOFILL_AND_PASSWORDS,
                                        IDS_AUTOFILL_SHOPPING_TITLE};
constexpr int kEnhancedAutofillBreadcrumbs[] = {
    IDS_SETTINGS_AUTOFILL_AND_PASSWORDS,
    IDS_AUTOFILL_PERSONAL_CONTEXT_SETTINGS_TITLE};

}  // namespace

AutofillSection::AutofillSection(SettingsSearchRegistry* registry,
                                 Profile* profile)
    : SettingsSection(registry) {
  CHECK(profile);
  RegisterSearchItems(profile);
}

AutofillSection::~AutofillSection() = default;

void AutofillSection::RegisterSearchItems(Profile* profile) {
  // Mirrors page_visibility.ts: guests don't get the Autofill and passwords
  // page on any platform.
  if (settings_utils::IsGuest(profile)) {
    return;
  }

  Page(registry(), chrome::kAutofillSubPage, /*breadcrumb_ids=*/{})
      .Add(SettingId::kAutofill, IDS_SETTINGS_AUTOFILL_AND_PASSWORDS);

  Page autofill(registry(), chrome::kAutofillSubPage, kAutofillBreadcrumbs);
  autofill.Add(SettingId::kPasswordManager, IDS_PASSWORD_MANAGER_BRAND_NAME,
               IDS_SETTINGS_TAG_PASSWORD_MANAGER);
  autofill.AddLink(SettingId::kPayments, chrome::kPaymentsSubPage,
                   IDS_AUTOFILL_PAYMENTS_TITLE, IDS_SETTINGS_TAG_PAYMENTS);
  // Uses the /contactInfo subpage title (`contactInfoTitle`); the
  // autofill_page_v2 row label ("Addresses") is covered by
  // IDS_SETTINGS_TAG_CONTACT_INFO.
  autofill.AddLink(SettingId::kContactInfo, chrome::kContactInfoSubPage,
                   IDS_AUTOFILL_CONTACT_INFO_TITLE,
                   IDS_SETTINGS_TAG_CONTACT_INFO);
  autofill.AddLink(SettingId::kIdentityDocs, chrome::kIdentityDocsSubPage,
                   IDS_AUTOFILL_IDENTITY_DOCS_TITLE,
                   IDS_SETTINGS_TAG_IDENTITY_DOCS);
  autofill.AddLink(SettingId::kTravel, chrome::kTravelSubPage,
                   IDS_AUTOFILL_TRAVEL_TITLE, IDS_SETTINGS_TAG_TRAVEL);
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  // Mirrors routes.PASSKEYS in route.ts: /passkeys is a Win/Mac child route
  // with no entry row on /autofill, so this item is its search entry point.
  autofill.AddLink(SettingId::kPasskeys, chrome::kPasskeysSubPage,
                   IDS_AUTOFILL_MANAGE_PASSKEYS_TITLE,
                   IDS_SETTINGS_TAG_PASSKEYS);
#endif
  autofill.Add(SettingId::kAutofillSettings,
               IDS_SETTINGS_YOUR_SAVED_INFO_AUTOFILL_SETTINGS_LABEL,
               IDS_SETTINGS_TAG_AUTOFILL_SETTINGS);
  // Mirrors loadTimeData "autofillAiPageTitle".
  autofill.Add(SettingId::kSmarterFormUnderstanding,
               base::FeatureList::IsEnabled(
                   autofill::features::kAutofillAiOnlineModelToggleNewTitle)
                   ? IDS_SETTINGS_AUTOFILL_AI_PAGE_TITLE_V2
                   : IDS_SETTINGS_AUTOFILL_AI_PAGE_TITLE);
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_CHROMEOS)
  // Mirrors loadTimeData "autofillAiReauthOnViewingSensitiveDataEnabled".
  if (base::FeatureList::IsEnabled(
          autofill::features::kAutofillAiReauthRequired)) {
    autofill.Add(SettingId::kAutofillSensitiveInfoReauth,
                 IDS_SETTINGS_AUTOFILL_AI_AUTHENTICATION_TOGGLE_TITLE);
  }
#endif
  // Mirrors loadTimeData "isUserEligibleForWalletablePassDetection".
  if (settings_utils::IsUserEligibleForWalletablePassDetection(profile)) {
    autofill.Add(SettingId::kWalletablePassDetection,
                 IDS_SETTINGS_WALLETABLE_PASS_DETECTION_TOGGLE_LABEL);
  }
  autofill.Add(SettingId::kGoogleWallet, IDS_AUTOFILL_GOOGLE_WALLET_TITLE,
               IDS_SETTINGS_TAG_GOOGLE_WALLET);

  Page payments(registry(), chrome::kPaymentsSubPage, kPaymentsBreadcrumbs);
  payments.Add(SettingId::kSaveAndFillPaymentMethods,
               IDS_AUTOFILL_ENABLE_CREDIT_CARDS_TOGGLE_LABEL);
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_CHROMEOS)
  // Mirrors loadTimeData "mandatoryReauthFeatureFlagEnabled".
  payments.Add(
      SettingId::kPaymentMethodsReauth,
      IDS_AUTOFILL_SETTINGS_PAGE_ENABLE_PAYMENT_METHOD_MANDATORY_REAUTH_LABEL);
#endif
  // loadTimeData "cvcStorageAvailable" is unconditionally true.
  payments.Add(SettingId::kSaveSecurityCodes,
               IDS_AUTOFILL_SETTINGS_PAGE_ENABLE_CVC_STORAGE_LABEL);
  payments.Add(SettingId::kCardBenefits,
               IDS_AUTOFILL_SETTINGS_PAGE_CARD_BENEFITS_LABEL);
  // Mirrors loadTimeData "shouldShowPayOverTimeSettings".
  if (settings_utils::ShouldShowPayOverTimeSettings(profile)) {
    payments.Add(SettingId::kPayLater, IDS_AUTOFILL_BNPL_SETTINGS_LABEL);
  }
  payments.Add(SettingId::kCanMakePayment,
               IDS_SETTINGS_CAN_MAKE_PAYMENT_TOGGLE_LABEL);
  payments.Add(SettingId::kPaymentMethods, IDS_AUTOFILL_PAYMENT_METHODS,
               IDS_SETTINGS_TAG_PAYMENT_METHODS);

  Page contact_info(registry(), chrome::kContactInfoSubPage,
                    kContactInfoBreadcrumbs);
  contact_info.Add(SettingId::kSaveAndFillAddresses,
                   IDS_AUTOFILL_ENABLE_PROFILES_TOGGLE_LABEL);
  // Mirrors loadTimeData "autofillGmailOtpFillingEnabled" in settings_ui.cc,
  // computeShowGmailOtpFillingToggle_() (`accountInfo_`) in
  // contact_info_page.ts, and AddressDataManager::GetPrimaryAccountInfo()
  // (`ConsentLevel::kSignin`).
  if (settings_utils::IsAutofillGmailOtpFillingEnabled()) {
    signin::IdentityManager* identity_manager =
        IdentityManagerFactory::GetForProfile(profile->GetOriginalProfile());
    CHECK(identity_manager);
    identity_manager_observation_.Observe(identity_manager);
    UpdateGmailOtpFillingItem();
  }
  contact_info.Add(SettingId::kAddresses, IDS_AUTOFILL_ADDRESSES,
                   IDS_SETTINGS_TAG_ADDRESSES);
  // Mirrors loadTimeData "emailVerificationProtocolEnabled".
  if (base::FeatureList::IsEnabled(features::kEmailVerificationProtocol)) {
    contact_info.Add(SettingId::kEmailVerification,
                     IDS_AUTOFILL_SETTINGS_EMAIL_VERIFICATION_LABEL);
  }

  Page identity_docs(registry(), chrome::kIdentityDocsSubPage,
                     kIdentityDocsBreadcrumbs);
  identity_docs.Add(SettingId::kSaveAndFillIdentityDocs,
                    IDS_AUTOFILL_IDENTITY_DOCS_OPT_IN_TOGGLE_LABEL);

  Page travel(registry(), chrome::kTravelSubPage, kTravelBreadcrumbs);
  travel.Add(SettingId::kSaveAndFillTravelInfo,
             IDS_AUTOFILL_TRAVEL_OPT_IN_TOGGLE_LABEL);

  // Mirrors loadTimeData "offersAndLoyaltyCardsSettingsEnabled".
  if (base::FeatureList::IsEnabled(
          autofill::features::kAutofillEnableOffersAndLoyaltyCardsSettings)) {
    autofill.AddLink(SettingId::kDealsAndRewards,
                     chrome::kOffersAndLoyaltyCardsSubPage,
                     IDS_AUTOFILL_DEALS_AND_REWARDS_TITLE);
    Page deals_and_rewards(registry(), chrome::kOffersAndLoyaltyCardsSubPage,
                           kDealsAndRewardsBreadcrumbs);
    deals_and_rewards.Add(SettingId::kFillDealsAndRewards,
                          IDS_AUTOFILL_DEALS_AND_REWARDS_OPT_IN_TOGGLE_LABEL);
    deals_and_rewards.Add(SettingId::kLoyaltyCards,
                          IDS_AUTOFILL_LOYALTY_CARDS_SUBMENU_TITLE,
                          IDS_SETTINGS_TAG_LOYALTY_CARDS);
  }

  // Mirrors loadTimeData "shoppingIntegrationEnabled".
  if (settings_utils::IsShoppingIntegrationEnabled()) {
    autofill.AddLink(SettingId::kShopping, chrome::kShoppingSubPage,
                     IDS_AUTOFILL_SHOPPING_TITLE, IDS_SETTINGS_TAG_SHOPPING);
    Page shopping(registry(), chrome::kShoppingSubPage, kShoppingBreadcrumbs);
    shopping.Add(SettingId::kFillShoppingInfo,
                 IDS_AUTOFILL_SHOPPING_OPT_IN_TOGGLE_LABEL);
  }

  // Mirrors loadTimeData "showSuggestionsFromGeminiSettings".
  if (autofill::ShouldShowPersonalContextAutofillSetting(profile)) {
    autofill.AddLink(SettingId::kEnhancedAutofill,
                     chrome::kSuggestionsFromGeminiSubPage,
                     IDS_AUTOFILL_PERSONAL_CONTEXT_SETTINGS_TITLE,
                     IDS_SETTINGS_TAG_SUGGESTIONS_FROM_GEMINI);
    Page enhanced_autofill(registry(), chrome::kSuggestionsFromGeminiSubPage,
                           kEnhancedAutofillBreadcrumbs);
    enhanced_autofill.Add(SettingId::kFindAndFillWithGemini,
                          IDS_AUTOFILL_PERSONAL_CONTEXT_SETTINGS_TOGGLE_TITLE);
    enhanced_autofill.Add(
        SettingId::kManageConnectedApps,
        IDS_AUTOFILL_PERSONAL_CONTEXT_SETTINGS_MANAGE_CONNECTED_APPS_TITLE);
  }
}

void AutofillSection::UpdateGmailOtpFillingItem() {
  signin::IdentityManager* identity_manager =
      identity_manager_observation_.GetSource();
  CHECK(identity_manager);
  // LINT.IfChange(ShowGmailOtpFillingToggle)
  // Feature-flag gate ("autofillGmailOtpFillingEnabled") is checked in
  // RegisterSearchItems() before observing IdentityManager.
  const bool shown =
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin);
  // LINT.ThenChange(//chrome/browser/resources/settings/autofill_page/contact_info/contact_info_page.ts:ShowGmailOtpFillingToggle)
  if (shown == gmail_otp_filling_shown_) {
    return;
  }
  gmail_otp_filling_shown_ = shown;
  if (!shown) {
    registry()->RemoveItem(SettingId::kGmailOtpFilling);
    return;
  }
  Page(registry(), chrome::kContactInfoSubPage, kContactInfoBreadcrumbs)
      .Add(SettingId::kGmailOtpFilling,
           IDS_AUTOFILL_GMAIL_OTP_FILLING_TOGGLE_TITLE);
}

void AutofillSection::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  UpdateGmailOtpFillingItem();
}

void AutofillSection::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  identity_manager_observation_.Reset();
}

}  // namespace settings_search
