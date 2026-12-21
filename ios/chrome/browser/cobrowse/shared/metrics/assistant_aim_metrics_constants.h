// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COBROWSE_SHARED_METRICS_ASSISTANT_AIM_METRICS_CONSTANTS_H_
#define IOS_CHROME_BROWSER_COBROWSE_SHARED_METRICS_ASSISTANT_AIM_METRICS_CONSTANTS_H_

#import <optional>
#import <string_view>

// Histogram names for the Assistant AIM bottom sheet.
inline constexpr std::string_view kAssistantAimEntrypointHistogram =
    "IOS.SicBottomSheet.Entrypoint";
inline constexpr std::string_view kAssistantAimStateTransitionHistogram =
    "IOS.SicBottomSheet.StateTransition";
inline constexpr std::string_view kAssistantAimCloseUndoTappedHistogram =
    "IOS.SicBottomSheet.CloseUndoTapped";
inline constexpr std::string_view kAssistantAimSessionHadEngagementHistogram =
    "IOS.SicBottomSheet.SessionHadEngagement";
inline constexpr std::string_view kAssistantAimTimeSpentHistogram =
    "IOS.SicBottomSheet.TimeSpent";
inline constexpr std::string_view kAssistantAimTimeSpentEngagedHistogram =
    "IOS.SicBottomSheet.TimeSpent.Engaged";
inline constexpr std::string_view kAssistantAimTimeSpentAbandonedHistogram =
    "IOS.SicBottomSheet.TimeSpent.Abandoned";
inline constexpr std::string_view kAssistantAimImmediateDismissalHistogram =
    "IOS.SicBottomSheet.ImmediateDismissal";
inline constexpr std::string_view kAssistantAimHeaderActionHistogram =
    "IOS.SicBottomSheet.HeaderAction";
inline constexpr std::string_view kAssistantAimLinkClickedHistogram =
    "IOS.SicBottomSheet.LinkClicked";
inline constexpr std::string_view kAssistantAimLinksClickedPerSessionHistogram =
    "IOS.SicBottomSheet.LinksClickedPerSession";
inline constexpr std::string_view kAssistantAimSessionHadLinkClickHistogram =
    "IOS.SicBottomSheet.SessionHadLinkClick";
inline constexpr std::string_view kAssistantAimReturnedAfterLinkClickHistogram =
    "IOS.SicBottomSheet.ReturnedAfterLinkClick";
inline constexpr std::string_view kAssistantAimFollowupsPerSessionHistogram =
    "IOS.SicBottomSheet.FollowupsPerSession";
inline constexpr std::string_view kAssistantAimFollowupHadAttachmentHistogram =
    "IOS.SicBottomSheet.FollowupHadAttachment";
inline constexpr std::string_view kAssistantAimAttachmentsPerSessionHistogram =
    "IOS.SicBottomSheet.AttachmentsPerSession";
inline constexpr std::string_view kAssistantAimAutoAddedTabRemovedHistogram =
    "IOS.SicBottomSheet.AutoAddedTabRemoved";
inline constexpr std::string_view kAssistantAimFRENoticeActionHistogram =
    "IOS.SicBottomSheet.FRENoticeAction";
inline constexpr std::string_view kAssistantAimDismissalReasonHistogram =
    "IOS.SicBottomSheet.DismissalReason";
inline constexpr std::string_view kAssistantAimDetentAtDismissalHistogram =
    "IOS.SicBottomSheet.DetentAtDismissal";
inline constexpr std::string_view
    kAssistantAimTimeToReopenAfterAutoDismissalHistogram =
        "IOS.SicBottomSheet.TimeToReopenAfterAutoDismissal";
inline constexpr std::string_view
    kAssistantAimTimeToReopenAfterAutoDismissalNavigationHistogram =
        "IOS.SicBottomSheet.TimeToReopenAfterAutoDismissal.Navigation";
inline constexpr std::string_view
    kAssistantAimTimeToReopenAfterAutoDismissalSheetLinkClickHistogram =
        "IOS.SicBottomSheet.TimeToReopenAfterAutoDismissal.SheetLinkClick";
inline constexpr std::string_view
    kAssistantAimTimeToReopenAfterAutoDismissalTabChangeHistogram =
        "IOS.SicBottomSheet.TimeToReopenAfterAutoDismissal.TabChange";
inline constexpr std::string_view
    kAssistantAimEphemeralPreservedEventHistogram =
        "IOS.SicBottomSheet.EphemeralPreservedEvent";

// Entrypoints for starting an Assistant AIM bottom sheet session.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(AssistantAimEntrypoint)
enum class AssistantAimEntrypoint {
  kUnknown = 0,
  // User submitted an AIM query with the current page attached ("Ask about
  // current page").
  kAskAboutCurrentPage = 1,
  // User triggered "Search With" from the web selection edit menu.
  kWebSelectionSearchWith = 2,
  // User tapped an outbound link on an AIM SRP tab.
  kAimSrpLinkTap = 3,
  // User tapped the Assistant action in the Location Bar or Toolbar.
  kLocationBarAction = 4,
  // Active session restored automatically on tab or scene activation.
  kSessionRestore = 5,
  kMaxValue = kSessionRestore,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSSicBottomSheetEntrypoint)

// State transitions of the Assistant AIM bottom sheet.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(AssistantAimStateTransition)
enum class AssistantAimStateTransition {
  kMinimizedSheet = 0,
  kMediumSheet = 1,
  kLargeSheet = 2,
  kDismissedCloseButton = 3,
  kRestoredWithUndo = 4,
  kDismissedOther = 5,
  kMaxValue = kDismissedOther,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSSicBottomSheetStateTransition)

