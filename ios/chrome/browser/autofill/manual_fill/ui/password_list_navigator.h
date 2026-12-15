// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_UI_PASSWORD_LIST_NAVIGATOR_H_
#define IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_UI_PASSWORD_LIST_NAVIGATOR_H_

#import <Foundation/Foundation.h>

#import "base/ios/block_types.h"

namespace password_manager {
struct CredentialUIEntry;
}

// Object to navigate different views in manual fallback's passwords list.
@protocol PasswordListNavigator

// Requests to open the list of all passwords.
- (void)openAllPasswordsList;

// Opens password manager.
- (void)openPasswordManager;

// Opens passwords settings.
- (void)openPasswordSettings;

// Opens password suggestion.
- (void)openPasswordSuggestion;

// Opens the details of the given credential in edit mode.
- (void)openPasswordDetailsInEditModeForCredential:
    (password_manager::CredentialUIEntry)credential;

// Asks the user to confirm filling a grouped password saved for
// `passwordOrigin`, invoking `completion` if confirmed.
- (void)showGroupedPasswordConfirmationForOrigin:(NSString*)passwordOrigin
                                      completion:(ProceduralBlock)completion;

// Notifies that passwords were fetched.
- (void)passwordsFetched;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_UI_PASSWORD_LIST_NAVIGATOR_H_
