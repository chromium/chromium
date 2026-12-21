// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_DATA_SOURCE_H_
#define IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_DATA_SOURCE_H_

@protocol ReadingListDataSink;
@protocol ReadingListListItem;

// Data Source for the Reading List UI, providing the data sink with the data to
// be displayed. Handle the interactions with the model.
@protocol ReadingListDataSource

// The data sink associated with this data source.
@property(nonatomic, weak) id<ReadingListDataSink> dataSink;
// Whether the data source is ready to be used.
@property(nonatomic, readonly, getter=isReady) BOOL ready;
// Whether the data source has some elements.
@property(nonatomic, readonly) BOOL hasElements;
// Whether the data source has some read elements.
@property(nonatomic, readonly) BOOL hasReadElements;
// The size of the data source
@property(nonatomic, readonly) size_t numberOfElements;

// Whether the entry corresponding to the `item` is read.
- (BOOL)isItemRead:(id<ReadingListListItem>)item;

// Mark all entries as seen and stop sending updates to the data sink.
- (void)dataSinkWillBeDismissed;

// Set the read status of the entry associated with `item`.
- (void)setReadStatus:(BOOL)read forItem:(id<ReadingListListItem>)item;

// Removes the entry associated with `item` and logs the deletion.
- (void)removeEntryFromItem:(id<ReadingListListItem>)item;

// TODO(crbug.com/598045595): Extract mutator methods into ReadingListMutator.
// Copies `item.entryURL` to the pasteboard.
- (void)copyItemURL:(id<ReadingListListItem>)item;

// Fills the `readArray` and `unreadArray` with the corresponding items from the
// model. The items are sorted most recent first.
- (void)fillReadItems:(NSMutableArray<id<ReadingListListItem>>*)readArray
          unreadItems:(NSMutableArray<id<ReadingListListItem>>*)unreadArray;

// Fetches the `faviconURL` of this `item`, notifies the data sink when
// receiving the favicon.
- (void)fetchFaviconForItem:(id<ReadingListListItem>)item;

// Prepares the data source for batch updates. The UI is not notified for the
// updates happenning between `-beginBatchUpdates` and `-endBatchUpdates`.
- (void)beginBatchUpdates;
// Notifies the data source that the batch updates are over. After calling this
// function the UI is notified when the model changes.
- (void)endBatchUpdates;

@end

#endif  // IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_DATA_SOURCE_H_
