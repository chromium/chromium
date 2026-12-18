// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/model/gemini_session_handler.h"

#import "base/strings/string_number_conversions.h"
#import "base/strings/sys_string_conversions.h"
#import "base/time/time.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/default_browser/model/features.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_chat_message_data_types.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_chat_message_handler.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_session_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_snackbar_data_types.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_tab_helper.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_live_utils.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/gemini_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/snackbar_commands.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message.h"
#import "ios/chrome/browser/shared/public/snackbar/snackbar_message_action.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"
#import "ios/web/public/web_state.h"

namespace {

// Returns an equivalent IOSGeminiFirstPromptSubmission enum value for a given
// gemini::InputType.
IOSGeminiFirstPromptSubmissionMethod ConvertInputTypeToHistogramEnum(
    gemini::InputType input_type) {
  switch (input_type) {
    case gemini::InputType::kUnknown:
      return IOSGeminiFirstPromptSubmissionMethod::kUnknown;
    case gemini::InputType::kText:
      return IOSGeminiFirstPromptSubmissionMethod::kText;
    case gemini::InputType::kSummarize:
      return IOSGeminiFirstPromptSubmissionMethod::kSummarize;
    case gemini::InputType::kCheckThisSite:
      return IOSGeminiFirstPromptSubmissionMethod::kCheckThisSite;
    case gemini::InputType::kFindRelatedSites:
      return IOSGeminiFirstPromptSubmissionMethod::kFindRelatedSites;
    case gemini::InputType::kAskAboutPage:
      return IOSGeminiFirstPromptSubmissionMethod::kAskAboutPage;
    case gemini::InputType::kCreateFaq:
      return IOSGeminiFirstPromptSubmissionMethod::kCreateFaq;
    case gemini::InputType::kZeroStateModelSuggestion:
      return IOSGeminiFirstPromptSubmissionMethod::kZeroStateSuggestions;
    case gemini::InputType::kWhatCanGeminiDo:
      return IOSGeminiFirstPromptSubmissionMethod::kWhatCanGeminiDo;
    case gemini::InputType::kDiscoveryCard:
      return IOSGeminiFirstPromptSubmissionMethod::kDiscoveryCard;
    case gemini::InputType::kOmniboxSummarize:
      return IOSGeminiFirstPromptSubmissionMethod::kOmniboxSummarize;
    case gemini::InputType::kOmniboxPrompt:
      return IOSGeminiFirstPromptSubmissionMethod::kOmniboxPrompt;
    case gemini::InputType::kTransitionToLive:
      return IOSGeminiFirstPromptSubmissionMethod::kTransitionToLive;
    case gemini::InputType::kOnboardingWhatCanGeminiDo:
      return IOSGeminiFirstPromptSubmissionMethod::kOnboardingWhatCanGeminiDo;
    case gemini::InputType::kOnboardingAskAboutPage:
      return IOSGeminiFirstPromptSubmissionMethod::kOnboardingAskAboutPage;
    case gemini::InputType::kOnboardingSummarize:
      return IOSGeminiFirstPromptSubmissionMethod::kOnboardingSummarize;
    case gemini::InputType::kOnboardingNoIAmDone:
      return IOSGeminiFirstPromptSubmissionMethod::kOnboardingNoIAmDone;
    case gemini::InputType::kOnboardingKeepLearning:
      return IOSGeminiFirstPromptSubmissionMethod::kOnboardingKeepLearning;
    case gemini::InputType::kSuggestedReply:
      return IOSGeminiFirstPromptSubmissionMethod::kSuggestedReply;
    case gemini::InputType::kNanoBananaTurnThisPageIntoAComicStrip:
      return IOSGeminiFirstPromptSubmissionMethod::
          kNanoBananaTurnThisPageIntoAComicStrip;
    case gemini::InputType::kNanoBananaMakeAFolkArtIllustration:
      return IOSGeminiFirstPromptSubmissionMethod::
          kNanoBananaMakeAFolkArtIllustration;
    case gemini::InputType::kNanoBananaMakeACustomMiniFigure:
      return IOSGeminiFirstPromptSubmissionMethod::
          kNanoBananaMakeACustomMiniFigure;
    case gemini::InputType::kNanoBananaGiveMeAGrungeMakeover:
      return IOSGeminiFirstPromptSubmissionMethod::
          kNanoBananaGiveMeAGrungeMakeover;
    case gemini::InputType::kNanoBananaTurnThisImageIntoAVintagePostcard:
      return IOSGeminiFirstPromptSubmissionMethod::
          kNanoBananaTurnThisImageIntoAVintagePostcard;
    case gemini::InputType::kNanoBananaTurnThisImageIntoAWatercolorPainting:
      return IOSGeminiFirstPromptSubmissionMethod::
          kNanoBananaTurnThisImageIntoAWatercolorPainting;
    case gemini::InputType::kNanoBananaMakeThisImageLookLikeInstantFilm:
      return IOSGeminiFirstPromptSubmissionMethod::
          kNanoBananaMakeThisImageLookLikeInstantFilm;
    case gemini::InputType::kEditMenuPrompt:
      return IOSGeminiFirstPromptSubmissionMethod::kEditMenuPrompt;
    case gemini::InputType::kAppSwitcherSummarize:
      return IOSGeminiFirstPromptSubmissionMethod::kAppSwitcherSummarize;
    case gemini::InputType::kLivePrompt:
      return IOSGeminiFirstPromptSubmissionMethod::kLivePrompt;
    case gemini::InputType::kContextualCue:
      return IOSGeminiFirstPromptSubmissionMethod::kContextualCue;
    case gemini::InputType::kActuationConfirmationCard:
      return IOSGeminiFirstPromptSubmissionMethod::kActuationConfirmationCard;
  }
}

IOSGeminiSessionCancellationReason HistogramEnumFromGeminiCancelType(
    GeminiCancelType cancel_type) {
  switch (cancel_type) {
    case GeminiCancelTypeUnknown:
      return IOSGeminiSessionCancellationReason::kUnknown;
    case GeminiCancelTypeStopButtonTapped:
      return IOSGeminiSessionCancellationReason::kStopButtonTapped;
    case GeminiCancelTypeOutsideTapped:
      return IOSGeminiSessionCancellationReason::kOutsideTapped;
    case GeminiCancelTypeExpandedStateCloseButtonTapped:
      return IOSGeminiSessionCancellationReason::
          kExpandedStateCloseButtonTapped;
    case GeminiCancelTypeCollapsedStateCloseButtonTapped:
      return IOSGeminiSessionCancellationReason::
          kCollapsedStateCloseButtonTapped;
    case GeminiCancelTypeLoadingStateCloseButtonTapped:
      return IOSGeminiSessionCancellationReason::kLoadingStateCloseButtonTapped;
  }
}

// Returns whether an SDK error represents a client/turn failure that should
// stop active actuation rather than a Live/voice-only failure.
bool ShouldNotifyActuationError(NSError* error,
                                ios::provider::GeminiErrorCode error_code) {
  switch (error_code) {
    // Unmapped transport and timeout failures (e.g. WebChannel or
    // `GTMSessionFetcher`) report `kNone` alongside a non-nil `NSError`.
    case ios::provider::GeminiErrorCode::kNone:
      return error != nil;
    // Non-Live client, transport, server, and eligibility failures stop
    // actuation.
    case ios::provider::GeminiErrorCode::kTermsOfServiceNotAccepted:
    case ios::provider::GeminiErrorCode::kServerTimeout:
    case ios::provider::GeminiErrorCode::kUnspecified:
    case ios::provider::GeminiErrorCode::kGenericServerError:
    case ios::provider::GeminiErrorCode::kNotEligible:
    case ios::provider::GeminiErrorCode::kQuotaExceeded:
    case ios::provider::GeminiErrorCode::kNetworkError:
    case ios::provider::GeminiErrorCode::kNoGeminiModeId:
    case ios::provider::GeminiErrorCode::kGenericError:
      return true;
    // Live audio, camera, and voice-only failures are unrelated to browser
    // actuation.
    case ios::provider::GeminiErrorCode::kVolumeIsTooLow:
    case ios::provider::GeminiErrorCode::kNoMicPermission:
    case ios::provider::GeminiErrorCode::kNoSpeechDetected:
    case ios::provider::GeminiErrorCode::kLivePausedDueToExternalAudio:
    case ios::provider::GeminiErrorCode::kNoCameraPermission:
    case ios::provider::GeminiErrorCode::kAudioSessionError:
    case ios::provider::GeminiErrorCode::kEncoderError:
    case ios::provider::GeminiErrorCode::kAudioRechunkerError:
      return false;
  }
}

}  // namespace

