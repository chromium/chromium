// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PASSWORDS_BOTTOM_SHEET_COORDINATOR_CREDENTIAL_SUGGESTION_BOTTOM_SHEET_TYPES_H_
#define IOS_CHROME_BROWSER_PASSWORDS_BOTTOM_SHEET_COORDINATOR_CREDENTIAL_SUGGESTION_BOTTOM_SHEET_TYPES_H_

#import <Foundation/Foundation.h>

#import <optional>

// Completion block invoked once when a preset credential suggestion bottom
// sheet finishes, with the selected suggestion index or `std::nullopt` when
// dismissed without a selection.
using CredentialSuggestionSelectionCompletion =
    void (^)(std::optional<NSInteger> selectedIndex);

#endif  // IOS_CHROME_BROWSER_PASSWORDS_BOTTOM_SHEET_COORDINATOR_CREDENTIAL_SUGGESTION_BOTTOM_SHEET_TYPES_H_
