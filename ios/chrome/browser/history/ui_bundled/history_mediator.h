// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_HISTORY_UI_BUNDLED_HISTORY_MEDIATOR_H_
#define IOS_CHROME_BROWSER_HISTORY_UI_BUNDLED_HISTORY_MEDIATOR_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/history/ui_bundled/history_mutator.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_favicon_data_source.h"

class FaviconLoader;
@protocol HistoryConsumer;
class PasteboardService;
class PrefService;

namespace history {
class BrowsingHistoryService;
}  // namespace history

// Mediator between the history services and the history UI. Runs history
// queries, provides favicons, copies URLs, and observes the history deletion
// policy.
@interface HistoryMediator
    : NSObject <HistoryMutator, TableViewFaviconDataSource>

// Consumer for history UI updates.
@property(nonatomic, weak) id<HistoryConsumer> consumer;

// Initializes the mediator. `faviconLoader`, `prefService`,
// `browsingHistoryService`, and `pasteboardService` must be non-null.
- (instancetype)initWithFaviconLoader:(FaviconLoader*)faviconLoader
                          prefService:(PrefService*)prefService
               browsingHistoryService:
                   (history::BrowsingHistoryService*)browsingHistoryService
                    pasteboardService:(PasteboardService*)pasteboardService
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

// Disconnects from the model layer. Must be called before deallocation.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_HISTORY_UI_BUNDLED_HISTORY_MEDIATOR_H_
