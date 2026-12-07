// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_ENTRY_FLOW_COORDINATOR_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_ENTRY_FLOW_COORDINATOR_H_

#import "base/ios/block_types.h"
#import "ios/chrome/browser/authentication/account_menu/coordinator/account_menu_coordinator_delegate.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_entry_flow_result.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"

@class GeminiStartupState;

// Coordinator that manages the full Gemini entry flow: sign-in,
// eligibility checks, and session start. Reports the outcome
// to the caller via a completion block.
@interface GeminiEntryFlowCoordinator
    : ChromeCoordinator <AccountMenuCoordinatorDelegate>

// The startup state for the Gemini session. Exposed as readonly so the
// owner can capture it before stopping the coordinator.
@property(nonatomic, strong, readonly) GeminiStartupState* startupState;

// Initializes the coordinator with all required parameters.
// - `baseViewController`: The view controller to present UI from.
// - `browser`: The browser instance.
// - `startupState`: Entry point and configuration for the Gemini session.
// - `showSnackbarOnCompletion`: Whether to show a snackbar when the flow
//   completes with an ineligible state.
// - `completion`: Called with the final result of the flow.
- (instancetype)
    initWithBaseViewController:(UIViewController*)baseViewController
                       browser:(Browser*)browser
                  startupState:(GeminiStartupState*)startupState
      showSnackbarOnCompletion:(BOOL)showSnackbarOnCompletion
                    completion:(GeminiEntryFlowCompletion)completion;

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser NS_UNAVAILABLE;

// Stops the flow and runs `completion` once its UI is dismissed. If the flow
// hasn't finished, it reports `kGeminiEntryFlowResultCancelled`.
- (void)stopWithCompletion:(ProceduralBlock)completion;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_ENTRY_FLOW_COORDINATOR_H_
