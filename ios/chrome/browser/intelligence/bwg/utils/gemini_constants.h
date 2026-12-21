// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UTILS_GEMINI_CONSTANTS_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UTILS_GEMINI_CONSTANTS_H_

#import <Foundation/Foundation.h>
#import <UIKit/UIKit.h>

#import "url/gurl.h"

namespace gemini {

// The different entrypoints from which Gemini was opened.
// Logged as IOSGeminiEntryPoint enum for the IOS.Gemini.EntryPoint histogram.
// LINT.IfChange(EntryPoint)
enum class EntryPoint {
  // Promo = 0, // Deprecated, no longer used.
  // Gemini was opened directly from the overflow menu.
  OverflowMenu = 1,
  // Gemini was opened from the AI Hub.
  AIHub = 2,
  // Gemini was opened directly from the Omnibox chip, skipping the AI Hub.
  OmniboxChip = 3,
  // TabReopen = 4, // Deprecated, no longer used.
  // Gemini was opened from the AppBar.
  AppBar = 5,
  // Gemini was opened via the image long-press context menu.
  ImageContextMenu = 6,
  // Gemini was opened via tapping the image remix in-product help.
  ImageRemixIPH = 7,
  // Gemini was opened via the edit menu to explain the selection.
  EditMenu = 8,
  // Gemini was opened directly from the omnibox badge, skipping the AI Hub.
  DirectOmniboxBadge = 9,
  // Gemini was opened from the AI Hub after a sign-in flow.
  AIHubSignInSheet = 10,
  // Gemini was opened via an external App Store event.
  ExternalAppStoreEvent = 11,
  // Gemini was opened from the Toolbar.
  Toolbar = 12,
  // Gemini was opened via App Switcher AI Summarization entry point.
  AppSwitcherAISummarization = 13,
  // AtMemorySearch = 14, // Deprecated, no longer used.
  // Gemini was opened from the contextual cue chip in the omnibox.
  ContextualCueChip = 15,
  // Gemini was opened from the contextual cue infobar banner.
  ContextualCueInfobar = 16,
  // Gemini was opened via "Edit prompt" in the contextual cue settings sheet.
  ContextualCueEditPrompt = 17,
  // Gemini was opened from the Magic Stack tip.
  MagicStackTip = 18,
  // Gemini was opened via App Switcher AI Summarization v2 entry point.
  AppSwitcherAISummarizationV2 = 19,
  // The entry point is unknown.
  Unknown = 100,
  kMaxValue = Unknown,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSGeminiEntryPoint)

// The different update sources for the Gemini floaty.
// Logged as IOSGeminiFloatyUpdateSource enum for the
// IOS.Gemini.Floaty.HiddenFromSource and IOS.Gemini.Floaty.ShownFromSource
// histogram.
// LINT.IfChange(FloatyUpdateSource)
enum class FloatyUpdateSource {
  Unknown = 0,
  ViewTransition = 1,
  WebNavigation = 2,
  TabGrid = 3,
  ContextMenu = 4,
  WebContextMenu = 5,
  ForcedFromScroll = 6,
  Overlay = 7,
  IneligibleSite = 8,
  ForcedFromQueryResponse = 9,
  Snackbar = 10,
  Alert = 11,
  Banner = 12,
  Keyboard = 13,
  GestureIph = 14,
  SearchRelatedPage = 15,  // Deprecated
  kMaxValue = SearchRelatedPage,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSGeminiFloatyUpdateSource)

// The action button type for an image in Gemini.
// Logged as IOSGeminiImageActionButtonType enum for the
// IOS.Gemini.ImageActionButton.Tapped histogram.
// LINT.IfChange(ImageActionButtonType)
enum class ImageActionButtonType {
  kUnknown = 0,
  kCopy = 1,
  kDownload = 2,
  kShare = 3,
  kMaxValue = kShare,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSGeminiImageActionButtonType)

// The input plate view attachment option for Gemini queries.
// Logged as IOSGeminiInputPlateAttachmentOption enum for the
// IOS.Gemini.InputPlateAttachmentOption.Tapped histogram.
// LINT.IfChange(InputPlateAttachmentOption)
enum class InputPlateAttachmentOption {
  kUnknown = 0,
  kCamera = 1,
  kGallery = 2,
  kCreateImageDeselected = 3,
  kCreateImageSelected = 4,
  kMaxValue = kCreateImageSelected,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSGeminiInputPlateAttachmentOption)

// The type of regenerate option for a Gemini query retry.
// Logged as IOSGeminiRegenerateOptionType enum for the
// IOS.Gemini.RegenerateButton.Tapped histogram.
// LINT.IfChange(RegenerateOptionType)
enum class RegenerateOptionType {
  kUnspecified = 0,
  kNoChanges = 1,
  kWithoutPersonalization = 2,
  kWithPersonalization = 3,
  kWithNanoBananaPro = 4,
  kElaborate = 5,
  kShorten = 6,
  kMaxValue = kShorten,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSGeminiRegenerateOptionType)

// Settings for Gemini integration.
enum class SettingsPolicy {
  kAllowed = 0,
  kNotAllowed = 1,
};

// Values for the `GeminiSparkSettings` enterprise policy
// (`GeminiSparkSettings.yaml`) controlling whether Gemini Spark can connect to
// Chrome.
enum class SparkSettingsPolicy {
  // Permits Gemini Spark integration for managed profiles.
  kAllowed = 0,
  // Blocks Gemini Spark integration for managed profiles (default).
  kNotAllowed = 1,
};

// Default policy values for generative AI features.
enum class GenAiDefaultSettingsPolicy {
  //  Allow GenAI features and improve AI models by using relevant data.
  kAllowedImprovingModels = 0,
  //  Allow GenAI features without improving AI models.
  kAllowedWithoutImprovingModels = 1,
  // Do not allow GenAI features.
  kNotAllowed = 2,
};

// Current state of the Gemini First Run.
// LINT.IfChange(FirstRunState)
enum class FirstRunState {
  // Initial state, when the flow was never started by the user.
  kPending = 0,
  // kStarted = 1, // Deprecated, no longer used.
  // The user completed the First Run flow and gave their consent to Gemini
  // usage.
  kCompleted = 2,
  kMaxValue = kCompleted
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSGeminiFirstRunState)

// Input type for Gemini queries.
// LINT.IfChange(InputType)
enum class InputType {
  // Unknown input type.
  kUnknown = 0,
  // Text input type.
  kText = 1,
  // Summarize input type.
  kSummarize = 2,
  // Check this site input type.
  kCheckThisSite = 3,
  // Find related sites input type.
  kFindRelatedSites = 4,
  // Ask about page input type.
  kAskAboutPage = 5,
  // Create FAQ input type.
  kCreateFaq = 6,
  // Omnibox summarize input type.
  kOmniboxSummarize = 7,
  // Zero state model suggestion input type.
  kZeroStateModelSuggestion = 8,
  // 'What can Gemini do' input type.
  kWhatCanGeminiDo = 9,
  // Discovery card input type.
  kDiscoveryCard = 10,
  // Omnibox prompt input type.
  kOmniboxPrompt = 11,
  // Transition to live input type.
  kTransitionToLive = 12,
  // Onboarding: what can gemini do input type.
  kOnboardingWhatCanGeminiDo = 13,
  // Onboarding: ask about page input type.
  kOnboardingAskAboutPage = 14,
  // Onboarding: summarize input type.
  kOnboardingSummarize = 15,
  // Onboarding: no I am done input type.
  kOnboardingNoIAmDone = 16,
  // Onboarding: keep learning input type.
  kOnboardingKeepLearning = 17,
  // Suggested reply input type.
  kSuggestedReply = 18,
  // Nano Banana: turn this page into a comic strip input type.
  kNanoBananaTurnThisPageIntoAComicStrip = 19,
  // Nano Banana: make a folk art illustration input type.
  kNanoBananaMakeAFolkArtIllustration = 20,
  // Nano Banana: make a custom mini figure input type.
  kNanoBananaMakeACustomMiniFigure = 21,
  // Nano Banana: give me a grunge makeover input type.
  kNanoBananaGiveMeAGrungeMakeover = 22,
  // Nano Banana: turn this image into a vintage postcard input type.
  kNanoBananaTurnThisImageIntoAVintagePostcard = 23,
  // Nano Banana: turn this image into a watercolor painting input type.
  kNanoBananaTurnThisImageIntoAWatercolorPainting = 24,
  // Nano Banana: make this image look like instant film input type.
  kNanoBananaMakeThisImageLookLikeInstantFilm = 25,
  // Input from Helios entry point on the Edit menu when user highlights text
  // Something like: “Explain this to me: <selected text>”
  kEditMenuPrompt = 26,
  // Summarization query originating from the App Switcher.
  kAppSwitcherSummarize = 27,
  // Live voice prompt input type.
  kLivePrompt = 28,
  // Prompt suggested by a contextual cue (infobar banner or omnibox chip),
  // submitted without being edited.
  kContextualCue = 29,
  // Prompt auto-submitted when the user taps the Start Task actuation
  // confirmation card.
  kActuationConfirmationCard = 30,
  kMaxValue = kActuationConfirmationCard,
};
// LINT.ThenChange(
//   /ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h:IOSGeminiFirstPromptSubmissionMethod,
//   /tools/metrics/histograms/metadata/ios/enums.xml:IOSGeminiFirstPromptSubmissionMethod
// )

}  // namespace gemini

