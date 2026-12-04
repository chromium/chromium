// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_MESSAGE_HANDLER_ANDROID_H_
#define CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_MESSAGE_HANDLER_ANDROID_H_

#include <string_view>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "chrome/browser/ui/webui/bookmarks/bookmarks_message_handler.h"

// Android-specific WebUI message handler for `chrome://bookmarks`.
// TODO(crbug.com/587475184): Support `<promo-card>` (Sign-In and Batch Upload
// promos) on Android. Single-bookmark upload is permanently excluded on
// Android.
class BookmarksMessageHandlerAndroid : public BookmarksMessageHandler {
 public:
  BookmarksMessageHandlerAndroid();

  BookmarksMessageHandlerAndroid(const BookmarksMessageHandlerAndroid&) =
      delete;
  BookmarksMessageHandlerAndroid& operator=(
      const BookmarksMessageHandlerAndroid&) = delete;

  ~BookmarksMessageHandlerAndroid() override;

 protected:
  // BookmarksMessageHandler:
  const bookmarks::BookmarkNode* ResolveBookmarkNode(
      bookmarks::BookmarkModel* model,
      std::string_view id_str) const override;
  void OpenBookmarks(
      Profile* profile,
      const std::vector<raw_ptr<const bookmarks::BookmarkNode>>& nodes,
      ui::mojom::WindowOpenDisposition disposition,
      OpenAllBookmarksContext context) override;
};

#endif  // CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_MESSAGE_HANDLER_ANDROID_H_
