// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_PASSWORD_PROTECTION_COMMANDS_H_
#define IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_PASSWORD_PROTECTION_COMMANDS_H_

#import <Foundation/Foundation.h>

class GURL;

namespace safe_browsing {
enum class WarningAction;
}

// Commands related to Password Protection.
@protocol PasswordProtectionCommands

// Shows the Password Protection warning with `warningText`. When
// `changePasswordURL` is a valid HTTP or HTTPS URL, the warning directs the
// user to open it instead of Saved Passwords Settings. `completion` should be
// called when the warning is dismissed with the user's `action`.
- (void)showPasswordProtectionWarning:(NSString*)warningText
                    changePasswordURL:(const GURL&)changePasswordURL
                           completion:(void (^)(safe_browsing::WarningAction))
                                          completion;

// Dismisses the Password Protection warning if currently displayed.
- (void)dismissPasswordProtectionWarning;

@end

#endif  // IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_PASSWORD_PROTECTION_COMMANDS_H_
