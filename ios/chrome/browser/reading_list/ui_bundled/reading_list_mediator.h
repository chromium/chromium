// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_MEDIATOR_H_
#define IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_MEDIATOR_H_

#import <UIKit/UIKit.h>

#import "base/memory/scoped_refptr.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_data_source.h"
#import "ios/chrome/browser/reading_list/ui_bundled/reading_list_mutator.h"

class FaviconLoader;
class GURL;
class PasteboardService;
class ReadingListEntry;
@class ReadingListListItemFactory;
class ReadingListModel;
namespace syncer {
class SyncService;
}

// Mediator between the Model and the UI.
@interface ReadingListMediator
    : NSObject <ReadingListDataSource, ReadingListMutator>

// Initializes the mediator. All parameters except `syncService` must be
// non-null.
- (instancetype)initWithModel:(ReadingListModel*)model
                  syncService:(syncer::SyncService*)syncService
                faviconLoader:(FaviconLoader*)faviconLoader
              listItemFactory:(ReadingListListItemFactory*)itemFactory
            pasteboardService:(PasteboardService*)pasteboardService
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Returns the entry corresponding to the `item`. The item should be of type
// ReadingListCollectionViewItem. Returns nullptr if there is no corresponding
// entry.
- (scoped_refptr<const ReadingListEntry>)entryFromItem:
    (id<ReadingListListItem>)item;

// Marks the entry with `URL` as read.
- (void)markEntryRead:(const GURL&)URL;

// Disconnects the mediator and clear internal dependencies.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_READING_LIST_UI_BUNDLED_READING_LIST_MEDIATOR_H_
