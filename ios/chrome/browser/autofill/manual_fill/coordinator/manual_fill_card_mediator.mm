// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/coordinator/manual_fill_card_mediator.h"

#import <optional>
#import <string>
#import <vector>

#import "base/check.h"
#import "base/containers/to_vector.h"
#import "base/functional/callback_helpers.h"
#import "base/i18n/message_formatter.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "components/autofill/core/browser/data_manager/personal_data_manager.h"
#import "components/autofill/core/browser/data_model/payments/credit_card.h"
#import "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#import "components/autofill/core/browser/payments/payments_service_url.h"
#import "components/autofill/core/browser/suggestions/payments/payments_suggestion_generator_util.h"
#import "components/autofill/core/browser/suggestions/suggestion.h"
#import "components/autofill/core/common/autofill_payments_features.h"
#import "components/autofill/ios/browser/autofill_client_ios.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "components/autofill/ios/browser/personal_data_manager_observer_bridge.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/autofill/manual_fill/model/full_card_request_result_delegate_bridge.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_credit_card+CreditCard.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_credit_card.h"
#import "ios/chrome/browser/autofill/manual_fill/model/manual_fill_injection_handler.h"
#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_constants.h"
#import "ios/chrome/browser/autofill/manual_fill/public/manual_fill_content_injector.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/card_consumer.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/card_list_delegate.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_action_cell.h"
#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_card_cell.h"
#import "ios/chrome/browser/autofill/model/manual_fill_virtual_card_cache.h"
#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/shared/ui/list_model/list_model.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_model.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/web_state.h"
#import "net/base/registry_controlled_domains/registry_controlled_domain.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "ui/base/resource/resource_bundle.h"
#import "url/gurl.h"
#import "url/origin.h"

using autofill::CreditCard;
using manual_fill::PaymentFieldType;

namespace {

// Returns the user metrics action recorded when `field_type` is tapped on a
// virtual or regular credit card.
base::UserMetricsAction ActionForFieldType(ManualFillCardFieldType field_type,
                                           bool is_virtual_card) {
  switch (field_type) {
    case ManualFillCardFieldType::kCardNumber:
      return is_virtual_card
                 ? base::UserMetricsAction(
                       "ManualFallback_VirtualCard_SelectCardNumber")
                 : base::UserMetricsAction(
                       "ManualFallback_CreditCard_SelectCardNumber");
    case ManualFillCardFieldType::kCardholderName:
      return is_virtual_card
                 ? base::UserMetricsAction(
                       "ManualFallback_VirtualCard_SelectCardholderName")
                 : base::UserMetricsAction(
                       "ManualFallback_CreditCard_SelectCardholderName");
    case ManualFillCardFieldType::kExpirationMonth:
      return is_virtual_card
                 ? base::UserMetricsAction(
                       "ManualFallback_VirtualCard_SelectExpirationMonth")
                 : base::UserMetricsAction(
                       "ManualFallback_CreditCard_SelectExpirationMonth");
    case ManualFillCardFieldType::kExpirationYear:
      return is_virtual_card
                 ? base::UserMetricsAction(
                       "ManualFallback_VirtualCard_SelectExpirationYear")
                 : base::UserMetricsAction(
                       "ManualFallback_CreditCard_SelectExpirationYear");
    case ManualFillCardFieldType::kCVC:
      return is_virtual_card ? base::UserMetricsAction(
                                   "ManualFallback_VirtualCard_SelectCvc")
                             : base::UserMetricsAction(
                                   "ManualFallback_CreditCard_SelectCvc");
  }
}

// Returns `true` if overflow menu actions should be made available in the
// manual fill cell of a card with the given `record_type`.
bool ShouldShowMenuActionsInManualFallback(CreditCard::RecordType record_type) {
  switch (record_type) {
    case autofill::CreditCard::RecordType::kLocalCard:
    case autofill::CreditCard::RecordType::kMaskedServerCard:
      return true;
    case autofill::CreditCard::RecordType::kVirtualCard:
      return false;
    case autofill::CreditCard::RecordType::kFullServerCard:
      // Full server cards are a temporary cached state and should never be
      // being offered as a suggestion for manual fill.
      NOTREACHED();
  }
}

// Fetches the payment methods to suggest using the given
// `personal_data_manager` and dereferences them before returning them.
std::vector<CreditCard> FetchCards(
    const autofill::PersonalDataManager& personal_data_manager) {
  std::vector<const CreditCard*> fetched_cards =
      autofill::GetCreditCardsToSuggest(
          personal_data_manager.payments_data_manager());
  // Make copies of the received `fetched_cards` to not make any assumption over
  // their lifetime and make sure that the CreditCard objects stay valid
  // throughout the lifetime of this class.
  std::vector<CreditCard> cards = base::ToVector(
      fetched_cards, [](const CreditCard* card) { return *card; });

  return cards;
}

}  // namespace

