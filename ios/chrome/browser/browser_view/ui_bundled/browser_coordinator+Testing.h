// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_BROWSER_VIEW_UI_BUNDLED_BROWSER_COORDINATOR_TESTING_H_
#define IOS_CHROME_BROWSER_BROWSER_VIEW_UI_BUNDLED_BROWSER_COORDINATOR_TESTING_H_

#import "ios/chrome/browser/browser_view/ui_bundled/browser_coordinator.h"
#import "ios/chrome/browser/overscroll_actions/ui_bundled/overscroll_actions_controller.h"
#import "ios/chrome/browser/shared/public/commands/primary_account_reauth_commands.h"
#import "ios/public/provider/chrome/browser/voice_search/voice_search_coordinator_delegate.h"

@class NewTabPageCoordinator;

// Coordinator for BrowserViewController. Testing category to expose properties
// used for tests only.
@interface BrowserCoordinator (Testing) <OverscrollActionsControllerDelegate,
                                         PrimaryAccountReauthCommands,
                                         VoiceSearchCoordinatorDelegate>

// The coordinator used for the New Tab Page.
@property(nonatomic, strong, readonly) NewTabPageCoordinator* NTPCoordinator;

@end

#endif  // IOS_CHROME_BROWSER_BROWSER_VIEW_UI_BUNDLED_BROWSER_COORDINATOR_TESTING_H_
