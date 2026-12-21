// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_COORDINATOR_ABOUT_CHROME_MEDIATOR_H_
#define IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_COORDINATOR_ABOUT_CHROME_MEDIATOR_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/settings/about_chrome/ui/about_chrome_mutator.h"

class PasteboardService;

// Mediator for the About Chrome settings screen.
@interface AboutChromeMediator : NSObject <AboutChromeMutator>

// Initializes with a non-null `pasteboardService`.
- (instancetype)initWithPasteboardService:(PasteboardService*)pasteboardService
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Disconnects from `PasteboardService` so subsequent `copyText:` calls are
// ignored.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_SETTINGS_ABOUT_CHROME_COORDINATOR_ABOUT_CHROME_MEDIATOR_H_
