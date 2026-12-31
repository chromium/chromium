// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/coordinator/gemini_confirmation_card_view_provider.h"

#import "base/apple/foundation_util.h"
#import "ios/chrome/browser/intelligence/actor/ui/actuation_task_card_view.h"
#import "ios/chrome/browser/intelligence/actor/ui/markdown_formatter.h"
#import "ios/chrome/browser/intelligence/bwg/model/bwg_link_opening_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_block_data_types.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_browser_actuation_confirmation_card.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_confirmation_card_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "ui/base/l10n/l10n_util_mac.h"

namespace {

// Point size of the card's header icon.
constexpr CGFloat kHeaderIconPointSize = 16;

// Space between the sensitive sites warning and the disclaimer below it.
constexpr CGFloat kWarningSpacing = 2;

// Opacities of the card's blue background gradient at its start and end.
constexpr CGFloat kBackgroundGradientStartAlpha = 0.15;
constexpr CGFloat kBackgroundGradientEndAlpha = 0.02;

// Returns the card's footnote text: a generic disclaimer with an additional
// warning prefix if the plan includes visiting sensitive sites.
NSAttributedString* FootnoteForCard(
    id<GeminiBrowserActuationConfirmationCard> card) {
  NSMutableAttributedString* footnote = [[NSMutableAttributedString alloc]
      initWithString:l10n_util::GetNSString(
                         IDS_IOS_GEMINI_CONFIRMATION_CARD_DISCLAIMER)];
  if (card.sensitiveSites.count == 0) {
    return footnote;
  }

  UIFont* footnote_font =
      [UIFont preferredFontForTextStyle:UIFontTextStyleFootnote];
  UIFontDescriptor* warning_descriptor = [footnote_font.fontDescriptor
      fontDescriptorWithSymbolicTraits:UIFontDescriptorTraitBold];
  UIFont* warning_font =
      warning_descriptor ? [UIFont fontWithDescriptor:warning_descriptor size:0]
                         : footnote_font;
  NSMutableParagraphStyle* warning_style =
      [[NSMutableParagraphStyle alloc] init];
  warning_style.paragraphSpacing = kWarningSpacing;
  NSString* warning = [l10n_util::GetNSString(
      IDS_IOS_GEMINI_CONFIRMATION_CARD_SENSITIVE_SITES_WARNING)
      stringByAppendingString:@"\n"];
  [footnote insertAttributedString:[[NSAttributedString alloc]
                                       initWithString:warning
                                           attributes:@{
                                             NSFontAttributeName : warning_font,
                                             NSParagraphStyleAttributeName :
                                                 warning_style,
                                           }]
                           atIndex:0];
  return footnote;
}

// Returns the confirmation card `block` carries, or nil if it carries none.
id<GeminiBrowserActuationConfirmationCard> CardForBlock(
    id<GeminiBlockNode> block) {
  if (![block conformsToProtocol:
                  @protocol(GeminiBrowserActuationConfirmationCardBlockNode)]) {
    return nil;
  }
  return static_cast<id<GeminiBrowserActuationConfirmationCardBlockNode>>(block)
      .browserActuationConfirmationCard;
}

// Returns whether `first` and `second` are equal strings or both nil.
bool StringsEqualOrBothNil(NSString* first, NSString* second) {
  return first == second || [first isEqualToString:second];
}

}  // namespace

// Metadata displayed on a single enabled confirmation card view.
@interface GeminiConfirmationCardMetadata : NSObject

@property(nonatomic, readonly, copy) NSString* conversationID;
@property(nonatomic, readonly, copy) NSString* responseID;
@property(nonatomic, readonly, copy) NSArray<NSString*>* sensitiveSites;

- (instancetype)initWithConversationID:(NSString*)conversationID
                            responseID:(NSString*)responseID
                        sensitiveSites:(NSArray<NSString*>*)sensitiveSites
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@end

@implementation GeminiConfirmationCardMetadata

- (instancetype)initWithConversationID:(NSString*)conversationID
                            responseID:(NSString*)responseID
                        sensitiveSites:(NSArray<NSString*>*)sensitiveSites {
  self = [super init];
  if (self) {
    _conversationID = [conversationID copy];
    _responseID = [responseID copy];
    _sensitiveSites = [sensitiveSites copy];
  }
  return self;
}

@end

@interface GeminiConfirmationCardViewProvider () <ActuationTaskCardViewDelegate>
@end

@implementation GeminiConfirmationCardViewProvider {
  // Maps each enabled `ActuationTaskCardView` to the conversation ID, response
  // ID and displayed sensitive sites of that card. Weak keys avoid retaining
  // recycled or deallocated views.
  NSMapTable<ActuationTaskCardView*, GeminiConfirmationCardMetadata*>*
      _cardMetadataByView;
  // Response ID of the last task plan reported to `delegate`. A plan is
  // reported once, as its view is still updated after the user answered it.
  NSString* _lastReportedResponseID;
}

#pragma mark - NSObject

- (instancetype)init {
  self = [super init];
  if (self) {
    _cardMetadataByView = [NSMapTable weakToStrongObjectsMapTable];
  }
  return self;
}

#pragma mark - GeminiCustomUIViewProvider

- (BOOL)providesViewForBlock:(id<GeminiBlockNode>)block {
  return CardForBlock(block) != nil;
}

- (BOOL)hidesBlock:(id<GeminiBlockNode>)block {
  return NO;
}

