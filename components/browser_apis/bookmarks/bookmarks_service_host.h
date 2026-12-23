// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BROWSER_APIS_BOOKMARKS_BOOKMARKS_SERVICE_HOST_H_
#define COMPONENTS_BROWSER_APIS_BOOKMARKS_BOOKMARKS_SERVICE_HOST_H_

#include <memory>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "components/bookmarks/browser/base_bookmark_model_observer.h"
#include "components/browser_apis/bookmarks/bookmarks_api.mojom-forward.h"
#include "components/keyed_service/core/keyed_service.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"

class PrefService;

namespace bookmarks {
class BookmarkModel;
class BookmarkModelObserver;
}  // namespace bookmarks

namespace bookmarks_api {

class BookmarksService;
class BookmarksView;

// KeyedService that hosts a `BookmarksService` instance tied to a
// `bookmarks::BookmarkModel`.
//
// `BookmarksView` implementations require a loaded `BookmarkModel`. If `model`
// is already loaded at construction, `view_factory` is invoked and the
// underlying `BookmarksService` is initialized immediately; otherwise
// initialization is deferred until `BookmarkModelLoaded()` and any Mojo
// receivers accepted in the meantime are queued.
class BookmarksServiceHost : public KeyedService,
                             public bookmarks::BaseBookmarkModelObserver {
 public:
  using ViewFactory = base::OnceCallback<std::unique_ptr<BookmarksView>()>;

  // `model`, `prefs`, and `view_factory` must be non-null. `model` and `prefs`
  // are retained as raw pointers until `Shutdown()` or
  // `BookmarkModelBeingDeleted()`.
  BookmarksServiceHost(bookmarks::BookmarkModel* model,
                       PrefService* prefs,
                       ViewFactory view_factory);

  BookmarksServiceHost(const BookmarksServiceHost&) = delete;
  BookmarksServiceHost& operator=(const BookmarksServiceHost&) = delete;

  ~BookmarksServiceHost() override;

  // Accepts an incoming Mojo connection. If the underlying `BookmarkModel` has
  // not finished loading yet, the receiver is queued until
  // `BookmarkModelLoaded()`. Receivers accepted after `Shutdown()` or
  // `BookmarkModelBeingDeleted()` are dropped.
  void Accept(mojo::PendingReceiver<mojom::BookmarksService> receiver);

  // Returns the underlying direct-return `BookmarksService`, or nullptr if the
  // `BookmarkModel` has not finished loading yet (or after `Shutdown()`).
  BookmarksService* GetBookmarksService();

  // KeyedService:
  void Shutdown() override;

  // bookmarks::BaseBookmarkModelObserver:
  void BookmarkModelChanged() override;
  void BookmarkModelLoaded(bool ids_reassigned) override;
  void BookmarkModelBeingDeleted() override;

 private:
  void InitializeService();
  void ShutdownService();

  raw_ptr<bookmarks::BookmarkModel> model_;
  raw_ptr<PrefService> prefs_;
  ViewFactory view_factory_;
  base::ScopedObservation<bookmarks::BookmarkModel,
                          bookmarks::BookmarkModelObserver>
      observation_{this};
  std::unique_ptr<BookmarksService> bookmarks_service_;
  std::vector<mojo::PendingReceiver<mojom::BookmarksService>> queued_receivers_;
};

}  // namespace bookmarks_api

#endif  // COMPONENTS_BROWSER_APIS_BOOKMARKS_BOOKMARKS_SERVICE_HOST_H_
