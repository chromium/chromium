// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_COCOA_APPLESCRIPT_MOVE_COMMAND_H_
#define CHROME_BROWSER_UI_COCOA_APPLESCRIPT_MOVE_COMMAND_H_

#import <Foundation/Foundation.h>

// A custom NSMoveCommand that moves TabAppleScript objects within or between
// compatible browser windows without closing or reloading their WebContents.
// Moves targeting other scriptable classes fall through to NSMoveCommand.
@interface ChromeMoveCommand : NSMoveCommand
@end

#endif  // CHROME_BROWSER_UI_COCOA_APPLESCRIPT_MOVE_COMMAND_H_
