// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_DATA_SOURCE_H_
#define IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_DATA_SOURCE_H_

@protocol ReadingListDataSink;
@protocol ReadingListListItem;

// Data source for the Reading List UI, providing the data sink with the data
// to be displayed and marking entries seen on dismissal.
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

// Fills the `readArray` and `unreadArray` with the corresponding items from the
// model. The items are sorted most recent first.
- (void)fillReadItems:(NSMutableArray<id<ReadingListListItem>>*)readArray
          unreadItems:(NSMutableArray<id<ReadingListListItem>>*)unreadArray;

// Fetches the `faviconURL` of this `item`, notifies the data sink when
// receiving the favicon.
- (void)fetchFaviconForItem:(id<ReadingListListItem>)item;

@end

#endif  // IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_DATA_SOURCE_H_
