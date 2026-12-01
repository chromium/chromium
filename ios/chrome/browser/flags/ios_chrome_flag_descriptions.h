// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FLAGS_IOS_CHROME_FLAG_DESCRIPTIONS_H_
#define IOS_CHROME_BROWSER_FLAGS_IOS_CHROME_FLAG_DESCRIPTIONS_H_

#include "base/debug/debugging_buildflags.h"

// This file declares strings used in chrome://flags. These messages are not
// translated, because instead of end-users they target Chromium developers and
// testers. See https://crbug.com/587272 and https://crbug.com/703134 for more
// details.
//
// Do not add comments or pre-processor lines. The contents of the strings
// (which appear in the UI) should be good enough documentation for what flags
// do and when they apply. If they aren't, fix them.
//
// Please add names and descriptions in alphabetical order.

namespace flag_descriptions {

inline constexpr char kAIHubNewBadgeName[] = "AI Hub New Badge";
inline constexpr char kAIHubNewBadgeDescription[] =
    "Enables showing a new badge on the AI Hub button in the toolbar.";

inline constexpr char kAIMEligibilityRefreshNTPModulesName[] =
    "AIMEligibilityRefreshNTPModules";
inline constexpr char kAIMEligibilityRefreshNTPModulesDescription[] =
    "Enables the AIMEligibilityRefreshNTPModules feature.";

inline constexpr char kAIMEligibilityServiceStartWithProfileName[] =
    "AIMEligibilityServiceStartWithProfile";
inline constexpr char kAIMEligibilityServiceStartWithProfileDescription[] =
    "Start the AIM eligibility service with the profile.";

inline constexpr char kAIMNTPEntrypointTabletName[] = "AIMNTPEntrypointTablet";
inline constexpr char kAIMNTPEntrypointTabletDescription[] =
    "Enables the AIMNTPEntrypointTablet feature.";

inline constexpr char kAIOmniboxAskPlaceholderName[] =
    "AI Omnibox Ask Placeholder";
inline constexpr char kAIOmniboxAskPlaceholderDescription[] =
    "Enables the placeholder text to be 'Ask...' instead of 'Search...' when "
    "AI Omnibox is available.";

inline constexpr char kActorBackgroundedSceneRenderingModeName[] =
    "Actor Backgrounded Scene Rendering Mode";
inline constexpr char kActorBackgroundedSceneRenderingModeDescription[] =
    "When enabled, keeps tabs controlled by an actor task rendering while "
    "backgrounded. Requires iOS Actor Tools (kActorTools) to be enabled.";

inline constexpr char kActorServiceLoggingName[] = "ActorServiceLogging";
inline constexpr char kActorServiceLoggingDescription[] =
    "Enables Actor logging, which is for debugging only.";

inline constexpr char kAiSubscriptionAvatarRingFollowupIosName[] =
    "AiAvatarFollowupRing";
inline constexpr char kAiSubscriptionAvatarRingFollowupIosDescription[] =
    "Display a ring around the avatar in the Overflow Menu, Settings and "
    "Manage Accounts views if the primary account has a AI Tier. Requires "
    "#ai-subscription-avatar-ring-ios.";

inline constexpr char kAiSubscriptionAvatarRingIosName[] = "AiAvatarRing";
inline constexpr char kAiSubscriptionAvatarRingIosDescription[] =
    "Display a ring around the avatar in the NTP and Account Menu if the "
    "primary account has a AI Tier";

inline constexpr char kAim3pEntrypointName[] = "AIM 3P entrypoint";
inline constexpr char kAim3pEntrypointDescription[] =
    "Enables AIM entrypoint for third-party search engines that support it.";

inline constexpr char kAimAsMvtDebugReactivateName[] =
    "AIM as MVT Debug Reactivate";
inline constexpr char kAimAsMvtDebugReactivateDescription[] =
    "When enabled alongside the AIM as MVT arm of AimButtonRefactor, adds a "
    "debug button to the Add Pinned Site form to reactivate an unpinned AIM "
    "tile.";

inline constexpr char kAimButtonRefactorName[] = "AIM Button Refactor";
inline constexpr char kAimButtonRefactorDescription[] =
    "When enabled, the location and presentation of the AI Mode button on the "
    "New Tab Page will change.";

inline constexpr char kAimCobrowseName[] = "AimCobrowse";
inline constexpr char kAimCobrowseDescription[] =
    "Enables the AimCobrowse feature (including the Add Tab entrypoint by "
    "default).";

inline constexpr char kAimCobrowseWebSelectionSearchName[] =
    "AIM Cobrowse Web Selection Search";
inline constexpr char kAimCobrowseWebSelectionSearchDescription[] =
    "When enabled, 'Search with Google' in the web selection menu opens "
    "Cobrowse with the selected text.";

inline constexpr char kAimHistoryThreadsManagementName[] =
    "AimHistoryThreadsManagement";
inline constexpr char kAimHistoryThreadsManagementDescription[] =
    "Enables the AimHistoryThreadsManagement feature.";

inline constexpr char kAimUrlNavigationFetchEnabledName[] =
    "AimUrlNavigationFetchEnabled";
inline constexpr char kAimUrlNavigationFetchEnabledDescription[] =
    "Enables the AimUrlNavigationFetchEnabled feature.";

inline constexpr char kAndroidSwitcherDefaultBrowserPromoInFREName[] =
    "Enable the Android Switcher Default Browser Promo in the FRE";
inline constexpr char kAndroidSwitcherDefaultBrowserPromoInFREDescription[] =
    "When enabled, signed-in Android switchers will see the Android Switcher "
    "Default Browser Promo in the FRE.";

inline constexpr char kAnimatedDefaultBrowserPromoInFREName[] =
    "Enable the animated Default Browser Promo in the FRE";
inline constexpr char kAnimatedDefaultBrowserPromoInFREDescription[] =
    "When enabled, the Default Browser Promo in the FRE will be animated.";

inline constexpr char kAppBackgroundRefreshName[] =
    "Enable app background refresh";
inline constexpr char kAppBackgroundRefreshDescription[] =
    "Schedules app background refresh after some minimum period of time has "
    "passed after the last refresh.";

inline constexpr char kAppBarAssistantCustomizationName[] =
    "AppBar Assistant Customization";
inline constexpr char kAppBarAssistantCustomizationDescription[] =
    "When enabled, long pressing the AppBar assistant button shows a menu to "
    "choose which entry point the button shows.";

inline constexpr char kAppBarDisableLongPressName[] =
    "Disable App Bar long press";
inline constexpr char kAppBarDisableLongPressDescription[] =
    "When enabled, disables long-press context menus on the App Bar buttons.";

inline constexpr char kAppBarStaticSymbolWhenHiddenName[] =
    "App Bar static symbol when hidden";
inline constexpr char kAppBarStaticSymbolWhenHiddenDescription[] =
    "When enabled, the App Bar tab grid button swaps its symbol without an "
    "animated content transition while the App Bar is not visible.";

inline constexpr char kAppSwitcherAISummarizationName[] =
    "App Switcher AI summarization";
inline constexpr char kAppSwitcherAISummarizationDescription[] =
    "When enabled, the app will properly handle external actions from the "
    "AI Summarization option in the App Switcher.";

inline constexpr char kAppSwitcherPromoExperimentName[] =
    "App Switcher Flow Default Browser Promo Experiment";
inline constexpr char kAppSwitcherPromoExperimentDescription[] =
    "Enables non-modal default browser promo experiment arms for when Chrome "
    "is opened from a first-party app.";

inline constexpr char kAppleCalendarExperienceKitName[] =
    "Experience Kit Apple Calendar";
inline constexpr char kAppleCalendarExperienceKitDescription[] =
    "When enabled, long pressing on dates will trigger Experience Kit Apple "
    "Calendar event handling.";

inline constexpr char kApplyClientsideModelPredictionsForPasswordTypesName[] =
    "Apply clientside model predictions for password forms.";
inline constexpr char
    kApplyClientsideModelPredictionsForPasswordTypesDescription[] =
        "Enable using clientside model predictions to fill password forms.";

inline constexpr char kAskAboutThisPageName[] = "AskAboutThisPage";
inline constexpr char kAskAboutThisPageDescription[] =
    "Enables the AskAboutThisPage feature.";

inline constexpr char kAskGeminiChipIgnoreCriteriaName[] =
    "Ask Gemini Chip Ignore Criteria";
inline constexpr char kAskGeminiChipIgnoreCriteriaDescription[] =
    "Enables the Ask Gemini Chip ignoring FET and time criteria.";

inline constexpr char kAssistantAimLargeStateName[] = "AssistantAimLargeState";
inline constexpr char kAssistantAimLargeStateDescription[] =
    "When enabled, the Assistant AIM (Co-browse) interface initially appears "
    "in a large state instead of the default medium state.";

inline constexpr char kAssistantAimMinimizedStateName[] =
    "AssistantAimMinimizedState";
inline constexpr char kAssistantAimMinimizedStateDescription[] =
    "When enabled, the Assistant AIM (Co-browse) interface initially appears "
    "in a minimized state instead of the default medium state.";

inline constexpr char kAssistantAimThreadsName[] = "AssistantAimThreads";
inline constexpr char kAssistantAimThreadsDescription[] =
    "Enables the AssistantAimThreads feature.";

inline constexpr char kAssistantContainerName[] = "Assistant Container";
inline constexpr char kAssistantContainerDescription[] =
    "Enables the Assistant Container feature. The debug parameter enables "
    "debug elements and forces AIM eligibility.";

inline constexpr char kAssistantSidePanelName[] = "AssistantSidePanel";
inline constexpr char kAssistantSidePanelDescription[] =
    "Enables the AssistantSidePanel feature.";

inline constexpr char kAutofillAiAlwaysShowPrivateAiNoticeName[] =
    "Autofill AI always show Private AI notice";
inline constexpr char kAutofillAiAlwaysShowPrivateAiNoticeDescription[] =
    "Forces the Autofill AI Private AI notice suggestion to be shown for "
    "testing.";

inline constexpr char kAutofillAiAvailableByDefaultName[] =
    "Autofill AI available by default";
inline constexpr char kAutofillAiAvailableByDefaultDescription[] =
    "Makes Autofill AI available by default.";

inline constexpr char kAutofillAiDedupeEntitiesName[] =
    "Autofill AI dedupe entities";
inline constexpr char kAutofillAiDedupeEntitiesDescription[] =
    "Enables periodic deduplication of Autofill AI entities.";

inline constexpr char kAutofillAiNoFillingIconsExperimentName[] =
    "Autofill AI no filling icons experiment";
inline constexpr char kAutofillAiNoFillingIconsExperimentDescription[] =
    "If enabled, Autofill AI filling suggestions do not have an icon.";

inline constexpr char kAutofillAiReauthRequiredName[] =
    "Autofill AI Reauth Required";
inline constexpr char kAutofillAiReauthRequiredDescription[] =
    "Enables Autofill AI Reauth Required.";

inline constexpr char kAutofillAiSpiiVerificationName[] =
    "Autofill AI SPII Verification";
inline constexpr char kAutofillAiSpiiVerificationDescription[] =
    "Enables in-context source verification when filling sensitive personal "
    "context entities.";

inline constexpr char kAutofillAiValuablesIPHName[] =
    "IPH Autofill AI Valuables";
inline constexpr char kAutofillAiValuablesIPHDescription[] =
    "Enables the In-Product Help for Autofill AI valuables.";

inline constexpr char kAutofillAiWalletFlightReservationName[] =
    "Autofill AI Google Wallet flight reservations";
inline constexpr char kAutofillAiWalletFlightReservationDescription[] =
    "Enables Autofill AI support for flight reservation entities from Google "
    "Wallet.";

inline constexpr char kAutofillAiWalletPassBranding2026Name[] =
    "Autofill AI Google Wallet Pass Branding Updates";
inline constexpr char kAutofillAiWalletPassBranding2026Description[] =
    "When enabled, brings Autofill AI strings and images referencing passes "
    "in Google Wallet into consistency with 2026 branding requirements.";

inline constexpr char kAutofillAiWalletPrivatePassesDeepLinkName[] =
    "Autofill AI Google Wallet private passes deep link";
inline constexpr char kAutofillAiWalletPrivatePassesDeepLinkDescription[] =
    "Enables Autofill AI support for deep linking to private passes from "
    "Google Wallet.";

inline constexpr char kAutofillAiWalletPrivatePassesName[] =
    "Autofill AI Google Wallet private passes";
inline constexpr char kAutofillAiWalletPrivatePassesDescription[] =
    "Enables Autofill AI support for private passes from Google Wallet.";

inline constexpr char kAutofillAiWalletVehicleRegistrationName[] =
    "Autofill AI Google Wallet vehicle registration";
inline constexpr char kAutofillAiWalletVehicleRegistrationDescription[] =
    "Enables Autofill AI support for vehicle registration entities from Google "
    "Wallet.";

inline constexpr char kAutofillAiWithDataSchemaName[] =
    "Autofill AI With Data Schema";
inline constexpr char kAutofillAiWithDataSchemaDescription[] =
    "Enables Autofill AI With Data Schema.";

inline constexpr char kAutofillBottomSheetNewBlurName[] =
    "New Blur Method for Autofill Bottom Sheet";
inline constexpr char kAutofillBottomSheetNewBlurDescription[] =
    "Enables a new method for blurring the autofill bottom sheet to prevent "
    "the keyboard from showing up. This uses `mousedown` instead of `focus`.";

inline constexpr char kAutofillCreditCardUploadName[] =
    "Offers uploading Autofilled credit cards";
inline constexpr char kAutofillCreditCardUploadDescription[] =
    "Offers uploading Autofilled credit cards to Google Payments after form "
    "submission.";

inline constexpr char kAutofillDisableProfileUpdatesName[] =
    "Disables Autofill profile updates from form submissions";
inline constexpr char kAutofillDisableProfileUpdatesDescription[] =
    "When enabled, Autofill will not apply updates to address profiles based "
    "on data extracted from submitted forms. For testing purposes.";

inline constexpr char kAutofillDisableSilentProfileUpdatesName[] =
    "Disables Autofill silent profile updates from form submissions";
inline constexpr char kAutofillDisableSilentProfileUpdatesDescription[] =
    "When enabled, Autofill will not apply silent updates to address profiles. "
    "For testing purposes.";

inline constexpr char kAutofillEnableBottomSheetScanCardAndFillName[] =
    "Enable scan card BottomSheet, then save and fill of the credit card";
inline constexpr char kAutofillEnableBottomSheetScanCardAndFillDescription[] =
    "When enabled, offers a card scanning BottomSheet and allows users to "
    "save and autofill credit cards in autofill forms.";

inline constexpr char kAutofillEnableGradientGoogleLogosName[] =
    "Enable gradient-style GPay and Wallet logos";
inline constexpr char kAutofillEnableGradientGoogleLogosDescription[] =
    "When enabled, gradient-style GPay and Wallet branding logos will be used.";

inline constexpr char kAutofillEnableOAuth2TokenFixName[] =
    "Enable Autofill OAuth2 token fix";
inline constexpr char kAutofillEnableOAuth2TokenFixDescription[] =
    "When enabled, Autofill payments requests fetch OAuth2 tokens from the "
    "identity service on each request, instead of keeping local cache in "
    "Autofill components.";

inline constexpr char kAutofillEnableWalletBrandingName[] =
    "Update Google Pay branding to Wallet where applicable";
inline constexpr char kAutofillEnableWalletBrandingDescription[] =
    "When enabled, certain strings and logos referencing Google Account, "
    "Google Payments, and Google Pay will instead reference Google Wallet.";

inline constexpr char kAutofillEnableWalletBrandingV2Name[] =
    "Further update Google Pay and Google Wallet branding where applicable";
inline constexpr char kAutofillEnableWalletBrandingV2Description[] =
    "When enabled, further brings certain strings and images referencing "
    "Google Pay and Google Wallet into consistency with branding requirements.";

inline constexpr char kAutofillEnableWalletDisclosureNoticePublicPassName[] =
    "Enable Wallet Disclosure Notice for public passes";
inline constexpr char
    kAutofillEnableWalletDisclosureNoticePublicPassDescription[] =
        "When enabled, shows the Wallet Disclosure Notice at the end of the "
        "save prompt for public passes.";

inline constexpr char kAutofillEnableWalletReminderNoticeName[] =
    "Enable Wallet Reminder Notice for cards";
inline constexpr char kAutofillEnableWalletReminderNoticeDescription[] =
    "When enabled, shows the Wallet Reminder Notice for cards after "
    "payment form submission if higher-priority Autofill features (such "
    "as mandatory re-auth, VCN, or card save) do not take precedence.";

inline constexpr char kAutofillEnableWalletReminderNoticePublicPassName[] =
    "Enable Wallet Reminder Notice for public passes";
inline constexpr char
    kAutofillEnableWalletReminderNoticePublicPassDescription[] =
        "When enabled, shows the Wallet Reminder Notice after submitting a "
        "form with a public pass.";

inline constexpr char kAutofillFixVcnStrikeDatabaseFallbackName[] =
    "Fix Autofill virtual card enrollment strike database fallback";
inline constexpr char kAutofillFixVcnStrikeDatabaseFallbackDescription[] =
    "When enabled, the virtual card enrollment strike database is checked "
    "when deciding whether to offer virtual card enrollment, allowing other "
    "flows to be offered if enrollment is blocked by strikes.";

inline constexpr char kAutofillPaymentsFieldSwappingName[] =
    "Swap credit card suggestions";
inline constexpr char kAutofillPaymentsFieldSwappingDescription[] =
    "When enabled, swapping autofilled payment suggestions would result"
    "in overriding all of the payments fields with the swapped profile data";

inline constexpr char kAutofillPruneSuggestionsName[] =
    "Autofill Prune Suggestions";
inline constexpr char kAutofillPruneSuggestionsDescription[] =
    "Further limits the number of suggestions in the Autofill dropdown.";

inline constexpr char kAutofillRegionalizedPrivatePassesUxRefineName[] =
    "Autofill AI regionalized private passes UX refinements";
inline constexpr char kAutofillRegionalizedPrivatePassesUxRefineDescription[] =
    "When enabled, applies regionalized UX refinements to Autofill AI "
    "private pass save and update prompts, including updated Google Wallet "
    "storage notices and equally-weighted action buttons where required.";

inline constexpr char kAutofillRejectFormSubmissionsWithoutUserGestureName[] =
    "Reject autofill form submissions without a user gesture";
inline constexpr char
    kAutofillRejectFormSubmissionsWithoutUserGestureDescription[] =
        "When enabled, form submission events will be ignored if they lack a "
        "user gesture.";

inline constexpr char kAutofillReshowSavePromptOnTabReturnName[] =
    "Autofill re-show save prompt on tab return";
inline constexpr char kAutofillReshowSavePromptOnTabReturnDescription[] =
    "Restores and re-shows pending Autofill save prompts (Autofill AI save "
    "entity and save card bottom sheets) when returning to the originating "
    "tab.";

inline constexpr char kAutofillSaveCardBottomSheetStrikeLimitIosName[] =
    "Autofill Save Card Bottom Sheet Strike Limit on iOS";
inline constexpr char kAutofillSaveCardBottomSheetStrikeLimitIosDescription[] =
    "Enables the experiment to increase the strike limit for showing the "
    "native "
    "save card bottom sheet on iOS from 1 to 3.";

inline constexpr char kAutofillSupportDateInputName[] =
    "Autofill support for date input";
inline constexpr char kAutofillSupportDateInputDescription[] =
    "Enables form filling and saving capabilities for <input type=\"date\">.";

inline constexpr char kAutofillThrottleDocumentFormScanName[] =
    "Throttle Autofill Document Form Scans";
inline constexpr char kAutofillThrottleDocumentFormScanDescription[] =
    "Enables the throttling of the recurrent document form scans done by "
    "Autofill.";

inline constexpr char kAutofillThrottleFilteredDocumentFormScanName[] =
    "Throttle Filtered Autofill Document Form Scans";
inline constexpr char kAutofillThrottleFilteredDocumentFormScanDescription[] =
    "Enables the throttling of the on the spot filtered form scans done by "
    "Autofill (e.g. get the latest state of a form that had an activity).";

inline constexpr char kAutofillUpstreamEnforceStrikeDelayName[] =
    "Require a week between offers to save credit cards";
inline constexpr char kAutofillUpstreamEnforceStrikeDelayDescription[] =
    "When enabled, users should not see offers to save the same credit card "
    "twice in a week, as the strike database enforces a 7-day delay between "
    "strikes.";

inline constexpr char kAutofillUseRendererIDsName[] =
    "Autofill logic uses unqiue renderer IDs";
inline constexpr char kAutofillUseRendererIDsDescription[] =
    "When enabled, Autofill logic uses unique numeric renderer IDs instead "
    "of string form and field identifiers in form filling logic.";

inline constexpr char kBWGPromoConsentName[] = "BWG Promo Consent";
inline constexpr char kBWGPromoConsentDescription[] =
    "Whether the promo consent flow is composed of a single or a double screen "
    "view.";

inline constexpr char kBestFeaturesScreenInFirstRunName[] =
    "Display Best Features screen in the FRE";
inline constexpr char kBestFeaturesScreenInFirstRunDescription[] =
    "When enabled, displays the BestFeatures screen in the First Run sequence. "
    "Screen can be displayed either before or after the DB promo.";

inline constexpr char kBestOfAppFREName[] =
    "Display Best of App view in the FRE";
inline constexpr char kBestOfAppFREDescription[] =
    "When enabled, displays some views during the FRE highlighting the best "
    "features in the app.";

inline constexpr char kBreakpadNoDelayInitialUploadName[] =
    "Remove delay on initial crash upload";
inline constexpr char kBreakpadNoDelayInitialUploadDescription[] =
    "When enabled, the initial crash uploading will not be delayed. When "
    "disabled, initial upload is delayed until deferred initialization. This "
    "does not affect recovery mode.";

inline constexpr char kBrowsingHistoryFilterByDeviceName[] =
    "Filter Browsing History By Device";
inline constexpr char kBrowsingHistoryFilterByDeviceDescription[] =
    "Enables browser history filtering by device.";

inline constexpr char kBrowsingHistorySimilarVisitsGroupingName[] =
    "Browsing History Grouping Improvements";
inline constexpr char kBrowsingHistorySimilarVisitsGroupingDescription[] =
    "Enables improvements to grouping of similar browsing history.";

inline constexpr char kChromeNextIaName[] = "ChromeNextIa";
inline constexpr char kChromeNextIaDescription[] =
    "Enables the chrome_next_ia feature.";

inline constexpr char kClientSideDetectionIosName[] =
    "Client Side Detection on iOS";
inline constexpr char kClientSideDetectionIosDescription[] =
    "Enables Client Side Detection (CSD) for phishing on iOS.";

inline constexpr char kClientSideDetectionServerModelForScamDetectionIosName[] =
    "Client Side Detection Server Model for Scam Detection on iOS";
inline constexpr char
    kClientSideDetectionServerModelForScamDetectionIosDescription[] =
        "Enables server model for scam detection on iOS. Requires "
        "#client-side-detection-ios to be enabled.";

inline constexpr char kCollaborationMessagingName[] = "Collaboration Messaging";
inline constexpr char kCollaborationMessagingDescription[] =
    "Enables the messaging framework within the collaboration feature, "
    "including features such as recent activity, dirty dots, and description "
    "action chips.";

inline constexpr char kComposeboxAIMNudgeName[] = "ComposeboxAIMNudge";
inline constexpr char kComposeboxAIMNudgeDescription[] =
    "Enables the AIM nudge button in the composebox, tapping on the button "
    "enables AIM. This is conditionned by AIM availability.";

inline constexpr char kComposeboxAimRichAPCExtractionName[] =
    "Composebox AIM Rich APC Extraction";
inline constexpr char kComposeboxAimRichAPCExtractionDescription[] =
    "Enables rich APC (v2) extraction when attaching tabs in Composebox (AIM).";

inline constexpr char kComposeboxAttachmentsTypedStateName[] =
    "Enable contextual suggestions for typed state";
inline constexpr char kComposeboxAttachmentsTypedStateDescription[] =
    "Enables showing suggestions for multiple composebox attachments in a "
    "typed state.";

inline constexpr char kComposeboxCloseButtonTopAlignName[] =
    "Align the close button in composebox to the top edge of the view";
inline constexpr char kComposeboxCloseButtonTopAlignDescription[] =
    "If the user preference is set to top, enabling this feature aligns the "
    "compose box close button with the top edge of the input plate instead of "
    "centering.";

inline constexpr char kComposeboxConditionalPlusButtonName[] =
    "Composebox Conditional Plus Button";
inline constexpr char kComposeboxConditionalPlusButtonDescription[] =
    "When enabled, hides the plus button when typing a URL in compact mode.";

inline constexpr char kComposeboxConnectedAppsSettingName[] =
    "Enable Composebox connected apps setting";
inline constexpr char kComposeboxConnectedAppsSettingDescription[] =
    "Enables the composebox connected apps setting, the setting is used to "
    "load "
    "the web page where the user can the connect their Google apps to the "
    "search services";

inline constexpr char kComposeboxDevToolsName[] = "Enable Composebox Dev Tools";
inline constexpr char kComposeboxDevToolsDescription[] =
    "Enables development tools for the composebox, allowing simulation of "
    "delays and failures.";

inline constexpr char kComposeboxDriveContextMenuOptionDisclaimerName[] =
    "Enable Composebox Drive disclaimer";
inline constexpr char kComposeboxDriveContextMenuOptionDisclaimerDescription[] =
    "Enables Google Drive disclaimer and ConsentKit flow before attaching "
    "Drive files in Composebox.";

inline constexpr char kComposeboxDriveContextMenuOptionName[] =
    "Enable Composebox Drive option";
inline constexpr char kComposeboxDriveContextMenuOptionDescription[] =
    "Enables Google Drive option in the Composebox menu.";

inline constexpr char kComposeboxPlusButtonBottomSheetName[] =
    "Enable the bottom sheet for plus button in Composebox";
inline constexpr char kComposeboxPlusButtonBottomSheetDescription[] =
    "Uses the updated bottom sheet for the plus button multimodal menu.";

inline constexpr char kComposeboxPlusButtonLargeCarouselName[] =
    "Enable the large carousel in the bottom sheet for plus button in the plus "
    "button";
inline constexpr char kComposeboxPlusButtonLargeCarouselDescription[] =
    "Uses the larger size of the carousel in the bottom sheet for the plus "
    "button multimodal menu.";

inline constexpr char kComposeboxVerbatimSuggestionInAIMName[] =
    "Enable verbatim suggestion in AIM in composebox";
inline constexpr char kComposeboxVerbatimSuggestionInAIMDescription[] =
    "When enabled, the verbatim suggestion will appear in AIM";

inline constexpr char kConsistentLogoDoodleHeightName[] =
    "Consistent NTP Logo and Doodle Height";
inline constexpr char kConsistentLogoDoodleHeightDescription[] =
    "Ensures the NTP Logo and Doodle have a consistent height to prevent "
    "content jumping.";

inline constexpr char kContentNotificationProvisionalIgnoreConditionsName[] =
    "Content Notification Provisional Ignore Conditions";
inline constexpr char
    kContentNotificationProvisionalIgnoreConditionsDescription[] =
        "Enable Content Notification Provisional without Conditions";

inline constexpr char kContentPushNotificationsName[] =
    "Content Push Notifications";
inline constexpr char kContentPushNotificationsDescription[] =
    "Enables the content push notifications.";

inline constexpr char kContextManagementInComposeboxName[] =
    "Context management in the Composebox assistant AIM";
inline constexpr char kContextManagementInComposeboxDescription[] =
    "When Enabled, it ensures that removed tab context are removed from AIM "
    "even when submitted.";

inline constexpr char kContextualTasksName[] = "Enables the contextual tasks";
inline constexpr char kContextualTasksDescription[] =
    "Enables the contextual tasks infrastructure";

inline constexpr char kCredentialProviderExtensionPromoName[] =
    "Enable the Credential Provider Extension promo.";
inline constexpr char kCredentialProviderExtensionPromoDescription[] =
    "When enabled, Credential Provider Extension promo will be "
    "presented to eligible users.";

inline constexpr char kCredentialProviderPasskeyLargeBlobName[] =
    "Credential Provider Large Blob support";
inline constexpr char kCredentialProviderPasskeyLargeBlobDescription[] =
    "Enables support for the Large Blob extension for Passkeys in the "
    "Credential Provider Extension.";

inline constexpr char kCredentialProviderPerformanceImprovementsName[] =
    "Credential Provider Performance Improvements";
inline constexpr char kCredentialProviderPerformanceImprovementsDescription[] =
    "Enables a series of performance improvements for the Credential Provider "
    "Extension.";

inline constexpr char kCrossDeviceSigninName[] = "Cross-Device Sign-in";
inline constexpr char kCrossDeviceSigninDescription[] =
    "Guards the logic to start sign-in from a given QR Code.";

inline constexpr char kDataControlsSearchWithName[] =
    "Data Controls enforcement for search context menu item";
inline constexpr char kDataControlsSearchWithDescription[] =
    "Enables the Enterprise Data Controls for restricting data exfiltration "
    "with the \"Search with...\" context menu item.";

inline constexpr char kDataSharingDebugLogsName[] =
    "Enable data sharing debug logs";
inline constexpr char kDataSharingDebugLogsDescription[] =
    "Enables the data sharing infrastructure to log and save debug messages "
    "that can be shown in the internals page.";

inline constexpr char kDataSharingJoinOnlyName[] = "Data Sharing Join Only";
inline constexpr char kDataSharingJoinOnlyDescription[] =
    "Enabled Data Sharing Joining flow related UI and features.";

inline constexpr char kDataSharingName[] = "Data Sharing";
inline constexpr char kDataSharingDescription[] =
    "Enabled Data Sharing related UI and features.";

inline constexpr char kDataSharingSharedDataTypesEnabled[] =
    "Version out-of-date, no UI";
inline constexpr char kDataSharingSharedDataTypesEnabledWithUi[] =
    "Version out-of-date, show UI ";

inline constexpr char kDataSharingVersioningStatesName[] =
    "Data Sharing Versioning Test Scenarios";
inline constexpr char kDataSharingVersioningStatesDescription[] =
    "Testing multiple scenarios for versioning.";

inline constexpr char kDefaultBottomOmniboxOnIOSName[] =
    "Default Bottom Omnibox on iOS";
inline constexpr char kDefaultBottomOmniboxOnIOSDescription[] =
    "When enabled, the omnibox position defaults to bottom on iOS.";

inline constexpr char kDefaultBrowserNonModalPromoStringsName[] =
    "Default Browser Non-Modal Promo Strings";
inline constexpr char kDefaultBrowserNonModalPromoStringsDescription[] =
    "When enabled, enables new string variations for the default browser "
    "non-modal promo on omnibox paste.";

inline constexpr char kDefaultBrowserOffCyclePromoName[] =
    "Default Browser off-cycle promo";
inline constexpr char kDefaultBrowserOffCyclePromoDescription[] =
    "When enabled, an off-cycle default browser promo will be shown.";

inline constexpr char kDefaultBrowserPipTextVideoName[] =
    "Default Browser PiP Text Video";
inline constexpr char kDefaultBrowserPipTextVideoDescription[] =
    "When enabled, displays a text video in the default browser "
    "picture-in-picture instead of the current one.";

inline constexpr char kDefaultBrowserPromoOverflowMenuName[] =
    "Default Browser Promo in Overflow Menu";
inline constexpr char kDefaultBrowserPromoOverflowMenuDescription[] =
    "When enabled, shows the Default Browser Promo in the Overflow Menu.";

inline constexpr char kDefaultBrowserPromoPropensityModelName[] =
    "Default Browser promo propensity model";
inline constexpr char kDefaultBrowserPromoPropensityModelDescription[] =
    "When enabled, a propensity model will help make the determination of "
    "whether to show a default browser promo";

inline constexpr char kDetectMainThreadFreezeName[] =
    "Detect freeze in the main thread.";
inline constexpr char kDetectMainThreadFreezeDescription[] =
    "A crash report will be uploaded if the main thread is frozen more than "
    "the time specified by this flag.";

inline constexpr char kDisableAutofillStrikeSystemName[] =
    "Disable the Autofill strike system";
inline constexpr char kDisableAutofillStrikeSystemDescription[] =
    "When enabled, the Autofill strike system will not block a feature from "
    "being offered.";

inline constexpr char kDisableComposeboxFromAIMNTPName[] =
    "DisableComposeboxFromAIMNTP";
inline constexpr char kDisableComposeboxFromAIMNTPDescription[] =
    "When enabled, the NTP entrypoint will always lead to the AIM webpage even "
    "when composebox is enabled.";

inline constexpr char kDisableFeedbackForIneligibleUsersName[] =
    "Disable Feedback For Ineligible Users";
inline constexpr char kDisableFeedbackForIneligibleUsersDescription[] =
    "When enabled, feedback is disabled for ineligible users based on "
    "can_submit_feedback capability.";

inline constexpr char kDisableKeyboardAccessoryName[] =
    "Disable Omnibox Keyboard Accessory";
inline constexpr char kDisableKeyboardAccessoryDescription[] =
    "Disables parts or all of omnibox keyboard accessory.";

inline constexpr char kDisableLensCameraName[] =
    "Disable Lens camera experience";
inline constexpr char kDisableLensCameraDescription[] =
    "When enabled, the option use Lens to search for images from your device "
    "camera menu when Google is the selected search engine, accessible from "
    "the home screen widget, new tab page, and keyboard, is disabled.";

inline constexpr char kDisplayTracingName[] = "Display Tracing";
inline constexpr char kDisplayTracingDescription[] =
    "Enables display and input latency tracing instrumentation on view "
    "controllers.";

inline constexpr char kDomainLevelSitePermissionsName[] =
    "Domain Level Site Permissions";
inline constexpr char kDomainLevelSitePermissionsDescription[] =
    "Enables domain level site permissions.";

inline constexpr char kDownloadAutoDeletionClearFilesOnEveryStartupName[] =
    "Enable Download Auto-Deletion Testing Mode";
inline constexpr char
    kDownloadAutoDeletionClearFilesOnEveryStartupDescription[] =
        "When enabled, the Auto-deletion feature wil clear all downloaded "
        "files "
        "scheduled for deletion on every application startup, regardless of "
        "when "
        "the file was downloaded. This feature is intended for testing-only.";

inline constexpr char kDownloadAutoDeletionName[] =
    "Enable Download Auto Deletion";
inline constexpr char kDownloadAutoDeletionDescription[] =
    "When enabled, files downloaded on the device can be scheduled to be "
    "deleted automatically after 30 days.";

inline constexpr char kDownloadListName[] = "Enable Download List";
inline constexpr char kDownloadListDescription[] =
    "Controls the UI type for the download list. When enabled, allows "
    "switching between default and custom UI implementations.";

inline constexpr char kDownloadListPaginationName[] =
    "Enable iOS Download List Pagination";
inline constexpr char kDownloadListPaginationDescription[] =
    "Switches the iOS download list service layer to a paginated, "
    "keyset-cursor-backed reader with an active-records-only in-memory cache "
    "instead of loading the full table at startup. Reduces memory and "
    "startup work for users with very large download histories.";

inline constexpr char kDownloadServiceForegroundSessionName[] =
    "Download service foreground download";
inline constexpr char kDownloadServiceForegroundSessionDescription[] =
    "Enable download service to download in app foreground only";

inline constexpr char kDynamicAimFulfillmentName[] = "Dynamic AIM Fulfillment";
inline constexpr char kDynamicAimFulfillmentDescription[] =
    "Routes Composebox queries to the Search results page unless active "
    "tools, models, or inputs require AI Mode.";

inline constexpr char kEditPasswordsInSettingsName[] =
    "Edit passwords in settings";
inline constexpr char kEditPasswordsInSettingsDescription[] =
    "Enables password editing in settings.";

inline constexpr char kEnableAccountPreviewPreferredAccountFREName[] =
    "Enable Account Preview Preferred Account in FRE";
inline constexpr char kEnableAccountPreviewPreferredAccountFREDescription[] =
    "Controls whether preferred account preview is enabled in the First "
    "Run Experience (FRE).";

inline constexpr char kEnableAccountPreviewPreferredAccountFollowupName[] =
    "Enable Account Preview Preferred Account Followup";
inline constexpr char
    kEnableAccountPreviewPreferredAccountFollowupDescription[] =
        "Controls whether followup features for preferred account preview "
        "(promos, and updated strings) are enabled.";

inline constexpr char kEnableAccountPreviewPreferredAccountName[] =
    "Enable Account Preview Preferred Account";
inline constexpr char kEnableAccountPreviewPreferredAccountDescription[] =
    "Controls whether storing and exposing the preferred account is enabled.";

inline constexpr char kEnableAccountPreviewSwitchingAccountName[] =
    "Enable Account Preview Switching Account";
inline constexpr char kEnableAccountPreviewSwitchingAccountDescription[] =
    "Controls whether storing and exposing the preferred account for "
    "switching is enabled.";

inline constexpr char kEnableAutofillAddressSavePromptName[] =
    "Autofill Address Save Prompts";
inline constexpr char kEnableAutofillAddressSavePromptDescription[] =
    "Enable the Autofill address save prompts.";

inline constexpr char kEnableBackgroundContinuedProcessingName[] =
    "Background Continued Processing";
inline constexpr char kEnableBackgroundContinuedProcessingDescription[] =
    "Enables background continued processing task support on iOS 26+.";

inline constexpr char kEnableBulkDataEntryConnectorIOSName[] =
    "Enable bulk data entry connectors on iOS";
inline constexpr char kEnableBulkDataEntryConnectorIOSDescription[] =
    "When enabled, the enterprise pasted content DLP feature is available on "
    "iOS.";

inline constexpr char kEnableCobrowseOnAimSrpTapName[] =
    "Enable Cobrowse on AIM SRP Tap";
inline constexpr char kEnableCobrowseOnAimSrpTapDescription[] =
    "Enables Cobrowse to automatically open when a user taps a link on an AIM "
    "SRP page.";

inline constexpr char kEnableCompromisedPasswordsMutingName[] =
    "Enable the muting of compromised passwords in the Password Manager";
inline constexpr char kEnableCompromisedPasswordsMutingDescription[] =
    "Enable the compromised password alert mutings in Password Manager to be "
    "respected in the app.";

inline constexpr char kEnableDiscoverBackgroundRefreshName[] =
    "Enable Discover Feed Background Refresh";
inline constexpr char kEnableDiscoverBackgroundRefreshDescription[] =
    "Enables background refresh for the Discover feed.";

inline constexpr char kEnableEnterpriseWatermarkingIOSName[] =
    "Enable Enterprise Watermarking.";
inline constexpr char kEnableEnterpriseWatermarkingIOSDescription[] =
    "When enabled, the enterprise watermarking is available on iOS.";

inline constexpr char kEnableFamilyLinkControlsName[] =
    "Family Link parental controls";
inline constexpr char kEnableFamilyLinkControlsDescription[] =
    "Enables parental controls from Family Link on supervised accounts "
    "signed-in to Chrome.";

inline constexpr char kEnableFeedAblationName[] = "Enables Feed Ablation";
inline constexpr char kEnableFeedAblationDescription[] =
    "If Enabled the Feed will be removed from the NTP";

inline constexpr char kEnableFeedCardMenuSignInPromoName[] =
    "Enable Feed card menu sign-in promotion";
inline constexpr char kEnableFeedCardMenuSignInPromoDescription[] =
    "Display a sign-in promotion UI when signed out users click on "
    "personalization options within the feed card menu.";

inline constexpr char kEnableFeedHeaderSettingsName[] =
    "Enables the feed header settings.";
inline constexpr char kEnableFeedHeaderSettingsDescription[] =
    "When enabled, some UI elements of the feed header can be modified.";

inline constexpr char kEnableFuseboxKeyboardAccessoryName[] =
    "Enable Omnibox Keyboard Accessory in Fusebox";
inline constexpr char kEnableFuseboxKeyboardAccessoryDescription[] =
    "Enables parts or all of omnibox keyboard accessory.";

inline constexpr char kEnableGeminiLiveInBottomSheetName[] =
    "Enable Gemini Live in Bottom Sheet";
inline constexpr char kEnableGeminiLiveInBottomSheetDescription[] =
    "When enabled, allows Gemini Live when the iOS Gemini bottom sheet "
    "migration is enabled.";

inline constexpr char kEnableIosLiveActivityManagerName[] =
    "Enable iOS Live Activity Manager";
inline constexpr char kEnableIosLiveActivityManagerDescription[] =
    "When enabled, activates management for iOS Live Activities (no "
    "user-visible effect).";

inline constexpr char kEnableLensInOmniboxCopiedImageName[] =
    "Enable Google Lens in the Omnibox for Copied Images";
inline constexpr char kEnableLensInOmniboxCopiedImageDescription[] =
    "When enabled, use Lens to search images from your device clipboard "
    "when Google is the selected search engine, accessible from the omnibox or "
    "popup menu.";

inline constexpr char kEnableLensOnIPadName[] = "Enable Lens on iPad";
inline constexpr char kEnableLensOnIPadDescription[] =
    "When enabled, enables Lens Viewfinder entry points on iPad.";

inline constexpr char kEnableLensViewFinderUnifiedExperienceName[] =
    "Enable LVF Unified Experience";
inline constexpr char kEnableLensViewFinderUnifiedExperienceDescription[] =
    "Enables Lens View Finder unified experience";

inline constexpr char kEnableNewStartupFlowName[] = "EnableNewStartupFlow";
inline constexpr char kEnableNewStartupFlowDescription[] =
    "Enables the EnableNewStartupFlow feature.";

inline constexpr char kEnableReadingListAccountStorageName[] =
    "Enable Reading List Account Storage";
inline constexpr char kEnableReadingListAccountStorageDescription[] =
    "Enable the reading list account storage.";

inline constexpr char kEnableReadingListSignInPromoName[] =
    "Enable Reading List Sign-in promo";
inline constexpr char kEnableReadingListSignInPromoDescription[] =
    "Enable the sign-in promo view in the reading list screen.";

inline constexpr char kEnableTraitCollectionRegistrationName[] =
    "Enable Customizable Trait Registration";
inline constexpr char kEnableTraitCollectionRegistrationDescription[] =
    "When enabled, UI elements will only observe and respond to the UITraits "
    "to which they have been registered.";

inline constexpr char kEnhancedCalendarName[] =
    "Enable Enhanced Calendar integration";
inline constexpr char kEnhancedCalendarDescription[] =
    "When enabled, the enhanced calendar flow will be available to eligible "
    "users when adding a calendar event.";

inline constexpr char kEphemeralBottomSheetName[] = "Ephemeral Bottom Sheet";
inline constexpr char kEphemeralBottomSheetDescription[] =
    "Enables the EphemeralBottomSheet feature.";

inline constexpr char kExplainGeminiEditMenuName[] =
    "Enable Explain Gemini Edit Menu";
inline constexpr char kExplainGeminiEditMenuDescription[] =
    "When enabled, the explain Gemini edit menu will be available to eligible "
    "users when highlighting any text on a web page.";

inline constexpr char kFREAblationName[] = "FRE ablation experiment";
inline constexpr char kFREAblationDescription[] =
    "When enabled, some of the First Run Experience screens are skipped, "
    "depending on the selected arm.";

inline constexpr char kFeedBackgroundRefreshName[] =
    "Enable feed background refresh";
inline constexpr char kFeedBackgroundRefreshDescription[] =
    "Schedules a feed background refresh after some minimum period of time has "
    "passed after the last refresh.";

inline constexpr char kFeedSwipeInProductHelpName[] = "Enable Feed Swipe IPH";
inline constexpr char kFeedSwipeInProductHelpDescription[] =
    "Presents an in-product help on the NTP to promote swiping on the Feed";

inline constexpr char
    kFeedbackEntryPointsRequireCanSubmitFeedbackCapabilityName[] =
        "Feedback Entry Points Require Can Submit Feedback Capability";
inline constexpr char
    kFeedbackEntryPointsRequireCanSubmitFeedbackCapabilityDescription[] =
        "When enabled, feedback entry points require the can_submit_feedback "
        "capability. The entry points are either removed or ignored.";

inline constexpr char kFetchDeviceAuthorizationKeysName[] =
    "Fetch device authorization keys";
inline constexpr char kFetchDeviceAuthorizationKeysDescription[] =
    "Enables fetching device authorization keys for password manager passkeys.";

inline constexpr char kFiveButtonAppBarLayoutName[] =
    "Five Button App Bar Layout";
inline constexpr char kFiveButtonAppBarLayoutDescription[] =
    "Enables a five-button layout for the App Bar, incorporating the forward "
    "and back navigation buttons.";

inline constexpr char kForceStartupSigninPromoName[] =
    "Display the startup sign-in promo";
inline constexpr char kForceStartupSigninPromoDescription[] =
    "When enabled, the startup sign-in promo is always displayed when starting "
    "Chrome.";

inline constexpr char kFreLiveActivityName[] =
    "Enable First Run Experience Live Activity";
inline constexpr char kFreLiveActivityDescription[] =
    "When enabled, starts an iOS Live Activity on the Lock Screen and Dynamic "
    "Island when the user backgrounds Chrome during the First Run Experience. "
    "Requires #enable-live-activity-manager to also be enabled.";

inline constexpr char kFullscreenEasedTransitionsName[] =
    "FullscreenEasedTransitions";
inline constexpr char kFullscreenEasedTransitionsDescription[] =
    "Enables eased, animated threshold transitions into and out of fullscreen.";

inline constexpr char kFullscreenRefactoringName[] = "FullscreenRefactoring";
inline constexpr char kFullscreenRefactoringDescription[] =
    "Enables the FullscreenRefactoring feature.";

inline constexpr char kFullscreenScrollThresholdName[] =
    "Fullscreen Scroll Threshold";
inline constexpr char kFullscreenScrollThresholdDescription[] =
    "When enabled, scrolling must exceed a small threshold before the web view "
    "begins to enter or exit fullscreen.";

inline constexpr char kFullscreenSmoothScrollingName[] =
    "Fullscreen Smooth Scrolling";
inline constexpr char kFullscreenSmoothScrollingDescription[] =
    "When enabled, the web view's insets are updated for scoll events. If "
    "disabled, the the web view's frame are updated.";

inline constexpr char kFullscreenTransitionSpeedName[] =
    "Fullscreen Transition Speed Tweaks";
inline constexpr char kFullscreenTransitionSpeedDescription[] =
    "When enabled, the speed of the fullscreen' transition is "
    "increased-decreased.";

inline constexpr char kGeminiActorName[] = "Gemini Actor";
inline constexpr char kGeminiActorDescription[] = "Enables the Gemini Actor.";

inline constexpr char kGeminiAureusName[] = "Gemini Aureus";
inline constexpr char kGeminiAureusDescription[] =
    "Enables Project Aureus quota enforcement and usage limits for Gemini.";

inline constexpr char kGeminiBinaryMigrationName[] = "Gemini Binary Migration";
inline constexpr char kGeminiBinaryMigrationDescription[] =
    "Enables the binary network migration for Gemini.";

inline constexpr char kGeminiContextualSuggestionsCuesName[] =
    "Gemini Contextual Suggestions Cues";
inline constexpr char kGeminiContextualSuggestionsCuesDescription[] =
    "Enables Gemini contextual suggestions cues framework.";

inline constexpr char kGeminiContextualSuggestionsCuesUiModeName[] =
    "Gemini Contextual Suggestions Cues UI Mode";
inline constexpr char kGeminiContextualSuggestionsCuesUiModeDescription[] =
    "Selects the UI presentation mode for Gemini contextual suggestions cues "
    "(Infobar Then Omnibox Chip, Infobar Only, or Omnibox Chip Only).";

inline constexpr char kGeminiCoordinatorTeardownFixName[] =
    "Gemini Coordinator Teardown Fix";
inline constexpr char kGeminiCoordinatorTeardownFixDescription[] =
    "Enables the teardown crash fix for Gemini First Run Coordinator.";

inline constexpr char kGeminiExperimentalGuidedOnboardingName[] =
    "Gemini Experimental Guided Onboarding driven by the SDK.";
inline constexpr char kGeminiExperimentalGuidedOnboardingDescription[] =
    "Enables the experimental Gemini guided onboarding. Meant for "
    "experiments only.";

inline constexpr char kGeminiFREExperimentName[] = "Gemini FRE Experiment";

inline constexpr char kGeminiFREExperimentDescription[] =
    "Enables the experimental Gemini First Run Experience";

inline constexpr char kGeminiFRERefactorName[] = "Gemini FRE Refactor";
inline constexpr char kGeminiFRERefactorDescription[] =
    "Enables the refactored Gemini First Run Experience UI.";

inline constexpr char kGeminiHostExperimentIDsName[] =
    "Gemini Host Experiment IDs";
inline constexpr char kGeminiHostExperimentIDsDescription[] =
    "Passes active Chrome iOS Finch GWS variation IDs to the embedded Gemini "
    "iOS SDK.";

inline constexpr char kGeminiInsightsChipAblationName[] =
    "Gemini Insights Chip Ablation";
inline constexpr char kGeminiInsightsChipAblationDescription[] =
    "When enabled, the generic Gemini suggestion chip is disabled.";

inline constexpr char kGeminiLiveDormantReasonsName[] =
    "Gemini Live Dormant Reasons";
inline constexpr char kGeminiLiveDormantReasonsDescription[] =
    "Enables dormant reasons (i.e., reasons to switch to chat) for Gemini Live "
    "session.";

inline constexpr char kGeminiLiveName[] = "GeminiLive";
inline constexpr char kGeminiLiveDescription[] = "Enables Gemini Live.";

inline constexpr char kGeminiLuminousName[] = "Gemini Luminous";
inline constexpr char kGeminiLuminousDescription[] =
    "Enables Gemini Luminous UI.";

inline constexpr char kGeminiModelQualityClientIDName[] =
    "Gemini Feedback Data Donation";
inline constexpr char kGeminiModelQualityClientIDDescription[] =
    "When enabled, Gemini feedback offers an option to donate conversation "
    "data to help improve Gemini.";

inline constexpr char kGeminiMultiTabContextName[] = "Gemini Multi Tab Context";
inline constexpr char kGeminiMultiTabContextDescription[] =
    "Enables attaching multiple tabs in Gemini.";

inline constexpr char kGeminiNativeHeaderName[] = "Gemini Native Header";
inline constexpr char kGeminiNativeHeaderDescription[] =
    "When enabled, replaces the Gemini SDK header with the Chrome native "
    "header. Requires 'iOS Gemini Bottom Sheet Migration' to be enabled.";

inline constexpr char kGeminiPreciseLocationName[] = "BWG Precise Location";
inline constexpr char kGeminiPreciseLocationDescription[] =
    "When enabled, the precise location row is shown in BWG settings.";

inline constexpr char kGeminiQuizzesName[] = "GeminiQuizzes";
inline constexpr char kGeminiQuizzesDescription[] =
    "Enables the GeminiQuizzes feature.";

inline constexpr char kGeminiUnaryMigrationName[] = "Gemini Unary Migration";
inline constexpr char kGeminiUnaryMigrationDescription[] =
    "Enables the unary network migration for Gemini.";

inline constexpr char kGeneralizedGeminiEntryFlowName[] =
    "Generalized Gemini Entry Flow";
inline constexpr char kGeneralizedGeminiEntryFlowDescription[] =
    "Generalizes the Gemini entry flow to handle auth and eligibility outside "
    "of the Page Action Menu.";

inline constexpr char kGlassToolbarName[] = "GlassToolbar";
inline constexpr char kGlassToolbarDescription[] =
    "Enables the GlassToolbar feature.";

inline constexpr char kGlicActorAutofillName[] = "Actor autofill";
inline constexpr char kGlicActorAutofillDescription[] =
    "Enables autofill actions for the actor tools on iOS. Specific fillable "
    "types may also need to be enabled.";

inline constexpr char kGreyImageCIFilterName[] = "Grey Image CIFilter";
inline constexpr char kGreyImageCIFilterDescription[] =
    "Uses Core Image CIFilter instead of UIGraphicsImageRenderer for "
    "grayscale image rendering.";

inline constexpr char kHandleMdmErrorsForDasherAccountsName[] =
    "Mdm error handling for dasher accounts";
inline constexpr char kHandleMdmErrorsForDasherAccountsDescription[] =
    "Enables the mdm error handling feature for dasher accounts";

inline constexpr char kHideToolbarName[] = "Hide Toolbar";
inline constexpr char kHideToolbarDescription[] =
    "When enabled, adds a button in the long press omnibox menu that forces "
    "the fullscreen mode on iOS.";

inline constexpr char kHttpsUpgradesName[] = "HTTPS Upgrades";
inline constexpr char kHttpsUpgradesDescription[] =
    "When enabled, eligible navigations will automatically be upgraded to "
    "HTTPS.";

inline constexpr char kIOSActorSuppressDialogsName[] =
    "iOS Actor Suppress Dialogs";
inline constexpr char kIOSActorSuppressDialogsDescription[] =
    "When enabled, permission-gated web API requests (such as camera, "
    "microphone, and geolocation) made while an AI agent is acting on the "
    "tab are automatically denied without prompting the user.";

inline constexpr char kIOSActorToolsName[] = "iOS Actor Tools";
inline constexpr char kIOSActorToolsDescription[] =
    "Enables all actor tools on iOS.";

inline constexpr char kIOSBackendPromoCustomUIName[] =
    "IOS Backend Promo Custom UI";
inline constexpr char kIOSBackendPromoCustomUIDescription[] =
    "Enables custom UI presentation for Backend Promo (GNP) messages.";

inline constexpr char kIOSBackendPromoServiceIntegrationName[] =
    "IOS Backend Promo Service Integration";
inline constexpr char kIOSBackendPromoServiceIntegrationDescription[] =
    "Enables Backend Promo Service integration.";

inline constexpr char kIOSBackgroundMetricsName[] = "iOS Background Metrics";
inline constexpr char kIOSBackgroundMetricsDescription[] =
    "Enables periodic UMA metrics log rotation and uploading in the "
    "background.";

inline constexpr char kIOSBrowserEditMenuMetricsName[] =
    "Browser edit menu metrics";
inline constexpr char kIOSBrowserEditMenuMetricsDescription[] =
    "Collect metrics for edit menu usage.";

inline constexpr char kIOSChooseFromDriveSignedOutName[] =
    "Choose from Drive Signed Out";
inline constexpr char kIOSChooseFromDriveSignedOutDescription[] =
    "Enables the Choose from Drive feature to signed out users.";

inline constexpr char kIOSCobaltDeveloperModeName[] =
    "IOS Cobalt Developer Mode";
inline constexpr char kIOSCobaltDeveloperModeDescription[] =
    "Enables the developer mode of the Cobalt feature on iOS.";

inline constexpr char kIOSCobaltName[] = "IOS Cobalt";
inline constexpr char kIOSCobaltDescription[] =
    "Enables the Cobalt feature on iOS.";

inline constexpr char kIOSDateToCalendarSignedOutName[] =
    "Date to Calendar Signed Out";
inline constexpr char kIOSDateToCalendarSignedOutDescription[] =
    "When enabled, signed-out users can long-press detected dates to access "
    "the 'Add to Google Calendar' feature.";

inline constexpr char kIOSDefaultBrowserContextualPromoName[] =
    "Contextual Default Browser Promo";
inline constexpr char kIOSDefaultBrowserContextualPromoDescription[] =
    "Enables the contextual default browser promo half-sheet.";

inline constexpr char kIOSDeviceTrustConnectorName[] =
    "iOS Device Trust Connector";
inline constexpr char kIOSDeviceTrustConnectorDescription[] =
    "Enables the enterprise Device Trust Connector on iOS, which exposes the "
    "chrome.enterprise.deviceTrust attestation API on allowlisted pages.";

inline constexpr char kIOSEnableCloudProfileReportingName[] =
    "Enable profile reporting on iOS";
inline constexpr char kIOSEnableCloudProfileReportingDescription[] =
    "When enabled, profile reports will be reported to the user's "
    "organization.";

inline constexpr char kIOSEnableRealtimeEventReportingName[] =
    "Enable realtime event reporting on iOS";
inline constexpr char kIOSEnableRealtimeEventReportingDescription[] =
    "When enabled, realtime events will be reported to the user's "
    "organization.";

inline constexpr char kIOSExpandedSetupListName[] = "Expanded Setup List";
inline constexpr char kIOSExpandedSetupListDescription[] =
    "Enables a feature that adds new items in the Setup List.";

inline constexpr char kIOSExpandedTipsName[] = "Expanded Tips Notifications";
inline constexpr char kIOSExpandedTipsDescription[] =
    "Enables a feature that adds several new Tips Notifications that can be "
    "sent.";

inline constexpr char kIOSGeminiBottomSheetMigrationName[] =
    "iOS Gemini Bottom Sheet Migration";
inline constexpr char kIOSGeminiBottomSheetMigrationDescription[] =
    "Enables presenting the Gemini Floaty embedded in a bottom sheet instead"
    " of a overlay view. This feature requires both 'Gemini Copresence'"
    " and 'Assistant Container' features to be enabled.";

inline constexpr char kIOSGeolocationSitePermissionsName[] =
    "iOS Geolocation Site Permissions";
inline constexpr char kIOSGeolocationSitePermissionsDescription[] =
    "Enables site-level geolocation permissions and Site Settings on iOS 27+. "
    "Requires 'New Geolocation Permission Delegate' to be enabled.";

inline constexpr char kIOSLevelUpName[] = "Level Up";
inline constexpr char kIOSLevelUpDescription[] =
    "Enables the 'Level Up' feature on iOS.";

inline constexpr char kIOSMiniMapLinkifiedAddressName[] =
    "Enables Maps Native Preview for linkified addresses";
inline constexpr char kIOSMiniMapLinkifiedAddressDescription[] =
    "When enabled, linkified addresses open Maps Native Preview instead of "
    "mini map";

inline constexpr char kIOSOmniboxAimServerEligibilityEnName[] =
    "AIM Server Eligibility EN locales";
inline constexpr char kIOSOmniboxAimServerEligibilityEnDescription[] =
    "Enable AIM server eligibility checks for EN locales.";

inline constexpr char kIOSOmniboxAimServerEligibilityName[] =
    "AIM Server Eligibility";
inline constexpr char kIOSOmniboxAimServerEligibilityDescription[] =
    "Enable AIM server eligibility checks for all locales.";

inline constexpr char kIOSOmniboxAimShortcutName[] =
    "Enable the omnibox aim shortcut";
inline constexpr char kIOSOmniboxAimShortcutDescription[] =
    "When enabled, an aim shortcut entrypoint will be displayed when the "
    "omnibox is on edit mode.";

inline constexpr char kIOSOneTapMiniMapRestrictionsName[] =
    "Revalidate detected addresses for one tap Mini Map.";
inline constexpr char kIOSOneTapMiniMapRestrictionsDescription[] =
    "Different restrictions to block false positive for one tap Mini Map.";

inline constexpr char kIOSPasskeyConditionalLoginWithShimName[] =
    "Conditional Passkey Login with JS Shim";
inline constexpr char kIOSPasskeyConditionalLoginWithShimDescription[] =
    "Enables conditional passkey logins via a Javascript shim, bypassing the "
    "iOS Credential Provider Extension.";

inline constexpr char kIOSPasskeyModalLoginWithShimName[] =
    "Modal Passkey Login with JS Shim";
inline constexpr char kIOSPasskeyModalLoginWithShimDescription[] =
    "Enables modal passkey logins via a Javascript shim, bypassing the iOS "
    "Credential Provider Extension.";

inline constexpr char kIOSPasswordAutoSubmissionName[] =
    "Auto Submission for Password Autofill";
inline constexpr char kIOSPasswordAutoSubmissionDescription[] =
    "Enables automatic submission of password forms when filling credentials.";

inline constexpr char kIOSPasswordManagerSortAndFilterName[] =
    "Password Manager Sort and Filter";
inline constexpr char kIOSPasswordManagerSortAndFilterDescription[] =
    "Enables sorting and credential filter chips in the Password Manager UI.";

inline constexpr char kIOSProvidesAppNotificationSettingsName[] =
    "IOS Provides App Notification Settings";
inline constexpr char kIOSProvidesAppNotificationSettingsDescription[] =
    "Enabled integration with iOS's ProvidesAppNotificationSettings feature.";

inline constexpr char kIOSSaveToPhotosSignedOutName[] =
    "Save to Photos Signed Out";
inline constexpr char kIOSSaveToPhotosSignedOutDescription[] =
    "Enables the Save to Photos feature to signed out users.";

inline constexpr char kIOSSettingsDefaultBrowserPromoV2Name[] =
    "Settings Default Browser Promo V2";
inline constexpr char kIOSSettingsDefaultBrowserPromoV2Description[] =
    "When enabled, shows the Default Browser Promo V2 in Settings.";

inline constexpr char kIOSSignalSharingName[] = "iOS Signal Sharing";
inline constexpr char kIOSSignalSharingDescription[] =
    "Enables enterprise signal sharing on iOS.";

inline constexpr char kIOSSoftLockName[] = "Soft Lock on iOS";
inline constexpr char kIOSSoftLockDescription[] =
    "Enables experimental Soft Lock on iOS.";

inline constexpr char kIOSSupportMediaCapturePoliciesName[] =
    "iOS Support Media Capture Policies";
inline constexpr char kIOSSupportMediaCapturePoliciesDescription[] =
    "Enables the media capture policies feature on iOS.";

inline constexpr char kIOSTabRemindersName[] = "Tab Reminders";
inline constexpr char kIOSTabRemindersDescription[] =
    "Enables the Tab Reminder notifications feature on iOS.";

inline constexpr char kIOSTrustedVaultNotificationName[] =
    "Enable the trusted vault notification on iOS";
inline constexpr char kIOSTrustedVaultNotificationDescription[] =
    "When enabled and when the trusted vault key is missing, the provisional "
    "notification will be delivered.";

inline constexpr char kIOSUnifiedManualFallbackSheetName[] =
    "Unified Manual Fallback Sheet";
inline constexpr char kIOSUnifiedManualFallbackSheetDescription[] =
    "Enables the unified manual fallback bottom sheet with a single entry "
    "point, all Autofill entity categories, and entity detail views on iOS.";

inline constexpr char kIdentityConfirmationSnackbarName[] =
    "Identity Confirmation Snackbar";
inline constexpr char kIdentityConfirmationSnackbarDescription[] =
    "When enabled, the identity confirmation snackbar will show on startup.";

inline constexpr char kImportExportFlagsName[] = "Import and export flags";
inline constexpr char kImportExportFlagsDescription[] =
    "Enables importing and exporting flags from chrome://flags.";

inline constexpr char kInProductHelpDemoModeName[] =
    "In-Product Help Demo Mode";
inline constexpr char kInProductHelpDemoModeDescription[] =
    "When enabled, in-product help promotions occur exactly once per cold "
    "start. Enabled causes all in-product help promotions to occur. Enabling "
    "an individual promotion causes that promotion but no other promotions to "
    "occur.";

inline constexpr char kIncludeSystemLogInFeedbackName[] =
    "Include system log in feedback";
inline constexpr char kIncludeSystemLogInFeedbackDescription[] =
    "When enabled, system log will be included in user feedback reports.";

inline constexpr char kIndicateIdentityErrorInOverflowMenuName[] =
    "Indicate Identity Error in Overflow Menu";
inline constexpr char kIndicateIdentityErrorInOverflowMenuDescription[] =
    "When enabled, the Overflow Menu indicates the identity error with an "
    "error badge on the Settings destination";

inline constexpr char kInfobarBannerRevampName[] = "Infobar Banner Revamp";
inline constexpr char kInfobarBannerRevampDescription[] =
    "Enables the revamped UI design for Infobar Banner.";

inline constexpr char kLensBypassCompressionForC2paName[] =
    "Lens Bypass Compression for C2PA";
inline constexpr char kLensBypassCompressionForC2paDescription[] =
    "Bypasses image downscaling and compression if a C2PA metadata urn is "
    "detected, ensuring provenance is preserved during upload. Works across "
    "all surfaces.";

inline constexpr char kLensCameraNoStillOutputRequiredName[] =
    "Lens camera avoids creating unused outputs";
inline constexpr char kLensCameraNoStillOutputRequiredDescription[] =
    "When enabled, Lens camera doesn't create unused still output.";

inline constexpr char kLensCameraUnbinnedCaptureFormatsPreferredName[] =
    "Lens camera prefers unbinned formats";
inline constexpr char kLensCameraUnbinnedCaptureFormatsPreferredDescription[] =
    "When enabled, Lens camera prefers unbinned pixel formats.";

inline constexpr char kLensComposeboxIdentityDelegationName[] =
    "Lens Composebox Identity Delegation";
inline constexpr char kLensComposeboxIdentityDelegationDescription[] =
    "Enables identity delegation in the Lens composebox.";

inline constexpr char kLensContinuousZoomEnabledName[] =
    "Enable Lens camera continuous zoom";
inline constexpr char kLensContinuousZoomEnabledDescription[] =
    "When enabled, Lens camera supports continuous zoom.";

inline constexpr char kLensFollowupsFullHeightEnabledName[] =
    "Lens followups full height enabled";
inline constexpr char kLensFollowupsFullHeightEnabledDescription[] =
    "Enables followups full height in the Lens overlay.";

inline constexpr char kLensHideLoadingWebResultsPanelName[] =
    "Hide Lens loading web results panel";
inline constexpr char kLensHideLoadingWebResultsPanelDescription[] =
    "When enabled, hides the native loading web results panel shown between "
    "the Lens View Finder and the Lens Web results page.";

inline constexpr char kLensInitialLvfZoomLevel90PercentName[] =
    "Initial Lens camera zoom 90 percent";
inline constexpr char kLensInitialLvfZoomLevel90PercentDescription[] =
    "When enabled, sets the initial Lens camera zoom level to 90 percent.";

inline constexpr char kLensLoadAIMInLensResultPageName[] =
    "Enable loading AIM in the Lens result page";
inline constexpr char kLensLoadAIMInLensResultPageDescription[] =
    "Opens in Lens result page rather than a new tab.";

inline constexpr char kLensOmnientShaderV2EnabledName[] =
    "Enable Lens Omnient Shader V2";
inline constexpr char kLensOmnientShaderV2EnabledDescription[] =
    "When enabled, Lens Omnient will use the new Shader V2";

inline constexpr char kLensOverlayCustomBottomSheetName[] =
    "Use a custom bottom sheet presentation for Lens Overlay";
inline constexpr char kLensOverlayCustomBottomSheetDescription[] =
    "When enabled the system bottom sheet for the Lens result page is "
    "replaced by a custom bottom sheet presentation";

inline constexpr char kLensOverlayEnableLandscapeCompatibilityName[] =
    "Allow Lens overlay to also run in landscape if the feature is enabled";
inline constexpr char kLensOverlayEnableLandscapeCompatibilityDescription[] =
    "When enabled, it allows Lens Overlay to run in landscape orientation";

inline constexpr char kLensOverlayNavigationHistoryName[] =
    "Enable Lens overlay navigation history";
inline constexpr char kLensOverlayNavigationHistoryDescription[] =
    "When enabled, web navigation in the Lens overlay are recorded in browser "
    "history.";

inline constexpr char kLensSendDriveTabUrlsInComposeboxesName[] =
    "Lens Send Drive Tab URLs in Composeboxes";
inline constexpr char kLensSendDriveTabUrlsInComposeboxesDescription[] =
    "Enables sending Google Drive / Docs tab URLs as unresolved URLs in "
    "composeboxes.";

inline constexpr char kLensStreamServiceWebChannelTransportEnabledName[] =
    "Lens stream service web channel transport";
inline constexpr char
    kLensStreamServiceWebChannelTransportEnabledDescription[] =
        "When enabled, uses web channel transport for the stream service.";

inline constexpr char kLensTripleCameraEnabledName[] =
    "Enable Lens triple camera";
inline constexpr char kLensTripleCameraEnabledDescription[] =
    "When enabled, Lens LVF uses virtual triple camera.";

inline constexpr char kLensUseSeparateRequestIdForViewportImagesName[] =
    "Lens Use Separate Request ID for Viewport Images";
inline constexpr char kLensUseSeparateRequestIdForViewportImagesDescription[] =
    "Enables using separate request IDs for page contents vs page viewport "
    "uploads.";

inline constexpr char kLightAppBarName[] = "Light App Bar";
inline constexpr char kLightAppBarDescription[] =
    "When enabled, the App Bar adapts its appearance to follow the user's "
    "preferred light or dark interface style.";

inline constexpr char kLocationBarBadgeMigrationName[] =
    "LocationBarBadgeMigration";
inline constexpr char kLocationBarBadgeMigrationDescription[] =
    "Enables the LocationBarBadgeMigration feature.";

inline constexpr char kLocationBarPerformanceImprovementsName[] =
    "LocationBarPerformanceImprovements";
inline constexpr char kLocationBarPerformanceImprovementsDescription[] =
    "Enables performance improvements for the location bar.";

inline constexpr char kLockBottomToolbarName[] = "Lock bottom toolbar";
inline constexpr char kLockBottomToolbarDescription[] =
    "When enabled, the bottom toolbar will not get collapsed when scrolling "
    "into fullscreen mode.";

inline constexpr char kMVTInBottomSheetName[] = "NTP MVT in Bottom Sheet";
inline constexpr char kMVTInBottomSheetDescription[] =
    "Places the Most Visited Tiles inside the bottom sheet card for the NTP "
    "Redesign.";

inline constexpr char kMagicStackNTPCustomizationTipIosName[] =
    "Magic Stack NTP Customization tip";
inline constexpr char kMagicStackNTPCustomizationTipIosDescription[] =
    "Enables the NTP Customization tip on iOS with Non-Actionable or "
    "Actionable variations";

inline constexpr char kMagicStackNTPThemeTipIosName[] =
    "Magic Stack NTP Theme tip";
inline constexpr char kMagicStackNTPThemeTipIosDescription[] =
    "Enables the NTP Theme tip on iOS with Non-Actionable or Actionable "
    "variations";

inline constexpr char kMagicStackSurfaceAwareRankingName[] =
    "Magic Stack surface-aware ranking";
inline constexpr char kMagicStackSurfaceAwareRankingDescription[] =
    "When enabled, Magic Stack adjusts card ranking based on the surface, "
    "prioritizing Tab Resumption on the Start surface and Shortcuts on the New "
    "Tab Page.";

inline constexpr char kMagicStackTipsNotificationTipIosName[] =
    "Magic Stack Tips Notification tip";
inline constexpr char kMagicStackTipsNotificationTipIosDescription[] =
    "Enables the Tips Notification tip on iOS with Non-Actionable or "
    "Actionable variations";

inline constexpr char kManualLogUploadsInFREName[] =
    "Manual log uploads in the FRE";
inline constexpr char kManualLogUploadsInFREDescription[] =
    "Enables triggering an UMA log upload after each FRE screen.";

inline constexpr char kMeasurementsName[] = "Measurements experience enable";
inline constexpr char kMeasurementsDescription[] =
    "When enabled, one tapping or long pressing on a measurement will trigger "
    "the measurement conversion experience.";

inline constexpr char kMetrickitDeferRegistrationName[] =
    "MetrickitDeferRegistration";
inline constexpr char kMetrickitDeferRegistrationDescription[] =
    "When enabled, the registration of MetricKit subscriber is deferred to "
    "prevent initial payloads from being delivered during app startup.";

inline constexpr char kMetrickitNonCrashReportName[] =
    "Metrickit non-crash reports";
inline constexpr char kMetrickitNonCrashReportDescription[] =
    "Enables sending Metrickit reports for non crash type (hang, "
    "cpu-exception, diskwrite-exception)";

inline constexpr char kMigrateToSigninReauthCoordinatorName[] =
    "Migrate to SigninReauthCoordinator";
inline constexpr char kMigrateToSigninReauthCoordinatorDescription[] =
    "When enabled, primary account reauthentication flows use "
    "SigninReauthCoordinator instead of SigninCoordinator.";

inline constexpr char kMobilePromoOnDesktopName[] = "Mobile Promo On Desktop";
inline constexpr char kMobilePromoOnDesktopDescription[] =
    "When enabled, shows a mobile promo on the desktop new tab page.";

inline constexpr char kMobilePromoOnDesktopRecordActiveDaysName[] =
    "Mobile Promo On Desktop Record Active Days";
inline constexpr char kMobilePromoOnDesktopRecordActiveDaysDescription[] =
    "When enabled, records the user's number of active days for the mobile "
    "promo on desktop.";

inline constexpr char kMobilePromoOnDesktopWave1Name[] =
    "Mobile Promo On Desktop (Wave 1)";
inline constexpr char kMobilePromoOnDesktopWave1Description[] =
    "When enabled, shows a mobile promo with a reminder flow on desktop for "
    "eligible users. This version highlights features not included in the "
    "existing mobile promos.";

inline constexpr char kMobilePromoOnDesktopWave2Name[] =
    "Mobile Promo On Desktop (Wave 2)";
inline constexpr char kMobilePromoOnDesktopWave2Description[] =
    "When enabled, shows a mobile promo with a reminder flow on desktop for "
    "eligible users. This version highlights thematic areas as opposed to "
    "specific features.";

inline constexpr char kModelBasedPageClassificationName[] =
    "Model Based Page Classification";
inline constexpr char kModelBasedPageClassificationDescription[] =
    "Enables the model based page classification.";

inline constexpr char kMostVisitedTilesHorizontalRenderGroupName[] =
    "MVTiles Horizontal Render Group";
inline constexpr char kMostVisitedTilesHorizontalRenderGroupDescription[] =
    "When enabled, the MV tiles are represented as individual matches";

inline constexpr char kNTPBackgroundDownsampleImageName[] =
    "NTP Background Downsample Image";
inline constexpr char kNTPBackgroundDownsampleImageDescription[] =
    "Downsamples user-uploaded NTP background images to screen size, "
    "reducing memory usage.";

inline constexpr char kNativeFindInPageName[] = "Native Find in Page";
inline constexpr char kNativeFindInPageDescription[] =
    "When enabled, the JavaScript implementation of the Find in Page feature "
    "is replaced with a native implementation which also enables searching "
    "text in PDF files. Available for iOS 16 or later.";

inline constexpr char kNewGeolocationPermissionDelegateName[] =
    "New Geolocation Permission Delegate";
inline constexpr char kNewGeolocationPermissionDelegateDescription[] =
    "Enables the new geolocation permission delegate feature to help users "
    "manage location permission updates when sharing their location with the "
    "browser.";

inline constexpr char kNewTabPageEphemeralThemeName[] =
    "New Tab Page Ephemeral Theme";
inline constexpr char kNewTabPageEphemeralThemeDescription[] =
    "Enables custom ephemeral color palettes on the New Tab Page configured "
    "via Finch parameters.";

inline constexpr char kNewTabPageFieldTrialName[] =
    "New tab page features that target new users";
inline constexpr char kNewTabPageFieldTrialDescription[] =
    "Enables new tab page features that are available on first run for new "
    "Chrome iOS users.";

inline constexpr char kNewTabPageRedesignName[] = "New Tab Page Redesign";
inline constexpr char kNewTabPageRedesignDescription[] =
    "Enables the redesigned New Tab Page on iOS (iPhone only).";

inline constexpr char kNewTabPageUICleanupName[] = "New Tab Page UI cleanup";
inline constexpr char kNewTabPageUICleanupDescription[] =
    "Enables a UI refresh on the New Tab Page with updated padding, fakebox "
    "styling, and color improvements. Different variations adjust the "
    "spacing between modules.";

inline constexpr char kNextOldDesignName[] = "NextOldDesign";
inline constexpr char kNextOldDesignDescription[] =
    "Enables the NextOldDesign feature.";

inline constexpr char kNonModalSignInPromoName[] = "Non-modal sign-in promo";
inline constexpr char kNonModalSignInPromoDescription[] =
    "Enables a non-modal sign-in promo that prompts users to sign in.";

inline constexpr char kNotificationCollisionManagementName[] =
    "Notification collision management";
inline constexpr char kNotificationCollisionManagementDescription[] =
    "Enables delays to notifications to space them out more";

inline constexpr char kNtpAlphaBackgroundCollectionsName[] =
    "Enable alpha background collections";
inline constexpr char kNtpAlphaBackgroundCollectionsDescription[] =
    "When enabled, the alpha background collections are available on the NTP.";

inline constexpr char kNtpComposeboxUsesChromeComposeClientName[] =
    "Enable composebox to use the suggest chrome compose client";
inline constexpr char kNtpComposeboxUsesChromeComposeClientDescription[] =
    "When enabled, the composebox will use the suggest chrome compose client "
    "when AIM is enabled";

inline constexpr char kOmniboxCrashFixKillSwitchName[] =
    "OmniboxCrashFixKillSwitch";
inline constexpr char kOmniboxCrashFixKillSwitchDescription[] =
    "Enables the OmniboxCrashFixKillSwitch feature.";

inline constexpr char kOmniboxCrossDeviceTabZeroSuggestName[] =
    "Omnibox Cross-Device Tab Zero Suggest";
inline constexpr char kOmniboxCrossDeviceTabZeroSuggestDescription[] =
    "Enables showing cross-device tabs in the omnibox zero-state.";

inline constexpr char kOmniboxGroupingFrameworkForTypedSuggestionsName[] =
    "Omnibox Grouping Framework for Typed Suggestions";
inline constexpr char
    kOmniboxGroupingFrameworkForTypedSuggestionsDescription[] =
        "Enables an alternative grouping implementation for omnibox "
        "autocompletion.";

inline constexpr char kOmniboxGroupingFrameworkForZPSName[] =
    "Omnibox Grouping Framework for ZPS";
inline constexpr char kOmniboxGroupingFrameworkForZPSDescription[] =
    "Enables an alternative grouping implementation for omnibox "
    "autocompletion.";

inline constexpr char kOmniboxHttpsUpgradesName[] = "Omnibox HTTPS upgrades";
inline constexpr char kOmniboxHttpsUpgradesDescription[] =
    "Enables HTTPS upgrades for omnibox navigations typed without a scheme";

inline constexpr char kOmniboxInspireMeSignedOutName[] =
    "Omnibox Trending Queries For Signed-Out users";
inline constexpr char kOmniboxInspireMeSignedOutDescription[] =
    "When enabled, appends additional suggestions based on local trends and "
    "optionally extends the ZPS limit (for signed out users).";

inline constexpr char kOmniboxLocalHistoryZeroSuggestBeyondNTPName[] =
    "Allow local history zero-prefix suggestions beyond NTP";
inline constexpr char kOmniboxLocalHistoryZeroSuggestBeyondNTPDescription[] =
    "Enables local history zero-prefix suggestions in every context in which "
    "the remote zero-prefix suggestions are enabled.";

inline constexpr char kOmniboxMaxURLMatchesName[] = "Omnibox Max URL matches";
inline constexpr char kOmniboxMaxURLMatchesDescription[] =
    "Limit the number of URL suggestions in the omnibox. The omnibox will "
    "still display more than MaxURLMatches if there are no non-URL suggestions "
    "to replace them.";

inline constexpr char kOmniboxMlLogUrlScoringSignalsName[] =
    "Log Omnibox URL Scoring Signals";
inline constexpr char kOmniboxMlLogUrlScoringSignalsDescription[] =
    "Enables Omnibox to log scoring signals of URL suggestions.";

inline constexpr char kOmniboxMlUrlPiecewiseMappedSearchBlendingName[] =
    "Omnibox ML Scoring with Piecewise Score Mapping";
inline constexpr char kOmniboxMlUrlPiecewiseMappedSearchBlendingDescription[] =
    "Specifies how to blend URL ML scores and search traditional scores using "
    "a piecewise ML score mapping function.";

inline constexpr char kOmniboxMlUrlScoreCachingName[] =
    "Omnibox ML URL Score Caching";
inline constexpr char kOmniboxMlUrlScoreCachingDescription[] =
    "Enables in-memory caching of ML URL scores.";

inline constexpr char kOmniboxMlUrlScoringModelName[] =
    "Omnibox URL Scoring Model";
inline constexpr char kOmniboxMlUrlScoringModelDescription[] =
    "Enables ML scoring model for Omnibox URL sugestions.";

inline constexpr char kOmniboxMlUrlScoringName[] = "Omnibox ML URL Scoring";
inline constexpr char kOmniboxMlUrlScoringDescription[] =
    "Enables ML-based relevance scoring for Omnibox URL Suggestions.";

inline constexpr char kOmniboxMlUrlSearchBlendingName[] =
    "Omnibox ML URL Search Blending";
inline constexpr char kOmniboxMlUrlSearchBlendingDescription[] =
    "Specifies how to blend URL ML scores and search traditional scores.";

inline constexpr char kOmniboxOnClobberFocusTypeOnIOSName[] =
    "Omnibox On Clobber Focus Type On IOS";
inline constexpr char kOmniboxOnClobberFocusTypeOnIOSDescription[] =
    "Send ON_CLOBBER focus type for zero-prefix requests with an empty input "
    "on Web/SRP on IOS platform.";

inline constexpr char kOmniboxOnDeviceHeadSuggestionsIncognitoName[] =
    "Omnibox on device head suggestions (incognito only)";
inline constexpr char kOmniboxOnDeviceHeadSuggestionsIncognitoDescription[] =
    "Shows Google head non personalized search suggestions provided by a "
    "compact on device model for incognito";

inline constexpr char kOmniboxOnDeviceHeadSuggestionsNonIncognitoName[] =
    "Omnibox on device head suggestions (non-incognito only)";
inline constexpr char kOmniboxOnDeviceHeadSuggestionsNonIncognitoDescription[] =
    "Shows Google head non personalized search suggestions provided by a "
    "compact on device model for non-incognito";

inline constexpr char kOmniboxOnDeviceTailSuggestionsName[] =
    "Omnibox on device tail suggestions";
inline constexpr char kOmniboxOnDeviceTailSuggestionsDescription[] =
    "Google tail non personalized search suggestions provided by a compact on "
    "device model.";

inline constexpr char kOmniboxPastePromoExperimentName[] =
    "Omnibox Paste Flow Default Browser Promo Experiment";
inline constexpr char kOmniboxPastePromoExperimentDescription[] =
    "Enables non-modal default browser promo experiment arms for Omnibox "
    "navigation.";

inline constexpr char kOmniboxPrerenderOnTouchDownName[] =
    "Omnibox Prerender on Touch Down";
inline constexpr char kOmniboxPrerenderOnTouchDownDescription[] =
    "Prerenders compatible omnibox suggestions when touching down on the "
    "suggestion row.";

inline constexpr char kOmniboxTruncateSearchUrlName[] =
    "Omnibox Truncate Search URL";
inline constexpr char kOmniboxTruncateSearchUrlDescription[] =
    "Truncates search URLs for the original query ('oq') and query ('q') "
    "parameters across various length limits.";

inline constexpr char kOmniboxUIMaxAutocompleteMatchesName[] =
    "Omnibox UI Max Autocomplete Matches";
inline constexpr char kOmniboxUIMaxAutocompleteMatchesDescription[] =
    "Changes the maximum number of autocomplete matches displayed in the "
    "Omnibox UI.";

inline constexpr char kOmniboxZeroSuggestPrefetchingOnSRPName[] =
    "Omnibox Zero Prefix Suggestion Prefetching on SRP";
inline constexpr char kOmniboxZeroSuggestPrefetchingOnSRPDescription[] =
    "Enables prefetching of the zero prefix suggestions for eligible users "
    "on the Search Results page.";

inline constexpr char kOmniboxZeroSuggestPrefetchingOnWebName[] =
    "Omnibox Zero Prefix Suggestion Prefetching on the Web";
inline constexpr char kOmniboxZeroSuggestPrefetchingOnWebDescription[] =
    "Enables prefetching of the zero prefix suggestions for eligible users "
    "on the Web (i.e. non-NTP and non-SRP URLs).";

inline constexpr char kOptimizationGuideDebugLogsName[] =
    "Enable optimization guide debug logs";
inline constexpr char kOptimizationGuideDebugLogsDescription[] =
    "Enables the optimization guide to log and save debug messages that can be "
    "shown in the internals page.";

inline constexpr char kOverflowMenuHomeCustomizationEntrypointName[] =
    "Enable Overflow Menu Entrypoint for Home Customization ";
inline constexpr char kOverflowMenuHomeCustomizationEntrypointDescription[] =
    "When enabled, the entrypoint for home customization on the NTP is moved "
    "from the NTP header to the overflow menu.";

inline constexpr char kOverflowMenuNTPRefactorName[] =
    "NTP Overflow Menu Refactor";
inline constexpr char kOverflowMenuNTPRefactorDescription[] =
    "When enabled, the overflow menu on the NTP is pared down and the entry "
    "point for homepage customization is moved from the NTP header to the "
    "overflow menu.";

inline constexpr char kPageActionMenuAuthFlowName[] =
    "Page Action Menu Auth Flow";
inline constexpr char kPageActionMenuAuthFlowDescription[] =
    "When enabled, the Page Action Menu entry point becomes stable and "
    "supports the Ask Gemini auth flow.";

inline constexpr char kPageActionMenuIconName[] = "PageActionMenuIcon";
inline constexpr char kPageActionMenuIconDescription[] =
    "When enabled, changes the icon for the page action menu entry point.";

inline constexpr char kPageActionMenuName[] = "Page Action Menu";
inline constexpr char kPageActionMenuDescription[] =
    "When enabled, the entry point for the Page Action Menu becomes available "
    "for actions relating to the web page.";

inline constexpr char kPageClassificationName[] = "Page Classification";
inline constexpr char kPageClassificationDescription[] =
    "Enables the page classification framework and configures classification "
    "mode.";

inline constexpr char kPageContextPdfName[] = "Page Context PDF";
inline constexpr char kPageContextPdfDescription[] =
    "Enables PDF support for Page Context in Gemini.";

inline constexpr char kPageToolsFeatureUnavailabilityName[] =
    "PageToolsFeatureUnavailability";
inline constexpr char kPageToolsFeatureUnavailabilityDescription[] =
    "Enables the PageToolsFeatureUnavailability feature.";

inline constexpr char kPasswordManagerActorLoginName[] =
    "Password Manager Actor Login";
inline constexpr char kPasswordManagerActorLoginDescription[] =
    "Enables logging in on websites using actor tools.";

inline constexpr char kPasswordReuseDetectionName[] =
    "PhishGuard password reuse detection";
inline constexpr char kPasswordReuseDetectionDescription[] =
    "Displays warning when user types or pastes a saved password into a "
    "phishing website.";

inline constexpr char kPasswordSaveInContextErrorResolutionName[] =
    "In-flow resolution of errors during password saving";
inline constexpr char kPasswordSaveInContextErrorResolutionDescription[] =
    "Starts the password manager error resolution flow after offering to save "
    "a password.";

inline constexpr char kPasswordSharingName[] = "Enables password sharing";
inline constexpr char kPasswordSharingDescription[] =
    "Enables password sharing between members of the same family.";

inline constexpr char kPersistTabContextName[] =
    "Persist Tab APC and Inner Text";
inline constexpr char kPersistTabContextDescription[] =
    "Enables persisting tab APC and inner text in storage for fast access to "
    "multi-tab context.";

inline constexpr char kPhoneNumberName[] = "Phone number experience enable";
inline constexpr char kPhoneNumberDescription[] =
    "When enabled, one tapping or long pressing on a phone number will trigger "
    "the phone number experience.";

inline constexpr char kPlusButtonInFakeboxName[] =
    "Enable plus button in fakebox NTP";
inline constexpr char kPlusButtonInFakeboxDescription[] =
    "When enabled, the fakebox NTP can contain a plus button for multimodal "
    "actions";

inline constexpr char kPlusButtonMenuInFakeboxName[] =
    "Show the contextual menu directly in the fakebox plus button";
inline constexpr char kPlusButtonMenuInFakeboxDescription[] =
    "When enabled, the fakebox plus button will display the context menu"
    "instead of opening the composebox first";

inline constexpr char kPlusButtonMenuMoreOptionsSubmenuName[] =
    "Group the complete list of plus menu options in a submenu.";
inline constexpr char kPlusButtonMenuMoreOptionsSubmenuDescription[] =
    "When enabled, the full list of options in the plus menu is grouped in a "
    "submenu.";

inline constexpr char kPlusButtonMenuStringUpdatesName[] =
    "Use the updated strings in the plus button menu.";
inline constexpr char kPlusButtonMenuStringUpdatesDescription[] =
    "When enabled, the updated strings and subtitles are shown in the plus "
    "button menu";

inline constexpr char kPlusButtonMenuVerticalListViewName[] =
    "Show the vertical list design for the attachment options in plus button "
    "bottom sheet menu.";
inline constexpr char kPlusButtonMenuVerticalListViewDescription[] =
    "When enabled the vertical list design for the attachment options is used "
    "in the plus button bottom sheet menu.";

inline constexpr char kPriceTrackingPromoName[] =
    "Enables price tracking notification promo card";
inline constexpr char kPriceTrackingPromoDescription[] =
    "Enables being able to show the card in the Magic Stack";

inline constexpr char kRecoverTabsOfLastClosedWindowName[] =
    "Recover Tabs of last closed window";
inline constexpr char kRecoverTabsOfLastClosedWindowDescription[] =
    "Allow the application to attempt to recover the tabs of the last closed "
    "window on startup when possible.";

inline constexpr char kRefactorToolbarsSizeName[] = "Refactor toolbars size";
inline constexpr char kRefactorToolbarsSizeDescription[] =
    "When enabled, the toolbars size does not use broadcaster but observers.";

inline constexpr char kRemoteActorCredentialSharingAlreadyConsentedName[] =
    "Enable pre-consented remote actor credential sharing";
inline constexpr char
    kRemoteActorCredentialSharingAlreadyConsentedDescription[] =
        "When enabled, immediately uploads a single matching password "
        "without waiting for confirmation or reauthentication if the "
        "remote actor request indicates the user has already consented.";

inline constexpr char kRemoteActorCredentialSharingName[] =
    "Enable password sharing with remote actors";
inline constexpr char kRemoteActorCredentialSharingDescription[] =
    "Enables remote actors to request passwords from the signed in Google "
    "account. When requested, the user will be prompted to select a password "
    "and authenticate.";

inline constexpr char kRemoteActorCredentialSharingNoPasswordsUIName[] =
    "Enable the no-passwords UI for remote actor credential sharing";
inline constexpr char kRemoteActorCredentialSharingNoPasswordsUIDescription[] =
    "When enabled, shows an informational screen in the remote actor "
    "credential bottom sheet when no saved password is found for the requested "
    "site, instead of returning immediately to the actor.";

inline constexpr char kRemoteActorCredentialSharingSaveNewCredentialName[] =
    "Enable saving new credentials for remote actors";
inline constexpr char
    kRemoteActorCredentialSharingSaveNewCredentialDescription[] =
        "When enabled, remote actors can request saving a newly provided "
        "credential. When disabled, incoming add-password requests are "
        "ignored.";

inline constexpr char kRemoteActorCredentialSharingUploadNewCredentialName[] =
    "Enable uploading new credentials for remote actors";
inline constexpr char
    kRemoteActorCredentialSharingUploadNewCredentialDescription[] =
        "When enabled, newly saved credentials are also shared with the remote "
        "actor. When disabled, credentials are saved to Google Password "
        "Manager without sharing them with the remote actor.";

inline constexpr char kRemoveExcessNTPsExperimentName[] =
    "Remove extra New Tab Pages";
inline constexpr char kRemoveExcessNTPsExperimentDescription[] =
    "When enabled, extra tabs with the New Tab Page open and no navigation "
    "history will be removed.";

inline constexpr char kSaasUsageReportingName[] = "Saas Usage Reporting";
inline constexpr char kSaasUsageReportingDescription[] =
    "Enable reporting of SaaS usage. This feature only takes effect if a "
    "related enterprise policy is also configured by an administrator.";

inline constexpr char kSafeBrowsingAvailableName[] =
    "Make Safe Browsing available";
inline constexpr char kSafeBrowsingAvailableDescription[] =
    "When enabled, navigation URLs are compared to Safe Browsing blocklists, "
    "subject to an opt-out preference.";

inline constexpr char kSafeBrowsingHashPrefixRealTimeLookupsOnIncognitoName[] =
    "Safe Browsing Hash Prefix Real Time Lookups on Incognito";
inline constexpr char
    kSafeBrowsingHashPrefixRealTimeLookupsOnIncognitoDescription[] =
        "Enable checking URLs through Safe Browsing hash-prefix real-time "
        "lookups on Incognito mode.";

inline constexpr char kSafeBrowsingLocalListsUseSBv5Name[] =
    "Safe Browsing Local Lists use v5 API";
inline constexpr char kSafeBrowsingLocalListsUseSBv5Description[] =
    "Fetch and check local lists using the Safe Browsing v5 API instead of the "
    "v4 Update API.";

inline constexpr char kSafeBrowsingRealTimeLookupName[] =
    "Enable real-time Safe Browsing";
inline constexpr char kSafeBrowsingRealTimeLookupDescription[] =
    "When enabled, navigation URLs are checked using real-time queries to Safe "
    "Browsing servers, subject to an opt-in preference.";

inline constexpr char kSafeBrowsingTrustedURLName[] =
    "Enable the Trusted URL for Safe Browsing";
inline constexpr char kSafeBrowsingTrustedURLDescription[] =
    "When enabled, chrome://safe-browsing will be accessible.";

inline constexpr char kSearchEngineChoiceScreenSnackbarName[] =
    "Search Engine Choice Screen Snackbar";
inline constexpr char kSearchEngineChoiceScreenSnackbarDescription[] =
    "Enables a snackbar after the search engine choice screen.";

inline constexpr char kSegmentationPlatformEphemeralCardRankerName[] =
    "Segmentation platform ephemeral card ranker";
inline constexpr char kSegmentationPlatformEphemeralCardRankerDescription[] =
    "Enables the Ephemeral Card ranker for the segmentation platform service "
    "to rank Magic Stack ephemeral modules on iOS.";

inline constexpr char kSendTabToSelfEnhancedHandoffName[] =
    "Send Tab To Self enhanced handoff";
inline constexpr char kSendTabToSelfEnhancedHandoffDescription[] =
    "Enables an enhanced version of Send Tab To Self that propagates more "
    "information, such as form fields, and updates various UIs.";

inline constexpr char kSharedHighlightingIOSName[] =
    "Enable Shared Highlighting features";
inline constexpr char kSharedHighlightingIOSDescription[] =
    "Adds a Link to Text option in the Edit Menu which generates URLs with a "
    "text fragment.";

inline constexpr char kShowAutofillTypePredictionsName[] =
    "Show Autofill predictions";
inline constexpr char kShowAutofillTypePredictionsDescription[] =
    "Annotates web forms with Autofill field type predictions as placeholder "
    "text.";

inline constexpr char kSmartTabGroupingName[] = "Enable Smart Tab Grouping";
inline constexpr char kSmartTabGroupingDescription[] =
    "When enabled, users will have access to use the smart tab grouping "
    "feature in the tab grid.";

inline constexpr char kSmoothScrollingUseDelegateName[] =
    "Fullscreen Smooth Scrolling No Broadcaster";
inline constexpr char kSmoothScrollingUseDelegateDescription[] =
    "When enabled, the SmoothScrollingDefault experiment uses the regular "
    "UIScrollViewDelegate instead of KVO and broadcasting.";

inline constexpr char kSnapshotBackgroundDecodeName[] =
    "Snapshot Background Decode";
inline constexpr char kSnapshotBackgroundDecodeDescription[] =
    "Enables decoding tab snapshot images on the background thread pool.";

inline constexpr char kSnapshotCompressedJPEGQualityName[] =
    "Snapshot Compressed JPEG Quality";
inline constexpr char kSnapshotCompressedJPEGQualityDescription[] =
    "Reduces snapshot JPEG quality from 1.0 to 0.97 for visually lossless "
    "compression, reducing file size by ~3-5x.";

inline constexpr char kSnapshotConcurrentAccessName[] =
    "Snapshot Concurrent Access";
inline constexpr char kSnapshotConcurrentAccessDescription[] =
    "Enables concurrent reading, writing, and decoding of tab snapshot images "
    "on the background thread pool.";

inline constexpr char kSnapshotDownsampleImageName[] =
    "Snapshot Downsample Image";
inline constexpr char kSnapshotDownsampleImageDescription[] =
    "Downsamples tab snapshots to 70% resolution before writing to disk, "
    "reducing storage and I/O while keeping full resolution in memory.";

inline constexpr char kStartSurfaceUserSettingName[] =
    "Start Surface User Setting";
inline constexpr char kStartSurfaceUserSettingDescription[] =
    "Enables the user setting toggle to control the Start Surface.";

inline constexpr char kSupportGoogleOneDeepLinkName[] =
    "Support Google One Deep Link";
inline constexpr char kSupportGoogleOneDeepLinkDescription[] =
    "Enables deep linking to Google One management screen on startup.";

inline constexpr char kSuspiciousSiteWarningsName[] =
    "Suspicious Site Warnings";
inline constexpr char kSuspiciousSiteWarningsDescription[] =
    "Enables warnings on sites that Safe Browsing deem to be suspicious.";

inline constexpr char kSyncAIThreadsName[] = "Sync AI Threads";
inline constexpr char kSyncAIThreadsDescription[] =
    "Enables syncing of AI threads across devices.";

inline constexpr char kSyncAccountSettingsName[] = "Sync account settings";
inline constexpr char kSyncAccountSettingsDescription[] =
    "Enables syncing account settings to the server.";

inline constexpr char kSyncAutofillValuableMetadataName[] =
    "Sync autofill valuable metadata";
inline constexpr char kSyncAutofillValuableMetadataDescription[] =
    "Enables syncing valuable metadata for autofill to the server.";

inline constexpr char kSyncAutofillValuableName[] = "Sync autofill valuable";
inline constexpr char kSyncAutofillValuableDescription[] =
    "Enables syncing valuable for autofill to the server.";

inline constexpr char kSyncContextualTaskName[] = "Sync Contextual Task";
inline constexpr char kSyncContextualTaskDescription[] =
    "Enables syncing of contextual tasks.";

inline constexpr char kSyncEncryptedTabContextName[] =
    "Sync Encrypted Tab Context";
inline constexpr char kSyncEncryptedTabContextDescription[] =
    "Enables syncing of Encrypted Tab Context across devices.";

inline constexpr char kSyncSandboxName[] = "Use Chrome Sync sandbox";
inline constexpr char kSyncSandboxDescription[] =
    "Connects to the testing server for Chrome Sync.";

inline constexpr char kSyncThemesIosName[] = "Enable Sync Themes on iOS";
inline constexpr char kSyncThemesIosDescription[] =
    "Enables syncing of themes across iOS devices.";

inline constexpr char kSyncWalletFlightReservationsName[] =
    "Sync wallet flight reservations";
inline constexpr char kSyncWalletFlightReservationsDescription[] =
    "Enables syncing flight reservations in the wallet to the server.";

inline constexpr char kSyncWalletVehicleRegistrationsName[] =
    "Sync wallet vehicle registrations";
inline constexpr char kSyncWalletVehicleRegistrationsDescription[] =
    "Enables syncing vehicle registrations in the wallet to the server.";

inline constexpr char kTTCEnabledName[] = "TTCEnabled";
inline constexpr char kTTCEnabledDescription[] = "Enables the TTC prototype.";

inline constexpr char kTabGroupInOverflowMenuName[] =
    "Enable the Tab Group button in the overflow menu";
inline constexpr char kTabGroupInOverflowMenuDescription[] =
    "When enabled, a Tab Group button will appear in the overflow menu.";

inline constexpr char kTabGroupIndicatorName[] = "Tab Group Indicator";
inline constexpr char kTabGroupIndicatorDescription[] =
    "When enabled, displays a tab group indicator next to the omnibox.";

inline constexpr char kTabGroupSyncName[] = "Enable Tab Group Sync";
inline constexpr char kTabGroupSyncDescription[] =
    "When enabled, tab groups are synced between syncing devices. Requires "
    "#tab-groups-on-ipad to also be enabled on iPad.";

inline constexpr char kTabResumptionImagesName[] =
    "Enable Tab Resumption images";
inline constexpr char kTabResumptionImagesDescription[] =
    "When enabled, a relevant image is displayed in Tab resumption items.";

inline constexpr char kTabResumptionName[] = "Enable Tab Resumption";
inline constexpr char kTabResumptionDescription[] =
    "When enabled, offer users with a quick shortcut to resume the last synced "
    "tab from another device.";

inline constexpr char kUniversalOptOutExtensionName[] =
    "Universal Opt Out Extension";
inline constexpr char kUniversalOptOutExtensionDescription[] =
    "Enables the Universal Opt Out WebExtension.";

inline constexpr char kUniversalOptOutSettingsName[] =
    "Universal Opt Out Settings";
inline constexpr char kUniversalOptOutSettingsDescription[] =
    "Enables Universal Opt Out settings.";

inline constexpr char kUpdateTabGroupColorsName[] = "UpdateTabGroupColors";
inline constexpr char kUpdateTabGroupColorsDescription[] =
    "Enables the UpdateTabGroupColors feature.";

inline constexpr char kUseFeedEligibilityServiceName[] =
    "[iOS] Use the new feed eligibility service";
inline constexpr char kUseFeedEligibilityServiceDescription[] =
    "Use the new eligibility service to handle whether the Discover "
    "feed is displayed on NTP";

inline constexpr char kUseSceneViewControllerName[] =
    "Use Scene View Controller";
inline constexpr char kUseSceneViewControllerDescription[] =
    "Enables the use of SceneViewController.";

inline constexpr char kUseUIGraphicsImageRendererForFallbackIconsName[] =
    "Use UIGraphicsImageRenderer for Fallback Icons";
inline constexpr char kUseUIGraphicsImageRendererForFallbackIconsDescription[] =
    "When enabled, uses UIGraphicsImageRenderer to generate fallback icons "
    "instead of deprecated UIGraphicsGetImageFromCurrentImageContext.";

inline constexpr char kVariationsHeaderWebExtensionName[] =
    "Variations header WebExtension";
inline constexpr char kVariationsHeaderWebExtensionDescription[] =
    "When enabled, a built-in WKWebExtension attaches the variations header "
    "(as x-temp-tablet) to web-initiated requests to Google-associated "
    "domains. Requires iOS 18.4+. Never applies to Incognito.";

inline constexpr char kVoiceSearchEvolutionPhase1Name[] =
    "Voice Search Evolution Phase 1";
inline constexpr char kVoiceSearchEvolutionPhase1Description[] =
    "Enables the redesigned Voice Search plate with modern waveform visualizer "
    "and manual endpointing controls.";

inline constexpr char kWaitThresholdMillisecondsForCapabilitiesApiName[] =
    "Maximum wait time (in seconds) for a response from the Account "
    "Capabilities API";
inline constexpr char
    kWaitThresholdMillisecondsForCapabilitiesApiDescription[] =
        "Used for testing purposes to test waiting thresholds in dev.";

inline constexpr char kWalletApiPrivatePassesEnabledName[] =
    "Wallet API Private Passes";
inline constexpr char kWalletApiPrivatePassesEnabledDescription[] =
    "Enables the Wallet API for private passes.";

inline constexpr char kWalletServiceUseSandboxName[] =
    "Use Google Payments sandbox";
inline constexpr char kWalletServiceUseSandboxDescription[] =
    "Uses the sandbox service for Google Payments API calls.";

inline constexpr char kWebBackgroundedSceneRenderingModeName[] =
    "Web Backgrounded Scene Rendering Mode";
inline constexpr char kWebBackgroundedSceneRenderingModeDescription[] =
    "When enabled, allows embedders to keep individual tabs rendering while "
    "the scene that hosts them is in the background.";

inline constexpr char kWebFrameTreeName[] = "WebFrame Tree Structure";
inline constexpr char kWebFrameTreeDescription[] =
    "Enables building a tree structure of WebFrames using isolated world "
    "messaging.";

inline constexpr char kWebPageAlternativeTextZoomName[] =
    "Use different method for zooming web pages";
inline constexpr char kWebPageAlternativeTextZoomDescription[] =
    "When enabled, switches the method used to zoom web pages.";

inline constexpr char kWebPageTextZoomIPadName[] = "Enable text zoom on iPad";
inline constexpr char kWebPageTextZoomIPadDescription[] =
    "When enabled, text zoom works on iPad";

inline constexpr char kZeroStateSuggestionsCentralizationName[] =
    "Zero-State Suggestions Centralization";
inline constexpr char kZeroStateSuggestionsCentralizationDescription[] =
    "Enables the creation of both static and model-led zero-state suggestions "
    "on the Chrome side.";

inline constexpr char kZeroStateSuggestionsName[] =
    "Enable Zero-State Suggestions";
inline constexpr char kZeroStateSuggestionsDescription[] =
    "Enables fetching zero-state suggestions for the 'Ask Gemini' feature,"
    "based on the current page context.";

inline constexpr char kZeroStateSuggestionsWCGDName[] =
    "Enable Zero-State Suggestions 'What can Gemini do' static chip";
inline constexpr char kZeroStateSuggestionsWCGDDescription[] =
    "Enables showing the 'What can Gemini do' static chip in Zero-State "
    "Suggestions.";

}  // namespace flag_descriptions

#endif  // IOS_CHROME_BROWSER_FLAGS_IOS_CHROME_FLAG_DESCRIPTIONS_H_
