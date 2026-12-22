// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_GEMINI_COMMANDS_H_
#define IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_GEMINI_COMMANDS_H_

#import <UIKit/UIKit.h>

#import "base/ios/block_types.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_entry_flow_result.h"


namespace gemini {
enum class EntryPoint;
enum class FloatyUpdateSource;
}  // namespace gemini

class GURL;

@class GeminiStartupState;

// Commands relating to the Gemini flow.
@protocol GeminiCommands <NSObject>

// Starts the Gemini flow with the given startup state.
- (void)startGeminiFlowWithStartupState:(GeminiStartupState*)startupState;

// Dismisses the Gemini flow, including an in-progress entry flow, then runs
// `completion`.
- (void)dismissGeminiFlowWithCompletion:(ProceduralBlock)completion;

// Stops any in-progress Gemini entry flow or FRE, and synchronously dismisses
// and tears down the active Gemini session without animating the container.
- (void)forceDismissGeminiFlow;

// Handles hiding the Gemini floaty from an update `source`. When in a hidden
// state, the floaty still persists in memory and needs to be properly cleaned
// up.
- (void)hideFloatyIfInvokedAnimated:(BOOL)animated
                         fromSource:(gemini::FloatyUpdateSource)source;

// Updates Gemini floaty's visibility based on eligibility from an update
// `source`. Can be used to re-show an invoked Gemini floaty or hide the floaty
// for ineligible sites.
- (void)updateFloatyVisibilityIfEligibleAnimated:(BOOL)animated
                                      fromSource:
                                          (gemini::FloatyUpdateSource)source;

// Updates the Gemini floaty with a trait collection change.
- (void)updateFloatyWithTraitCollection:(UITraitCollection*)traitCollection;

// Starts the Gemini Live First Run Experience flow.
- (void)startGeminiLiveFirstRunWithBaseViewController:
            (UIViewController*)baseViewController
                                           completion:(void (^)(BOOL success))
                                                          completion;

// Starts the Gemini Actor First Run Experience flow. `completion` would be
// invoked when user exits the flow, and `granted` would be YES if user grants
// Gemini to perform task on their behalf.
- (void)startGeminiActorFirstRunWithCompletion:
    (void (^)(BOOL granted))completion;

// Stops the Gemini Actor First Run Experience flow if currently presented,
// invoking any pending completion handler with NO.
- (void)stopGeminiActorFirstRun;

// Presents a Gemini Live microphone authorization alert or Settings prompt.
- (void)showGeminiLiveMicrophoneAlertWithBaseViewController:
            (UIViewController*)baseViewController
                                                 completion:
                                                     (void (^)(BOOL granted))
                                                         completion;

// Starts the full Gemini entry flow and checks sign-in state, handles
// eligibility, and starts a Gemini session.
// - `startupState`: Entry point and configuration for the Gemini session.
// - `baseViewController`: The view controller to present sign-in and
//   account menu from.
// - `showSnackbarOnCompletion`: Whether to show a snackbar when the flow
//   completes with an ineligible state (e.g., page not eligible, account
//   restricted).
// - `completion`: Called once with the result of the flow, including when it
//   is cancelled. Pass nil if the result is not needed.
- (void)
    startGeminiEntryFlowWithStartupState:(GeminiStartupState*)startupState
                      baseViewController:(UIViewController*)baseViewController
                showSnackbarOnCompletion:(BOOL)showSnackbar
                              completion:(GeminiEntryFlowCompletion)completion;

// Minimizes the Gemini UI if currently invoked.
- (void)minimizeGeminiIfInvoked;

// Presents `URL` in a modal web view over the Gemini surface.
- (void)showGeminiWebModalForURL:(const GURL&)URL;

// Presents the Gemini contextual cue settings modal.
- (void)showGeminiContextualCueSettingsModal;

// Dismisses the Gemini contextual cue settings modal.
- (void)hideGeminiContextualCueSettingsModal;

@end

#endif  // IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_GEMINI_COMMANDS_H_
