// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_COCOA_APPLESCRIPT_PROFILE_APPLESCRIPT_H_
#define CHROME_BROWSER_UI_COCOA_APPLESCRIPT_PROFILE_APPLESCRIPT_H_

#import <Foundation/Foundation.h>

#include "base/files/file_path.h"
#import "chrome/browser/ui/cocoa/applescript/element_applescript.h"

class Profile;
class ProfileAttributesEntry;
@class WindowAppleScript;

// Represents a user profile in AppleScript.
//
// Note that this currently can't represent the guest profile, as the guest
// profile doesn't have a profile path and doesn't have an associated profile
// attributes entry. This limitation is implied in the naming of
// `-nonGuestProfiles`, and if guest profile support is added in the future,
// some re-thinking will need to happen.
@interface ProfileAppleScript : ElementAppleScript

@property(class, readonly) NSArray<ProfileAppleScript*>* nonGuestProfiles;

// Does not create a new profile but uses an existing one from its attributes
// entry.
- (instancetype)initWithProfileAttributesEntry:(ProfileAttributesEntry*)entry;

// Does not create a new profile but uses an existing loaded profile.
- (instancetype)initWithProfile:(Profile*)profile;

// Does not create a new profile but uses an existing profile path.
- (instancetype)initWithProfilePathForTesting:
    (const base::FilePath&)profilePath;

- (instancetype)init NS_UNAVAILABLE;

// The path to the profile directory on disk.
@property(readonly) const base::FilePath& profilePath;

// The display name of the profile.
@property(readonly) NSString* name;

// The signed-in email address of the profile, or nil ('missing value' in
// AppleScript) if not signed in.
@property(readonly) NSString* email;

// Returns an array of `WindowAppleScript`s of all windows present in the
// profile.
@property(readonly) NSArray<WindowAppleScript*>* appleScriptWindows;

// Insert a `WindowAppleScript` at the end of the `appleScriptWindows` array.
- (void)insertInAppleScriptWindows:(WindowAppleScript*)aWindow;

// Insert a `WindowAppleScript` at a given index in the `appleScriptWindows`
// array.
//
// Called by AppleScript which takes care of bounds checking; all other callers
// must do so themselves.
- (void)insertInAppleScriptWindows:(WindowAppleScript*)aWindow
                           atIndex:(int)index;

// Remove a `WindowAppleScript` from the `appleScriptWindows` array at a given
// index.
//
// Called by AppleScript which takes care of bounds checking; all other callers
// must do so themselves.
- (void)removeFromAppleScriptWindowsAtIndex:(int)index;

@end

#endif  // CHROME_BROWSER_UI_COCOA_APPLESCRIPT_PROFILE_APPLESCRIPT_H_
