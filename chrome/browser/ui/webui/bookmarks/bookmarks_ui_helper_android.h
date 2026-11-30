// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_UI_HELPER_ANDROID_H_
#define CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_UI_HELPER_ANDROID_H_

#include <memory>
#include <vector>

#include "base/auto_reset.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "components/bookmarks/browser/base_bookmark_model_observer.h"
#include "components/browser_apis/bookmarks/bookmarks_api.mojom-forward.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"

struct BrowserWindowCreateParams;
class BrowserWindowInterface;
class Profile;

namespace bookmarks_api {
class BookmarksService;
}  // namespace bookmarks_api

namespace content {
class WebContents;
}  // namespace content

namespace bookmarks {

class BookmarkModel;
class BookmarkNode;
class ManagedBookmarkService;

// Opens the given bookmark `nodes` (and immediate URL children of folders) on
// Android by dispatching tab, tab-group, and window creation through
// `TabModel`, `CreateBrowserWindow()`, and `WebContents::OpenURL()`. This is
// the Android counterpart to `bookmarks::OpenAllIfAllowed()`, which is
// Desktop-only due to `Browser` / `TabStripModel` dependencies.
void OpenBookmarksAndroid(content::WebContents* web_contents,
                          const std::vector<raw_ptr<const BookmarkNode>>& nodes,
                          ui::mojom::WindowOpenDisposition disposition,
                          bool open_in_group);

using CreateBrowserWindowCallbackForTesting = base::RepeatingCallback<void(
    BrowserWindowCreateParams,
    base::OnceCallback<void(BrowserWindowInterface*)>)>;

// Overrides `CreateBrowserWindow()` in `OpenBookmarksAndroid()` for unit tests.
[[nodiscard]] base::AutoReset<CreateBrowserWindowCallbackForTesting>
SetCreateBrowserWindowForTesting(
    CreateBrowserWindowCallbackForTesting callback);

// Owns the Android `BookmarksService` Mojo implementation bound to
// `CombinedBookmarksView`. Since `CombinedBookmarksView` requires a loaded
// `BookmarkModel` (`model->loaded()`), service creation is deferred and
// incoming receivers are queued until `BookmarkModelLoaded()` fires.
// (Mirrors `BookmarksServiceFeature` on non-Android.)
class BookmarksServiceHolder : public BaseBookmarkModelObserver {
 public:
  explicit BookmarksServiceHolder(Profile* profile);

  BookmarksServiceHolder(const BookmarksServiceHolder&) = delete;
  BookmarksServiceHolder& operator=(const BookmarksServiceHolder&) = delete;

  ~BookmarksServiceHolder() override;

  void Accept(
      mojo::PendingReceiver<bookmarks_api::mojom::BookmarksService> receiver);

  // BaseBookmarkModelObserver:
  void BookmarkModelChanged() override;
  void BookmarkModelLoaded(bool ids_reassigned) override;
  void BookmarkModelBeingDeleted() override;

 private:
  void InitializeService();

  raw_ptr<BookmarkModel> model_ = nullptr;
  raw_ptr<ManagedBookmarkService> managed_bookmark_service_ = nullptr;
  base::ScopedObservation<BookmarkModel, BookmarkModelObserver> observation_{
      this};
  std::unique_ptr<bookmarks_api::BookmarksService> bookmarks_service_;
  std::vector<mojo::PendingReceiver<bookmarks_api::mojom::BookmarksService>>
      queued_receivers_;
};

}  // namespace bookmarks

#endif  // CHROME_BROWSER_UI_WEBUI_BOOKMARKS_BOOKMARKS_UI_HELPER_ANDROID_H_
