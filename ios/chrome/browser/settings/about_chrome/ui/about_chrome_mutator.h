// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_UI_ABOUT_CHROME_MUTATOR_H_
#define IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_UI_ABOUT_CHROME_MUTATOR_H_

#import <Foundation/Foundation.h>

// Mutator for About Chrome actions that modify model state.
@protocol AboutChromeMutator <NSObject>

// Copies `text` to the pasteboard.
- (void)copyText:(NSString*)text;

@end

#endif  // IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_UI_ABOUT_CHROME_MUTATOR_H_
