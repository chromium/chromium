// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_task_approval_handler.h"

#import <utility>

#import "base/check.h"
#import "base/debug/crash_logging.h"
#import "base/debug/dump_without_crashing.h"
#import "base/functional/bind.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_types.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_chat_message_data_types.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "ios/web/public/web_state.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// The user's last answer to Gemini, which may start a task.
struct UserAnswer {
  // Identifier of the WebState that was active when the user answered.
  web::WebStateID web_state_id;
  // Conversation of the card the user started a task from. Nil if they sent a
  // message instead.
  NSString* conversation_id = nil;
  // Sensitive sites displayed on that card. Only recorded when the user taps
  // it, not when it is shown or when they type a confirmation (e.g. "yes").
  std::vector<actor::HostSuffix> sensitive_sites;
  // Whether the card's message is yet to be sent. The sensitive sites are not
  // approved until then, as the message may be edited or never sent.
  bool awaiting_send = false;
};

// Returns the message that makes Gemini drop the task plan it is waiting on.
NSString* CancelPlanPrompt() {
  return l10n_util::GetNSString(IDS_IOS_GEMINI_CONFIRMATION_CARD_CANCEL_PROMPT);
}

// Parses valid host suffixes from Objective-C strings, dropping empty or
// malformed entries.
std::vector<actor::HostSuffix> ParseHostSuffixes(NSArray<NSString*>* sites) {
  std::vector<actor::HostSuffix> result;
  result.reserve(sites.count);
  for (NSString* site in sites) {
    if (std::optional<actor::HostSuffix> parsed =
            actor::HostSuffix::Parse(base::SysNSStringToUTF8(site))) {
      result.push_back(std::move(*parsed));
    }
  }

  return result;
}

}  // namespace

@implementation GeminiTaskApprovalHandler {
  // The PrefService holding the user's consent.
  raw_ptr<PrefService> _prefService;

  // The WebStateList to obtain the active WebState.
  raw_ptr<WebStateList> _webStateList;

  // The user's last answer to Gemini in the current chat.
  UserAnswer _lastAnswer;

  // Non-empty conversation ID with a task plan awaiting consent, or nil.
  NSString* _conversationIDAwaitingConsent;

  // Identifies the latest consent request so stale answers and queued messages
  // are ignored.
  NSUInteger _consentRequestID;
}

#pragma mark - Public

- (instancetype)initWithPrefService:(PrefService*)prefService
                       webStateList:(WebStateList*)webStateList {
  self = [super init];
  if (self) {
    CHECK(prefService);
    _prefService = prefService;
    _webStateList = webStateList;
  }
  return self;
}

- (std::optional<GeminiTaskApproval>)takeApprovalForConversationID:
    (NSString*)conversationID {
  // TODO(crbug.com/587416718): Approve sensitive sites per task once several
  // tasks can run. Until then, only the first task requested after an answer
  // gets them.
  std::vector<actor::HostSuffix> sensitiveSites =
      std::exchange(_lastAnswer.sensitive_sites, {});
  if (!_prefService) {
    return std::nullopt;
  }

  const bool isPlanAwaitingConsent =
      [_conversationIDAwaitingConsent isEqualToString:conversationID];
  const bool hasConsentPref = gemini::DidUserConsentToGeminiActor(_prefService);
  const bool isMissingConsent = isPlanAwaitingConsent || !hasConsentPref;
  if (isMissingConsent) {
    // Reported without crashing, as Gemini decides when to request a task. For
    // instance, a plan answered in Gemini Live is not intercepted to ask first.
    // TODO(crbug.com/601834427): Stop reporting once Gemini Live asks for
    // consent first.
    SCOPED_CRASH_KEY_BOOL("GeminiActor", "plan_awaiting_consent",
                          isPlanAwaitingConsent);
    SCOPED_CRASH_KEY_BOOL("GeminiActor", "consent_pref", hasConsentPref);
    SCOPED_CRASH_KEY_BOOL("GeminiActor", "forced_fre",
                          ShouldForceGeminiActorFRE());
    base::debug::DumpWithoutCrashing();
    return std::nullopt;
  }

  const BOOL areSitesApproved =
      !_lastAnswer.awaiting_send && conversationID.length > 0 &&
      [_lastAnswer.conversation_id isEqualToString:conversationID];
  if (!areSitesApproved) {
    sensitiveSites.clear();
  }

  return GeminiTaskApproval{.web_state_id = _lastAnswer.web_state_id,
                            .sensitive_sites = std::move(sensitiveSites)};
}

