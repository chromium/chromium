// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_HISTORY_UI_BUNDLED_HISTORY_MUTATOR_H_
#define IOS_CHROME_BROWSER_HISTORY_UI_BUNDLED_HISTORY_MUTATOR_H_

#import <Foundation/Foundation.h>

class GURL;

// Mutator for history UI actions.
@protocol HistoryMutator <NSObject>

// Starts a new history query for `searchText`, cancelling any query in
// progress. A nil or empty `searchText` queries all history. Results are
// delivered asynchronously to the `HistoryConsumer`, together with a closure
// that fetches the next page.
- (void)queryHistoryWithSearchText:(NSString*)searchText;

// Copies `URL` to the pasteboard. Does nothing if `URL` is invalid.
- (void)copyURL:(const GURL&)URL;

@end

#endif  // IOS_CHROME_BROWSER_HISTORY_UI_BUNDLED_HISTORY_MUTATOR_H_