@implementation GeminiSessionHandler {
  // The associated WebStateList.
  raw_ptr<WebStateList> _webStateList;
  // The feature engagement tracker.
  raw_ptr<feature_engagement::Tracker> _tracker;
  // The PrefService.
  raw_ptr<PrefService> _prefService;
  // Session start time for duration tracking.
  base::TimeTicks _sessionStartTime;
  // Tracks if user has received the first response in current session.
  BOOL _hasReceivedFirstResponse;
  // Tracks if user has sent their first prompt in current session.
  BOOL _hasSubmittedFirstPrompt;
  base::TimeTicks _lastPromptSentTime;
  BOOL _lastPromptHadPageContext;
  BOOL _lastPromptUsedMultiTab;
  BOOL _waitingForResponse;
  // Track prompts per session.
  int _totalPromptsInSession;
  // Tracks the last processing status received to detect transitions.
  ios::provider::GeminiClientMode _lastProcessingStatus;
  // The refill date of the last logged Nano Banana quota exhaustion to avoid
  // duplicate logging.
  NSDate* _lastLoggedNanoBananaQuotaRefillDate;
  // Message text of the last snackbar presented on behalf of the Gemini SDK,
  // tracked so `dismissSnackbar` only dismisses that snackbar via
  // `dismissSnackbarWithMessage:animated:`.
  NSString* _lastSnackbarMessage;
}