@interface ManualFillCardMediator () <PersonalDataManagerObserver>
@end

@implementation ManualFillCardMediator {
  // All available credit cards.
  std::vector<CreditCard> _cards;

  // Personal data manager to be observed.
  raw_ptr<autofill::PersonalDataManager> _personalDataManager;

  // The WebState associated with this mediator.
  base::WeakPtr<web::WebState> _webState;

  // C++ to ObjC bridge for PersonalDataManagerObserver.
  std::unique_ptr<autofill::PersonalDataManagerObserverBridge>
      _personalDataManagerObserver;

  // Indicates whether to show the autofill button for the items.
  BOOL _showAutofillFormButton;
}

- (instancetype)initWithPersonalDataManager:
                    (autofill::PersonalDataManager*)personalDataManager
                     showAutofillFormButton:(BOOL)showAutofillFormButton
                                   webState:(web::WebState*)webState {
  self = [super init];
  if (self) {
    _personalDataManager = personalDataManager;
    _webState = webState ? webState->GetWeakPtr() : nullptr;
    _personalDataManagerObserver =
        std::make_unique<autofill::PersonalDataManagerObserverBridge>(
            _personalDataManager, self);
    _cards = FetchCards(*_personalDataManager);
    _showAutofillFormButton = showAutofillFormButton;
  }
  return self;
}

- (void)setConsumer:(id<ManualFillCardConsumer>)consumer {
  if (consumer == _consumer) {
    return;
  }
  _consumer = consumer;
  [self postCardsToConsumer];
  [self postActionsToConsumer];
}

- (std::optional<const CreditCard>)findCreditCardfromGUID:(NSString*)GUID {
  for (const CreditCard& card : _cards) {
    NSString* cppGUID = base::SysUTF8ToNSString(card.guid());
    if ([cppGUID isEqualToString:GUID]) {
      return card;
    }
  }
  return std::nullopt;
}

- (void)disconnect {
  _personalDataManagerObserver = nullptr;
  _personalDataManager = nullptr;
  _webState = nullptr;
  _cards.clear();
  _consumer = nil;
}

#pragma mark - PersonalDataManagerObserver

- (void)onPersonalDataChanged {
  _cards = FetchCards(*_personalDataManager);
  if (self.consumer) {
    [self postCardsToConsumer];
    [self postActionsToConsumer];
  }
}

#pragma mark - ManualFillCardCellMutator

- (void)didTapChipForCard:(ManualFillCreditCard*)card
                fieldType:(ManualFillCardFieldType)fieldType {
  CHECK(card);
  const bool isVirtualCard =
      card.recordType == CreditCard::RecordType::kVirtualCard;
  NSString* fillValue = nil;
  BOOL requiresHTTPS = NO;
  std::optional<PaymentFieldType> unmaskFieldType;

  switch (fieldType) {
    case ManualFillCardFieldType::kCardNumber:
      fillValue = card.number;
      requiresHTTPS = YES;
      if (!card.canFillDirectly) {
        unmaskFieldType = PaymentFieldType::kCardNumber;
      }
      break;
    case ManualFillCardFieldType::kCardholderName:
      fillValue = card.cardHolder;
      break;
    case ManualFillCardFieldType::kExpirationMonth:
      fillValue = card.expirationMonth;
      requiresHTTPS = isVirtualCard;
      if (isVirtualCard) {
        unmaskFieldType = PaymentFieldType::kExpirationMonth;
      }
      break;
    case ManualFillCardFieldType::kExpirationYear:
      fillValue = card.expirationYear;
      requiresHTTPS = isVirtualCard;
      if (isVirtualCard) {
        unmaskFieldType = PaymentFieldType::kExpirationYear;
      }
      break;
    case ManualFillCardFieldType::kCVC:
      fillValue = card.CVC;
      requiresHTTPS = YES;
      if (!card.canFillDirectly) {
        unmaskFieldType = PaymentFieldType::kCVC;
      }
      break;
  }

  if (requiresHTTPS &&
      ![self.contentInjector canUserInjectInPasswordField:NO
                                            requiresHTTPS:YES]) {
    return;
  }

  // Re-verify per-origin virtual card cache eligibility before handling a
  // sensitive chip on a cached virtual card, in case focus moved to a
  // different origin while the manual fill sheet stayed open.
  if (isVirtualCard && card.canFillDirectly &&
      fieldType != ManualFillCardFieldType::kCardholderName) {
    std::optional<const CreditCard> autofillCard =
        [self findCreditCardfromGUID:card.GUID];
    const CreditCard* cachedCard =
        autofillCard
            ? [self cachedUnmaskedVirtualCardForServerID:autofillCard
                                                             ->server_id()]
            : nullptr;
    if (!cachedCard) {
      [self postCardsToConsumer];
      return;
    }
    if (!unmaskFieldType.has_value()) {
      ManualFillCreditCard* cachedManualFillCard =
          [[ManualFillCreditCard alloc] initWithCreditCard:*cachedCard
                                                      icon:nil];
      if (!cachedManualFillCard.canFillDirectly) {
        [self postCardsToConsumer];
        return;
      }
      fillValue = fieldType == ManualFillCardFieldType::kCardNumber
                      ? cachedManualFillCard.number
                      : cachedManualFillCard.CVC;
    }
  }

  base::RecordAction(ActionForFieldType(fieldType, isVirtualCard));

  if (unmaskFieldType.has_value()) {
    [self.navigationDelegate requestFullCreditCard:card
                                         fieldType:*unmaskFieldType];
    return;
  }

  [self.contentInjector
      userDidPickContent:fillValue
           passwordField:NO
           requiresHTTPS:requiresHTTPS
         jumpToNextField:YES
              actionType:autofill::mojom::FieldActionType::kReplaceAll
       requiresSameFrame:YES];
}

