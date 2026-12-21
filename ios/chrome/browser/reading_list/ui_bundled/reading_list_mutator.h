// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_MUTATOR_H_
#define IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_MUTATOR_H_

#import <Foundation/Foundation.h>

@protocol ReadingListListItem;

// Mutator protocol for the Reading List UI to request model and pasteboard
// updates.
@protocol ReadingListMutator <NSObject>

// Sets the read status of the entry associated with `item`.
- (void)setReadStatus:(BOOL)read forItem:(id<ReadingListListItem>)item;

// Removes the entry associated with `item` and logs the deletion.
- (void)removeEntryFromItem:(id<ReadingListListItem>)item;

// Copies `item.entryURL` to the pasteboard.
- (void)copyItemURL:(id<ReadingListListItem>)item;

// Prepares the mutator for batch updates. The UI is not notified for updates
// happening between `-beginBatchUpdates` and `-endBatchUpdates`.
- (void)beginBatchUpdates;

// Notifies the mutator that the batch updates are over. After calling this
// method the UI is notified when the model changes.
- (void)endBatchUpdates;

@end

#endif  // IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_MUTATOR_H_
