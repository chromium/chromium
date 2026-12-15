// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/intervention/gemini_suggestions_intervention.h"

#import "base/check.h"
#import "base/check_op.h"
#import "base/not_fatal_until.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "components/autofill/core/browser/suggestions/suggestion_type.h"
#import "components/autofill/ios/browser/form_suggestion.h"
#import "ios/chrome/browser/intelligence/actor/tools/model/actor_form_suggestion.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data_builders.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Point size of the SF symbols of the card items.
constexpr CGFloat kIconSize = 16.0;

// Icon size for SF symbols in accessory items.
constexpr CGFloat kAccessoryIconSize = 24.0;

// Masked password field to be displayed in credential selection card.
NSString* const kMaskedPassword = @"••••••••";

// Creates an `ActuationWorklogItem` card for a non-federated credential
// `suggestion`.
ActuationWorklogItem* CardItemForNonFederatedCredential(
    ActorFormSuggestion* suggestion) {
  FormSuggestion* formSuggestion = suggestion.formSuggestion;
  NSString* username = formSuggestion.value;
  NSString* site = formSuggestion.displayDescription;
  UIImage* accessoryIcon = suggestion.icon;
  if (!accessoryIcon) {
    accessoryIcon =
        SymbolWithPointSize(SymbolGlobeAmericas, kAccessoryIconSize);
  }

  NSString* cardTitle =
      site.length > 0
          ? l10n_util::GetNSStringF(
                IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CREDENTIAL_TITLE_WITH_SITE,
                base::SysNSStringToUTF16(site))
          : l10n_util::GetNSString(
                IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CREDENTIAL_TITLE);
  NSString* cardSubtitle = l10n_util::GetNSString(
      IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CREDENTIAL_SUBTITLE);

  ActuationWorklogAccessoryItem* credentialAccessory =
      [[ActuationWorklogAccessoryItem alloc] initWithIcon:accessoryIcon
                                                    title:username ?: @""
                                                 subtitle:nil
                                               detailText:kMaskedPassword
                                               hasChevron:NO];

  return [ActuationWorklogItem
      cardItemWithTitle:cardTitle
               subtitle:cardSubtitle
                   icon:SymbolWithPointSize(SymbolPassword, kIconSize)
          accessoryItem:credentialAccessory];
}

// Creates an `ActuationWorklogItem` card for an address suggestion.
ActuationWorklogItem* CardItemForAddress(FormSuggestion* suggestion) {
  NSString* title = suggestion.value;
  NSString* description = suggestion.displayDescription;

  UIImage* accessoryIcon = nil;
  switch (suggestion.suggestionIconType) {
    case SuggestionIconType::kAccountHome:
      accessoryIcon = SymbolWithPointSize(SymbolHome, kAccessoryIconSize);
      break;
    case SuggestionIconType::kAccountWork:
      accessoryIcon = SymbolWithPointSize(SymbolWork, kAccessoryIconSize);
      break;
    case SuggestionIconType::kContact:
      accessoryIcon =
          SymbolWithPointSize(SymbolPersonCropCircle, kAccessoryIconSize);
      break;
    case SuggestionIconType::kNone:
      accessoryIcon = SymbolWithPointSize(SymbolLocation, kAccessoryIconSize);
      break;
    case SuggestionIconType::kUndoAutofill:
    case SuggestionIconType::kBackupPassword:
      NOTREACHED(base::NotFatalUntil::M165);
      break;
  }

  ActuationWorklogAccessoryItem* addressAccessory =
      [[ActuationWorklogAccessoryItem alloc]
          initWithIcon:accessoryIcon
                 title:title ?: @""
              subtitle:nil
            detailText:description.length > 0 ? description : nil
            hasChevron:NO];

  int cardTitleId =
      (suggestion.suggestionIconType == SuggestionIconType::kContact)
          ? IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CONTACT_TITLE
          : IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_ADDRESS_TITLE;

  return [ActuationWorklogItem
      cardItemWithTitle:l10n_util::GetNSString(cardTitleId)
               subtitle:nil
                   icon:nil
          accessoryItem:addressAccessory];
}

