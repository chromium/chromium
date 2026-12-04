// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_MESSAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_MESSAGE_HANDLER_H_

#include <string_view>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "components/prefs/pref_change_registrar.h"
#include "content/public/browser/web_ui_message_handler.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"

class Profile;

namespace bookmarks {
class BookmarkModel;
class BookmarkNode;
}  // namespace bookmarks

// Base WebUI message handler for `chrome://bookmarks`, providing shared
// preference, undo/redo, and bookmark-opening dispatch. Platform-specific
// subclasses implement opening bookmarks and platform-only features (such as
// promos and single-item account upload).
class BookmarksMessageHandler : public content::WebUIMessageHandler {
 public:
  // Context controlling how `OpenBookmarks()` groups opened tabs. Values match
  // `bookmarks::OpenAllBookmarksContext` and the WebUI `openBookmarks` message
  // contract.
  // LINT.IfChange(OpenAllBookmarksContext)
  enum class OpenAllBookmarksContext {
    kNone = 0,     // Open all bookmarks as separate tabs.
    kInGroup = 1,  // Open all bookmarks in a tab group.
    kInSplit = 2,  // Open all bookmarks in a split tab.
    kMaxValue = kInSplit,
  };
  // LINT.ThenChange(//chrome/browser/resources/bookmarks/browser_proxy.ts:OpenAllBookmarksContext)

  BookmarksMessageHandler();

  BookmarksMessageHandler(const BookmarksMessageHandler&) = delete;
  BookmarksMessageHandler& operator=(const BookmarksMessageHandler&) = delete;

  ~BookmarksMessageHandler() override;

 protected:
  bool CanEditBookmarks();
  virtual void UpdateCanEditBookmarks();

  // Resolves an entry from `openBookmarks` to a `BookmarkNode`. The base
  // implementation looks up by `BookmarkModel` UUID; platform subclasses may
  // override this to support additional ID formats. `model` may be null, in
  // which case this returns `nullptr`.
  virtual const bookmarks::BookmarkNode* ResolveBookmarkNode(
      bookmarks::BookmarkModel* model,
      std::string_view id_str) const;

  // Opens `nodes` using the platform's tab/window management APIs.
  virtual void OpenBookmarks(
      Profile* profile,
      const std::vector<raw_ptr<const bookmarks::BookmarkNode>>& nodes,
      ui::mojom::WindowOpenDisposition disposition,
      OpenAllBookmarksContext context) = 0;

  // content::WebUIMessageHandler:
  void RegisterMessages() override;
  void OnJavascriptAllowed() override;
  void OnJavascriptDisallowed() override;

 private:
  int GetIncognitoAvailability();
  void HandleGetIncognitoAvailability(const base::ListValue& args);
  void UpdateIncognitoAvailability();

  void HandleGetCanEditBookmarks(const base::ListValue& args);
  void HandleUndo(const base::ListValue& args);
  void HandleRedo(const base::ListValue& args);
  void HandleOpenBookmarks(const base::ListValue& args);

  PrefChangeRegistrar pref_change_registrar_;
};

#endif  // CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_MESSAGE_HANDLER_H_
