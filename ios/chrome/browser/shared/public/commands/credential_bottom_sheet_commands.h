// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_CREDENTIAL_BOTTOM_SHEET_COMMANDS_H_
#define IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_CREDENTIAL_BOTTOM_SHEET_COMMANDS_H_

#import <Foundation/Foundation.h>

// Commands related to the credential suggestion bottom sheet.
@protocol CredentialBottomSheetCommands <NSObject>

// Dismisses the credential suggestion bottom sheet.
- (void)dismissCredentialBottomSheet;

@end

#endif  // IOS_CHROME_BROWSER_SHARED_PUBLIC_COMMANDS_CREDENTIAL_BOTTOM_SHEET_COMMANDS_H_