// Creates an `ActuationWorklogItem` card for a credit card suggestion.
ActuationWorklogItem* CardItemForCreditCard(FormSuggestion* suggestion) {
  NSString* title = suggestion.value;
  NSString* description = suggestion.displayDescription;

  UIImage* accessoryIcon = suggestion.icon;
  if (!accessoryIcon) {
    accessoryIcon = SymbolWithPointSize(SymbolCreditCard, kAccessoryIconSize);
  }

  NSString* cardTitle =
      l10n_util::GetNSString(IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_PAYMENT_TITLE);
  NSString* cardSubtitle = l10n_util::GetNSString(
      IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_PAYMENT_SUBTITLE);

  ActuationWorklogAccessoryItem* paymentAccessory =
      [[ActuationWorklogAccessoryItem alloc]
          initWithIcon:accessoryIcon
                 title:title ?: @""
              subtitle:nil
            detailText:description.length > 0 ? description : nil
            hasChevron:NO];

  return [ActuationWorklogItem
      cardItemWithTitle:cardTitle
               subtitle:cardSubtitle
                   icon:SymbolWithPointSize(SymbolCreditCard, kIconSize)
          accessoryItem:paymentAccessory];
}

// Creates an `ActuationWorklogItem` card for `suggestion`.
ActuationWorklogItem* CardItemForSuggestion(ActorFormSuggestion* suggestion) {
  switch (suggestion.type) {
    case autofill::SuggestionType::kPasswordEntry:
      return CardItemForNonFederatedCredential(suggestion);
    case autofill::SuggestionType::kAddressEntry:
      return CardItemForAddress(suggestion.formSuggestion);
    case autofill::SuggestionType::kCreditCardEntry:
      return CardItemForCreditCard(suggestion.formSuggestion);
    default:
      NOTREACHED(base::NotFatalUntil::M165);
      return nil;
  }
}

// Returns the label of the button filling the form of `suggestion` manually.
NSString* ManuallyEnterButtonText(ActorFormSuggestion* suggestion) {
  switch (suggestion.type) {
    case autofill::SuggestionType::kPasswordEntry:
      return l10n_util::GetNSString(
          IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_CREDENTIAL_MANUAL_FILL_BUTTON);
    case autofill::SuggestionType::kAddressEntry:
    case autofill::SuggestionType::kCreditCardEntry:
      return l10n_util::GetNSString(
          IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_MANUAL_FILL_BUTTON);
    default:
      NOTREACHED(base::NotFatalUntil::M165);
      return nil;
  }
}

}  // namespace

@implementation GeminiSuggestionsIntervention {
  ActorSuggestionSelectionCallback _callback;
  NSArray<ActorFormSuggestion*>* _suggestions;
  // Card of the first suggestion, appended when the intervention starts.
  ActuationWorklogItem* _initialCardItem;
  // Card of the selected suggestion, `nil` until started and once answered or
  // stopped.
  ActuationWorklogEntry* _suggestionsEntry;
  // Index in `_suggestions` of the suggestion resolved by the "Allow" action.
  NSInteger _selectedSuggestionIndex;
  ActuationInterventionData* _data;
}

- (instancetype)initWithSuggestions:(NSArray<ActorFormSuggestion*>*)suggestions
                           callback:(ActorSuggestionSelectionCallback)callback {
  CHECK(callback);
  CHECK_GT(suggestions.count, 0u);
  self = [super init];
  if (!self) {
    return nil;
  }
  _selectedSuggestionIndex = NSNotFound;
  ActorFormSuggestion* suggestion = suggestions.firstObject;
  CHECK(suggestion.formSuggestion, base::NotFatalUntil::M165);
  NSString* manuallyEnterButtonText = ManuallyEnterButtonText(suggestion);

  // Start loading before building `cardItem`. The update handler may run
  // synchronously on cache hits or asynchronously later; here
  // `_suggestionsEntry` is still nil so a synchronous call no-ops while
  // `suggestion.icon` is populated for `cardItem`.
  [self loadIconForSuggestion:suggestion];

  ActuationWorklogItem* cardItem = CardItemForSuggestion(suggestion);
  if (!cardItem) {
    return nil;
  }
  _initialCardItem = cardItem;
  _callback = callback;
  _suggestions = [suggestions copy];
  _selectedSuggestionIndex = 0;

  // TODO(crbug.com/571139088): Prefix the secondary button with the SF symbol
  // "hand.tap".
  ActuationInterventionAction* manualAction =
      [[ActuationInterventionAction alloc]
          initWithIdentifier:InterventionActionIdentifier::kManuallyEnter
                       title:manuallyEnterButtonText];
  ActuationInterventionAction* allowAction = [[ActuationInterventionAction
      alloc]
      initWithIdentifier:InterventionActionIdentifier::kAllow
                   title:l10n_util::GetNSString(
                             IDS_IOS_ACTOR_WORKLOG_SUGGESTIONS_ALLOW_BUTTON)];
  _data = [ActuationInterventionData
      rowItemWithActions:@[ manualAction, allowAction ]];
  return self;
}

#pragma mark - GeminiIntervention