- (instancetype)initWithWebStateList:(WebStateList*)webStateList
                             tracker:(feature_engagement::Tracker*)tracker
                         prefService:(PrefService*)prefService {
  self = [super init];
  if (self) {
    _webStateList = webStateList;
    _tracker = tracker;
    _prefService = prefService;
    _lastProcessingStatus = ios::provider::GeminiClientMode::kUnknown;
  }
  return self;
}

#pragma mark - Public

- (void)recordSessionDismissed {
  [self.chatMessageHandler didInvalidatePendingTurn];

  // No-op if no session has appeared (e.g. container torn down before
  // `UIDidAppearWithClientID:serverID:`) or if end-of-session metrics were
  // already recorded (e.g. via `didRequestDismissal`).
  if (_sessionStartTime.is_null()) {
    return;
  }

  base::TimeDelta session_duration = base::TimeTicks::Now() - _sessionStartTime;
  _sessionStartTime = base::TimeTicks();

  IOSGeminiSessionType session_type = _hasSubmittedFirstPrompt
                                          ? IOSGeminiSessionType::kWithPrompt
                                          : IOSGeminiSessionType::kAbandoned;
  RecordGeminiSessionLengthByType(session_duration, _isFirstSession,
                                  session_type);
  RecordGeminiSessionTime(session_duration);

  // Record prompt counts for the session before resetting session state.
  RecordSessionPromptCount(_totalPromptsInSession);
  RecordSessionFirstPrompt(_hasSubmittedFirstPrompt);

  _waitingForResponse = NO;
  _lastPromptSentTime = base::TimeTicks();
  _totalPromptsInSession = 0;
  _hasSubmittedFirstPrompt = NO;
  _hasReceivedFirstResponse = NO;
  _lastProcessingStatus = ios::provider::GeminiClientMode::kUnknown;

  if (_tracker && IsIOSDefaultBrowserContextualPromoEnabled()) {
    LogDefaultBrowserPromoOpportunityForGemini(_tracker);
  }
}

