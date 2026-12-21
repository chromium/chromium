// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_LIST_ITEM_ACCESSIBILITY_DELEGATE_H_
#define IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_LIST_ITEM_ACCESSIBILITY_DELEGATE_H_

#import <Foundation/Foundation.h>

@protocol ReadingListListItem;

// Protocol used to implement custom accessibility actions for cells set up by
// ReadingListListItems.
@protocol ReadingListListItemAccessibilityDelegate

// Returns true if owner is in edit mode.
- (BOOL)isEditing;

// Returns whether the entry is read.
- (BOOL)isItemRead:(id<ReadingListListItem>)item;

- (void)openItemInNewTab:(id<ReadingListListItem>)item;
- (void)openItemInNewIncognitoTab:(id<ReadingListListItem>)item;
- (void)markItemRead:(id<ReadingListListItem>)item;
- (void)markItemUnread:(id<ReadingListListItem>)item;
- (void)remindItem:(id<ReadingListListItem>)item;
- (void)deleteItem:(id<ReadingListListItem>)item;
// Called when the user activates the copy URL accessibility action for `item`.
- (void)copyItemURL:(id<ReadingListListItem>)item;

@end

#endif  // IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_LIST_ITEM_ACCESSIBILITY_DELEGATE_H_