- (void)disconnect {
  [self abandonConsentRequest];
  _conversationIDAwaitingConsent = nil;
  _lastAnswer = UserAnswer();
  self.geminiHandler = nil;
  self.delegate = nil;
  _prefService = nullptr;
  _webStateList = nullptr;
}

#pragma mark - GeminiChatMessageHandler

- (void)handleChatMessageRequest:(GeminiChatMessageRequest*)request
                      completion:(void (^)(GeminiChatMessageResponse* response))
                                     completion {
  CHECK(completion);
  if ([self hasActorConsent]) {
    // Clear if consent was granted since the plan was shown.
    _conversationIDAwaitingConsent = nil;
  }

  NSString* text = [request.text copy];
  const BOOL isPlanWaiting =
      text.length > 0 &&
      [_conversationIDAwaitingConsent isEqualToString:request.conversationID];
  BOOL shouldAskForConsent = NO;
  if (isPlanWaiting) {
    // Match the cancellation text directly, since auto-submit may wait for page
    // context and another message can be sent first.
    const BOOL isCancellation =
        [text caseInsensitiveCompare:CancelPlanPrompt()] == NSOrderedSame;
    if (isCancellation) {
      // Untracked if the cancel reply is cut short; task creation still refuses
      // without consent.
      _conversationIDAwaitingConsent = nil;
    } else {
      shouldAskForConsent = YES;
    }
  }

  completion([[GeminiChatMessageResponse alloc]
      initWithShouldConsume:shouldAskForConsent]);
  if (!shouldAskForConsent) {
    return;
  }

  // Consume and resend after consent; if declined, drop it and cancel the plan.
  // Only the text is resent: images and files attached to the message are lost,
  // as `request` does not carry them.
  __weak __typeof(self) weakSelf = self;
  [self requestActorConsentWithCompletion:^(BOOL granted) {
    [weakSelf postChatMessage:text ifGranted:granted];
  }];
}

- (void)didSendChatMessageWithInputType:(gemini::InputType)inputType {
  const BOOL isCardMessage =
      _lastAnswer.awaiting_send &&
      inputType == gemini::InputType::kActuationConfirmationCard;
  if (isCardMessage) {
    _lastAnswer.awaiting_send = false;
    return;
  }

  _lastAnswer = {.web_state_id = [self activeWebStateID]};
}

// Tasks are scoped to the conversation that created them: the previous
// conversation must neither keep acting on its tab nor create a task on the tab
// it remembered once the user moved on to a new chat. Starting a new chat is
// the only way to change conversation: the Gemini UI offers none while a task
// runs.
- (void)didStartNewChat {
  [self abandonConsentRequest];
  _conversationIDAwaitingConsent = nil;
  // Rejects the task creations of the previous conversation. None can arrive
  // after the next chat message, as the user cannot start a new chat between
  // confirming a task and its creation.
  _lastAnswer = UserAnswer();
  [self.delegate geminiTaskApprovalHandler:self
           didRequestStopForConversationID:nil
                                    reason:actor::ActorTaskStoppedReason::
                                               kUserStartedNewChat];
}

- (void)didInvalidatePendingTurn {
  _lastAnswer.sensitive_sites.clear();
}

- (void)didRetryLastRequest {
  [self abandonConsentRequest];
  _conversationIDAwaitingConsent = nil;
  [self didInvalidatePendingTurn];
}

// Also stops the tasks of the conversation, so that SDK errors do not leave
// them orphaned in actuation mode.
- (void)didReceiveErrorForConversationID:(NSString*)conversationID {
  _lastAnswer.sensitive_sites.clear();
  [self abandonConsentRequest];
  [self.delegate geminiTaskApprovalHandler:self
           didRequestStopForConversationID:conversationID
                                    reason:actor::ActorTaskStoppedReason::
                                               kModelError];
}

#pragma mark - GeminiConfirmationCardDelegate

- (void)geminiConfirmationCardViewProvider:
            (GeminiConfirmationCardViewProvider*)provider
          didShowTaskPlanForConversationID:(NSString*)conversationID {
  if (!_prefService || conversationID.length == 0 || [self hasActorConsent]) {
    return;
  }

  _conversationIDAwaitingConsent = [conversationID copy];
}