#pragma mark - GeminiSessionDelegate

- (void)newSessionCreatedWithClientID:(NSString*)clientID
                             serverID:(NSString*)serverID {
  [self updateSessionWithClientID:clientID serverID:serverID];
  [self.chatMessageHandler didInvalidatePendingTurn];
}

- (void)didSwitchToViewState:(ios::provider::GeminiViewState)viewState
                   sessionID:(NSString*)sessionID
              conversationID:(NSString*)conversationID {
  [self.geminiViewStateDelegate didSwitchToViewState:viewState];
}

// TODO(crbug.com/526669545): Remove this method once the dormantReason is fully
// plugged in.
- (void)didUpdateProcessingStatus:(ios::provider::GeminiClientMode)processStatus
                        sessionID:(NSString*)sessionID
                   conversationID:(NSString*)conversationID {
  [self handleProcessingStatusUpdate:processStatus];
  [self.geminiViewStateDelegate didUpdateProcessingStatus:processStatus
                                                sessionID:sessionID
                                           conversationID:conversationID];
}

- (void)didUpdateProcessingStatus:(ios::provider::GeminiClientMode)processStatus
                    dormantReason:
                        (ios::provider::GeminiDormantReason)dormantReason
                        sessionID:(NSString*)sessionID
                   conversationID:(NSString*)conversationID {
  [self didUpdateProcessingStatus:processStatus
                    dormantReason:dormantReason
                            error:nil
                        errorCode:ios::provider::GeminiErrorCode::kNone
                        sessionID:sessionID
                   conversationID:conversationID];
}

- (void)didUpdateProcessingStatus:(ios::provider::GeminiClientMode)processStatus
                    dormantReason:
                        (ios::provider::GeminiDormantReason)dormantReason
                            error:(NSError*)error
                        errorCode:(ios::provider::GeminiErrorCode)errorCode
                        sessionID:(NSString*)sessionID
                   conversationID:(NSString*)conversationID {
  [self handleProcessingStatusUpdate:processStatus];
  if (processStatus == ios::provider::GeminiClientMode::kDormant &&
      (error != nil || errorCode != ios::provider::GeminiErrorCode::kNone)) {
    [self.chatMessageHandler didInvalidatePendingTurn];
  }
  ios::provider::GeminiDormantReason reason =
      (dormantReason != ios::provider::GeminiDormantReason::kUnknown &&
       IsGeminiLiveDormantReasonsEnabled())
          ? dormantReason
          : ios::provider::GeminiDormantReason::kUnknown;
  [self.geminiViewStateDelegate didUpdateProcessingStatus:processStatus
                                            dormantReason:reason
                                                    error:error
                                                errorCode:errorCode
                                                sessionID:sessionID
                                           conversationID:conversationID];
}

- (void)didReceiveError:(NSError*)error
              errorCode:(ios::provider::GeminiErrorCode)errorCode
         grpcStatusCode:(NSInteger)grpcStatusCode
              sessionID:(NSString*)sessionID
         conversationID:(NSString*)conversationID {
  if (IsGeminiActorEnabled() && ShouldNotifyActuationError(error, errorCode)) {
    // Forward without gating on an active task so `chatMessageHandler` can also
    // dismiss a pending Actor FRE before any task exists; it is a no-op when
    // neither an active task nor an Actor FRE is present.
    [self.chatMessageHandler didReceiveErrorForConversationID:conversationID];
  }
}

- (void)UIDidAppearWithClientID:(NSString*)clientID
                       serverID:(NSString*)serverID {
  [self updateSessionWithClientID:clientID serverID:serverID];

  // Record that the Gemini Floaty has successfully appeared on screen.
  RecordGeminiSessionOpened();

  // Start session timer.
  _sessionStartTime = base::TimeTicks::Now();
  // Reset first response flag for new session.
  _hasReceivedFirstResponse = NO;
  // Reset first prompt flag for new session.
  _hasSubmittedFirstPrompt = NO;
  // Reset prompt counters for new session.
  _totalPromptsInSession = 0;
  // Reset last processing status for new session.
  _lastProcessingStatus = ios::provider::GeminiClientMode::kUnknown;

  [self.geminiViewStateDelegate geminiUIDidAppear];
}