// Types of Gemini First Run Experience.
enum class GeminiFirstRunType {
  kNewUser,
  kLive,
  kActor,
};

// Set of parameters for starting a Gemini session.
@interface GeminiStartupState : NSObject

// The entry point that triggered the Gemini session.
@property(nonatomic, assign) gemini::EntryPoint entryPoint;

// Whether this is the first Gemini session.
@property(nonatomic, assign) BOOL isFirstSession;

// An optional image to attach to the query.
@property(nonatomic, strong) UIImage* imageAttachment;

// An optional text prompt to prepopulate the input field.
@property(nonatomic, copy) NSString* prepopulatedPrompt;

// Whether to automatically submit `prepopulatedPrompt` upon presenting the
// floaty.
@property(nonatomic, assign) BOOL shouldAutoSubmit;

// Whether the signed-in active account does not match the target account
// specified by the triggering entry point (e.g. App Switcher AI
// Summarization). Entry points targeting a specific user identity generally
// compare two identities communicated between applications on startup and set
// this to YES to inform the user via a snackbar that they are on a different
// account.
@property(nonatomic, assign) BOOL isMismatchedAccount;

// An optional HTTPS target URL to open in a new tab once account eligibility
// passes. Empty by default so existing entry points act on the active tab.
@property(nonatomic, assign) GURL targetURL;