- (void)geminiConfirmationCardViewProvider:
            (GeminiConfirmationCardViewProvider*)provider
            didTapApproveForConversationID:(NSString*)conversationID
                            sensitiveSites:(NSArray<NSString*>*)sensitiveSites
                                completion:(void (^)(BOOL approved))completion {
  CHECK(completion);
  // Recorded before the user is asked for their consent, so that the task
  // starts from the tab they tapped the card on.
  _lastAnswer = {.web_state_id = [self activeWebStateID],
                 .conversation_id = [conversationID copy],
                 .sensitive_sites = ParseHostSuffixes(sensitiveSites),
                 .awaiting_send = true};
  [self requestActorConsentWithCompletion:completion];
}

#pragma mark - Private

// Returns the identifier of the active WebState, or an invalid one if there is
// none.
- (web::WebStateID)activeWebStateID {
  web::WebState* webState =
      _webStateList ? _webStateList->GetActiveWebState() : nullptr;

  return webState ? webState->GetUniqueIdentifier() : web::WebStateID();
}

// Returns whether the user has consented to browser actuation without forcing
// the consent screen.
- (BOOL)hasActorConsent {
  return _prefService && !ShouldForceGeminiActorFRE() &&
         gemini::DidUserConsentToGeminiActor(_prefService);
}

// Requests Actor consent if not yet granted and invokes `completion` with the
// result. `completion` must be non-nil, may run synchronously, and is dropped
// if the handler is deallocated first.
- (void)requestActorConsentWithCompletion:(void (^)(BOOL granted))completion {
  CHECK(completion);
  if ([self hasActorConsent]) {
    _conversationIDAwaitingConsent = nil;
    completion(YES);
    return;
  }

  id<GeminiCommands> geminiHandler = self.geminiHandler;
  if (!geminiHandler) {
    completion(NO);
    return;
  }

  const NSUInteger requestID = ++_consentRequestID;
  __weak __typeof(self) weakSelf = self;
  [geminiHandler startGeminiActorFirstRunWithCompletion:^(BOOL granted) {
    [weakSelf didCompleteConsentRequestWithID:requestID
                                      granted:granted
                                   completion:completion];
  }];
}

// Invokes `completion` with `granted` and cancels the plan when not granted.
// Stale requests invoke `completion` with NO without cancelling. `completion`
// must be non-nil.
- (void)didCompleteConsentRequestWithID:(NSUInteger)requestID
                                granted:(BOOL)granted
                             completion:(void (^)(BOOL granted))completion {
  CHECK(completion);
  if (requestID != _consentRequestID) {
    completion(NO);
    return;
  }

  if (granted) {
    _conversationIDAwaitingConsent = nil;
  } else {
    // TODO(crbug.com/601830198): Keep the plan if the FRE could not be shown,
    // which is reported like the user declining it.
    [self postChatMessage:CancelPlanPrompt()];
  }
  completion(granted);
}

// Dismisses any shown FRE and invalidates pending consent requests and queued
// messages without cancelling the plan.
- (void)abandonConsentRequest {
  // Bump the ID before stopping, since dismissal invokes the FRE completion.
  ++_consentRequestID;
  [self.geminiHandler stopGeminiActorFirstRun];
}

// Posts `text` to Gemini unless the current consent request is invalidated.
// Posted so it runs after the current message interception returns.
- (void)postChatMessage:(NSString*)text {
  const NSUInteger requestID = _consentRequestID;
  __weak __typeof(self) weakSelf = self;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^{
        [weakSelf sendChatMessage:text forConsentRequestWithID:requestID];
      }));
}

// Posts `text` to Gemini when `granted` is YES.
- (void)postChatMessage:(NSString*)text ifGranted:(BOOL)granted {
  if (!granted) {
    return;
  }

  [self postChatMessage:text];
}

// Sends `text` if `requestID` is still the latest consent request.
- (void)sendChatMessage:(NSString*)text
    forConsentRequestWithID:(NSUInteger)requestID {
  if (requestID != _consentRequestID) {
    return;
  }

  // TODO(crbug.com/565826307): Send the cancellation with its own input type,
  // so that it is not recorded as a prompt typed by the user.
  ios::provider::UpdatePromptAction(gemini::InputType::kText, text,
                                    /*should_auto_submit=*/true);
}

@end
