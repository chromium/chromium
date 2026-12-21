// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_BOOKMARKS_UI_BUNDLED_BOOKMARK_MUTATOR_H_
#define IOS_CHROME_BROWSER_BOOKMARKS_UI_BUNDLED_BOOKMARK_MUTATOR_H_

#import <Foundation/Foundation.h>

// Mutator protocol for bookmarks model and pasteboard actions.
@protocol BookmarkMutator <NSObject>

// Copies `URLString` to the pasteboard.
- (void)copyURLString:(NSString*)URLString;

@end

#endif  // IOS_CHROME_BROWSER_BOOKMARKS_UI_BUNDLED_BOOKMARK_MUTATOR_H_
