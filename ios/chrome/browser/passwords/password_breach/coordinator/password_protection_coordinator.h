// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PASSWORDS_PASSWORD_BREACH_COORDINATOR_PASSWORD_PROTECTION_COORDINATOR_H_
#define IOS_CHROME_BROWSER_PASSWORDS_PASSWORD_BREACH_COORDINATOR_PASSWORD_PROTECTION_COORDINATOR_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"
#import "url/gurl.h"

namespace safe_browsing {
enum class WarningAction;
}

// Presents and stops the Password Protection feature.
@interface PasswordProtectionCoordinator : ChromeCoordinator

// Initializes the coordinator with `warningText` to display in the sheet. When
// `changePasswordURL` is a valid HTTP or HTTPS URL, the coordinator displays
// the enterprise warning and opens `changePasswordURL` in a new tab on primary
// action; otherwise it displays the saved-password warning and opens Saved
// Passwords Settings.
- (instancetype)initWithBaseViewController:(UIViewController*)baseViewController
                                   browser:(Browser*)browser
                               warningText:(NSString*)warningText
                         changePasswordURL:(GURL)changePasswordURL
    NS_DESIGNATED_INITIALIZER;

// Convenience initializer for saved-password warnings with an empty change
// password URL.
- (instancetype)initWithBaseViewController:(UIViewController*)baseViewController
                                   browser:(Browser*)browser
                               warningText:(NSString*)warningText;

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser NS_UNAVAILABLE;

// Presents the password protection UI. `completion` should be called when the
// UI is dismissed with the user's `action`.
- (void)startWithCompletion:(void (^)(safe_browsing::WarningAction))completion;

@end

#endif  // IOS_CHROME_BROWSER_PASSWORDS_PASSWORD_BREACH_COORDINATOR_PASSWORD_PROTECTION_COORDINATOR_H_