// Actions available in the Assistant AIM bottom sheet header and overflow menu.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(AssistantAimHeaderAction)
enum class AssistantAimHeaderAction {
  kCloseButtonTapped = 0,
  kNewThreadTapped = 1,
  kThreadHistoryTapped = 2,
  kMyActivityTapped = 3,
  kHelpTapped = 4,
  kMaxValue = kHelpTapped,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSSicBottomSheetHeaderAction)

// Events and actions on the Assistant AIM first run experience (FRE) notice
// alert.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(AssistantAimFRENoticeAction)
enum class AssistantAimFRENoticeAction {
  kShown = 0,
  kAccepted = 1,
  kLearnMoreTapped = 2,
  kMaxValue = kLearnMoreTapped,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSSicBottomSheetFRENoticeAction)

// Reasons why an Assistant AIM bottom sheet session ended.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(AssistantAimDismissalReason)
enum class AssistantAimDismissalReason {
  // Fallback when a session ends without a recorded dismissal reason.
  kUnknown = 0,
  // User tapped the close button and the undo snackbar expired without Undo.
  kCloseButton = 1,
  // Active webpage navigated to a new document (including WebState replacement
  // such as prerender activation) in ephemeral mode.
  kWebpageNavigation = 2,
  // Active webpage was reloaded in ephemeral mode.
  kWebpageReload = 3,
  // User clicked an outbound link inside the bottom sheet in ephemeral mode.
  kSheetLinkClick = 4,
  // User tapped a menu link (My Activity, Help) or FRE "Learn more" in
  // ephemeral mode.
  kSheetMenuLinkClick = 5,
  // User switched to another tab (or detached the active tab without closing)
  // in ephemeral mode.
  kTabSwitch = 6,
  // A new active tab was opened in ephemeral mode.
  kNewTab = 7,
  // The active tab was closed in ephemeral mode.
  kTabClosed = 8,
  // User entered the Tab Grid in ephemeral mode.
  kTabGrid = 9,
  // Session terminated on foreground return after the Start Surface inactivity
  // timeout elapsed.
  kStartSurfaceTimeout = 10,
  // Cobrowse eligibility or content sharing setting was revoked.
  kEligibilityRevoked = 11,
  // Active session was replaced by launching a new assistant session.
  kNewSessionStarted = 12,
  // User dismissed the container via a gesture (e.g., VoiceOver escape).
  kContainerDismissalRequest = 13,
  // Active session was closed because a Gemini session started.
  kGeminiSessionStarted = 14,
  // Active session was closed when dismissing presented views or modal dialogs
  // (e.g., external intent / WidgetKit).
  kModalOrPresentedViewsDismissed = 15,
  // Coordinator stopped during scene teardown.
  kSceneTeardown = 16,
  // The assistant's `WebState` requested to be closed (e.g. from an
  // interstitial's "Go back" button with no navigation history).
  kWebStateClosed = 17,
  kMaxValue = kWebStateClosed,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSSicBottomSheetDismissalReason)

// Returns the trigger-specific `TimeToReopenAfterAutoDismissal` histogram name
// if `reason` is an automatic ephemeral dismissal, or `std::nullopt` otherwise.
// LINT.IfChange(AssistantAimReopenTrigger)
inline std::optional<std::string_view>
AssistantAimReopenHistogramForDismissalReason(
    AssistantAimDismissalReason reason) {
  switch (reason) {
    case AssistantAimDismissalReason::kWebpageNavigation:
    case AssistantAimDismissalReason::kWebpageReload:
      return kAssistantAimTimeToReopenAfterAutoDismissalNavigationHistogram;
    case AssistantAimDismissalReason::kSheetLinkClick:
    case AssistantAimDismissalReason::kSheetMenuLinkClick:
      return kAssistantAimTimeToReopenAfterAutoDismissalSheetLinkClickHistogram;
    case AssistantAimDismissalReason::kTabSwitch:
    case AssistantAimDismissalReason::kNewTab:
    case AssistantAimDismissalReason::kTabClosed:
    case AssistantAimDismissalReason::kTabGrid:
      return kAssistantAimTimeToReopenAfterAutoDismissalTabChangeHistogram;
    case AssistantAimDismissalReason::kUnknown:
    case AssistantAimDismissalReason::kCloseButton:
    case AssistantAimDismissalReason::kStartSurfaceTimeout:
    case AssistantAimDismissalReason::kEligibilityRevoked:
    case AssistantAimDismissalReason::kNewSessionStarted:
    case AssistantAimDismissalReason::kContainerDismissalRequest:
    case AssistantAimDismissalReason::kGeminiSessionStarted:
    case AssistantAimDismissalReason::kModalOrPresentedViewsDismissed:
    case AssistantAimDismissalReason::kSceneTeardown:
    case AssistantAimDismissalReason::kWebStateClosed:
      return std::nullopt;
  }
}
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/histograms.xml:IOSSicBottomSheetTimeToReopenAfterAutoDismissal)

// Sheet detent at the moment an Assistant AIM bottom sheet session ended.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(AssistantAimDetent)
enum class AssistantAimDetent {
  kMinimized = 0,
  kMedium = 1,
  kLarge = 2,
  kMaxValue = kLarge,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSSicBottomSheetDetent)

// Events that preserve an active ephemeral bottom sheet session instead of
// closing it.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(AssistantAimEphemeralPreservedEvent)
enum class AssistantAimEphemeralPreservedEvent {
  kSameDocumentNavigation = 0,
  kRedirect = 1,
  kAppBackgrounded = 2,
  kMaxValue = kAppBackgrounded,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/ios/enums.xml:IOSSicBottomSheetEphemeralPreservedEvent)

#endif  // IOS_CHROME_BROWSER_COBROWSE_SHARED_METRICS_ASSISTANT_AIM_METRICS_CONSTANTS_H_
