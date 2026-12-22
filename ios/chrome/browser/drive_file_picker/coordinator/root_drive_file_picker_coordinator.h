// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DRIVE_FILE_PICKER_COORDINATOR_ROOT_DRIVE_FILE_PICKER_COORDINATOR_H_
#define IOS_CHROME_BROWSER_DRIVE_FILE_PICKER_COORDINATOR_ROOT_DRIVE_FILE_PICKER_COORDINATOR_H_

#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/animated_coordinator.h"

@class ComposeboxSnackbarPresenter;
@protocol DriveFilePickerResponseCommands;
@protocol SystemIdentity;
namespace web {
class WebState;
}

// Coordinator of the Drive file picker.
// All identities handled by this coordinator are on the device and match
// `kRestrictAccountsToPatterns`.
// This should not be started if sign-in is disabled.
@interface RootDriveFilePickerCoordinator : AnimatedCoordinator

// Commands handler to forward Drive file picker results or cancellation to.
@property(nonatomic, weak) id<DriveFilePickerResponseCommands> responseHandler;

// Maximum number of attachments allowed when presented for composebox.
@property(nonatomic, assign) NSUInteger maxAttachmentCount;

// Snackbar presenter to show limit notifications.
@property(nonatomic, weak) ComposeboxSnackbarPresenter* snackbarPresenter;

// Creates a coordinator that uses `viewController`, `browser` and `webState`.
- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                                  webState:(web::WebState*)webState
                             forComposebox:(BOOL)forComposebox
    NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser NS_UNAVAILABLE;

// Set the selected identity.
- (void)setSelectedIdentity:(id<SystemIdentity>)selectedIdentity;

@end

#endif  // IOS_CHROME_BROWSER_DRIVE_FILE_PICKER_COORDINATOR_ROOT_DRIVE_FILE_PICKER_COORDINATOR_H_
