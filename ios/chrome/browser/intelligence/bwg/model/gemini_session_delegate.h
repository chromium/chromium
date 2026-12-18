// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_SESSION_DELEGATE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_SESSION_DELEGATE_H_

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/public/provider/chrome/browser/bwg/gemini_api.h"

@class GeminiChatMessageRequest;
@class GeminiChatMessageResponse;
@class GeminiSnackbar;

// TODO(crbug.com/481711842): Replace this enum and its gemini_metrics.h
// equivalent with an enum in gemini_constants.h
// The feedback type for Gemini queries.
// LINT.IfChange(GeminiFeedbackType)
enum class GeminiFeedbackType {
  // Thumbs up feedback type.
  kThumbsUp,
  // Thumbs down feedback type.
  kThumbsDown,
};
// LINT.ThenChange(
//   /ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h:IOSGeminiFeedback,
//   /tools/metrics/histograms/metadata/ios/enums.xml:IOSGeminiFeedback
// )

// TODO(crbug.com/481711842): Replace this enum and its gemini_metrics.h
// equivalent with an enum in gemini_constants.h
// Cancellation types for a Gemini session.
typedef NS_ENUM(NSInteger, GeminiCancelType) {
  // Unknown cancellation reason.
  GeminiCancelTypeUnknown = 0,
  // Stop button was tapped.
  GeminiCancelTypeStopButtonTapped = 1,
  // User tapped outside of floaty.
  GeminiCancelTypeOutsideTapped = 2,
  // Close button was tapped in the expanded state.
  GeminiCancelTypeExpandedStateCloseButtonTapped = 3,
  // Close button was tapped in the collapsed state.
  GeminiCancelTypeCollapsedStateCloseButtonTapped = 4,
  // Close button was tapped in the loading state.
  GeminiCancelTypeLoadingStateCloseButtonTapped = 5,
};

// TODO(crbug.com/481711842): Do not add any more enums here if they are only
// used for metrics.

// Delegate for Gemini session events. Keep up to date with GCR's
// SessionDelegate.
@protocol GeminiSessionDelegate <NSObject>

// Whether the current session is the first session.
@property(nonatomic, assign) BOOL isFirstSession;

// Called when a new session is created.
- (void)newSessionCreatedWithClientID:(NSString*)clientID
                             serverID:(NSString*)serverID;

// Called when the UI is shown.
- (void)UIDidAppearWithClientID:(NSString*)clientID
                       serverID:(NSString*)serverID;

// Called when the UI is hidden.
- (void)UIDidDisappearWithClientID:(NSString*)clientID
                          serverID:(NSString*)serverID;

// Called when floaty starts receiving response for a query.
- (void)startReceivingResponseWithSessionID:(NSString*)sessionID
                             conversationID:(NSString*)conversationID;

// Called when a response is received from Gemini, including metadata about the
// response.
- (void)responseReceivedWithClientID:(NSString*)clientID
                            serverID:(NSString*)serverID
            isNanoBananaToolSelected:(BOOL)isNanoBananaToolSelected
                    isImageGenerated:(BOOL)isImageGenerated;

// Called when the user taps the Gemini settings button from within the Gemini
// UI.
- (void)didTapGeminiSettingsButton;

// Called when a query is sent to Gemini, including metadata about the query.
- (void)didSendQueryWithInputType:(gemini::InputType)inputType
         isNanoBananaToolSelected:(BOOL)isNanoBananaToolSelected
              imagesAttachedCount:(NSUInteger)imagesAttachedCount
                   longPressImage:(BOOL)longPressImage
              pageContextAttached:(BOOL)pageContextAttached;

// Called when a new chat button is tapped.
// TODO(crbug.com/436019705) Rename this to `clientID` and `serverID`.
- (void)didTapNewChatButtonWithSessionID:(NSString*)sessionID
                          conversationID:(NSString*)conversationID;

// Called when a feedback button is tapped in the Gemini UI.
- (void)didTapFeedbackButton:(GeminiFeedbackType)feedbackType
                   sessionID:(NSString*)sessionID
              conversationID:(NSString*)conversationID;

// Called when the Gemini view state changes.
- (void)didSwitchToViewState:(ios::provider::GeminiViewState)viewState
                   sessionID:(NSString*)sessionID
              conversationID:(NSString*)conversationID;

// Called when the processing status changes with a dormant reason and optional
// error details.
- (void)didUpdateProcessingStatus:(ios::provider::GeminiClientMode)processStatus
                    dormantReason:
                        (ios::provider::GeminiDormantReason)dormantReason
                            error:(NSError*)error
                        errorCode:(ios::provider::GeminiErrorCode)errorCode
                        sessionID:(NSString*)sessionID
                   conversationID:(NSString*)conversationID;

// Called when the processing status changes with a dormant reason.
- (void)didUpdateProcessingStatus:(ios::provider::GeminiClientMode)processStatus
                    dormantReason:
                        (ios::provider::GeminiDormantReason)dormantReason
                        sessionID:(NSString*)sessionID
                   conversationID:(NSString*)conversationID;

// Called when the processing status changes.
- (void)didUpdateProcessingStatus:(ios::provider::GeminiClientMode)processStatus
                        sessionID:(NSString*)sessionID
                   conversationID:(NSString*)conversationID;

