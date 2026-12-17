// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/autofill_section.h"

#include "base/check.h"
#include "base/feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/autofill/core/common/autofill_features.h"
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
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  // Mirrors routes.PASSKEYS in route.ts: /passkeys is a Win/Mac child route
  // with no entry row on /autofill, so this item is its search entry point.
  autofill.AddLink(SettingId::kPasskeys, chrome::kPasskeysSubPage,
                   IDS_AUTOFILL_MANAGE_PASSKEYS_TITLE,
                   IDS_SETTINGS_TAG_PASSKEYS);
#endif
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
  payments.Add(SettingId::kCanMakePayment,
               IDS_SETTINGS_CAN_MAKE_PAYMENT_TOGGLE_LABEL);

  Page contact_info(registry(), chrome::kContactInfoSubPage,
                    kContactInfoBreadcrumbs);
  contact_info.Add(SettingId::kSaveAndFillAddresses,
                   IDS_AUTOFILL_ENABLE_PROFILES_TOGGLE_LABEL);
  // Mirrors loadTimeData "emailVerificationProtocolEnabled".
  if (base::FeatureList::IsEnabled(features::kEmailVerificationProtocol)) {
    contact_info.Add(SettingId::kEmailVerification,
                     IDS_AUTOFILL_SETTINGS_EMAIL_VERIFICATION_LABEL);
  }
}

}  // namespace settings_search