- (void)UIDidDisappearWithClientID:(NSString*)clientID
                          serverID:(NSString*)serverID {
  // If the bottom sheet migration is enabled, the UI will be dismissed after
  // `didRequestDismissal` is called, so we don't need to do any work here.
  if (IsIOSGeminiBottomSheetMigrationEnabled()) {
    return;
  }
  [self dismissAndRecordMetrics];
}

- (void)startReceivingResponseWithSessionID:(NSString*)sessionID
                             conversationID:(NSString*)conversationID {
  [self.geminiHandler
      updateFloatyVisibilityIfEligibleAnimated:NO
                                    fromSource:gemini::FloatyUpdateSource::
                                                   ForcedFromQueryResponse];
}

- (void)responseReceivedWithClientID:(NSString*)clientID
                            serverID:(NSString*)serverID
            isNanoBananaToolSelected:(BOOL)isNanoBananaToolSelected
                    isImageGenerated:(BOOL)isImageGenerated {
  [self updateSessionWithClientID:clientID serverID:serverID];

  // Calculate and record response latency.
  if (_waitingForResponse && !_lastPromptSentTime.is_null()) {
    base::TimeDelta latency = base::TimeTicks::Now() - _lastPromptSentTime;
    RecordResponseLatency(latency, _lastPromptHadPageContext, isImageGenerated,
                          _lastPromptUsedMultiTab);

    // Reset latency tracking.
    _waitingForResponse = NO;
    _lastPromptSentTime = base::TimeTicks();
  }

  if (!_hasReceivedFirstResponse) {
    _hasReceivedFirstResponse = YES;
    RecordFirstResponseReceived();
  }
  // Track all responses for conversation engagement.
  RecordGeminiResponseReceived(isImageGenerated);

  [self recordNanoBananaQuotaMetricIfReached];
  [self.chatMessageHandler didInvalidatePendingTurn];
}

- (void)didTapGeminiSettingsButton {
  [self.settingsHandler showGeminiSettings];
}

- (void)didSendQueryWithInputType:(gemini::InputType)inputType
         isNanoBananaToolSelected:(BOOL)isNanoBananaToolSelected
              imagesAttachedCount:(NSUInteger)imagesAttachedCount
                   longPressImage:(BOOL)longPressImage
              pageContextAttached:(BOOL)pageContextAttached {
  NSUInteger tabsAttachedCount = 0;
  if (self.geminiViewStateDelegate && IsGeminiMultiTabContextEnabled()) {
    tabsAttachedCount = [self.geminiViewStateDelegate attachedTabsCount];
  } else {
    tabsAttachedCount = pageContextAttached ? 1 : 0;
  }
  BOOL usedMultiTab = [self.geminiViewStateDelegate isMultiTabUsed];

  _totalPromptsInSession++;

  // Record that a prompt was sent with arguments.
  RecordGeminiPromptSent(isNanoBananaToolSelected,
                         static_cast<int>(imagesAttachedCount), longPressImage,
                         pageContextAttached,
                         static_cast<int>(tabsAttachedCount), usedMultiTab);

  // Check if this is the user's first prompt.
  IOSGeminiFirstPromptSubmissionMethod method =
      ConvertInputTypeToHistogramEnum(inputType);

  if (!_hasSubmittedFirstPrompt) {
    _hasSubmittedFirstPrompt = YES;
    RecordFirstPromptSubmission(method);
  }

  // Log submission method for all prompts.
  RecordPromptSubmissionMethod(method);
  // Start latency tracking.
  _lastPromptSentTime = base::TimeTicks::Now();
  _lastPromptHadPageContext = pageContextAttached;
  _lastPromptUsedMultiTab = usedMultiTab;
  _waitingForResponse = YES;

  if (_tracker && inputType == gemini::InputType::kWhatCanGeminiDo &&
      IsIOSGeminiBottomSheetMigrationEnabled()) {
    _tracker->NotifyEvent(
        feature_engagement::events::kIOSGeminiWhatCanGeminiDoTapped);
  }

  [self.chatMessageHandler didSendChatMessageWithInputType:inputType];
}