- (void)startWithEntries:(NSMutableArray<ActuationWorklogEntry*>*)entries {
  [super startWithEntries:entries];
  // Like the other intervention entries, the card has no tool chip.
  _suggestionsEntry =
      [[ActuationWorklogEntry alloc] initWithItem:_initialCardItem chip:nil];
  [self.entries addObject:_suggestionsEntry];
}

- (ActuationInterventionData*)data {
  return _data;
}

- (NSArray<ActorFormSuggestion*>*)suggestions {
  return _suggestions;
}

- (NSInteger)selectedSuggestionIndex {
  return _selectedSuggestionIndex;
}

- (ActuationWorklogEntry*)suggestionsEntry {
  return _suggestionsEntry;
}

- (ProceduralBlock)handleAction:(ActuationInterventionAction*)action {
  ActorFormSuggestion* selectedSuggestion = nil;
  if (action.identifier == InterventionActionIdentifier::kAllow) {
    CHECK_GE(_selectedSuggestionIndex, 0);
    CHECK_LT(static_cast<NSUInteger>(_selectedSuggestionIndex),
             _suggestions.count);
    selectedSuggestion = _suggestions[_selectedSuggestionIndex];
  }
  // Answered, so the card stays in the worklog.
  _suggestionsEntry = nil;
  [self appendEntryWithItem:ActuationWorklogItemForUserResponse(action.title)];
  ActorSuggestionSelectionCallback callback = _callback;
  return ^{
    callback(actor::SuggestionSelection{.suggestion = selectedSuggestion});
  };
}

- (ProceduralBlock)handleSelectionAtIndex:(NSInteger)index {
  // While the task waits on the user, the suggestions card is the last entry.
  if (!_suggestionsEntry || self.entries.lastObject != _suggestionsEntry) {
    return nil;
  }
  CHECK_GE(index, 0);
  CHECK_LT(static_cast<NSUInteger>(index), _suggestions.count);
  // Start loading before `-replaceCardWithSuggestionAtIndex:` updates
  // `_selectedSuggestionIndex` so a cached favicon populates `suggestion.icon`
  // immediately without a synchronous callback publishing a duplicate update;
  // the handler may run either synchronously on cache hits or asynchronously
  // later.
  [self loadIconForSuggestion:_suggestions[index]];
  [self replaceCardWithSuggestionAtIndex:index];
  return nil;
}

- (void)stop {
  // Removed if unanswered, as answering clears `_suggestionsEntry`, so that the
  // card is not duplicated if the prompt is retried.
  if (_suggestionsEntry) {
    [self.entries removeObjectIdenticalTo:_suggestionsEntry];
    _suggestionsEntry = nil;
  }
  [super stop];
}

#pragma mark - Private

// Loads the icon of `suggestion`, replacing its card once loaded if it is still
// the selected suggestion.
- (void)loadIconForSuggestion:(ActorFormSuggestion*)suggestion {
  __weak __typeof(self) weakSelf = self;
  __weak ActorFormSuggestion* weakSuggestion = suggestion;
  [suggestion loadIconWithUpdateHandler:^{
    [weakSelf didUpdateIconForSuggestion:weakSuggestion];
  }];
}

// Replaces the card when `suggestion.icon` updates while `suggestion` is the
// selected suggestion of the pending intervention.
- (void)didUpdateIconForSuggestion:(ActorFormSuggestion*)suggestion {
  if (suggestion && _suggestionsEntry &&
      _selectedSuggestionIndex != NSNotFound &&
      _suggestions[_selectedSuggestionIndex] == suggestion) {
    [self replaceCardWithSuggestionAtIndex:_selectedSuggestionIndex];
  }
}

// Replaces `_suggestionsEntry` with a card built for `_suggestions[index]`,
// updates `_selectedSuggestionIndex`, and notifies the change.
- (void)replaceCardWithSuggestionAtIndex:(NSInteger)index {
  // While the task waits on the user, the suggestions card is the last entry.
  if (!_suggestionsEntry || self.entries.lastObject != _suggestionsEntry) {
    return;
  }
  CHECK_GE(index, 0);
  CHECK_LT(static_cast<NSUInteger>(index), _suggestions.count);
  ActuationWorklogItem* item = CardItemForSuggestion(_suggestions[index]);
  if (!item) {
    return;
  }
  _selectedSuggestionIndex = index;
  // Like the card it replaces, the new card has no tool chip.
  _suggestionsEntry = [[ActuationWorklogEntry alloc] initWithItem:item
                                                             chip:nil];
  self.entries[self.entries.count - 1] = _suggestionsEntry;
  if (self.changeHandler) {
    self.changeHandler();
  }
}

@end