- (void)didTapAutofillFormButtonForCard:(ManualFillCreditCard*)card
                              cellIndex:(NSInteger)cellIndex {
  CHECK(card);
  if (![self.contentInjector canUserInjectInPasswordField:NO
                                            requiresHTTPS:YES]) {
    return;
  }

  base::UmaHistogramSparse(manual_fill::kAcceptedCardSuggestionHistogram,
                           cellIndex);
  base::RecordAction(
      base::UserMetricsAction("ManualFallback_CreditCard_SuggestionAccepted"));

  FormSuggestion* suggestion = [FormSuggestion
              suggestionWithValue:nil
                       minorValue:nil
               displayDescription:nil
                             icon:nil
                             type:card.recordType ==
                                          CreditCard::RecordType::kVirtualCard
                                      ? autofill::SuggestionType::
                                            kVirtualCreditCardEntry
                                      : autofill::SuggestionType::
                                            kCreditCardEntry
                          payload:autofill::Suggestion::Guid(
                                      base::SysNSStringToUTF8(card.GUID))
      fieldByFieldFillingTypeUsed:autofill::EMPTY_TYPE
                   requiresReauth:NO
       acceptanceA11yAnnouncement:l10n_util::GetNSString(
                                      IDS_AUTOFILL_A11Y_ANNOUNCE_FILLED_FORM)];

  [self.contentInjector autofillFormWithSuggestion:suggestion
                                           atIndex:cellIndex];
}

- (void)didTapVirtualCardLearnMore {
  GURL URL = autofill::payments::GetVirtualCardEnrollmentSupportUrl();
  NSString* title = l10n_util::GetNSString(
      IDS_AUTOFILL_VIRTUAL_CARD_ENROLLMENT_LEARN_MORE_LINK_LABEL);
  [self.navigationDelegate openURL:[[CrURL alloc] initWithGURL:URL]
                         withTitle:title];
}

#pragma mark - Private

// Returns the cached unmasked virtual card for `serverID` if one is cached on
// `_webState` for the currently focused web frame's non-opaque origin.
- (const CreditCard*)cachedUnmaskedVirtualCardForServerID:
    (const std::string&)serverID {
  id<ManualFillContentInjector> contentInjector = self.contentInjector;
  // TODO(crbug.com/594339983): Remove once activeWebFrameOrigin is part of
  // ManualFillContentInjector.
  url::Origin currentOrigin =
      [contentInjector respondsToSelector:@selector(activeWebFrameOrigin)]
          ? [(id)contentInjector activeWebFrameOrigin]
          : url::Origin();
  if (!IsWebStateAndOriginSecure(_webState.get(), currentOrigin)) {
    return nullptr;
  }
  ManualFillVirtualCardCache* cache =
      ManualFillVirtualCardCache::FromWebState(_webState.get());
  if (!cache) {
    return nullptr;
  }
  return cache->GetUnmaskedCard(serverID, currentOrigin);
}