// Called when a new chat button is tapped.
- (void)didTapNewChatButtonWithSessionID:(NSString*)sessionID
                          conversationID:(NSString*)conversationID {
  gemini::DeleteGeminiSessionInStorage(_prefService);

  // Ensure page context is attached for a new chat.
  ios::provider::UpdatePageAttachmentState(
      ios::provider::GeminiPageContextAttachmentState::kAttached);
  ios::provider::SetShouldShowSuggestionChips(true);
  // Record the new chat metric.
  RecordGeminiNewChatButtonTapped();

  // Reset flags for the new conversation session.
  _hasSubmittedFirstPrompt = NO;
  _hasReceivedFirstResponse = NO;
  _totalPromptsInSession = 0;
  _waitingForResponse = NO;
  _lastPromptSentTime = base::TimeTicks();
  _lastPromptHadPageContext = NO;
  _lastProcessingStatus = ios::provider::GeminiClientMode::kUnknown;

  [self.chatMessageHandler didStartNewChat];
  [self.geminiViewStateDelegate didTapNewChatButton];
}

// Called when a feedback button is tapped in the Gemini UI.
- (void)didTapFeedbackButton:(GeminiFeedbackType)feedbackType
                   sessionID:(NSString*)sessionID
              conversationID:(NSString*)conversationID {
  switch (feedbackType) {
    case GeminiFeedbackType::kThumbsUp:
      RecordGeminiFeedback(IOSGeminiFeedback::kThumbsUp);
      break;
    case GeminiFeedbackType::kThumbsDown:
      RecordGeminiFeedback(IOSGeminiFeedback::kThumbsDown);
      break;
  }
}

// Called when a gemini session is cancelled.
- (void)responseCancelledWithReason:(GeminiCancelType)reason
                          sessionID:(NSString*)sessionID
                     conversationID:(NSString*)conversationID {
  RecordGeminiSessionCancellation(HistogramEnumFromGeminiCancelType(reason));
  [self.chatMessageHandler didInvalidatePendingTurn];
  [self.geminiViewStateDelegate responseCancelledWithReason:reason];
}

// Called when the user taps on the photo, gallery, CreateImageSelected or
// CreateImageDeselected in Attachment sheet behind + button.
- (void)didTapInputPlateAttachmentOption:
            (gemini::InputPlateAttachmentOption)attachmentOption
                               sessionID:(NSString*)sessionID
                          conversationID:(NSString*)conversationID {
  RecordGeminiInputPlateAttachmentOptionTapped(attachmentOption);
}

// Called when the user taps on save / share / copy / download image action
// button.
- (void)imageActionButtonTapped:(gemini::ImageActionButtonType)actionButtonType
                      sessionID:(NSString*)sessionID
                 conversationID:(NSString*)conversationID {
  RecordGeminiImageActionButtonTapped(actionButtonType);
}

- (void)didRetryLastRequestWithRegenerateOptionType:
            (gemini::RegenerateOptionType)optionType
                                          sessionID:(NSString*)sessionID
                                     conversationID:(NSString*)conversationID {
  RecordGeminiRegenerateButtonTapped(optionType);
  [self.chatMessageHandler didInvalidatePendingTurn];
}

- (void)didRequestToDetachTabWithID:(NSString*)tabID {
  [self.geminiViewStateDelegate didRequestToDetachTabWithID:tabID];
}

- (void)didAttachTabWithID:(NSString*)tabID {
  [self.geminiViewStateDelegate didAttachTabWithID:tabID];
}

- (void)didDetachTabWithID:(NSString*)tabID {
  [self.geminiViewStateDelegate didDetachTabWithID:tabID];
}

- (void)geminiLiveUserDidBargeIn {
  [self.geminiViewStateDelegate geminiLiveUserDidBargeIn];
}

