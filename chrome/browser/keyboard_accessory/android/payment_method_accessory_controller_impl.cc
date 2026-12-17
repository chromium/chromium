// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/keyboard_accessory/android/payment_method_accessory_controller_impl.h"

#include <algorithm>
#include <iterator>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/containers/to_vector.h"
#include "base/debug/dump_without_crashing.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/trace_event/trace_event.h"
#include "chrome/browser/android/preferences/autofill/settings_navigation_helper.h"
#include "chrome/browser/autofill/android/autofill_fallback_surface_launcher.h"
#include "chrome/browser/keyboard_accessory/android/manual_filling_utils.h"
#include "chrome/browser/vr/vr_tab_helper.h"
#include "components/autofill/content/browser/content_autofill_client.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/data_manager/valuables/valuables_data_manager.h"
#include "components/autofill/core/browser/data_model/payments/bnpl_issuer.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/data_model/payments/iban.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/form_structure.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#include "components/autofill/core/browser/foundations/scoped_autofill_managers_observation.h"
#include "components/autofill/core/browser/payments/constants.h"
#include "components/autofill/core/browser/payments/iban_access_manager.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/autofill/core/browser/suggestions/payments/payments_suggestion_generator_util.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/render_frame_host.h"
#include "ui/base/l10n/l10n_util.h"