// Posts the cards to the consumer.
- (void)postCardsToConsumer {
  if (!self.consumer) {
    return;
  }

  // Holds the cards that will be presented in the UI. Can differ from
  // `self.cards` as a virtual card will be created for the cards that are
  // enrolled to have one (if any).
  std::vector<CreditCard> cardsToPresent;

  // Go through `self.cards` and create a virtual card for every card that is
  // enrolled to have one.
  for (const CreditCard& card : _cards) {
    // Virtual cards are ordered directly before their original card.
    if (card.virtual_card_enrollment_state() ==
        CreditCard::VirtualCardEnrollmentState::kEnrolled) {
      CreditCard virtualCard = CreditCard::CreateVirtualCard(card);
      if (const CreditCard* cachedCard = [self
              cachedUnmaskedVirtualCardForServerID:virtualCard.server_id()]) {
        virtualCard = *cachedCard;
        virtualCard.set_guid(card.guid());
      }
      cardsToPresent.push_back(virtualCard);
    }
    cardsToPresent.push_back(card);
  }

  int cardsToPresentCount = cardsToPresent.size();
  NSMutableArray* cardItems =
      [[NSMutableArray alloc] initWithCapacity:cardsToPresentCount];
  for (int i = 0; i < cardsToPresentCount; i++) {
    CreditCard card = cardsToPresent[i];
    NSString* cellIndexAccessibilityLabel = base::SysUTF16ToNSString(
        base::i18n::MessageFormatter::FormatWithNamedArgs(
            l10n_util::GetStringUTF16(
                IDS_IOS_MANUAL_FALLBACK_PAYMENT_CELL_INDEX),
            "count", cardsToPresentCount, "position", i + 1));

    [cardItems addObject:[self createManualFillCardItemForCard:card
                                                     cellIndex:i
                                   cellIndexAccessibilityLabel:
                                       cellIndexAccessibilityLabel]];
  }

  [self.consumer presentCards:cardItems];
}

// Creates a ManualFillCardItem for the given `card`.
- (ManualFillCardItem*)createManualFillCardItemForCard:(CreditCard)card
                                             cellIndex:(NSInteger)cellIndex
                           cellIndexAccessibilityLabel:
                               (NSString*)cellIndexAccessibilityLabel {
  ManualFillCreditCard* manualFillCreditCard = [[ManualFillCreditCard alloc]
      initWithCreditCard:card
                    icon:[self iconForCreditCard:card]];
  NSArray<UIAction*>* menuActions =
      ShouldShowMenuActionsInManualFallback(card.record_type())
          ? [self createMenuActionsForCard:card]
          : @[];

  return
      [[ManualFillCardItem alloc] initWithCreditCard:manualFillCreditCard
                                             mutator:self
                                         menuActions:menuActions
                                           cellIndex:cellIndex
                         cellIndexAccessibilityLabel:cellIndexAccessibilityLabel
                              showAutofillFormButton:_showAutofillFormButton];
}

- (void)postActionsToConsumer {
  if (!self.consumer) {
    return;
  }
  NSString* manageCreditCardsTitle =
      l10n_util::GetNSString(IDS_IOS_MANUAL_FALLBACK_MANAGE_CREDIT_CARDS);
  __weak __typeof(self) weakSelf = self;
  ManualFillActionItem* manageCreditCardsItem = [[ManualFillActionItem alloc]
      initWithTitle:manageCreditCardsTitle
             action:^{
               base::RecordAction(base::UserMetricsAction(
                   "ManualFallback_CreditCard_OpenManageCreditCard"));
               [weakSelf.navigationDelegate openCardSettings];
             }];
  manageCreditCardsItem.accessibilityIdentifier =
      manual_fill::kManagePaymentMethodsAccessibilityIdentifier;

  NSString* addCreditCardsTitle =
      l10n_util::GetNSString(IDS_IOS_MANUAL_FALLBACK_ADD_PAYMENT_METHOD);

  ManualFillActionItem* addCreditCardsItem = [[ManualFillActionItem alloc]
      initWithTitle:addCreditCardsTitle
             action:^{
               base::RecordAction(base::UserMetricsAction(
                   "ManualFallback_CreditCard_OpenAddCreditCard"));
               [weakSelf.navigationDelegate openAddCreditCard];
             }];
  addCreditCardsItem.accessibilityIdentifier =
      manual_fill::kAddPaymentMethodAccessibilityIdentifier;
  [self.consumer presentActions:@[ addCreditCardsItem, manageCreditCardsItem ]];
}