- (void)geminiLiveUserDidTapLiveButton {
  [self.geminiViewStateDelegate geminiLiveUserDidTapLiveButton];
}

- (void)geminiLiveUserDidPressStopButton {
  [self.geminiViewStateDelegate geminiLiveUserDidPressStopButton];
}

- (void)didSwitchToMode:(ios::provider::GeminiViewMode)mode {
  [self.geminiViewStateDelegate didSwitchToMode:mode];
}

- (void)geminiLiveIntroShown:(UIViewController*)viewController {
  if (_prefService) {
    gemini::SetGeminiLiveIntroPlayed(_prefService);
  }
}

- (void)geminiLive:(UIViewController*)viewController
    showMicrophoneAlertWithCompletion:(void (^)(BOOL granted))completion {
  [self.geminiHandler
      showGeminiLiveMicrophoneAlertWithBaseViewController:viewController
                                               completion:completion];
}

- (void)geminiLive:(UIViewController*)viewController
    showConsentScreenWithCompletion:(void (^)(BOOL accepted))completion {
  [self.geminiHandler
      startGeminiLiveFirstRunWithBaseViewController:viewController
                                         completion:^(BOOL success) {
                                           if (!success) {
                                             ios::provider::SwitchToMode(
                                                 ios::provider::GeminiViewMode::
                                                     kFloaty,
                                                 ios::provider::
                                                     GeminiViewState::kExpanded,
                                                 /*animated=*/YES);
                                           }
                                           if (completion) {
                                             completion(success);
                                           }
                                         }];
}

- (void)didRequestDismissal {
  [self dismissAndRecordMetrics];
}

- (void)didTapResponseReadyViewButton {
  [self.geminiViewStateDelegate didTapResponseReadyViewButton];
}

- (void)didFinishLoadingConversationWithID:(NSString*)conversationID
                                     error:(NSError*)error {
  [self.chatMessageHandler didInvalidatePendingTurn];
  [self.geminiViewStateDelegate
      didFinishLoadingConversationWithID:conversationID
                                   error:error];
}

- (void)inputPlateDidChangePageContextAttachment:(BOOL)isAttached {
  [self.geminiViewStateDelegate
      inputPlateDidChangePageContextAttachment:isAttached];
}

- (void)inputPlateDidChangeNanoBananaAttachment:(BOOL)isSelected {
  [self.geminiViewStateDelegate
      inputPlateDidChangeNanoBananaAttachment:isSelected];
}

- (void)didPresentDiscoveryBannerWithType:
            (ios::provider::GeminiDiscoveryBannerType)bannerType
                           conversationID:(NSString*)conversationID {
  [self.geminiViewStateDelegate
      didPresentDiscoveryBannerWithType:bannerType
                         conversationID:conversationID];
}

- (void)didDismissDiscoveryBannerWithType:
            (ios::provider::GeminiDiscoveryBannerType)bannerType
                           conversationID:(NSString*)conversationID {
  [self.geminiViewStateDelegate
      didDismissDiscoveryBannerWithType:bannerType
                         conversationID:conversationID];
}

- (void)handleChatMessageRequest:(GeminiChatMessageRequest*)request
                      completion:(void (^)(GeminiChatMessageResponse* response))
                                     completion {
  id<GeminiChatMessageHandler> chatMessageHandler = self.chatMessageHandler;
  if (!chatMessageHandler) {
    completion([[GeminiChatMessageResponse alloc] initWithShouldConsume:NO]);
    return;
  }
  [chatMessageHandler handleChatMessageRequest:request completion:completion];
}

- (void)showSnackbar:(GeminiSnackbar*)snackbar {
  if (!IsIOSGeminiBottomSheetMigrationEnabled() || !self.snackbarHandler ||
      !snackbar.message.length) {
    return;
  }

  SnackbarMessage* message =
      [[SnackbarMessage alloc] initWithTitle:snackbar.message];
  if (snackbar.actionTitle.length > 0) {
    SnackbarMessageAction* action = [[SnackbarMessageAction alloc] init];
    action.title = snackbar.actionTitle;
    action.handler = snackbar.actionHandler;
    message.action = action;
  }

  [self.snackbarHandler showSnackbarMessage:message];
  _lastSnackbarMessage = [snackbar.message copy];
}