// Initializes with the given entry point.
- (instancetype)initWithEntryPoint:(gemini::EntryPoint)entryPoint;

@end

// Gemini UI sheet detent identifier.
extern NSString* const kGeminiPromoConsentFullDetentIdentifier;

// Gemini UI Lottie Animation name for First Run Banner.
extern NSString* const kLottieAnimationFirstRunBannerName;

// Returns the color provider dictionary for the Summarize slide in light mode.
NSDictionary<NSString*, UIColor*>* SummarizeSlideLightModeColorProvider();

// Returns the color provider dictionary for the Summarize slide in dark mode.
NSDictionary<NSString*, UIColor*>* SummarizeSlideDarkModeColorProvider();

// TODO(crbug.com/595649985): Use `inline constexpr` expressions according to
// ios/prefer-inline-constexpr-for-header-constants.

// Session map dictionary key for the last interaction timestamp.
extern const char kLastInteractionTimestampDictKey[];
// Session map dictionary key for the visible URL during the last BWG
// interaction.
extern const char kURLOnLastInteractionDictKey[];

// Consent row links for the Gemini First Run.
extern const char kDataGovernanceManagedLinkURL[];
extern const char kActivityLinkURL[];
extern const char kLocationInfoLinkURL[];
extern const char kChoicesLinkURL[];
extern const char kConnectedServicesLinkURL[];
extern const char kUploadsLinkURL[];
extern const char kScreensLinkURL[];
extern const char kPauseActivityLinkURL[];
extern const char kImproveSettingLinkURL[];
extern const char kTrainingSettingLinkURL[];

