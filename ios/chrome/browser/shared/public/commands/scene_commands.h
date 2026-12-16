// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_SCENE_COMMANDS_H_
#define IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_SCENE_COMMANDS_H_

#import <UIKit/UIKit.h>

#include "base/ios/block_types.h"
#include "ios/public/provider/chrome/browser/user_feedback/user_feedback_sender.h"

enum class AccountMenuAccessPoint;
enum class AssistantAimDismissalReason;
@class CobrowseContext;
class GURL;
@class OpenNewTabCommand;
@protocol SafariDataImportUIHandler;
@protocol SystemIdentity;
@class UIViewController;
namespace password_manager {
enum class PasswordCheckReferrer;
enum class WarningType;
}  // namespace password_manager
namespace remote_actor::proto {
class RemoteActorPasswordUploadRequest;
}  // namespace remote_actor::proto
enum class SafariDataImportEntryPoint;
namespace syncer {
enum class TrustedVaultUserActionTriggerForUMA;
}  // namespace syncer
namespace trusted_vault {
enum class SecurityDomainId;
}  // namespace trusted_vault

// The mode in which the TabGrid should be opened.
enum class TabGridOpeningMode {
  // Don't force any mode, use the current one.
  kDefault,
  // Force to display the incognito mode.
  kIncognito,
  // Force to display the regular mode.
  kRegular,
  // Force to display the Tab Groups page in regular mode.
  kTabGroups,
};

// Behavior for Gemini when dismissing modal dialogs.
enum class GeminiDismissalBehavior {
  // Minimize Gemini if the bottom sheet migration is enabled, or dismiss it
  // otherwise.
  kDefault,
  // Do not minimize or dismiss Gemini.
  kNone,
  // Dismiss Gemini flow completely.
  kDismiss,
};

// Protocol for commands that will generally be handled by the application,
// rather than a specific tab; in practice this means the SceneController
// instance.
@protocol SceneCommands

// Dismisses all modal dialogs with a completion block that is called when
// modals are dismissed (animations done). Minimizes Gemini if the bottom
// sheet migration is enabled, or dismisses it otherwise.
// TODO(crbug.com/589792761): Remove this convenience method and migrate callers
// to the full 4-argument version.
- (void)dismissModalDialogsWithCompletion:(ProceduralBlock)completion;

// Dismisses all modal dialogs and calls the completion block. Optionally does
// not dismiss the omnibox or snackbars, and controls Gemini dismissal via
// `geminiDismissalBehavior`.
- (void)dismissModalDialogsWithCompletion:(ProceduralBlock)completion
                           dismissOmnibox:(BOOL)dismissOmnibox
                         dismissSnackbars:(BOOL)dismissSnackbars
                  geminiDismissalBehavior:
                      (GeminiDismissalBehavior)geminiDismissalBehavior;

// Dismisses all modal dialogs (if any) before showing the Password Checkup page
// for `referrer`.
- (void)dismissModalsAndShowPasswordCheckupPageForReferrer:
    (password_manager::PasswordCheckReferrer)referrer;

// Opens the Password Issues list displaying compromised, weak or reused
// credentials for `warningType` and `referrer`.
- (void)
    showPasswordIssuesWithWarningType:(password_manager::WarningType)warningType
                             referrer:(password_manager::PasswordCheckReferrer)
                                          referrer;

// TODO(crbug.com/41352590) : Do not pass baseViewController through dispatcher.
// Shows the Settings UI, presenting from `baseViewController`.
- (void)showSettingsFromViewController:(UIViewController*)baseViewController;

// TODO(crbug.com/41352590) : Do not pass baseViewController through dispatcher.
// Shows the Settings UI, presenting from `baseViewController` and with blue dot
// for default browser settings if specified. `hasDefaultBrowserBlueDot`
// snapshots whether the blue dot was shown for the current impression (e.g.,
// in the overflow menu), because recording that impression may exhaust the
// Feature Engagement Tracker cap before Settings is opened.
- (void)showSettingsFromViewController:(UIViewController*)baseViewController
              hasDefaultBrowserBlueDot:(BOOL)hasDefaultBrowserBlueDot;

// TODO(crbug.com/41352590): Do not pass baseViewController through dispatcher.
// Shows the Settings UI, presenting from `baseViewController` and showing
// Level Up walkthrough IPH if specified.
- (void)showSettingsFromViewController:(UIViewController*)baseViewController
       shouldShowLevelUpWalkthroughIPH:(BOOL)shouldShowLevelUpWalkthroughIPH;

// TODO(crbug.com/41352590): Do not pass baseViewController through dispatcher.
// Shows the Settings UI, presenting from `baseViewController`, with blue dot
// for default browser settings and showing Level Up walkthrough IPH if
// specified. See `-showSettingsFromViewController:hasDefaultBrowserBlueDot:`
// for why `hasDefaultBrowserBlueDot` is passed explicitly.
- (void)showSettingsFromViewController:(UIViewController*)baseViewController
              hasDefaultBrowserBlueDot:(BOOL)hasDefaultBrowserBlueDot
       shouldShowLevelUpWalkthroughIPH:(BOOL)shouldShowLevelUpWalkthroughIPH;

