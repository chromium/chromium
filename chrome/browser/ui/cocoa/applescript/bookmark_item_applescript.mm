// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/applescript/bookmark_item_applescript.h"

#import <Foundation/Foundation.h>

#include "base/strings/sys_string_conversions.h"
#include "base/uuid.h"
#import "chrome/browser/app_controller_mac.h"
#import "chrome/browser/ui/cocoa/applescript/apple_event_util.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/bookmarks/common/bookmark_metrics.h"
#include "url/gurl.h"

using bookmarks::BookmarkModel;
using bookmarks::BookmarkNode;

@interface BookmarkItemAppleScript ()

// Contains the temporary URL when a user creates a new item with the URL
// specified like:
//
//   make new bookmarks item with properties {URL:"foo"}
@property(nonatomic, copy) NSString* tempURL;

@end

@implementation BookmarkItemAppleScript

@synthesize tempURL = _tempURL;

- (instancetype)initWithBookmarkGUID:(const base::Uuid&)bookmarkGUID {
  if ((self = [super initWithBookmarkGUID:bookmarkGUID])) {
    self.tempURL = @"";
  }
  return self;
}

- (void)didCreateBookmarkNode:(const bookmarks::BookmarkNode*)bookmarkNode {
  [super didCreateBookmarkNode:bookmarkNode];
  self.URL = self.tempURL;
}

- (NSString*)URL {
  if (!self.bookmarkNode) {
    return _tempURL;
  }

  return base::SysUTF8ToNSString(self.bookmarkNode->url().spec());
}

- (void)setURL:(NSString*)url {
  if (!self.bookmarkModel) {
    return;
  }

  // If a scripter sets a URL before the node is added, the URL is saved at a
  // temporary location.
  const BookmarkNode* bookmarkNode = self.bookmarkModel->GetNodeByUuid(
      self.bookmarkGUID,
      BookmarkModel::NodeTypeForUuidLookup::kLocalOrSyncableNodes);
  if (!bookmarkNode) {
    self.tempURL = url;
    return;
  }

  GURL gurl(base::SysNSStringToUTF8(url));
  if (!AppleScript::ValidateScriptURL(
          gurl, AppController.sharedController.lastProfile)) {
    return;
  }

  self.bookmarkModel->SetURL(bookmarkNode, gurl,
                bookmarks::metrics::BookmarkEditSource::kOther);
}

@end