// Consent row links for Gemini Live First Run.
extern const char kLivePrivacyNoticeLinkURL[];
extern const char kLiveLearnMoreLinkURL[];
extern const char kLivePrivacyPolicyLinkURL[];
extern const char kLivePrivacyHubManagedLinkURL[];

// Consent row links for Gemini Actor First Run.
inline constexpr char kActorSafelyLinkURL[] =
    "https://policies.google.com/terms/generative-ai/use-policy";
inline constexpr char kActorUnexpectedResultsLinkURL[] =
    "https://support.google.com/gemini?p=gic_unexpected_results";

// Footnote links.
extern const char kFirstFootnoteLinkURL[];
extern const char kSecondFootnoteLinkURL[];
extern const char kKoreanTermsFootnoteLinkURL[];
extern const char kWatchLinkURL[];

// Action identifiers for links in the Gemini First Run consent rows.
extern NSString* const kGeminiDataGovernanceManagedLinkAction;
extern NSString* const kGeminiActivityLinkAction;
extern NSString* const kGeminiLocationInfoLinkAction;
extern NSString* const kGeminiChoicesLinkAction;
extern NSString* const kGeminiConnectedServicesLinkAction;
extern NSString* const kGeminiUploadsLinkAction;
extern NSString* const kGeminiScreensLinkAction;
extern NSString* const kGeminiPauseActivityLinkAction;
extern NSString* const kGeminiImproveSettingLinkAction;
extern NSString* const kGeminiTrainingSettingLinkAction;

// Action identifiers for links in the Gemini Live First Run consent rows.
extern NSString* const kGeminiLivePrivacyNoticeLinkAction;
extern NSString* const kGeminiLiveLearnMoreLinkAction;
extern NSString* const kGeminiLivePrivacyPolicyLinkAction;
extern NSString* const kGeminiLivePrivacyHubManagedLinkAction;

// Action identifiers for links in the Gemini Actor First Run consent rows.
extern NSString* const kGeminiActorSafelyLinkAction;
extern NSString* const kGeminiActorUnexpectedResultsLinkAction;

// Action identifier for links in the Gemini consent footnote.
extern NSString* const kGeminiFirstFootnoteLinkAction;
extern NSString* const kGeminiSecondFootnoteLinkAction;
extern NSString* const kGeminiKoreanTermsLinkAction;
extern NSString* const kGeminiWatchLinkAction;

// Accessibility identifiers for Gemini consent view.
// The accessibility ID of the Gemini consent FootNote textView.
extern NSString* const kGeminiFootNoteTextViewAccessibilityIdentifier;

// The sliding window for displaying a Gemini contextual cue chip. Chips are
// shown within this time range (in hours) relative to the last chip that was
// displayed.
extern const int kGeminiContextualCueChipSlidingWindow;

// The accessibility ID of the Gemini wrapper stack in the first run flow.
extern NSString* const kGeminiFirstRunWrapperStackAccessibilityIdentifier;

// The accessibility ID of the close button in the Gemini modal.
extern NSString* const kGeminiModalContentCloseButtonAccessibilityIdentifier;

// The accessibility ID of the card Gemini shows before it starts a browsing
// task.
extern NSString* const kGeminiConfirmationCardAccessibilityIdentifier;

// The accessibility ID of the persistent header in the Gemini container.
extern NSString* const kGeminiContainerHeaderAccessibilityIdentifier;

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UTILS_GEMINI_CONSTANTS_H_
