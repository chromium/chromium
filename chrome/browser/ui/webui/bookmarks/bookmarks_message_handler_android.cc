// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/bookmarks/bookmarks_message_handler_android.h"

#include <string_view>

#include "base/strings/string_number_conversions.h"
#include "chrome/browser/ui/webui/bookmarks/bookmarks_ui_helper_android.h"
#include "components/bookmarks/browser/bookmark_utils.h"
#include "content/public/browser/web_ui.h"

BookmarksMessageHandlerAndroid::BookmarksMessageHandlerAndroid() = default;

BookmarksMessageHandlerAndroid::~BookmarksMessageHandlerAndroid() = default;

const bookmarks::BookmarkNode*
BookmarksMessageHandlerAndroid::ResolveBookmarkNode(
    bookmarks::BookmarkModel* model,
    std::string_view id_str) const {
  if (!model) {
    return nullptr;
  }
  if (const bookmarks::BookmarkNode* node =
          BookmarksMessageHandler::ResolveBookmarkNode(model, id_str)) {
    return node;
  }
  // The Android `chrome.bookmarkManagerPrivate` shim passes stringified legacy
  // numeric IDs (matching the desktop extension API) rather than
  // `BookmarkModel` UUIDs. Reject non-positive IDs to avoid exposing
  // `root_node()` (ID 0) and skip lookups for invalid negative IDs.
  int64_t id;
  if (base::StringToInt64(id_str, &id) && id > 0) {
    return bookmarks::GetBookmarkNodeByID(model, id);
  }
  return nullptr;
}

void BookmarksMessageHandlerAndroid::OpenBookmarks(
    Profile* profile,
    const std::vector<raw_ptr<const bookmarks::BookmarkNode>>& nodes,
    ui::mojom::WindowOpenDisposition disposition,
    OpenAllBookmarksContext context) {
  bool open_in_group = false;
  switch (context) {
    case OpenAllBookmarksContext::kNone:
      open_in_group = false;
      break;
    case OpenAllBookmarksContext::kInGroup:
      open_in_group = true;
      break;
    case OpenAllBookmarksContext::kInSplit:
      // Split view is unsupported on Android (matching `OpenBookmarksAndroid()`
      // ignoring `kNewSplitView`).
      // TODO(crbug.com/573205736): Hide `Command.OPEN_SPLIT_VIEW` in the
      // frontend on Android so users do not see an inactive menu item.
      return;
  }
  bookmarks::OpenBookmarksAndroid(web_ui()->GetWebContents(), nodes,
                                  disposition, open_in_group);
}