// Shows the settings UI for price tracking notifications.
- (void)showPriceTrackingNotificationsSettings;

// Shows the Safe Browsing settings page presenting from `baseViewController`.
- (void)showSafeBrowsingSettingsFromViewController:
    (UIViewController*)baseViewController;

// Stops voice search on all browsers (regular and incognito) in the scene.
- (void)stopAllVoiceSearch;

// Shows the History UI.
- (void)showHistory;

// Closes presented views and opens a URL in a new tab.
- (void)closePresentedViewsAndOpenURL:(OpenNewTabCommand*)command;

// Closes presented views.
- (void)closePresentedViews;

// Prepare to show the TabSwitcher UI.
- (void)prepareTabSwitcher;

// Shows the TabGrid, in the chosen `mode`.
- (void)displayTabGridInMode:(TabGridOpeningMode)mode;

// TODO(crbug.com/41352590) : Do not pass baseViewController through dispatcher.
// Shows the settings Privacy UI.
- (void)showPrivacySettingsFromViewController:
    (UIViewController*)baseViewController;

// Shows the Report an Issue UI, presenting from `baseViewController`.
- (void)showReportAnIssueFromViewController:
            (UIViewController*)baseViewController
                                     sender:(UserFeedbackSender)sender;

// Shows the Report an Issue UI, presenting from `baseViewController`, using
// `specificProductData` for additional product data to be sent in the report.
- (void)
    showReportAnIssueFromViewController:(UIViewController*)baseViewController
                                 sender:(UserFeedbackSender)sender
                    specificProductData:(NSDictionary<NSString*, NSString*>*)
                                            specificProductData;

// Opens the `command` URL in a new tab.
// TODO(crbug.com/41427539): Check if it is possible to merge it with the
// URLLoader methods.
- (void)openURLInNewTab:(OpenNewTabCommand*)command;

// Shows the account menu. On scenes with regular width, the account menu
// appears as a popover. This command is ignored if there is already a UI being
// presented. Also, redirects to `url` when the sign-in flow is complete and one
// is provided.
- (void)showAccountMenuFromWebWithURL:(const GURL&)url;

// Shows the account menu.
- (void)showAccountMenuWithAccessPoint:(AccountMenuAccessPoint)accessPoint;

// Shows a notification with the signed-in user account.
- (void)showSigninAccountNotificationFromViewController:
    (UIViewController*)baseViewController;

// Shows the undo sign-out flow from snackbar for `identity`.
- (void)showUndoSignoutFromSnackbarForIdentity:(id<SystemIdentity>)identity;

// Sets whether the UI is displaying incognito content.
- (void)setIncognitoContentVisible:(BOOL)incognitoContentVisible;

// Open a new window with `userActivity`
- (void)openNewWindowWithActivity:(NSUserActivity*)userActivity;

// Closes all open modals. If `dismissSnackbars` is YES, also dismisses
// all snackbars. Ensures that a non-incognito NTP tab is open. If
// incognito is forced, then it will ensure an incognito NTP tab is open.
// The `completion` block is called once all these preparations are complete.
- (void)prepareToPresentModalWithSnackbarDismissal:(BOOL)dismissSnackbars
                                        completion:(ProceduralBlock)completion;

// Opens a debug menu for AI prototyping.
- (void)openAIMenu;

// Displays the Assistant AIM interface. Closes any existing assistant before
// starting a new one.
- (void)showAssistantWithNewSession;

// Displays the Assistant AIM interface.
- (void)showAssistant;

// Displays the Assistant AIM interface, optionally forcing the minimized state.
- (void)showAssistantInMinimizedState:(BOOL)minimized;

// Displays the Assistant AIM interface if hidden.
- (void)revealAssistant;

// Hides the assistant sheet if it is currently presented.
- (void)hideAssistant;

// Closes the assistant for `reason` and destroys its resources.
- (void)closeAssistantWithReason:(AssistantAimDismissalReason)reason;

// Shows the user the modal that contains a button to start the workflow to
// import Safari data to Chrome. Optionally attach a UI handler for the
// workflow.
- (void)displaySafariDataImportFromEntryPoint:
            (SafariDataImportEntryPoint)entryPoint
                                withUIHandler:
                                    (id<SafariDataImportUIHandler>)UIHandler;

// Shows the application App Store page, if any.
- (void)showAppStorePage;

// Shows the ManagedProfileCreation view, to inform of an already done
// migration.
- (void)showManagedProfileCreation;

// Shows the First Run UI, executing `completion` when finished.
- (void)showFirstRunUIWithCompletion:(ProceduralBlock)completion;

// Shows/Hides the Guided Tour promo and steps, executing `completion` when
// finished with `guidedTourStarted` indicating whether the user started the
// tour.
- (void)showGuidedTourWithCompletion:
    (void (^)(BOOL guidedTourStarted))completion;
- (void)hideGuidedTour;

// Shows the Remote Actor credential selection bottom sheet for `request`.
- (void)showRemoteActorCredentialBottomSheetWithRequest:
    (const remote_actor::proto::RemoteActorPasswordUploadRequest&)request;

@end

#endif  // IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_SCENE_COMMANDS_H_
