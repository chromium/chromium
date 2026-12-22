// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_PUBLIC_PROVIDER_CHROME_BROWSER_BWG_GEMINI_API_H_
#define IOS_PUBLIC_PROVIDER_CHROME_BROWSER_BWG_GEMINI_API_H_

#import <UIKit/UIKit.h>

#import <string>

#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "services/network/public/cpp/resource_request.h"

class AuthenticationService;
@class GeminiConfiguration;
@class GeminiHeaderMenuItem;
@class GeminiPageContext;
@class GeminiSettingsAction;
@class GeminiSettingsMetadata;
@class GeminiStartupConfiguration;
@protocol BWGGatewayProtocol;

typedef NS_ENUM(NSInteger, GeminiSettingsContext);

using GeminiEligibilityCallback = void (^)(BOOL eligible);
using GeminiNavigationConfirmationCallback = void (^)(BOOL allowed);

namespace gemini {
enum class EntryPoint;
enum class InputType;
}

namespace url {
class Origin;
}  // namespace url

namespace ios::provider {

// Enum representing the location permission state of the Gemini experience.
// A full permission grant is gated by first the OS level (for Chrome) location
// permission and then the user level Gemini-specific location permission.
// This needs to stay in sync with GCRGeminiLocationPermissionState (and its SDK
// counterpart).
enum class GeminiLocationPermissionState {
  // Default state.
  kUnknown,
  // The location permission is fully granted.
  kFullyGranted,
  // The location permission is granted only at the OS level.
  kBWGDisabled,
  // The location permission is disabled at both the OS level and Gemini level.
  kBWGAndOSDisabled,
  // The location permission is disable by an Enterprise policy.
  kEnterpriseDisabled,
};

// Enum representing a page context computation state for the Gemini experience.
// This needs to stay in sync with GCRGeminiPageContextComputationState (and its
// SDK counterpart).
enum class GeminiPageContextComputationState {
  // The state of the page context is unknown; this likely means that it was not
  // set.
  kUnknown,
  // The page context was successfully created.
  kSuccess,
  // The page context should have been included, but was not gathered
  // successfully.
  kError,
  // The page contains protected content which should not be used for Gemini,
  // and should not be sent to any server or stored.
  kProtected,
  // The page contains blocked content that could be used for Gemini, but will
  // likely be rejected due to its content.
  kBlocked,
  // The page context is still being created.
  kPending,
};

// Enum representing the page context attachment state of the Gemini experience.
// This needs to stay in sync with GCRGeminiPageContextAttachmentState (and its
// SDK counterpart).
enum class GeminiPageContextAttachmentState {
  // The attach state is unknown.
  kUnknown,
  // Page context should be attached.
  kAttached,
  // Page context should be detached.
  kDetached,
  // Page context attachment is disabled by the user.
  kUserDisabled,
  // Page context attachment is disabled by an enterprise policy.
  kEnterpriseDisabled,
};

// Enum representing the Gemini view state.
// This needs to stay in sync with GCRGeminiViewState (and its SDK counterpart).
// LINT.IfChange(GeminiViewState)
enum class GeminiViewState {
  // The Gemini view state is unknown.
  kUnknown,
  // The Gemini view is hidden. When the floaty is set to `kHidden`, the floaty
  // is destructed and properties are stored in the view manager in the Gemini
  // SDK. After this, setting the `GeminiViewState` to another state
  // will reinitialize the floaty with stored properties from when the floaty
  // was initially hidden.
  kHidden,
  // The Gemini view is collapsed (minimized) into a circle.
  kCollapsed,
  // The Gemini view is expanded.
  kExpanded,
  kMaxValue = kExpanded,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:GeminiViewState)

// Enum representing the UI element type for which a change is requested.
// This needs to stay in sync with GCRGeminiUIElementType (and its SDK
// counterpart).
enum class GeminiUIElementType {
  // The element type is unknown.
  kUnknown,
  // The context attachment element.
  kContextAttachment,
  // The zero state element.
  kZeroState,
};

// Enum representing the Gemini client mode.
// This needs to stay in sync with GCRGeminiClientMode (and its SDK
// counterpart).
enum class GeminiClientMode {
  // The Gemini client is unknown.
  kUnknown,
  // The Gemini client is dormant.
  kDormant,
  // The Gemini client is listening.
  kListening,
  // The Gemini client is thinking.
  kThinking,
  // The Gemini client is responding.
  kResponding,
  // The Gemini client is loading the previous conversation.
  kPreviousConversationLoading,
  // The Gemini client is transcribing user speech (e.g. after barge-in). This
  // is also used as a proxy for speaking.
  kTranscribing,
};

// Reasons why the Gemini client is in the dormant mode.
// This needs to stay in sync with GCRGeminiDormantReason.
enum class GeminiDormantReason {
  kUnknown = 0,
  kInterruptedByExternalAudio,
  kLowVolumeInBackground,
  kLowVolumeInForeground,
  kInactivityTimeout,
  kLongInteractionTimeout,
  kMovedToBackgroundWhenMicOff,
  kUserStop,
  kUserPause,
  kServerPause,
};

// Error codes for Gemini client errors.
// This needs to stay in sync with `GCRGeminiErrorCode`.
enum class GeminiErrorCode {
  // None of the errors below occurred, though an unmapped error may still have
  // happened (e.g., non-gRPC WebChannel or `GTMSessionFetcher` transport
  // failures).
  kNone = 0,
  kTermsOfServiceNotAccepted,
  kVolumeIsTooLow,
  kNoMicPermission,
  kServerTimeout,
  kUnspecified,
  kGenericServerError,
  kNoSpeechDetected,
  kLivePausedDueToExternalAudio,
  kNoCameraPermission,
  kNotEligible,
  kQuotaExceeded,
  kNetworkError,
  kAudioSessionError,
  kEncoderError,
  kAudioRechunkerError,
  kNoGeminiModeId,
  kGenericError,
};

// Enum representing the Gemini view mode.
// This needs to stay in sync with GMNGeminiViewMode in the SDK.
enum class GeminiViewMode {
  // The view mode is unknown.
  kUnknown,
  // The floaty view mode.
  kFloaty,
  // The live view mode.
  kLive,
};

// Enum representing the feature mode for Gemini quota checks.
// This needs to stay in sync with GCRGeminiFeatureMode internally
enum class GeminiFeatureMode {
  // Image generation feature (aka Nano Banana).
  kNanoBanana,
};

// Enum representing the type of discovery banner shown in the Gemini UI.
// This needs to stay in sync with `GCRGeminiDiscoveryBannerType` internally.
enum class GeminiDiscoveryBannerType {
  // Unknown or unsupported discovery banner type.
  kUnknown,
  // Personalization notice.
  kPersonalization,
};

// Enum representing a provider-supplied item in the Gemini conversation header
// overflow menu. Chrome-owned items (such as Gemini in Chrome Settings) are
// intentionally omitted and added directly by Chrome.
// This needs to stay in sync with `GCRGeminiHeaderMenuIdentifier` internally.
enum class GeminiHeaderMenuIdentifier {
  // Unknown or unsupported menu item.
  kUnknown,
  // Opens Gemini Apps Activity (Gemini History).
  kGeminiAppsActivity,
  // Opens first-party personalization (Personal Intelligence) settings.
  kFirstPartyPersonalization,
  // Opens zero-party personalization (Personal Context) settings.
  kZeroPartyPersonalization,
  // Opens Instructions for Gemini (saved info).
  kInstructionsInGemini,
  // Opens Connected apps (extensions) settings.
  kConnectedApps,
  // Opens the user's public links.
  kYourPublicLinks,
  // Opens the Gemini Privacy Hub.
  kPrivacyHub,
  // Opens the Gemini feedback flow.
  kSendFeedback,
  // Toggles response debug information.
  kDebugInfoToggle,
};

// Enum representing the state of a Gemini conversation header overflow menu
// item.
// This needs to stay in sync with `GCRGeminiHeaderMenuItemState` internally.
enum class GeminiHeaderMenuItemState {
  // The item has no state.
  kNone,
  // The item is currently enabled.
  kOn,
  // The item is currently disabled.
  kOff,
};

// Configures Gemini with the given startup configuration.
void ConfigureWithStartupConfiguration(
    GeminiStartupConfiguration* startup_configuration);

// Starts the overlay experience with the given configuration.
void StartGeminiOverlay(GeminiConfiguration* gemini_configuration);

// Creates a Gemini gateway object for relaying internal protocols.
id<BWGGatewayProtocol> CreateGeminiGateway();

// Checks if the feature is disabled through a Gemini Enterprise policy, and
// returns the result through a `completion` block.
void CheckGeminiEligibility(AuthenticationService* auth_service,
                            GeminiEligibilityCallback completion);

// Confirms whether an out-of-turn navigation to `destination_origin` is
// permitted for `conversation_id`. Must be called on the main sequence.
// Invokes `completion` asynchronously on the calling sequence with YES to
// allow or NO to block (failing closed on opaque origins, missing inputs, or
// errors).
void ConfirmNavigationToOrigin(AuthenticationService* auth_service,
                               NSString* conversation_id,
                               const url::Origin& destination_origin,
                               GeminiNavigationConfirmationCallback completion);

// Resets the Gemini instance by clearing its state.
void ResetGemini();

// Stops any active Gemini response for `conversation_id`, or unconditionally
// when `conversation_id` is nil or empty.
void StopGeminiResponse(NSString* conversation_id);

// Updates the page attachment state of the floaty if it's invoked.
void UpdatePageAttachmentState(
    GeminiPageContextAttachmentState gemini_attachment_state);

// Updates the prompt action of the floaty if it's invoked.
void UpdatePromptAction(gemini::EntryPoint entry_point,
                        NSString* prepopulated_prompt,
                        bool should_auto_submit = false);

// Updates the prompt action of the floaty with an input type if it's invoked.
void UpdatePromptAction(gemini::InputType input_type,
                        NSString* prepopulated_prompt,
                        bool should_auto_submit = false);

// Updates the floaty's active page context and shared tabs, if any.
void UpdateActivePageContext(GeminiPageContext* gemini_page_context,
                             NSArray<GeminiPageContext*>* shared_tabs);

// Returns the Gemini settings that the user is eligible for.
NSArray<GeminiSettingsMetadata*>* GetEligibleSettings(
    AuthenticationService* auth_service);

// Returns the settings action for a given settings context.
GeminiSettingsAction* ActionForSettingsContext(GeminiSettingsContext context);

// Updates Gemini overlay offset with a specific `opacity`. A positive `offset`
// will move the overlay towards the top of the viewport while a negative
// `offset` will move the overlay towards the bottom and even below the
// viewport.
void UpdateOverlayOffsetWithOpacity(CGFloat offset, CGFloat opacity);

// Updates Gemini detent heights. `collapsed_height` corresponds to the
// minimized detent height, and `extended_height` corresponds to the medium
// detent height.
void UpdateDetentHeights(CGFloat collapsed_height, CGFloat extended_height);

// TODO(crbug.com/475205334): Remove this method after function below is
// implemented.
// Updates Gemini floaty view state.
void UpdateGeminiViewState(GeminiViewState view_state);

// Updates Gemini floaty view state with an animation flag.
void UpdateGeminiViewState(GeminiViewState view_state, bool animated);

// Returns the current `GeminiViewState` of the floaty.
GeminiViewState GetCurrentGeminiViewState();

// Switches the Gemini view to the specified mode with an animation flag.
void SwitchToMode(GeminiViewMode mode, bool animated);

// Switches the Gemini view to the specified mode and target state with an
// animation flag.
void SwitchToMode(GeminiViewMode mode,
                  GeminiViewState target_state,
                  bool animated);

// Returns the current `GeminiViewMode` of the floaty.
GeminiViewMode GetCurrentMode();

// Requests a UI change for a specific element type.
void RequestUIChange(GeminiUIElementType ui_element_type);

// Attaches an image to the Gemini floaty.
void AttachImage(UIImage* image);

// Returns the current `GeminiClientMode` of the floaty.
GeminiClientMode GetCurrentClientMode();

// Returns the current `GeminiPageContextAttachmentState` of the floaty.
GeminiPageContextAttachmentState GetCurrentPageContextAttachmentState();

// Sets and gets whether the stop button in Gemini Live mode is hidden.
void SetLiveStopButtonHidden(bool hidden);
bool IsLiveStopButtonHidden();

// Sets and gets the number of caption lines in Gemini Live mode.
void SetLiveCaptionsNumberOfLines(int number_of_lines);
int GetLiveCaptionsNumberOfLines();

// Returns the Gemini Live voice captions view to embed in Chrome's view
// hierarchy, or `nil` if Live mode is unavailable.
UIView* GetLiveVoiceCaptionsView();

// Sets whether the suggestion chips should be shown on the floaty.
void SetShouldShowSuggestionChips(bool should_show);

// Sets whether the input plate should be shown on the floaty. This is a no-op
// until a floaty view has been created in this session.
void SetShouldShowInputPlate(bool should_show);

// Requests keyboard focus for the Gemini input plate if it is visible. This is
// a no-op until a floaty view has been created in this session.
void FocusInputPlate();

// Sets whether the built-in header should be shown on the floaty. Defaults to
// true; this is a no-op until a floaty view has been created in this session.
void SetShouldShowHeader(bool should_show);

// Starts a new Gemini chat, returning the floaty to zero state and notifying
// `GeminiSessionDelegate`. No-op unless a floaty view is active in floaty mode.
void StartNewGeminiChat();

// Returns the eligible provider-supplied conversation header overflow menu
// items using cached item states, or `nil` if no floaty view is active in
// floaty mode.
NSArray<GeminiHeaderMenuItem*>* GetEligibleGeminiHeaderMenuItems();

// Triggers the action for `identifier` in the conversation header overflow
// menu, resetting any in-progress message edit. Callers should re-query
// `GetEligibleGeminiHeaderMenuItems()` before reopening the menu since item
// states may change. No-op if `identifier` is `kUnknown` or no floaty view is
// active in floaty mode.
void PerformGeminiHeaderMenuAction(GeminiHeaderMenuIdentifier identifier);

// Sets whether query submission should be blocked while page context is
// loading.
void SetBlockQuerySubmissionWhileLoading(bool block_submission);

// Sets whether to display the page loading snackbar on the opening invocation
// while page context is loading.
void SetShowPageLoadingSnackbarOnOpeningInvocation(bool show_snackbar);

// Shows the account snackbar on the Gemini floaty.
void ShowAccountSnackbar();

// Returns the view controller for the Gemini floaty.
UIViewController* GetFloatyViewControllerWithConfiguration(
    GeminiConfiguration* gemini_configuration);

// Returns whether the given feature mode is disabled due to quota exhaustion.
bool IsFeatureModeDisabledByQuota(GeminiFeatureMode feature_mode);

// Returns the date when the quota will be refilled for the given feature mode,
// or nil if it is not disabled or does not have a refill date.
NSDate* GetRefillDateForFeatureMode(GeminiFeatureMode feature_mode);

// Forces a refresh of the Gemini quota information.
void ForceRefreshQuotaInfo();

}  // namespace ios::provider

#endif  // IOS_PUBLIC_PROVIDER_CHROME_BROWSER_BWG_GEMINI_API_H_