- (UIView*)viewForBlock:(id<GeminiBlockNode>)block
                context:(id<GeminiBlockContext>)context
            reusingView:(UIView*)view {
  ActuationTaskCardView* cardView =
      base::apple::ObjCCast<ActuationTaskCardView>(view);
  if (!cardView) {
    cardView = [[ActuationTaskCardView alloc]
        initWithTitle:l10n_util::GetNSString(
                          IDS_IOS_GEMINI_CONFIRMATION_CARD_TITLE)
          buttonTitle:l10n_util::GetNSString(
                          IDS_IOS_GEMINI_CONFIRMATION_CARD_APPROVE_PLAN_BUTTON)
          collapsible:NO];
    cardView.accessibilityIdentifier =
        kGeminiConfirmationCardAccessibilityIdentifier;
    UIColor* blue = [UIColor colorNamed:kBlueColor];
    cardView.headerIcon =
        [SymbolWithPointSize(SymbolCursorArrowRays, kHeaderIconPointSize)
            imageWithTintColor:blue
                 renderingMode:UIImageRenderingModeAlwaysOriginal];
    [cardView
        setBackgroundGradientStartColor:
            [blue colorWithAlphaComponent:kBackgroundGradientStartAlpha]
                               endColor:[blue colorWithAlphaComponent:
                                                  kBackgroundGradientEndAlpha]];
  }
  id<GeminiBrowserActuationConfirmationCard> card = CardForBlock(block);
  cardView.delegate = self;
  cardView.attributedSubtitle = AttributedStringFromMarkdown(
      card.task ?: @"",
      [UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline],
      [UIColor colorNamed:kTextPrimaryColor], MarkdownLinkStyle::kTappable);
  cardView.attributedFootnote = FootnoteForCard(card);
  cardView.enabled = context.responseState == GeminiResponseState::kDone &&
                     context.latestResponse;
  if (cardView.enabled) {
    NSString* conversationID = context.conversationID;
    NSString* responseID = context.responseID;
    NSArray<NSString*>* sensitiveSites = card.sensitiveSites;
    NSArray<NSString*>* displayedSensitiveSites =
        sensitiveSites.count > 0 ? sensitiveSites : @[];
    [_cardMetadataByView
        setObject:[[GeminiConfirmationCardMetadata alloc]
                      initWithConversationID:conversationID
                                  responseID:responseID
                              sensitiveSites:displayedSensitiveSites]
           forKey:cardView];
    // Without both IDs, a plan cannot be scoped or deduplicated across renders.
    const BOOL isNewPlan =
        conversationID.length > 0 && responseID.length > 0 &&
        ![responseID isEqualToString:_lastReportedResponseID];
    if (isNewPlan) {
      _lastReportedResponseID = [responseID copy];
      [self.delegate geminiConfirmationCardViewProvider:self
                       didShowTaskPlanForConversationID:conversationID];
    }
  } else {
    [_cardMetadataByView removeObjectForKey:cardView];
  }

  return cardView;
}

#pragma mark - ActuationTaskCardViewDelegate

- (void)taskCardViewDidTapActionButton:(ActuationTaskCardView*)view {
  id<GeminiConfirmationCardDelegate> delegate = self.delegate;
  if (!view.enabled || !delegate) {
    return;
  }

  view.enabled = NO;
  GeminiConfirmationCardMetadata* metadata =
      [_cardMetadataByView objectForKey:view];
  __weak __typeof(self) weakSelf = self;
  __weak ActuationTaskCardView* weakView = view;
  [delegate geminiConfirmationCardViewProvider:self
          didRequestActorConsentWithCompletion:^(BOOL granted) {
            [weakSelf didCompleteConsentRequestForCardView:weakView
                                                  metadata:metadata
                                                   granted:granted];
          }];
}

- (void)taskCardView:(ActuationTaskCardView*)view
    didChangeCollapsedState:(BOOL)isCollapsed {
  // No-op.
}

- (void)taskCardView:(ActuationTaskCardView*)view
    didTapLinkWithURL:(NSURL*)URL {
  [self.linkOpeningHandler openURLInNewTab:URL.absoluteString];
}

#pragma mark - Private

// Starts the task described by `metadata` if the user `granted` their consent,
// or lets them tap `cardView` again otherwise. Does nothing if `cardView` no
// longer shows that task, e.g. because it was deallocated or reused.
- (void)didCompleteConsentRequestForCardView:(ActuationTaskCardView*)cardView
                                    metadata:(GeminiConfirmationCardMetadata*)
                                                 metadata
                                     granted:(BOOL)granted {
  NSString* conversationID = metadata.conversationID;
  GeminiConfirmationCardMetadata* currentMetadata =
      [_cardMetadataByView objectForKey:cardView];
  const BOOL isSameCard =
      currentMetadata &&
      StringsEqualOrBothNil(currentMetadata.conversationID, conversationID) &&
      StringsEqualOrBothNil(currentMetadata.responseID, metadata.responseID);
  if (!isSameCard) {
    return;
  }

  cardView.enabled = !granted;
  if (!granted) {
    return;
  }

  [_cardMetadataByView removeObjectForKey:cardView];
  [self.delegate didConfirmTaskCardForConversationID:conversationID
                                      sensitiveSites:metadata.sensitiveSites];
  ios::provider::UpdatePromptAction(
      gemini::InputType::kActuationConfirmationCard,
      l10n_util::GetNSString(
          IDS_IOS_GEMINI_CONFIRMATION_CARD_START_TASK_PROMPT),
      /*should_auto_submit=*/true);
}

@end