// Creates an "Edit" and a "Show Details" UIAction to be used with a UIMenu.
- (NSArray<UIAction*>*)createMenuActionsForCard:(CreditCard)card {
  ActionFactory* actionFactory = [[ActionFactory alloc]
      initWithScenario:
          kMenuScenarioHistogramAutofillManualFallbackPaymentEntry];

  __weak __typeof(self) weakSelf = self;
  auto editActionCallback = base::BindOnce(
      [](__weak __typeof(self) weak_self, CreditCard card) {
        [weak_self openCardDetails:std::move(card) inEditMode:YES];
      },
      weakSelf, card);
  UIAction* editAction =
      [actionFactory actionToEditWithBlock:base::CallbackToBlock(
                                               std::move(editActionCallback))];

  auto showDetailsActionCallback = base::BindOnce(
      [](__weak __typeof(self) weak_self, CreditCard card) {
        [weak_self openCardDetails:std::move(card) inEditMode:NO];
      },
      weakSelf, std::move(card));
  UIAction* showDetailsAction = [actionFactory
      actionToShowDetailsWithBlock:base::CallbackToBlock(
                                       std::move(showDetailsActionCallback))];

  return @[ editAction, showDetailsAction ];
}

// Requests the `navigationDelegate` to open the details of the given `card`.
// `editMode` indicates whether the details should be opened in edit mode.
- (void)openCardDetails:(CreditCard)card inEditMode:(BOOL)editMode {
  base::RecordAction(base::UserMetricsAction(
      editMode ? "ManualFallback_CreditCard_OverflowMenu_Edit"
               : "ManualFallback_CreditCard_OverflowMenu_ShowDetails"));

  [self.navigationDelegate openCardDetails:std::move(card) inEditMode:editMode];
}

// Returns the icon associated with the provided credit card.
- (UIImage*)iconForCreditCard:(const CreditCard&)creditCard {
  // Check if custom card art is available.
  GURL cardArtURL =
      _personalDataManager->payments_data_manager().GetCardArtURL(creditCard);
  if (!cardArtURL.is_empty() && cardArtURL.is_valid()) {
    if (const gfx::Image* const image =
            _personalDataManager->payments_data_manager()
                .GetCachedCardArtImageForUrl(cardArtURL)) {
      return image->ToUIImage();
    }
  }

  // Otherwise, try to get the default card icon
  autofill::Suggestion::Icon icon = creditCard.CardIconForAutofillSuggestion();
  return icon == autofill::Suggestion::Icon::kNoIcon
             ? nil
             : ui::ResourceBundle::GetSharedInstance()
                   .GetNativeImageNamed(
                       autofill::CreditCard::IconResourceId(icon))
                   .ToUIImage();
}

#pragma mark - FullCardRequestResultDelegateObserving

- (void)onFullCardRequestSucceeded:(const CreditCard&)card
                         fieldType:(manual_fill::PaymentFieldType)fieldType
                       forWebState:(web::WebState*)webState {
  // Credit card are not shown as 'Secure'.
  ManualFillCreditCard* manualFillCreditCard = [[ManualFillCreditCard alloc]
      initWithCreditCard:card
                    icon:[self iconForCreditCard:card]];
  NSString* fillValue;
  switch (fieldType) {
    case PaymentFieldType::kCardNumber:
      fillValue = manualFillCreditCard.number;
      break;
    case PaymentFieldType::kExpirationMonth:
      fillValue = manualFillCreditCard.expirationMonth;
      break;
    case PaymentFieldType::kExpirationYear:
      fillValue = manualFillCreditCard.expirationYear;
      break;
    case PaymentFieldType::kCVC:
      fillValue = manualFillCreditCard.CVC;
      break;
  }
  // The progress dialog must be dismissed before processing the fill value.
  // Otherwise, the subsequent focus shift may trigger a month or year
  // dropdown while the dialog is still active, resulting in multiple
  // overlapping UI elements and therefore a UI hangs.
  auto* client = autofill::AutofillClientIOS::FromWebState(webState);
  CHECK(client);
  auto* paymentsClient = client->GetPaymentsAutofillClient();
  CHECK(paymentsClient);
  paymentsClient->CloseAutofillProgressDialog(
      /*show_confirmation_before_closing=*/false,
      /*no_interactive_authentication_callback=*/base::DoNothing());

  // Re-trigger the manual fallback menu now that the progress dialog is closed.
  // This prevents the menu from disappearing if the dialog dismissal caused it
  // to hide.
  [self.navigationDelegate cardSelectionFinished];

  // Don't replace the locked card with the unlocked one, so the user will
  // have to unlock it again, if needed.
  [self.contentInjector
      userDidPickContent:fillValue
           passwordField:NO
           requiresHTTPS:YES
         jumpToNextField:YES
              actionType:autofill::mojom::FieldActionType::kReplaceAll
       requiresSameFrame:YES];
}

@end