namespace autofill {

namespace {

// Return the card art url to displayed in the autofill suggestions. The card
// art is only supported for Capital One virtual cards. For other cards, we show
// the default network icon.
GURL GetCardArtUrl(const CreditCard& card) {
  return card.record_type() == CreditCard::RecordType::kVirtualCard &&
                 card.card_art_url().spec() == kCapitalOneCardArtUrl
             ? card.card_art_url()
             : GURL();
}

std::u16string GetTitle(bool has_suggestions) {
  return has_suggestions
             ? std::u16string()
             : l10n_util::GetStringUTF16(
                   IDS_MANUAL_FILLING_CREDIT_CARD_SHEET_EMPTY_MESSAGE);
}

void AddSimpleField(std::u16string data,
                    UserInfo* user_info,
                    AccessorySuggestionType suggestion_type,
                    bool enabled) {
  user_info->add_field(AccessorySheetField::Builder()
                           .SetSuggestionType(suggestion_type)
                           .SetDisplayText(std::move(data))
                           .SetSelectable(enabled)
                           .Build());
}

void AddCardDetailsToUserInfo(const CreditCard& card,
                              UserInfo* user_info,
                              std::u16string cvc,
                              bool enabled) {
  if (card.HasValidExpirationDate()) {
    AddSimpleField(card.Expiration2DigitMonthAsString(), user_info,
                   AccessorySuggestionType::kCreditCardExpirationMonth,
                   enabled);
    AddSimpleField(card.Expiration4DigitYearAsString(), user_info,
                   AccessorySuggestionType::kCreditCardExpirationYear, enabled);
  } else {
    AddSimpleField(std::u16string(), user_info,
                   AccessorySuggestionType::kCreditCardExpirationMonth,
                   enabled);
    AddSimpleField(std::u16string(), user_info,
                   AccessorySuggestionType::kCreditCardExpirationYear, enabled);
  }

  if (card.HasNameOnCard()) {
    AddSimpleField(card.GetRawInfo(CREDIT_CARD_NAME_FULL), user_info,
                   AccessorySuggestionType::kCreditCardNameFull, enabled);
  } else {
    AddSimpleField(std::u16string(), user_info,
                   AccessorySuggestionType::kCreditCardNameFull, enabled);
  }
  AddSimpleField(cvc, user_info, AccessorySuggestionType::kCreditCardCvc,
                 enabled);
}

UserInfo CreateCardUserInfo(const CreditCard& card,
                            std::u16string display_text,
                            std::u16string text_to_fill,
                            std::string id,
                            std::u16string cvc,
                            bool enabled) {
  UserInfo user_info(card.is_bnpl_card() ? card.issuer_id() : card.network(),
                     GetCardArtUrl(card));
  std::u16string a11y_description = base::StrCat({
      text_to_fill.empty() ? display_text : text_to_fill,
      u" ",
      card.is_bnpl_card() ? card.CardNameForAutofillDisplay()
                          : card.NetworkForDisplay(),
  });
  user_info.add_field(
      AccessorySheetField::Builder()
          .SetSuggestionType(AccessorySuggestionType::kCreditCardNumber)
          .SetDisplayText(std::move(display_text))
          .SetTextToFill(std::move(text_to_fill))
          .SetA11yDescription(std::move(a11y_description))
          .SetId(std::move(id))
          .SetSelectable(enabled)
          .Build());
  AddCardDetailsToUserInfo(card, &user_info, std::move(cvc), enabled);

  return user_info;
}

UserInfo TranslateCard(const CreditCard* data, bool enabled) {
  CHECK(data);
  // The `text_to_fill` field is set to an empty string as we're populating the
  // `id` of the `AccessorySheetField` which would be used to determine the type
  // of the card and fill the form accordingly.
  return CreateCardUserInfo(*data, data->CardIdentifierStringForManualFilling(),
                            /*text_to_fill=*/std::u16string(), data->guid(),
                            /*cvc=*/std::u16string(), enabled);
}

UserInfo TranslateCachedCard(const CachedServerCardInfo* data, bool enabled) {
  CHECK(data);
  const CreditCard& card = data->card;
  return CreateCardUserInfo(card, card.FullDigitsForDisplay(),
                            card.GetRawInfo(CREDIT_CARD_NUMBER),
                            /*id=*/std::string(), data->cvc, enabled);
}

bool ShouldCreateVirtualCard(const CreditCard* card) {
  return card->virtual_card_enrollment_state() ==
         CreditCard::VirtualCardEnrollmentState::kEnrolled;
}

const CreditCard* UnwrapCardOrVirtualCard(
    const std::variant<const CreditCard*, std::unique_ptr<CreditCard>>& card) {
  if (std::holds_alternative<std::unique_ptr<CreditCard>>(card)) {
    return std::get<std::unique_ptr<CreditCard>>(card).get();
  }
  CHECK(std::holds_alternative<const CreditCard*>(card),
        base::NotFatalUntil::M161);
  return std::get<const CreditCard*>(card);
}

PromoCodeInfo TranslateOffer(const AutofillOfferData* data) {
  CHECK(data, base::NotFatalUntil::M161);
  CHECK(!data->promo_code().empty(), base::NotFatalUntil::M161);

  std::u16string promo_code = base::ASCIIToUTF16(data->promo_code());
  std::u16string details_text =
      base::ASCIIToUTF16(data->display_strings().value_prop_text);
  PromoCodeInfo promo_code_info(promo_code, details_text);

  return promo_code_info;
}

IbanInfo TranslateIban(const Iban& data, bool allow_filling) {
  bool is_local = data.record_type() == Iban::kLocalIban;
  std::string id_string =
      is_local ? data.guid() : base::NumberToString(data.instrument_id());
  return IbanInfo(data.GetIdentifierStringForAutofillDisplay(),
                  is_local ? data.value() : std::u16string(), id_string,
                  allow_filling);
}

bool IsIbanFillingAllowed(bool allow_filling) {
  return allow_filling ||
         !base::FeatureList::IsEnabled(
             features::kAutofillRequireSecureContextForIbanManualFilling);
}

bool ShouldBlockIdBasedFillingInInsecureContext(
    const BrowserAutofillManager& autofill_manager) {
  // Card numbers and IBANs are not selectable in insecure contexts (see
  // `GetSheetData()`). Recheck before unmasking/filling the payment method;
  // the sheet may be stale.
  return base::FeatureList::IsEnabled(
             features::kAutofillRequireSecureContextForIbanManualFilling) &&
         !autofill_manager.client().IsContextSecure();
}

struct FillingMetadata {
  FillingProduct product;
  FieldType field_type;
};

// Maps a payment sheet item's suggestion type to the filling product and field
// type passed to `BrowserAutofillManager::FillOrPreviewField()`.
// `AccessorySuggestionType` is created in the browser by `GetSheetData()` and
// round-tripped only through browser Java UI, so only types populated by
// `GetSheetData()` (payment methods and Google Wallet loyalty cards) can reach
// this controller.
FillingMetadata GetFillingMetadata(AccessorySuggestionType type) {
  switch (type) {
    case AccessorySuggestionType::kCreditCardNumber:
      return {FillingProduct::kCreditCard, CREDIT_CARD_NUMBER};
    case AccessorySuggestionType::kCreditCardExpirationMonth:
      return {FillingProduct::kCreditCard, CREDIT_CARD_EXP_MONTH};
    case AccessorySuggestionType::kCreditCardExpirationYear:
      // Matches `AddCardDetailsToUserInfo()`, which populates a 4-digit year.
      return {FillingProduct::kCreditCard, CREDIT_CARD_EXP_4_DIGIT_YEAR};
    case AccessorySuggestionType::kCreditCardNameFull:
      return {FillingProduct::kCreditCard, CREDIT_CARD_NAME_FULL};
    case AccessorySuggestionType::kCreditCardCvc:
      return {FillingProduct::kCreditCard, CREDIT_CARD_VERIFICATION_CODE};
    case AccessorySuggestionType::kIban:
      return {FillingProduct::kIban, IBAN_VALUE};
    case AccessorySuggestionType::kPromoCode:
      return {FillingProduct::kMerchantPromoCode, MERCHANT_PROMO_CODE};
    case AccessorySuggestionType::kLoyaltyCard:
      return {FillingProduct::kLoyaltyCard, LOYALTY_MEMBERSHIP_ID};
    case AccessorySuggestionType::kNameFull:
    case AccessorySuggestionType::kCompanyName:
    case AccessorySuggestionType::kAddressLine1:
    case AccessorySuggestionType::kAddressLine2:
    case AccessorySuggestionType::kZip:
    case AccessorySuggestionType::kCity:
    case AccessorySuggestionType::kState:
    case AccessorySuggestionType::kCountry:
    case AccessorySuggestionType::kPhoneNumber:
    case AccessorySuggestionType::kEmailAddress:
    case AccessorySuggestionType::kCredentialUsername:
    case AccessorySuggestionType::kCredentialPassword:
    case AccessorySuggestionType::kPasskey:
      NOTREACHED();
  }
}

}  // namespace

PaymentMethodAccessoryControllerImpl::~PaymentMethodAccessoryControllerImpl() =
    default;

void PaymentMethodAccessoryControllerImpl::RegisterFillingSourceObserver(
    FillingSourceObserver observer) {
  source_observer_ = std::move(observer);
}

std::optional<AccessorySheetData>
PaymentMethodAccessoryControllerImpl::GetSheetData() const {
  // Note that also GetAutofillManager() can return nullptr.
  const BrowserAutofillManager* autofill_manager =
      GetWebContents().GetFocusedFrame() ? GetAutofillManager() : nullptr;

  bool allow_filling =
      autofill_manager && autofill_manager->client().IsContextSecure();

  // Add the cached server cards first, so that they show up on the top of the
  // manual filling view.
  std::vector<UserInfo> info_to_add =
      base::ToVector(GetUnmaskedCreditCards(),
                     [allow_filling](const CachedServerCardInfo* data) {
                       return TranslateCachedCard(data, allow_filling);
                     });
  // Only add cards that are not present in the cache. Otherwise, we might
  // show duplicates.
  bool add_all_cards = info_to_add.empty() || !autofill_manager;
  for (const CardOrVirtualCard& card_or_virtual : GetAllCreditCards()) {
    const CreditCard* card = UnwrapCardOrVirtualCard(card_or_virtual);
    if (add_all_cards || !autofill_manager->GetCreditCardAccessManager()
                              ->IsCardPresentInUnmaskedCache(*card)) {
      info_to_add.push_back(TranslateCard(card, allow_filling));
    }
  }

  std::vector<FooterCommand> footer_commands = {FooterCommand(
      l10n_util::GetStringUTF16(
          IDS_MANUAL_FILLING_CREDIT_CARD_SHEET_ALL_ADDRESSES_LINK),
      AccessoryAction::MANAGE_CREDIT_CARDS)};
  if (!GetLoyaltyCards().empty()) {
    footer_commands.emplace_back(
        l10n_util::GetStringUTF16(
            IDS_MANUAL_FILLING_CREDIT_CARD_SHEET_ALL_LOYALTY_CARDS_LINK),
        AccessoryAction::MANAGE_LOYALTY_CARDS);
  }

  bool has_suggestions = !info_to_add.empty();

  AccessorySheetData data = CreateAccessorySheetData(
      AccessoryTabType::CREDIT_CARDS, GetTitle(has_suggestions),
      std::move(info_to_add), std::move(footer_commands));

  for (auto* offer : GetPromoCodeOffers()) {
    data.add_promo_code_info(TranslateOffer(offer));
  }

  bool iban_filling_allowed = IsIbanFillingAllowed(allow_filling);
  std::vector<Iban> ibans = GetIbans();
  for (const Iban& iban : ibans) {
    data.add_iban_info(TranslateIban(iban, iban_filling_allowed));
  }

  for (const LoyaltyCard& loyalty_card : GetLoyaltyCards()) {
    data.add_loyalty_card_info(LoyaltyCardInfo(
        loyalty_card.merchant_name(), loyalty_card.program_logo(),
        base::UTF8ToUTF16(loyalty_card.loyalty_card_number())));
  }

  if ((has_suggestions || (!ibans.empty() && !iban_filling_allowed)) &&
      !allow_filling && autofill_manager) {
    data.set_warning(
        l10n_util::GetStringUTF16(IDS_AUTOFILL_WARNING_INSECURE_CONNECTION));
  }
  return data;
}

void PaymentMethodAccessoryControllerImpl::OnFillingTriggered(
    FieldGlobalId focused_field_id,
    const AccessorySheetField& selection) {
  content::RenderFrameHost* rfh = GetWebContents().GetFocusedFrame();
  if (!rfh) {
    return;  // Without focused frame, the manager will be undefined.
  }
  if (focused_field_id.frame_token !=
      LocalFrameToken(rfh->GetFrameToken().value())) {
    return;  // The field's frame lost focus. Fill only into the focused frame.
  }
  BrowserAutofillManager* autofill_manager = GetAutofillManager();
  if (!autofill_manager) {
    // Even with a valid frame, the manager might be invalid. Log these cases to
    // check how we can recover and fail gracefully so users can retry.
    base::debug::DumpWithoutCrashing();
    return;
  }

  // IBAN field or Credit card number fields have a GUID populated to allow
  // deobfuscation before filling.
  if (selection.id().empty()) {
    const FillingMetadata metadata =
        GetFillingMetadata(selection.suggestion_type());
    FillField(*autofill_manager, focused_field_id, selection.text_to_fill(),
              metadata.product, metadata.field_type);
    return;
  }

  if (ShouldBlockIdBasedFillingInInsecureContext(*autofill_manager)) {
    return;
  }

  if (!focused_field_id) {
    return;
  }

  const FillTarget target{focused_field_id, rfh->GetLastCommittedOrigin()};
  if (FetchIfCreditCardId(selection.id(), target)) {
    return;
  }
  if (FetchIfIban(selection.id(), target)) {
    return;
  }

  // The card or IBAN may have been removed since the sheet was built. There is
  // nothing to fill then.
}

void PaymentMethodAccessoryControllerImpl::OnPasskeySelected(
    const std::vector<uint8_t>& passkey_id) {
  NOTIMPLEMENTED()
      << "Passkey support not available in credit card controller.";
}

void PaymentMethodAccessoryControllerImpl::OnOptionSelected(
    AccessoryAction selected_action) {
  switch (selected_action) {
    case AccessoryAction::MANAGE_CREDIT_CARDS:
      ShowAutofillCreditCardSettings(&GetWebContents());
      return;
    case AccessoryAction::MANAGE_LOYALTY_CARDS:
      autofill::ShowGoogleWalletPassesPage(GetWebContents());
      return;
    default:
      NOTREACHED() << "Unhandled selected action: "
                   << std::to_underlying(selected_action);
  }
}

void PaymentMethodAccessoryControllerImpl::OnToggleChanged(
    AccessoryAction toggled_action,
    bool enabled) {
  NOTREACHED() << "Unhandled toggled action: "
               << std::to_underlying(toggled_action);
}

// static
PaymentMethodAccessoryController* PaymentMethodAccessoryController::GetOrCreate(
    content::WebContents* web_contents) {
  PaymentMethodAccessoryControllerImpl::CreateForWebContents(web_contents);
  return PaymentMethodAccessoryControllerImpl::FromWebContents(web_contents);
}

// static
PaymentMethodAccessoryController* PaymentMethodAccessoryController::GetIfExisting(
    content::WebContents* web_contents) {
  return PaymentMethodAccessoryControllerImpl::FromWebContents(web_contents);
}

void PaymentMethodAccessoryControllerImpl::RefreshSuggestions() {
  TRACE_EVENT0("passwords",
               "PaymentMethodAccessoryControllerImpl::RefreshSuggestions");
  CHECK(source_observer_);
  source_observer_.Run(
      this, IsFillingSourceAvailable(
                !GetAllCreditCards().empty() || !GetPromoCodeOffers().empty() ||
                !GetIbans().empty() || !GetLoyaltyCards().empty()));
}

base::WeakPtr<PaymentMethodAccessoryController>
PaymentMethodAccessoryControllerImpl::AsWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void PaymentMethodAccessoryControllerImpl::OnPaymentsDataChanged() {
  RefreshSuggestions();
}

void PaymentMethodAccessoryControllerImpl::OnCreditCardFetched(
    const FillTarget& target,
    const CreditCard& credit_card) {
  ApplyToField(target, credit_card.number(), FillingProduct::kCreditCard,
               CREDIT_CARD_NUMBER);
}

void PaymentMethodAccessoryControllerImpl::ApplyToField(
    const FillTarget& target,
    const std::u16string& value,
    FillingProduct filling_product,
    FieldType field_type_used) {
  content::RenderFrameHost* rfh = GetWebContents().GetFocusedFrame();
  if (!rfh || !target.field_id ||
      target.field_id.frame_token !=
          LocalFrameToken(rfh->GetFrameToken().value()) ||
      target.origin != rfh->GetLastCommittedOrigin()) {
    // If the frame isn't focused anymore or shows another origin, don't
    // attempt to fill.
    return;
  }

  BrowserAutofillManager* autofill_manager = GetAutofillManager();
  if (!autofill_manager) {
    return;
  }

  FillField(*autofill_manager, target.field_id, value, filling_product,
            field_type_used);
}

void PaymentMethodAccessoryControllerImpl::FillField(
    BrowserAutofillManager& autofill_manager,
    const FieldGlobalId& field_id,
    const std::u16string& value,
    FillingProduct filling_product,
    FieldType field_type_used) {
  const FormStructure* form = autofill_manager.FindCachedFormById(field_id);
  autofill_manager.FillOrPreviewField(
      mojom::ActionPersistence::kFill, mojom::FieldActionType::kReplaceAll,
      form ? form->global_id() : FormGlobalId(), field_id, value,
      filling_product, field_type_used);
}

// static
void PaymentMethodAccessoryControllerImpl::CreateForWebContentsForTesting(
    content::WebContents* web_contents,
    PaymentsDataManager* payments_data_manager,
    ValuablesDataManager* valuables_data_manager,
    BrowserAutofillManager* af_manager) {
  DCHECK(web_contents) << "Need valid WebContents to attach controller to!";
  DCHECK(!FromWebContents(web_contents)) << "Controller already attached!";

  web_contents->SetUserData(
      UserDataKey(), base::WrapUnique(new PaymentMethodAccessoryControllerImpl(
                         web_contents, payments_data_manager,
                         valuables_data_manager, af_manager)));
}

PaymentMethodAccessoryControllerImpl::PaymentMethodAccessoryControllerImpl(
    content::WebContents* web_contents)
    : content::WebContentsUserData<PaymentMethodAccessoryControllerImpl>(
          *web_contents) {
  ContentAutofillClient* client =
      ContentAutofillClient::FromWebContents(web_contents);
  if (!client || !client->HasPersonalDataManager()) {
    return;
  }
  paydm_observation_.Observe(
      &client->GetPersonalDataManager().payments_data_manager());
  if (ValuablesDataManager* valuables_data_manager =
          client->GetValuablesDataManager()) {
    valuables_data_manager_observation_.Observe(valuables_data_manager);
  }
  autofill_managers_observation_.Observe(
      client, ScopedAutofillManagersObservation::InitializationPolicy::
                  kObservePreexistingManagers);
}

// TODO(crbug.com/481734563): Use TestContentAutofillClient for manager setup
// and initialize testing members via test api.
PaymentMethodAccessoryControllerImpl::PaymentMethodAccessoryControllerImpl(
    content::WebContents* web_contents,
    PaymentsDataManager* payments_data_manager,
    ValuablesDataManager* valuables_data_manager,
    BrowserAutofillManager* af_manager)
    : content::WebContentsUserData<PaymentMethodAccessoryControllerImpl>(
          *web_contents),
      af_manager_for_testing_(af_manager) {
  if (payments_data_manager) {
    paydm_observation_.Observe(payments_data_manager);
  }
  if (valuables_data_manager) {
    valuables_data_manager_observation_.Observe(valuables_data_manager);
  }
  if (ContentAutofillClient* client =
          ContentAutofillClient::FromWebContents(web_contents)) {
    autofill_managers_observation_.Observe(
        client, ScopedAutofillManagersObservation::InitializationPolicy::
                    kObservePreexistingManagers);
  }
}

std::vector<PaymentMethodAccessoryControllerImpl::CardOrVirtualCard>
PaymentMethodAccessoryControllerImpl::GetAllCreditCards() const {
  if (!GetWebContents().GetFocusedFrame() || !paydm()) {
    return std::vector<CardOrVirtualCard>();
  }

  std::vector<CardOrVirtualCard> cards;
  for (const CreditCard* card : GetCreditCardsToSuggest(*paydm())) {
    // If any of cards is enrolled for virtual cards and the feature is active,
    // then insert a virtual card suggestion right before the actual card.
    if (ShouldCreateVirtualCard(card)) {
      cards.push_back(CreditCard::CreateVirtualCardWithGuidSuffix(*card));
    }
    cards.push_back(card);
  }
  return cards;
}

std::vector<const CachedServerCardInfo*>
PaymentMethodAccessoryControllerImpl::GetUnmaskedCreditCards() const {
  if (!GetWebContents().GetFocusedFrame())
    return std::vector<const CachedServerCardInfo*>();
  const BrowserAutofillManager* autofill_manager = GetAutofillManager();
  if (!autofill_manager) {
    return std::vector<const CachedServerCardInfo*>();
  }
  std::vector<const CachedServerCardInfo*> unmasked_cards =
      autofill_manager->GetCreditCardAccessManager()->GetCachedUnmaskedCards();
  // Show unmasked virtual cards and card info retrieval enrolled server cards
  // in the manual filling view if they exist. All other cards are dropped.
  auto non_runtime_retrieval_card = [](const CachedServerCardInfo* card_info) {
    return card_info->card.record_type() !=
               CreditCard::RecordType::kVirtualCard &&
           card_info->card.card_info_retrieval_enrollment_state() !=
               CreditCard::CardInfoRetrievalEnrollmentState::kRetrievalEnrolled;
  };
  std::erase_if(unmasked_cards, non_runtime_retrieval_card);
  return unmasked_cards;
}

std::vector<const AutofillOfferData*>
PaymentMethodAccessoryControllerImpl::GetPromoCodeOffers() const {
  const AutofillManager* autofill_manager =
      GetWebContents().GetFocusedFrame() ? GetAutofillManager() : nullptr;
  if (!paydm() || !autofill_manager) {
    return std::vector<const AutofillOfferData*>();
  }

  return paydm()->GetActiveAutofillPromoCodeOffersForOrigin(
      autofill_manager->client().GetLastCommittedPrimaryMainFrameOrigin());
}

std::vector<Iban> PaymentMethodAccessoryControllerImpl::GetIbans() const {
  const AutofillManager* autofill_manager =
      GetWebContents().GetFocusedFrame() ? GetAutofillManager() : nullptr;
  if (!paydm() || !autofill_manager) {
    return std::vector<Iban>();
  }

  return paydm()->GetOrderedIbansToSuggest();
}

std::vector<LoyaltyCard> PaymentMethodAccessoryControllerImpl::GetLoyaltyCards()
    const {
  if (!valuables_data_manager()) {
    return {};
  }

  return valuables_data_manager()->GetLoyaltyCards();
}

const BrowserAutofillManager*
PaymentMethodAccessoryControllerImpl::GetAutofillManager() const {
  return const_cast<PaymentMethodAccessoryControllerImpl*>(this)
      ->GetAutofillManager();
}

BrowserAutofillManager*
PaymentMethodAccessoryControllerImpl::GetAutofillManager() {
  content::RenderFrameHost* rfh = GetWebContents().GetFocusedFrame();
  if (!rfh) {
    return nullptr;
  }
  if (browser_autofill_manager_) {
    return browser_autofill_manager_.get();
  }
  if (af_manager_for_testing_) {
    return af_manager_for_testing_;
  }
  ContentAutofillDriver* driver =
      ContentAutofillDriver::GetForRenderFrameHost(rfh);
  if (!driver || driver->GetAutofillClient().UsesPlatformAutofill()) {
    return nullptr;
  }
  // This cast is safe when platform autofill (WebView or 3P Autofill on
  // Android) is not used.
  return static_cast<BrowserAutofillManager*>(&driver->GetAutofillManager());
}

content::WebContents& PaymentMethodAccessoryControllerImpl::GetWebContents()
    const {
  // While a const_cast is not ideal. The Autofill API uses const in various
  // spots and the content public API doesn't have const accessors. So the const
  // cast is the lesser of two evils.
  return const_cast<content::WebContents&>(
      content::WebContentsUserData<
          PaymentMethodAccessoryControllerImpl>::GetWebContents());
}

bool PaymentMethodAccessoryControllerImpl::FetchIfCreditCardId(
    const std::string& selection_id,
    FillTarget target) {
  std::vector<CardOrVirtualCard> cards = GetAllCreditCards();
  auto card_iter =
      std::ranges::find_if(cards, [&selection_id](const auto& card_or_virtual) {
        const CreditCard* card = UnwrapCardOrVirtualCard(card_or_virtual);
        return card && card->guid() == selection_id;
      });

  if (card_iter == cards.end()) {
    return false;
  }

  // TODO(crbug.com/561395976): Propagate `require_user_confirmation` flag from
  // Java.
  GetAutofillManager()->GetCreditCardAccessManager()->FetchCreditCard(
      UnwrapCardOrVirtualCard(*card_iter),
      /*require_user_confirmation=*/false,
      base::BindOnce(&PaymentMethodAccessoryControllerImpl::OnCreditCardFetched,
                     weak_ptr_factory_.GetWeakPtr(), std::move(target)));
  return true;
}

bool PaymentMethodAccessoryControllerImpl::FetchIfIban(
    const std::string& selection_id,
    FillTarget target) {
  std::vector<Iban> ibans = GetIbans();
  auto iban_iter =
      std::ranges::find_if(ibans, [&selection_id](const Iban& available_iban) {
        if (available_iban.record_type() == Iban::kLocalIban) {
          return available_iban.guid() == selection_id;
        }
        return available_iban.record_type() == Iban::kServerIban &&
               base::NumberToString(available_iban.instrument_id()) ==
                   selection_id;
      });

  if (iban_iter == ibans.end()) {
    return false;
  }

  Suggestion::Payload payload;
  if (iban_iter->record_type() == Iban::kLocalIban) {
    payload = Suggestion::Guid(iban_iter->guid());
  } else {
    payload = Suggestion::InstrumentId(iban_iter->instrument_id());
  }

  GetAutofillManager()
      ->client()
      .GetPaymentsAutofillClient()
      ->GetIbanAccessManager()
      ->FetchValue(
          payload,
          base::BindOnce(
              [](base::WeakPtr<PaymentMethodAccessoryControllerImpl> controller,
                 const FillTarget& target,
                 base::expected<std::u16string,
                                IbanAccessManager::FailureReason> result) {
                if (controller && result.has_value()) {
                  controller->ApplyToField(target, result.value(),
                                           FillingProduct::kIban, IBAN_VALUE);
                }
              },
              weak_ptr_factory_.GetWeakPtr(), std::move(target)));
  return true;
}

void PaymentMethodAccessoryControllerImpl::OnValuablesDataChanged() {
  RefreshSuggestions();
}

void PaymentMethodAccessoryControllerImpl::OnFillOrPreviewForm(
    AutofillManager& autofill_manager,
    FormGlobalId,
    FieldGlobalId trigger_field_id,
    mojom::ActionPersistence action_persistence,
    const base::flat_set<FieldGlobalId>&,
    const base::flat_map<FieldGlobalId, DenseSet<FieldFillingSkipReason>>&,
    const FillingPayload& filling_payload) {
  if (action_persistence == mojom::ActionPersistence::kFill &&
      std::holds_alternative<const CreditCard*>(filling_payload)) {
    browser_autofill_manager_ =
        static_cast<BrowserAutofillManager*>(&autofill_manager)
            ->GetBrowserAutofillManagerWeakPtr();
  }
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(PaymentMethodAccessoryControllerImpl);

}  // namespace autofill