- (void)dismissSnackbar {
  if (!IsIOSGeminiBottomSheetMigrationEnabled() || !_lastSnackbarMessage) {
    return;
  }

  NSString* messageToDismiss = _lastSnackbarMessage;
  _lastSnackbarMessage = nil;
  [self.snackbarHandler dismissSnackbarWithMessage:messageToDismiss
                                          animated:YES];
}

#pragma mark - Private

// Handles updates to the Gemini processing status, updating session metrics
// when transitioning to thinking state in Live mode.
- (void)handleProcessingStatusUpdate:
    (ios::provider::GeminiClientMode)processStatus {
  if (gemini::IsGeminiLivePromptSubmitted(_lastProcessingStatus,
                                          processStatus)) {
    _totalPromptsInSession++;
    if (!_hasSubmittedFirstPrompt) {
      _hasSubmittedFirstPrompt = YES;
      RecordFirstPromptSubmission(
          IOSGeminiFirstPromptSubmissionMethod::kLivePrompt);
    }
    RecordPromptSubmissionMethod(
        IOSGeminiFirstPromptSubmissionMethod::kLivePrompt);
    [self.chatMessageHandler
        didSendChatMessageWithInputType:gemini::InputType::kLivePrompt];
  }
  _lastProcessingStatus = processStatus;
}

// Finds the web state with the given client ID as unique identifier.
- (web::WebState*)webStateWithClientID:(NSString*)clientID {
  for (int i = 0; i < _webStateList->count(); i++) {
    web::WebState* webState = _webStateList->GetWebStateAt(i);
    NSString* webStateUniqueID = base::SysUTF8ToNSString(
        base::NumberToString(webState->GetUniqueIdentifier().identifier()));
    if ([webStateUniqueID isEqualToString:clientID]) {
      return webState;
    }
  }

  return nil;
}

// Updates the session state in storage with the given client ID and server ID.
- (void)updateSessionWithClientID:(NSString*)clientID
                         serverID:(NSString*)serverID {
  // Get the visible URL of the current tab for user prefs update.
  web::WebState* webState = _webStateList->GetActiveWebState();
  if (!webState) {
    return;
  }

  gemini::CreateOrUpdateConversationIdPrefs(base::SysNSStringToUTF8(serverID),
                                            webState->GetVisibleURL().spec(),
                                            _prefService);
}

// Dismisses the Gemini flow and records end-of-session metrics.
- (void)dismissAndRecordMetrics {
  [_geminiHandler dismissGeminiFlowWithCompletion:nil];
  [self recordSessionDismissed];
}

// Records the quota reached metric if Nano Banana quota has been exhausted,
// deduplicated by the quota refill date.
- (void)recordNanoBananaQuotaMetricIfReached {
  // Quota metrics are only tracked when Gemini Aureus is enabled.
  if (!IsGeminiAureusEnabled()) {
    return;
  }

  // If Nano Banana is not disabled by quota, reset the tracked refill date so
  // any future quota exhaustion can be logged.
  if (!ios::provider::IsFeatureModeDisabledByQuota(
          ios::provider::GeminiFeatureMode::kNanoBanana)) {
    _lastLoggedNanoBananaQuotaRefillDate = nil;
    return;
  }

  NSDate* refillDate = ios::provider::GetRefillDateForFeatureMode(
      ios::provider::GeminiFeatureMode::kNanoBanana);
  // Avoid logging the quota reached metric multiple times for the same quota
  // refill window.
  if (_lastLoggedNanoBananaQuotaRefillDate &&
      [_lastLoggedNanoBananaQuotaRefillDate isEqualToDate:refillDate]) {
    return;
  }

  // Update the recorded refill date and log the quota reached metric.
  _lastLoggedNanoBananaQuotaRefillDate = refillDate;
  RecordGeminiQuotaReached();
}

@end
