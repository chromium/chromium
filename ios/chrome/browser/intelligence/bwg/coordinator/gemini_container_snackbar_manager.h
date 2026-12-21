// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_CONTAINER_SNACKBAR_MANAGER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_CONTAINER_SNACKBAR_MANAGER_H_

#import <Foundation/Foundation.h>

class AuthenticationService;
class Browser;
@class GeminiStartupState;
@protocol SnackbarCommands;

// Manages Chrome-presented startup snackbars (mismatched-account and
// "Page is loading") for the Gemini container flow.
@interface GeminiContainerSnackbarManager : NSObject

// Handler for displaying and dismissing snackbars.
@property(nonatomic, weak) id<SnackbarCommands> snackbarHandler;

// Initializes the snackbar manager with the browser (used to build identity
// snackbars) and authentication service.
- (instancetype)initWithBrowser:(Browser*)browser
          authenticationService:(AuthenticationService*)authenticationService
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

// Enqueues and presents eligible startup snackbars for `startupState` based on
// the latest container and page-context signals. Clears any pending snackbars
// from an earlier invocation first. If both snackbars are eligible, the
// mismatched-account snackbar is presented first and the "Page is loading"
// snackbar follows once it dismisses (if page context extraction is still
// pending and the container is expanded).
- (void)showSnackbarsForStartupState:(GeminiStartupState*)startupState;

// Updates whether the Gemini container is currently expanded (not minimized),
// presenting any deferred "Page is loading" snackbar when expanding.
- (void)setContainerExpanded:(BOOL)expanded;

// Updates whether active tab page context extraction is currently pending
// (`GeminiPageContextComputationState::kPending`), canceling any deferred
// "Page is loading" snackbar once extraction is no longer pending.
- (void)setPageContextPending:(BOOL)pending;

// Resets transient startup snackbar state (e.g. when the container is
// dismissed).
- (void)reset;

// Disconnects raw pointers and handlers before deallocation.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_CONTAINER_SNACKBAR_MANAGER_H_