// Called when the floaty encounters an error upon transitioning to the dormant
// state. `grpcStatusCode` is `NSNotFound` when not applicable.
- (void)didReceiveError:(NSError*)error
              errorCode:(ios::provider::GeminiErrorCode)errorCode
         grpcStatusCode:(NSInteger)grpcStatusCode
              sessionID:(NSString*)sessionID
         conversationID:(NSString*)conversationID;

// Called when gemini response is cancelled.
- (void)responseCancelledWithReason:(GeminiCancelType)reason
                          sessionID:(NSString*)sessionID
                     conversationID:(NSString*)conversationID;

// Called when the user taps on an attachment option e.g. camera, gallery,
// CreateImageSelected, CreateImageDeselected  in the input plate.
- (void)didTapInputPlateAttachmentOption:
            (gemini::InputPlateAttachmentOption)attachmentOption
                               sessionID:(NSString*)sessionID
                          conversationID:(NSString*)conversationID;

// Called when the user taps on an image action button e.g.  share, copy,
// download image.
- (void)imageActionButtonTapped:(gemini::ImageActionButtonType)actionButtonType
                      sessionID:(NSString*)sessionID
                 conversationID:(NSString*)conversationID;

// Called when the user retries the last request, optionally with a regenerate
// option.
- (void)didRetryLastRequestWithRegenerateOptionType:
            (gemini::RegenerateOptionType)optionType
                                          sessionID:(NSString*)sessionID
                                     conversationID:(NSString*)conversationID;

// Called when a request to detach a tab with the given ID is made.
- (void)didRequestToDetachTabWithID:(NSString*)tabID;

// Called when a tab with the given ID has been attached by the Floaty.
- (void)didAttachTabWithID:(NSString*)tabID;

// Called when a tab with the given ID has been detached by the Floaty.
- (void)didDetachTabWithID:(NSString*)tabID;

#pragma mark - Gemini Live

// Called when the user interrupts during Gemini Live session.
- (void)geminiLiveUserDidBargeIn;

// Called when the user taps the Live button in Gemini UI.
- (void)geminiLiveUserDidTapLiveButton;

// Called when the user presses the Live stop button.
- (void)geminiLiveUserDidPressStopButton;

// Called when the SDK has shown the Live intro sequence. Chrome should
// update its preferences to record that the intro has been shown.
- (void)geminiLiveIntroShown:(UIViewController*)viewController;

// Called when the SDK detects that system microphone access is unavailable.
// Chrome must present a microphone permission alert and invoke the completion.
- (void)geminiLive:(UIViewController*)viewController
    showMicrophoneAlertWithCompletion:(void (^)(BOOL granted))completion;

// Called when the SDK needs Chrome to present the Live consent (FRE) screen.
// Chrome must present the FRE consent UI and invoke the completion.
- (void)geminiLive:(UIViewController*)viewController
    showConsentScreenWithCompletion:(void (^)(BOOL accepted))completion;

// Called when the Gemini view mode changes.
- (void)didSwitchToMode:(ios::provider::GeminiViewMode)mode;

#pragma mark - Gemini View Delegate

// Called when request is received from SDK to dismiss the UI.
- (void)didRequestDismissal;

// Called when the user taps the "View" button in the response ready collapsed
// state.
- (void)didTapResponseReadyViewButton;

// Called when loading a previous conversation finishes.
- (void)didFinishLoadingConversationWithID:(NSString*)conversationID
                                     error:(NSError*)error;

// Called when the page context attachment state in the input plate changes.
- (void)inputPlateDidChangePageContextAttachment:(BOOL)isAttached;

// Called when the Nano Banana attachment selection in the input plate changes.
- (void)inputPlateDidChangeNanoBananaAttachment:(BOOL)isSelected;

// Called when a discovery banner of `bannerType` (e.g. the personalization
// notice) is shown above the input plate for `conversationID`.
- (void)didPresentDiscoveryBannerWithType:
            (ios::provider::GeminiDiscoveryBannerType)bannerType
                           conversationID:(NSString*)conversationID;

// Called when a previously presented discovery banner of `bannerType` is fully
// dismissed for `conversationID`, either because the user acknowledged it or
// because the zero state was torn down (e.g. on query submission).
- (void)didDismissDiscoveryBannerWithType:
            (ios::provider::GeminiDiscoveryBannerType)bannerType
                           conversationID:(NSString*)conversationID;

#pragma mark - Chat Message Interception

@optional
// Called on the main thread when the user submits a chat message, before it is
// sent to Gemini. `completion` must be called exactly once, on the main thread,
// and currently synchronously as the Gemini SDK does not yet support
// asynchronous interception. Passing nil, or a response with `shouldConsume`
// set to NO, sends the message normally.
// Intentionally optional so that the ios_internal bridge and implementations
// can land independently.
// TODO(crbug.com/501043031): Make required once the API is finalized.
- (void)handleChatMessageRequest:(GeminiChatMessageRequest*)request
                      completion:(void (^)(GeminiChatMessageResponse* response))
                                     completion;

#pragma mark - Snackbars

@required
// Called when the Gemini SDK requests presenting a snackbar.
- (void)showSnackbar:(GeminiSnackbar*)snackbar;

// Called when the Gemini SDK requests dismissing any active snackbars.
- (void)dismissSnackbar;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_SESSION_DELEGATE_H_
