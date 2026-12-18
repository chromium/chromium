// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_COCOA_APPLESCRIPT_CLONE_COMMAND_H_
#define CHROME_BROWSER_UI_COCOA_APPLESCRIPT_CLONE_COMMAND_H_

#import <Foundation/Foundation.h>

// The implementation for AppleScript's `duplicate` verb («event coreclon»). It
// directly handles tab duplication, and delegates other types of duplication to
// `NSCloneCommand`.
//
// `NSCloneCommand` has some undesirable behaviors, so this is a direct subclass
// of `NSScriptCommand` instead. See the file comment in the .mm file for more
// details.
@interface ChromeCloneCommand : NSScriptCommand

// The innermost specifier split off from `receiversSpecifier`, matching
// `NSCloneCommand`'s `-keySpecifier` property.
@property(readonly, strong) NSScriptObjectSpecifier* keySpecifier;

@end

#endif  // CHROME_BROWSER_UI_COCOA_APPLESCRIPT_CLONE_COMMAND_H_
