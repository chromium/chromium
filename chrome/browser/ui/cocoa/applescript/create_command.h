// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_COCOA_APPLESCRIPT_CREATE_COMMAND_H_
#define CHROME_BROWSER_UI_COCOA_APPLESCRIPT_CREATE_COMMAND_H_

#import <Foundation/Foundation.h>

@class ProfileAppleScript;

// An NSCreateCommand that allows customization of the window creation process.
@interface ChromeCreateCommand : NSCreateCommand
@end

namespace AppleScript {

// Returns any ProfileAppleScript referred to by `command`, or nil if no profile
// is specified, or if the specified profile is invalid.
//
// This is used to determine the appropriate profile to create a new window, as
// AppleScript does not pass that information to a browser window.
//
// This function does not attempt to handle contradictory locations (e.g. "tell
// profile p1 to make new window with properties { profile: p2 } at end of
// windows of profile p3"); it is undefined which profile will be returned in
// such a case.
ProfileAppleScript* ProfileForCreateCommand(NSScriptCommand* command);

}  // namespace AppleScript

#endif  // CHROME_BROWSER_UI_COCOA_APPLESCRIPT_CREATE_COMMAND_H_
